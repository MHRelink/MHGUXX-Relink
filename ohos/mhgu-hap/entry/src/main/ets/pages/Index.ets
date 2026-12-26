import { common, abilityAccessCtrl, Permissions, Want } from '@kit.AbilityKit';
import { picker, fileIo as fs, fileUri, fileShare } from '@kit.CoreFileKit';
import { preferences } from '@kit.ArkData';
import { util } from '@kit.ArkTS';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { pasteboard, batteryInfo, thermal } from '@kit.BasicServicesKit';
import { inputMethod } from '@kit.IMEKit';
import { router } from '@kit.ArkUI';
import { displaySync } from '@kit.ArkGraphics2D';
import mhgu from 'libmhgu.so';
import { parseUiRequest, executeUiRequest } from '../common/UiRequests';
import { uploadSnapshot, snapshotName } from '../common/CloudArchive';
import { applyPending } from '../common/CloudCore';
import { WebDavClient } from '../common/WebDav';
import { decryptSecretEx, DecryptResult } from '../common/SecureStore';

const DOMAIN: number = 0x4D4755;
const TAG: string = 'MHGUShell';

// preferences 库名与 key 名（对齐 Android 版的「游戏目录 / 配置目录」两个记忆点）
const PREF_STORE: string = 'mhgu_launcher';
const K_GAME_DIR: string = 'game_dir';
const K_GAME_URI: string = 'game_uri';
const K_CFG_DIR: string = 'config_dir';
const K_CFG_URI: string = 'config_uri';
const K_DIRECT: string = 'direct_mode';

function mkdirs(path: string): void {
  try {
    if (fs.accessSync(path)) return;
    const parts = path.split('/');
    let cur = '';
    for (const p of parts) {
      if (p.length === 0) { cur = '/'; continue; }
      cur = cur === '' ? p : (cur === '/' ? '/' + p : cur + '/' + p);
      try { if (!fs.accessSync(cur)) fs.mkdirSync(cur); } catch (e) { /* keep going */ }
    }
  } catch (e) { /* best effort */ }
}

/* ---------- 2in1 键鼠：OHOS KeyCode -> SDL (scancode, keycode) ----------
   SDL 的 scancode 是物理位置（与键盘布局无关），keycode 是布局相关的大写 ASCII/特殊值。游戏读 scancode，
   设置面板/聊天读 keycode，所以两个都给。表里没有的键（输入法键、多媒体键）不转发，免得把 SDL 状态搞脏。
   键名对照 SDL3 的 SDL_Scancode / SDL_Keycode：
     A..Z = 4..29 / 0x61..0x7a；1..0 = 30..39；F1..F12 = 58..69；方向键 右/左/下/上 = 79/80/81/82；
     LCTRL=224 RCTRL=224 LSHIFT=225 RSHIFT=225；SDL 的 keycode 特殊键都带 0x40000000 前缀。 */
interface SdlKey { sc: number; kc: number; }
const KEYMAP: Map<number, SdlKey> = new Map<number, SdlKey>([
  // 字母
  [2017, { sc: 4, kc: 0x61 }], [2018, { sc: 5, kc: 0x62 }], [2019, { sc: 6, kc: 0x63 }],
  [2020, { sc: 7, kc: 0x64 }], [2021, { sc: 8, kc: 0x65 }], [2022, { sc: 9, kc: 0x66 }],
  [2023, { sc: 10, kc: 0x67 }], [2024, { sc: 11, kc: 0x68 }], [2025, { sc: 12, kc: 0x69 }],
  [2026, { sc: 13, kc: 0x6a }], [2027, { sc: 14, kc: 0x6b }], [2028, { sc: 15, kc: 0x6c }],
  [2029, { sc: 16, kc: 0x6d }], [2030, { sc: 17, kc: 0x6e }], [2031, { sc: 18, kc: 0x6f }],
  [2032, { sc: 19, kc: 0x70 }], [2033, { sc: 20, kc: 0x71 }], [2034, { sc: 21, kc: 0x72 }],
  [2035, { sc: 22, kc: 0x73 }], [2036, { sc: 23, kc: 0x74 }], [2037, { sc: 24, kc: 0x75 }],
  [2038, { sc: 25, kc: 0x76 }], [2039, { sc: 26, kc: 0x77 }], [2040, { sc: 27, kc: 0x78 }],
  [2041, { sc: 28, kc: 0x79 }], [2042, { sc: 29, kc: 0x7a }],
  // 数字行
  [2008, { sc: 30, kc: 0x31 }], [2009, { sc: 31, kc: 0x32 }], [2010, { sc: 32, kc: 0x33 }],
  [2011, { sc: 33, kc: 0x34 }], [2012, { sc: 34, kc: 0x35 }], [2013, { sc: 35, kc: 0x36 }],
  [2014, { sc: 36, kc: 0x37 }], [2015, { sc: 37, kc: 0x38 }], [2016, { sc: 38, kc: 0x39 }],
  [2067, { sc: 39, kc: 0x30 }],
  // 符号
  [2050, { sc: 45, kc: 0x2d }], [2051, { sc: 46, kc: 0x3d }], [2049, { sc: 47, kc: 0x5b }],
  [2052, { sc: 48, kc: 0x5d }], [2053, { sc: 49, kc: 0x5c }], [2054, { sc: 51, kc: 0x3b }],
  [2055, { sc: 52, kc: 0x27 }], [2056, { sc: 53, kc: 0x60 }], [2057, { sc: 54, kc: 0x2c }],
  [2058, { sc: 55, kc: 0x2e }], [2059, { sc: 56, kc: 0x2f }],
  // 编辑键
  [2070, { sc: 40, kc: 0x0d }], [2071, { sc: 41, kc: 0x1b }], [2072, { sc: 42, kc: 0x08 }],
  [2073, { sc: 43, kc: 0x09 }], [2074, { sc: 44, kc: 0x20 }], [2075, { sc: 57, kc: 0x20 }],
  [2076, { sc: 74, kc: 0x2d }], [2077, { sc: 70, kc: 0x7f }], [2078, { sc: 73, kc: 0x2b }],
  [2081, { sc: 81, kc: 0x4000004d }], [2082, { sc: 82, kc: 0x4000004e }],
  [2083, { sc: 71, kc: 0x4000004a }], [2084, { sc: 72, kc: 0x4000004b }],
  // 功能键
  [2090, { sc: 58, kc: 0x4000003a }], [2091, { sc: 59, kc: 0x4000003b }], [2092, { sc: 60, kc: 0x4000003c }],
  [2093, { sc: 61, kc: 0x4000003d }], [2094, { sc: 62, kc: 0x4000003e }], [2095, { sc: 63, kc: 0x4000003f }],
  [2096, { sc: 64, kc: 0x40000040 }], [2097, { sc: 65, kc: 0x40000041 }], [2098, { sc: 66, kc: 0x40000042 }],
  [2099, { sc: 67, kc: 0x40000043 }], [2100, { sc: 68, kc: 0x40000044 }], [2101, { sc: 69, kc: 0x40000045 }],
  // 修饰键
  [2045, { sc: 225, kc: 0x400000e1 }], [2046, { sc: 225, kc: 0x400000e1 }],
  [2047, { sc: 224, kc: 0x400000e0 }], [2048, { sc: 224, kc: 0x400000e0 }],
  // 方向键（OHOS 2017..2020 与数字键不同段：KeyCode.DPAD_UP=2014 一类，单独列）
  [2117, { sc: 82, kc: 0x40000052 }], [2118, { sc: 81, kc: 0x40000051 }],
  [2119, { sc: 80, kc: 0x4000004c }], [2120, { sc: 79, kc: 0x4000004f }],
]);

function exists(p: string): boolean {
  try {
    return fs.accessSync(p);
  } catch (e) {
    return false;
  }
}

@Entry
@Component
struct Index {
  // SURFACE 才有 surfaceId（getXComponentSurfaceId 只对 SURFACE/TEXTURE 有效）；
  // 核心侧要走 OH_NativeWindow_CreateNativeWindowFromSurfaceId，所以必须是 SURFACE。
  @State directMode: boolean = false;
  @State showHelp: boolean = false;
  private xc: XComponentController = new XComponentController();
  private ctx: common.UIAbilityContext | null = null;
  private saveDir: string = '';

