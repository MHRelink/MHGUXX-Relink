// SPDX-License-Identifier: MulanPSL-2.0
// Copyright (c) 2026 MEKCCK and NovemLaurant
#include "cloud_panel.h"
#include "cloud.h"
#include "config.h"
#include "imgui.h"
#include <SDL3/SDL.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincred.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Strings = std::vector<std::string>;
#ifdef _WIN32
constexpr const char *cloud_library = "mhgu_cloud.dll";
constexpr const char *credential_store = "Windows 凭据管理器";
#else
constexpr const char *cloud_library = "libmhgu_cloud.so";
constexpr const char *credential_store = "本地凭据文件";
#endif
enum class Page { Home, Settings, Guide, List, Actions, Apply, Delete };
struct Result {
    std::string message;
    std::string gdrive_refresh;
    Strings names, dates;
};
struct Api {
    decltype(&cloud_list) list{};
    decltype(&cloud_test) test{};
    decltype(&cloud_download) download{};
    decltype(&cloud_upload) upload{};
    decltype(&cloud_snapshot) snapshot{};
    decltype(&cloud_gdrive_auth) gdrive_auth{};
    bool load() {
        static SDL_SharedObject *dll;
        if (!dll) {
            auto root = SDL_GetBasePath();
            if (!root) return false;
            dll = SDL_LoadObject((std::string(root) + cloud_library).c_str());
        }
        if (!dll) return false;
        list = reinterpret_cast<decltype(list)>(SDL_LoadFunction(dll,"cloud_list"));
        test = reinterpret_cast<decltype(test)>(SDL_LoadFunction(dll,"cloud_test"));
        download = reinterpret_cast<decltype(download)>(SDL_LoadFunction(dll,"cloud_download"));
        upload = reinterpret_cast<decltype(upload)>(SDL_LoadFunction(dll,"cloud_upload"));
        snapshot = reinterpret_cast<decltype(snapshot)>(SDL_LoadFunction(dll,"cloud_snapshot"));
        gdrive_auth = reinterpret_cast<decltype(gdrive_auth)>(SDL_LoadFunction(dll,"cloud_gdrive_auth"));
        return list && test && download && upload && snapshot;
    }
};
#ifdef _WIN32
constexpr wchar_t account[] = L"MHRelink/Cloud/Nutstore";
#endif
enum class Provider { JianguoYun = 0, GoogleDrive = 1 };
struct Panel {
    Api api;
    bool visible = false, ready = false, backup = true, initialized = false;
    Provider provider = Provider::JianguoYun;
    char user[512]{}, password[2048]{};
    char gdrive_client_id[256]{}, gdrive_client_secret[256]{}, gdrive_token[2048]{};
    std::string system, folder, status, selection;
    fs::path library;
    Page page = Page::Home;
    Strings names, dates;
    std::future<Result> worker;
    bool focus = false, pendingFocus = false;
    void go(Page next) { page = next; pendingFocus = true; }
    void previous() {
        switch (page) {
        case Page::Home: visible = false; break;
        case Page::Delete: case Page::Apply: go(Page::Actions); break;
        case Page::Actions: go(Page::List); break;
        default: go(Page::Home);
        }
    }
} ui;

bool is_gdrive_prefix(const char *s) { return s && std::strncmp(s, "gdrive:", 7) == 0; }

