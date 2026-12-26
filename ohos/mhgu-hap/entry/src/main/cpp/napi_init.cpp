#include <dlfcn.h>
#include <hilog/log.h>
#include <napi/native_api.h>
#include <stdlib.h>

#include <atomic>
#include <pthread.h>
#include <unistd.h>
#include <cstring>
#include <cstdio>
#include <sys/stat.h>

// 壳的 NAPI 边界：setHome(dir) / start(surfaceId, w, h) / stop()。
// 真正的 Vulkan/SDL 渲染全在 libmhgucore.so 里；壳把文件目录和 XComponent 的 surface id 递过去。
// 核心按需 dlopen：核心没投放时壳照样起得来（start 返回 -1），也不会因 DT_NEEDED 缺失直接加载失败。

#define SHELL_DOMAIN 0x4D4755
#define SHELL_TAG "MHGUShell"
#define LOGI(fmt, ...) OH_LOG_Print(LOG_APP, LOG_INFO, SHELL_DOMAIN, SHELL_TAG, fmt, ##__VA_ARGS__)
#define LOGE(fmt, ...) OH_LOG_Print(LOG_APP, LOG_ERROR, SHELL_DOMAIN, SHELL_TAG, fmt, ##__VA_ARGS__)

namespace {
void *g_core = nullptr;

using StartFn = int (*)(const char *, int, int);
using ResizeFn = void (*)(int, int);
}  // namespace

static bool LoadCore() {
  if (g_core != nullptr) return true;
  g_core = dlopen("libmhgucore.so", RTLD_NOW | RTLD_GLOBAL);
  if (g_core == nullptr) {
    LOGE("dlopen libmhgucore.so failed: %{public}s", dlerror());
    return false;
  }
  LOGI("libmhgucore.so loaded");
  return true;
}

static napi_value SetHome(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  char dir[1024] = {0};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (argc >= 1) {
    size_t len = 0;
    napi_get_value_string_utf8(env, argv[0], dir, sizeof(dir), &len);
  }
  setenv("MHGU_HOME", dir, 1);
  LOGI("setHome %{public}s", dir);
  napi_value undef = nullptr;
  napi_get_undefined(env, &undef);
  return undef;
}