  @State private playing: boolean = false;
  @State private needPick: boolean = true;
  @State private busy: boolean = false;
  @State private status: string = '请选择游戏文件夹（含 exefs/ 与 romfs/ 的那个目录）';
  @State private gameDir: string = '';
  @State private cfgDir: string = '';
  @State private startError: string = '';
  private cloudAsking: boolean = false;  // 云存档提示框是否已弹出（防叠框）
  private cloudUploading: boolean = false;  // 自动上传进行中（安卓 CloudSavePrompt.uploading）
  private imeShown: boolean = false;     // 系统输入法是否已 attach（游戏内输入框）
  private cloudPendingPath: string = '';   // 后台期间积压的云存档询问（回前台再弹）
  private cloudPendingEmail: string = '';
  private cloudPendingPassword: string = '';

  private gameUri: string = '';
  private cfgUri: string = '';
  private startedSid: string = '';
  private compW: number = 0; // XComponent 的 vp 尺寸，触摸归一到 0..1 用
  private compH: number = 0;
  private cloudTimer: number = -1;
  // LTPO 期望帧率上报（手册 P2）：只 setExpectedFrameRateRange + start，绝不 on('frame')——
  // 帧回调会让 ArkTS 主线程每帧被唤醒，反而增耗。游戏自己限帧，这里只告诉屏幕别空跑 120Hz。
  private rateSync: displaySync.DisplaySync | undefined = undefined;
  // 旋转/全屏动画会连续触发 onAreaChange，没防抖就反复重建 swapchain（手册 P10：实测 300+ 掉帧峰值）
  private resizeTimer: number = -1;
  @StorageProp('pollsCtl') @Watch('onPollsCtl') pollsCtl: number = 0;

  aboutToAppear(): void {
    const c = this.getUIContext().getHostContext() as common.UIAbilityContext;
    this.ctx = c;
    this.cfgDir = c.filesDir + '/home'; // 默认沙箱；玩家在启动器选了真实文件夹后 cfgDir 换成 FileUri.path 直读
    this.offerCrashLog(c);
    this.bootstrap();
    this.pollCloud();
    // 前后台跟随：EntryAbility 的 onForeground/onBackground 对 pollsCtl 做 ++，
    // @StorageProp 让页面在值变化时走 applyPollsActive（1=前台，偶数/0=后台，取自 inForeground）。
    AppStorage.setOrCreate<boolean>('inForeground', true);
    AppStorage.setOrCreate<number>('pollsCtl', 0);
  }

  aboutToDisappear(): void {
    // 只是切后台/弹系统窗时不要停：Android 的 SDL Activity 在这些情况下只 pause。真正退出走返回键。
  }

  // 设置面板的 MHGU CLOUD 行由 native 置标志；取到存档路径后进入独立云面板页。
  private reportFrameRate(): void {
    // 上报当前有效帧率上限：功耗档位（power_tier.c）会动态压它（闲置 30fps），native 变档时会
    // 经 setPowerTierNotify 唤醒这里重报；ini 读不到时退回档位查询，再退回 60。
    let fps = 60;
    try {
      const tier: number = mhgu.getPowerTier();
      const v = parseInt(mhgu.iniGet('Performance', 'FPS'));
      fps = v >= 30 && v <= 240 ? v : 60;
      if (tier >= 30 && tier < fps) fps = tier;
    } catch (e) { try { fps = mhgu.getPowerTier(); } catch (e2) { fps = 60; } }
    // displaySync 的范围不能超过屏幕刷新率：ini 的 FPS 可以是 240（游戏自己不限屏），上报 240 在 120Hz
    // 屏上抛 401（Parameter error），曾在 beginPlay 里炸断存档目录设置——这里夹到 120 并整体 try 住。
    if (fps > 120) fps = 120;
    const mn = fps >= 60 ? 45 : (fps >= 30 ? 24 : 30);
    try {
      if (this.rateSync === undefined) this.rateSync = displaySync.create();
      this.rateSync.setExpectedFrameRateRange({ min: mn, expected: fps, max: fps });
      this.rateSync.start();   // 只 start：手册实测无帧回调也能生效
    } catch (e) { /* 超出面板范围等：跳过本次上报，下次变档再试 */ }
  }

  private stopFrameRate(): void {
    if (this.rateSync === undefined) return;
    try { this.rateSync.stop(); } catch (e) { /* already stopped */ }
    this.rateSync = undefined;
  }

  private onPollsCtl(): void {
    const fg: boolean = AppStorage.get<boolean>('inForeground') !== false;
    this.applyPollsActive(fg ? 1 : 0);
  }

  // 前后台切换时跟随（AppStorage 由 EntryAbility 的 onForeground/onBackground 维护）。
  // 手册 P5：切后台停 idle 轮询（请求兜底/热/错误），帧率上报一并撤；联机保活在 native 侧不受影响。
  private pollsActive: number = 1;
  private applyPollsActive(on: number): void {
    if (on === this.pollsActive) return;
    this.pollsActive = on;
    if (on !== 0) {
      this.reportFrameRate();
      this.pollCloud();                       // 重建兜底定时器
      if (this.playing) {
        this.errTimer = setInterval(() => this.pollError(), 1500);
        this.startThermalPoll();
      }
    } else {
      this.stopFrameRate();
      if (this.cloudTimer >= 0) { clearInterval(this.cloudTimer); this.cloudTimer = -1; }
      if (this.errTimer >= 0) { clearInterval(this.errTimer); this.errTimer = -1; }
      this.stopThermalPoll();
    }
  }

  private thermalTimer: number = -1;
  private stopThermalPoll(): void {
    if (this.thermalTimer >= 0) { clearInterval(this.thermalTimer); this.thermalTimer = -1; }
  }

  // 手册 P3：native 请求到达时主动唤醒（mhgu.setWakeup），不再 500ms 常驻轮询。
  // 低频兜底定时器仍保留：老 core 没有 wakeup 钩子时它就是唯一的取请求通道（200ms，比原来省一半唤醒；
  // 新 core 下每次真实请求都会先收到即时唤醒，这个定时器绝大多数时候是空转兜底）。
  private drainCloud(): void {
    try {
        const path: string = mhgu.takeCloudRequest();
        hilog.info(DOMAIN, TAG, 'drainCloud: path=%{public}s saveDir=%{public}s', path, this.saveDir);
        if (path.length > 0) {
          router.pushUrl({ url: 'pages/Cloud', params: { system: path, saveDir: this.saveDir } })
            .then(() => { hilog.info(DOMAIN, TAG, 'pushUrl Cloud ok'); })
            .catch((e: BusinessError) => { hilog.error(DOMAIN, TAG, 'pushUrl Cloud fail: %{public}s', JSON.stringify(e)); });
        }
        // 设置面板的导入/导出/文件夹选择请求（Android ImportActivity 对应物）
        const raw: string = mhgu.takeUiRequest();
        const req = parseUiRequest(raw);
        if (req !== null && this.ctx !== null) {
          if (req.what === 22) {
            // 游戏内输入框（角色命名/聊天）要弹系统输入法：native 的 C API Attach 缺 UI 焦点，
            // 由 ArkTS 在 UI 线程 attach，输入内容经 mhgu.imeInput 回送 native。
            this.setIme(req.running);
            try { mhgu.finishUiRequest(1); } catch (e) { /* ignore */ }
            return;
          }
          if (req.what === 20) {
            // 存档完成（runtime/services/fs.c）：问玩家要不要传一份云存档（安卓 CloudSavePrompt 的对应物）
            this.offerCloudSave(req.from);
            try { mhgu.finishUiRequest(1); } catch (e) { /* ignore */ }
            return;
          }
          if (req.what === 99) {
            // 设置面板的「重启」：runtime 通过 UI 请求通道请外壳重启应用（安卓是 RestartActivity）
            this.restartApp();
            try { mhgu.finishUiRequest(1); } catch (e) { /* ignore */ }
            return;
          }
          const sandboxHome: string = this.ctx.filesDir + '/home';
          const realHome: string = (this.directMode && this.cfgDir.length > 0 && !this.cfgDir.startsWith(sandboxHome))
            ? this.cfgDir : sandboxHome;
          const realSaveDir: string = this.saveDir.length > 0 ? this.saveDir : realHome + '/Saves';
          executeUiRequest(req, this.ctx, realHome,
            (text: string) => { this.status = text; }, realSaveDir).then((r) => {
            this.status = r.status;
            try { mhgu.finishUiRequest(r.result); } catch (e) { /* ignore */ }
          });
        }
    } catch (e) { /* core 还没起来时忽略，下一轮继续轮询 */ }
  }