void sync_gdrive_fields_from_loaded() {
    if (is_gdrive_prefix(ui.user)) {
        ui.provider = Provider::GoogleDrive;
        const char *rest = ui.user + 7;
        ui.gdrive_client_id[0] = 0;
        ui.gdrive_client_secret[0] = 0;
        if (std::strcmp(rest, "token") != 0) {
            const char *colon = std::strchr(rest, ':');
            if (colon) {
                size_t cid_len = std::min(static_cast<size_t>(colon - rest), sizeof ui.gdrive_client_id - 1);
                std::memcpy(ui.gdrive_client_id, rest, cid_len);
                ui.gdrive_client_id[cid_len] = 0;
                std::snprintf(ui.gdrive_client_secret, sizeof ui.gdrive_client_secret, "%s", colon + 1);
            } else {
                std::snprintf(ui.gdrive_client_id, sizeof ui.gdrive_client_id, "%s", rest);
            }
        }
        std::snprintf(ui.gdrive_token, sizeof ui.gdrive_token, "%s", ui.password);
    } else {
        ui.provider = Provider::JianguoYun;
    }
    if (!ui.gdrive_client_id[0]) {
        if (const char *env_cid = std::getenv("MHGU_GDRIVE_CLIENT_ID"); env_cid && *env_cid)
            std::snprintf(ui.gdrive_client_id, sizeof ui.gdrive_client_id, "%s", env_cid);
    }
    if (!ui.gdrive_client_secret[0]) {
        if (const char *env_sec = std::getenv("MHGU_GDRIVE_CLIENT_SECRET"); env_sec && *env_sec)
            std::snprintf(ui.gdrive_client_secret, sizeof ui.gdrive_client_secret, "%s", env_sec);
    }
}

void sync_active_credentials() {
    if (ui.provider == Provider::GoogleDrive) {
        if (ui.gdrive_client_id[0]) {
            if (ui.gdrive_client_secret[0])
                std::snprintf(ui.user, sizeof ui.user, "gdrive:%s:%s", ui.gdrive_client_id, ui.gdrive_client_secret);
            else
                std::snprintf(ui.user, sizeof ui.user, "gdrive:%s", ui.gdrive_client_id);
        } else {
            std::snprintf(ui.user, sizeof ui.user, "gdrive:token");
        }
        std::snprintf(ui.password, sizeof ui.password, "%s", ui.gdrive_token);
    }
}