// 调试/启动参数：ArkTS 侧把 MHGU_* 环境变量在 main 之前设好（runtime 读 getenv）
static napi_value SetEnv(napi_env env, napi_callback_info info) {
  size_t argc = 2;
  napi_value argv[2] = {nullptr, nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  char k[128] = {0}, v[1024] = {0};
  if (argc >= 1) { size_t n = 0; napi_get_value_string_utf8(env, argv[0], k, sizeof(k), &n); }
  if (argc >= 2) { size_t n = 0; napi_get_value_string_utf8(env, argv[1], v, sizeof(v), &n); }
  if (k[0]) setenv(k, v, 1);
  napi_value undef = nullptr;
  napi_get_undefined(env, &undef);
  return undef;
}

// 触屏：ArkTS 的 XComponent onTouch -> runtime 的 SDL finger 事件（归一化坐标）
using TouchFn = int (*)(int, int64_t, float, float);
static napi_value Touch(napi_env env, napi_callback_info info) {
  size_t argc = 4;
  napi_value argv[4] = {nullptr, nullptr, nullptr, nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  int32_t phase = 0;
  int64_t id = 0;
  double x = 0, y = 0;
  if (argc >= 1) napi_get_value_int32(env, argv[0], &phase);
  if (argc >= 2) napi_get_value_int64(env, argv[1], &id);
  if (argc >= 3) napi_get_value_double(env, argv[2], &x);
  if (argc >= 4) napi_get_value_double(env, argv[3], &y);
  int rc = -2;
  if (g_core != nullptr) {
    auto fn = reinterpret_cast<TouchFn>(dlsym(g_core, "mhgu_ohos_touch"));
    if (fn != nullptr) rc = fn(phase, id, (float)x, (float)y);
  }
  napi_value out = nullptr;
  napi_create_int32(env, rc, &out);
  return out;
}

// 返回键 -> SDL 按键事件（Android 的返回键在 SDL 里也是 Escape）
using KeyFn = int (*)(int, int, int);
static napi_value Key(napi_env env, napi_callback_info info) {
  size_t argc = 3;
  napi_value argv[3] = {nullptr, nullptr, nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  int32_t sc = 0, kc = 0, down = 1;
  if (argc >= 1) napi_get_value_int32(env, argv[0], &sc);
  if (argc >= 2) napi_get_value_int32(env, argv[1], &kc);
  if (argc >= 3) napi_get_value_int32(env, argv[2], &down);
  int rc = -1;
  if (g_core) {
    auto fn = reinterpret_cast<KeyFn>(dlsym(g_core, "mhgu_ohos_key"));
    if (fn) rc = fn(sc, kc, down);
  }
  napi_value out = nullptr;
  napi_create_int32(env, rc, &out);
  return out;
}

// native 报错（plat_error_box）写进 files/last_error.txt：取走并清空，launcher 弹出对话框
static napi_value PullError(napi_env env, napi_callback_info info) {
  (void)info;
  const char *app = getenv("MHGU_APP_HOME");
  char path[1100], buf[2048] = {0};
  snprintf(path, sizeof path, "%s/last_error.txt", app && *app ? app : "/data/storage/el2/base/haps/entry/files");
  FILE *f = fopen(path, "rb");
  if (f) {
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = 0;
    fclose(f);
    remove(path);
  }
  napi_value out = nullptr;
  napi_create_string_utf8(env, buf, NAPI_AUTO_LENGTH, &out);
  return out;
}

// 前后台：ArkTS EntryAbility 的 onBackground/onForeground -> SDL 生命周期事件
using MouseFn = int (*)(int, int, float, float);
using WheelFn = int (*)(int);
using AppFn = int (*)(int);
// 指针事件：action 0 按下 / 1 抬起 / -1 只移动，button 0 左 1 右 2 中，x/y 归一化到组件（0..1）
static napi_value Mouse(napi_env env, napi_callback_info info) {
  size_t argc = 4;
  napi_value argv[4] = {nullptr, nullptr, nullptr, nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  int32_t action = -1, button = 0;
  double x = 0.0, y = 0.0;
  if (argc >= 1) napi_get_value_int32(env, argv[0], &action);
  if (argc >= 2) napi_get_value_int32(env, argv[1], &button);
  if (argc >= 3) napi_get_value_double(env, argv[2], &x);
  if (argc >= 4) napi_get_value_double(env, argv[3], &y);
  int rc = -2;
  if (g_core != nullptr) {
    auto fn = reinterpret_cast<MouseFn>(dlsym(g_core, "mhgu_ohos_mouse"));
    if (fn != nullptr) rc = fn(action, button, (float)x, (float)y);
  }
  napi_value out = nullptr;
  napi_create_int32(env, rc, &out);
  return out;
}

// 滚轮：notches > 0 向前滚（菜单指针/缩放）
static napi_value Wheel(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  int32_t notches = 0;
  if (argc >= 1) napi_get_value_int32(env, argv[0], &notches);
  int rc = -2;
  if (g_core != nullptr) {
    auto fn = reinterpret_cast<WheelFn>(dlsym(g_core, "mhgu_ohos_wheel"));
    if (fn != nullptr) rc = fn(notches);
  }
  napi_value out = nullptr;
  napi_create_int32(env, rc, &out);
  return out;
}

static napi_value AppEvent(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  int32_t state = 0;
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (argc >= 1) napi_get_value_int32(env, argv[0], &state);
  int rc = -1;
  if (g_core) {
    auto fn = reinterpret_cast<AppFn>(dlsym(g_core, "mhgu_ohos_app"));
    if (fn) rc = fn(state);
  }
  napi_value out = nullptr;
  napi_create_int32(env, rc, &out);
  return out;
}

// 设置面板的 "MHGU CLOUD" 行 -> native 置标志 -> ArkTS 轮询打开独立云面板页
using CloudFn = const char *(*)();
static napi_value TakeCloud(napi_env env, napi_callback_info info) {
  (void)info;
  const char *p = nullptr;
  if (g_core) {
    auto fn = reinterpret_cast<CloudFn>(dlsym(g_core, "mhgu_take_cloud_request"));
    if (fn) p = fn();
  }
  napi_value out = nullptr;
  napi_create_string_utf8(env, p ? p : "", NAPI_AUTO_LENGTH, &out);
  return out;
}

// 全屏触控设置面板读写 mhgurecomp.ini（与 runtime config_load 同一份文件）
using IniGetFn = int (*)(const char *, const char *, char *, size_t);
using IniSetFn = int (*)(const char *, const char *, const char *);
static napi_value IniGet(napi_env env, napi_callback_info info) {
  size_t argc = 2;
  napi_value argv[2] = {nullptr, nullptr};
  char sec[128] = {0}, key[128] = {0}, val[2048] = {0};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (argc >= 1) { size_t n = 0; napi_get_value_string_utf8(env, argv[0], sec, sizeof(sec), &n); }
  if (argc >= 2) { size_t n = 0; napi_get_value_string_utf8(env, argv[1], key, sizeof(key), &n); }
  int rc = -1;
  LoadCore();  // (idempotent: the launcher's settings panel reads the ini before any game start)
  if (g_core) {
    auto fn = reinterpret_cast<IniGetFn>(dlsym(g_core, "mhgu_ohos_ini_get"));
    if (fn) rc = fn(sec, key, val, sizeof(val));
  }
  napi_value out = nullptr;
  napi_create_string_utf8(env, rc == 0 ? val : "", NAPI_AUTO_LENGTH, &out);
  return out;
}
static napi_value IniSet(napi_env env, napi_callback_info info) {
  size_t argc = 3;
  napi_value argv[3] = {nullptr, nullptr, nullptr};
  char sec[128] = {0}, key[128] = {0}, val[2048] = {0};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (argc >= 1) { size_t n = 0; napi_get_value_string_utf8(env, argv[0], sec, sizeof(sec), &n); }
  if (argc >= 2) { size_t n = 0; napi_get_value_string_utf8(env, argv[1], key, sizeof(key), &n); }
  if (argc >= 3) { size_t n = 0; napi_get_value_string_utf8(env, argv[2], val, sizeof(val), &n); }
  int rc = -1;
  LoadCore();
  if (g_core) {
    auto fn = reinterpret_cast<IniSetFn>(dlsym(g_core, "mhgu_ohos_ini_set"));
    if (fn) rc = fn(sec, key, val);
  }
  napi_value out = nullptr;
  napi_create_int32(env, rc, &out);
  return out;
}

// 设置面板要选文件夹（what 4 存档 / 7 游戏文件）时，壳用 picker 选完再把路径交回 native：
// ui.c 的 ui_take_picked_folder() 下一帧取走，settings_panel 用它替换对应条目。
using PickFolderFn = void (*)(int, const char *);
static napi_value PickFolder(napi_env env, napi_callback_info info) {
  size_t argc = 2;
  napi_value argv[2] = {nullptr, nullptr};
  int32_t what = 0;
  char path[1100] = {0};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (argc >= 1) napi_get_value_int32(env, argv[0], &what);
  if (argc >= 2) { size_t n = 0; napi_get_value_string_utf8(env, argv[1], path, sizeof(path), &n); }
  if (LoadCore()) {
    auto fn = reinterpret_cast<PickFolderFn>(dlsym(g_core, "mhgu_ohos_pick_folder"));
    if (fn) fn((int)what, path);
  }
  napi_value undef = nullptr;
  napi_get_undefined(env, &undef);
  return undef;
}

// 自动云上传的快照：与 Android nativeCloudSaveSnapshot 等价（cloud_save_mu + fs_writing 保护下读活存档）。
// 返回 ArrayBuffer（0 字节 = 正在保存/读不到，调用方稍后重试）。
static napi_value CloudSnapshot(napi_env env, napi_callback_info info) {
  (void)info;
  unsigned char *data = nullptr;
  size_t size = 0;
  if (g_core != nullptr) {
    using Fn = unsigned char *(*)(size_t *);
    auto fn = reinterpret_cast<Fn>(dlsym(g_core, "mhgu_ohos_cloud_snapshot"));
    if (fn != nullptr) data = fn(&size);
  }
  napi_value ab = nullptr;
  void *out = nullptr;
  if (napi_create_arraybuffer(env, data ? size : 0, &out, &ab) != napi_ok) {
    if (data) free(data);
    napi_value undef = nullptr;
    napi_get_undefined(env, &undef);
    return undef;
  }
  if (data && size > 0 && out != nullptr) memcpy(out, data, size);
  if (data) free(data);
  return ab;
}

// 设置面板的导入/导出/文件夹选择请求：native 排队 -> ArkTS 取走执行
static napi_value TakeUiRequest(napi_env env, napi_callback_info info) {
  (void)info;
  const char *p = nullptr;
  if (g_core) {
    using Fn = const char *(*)();
    auto fn = reinterpret_cast<Fn>(dlsym(g_core, "mhgu_take_ui_request"));
    if (fn) p = fn();
  }
  napi_value out = nullptr;
  napi_create_string_utf8(env, p ? p : "", NAPI_AUTO_LENGTH, &out);
  return out;
}

using FinishFn = void (*)(int);
static napi_value FinishUi(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  int32_t rc = 3;
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (argc >= 1) napi_get_value_int32(env, argv[0], &rc);
  if (g_core) {
    auto fn = reinterpret_cast<FinishFn>(dlsym(g_core, "mhgu_finish_ui_request"));
    if (fn) fn((int)rc);
  }
  napi_value undef = nullptr;
  napi_get_undefined(env, &undef);
  return undef;
}

// ArkTS 每 2 秒把电池温度(0.1°C)与 thermal level 推给 native（overlay 的温度显示）。
static napi_value Thermal(napi_env env, napi_callback_info info) {
  size_t argc = 2;
  napi_value argv[2] = {nullptr, nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  int32_t temp = -32768, level = -1;
  if (argc >= 1) napi_get_value_int32(env, argv[0], &temp);
  if (argc >= 2) napi_get_value_int32(env, argv[1], &level);
  if (g_core) {
    auto fn = reinterpret_cast<void (*)(int, int)>(dlsym(g_core, "mhgu_ohos_thermal"));
    if (fn) fn((int)temp, (int)level);
  }
  napi_value undef = nullptr;
  napi_get_undefined(env, &undef);
  return undef;
}


// 功耗档位（power_tier.c）：档位变化时 native 通知 ArkTS，ArkTS 用零回调 displaySync 同步期望帧率范围；
// ArkTS 也可以随时轮询当前档位/开关。老 core 没有这些符号时全部静默降级。
static napi_threadsafe_function g_tier_tsfn = nullptr;

static void tier_from_core_c(int) {
  // (the JS callback reads the current tier itself via getPowerTier)
  if (g_tier_tsfn) napi_call_threadsafe_function(g_tier_tsfn, nullptr, napi_tsfn_nonblocking);
}

static napi_value SetPowerTierNotify(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (argc < 1) { napi_value u; napi_get_undefined(env, &u); return u; }
  napi_value name = nullptr;
  napi_create_string_utf8(env, "mhguPowerTier", NAPI_AUTO_LENGTH, &name);
  if (g_tier_tsfn) { napi_release_threadsafe_function(g_tier_tsfn, napi_tsfn_release); g_tier_tsfn = nullptr; }
  if (napi_create_threadsafe_function(env, argv[0], nullptr, name, 0, 1, nullptr,
                                      nullptr, nullptr,
                                      [](napi_env e, napi_value cb, void *, void *) {
                                          napi_value u; napi_get_undefined(e, &u);
                                          napi_call_function(e, cb, cb, 0, nullptr, nullptr);
                                      }, &g_tier_tsfn) != napi_ok) {
    LOGE("power tier threadsafe function failed");
    napi_value u; napi_get_undefined(env, &u); return u;
  }
  if (LoadCore()) {
    auto fn = reinterpret_cast<void (*)(void (*)(int))>(dlsym(g_core, "power_tier_set_fps_notify"));
    if (fn) fn(tier_from_core_c);
  }
  napi_value undef = nullptr;
  napi_get_undefined(env, &undef);
  return undef;
}

static napi_value GetPowerTier(napi_env env, napi_callback_info info) {
  (void)info;
  int fps = 60;
  if (LoadCore()) {
    auto fn = reinterpret_cast<int (*)(void)>(dlsym(g_core, "power_tier_current_fps"));
    if (fn) fps = fn();
  }
  napi_value out = nullptr;
  napi_create_int32(env, fps, &out);
  return out;
}

static napi_value SetPowerTierEnabled(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  int32_t on = 1;
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &on);
  if (LoadCore()) {
    auto fn = reinterpret_cast<void (*)(int)>(dlsym(g_core, "power_tier_set_enabled"));
    if (fn) fn((int)on);
  }
  napi_value undef = nullptr;
  napi_get_undefined(env, &undef);
  return undef;
}

// 设备电量统计（功耗监控，手册 P 系）：uv=电池电压(µV) ma=电流(mA，充电为正) state=0未知/1充电/2放电/3充满。
// native 侧 perfstats.c 做滤波/充电闩锁/[pwr] 日志，HUD 按设置的 ShowPower 显示。
static napi_value SetDeviceStats(napi_env env, napi_callback_info info) {
  size_t argc = 3;
  napi_value argv[3] = {nullptr, nullptr, nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  double uv = 0, ma = 0;
  int32_t state = 0;
  if (argc >= 1) napi_get_value_double(env, argv[0], &uv);
  if (argc >= 2) napi_get_value_double(env, argv[1], &ma);
  if (argc >= 3) napi_get_value_int32(env, argv[2], &state);
  if (g_core) {
    auto fn = reinterpret_cast<void (*)(int, int, int)>(dlsym(g_core, "mhgu_ohos_set_device_stats"));
    if (fn) fn((int)uv, (int)ma, (int)state);
  }
  napi_value undef = nullptr;
  napi_get_undefined(env, &undef);
  return undef;
}

// ArkTS 系统输入法把输入内容送回 native：kind 0=插入文字(text) 1=退格 2=回车。
// native 转成 SDL_TEXT_INPUT / SDL_KEY 事件，游戏 textinput.c 照常消费。
static napi_value ImeInput(napi_env env, napi_callback_info info) {
  size_t argc = 2;
  napi_value argv[2] = {nullptr, nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (g_core) {
    char text[512] = {0};
    int32_t kind = 0;
    if (argc >= 1) { size_t n = 0; napi_get_value_string_utf8(env, argv[0], text, sizeof(text), &n); }
    if (argc >= 2) napi_get_value_int32(env, argv[1], &kind);
    if (kind == 0 && text[0]) {
      auto fn = reinterpret_cast<void (*)(const char *)>(dlsym(g_core, "ohos_ime_insert_text"));
      if (fn) fn(text);
    } else if (kind == 1) {
      auto fn = reinterpret_cast<void (*)()>(dlsym(g_core, "ohos_ime_delete_left"));
      if (fn) fn();
    } else if (kind == 2) {
      auto fn = reinterpret_cast<void (*)()>(dlsym(g_core, "ohos_ime_enter"));
      if (fn) fn();
    }
  }
  napi_value undef = nullptr;
  napi_get_undefined(env, &undef);
  return undef;
}

// 读取 native 的启动环境（MHGU_SAVE_DIR / MHGU_HOME），让全屏面板/云面板跟随直读模式选的目录
static napi_value GetEnv(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  char key[64] = {0};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (argc >= 1) { size_t n = 0; napi_get_value_string_utf8(env, argv[0], key, sizeof(key), &n); }
  const char *v = key[0] ? getenv(key) : nullptr;
  napi_value out = nullptr;
  napi_create_string_utf8(env, v ? v : "", NAPI_AUTO_LENGTH, &out);
  return out;
}

static napi_value Start(napi_env env, napi_callback_info info) {
  size_t argc = 3;
  napi_value argv[3] = {nullptr, nullptr, nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  char sid[64] = {0};
  int32_t w = 0, h = 0;
  if (argc >= 1) {
    size_t len = 0;
    napi_get_value_string_utf8(env, argv[0], sid, sizeof(sid), &len);
  }
  if (argc >= 2) napi_get_value_int32(env, argv[1], &w);
  if (argc >= 3) napi_get_value_int32(env, argv[2], &h);
  LOGI("start surfaceId=%{public}s %{public}dx%{public}d", sid, w, h);
  int rc = -1;
  if (LoadCore()) {
    auto fn = reinterpret_cast<StartFn>(dlsym(g_core, "mhgu_ohos_start"));
    if (fn == nullptr) {
      LOGE("mhgu_ohos_start missing: %{public}s", dlerror());
      rc = -2;
    } else {
      rc = fn(sid, w, h);
    }
  }
  napi_value out = nullptr;
  napi_create_int32(env, rc, &out);
  return out;
}

static napi_value Stop(napi_env env, napi_callback_info info) {
  (void)info;
  LOGI("stop");
  napi_value undef = nullptr;
  napi_get_undefined(env, &undef);
  return undef;
}

EXTERN_C_START

// ---- zip method 8 条目的 raw inflate（兼容 deflate 压缩的云存档 zip）----
// zlib 符号从 libmhgucore.so 里 dlsym（游戏核心链接了 zlib）；z_stream 用标准 64 位布局。
struct MhguZStream {
  const unsigned char* next_in; unsigned int avail_in; unsigned long total_in;
  unsigned char* next_out; unsigned int avail_out; unsigned long total_out;
  const char* msg; void* state;
  void* (*zalloc)(void*, unsigned int, unsigned int);
  void (*zfree)(void*, void*);
  void* opaque;
  int data_type; unsigned long adler; unsigned long reserved;
};

static napi_value ZipInflate(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  void* in = nullptr;
  size_t inLen = 0;
  if (argc < 1 || !g_core ||
      napi_get_arraybuffer_info(env, argv[0], &in, &inLen) != napi_ok || !in || inLen == 0) {
    napi_throw_error(env, nullptr, "zipInflate: bad input");
    return nullptr;
  }
  // 可选第二参数：输出上限（字节，0=不限）。防 zip bomb：声明 5MB 的条目配超高压缩比流
  // 不能先耗尽内存再在 ArkTS 侧比长度。
  int32_t maxOut = 0;
  if (argc >= 2) napi_get_value_int32(env, argv[1], &maxOut);
  auto init2 = reinterpret_cast<int (*)(MhguZStream*, int, const char*, int)>(dlsym(g_core, "inflateInit2_"));
  auto inf = reinterpret_cast<int (*)(MhguZStream*, int)>(dlsym(g_core, "inflate"));
  auto endf = reinterpret_cast<int (*)(MhguZStream*)>(dlsym(g_core, "inflateEnd"));
  if (!init2 || !inf || !endf) {
    napi_throw_error(env, nullptr, "zipInflate: zlib symbols not found");
    return nullptr;
  }
  size_t cap = inLen * 24 + 4096;
  if (maxOut > 0 && cap > (size_t)maxOut) cap = (size_t)maxOut;
  auto* out = (unsigned char*)malloc(cap);
  if (!out) return nullptr;
  MhguZStream zs;
  memset(&zs, 0, sizeof zs);
  zs.next_in = (const unsigned char*)in;
  zs.avail_in = (unsigned int)inLen;
  zs.next_out = out;
  zs.avail_out = (unsigned int)cap;
  if (init2(&zs, -15 /*raw deflate*/, "1", (int)sizeof(MhguZStream)) != 0) {
    free(out);
    endf(&zs);
    napi_throw_error(env, nullptr, "zipInflate: init failed");
    return nullptr;
  }
  // 扩容循环：Z_OK 且输出耗尽就扩容续解；Z_STREAM_END 完成
  while (true) {
    int rc = inf(&zs, 4 /*Z_FINISH*/);
    if (rc == 0 /*Z_OK*/) {
      if (zs.avail_out == 0) {
        size_t used = zs.next_out - out;
        if (maxOut > 0 && cap >= (size_t)maxOut) {
          endf(&zs); free(out);
          napi_throw_error(env, nullptr, "zipInflate: output exceeds limit");
          return nullptr;
        }
        cap *= 2;
        if (maxOut > 0 && cap > (size_t)maxOut) cap = (size_t)maxOut;
        auto* bigger = (unsigned char*)realloc(out, cap);
        if (!bigger) { endf(&zs); free(out); napi_throw_error(env, nullptr, "oom"); return nullptr; }
        out = bigger;
        zs.next_out = out + used;
        zs.avail_out = (unsigned int)(cap - used);
        continue;
      }
      if (zs.avail_in == 0) break;  // 输入耗尽
      continue;
    }
    if (rc == 1 /*Z_STREAM_END*/) break;
    endf(&zs);
    free(out);
    napi_throw_error(env, nullptr, "zipInflate: inflate failed");
    return nullptr;
  }
  endf(&zs);
  void* outData = nullptr;
  napi_value ab = nullptr;
  if (napi_create_arraybuffer(env, zs.total_out, &outData, &ab) != napi_ok) {
    free(out);
    return nullptr;
  }
  memcpy(outData, out, zs.total_out);
  free(out);
  return ab;
}


// ---- shell wakeup: native pushes "a request is pending" instead of ArkTS polling -------------------
// The runtime asks the shell for things (cloud page, IME, folder pick) through request queues that
// ArkTS used to drain on a 500 ms setInterval. Every one of those ticks wakes the ArkTS main thread
// (and the NAPI boundary) while 99% of the time nothing is pending. Instead: the shell hands us a
// JS callback once; the runtime's queue writers call a weak symbol in the core when they enqueue; a
// tiny proxy thread forwards that to napi_threadsafe_function, which lands on the JS thread and
// just runs the callback. ArkTS then does exactly one take*Request() drain per real request.
static napi_threadsafe_function g_wakeup = nullptr;
static std::atomic<int> g_wakeup_proxy_on{0};

static void WakeupProxyThread(void *) {
    // The core sets its flag before calling this hook; one stale call is harmless (the drain is a
    // no-op when nothing is pending), so we don't de-duplicate here.
    while (g_wakeup_proxy_on.load(std::memory_order_relaxed)) {
        if (g_wakeup) napi_call_threadsafe_function(g_wakeup, nullptr, napi_tsfn_nonblocking);
        sleep(1);
    }
}

// Weak symbol in libmhgucore.so (ohos_input.c). Absent in older cores: then ArkTS keeps its poll
// timer and nothing else changes.
extern "C" void ohos_set_request_notify_hook(void (*)(void)) __attribute__((weak));

static void ShellWakeupDropped(napi_env, void *, void *) {}

static void ShellWakeupCall(napi_env env, napi_value js_cb, void *, void *) {
    napi_value undef = nullptr;
    napi_get_undefined(env, &undef);
    napi_call_function(env, js_cb, js_cb, 0, nullptr, nullptr);
}

static napi_value SetWakeup(napi_env env, napi_callback_info info) {
  size_t argc = 1;
  napi_value argv[1] = {nullptr};
  napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
  if (argc < 1) { napi_value u; napi_get_undefined(env, &u); return u; }
  if (g_wakeup) { napi_release_threadsafe_function(g_wakeup, napi_tsfn_release); g_wakeup = nullptr; }
  napi_value name;
  napi_create_string_utf8(env, "mhguWakeup", NAPI_AUTO_LENGTH, &name);
  if (napi_create_threadsafe_function(env, argv[0], nullptr, nullptr, 0, 1, nullptr,
                                      nullptr, nullptr, ShellWakeupCall, &g_wakeup) != napi_ok) {
    LOGE("create threadsafe function failed");
    g_wakeup = nullptr;
  }
  // A hook without a live threadsafe function swallows every request silently: forwarder no-ops, yet the shell
  // is told "pushed" and drops its fallback timer. Only wire the hook when the function exists; otherwise answer
  // false so the shell keeps its 200 ms poll, which drains the queue just fine.
  if (!g_wakeup) { napi_value out; napi_get_boolean(env, false, &out); return out; }
  // Wire the core's hook (once), then start the 250 ms proxy thread only when there is no hook: a core that
  // pushes wakes the shell exactly once per real request, so polling there would be pure overhead. The answer
  // tells the shell whether it still needs its own fallback timer.
  static int hooked_once = -1;   // -1 not decided, 0 no hook (proxy thread runs), 1 the core pushes
  if (!g_wakeup_proxy_on.exchange(1)) {
    void *h = g_core ? g_core : (LoadCore() ? g_core : nullptr);
    bool hooked = false;
    if (h) {
        using HookFn = void (*)(void (*)(void));
        auto set = reinterpret_cast<HookFn>(dlsym(h, "ohos_set_request_notify_hook"));
        // The hook takes a plain function pointer; forward to the threadsafe function.
        static void (*forwarder)(void) = []() {
            if (g_wakeup) napi_call_threadsafe_function(g_wakeup, nullptr, napi_tsfn_nonblocking);
        };
        if (set) { set(forwarder); hooked = true; }
        if (!hooked) {
            // Older core: a 250 ms proxy tick is the only channel (far below the old 500 ms cadence, and it
            // never wakes the JS thread when nothing is queued).
            pthread_t t;
            if (pthread_create(&t, nullptr, [](void *arg) -> void * { WakeupProxyThread(arg); return nullptr; },
                               nullptr) == 0) {
                pthread_detach(t);
            }
        }
    }
    hooked_once = hooked ? 1 : 0;
  }
  napi_value out = nullptr;
  napi_get_boolean(env, hooked_once == 1, &out);
  return out;
}

static napi_value Init(napi_env env, napi_value exports) {
  napi_property_descriptor desc[] = {
    {"setHome", nullptr, SetHome, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"setWakeup", nullptr, SetWakeup, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"setEnv", nullptr, SetEnv, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"touch", nullptr, Touch, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"key", nullptr, Key, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"mouse", nullptr, Mouse, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"wheel", nullptr, Wheel, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"appEvent", nullptr, AppEvent, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"takeCloudRequest", nullptr, TakeCloud, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"iniGet", nullptr, IniGet, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"iniSet", nullptr, IniSet, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"takeUiRequest", nullptr, TakeUiRequest, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"cloudSnapshot", nullptr, CloudSnapshot, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"finishUiRequest", nullptr, FinishUi, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"imeInput", nullptr, ImeInput, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"thermal", nullptr, Thermal, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"setDeviceStats", nullptr, SetDeviceStats, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"setPowerTierNotify", nullptr, SetPowerTierNotify, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"getPowerTier", nullptr, GetPowerTier, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"setPowerTierEnabled", nullptr, SetPowerTierEnabled, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"pickFolder", nullptr, PickFolder, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"getEnv", nullptr, GetEnv, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"pullError", nullptr, PullError, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"start", nullptr, Start, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"stop", nullptr, Stop, nullptr, nullptr, nullptr, napi_default, nullptr},
    {"zipInflate", nullptr, ZipInflate, nullptr, nullptr, nullptr, napi_default, nullptr},
  };
  napi_define_properties(env, exports, sizeof(desc) / sizeof(desc[0]), desc);
  return exports;
}
EXTERN_C_END

static napi_module mhguModule = {
  .nm_version = 1,
  .nm_flags = 0,
  .nm_filename = nullptr,
  .nm_register_func = Init,
  .nm_modname = "mhgu",
  .nm_priv = nullptr,
  .reserved = {0},
};

extern "C" __attribute__((constructor)) void RegisterMhguModule(void) {
  napi_module_register(&mhguModule);
}