  private pollCloud(): void {
    if (this.cloudTimer >= 0 || this.cloudPushed) return;
    // native 有推送钩子（新 core）：请求一到就调 drainCloud，不再需要定时器。老 core 返回 false，
    // 退回 200ms 兜底定时器——那是有钩子之前唯一能取到请求的通道。
    let pushed = false;
    try { pushed = mhgu.setWakeup(() => { this.drainCloud(); }); } catch (e) { /* 老 core 没有这个入口 */ }
    if (pushed) { this.cloudPushed = true; return; }
    this.cloudTimer = setInterval(() => { this.drainCloud(); }, 200);
  }
  private cloudPushed: boolean = false;

// 每 1 秒把设备统计推给 native（手册 P 系）：温度/thermal（HUD 温度显示）+ 电池电压/电流/充电状态
// （功耗监控，ShowPower 设置）。电量计本身约 1s 更新，采再快也不会更实时。后台停（applyPollsActive）。
// 这两个设置都关着时整条轮询不跑：没有人会读这些数，每秒三次系统调用白花（改设置后重进游戏生效）。
private needsDeviceStats(): boolean {
  try {
    const t: string = mhgu.iniGet('Performance', 'ShowTemperature').trim();
    if (t.length > 0 && t !== 'Off') return true;
    const p: string = mhgu.iniGet('Performance', 'ShowPower').trim();
    return p.length > 0 && p !== 'Off';
  } catch (e) { return true; }   // 读不到就照旧轮询，宁可多花也别让 HUD 空着
}

private startThermalPoll(): void {
  this.stopThermalPoll();
  if (!this.needsDeviceStats()) return;
  const tick = (): void => {
    try {
      const t: number = batteryInfo.batteryTemperature;   // 0.1 °C
      let level: number = -1;
      try { level = thermal.getLevel() as number; } catch (e) { /* 部分设备没有 thermal */ }
      mhgu.thermal(t, level);
      try {
        const uv: number = batteryInfo.voltage;           // µV
        const ma: number = batteryInfo.nowCurrent;        // mA（充电为正）
        const st: number = batteryInfo.chargingStatus as number;  // 0未知/1充电/2放电/3充满，直接透传
        mhgu.setDeviceStats(uv, ma, st);
      } catch (e) { /* 模拟器/老镜像没有电压电流字段：native 侧按丢样处理 */ }
    } catch (e) { /* 读不到就保持 native 侧的 INT_MIN（不显示） */ }
  };
  tick();
  this.thermalTimer = setInterval(tick, 1000);
}

  // 游戏内输入框要弹/收系统输入法（native C API Attach 在这台设备上因缺 UI 焦点返回 NULL_POINTER，
  // 只能由 ArkTS 在 UI 线程 attach）。回调把输入的文字/退格/回车送到 native 的 SDL 事件队列。
  private setIme(show: boolean): void {
    if (show === this.imeShown) return;
    const ctrl = inputMethod.getInputMethodController();
    try {
      if (show) {
        const attr: inputMethod.InputAttribute = {
          textInputType: inputMethod.TextInputType.TEXT,
          enterKeyType: inputMethod.EnterKeyType.DONE,
        };
        const cfg: inputMethod.TextConfig = { inputAttribute: attr };
        // attach first: registering the editor callbacks before the client is attached throws 12800009 (DETACHED).
        ctrl.attach(true, cfg).then((): void => {
          this.imeShown = true;
          ctrl.on('insertText', (text: string): void => { mhgu.imeInput(text, 0); });
          ctrl.on('deleteLeft', (_len: number): void => { mhgu.imeInput('', 1); });
          ctrl.on('deleteRight', (_len: number): void => { mhgu.imeInput('', 1); });
        }).catch((e: Object): void => {
        });
      } else {
        ctrl.stopInputSession().catch((): void => { /* ignore */ });
        this.imeShown = false;
      }
    } catch (e) {
    }
  }

  // 云存档账号的 preferences（与 Cloud.ets 同一份）
  private static readonly CLOUD_STORE: string = 'relink-cloud';

  // 存档完成后的云存档提示（安卓 CloudSavePrompt 的对应物）。没配过账号就完全不打扰——同安卓
  // CloudAccount.authenticated()==null 时直接 return。
  private async offerCloudSave(systemPath: string): Promise<void> {
    const c = this.ctx;
    if (c === null) return;
    let email: string = '';
    let password: string = '';
    try {
      const store: preferences.Preferences = preferences.getPreferencesSync(c, { name: Index.CLOUD_STORE });
      email = String(store.getSync('user', ''));
      const dec: DecryptResult = await decryptSecretEx(String(store.getSync('app_password', '')));
      password = dec.ok ? dec.value : '';
    } catch (e) {
      return;  // 读不到账号就当没配置
    }
    if (email.length === 0 || password.length === 0) return;
    // 同安卓 CloudSavePrompt 的 resumed 门控：在后台时弹框没人看得见，先记下来，回前台再弹
    if (AppStorage.get<boolean>('inForeground') === false) {
      this.cloudPendingPath = systemPath;
      this.cloudPendingEmail = email;
      this.cloudPendingPassword = password;
      return;
    }
    if (this.cloudAsking || this.cloudUploading) return;  // 已经在问/上传中，别叠框
    this.cloudAsking = true;
    AlertDialog.show({
      title: '云存档',
      message: '游戏保存完成，是否保存一份云存档？',
      autoCancel: true,
      cancel: () => { this.cloudAsking = false; },
      buttons: [
        { value: '否', action: () => { this.cloudAsking = false; } },
        { value: '是', fontColor: '#D4A94A', action: () => { this.doCloudUpload(systemPath, email, password); } },
      ],
    });
  }

  // 与 Android CloudSavePrompt.upload 相同：native 快照（cloud_save_mu + fs_writing 保护下读取活存档），
  // 正在保存时返回空，重试 10 次 × 200ms；不再由 ArkTS 直接读活文件（提示弹出期间游戏可能正在保存）。
  private async takeCloudSnapshot(): Promise<Uint8Array> {
    for (let attempt: number = 0; attempt < 10; attempt++) {
      const ab: ArrayBuffer = mhgu.cloudSnapshot();
      if (ab.byteLength > 0) return new Uint8Array(ab);
      await new Promise<void>((resolve: () => void) => {
        setTimeout(() => { resolve(); }, 200);
      });
    }
    throw new Error('save busy');
  }

  private doCloudUpload(systemPath: string, email: string, password: string): void {
    if (this.cloudUploading) return;
    this.cloudUploading = true;
    this.status = '正在上传云存档…';
    const client = new WebDavClient(email, password);
    this.takeCloudSnapshot().then((data: Uint8Array) => {
      return uploadSnapshot(client, data, snapshotName());
    }).then((name: string) => {
      this.cloudUploading = false;
      this.cloudAsking = false;
      this.status = '云存档已上传：' + name;
    }).catch((e: Object) => {
      this.cloudUploading = false;
      this.cloudAsking = false;
      // 上传失败不能影响本地存档（本地已经在盘上了），只是提示重试
      this.status = '云存档上传失败，本地存档已保存，可到云存档页面重试';
      hilog.warn(DOMAIN, TAG, 'cloud upload failed: %{public}s', this.err(e));
    });
  }