#ifdef _WIN32
// Store the app password only in the current user's Windows credential vault.
void load_account() {
    PCREDENTIALW c = nullptr;
    if (!CredReadW(account,CRED_TYPE_GENERIC,0,&c)) return;
    if (c->UserName && c->CredentialBlobSize < sizeof ui.password && c->CredentialBlobSize) {
        WideCharToMultiByte(CP_UTF8,0,c->UserName,-1,ui.user,sizeof ui.user,nullptr,nullptr);
        memcpy(ui.password,c->CredentialBlob,c->CredentialBlobSize);
    }
    CredFree(c);
}
bool remember() {
    wchar_t name[512]{};
    if (!MultiByteToWideChar(CP_UTF8,0,ui.user,-1,name,512)) return false;
    CREDENTIALW c{};
    c.Type = CRED_TYPE_GENERIC;
    c.TargetName = const_cast<wchar_t *>(account);
    c.UserName = name;
    c.Persist = CRED_PERSIST_LOCAL_MACHINE;
    c.CredentialBlob = reinterpret_cast<BYTE *>(ui.password);
    c.CredentialBlobSize = static_cast<DWORD>(strlen(ui.password));
    return CredWriteW(&c,0);
}
bool clear_credentials() {
    return CredDeleteW(account, CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
}
bool load_backup_setting() {
    DWORD enabled = 1, size = sizeof enabled;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\MHRelink\\Cloud", L"Backup", RRF_RT_REG_DWORD,
                     nullptr, &enabled, &size) == ERROR_SUCCESS)
        return enabled != 0;
    return true;
}
bool save_backup_setting(bool enabled) {
    DWORD value = enabled ? 1 : 0;
    return RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\MHRelink\\Cloud", L"Backup", REG_DWORD,
                           &value, sizeof value) == ERROR_SUCCESS;
}
#else
// Linux has no credential vault here: the app password lives in a user-only (0600) file under the XDG config
// directory (MHGU_CLOUD_CONFIG_DIR overrides, for tests; then XDG_CONFIG_HOME, then ~/.config). The same file keeps
// the "back up before overwriting" choice. It is never logged.
std::string config_file() {
    std::string dir;
    if (const char *override_dir = std::getenv("MHGU_CLOUD_CONFIG_DIR"); override_dir && *override_dir)
        dir = override_dir;
    else if (const char *xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg)
        dir = std::string(xdg) + "/mhguxx-relink";
    else if (const char *home = std::getenv("HOME"); home && *home)
        dir = std::string(home) + "/.config/mhguxx-relink";
    else
        dir = ".";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return (fs::path(dir) / "cloud.conf").string();
}
struct Stored {
    std::string user, password;
    bool backup = true, has_backup = false;
};
Stored read_stored() {
    Stored s;
    std::ifstream in(config_file(), std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = line.substr(0, eq), value = line.substr(eq + 1);
        if (key == "user") s.user = value;
        else if (key == "password") s.password = value;
        else if (key == "backup") { s.backup = value != "0"; s.has_backup = true; }
    }
    return s;
}
bool write_stored(const Stored &s) {
    if (s.user.find_first_of("\r\n") != std::string::npos || s.password.find_first_of("\r\n") != std::string::npos)
        return false;
    const std::string path = config_file(), tmp = path + ".tmp";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;
    const std::string data = "user=" + s.user + "\npassword=" + s.password + "\nbackup=" + (s.backup ? "1" : "0") + "\n";
    bool ok = ::write(fd, data.data(), data.size()) == static_cast<ssize_t>(data.size());
    if (::close(fd) != 0) ok = false;
    if (!ok) { ::unlink(tmp.c_str()); return false; }
    if (::rename(tmp.c_str(), path.c_str()) != 0) { ::unlink(tmp.c_str()); return false; }
    ::chmod(path.c_str(), 0600);
    return true;
}
void load_account() {
    const Stored s = read_stored();
    if (s.user.size() < sizeof ui.user) std::strncpy(ui.user, s.user.c_str(), sizeof ui.user - 1);
    if (s.password.size() < sizeof ui.password) std::strncpy(ui.password, s.password.c_str(), sizeof ui.password - 1);
    ::chmod(config_file().c_str(), 0600);
}
bool remember() {
    Stored s{ui.user, ui.password, ui.backup, true};
    return write_stored(s);
}
bool clear_credentials() {
    std::error_code ec;
    fs::remove(config_file(), ec);
    return !ec || !fs::exists(config_file());
}
bool load_backup_setting() {
    const Stored s = read_stored();
    return s.has_backup ? s.backup : true;
}
bool save_backup_setting(bool enabled) {
    Stored s = read_stored();
    if (ui.user[0]) s.user = ui.user;
    if (ui.password[0]) s.password = ui.password;
    s.backup = enabled;
    s.has_backup = true;
    return write_stored(s);
}
#endif
void secure_zero(void *p, size_t n) {
#ifdef _WIN32
    SecureZeroMemory(p, n);
#else
    volatile unsigned char *v = static_cast<volatile unsigned char *>(p);
    while (n--) *v++ = 0;
#endif
}

std::string stamp() {
    auto now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm,&now);
#else
    localtime_r(&now,&tm);