  // 重启整个应用（安卓 RestartActivity 等价物）：UIAbilityContext.restartApp 由系统重拉进程
  private restartApp(): void {
    const c = this.ctx;
    if (c === null) return;
    try {
      // 不 halt 游戏（面板的「保存并重启」在 native 侧已保存），直接 restartApp：
      // 先 halt 会破坏运行状态导致 restartApp 被拒（表现为只退出不重启）。
      {
        // 重启自身：launchMode 是 standard（module.json5 未配），先让系统新建一个本 ability 的实例，
        // 500ms 后结束当前实例 —— 得到真正的重启。UIAbilityContext.restartApp() 在部分系统版本上
        // 会被拒绝（实测表现为游戏停止后应用直接退出，不再拉起）。
        const want: Want = {
          bundleName: c.abilityInfo.bundleName,
          abilityName: c.abilityInfo.name,
        };
        c.restartApp(want).then(() => {
        }).catch((e: Object) => {
          this.status = '重启失败，请手动退出再打开';
        });
      }
    } catch (e) {
      hilog.error(DOMAIN, TAG, 'restartApp failed: %{public}s', this.err(e));
      this.status = '重启失败，请手动退出再打开';
    }
  }

  onPageShow(): void {
    // 从 Cloud 页返回后恢复轮询；appEvent 由 EntryAbility 的前后台回调负责。
    this.pollCloud();
    this.flushCloudPending();
  }

  // 回到前台时，把后台期间积压的「是否上传云存档」问一次
  private flushCloudPending(): void {
    if (this.cloudPendingPath.length === 0) return;
    if (this.cloudAsking) return;
    const path: string = this.cloudPendingPath;
    const email: string = this.cloudPendingEmail;
    const password: string = this.cloudPendingPassword;
    this.cloudPendingPath = '';
    this.cloudPendingEmail = '';
    this.cloudPendingPassword = '';
    if (email.length === 0 || password.length === 0) return;
    this.cloudAsking = true;
    AlertDialog.show({
      title: '云存档',
      message: '游戏保存完成，是否保存一份云存档？',
      autoCancel: true,
      cancel: () => { this.cloudAsking = false; },
      buttons: [
        { value: '否', action: () => { this.cloudAsking = false; } },
        { value: '是', fontColor: '#D4A94A', action: () => { this.doCloudUpload(path, email, password); } },
      ],
    });
  }

  onPageHide(): void {
    if (this.cloudTimer >= 0) { clearInterval(this.cloudTimer); this.cloudTimer = -1; }
  }

  onBackPress(): boolean {
    // Android 的返回键：游戏里 = Escape（关设置面板/取消）。不在游戏页时才交回系统退出。
    if (this.playing) {
      try { mhgu.key(41, 27, 1); mhgu.key(41, 27, 0); } catch (e) { /* ignore */ }
      return true;
    }
    this.halt('backPress');
    return false;
  }

  // 停掉 runtime 并回到启动器。playing 必须跟着复位，否则游戏页再也退不出去（黑屏卡死）。
  private halt(why: string): void {
    if (this.errTimer >= 0) { clearInterval(this.errTimer); this.errTimer = -1; }
    this.startedSid = '';
    this.playing = false;
    try {
      mhgu.stop();
    } catch (e) {
      hilog.warn(DOMAIN, TAG, 'mhgu.stop failed: %{public}s', JSON.stringify(e));
    }
  }

  private err(e: Object | string | number): string {
    try {
      return JSON.stringify(e);
    } catch (e2) {
      return '' + e;
    }
  }

  /* ---------- 启动恢复：上次的授权还在就直接进游戏页 ---------- */

  // 上次运行被 runtime 的崩溃处理标记过（home/last-run-crashed，android_mark_crash 的 OHOS 版）：提示并可分享日志。
  // Android 上是 LogActivity 的「Share log」；OHOS 这边没有系统分享实现可用，复制到剪贴板也能发给别人。
  private offerCrashLog(c: common.UIAbilityContext): void {
    const marker = c.filesDir + '/home/last-run-crashed';
    try { if (!fs.accessSync(marker)) return; } catch (e) { return; }
    try { fs.unlinkSync(marker); } catch (e) { /* ignore */ }
    let log = '';
    for (const name of ['mhgu_stderr.log', 'log.txt', 'mhgu_stderr.log']) {
      try {
        const p = name === 'log.txt' ? (c.filesDir + '/home/log.txt') : (c.filesDir + '/' + name);
        const txt: string = fs.readTextSync(p);
        log += '== ' + name + ' ==\n' + txt.slice(-3000) + '\n';
      } catch (e) { /* next */ }
    }
    // 同安卓 LogActivity：把这一次的日志另存为 crash-log.txt（下一次启动不会再被覆盖），再让玩家决定怎么给出去
    const crashPath = c.filesDir + '/home/crash-log.txt';
    try {
      const f = fs.openSync(crashPath, fs.OpenMode.CREATE | fs.OpenMode.WRITE_ONLY | fs.OpenMode.TRUNC);
      fs.writeSync(f.fd, log);
      fs.closeSync(f);
    } catch (e) { /* ignore */ }
    AlertDialog.show({
      title: '上次运行异常退出',
      message: '这次的日志已另存为 crash-log.txt。\n\n「导出」可选一个文件夹把日志保存出去，再发给作者；\n「复制」把日志尾部放进剪贴板。',
      buttons: [
        { value: '取消', action: () => {} },
        { value: '复制', action: () => { this.copyText('MHGU' + 'XX-Relink crash log\n' + log); } },
        { value: '导出', fontColor: '#D4A94A', action: () => { this.exportLog(crashPath); } },
      ],
    });
  }

  // 当前或上一次运行的日志（安卓 Share log 分享的同一个文件）
  private latestLogPath(): string {
    const c = this.ctx;
    if (c === null) return '';
    const cands: string[] = [];
    if (this.cfgDir.length > 0) cands.push(this.cfgDir + '/log.txt');  // (the runtime's log: settings folder first)
    cands.push(c.filesDir + '/home/log.txt', c.filesDir + '/mhgu_stderr.log', c.filesDir + '/home/crash-log.txt');
    for (const p of cands) { try { if (fs.accessSync(p)) return p; } catch (e) { /* next */ } }
    return cands[0];
  }

  private copyText(text: string): void {
    try {
      const data = pasteboard.createData(pasteboard.MIMETYPE_TEXT_PLAIN, text);
      pasteboard.getSystemPasteboard().setData(data)
        .then(() => { this.status = '已复制到剪贴板'; })
        .catch((e: Object) => { this.status = '复制失败'; });
    } catch (e) { this.status = '复制失败'; }
  }

  // 把文件另存到玩家选的文件夹（安卓「分享日志」的等价物：鸿蒙没装 ShareKit 时这是最直接的给法）
  private async exportLog(path: string): Promise<void> {
    const c = this.ctx;
    if (c === null) return;
    try {
      const opt = new picker.DocumentSaveOptions();
      opt.newFileNames = ['crash-log.txt'];
      const uris = await new picker.DocumentViewPicker(c).save(opt);
      if (uris.length === 0) { this.status = '已取消导出日志'; return; }
      const dst = new fileUri.FileUri(uris[0]).path;
      const src = fs.openSync(path, fs.OpenMode.READ_ONLY);
      const out = fs.openSync(dst, fs.OpenMode.CREATE | fs.OpenMode.WRITE_ONLY | fs.OpenMode.TRUNC);
      try {
        const buf = new ArrayBuffer(1 << 16);
        for (;;) {
          const n = fs.readSync(src.fd, buf);
          if (n <= 0) break;
          fs.writeSync(out.fd, buf, { length: n });
        }
      } finally { fs.closeSync(src.fd); fs.closeSync(out.fd); }
      this.status = '日志已导出：' + dst;
    } catch (e) {
      this.status = '导出失败: ' + this.err(e);
    }
  }

  private async bootstrap(): Promise<void> {
    const ctx = this.ctx;
    if (ctx === null) return;
    try {
      const pref = await preferences.getPreferences(ctx, PREF_STORE);
      const gDir = await pref.get(K_GAME_DIR, '') as string;
      const gUri = await pref.get(K_GAME_URI, '') as string;
      const cDir = await pref.get(K_CFG_DIR, '') as string;
      const cUri = await pref.get(K_CFG_URI, '') as string;
      if (cDir.length > 0) this.cfgDir = cDir;
      this.directMode = String(await pref.get(K_DIRECT, '0')) === '1';
      if (gDir.length > 0) this.gameDir = gDir;
      // 恢复配置目录授权：activate 可能被系统拒（Operation not permitted），但只要 persist 授权还在就继续直读，
      // 最终以写探针为准（fileprobe 实证：activate 失败但 native 能读写）。
      if (cUri.length > 0) {
        this.cfgUri = cUri;
        await this.armGrant(cUri, true);
      }
      if (cDir.length > 0 && !this.directMode && !cDir.startsWith(ctx.filesDir)) {
        let writable: boolean = false;
        try {
          const t: string = cDir + '/.ohos_write_probe';
          const f: fs.File = fs.openSync(t, fs.OpenMode.CREATE | fs.OpenMode.READ_WRITE | fs.OpenMode.TRUNC);
          fs.writeSync(f.fd, 'ok'); fs.closeSync(f.fd); fs.unlinkSync(t);
          writable = true;
        } catch (e) { /* ignore */ }
        if (writable) {
          this.directMode = true;
          await this.savePref([K_DIRECT, '1']);
        } else {
          AlertDialog.show({
            title: '配置文件夹不可写',
            message: '上次选的目录「' + cDir + '」不能写入，存档和配置存在应用沙箱里（卸载会丢）。\n\n建议到手机「下载」目录新建英文文件夹（如 MHGU），再到启动器点「选择配置文件夹」重新选它。',
            confirm: { value: '知道了', action: () => {} },
          });
        }
      }
      if (gUri.length === 0) {
        return;
      }
      this.gameUri = gUri;
      // persist 的授权只证明「曾经授权过」，重装/清理会丢；只有 check 说还在才能直进。
      const alive = await this.grantAlive(gUri);
      if (!alive) {
        this.needPick = true;
        this.status = '授权已失效，请重新选择游戏文件夹';
        return;
      }
      this.ensureFilePerm();  // 恢复路径也要申请：重装后这条权限会被收回
      // 不自动进游戏：停在启动器，玩家可重新选文件夹，点「进入游戏」再开始。
      this.needPick = false;   // (路径已恢复并可用：进入游戏按钮可点)
      this.status = '已恢复上次设置，可重新选择文件夹后点「进入游戏」';
    } catch (e) {
      hilog.error(DOMAIN, TAG, 'restore failed: %{public}s', this.err(e));
    }
  }

  /* ---------- 权限：persist 一次 + 每次启动 activate ---------- */

  private mode(write: boolean): number {
    return write
      ? (fileShare.OperationMode.READ_MODE | fileShare.OperationMode.WRITE_MODE)
      : fileShare.OperationMode.READ_MODE;
  }

  private async armGrant(uri: string, write: boolean): Promise<boolean> {
    const pol: fileShare.PolicyInfo[] = [{ uri: uri, operationMode: this.mode(write) }];
    try {
      await fileShare.activatePermission(pol);
      return true;
    } catch (e) {
      // 这版系统（HarmonyOS 6）上 activatePermission 会抛 Operation not permitted，但 persist 授权仍在，
      // native POSIX open 照样能读；不要因此放弃直读，交给后面的写探针去判定真实可用性。
      try {
        const st = await fileShare.checkPersistentPermission(pol) as boolean[];
        return st.length > 0 && st[0];
      } catch (e2) {
        return false;
      }
    }
  }

  private async grantAlive(uri: string): Promise<boolean> {
    if (uri.length === 0) return false;
    const pol: fileShare.PolicyInfo[] = [{ uri: uri, operationMode: this.mode(false) }];
    try {
      const st = await fileShare.checkPersistentPermission(pol) as boolean[];
      if (st.length === 0 || !st[0]) return await this.probeGameDir(uri);
      await this.armGrant(uri, false); // 本进程内还得再 activate 一次才能 open
      return true;
    } catch (e) {
      return await this.probeGameDir(uri);
    }
  }

  // 模拟器/2in1 的 fileShare 可能不受理只读 persist（activate 只活本次会话），checkPersistentPermission
  // 因此恒假；但 picker 选完真实 POSIX 路径读写是通的。授权检查的最终目的就是 fopen 不断 EPERM，
  // 所以兜底直接探测真实路径：能读到 exefs/main 就放行（armGrant 尽力而为）。
  private async probeGameDir(uri: string): Promise<boolean> {
    try {
      const dir = new fileUri.FileUri(uri).path;
      fs.accessSync(dir + '/exefs/main');
      try { await this.armGrant(uri, false); } catch (e1) { }
      hilog.warn(DOMAIN, TAG, 'grant check failed, posix probe ok: %{public}s', dir);
      return true;
    } catch (e) {
      return false;
    }
  }

  private async persistGrant(uri: string, write: boolean): Promise<void> {
    const pol: fileShare.PolicyInfo[] = [{ uri: uri, operationMode: this.mode(write) }];
    try {
      await fileShare.persistPermission(pol);
      await fileShare.activatePermission(pol);
    } catch (e) {
      // 有的设备 persist 会 EPERM（需 READ_MODE|WRITE_MODE 组合），activate 仍可能成功
      await this.armGrant(uri, write);
    }
  }

  private async savePref(kv: string[]): Promise<void> {
    const ctx = this.ctx;
    if (ctx === null) return;
    try {
      const pref = await preferences.getPreferences(ctx, PREF_STORE);
      for (let i = 0; i + 1 < kv.length; i += 2) {
        await pref.put(kv[i], kv[i + 1]);
      }
      await pref.flush();
    } catch (e) {
    }
  }

  /* ---------- 选择目录 ---------- */

  private checkGameDir(dir: string): string {
    const miss: string[] = [];
    if (!exists(dir + '/exefs/main')) miss.push('缺 exefs/main');
    if (!exists(dir + '/romfs') && !exists(dir + '/romfs.bin')) miss.push('缺 romfs');
    return miss.join('、');
  }

  private async pick(dirKind: boolean): Promise<void> {
    const ctx = this.ctx;
    if (ctx === null || this.busy) return;
    this.busy = true;
    try {
      const opt = new picker.DocumentSelectOptions();
      opt.maxSelectNumber = 1;
      opt.selectMode = picker.DocumentSelectMode.FOLDER;
      const uris = await new picker.DocumentViewPicker(ctx).select(opt);
      if (uris.length === 0) {
        this.status = '已取消';
        return;
      }
      const uri = uris[0];
      // picker 给的是 URI，原生按 POSIX 路径 open，所以要映射出真实路径
      let mapped = '';
      try {
        mapped = new fileUri.FileUri(uri).path;
      } catch (e0) {
      }
      if (mapped.length === 0) {
        this.status = '无法解析所选文件夹的真实路径';
        return;
      }
      if (dirKind) {
        this.gameUri = uri;
        this.gameDir = mapped;
        await this.persistGrant(uri, false); // 只读：游戏文件不该被写
        const miss = this.checkGameDir(mapped);
        this.needPick = miss.length > 0;   // 缺 exefs/main 或 romfs 时不放行（primary 只复核授权，不复核目录）
        this.status = miss.length > 0
          ? '游戏文件夹: ' + mapped + '（' + miss + '，请选含 exefs/ 与 romfs/ 的目录）'
          : '游戏文件夹: ' + mapped;
        await this.savePref([K_GAME_DIR, mapped, K_GAME_URI, uri]);
      } else {
        this.cfgUri = uri;
        this.cfgDir = mapped;
        await this.persistGrant(uri, true); // 读 + 写：存档与配置要落在里面
        // 探测 native 能否按真实路径写：ArkTS 用同一 fileIo 写探针（其底层就是 POSIX open），能写才开直读。
        let canWrite: boolean = false;
        try {
          const t: string = mapped + '/.ohos_write_probe';
          const f: fs.File = fs.openSync(t, fs.OpenMode.CREATE | fs.OpenMode.READ_WRITE | fs.OpenMode.TRUNC);
          fs.writeSync(f.fd, 'ok');
          fs.closeSync(f.fd);
          fs.unlinkSync(t);
          canWrite = true;
        } catch (e) { /* ignore */ }
        this.directMode = canWrite;
        if (canWrite) {
          this.status = '配置文件夹: ' + mapped + '（直读，配置/存档直接落此目录）';
        } else {
          // 虚拟路径 / 只读：明确告诉用户为什么，并引导到「下载」下新建英文文件夹重选。
          this.status = '配置文件夹不可写: ' + mapped + '（配置/存档暂存沙箱，请按提示重选）';
          AlertDialog.show({
            title: '这个文件夹不能写',
            message: '所选目录是系统的虚拟/只读位置，游戏无法把存档和配置写进去（会存在应用沙箱里，换机或卸载会丢）。\n\n请到手机「下载」目录里新建一个英文名的文件夹（例如 MHGU 或 GameSaves），然后回来重新选它作为配置文件夹。\n\n路径里不要有中文、空格或特殊符号。',
            confirm: {
              value: '重新选择',
              action: () => { this.pick(false); },
            },
            cancel: () => {},
          });
        }
        await this.savePref([K_CFG_DIR, mapped, K_CFG_URI, uri, K_DIRECT, canWrite ? '1' : '0']);
      }
    } catch (e) {
      this.status = (dirKind ? '选择游戏文件夹失败: ' : '选择配置文件夹失败: ') + this.err(e);
      hilog.error(DOMAIN, TAG, 'pick failed: %{public}s', this.err(e));
    } finally {
      this.busy = false;
    }
  }