#endif
    char date[32]{};
    std::strftime(date,sizeof date,"%Y%m%d_%H%M%S_",&tm);
    return date + std::to_string(std::chrono::system_clock::now().time_since_epoch().count() % 1000000000);
}
enum class Job { Test, List, Backup, Upload, Download, Restore, Remove, GDriveAuth };
void start(Job job, bool apply = false) {
    sync_active_credentials();
    const std::string folder = ui.folder, name = ui.selection, save = ui.system;
    const std::string user = ui.user, pass = ui.password;
    const std::string gcid = ui.gdrive_client_id, gcsec = ui.gdrive_client_secret;
    const bool is_gdrive = ui.provider == Provider::GoogleDrive || is_gdrive_prefix(user.c_str());
    bool network = job == Job::Test || job == Job::Upload || job == Job::Download ||
                   (job == Job::List && !folder.empty());
    if (job == Job::GDriveAuth) {
        if (!ui.api.gdrive_auth) {
            ui.status = "当前云存档库不支持 Google Drive 浏览器登录，请更新版本";
            return;
        }
        if (gcid.empty()) {
            ui.status = "请先填写 Google OAuth Client ID";
            return;
        }
    }
    if (network && (user.empty() || pass.empty())) {
        ui.go(Page::Settings);
        ui.status = is_gdrive ? "请先登录 Google Drive 或填写有效令牌" : "请先填写坚果云邮箱和应用密码";
        return;
    }
    if (job == Job::Test && !remember()) {
        ui.status = std::string("无法保存到") + credential_store;
        return;
    }
    const auto path = ui.library;
    const bool backup = ui.backup;
    const auto api = ui.api;
    ui.status = job == Job::GDriveAuth ? "正在打开浏览器进行 Google 授权，请在浏览器中完成登录…" : "正在处理，请稍候…";
    if (job == Job::Backup) ui.go(Page::Home);
    if (job == Job::List) {
        ui.names.clear();
        ui.dates.clear();
        ui.go(Page::List);
    } else if (job == Job::Restore || job == Job::Remove || job == Job::Download)
        ui.go(Page::Home);

    try {
    ui.worker = std::async(std::launch::async, [=]() -> Result {
        char error[1024]{};
        auto checked = [&](int rc) {
            if (rc) throw std::runtime_error(error[0] ? error : "云存档操作失败");
        };
        const auto u = user.c_str(), p = pass.c_str(), f = folder.c_str();
        if (job == Job::GDriveAuth) {
            char refresh[2048]{};
            checked(api.gdrive_auth(gcid.c_str(), gcsec.c_str(), refresh, sizeof refresh, error, sizeof error));
            return {"Google Drive 授权成功并已保存", refresh, {}, {}};
        }
        if (job == Job::Test) {
            checked(api.test(u,p,error,sizeof error));
            return {is_gdrive ? "Google Drive 连接成功" : "坚果云连接成功", "", {}, {}};
        }
        if (job == Job::List && !folder.empty()) {
            std::vector<CloudItem> rows(500);
            int count = 0;
            checked(api.list(u,p,f,rows.data(),static_cast<int>(rows.size()),&count,error,sizeof error));
            Result out;
            for (int i = 0; i < count; i++) {
                out.names.emplace_back(rows[i].name);
                out.dates.emplace_back(rows[i].modified);
            }
            return out;
        }
        fs::create_directories(path);
        if (job == Job::List) {
            std::vector<std::pair<fs::file_time_type,std::string>> files;
            for (const auto &e : fs::directory_iterator(path))
                if (e.is_regular_file() && !e.is_symlink() && e.path().extension() == ".zip")
                    files.emplace_back(e.last_write_time(),e.path().filename().u8string());
            std::sort(files.rbegin(),files.rend());
            Result out;
            for (const auto &entry : files) out.names.push_back(entry.second);
            return out;
        }
        auto snapshot = [&](const std::string &src, const std::string &dest) {
            checked(api.snapshot(0,src.c_str(),dest.c_str(),nullptr,error,sizeof error));
        };
        std::string tag = stamp();
        auto safety = (path/("backup_"+tag+".zip")).u8string();
        if (job == Job::Backup || job == Job::Upload) {
            std::string title = "Relink_MHGU_"+tag+".zip";
            snapshot(save,(path/title).u8string());
            if (job == Job::Backup) return {"已备份到本地","",{},{}};
            checked(api.upload(u,p,"MHGU",save.c_str(),nullptr,title.c_str(),error,sizeof error));
            return {"已备份、上传并回读校验","",{},{}};
        }
        fs::path archive;
        if (job == Job::Download) {
            // A remote filename never becomes a local path.
            archive = path/("from_"+folder+"_"+tag+".zip");
            auto temporary = path/("download_"+tag+".tmp");
            struct Cleanup { fs::path file; ~Cleanup() { std::error_code ec; fs::remove(file,ec); } };
            checked(api.download(u,p,f,name.c_str(),temporary.u8string().c_str(),save.c_str(),error,sizeof error));
            Cleanup cleanup{temporary};
            snapshot(temporary.u8string(),archive.u8string());
            if (!apply) return {"已下载到本地存档","",{},{}};
        } else {
            auto local = fs::u8path(name);
            if (local.has_parent_path() || local.extension() != ".zip")
                throw std::runtime_error("本地文件名无效");
            archive = path/local;
            if (job == Job::Remove) {
                if (!fs::remove(archive)) throw std::runtime_error("找不到本地文件");
                return {"已删除本地 ZIP","",{},{}};
            }
        }
        checked(api.snapshot(1,save.c_str(),archive.u8string().c_str(),
                             backup ? safety.c_str() : nullptr,error,sizeof error));
        return {"已覆盖并校验，请从标题界面重新读取存档","",{},{}};
    });
    } catch (const std::exception &e) { ui.status = e.what(); }
}
void list(const char *folder) { ui.folder = folder; start(Job::List); }
bool button(const char *text) {
    bool hit = ImGui::Button(text,ImVec2(-1,ImGui::GetFrameHeight()*1.35f));
    if (ui.focus) { ImGui::SetItemDefaultFocus(); ImGui::SetKeyboardFocusHere(-1); ui.focus = false; }
    return hit;
}
// Streamer privacy mask: while Streamer mode is on and its Privacy mask is on, the account fields are hidden and the
// account, password and paths are replaced by **** in the status line. Edits and connection tests still use the real
// values (the fields are only read-only while masked).
bool privacy_masked() { return config_live_streamer_mode() != STREAMER_OFF && config_live_streamer_privacy() != 0; }
std::string privacy_text(std::string s) {
    if (!privacy_masked()) return s;
    auto redact = [&](const std::string &v) {
        if (v.empty()) return;
        size_t p;
        while ((p = s.find(v)) != std::string::npos) s.replace(p, v.size(), "****");
    };
    redact(ui.user);
    redact(ui.password);
    redact(ui.gdrive_client_id);
    redact(ui.gdrive_client_secret);
    redact(ui.gdrive_token);
    redact(ui.folder);
    redact(ui.system);
    redact(ui.library.string());
    std::error_code ec;
    fs::path parent = fs::path(ui.system).parent_path();
    if (!parent.empty()) redact(parent.string());
    return s;
}
void draw_page() {
    switch (ui.page) {
    case Page::Home:
        if (ImGui::BeginTable("cloud-columns",2,ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextColumn();
            ImGui::TextUnformatted("选择云存档来源");
            if (button("MHGU   ·   Switch")) list("MHGU");
            if (button("MHXX   ·   3DS")) list("MHXX");
            if (button("本地存档")) list("");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted("存档操作");
            if (button("备份与上传")) start(Job::Upload);
            if (button("连接设置")) ui.go(Page::Settings);
            if (button("使用说明")) ui.go(Page::Guide);
            if (button("返回游戏")) ui.visible = false;
            ImGui::EndTable();
        }
        break;
    case Page::Guide:
        ImGui::TextWrapped("【坚果云 JianguoYun】");
        ImGui::TextWrapped("1   在坚果云网页版进入账户信息 → 安全选项 → 第三方应用管理，添加 MHGU CLOUD 并生成应用密码。");
        ImGui::TextWrapped("2   在连接设置选择「坚果云」，填写邮箱和应用密码，保存并测试。");
        ImGui::Spacing();
        ImGui::TextWrapped("【Google Drive（谷歌网盘）】");
        ImGui::TextWrapped("1   在连接设置切换至「Google Drive」，填写桌面端 OAuth Client ID（可选 Secret，或通过 MHGU_GDRIVE_CLIENT_ID 预设）。");
        ImGui::TextWrapped("2   点击「浏览器登录 Google Drive」完成授权（仅申请最小 drive.file 权限，不读取网盘其他文件），或直接粘贴令牌。");
        ImGui::Spacing();
        ImGui::TextWrapped("【通用说明】");
        ImGui::TextWrapped("3   上传至 /MH存档/MHGU 。下载 /MH存档/MHXX 中的存档会使用本机 MHGU 存档转换。");
        ImGui::TextWrapped("4   先在本机建立存档。覆盖前请回到标题界面，三个角色槽会一起替换。");
        break;
    case Page::Settings:
        if (ImGui::BeginTable("cloud-provider", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextColumn();
            if (button(ui.provider == Provider::JianguoYun ? "[●] 坚果云 (JianguoYun)" : "[ ] 坚果云 (JianguoYun)"))
                ui.provider = Provider::JianguoYun;
            ImGui::TableNextColumn();
            if (button(ui.provider == Provider::GoogleDrive ? "[●] Google Drive" : "[ ] Google Drive"))
                ui.provider = Provider::GoogleDrive;
            ImGui::EndTable();
        }
        ImGui::Spacing();
        if (privacy_masked()) {
            ImGui::TextUnformatted(ui.provider == Provider::GoogleDrive ? "Google Drive 凭据" : "坚果云凭据");
            ImGui::SameLine();
            ImGui::TextUnformatted("****");
            ImGui::TextWrapped("隐私遮罩已开启：账号、令牌、密码和状态中的路径已隐藏。关闭主播模式的隐私遮罩后可在此编辑。");
        } else if (ui.provider == Provider::GoogleDrive) {
            ImGui::InputText("OAuth Client ID", ui.gdrive_client_id, sizeof ui.gdrive_client_id);
            ImGui::InputText("OAuth Client Secret（可选）", ui.gdrive_client_secret, sizeof ui.gdrive_client_secret);
            if (button("浏览器登录 Google Drive")) start(Job::GDriveAuth);
            ImGui::InputText("Refresh / Access Token", ui.gdrive_token, sizeof ui.gdrive_token);
            ImGui::TextWrapped("提示：留空 Client ID 时可直接粘贴临时 Access Token（gdrive:token 模式）。");
        } else {
            ImGui::InputText("坚果云邮箱",ui.user,sizeof ui.user);
            ImGui::InputText("应用密码（可见）",ui.password,sizeof ui.password);
        }
        if (ImGui::Checkbox("覆盖前备份原档",&ui.backup)) {
            if (!save_backup_setting(ui.backup)) ui.status = "备份设置仅本次有效";
        }
        if (button("保存并测试连接")) start(Job::Test);
        if (button("清除已存凭据")) {
            if (clear_credentials()) {
                secure_zero(ui.password,sizeof ui.password);
                secure_zero(ui.user,sizeof ui.user);
                secure_zero(ui.gdrive_client_id,sizeof ui.gdrive_client_id);
                secure_zero(ui.gdrive_client_secret,sizeof ui.gdrive_client_secret);
                secure_zero(ui.gdrive_token,sizeof ui.gdrive_token);
                ui.status = "已清除凭据";
            } else ui.status = std::string("清除失败，请检查") + credential_store;
        }
        break;
    case Page::List:
        if (ui.folder.empty() && button("备份当前存档")) start(Job::Backup);
        if (button("刷新列表")) start(Job::List);
        for (size_t i=0;i<ui.names.size();++i) {
            ImGui::PushID(static_cast<int>(i));
            if (button(ui.names[i].c_str())) { ui.selection = ui.names[i]; ui.go(Page::Actions); }
            if (i<ui.dates.size()) ImGui::TextUnformatted(ui.dates[i].c_str());
            ImGui::PopID();
        }
        break;
    case Page::Actions:
        ImGui::TextWrapped("%s",ui.selection.c_str());
        if (button("返回列表")) ui.previous();
        if (!ui.folder.empty() && button("仅下载到本地")) start(Job::Download);
        if (button(ui.folder.empty()?"覆盖本地存档":"下载并覆盖")) ui.go(Page::Apply);
        if (ui.folder.empty() && button("删除本地 ZIP")) ui.go(Page::Delete);
        break;
    case Page::Apply:
        ImGui::TextWrapped("请先回到游戏标题界面。三个角色槽将被替换。%s",
                           ui.backup?"将备份当前存档。":"已关闭覆盖前备份。");
        ImGui::TextWrapped("%s",ui.selection.c_str());
        if (button("取消")) ui.previous();
        if (button("确认覆盖")) start(ui.folder.empty()?Job::Restore:Job::Download,true);
        break;
    case Page::Delete:
        ImGui::TextWrapped("删除本地存档 %s ？",ui.selection.c_str());
        if (button("取消")) ui.previous();
        if (button("确认删除")) start(Job::Remove);
        break;
    }
}
} // namespace

bool cloud_visible() { return ui.visible; }
void cloud_hide() { ui.visible = false; }
void cloud_open(const std::string &system) {
    ui.visible = true;
    if (ui.worker.valid()) return;
    ui.system = system;
    ui.library = fs::u8path(system).parent_path().parent_path()/"MHGUCloud"/"archives";
    ui.ready = ui.api.load();
    if (!ui.initialized) {
        load_account();
        sync_gdrive_fields_from_loaded();
        ui.backup = load_backup_setting();
        ui.initialized = true;
    }
    ui.status = ui.ready ? "请在游戏标题界面覆盖存档" : std::string("无法加载 ") + cloud_library + "，请检查版本";
    ui.go(Page::Home);
}
void cloud_draw(bool back) {
    using namespace ImGui;
    if (ui.worker.valid() && ui.worker.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            auto result = ui.worker.get();
            if (!result.gdrive_refresh.empty()) {
                std::snprintf(ui.gdrive_token, sizeof ui.gdrive_token, "%s", result.gdrive_refresh.c_str());
                ui.provider = Provider::GoogleDrive;
                sync_active_credentials();
                remember();
            }
            if (ui.page == Page::List && result.message.empty()) {
                ui.names = std::move(result.names);
                ui.dates = std::move(result.dates);
                ui.status = "共 " + std::to_string(ui.names.size()) + " 个存档";
            } else ui.status = std::move(result.message);
        } catch (const std::exception &e) { ui.status = e.what(); }
    }
    if (back && !ui.worker.valid()) { ui.previous(); if (!ui.visible) return; }
    auto vp = GetMainViewport();
    SetNextWindowPos(vp->GetCenter(),ImGuiCond_Always,ImVec2(.5f,.5f));
    SetNextWindowSize(ImVec2(std::min(vp->WorkSize.x*.93f,GetFontSize()*52),vp->WorkSize.y*.86f));
    PushStyleColor(ImGuiCol_WindowBg,IM_COL32(16,24,21,255));
    PushStyleColor(ImGuiCol_Border,IM_COL32(210,174,97,255));
    PushStyleColor(ImGuiCol_Button,IM_COL32(37,58,47,255));
    PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(101,77,36,255));
    PushStyleColor(ImGuiCol_ButtonActive,IM_COL32(135,98,37,255));
    PushStyleColor(ImGuiCol_Text,IM_COL32(249,249,244,255));
    Begin("MHGU CLOUD###mhrelink-cloud",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings);
    TextUnformatted("MHGU CLOUD");
    Separator();
    BeginDisabled(ui.worker.valid());
    ui.focus = ui.pendingFocus;
    ui.pendingFocus = false;
    PushID(static_cast<int>(ui.page));
    if (BeginChild("cloud-page",ImVec2(0,-GetFrameHeightWithSpacing()*2.5f))) {
        if (ui.ready) draw_page();
    }
    EndChild();
    PopID();
    Separator();
    TextWrapped("%s",privacy_text(ui.status).c_str());
    if (button("返回    B / Esc") && !ui.worker.valid()) ui.previous();
    EndDisabled();
    End();
    PopStyleColor(6);
}