  /* ---------- 开始游戏：setHome / setEnv 先落地，surface 就绪再 start ---------- */

  private beginPlay(): void {
    if (this.playing) return;   // 防重入：restore 与 primary 都可能调到，重复 applyPending 会误判
    this.startError = '';
    this.playing = true;
    this.status = '游戏目录: ' + this.gameDir;
    try {
      const ctx = this.ctx;
      if (ctx) mhgu.setEnv('MHGU_APP_HOME', ctx.filesDir);  // native 的 stderr 日志固定落在沙箱 files

      // 直读：配置/存档直接落玩家选的真实文件夹（FileUri.path，非虚拟路径），和 Android 的直读模式一致。
      // picker 已对该 URI 做 READ|WRITE persist+activate，native 的 POSIX open 走真实路径可直接读写。
      // 不再把存档/配置镜像进沙箱，改 ini / 存档后玩家用文件管理器就能直接看到。
      const sandbox: string = ctx !== null ? ctx.filesDir + '/home' : this.cfgDir;
      const home = (this.directMode && this.cfgDir.length > 0 && !this.cfgDir.startsWith(sandbox))
        ? this.cfgDir : sandbox;
      this.ensureCjkFont(ctx, home);
      this.ensureTouchIcons(ctx, home);
      this.saveDir = this.saveDirFor(home);   // 云面板用（跟随真实大小写，安卓 CloudLayout 语义）
      // 云存档暂存应用（安卓 MHGUActivity.onCreate 的 CloudCore.applyPending）：
      // 游戏读存档之前先核验（slot 未变 / sha256 未被改写 / 无 .mhgu-commit），
      // 通过则先把当前存档备份到 MHGUCloud/backups，再替换 system 与 system_backup。
      // 被拒时不动存档，拒因写 pending/failed-*.txt，云面板「云存档恢复」可见。
      try {
        if (applyPending(home, this.saveDir + '/save_0')) {
        }
      } catch (e0) {
      }
      mhgu.setHome(home);
      mhgu.setEnv('MHGU_GAME_DIR', this.gameDir);
      this.errTimer = setInterval(() => this.pollError(), 1500);
      mhgu.setEnv('MHGU_SAVE_DIR', this.saveDir);   // 存档目录先落地：后面任何一步抛错都不许丢它
      this.startThermalPoll();
      try {
        this.reportFrameRate();   // LTPO 期望帧率（手册 P2）：ini 已加载，之后改设置重进游戏会重新上报
      } catch (e) { /* ini 的 FPS 超屏等情况：跳过上报，不影响启动 */ }
      try {
        mhgu.setPowerTierNotify(() => { this.reportFrameRate(); });  // 功耗档位变化 → 同步上报
      } catch (e) { /* 老 core 没有这个入口 */ }
      hilog.info(DOMAIN, TAG, 'direct home=%{public}s game=%{public}s', home, this.gameDir);
    } catch (e) {
      this.startError = '设置启动参数失败: ' + this.err(e);
      hilog.error(DOMAIN, TAG, 'setHome/setEnv failed: %{public}s', this.err(e));
    }
  }

  // 存档目录：runtime 的 fs 在 <MHGU_SAVE_DIR>/save_0 挂载存档。Android 默认是 <files>/save，
  // 旧版 Relink 的配置文件夹用 <cfg>/Saves；两种都认（有 save_0 的那个优先），玩家不用手动搬。


  // 设置面板的 ImGui 字体 mhguxx-relink-cjk.otf（Noto Sans CJK 子集）：HAP rawfile 里带一份，
  // 首次启动落到 MHGU_HOME（cwd）；runtime 的 release_font() 按这个相对名找它，中文/韩文不再是方框。
  private ensureCjkFont(ctx: common.UIAbilityContext | null, home: string): void {
    if (ctx === null) return;
    try {
      mkdirs(home);
      const dst = home + '/mhguxx-relink-cjk.otf';
      try { if (fs.accessSync(dst)) return; } catch (e) { /* copy below */ }
      const bytes: Uint8Array = ctx.resourceManager.getRawFileContentSync('mhguxx-relink-cjk.otf');
      const f = fs.openSync(dst, fs.OpenMode.CREATE | fs.OpenMode.READ_WRITE | fs.OpenMode.TRUNC);
      fs.writeSync(f.fd, bytes.buffer);
      fs.closeSync(f);
    } catch (e) {
    }
  }

  // 触控按键图标（3586 个 SVG，32 套样式）打包在 HAP rawfile/touch-icons 里，首次启动递归拷到
  // MHGU_HOME/touch-icons；runtime 的 touch_icon_root() 按相对名 "touch-icons" 从 cwd 读到它们。
  // 用 rawfileList 递归而不是打 zip：文件是纯 SVG 文本，rawfile 原生支持子目录，省掉 native 解压。
  private ensureTouchIcons(ctx: common.UIAbilityContext | null, home: string): void {
    if (ctx === null) return;
    const marker: string = home + '/touch-icons/white-official-01-bronze/b';
    try { if (fs.accessSync(marker)) return; } catch (e) { /* copy below */ }
    const copyTree = (rawDir: string, dstDir: string): void => {
      mkdirs(dstDir);
      let names: string[] = [];
      try { names = ctx.resourceManager.getRawFileListSync(rawDir); } catch (e) { return; }
      for (const name of names) {
        const rawPath: string = rawDir.length > 0 ? rawDir + '/' + name : name;
        const dstPath: string = dstDir + '/' + name;
        // 目录名无扩展名（white-official-01-bronze 等），文件都有 .svg/.md 或叫 LICENSE。
        // 用扩展名判断，避免对每个文件都调一次 getRawFileListSync（3586 次调用太慢）。
        const isFile: boolean = name.endsWith('.svg') || name.endsWith('.md') || name.endsWith('.txt')
          || name === 'LICENSE';
        if (!isFile) {
          copyTree(rawPath, dstPath);
        } else {
          try {
            const bytes: Uint8Array = ctx.resourceManager.getRawFileContentSync(rawPath);
            const f: fs.File = fs.openSync(dstPath, fs.OpenMode.CREATE | fs.OpenMode.READ_WRITE | fs.OpenMode.TRUNC);
            fs.writeSync(f.fd, bytes.buffer);
            fs.closeSync(f);
          } catch (e) {
          }
        }
      }
    };
    copyTree('touch-icons', home + '/touch-icons');
  }

  // 把所选配置文件夹里的存档（saves/ Saves/ save/ 或自身下的 save_0）导入沙箱 home/saves/save_0。
  private importSaves(src: string, home: string): void {
    try {
      const dst = home + '/saves/save_0';
      mkdirs(dst);
      const cands: string[] = [src + '/saves/save_0', src + '/Saves/save_0', src + '/save/save_0', src + '/save_0'];
      for (const c of cands) {
        try {
          const names: string[] = fs.listFileSync(c);
          let n = 0;
          for (const name of names) {
            const from = c + '/' + name, to = dst + '/' + name;
            try {
              if (fs.accessSync(to)) continue;
              fs.copyFileSync(from, to);
              n++;
            } catch (e) { /* skip one */ }
          }
          if (n > 0) break;
        } catch (e) { /* not there */ }
      }
    } catch (e) {
    }
  }

  private saveDirFor(cfg: string): string {
    // 用 listFileSync 读真实名字，不用 accessSync 猜大小写（大小写敏感 + URI 授权下 accessSync 不可靠）。
    try {
      const names: string[] = fs.listFileSync(cfg);
      for (const n of names) {
        if (n.toLowerCase() === 'saves' || n.toLowerCase() === 'save') {
          try {
            const subs: string[] = fs.listFileSync(cfg + '/' + n);
            if (subs.indexOf('save_0') >= 0) {
              return cfg + '/' + n;   // 真实大小写，例如 Saves
            }
          } catch (e) { /* keep looking */ }
        }
      }
      // 目录存在但没有 save_0：仍用它（首次启动会创建 save_0）
      for (const n of names) {
        if (n.toLowerCase() === 'saves' || n.toLowerCase() === 'save') {
          return cfg + '/' + n;
        }
      }
    } catch (e) {
    }
    try { fs.mkdirSync(cfg + '/Saves/save_0', true); } catch (e) { /* best effort */ }
    return cfg + '/Saves';
  }

  // native 的 plat_error_box -> files/last_error.txt（Android 上是 AlertDialog）；取走后弹对话框
  private errTimer: number = -1;
  private pollError(): void {
    try {
      const msg: string = mhgu.pullError();
      if (msg.length === 0) return;
      // native 走 plat_error_box 基本等于这次启动失败（同安卓：AlertDialog 之后回到启动前的界面）
      this.halt('error');
      AlertDialog.show({
        title: 'MHGUXX-Relink',
        message: msg,
        confirm: { value: '好', action: () => {} },
      });
    } catch (e) { /* ignore */ }
  }


  // picker 的 URI 授权不等于 native 的 POSIX 读写：这条 user_grant（Android「All files access」对应物）必须在
  // 前台用户手势里申请，系统才会弹窗。注意：值 0 = 已授予；2 = 未确定（未弹或拒弹）。
  @State filePerm: boolean = false;
  private async ensureFilePerm(force: boolean = false): Promise<boolean> {
    try {
      const ctx = this.ctx;
      if (ctx === null) return false;
      const at = abilityAccessCtrl.createAtManager();
      const perms: Permissions[] = ['ohos.permission.READ_WRITE_DOWNLOAD_DIRECTORY'];
      const tok = ctx.applicationInfo.accessTokenId;
      let granted: boolean = false;
      try { granted = at.checkAccessTokenSync(tok, perms[0]) === abilityAccessCtrl.GrantStatus.PERMISSION_GRANTED; } catch (e) {}
      if (!granted || force) {
        const r = await at.requestPermissionsFromUser(ctx, perms);
        granted = r.authResults.length > 0 && r.authResults[0] === 0;
        if (!granted) {
          // 这条权限在系统里是「受限/需引导」类：requestPermissionsFromUser 返回 2（未确定）不弹窗，要走设置引导弹窗
          try {
            const rs = await at.requestPermissionOnSetting(ctx, perms);
            granted = rs.length > 0 && rs[0] === abilityAccessCtrl.GrantStatus.PERMISSION_GRANTED;
          } catch (e2) {
          }
        }
      }
      this.filePerm = granted;
      return granted;
    } catch (e) {
      return false;
    }
  }

  private async primary(): Promise<void> {
    if (this.busy) return;
    if (this.needPick || this.gameDir.length === 0) {
      await this.pick(true);
      return;
    }
    // 进游戏前再核一次授权：进程重启或授权被清理后 fopen 会 EPERM，宁可在这里拦下
    if (!(await this.grantAlive(this.gameUri))) {
      this.needPick = true;
      this.status = '授权已失效，请重新选择游戏文件夹';
      return;
    }
    this.ensureFilePerm();
    this.beginPlay();
  }

  private onSurface(why: string): void {
    if (!this.playing || this.ctx === null) return;
    try {
      const sid = this.xc.getXComponentSurfaceId();
      if (sid.length === 0) return;
      if (sid === this.startedSid) return;
      const rect = this.xc.getXComponentSurfaceRect();
      const w = rect.surfaceWidth;
      const h = rect.surfaceHeight;
      if (w <= 0 || h <= 0) return;
      this.startedSid = sid;
      const rc: number = mhgu.start(sid, w, h);
      hilog.info(DOMAIN, TAG, 'start %{public}s sid=%{public}s %{public}dx%{public}d rc=%{public}d',
        why, sid, w, h, rc);
      if (rc !== 0) {
        this.startedSid = ''; // 核心还没装载好：允许下一次 areaChange 再试
        this.startError = '核心启动失败 rc=' + rc + '（libmhgucore.so 是否已随包投放？）';
      }
    } catch (e) {
      hilog.error(DOMAIN, TAG, 'start failed: %{public}s', this.err(e));
    }
  }

  /* 触摸转发：XComponent 上的触摸转成 runtime 的 SDL finger 事件。
     TouchType: Down=0/Move=1/Up=2/Cancel=3，而 NAPI 的 phase 约定是 0 down / 1 motion / 2 up / 3 canceled
     （两者只有 Up/Move 的位置互换），所以这里显式映射，不要直接传 e.type。
     Up 用 changedTouches —— 抬起的那一刻 e.touches 里可能已没有该触点，漏发会让虚拟按键卡住。 */
  private forwardTouch(e: TouchEvent): void {
    if (!this.playing) return;
    let phase: number = 2;
    if (e.type === TouchType.Down) phase = 0;
    else if (e.type === TouchType.Move) phase = 1;
    else if (e.type === TouchType.Cancel) phase = 3;
    const pts: TouchObject[] = phase === 2 ? e.changedTouches : e.touches;
    const w: number = this.compW > 0 ? this.compW : 1;
    const h: number = this.compH > 0 ? this.compH : 1;
    try {
      for (let i = 0; i < pts.length; i++) {
        const t = pts[i];
        let x: number = t.x / w;
        let y: number = t.y / h;
        x = x < 0 ? 0 : (x > 1 ? 1 : x);
        y = y < 0 ? 0 : (y > 1 ? 1 : y);
        mhgu.touch(phase, t.id, x, y);
      }
    } catch (e1) {
      hilog.warn(DOMAIN, TAG, 'touch forward failed: %{public}s', this.err(e1));
    }
  }

  /* 键鼠转发（2in1 的物理键盘与鼠标；手机上这些事件不会来）。x/y 归一化到组件，和触摸同一套坐标语义。 */
  private forwardKey(e: KeyEvent): boolean {
    if (!this.playing) return false;
    const k: SdlKey | undefined = KEYMAP.get(e.keyCode);
    if (k === undefined) return false;
    const down: number = e.type === KeyType.Down ? 1 : 0;
    try {
      mhgu.key(k.sc, k.kc, down);
      // 物理键盘打字：把按键产生的可打印字符也送给 native（游戏文本框/聊天读的是 SDL_TEXT_INPUT，
      // 软键盘那条路走 imeInput）。控制键与修饰键不送。
      if (down === 1) {
        const ch: string = e.keyText;
        if (ch.length > 0 && ch.charCodeAt(0) >= 0x20 && ch.charCodeAt(0) !== 0x7f) {
          mhgu.imeInput(ch, 0);
        }
      }
    } catch (e1) {
      hilog.warn(DOMAIN, TAG, 'key forward failed: %{public}s', this.err(e1));
    }
    return true;
  }

  private norm(e: MouseEvent): number[] {
    const w: number = this.compW > 0 ? this.compW : 1;
    const h: number = this.compH > 0 ? this.compH : 1;
    let x: number = e.x / w;
    let y: number = e.y / h;
    x = x < 0 ? 0 : (x > 1 ? 1 : x);
    y = y < 0 ? 0 : (y > 1 ? 1 : y);
    return [x, y];
  }

  private forwardMouse(e: MouseEvent): void {
    if (!this.playing) return;
    const p: number[] = this.norm(e);
    // MouseAction: Press=1 Release=2 Move=3；NAPI 约定 0 按下 / 1 抬起 / -1 只移动
    let action: number = -1;
    if (e.action === MouseAction.Press) action = 0;
    else if (e.action === MouseAction.Release) action = 1;
    // MouseButton: 左=1 右=2 中=4 -> 0/1/2
    let btn: number = 0;
    if (e.button === MouseButton.Right) btn = 1;
    else if (e.button === MouseButton.Middle) btn = 2;
    try {
      mhgu.mouse(action, btn, p[0], p[1]);
    } catch (e1) {
      hilog.warn(DOMAIN, TAG, 'mouse forward failed: %{public}s', this.err(e1));
    }
  }

  private forwardAxis(e: AxisEvent): void {
    if (!this.playing) return;
    // AxisAction 只有 BEGIN/UPDATE/END；滚动量在 verticalAxis，一格约 15~40，按 30 折算成 notch
    // API 26 的 AxisEvent 只给 action/坐标/scrollStep，没有竖向轴值：用 scrollStep（一格多少像素）当一格。
    // 滚动方向靠坐标变化也拿不到，因此固定发一格：设置面板与缩放都是"一步一档"，一格正好。
    const step: number = e.scrollStep !== undefined ? (e.scrollStep as number) : 0;
    if (e.action === AxisAction.END) return;  // 只在 BEGIN/UPDATE 发，避免一次滚动重复计数
    const notches: number = step > 0 ? 1 : 0;
    if (notches === 0) return;
    try {
      mhgu.wheel(notches);
    } catch (e1) {
      hilog.warn(DOMAIN, TAG, 'wheel forward failed: %{public}s', this.err(e1));
    }
  }

  private onArea(oldV: Area, newV: Area): void {
    try {
      const w = newV.width as number;
      const h = newV.height as number;
      if (w > 0) this.compW = w;
      if (h > 0) this.compH = h;
    } catch (e) { /* 尺寸拿不到就退回 1：坐标会被夹到边界，不至于崩 */ }
    // 120ms 防抖（手册 P10）：尺寸字段即时更新供触摸映射，swapchain 重建等动画收尾
    if (this.resizeTimer >= 0) clearTimeout(this.resizeTimer);
    this.resizeTimer = setTimeout(() => { this.resizeTimer = -1; this.onSurface('area'); }, 120);
  }

  private canEnter(): boolean {
    return this.gameDir.length > 0 && !this.needPick && !this.busy;
  }

  /* ---------- UI ---------- */

  @Builder
  Launcher() {
    Column({ space: 18 }) {
      Text('MHGUXX-Relink · 鸿蒙移植')
        .fontSize(26)
        .fontWeight(FontWeight.Bold)
        .fontColor('#F2F2F7')

      Text(this.status)
        .fontSize(13)
        .fontColor('#9A9AA3')
        .width('88%')
        .textAlign(TextAlign.Center)
        .maxLines(4)
        .textOverflow({ overflow: TextOverflow.Ellipsis })

      // 中文使用提示：对齐 Android 的三段说明（游戏文件夹 / 配置文件夹 / 导入），沿用当前深色卡片风格
      Column() {
        Row() {
          Text('使用说明（点开）').fontSize(13).fontColor('#D4A94A')
          Blank()
          Text(this.showHelp ? '收起' : '展开').fontSize(12).fontColor('#8A8A93')
        }
        .width('100%')
        .onClick(() => { this.showHelp = !this.showHelp; })
        if (this.showHelp) {
          Column({ space: 8 }) {
            Text('① 设置文件夹（配置文件夹）：应用把自己的文件（设置、存档、模组、金手指、截图、log.txt）保存在这里。建议到「下载」目录新建一个英文名文件夹（如 MHGU 或 GameSaves），不要带中文或空格。能写的真实文件夹会自动开启直读；虚拟或只读目录会退回应用沙箱并弹窗提醒。')
              .fontSize(12).fontColor('#C8CDD4').width('100%')
            Text('② 游戏文件夹：选一个包含 exefs 和 romfs 的文件夹（就是你自己的游戏文件，必须 1.4.0 版本）。游戏直接读这个文件夹，不复制进来。')
              .fontSize(12).fontColor('#C8CDD4').width('100%')
            Text('③ 导入游戏文件 / 存档：在启动器选好游戏文件夹即可直接玩；需要把游戏文件拷进应用目录时，用设置面板里的「导入游戏文件」，会显示扫描进度，可随时停止。')
              .fontSize(12).fontColor('#C8CDD4').width('100%')
            Text('④ 重装或换机后，重新选同一批文件夹即可继续；云存档在游戏内「设置 → 应用」的 Cloud saves 里。')
              .fontSize(12).fontColor('#8A8A93').width('100%')
          }
          .padding({ top: 8 })
        }
      }
      .width('88%')
      .padding(12)
      .backgroundColor('#1C1C22')
      .borderRadius(10)

      // 启动器布局：设置文件夹在上、游戏文件夹其次、进入游戏是主按钮
      Button('选择配置文件夹')
        .width('68%')
        .height(42)
        .fontSize(15)
        .backgroundColor('#2C2C33')
        .fontColor('#E6E6EB')
        .enabled(!this.busy)
        .onClick(() => { this.pick(false); })

      Button((this.gameDir.length > 0 && !this.needPick) ? '重新选择游戏文件夹' : '选择游戏文件夹')
        .width('68%')
        .height(42)
        .fontSize(15)
        .backgroundColor('#2C2C33')
        .fontColor('#E6E6EB')
        .enabled(!this.busy)
        .onClick(() => { this.pick(true); })

      Button('进入游戏')
        .width('68%')
        .height(50)
        .fontSize(18)
        .fontWeight(FontWeight.Bold)
        .backgroundColor(this.canEnter() ? '#D4A94A' : '#3A3A42')
        .fontColor(this.canEnter() ? '#1A1A1E' : '#8A8A93')
        .enabled(this.canEnter())
        .onClick(() => { this.primary(); })

      Text('设置目录: ' + this.cfgDir)
        .fontSize(11)
        .fontColor('#6E6E77')
        .width('88%')
        .textAlign(TextAlign.Center)
        .maxLines(2)
        .textOverflow({ overflow: TextOverflow.Ellipsis })

      Text('游戏目录: ' + (this.gameDir.length > 0 ? this.gameDir : '（未选择）'))
        .fontSize(11)
        .fontColor('#6E6E77')
        .width('88%')
        .textAlign(TextAlign.Center)
        .maxLines(2)
        .textOverflow({ overflow: TextOverflow.Ellipsis })

      // 安卓的「分享日志」是桌面长按图标的快捷方式；鸿蒙放在启动器里，同样不必先进游戏
      Text('导出日志')
        .fontSize(12)
        .fontColor('#6E6E77')
        .decoration({ type: TextDecorationType.Underline, color: '#6E6E77' })
        .onClick(() => { this.exportLog(this.latestLogPath()); })
    }
    .width('100%')
    .height('100%')
    .justifyContent(FlexAlign.Center)
    .alignItems(HorizontalAlign.Center)
  }

  build() {
    Stack({ alignContent: Alignment.Center }) {
      if (this.playing) {
        XComponent({ id: 'mhguSurface', type: XComponentType.SURFACE, controller: this.xc })
          .width('100%')
          .height('100%')
          .onLoad(() => { this.onSurface('load'); })
          .onAreaChange((o: Area, n: Area) => { this.onArea(o, n); })
          .onTouch((e: TouchEvent) => { this.forwardTouch(e); })
          .focusable(true)
          .defaultFocus(true)
          .onKeyEvent((e: KeyEvent) => { this.forwardKey(e); })
          .onMouse((e: MouseEvent) => { this.forwardMouse(e); })
          .onAxisEvent((e: AxisEvent) => { this.forwardAxis(e); })
      } else {
        this.Launcher()
      }
      if (this.startError.length > 0) {
        Text(this.startError)
          .fontSize(13)
          .fontColor('#FF8A80')
          .padding(12)
          .backgroundColor('#CC1A1A20')
          .borderRadius(8)
          .margin({ top: 40 })
      }
    }
    .width('100%')
    .height('100%')
    .backgroundColor('#101014')
  }
}
