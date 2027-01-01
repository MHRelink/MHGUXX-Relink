#include "settings_panel.h"
#include "runtime_mod_ui.h"
#include "actions.h"
#include "android_files.h"
#include "binding_view.h"
#include "config.h"
#include "menu_confirm.h"
#include "settings_locale.h"
#include "settings_icons.h"
#include "touch.h"
#include "touch_combo.h"
#include "hle/input.h"
#include "app_actions.h"
#include "cheats.h"
#include "forge.h"
#include "overlay.h"
#include "keymap.h"
#include "modorder.h"
#include "net/net.h"
#include "voice.h"
#include "imgui_internal.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <climits>
#include <cstring>
#include <deque>
#ifdef MHGU_DUAL_SCREEN
#include <dirent.h>  // (the bottom screen's wallpapers folder)
#endif
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <strings.h>
#include <thread>
#include <vector>

extern "C" const char *plat_utf8_path(const char *path, char *buf, size_t size);  // (runtime/platform.h)


#if defined(__ANDROID__) || defined(MHGU_CLOUD_PC) || defined(MHGU_OHOS)
extern "C" const char *g_save_dir;
#ifdef __ANDROID__
#include <jni.h>
#elif defined(MHGU_OHOS)
// OHOS: the ArkTS shell owns the cloud panel (as Android's Java CloudActivity does). Ask it through the action channel
// (ui.c exposes the path via a native getter), the shell polls it and opens the page on its UI thread.
extern "C" void ohos_cloud_request(const char *save_path);
extern "C" void ohos_set_home(const char *dir);
#else
#include "cloud_panel.h"
#endif
// The MHGU CLOUD saves (cloud/, cloud/README.md): the Android app's own CloudActivity (MHGUActivity.openCloud starts
// it), or on Windows/Linux the panel drawn over this menu (runtime/cloud_panel.cpp, which loads
// mhgu_cloud.dll / libmhgu_cloud.so).
static void open_cloud() {
    const char *folder = std::getenv("MHGU_SAVE_DIR");
    if (!folder || !*folder) folder = g_save_dir;
    if (!folder || !*folder) return;
    std::string save = std::string(folder) + "/save_0/system";
#ifdef MHGU_OHOS
    ohos_cloud_request(save.c_str());
    return;
#elif defined(__ANDROID__)
    auto *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
    if (!env || env->PushLocalFrame(8) < 0) return;
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    auto type = activity ? env->GetObjectClass(activity) : nullptr;
    auto open = type ? env->GetMethodID(type, "openCloud", "(Ljava/lang/String;)V") : nullptr;
    auto path = open ? env->NewStringUTF(save.c_str()) : nullptr;
    if (path) env->CallVoidMethod(activity, open, path);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->PopLocalFrame(nullptr);
#else
    char utf8[4096];
    cloud_open(plat_utf8_path(save.c_str(), utf8, sizeof utf8));
#endif
}
#endif

namespace {
struct { const char *(*blocked)(void); bool (*request)(void); int (*status)(int *, int *, int *); } reload_api;
enum class View { Main, Keyboard, CloseChanges, Exit, Restart, Reset, Move, Conflicts, ForgeMods, RmList, RmSettings, RmMods, KeyCapture, Keybinds, Actions, Changelog, OfflineFriends, PadPick, KeepScreens };
enum class Command { None, Save };
struct Row {
    std::string id, title, value;
    std::string key, help;  // its ini key (config.c g_settings; its help: config_help), or a help text of its own
    bool enabled = true, cold = false, action = false, warn = false;
    bool header = false, current = false;  // a section title (not selectable); a chosen option or combo button
    bool menu = false;                     // Confirm opens a dropdown of its choices
    enum class Fold { None, Closed, Open, Child } fold = Fold::None;
    int pair = 0;  // one of two buttons side by side on one line (button_pair): 1 the left one, 2 the right one
    struct {
        double low = 0, high = 0, step = 0, value = 0, initial = 0;
    } slider;  // bounded Runtime Mod float, step == 0 for an ordinary row
    std::function<void(int)> adjust, move;  // move: relative displacement in a contiguous mod list
    std::function<void()> activate;
};
struct Target {
    std::string id;
    ImVec2 center;
    bool enabled;
};
struct Origin {
    View view;
    std::string focus;
    float scroll;
};
// A row's choices, listed in a window of their own under it (or above it, near the bottom) while it is open: the
// controller moves in the list, Confirm picks, Back or a click elsewhere closes it
struct Dropdown {
    bool open = false, hovered = false, anchored = false;
    std::string row;  // the row it belongs to
    std::vector<std::string> names;
    int selected = 0;
    std::function<void(int)> set;
    ImRect anchor;  // that row on the screen, this frame (draw_rows)
};
enum class Editor { Keys, Paste, ComboButtons, ComboName };
struct Keyboard {
    std::string title, original, buffer;
    size_t cursor = 0, capacity = 255;
    bool upper = false, select_all = false;
    std::function<bool(const std::string &, std::string &)> commit;
    Editor editor = Editor::Keys;
};
struct State {
    Config draft = {}, saved = {};
    bool editing = false, floating = false, advanced = false, focus_request = true, saved_notice = false;
    int page = 0;
    View view = View::Main;
    int rm_page = 0;
    std::string rm_title;
    std::set<std::string> rm_open_groups;
    Command command = Command::None;
    std::string focus, error;
    std::string help_row, hovered;  // the row whose help shows (the one focused or pointed at last); the one pointed at
    bool pointing = false;          // the mouse pointer is on one of the view's rows (hovered: also the focused one)
    bool dropdown_click = false;    // (the mouse press that closed a dropdown with its click outside: the touch footer's
                                    // Back button must not act on the same click)
    int touch_scroll_end = 0;       // touch drag past the end: +1 the bottom, -1 the top (kept until the list gets
                                    // there: the content can still grow a frame later, e.g. with its scrollbar)
    float help_height = 0;          // room for the longest help of the tab (last frame's)
    std::vector<Target> targets;
    std::vector<Origin> origins;
    Dropdown dropdown;
    Keyboard keyboard;
    uint64_t quest_keys[HP_QUESTS_MAX] = {}, next_quest_key = 1;
    bool restore_scroll = false;
    float scroll = 0, guide_height = 0;
    int focus_scroll_frames = 0;
    ImVec2 move_start = {}, move_position = {};
    // The mouse: dragging the top of the menu moves it, the grip at its bottom right corner sizes it (custom_size,
    // 0: as tall as its rows, as wide as it is by default); either one detaches it
    ImVec2 custom_size = {}, drag_mouse = {}, drag_from = {};
    int dragging = 0;  // 1 moving, 2 sizing
    bool dragged = false;  // (the press moved the menu: the tab under it is not chosen when it lets go)
    std::string dragged_mod;  // stable row id until drop, even when the list scrolls
    float header_bottom = 0;  // (the top part that moves the menu, from the window's top: last frame's)
    bool position_override = false;
    int capture_bind = -1;     // the keybind (BIND_*) a key is being chosen for; -1: the chat key, -2 the pause key
    bool capture_add = false;  // the key chosen is that keybind's second, else its only one
    bool capture_from_actions = false;  // the keybind or chat key is being chosen from the Game actions screen (Keys)
    int capture_combo = -1;  // [Touch] Combo1..6 trigger being chosen (index 0..5), -1: none
    int capture_combo_dev = 0;  // 0 the controller button (ComboNPAD), 1 the keyboard key (ComboNKey)
    Uint64 capture_combo_start = 0;  // (the controller's choice gives up after 8 s, as an action's)
    // [Dual Screen] SwapScreens saved and applied at once (Android): KeepScreens asks to keep it, and goes back to
    // screens_prev at screens_until (SDL_GetTicks) or on Revert, Back or the menu closing (the screen the menu is on
    // may be one the player can't see or touch). screens_prev -1: nothing asked.
    int screens_prev = -1;
    uint64_t screens_until = 0;
} s;
// Android still needs tap targets and the pinned footer when the virtual controller is off.
bool phone_ui() { return ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_IsTouchScreen; }
bool touch_ui() { return phone_ui() || (s.editing ? s.draft.touch_enable != 0 : config_live_touch_enable() != 0); }
std::atomic<bool> request_exit, request_back, is_dirty, is_confirming, is_capturing, capture_mouse, capture_wheel,
    capture_pointing, capture_pad, capture_controller;
// Touch mode's finger drags (settings_panel_touch_scroll, the overlay's touch input thread): pixels to scroll the list
std::atomic<float> touch_scroll_delta{0};
// The event thread only needs the visible strip of grips to tell a reorder from a scroll.
std::mutex mod_grip_lock;
ImRect mod_grips;
void publish_mod_grips(ImRect area) {
    std::lock_guard<std::mutex> lock(mod_grip_lock);
    mod_grips = area;
}
// The controller pressed while one is being chosen (View::PadPick; set on the host event thread)
SDL_SpinLock picked_lock;
char picked_value[sizeof Config::controller];
std::atomic<bool> picked;
// The game actions (runtime/actions.h, the [Actions*] sections of the ini): edited as a draft like the settings, saved
// with them. dev: the device whose bindings the rows show (0 the controller, 1 keyboard and mouse); weapon: 0 every
// weapon, 1..15 that class's own bindings; capture: the action an input is being chosen for (-1: none)
struct ActionTab {
    ActProfile draft, saved;
    int tab = 0;  // what the list and the drawing show: an index into tab_defs()
    int dev = 0, weapon = 0, capture = -1, capture_row = -1, layout = ACT_LAYOUT_ADVANCED;  // layout: the one shown (a profile without a Layout key is Advanced)
     // (capture_row: a merged row of the Simple layout)
    bool capture_add = false;
    Uint64 capture_start = 0;
};
ActionTab &acts() {
    static ActionTab *tab = new ActionTab();  // (two profiles: too big for the stack, and zeroed)
    return *tab;
}
// (the key pressed while a key is being chosen, or KEY_MOUSE + a mouse button; -1: none yet)
std::atomic<int> captured_key{-1};
// Game actions chord capture: while an action is being chosen, the inputs pressed go into a queue (host/event thread)
// and the capture view adds them to the chord (a+b, up to ACT_CHORD). The chord is committed once all are released.
static SDL_SpinLock capture_lock;
static int capture_queue[8], capture_queue_n;
static int capture_chord_codes[ACT_CHORD], capture_chord_n;  // (UI thread)
std::atomic<bool> capture_chord{false};
static void capture_chord_reset(void) {
    SDL_LockSpinlock(&capture_lock);
    capture_queue_n = 0;
    SDL_UnlockSpinlock(&capture_lock);
    capture_chord_n = 0;
}
static void capture_chord_push(int code) {
    if (code <= 0) return;
    SDL_LockSpinlock(&capture_lock);
    if (capture_queue_n < (int)(sizeof capture_queue / sizeof *capture_queue)) capture_queue[capture_queue_n++] = code;
    SDL_UnlockSpinlock(&capture_lock);
}
static int capture_chord_drain(int *out, int max) {
    SDL_LockSpinlock(&capture_lock);
    int n = capture_queue_n < max ? capture_queue_n : max;
    if (n) memcpy(out, capture_queue, (size_t)n * sizeof *out);
    if (n < capture_queue_n) memmove(capture_queue, capture_queue + n, (size_t)(capture_queue_n - n) * sizeof *capture_queue);
    capture_queue_n -= n;
    SDL_UnlockSpinlock(&capture_lock);
    return n;
}
bool forge_requested;  // the Mods tab's "Open the Forge menu" (game thread, as the rest of the panel)
const char *tr(const char *text) { return settings_text(s.draft.language, text); }
// A language's own name in the Language list, or its English one while the menus' font has no glyph for it (no
// release font beside the program: the system's is merged once the language is picked, runtime/overlay.cpp)
std::string language_name(const char *own, const char *english, ImWchar probe) {
    ImFont *font = ImGui::GetCurrentContext() ? ImGui::GetIO().FontDefault : nullptr;
    if (!font && ImGui::GetCurrentContext() && ImGui::GetIO().Fonts->Fonts.Size) font = ImGui::GetIO().Fonts->Fonts[0];
    return font && font->IsGlyphInFont(probe) ? own : english;
}
std::string fmt(const char *text, ...) {
    char buffer[512];
    va_list args;
    va_start(args, text);
    vsnprintf(buffer, sizeof buffer, tr(text), args);
    va_end(args);
    return buffer;
}
// Streamer privacy mask: while Streamer mode is on (in the draft being edited) and Privacy mask is on, friend and
// session codes and save/game folder paths are shown as stars in this menu. What Confirm copies is the real value.
bool privacy_masked() { return s.draft.streamer_mode != STREAMER_OFF && s.draft.streamer_privacy; }
std::string privacy_code(const std::string &code) {
    if (!privacy_masked() || code.empty()) return code;
    char out[128];
    config_privacy_mask_code(code.c_str(), out, sizeof out);
    return out;
}
std::string privacy_path(const char *path) {
    if (!path || !*path) return path ? path : "";
    if (!privacy_masked()) return path;
    char out[256];
    config_privacy_mask_path(path, out, sizeof out);
    return out;
}
// A custom streamer colour: #RRGGBB or RRGGBB (the keyboard editor refuses anything else).
bool color_ok(const char *typed, std::string &error) {
    uint32_t rgb;
    if (config_parse_color(typed, &rgb)) return true;
    error = tr("Enter a colour as RRGGBB (for example 6FD8FF).");
    return false;
}
// The menu's colours ([Application] Theme, applied as it is picked): Blue, the original look; Gold, a warm panel
// where rows light up with a gold bar at their left instead of a frame, and tabs that are only their names,
// underlined; and Hunter, after the game's own windows (the item pouch) - a maroon panel with a red and green rule at
// its top and bottom, gold corners, rows split by lines and the focused one filled gold.
struct Theme {
    ImU32 panel, edge, row, row_hover, row_focus, tab, tab_active, accent, accent_bright, text, text_dim, text_off,
        warn, divider, popup;
    bool bar;         // the focused row: lit with a bar at its left (else framed)
    float rounding;   // of the window, the rows and the tabs
    bool game;        // Hunter: the game's window frame (draw_frame), lines between the rows, a filled header
    ImU32 header;     // (game: the header band's colour)
};
const Theme &theme() {
    static const Theme blue = {IM_COL32(6, 10, 17, 250),     IM_COL32(110, 217, 255, 255), IM_COL32(23, 33, 48, 255),
                               IM_COL32(38, 71, 99, 255),    IM_COL32(41, 82, 117, 255),   IM_COL32(15, 23, 36, 255),
                               IM_COL32(46, 102, 143, 255),  IM_COL32(111, 216, 255, 255), IM_COL32(111, 216, 255, 255),
                               IM_COL32(244, 247, 252, 255), IM_COL32(178, 192, 208, 255), IM_COL32(132, 145, 160, 255),
                               IM_COL32(255, 184, 145, 255), IM_COL32(52, 72, 94, 255),    IM_COL32(13, 20, 31, 255),
                               false,                        3.f};
    static const Theme gold = {IM_COL32(34, 25, 19, 248),    IM_COL32(139, 97, 40, 255),   IM_COL32(251, 236, 206, 10),
                               IM_COL32(229, 195, 126, 28),  IM_COL32(213, 162, 79, 64),   IM_COL32(0, 0, 0, 0),
                               IM_COL32(0, 0, 0, 0),         IM_COL32(213, 162, 79, 255),  IM_COL32(247, 226, 162, 255),
                               IM_COL32(242, 216, 170, 255), IM_COL32(175, 150, 128, 255), IM_COL32(124, 107, 90, 255),
                               IM_COL32(210, 106, 80, 255),  IM_COL32(139, 97, 40, 90),    IM_COL32(42, 31, 23, 252),
                               true,                         6.f};
    static const Theme hunter = {IM_COL32(50, 25, 24, 236),    IM_COL32(0, 0, 0, 255),       IM_COL32(0, 0, 0, 0),
                                 IM_COL32(255, 255, 255, 20),  IM_COL32(176, 145, 24, 235),  IM_COL32(0, 0, 0, 0),
                                 IM_COL32(0, 0, 0, 0),         IM_COL32(236, 212, 44, 255),  IM_COL32(255, 232, 84, 255),
                                 IM_COL32(242, 238, 232, 255), IM_COL32(196, 176, 166, 255), IM_COL32(132, 112, 106, 255),
                                 IM_COL32(255, 96, 72, 255),   IM_COL32(96, 88, 88, 255),    IM_COL32(56, 28, 27, 250),
                                 false,                        0.f,                          true,
                                 IM_COL32(108, 46, 46, 255)};
    return s.draft.menu_theme == THEME_BLUE ? blue : s.draft.menu_theme == THEME_HUNTER ? hunter : gold;
}
ImVec4 vec(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }
// The Mods tab: the mods folder's state (modorder.h), which is saved with the rest of the settings
// PAGES must match the pages[] array's item count per platform exactly: the tab bar reads pages[i] for
// i < PAGES, and an over-count is an out-of-bounds read (Android crashed opening the settings when this was
// 12 for every mobile platform while its array still had 11 items).
#ifdef MHGU_OHOS
constexpr int PAGES = 11, FRIENDS_PAGE = 4, MISC_PAGE = 5, MODS_PAGE = 6, CHEATS_PAGE = 7, APP_PAGE = 8,
              TOUCH_PAGE = 9, ANDROID_PAGE = 10;  // (OHOS: as the Android release ships it, the platform tab named HMOS)
#elif defined(__ANDROID__)
constexpr int PAGES = 11, FRIENDS_PAGE = 4, MISC_PAGE = 5, MODS_PAGE = 6, CHEATS_PAGE = 7, APP_PAGE = 8,
              TOUCH_PAGE = 9, ANDROID_PAGE = 10;  // (Android: as the upstream release ships it)
#else
constexpr int PAGES = 10, FRIENDS_PAGE = 4, MISC_PAGE = 5, MODS_PAGE = 6, CHEATS_PAGE = 7, APP_PAGE = 8,
              TOUCH_PAGE = 9;  // (PC: as the upstream release ships it — PAGES must match pages[]'s 10 items)
#endif
struct ScanResult {
    std::vector<std::string> names;  // (the order ModConflict's indexes are in)
    ModScan scan = {};
    std::atomic<bool> done{false};
    ~ScanResult() { modscan_free(&scan); }
};
struct Mods {
    std::vector<ModEntry> draft, saved, boot;
    bool boot_set = false;
    std::shared_ptr<ScanResult> scan;
} mods;
bool same_mods(const std::vector<ModEntry> &a, const std::vector<ModEntry> &b) {
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].on != b[i].on || strcmp(a[i].name, b[i].name))
            return false;
    return true;
}
bool mods_dirty() { return !same_mods(mods.draft, mods.saved); }
// The Cheats tab: each cheat on or off (cheats.h), applied while the game runs when the settings are saved
struct Cheats {
    std::vector<char> draft, saved;
    std::vector<std::string> ids;  // file and name: what an index means after the list was read again
    unsigned version = 0;
} cheat_tab;
bool cheats_dirty() { return cheat_tab.draft != cheat_tab.saved; }
std::string cheat_id(int i) { return std::string(cheats_file(i)) + '\t' + cheats_name(i); }
void load_cheats() {
    cheat_tab.draft.assign(cheats_count(), 0);
    for (int i = 0; i < cheats_count(); ++i)
        cheat_tab.draft[i] = cheats_on(i);
    cheat_tab.saved = cheat_tab.draft;
    cheat_tab.ids.clear();
    for (int i = 0; i < cheats_count(); ++i)
        cheat_tab.ids.push_back(cheat_id(i));
    cheat_tab.version = cheats_version();
}
// The list was read again with the menu open (Reload mods): the tab follows, with its unsaved changes
void follow_cheats() {
    if (cheat_tab.version == cheats_version())
        return;
    Cheats old = cheat_tab;
    load_cheats();
    for (size_t i = 0; i < cheat_tab.ids.size(); ++i)
        for (size_t j = 0; j < old.ids.size(); ++j)
            if (old.ids[j] == cheat_tab.ids[i]) {
                if (old.draft[j] != old.saved[j])
                    cheat_tab.draft[i] = old.draft[j];
                old.ids[j].clear();  // (two of one name: in order, as cheats_rescan pairs them)
                break;
            }
}
bool mods_restart() { return !same_mods(mods.saved, mods.boot); }
void load_mods() {
    ModEntry all[MODS_MAX];
    int n = mods_installed(all, MODS_MAX);
    mods.draft.assign(all, all + n);
    mods.saved = mods.draft;
    if (!mods.boot_set) {
        mods.boot = mods.draft;
        mods.boot_set = true;
    }
    mods.scan.reset();
}
void start_scan() {
    auto result = std::make_shared<ScanResult>();
    for (const auto &m : mods.draft)
        result->names.push_back(m.name);
    std::sort(result->names.begin(), result->names.end(),
              [](const std::string &a, const std::string &b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
    mods.scan = result;
    std::thread([result]() {
        std::vector<std::array<char, 128>> names;
        for (const auto &n : result->names) {
            names.emplace_back();
            snprintf(names.back().data(), 128, "%s", n.c_str());
        }
        modscan_run(reinterpret_cast<const char(*)[128]>(names.data()), (int)names.size(), &result->scan);
        result->done = true;
    }).detach();
}
int mod_index(const std::string &name) {
    for (int i = 0; i < (int)mods.draft.size(); ++i)
        if (name == mods.draft[i].name)
            return i;
    return -1;
}
// A mod's name as the menu shows it. The name is its folder's, as readdir gives it - in the ANSI code page on Windows
// (GBK on a Chinese one), where ImGui reads UTF-8 (a name in Chinese was ???) - and also the folder the mod loads from,
// so ModEntry keeps it as it is.
std::string mod_title(const std::string &name) {
    char buf[512];
    return plat_utf8_path(name.c_str(), buf, sizeof buf);
}
bool dirty();
// The tab that shows the build's version (MHGU_VERSION, the Makefile's VERSION) in the bottom right corner
constexpr int VERSION_PAGE = APP_PAGE;
struct GuideLayout {
    ImVec2 offset[4];
    ImVec2 version;  // where the build's version goes (VERSION_PAGE only)
    float height = 0;
};
GuideLayout guide_layout(float width) {
    GuideLayout layout;
    float f = ImGui::GetFontSize(), x = 0, y = 0;
    const char *labels[] = {"Navigation", "Confirm", "Back", "Save"};
    for (int i = 0; i < (s.view == View::RmMods ? 3 : 4); i++) {
        float item_width = f * 1.4f + ImGui::CalcTextSize(tr(labels[i])).x;
        if (x && x + item_width > width) {
            x = 0;
            y += f + ImGui::GetStyle().ItemSpacing.y;
        }
        layout.offset[i] = ImVec2(x, y);
        x += item_width + f;
    }
    if (s.page == VERSION_PAGE) {  // (at the right; on a line of its own when it doesn't fit after the guides)
        float version_width = ImGui::CalcTextSize(MHGU_VERSION).x;
        if (x + version_width > width)
            y += f + ImGui::GetStyle().ItemSpacing.y;
        layout.version = ImVec2(width - version_width, y);
    }
    layout.height = y + f;
    return layout;
}
// Touch mode's pinned footer: large Back and Save buttons in place of the controller guide glyphs. The Menu Options
// page keeps its version line above the buttons, as draw_guides puts it at the right of the guides.
float touch_footer_height() {
    float f = ImGui::GetFontSize();
    return std::ceil(f * (s.view == View::Main && s.page == VERSION_PAGE ? 4.5f : 3.2f));
}
// A row's help at the bottom, wrapped as ImGui wraps it (so its height is what CalcTextSize measured), with the
// warnings in it (shout) in bright red.
void draw_help(ImDrawList *draw, ImVec2 pos, ImU32 col, const std::string &text, float wrap,
               float bottom = FLT_MAX) {
    static const char *const shout[] = {"NOT FOR HDR400 DISPLAYS"};
    const ImU32 red = IM_COL32(255, 20, 20, 255);
    std::vector<bool> loud(text.size(), false);
    for (const char *en : shout)
        for (const char *w : {en, tr(en)})  // (English, and the menu's language)
            for (size_t at = text.find(w); at != std::string::npos; at = text.find(w, at + 1))
                for (size_t i = at; i < at + strlen(w); i++) loud[i] = true;
    ImFont *font = ImGui::GetFont();
    float size = ImGui::GetFontSize(), y = pos.y;
    const char *base = text.c_str(), *end = base + text.size();
    for (const char *line = base; line <= end;) {
        if (y + size > bottom) break;
        const char *nl = (const char *)memchr(line, '\n', (size_t)(end - line));
        const char *line_end = nl ? nl : end;
        const char *s = line;
        do {
            if (y + size > bottom) break;
            const char *eol = line_end > s ? ImFontCalcWordWrapPositionEx(font, size, s, line_end, wrap) : s;
            if (eol <= s && s < line_end) eol = s + 1;
            float x = pos.x;
            for (const char *a = s; a < eol;) {
                const char *b = a;
                bool l = loud[(size_t)(a - base)];
                while (b < eol && loud[(size_t)(b - base)] == l) b++;
                draw->AddText(font, size, ImVec2(x, y), l ? red : col, a, b);
                x += font->CalcTextSizeA(size, FLT_MAX, 0.f, a, b).x;
                a = b;
            }
            y += size;
            s = eol < line_end ? ImTextCalcWordWrapNextLineStart(eol, line_end) : line_end;
        } while (s < line_end);
        if (!nl || y + size > bottom) break;
        line = nl + 1;
    }
}

void draw_guides(ImGuiWindow *window, const GuideLayout &layout, float top) {
    auto *draw = window->DrawList;
    ImVec2 start(window->InnerRect.Min.x + ImGui::GetStyle().WindowPadding.x, top);
    ImU32 background = ImGui::GetColorU32(ImGuiCol_WindowBg) | IM_COL32_A_MASK;
    draw->AddRectFilled(ImVec2(window->InnerRect.Min.x, top - ImGui::GetStyle().ItemSpacing.y),
                        ImVec2(window->InnerRect.Max.x, top + layout.height), background);
    const int icons[] = {SettingsIcons::Dpad, SettingsIcons::Confirm, SettingsIcons::Back, SettingsIcons::Save};
    const char *labels[] = {"Navigation", "Confirm", "Back", "Save"};
    float f = ImGui::GetFontSize();
    for (int i = 0; i < (s.view == View::RmMods ? 3 : 4); i++) {
        ImVec2 pos(start.x + layout.offset[i].x, start.y + layout.offset[i].y);
        // (Save: the top face button, Y / X / triangle - Ctrl+S on the keyboard - greyed while there is nothing to save)
        SettingsIcons::draw(draw, pos, f, s.draft.button_icons, icons[i],
                            i == 3 ? 3
                                   : menu_confirm_position(menu_confirm_policy_now(), overlay_face_position(0),
                                                           overlay_face_position(1), i == 2));
        draw->AddText(ImVec2(pos.x + f * 1.4f, pos.y),
                      i == 3 && !dirty() ? theme().text_off : ImGui::GetColorU32(ImGuiCol_Text), tr(labels[i]));
    }
    if (s.page == VERSION_PAGE)
        draw->AddText(ImVec2(start.x + layout.version.x, start.y + layout.version.y), theme().text_dim, MHGU_VERSION);
}
bool confirmation() {
    return s.view == View::CloseChanges || s.view == View::Exit || s.view == View::Restart ||
           s.view == View::Reset || s.view == View::KeepScreens;
}
bool equal(const Config &a, const Config &b) {
#define SAME(f)                                                                                              \
    if (a.f != b.f)                                                                                          \
    return false
    SAME(display_mode);
    SAME(width);
    SAME(height);
    SAME(render_w);
    SAME(render_h);
    SAME(fps);
    SAME(background_fps);
    SAME(fsr);
    SAME(accel_preset);
    SAME(upscaler_method);
    SAME(fsr_quality);
    SAME(fsr_sharpness);
    SAME(fsr_objmotion);
    SAME(fsr_reactive);
    SAME(fsr_animsurf);
    SAME(framegen);
    SAME(vsync);
    SAME(shader_prewarm);
    SAME(jit);
    SAME(draw_distance);
    SAME(aniso);
    SAME(texture_dump);
    SAME(texture_pack);
    SAME(smooth_gradients);
    SAME(fix_kerning);
    SAME(fix_walk_cycle);
    SAME(bold_text);
    SAME(compat_mode);
    SAME(deck_fixes);
    SAME(hdr);
    SAME(hdr_peak);
    SAME(hdr_game);
    SAME(hdr_ui);
    SAME(hdr_tonemap);
    SAME(hdr_gamma);
    SAME(hdr_exposure);
    SAME(hdr_highlights);
    SAME(hdr_shadows);
    SAME(hdr_contrast);
    SAME(hdr_saturation);
    SAME(hdr_highlight_saturation);
    SAME(hdr_flare);
    SAME(hdr_bloom);
    SAME(hdr_scene);
    SAME(hdr_format);
    SAME(hdr_analysis);
    SAME(msaa);
    SAME(fxaa);
    SAME(fxaa_mode);
    SAME(face_buttons);
    SAME(stick_deadzone[0]);
    SAME(stick_deadzone[1]);
    SAME(camera_key_speed);
    SAME(stick_camera_smoothing);
    SAME(kbm_prompts);
    SAME(ldn_port);
    SAME(sync_small_monsters);
    SAME(allow_live_join);
    SAME(lag_compensation);
    SAME(late_join);
    SAME(accept_modded_damage);
    SAME(ldn_direct);
    SAME(ldn_autokick);
    SAME(ldn_friend_requests);
    SAME(ldn_friend_online_notices);
    SAME(ldn_friend_hub_notices);
    SAME(ldn_friend_status);
    SAME(ldn_ryu_serve);
    SAME(ldn_ryu_serve_port);
    SAME(ldn_room_serve);
    SAME(ldn_room_serve_port);
    SAME(ldn_room_host);
    SAME(bonus_content);
    SAME(backups_on);
    SAME(save_backups);
    SAME(village_in_hub);
    SAME(quest_hold_send);
    SAME(share_urgent);
    SAME(share_deviant);
    SAME(mouse_sensitivity);
    SAME(mouse_sensitivity_y);
    SAME(mouse_invert_y);
    SAME(mouse_smoothing);
    SAME(mouse_capture);
    SAME(menu_mouse);
    SAME(mouse_input);
    SAME(hybrid_input);
    SAME(lock_on);
    SAME(persistent_lock_on);
    SAME(aspect_ratio);
    SAME(fov);
    SAME(ui_anchor);
    SAME(background_input);
    SAME(combo_window);
    SAME(gyro);
    SAME(game_buttons);
    SAME(volume);
    SAME(mute_in_background);
    SAME(voice_mode);
    SAME(talk_button);
    SAME(mic_volume);
    SAME(noise_suppression);
    SAME(voice_volume);
    SAME(audio_output);
    SAME(button_icons);
    SAME(menu_theme);
    SAME(discord);
    SAME(discord_hunter);
    SAME(language);
    SAME(menu_scale);
    SAME(forge_scale);
    SAME(menu_confirm);
    SAME(confirm_exit);
    SAME(show_fps);
    SAME(streamer_mode);
    SAME(streamer_pad_position);
    SAME(streamer_pad_size);
    SAME(streamer_key_position);
    SAME(streamer_key_size);
    SAME(streamer_compact_keyboard);
    SAME(streamer_history);
    SAME(streamer_theme);
    SAME(streamer_pad_opacity);
    SAME(streamer_key_opacity);
    SAME(streamer_mouse_trail);
    SAME(streamer_privacy);
    if (strcmp(a.streamer_custom_bg, b.streamer_custom_bg) || strcmp(a.streamer_custom_accent, b.streamer_custom_accent) ||
        strcmp(a.streamer_custom_live, b.streamer_custom_live))
        return true;
    SAME(menu_chord);
    SAME(title_back_exit);
    SAME(show_battery);
    SAME(show_temperature);
    SAME(touch_enable);
    SAME(touch_hide_with_controller);
    SAME(touch_icon_set);
    SAME(touch_look);
    SAME(touch_opacity);
    SAME(touch_floating_left);
    SAME(touch_camera_speed);
    SAME(updates);
    SAME(update_notice);
    SAME(hp.village);
    SAME(hp.quests);
#undef SAME
    if (memcmp(a.binds, b.binds, sizeof a.binds))
        return false;
    if (memcmp(a.touch_combo, b.touch_combo, sizeof a.touch_combo) ||
        memcmp(a.touch_combo_name, b.touch_combo_name, sizeof a.touch_combo_name) ||
        memcmp(a.touch_combo_pad, b.touch_combo_pad, sizeof a.touch_combo_pad) ||
        memcmp(a.touch_combo_key, b.touch_combo_key, sizeof a.touch_combo_key))
        return false;
    if (strcmp(a.ldn_join, b.ldn_join) || strcmp(a.ldn_server, b.ldn_server) || strcmp(a.ldn_key, b.ldn_key) ||
        strcmp(a.chat_key, b.chat_key) || strcmp(a.pause_key, b.pause_key) || strcmp(a.forge_key, b.forge_key) || strcmp(a.controller, b.controller) || strcmp(a.save_dir, b.save_dir) || strcmp(a.save_location, b.save_location) || strcmp(a.backup_location, b.backup_location) || strcmp(a.game_dir, b.game_dir))
        return false;
    if (strcmp(a.ldn_ryu_servers, b.ldn_ryu_servers) || strcmp(a.ldn_ryu_host, b.ldn_ryu_host) ||
        strcmp(a.ldn_ryu_pass, b.ldn_ryu_pass) || strcmp(a.ldn_room_server, b.ldn_room_server) ||
        strcmp(a.ldn_room_pass, b.ldn_room_pass) || strcmp(a.ldn_room_nick, b.ldn_room_nick) ||
        strcmp(a.audio_device, b.audio_device))
        return false;
#ifdef MHGU_DUAL_SCREEN
    if (a.second_display != b.second_display || strcmp(a.bottom_panels, b.bottom_panels) || a.bottom_background != b.bottom_background ||
        strcmp(a.bottom_wallpaper, b.bottom_wallpaper) || a.bottom_window != b.bottom_window || a.swap_screens != b.swap_screens)
        return false;
#endif
    for (int n = 0; n < 4; ++n)
        if (a.hp.scale[n] != b.hp.scale[n])
            return false;
    for (int i = 0; i < a.hp.quests; ++i) {
        if (a.hp.quest[i].quest != b.hp.quest[i].quest)
            return false;
        for (int n = 0; n < 4; ++n)
            if (a.hp.quest[i].scale[n] != b.hp.quest[i].scale[n])
                return false;
    }
    return true;
}
bool actions_dirty() { return memcmp(&acts().draft, &acts().saved, sizeof(ActProfile)) != 0; }
bool can_save_here() {
    return s.view == View::Main || s.view == View::ForgeMods || s.view == View::RmSettings || s.view == View::RmList;
}
bool dirty() { return !equal(s.draft, s.saved) || mods_dirty() || cheats_dirty() || actions_dirty() || rm_ui_dirty(); }
bool pending_text() {
    bool editing = s.view == View::Keyboard;
    for (const auto &o : s.origins)
        editing |= o.view == View::Keyboard;
    return editing && s.keyboard.buffer != s.keyboard.original;
}
std::string quest_id(int index) { return "quest." + std::to_string(s.quest_keys[index]); }
void quest_keys() {
    for (int i = 0; i < s.draft.hp.quests; ++i)
        s.quest_keys[i] = s.next_quest_key++;
}
void focus(const std::string &id) {
    s.focus = id;
    s.focus_request = true;
}
void close_dropdown() {
    if (!s.dropdown.open)
        return;
    s.dropdown.open = false;
    focus(s.dropdown.row);
}
void push(View view, const std::string &first) {
    s.dropdown.open = false;
    auto *root = ImGui::FindWindowByName("Settings##main");
    s.origins.push_back({s.view, s.focus, root ? root->Scroll.y : 0});
    s.view = view;
    focus(first);
    s.error.clear();
    s.restore_scroll = true;
    s.scroll = 0;
    ImGui::ClearActiveID();
}
void pop() {
    s.dropdown.open = false;
    if (s.origins.empty()) {
        s.view = View::Main;
        s.focus.clear();
    } else {
        auto o = s.origins.back();
        s.origins.pop_back();
        s.view = o.view;
        focus(o.focus);
        s.scroll = o.scroll;
    }
    s.restore_scroll = true;
    s.error.clear();
    ImGui::ClearActiveID();
}
void first_page(int page) {
    s.dropdown.open = false;
    s.page = page;
    s.view = View::Main;
    s.origins.clear();
    s.focus.clear();
    s.focus_request = true;
    s.restore_scroll = true;
    s.scroll = 0;
    s.error.clear();
}
#ifdef MHGU_OHOS
// ---- Chinese phone layout (OHOS): match the Android phone menu layout. Everything here is presentation only;
// the page index still drives the same settings via page_rows()/first_page() as every other platform. ----
// Display names for the (unchanged) pages, keyed by the same index as `pages[]` below. The old phone menu shows
// eight Chinese tabs; the new base has ten pages, so the extra ones (Friends/Misc/Menu Options/OHOS) keep their
// own names rather than being merged - no page's function changes.
const char *ohos_tab_name(int page) {
    switch (page) {
    case 0: return tr("Display");          // 显示
    case 1: return tr("Graphics & Audio"); // 画面与音频
    case 2: return tr("Controls");         // 控制
    case 3: return tr("Multiplayer");      // 联机
    case 4: return tr("Friends");          // 好友
    case 5: return tr("Misc");             // 杂项
    case 6: return tr("Mods & Cheats");    // 模组与金手指
    case 7: return tr("Cheats");           // 金手指
    case 8: return tr("Menu Options");     // 菜单选项
    case 9: return tr("Touch");            // 触屏（TOUCH_PAGE）
    case 10: return tr("HMOS");            // HMOS 页（ANDROID_PAGE，平台自己的设置）
    default: return tr("System");
    }
}
// The subtitle under the page name in the top band ("... / Quality" in the old screenshot): the first section
// header of the current page, when there is one.
const char *ohos_page_subtitle(int page) {
    switch (page) {
    case 0: return tr("Display");
    case 1: return tr("Quality");           // 质量 (Graphics page's first section)
    case 2: return tr("Controls");
    case 3: return tr("Network");
    case 6: return tr("Mods");
    case 7: return tr("Cheats");
    case 9: return tr("Touch");            // TOUCH_PAGE
    case 10: return tr("App files");       // ANDROID/OHOS 页的第一节
    default: return "";
    }
}
#endif
void discard() {
    s.draft = s.saved;
    acts().draft = acts().saved;
    mods.draft = mods.saved;
    cheat_tab.draft = cheat_tab.saved;
    rm_ui_discard();
    quest_keys();
    s.error.clear();
    s.saved_notice = false;
}
#ifdef MHGU_DUAL_SCREEN
// [Dual Screen] SwapScreens changed by Save (applied at once): KeepScreens asks whether to keep it for 15 seconds.
// (over the tab, whatever dialog the Save came from: Keep or Go back returns to the tab)
constexpr uint64_t KEEP_SCREENS_MS = 15000;
void screens_ask(int previous) {
    s.screens_prev = previous;
    s.screens_until = SDL_GetTicks() + KEEP_SCREENS_MS;
    s.view = View::Main;
    s.origins.clear();
    s.focus = "dual.swap";  // (where Keep or Go back returns to)
    push(View::KeepScreens, "screens.keep");
}
// Back to the screens as they were: in the ini too (only SwapScreens: nothing else changed since that Save)
void screens_revert() {
    if (s.screens_prev < 0)
        return;
    int prev = s.screens_prev;
    s.screens_prev = -1;
    g_config.swap_screens = s.draft.swap_screens = s.saved.swap_screens = prev;
    config_second_display_request();  // (applied by the UI thread: nvn/vulkan/second_display_android.c)
    char error[512];
    Config c = s.saved;
    if (!config_save(&c, error, sizeof error))
        s.error = settings_text(s.draft.language, error);
    if (s.view == View::KeepScreens)
        pop();
}
void screens_keep() {
    s.screens_prev = -1;
    if (s.view == View::KeepScreens)
        pop();
}
bool screens_asking() { return s.screens_prev >= 0; }
// Each frame, open or not: the time up (or the menu closed without Keep) goes back
void screens_tick(bool open) {
    if (s.screens_prev >= 0 && (!open || SDL_GetTicks() >= s.screens_until))
        screens_revert();
}
#else
bool screens_asking() { return false; }
#endif
void ask_back(bool *open) {
    if (!s.dragged_mod.empty()) {
        s.dragged_mod.clear();
        ImGui::ClearActiveID();
        return;
    }
#ifdef MHGU_DUAL_SCREEN
    if (s.view == View::KeepScreens) {  // (Back is Revert)
        screens_revert();
        return;
    }
#endif
    if (s.dropdown.open)
        close_dropdown();
    else if (s.view != View::Main) {
        if (s.view == View::Move) {
            s.move_position = s.move_start;
            s.position_override = true;
        }
        pop();
    } else if (dirty())
        push(View::CloseChanges, "dialog.cancel");
    else
        *open = false;
}
void keyboard(const std::string &title, const std::string &initial, size_t cap,
              std::function<bool(const std::string &, std::string &)> commit, Editor editor = Editor::Keys) {
    s.keyboard = {title, initial, initial, initial.size(), cap, false, false, std::move(commit), editor};
    push(View::Keyboard, editor == Editor::Paste ? "key.paste" : editor == Editor::ComboName ? "key.accept" : "key.0");
    if (editor == Editor::ComboName)
        ImGui::ActivateItemByID(ImGui::GetID("##combo-name"));
}
void insert(const std::string &text);
void paste_clipboard() {
    char *clip = SDL_GetClipboardText();
    if (clip) {
        insert(clip);
        SDL_free(clip);
    }
}
void insert(const std::string &text) {
    if (s.keyboard.select_all) {
        s.keyboard.buffer.clear();
        s.keyboard.cursor = 0;
        s.keyboard.select_all = false;
    }
    if (s.keyboard.buffer.size() + text.size() > s.keyboard.capacity)
        return;
    s.keyboard.buffer.insert(s.keyboard.cursor, text);
    s.keyboard.cursor += text.size();
    s.error.clear();
}
void erase_previous() {
    if (s.keyboard.select_all) {
        s.keyboard.buffer.clear();
        s.keyboard.cursor = 0;
        s.keyboard.select_all = false;
        return;
    }
    if (!s.keyboard.cursor)
        return;
    size_t begin = s.keyboard.cursor - 1;
    while (begin && (static_cast<unsigned char>(s.keyboard.buffer[begin]) & 0xc0) == 0x80)
        --begin;
    s.keyboard.buffer.erase(begin, s.keyboard.cursor - begin);
    s.keyboard.cursor = begin;
    s.error.clear();
}
bool accept_keyboard() {
    if (!s.keyboard.commit(s.keyboard.buffer, s.error))
        return false;
    pop();
    return true;
}
// The row's choices in a dropdown under it; selected: the one it has now (-1: none of them)
void choices(const Row &row, std::vector<std::string> names, int selected, std::function<void(int)> set) {
    int first = std::clamp(selected, 0, (int)names.size() - 1);
    s.dropdown = {true, false, false, row.id, std::move(names), selected, std::move(set), {}};
    focus("choice." + std::to_string(first));
}
// What the settings table (config.c g_settings) says of a setting: does it need a restart, a number's range. ini():
// the key a row is for (its restart mark and its help)
const char *ini(const char *key) { return key; }
bool cold(const char *key) { return key && config_restart_key(key); }
float lo(const char *key) { float a = 0, b = 0; config_range(key, &a, &b); return a; }
float hi(const char *key) { float a = 0, b = 0; config_range(key, &a, &b); return b; }
void keyed(Row &r, const char *key) {
    r.key = key ? key : "";
    r.cold = cold(key);
}
void add_bool(std::vector<Row> &rows, const char *id, const char *name, int *value, const char *key = nullptr) {
    Row r;
    r.id = id;
    r.title = tr(name);
    keyed(r, key);
    r.value = tr(*value ? "On" : "Off");
    r.adjust = [value](int d) { *value = d > 0 ? 1 : 0; };
    r.activate = [value]() { *value = !*value; };
    rows.push_back(std::move(r));
}
void add_choice(std::vector<Row> &rows, const char *id, const char *name, int selected,
                const std::vector<std::string> &names, std::function<void(int)> set, const char *key = nullptr) {
    Row r;
    r.id = id;
    r.title = tr(name);
    r.value = names[std::clamp(selected, 0, (int)names.size() - 1)];
    keyed(r, key);
    r.adjust = [selected, names, set](int d) { set((selected + d + (int)names.size()) % (int)names.size()); };
    Row copy = r;
    r.menu = true;
    r.activate = [copy, names, selected, set]() { choices(copy, names, selected, set); };
    rows.push_back(std::move(r));
}
void add_number(std::vector<Row> &rows, const std::string &id, const std::string &name,
                std::function<double()> get, std::function<void(double)> set, double low, double high,
                double step, bool integral, const char *key = nullptr,
                std::function<bool(double, std::string &)> check = {}) {
    char text[64];
    snprintf(text, sizeof text, integral ? "%.0f" : "%.2f", get());
    Row r;
    r.id = id;
    r.title = name;
    r.value = text;
    keyed(r, key);
    r.adjust = [get, set, low, high, step, check](int d) {
        double v = std::clamp(get() + d * step, low, high);
        std::string error;
        for (int attempts = 0; attempts <= HP_QUESTS_MAX; ++attempts) {
            if (!check || check(v, error)) {
                set(v);
                break;
            }
            double next = std::clamp(v + d * step, low, high);
            if (next == v)
                break;
            v = next;
        }
    };
    rows.push_back(std::move(r));
}
void number(std::vector<Row> &r, const char *id, const char *name, int *p, int low, int high, int step = 1,
            const char *key = nullptr) {
    add_number(
        r, id, tr(name), [p]() { return (double)*p; }, [p](double v) { *p = (int)v; }, low, high, step, true,
        key);
}
// The largest window the screens can show (the Resolution rows' range): the displays' desktop sizes and fullscreen
// modes (DSR / VSR ones included), at most the file's 16384; 16384 when no display is known
void screen_max(int &w, int &h) {
    static int mw, mh;
    if (!mw) {
        int n = 0;
        SDL_DisplayID *ids = SDL_GetDisplays(&n);
        for (int i = 0; ids && i < n; ++i) {
            if (const SDL_DisplayMode *d = SDL_GetDesktopDisplayMode(ids[i]))
                mw = std::max(mw, d->w), mh = std::max(mh, d->h);
            int m = 0;
            SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(ids[i], &m);
            for (int k = 0; modes && k < m; ++k)
                mw = std::max(mw, modes[k]->w), mh = std::max(mh, modes[k]->h);
            SDL_free(modes);
        }
        SDL_free(ids);
        if (mw < 320 || mh < 180)
            mw = mh = 16384;
        mw = std::min(mw, 16384), mh = std::min(mh, 16384);
    }
    w = mw, h = mh;
}
void number(std::vector<Row> &r, const std::string &id, const std::string &name, float *p, float low,
            float high, float step, const char *key = nullptr) {
    add_number(
        r, id, name, [p]() { return (double)*p; }, [p](double v) { *p = (float)v; }, low, high, step, false,
        key);
}
// A section's title between the rows (not selectable)
void header(std::vector<Row> &rows, const std::string &id, const std::string &title) {
    Row r;
    r.id = id;
    r.title = title;
    r.header = true;
    r.enabled = false;
    rows.push_back(std::move(r));
}
// A gap between groups of rows (a header without a title)
void spacer(std::vector<Row> &rows, const std::string &id) { header(rows, id, ""); }
void action(std::vector<Row> &rows, const std::string &id, const std::string &name, std::function<void()> fn,
            bool enabled = true) {
    Row r;
    r.id = id;
    r.title = name;
    r.action = true;
    r.activate = std::move(fn);
    r.enabled = enabled;
    rows.push_back(std::move(r));
}
// Two buttons side by side on one line: left / right move between them, up / down leave the line (navigate)
void button_pair(std::vector<Row> &rows, const std::string &id, const std::string &left, std::function<void()> a,
                 const std::string &right, std::function<void()> b, const std::string &help) {
    action(rows, id + ".1", left, std::move(a));
    rows.back().pair = 1, rows.back().help = help;
    action(rows, id + ".2", right, std::move(b));
    rows.back().pair = 2, rows.back().help = help;
}
// This version's release notes (Application: What's new): update/changelog.txt, which the updater writes when it installs
// a release (updater/updater.c save_changelog), as plain text after the version on its first line. Empty: there are
// none, or they are another version's (a release installed by hand). Read once: only the updater changes the file.
const std::string &changelog() {
    static std::string notes;
    static bool read = false;
    if (!read) {
        read = true;
        size_t n = 0;
        char *data = (char *)SDL_LoadFile("update/changelog.txt", &n);
        if (data) {
            std::string all(data, n);
            SDL_free(data);
            size_t nl = all.find('\n');
            std::string version = all.substr(0, nl);
            if (!version.empty() && version.back() == '\r')
                version.pop_back();
            if (nl != std::string::npos && version == MHGU_VERSION)
                notes = all.substr(nl + 1);
        }
    }
    return notes;
}
// The notes in a box under the view's title, at most room high: it scrolls with the mouse wheel, up / down (the D-pad,
// the left stick, the arrow keys) and Page Up / Page Down. "- " lines are bullets, indented by their leading spaces.
void changelog_box(float room) {
    const std::string &notes = changelog();
    float font = ImGui::GetFontSize();
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, std::max(room, font * 6)));
    if (ImGui::BeginChild("##changelog", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoNav)) {
        for (size_t i = 0; i < notes.size();) {
            size_t j = notes.find('\n', i);
            if (j == std::string::npos)
                j = notes.size();
            std::string line = notes.substr(i, j - i);
            i = j + 1;
            size_t lead = line.find_first_not_of(" \t");
            if (lead == std::string::npos) {
                ImGui::Dummy(ImVec2(1, font * .4f));
                continue;
            }
            int spaces = 0;
            for (size_t k = 0; k < lead; ++k)
                spaces += line[k] == '\t' ? 4 : 1;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (spaces + 2) / 4 * font * 1.5f);
            if (!line.compare(lead, 2, "- ")) {
                ImGui::Bullet();  // (it stays on the line: the text wraps under its own first word)
                ImGui::TextWrapped("%s", line.c_str() + lead + 2);
            } else
                ImGui::TextWrapped("%s", line.c_str() + lead);
        }
        float dy = 0, step = font * 25 * ImGui::GetIO().DeltaTime;
        if (ImGui::IsKeyDown(ImGuiKey_DownArrow) || ImGui::IsKeyDown(ImGuiKey_GamepadDpadDown) ||
            ImGui::IsKeyDown(ImGuiKey_GamepadLStickDown))
            dy += step;
        if (ImGui::IsKeyDown(ImGuiKey_UpArrow) || ImGui::IsKeyDown(ImGuiKey_GamepadDpadUp) ||
            ImGui::IsKeyDown(ImGuiKey_GamepadLStickUp))
            dy -= step;
        if (ImGui::IsKeyPressed(ImGuiKey_PageDown))
            dy += ImGui::GetWindowHeight() * .9f;
        if (ImGui::IsKeyPressed(ImGuiKey_PageUp))
            dy -= ImGui::GetWindowHeight() * .9f;
        if (dy)
            ImGui::SetScrollY(std::clamp(ImGui::GetScrollY() + dy, 0.f, ImGui::GetScrollMaxY()));
    }
    ImGui::EndChild();
}
// A text setting (a char array of the draft, size bytes); shown: its row's value.
// check, when set, refuses the typed text after config_validate (for a format config_validate cannot judge).
void text(std::vector<Row> &rows, const char *id, const char *name, char *field, size_t size, const std::string &shown,
          const char *key, Editor editor = Editor::Keys, std::function<bool(const char *, std::string &)> check = {}) {
    size_t at = (size_t)(field - (char *)&s.draft);
    Row r;
    r.id = id;
    r.title = tr(name);
    r.value = shown;
    keyed(r, key);
    const std::string title = r.title, rid = r.id;
    r.activate = [title, rid, at, size, editor, check]() {
        // While the streamer privacy mask is on, editing a save/backup folder starts blank: the real path is not shown.
        const bool hide_path = (rid == "save.location" || rid == "backup.location") && privacy_masked();
        const std::string initial = hide_path ? std::string() : std::string((char *)&s.draft + at);
        keyboard(title, initial, size - 1,
                 [at, size, check](const std::string &typed, std::string &error) {
                     Config temp = s.draft;
                     SDL_strlcpy((char *)&temp + at, typed.c_str(), size);
                     char why[512];
                     if (!config_validate(&temp, why, sizeof why)) {
                         error = settings_text(s.draft.language, why);
                         return false;
                     }
                     if (check && !check(typed.c_str(), error))
                         return false;
                     s.draft = temp;
                     return true;
                 }, editor);
    };
    rows.push_back(std::move(r));
}
// The hub server and key being edited, checked on request (runtime/net/ldn.c); the value: the server's last known
// state, from the check or from the game's own searches and hubs
void hub_check(std::vector<Row> &rows) {
    int ms = -1, hubs = -1;
    std::string state;
    switch (ldn_hub_status(s.draft.ldn_server, s.draft.ldn_key, &ms, &hubs)) {
    case HUB_CHECKING: state = tr("Checking..."); break;
    case HUB_OFF: state = tr("Off"); break;
    case HUB_ONLINE:
        state = hubs >= 0 ? fmt("Online, %d ms, %d hub(s)", ms, hubs) : ms >= 0 ? fmt("Online, %d ms", ms) : tr("Online");
        break;
    case HUB_NOT_FOUND: state = tr("Not found"); break;
    case HUB_UNREACHABLE: state = tr("Unreachable"); break;
    case HUB_LOST: state = tr("Connection lost"); break;
    case HUB_NO_ANSWER: state = tr("No answer"); break;
    case HUB_BUSY: state = tr("Busy"); break;
    case HUB_VERSION: state = tr("Other version"); break;
    case HUB_REFUSED: state = tr("Refused"); break;
    default: state = tr("Not checked"); break;
    }
    Row r;
    r.id = "server.check";
    r.title = tr("Check hub server");
    r.help = tr("Asks the hub server above whether it answers, with the matchmaking key above: how long it takes, and how many hubs it lists.");
    r.value = state;
    r.activate = []() { ldn_hub_check(s.draft.ldn_server, s.draft.ldn_key); };
    rows.push_back(std::move(r));
}
// Session codes and friends (runtime/net/ldn.c, link version 4): the code of the hub you're in and the friend code to
// share (Confirm copies them), join by code, and the friends with what they're doing (Confirm on one in a hub joins
// it the way a code does). Remove friends turns Confirm on a friend into removing it. Offline friends have a submenu of
// their own (View::OfflineFriends), so a long list doesn't bury the ones you can play with.
bool removing;  // (Remove friends: on the Friends tab and in Offline friends alike)
// The session code of the hub you're in as the friends list has them (no dash), "" when none
std::string my_hub_code() {
    char code[32] = "";
    if (!ldn_session_code(code, sizeof code)) return "";
    std::string raw;
    for (const char *c = code; *c; c++)
        if (*c != '-') raw += *c;
    return raw;
}
// A friend's row; after removing one the focus goes to the Remove friends row given (the removed row is gone). A friend
// in the hub you're in has nothing to join. Confirm joins a friend's hub; while you host one (invite: ldn_can_invite),
// it invites a friend online who has no hub to join to yours.
void friend_row(std::vector<Row> &rows, const LdnFriend &f, const char *remove_row, const std::string &my_hub,
                bool invite = false) {
    Row r;
    r.id = std::string("friend.") + f.code;
    r.title = f.name;
    bool here = f.hub[0] && !SDL_strcasecmp(f.hub, my_hub.c_str());
    bool hub = f.hub[0] && !here;
    invite = invite && !hub && !here && f.mutual && f.state != LDN_FRIEND_OFFLINE && f.state != LDN_FRIEND_UNKNOWN;
    switch (f.state) {
    case LDN_FRIEND_ONLINE: r.value = invite ? tr("Online (Confirm invites)") : tr("Online"); break;
    case LDN_FRIEND_BUSY: r.value = invite ? tr("Do not disturb (Confirm invites)") : tr("Do not disturb"); break;
    case LDN_FRIEND_HOSTING:
        r.value = f.invites_us && hub ? tr("Invites you (Confirm joins)")
                : hub                 ? tr("Hosting a hub (Confirm joins)")
                                      : tr("Hosting a hub");
        break;
    case LDN_FRIEND_IN_HUB: r.value = hub ? tr("In a hub (Confirm joins)") : tr("In a hub"); break;
    case LDN_FRIEND_OFFLINE: r.value = tr("Offline"); break;
    default: r.value = "..."; break;
    }
    if (here) r.value = tr("In your hub");
    if (invite && f.invited) r.value = tr("Invited to your hub");
    if (removing) r.value = tr("Confirm removes");
    r.help = privacy_code(f.code);
    std::string fc = f.code, hc = f.hub, after = remove_row;
    r.enabled = removing || hub || invite;
    r.activate = [fc, hc, after, invite]() {
        if (removing) {
            ldn_friend_remove(fc.c_str());
            focus(after);
        } else if (!hc.empty())
            ldn_join_code(hc.c_str(), nullptr);
        else if (invite)
            ldn_friend_invite(fc.c_str());
    };
    rows.push_back(std::move(r));
}
void remove_friends_row(std::vector<Row> &rows, const char *id) {
    action(rows, id, tr(removing ? "Done removing" : "Remove friends"), []() { removing = !removing; });
}
// The Offline friends submenu: Remove friends first (the friends' rows are disabled unless removing), Back last
void offline_friends_rows(std::vector<Row> &rows) {
    static LdnFriend list[LDN_FRIENDS_MAX];
    int n = ldn_friends(list, LDN_FRIENDS_MAX, nullptr);
    remove_friends_row(rows, "offline.remove");
    for (int i = 0; i < n; i++)
        if (list[i].state == LDN_FRIEND_OFFLINE) friend_row(rows, list[i], "offline.remove", "");
    action(rows, "offline.back", tr("Back"), []() { pop(); });
}
void friends_rows(std::vector<Row> &rows) {
    static uint64_t copied_at;
    static std::string copied;
    auto copy_row = [&](const char *id, const char *title, const std::string &code, const char *none, const char *help) {
        Row r;
        r.id = id;
        r.title = tr(title);
        bool shown = !copied.empty() && copied == code && SDL_GetTicks() - copied_at < 2000;
        r.value = code.empty() ? std::string(tr(none)) : shown ? std::string(tr("Copied")) : privacy_code(code);
        r.help = tr(help);
        r.enabled = !code.empty();
        r.activate = [code]() {
            if (code.empty()) return;
            SDL_SetClipboardText(code.c_str());
            copied = code, copied_at = SDL_GetTicks();
        };
        rows.push_back(std::move(r));
    };
    header(rows, "codes.header", tr("Session Codes"));
    char code[32] = "";
    copy_row("code.mine", "Session code", ldn_session_code(code, sizeof code) ? code : "", "No hub",
             "The code of the hub you host or joined through the hub server. Others enter it in Join by code to find the hub, with or without your matchmaking key. Confirm copies it.");
    Row j;
    j.id = "code.join";
    j.title = tr("Join by code");
    switch (ldn_invite_state(code, sizeof code)) {
    case LDN_INVITE_SEARCHING: j.value = tr("Searching..."); break;
    case LDN_INVITE_READY: j.value = fmt("%s: in Join Hub", privacy_code(code).c_str()); break;
    case LDN_INVITE_NOT_FOUND: j.value = fmt("%s: no such hub", privacy_code(code).c_str()); break;
    case LDN_INVITE_OLD_SERVER: j.value = tr("The hub server is too old"); break;
    case LDN_INVITE_FAILED: j.value = tr("No answer"); break;
    default: j.value = tr("Enter a code"); break;
    }
    j.help = tr("Enter a hub's session code: the hub server finds the hub, and the game joins it right away, or once you're back in a town. If that fails, it comes first in Join Hub for the next 10 minutes.");
    j.activate = []() {
        keyboard(tr("Join by code"), "", 12, [](const std::string &typed, std::string &error) {
            if (ldn_join_code(typed.c_str(), nullptr)) return true;
            error = tr("That is not a session code: 8 letters and digits.");
            return false;
        });
    };
    rows.push_back(std::move(j));

    header(rows, "friends.header", tr("Friends"));
    add_choice(rows, "friend.status", "Your status", s.draft.ldn_friend_status,
               {tr("Online"), tr("Do not disturb"), tr("Appear offline")}, [](int v) { s.draft.ldn_friend_status = v; },
               ini("FriendStatus"));
    rows.back().help = tr("What your friends see of you. Online: what you're doing, and they can join your hub. Do not disturb: you show as online, but friends can't join your hub from their Friends tab or Discord, and no friend notices pop up for you. Appear offline: you look offline to your friends while you still see them.");
    add_bool(rows, "friend.requests", "Friend requests", &s.draft.ldn_friend_requests, ini("FriendRequests"));
    rows.back().help = tr("Players can send you friend requests, and the other hunters in your hub see your friend code to add you. A request you reject stays rejected until the game restarts, unless you add that player yourself. Off: no requests, and your code isn't shared in hubs; you can still add friends by their code.");
    add_bool(rows, "friend.online", "Friend online notices", &s.draft.ldn_friend_online_notices, ini("FriendOnlineNotices"));
    rows.back().help = tr("A notice when one of your friends comes online.");
    add_bool(rows, "friend.hubs", "Friend hub notices", &s.draft.ldn_friend_hub_notices, ini("FriendHubNotices"));
    rows.back().help = tr("A notice when one of your friends opens a hub. The Friends tab still shows who is hosting.");
    char mine[32];
    ldn_my_friend_code(mine, sizeof mine);
    copy_row("friend.mine", "Your friend code", mine, "None",
             "Give this code to friends to add you. You see each other once both of you added the other. It is kept with your saves. Confirm copies it.");
    action(rows, "friend.add", tr("Add a friend"), []() {
        keyboard(tr("Friend code and name"), "", 60, [](const std::string &typed, std::string &error) {
            if (const char *why = ldn_friend_add(typed.c_str())) {
                error = tr(why);
                return false;
            }
            return true;
        });
    });
    rows.back().help = tr("Their friend code, then a space and the name you want to see for them (for example ABCD-EFGH-JKMN-PQRS Mia).");
    // friend requests: Accept adds them, Reject keeps them out until the game restarts
    LdnRequest reqs[8];
    int nr = ldn_friend_requests(reqs, 8);
    for (int i = 0; i < nr; i++) {
        std::string code = reqs[i].code, name = reqs[i].name;
        // (the request's rows go once answered: the focus moves to Add a friend, above the friends; a friend's own row
        // can't take it while it has no hub to join, being disabled)
        action(rows, "req.accept." + code, fmt("Accept %s", name.c_str()), [code]() {
            ldn_friend_request_answer(code.c_str(), true);
            focus("friend.add");
        });
        rows.back().help = tr("A friend request: they added you. Accept adds them to your friends list.");
        action(rows, "req.reject." + code, fmt("Reject %s", name.c_str()), [code]() {
            ldn_friend_request_answer(code.c_str(), false);
            focus("friend.add");
        });
        rows.back().help = tr("Their request stays rejected until the game restarts, unless you add them yourself.");
    }
    // the other hunters in this hub (games that shared their friend code): Confirm adds one, which sends them a request.
    // Friends among them are left to the friends list below.
    LdnHunter hunters[8];
    int nh = ldn_hub_hunters(hunters, 8);
    bool hub_header = false;
    for (int i = 0; i < nh; i++) {
        if (hunters[i].state == LDN_HUNTER_FRIEND) continue;
        if (!hub_header) header(rows, "hunters.header", tr("Hunters in your hub")), hub_header = true;
        Row r;
        r.id = std::string("hunter.") + hunters[i].code;
        r.title = hunters[i].name;
        r.value = hunters[i].state == LDN_HUNTER_ADDED ? tr("Request sent") : tr("Add friend");
        r.help = tr("A hunter in your hub. Confirm adds them as a friend: they get a friend request, and once they accept you see each other.");
        r.enabled = hunters[i].state == LDN_HUNTER_ADD;
        std::string typed = std::string(hunters[i].code) + " " + hunters[i].name;
        r.activate = [typed]() {  // (the row turns disabled once added: the focus to Add a friend)
            ldn_friend_add(typed.c_str());
            focus("friend.add");
        };
        rows.push_back(std::move(r));
    }
    // the friends list: the ones online (or not known yet) here, the offline ones in their own submenu
    static LdnFriend list[LDN_FRIENDS_MAX];
    int server = HUB_UNKNOWN;
    int n = ldn_friends(list, LDN_FRIENDS_MAX, &server);
    if (!n && !removing)
        return;
    header(rows, "friends.list.header", tr("Friends list"));
    if (server != HUB_ONLINE && server != HUB_UNKNOWN) {
        Row w;
        w.id = "friend.server";
        w.title = tr("Hub server");
        w.value = server == HUB_OFF ? tr("No hub server") : server == HUB_VERSION ? tr("The hub server is too old")
                                                                                 : tr("Hub server unreachable");
        w.warn = true;
        w.enabled = false;
        rows.push_back(std::move(w));
    }
    int shown = 0, offline = 0;
    std::string my_hub = my_hub_code();
    bool invite = ldn_can_invite();
    for (int i = 0; i < n; i++) {
        if (list[i].state == LDN_FRIEND_OFFLINE)
            offline++;
        else
            friend_row(rows, list[i], "friend.remove", my_hub, invite), shown++;
    }
    if (!shown && n) {
        Row none;
        none.id = "friend.none";
        none.title = tr("No friends online");
        none.enabled = false;
        rows.push_back(std::move(none));
    }
    if (offline) {
        action(rows, "friend.offline", std::string(tr("Offline friends")) + " (" + std::to_string(offline) + ")",
               []() { push(View::OfflineFriends, "offline.remove"); });
        rows.back().help = tr("Your friends who aren't playing online right now, and the ones who haven't added you back yet.");
    }
    if (shown || removing)
        remove_friends_row(rows, "friend.remove");
}
// The keybinds' rows (config.h BIND_*): what each is called
const char *const bind_titles[BINDS] = {"Move forward", "Move back", "Move left", "Move right", "Walk", "A", "B", "X",
                                        "Y", "L", "R", "ZL", "ZR", "Plus", "Minus", "D-pad up", "D-pad down",
                                        "D-pad left", "D-pad right", "Left stick click", "Right stick click",
                                        "Item left", "Item right"};
const int CAPTURE_CHAT = -1, CAPTURE_PAUSE = -2, CAPTURE_FORGE = -3, CAPTURE_TALK = -4;  // (s.capture_bind: the chat
                                                                                           // key, pause, Forge, push-to-talk)
// What else a key (or KEY_MOUSE + a mouse button) does: one of the recomp's own keys (keymap.h), a keybind other than
// skip, the chat key, the pause key or the Forge menu's key (but skip's own: CAPTURE_*); nullptr: nothing
const char *key_use(int code, int skip) {
    if (const char *use = code < KEY_MOUSE ? key_reserved(code) : nullptr)
        return tr(use);
    for (int i = 0; i < BINDS; i++)
        for (int k = 0; k < BIND_KEYS; k++)
            if (i != skip && (s.draft.binds[i][k] == code || (config_mod_bound(i) && config_live_bind(i, k) == code)))
                return tr(bind_titles[i]);
    if (skip != CAPTURE_CHAT && code == (int)SDL_GetScancodeFromName(s.draft.chat_key))
        return tr("Chat key");
    if (skip != CAPTURE_PAUSE && code == (int)SDL_GetScancodeFromName(s.draft.pause_key))
        return tr("Pause/Suspend");
    if (skip != CAPTURE_FORGE && code == (int)SDL_GetScancodeFromName(s.draft.forge_key))
        return tr("Forge menu");
    if (skip != CAPTURE_TALK && s.draft.voice_mode == 2 && code == (int)SDL_GetScancodeFromName(s.draft.talk_key))
        return tr("Talk key");
    return nullptr;
}
// Choosing a key: for a keybind (BIND_*, add: its second key), the chat key, the pause key or the Forge menu's key
// (CAPTURE_*)
void capture(int bind, bool add) {
    acts().capture = -1;
    s.capture_combo = -1;
    s.capture_bind = bind;
    s.capture_add = add;
    s.capture_from_actions = s.view == View::Actions;
    captured_key = -1;
    push(View::KeyCapture, "capture.cancel");
}
// [Controls] Controller: Automatic, a connected controller, the one saved (when it is not connected), or "Press a
// button on it": the next controller pressed (View::PadPick). Two of one model are told apart by their numbers, or by
// pressing a button on the one wanted.
size_t controller_id_len(const char *v) {  // (as runtime/host_input.c: "<vendor>:<product> <key>")
    const char *a = strchr(v, ' '), *b = a ? strchr(a + 1, ' ') : nullptr;
    return b ? (size_t)(b - v) : strlen(v);
}
bool same_controller(const char *a, const char *b) {
    size_t n = controller_id_len(a);
    return n == controller_id_len(b) && !strncmp(a, b, n);
}
void controller_row(std::vector<Row> &rows) {
    HostPad pads[8];
    int n = host_input_controllers(pads, 8);
    std::vector<std::string> names{tr("Automatic")}, values{"Auto"};
    bool automatic = !*s.draft.controller || !SDL_strcasecmp(s.draft.controller, "Auto");
    int selected = automatic ? 0 : -1;
    for (int i = 0; i < n; i++) {
        names.push_back(pads[i].label);
        values.push_back(pads[i].value);
        if (!automatic && same_controller(pads[i].value, s.draft.controller))
            selected = (int)names.size() - 1;
    }
    if (selected < 0) {  // (saved, not connected: its name is the value's third part)
        size_t id = controller_id_len(s.draft.controller);
        std::string name = s.draft.controller[id] ? s.draft.controller + id + 1 : s.draft.controller;
        names.push_back(name + " (" + tr("not connected") + ")");
        values.push_back(s.draft.controller);
        selected = (int)names.size() - 1;
    }
    int choices_n = (int)names.size();  // (left / right go through these, not the button press)
    names.push_back(tr("Press a button on it"));
    Row r;
    r.id = "controller";
    r.title = tr("Controller");
    r.value = names[selected];
    keyed(r, ini("Controller"));
    auto set = [values](int v) {
        if (v >= (int)values.size()) {
            picked = false;
            push(View::PadPick, "padpick.cancel");
        } else
            SDL_strlcpy(s.draft.controller, values[v].c_str(), sizeof s.draft.controller);
    };
    r.adjust = [selected, choices_n, set](int d) { set((selected + d + choices_n) % choices_n); };
    Row copy = r;
    r.menu = true;
    r.activate = [copy, names, selected, set]() { choices(copy, names, selected, set); };
    rows.push_back(std::move(r));
}
// The controller pressed (View::PadPick) becomes the draft's; Esc or Cancel leaves it
void pad_pick_rows(std::vector<Row> &r) {
    if (picked.exchange(false)) {
        SDL_LockSpinlock(&picked_lock);
        SDL_strlcpy(s.draft.controller, picked_value, sizeof s.draft.controller);
        SDL_UnlockSpinlock(&picked_lock);
        pop();
        return;
    }
    action(r, "padpick.cancel", tr("Cancel"), []() { pop(); });
}
// The key that opens a line of chat; red when something else already uses it
void chat_key_row(std::vector<Row> &rows) {
    Row r;
    r.id = "chat.key";
    r.title = tr("Chat key");
    keyed(r, ini("ChatKey"));
    SDL_Scancode key = SDL_GetScancodeFromName(s.draft.chat_key);
    r.value = key != SDL_SCANCODE_UNKNOWN ? s.draft.chat_key : tr("None");
    if (const char *use = key != SDL_SCANCODE_UNKNOWN ? key_use((int)key, -1) : nullptr) {
        r.value += std::string(" (") + tr("in use:") + " " + use + ")";
        r.warn = true;
    }
    r.activate = []() { capture(CAPTURE_CHAT, false); };
    rows.push_back(std::move(r));
}
// Push-to-talk's key; red when something else already uses it
void talk_key_row(std::vector<Row> &rows) {
    Row r;
    r.id = "voice.key";
    r.title = tr("Talk key");
    keyed(r, ini("TalkKey"));
    SDL_Scancode key = SDL_GetScancodeFromName(s.draft.talk_key);
    r.value = key != SDL_SCANCODE_UNKNOWN ? s.draft.talk_key : tr("None");
    if (const char *use = key != SDL_SCANCODE_UNKNOWN ? key_use((int)key, CAPTURE_TALK) : nullptr) {
        r.value += std::string(" (") + tr("in use:") + " " + use + ")";
        r.warn = true;
    }
    r.activate = []() { capture(CAPTURE_TALK, false); };
    rows.push_back(std::move(r));
}
// Pause/Suspend's key (runtime/pause.h); red when something else already uses it
void pause_key_row(std::vector<Row> &rows) {
    Row r;
    r.id = "pause.key";
    r.title = tr("Pause/Suspend");
    keyed(r, ini("PauseKey"));
    SDL_Scancode key = SDL_GetScancodeFromName(s.draft.pause_key);
    r.value = key != SDL_SCANCODE_UNKNOWN ? s.draft.pause_key : tr("None");
    if (const char *use = key != SDL_SCANCODE_UNKNOWN ? key_use((int)key, CAPTURE_PAUSE) : nullptr) {
        r.value += std::string(" (") + tr("in use:") + " " + use + ")";
        r.warn = true;
    }
    r.activate = []() { capture(CAPTURE_PAUSE, false); };
    rows.push_back(std::move(r));
}
// The key that opens and closes the Forge menu (runtime/overlay.cpp); red when something else already uses it
void forge_key_row(std::vector<Row> &rows) {
    Row r;
    r.id = "forge.key";
    r.title = tr("Forge menu");
    keyed(r, ini("ForgeMenuKey"));
    SDL_Scancode key = SDL_GetScancodeFromName(s.draft.forge_key);
    r.value = key != SDL_SCANCODE_UNKNOWN ? s.draft.forge_key : tr("None");
    if (const char *use = key != SDL_SCANCODE_UNKNOWN ? key_use((int)key, CAPTURE_FORGE) : nullptr) {
        r.value += std::string(" (") + tr("in use:") + " " + use + ")";
        r.warn = true;
    }
    r.activate = []() { capture(CAPTURE_FORGE, false); };
    rows.push_back(std::move(r));
}
// One keybind as a row (the Keybinds submenu's, and the Keys of the Game actions screen)
Row bind_row(int i, const std::string &id) {
        Row row;
        row.id = id;
        row.title = tr(bind_titles[i]);
        for (int k = 0; k < BIND_KEYS; k++) {
            int code = s.draft.binds[i][k];
            if (!code)
                continue;
            row.value += (row.value.empty() ? "" : ", ") + std::string(config_key_name(code));
            if (const char *use = key_use(code, i)) {
                row.value += std::string(" (") + tr("in use:") + " " + use + ")";
                row.warn = true;
            }
        }
        if (row.value.empty())
            row.value = tr("None");
        if (config_mod_bound(i)) { // (these are what work for now; the row's own count again once the mod gives it back)
            int live[BIND_KEYS];
            char now[128];
            for (int k = 0; k < BIND_KEYS; k++)
                live[k] = config_live_bind(i, k);
            config_format_keys(live, now, sizeof now);
            row.value += std::string(" (") + tr("set by a mod:") + " " + now + ")";
            row.warn = true;
        }
        Row copy = row;
        row.menu = true;
        row.activate = [copy, i]() {
            bool one = s.draft.binds[i][0] && !s.draft.binds[i][1];
            std::vector<std::string> names = {tr("Set key")};
            if (one)
                names.push_back(tr("Add a second key"));
            names.push_back(tr("None"));
            choices(copy, names, -1, [i, one](int v) {
                if (v == (one ? 2 : 1))
                    s.draft.binds[i][0] = s.draft.binds[i][1] = 0;
                else
                    capture(i, v == 1);
            });
        };
    return row;
}
// The Keybinds submenu: a row per keybind (its keys; red where one does something else too), the chat key
void keybind_rows(std::vector<Row> &r) {
    for (int i = 0; i < BINDS; i++) {
        if (i == BIND_MOVE_UP)
            header(r, "bind.movement", tr("Movement"));
        if (i == BIND_A)
            header(r, "bind.buttons", tr("Buttons"));
        if (i == BIND_ITEM_LEFT)
            header(r, "bind.items", tr("Item bar"));
        r.push_back(bind_row(i, "bind." + std::to_string(i)));
    }
    header(r, "bind.other", tr("Chat"));
    chat_key_row(r);
    header(r, "bind.pause", tr("Pause/Suspend"));
    pause_key_row(r);
    header(r, "bind.forge", tr("Forge menu"));
    forge_key_row(r);
    action(r, "bind.reset", tr("Reset keybinds"), []() {
        Config f = config_defaults();
        memcpy(s.draft.binds, f.binds, sizeof f.binds);
        SDL_strlcpy(s.draft.chat_key, f.chat_key, sizeof s.draft.chat_key);
        SDL_strlcpy(s.draft.pause_key, f.pause_key, sizeof s.draft.pause_key);
        SDL_strlcpy(s.draft.forge_key, f.forge_key, sizeof s.draft.forge_key);
    });
    action(r, "bind.back", tr("Back"), []() { pop(); });
}
// ---- the Game actions submenu (runtime/actions.h)
// The binding the rows edit for an action: the chosen weapon class's own, or the one for every weapon
ActBinding &action_slot(int id) {
    ActionTab &a = acts();
    ActDevice &d = a.draft.dev[a.dev];
    return a.weapon > 0 ? d.weapon[a.weapon - 1][id] : d.base[id];
}
// (after an edit: a class counts as having bindings of its own while any of its actions is set)
void action_touch() {
    for (int d = 0; d < 2; d++)
        for (int w = 0; w < ACT_WEAPONS; w++) {
            bool any = false;
            for (int i = 0; i < ACT_COUNT; i++)
                any |= acts().draft.dev[d].weapon[w][i].set;
            acts().draft.dev[d].has_weapon[w] = any;
        }
}
std::string binding_text(const ActBinding &b) {
    if (!b.n)
        return tr("None");
    std::string text;
    for (int a = 0; a < b.n; a++) {
        if (a)
            text += " / ";
        for (int k = 0; k < b.alt[a].n; k++) {
            char one[64];
            act_input_label(b.alt[a].code[k], one, sizeof one);
            text += (k ? " + " : "") + std::string(one);
        }
    }
    return text;
}
bool bindings_share(const ActBinding &x, const ActBinding &y) {
    for (int a = 0; a < x.n; a++)
        for (int e = 0; e < y.n; e++)
            if (x.alt[a].n == 1 && y.alt[e].n == 1 && x.alt[a].code[0] == y.alt[e].code[0])
                return true;
    return false;
}
// Choosing an input for an action (add: one more way to press it, else its only one)
void action_capture(int id, bool add) {
    s.capture_combo = -1;
    acts().capture = id;
    acts().capture_row = -1;
    acts().capture_add = add;
    acts().capture_start = SDL_GetTicks();
    captured_key = -1;
    capture_chord_reset();
    push(View::KeyCapture, "capture.cancel");
}
int panel_sources(void *, int btn, int dev, int *out, int max);
const char *scheme_name(int dev);
void row_chosen(int row, int code, uint64_t changed);
bool bind_take(int key);
// Takes a chord (one or more inputs, a+b) for the action or merged row being set (acts().capture, capture_row,
// capture_add). false: refused (s.error says why when it is worth saying)
bool action_take_chord(const int *codes, int n) {
    ActionTab &a = acts();
    if (!codes || n < 1 || n > ACT_CHORD)
        return false;
    for (int i = 0; i < n; i++) {
        int code = codes[i];
        if (code <= 0 || act_input_device(code) != a.dev)
            return false;
        if (code >= BV_STICK_L_UP && code <= BV_STICK_R_RIGHT) {
            s.error = tr("The sticks' directions can't be bound yet: the game reads each stick as a whole.");
            return false;
        }
        const char *reserved = code < SDL_SCANCODE_COUNT ? key_reserved(code) : nullptr;
        if (reserved) {
            s.error = fmt("That key is the recomp's own (%s).", tr(reserved));
            return false;
        }
        for (int j = 0; j < i; j++)
            if (codes[j] == code) return false;
    }
    ActBinding row_binding, &b = a.capture_row >= 0 ? row_binding : action_slot(a.capture);
    if (a.capture_row >= 0) {
        ActRowState st = act_row_state(&a.draft, a.dev, a.capture_row, &row_binding);
        if (!a.capture_add || st != ACT_ROW_BOUND)
            memset(&row_binding, 0, sizeof row_binding);
        row_binding.set = true;
    } else if (!a.capture_add || !b.set || !b.n) {
        memset(&b, 0, sizeof b);
        b.set = true;
    }
    bool have = false;
    for (int i = 0; i < b.n && !have; i++) {
        if (b.alt[i].n != n) continue;
        bool same = true;
        for (int k = 0; k < n && same; k++) {
            bool in = false;
            for (int m = 0; m < b.alt[i].n; m++) in |= b.alt[i].code[m] == codes[k];
            same = in;
        }
        have = same;
    }
    if (!have && b.n < ACT_ALTS) {
        b.alt[b.n].n = n;
        for (int k = 0; k < n; k++) b.alt[b.n].code[k] = codes[k];
        b.n++;
    }
    if (!a.draft.enable) {  // (a binding chosen with the layer off would do nothing: the player means it on)
        a.draft.enable = true;
        s.error = tr("Rebind game actions was off: turned on, so this binding is used.");
    }
    // (the same for the menus: a Menus row or action chosen while they are off. Simple's Menus tab is group 1; Advanced
    //  picks an action of the Menus view)
    bool menus = a.capture_row >= 0 ? act_row(a.capture_row)->group == 1
                                    : a.capture >= 0 && act_view_of(a.capture) == ACT_VIEW_MB2;
    if (menus && !a.draft.menus) {
        a.draft.menus = true;
        std::string note = tr("Also in the game's menus was off: turned on, so this binding is used.");
        if (s.error.empty()) s.error = note;
        else s.error += " " + note;
    }
    if (a.capture_row >= 0) {  // Simple: the row's actions, then the other rows lose the inputs
        int row = a.capture_row;
        act_row_set(&a.draft, a.dev, row, &row_binding);
        uint64_t took = 0;
        for (int k = 0; k < n; k++)
            took |= act_row_claim(&a.draft, a.dev, row, codes[k], panel_sources, nullptr, input_view_dash_zr());
        row_chosen(row, codes[0], took);
        return true;
    }
    action_touch();
    return true;
}
bool action_take(int code) { return action_take_chord(&code, 1); }
// Capture view for a Game actions input: hold one input (single) or several together (a chord, up to ACT_CHORD) and
// release them all to set it. Esc / the Cancel row cancels; the controller gives up after 8 s without an input.
void action_capture_rows(std::vector<Row> &r) {
    ActionTab &a = acts();
    bool pad = a.dev == 0;
    int incoming[8];
    int nq = capture_chord_drain(incoming, 8);
    bool cancel = false;
    for (int i = 0; i < nq && !cancel; i++) {
        int code = incoming[i];
        if (code == SDL_SCANCODE_ESCAPE) { cancel = true; break; }
        if (code <= 0 || act_input_device(code) != a.dev) continue;
        bool have = false;
        for (int k = 0; k < capture_chord_n; k++) have |= capture_chord_codes[k] == code;
        if (have) continue;
        if (code >= BV_STICK_L_UP && code <= BV_STICK_R_RIGHT) {
            s.error = tr("The sticks' directions can't be bound yet: the game reads each stick as a whole.");
            continue;
        }
        const char *reserved = code < SDL_SCANCODE_COUNT ? key_reserved(code) : nullptr;
        if (reserved) {
            s.error = fmt("That key is the recomp's own (%s).", tr(reserved));
            continue;
        }
        if (capture_chord_n == ACT_CHORD) {
            s.error = tr("A combination can have up to three inputs.");
            continue;
        }
        capture_chord_codes[capture_chord_n++] = code;
        a.capture_start = SDL_GetTicks();
    }
    bool held = false;
    if (capture_chord_n) {
        int now[64];
        int nn = host_input_held(now, 64);
        for (int k = 0; k < capture_chord_n && !held; k++)
            for (int i = 0; i < nn; i++)
                if (now[i] == capture_chord_codes[k]) { held = true; break; }
    }
    if (!cancel && capture_chord_n && !held) {
        if (action_take_chord(capture_chord_codes, capture_chord_n)) {
            std::string note = s.error;  // (what the choice did to the other rows: pop() clears it)
            capture_chord_n = 0;
            a.capture = -1;
            a.capture_row = -1;
            pop();
            s.error = note;
            return;
        }
        capture_chord_n = 0;  // (refused: let the player try again)
    }
    if (cancel || (pad && !capture_chord_n && SDL_GetTicks() - a.capture_start > 8000)) {
        std::string note = s.error;
        capture_chord_n = 0;
        a.capture = -1;
        a.capture_row = -1;
        pop();
        if (!cancel) s.error = note;
        return;
    }
    action(r, "capture.cancel", tr("Cancel"), []() {
        capture_chord_n = 0;
        acts().capture = -1;
        acts().capture_row = -1;
        pop();
    });
}
// [Touch] Combo1..6 triggers (Combo1Pad..6Pad / Combo1Key..6Key): the controller button or keyboard key that presses
// the combined button's game buttons. They work with Touch controls off too; the trigger input is claimed (its normal
// keybind / game action does not fire). Values are act_format_input's: "pad:left_paddle1", "key:c"; "" none.
void combo_trigger_clear(int k, int dev) {
    if (k < 0 || k >= TOUCH_COMBOS) return;
    char *dst = dev == 0 ? s.draft.touch_combo_pad[k] : s.draft.touch_combo_key[k];
    dst[0] = 0;
}
void combo_trigger_set(int k, int dev, int code) {
    if (k < 0 || k >= TOUCH_COMBOS) return;
    for (int i = 0; i < TOUCH_COMBOS; i++) {  // (one input: move it off another combo that had it)
        if (i == k) continue;
        char *other = dev == 0 ? s.draft.touch_combo_pad[i] : s.draft.touch_combo_key[i];
        int other_code = 0;
        if (other[0] && act_parse_input(other, &other_code) && other_code == code) other[0] = 0;
    }
    char text[TOUCH_COMBO_TRIGGER];
    act_format_input(code, text, sizeof text);
    SDL_strlcpy(dev == 0 ? s.draft.touch_combo_pad[k] : s.draft.touch_combo_key[k], text, TOUCH_COMBO_TRIGGER);
}
void combo_capture_begin(int k, int dev) {
    acts().capture = -1;
    s.capture_bind = -1;
    s.capture_combo = k;
    s.capture_combo_dev = dev;
    s.capture_combo_start = SDL_GetTicks();
    captured_key = -1;
    push(View::KeyCapture, "capture.cancel");
}
// Capture view for a combo trigger: one controller button (ComboNPAD) or one keyboard key (ComboNKey). Esc, the
// controller after 8 s without a button, or the Cancel row leaves it; None clears the trigger.
void combo_capture_rows(std::vector<Row> &r) {
    int k = s.capture_combo, dev = s.capture_combo_dev;
    if (k < 0 || k >= TOUCH_COMBOS) {
        s.capture_combo = -1;
        pop();
        return;
    }
    int key = captured_key.exchange(-1);
    bool pad = dev == 0;
    bool done = false, cancel = false;
    if (key == SDL_SCANCODE_ESCAPE)
        cancel = true;
    else if (pad && SDL_GetTicks() - s.capture_combo_start > 8000)
        cancel = true;
    else if (key > 0 && act_input_device(key) == dev) {
        if (key >= BV_STICK_L_UP && key <= BV_STICK_R_RIGHT) {
            s.error = tr("The sticks' directions can't be bound yet: the game reads each stick as a whole.");
        } else if (key < SDL_SCANCODE_COUNT && key_reserved(key)) {
            s.error = fmt("That key is the recomp's own (%s).", tr(key_reserved(key)));
        } else if (dev == 1 && (key >= SDL_SCANCODE_COUNT ||
                               key == (int)SDL_GetScancodeFromName(s.draft.chat_key) ||
                               key == (int)SDL_GetScancodeFromName(s.draft.pause_key) ||
                               key == (int)SDL_GetScancodeFromName(s.draft.forge_key))) {
            s.error = tr("That key can't be used.");
        } else {
            combo_trigger_set(k, dev, key);
            s.error.clear();
            done = true;
        }
    }
    if (done || cancel) {
        s.capture_combo = -1;
        pop();
        return;
    }
    action(r, "combo.capture.none", tr("None"), [k, dev]() {
        combo_trigger_clear(k, dev);
        s.capture_combo = -1;
        pop();
    });
    action(r, "capture.cancel", tr("Cancel"), []() {
        s.capture_combo = -1;
        pop();
    });
}
// One combo-1..6 trigger row: Set opens the capture view, Clear (when set) empties it
void combo_trigger_row(std::vector<Row> &rows, const std::string &id, const std::string &title, int k, int dev,
                       const char *key, const std::string &help) {
    Row row;
    row.id = id;
    row.title = title;
    keyed(row, key);
    const char *text = dev == 0 ? s.draft.touch_combo_pad[k] : s.draft.touch_combo_key[k];
    int code = 0;
    bool set = text[0] && act_parse_input(text, &code) && act_input_device(code) == dev;
    if (set) {
        char label[64];
        act_input_label(code, label, sizeof label);
        row.value = label;
    } else {
        row.value = tr("None");
    }
    row.help = help;
    Row copy = row;
    row.menu = true;
    row.activate = [copy, k, dev, set]() {
        std::vector<std::string> names;
        names.push_back(tr("Set"));
        if (set) names.push_back(tr("Clear"));
        choices(copy, std::move(names), 0, [k, dev](int v) {
            if (v == 0)
                combo_capture_begin(k, dev);
            else
                combo_trigger_clear(k, dev);
        });
    };
    rows.push_back(std::move(row));
}
int panel_sources(void *, int btn, int dev, int *out, int max) { return host_input_sw_sources(btn, dev, out, max); }
const char *scheme_name(int dev) { return tr(dev == 0 ? "Controller" : "Keyboard"); }
// What an action says of itself beyond its name (state-scoped actions: runtime/actions.c scopes[])
const char *action_note(int id) {
    switch (id) {
    case ACT_CROUCH:
        return "B while the hunter stands still with the weapon away (the only time a hunter can crouch). Give it an input of its own and it is told apart from the roll: it works only standing still and Dodge only while moving. It may share an input with Attack A, never with Interact.";
    case ACT_DODGE:
        return "With Crouch bound, or Dodge and Interact on one input, Dodge works only while moving when the weapon is away (the roll); weapon B-actions with the weapon out are as before.";
    case ACT_INTERACT:
        return "May share an input with Dodge: standing still it only interacts, moving it rolls. Never share it with Crouch.";
    case ACT_SHEATHE_RUN:
        return "With the weapon out it puts it away, with the weapon away it runs, as in the later games. In Valor Style the sheathe's stance is held for as long as the button is: let go to put the weapon away. If it takes the button of the weapon action (guard, charge, aim), give that one another.";
    case ACT_ITEMBAR_RIGHT:
    case ACT_ITEMBAR_LEFT:
        return "While L is held and the item bar is open, A (next) and Y (previous) scroll the bar and do nothing else: only these two count then, whatever the other actions are bound to.";
    default:
        return nullptr;
    }
}
// Two actions of one context on one input by design (not a conflict): Interact with Dodge, Crouch with Dodge (the game's
// own B), AttackA with Interact or Crouch (weapon out / weapon away); the item bar's two actions are a state of their own
bool shares_by_design(int a, int b, bool sheathed_attack) {
    auto pair = [&](int x, int y) { return (a == x && b == y) || (a == y && b == x); };
    if (pair(ACT_INTERACT, ACT_DODGE) || pair(ACT_CROUCH, ACT_DODGE) ||
        (!sheathed_attack && (pair(ACT_ATTACK_A, ACT_INTERACT) || pair(ACT_ATTACK_A, ACT_CROUCH))))
        return true;
    bool bar_a = a == ACT_ITEMBAR_RIGHT || a == ACT_ITEMBAR_LEFT, bar_b = b == ACT_ITEMBAR_RIGHT || b == ACT_ITEMBAR_LEFT;
    return (bar_a || bar_b) && !(bar_a && bar_b);
}
// What a merged row shows (Simple layout)
std::string row_value(int row, bool &warn) {
    ActionTab &a = acts();
    ActBinding shown;
    switch (act_row_state(&a.draft, a.dev, row, &shown)) {
    case ACT_ROW_DEFAULT: {
        std::string text = tr("Default");
        if (const ActBinding *own = act_default_binding(act_row(row)->head, a.dev))  // (a default of the device's own)
            return text + " (" + binding_text(*own) + ")";
        for (int k = 0; k < 3 && act_row(row)->members[k] >= 0; k++)
            if (const ActBinding *own = act_default_binding(act_row(row)->members[k], a.dev))
                text += std::string(" (") + tr("in town:") + " " + binding_text(*own) + ")";
        return text;
    }
    case ACT_ROW_UNSET: warn = true; return tr("Not set: choose a button");
    case ACT_ROW_CUSTOM: warn = true; return tr("Custom (differs by context: see Advanced)");
    default: break;
    }
    std::string text = binding_text(shown);
    for (int o = 0; o < act_row_count(); o++)
        if (o != row && act_rows_clash(&a.draft, a.dev, row, o)) {
            text += std::string(" (") + tr("also:") + " " + act_row(o)->name + ")";
            warn = true;
            break;
        }
    return text;
}
// Choosing an input for a merged row
void row_capture(int row, bool add) {
    action_capture(act_row(row)->head, add);
    acts().capture_row = row;
}
// What choosing an input did to the other rows: said once, in red, under the title
void row_chosen(int row, int code, uint64_t changed) {
    (void)row, (void)code;
    if (!changed)
        return;
    std::string names;
    for (int i = 0; i < act_row_count(); i++)
        if (changed >> i & 1)
            names += (names.empty() ? "" : ", ") + std::string(tr(act_row(i)->label));
    std::string note = fmt("Taken from: %s. Choose a new button for it.", names.c_str());
    if (s.error.empty()) s.error = note;  // (the row may also have turned the layer or the menus on: keep that note)
    else s.error += " " + note;
}
// What the list and the drawing show: a context at a time (Simple merges the hunt and the town), and the keys that are not
// actions (movement, the item bar, chat) with the keyboard
enum { TAB_HUNT, TAB_TOWN, TAB_MENUS, TAB_KEYS };
struct TabDef {
    int kind;
    const char *label;
};
std::vector<TabDef> tab_defs() {
    std::vector<TabDef> t;
    if (acts().layout == ACT_LAYOUT_SIMPLE) {
        t.push_back({TAB_HUNT, "Hunt and town"});
        t.push_back({TAB_MENUS, "Menus"});
    } else {
        t.push_back({TAB_HUNT, "Hunt"});
        t.push_back({TAB_TOWN, "Town and Hub"});
        t.push_back({TAB_MENUS, "Menus"});
    }
    if (acts().dev == 1)
        t.push_back({TAB_KEYS, "Keys"});
    return t;
}
int tab_kind() {
    std::vector<TabDef> t = tab_defs();
    acts().tab = std::clamp(acts().tab, 0, (int)t.size() - 1);
    return t[acts().tab].kind;
}
int tab_view(int kind) { return kind == TAB_TOWN ? ACT_VIEW_TOWN : kind == TAB_MENUS ? ACT_VIEW_MB2 : ACT_VIEW_MB1; }
void tab_step(int d) {
    int n = (int)tab_defs().size();
    acts().tab = (acts().tab + d + n) % n;
    focus("act.tab");
}
// The keys of the Keys tab: the movement, the item bar and the chat key; Advanced also the keys of the Switch buttons
bool key_in_simple(int i) { return i <= BIND_WALK || i == BIND_ITEM_LEFT || i == BIND_ITEM_RIGHT; }
void key_rows(std::vector<Row> &r) {
    bool simple = acts().layout == ACT_LAYOUT_SIMPLE;
    header(r, "key.h.move", tr("Movement"));
    for (int i = BIND_MOVE_UP; i <= BIND_WALK; i++)
        r.push_back(bind_row(i, "key." + std::to_string(i)));
    r.back().help = tr("Walk slows the left stick's movement while it is held. The keys move the stick, so the game's own Control Type options apply.");
    header(r, "key.h.items", tr("Item bar"));
    for (int i = BIND_ITEM_LEFT; i <= BIND_ITEM_RIGHT; i++)
        r.push_back(bind_row(i, "key." + std::to_string(i)));
    header(r, "key.h.chat", tr("Chat"));
    chat_key_row(r);
    header(r, "key.h.pause", tr("Pause/Suspend"));
    pause_key_row(r);
    header(r, "key.h.forge", tr("Forge menu"));
    forge_key_row(r);
    if (!simple) {
        header(r, "key.h.buttons", tr("Buttons"));
        for (int i = BIND_A; i <= BIND_RSTICK; i++)
            r.push_back(bind_row(i, "key." + std::to_string(i)));
        r.back().help = tr("What a key presses on the Switch controller. An action left on Default reads these; an action with a key of its own does not.");
    }
}
void simple_rows(std::vector<Row> &r) {
    ActionTab &a = acts();
    ActProfile &p = a.draft;
    uint64_t unset = 0;
    int n = act_rows_unset(&p, a.dev, &unset);
    if (n) {
        Row row;
        row.id = "act.unset";
        row.title = tr("Actions not set");
        row.value = std::to_string(n);
        row.warn = true;
        row.enabled = false;
        row.help = tr("Actions you have to give a button: something took theirs, or you set them to None.");
        r.push_back(std::move(row));
    }
    int last_group = -1;
    for (int i = 0; i < act_row_count(); i++) {
        const ActRow *ar = act_row(i);
        if (ar->group != (tab_kind() == TAB_MENUS ? 1 : 0))
            continue;
        if (ar->group != last_group) {
            header(r, "act.g" + std::to_string(ar->group), tr(act_row_group_name(ar->group)));
            last_group = ar->group;
        }
        Row row;
        row.id = "act.row." + std::string(ar->name);
        row.title = tr(ar->label);
        row.value = row_value(i, row.warn);
        row.help = tr("Merged with the same button of the town and the menus where it has one. Giving it a button another action of the same kind uses takes that button from it.");
        if (const char *note = action_note(ar->head))
            row.help += std::string(" ") + tr(note);
        Row copy = row;
        row.menu = true;
        row.activate = [copy, i]() {
            ActBinding shown;
            ActRowState st = act_row_state(&acts().draft, acts().dev, i, &shown);
            bool more = st == ACT_ROW_BOUND && shown.n < ACT_ALTS;
            std::vector<std::string> names = {tr("Set")};
            if (more)
                names.push_back(tr("Add another"));
            names.push_back(tr("Not set"));
            names.push_back(tr("Default"));
            choices(copy, names, -1, [i, more](int v) {
                if (v == 0 || (more && v == 1))
                    return row_capture(i, v == 1);
                ActBinding none;
                memset(&none, 0, sizeof none);
                act_row_set(&acts().draft, acts().dev, i, v == (more ? 2 : 1) ? &none : nullptr);
            });
        };
        r.push_back(std::move(row));
    }
    header(r, "act.note", tr("Every action on its own, and bindings for one weapon, are in the Advanced layout."));
}
void advanced_rows(std::vector<Row> &r) {
    ActionTab &a = acts();
    ActProfile &p = a.draft;
    int kind = tab_kind();
    if (kind == TAB_HUNT) {
        std::vector<std::string> weapons = {tr("All weapons")};
        for (int w = 0; w < ACT_WEAPONS; w++)
            weapons.push_back(act_weapon_name(w));
        add_choice(r, "act.weapon", "For", a.weapon, weapons, [](int v) { acts().weapon = v; });
        r.back().help = tr("All weapons, or one weapon class: a binding set for a class is used instead of the general one while a hunter holds that weapon.");
    }
    int var = kind == TAB_HUNT ? a.weapon : 0;
    static const int views[] = {ACT_VIEW_MB1, ACT_VIEW_TOWN, ACT_VIEW_MB2};
    static const char *const titles[] = {"Hunt", "Town and Hub", "Menus"};
    for (int vi = 0; vi < 3; vi++) {
        if (views[vi] != tab_view(kind))
            continue;  // (one context at a time)
        header(r, "act.h" + std::to_string(vi), tr(titles[vi]));
        int ids[ACT_COUNT], n = act_order(views[vi], ids, ACT_COUNT);
        for (int k = 0; k < n; k++) {
            int id = ids[k], from = id;
            Row row;
            row.id = "act." + std::string(act_name(id));
            row.title = tr(act_label(id));
            const ActBinding *b = act_effective(&p, a.dev, id, var, &from);
            const ActBinding &own = action_slot(id);
            if (!b) {
                row.value = tr("Default");
                if (const ActBinding *own = act_default_binding(id, a.dev))
                    row.value += " (" + binding_text(*own) + ")";
            } else {
                row.value = binding_text(*b);
                if (from != id)
                    row.value += std::string(" (") + tr("same as") + " " + act_name(from) + ")";
                else if (var > 0 && !own.set)
                    row.value += std::string(" (") + tr("all weapons") + ")";
                for (int m = 0; m < n; m++) {  // another action of this context on the same input
                    int other = ids[m], ofrom = other;
                    const ActBinding *ob = other != id ? act_effective(&p, a.dev, other, var, &ofrom) : nullptr;
                    if (!ob || ofrom == from || !bindings_share(*b, *ob))
                        continue;
                    if (shares_by_design(id, other, p.sheathed_attack))
                        continue;
                    row.value += std::string(" (") + tr("also:") + " " + act_name(other) + ")";
                    row.warn = true;
                    break;
                }
            }
            row.help = fmt("Ini name: %s. Default: the button it has without rebinding. An action with no binding of its own can follow another one (shown as \"same as\").", act_name(id));
            if (const char *note = action_note(id))
                row.help += std::string(" ") + tr(note);
            Row copy = row;
            row.menu = true;
            row.activate = [copy, id]() {
                const ActBinding &own = action_slot(id);
                bool more = own.set && own.n > 0 && own.n < ACT_ALTS;
                std::vector<std::string> names = {tr("Set")};
                if (more)
                    names.push_back(tr("Add another"));
                names.push_back(tr("None"));
                names.push_back(tr("Default"));
                choices(copy, names, -1, [id, more](int v) {
                    int base = more ? 2 : 1;
                    ActBinding &b = action_slot(id);
                    if (v == 0 || (more && v == 1))
                        action_capture(id, v == 1);
                    else {
                        memset(&b, 0, sizeof b);
                        b.set = v == base;  // None: bound to nothing on purpose; Default: no binding of its own
                        action_touch();
                    }
                });
            };
            r.push_back(std::move(row));
        }
    }
}
void action_rows(std::vector<Row> &r) {
    ActionTab &a = acts();
    ActProfile &p = a.draft;
    bool simple = a.layout == ACT_LAYOUT_SIMPLE;
    auto toggle = [&r](const char *id, const char *name, bool *value, const char *help) {
        Row row;
        row.id = id;
        row.title = tr(name);
        row.value = tr(*value ? "On" : "Off");
        row.help = tr(help);
        row.adjust = [value](int d) { *value = d > 0; };
        row.activate = [value]() { *value = !*value; };
        r.push_back(std::move(row));
    };
    toggle("act.enable", "Rebind game actions", &p.enable,
           "On: the game reads the bindings below instead of the controller's buttons and the keybinds. An action left on Default keeps the button it has now. Off: nothing of the game is changed.");
    toggle("act.menus", "Also in the game's menus", &p.menus,
           "On: the Menus actions below apply (confirm, cancel, moving, tabs). Off: the game's menus read the controller and the keybinds as before. Choosing a binding on the Menus tab turns this on.");
    add_choice(r, "act.layout", "Layout", simple ? 0 : 1, {tr("Simple"), tr("Advanced")},
               [](int v) {
                   acts().draft.layout = acts().layout = v == 0 ? ACT_LAYOUT_SIMPLE : ACT_LAYOUT_ADVANCED;
                   if (v == 0)
                       acts().weapon = 0;
               });
    r.back().help = tr("Simple: one button for what goes together (Confirm also talks in town, Cancel also backs out there), the same bindings underneath. Advanced: every action on its own, and per weapon.");
    add_choice(r, "act.device", "Control scheme", a.dev, {tr("Controller"), tr("Keyboard")},
               [](int v) {
                   acts().dev = v;
                   acts().draft.scheme = v == 0 ? ACT_SCHEME_PAD : ACT_SCHEME_KBM;
               });
    r.back().help = tr("Which bindings the list shows and edits: the controller's, or the keyboard and mouse's. They are separate: an action can have both.");
    int kind = tab_kind();
    {
        std::vector<std::string> names;
        for (const TabDef &d : tab_defs())
            names.push_back(tr(d.label));
        add_choice(r, "act.tab", "Show", a.tab, names, [](int v) { acts().tab = v; });
        r.back().help = tr("What the list and the drawing show: one part of the game at a time. L1 / R1 on a controller go through them. Keys: the keys that are not actions (movement, the item bar, chat).");
    }
    if (kind == TAB_HUNT)
        toggle("act.arts", "Hunter Art keys", &p.art_keys,
               "On: each Hunter Art has an input of its own (keyboard: 1, 2 and 3 unless rebound below), whatever buttons the game's Control Type gives them; those keep working too. On keyboard and mouse the HUD shows these keys for them, whatever the Control Type.");
    if (kind == TAB_HUNT) {
        // the categories OpenTalk is for: a comma list, read off log.txt with Target log on
        char list[160];
        act_format_targets(p.confirm_mask, list, sizeof list);
        Row row;
        row.id = "act.targets";
        row.title = tr("Open / talk targets");
        row.value = list[0] ? list : tr("None");
        row.help = tr("The interactable categories the Open / talk action opens or talks to, by number. Only used once Open / talk has an input of its own. With Target log on, walk up to each kind once and read its number in log.txt. Empty: Open / talk never presses anything.");
        row.activate = [list = std::string(list)]() {
            keyboard(tr("Open / talk targets"), list, 120, [](const std::string &typed, std::string &error) {
                uint64_t mask = 0;
                if (!act_parse_targets(typed.c_str(), &mask)) {
                    error = tr("Numbers from 1 to 63, separated by commas.");
                    return false;
                }
                acts().draft.confirm_mask = mask;
                return true;
            });
        };
        r.push_back(std::move(row));
        toggle("act.targetlog", "Target log", &p.target_log,
               "On: one line per change of the interactable's category in log.txt, for filling the list above in: walk up to each kind once. Off: nothing is written.");
    }
    if (kind == TAB_KEYS)
        key_rows(r);
    else if (!simple) {
        if (kind == TAB_HUNT) {
            toggle("act.sheathed", "Attack A also interacts", &p.sheathed_attack,
                   "Only matters once Interact has a binding of its own. Off: with the weapon away only Interact presses the game's A (gather, carve, talk), with it out only Attack A does. On: Attack A presses it in both cases.");
            toggle("act.split", "Split Dash from weapon R-action", &p.split,
                   "On: Dash and the weapon's R-action (guard, charge, aim) are two actions you can put on two buttons. Binding Weapon R-action turns it on by itself. Off: they are one button, as in the game.");
            toggle("act.sprintsheathe", "Sprint sheathes the weapon", &p.sprint_sheathe,
                   "On: pressing Sprint with the weapon out puts it away, as in the later games; keep holding it to run. Only where Sprint is not also the weapon action (guard, charge, aim): give that one an input of its own first. Off: Sprint does nothing with the weapon out, as in the game.");
        }
        advanced_rows(r);
    } else
        simple_rows(r);
    if (a.dev == 0 && kind == TAB_MENUS) {
        header(r, "act.h.menu", tr("Settings menu"));
        add_bool(r, "menu.chord", "Plus + Minus opens this menu", &s.draft.menu_chord, ini("MenuChord"));
        r.back().help = tr("Pressing Plus and Minus together (Start + Back on a controller) opens this menu. F1 does on a keyboard.");
    }
    action(r, "act.reset", tr("Reset game actions"), []() {
        ActProfile &p = acts().draft;
        memset(p.dev, 0, sizeof p.dev);
        p.layout = ACT_LAYOUT_AUTO;  // (the default layout too: Advanced)
        acts().layout = act_layout(&p);
    });
    r.back().help = tr("Every action of both devices and all weapons back to Default, and the Advanced layout.");
    action(r, "act.back", tr("Back"), []() { pop(); });
}
// ---- the drawing of the controller, or of the keyboard and the mouse, beside the list (runtime/binding_view.h)
// What the focused row (or the one being set) reads is lit on it with an arrow to its label; the row under the pointer is
// ringed; every input down right now glows; an input clicked on it goes to the row being set.
const int BV_KEY_CHAT = 999;  // (the chat key's id among the keys of the Keys tab)
const int BV_KEY_PAUSE = 998;  // (the pause key's)
const int BV_KEY_FORGE = 997;  // (the Forge menu key's)
bool g_bv_pointing;           // the pointer is on the drawing: a click there is the drawing's, not a button chosen
std::string g_bv_help;        // the help of the row focused or pointed at, under the drawing
std::string short_label(const std::string &full) {
    std::string t = full;
    size_t cut = t.find_first_of(",:");
    if (cut != std::string::npos)
        t.resize(cut);
    size_t par = t.rfind(" (");
    if (par != std::string::npos && !t.empty() && t.back() == ')')
        t.resize(par);
    while (!t.empty() && t.back() == ' ')
        t.pop_back();
    return t;
}
// The physical inputs of a device a binding reads (a sw: token is what Tier 0 gives that Switch button), and those an
// action reads while it has no binding (Tier 0's)
void binding_inputs(const ActBinding &b, int dev, std::vector<int> &out) {
    bool zr = input_view_dash_zr();
    for (int a = 0; a < b.n; a++)
        for (int k = 0; k < b.alt[a].n; k++) {
            int c = b.alt[a].code[k];
            if (c >= ACT_SW && c < ACT_SW + 0x60) {
                int d = (c - ACT_SW) / 0x20, btn = (c - ACT_SW) % 0x20;
                if (btn == ACT_KCR)
                    btn = zr ? 9 : 7;
                else if (btn == ACT_KCZR)
                    btn = zr ? 7 : 9;
                int buf[16];
                if (d == 2 || d == dev) {
                    int n = host_input_sw_sources(btn, dev, buf, 16);
                    out.insert(out.end(), buf, buf + n);
                }
            } else if (act_input_device(c) == dev)
                out.push_back(c);
        }
}
void default_inputs(int id, int dev, std::vector<int> &out) {
    if (const ActBinding *own = act_default_binding(id, dev))  // (a default of the device's own: keyboard and mouse in town)
        return binding_inputs(*own, dev, out);
    int btn = act_default_button(id, input_view_dash_zr());
    if (btn < 0)
        return;
    int buf[16];
    int n = host_input_sw_sources(btn, dev, buf, 16);
    out.insert(out.end(), buf, buf + n);
}
// What a row of the list is: an action (Advanced), a merged row (Simple), a keybind or the chat key (Keys)
struct FocusTarget {
    int kind;  // 0 none, 1 action, 2 merged row, 3 keybind, 4 chat key, 5 pause key
    int key;
};
FocusTarget focus_target(const std::string &id) {
    if (id.rfind("act.row.", 0) == 0) {
        for (int i = 0; i < act_row_count(); i++)
            if (id.compare(8, std::string::npos, act_row(i)->name) == 0)
                return {2, i};
    } else if (id.rfind("act.", 0) == 0) {
        int a = act_find(id.c_str() + 4);
        if (a >= 0)
            return {1, a};
    } else if (id.rfind("key.", 0) == 0 && id.size() > 4 && id[4] >= '0' && id[4] <= '9')
        return {3, atoi(id.c_str() + 4)};
    else if (id == "chat.key")
        return {4, BV_KEY_CHAT};
    else if (id == "pause.key")
        return {5, BV_KEY_PAUSE};
    else if (id == "forge.key")
        return {6, BV_KEY_FORGE};
    return {0, -1};
}
int key_of(const std::string &id, int kind) {
    FocusTarget t = focus_target(id);
    if (kind == TAB_KEYS)
        return t.kind >= 3 && t.kind <= 6 ? t.key : -1;
    if (acts().layout == ACT_LAYOUT_SIMPLE)
        return t.kind == 2 ? t.key : -1;
    return t.kind == 1 ? t.key : -1;
}
int selected_key(int kind) {
    ActionTab &a = acts();
    if (s.view == View::KeyCapture) {
        if (a.capture >= 0)
            return a.capture_row >= 0 ? a.capture_row : a.capture;
        return s.capture_bind >= 0                ? s.capture_bind
               : s.capture_bind == CAPTURE_PAUSE ? BV_KEY_PAUSE
               : s.capture_bind == CAPTURE_FORGE ? BV_KEY_FORGE
                                                 : BV_KEY_CHAT;
    }
    return key_of(s.focus, kind);
}
std::string key_label(int key, int kind) {
    if (key < 0)
        return "";
    if (kind == TAB_KEYS)
        return key == BV_KEY_CHAT    ? tr("Chat key")
               : key == BV_KEY_PAUSE ? tr("Pause/Suspend")
               : key == BV_KEY_FORGE ? tr("Forge menu")
                                     : tr(bind_titles[key]);
    if (acts().layout == ACT_LAYOUT_SIMPLE)
        return short_label(tr(act_row(key)->label));
    return short_label(tr(act_label(key)));
}
struct BvEntry {
    int key;
    std::string label;
    int from;
};
struct BvStore {
    std::deque<std::string> text;
    std::vector<BVAction> acts;
    std::vector<BVInput> ins;
    std::map<int, std::vector<int>> inputs_of;  // a row's key -> the inputs it reads
};
// The inputs of the shown part and what is on each, from the draft (so the drawing follows an edit at once)
void bv_collect(BvStore &st, int kind, int sel_key) {
    ActionTab &a = acts();
    const ActProfile &p = a.draft;
    int dev = a.dev;
    bool simple = a.layout == ACT_LAYOUT_SIMPLE;
    std::map<int, std::vector<BvEntry>> by_code;
    auto add = [&](int code, int key, const std::string &label, int from) {
        std::vector<BvEntry> &v = by_code[code];
        for (const BvEntry &e : v)
            if (e.key == key)
                return;
        v.push_back({key, label, from});
        st.inputs_of[key].push_back(code);
    };
    if (kind == TAB_KEYS) {
        for (int i = 0; i < BINDS; i++) {
            if (simple && !key_in_simple(i))
                continue;
            for (int k = 0; k < BIND_KEYS; k++)
                if (s.draft.binds[i][k])
                    add(s.draft.binds[i][k], i, tr(bind_titles[i]), i);
        }
        SDL_Scancode chat = SDL_GetScancodeFromName(s.draft.chat_key);
        if (chat != SDL_SCANCODE_UNKNOWN)
            add((int)chat, BV_KEY_CHAT, tr("Chat key"), BV_KEY_CHAT);
        SDL_Scancode pause = SDL_GetScancodeFromName(s.draft.pause_key);
        if (pause != SDL_SCANCODE_UNKNOWN)
            add((int)pause, BV_KEY_PAUSE, tr("Pause/Suspend"), BV_KEY_PAUSE);
        SDL_Scancode forge = SDL_GetScancodeFromName(s.draft.forge_key);
        if (forge != SDL_SCANCODE_UNKNOWN)
            add((int)forge, BV_KEY_FORGE, tr("Forge menu"), BV_KEY_FORGE);
    } else {
        struct Item {
            int key, from;
            std::string label;
            bool by_default;
            std::vector<int> codes;
        };
        std::vector<Item> items;
        if (simple) {
            for (int i = 0; i < act_row_count(); i++) {
                const ActRow *ar = act_row(i);
                if (ar->group != (kind == TAB_MENUS ? 1 : 0))
                    continue;
                ActBinding shown;
                ActRowState st2 = act_row_state(&p, dev, i, &shown);
                Item it{i, i, short_label(tr(ar->label)), st2 == ACT_ROW_DEFAULT, {}};
                if (st2 == ACT_ROW_BOUND)
                    binding_inputs(shown, dev, it.codes);
                else if (st2 == ACT_ROW_DEFAULT)
                    default_inputs(ar->head, dev, it.codes);
                else if (st2 == ACT_ROW_CUSTOM) {
                    int from = ar->head;
                    const ActBinding *b = act_effective(&p, dev, ar->head, 0, &from);
                    if (b)
                        binding_inputs(*b, dev, it.codes);
                    else
                        it.by_default = true, default_inputs(ar->head, dev, it.codes);
                }
                items.push_back(it);
            }
        } else {
            int view = tab_view(kind), var = kind == TAB_HUNT ? a.weapon : 0;
            int ids[ACT_COUNT], n = act_order(view, ids, ACT_COUNT);
            for (int k = 0; k < n; k++) {
                int id = ids[k], from = id;
                const ActBinding *b = act_effective(&p, dev, id, var, &from);
                Item it{id, from, short_label(tr(act_label(id))), b == nullptr, {}};
                if (b)
                    binding_inputs(*b, dev, it.codes);
                else
                    default_inputs(id, dev, it.codes);
                items.push_back(it);
            }
        }
        // an input some action has chosen is no longer what the others read by default
        for (const Item &it : items)
            for (int code : it.codes) {
                bool taken = false;
                if (it.by_default)
                    for (const Item &o : items)
                        if (!o.by_default && o.from != it.from && std::find(o.codes.begin(), o.codes.end(), code) != o.codes.end())
                            taken = true;
                if (!taken)
                    add(code, it.key, it.label, it.from);
            }
    }
    auto conflict = [&](const std::vector<BvEntry> &e) {
        for (size_t i = 0; i < e.size(); i++)
            for (size_t j = i + 1; j < e.size(); j++) {
                if (e[i].from == e[j].from)
                    continue;
                if (kind == TAB_KEYS)
                    return true;
                if (simple ? act_rows_clash(&p, dev, e[i].key, e[j].key) : !shares_by_design(e[i].key, e[j].key, p.sheathed_attack))
                    return true;
            }
        return false;
    };
    size_t total = 0;
    for (auto &kv : by_code)
        total += kv.second.size();
    st.acts.reserve(total);
    st.ins.reserve(by_code.size());
    for (auto &kv : by_code) {
        size_t first = st.acts.size();
        for (const BvEntry &e : kv.second) {
            st.text.push_back(e.label);
            st.acts.push_back({e.key, st.text.back().c_str(), e.key == sel_key});
        }
        st.ins.push_back({kv.first, st.acts.data() + first, (int)kv.second.size(), conflict(kv.second)});
    }
}
BVColors bv_colors(const Theme &look) {
    ImU32 live = s.draft.menu_theme == THEME_BLUE ? IM_COL32(120, 240, 170, 255)
                 : s.draft.menu_theme == THEME_HUNTER ? IM_COL32(110, 220, 255, 255) : IM_COL32(150, 214, 150, 255);
    return bv_colors_from(look.panel | IM_COL32_A_MASK, look.text_dim, look.text, look.text_dim, look.accent,
                          look.accent_bright, look.warn, live);
}
// An input clicked on the drawing: while one is being chosen it is that press; else the focused row takes it
void bv_click(int code) {
    if (s.view == View::KeyCapture) {
        if (capture_chord.load()) capture_chord_push(code);
        else captured_key = code;
        return;
    }
    if (s.view != View::Actions)
        return;
    FocusTarget t = focus_target(s.focus);
    ActionTab &a = acts();
    s.error.clear();
    if (t.kind == 1 || t.kind == 2) {
        a.capture = t.kind == 1 ? t.key : act_row(t.key)->head;
        a.capture_row = t.kind == 2 ? t.key : -1;
        a.capture_add = false;
        action_take(code);
        a.capture = -1;
        a.capture_row = -1;
    } else if (t.kind >= 3 && t.kind <= 6) {
        s.capture_bind = t.kind == 3 ? t.key : t.kind == 5 ? CAPTURE_PAUSE : t.kind == 6 ? CAPTURE_FORGE : CAPTURE_CHAT;
        s.capture_add = false;
        bind_take(code);
        s.capture_bind = -1;
    } else
        s.error = tr("Select a row of the list first, then click the input for it.");
}
// The tabs over the drawing: what the list and the drawing show (L1 / R1 on a controller)
void draw_bind_tabs(float width) {
    ActionTab &a = acts();
    const Theme &look = theme();
    std::vector<TabDef> defs = tab_defs();
    tab_kind();  // (the current tab is one of them)
    float fs = ImGui::GetFontSize(), gap = fs * .4f, h = fs * 2.f;
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    float icon = fs * 1.5f, x = at.x + icon + gap * 2, room = width - 2 * (icon + gap * 2);
    std::vector<float> pw;
    float total = 0;
    for (const TabDef &d : defs) {
        pw.push_back(ImGui::CalcTextSize(tr(d.label)).x + fs * 1.6f);
        total += pw.back() + gap;
    }
    float shrink = total > room ? room / total : 1.f;
    SettingsIcons::draw(dl, ImVec2(at.x, at.y + (h - fs) * .5f), fs, s.draft.button_icons, SettingsIcons::Left, 0);
    SettingsIcons::draw(dl, ImVec2(at.x + width - icon, at.y + (h - fs) * .5f), fs, s.draft.button_icons, SettingsIcons::Right, 0);
    bool capturing = s.view == View::KeyCapture;
    for (int i = 0; i < (int)defs.size(); i++) {
        float w = pw[i] * shrink;
        ImGui::SetCursorScreenPos(ImVec2(x, at.y));
        ImGui::PushID(i);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        bool clicked = ImGui::InvisibleButton("##tab", ImVec2(w, h));
        ImGui::PopItemFlag();
        bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        g_bv_pointing |= hovered;
        bool active = a.tab == i;
        dl->AddRectFilled(ImVec2(x, at.y), ImVec2(x + w, at.y + h),
                          active ? look.tab_active : hovered && !capturing ? look.row_hover : look.tab, look.rounding);
        const char *name = tr(defs[i].label);
        ImVec2 sz = ImGui::CalcTextSize(name);
        float size = fs * (sz.x > w - fs * .4f ? (w - fs * .4f) / sz.x : 1.f);
        dl->AddText(ImGui::GetFont(), size, ImVec2(x + (w - sz.x * size / fs) * .5f, at.y + (h - size) * .5f),
                    active ? look.accent_bright : look.text, name);
        if (active)
            dl->AddRectFilled(ImVec2(x + w * .15f, at.y + h - 3), ImVec2(x + w * .85f, at.y + h), look.accent);
        if (clicked && !capturing) {
            a.tab = i;
            focus("act.tab");
        }
        x += w + gap;
    }
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + h + gap));
    ImGui::Dummy(ImVec2(width, 1));
}
void draw_bind_view(float width, float max_h, bool with_help) {
    ActionTab &a = acts();
    const Theme &look = theme();
    int kind = tab_kind();
    draw_bind_tabs(width);
    int sel_key = selected_key(kind);
    BvStore st;
    bv_collect(st, kind, sel_key);
    std::vector<int> sel, foc;
    auto it = st.inputs_of.find(sel_key);
    if (sel_key >= 0 && it != st.inputs_of.end())
        sel = it->second;
    int hov_key = s.view == View::Actions ? key_of(s.hovered, kind) : -1;
    it = st.inputs_of.find(hov_key);
    if (hov_key >= 0 && hov_key != sel_key && it != st.inputs_of.end())
        foc = it->second;
    int held[64];
    int n_held = host_input_held(held, 64);
    std::string hint = sel_key >= 0 ? fmt("Click to give it to: %s", key_label(sel_key, kind).c_str()) : "";
    BVParams p;
    p.scheme = a.dev == 0 ? BV_CONTROLLER : BV_KEYBOARD;
    p.inputs = st.ins.data(), p.n_inputs = (int)st.ins.size();
    p.selected_list = sel.data(), p.n_selected = (int)sel.size();
    p.focus_list = foc.data(), p.n_focus = (int)foc.size();
    p.capturing = s.view == View::KeyCapture;
    p.held = held, p.n_held = n_held;
    p.time_s = (float)ImGui::GetTime();
    p.click_hint = hint.empty() ? nullptr : hint.c_str();
    p.colors = bv_colors(look);
    p.font_px = ImGui::GetFontSize();
    p.max_height = max_h;
    float w = bv_fit_width(p, width), h = bv_height(p, w);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - w) * .5f);
    BVResult r = bv_draw("##bindview", w, h, p);
    g_bv_pointing |= ImGui::IsItemHovered();
    if (r.clicked)
        bv_click(r.clicked);
    ImGui::PushStyleColor(ImGuiCol_Text, vec(look.text_dim));
    ImGui::TextWrapped("%s", tr("Inputs you press light up. Point at one to see what is on it."));
    ImGui::PopStyleColor();
    if (with_help && !g_bv_help.empty()) {  // what the row is, under the drawing
        ImVec2 at = ImGui::GetCursorScreenPos();
        float gap = ImGui::GetStyle().ItemSpacing.y;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(at.x, at.y + gap * .5f), ImVec2(at.x + width, at.y + gap * .5f), look.divider);
        ImGui::Dummy(ImVec2(1, gap));
        float fs2 = ImGui::GetFontSize();
        float text_h = ImGui::CalcTextSize(g_bv_help.c_str(), nullptr, false, width).y;
        ImGui::BeginChild("##bvhelp", ImVec2(width, std::min(text_h + 2, fs2 * 7.5f)), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground);
        ImGui::TextWrapped("%s", g_bv_help.c_str());
        ImGui::EndChild();
    }
}
void reset_section() {
    Config f = config_defaults(), &c = s.draft;
    switch (s.page) {
    case 0:
        c.display_mode = f.display_mode;
        c.width = f.width;
        c.height = f.height;
        c.render_w = f.render_w;
        c.render_h = f.render_h;
        c.aspect_ratio = f.aspect_ratio;
        c.fov = f.fov;
        c.ui_anchor = f.ui_anchor;
        c.streamer_mode = f.streamer_mode;
        c.streamer_pad_position = f.streamer_pad_position;
        c.streamer_pad_size = f.streamer_pad_size;
        c.streamer_key_position = f.streamer_key_position;
        c.streamer_key_size = f.streamer_key_size;
        c.streamer_compact_keyboard = f.streamer_compact_keyboard;
        c.streamer_history = f.streamer_history;
        c.streamer_theme = f.streamer_theme;
        c.streamer_pad_opacity = f.streamer_pad_opacity;
        c.streamer_key_opacity = f.streamer_key_opacity;
        c.streamer_mouse_trail = f.streamer_mouse_trail;
        c.streamer_privacy = f.streamer_privacy;
        SDL_strlcpy(c.streamer_custom_bg, f.streamer_custom_bg, sizeof c.streamer_custom_bg);
        SDL_strlcpy(c.streamer_custom_accent, f.streamer_custom_accent, sizeof c.streamer_custom_accent);
        SDL_strlcpy(c.streamer_custom_live, f.streamer_custom_live, sizeof c.streamer_custom_live);
#if defined(MHGU_DUAL_SCREEN) && !defined(__ANDROID__) && !defined(MHGU_OHOS)  // (Android/OHOS: on its own tab)
        c.second_display = f.second_display;
        SDL_strlcpy(c.bottom_panels, f.bottom_panels, sizeof c.bottom_panels);
        c.bottom_background = f.bottom_background;
        SDL_strlcpy(c.bottom_wallpaper, f.bottom_wallpaper, sizeof c.bottom_wallpaper);
        c.bottom_window = f.bottom_window;
#endif
        break;
    case 1:
        c.fsr = f.fsr;
        c.accel_preset = f.accel_preset;
        c.fsr_quality = f.fsr_quality;
        c.fsr_sharpness = f.fsr_sharpness;
        c.fsr_objmotion = f.fsr_objmotion;
        c.fsr_reactive = f.fsr_reactive;
        c.fsr_animsurf = f.fsr_animsurf;
        c.framegen = f.framegen;
        c.show_fps = f.show_fps;
        c.show_battery = f.show_battery;
        c.show_temperature = f.show_temperature;
        c.fps = f.fps;
        c.background_fps = f.background_fps;
        c.vsync = f.vsync;
        c.shader_prewarm = f.shader_prewarm;
        c.jit = f.jit;
        c.draw_distance = f.draw_distance;
        c.aniso = f.aniso;
        c.texture_dump = f.texture_dump;
        c.texture_pack = f.texture_pack;
        c.smooth_gradients = f.smooth_gradients;
        c.fix_kerning = f.fix_kerning;
        c.fix_walk_cycle = f.fix_walk_cycle;
        c.bold_text = f.bold_text;
        c.compat_mode = f.compat_mode;
        c.deck_fixes = f.deck_fixes;
        c.hdr = f.hdr;
        c.hdr_peak = f.hdr_peak;
        c.hdr_game = f.hdr_game;
        c.hdr_ui = f.hdr_ui;
        c.hdr_tonemap = f.hdr_tonemap;
        c.hdr_gamma = f.hdr_gamma;
        c.hdr_exposure = f.hdr_exposure;
        c.hdr_highlights = f.hdr_highlights;
        c.hdr_shadows = f.hdr_shadows;
        c.hdr_contrast = f.hdr_contrast;
        c.hdr_saturation = f.hdr_saturation;
        c.hdr_highlight_saturation = f.hdr_highlight_saturation;
        c.hdr_flare = f.hdr_flare;
        c.hdr_bloom = f.hdr_bloom;
        c.hdr_scene = f.hdr_scene;
        c.hdr_format = f.hdr_format;
        c.hdr_analysis = f.hdr_analysis;
        c.msaa = f.msaa;
        c.fxaa = f.fxaa;
        c.fxaa_mode = f.fxaa_mode;
        c.volume = f.volume;
        c.mute_in_background = f.mute_in_background;
        c.voice_mode = f.voice_mode;
        SDL_strlcpy(c.talk_key, f.talk_key, sizeof c.talk_key);
        c.talk_button = f.talk_button;
        c.mic_volume = f.mic_volume;
        c.noise_suppression = f.noise_suppression;
        c.voice_volume = f.voice_volume;
        c.audio_output = f.audio_output;
        SDL_strlcpy(c.audio_device, f.audio_device, sizeof c.audio_device);
        break;
    case 2:
        c.face_buttons = f.face_buttons;
        c.stick_deadzone[0] = f.stick_deadzone[0];
        c.stick_deadzone[1] = f.stick_deadzone[1];
        c.camera_key_speed = f.camera_key_speed;
        c.stick_camera_smoothing = f.stick_camera_smoothing;
        SDL_strlcpy(c.controller, f.controller, sizeof c.controller);
        c.background_input = f.background_input;
        c.kbm_prompts = f.kbm_prompts;
        c.menu_chord = f.menu_chord;
        c.title_back_exit = f.title_back_exit;
        c.combo_window = f.combo_window;
        c.gyro = f.gyro;
        c.game_buttons = f.game_buttons;
        c.mouse_sensitivity = f.mouse_sensitivity;
        c.mouse_sensitivity_y = f.mouse_sensitivity_y;
        c.mouse_invert_y = f.mouse_invert_y;
        c.mouse_smoothing = f.mouse_smoothing;
        c.mouse_capture = f.mouse_capture;
        c.menu_mouse = f.menu_mouse;
        c.mouse_input = f.mouse_input;
        c.hybrid_input = f.hybrid_input;
        c.lock_on = f.lock_on;
        c.persistent_lock_on = f.persistent_lock_on;
        SDL_strlcpy(c.chat_key, f.chat_key, sizeof c.chat_key);
        SDL_strlcpy(c.pause_key, f.pause_key, sizeof c.pause_key);
        SDL_strlcpy(c.forge_key, f.forge_key, sizeof c.forge_key);
        memcpy(c.binds, f.binds, sizeof c.binds);
        break;
    case 3:
        c.ldn_port = f.ldn_port;
        SDL_strlcpy(c.ldn_join, f.ldn_join, sizeof c.ldn_join);
        SDL_strlcpy(c.ldn_server, f.ldn_server, sizeof c.ldn_server);
        SDL_strlcpy(c.ldn_key, f.ldn_key, sizeof c.ldn_key);
        c.ldn_direct = f.ldn_direct;
        c.ldn_autokick = f.ldn_autokick;
        c.allow_live_join = f.allow_live_join;
        c.ldn_ryu_serve = f.ldn_ryu_serve;
        c.ldn_ryu_serve_port = f.ldn_ryu_serve_port;
        c.ldn_room_serve = f.ldn_room_serve;
        c.ldn_room_serve_port = f.ldn_room_serve_port;
        c.ldn_room_host = f.ldn_room_host;
        SDL_strlcpy(c.ldn_ryu_servers, f.ldn_ryu_servers, sizeof c.ldn_ryu_servers);
        SDL_strlcpy(c.ldn_ryu_host, f.ldn_ryu_host, sizeof c.ldn_ryu_host);
        SDL_strlcpy(c.ldn_ryu_pass, f.ldn_ryu_pass, sizeof c.ldn_ryu_pass);
        SDL_strlcpy(c.ldn_room_server, f.ldn_room_server, sizeof c.ldn_room_server);
        SDL_strlcpy(c.ldn_room_pass, f.ldn_room_pass, sizeof c.ldn_room_pass);
        SDL_strlcpy(c.ldn_room_nick, f.ldn_room_nick, sizeof c.ldn_room_nick);
        break;
    case FRIENDS_PAGE:  // (the friends list and code live in the save folder, not here: only the requests switch)
        c.ldn_friend_requests = f.ldn_friend_requests;
        c.ldn_friend_online_notices = f.ldn_friend_online_notices;
        c.ldn_friend_hub_notices = f.ldn_friend_hub_notices;
        c.ldn_friend_status = f.ldn_friend_status;
        break;
    case MISC_PAGE:
        c.sync_small_monsters = f.sync_small_monsters;
        c.lag_compensation = f.lag_compensation;
        c.late_join = f.late_join;
        c.accept_modded_damage = f.accept_modded_damage;
        c.village_in_hub = f.village_in_hub;
        c.quest_hold_send = f.quest_hold_send;
        c.share_urgent = f.share_urgent;
        c.share_deviant = f.share_deviant;
        c.hp = f.hp;
        quest_keys();
        break;
    case MODS_PAGE:
        for (auto &m : mods.draft)
            m.on = m.name[0] != '_';
        std::sort(mods.draft.begin(), mods.draft.end(),
                  [](const ModEntry &a, const ModEntry &b) { return strcasecmp(a.name, b.name) < 0; });
        c.forge_scale = f.forge_scale;
        break;
    case CHEATS_PAGE:
        for (int i = 0; i < (int)cheat_tab.draft.size(); ++i)
            cheat_tab.draft[i] = 1;
        break;
    case TOUCH_PAGE:
        c.touch_enable = f.touch_enable;
        c.touch_hide_with_controller = f.touch_hide_with_controller;
        c.touch_icon_set = f.touch_icon_set;
        c.touch_look = f.touch_look;
        c.touch_opacity = f.touch_opacity;
        c.touch_floating_left = f.touch_floating_left;
        c.touch_camera_speed = f.touch_camera_speed;
        memcpy(c.touch_combo, f.touch_combo, sizeof c.touch_combo);
        memcpy(c.touch_combo_name, f.touch_combo_name, sizeof c.touch_combo_name);
        memcpy(c.touch_combo_pad, f.touch_combo_pad, sizeof c.touch_combo_pad);
        memcpy(c.touch_combo_key, f.touch_combo_key, sizeof c.touch_combo_key);
        break;
#if defined(__ANDROID__) || defined(MHGU_OHOS)
    case ANDROID_PAGE:  // (OHOS: the same page; without this, Save silently dropped its rows' edits)
#if defined(MHGU_OHOS)
        c.upscale = f.upscale;
        c.ohos_framegen = f.ohos_framegen;
#endif
        SDL_strlcpy(c.save_dir, f.save_dir, sizeof c.save_dir);
        c.backups_on = f.backups_on;
        c.save_backups = f.save_backups;
        SDL_strlcpy(c.game_dir, f.game_dir, sizeof c.game_dir);
#ifdef MHGU_DUAL_SCREEN
        c.second_display = f.second_display;
        SDL_strlcpy(c.bottom_panels, f.bottom_panels, sizeof c.bottom_panels);
        c.bottom_background = f.bottom_background;
        SDL_strlcpy(c.bottom_wallpaper, f.bottom_wallpaper, sizeof c.bottom_wallpaper);
        c.swap_screens = f.swap_screens;
#endif
        break;
#endif
    case APP_PAGE:
        c.language = f.language;
        c.menu_theme = f.menu_theme;
        c.menu_scale = f.menu_scale;
        c.menu_confirm = f.menu_confirm;
        SDL_strlcpy(c.save_location, f.save_location, sizeof c.save_location);
#if !defined(__ANDROID__) && !defined(MHGU_OHOS)  // (Android/OHOS: on its own tab)
        c.backups_on = f.backups_on;
        c.save_backups = f.save_backups;
#endif
        SDL_strlcpy(c.backup_location, f.backup_location, sizeof c.backup_location);
        c.button_icons = f.button_icons;
        c.confirm_exit = f.confirm_exit;
        c.updates = f.updates;
        c.update_notice = f.update_notice;
        c.bonus_content = f.bonus_content;
        break;
    }
    rm_ui_reset_page(s.page);
    pop();
}
// Suggested order: the mods that replace each other's files keep their places among the mods that are on, with the
// ones that change the most files first and the small tweaks last, so a tweak wins over an overhaul.
std::vector<ModEntry> suggested_mods() {
    std::vector<ModEntry> order = mods.draft;
    auto result = mods.scan;
    if (!result || !result->done)
        return order;
    std::vector<int> slots;
    std::vector<std::string> involved;
    for (int i = 0; i < (int)order.size(); ++i) {
        if (!order[i].on)
            continue;
        for (int k = 0; k < result->scan.nconflicts; ++k) {
            const ModConflict &c = result->scan.conflicts[k];
            if (!c.replaced)
                continue;
            const std::string &a = result->names[c.a], &b = result->names[c.b];
            int ia = mod_index(a), ib = mod_index(b);
            if (ia >= 0 && ib >= 0 && mods.draft[ia].on && mods.draft[ib].on && (order[i].name == a || order[i].name == b)) {
                slots.push_back(i);
                involved.push_back(order[i].name);
                break;
            }
        }
    }
    auto files = [&](const std::string &name) {
        auto at = std::find(result->names.begin(), result->names.end(), name);
        return at == result->names.end() ? 0 : result->scan.files[at - result->names.begin()];
    };
    std::stable_sort(involved.begin(), involved.end(),
                     [&](const std::string &a, const std::string &b) { return files(a) > files(b); });
    for (size_t k = 0; k < slots.size(); ++k)
        snprintf(order[slots[k]].name, sizeof order[slots[k]].name, "%s", involved[k].c_str());
    return order;
}
// One row per pair of mods that are on and change the same file or archive entry; selecting it picks the one used
void conflict_rows(std::vector<Row> &r) {
    auto result = mods.scan;
    if (!result || !result->done)
        return;
    for (int k = 0; k < result->scan.nconflicts; ++k) {
        const ModConflict &c = result->scan.conflicts[k];
        if (!c.replaced)  // (archives whose changes are combined are not a problem)
            continue;
        int ia = mod_index(result->names[c.a]), ib = mod_index(result->names[c.b]);
        if (ia < 0 || ib < 0 || !mods.draft[ia].on || !mods.draft[ib].on)
            continue;
        if (ia > ib)
            std::swap(ia, ib);
        std::string a = mods.draft[ia].name, b = mods.draft[ib].name;
        std::string first = mod_title(a), second = mod_title(b);
        std::string text = fmt("%s and %s both change %d file(s); %s is used", first.c_str(), second.c_str(), c.replaced,
                               second.c_str());
        action(r, "mods.conflict." + std::to_string(k), text, []() {});
        {  // select it to choose which of the two is used: that one moves below the other
            Row &row = r.back();
            Row copy = row;
            copy.title = tr("Which mod is used?");
            row.menu = true;
            row.activate = [copy, a, b, first, second]() {
                choices(copy, {fmt("Use %s", first.c_str()), fmt("Use %s", second.c_str())}, 1, [a, b](int v) {
                    int ia = mod_index(a), ib = mod_index(b), win = v ? ib : ia, lose = v ? ia : ib;
                    if (ia < 0 || ib < 0 || win > lose)
                        return;
                    ModEntry moved = mods.draft[win];
                    mods.draft.erase(mods.draft.begin() + win);
                    mods.draft.insert(mods.draft.begin() + lose, moved);  // (the loser is now one place earlier)
                    s.saved_notice = false;
                });
            };
        }
    }
}
// "Add a cheat": a text box to paste one into (Ctrl+V); Accept checks it, adds it to cheats/added.txt and turns it on
void add_cheat() {
    keyboard(tr("Copy a cheat (its [Name] line and its codes), then Paste and Add."), "", 65536,
             [](const std::string &text, std::string &error) {
                 int before = cheats_count();
                 char err[256];
                 if (!cheats_add(text.c_str(), err, sizeof err)) {
                     error = tr(err);
                     return false;
                 }
                 for (int i = before; i < cheats_count(); ++i) {  // (on, and running from the next frame)
                     cheat_tab.draft.push_back(1);
                     cheat_tab.saved.push_back(1);
                     cheat_tab.ids.push_back(cheat_id(i));
                 }
                 return true;
             }, Editor::Paste);
}
void cheat_rows(std::vector<Row> &r) {
    action(r, "cheats.add", tr("Add a cheat"), []() { add_cheat(); });
    r.back().help = tr("Paste a cheat code (Atmosphere format, as for Ryujinx). It is saved in cheats/added.txt and turns on right away.");
    header(r, "cheats.header", tr("Cheats"));
    if (cheat_tab.draft.empty())
        action(r, "cheats.none", tr("No cheats found in the cheats folder"), []() {});
    for (int i = 0; i < (int)cheat_tab.draft.size(); ++i) {
        Row row;
        row.id = "cheat." + std::to_string(i);
        row.title = cheats_name(i);
        row.help = cheats_file(i);
        if (cheats_master(i)) {
            row.value = tr("Always on");
            row.enabled = false;
        } else {
            row.value = tr(cheat_tab.draft[i] ? "On" : "Off");
            row.adjust = [i](int d) {
                cheat_tab.draft[i] = d > 0;
                s.saved_notice = false;
            };
            row.activate = [i]() {
                cheat_tab.draft[i] = !cheat_tab.draft[i];
                s.saved_notice = false;
            };
        }
        r.push_back(std::move(row));
    }
}
// Both lists use the same row menu. Only the grip starts a drag.
void mod_menu(Row &row, bool on, std::function<void(bool)> set_on, int settings_page = 0) {
    Row copy = row;
    row.menu = true;
    row.activate = [copy, on, set_on, settings_page]() {
        std::vector<std::string> items = {tr(on ? "Turn off" : "Turn on")};
        if (settings_page)
            items.push_back(tr("Settings"));
        if (copy.move) {
            items.push_back(tr("Move up"));
            items.push_back(tr("Move down"));
        }
        choices(copy, std::move(items), -1, [copy, on, set_on, settings_page](int v) {
            if (v == 0)
                set_on(!on);
            else if (settings_page && v == 1) {
                s.rm_page = settings_page;
                s.rm_title = copy.title;
                push(View::RmSettings, "");
            } else if (copy.move)
                copy.move(v == (settings_page ? 2 : 1) ? -1 : 1);
        });
    };
}
void forge_mods_rows(std::vector<Row> &r) {
    if (!mods.scan)
        start_scan();
    auto result = mods.scan;  // (the scan thread fills it; `done` says when)
    if (mods.draft.empty())
        action(r, "mods.none", tr("No mods found in the mods folder"), []() {});
    for (int i = 0; i < (int)mods.draft.size(); ++i) {
        std::string name = mods.draft[i].name;
        bool on = mods.draft[i].on, clash = false;
        if (on && result->done)
            for (int k = 0; k < result->scan.nconflicts && !clash; ++k) {
                const ModConflict &c = result->scan.conflicts[k];
                if (!c.replaced || (result->names[c.a] != name && result->names[c.b] != name))
                    continue;
                int other = mod_index(result->names[result->names[c.a] == name ? c.b : c.a]);
                clash = other >= 0 && mods.draft[other].on;
            }
        Row row;
        row.id = "mod." + name;
        row.title = mod_title(name);
        row.value = std::string(tr(on ? "On" : "Off")) + (clash ? " !" : "");
        row.cold = true;
        auto set_on = [name](bool v) {
            int at = mod_index(name);
            if (at >= 0 && mods.draft[at].on != v) {
                mods.draft[at].on = v;
                s.saved_notice = false;
            }
        };
        row.adjust = [set_on](int d) { set_on(d > 0); };
        if (mods.draft.size() > 1) {
            row.help = tr("Drag to reorder. Save and restart to apply.");
            row.move = [name](int d) {
                int at = mod_index(name), to = at + d;
                if (at < 0 || to < 0 || to >= (int)mods.draft.size() || to == at)
                    return;
                ModEntry moved = mods.draft[at];
                mods.draft.erase(mods.draft.begin() + at);
                mods.draft.insert(mods.draft.begin() + to, moved);
                s.saved_notice = false;
            };
        }
        mod_menu(row, on, set_on);
        r.push_back(std::move(row));
    }
    header(r, "mods.header", tr("Load order"));  // (the rows below are not mods)
    if (!result->done) {
        action(r, "mods.scanning", tr("Checking for conflicts..."), []() {});
    } else {
        std::vector<Row> found;
        conflict_rows(found);
        if (found.empty())
            action(r, "mods.clear", tr("No conflicts found"), []() {});
        else {
            action(r, "mods.conflicts", fmt("Mods change the same files (%d): select to review", (int)found.size()),
                   []() { push(View::Conflicts, ""); });
            r.back().value = "!";
        }
    }
    auto order = suggested_mods();
    action(
        r, "mods.suggest", tr("Apply suggested order"),
        [order]() {
            mods.draft = order;
            s.saved_notice = false;
        },
        !same_mods(order, mods.draft));
    action(r, "mods.rescan", tr("Rescan mods"), []() {
        std::vector<ModEntry> now(MODS_MAX);
        int n = mods_installed(now.data(), MODS_MAX);
        // new folders join the end (on), gone ones leave; the order and the switches of the rest stay
        std::vector<ModEntry> next;
        for (const auto &m : mods.draft)
            for (int i = 0; i < n; ++i)
                if (!strcmp(now[i].name, m.name)) {
                    next.push_back(m);
                    break;
                }
        mods.draft = next;
        for (int i = 0; i < n; ++i)
            if (mod_index(now[i].name) < 0) {
                now[i].on = true;  // (as at start: a mod added later loads)
                mods.draft.push_back(now[i]);
            }
        mods.scan.reset();
    });
    if (reload_api.status) {
        int reloaded = 0, failed = 0, restart_only = 0;
        int reload = reload_api.status(&reloaded, &failed, &restart_only);
        const char *blocked = reload_api.blocked();
        action(r, "mods.reload", tr("Reload mods"), []() {
            s.error.clear();
            if (reload_api.request())
                return;
            const char *why = reload_api.blocked();
            s.error = tr(why ? why : "Could not start the reload. Try again.");
        }, !blocked && reload != FORGE_RELOAD_PENDING);
        r.back().help = blocked ? tr(blocked) : tr("For mod makers: reads the running mods' files, code patches and Forge plugins again without a restart. A changed file shows once its screen or area loads again. Some patches and plugins still need a restart (log.txt says which and why). If the game is paused, resume it.");
        if (reload == FORGE_RELOAD_PENDING)
            action(r, "mods.reload.status", tr("Reloading mods..."), []() {}, false);
        else if (reload == FORGE_RELOAD_COMPLETE)
            action(r, "mods.reload.status", fmt("%d reloaded, %d failed, %d need a restart", reloaded, failed, restart_only),
                   []() {}, false);
    }
    // Forge's menu (its plugins' settings) opens with a key ([Controls] ForgeMenuKey): with a controller alone (an
    // Android TV box) this row is the way in. It opens over this menu, which waits under it; closing it comes back here (runtime/overlay.cpp).
    header(r, "mods.forge.header", tr("Forge plugins"));
    // Forge itself is built in (its About/Loaded Plugins window and its menu key work even with no plugins), so this row
    // is always available; gating it on "a plugin with an ImGui entry point started" blacked it out on a clean install.
    action(r, "mods.forge", tr("Open the Forge menu"), []() { forge_requested = true; });
    r.back().help = tr("The Forge plugins' own settings, over this menu. Cancel (the button that goes back in the game's menus) or Start + Back closes it and comes back here. On a keyboard the Forge menu key (Insert unless changed in Keybinds) opens and closes it.");
    number(r, "mods.forge.scale", "Forge menu scale (%)", &s.draft.forge_scale, (int)lo("ForgeMenuScale"), (int)hi("ForgeMenuScale"), 10, ini("ForgeMenuScale"));
}
// The playback devices plugged in now, by the names [Audio] Device keeps (looked up once a second: the rows are
// rebuilt every frame). Left out: a name the file couldn't hold or read back.
std::vector<std::string> playback_devices() {
    static std::vector<std::string> list;
    static Uint64 when;
    if (when && SDL_GetTicks() - when < 1000)
        return list;
    when = SDL_GetTicks();
    list.clear();
    int n = 0;
    SDL_AudioDeviceID *ids = SDL_GetAudioPlaybackDevices(&n);  // (none before the game opens its audio)
    for (int i = 0; ids && i < n; ++i) {
        const char *name = SDL_GetAudioDeviceName(ids[i]);
        if (name && *name && strlen(name) < sizeof s.draft.audio_device && !strpbrk(name, "\r\n;#") &&
            SDL_strcasecmp(name, "Default") && std::find(list.begin(), list.end(), name) == list.end())
            list.push_back(name);
    }
    SDL_free(ids);
    return list;
}
#ifdef MHGU_DUAL_SCREEN
// The Dual Screen rows (Android tab; PC: Display tab): on / off, and the bottom screen's panels from a list of MHXX-style layouts
// (bottom_hud.c). A list in the ini that is none of these shows as "Custom" and is kept until another is picked.
struct BottomLayout {
    const char *name, *panels;
};
const BottomLayout bottom_layouts[] = {
    {"MHXX: item, map, Hunter Arts right", BOTTOM_PANELS_DEFAULT},
    {"Map, target camera, Hunter Arts right", "map@0,0 target@0,2 arts3v@2,0"},
    {"Hunter Arts left, map, target camera", "arts3v@0,0 map@2,0 target@2,2"},
    {"Hunter Arts in a row, map, item bar, target", "arts3h@0,0 map@0,1 itembar@2,1 target@2,2"},
    {"Status, item bar, target, map", "status@0,0 itembar@0,1 target@0,2 map@2,1"},
    {"Status, Hunter Arts in a row, item bar, target", "status@0,0 arts3h@0,1 itembar@0,2 target@2,2"},
    {"MHXX default: Hunter Arts, D-pad, target", "arts3v@0,0 dpad@2,0 target@2,2"},
};
// The BMPs in wallpapers/ in the app's files (second_display_android.c loads the chosen one from there), sorted by name;
// looked up once a second (the rows are rebuilt every frame).
std::vector<std::string> wallpaper_files() {
    static std::vector<std::string> files;
    static Uint64 when;
    if (when && SDL_GetTicks() - when < 1000)
        return files;
    when = SDL_GetTicks();
    files.clear();
    if (DIR *d = opendir("wallpapers")) {
        while (struct dirent *e = readdir(d)) {
            size_t n = strlen(e->d_name);
            if (n > 4 && n < sizeof s.draft.bottom_wallpaper && !strcasecmp(e->d_name + n - 4, ".bmp"))
                files.push_back(e->d_name);
        }
        closedir(d);
    }
    std::sort(files.begin(), files.end());
    return files;
}
void dual_screen_rows(std::vector<Row> &r) {
    Config &c = s.draft;
    header(r, "dual.header", tr("Dual screen"));
    bool there = config_second_display_available();
#if defined(__ANDROID__) || defined(MHGU_OHOS)
    add_bool(r, "dual", "Bottom screen (dual-screen handheld)", &c.second_display, ini("SecondDisplay"));
    r.back().help = tr("MHXX's bottom screen on this device's second screen: the item bar, the map, the Hunter Arts and the other panels you pick leave the main screen and show there, and touching them works like on the 3DS (use a Hunter Art, the item, switch the target). For dual-screen handhelds such as the AYN Thor; needs a device with a second screen.");
#else
    add_bool(r, "dual", "Bottom screen (second monitor)", &c.second_display, ini("SecondDisplay"));
    r.back().help = tr("MHXX's bottom screen in a window of its own: the item bar, the map, the Hunter Arts and the other panels you pick leave the game's window and show there, and touching or clicking them works like on the 3DS (use a Hunter Art, the item, switch the target). Full screen it fills another monitor than the game's (a small touch screen, a dual-screen handheld's second panel); windowed it goes on any monitor.");
    there = there || c.bottom_window == BOTTOM_WINDOW_WINDOWED;  // (a window needs no second monitor)
#endif
    if (!there) {  // (no second display: greyed out, the setting kept as it is)
        r.back().enabled = false;
#if defined(__ANDROID__) || defined(MHGU_OHOS)
        r.back().value = tr("No second screen");
#else
        r.back().value = tr("No second monitor");
#endif
    }
#if !defined(__ANDROID__) && !defined(MHGU_OHOS)
    // (with the options while it is on, and also while it is greyed out: Windowed is how a PC with one monitor gets it)
    if (c.second_display || !there) {
        add_choice(
            r, "dual.window", "Bottom screen window", c.bottom_window, {tr("Full screen"), tr("Windowed")},
            [](int v) { s.draft.bottom_window = v; }, ini("Window"));
        r.back().help = tr("Full screen: the bottom screen fills the first monitor the game isn't on and never takes the focus from the game (for a touch screen or a handheld's second panel). Windowed: an ordinary window you move and size on any monitor, the panels keeping their shape; click it and press F11 for full screen on its monitor and back.");
    }
#endif
    if (!there) return;
    if (!c.second_display) return;  // (its options only while it is on)
#if defined(__ANDROID__) || defined(MHGU_OHOS)
    add_bool(r, "dual.swap", "Swap screens", &c.swap_screens, ini("SwapScreens"));
    r.back().help = tr("The game on the second screen and the bottom screen on the one the app opened on, for devices whose second screen is the top one (such as the Retroid Dual Screen add-on). Applies at Save; keep it within 15 seconds or the screens switch back by themselves.");
#endif
    constexpr int n = (int)(sizeof bottom_layouts / sizeof bottom_layouts[0]);
    std::vector<std::string> names;
    int now = n;
    for (int i = 0; i < n; i++) {
        names.push_back(tr(bottom_layouts[i].name));
        if (!strcmp(c.bottom_panels, bottom_layouts[i].panels)) now = i;
    }
    if (now == n) names.push_back(tr("Custom (from mhguxx-relink.ini)"));
    add_choice(
        r, "dual.panels", "Bottom screen panels", now, names,
        [](int v) {
            constexpr int count = (int)(sizeof bottom_layouts / sizeof bottom_layouts[0]);
            if (v < count) SDL_strlcpy(s.draft.bottom_panels, bottom_layouts[v].panels, sizeof s.draft.bottom_panels);
        },
        ini("Panels"));
    add_choice(
        r, "dual.background", "Bottom screen background", c.bottom_background, {tr("Wallpaper"), tr("Dark"), tr("Black (OLED: off)")},
        [](int v) { s.draft.bottom_background = v; }, ini("Background"));
    if (c.bottom_background != BOTTOM_BG_WALLPAPER) return;
    std::vector<std::string> files = wallpaper_files();
    files.insert(files.begin(), "");
    auto at = std::find(files.begin(), files.end(), std::string(c.bottom_wallpaper));
    if (at == files.end()) at = files.insert(files.end(), c.bottom_wallpaper);
    std::vector<std::string> shown;
    for (const std::string &f : files)
        shown.push_back(f.empty() ? tr("Change every 30 seconds") : f.size() > 4 ? f.substr(0, f.size() - 4) : f);
    add_choice(
        r, "dual.wallpaper", "Bottom screen wallpaper", (int)(at - files.begin()), shown,
        [files](int v) { SDL_strlcpy(s.draft.bottom_wallpaper, files[(size_t)v].c_str(), sizeof s.draft.bottom_wallpaper); },
        ini("Wallpaper"));
#if defined(__ANDROID__) || defined(MHGU_OHOS)
    r.back().help = tr("Your own pictures: put 24-bit BMP files in the wallpapers folder in the app's files (Files folder above lets you reach it). They are scaled to cover the bottom screen.");
#else
    r.back().help = tr("Your own pictures: put 24-bit BMP files in the wallpapers folder beside the game. They are scaled to cover the bottom screen.");
#endif
}
#endif
// Match config precision, including fractional steps like 0.025.
std::string mod_number(double value) {
    char buf[64];
    snprintf(buf, sizeof buf, "%.6g", value);
    return buf;
}

// Rows contributed by Runtime Mods: appended at the end of the page they name, only while mods are loaded,
// so with no runtime mods the page contents and the navigation tests stay exactly as before.
void append_runtime_mod_rows(std::vector<Row> &rows, int page) {
    const int language = s.draft.language;
    struct GroupRows {
        std::vector<Row> &rows;
        Row::Fold fold = Row::Fold::None;
    } group_rows{rows};
    rm_ui_rows(page, language, [](void *ctx, const RmUiRow *u) {
        auto &group = *(GroupRows *)ctx;
        auto &r = group.rows;
        Row row;
        row.id = u->id;
        row.title = u->title;
        if (u->kind == RM_UI_SETTING_GROUP) {
            const std::string id = row.id;
            const bool open = s.rm_open_groups.count(id) != 0;
            group.fold = open ? Row::Fold::Open : Row::Fold::Closed;
            row.fold = group.fold;
            row.action = true;
            row.adjust = [id](int delta) {
                if (delta > 0) s.rm_open_groups.insert(id);
                else if (delta < 0) s.rm_open_groups.erase(id);
                focus(id);
            };
            row.activate = [adjust = row.adjust, open]() { adjust(open ? -1 : 1); };
            r.push_back(std::move(row));
            return;
        }
        if (group.fold == Row::Fold::Closed) return;
        if (group.fold == Row::Fold::Open) row.fold = Row::Fold::Child;
        row.value = u->value;
        row.help = u->help;
        row.enabled = u->enabled != 0;
        row.cold = u->cold != 0;
        row.action = u->action != 0;
        row.header = u->header != 0;
        row.menu = u->menu != 0;
        const std::string id = row.id;
        if (s.view == View::RmMods && row.header && id == "rm.manage.header")
            return;  // the subview already displays its title
        if (u->kind == RM_UI_FLOAT) {
            add_number(r, id, u->title,
                       [id]() { return rm_ui_get_float(id.c_str()); },
                       [id](double v) { rm_ui_set_float(id.c_str(), v); s.saved_notice = false; },
                       u->fmin, u->fmax, u->fstep > 0 ? u->fstep : 0.1, false, nullptr);
            auto &number = r.back();
            number.enabled = row.enabled;
            number.cold = row.cold;
            number.help = u->help;
            number.fold = row.fold;
            // Missing bounds use the host's +/- one million sentinels. Dragging
            // across that range would make one pixel jump thousands of steps.
            double span = u->fmax - u->fmin;
            double value = rm_ui_get_float(id.c_str());
            if (u->fmin != -1000000.0 && u->fmax != 1000000.0 && span > 0 && std::isfinite(span) &&
                u->fstep > 0 && std::isfinite(u->fstep) && std::isfinite(span / u->fstep) && std::isfinite(value)) {
                number.slider = {u->fmin, u->fmax, u->fstep, value, u->fdefault};
                number.value = mod_number(value);
                number.activate = [id, title = number.title, a = number.slider, text = number.value]() {
                    std::string range = "[" + mod_number(a.low) + " ... " + mod_number(a.high) + "]";
                    keyboard(title + "  " + range, text, 48, [id, a, range, text](
                                 const std::string &input, std::string &error) {
                        if (input == text)
                            return true;  // accepting a rounded display value must not edit it
                        char *end;
                        double v = std::strtod(input.c_str(), &end);
                        if (end == input.c_str() || *end || !std::isfinite(v) || v < a.low || v > a.high) {
                            error = range;
                            return false;
                        }
                        rm_ui_set_float(id.c_str(), v);
                        s.saved_notice = false;
                        return true;
                    });
                    s.keyboard.select_all = true;
                };
            }
            return;
        }
        if (u->kind == RM_UI_TEXT) {
            Row t;
            t.id = id;
            t.title = u->title;
            t.value = u->value;
            t.help = u->help;
            t.enabled = u->enabled != 0;
            t.cold = u->cold != 0;
            t.fold = row.fold;
            const std::string title = t.title;
            t.activate = [id, title]() {
                keyboard(title, rm_ui_get_text(id.c_str()), RM_UI_TEXT_MAX - 1,
                         [id](const std::string &typed, std::string &error) {
                             if (rm_ui_set_text(id.c_str(), typed.c_str()) != 0) {
                                 error = rm_ui_last_error();
                                 return false;
                             }
                             return true;
                         });
            };
            r.push_back(std::move(t));
            return;
        }
        if (u->kind == RM_UI_ORDER) {
            if (u->movable)
                row.move = [id](int d) {
                    rm_ui_adjust(id.c_str(), d);
                    s.saved_notice = false;
                };
            mod_menu(row, u->on, [id](bool) {
                rm_ui_activate(id.c_str());
                s.saved_notice = false;
            }, u->settings_page);
        } else if (row.header) {
            // Keep report entries focusable for scrolling and reading their help with a controller.
            if (s.view == View::RmMods && !row.help.empty()) {
                row.header = false;
                row.enabled = true;
            }
        } else if (row.action) {
            row.activate = [id]() { rm_ui_activate(id.c_str()); };
        } else {
            Row copy = row;
            row.adjust = [id](int d) { rm_ui_adjust(id.c_str(), d); };
            if (row.menu) {
                std::vector<std::string> names;
                for (int i = 0; i < u->nchoices; ++i) names.push_back(u->choices[i]);
                const int selected = u->selected;
                row.activate = [copy, names, selected, id]() {
                    choices(copy, names, selected, [id](int v) { rm_ui_set_choice(id.c_str(), v); });
                };
            } else if (u->kind == RM_UI_BOOL) {
                row.activate = [id]() { rm_ui_activate(id.c_str()); };
            }
        }
        r.push_back(std::move(row));
    }, &group_rows);
}
std::vector<Row> main_rows() {
    std::vector<Row> r;
    Config &c = s.draft;
    switch (s.page) {
    case 0:
#if defined(__ANDROID__) || defined(MHGU_CLOUD_PC) || defined(MHGU_OHOS)
        action(r, "cloud.open", "MHGU CLOUD", []() { open_cloud(); });
#endif
        add_choice(
            r, "display.mode", "Window mode", c.display_mode,
            {tr("Windowed"), tr("Fullscreen"), tr("Borderless")}, [](int v) { c.display_mode = v; }, ini("Mode"));
        add_choice(
            r, "display.auto", "Screen resolution", !c.width ? 0 : 1, {tr("Desktop"), tr("Custom")},
            [](int v) {
                s.draft.width = v ? 1920 : 0;
                s.draft.height = v ? 1080 : 0;
            },
            ini("Resolution"));
        if (c.width) {
            int sw, sh;
            screen_max(sw, sh);
            number(r, "display.width", "Width", &c.width, 320, sw, 80, ini("Resolution"));
            number(r, "display.height", "Height", &c.height, 180, sh, 45, ini("Resolution"));
        }
        add_choice(
            r, "render.auto", "Render resolution", !c.render_w ? 0 : 1, {tr("Auto"), tr("Custom")},
            [](int v) {
                s.draft.render_w = v ? 1920 : 0;
                s.draft.render_h = v ? 1080 : 0;
            },
            ini("RenderResolution"));
        if (c.render_w) {
            number(r, "render.width", "Width", &c.render_w, 320, 16384, 80, ini("RenderResolution"));
            number(r, "render.height", "Height", &c.render_h, 180, 16384, 45, ini("RenderResolution"));
        }
        {   // Auto (the window's shape) or a common preset, with Custom for any other ratio (0.5..10; picture floor 1:1)
            static const float preset[] = {4.f / 3.f, 16.f / 10.f, 16.f / 9.f, 21.f / 9.f};
            const int asp = c.aspect_ratio == 0 ? 0
                          : fabsf(c.aspect_ratio - preset[0]) < 0.01f ? 1
                          : fabsf(c.aspect_ratio - preset[1]) < 0.01f ? 2
                          : fabsf(c.aspect_ratio - preset[2]) < 0.01f ? 3
                          : fabsf(c.aspect_ratio - preset[3]) < 0.01f ? 4 : 5;
            add_choice(
                r, "aspect.auto", tr("Aspect ratio"), asp,
                {tr("Auto"), "4:3", "16:10", "16:9", "21:9", tr("Custom")},
                [](int v) {
                    if (v == 0) s.draft.aspect_ratio = 0.f;
                    else if (v >= 1 && v <= 4) s.draft.aspect_ratio = preset[v - 1];
                    else if (s.draft.aspect_ratio <= 0) s.draft.aspect_ratio = 16.f / 9.f;
                },
                ini("AspectRatio"));
            if (asp == 5)
                number(r, "aspect", tr("Aspect ratio"), &c.aspect_ratio, lo("AspectRatio"), hi("AspectRatio"), .05f,
                       ini("AspectRatio"));
        }
        number(r, "fov", tr("Field of view"), &c.fov, lo("FOV"), hi("FOV"), .05f, ini("FOV"));
        add_choice(
            r, "anchor", "HUD anchor", c.ui_anchor - 1, {"16:9", "21:9", "32:9", tr("Edges")},
            [](int v) { c.ui_anchor = v + 1; }, ini("UIAnchor"));
        add_choice(r, "streamer.mode", "Streamer mode", c.streamer_mode,
                   {tr("Off"), tr("Auto"), tr("Controller"), tr("Keyboard")},
                   [](int v) { c.streamer_mode = v; }, ini("StreamerMode"));
        r.back().help = tr("Shows the inputs held now in a box: the keyboard and mouse or the controller, following the device last used (or always the one picked). Use the rows below for the controller and keyboard corners, sizes and opacity, compact keyboard, input history and stats, theme and custom colours, mouse trail and privacy mask. For streams and recordings. Hidden while a menu is open or the on-screen touch controls are shown. Takes effect when Save is pressed.");
        add_choice(r, "streamer.pad.position", "Controller position", c.streamer_pad_position,
                   {tr("Bottom left"), tr("Bottom right"), tr("Top left"), tr("Top right")},
                   [](int v) { c.streamer_pad_position = v; }, ini("StreamerControllerPosition"));
        r.back().help = tr("Where the controller input box sits: bottom left, bottom right, top left or top right of the window. Takes effect when Save is pressed.");
        add_choice(r, "streamer.pad.size", "Controller size", c.streamer_pad_size, {tr("Small"), tr("Medium"), tr("Large")},
                   [](int v) { c.streamer_pad_size = v; }, ini("StreamerControllerSize"));
        r.back().help = tr("How big the controller input box is: small, medium or large. Takes effect when Save is pressed.");
        number(r, "streamer.pad.opacity", "Controller opacity (%)", &c.streamer_pad_opacity, 30, 100, 5,
               ini("StreamerControllerOpacity"));
        r.back().help = tr("How opaque the whole input box is: 30% (faint) to 100% (solid). Takes effect when Save is pressed.");
        add_choice(r, "streamer.key.position", "Keyboard position", c.streamer_key_position,
                   {tr("Bottom left"), tr("Bottom right"), tr("Top left"), tr("Top right")},
                   [](int v) { c.streamer_key_position = v; }, ini("StreamerKeyboardPosition"));
        r.back().help = tr("Where the keyboard input box sits: bottom left, bottom right, top left or top right of the window. Takes effect when Save is pressed.");
        add_choice(r, "streamer.key.size", "Keyboard size", c.streamer_key_size, {tr("Small"), tr("Medium"), tr("Large")},
                   [](int v) { c.streamer_key_size = v; }, ini("StreamerKeyboardSize"));
        r.back().help = tr("How big the keyboard input box is: small, medium or large. Takes effect when Save is pressed.");
        number(r, "streamer.key.opacity", "Keyboard opacity (%)", &c.streamer_key_opacity, 30, 100, 5,
               ini("StreamerKeyboardOpacity"));
        r.back().help = tr("How opaque the whole input box is: 30% (faint) to 100% (solid). Takes effect when Save is pressed.");
        add_bool(r, "streamer.compact", "Compact keyboard", &c.streamer_compact_keyboard, ini("StreamerCompactKeyboard"));
        r.back().help = tr("On: the keyboard drawing leaves out the navigation keys and numpad, so the keys are bigger. Off: the full keyboard. Takes effect when Save is pressed.");
        add_bool(r, "streamer.history", "Input history & stats", &c.streamer_history, ini("StreamerHistory"));
        r.back().help = tr("On: a strip of the inputs pressed most recently (last 8), an APM counter (inputs a minute over the last 5 seconds), the total number of inputs pressed (KEYS, kept across runs) and the best press streak (COMBO, kept across runs) are shown with the drawing. Off: only the inputs held now. Takes effect when Save is pressed.");
        add_choice(r, "streamer.theme", "Streamer theme", c.streamer_theme,
                   {tr("Dark"), tr("Blue"), tr("Gold"), tr("Hunter"), tr("Bright"), tr("Custom")},
                   [](int v) { c.streamer_theme = v; }, ini("StreamerTheme"));
        r.back().help = tr("The colours of the input box: Dark, Blue, Gold, Hunter (the game's own window), Bright (dark text on a pale box) or Custom (the three colours below). Takes effect when Save is pressed.");
        if (c.streamer_theme == STREAMER_THEME_CUSTOM) {
            text(r, "streamer.color.bg", "Custom background", c.streamer_custom_bg, sizeof c.streamer_custom_bg,
                 c.streamer_custom_bg, ini("StreamerCustomBackground"), Editor::Keys, color_ok);
            r.back().help = tr("Background colour of the input box when Streamer theme is Custom: RRGGBB (for example 070B11). Takes effect when Save is pressed.");
            text(r, "streamer.color.accent", "Custom accent", c.streamer_custom_accent, sizeof c.streamer_custom_accent,
                 c.streamer_custom_accent, ini("StreamerCustomAccent"), Editor::Keys, color_ok);
            r.back().help = tr("Border, title and chip colour when Streamer theme is Custom: RRGGBB (for example 6FD8FF). Takes effect when Save is pressed.");
            text(r, "streamer.color.live", "Custom live colour", c.streamer_custom_live, sizeof c.streamer_custom_live,
                 c.streamer_custom_live, ini("StreamerCustomLive"), Editor::Keys, color_ok);
            r.back().help = tr("Colour of held inputs and the mouse and stick dots when Streamer theme is Custom: RRGGBB (for example 78F0AA). Takes effect when Save is pressed.");
        }
        add_bool(r, "streamer.mouse.trail", "Mouse trail", &c.streamer_mouse_trail, ini("StreamerMouseTrail"));
        r.back().help = tr("On: a short trail of the recent mouse movement is drawn in the mouse's palm, behind the movement dot. Off: only the direction dot. Takes effect when Save is pressed.");
        add_bool(r, "streamer.privacy", "Privacy mask", &c.streamer_privacy, ini("StreamerPrivacy"));
        r.back().help = tr("On: while Streamer mode is on, friend codes, session codes and save/game folder paths are masked in this menu (stars instead of the value), and the cloud panel hides its account, password and paths. Off: shown as usual. The game's own screens are not masked. Applies at once; saved with Save.");
        action(r, "streamer.resetstats", tr("Reset input statistics"), []() { streamer_stats_reset(); });
        r.back().help = tr("Sets KEYS and COMBO back to 0 and clears the saved count (streamer-stats file beside the settings file). Takes effect at once.");
#if defined(MHGU_DUAL_SCREEN) && !defined(__ANDROID__) && !defined(MHGU_OHOS)  // (Android/OHOS: on its own tab)
        dual_screen_rows(r);
#endif
        break;
    case 1:
        header(r, "audio.header", tr("Audio"));
        number(r, "volume", "Volume (%)", &c.volume, (int)lo("Volume"), (int)hi("Volume"), 1, ini("Volume"));
        add_bool(r, "mutebg", "Mute in background", &c.mute_in_background, ini("MuteInBackground"));
        add_choice(r, "audio.output", "Output", c.audio_output, {tr("Stereo"), tr("5.1 surround")},
                   [](int v) { c.audio_output = v; }, ini("Output"));
        r.back().help = tr("5.1 surround sends the game's own 5.1 mix (front, center, subwoofer, rear) to a surround system; Stereo folds it down to two speakers or headphones. With 5.1 on a stereo device, the system folds it down instead.");
        {  // [Audio] Device: Default, the devices plugged in now, and the chosen one also while it isn't
            std::vector<std::string> devs = playback_devices();
            const char *now = SDL_GetAudioDeviceName(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK);
            std::vector<std::string> names{now && *now ? std::string(tr("Default")) + " (" + now + ")" : tr("Default")};
            for (const std::string &d : devs)
                names.push_back(d);
            int sel = 0;
            if (*c.audio_device && SDL_strcasecmp(c.audio_device, "Default")) {
                auto it = std::find(devs.begin(), devs.end(), std::string(c.audio_device));
                sel = 1 + (int)(it - devs.begin());
                if (it == devs.end()) {
                    devs.push_back(c.audio_device);
                    names.push_back(std::string(c.audio_device) + " (" + tr("not plugged in") + ")");
                }
            }
            add_choice(r, "audio.device", "Device", sel, names,
                       [devs](int v) { SDL_strlcpy(c.audio_device, v > 0 ? devs[v - 1].c_str() : "", sizeof c.audio_device); },
                       ini("Device"));
            r.back().help = tr("Where the game's sound plays. Default follows the system's default device, also when it changes while the game runs. A device chosen here is always used: while it is unplugged there is no sound, and it comes back when the device does.");
        }
        header(r, "voice.header", tr("Voice chat"));
        add_choice(r, "voice.mode", "Voice chat", c.voice_mode, {tr("Off"), tr("Always"), tr("Push to talk")},
                   [](int v) { c.voice_mode = v; }, ini("VoiceChat"));
        if (c.voice_mode == 2) {
            talk_key_row(r);
            add_choice(r, "voice.button", "Talk button", c.talk_button,
                       {tr("None"), tr("Share / Capture"), "Paddle 1", "Paddle 2", "Paddle 3", "Paddle 4", tr("Touchpad"),
                        tr("Back / View"), tr("Left stick click"), tr("Right stick click")},
                       [](int v) { c.talk_button = v; }, ini("TalkButton"));
        }
        number(r, "voice.mic", "Mic volume (%)", &c.mic_volume, 0, 100, 5, ini("MicVolume"));
        add_bool(r, "voice.noise", "Noise suppression", &c.noise_suppression, ini("NoiseSuppression"));
        r.back().help = tr("Takes fans, keyboards and the room's noise out of your microphone before it is sent. Hear it with the microphone test.");
        number(r, "voice.volume", "Voice volume (%)", &c.voice_volume, 0, 100, 5, ini("VoiceVolume"));
        {  // what the microphone hears, packed and unpacked as it will be sent, back at once; its level as a bar
            Row t;
            t.id = "voice.test";
            t.title = tr("Mic test");
            t.help = tr("Plays back what your microphone hears, as the other players will hear it, with its level. Confirm again to stop; closing the menu stops it too.");
            if (voice_test_on()) {
                voice_preview(c.mic_volume, c.voice_volume);
                int bars = (int)(voice_mic_level() * 12.0f + 0.5f);
                if (bars > 12) bars = 12;
                t.value = std::string(tr("On")) + "  " + std::string((size_t)bars, '|') + std::string((size_t)(12 - bars), '.');
            } else {
                t.value = *voice_error() ? tr(voice_error()) : tr("Off");
                t.warn = *voice_error() != 0;
            }
            t.activate = []() { voice_test(!voice_test_on()); };
            r.push_back(std::move(t));
        }
        {  // the other players now in the network: each one's volume here (or muted), until the game closes
            uint32_t ips[8];
            char names[8][33];
            int n = ldn_players(ips, names, 8);
            static const int steps[] = {0, 25, 50, 75, 100, 150, 200};
            for (int i = 0; i < n; i++) {
                int now = voice_player_volume(ips[i]), sel = 4;
                for (int k = 0; k < (int)(sizeof steps / sizeof *steps); k++)
                    if (steps[k] == now) sel = k;
                std::vector<std::string> names_k;
                for (int st : steps) names_k.push_back(st ? std::to_string(st) + "%" : std::string(tr("Muted")));
                uint32_t ip = ips[i];
                add_choice(r, ("voice.player." + std::to_string(ip)).c_str(), names[i][0] ? names[i] : "?", sel, names_k,
                           [ip](int v) { voice_set_player_volume(ip, steps[v]); }, nullptr);
                r.back().help = tr("This player's voice, in this game only (until it closes).");
            }
        }
        header(r, "graphics.header", tr("Graphics"));
        add_bool(r, "show.fps", "FPS counter", &c.show_fps, ini("ShowFPS"));
        if (phone_ui()) r.back().help = std::string(tr("Move")) + ": " + tr("Touch") + " > " + tr("Customize layout");
#if defined(__ANDROID__) || defined(MHGU_OHOS)
        add_choice(r, "show.battery", "Battery indicator", c.show_battery, {tr("Off"), tr("With FPS counter"), tr("By itself")},
                   [](int v) { c.show_battery = v; }, ini("ShowBattery"));
        r.back().help = tr("The battery's charge, in the FPS counter's box or in a box of its own (drag it like the FPS counter).");
        add_choice(r, "show.temperature", "Temperature", c.show_temperature, {tr("Off"), tr("Celsius"), tr("Fahrenheit")},
                   [](int v) { c.show_temperature = v; }, ini("ShowTemperature"));
        r.back().help = tr("The device's temperature (its battery's) under the FPS counter, or in a box of its own when the FPS counter is off.");
        add_choice(r, "show.power", "Power draw", c.show_power, {tr("Off"), tr("With FPS counter"), tr("By itself")},
                   [](int v) { c.show_power = v; }, ini("ShowPower"));
        r.back().help = tr("What the battery delivers now, in watts, under the FPS counter or in a box of its own; 'chg' while the charger is in. The number is the battery's side, so it is right while unplugged.");
#endif
        number(r, "fps", "Frame rate limit", &c.fps, (int)lo("FPS"), (int)hi("FPS"), 1, ini("FPS"));
        {  // left / right: one frame per second more or less; Confirm: the common ones
            static const int presets[] = {30, 60, 90, 120, 150, 240};
            r.back().menu = true;
            Row copy = r.back();
            r.back().activate = [copy]() {
                std::vector<std::string> names;
                int now = -1;
                for (int i = 0; i < (int)std::size(presets); i++) {
                    names.push_back(std::to_string(presets[i]));
                    if (presets[i] <= s.draft.fps)
                        now = presets[i] == s.draft.fps ? i : -1 - i;  // (not one of them: start at the one below)
                }
                choices(copy, names, now, [](int v) { s.draft.fps = presets[v]; });
                if (now < -1)
                    focus("choice." + std::to_string(-1 - now));
            };
        }
        number(r, "bgfps", "Background FPS", &c.background_fps, 0, 240, 10, ini("BackgroundFPS"));
        r.back().help = tr("Frame rate limit while another window has focus, so the graphics card is left for it. 0: the same as the frame rate limit.");
        add_choice(r, "vsync", "VSync", c.vsync, {tr("Off"), tr("Low latency"), tr("Smooth")},
                   [](int v) { c.vsync = v; }, ini("VSync"));
        add_bool(r, "prewarm", "Shader prewarm", &c.shader_prewarm, ini("ShaderPrewarm"));
        add_bool(r, "jit", "JIT (Experimental)", &c.jit, ini("JIT"));
        add_choice(r, "msaa", "MSAA",
                   c.msaa == 8   ? 3
                   : c.msaa == 4 ? 2
                   : c.msaa == 2 ? 1
                                 : 0,
                   {tr("Off"), "2x", "4x", "8x"}, [](int v) { c.msaa = 1 << v; }, ini("MSAA"));
        if (g_config.fsr) {
            r.back().cold = true;
            if (c.fsr) {
                r.back().enabled = false;
                r.back().value = tr("Off (FSR)");
            }
        }
        add_bool(r, "fxaa", "FXAA", &c.fxaa, ini("FXAA"));
        if (g_config.fsr) {
            r.back().cold = true;
            if (c.fsr) {
                r.back().enabled = false;
                r.back().value = tr("Off (FSR)");
            }
        }
        add_choice(r, "fxaamode", "FXAA mode", c.fxaa_mode, {tr("Original"), "3.11"}, [](int v) { c.fxaa_mode = v; },
                   ini("FXAAMode"));
        if (g_config.fsr) {
            r.back().cold = true;
            if (c.fsr) {
                r.back().enabled = false;
                r.back().value = tr("Off (FSR)");
            }
        }
        number(r, "drawdist", tr("Draw distance"), &c.draw_distance, lo("DrawDistance"), hi("DrawDistance"), .25f,
               ini("DrawDistance"));
        if (c.draw_distance == 0)
            r.back().value = tr("No limit");
        add_choice(r, "aniso", "Anisotropic filtering",
                   c.aniso >= 16  ? 4
                   : c.aniso >= 8 ? 3
                   : c.aniso >= 4 ? 2
                   : c.aniso >= 2 ? 1
                                  : 0,
                   {tr("Off"), "2x", "4x", "8x", "16x"}, [](int v) { c.aniso = 1 << v; }, ini("AnisotropicFiltering"));
        add_bool(r, "texdump", "Dump textures", &c.texture_dump, ini("TextureDump"));
        r.back().help = tr("Saves every texture the game loads to textures/dump/ as PNG, for making a high-resolution pack. Takes effect after a restart.");
        add_choice(r, "texpack", "High-resolution textures", c.texture_pack, {tr("Auto"), tr("Off"), tr("Gear"), tr("All")},
                   [](int v) { c.texture_pack = v; }, ini("TexturePack"));
        r.back().help = tr("Loads upscaled pictures from textures/load/ (tools/texpack/upscale.py). Auto picks by the graphics card's memory; Gear replaces equipment, All also monsters. Takes effect after a restart.");
        add_bool(r, "smooth", "Smooth gradients", &c.smooth_gradients, ini("SmoothGradients"));
        add_bool(r, "kerning", "Fix kerning", &c.fix_kerning, ini("FixKerning"));
        add_bool(r, "walkcycle", "Smooth walk cycle", &c.fix_walk_cycle, ini("FixWalkCycle"));
        r.back().help = tr("Evens out the lurch forward the village walk makes once every stride. Takes effect after a restart.");
        add_bool(r, "boldtext", "Bold text", &c.bold_text, ini("BoldText"));
        add_bool(r, "compat", "Compatibility mode", &c.compat_mode, ini("CompatibilityMode"));
#if defined(__linux__) && !defined(__ANDROID__)  // (RADV, the Steam Deck's driver: Linux only)
        add_choice(r, "deckfixes", "Steam Deck fixes (Experimental)", c.deck_fixes, {tr("Off"), tr("On"), tr("Auto")},
                   [](int v) { c.deck_fixes = v; }, ini("SteamDeckFixes"));
#endif

#if !defined(MHGU_OHOS)
        // OHOS: the acceleration preset above drives all of this ([Upscaler] FSR stays On so the XEngine path
        // exists, FSRQuality is set for the Quality preset); the technical switches stay for other platforms
        // and for the ini (advanced users).
        add_bool(r, "fsr", "FSR", &c.fsr, ini("FSR"));
        if (c.hdr) {  // (FSR's input stays 8-bit: with HDR it is off, config.c)
            r.back().enabled = false;
            r.back().value = tr("Off (HDR)");
        }
        if (c.fsr && !c.hdr) {
            add_choice(r, "fsr.method", tr("Upscaler method"), c.upscaler_method, {tr("FSR 3.1"), tr("SGSR 2")},
                       [](int v) { s.draft.upscaler_method = v; }, ini("Method"));
            add_choice(
                r, "fsr.quality", "FSR quality", c.fsr_quality,
                {tr("Native AA"), tr("Quality"), tr("Balanced"), tr("Performance"), tr("Ultra performance")},
                [](int v) { s.draft.fsr_quality = v; }, ini("FSRQuality"));
            number(r, "fsr.sharpness", tr("Sharpness"), &c.fsr_sharpness, lo("Sharpness"), hi("Sharpness"), .05f, ini("Sharpness"));
            add_bool(r, "fsr.motion", "Object motion", &c.fsr_objmotion, ini("ObjectMotion"));
            number(r, "fsr.reactive", tr("Reactive mask"), &c.fsr_reactive, lo("Reactive"), hi("Reactive"), .05f, ini("Reactive"));
            add_bool(r, "fsr.surfaces", "Animated surfaces", &c.fsr_animsurf, ini("AnimSurf"));
            add_choice(r, "fsr.framegen", "Frame generation", c.framegen, {tr("Off"), tr("Light"), tr("FSR 3.1")},
                       [](int v) { s.draft.framegen = v; }, ini("FrameGeneration"));
            r.back().help = tr("A generated frame between each two of the game's. Light costs very little; FSR 3.1 costs more. Takes effect after a restart.");
        }
#endif
        header(r, "hdr.header", "HDR");
        add_bool(r, "hdr", "HDR", &c.hdr, ini("HDR"));
        if (g_config.fsr)  // (FSR running: it is turned off, for HDR, at the next start)
            r.back().cold = true;
        if (c.hdr) {
            number(r, "hdr.peak", tr("Peak brightness (nits)"), &c.hdr_peak, lo("PeakBrightness"), hi("PeakBrightness"), 50.f,
                   ini("PeakBrightness"));
            number(r, "hdr.game", tr("Game brightness (nits)"), &c.hdr_game, lo("GameBrightness"), hi("GameBrightness"), 5.f,
                   ini("GameBrightness"));
            number(r, "hdr.ui", tr("UI brightness (nits)"), &c.hdr_ui, lo("UIBrightness"), hi("UIBrightness"), 5.f,
                   ini("UIBrightness"));
            add_choice(r, "hdr.gamma", "Gamma correction", c.hdr_gamma, {tr("Off"), "2.2", "BT.1886"},
                       [](int v) { s.draft.hdr_gamma = v; }, ini("GammaCorrection"));
            number(r, "hdr.exposure", tr("Exposure"), &c.hdr_exposure, lo("Exposure"), hi("Exposure"), .05f, ini("Exposure"));
            number(r, "hdr.highlights", tr("Highlights"), &c.hdr_highlights, lo("Highlights"), hi("Highlights"), 1.f,
                   ini("Highlights"));
            number(r, "hdr.shadows", tr("Shadows"), &c.hdr_shadows, lo("Shadows"), hi("Shadows"), 1.f, ini("Shadows"));
            number(r, "hdr.contrast", tr("Contrast"), &c.hdr_contrast, lo("Contrast"), hi("Contrast"), 1.f, ini("Contrast"));
            number(r, "hdr.saturation", tr("Saturation"), &c.hdr_saturation, lo("Saturation"), hi("Saturation"), 1.f,
                   ini("Saturation"));
            number(r, "hdr.hlsat", tr("Highlight saturation"), &c.hdr_highlight_saturation, lo("HighlightSaturation"),
                   hi("HighlightSaturation"), 1.f, ini("HighlightSaturation"));
            add_bool(r, "hdr.analysis", "HDR analysis", &c.hdr_analysis, ini("Analysis"));
        }
        break;
    case 2:
        controller_row(r);
        add_choice(r, "face", "Face buttons", c.face_buttons, {tr("Position"), tr("Label")},
                   [](int v) { c.face_buttons = v; }, ini("FaceButtons"));
        number(r, "stick.left", "Left stick dead zone (%)", &c.stick_deadzone[0], (int)lo("LeftStickDeadzone"),
               (int)hi("LeftStickDeadzone"), 1, ini("LeftStickDeadzone"));
        number(r, "stick.right", "Right stick dead zone (%)", &c.stick_deadzone[1], (int)lo("RightStickDeadzone"),
               (int)hi("RightStickDeadzone"), 1, ini("RightStickDeadzone"));
        add_bool(r, "camera.smooth", "Stick camera smoothing", &c.stick_camera_smoothing, ini("StickCameraSmoothing"));
        number(r, "camera.keys", "Camera key speed (degrees/s)", &c.camera_key_speed, (int)lo("CameraKeySpeed"),
               (int)hi("CameraKeySpeed"), 5, ini("CameraKeySpeed"));
        add_bool(r, "background", "Background input", &c.background_input, ini("BackgroundInput"));
        add_bool(r, "kbm.prompts", "Keyboard button prompts", &c.kbm_prompts, ini("KeyboardPrompts"));
        add_choice(r, "gamebuttons", "Game button prompts", c.game_buttons, {tr("Auto"), "Switch", "Xbox", "PlayStation", tr("Keyboard")},
                   [](int v) { c.game_buttons = v; }, ini("GameButtons"));
        r.back().help = tr("The controller pictures the game's prompts show: Switch, Xbox or PlayStation. Auto picks by the controller in use. Keyboard uses the keyboard and mouse prompts.");
        add_choice(r, "combo", "Combo input window", c.combo_window, {tr("Lenient"), tr("Strict")},
                   [](int v) { c.combo_window = v; }, ini("ComboInputWindow"));
        add_bool(r, "gyro", "Motion sensors", &c.gyro, ini("Gyro"));
        r.back().help = tr("The controller's gyro and accelerometer as the game's six-axis sensor, for mods. Off: always at rest.");
        number(r, "mouse", tr("Mouse sensitivity"), &c.mouse_sensitivity, lo("MouseSensitivity"), hi("MouseSensitivity"), .05f, ini("MouseSensitivity"));
        number(r, "mouse.y", tr("Vertical sensitivity"), &c.mouse_sensitivity_y, lo("MouseSensitivityY"), hi("MouseSensitivityY"), .05f, ini("MouseSensitivityY"));
        add_bool(r, "mouse.invert", "Invert mouse Y", &c.mouse_invert_y, ini("MouseInvertY"));
        number(r, "mouse.smooth", tr("Mouse smoothing"), &c.mouse_smoothing, lo("MouseSmoothing"), hi("MouseSmoothing"), .05f, ini("MouseSmoothing"));
        add_choice(r, "mouse.capture", "Mouse capture", c.mouse_capture, {tr("Click"), tr("Hunt")},
                   [](int v) { c.mouse_capture = v; }, ini("MouseCapture"));
        add_bool(r, "mouse.menus", "Mouse in menus", &c.menu_mouse, ini("MenuMouse"));
        add_bool(r, "mouse.input", "Mouse input", &c.mouse_input, ini("MouseInput"));
        add_bool(r, "mouse.hybrid", "Allow mouse when using controller", &c.hybrid_input, ini("HybridInput"));
        add_bool(r, "lock.on", "Lock-on", &c.lock_on, ini("LockOn"));
        r.back().help = tr("Tap the target icon to lock on, then tap again to switch monsters. Hold it for half a second, or click a controller's right stick, to toggle the lock. Off: the icon turns the camera to the monster once, as in the original game.");
        add_bool(r, "lock.persistent", "Persistent lock-on", &c.persistent_lock_on, ini("PersistentLockOn"));
        r.back().enabled = c.lock_on != 0;
        r.back().help = tr("Keep an enabled lock until you turn it off. Tap the target icon to switch monsters; hold it for half a second or click the right stick to unlock. Requires Lock-on. Default: Off.");
        action(r, "keybinds", tr("Keybinds"), []() { push(View::Keybinds, "bind.0"); });
        r.back().help = tr("The keys and mouse buttons for the Switch controller's buttons, for moving and for the item bar, and the chat key.");
        action(r, "actions", tr("Game actions"), []() { push(View::Actions, "act.enable"); });
        r.back().help = tr("Rebind the game itself: every action of a hunt, of the town and of the menus on the controller button, key or mouse button you choose, also per weapon, with the controller or the keyboard drawn beside the list. The keys for moving, the item bar and chat are there too (Keys). Off by default.");
        add_bool(r, "menu.chord", "Plus + Minus opens this menu", &c.menu_chord, ini("MenuChord"));
        r.back().help = tr("Pressing Plus and Minus together (Start + Back on a controller) opens this menu. Turn it off to keep that combination for the game or a cheat, for example when you play with a keyboard and mouse. F1 still opens the menu.");
        add_bool(r, "title.back", "Back on the Main Menu asks to quit", &c.title_back_exit, ini("TitleBackExit"));
        r.back().help = tr("Pressing Back on the title screen's Main Menu asks whether to quit the game. Turn it off if a mod swaps the menus' Confirm and Back, so that confirming there no longer asks. Closing the window still asks.");
        break;
    case 3:
        number(r, "port", "Host port (TCP / UDP)", &c.ldn_port, (int)lo("Port"), (int)hi("Port"), 1, ini("Port"));
        text(r, "hosts", "Search hosts", c.ldn_join, sizeof c.ldn_join, *c.ldn_join ? c.ldn_join : tr("LAN"), ini("Join"));
        text(r, "server", "Hub server", c.ldn_server, sizeof c.ldn_server,
             !*c.ldn_server ? std::string(tr("Default")) + (*LDN_DEFAULT_SERVER ? " (" LDN_DEFAULT_SERVER ")" : "")
                            : c.ldn_server,
             ini("Server"));
        text(r, "key", "Matchmaking key", c.ldn_key, sizeof c.ldn_key, *c.ldn_key ? c.ldn_key : tr("Public"), ini("Key"));
        hub_check(r);
        add_bool(r, "direct", "Direct connections", &c.ldn_direct, ini("Direct"));
        r.back().help = tr("In an internet hub, your game and the host's send their packets straight to each other when both routers let them, for a lower ping; else through the hub server. The other player's game then sees your IP address. Off: always through the hub server.");
        add_bool(r, "autokick", "Autokick Cheaters (Experimental)", &c.ldn_autokick, ini("AutokickCheaters"));
        header(r, "join.header", tr("Joining ongoing quests"));
        {
            Row join;
            join.id = "join.allow";
            join.title = tr("Allow joining ongoing quests");
            join.value = tr(c.late_join && c.allow_live_join ? "On" : "Off");
            keyed(join, ini("LateJoin"));
            join.adjust = [](int d) { s.draft.late_join = s.draft.allow_live_join = d > 0 ? 1 : 0; };
            join.activate = []() {
                int v = !(s.draft.late_join && s.draft.allow_live_join);
                s.draft.late_join = s.draft.allow_live_join = v;
            };
            join.help = tr("Allow joining quests already in progress. Late Join uses the Quest Board and needs every hunter in the quest to have it; the F1 action is a fallback while the host is still in the quest. Off: neither path is allowed.");
            r.push_back(std::move(join));
        }
        action(r, "livejoin.join", tr("Join an ongoing quest"), []() {
            if (latejoin_open_quest()) {
                int lang = config_language();
                overlay_notice(settings_text(lang, "Late Join: Open"), settings_text(lang, "Join it from the Quest Board."));
                return;
            }
            quest_live_join_request();
        }, c.late_join && c.allow_live_join);
        r.back().help = tr("Join a quest other hunters have already started, from the same hub: direct, hub server, Ryujinx and room networks work. If a quest is open for Late Join, use the Quest Board instead. Up to four hunters; with more than one joining, do it one at a time and wait for each to enter before clicking again.");
        add_choice(r, "room.type", "Room type", c.room_type, {tr("Auto"), tr("No mods / assist only"), tr("Modded")},
                   [](int v) { c.room_type = v; }, ini("RoomType"));
        r.back().help = tr("The kind of hub you create. Auto marks it as Modded when this game has Forge mods, enabled cheat codes or Runtime Mods loaded, and as No mods / assist only otherwise. Choose No mods / assist only yourself when your mods only assist you and don't change gameplay for other hunters. Hub listings and joins say which kind a hub is; nobody is blocked from joining either kind. Takes effect at the next hub you create.");
        header(r, "rooms.header", tr("Rooms in the last search"));
        {
            LdnFoundRoom rooms[24];
            int nr = ldn_rooms_found(rooms, 24);
            const char *list_help = tr("The hubs from the last search, in the order the game received them. Each row shows its host and marked room type. A vanilla player can join either kind; Modded hubs may use content your game doesn't have.");
            if (!nr) {
                Row none;
                none.id = "rooms.none";
                none.title = tr("No rooms found");
                none.enabled = false;
                none.help = list_help;
                r.push_back(std::move(none));
            }
            for (int i = 0; i < nr; i++) {
                Row rr;
                rr.id = "rooms." + std::to_string(i);
                rr.title = rooms[i].host[0] ? rooms[i].host : tr("Unnamed hunter");
                rr.value = tr(rooms[i].kind == ROOM_KIND_MODDED     ? "Modded"
                              : rooms[i].kind == ROOM_KIND_NO_MODS ? "No mods / assist only"
                                                                    : "Unmarked");
                rr.help = list_help;
                r.push_back(std::move(rr));
            }
        }
        // (all of them take effect at the next start: config.c marks them restart)
        header(r, "crossplay.header", tr("Emulator Crossplay"));
        add_bool(r, "ryu.serve", "Host for Ryujinx players", &c.ldn_ryu_serve, ini("RyuServe"));
        r.back().help = tr("While local play is open, this game runs a Ryujinx LDN server itself. Ryujinx and Ryubing players set their LDN server to this PC's address and the port below, then search for hubs in Local Play. Hubs you create are made on it. For the internet, forward the port (TCP) or use a VPN such as Radmin.");
        if (c.ldn_ryu_serve) {
            number(r, "ryu.serve.port", "Ryujinx server port (TCP)", &c.ldn_ryu_serve_port, 1, (int)hi("RyuServePort"), 1,
                   ini("RyuServePort"));
            r.back().help = tr("The port Ryujinx players connect to. Default: 30456, the one Ryujinx's own LDN server uses.");
        }
        add_bool(r, "room.serve", "Host for suyu / Eden / Citron players", &c.ldn_room_serve, ini("RoomServe"));
        r.back().help = tr("While local play is open, this game runs a multiplayer room itself. suyu, yuzu, Eden and Citron players join a room at this PC's address and the port below, with the room password if there is one. Hubs you create are shared with the room, and with Ryujinx players too when both are on. For the internet, forward the port (UDP) or use a VPN.");
        if (c.ldn_room_serve) {
            number(r, "room.serve.port", "Room port (UDP)", &c.ldn_room_serve_port, 1, (int)hi("RoomServePort"), 1,
                   ini("RoomServePort"));
            r.back().help = tr("The port room players connect to. Default: 24872, the multiplayer rooms' usual port.");
        }
        text(r, "room.pass", "Room password", c.ldn_room_pass, sizeof c.ldn_room_pass,
             *c.ldn_room_pass ? std::string(strlen(c.ldn_room_pass), '*') : std::string(tr("None")), ini("RoomPassword"));
        r.back().help = tr("The password of the room this game hosts, or of the room server below that it joins. Empty: no password.");
        text(r, "ryu.pass", "Ryujinx passphrase", c.ldn_ryu_pass, sizeof c.ldn_ryu_pass,
             *c.ldn_ryu_pass ? c.ldn_ryu_pass : tr("Public"), ini("RyuPassphrase"));
        r.back().help = tr("For a private group with Ryujinx players: Ryujinx- followed by exactly 8 hex digits (for example Ryujinx-1a2b3c4d), the same one the Ryujinx players enter. Anything else, a typo too, counts as none: your lobbies are public.");
        text(r, "ryu.servers", "Ryujinx servers to search", c.ldn_ryu_servers, sizeof c.ldn_ryu_servers,
             *c.ldn_ryu_servers ? c.ldn_ryu_servers : tr("None"), ini("RyuServers"));
        r.back().help = tr("Ryujinx LDN servers whose hubs show up in Search Hubs, as host or host:port (default port 30456), separated by commas. To join a player on this port who hosts with Ryujinx players, enter their address. Please don't use Ryujinx's own public server.");
        text(r, "ryu.host", "Ryujinx server for your hubs", c.ldn_ryu_host, sizeof c.ldn_ryu_host,
             *c.ldn_ryu_host ? std::string(c.ldn_ryu_host) : std::string(tr(c.ldn_ryu_serve ? "This PC" : "None")),
             ini("RyuHost"));
        r.back().help = tr("A Ryujinx LDN server that hubs you create are made on, so Ryujinx players on it can join them. Not needed when this game hosts for Ryujinx players itself.");
        text(r, "room.server", "Room server", c.ldn_room_server, sizeof c.ldn_room_server,
             *c.ldn_room_server ? c.ldn_room_server : tr("None"), ini("RoomServer"));
        r.back().help = tr("A suyu-style multiplayer room (host or host:port, default port 24872) this game joins while local play is open: the emulator players' hubs show up in Search Hubs.");
        add_bool(r, "room.host", "Host hubs in the room", &c.ldn_room_host, ini("RoomHost"));
        r.back().help = tr("Hubs you create live in the room server above, so its players can search and join them. Not needed when this game hosts the room itself.");
        text(r, "room.name", "Name in the room", c.ldn_room_nick, sizeof c.ldn_room_nick,
             *c.ldn_room_nick ? c.ldn_room_nick : "MHGU Player", ini("RoomName"));
        r.back().help = tr("Your name in the room server above.");
        header(r, "discord.header", "Discord");
        add_bool(r, "discord", "Discord Rich Presence", &c.discord, ini("RichPresence"));
        add_bool(r, "discord.hunter", "Show hunter name and HR", &c.discord_hunter, ini("ShowHunter"));
        break;
    case FRIENDS_PAGE:
        friends_rows(r);
        break;
    case MISC_PAGE: {
        const char *per_quest =
            tr("HP multipliers for single quests, by their quest ID: in those quests they are used instead of the ones above.");
        header(r, "hub.header", tr("Hub"));
        add_bool(r, "sync", "Sync small monsters", &c.sync_small_monsters, ini("SyncSmallMonsters"));
        add_bool(r, "lagcomp", "Lag compensation (experimental)", &c.lag_compensation, ini("LagCompensation"));
        add_bool(r, "acceptmodded", "Accept modded damage", &c.accept_modded_damage, ini("AcceptModdedDamage"));
        r.back().help = tr("Use other hunters' hit reports even when your game doesn't have their weapon, style, moves or damage, for rooms where players use different mods. This trusts their damage numbers, so use it only with people you trust. Autokick Cheaters still applies.");
        add_bool(r, "village", "Village quests in Hub", &c.village_in_hub, ini("VillageQuestsInHub"));
        add_bool(r, "urgent", "Urgent quests count for all", &c.share_urgent, ini("ShareUrgentCredit"));
        add_bool(r, "deviant", "Deviant quests count for all", &c.share_deviant, ini("ShareDeviantCredit"));
        add_bool(r, "rewards.hold", "Hold A to send items to box", &c.quest_hold_send, ini("HoldASend"));
        header(r, "hp.header", tr("Monster HP Scaling"));
        // Rebalanced: Monster Hunter Rise's multipliers (1, 1.35, 1.7, 2 for 1-4 hunters, solo as its base) over its
        // 2-hunter one, as a Hub quest's own HP is the 2-hunter value here
        const char *presets =
            tr("Original: the game's own monster HP for any number of hunters. Rebalanced: HP grows with the number of hunters as in Monster Hunter Rise, with the game's own HP as the 2-hunter value. In a hub, the values of the player who created the hub are used.");
        button_pair(
            r, "hp.preset", tr("Original"), []() { std::fill(s.draft.hp.scale, s.draft.hp.scale + 4, 1.f); },
            tr("Rebalanced"),
            []() {
                const float rise[4] = {.74f, 1.f, 1.26f, 1.48f};
                std::copy(rise, rise + 4, s.draft.hp.scale);
            },
            presets);
        for (int i = 0; i < 4; i++)
            number(r, "hp." + std::to_string(i), std::to_string(i + 1) + " " + tr(i == 0 ? "Hunter" : "Hunters"), &c.hp.scale[i],
                   lo("1Player"), hi("1Player"), .05f, ini("1Player"));
        number(r, "hp.village", tr("Village quests in Hub"), &c.hp.village, lo("HubHP"), hi("HubHP"), .05f,
               ini("HubHP"));
        action(r, "hp.advanced", tr("Per-quest overrides"), []() { s.advanced = !s.advanced; });
        r.back().help = per_quest;
        if (s.advanced) {
            for (int i = 0; i < c.hp.quests; i++) {
                auto id = quest_id(i);
                add_number(
                    r, id, tr("Quest ID"), [i]() { return (double)s.draft.hp.quest[i].quest; },
                    [i](double v) { s.draft.hp.quest[i].quest = (uint32_t)v; }, 1, 4294967295., 1, true, ini("1Player"),
                    [i](double v, std::string &e) {
                        for (int j = 0; j < s.draft.hp.quests; j++)
                            if (j != i && s.draft.hp.quest[j].quest == (uint32_t)v) {
                                e = tr("Duplicate quest ID.");
                                return false;
                            }
                        return true;
                    });
                for (int n = 0; n < 4; n++)
                    number(r, id + "." + std::to_string(n), std::to_string(n + 1) + " " + tr(n == 0 ? "Hunter" : "Hunters"),
                           &c.hp.quest[i].scale[n], HP_SCALE_MIN, HP_SCALE_MAX, .05f, ini("1Player"));
                action(r, id + ".remove", tr("Remove quest"), [i]() {
                    for (int j = i; j < s.draft.hp.quests - 1; j++) {
                        s.draft.hp.quest[j] = s.draft.hp.quest[j + 1];
                        s.quest_keys[j] = s.quest_keys[j + 1];
                    }
                    --s.draft.hp.quests;
                    focus(i < s.draft.hp.quests ? quest_id(i) : "hp.add");
                });
            }
            action(
                r, "hp.add", tr("Add quest"),
                []() {
                    auto &hp = s.draft.hp;
                    uint32_t q = 1;
                    bool exists;
                    do {
                        exists = false;
                        for (int i = 0; i < hp.quests; i++)
                            if (hp.quest[i].quest == q) {
                                exists = true;
                                ++q;
                                break;
                            }
                    } while (exists);
                    int i = hp.quests++;
                    hp.quest[i].quest = q;
                    for (float &v : hp.quest[i].scale)
                        v = 1;
                    s.quest_keys[i] = s.next_quest_key++;
                    focus(quest_id(i));
                },
                c.hp.quests < HP_QUESTS_MAX);
        }
        for (auto &row : r)
            if (!row.id.compare(0, 6, "quest.") || row.id == "hp.add")
                row.help = per_quest;
        break;
    }
    case MODS_PAGE:
        action(r, "mods.open.forge", "Forge-Mod", []() { push(View::ForgeMods, ""); });
        action(r, "mods.open.runtime", "Runtime-Mod", []() { push(View::RmList, ""); });
        break;
    case CHEATS_PAGE:
        cheat_rows(r);
        break;
    case APP_PAGE:
        header(r, "look.header", tr("Appearance"));
        add_choice(r, "language", "Language", c.language,
                   {"English", "Español", language_name("中文", "Chinese", 0x4E2D),
                    language_name("한국어", "Korean", 0xD55C), language_name("日本語", "Japanese", 0x65E5),
                    language_name("Français", "French", 0xE7), language_name("Deutsch", "German", 0x44),
                    language_name("Русский", "Russian", 0x420),
                    language_name("繁體中文", "Traditional Chinese", 0x9AD4),
                    language_name("梗体中文", "Meme Chinese", 0x6897),
                    language_name("ไทย", "Thai", 0x0E44),
                    language_name("文言文", "Classical Chinese", 0x6587)},
                   [](int v) { c.language = v; }, ini("Language"));
        add_choice(r, "theme", "Menu theme", c.menu_theme, {tr("Gold"), tr("Blue"), tr("Hunter")},
                   [](int v) { c.menu_theme = v; }, ini("Theme"));
        number(r, "scale", "Interface scale (%)", &c.menu_scale, (int)lo("MenuScale"), (int)hi("MenuScale"), 10, ini("MenuScale"));
        action(r, "detach", tr(s.floating ? "Attach menu" : "Detach menu"),
               []() {
                   s.floating = !s.floating;
                   if (!s.floating)
                       s.custom_size = ImVec2(0, 0);
               });
        r.back().help =
            tr(s.floating
                   ? "Puts the menu back at the top of the screen, at its usual size."
                   : "Lets the menu go anywhere on the screen: use Move menu, or drag its tabs with the mouse. Its bottom right corner sizes it.");
        if (s.floating)
            action(r, "move", tr("Move menu"), []() {
                auto *w = ImGui::GetCurrentWindow();
                s.move_start = s.move_position = w->Pos;
                push(View::Move, "move.accept");
            });
        header(r, "menu.controls.header", tr("Menu controls"));
        add_choice(r, "menu.confirm", "Confirm button (recomp)", c.menu_confirm,
                   {tr("Original"), tr("Bottom button"), tr("Right button")},
                   [](int v) { s.draft.menu_confirm = v; }, ini("MenuConfirm"));
        add_choice(r, "icons", "Button icons", c.button_icons, {"Xbox", "Switch", "PlayStation"},
                   [](int v) { c.button_icons = v; }, ini("ButtonIcons"));
        header(r, "general.header", tr("General"));
        add_bool(r, "confirm.exit", "Confirm exit", &c.confirm_exit, ini("ConfirmExit"));
        add_choice(r, "updates", "Updates", c.updates, {tr("Ask"), tr("Auto"), tr("Off")},
                   [](int v) { c.updates = v; }, ini("Updates"));
        add_bool(r, "update.notice", "Update notice in game", &c.update_notice, ini("UpdateNotice"));
        r.back().help = tr("Shows a notice in game when a newer release is on GitHub. Nothing is downloaded or installed by the game.");
        if (!changelog().empty()) {
            action(r, "changelog", fmt("What's new in %s", MHGU_VERSION), []() { push(View::Changelog, "changelog.back"); });
            r.back().help = tr("This version's changes, from its release notes. The updater saved them when it installed this version.");
        }
        add_bool(r, "bonus", "Bonus content", &c.bonus_content, ini("BonusContent"));
#if !defined(__ANDROID__) && !defined(MHGU_OHOS)  // (Android/OHOS: its own tab's Save folder)
        header(r, "save.header", tr("Save data"));
        text(r, "save.location", "Save folder", c.save_location, sizeof c.save_location,
             *c.save_location ? privacy_path(c.save_location) : tr("Default folder"), ini("SaveLocation"));
        r.back().help = tr("Where the save is kept (the folder that holds save_0), for example on another drive or in a folder you sync. Type a path, or use Choose folder. Press Save, then restart the game. Your current save is not moved: copy the save_0 folder there first.");
        action(r, "save.location.pick", tr("Choose folder"), []() { ui_request_import(4); });
        r.back().help = tr("Opens your system's folder picker to choose the save folder.");
        action(r, "save.location.reset", tr("Use the default folder"), []() { s.draft.save_location[0] = 0; },
               *c.save_location != 0);
        r.back().help = tr("Keeps the save in the default folder again (%APPDATA%\\MHGUXX-Relink\\save on Windows, ~/.local/share/MHGUXX-Relink/save on Linux) after Save and a restart. The save in the other folder is left where it is.");
        add_bool(r, "backups", "Save backups", &c.backups_on, ini("Backups"));
        r.back().help = tr("Each time the game saves, the save's files are copied to a folder named after the date and time. To restore one, close the game and copy its files into save_0. Off: no backups are made; those already made stay where they are.");
        number(r, "backups.kept", "Backups to keep", &c.save_backups, (int)lo("BackupsKept"), (int)hi("BackupsKept"), 1, ini("BackupsKept"));
        r.back().help = tr("How many save backups are kept: past this many, the oldest is deleted.");
        text(r, "backup.location", "Backup folder", c.backup_location, sizeof c.backup_location,
             *c.backup_location ? privacy_path(c.backup_location) : tr("In the save folder"), ini("BackupLocation"));
        r.back().help = tr("Where the save backups go, for example on another drive or in a folder you sync. Empty: a backups folder in the save folder, beside save_0. Type a path, or use Choose folder. Press Save, then restart the game. Backups already made stay where they are.");
        action(r, "backup.location.pick", tr("Choose folder"), []() { ui_request_import(11); });
        r.back().help = tr("Opens your system's folder picker to choose the backup folder.");
        action(r, "backup.location.reset", tr("Use the save folder"), []() { s.draft.backup_location[0] = 0; },
               *c.backup_location != 0);
        r.back().help = tr("Puts the save backups in a backups folder in the save folder again, after Save and a restart. Backups in the other folder are left where they are.");
#endif
        break;
    case TOUCH_PAGE:
        add_bool(r, "touch.enable", "Touch controls", &c.touch_enable, ini("Enable"));
        r.back().help = tr("Draws the on-screen touch controls over the game: sticks, buttons, D-pad and shortcuts. On by default on Android. A controller or keyboard still works beside them; with Hide with controller on, a connected controller hides the controls instead. Off hides the controls and they ignore touches. Takes effect when Save is pressed.");
        add_choice(r, "touch.iconset", "Icon set", c.touch_icon_set,
                   {tr("White official"), tr("White hand-drawn"), tr("Official"), tr("Hand-drawn")},
                   [](int v) { c.touch_icon_set = v; }, ini("IconSet"));
        r.back().help = tr("The icon set for the touch controls: four sets of eight looks. The white sets are semi-transparent, to sit over the picture; the official sets use CAPCOM's official weapon icons, which the icon pack's GPL license does not cover; the hand-drawn sets use drawn silhouettes.");
        add_choice(r, "touch.look", "Icon look", c.touch_look,
                   {tr("01 Bronze"), tr("02 Color"), tr("03 Bronze, no fire"), tr("04 Color, no fire"),
                    tr("05 Flat bronze"), tr("06 Flat color"), tr("07 Flat bronze, no fire"),
                    tr("08 Flat color, no fire")},
                   [](int v) { c.touch_look = v; }, ini("Look"));
        r.back().help = tr("The look of the icons: bronze or color, with or without fire; the flat looks have no shading.");
        number(r, "touch.opacity", "Opacity (%)", &c.touch_opacity, 30, 100, 5, ini("Opacity"));
        r.back().help = tr("How opaque the on-screen controls are: 30% (faint) to 100% (solid).");
        add_bool(r, "touch.floating_left", "Floating left stick", &c.touch_floating_left, ini("FloatingLeftStick"));
        r.back().help = tr("On: touch empty space on the left half of the screen to place the stick. Lift to hide it. Off: use its saved position.");
        number(r, "touch.camera_speed", "Camera speed", &c.touch_camera_speed, 0.2f, 5.0f, 0.05f, ini("CameraSpeed"));
        r.back().help = tr("How fast dragging the screen turns the hunt camera. 1 is about 90 degrees for a drag of the screen's height; lower is slower, higher is faster.");
        add_bool(r, "touch.hidewithcontroller", "Hide with controller", &c.touch_hide_with_controller,
                 ini("HideWithController"));
        r.back().help = tr("On: while a controller is connected, the on-screen controls are hidden and touch does nothing; they come back as soon as it disconnects. Off: the controls stay beside a controller. On by default on Android; Off on PC. Takes effect when Save is pressed.");
        header(r, "touch.combos.header", tr("Combined buttons"));
        {
            static const char *const combo_keys[TOUCH_COMBOS] = {
                ini("Combo1"), ini("Combo2"), ini("Combo3"), ini("Combo4"), ini("Combo5"), ini("Combo6")};
            static const char *const combo_name_keys[TOUCH_COMBOS] = {
                ini("Combo1Name"), ini("Combo2Name"), ini("Combo3Name"), ini("Combo4Name"), ini("Combo5Name"),
                ini("Combo6Name")};
            bool mobile = phone_ui();
            for (int k = 0; k < TOUCH_COMBOS; ++k) {
                const std::string buttons_id = "combo.buttons." + std::to_string(k);
                const std::string name_id = "combo.name." + std::to_string(k);
                text(r, buttons_id.c_str(), fmt("Combo %d buttons", k + 1).c_str(), c.touch_combo[k],
                     sizeof c.touch_combo[k], c.touch_combo[k], combo_keys[k], mobile ? Editor::ComboButtons : Editor::Keys,
                     [](const char *typed, std::string &error) {
                         const char *p = typed;
                         while (std::isspace((unsigned char)*p)) p++;
                         if (*p && !touch_combo_mask(typed)) {
                             error = tr("Enter the buttons joined with +, such as A+X, ZL+R or L+Up, or leave it empty.");
                             return false;
                         }
                         return true;
                     });
                r.back().help = mobile ? tr("Tap a controller button to add or remove it. Clear all buttons to hide this combo.")
                                       : tr("The game's buttons this combined button presses together, joined with +: A+X, ZL+R, L+Up. Button names: A, B, X, Y, L, R, ZL, ZR, Plus, Minus, Up, Down, Left, Right, L3, R3. Empty: the button is hidden.");
                uint32_t mask = touch_combo_mask(c.touch_combo[k]);
                char label[TOUCH_COMBO_TEXT + TOUCH_COMBO_NAME + 8];
                touch_combo_label(mask, c.touch_combo_name[k], label, sizeof label);
                text(r, name_id.c_str(), fmt("Combo %d name", k + 1).c_str(), c.touch_combo_name[k],
                     sizeof c.touch_combo_name[k], *c.touch_combo_name[k] ? c.touch_combo_name[k] : label,
                     combo_name_keys[k], mobile ? Editor::ComboName : Editor::Keys);
                r.back().help = tr("The name shown on this combined button, for example Heal or A+X. Empty: the button names are shown (A+X).");
            }
        }
        header(r, "touch.combo.triggers", tr("Combined button triggers"));
        {
            static const char *const combo_pad_keys[TOUCH_COMBOS] = {
                ini("Combo1Pad"), ini("Combo2Pad"), ini("Combo3Pad"), ini("Combo4Pad"), ini("Combo5Pad"), ini("Combo6Pad")};
            static const char *const combo_key_keys[TOUCH_COMBOS] = {
                ini("Combo1Key"), ini("Combo2Key"), ini("Combo3Key"), ini("Combo4Key"), ini("Combo5Key"), ini("Combo6Key")};
            for (int k = 0; k < TOUCH_COMBOS; ++k) {
                std::string base = fmt("Combo %d", k + 1);
                combo_trigger_row(r, "combo.pad." + std::to_string(k), base + " · " + tr("Controller"), k, 0,
                                  combo_pad_keys[k],
                              tr("The controller button that presses this combined button, for example a back paddle (L Paddle 1). Set: press it; Clear: none. It works even with Touch controls off and does not also press its normal game action."));
                combo_trigger_row(r, "combo.key." + std::to_string(k), base + " · " + tr("Keyboard"), k, 1,
                                  combo_key_keys[k],
                                  tr("The keyboard key that presses this combined button, for example C. Set: press it; Clear: none. It works even with Touch controls off and does not also press its normal keybind or game action."));
            }
        }
        action(r, "touch.edit", tr("Customize layout"), []() { touch_edit_begin(0.0f); },
               c.touch_enable || (phone_ui() && (c.show_fps || c.show_battery == BATTERY_ALONE || c.show_temperature != TEMP_OFF)));
        r.back().help = tr("Opens the layout editor over the game: drag a control to move it, tap one to select it, and use the bar for size, hide, toggle mode, reset, done or cancel. A button in toggle mode holds down after one tap and releases after the next.");
        action(r, "touch.reset", tr("Reset layout"), []() { touch_layout_reset(0.0f); }, c.touch_enable);
        r.back().help = tr("Puts every touch control back at its default place and size and shows the hidden ones again. The saved layout is removed.");
        break;
#if defined(__ANDROID__) || defined(MHGU_OHOS)
    case ANDROID_PAGE: {  // (Android/data can't be written by the player's file managers: the app copies files in and out)
        // (OHOS: the same page. Its body already had MHGU_OHOS branches, but this outer guard kept the whole case
        // out of OHOS builds, so page 10 drew an empty tab.)
#if defined(MHGU_OHOS)
        // HarmonyOS GPU acceleration, top of the HMOS page: XEngine upscaler and frame generation as two separate
        // switches (no "preset" any more). Adaptive VRS is part of the upscaler (on while the upscaler is on).
        header(r, "accel.header", tr("Upscale / Frame generation"));
        add_bool(r, "xeg.upscale", tr("Upscaler (XEngine)"), &c.upscale, ini("Upscale"));
        r.back().help = tr("XEngine spatial upscale (Vulkan). Enlarges the 3D picture to the screen size and turns on adaptive VRS.");
        add_bool(r, "framegen", tr("Frame generation (interpolation)"), &c.ohos_framegen, ini("FrameGen"));
        r.back().help = tr("Graphics Accelerate Kit interpolation (Vulkan). On-screen rate = render rate x 2; independent of the upscaler.");
#endif
        header(r, "files.header", tr("App files"));
#ifdef MHGU_OHOS
        const char *files = std::getenv("MHGU_HOME");
        if (!files || !*files) files = "";
        const char *problem = "";
#else
        const char *files = android_files_folder(), *problem = android_files_folder_problem();
#endif
        action(r, "files.folder", tr("Files folder"), []() { ui_request_import(8); });
#ifdef MHGU_OHOS
        r.back().value = *files ? privacy_path(files) : tr("App folder (default)");
        r.back().help = std::string(tr("Keeps the app's files (settings, save, mods, cheats, screenshots, log.txt) in the folder the launcher chose. Open the folder picker again from here."));
#else
        r.back().value = *files ? privacy_path(files) : *problem ? tr("App folder (chosen folder not usable)") : tr("App folder (default)");
        r.back().help = std::string(tr("Keeps the app's files (settings, save, mods, cheats, screenshots, log.txt) in a folder you choose, so you can open them with this device's file managers: the app's own folder, in Android/data, can't be opened by them. The app copies its files there (it asks before replacing older files already there) and closes; start it again. The game files are used where they are. Android asks for \"All files access\".")) +
                        (*problem ? std::string("\n\n") + problem : std::string());
#endif
        action(r, "files.folder.reset", tr("Use the app's folder"), []() { ui_request_import(9); }, *files != 0 || *problem != 0);
        r.back().help = tr("Keeps the app's files in its own folder again: they are copied back (it asks before replacing older files already there) and the app closes. The files in the chosen folder are left where they are.");
        header(r, "save.header", tr("Save data"));
#ifdef MHGU_OHOS
        action(r, "save.folder", "Save folder", []() { ui_request_import(4); });
        const char *save_folder = std::getenv("MHGU_SAVE_DIR");
        r.back().value = (save_folder && *save_folder) ? privacy_path(save_folder) : tr("Save folder follows the config folder");
        r.back().help = tr("Save folder follows the config folder chosen by the launcher.");
#else
        text(r, "save.folder", "Save folder", c.save_dir, sizeof c.save_dir,
             *c.save_dir ? privacy_path(c.save_dir) : tr("App folder (default)"), ini("SaveFolder"));
        r.back().activate = []() { ui_request_import(4); };
        r.back().help = tr("Where the save is kept, so syncing software can keep it the same on your devices: pick the same folder on each. The folder holds save_0, like the PC version's save folder. Android asks for \"All files access\" so the app can use a folder outside its own. Press Save, then restart the app. Your current save is not moved: use Export save first to put it there.");
        action(r, "save.folder.reset", tr("Use the app's folder"), []() { s.draft.save_dir[0] = 0; }, *c.save_dir != 0);
        r.back().help = tr("Keeps the save in the app's own folder again (after Save and a restart). The save in the other folder is left where it is.");
#endif
        add_bool(r, "backups", "Save backups", &c.backups_on, ini("Backups"));
        r.back().help = tr("Each time the game saves, the save's files are copied to a folder named after the date and time. To restore one, close the game and copy its files into save_0. Off: no backups are made; those already made stay where they are.");
        number(r, "backups.kept", "Backups to keep", &c.save_backups, (int)lo("BackupsKept"), (int)hi("BackupsKept"), 1, ini("BackupsKept"));
        r.back().help = tr("How many save backups are kept: past this many, the oldest is deleted.");
        action(r, "import.save", tr("Import save"), []() { ui_request_import(2); });
        r.back().help = tr("Copies a save's system and system_backup files into the app from any folder on this device. Your current save is kept. The app closes afterwards.");
        action(r, "export.save", tr("Export save"), []() { ui_request_import(3); });
        r.back().help = tr("Copies the save's system and system_backup files out to any folder on this device, as a backup or to move it to another device.");
        header(r, "game.header", tr("Game files and mods"));
        text(r, "game.folder", "Game files folder", c.game_dir, sizeof c.game_dir,
             *c.game_dir ? privacy_path(c.game_dir) : tr("App folder (default)"), ini("GameFolder"));
        r.back().activate = []() { ui_request_import(7); };
        r.back().help = tr("Uses the game files where they are, for example on a USB drive or SD card, so they don't have to fit in the app's own folder. Pick the folder that holds exefs and romfs. Android asks for \"All files access\" so the app can read it. Press Save, then restart the app. Nothing is copied; the drive has to stay connected while you play.");
        action(r, "game.folder.reset", tr("Use the app's folder"), []() { s.draft.game_dir[0] = 0; }, *c.game_dir != 0);
        r.back().help = tr("Uses the game files in the app's own folder again (after Save and a restart). The files in the other folder are left where they are.");
        action(r, "import.mod.zip", tr("Import mod (zip)"), []() { ui_request_import(5); });
        r.back().help = tr("Adds a mod from a .zip file anywhere on this device. The app checks the zip's layout and offers to fix it if the game couldn't find the mod's files. Close and reopen the app to load it.");
        action(r, "import.mod.folder", tr("Import mod (folder)"), []() { ui_request_import(6); });
        r.back().help = tr("Adds a mod from a folder anywhere on this device. The app checks the folder's layout and offers to fix it if the game couldn't find the mod's files. Close and reopen the app to load it.");
#ifndef MHGU_OHOS  // (OHOS uses the system driver)
        action(r, "driver", tr("Vulkan driver"), []() { ui_request_import(13); });
        {
            char label[256];
            android_driver_label(label, sizeof label);
            r.back().value = *label ? label : tr("System driver (default)");
        }
        r.back().help = tr("Which Vulkan driver the game runs on: this device's own, or one you imported (a Mesa Turnip build, for example) into the app's drivers folder. The screen lists the drivers it finds and takes a .zip. The app restarts to use the new one. Only a driver built for this device's GPU works; a driver that cannot be opened is logged and the game starts on the system one.");
#endif
        action(r, "import.game", tr("Import game files"), []() { ui_request_import(1); });
        r.back().help = tr("Copies the exefs and romfs folders into the app from any folder on this device, replacing the game files it has, and uses them from now on. The app closes afterwards.");
#ifdef MHGU_DUAL_SCREEN
        dual_screen_rows(r);
#endif
        break;
    }
#endif
    }
    if (s.page != MODS_PAGE)
        append_runtime_mod_rows(r, s.page);
    spacer(r, "actions.gap");  // (Save and Reset this tab, and on Menu Options Restart and Exit game, apart)
    if (s.page == APP_PAGE) {
        // (OHOS: the shell restarts the app through restartApp(); Android: RestartActivity)
        action(r, "restart", tr("Restart"), []() { push(View::Restart, "dialog.cancel"); });
        action(r, "exit", tr("Exit game"), []() { push(View::Exit, "dialog.cancel"); });
    }
    action(r, "save", tr("Save"), []() { s.command = Command::Save; }, dirty());
    action(r, "reset", tr("Reset this tab"), []() { push(View::Reset, "dialog.cancel"); });
    return r;
}
bool save() {
    if (pending_text()) {
        std::string error;
        if (!s.keyboard.commit(s.keyboard.buffer, error)) {
            while (s.view != View::Keyboard && !s.origins.empty())
                pop();
            s.error = error;
            return false;
        }
        s.keyboard.original = s.keyboard.buffer;
    }
    char error[512];
    if (!config_save(&s.draft, error, sizeof error)) {
        s.error = settings_text(s.draft.language, error);
        return false;
    }
    if (mods_dirty()) {
        if (!mods_save_order(mods.draft.data(), (int)mods.draft.size(), error, sizeof error)) {
            s.error = settings_text(s.draft.language, error);
            return false;
        }
        mods.saved = mods.draft;
    }
    if (cheats_dirty()) {
        std::unique_ptr<bool[]> on(new bool[cheat_tab.draft.size() + 1]);
        for (size_t i = 0; i < cheat_tab.draft.size(); ++i)
            on[i] = cheat_tab.draft[i] != 0;
        if (!cheats_set(on.get(), (int)cheat_tab.draft.size(), error, sizeof error)) {
            s.error = settings_text(s.draft.language, error);
            return false;
        }
        cheat_tab.saved = cheat_tab.draft;
    }
    if (actions_dirty()) {
        if (!acts().draft.layout) acts().draft.layout = acts().layout;  // (what was shown stays: bindings must not turn Simple into Advanced)
        // (after config_save: it keeps the [Actions*] lines it finds, these replace them)
        char path[1100];
        config_path(path, sizeof path);
        if (!act_save(path, &acts().draft)) {
            s.error = tr("Could not save the game actions.");
            return false;
        }
        act_use_profile(&acts().draft);  // in use from the next frame
        input_view_apply();
        acts().saved = acts().draft;
    }
    if (rm_ui_dirty() && rm_ui_save() != 0) {
        s.error = rm_ui_last_error();
        if (s.error.empty()) s.error = tr("Could not save the game actions.");
        return false;
    }
    s.saved = s.draft;
#ifdef MHGU_DUAL_SCREEN
    // (the bottom screen's settings apply at once: bottom_hud.c and second_display_android.c read them from g_config)
    g_config.second_display = s.draft.second_display;
    SDL_strlcpy(g_config.bottom_panels, s.draft.bottom_panels, sizeof g_config.bottom_panels);
    g_config.bottom_background = s.draft.bottom_background;
    SDL_strlcpy(g_config.bottom_wallpaper, s.draft.bottom_wallpaper, sizeof g_config.bottom_wallpaper);
    g_config.bottom_window = s.draft.bottom_window;
    int swapped_before = g_config.swap_screens;
    g_config.swap_screens = s.draft.swap_screens;
    config_second_display_request();  // (applied by the UI thread: nvn/vulkan/second_display*.c)
#ifdef __ANDROID__
    // (the game moved to the other screen, or back: kept only once the player says so, below)
    if (swapped_before != g_config.swap_screens && g_config.second_display && config_second_display_available())
        screens_ask(swapped_before);
#endif
#endif
    s.saved_notice = true;
    s.error.clear();
    if (acts().layout == ACT_LAYOUT_SIMPLE && acts().draft.enable) {  // (saved all the same: the player may mean it)
        std::string names;
        for (int d = 0; d < 2; d++) {
            uint64_t which = 0;
            act_rows_unset(&acts().draft, d, &which);
            for (int i = 0; i < act_row_count(); i++)
                if ((which >> i & 1) && (act_row(i)->head == ACT_MENU_CONFIRM || act_row(i)->head == ACT_MENU_CANCEL))
                    names += (names.empty() ? "" : ", ") + std::string(tr(act_row(i)->label)) + " (" + scheme_name(d) + ")";
        }
        if (!names.empty())
            s.error = fmt("Saved. Not set: %s. The menus cannot be used or left with the scheme that has it unset.", names.c_str());
    }
    if (acts().draft.enable && !acts().draft.menus && act_menu_bound(&acts().draft)) {
        std::string note = tr("Saved. Menu bindings are set, but 'Also in the game's menus' is off: the menus ignore them.");
        if (s.error.empty()) s.error = note;
        else s.error += " " + note;
    }
    return true;
}
// Takes a key (or a mouse button) for the keybind (s.capture_bind), the chat key, the pause key or the Forge menu's key
// (CAPTURE_*) being chosen. false: refused
bool bind_take(int key) {
    const char *name = key > 0 && key < KEY_MOUSE ? SDL_GetScancodeName((SDL_Scancode)key) : "";
    const char *reserved = key > 0 && key < KEY_MOUSE ? key_reserved(key) : nullptr;
    if (s.capture_bind >= 0 && key > 0) {
        int *keys = s.draft.binds[s.capture_bind];
        if (reserved) {
            s.error = fmt("That key is the recomp's own (%s).", tr(reserved));
            return false;
        }
        if (!*config_key_name(key)) {
            s.error = tr("That key can't be used.");
            return false;
        }
        if (!s.capture_add)
            keys[0] = key, keys[1] = 0;
        else if (keys[0] != key)
            keys[1] = key;
        return true;
    }
    if (s.capture_bind == CAPTURE_PAUSE && key > 0) {
        if (reserved) {
            s.error = fmt("That key is the recomp's own (%s).", tr(reserved));
            return false;
        }
        if (key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER) {  // (Enter resumes, as Esc does)
            s.error = tr("That key can't be used.");
            return false;
        }
        if (*name && strlen(name) < sizeof s.draft.pause_key && !strpbrk(name, ";#")) {
            SDL_strlcpy(s.draft.pause_key, name, sizeof s.draft.pause_key);
            return true;
        }
        s.error = tr("That key can't be used.");
        return false;
    }
    if (s.capture_bind == CAPTURE_FORGE && key > 0) {
        if (reserved) {
            s.error = fmt("That key is the recomp's own (%s).", tr(reserved));
            return false;
        }
        if (*name && strlen(name) < sizeof s.draft.forge_key && !strpbrk(name, ";#")) {
            SDL_strlcpy(s.draft.forge_key, name, sizeof s.draft.forge_key);
            return true;
        }
        s.error = tr("That key can't be used.");
        return false;
    }
    if (s.capture_bind == CAPTURE_TALK && key > 0) {
        if (reserved) {
            s.error = fmt("That key is the recomp's own (%s).", tr(reserved));
            return false;
        }
        if (*name && strlen(name) < sizeof s.draft.talk_key && !strpbrk(name, ";#")) {
            SDL_strlcpy(s.draft.talk_key, name, sizeof s.draft.talk_key);
            return true;
        }
        s.error = tr("That key can't be used.");
        return false;
    }
    if (key > 0 && *name && strlen(name) < sizeof s.draft.chat_key && !strpbrk(name, ";#")) {
        SDL_strlcpy(s.draft.chat_key, name, sizeof s.draft.chat_key);
        return true;
    }
    if (key > 0)
        s.error = tr("That key can't be used for chat.");
    return false;
}
std::vector<Row> rows_for_view(bool *open) {
    if (s.view == View::Main)
        return main_rows();
    std::vector<Row> r;
    if (s.view == View::Keyboard) {
        Editor editor = s.keyboard.editor;
        if (editor == Editor::ComboButtons) {
            static const int buttons[] = {BTN_A, BTN_B, BTN_X, BTN_Y, BTN_L, BTN_R, BTN_ZL, BTN_ZR,
                                          BTN_PLUS, BTN_MINUS, BTN_LSTICK, BTN_RSTICK, BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT};
            uint32_t mask = touch_combo_mask(s.keyboard.buffer.c_str());
            for (int i = 0; i < IM_ARRAYSIZE(buttons); ++i) {
                uint32_t bit = 1u << buttons[i];
                char name[TOUCH_COMBO_TEXT];
                touch_combo_text(bit, name, sizeof name);
                action(r, "key." + std::to_string(i), tr(name), [mask, bit]() {
                    char combo[TOUCH_COMBO_TEXT];
                    touch_combo_text(mask ^ bit, combo, sizeof combo);
                    s.keyboard.buffer = combo;
                    s.error.clear();
                });
                r.back().current = (mask & bit) != 0;
            }
        } else if (editor == Editor::Paste) {
            action(r, "key.paste", tr("Paste"), []() { paste_clipboard(); });
        } else if (editor == Editor::Keys) {
            std::string chars = "1234567890abcdefghijklmnopqrstuvwxyz.:,-_/@";
            if (s.keyboard.upper)
                for (char &c : chars)
                    c = (char)SDL_toupper(c);
            for (int i = 0; i < (int)chars.size(); i++) {
                std::string ch(1, chars[i]);
                action(r, "key." + std::to_string(i), ch, [ch]() { insert(ch); });
            }
            action(r, "key.delete", tr("Delete"), []() { erase_previous(); });
        }
        action(r, "key.clear", tr("Clear"), []() {
            s.keyboard.buffer.clear();
            s.keyboard.cursor = 0;
            s.error.clear();
        });
        if (editor == Editor::Keys) {
            action(r, "key.space", tr("Space"), []() { insert(" "); });
            action(r, "key.case", tr("Case"), []() { s.keyboard.upper = !s.keyboard.upper; });
        }
        action(r, "key.accept", tr(editor == Editor::Paste ? "Add" : "Accept"), []() { accept_keyboard(); });
        action(r, "key.cancel", tr("Cancel"), []() { pop(); });
    } else if (s.view == View::ForgeMods) {
        forge_mods_rows(r);
        action(r, "mods.forge.back", tr("Back"), []() { pop(); });
    } else if (s.view == View::RmList) {
        append_runtime_mod_rows(r, RM_UI_PAGE_LIST);
        if (!r.empty())
            spacer(r, "rm.list.gap");
        action(r, "rm.manage", tr("Runtime Mods"), []() { push(View::RmMods, ""); });
        spacer(r, "rm.list.actions.gap");
        action(r, "rm.manage:save", tr("Save"), []() { s.command = Command::Save; }, dirty());
        action(r, "rm.list.back", tr("Back"), []() { pop(); });
    } else if (s.view == View::RmSettings) {
        append_runtime_mod_rows(r, s.rm_page);
        action(r, "rm.settings.back", tr("Back"), []() { pop(); });
    } else if (s.view == View::RmMods) {
        append_runtime_mod_rows(r, RM_UI_PAGE_MANAGE);
        action(r, "rm.manage.back", tr("Back"), []() { pop(); });
    } else if (s.view == View::Conflicts) {
        conflict_rows(r);
        action(r, "conflicts.back", tr("Back"), []() { pop(); });
    } else if (s.view == View::Keybinds) {
        keybind_rows(r);
    } else if (s.view == View::Actions) {
        action_rows(r);
    } else if (s.view == View::Changelog) {
        action(r, "changelog.back", tr("Back"), []() { pop(); });
    } else if (s.view == View::OfflineFriends) {
        offline_friends_rows(r);
    } else if (s.view == View::PadPick) {
        pad_pick_rows(r);
    } else if (s.view == View::KeyCapture && acts().capture >= 0) {
        action_capture_rows(r);
    } else if (s.view == View::KeyCapture && s.capture_combo >= 0) {
        combo_capture_rows(r);
    } else if (s.view == View::KeyCapture) {
        int key = captured_key.exchange(-1);
        if (key == SDL_SCANCODE_ESCAPE)
            pop();
        else if (key > 0 && bind_take(key))
            pop();
        if (s.view == View::KeyCapture) {
            action(r, "capture.none", tr("None"), []() {
                if (s.capture_bind >= 0)
                    s.draft.binds[s.capture_bind][0] = s.draft.binds[s.capture_bind][1] = 0;
                else if (s.capture_bind == CAPTURE_PAUSE)
                    s.draft.pause_key[0] = 0;
                else if (s.capture_bind == CAPTURE_FORGE)
                    s.draft.forge_key[0] = 0;
                else if (s.capture_bind == CAPTURE_TALK)
                    s.draft.talk_key[0] = 0;
                else
                    s.draft.chat_key[0] = 0;
                pop();
            });
            action(r, "capture.cancel", tr("Cancel"), []() { pop(); });
        }
    } else if (s.view == View::Move) {
        action(r, "move.accept", tr("Accept"), []() { pop(); });
        action(r, "move.cancel", tr("Cancel"), []() {
            s.move_position = s.move_start;
            s.position_override = true;
            pop();
        });
#ifdef MHGU_DUAL_SCREEN
    } else if (s.view == View::KeepScreens) {
        uint64_t now = SDL_GetTicks();
        int left = now < s.screens_until ? (int)((s.screens_until - now + 999) / 1000) : 0;
        action(r, "screens.keep", tr("Keep"), []() { screens_keep(); });
        action(r, "screens.revert", fmt("Go back (%d)", left), []() { screens_revert(); });
#endif
    } else {
        action(r, "dialog.cancel", tr("Cancel"), []() { pop(); });
        if (s.view == View::Reset)
            action(r, "dialog.reset", tr("Reset"), []() { reset_section(); });
        if (s.view == View::CloseChanges) {
            action(r, "dialog.save", tr("Save and close"), [open]() {
                if (save() && !screens_asking())  // (a screen swap to keep first: its question shows instead)
                    *open = false;
            });
            action(r, "dialog.discard", tr("Discard and close"), [open]() {
                discard();
                *open = false;
            });
        }
        if (s.view == View::Exit) {
            action(r, "dialog.exit", tr((dirty() || pending_text()) ? "Save and exit" : "Exit game"), []() {
                if (((!dirty() && !pending_text()) || save()) && !screens_asking())
                    ui_request_action(false);
            });
            if (dirty() || pending_text())
                action(r, "dialog.discard", tr("Exit without saving"), []() { ui_request_action(false); });
        }
        if (s.view == View::Restart)
            action(r, "dialog.restart", tr("Save and restart"), []() {
                if (save() && !screens_asking())
                    ui_request_action(true);
            });
    }
    return r;
}
// The open dropdown's choices
std::vector<Row> dropdown_rows() {
    std::vector<Row> r;
    for (int i = 0; i < (int)s.dropdown.names.size(); i++) {
        action(r, "choice." + std::to_string(i), s.dropdown.names[i], [i]() {
            auto set = s.dropdown.set;
            close_dropdown();
            set(i);
        });
        r.back().current = i == s.dropdown.selected;
    }
    return r;
}
// A row's help: its own, or what the default ini says of its setting (each line looked up in settings_locale.h)
std::string help_text(const Row &r) {
    if (!r.help.empty() || r.key.empty())
        return r.help;
    static std::vector<std::pair<std::string, std::string>> cache;  // (key, help in English)
    auto at = std::find_if(cache.begin(), cache.end(), [&](const auto &e) { return e.first == r.key; });
    if (at == cache.end()) {
        char buf[2048];
        cache.emplace_back(r.key, config_help(r.key.c_str(), buf, sizeof buf) ? buf : "");
        at = cache.end() - 1;
    }
    std::string out, line;
    for (size_t i = 0, j; i < at->second.size(); i = j + 1) {
        j = at->second.find('\n', i);
        if (j == std::string::npos)
            j = at->second.size();
        line = at->second.substr(i, j - i);
        // "Default: x" is made by config_help, not a line of the ini: its words go through settings_locale.h on their own
        if (!line.compare(0, 9, "Default: "))
            out += (out.empty() ? "" : "\n") + std::string(tr("Default")) + ": " + tr(line.c_str() + 9);
        else
            out += (out.empty() ? "" : "\n") + std::string(tr(line.c_str()));
    }
    return out;
}
bool pressed(ImGuiKey key, bool repeat = false) { return ImGui::IsKeyPressed(key, repeat); }
bool direction(ImGuiKey a, ImGuiKey b, ImGuiKey c) {
    return pressed(a, true) || pressed(b, true) || pressed(c, true);
}
// list: a dropdown's choices (left / right do nothing there)
void navigate(std::vector<Row> &rows, bool list = false) {
    if (rows.empty())
        return;
    auto it =
        std::find_if(rows.begin(), rows.end(), [](const Row &r) { return r.id == s.focus && r.enabled; });
    if (it == rows.end()) {
        it = std::find_if(rows.begin(), rows.end(), [](const Row &r) { return r.enabled; });
        if (it == rows.end())
            return;
        focus(it->id);
    }
    int index = (int)(it - rows.begin());
    int dy = direction(ImGuiKey_DownArrow, ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown) ? 1
             : direction(ImGuiKey_UpArrow, ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp)     ? -1
                                                                                                 : 0;
    int dx = direction(ImGuiKey_RightArrow, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight) ? 1
             : direction(ImGuiKey_LeftArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft)  ? -1
                                                                                                    : 0;
    if (pressed(ImGuiKey_Tab, true))
        dy = ImGui::GetIO().KeyShift ? -1 : 1;
    if (list)
        dx = 0;
    if (dx && it->adjust) {
        it->adjust(dx);
        return;
    }
    int delta = dy;
    if (s.view == View::Keyboard && (dx || dy) && !pressed(ImGuiKey_Tab, true)) {
        auto from =
            std::find_if(s.targets.begin(), s.targets.end(), [](const Target &t) { return t.id == s.focus; });
        if (from != s.targets.end()) {
            float best = 1e30f;
            std::string next;
            for (const auto &t : s.targets) {
                float x = t.center.x - from->center.x, y = t.center.y - from->center.y;
                if (!t.enabled || (dy && y * dy <= 1) || (dx && (x * dx <= 1 || std::abs(y) > 1)))
                    continue;
                float score = dy ? std::abs(y) * 1000 + std::abs(x) : std::abs(x);
                if (score < best) {
                    best = score;
                    next = t.id;
                }
            }
            if (!next.empty())
                focus(next);
            return;
        }
    }
    // (two buttons on one line, button_pair: up / down go past its other button, and come to its left one)
    bool line = dy && !dx && !pressed(ImGuiKey_Tab, true);
    if (dx)
        delta = dx;
    if (delta) {
        if (line && ((dy > 0 && it->pair == 1) || (dy < 0 && it->pair == 2)))
            index += dy;
        int next = std::clamp(index + delta, 0, (int)rows.size() - 1);
        int step = delta > 0 ? 1 : -1;
        while (next >= 0 && next < (int)rows.size() && !rows[next].enabled)
            next += step;
        if (line && next > 0 && next < (int)rows.size() && rows[next].pair == 2 && rows[next - 1].enabled)
            --next;
        if (next >= 0 && next < (int)rows.size())
            focus(rows[next].id);
    }
    auto first = std::find_if(rows.begin(), rows.end(), [](const Row &r) { return r.enabled; });
    auto last = std::find_if(rows.rbegin(), rows.rend(), [](const Row &r) { return r.enabled; });
    if (pressed(ImGuiKey_Home))
        focus(first->id);
    if (pressed(ImGuiKey_End))
        focus(last->id);
}
// Keep ImGui internals at this boundary: rows retain native activation and rendering.
void own_focus(ImGuiWindow *w, ImGuiID id, const ImRect &rect) {
    ImGuiContext &g = *ImGui::GetCurrentContext();
    // (an item of another window being pressed, a tab or an input of the drawing: focusing the list now would end that press)
    if (g.ActiveId != 0 && g.ActiveIdWindow && g.ActiveIdWindow->RootWindow != w->RootWindow)
        return;
    // Focus first: a click outside the menu leaves no focused window, and SetNavID asserts one
    ImGui::FocusWindow(w);
    ImGui::SetNavID(id, ImGuiNavLayer_Main, 0, ImGui::WindowRectAbsToRel(w, rect));
    g.NavCursorVisible = true;
    g.NavInitRequest = false;
    g.NavMoveSubmitted = false;
    // Let auto-sizing settle after a view change; do not fight later mouse-wheel scrolling.
    if (s.focus_request) {
        s.focus_scroll_frames = 3;
        s.focus_request = false;
    }
    if (s.focus_scroll_frames > 0) {
        --s.focus_scroll_frames;
        if (s.guide_height) {
            float top = w->ClipRect.Min.y, bottom = w->ClipRect.Max.y;
            float delta = rect.Min.y < top ? rect.Min.y - top : rect.Max.y > bottom ? rect.Max.y - bottom : 0;
            if (delta)
                ImGui::SetScrollY(w, w->Scroll.y + delta);
        } else
            ImGui::ScrollToRect(w, rect, ImGuiScrollFlags_KeepVisibleEdgeY);
    }
}
// One contiguous block of movable rows per view. Measure the real (possibly wrapped or scrolled)
// rows each frame. Dropping in either half of a row inserts before or after it, including in the gaps.
struct ModDrop {
    ImRect bounds;
    int from = -1, slot = -1;
    float line = 0;

    void row(int i, const Row &r, ImRect rect, float grip, bool &clicked) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        if (slot < 0) {
            slot = i;
            line = rect.Min.y;
            bounds = rect;
        }
        if (mouse.y >= rect.GetCenter().y)
            slot = i + 1, line = rect.Max.y;
        bounds.Max.y = rect.Max.y;
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left) &&
            ImGui::GetIO().MouseClickedPos[ImGuiMouseButton_Left].x < rect.Min.x + grip)
            s.dragged_mod = r.id;
        if (s.dragged_mod == r.id) {
            from = i;
            clicked = false;  // returning to the source is a cancelled drag, not a menu click
        }
        if (!ImGui::IsItemVisible())
            return;
        const Theme &t = theme();
        bool hot = from == i || (ImGui::IsItemHovered() && mouse.x < rect.Min.x + grip);
        float f = ImGui::GetFontSize();
        ImVec2 center(rect.Min.x + grip * .55f, rect.GetCenter().y);
        for (int x : {-1, 1})
            for (int y = -1; y <= 1; ++y)
                ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(center.x + x * f * .15f, center.y + y * f * .31f),
                                                           f * .09f, hot ? t.accent_bright : t.text_dim);
    }

    void finish(ImGuiWindow *w, const std::vector<Row> &rows, float grip) {
        ImRect handles = bounds;
        handles.Max.x = handles.Min.x + grip;
        handles.ClipWith(w->ClipRect);
        publish_mod_grips(handles);
        const ImGuiIO &io = ImGui::GetIO();
        bool held = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (from >= 0 && !io.AppFocusLost && (held || ImGui::IsMouseReleased(ImGuiMouseButton_Left)) &&
            bounds.Contains(io.MousePos) && w->ClipRect.Contains(io.MousePos) &&
            ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
            const Row &source = rows[from];
            int to = slot > from ? slot - 1 : slot;  // remove the source before inserting
            if (held) {
                ImGui::SetTooltip("%s", source.title.c_str());
                float f = ImGui::GetFontSize(), edge = std::min(f * 1.6f, w->ClipRect.GetHeight() * .25f);
                float step = std::max(1.f, f * 24.f * io.DeltaTime);
                if (io.MousePos.y < w->ClipRect.Min.y + edge && bounds.Min.y < w->ClipRect.Min.y)
                    ImGui::SetScrollY(w, w->Scroll.y - std::min(step, w->ClipRect.Min.y - bounds.Min.y));
                else if (io.MousePos.y > w->ClipRect.Max.y - edge && bounds.Max.y > w->ClipRect.Max.y)
                    ImGui::SetScrollY(w, w->Scroll.y + std::min(step, bounds.Max.y - w->ClipRect.Max.y));
                if (to != from) {
                    float y = std::clamp(line, bounds.Min.y + 1.f, bounds.Max.y - 1.f);
                    w->DrawList->AddLine(ImVec2(bounds.Min.x, y), ImVec2(bounds.Max.x, y),
                                         theme().accent_bright, std::max(2.f, f * .16f));
                }
            } else if (to != from) {
                source.move(to - from);
                focus(source.id);
            }
        }
        if (!held || from < 0)
            s.dragged_mod.clear();
    }
};
// list: a dropdown's choices; else the view's rows (while a dropdown is open they keep its row marked, the focus being
// in the dropdown)
// Reuse the row's button as the only input/focus target. A label press still
// just focuses the row. Once grabbed, the track accepts drags beyond either end.
void mod_slider(const Row &r, ImRect rect, float font, bool passive, bool &clicked) {
    auto &io = ImGui::GetIO();
    const auto &a = r.slider;
    float left = rect.Min.x + rect.GetWidth() * .46f, right = rect.Max.x - font * 8.f;
    float y = rect.GetCenter().y, grab = font * .45f;
    ImRect hit(ImVec2(left - grab, rect.Min.y), ImVec2(right + grab, rect.Max.y));
    bool held = !passive && r.enabled && ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                ImGui::GetCurrentContext()->ActiveIdSource == ImGuiInputSource_Mouse &&
                hit.Contains(io.MouseClickedPos[ImGuiMouseButton_Left]);
    bool hot = !passive && r.enabled && ImGui::IsItemHovered() && hit.Contains(io.MousePos);
    double span = a.high - a.low, value = a.value;
    if (held && ImGui::IsMousePosValid()) {
        double f = std::clamp((io.MousePos.x - left) / (right - left), 0.f, 1.f);
        double target = a.low + f * span;
        double snapped = a.low + std::round(f * span / a.step) * a.step;
        // The last interval can be shorter than a step. Keep both endpoints reachable.
        if (f == 1 || a.high - target < std::abs(snapped - target))
            snapped = a.high;
        value = std::clamp(snapped, a.low, a.high);
        if (std::abs(value - a.value) > std::min(a.step, span) * 1e-9) {
            rm_ui_set_float(r.id.c_str(), value);
            s.saved_notice = false;
        }
        if (s.focus != r.id)
            focus(r.id);
    }
    // The value opens precise entry, including via keyboard/pad Confirm.
    // Reset on a complete click only, never on a slider drag ending over it.
    ImRect reset(ImVec2(rect.Max.x - font * 1.9f, rect.Min.y), rect.Max);
    ImRect edit(ImVec2(hit.Max.x, rect.Min.y), ImVec2(reset.Min.x, rect.Max.y));
    if (!passive && r.enabled && clicked && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        ImVec2 from = io.MouseClickedPos[ImGuiMouseButton_Left];
        if (reset.Contains(from) && reset.Contains(io.MousePos)) {
            rm_ui_set_float(r.id.c_str(), a.initial);
            s.saved_notice = false;
        }
        focus(r.id);
        clicked = edit.Contains(from) && edit.Contains(io.MousePos);
    }
    if (!ImGui::IsItemVisible())
        return;
    const Theme &t = theme();
    auto *draw = ImGui::GetWindowDrawList();
    float x = left + (right - left) * (float)std::clamp((value - a.low) / span, 0., 1.);
    ImU32 color = !r.enabled ? t.text_off : hot || held ? t.accent_bright : t.accent;
    draw->AddLine(ImVec2(left, y), ImVec2(right, y), t.text_off, font * .14f);
    draw->AddLine(ImVec2(left, y), ImVec2(x, y), color, font * .18f);
    draw->AddCircleFilled(ImVec2(x, y), font * (hot || held ? .37f : .29f), color);
    bool over = !passive && r.enabled && ImGui::IsItemHovered();
    if (over && edit.Contains(io.MousePos))
        draw->AddRectFilled(edit.Min, edit.Max, t.row_hover, t.rounding);
    bool over_reset = over && reset.Contains(io.MousePos);
    if (over_reset)
        ImGui::SetTooltip("%s", (std::string(tr("Reset")) + "  " + mod_number(a.initial)).c_str());
    ImVec2 c = reset.GetCenter();
    float radius = font * .36f;
    ImU32 ink = over_reset ? t.accent_bright : a.initial == a.value ? t.text_off : t.text;
    draw->PathArcTo(c, radius, -IM_PI * .84f, IM_PI * .85f, 18);
    draw->PathStroke(ink, std::max(1.f, font * .11f));
    draw->AddTriangleFilled(ImVec2(c.x - radius * 1.3f, y - radius * 1.2f), ImVec2(c.x, y - radius * .2f),
                            ImVec2(c.x - radius * 1.3f, y - radius * .2f), ink);
}

void draw_rows(std::vector<Row> &rows, bool list = false, float width_override = 0.f) {
    auto *w = ImGui::GetCurrentWindow();
    float font = ImGui::GetFontSize(), width = width_override > 0.f ? width_override : ImGui::GetContentRegionAvail().x;
    bool keyboard_view = s.view == View::Keyboard && !list;
    bool passive = s.dropdown.open && !list;
    float gap = ImGui::GetStyle().ItemSpacing.x;
    bool pad = keyboard_view && s.keyboard.editor == Editor::ComboButtons;
    int columns = pad ? 4 : 10;
    float cell = (width - (columns - 1) * gap) / columns;
    if (!list) {
        s.targets.clear();
        s.hovered.clear();
        s.pointing = false;
        s.dropdown.anchored = false;
    }
    std::function<void()> activate;
    bool touch = touch_ui(), phone = phone_ui();
    ModDrop drop;
    float grip = font * (touch ? 2.4f : 1.6f);
    for (int i = 0; i < (int)rows.size(); i++) {
        Row &r = rows[i];
        if (r.header) {  // (a section's title: accent-coloured, a little apart from the rows above it)
            ImVec2 p = ImGui::GetCursorScreenPos();
            float h = touch ? std::ceil(font * (i ? 2.2f : 1.6f)) : font * (i ? 2.2f : 1.6f);
            ImGui::Dummy(ImVec2(width, h));
            w->DrawList->AddText(ImGui::GetFont(), font, ImVec2(p.x + font * .25f, p.y + h - font * 1.35f),
                                 theme().accent, r.title.c_str());
            continue;
        }
        bool grid = keyboard_view && r.id.size() > 4 && r.id[4] >= '0' && r.id[4] <= '9';
        float rw = grid ? cell : r.pair ? (width - gap) / 2 : width;
        if ((grid && i % columns) || r.pair == 2)
            ImGui::SameLine();
        ImVec2 p = ImGui::GetCursorScreenPos();
        const Theme &t = theme();
        // Touch mode: rows with a value to step (not a dropdown) get - and + buttons on the right, so a tap adjusts
        // them without a keyboard or controller. The row's body keeps the label and value; its clicks still focus it
        // (and toggle a switch). The buttons are left out of the focus order (controller and keyboard unchanged).
        const float btn_gap = std::max(4.f, font * (phone ? .5f : .3f));
        const float btn_w = font * (phone ? 3.f : 2.1f), edge = font * .25f;
        const bool fold_header = r.fold == Row::Fold::Closed || r.fold == Row::Fold::Open;
        bool stepper = touch && r.adjust && !r.menu && !r.pair && !fold_header && rw >= font * 12.f;
        float body_w = rw, minus_x = 0, plus_x = 0;
        if (stepper) {
            plus_x = p.x + rw - edge - btn_w;
            minus_x = plus_x - btn_gap - btn_w;
            body_w = std::clamp(minus_x - btn_gap - p.x, font * 3.f, rw);
        }
        std::string value_text = r.value.empty() ? std::string() : r.value + (r.cold ? " *" : "");
        float arrow = r.menu && r.enabled ? font * 1.1f : 0.f;
        float value_room, label_room;
        bool slider = r.slider.step > 0 && !touch && rw >= font * 22.f;
        if (slider) {
            value_room = font * 5.f;
            label_room = rw * .46f - font * 1.25f;
        } else if (stepper) {
            value_room = std::min(ImGui::CalcTextSize(value_text.c_str()).x, font * 4.4f);
            label_room = body_w - value_room - font * 1.5f;
        } else if (touch) {  // (the value gets the room it needs, up to 55%, and the label wraps in what is left)
            float natural = ImGui::CalcTextSize(value_text.c_str()).x;
            value_room = std::min(natural, std::max(font * 2.f, rw * .55f - font - arrow));
            label_room = rw - value_room - arrow - font;
        } else {
            value_room = rw * .38f - font - arrow;
            label_room = rw * (r.action ? 1.f : .58f) - font;
        }
        float indent = r.move ? grip : r.fold != Row::Fold::None ? font * 1.4f : 0.f;
        float wrap = std::max(font, label_room - indent);
        ImVec2 label = ImGui::CalcTextSize(r.title.c_str(), nullptr, false, wrap);
        // (touch: whole-pixel row heights, so the list's scroll height does not change as it scrolls)
        float h = touch ? std::ceil(grid ? font * 2.9f : std::max(font * 2.7f, label.y + font * .8f))
                        : grid ? font * 2.f : std::max(font * 2.1f, label.y + font * .8f);
        ImGui::PushID(r.id.c_str());
        ImGuiID id = w->GetID("row");
        ImRect rect(p, ImVec2(p.x + rw, p.y + h));
        bool selected = passive ? r.id == s.dropdown.row : s.focus == r.id;
        if (passive && selected)
            s.dropdown.anchor = rect, s.dropdown.anchored = true;
        // (a stepper row's background is drawn over the whole row below; its body button is only the label and value
        // area, so the - / + buttons beside it take their own clicks)
        ImVec4 clear(0, 0, 0, 0);
        ImGui::PushStyleColor(ImGuiCol_Button, stepper ? clear : vec(selected && r.enabled ? t.row_focus : t.row));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                              stepper ? clear : vec(selected && r.enabled ? t.row_focus : t.row_hover));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, stepper ? clear : vec(t.row_focus));
        ImGui::PushStyleColor(ImGuiCol_NavCursor, clear);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, t.rounding);
        ImGui::BeginDisabled(!r.enabled);
        bool clicked = ImGui::Button("###row", ImVec2(stepper ? body_w : rw, h));
        ImGui::EndDisabled();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(4);
        bool hovered_body = ImGui::IsItemHovered();
        if (r.move && !passive)
            drop.row(i, r, rect, grip, clicked);
        if (stepper) {
            ImU32 bg = selected && r.enabled ? t.row_focus : hovered_body ? t.row_hover : t.row;
            w->DrawList->AddRectFilled(rect.Min, rect.Max, bg, t.rounding);
        }
        if (!list && hovered_body)
            s.hovered = r.id;
        if (!list && ImGui::IsItemHovered(ImGuiHoveredFlags_NoNavOverride))
            s.pointing = true;
        if (selected && r.enabled) {
            if (!passive)
                own_focus(w, id, rect);
#ifdef MHGU_OHOS
            // The old phone screenshot's selected row: a soft gold fill inside a bright gold frame.
            w->DrawList->AddRectFilled(rect.Min, rect.Max, IM_COL32(213, 162, 79, 42), t.rounding);
            w->DrawList->AddRect(rect.Min, rect.Max, IM_COL32(247, 226, 162, 255), t.rounding, 0, 2.f);
#else
            if (t.bar)
                w->DrawList->AddRectFilled(rect.Min, ImVec2(rect.Min.x + font * .22f, rect.Max.y), t.accent,
                                           t.rounding, ImDrawFlags_RoundCornersLeft);
            else if (!t.game)
                w->DrawList->AddRect(rect.Min, rect.Max, t.accent, t.rounding, 0, 2.f);
#endif
        }
        if (t.game && !grid)  // (Hunter: a line under each row)
            w->DrawList->AddLine(ImVec2(rect.Min.x, rect.Max.y + ImGui::GetStyle().ItemSpacing.y * .5f),
                                 ImVec2(rect.Max.x, rect.Max.y + ImGui::GetStyle().ItemSpacing.y * .5f), t.divider,
                                 2.f);
        w->DrawList->PushClipRect(rect.Min, rect.Max, true);
        ImU32 ink = !r.enabled ? t.text_off : selected && t.bar ? t.accent_bright : t.text;
        ImU32 value_ink = r.warn ? IM_COL32(255, 110, 96, 255) : ink;
        if (slider)
            mod_slider(r, rect, font, passive, clicked);
        if (pad && grid) {  // Focus moves independently of which buttons are checked.
            w->DrawList->AddRect(rect.Min, rect.Max, r.current ? t.accent_bright : t.divider, t.rounding, 0,
                                 r.current ? 2.f : 1.f);
            if (r.current && rw - label.x >= font * 3.f)
                ImGui::RenderCheckMark(w->DrawList, ImVec2(p.x + font * .3f, p.y + (h - font) * .5f),
                                       selected ? t.text : t.accent_bright, font);
        } else if (r.current)  // (the dropdown's choice now: a bar on its left)
            w->DrawList->AddRectFilled(rect.Min, ImVec2(rect.Min.x + font * .22f, rect.Max.y), t.accent,
                                       t.rounding, ImDrawFlags_RoundCornersLeft);
        float label_x = p.x + indent + (r.pair || (pad && grid) ? std::max(font * .5f, (rw - label.x) * .5f) : font * .5f);
        if (fold_header)
            ImGui::RenderArrow(w->DrawList, ImVec2(p.x + font * .55f, p.y + (h - font) * .5f), ink,
                               r.fold == Row::Fold::Open ? ImGuiDir_Down : ImGuiDir_Right, .75f);
        w->DrawList->AddText(ImGui::GetFont(), font, ImVec2(label_x, p.y + (h - label.y) * .5f), ink, r.title.c_str(),
                             nullptr, wrap);
        if (r.menu && r.enabled) {  // (Confirm opens a dropdown: an arrow after the value)
            ImGui::RenderArrow(w->DrawList, ImVec2(p.x + rw - font * .5f - font * .7f, p.y + (h - font) * .5f), ink,
                               s.dropdown.open && s.dropdown.row == r.id ? ImGuiDir_Up : ImGuiDir_Down, .7f);
        }
#ifdef MHGU_OHOS
        // Phone look: an On/Off value is a green (on) or dim (off) switch instead of plain text.
        bool on_value = r.value == tr("On") || r.value == "开" || r.value == "On";
        bool off_value = r.value == tr("Off") || r.value == "关" || r.value == "Off";
        if ((on_value || off_value) && r.enabled) {
            float sw = font * 1.5f, sh = font * .8f;
            ImVec2 c(p.x + rw - font * .5f - arrow - sw, p.y + (h - sh) * .5f);
            w->DrawList->AddRectFilled(c, ImVec2(c.x + sw, c.y + sh),
                                       on_value ? IM_COL32(94, 214, 96, 255) : IM_COL32(90, 96, 104, 255),
                                       sh * .5f);
            w->DrawList->AddCircleFilled(
                ImVec2(c.x + (on_value ? sw - sh * .5f : sh * .5f), c.y + sh * .5f), sh * .36f,
                IM_COL32(255, 255, 255, 240));
        } else
#endif
        if (!value_text.empty()) {
            std::string value = value_text;
            float available = value_room;
            if (ImGui::CalcTextSize(value.c_str()).x > available) {
                do {
                    size_t n = value.size() - 1;
                    while (n && ((unsigned char)value[n] & 0xc0) == 0x80)
                        --n;
                    value.resize(n);
                } while (!value.empty() && ImGui::CalcTextSize((value + "...").c_str()).x > available);
                value += "...";
            }
            auto sz = ImGui::CalcTextSize(value.c_str());
            float vx = stepper ? p.x + body_w - font * .5f - sz.x : p.x + rw - font * .5f - arrow - sz.x;
            if (slider)
                vx -= font * 1.9f;
            w->DrawList->AddText(ImVec2(vx, p.y + (h - font) * .5f), value_ink,
                                 value.c_str());
        }
        w->DrawList->PopClipRect();
        bool minus_clicked = false, plus_clicked = false;
        if (stepper) {
            float bh = phone ? font * 2.5f : std::min(font * 2.1f, h - font * .4f);
            float by = p.y + (h - bh) * .5f;
            ImVec2 next = ImGui::GetCursorScreenPos();
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, t.rounding);
            ImGui::PushStyleColor(ImGuiCol_Text, vec(ink));
            ImGui::PushStyleColor(ImGuiCol_NavCursor, clear);
            ImGui::PushStyleColor(ImGuiCol_Button, vec(t.row_hover));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, vec(t.row_focus));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, vec(t.accent));
            ImGui::BeginDisabled(!r.enabled);
            ImGui::SetCursorScreenPos(ImVec2(minus_x, by));
            minus_clicked = ImGui::Button("−###minus", ImVec2(btn_w, bh));
            bool minus_hovered = ImGui::IsItemHovered();
            ImGui::SetCursorScreenPos(ImVec2(plus_x, by));
            plus_clicked = ImGui::Button("+###plus", ImVec2(btn_w, bh));
            bool plus_hovered = ImGui::IsItemHovered();
            ImGui::EndDisabled();
            ImGui::PopStyleColor(5);
            ImGui::PopStyleVar();
            ImGui::PopItemFlag();
            ImGui::SetCursorScreenPos(next);
            if (!list && (minus_hovered || plus_hovered)) {
                s.hovered = r.id;
                s.pointing = true;
            }
        }
        s.targets.push_back({r.id, rect.GetCenter(), r.enabled});
        ImGui::PopID();
        if (minus_clicked && r.enabled) {  // (a tap on - / + adjusts the row and focuses it)
            focus(r.id);
            r.adjust(-1);
        } else if (plus_clicked && r.enabled) {
            focus(r.id);
            r.adjust(1);
        } else if (clicked && r.enabled) {
            focus(r.id);
            activate = r.activate;
        }
    }
    if (!list)
        drop.finish(w, rows, grip);
    if (activate)
        activate();
}
// The open dropdown, a window of its own over the menu: under its row, at the right, or above the row when there is
// more room there; it scrolls when it doesn't fit. scale, base: the menu's (settings_panel)
void draw_dropdown(std::vector<Row> &options, float scale, float base, float touch_dy, float footer_top) {
    ImGuiViewport *vp = ImGui::GetMainViewport();
    const ImGuiStyle &style = ImGui::GetStyle();
    float font = base * scale, longest = 0;
    for (const auto &o : options)
        longest = std::max(longest, ImGui::CalcTextSize(o.title.c_str()).x * scale);
    const ImRect &a = s.dropdown.anchor;
    float w = std::clamp(longest + font * 2 + style.WindowPadding.x * 2, a.GetWidth() * .4f, a.GetWidth());
    // (the same row height draw_rows gives the choices: larger in touch mode, and whole pixels there)
    float row_h = touch_ui() ? std::ceil(font * 2.7f) : font * 2.1f;
    float h = options.size() * (row_h + style.ItemSpacing.y) - style.ItemSpacing.y + style.WindowPadding.y * 2;
    float bottom = vp->WorkPos.y + vp->WorkSize.y;
    if (phone_ui()) bottom = std::min(bottom, footer_top);
    float below = bottom - a.Max.y, above = a.Min.y - vp->WorkPos.y;
    bool up = h > below && above > below;
    h = std::min(h, up ? above : below);
    ImGui::SetNextWindowPos(ImVec2(a.Max.x - w, up ? a.Min.y - h : a.Max.y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, vec(theme().popup));
    ImGui::PushStyleColor(ImGuiCol_Border, vec(theme().edge));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, theme().rounding);
    ImGui::Begin("Settings##dropdown", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
    ImGui::SetWindowFontScale(scale);
    if (touch_dy != 0.f)
        ImGui::SetScrollY(std::clamp(ImGui::GetScrollY() + touch_dy, 0.f, ImGui::GetScrollMaxY()));
    draw_rows(options, true);
    s.dropdown.hovered = ImGui::IsWindowHovered();
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}
// Hunter's window frame, over the rest: a red rule with a green one inside it along the top and the bottom, and a gold
// square on each corner
void draw_frame(ImGuiWindow *w, const Theme &look) {
    if (!look.game)
        return;
    const ImU32 red = IM_COL32(176, 34, 30, 255), green = IM_COL32(80, 142, 54, 255), gold = IM_COL32(222, 190, 40, 255);
    float b = w->WindowBorderSize, x0 = w->Pos.x + b, x1 = w->Pos.x + w->Size.x - b, y0 = w->Pos.y + b,
          y1 = w->Pos.y + w->Size.y - b, line = std::max(2.f, ImGui::GetFontSize() * .14f);
    w->DrawList->PushClipRectFullScreen();
    w->DrawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + line), red);
    w->DrawList->AddRectFilled(ImVec2(x0, y0 + line), ImVec2(x1, y0 + line * 1.7f), green);
    w->DrawList->AddRectFilled(ImVec2(x0, y1 - line * 1.7f), ImVec2(x1, y1 - line), green);
    w->DrawList->AddRectFilled(ImVec2(x0, y1 - line), ImVec2(x1, y1), red);
    float c = ImGui::GetFontSize() * .5f;
    for (ImVec2 corner : {w->Pos, ImVec2(w->Pos.x + w->Size.x, w->Pos.y), ImVec2(w->Pos.x, w->Pos.y + w->Size.y),
                          ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y)}) {
        ImVec2 a(corner.x - c * .5f, corner.y - c * .5f), z(corner.x + c * .5f, corner.y + c * .5f);
        w->DrawList->AddRectFilled(a, z, IM_COL32(0, 0, 0, 255));
        w->DrawList->AddRect(ImVec2(a.x + 1, a.y + 1), ImVec2(z.x - 1, z.y - 1), gold, 0, 0, std::max(1.f, c * .16f));
        w->DrawList->AddRectFilled(ImVec2(corner.x - c * .14f, corner.y - c * .14f),
                                   ImVec2(corner.x + c * .14f, corner.y + c * .14f), gold);
    }
    w->DrawList->PopClipRect();
}
// The corner grip that sizes the menu (mouse_drag): three short lines across the bottom right corner
float grip_size() { return ImGui::GetFontSize() * 1.3f; }
void draw_grip(ImGuiWindow *w, const Theme &look) {
    ImVec2 corner(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y);
    float g = grip_size(), inset = look.bar ? g * .35f : g * .2f;
    bool lit =
        s.dragging == 2 || ImRect(ImVec2(corner.x - g, corner.y - g), corner).Contains(ImGui::GetIO().MousePos);
    w->DrawList->PushClipRectFullScreen();
    for (int i = 1; i <= 3; i++) {
        float d = g * .22f * i;
        w->DrawList->AddLine(ImVec2(corner.x - inset - d, corner.y - inset),
                             ImVec2(corner.x - inset, corner.y - inset - d), lit ? look.accent : look.text_off, 1.5f);
    }
    w->DrawList->PopClipRect();
}
// Touch mode's pinned footer: a large Back button in every view (on the main view Back closes the menu, as the
// controller guide did; in a subview it goes back; with a dropdown open it closes that), and Save on the main view
// and in Runtime Mods while there are changes. Both are mouse items only (not in the controller / keyboard focus order); the
// overlay's touch input turns taps into mouse clicks.
void draw_touch_footer(ImGuiWindow *window, float height, float top, bool *open) {
    ImDrawList *draw = window->DrawList;
    // (the buttons are pinned over the panel's bottom, not content that sizes the auto-fitting window: the Dummy
    // after the rows reserves their room)
    ImVec2 content_max = window->DC.CursorMaxPos;
    const Theme &look = theme();
    const ImGuiStyle &style = ImGui::GetStyle();
    float f = ImGui::GetFontSize(), pad = style.WindowPadding.x;
    ImVec2 inner_min = window->InnerRect.Min, inner_max = window->InnerRect.Max;
    draw->AddRectFilled(ImVec2(inner_min.x, top - style.ItemSpacing.y), ImVec2(inner_max.x, top + height),
                        ImGui::GetColorU32(ImGuiCol_WindowBg) | IM_COL32_A_MASK);
    draw->AddLine(ImVec2(inner_min.x + pad, top), ImVec2(inner_max.x - pad, top), look.divider);
    bool version = s.view == View::Main && s.page == VERSION_PAGE;
    float line = version ? f * 1.3f : 0.f;
    if (version) {
        float vw = ImGui::CalcTextSize(MHGU_VERSION).x;
        draw->AddText(ImVec2(inner_max.x - pad - vw, top + f * .15f), look.text_dim, MHGU_VERSION);
    }
    float bh = f * 2.8f;
    float by = top + line + (height - line - bh) * .5f;
    // (the bottom right corner's grip stays clear of Save: the menu can still be sized from it)
    float left = inner_min.x + pad, right = inner_max.x - std::max(pad, grip_size());
    float gap = std::max(f * .5f, 8.f);
    float avail = std::max(f * 4.f, right - left);
    bool can_save = can_save_here();
    bool save_on = can_save && dirty();
    float bw = can_save ? (avail - gap) * .5f : avail;
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, look.rounding);
    ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, vec(look.text));
    ImGui::PushStyleColor(ImGuiCol_Button, vec(look.row_hover));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, vec(look.row_focus));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, vec(look.accent));
    ImGui::SetCursorScreenPos(ImVec2(left, by));
    bool back = ImGui::Button((std::string(tr("Back")) + "###touch.back").c_str(), ImVec2(bw, bh));
    s.pointing = s.pointing || ImGui::IsItemHovered() || ImGui::IsItemActive();
    ImGui::PopStyleColor(3);
    bool save_clicked = false;
    if (can_save) {
        ImU32 save_bg = (look.accent & ~IM_COL32_A_MASK) | (55u << IM_COL32_A_SHIFT);
        ImU32 save_hover = (look.accent & ~IM_COL32_A_MASK) | (95u << IM_COL32_A_SHIFT);
        ImU32 save_active = (look.accent & ~IM_COL32_A_MASK) | (135u << IM_COL32_A_SHIFT);
        ImGui::PushStyleColor(ImGuiCol_Button, vec(save_on ? save_bg : look.row));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, vec(save_on ? save_hover : look.row));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, vec(save_on ? save_active : look.row));
        ImGui::SetCursorScreenPos(ImVec2(left + bw + gap, by));
        ImGui::BeginDisabled(!save_on);
        save_clicked = ImGui::Button((std::string(tr("Save")) + "###touch.save").c_str(), ImVec2(bw, bh));
        ImGui::EndDisabled();
        if (save_on)
            s.pointing = s.pointing || ImGui::IsItemHovered() || ImGui::IsItemActive();
        ImGui::PopStyleColor(3);
    }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
    ImGui::PopItemFlag();
    if (back) {  // (closes a dropdown, goes back from a subview, or leaves the main panel)
        if (s.dropdown_click)  // (the press already closed a dropdown: this click only did that)
            s.dropdown_click = false;
        else
            ask_back(open);
    }
    else if (save_clicked && save_on && save() && !screens_asking() && s.view == View::Main)
        focus("reset");
    window->DC.CursorMaxPos = content_max;
}
// The mouse on the menu, before it is drawn: a press on its top part (the tabs, or a dialog's title) and a drag moves
// it, one on the grip at its bottom right corner sizes it. Either one detaches it (Menu Options: Attach menu puts it back).
// The drawing in a window of its own: beside the list when the screen is wide enough (as tall as the list, or as its own
// content), over the list when it is not (fixed_h: a short window, the list below it)
void draw_bind_window(ImVec2 pos, float width, float min_h, float fixed_h, float scale, float margin, const Theme &look) {
    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    if (fixed_h > 0)
        ImGui::SetNextWindowSize(ImVec2(width, fixed_h), ImGuiCond_Always);
    else
        ImGui::SetNextWindowSizeConstraints(ImVec2(width, std::min(min_h, vp->WorkSize.y - 2 * margin)),
                                            ImVec2(width, std::max(min_h, vp->WorkSize.y - 2 * margin)));
    ImGui::Begin("Settings##bind", nullptr,
                 (fixed_h > 0 ? ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_AlwaysAutoResize) | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoNavFocus |
                     ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::SetWindowFontScale(scale);
    float fs = ImGui::GetFontSize();
    if (fixed_h > 0)
        draw_bind_view(ImGui::GetContentRegionAvail().x, fixed_h - fs * 9.f, false);
    else
        draw_bind_view(ImGui::GetContentRegionAvail().x, vp->WorkSize.y - 2 * margin - fs * 14.f, true);
    g_bv_pointing |= ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);  // (a click anywhere in this window is not a mouse button chosen)
    draw_frame(ImGui::GetCurrentWindow(), look);
    ImGui::End();
}
void mouse_drag(ImGuiViewport *vp, float width) {
    ImGuiIO &io = ImGui::GetIO();
    auto *w = ImGui::FindWindowByName("Settings##main");
    if (!w || s.view == View::Move)
        return;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !s.dropdown.open) {
        float g = grip_size();
        ImVec2 corner(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y);
        s.dragged = false;
        bool grip = ImRect(ImVec2(corner.x - g, corner.y - g), corner).Contains(io.MousePos);
        float header = s.header_bottom - (s.view != View::Main ? w->Scroll.y : 0.f);
        bool top = ImRect(w->Pos, ImVec2(corner.x, w->Pos.y + header)).Contains(io.MousePos);
        s.dragging = grip ? 2 : top ? 1 : 0;
        s.drag_mouse = io.MousePos;
        s.drag_from = s.dragging == 2 ? w->Size : w->Pos;
    }
    if (!s.dragging)
        return;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        s.dragging = 0;
        return;
    }
    ImVec2 d(io.MousePos.x - s.drag_mouse.x, io.MousePos.y - s.drag_mouse.y);
    if (!s.dragged && d.x * d.x + d.y * d.y < io.MouseDragThreshold * io.MouseDragThreshold)
        return;
    s.dragged = true;
    if (!s.floating) {
        s.floating = true;
        s.move_position = w->Pos;
    }
    if (s.dragging == 2) {
        s.custom_size = ImVec2(s.drag_from.x + d.x, s.drag_from.y + d.y);
        s.move_position = w->Pos;
    } else {
        float h = w->Size.y;
        s.move_position.x = std::clamp(s.drag_from.x + d.x, vp->WorkPos.x - width * .5f,
                                       vp->WorkPos.x + vp->WorkSize.x - width * .5f);
        s.move_position.y = std::clamp(s.drag_from.y + d.y, vp->WorkPos.y,
                                       vp->WorkPos.y + std::max(0.f, vp->WorkSize.y - h * .25f));
    }
    s.position_override = true;
}
} // namespace
void settings_panel_request_close() { request_exit.store(true); }
void settings_panel_request_back() { request_back.store(true); }
bool settings_panel_mod_grip(float x, float y) {
    std::lock_guard<std::mutex> lock(mod_grip_lock);
    return mod_grips.Contains(ImVec2(x, y));
}
void settings_panel_touch_scroll(float dy) {
    if (!std::isfinite(dy) || dy == 0.f || touch_edit_active())  // (the layout editor owns the fingers while it runs)
        return;
    float current = touch_scroll_delta.load(std::memory_order_relaxed);
    while (!touch_scroll_delta.compare_exchange_weak(
        current, std::clamp(current + dy, -100000.f, 100000.f), std::memory_order_relaxed))
        ;
}
bool settings_panel_take_forge() {
    bool was = forge_requested;
    forge_requested = false;
    return was;
}
bool settings_panel_dirty() { return is_dirty.load(); }
int settings_panel_theme() { return s.editing ? s.draft.menu_theme : config_editable().menu_theme; }
int settings_panel_language() { return s.editing ? s.draft.language : config_editable().language; }
SettingsCounters settings_panel_counters() {
    return {s.draft.show_fps != 0, s.draft.show_battery, s.draft.show_temperature, s.draft.show_power};
}
int settings_panel_forge_scale() { return s.editing ? s.draft.forge_scale : config_editable().forge_scale; }

bool settings_panel_confirming() { return is_confirming.load() || request_exit.load(); }
bool settings_panel_key(int scancode) {
    if (!is_capturing.load())
        return false;
    if (capture_chord.load()) capture_chord_push(scancode);
    else captured_key = scancode;
    return true;
}
bool settings_panel_mouse(int button) {
    if (!capture_mouse.load() || button < 1 || button > SDL_BUTTON_X2 ||
        (button == SDL_BUTTON_LEFT && capture_pointing.load()))
        return false;
    if (capture_chord.load()) capture_chord_push(KEY_MOUSE + button);
    else captured_key = KEY_MOUSE + button;
    return true;
}
bool settings_panel_pad_capture() { return capture_pad.load(); }
bool settings_panel_controller_capture() { return capture_controller.load(); }
void settings_panel_controller(const char *value) {
    if (!capture_controller.load())
        return;
    SDL_LockSpinlock(&picked_lock);
    SDL_strlcpy(picked_value, value, sizeof picked_value);
    SDL_UnlockSpinlock(&picked_lock);
    picked = true;
}
void settings_panel_pad(int code) {
    if (!capture_pad.load()) return;
    if (capture_chord.load()) capture_chord_push(code);
    else captured_key = code;
}
bool settings_panel_wheel(int notches) {
    if (!capture_wheel.load() || !notches)
        return false;
    if (capture_chord.load()) capture_chord_push(notches > 0 ? KEY_WHEEL_UP : KEY_WHEEL_DOWN);
    else captured_key = notches > 0 ? KEY_WHEEL_UP : KEY_WHEEL_DOWN;
    return true;
}
// Ownership has to precede NewFrame: native cancel/windowing runs there.
void settings_panel_before_frame(bool open) {
    if (!open && voice_test_on()) voice_test(false);  // (the mic test: only while the menu shows it)
    if (!open && !request_exit.load())
        return;
#ifdef MHGU_CLOUD_PC
    // ImGui navigates the Cloud panel. Only reserve Cancel for its own back stack.
    if (cloud_visible()) {
        ImGui::SetKeyOwner(ImGuiKey_GamepadFaceRight, 0x6d686775, ImGuiInputFlags_LockThisFrame);
        ImGui::SetKeyOwner(ImGuiKey_Escape, 0x6d686775, ImGuiInputFlags_LockThisFrame);
        return;
    }
#endif
    const ImGuiKey keys[] = {ImGuiKey_GamepadFaceRight,
                             ImGuiKey_GamepadFaceLeft,
                             ImGuiKey_GamepadFaceUp,
                             ImGuiKey_GamepadL1,
                             ImGuiKey_GamepadR1,
                             ImGuiKey_GamepadDpadUp,
                             ImGuiKey_GamepadDpadDown,
                             ImGuiKey_GamepadDpadLeft,
                             ImGuiKey_GamepadDpadRight,
                             ImGuiKey_GamepadLStickUp,
                             ImGuiKey_GamepadLStickDown,
                             ImGuiKey_GamepadLStickLeft,
                             ImGuiKey_GamepadLStickRight,
                             ImGuiKey_Escape,
                             ImGuiKey_UpArrow,
                             ImGuiKey_DownArrow,
                             ImGuiKey_LeftArrow,
                             ImGuiKey_RightArrow,
                             ImGuiKey_Tab,
                             ImGuiKey_Home,
                             ImGuiKey_End};
    for (ImGuiKey key : keys)
        ImGui::SetKeyOwner(key, 0x6d686775, ImGuiInputFlags_LockThisFrame);
    if (s.view == View::Keyboard && (s.keyboard.editor == Editor::Keys || s.keyboard.editor == Editor::Paste)) {
        ImGui::SetKeyOwner(ImGuiKey_Enter, 0x6d686775, ImGuiInputFlags_LockThisFrame);
        ImGui::SetKeyOwner(ImGuiKey_Space, 0x6d686775, ImGuiInputFlags_LockThisFrame);
    }
}
void settings_panel(bool *open) {
#ifdef MHGU_DUAL_SCREEN
    screens_tick(*open);
#endif
    if (!*open) {
#ifdef MHGU_CLOUD_PC
        cloud_hide();
#endif
        if (s.editing)
            publish_mod_grips({});
        s.dragged_mod.clear();
        s.editing = false;
        is_dirty = false;
        is_confirming = false;
        is_capturing = false;
        capture_mouse = false;
        capture_pad = false;
        touch_scroll_delta.store(0.f, std::memory_order_relaxed);
        s.touch_scroll_end = 0;
        return;
    }
    if (!s.editing) {
        act_get_profile(&acts().saved);
        acts().draft = acts().saved;
        acts().capture = -1;
        acts().capture_row = -1;
        s.capture_combo = -1;
        acts().tab = 0;
        acts().dev = acts().saved.scheme == ACT_SCHEME_KBM ? 1 : acts().saved.scheme == ACT_SCHEME_PAD ? 0 : host_input_last_device();
        acts().weapon = 0;
        acts().layout = act_layout(&acts().saved);
        s.draft = s.saved = config_editable();
        s.editing = true;
        s.view = View::Main;
        s.origins.clear();
        s.focus.clear();
        s.focus_request = true;
        s.error.clear();
        s.saved_notice = false;
        s.floating = false;
        s.advanced = false;
        s.dropdown.open = false;
        s.help_row.clear();
        quest_keys();
        load_mods();
        cheats_rescan();  // (files added, edited or removed since the last time count from now)
        load_cheats();
        touch_scroll_delta.store(0.f, std::memory_order_relaxed);
        s.touch_scroll_end = 0;
    }
    follow_cheats();  // (Reload mods read the cheats folder again: the tab follows by file and name)
#ifdef MHGU_CLOUD_PC
    if (cloud_visible()) {
        cloud_draw(request_back.exchange(false) || pressed(ImGuiKey_GamepadFaceRight) || pressed(ImGuiKey_Escape));
        s.focus_request = true;
        return;
    }
#endif
    if (request_exit.exchange(false) && s.view != View::Exit)
        push(View::Exit, "dialog.cancel");
    Config before = s.draft;
    ImGuiViewport *vp = ImGui::GetMainViewport();
    float scale = s.draft.menu_scale / 100.f;
    float base = ImGui::GetFontSize();
    const bool phone = phone_ui();
    float margin = std::min(16.f, vp->WorkSize.x * .025f);
    float width = std::min(vp->WorkSize.x - 2 * margin, base * scale * 56);
    if (phone) {
        // Size only this panel in display pixels. Keep room for the tabs, footer and list at large menu scales.
        margin = std::min(vp->WorkSize.x, vp->WorkSize.y) * .025f;
        width = vp->WorkSize.x * .92f;  // leave space for landscape camera cutouts
        float height = vp->WorkSize.y - 2 * margin;
        scale = std::min({height * scale / 30.f, height / 23.f, width / 25.f}) / base;
    }
    bool sized = s.custom_size.x > 0;
    // the drawing of the controller or the keyboard: above the list in the same window, or beside it in a window of its own
    bool bv_view = s.view == View::Actions || (s.view == View::KeyCapture && (acts().capture >= 0 || s.capture_from_actions));
    int bv_mode = 0;  // 0 none, 1 in the window, 2 beside it, 3 over it (a short window, the list below)
    float bv_gap = std::max(6.f, base * scale * .6f), bv_width = 0, bv_stack = 0;
    if (bv_view) {
        float least = base * scale * 30, list_min = base * scale * 40, want = base * scale * 72;
        float whole = vp->WorkSize.x - 2 * margin;
        if (!sized && !s.floating && whole >= list_min + bv_gap + least)  // (the list a little narrower: the drawing is the wider of the two)
            width = std::clamp(whole - bv_gap - want, list_min, width);
        float list = sized ? s.custom_size.x : width;
        float room = whole - list - bv_gap;
        if (s.floating)
            room = vp->WorkPos.x + vp->WorkSize.x - margin - (s.move_position.x + list) - bv_gap;
        bv_mode = room >= least ? 2 : 1;
        bv_width = std::min(room, base * scale * 120);
        if (bv_mode == 1 && !sized && !s.floating && vp->WorkSize.y >= base * scale * 50)
            bv_mode = 3, bv_stack = std::min(vp->WorkSize.y * .48f, base * scale * 34);
    }
    if (sized) {
        ImVec2 least(std::min(base * scale * 26, vp->WorkSize.x), std::min(base * scale * 14, vp->WorkSize.y));
        s.custom_size.x = std::clamp(s.custom_size.x, least.x, vp->WorkSize.x);
        s.custom_size.y = std::clamp(s.custom_size.y, least.y, vp->WorkSize.y);
        width = s.custom_size.x;
        ImGui::SetNextWindowSize(s.custom_size, ImGuiCond_Always);
    } else {
        float height = vp->WorkSize.y - 2 * margin - (bv_mode == 3 ? bv_stack + bv_gap : 0);
        ImGui::SetNextWindowSizeConstraints(ImVec2(width, phone ? height : 0), ImVec2(width, height));
    }
    mouse_drag(vp, width);
    if (s.view == View::Move) {
        float x =
            (direction(ImGuiKey_RightArrow, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight) ? 1 : 0) -
            (direction(ImGuiKey_LeftArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft) ? 1 : 0);
        float y =
            (direction(ImGuiKey_DownArrow, ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown) ? 1 : 0) -
            (direction(ImGuiKey_UpArrow, ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp) ? 1 : 0);
        auto *w = ImGui::FindWindowByName("Settings##main");
        float h = w ? w->Size.y : 200;
        s.move_position.x = std::clamp(s.move_position.x + x * 16, vp->WorkPos.x,
                                       vp->WorkPos.x + std::max(0.f, vp->WorkSize.x - width));
        s.move_position.y = std::clamp(s.move_position.y + y * 16, vp->WorkPos.y,
                                       vp->WorkPos.y + std::max(0.f, vp->WorkSize.y - h));
        s.position_override = true;
    }
    if (s.position_override && s.floating) {
        ImGui::SetNextWindowPos(s.move_position, ImGuiCond_Always);
        s.position_override = false;
    }
    if (!s.floating) {
        float pair = width + (bv_mode == 2 ? bv_gap + bv_width : 0);
        ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + (vp->WorkSize.x - pair) * .5f, vp->WorkPos.y + margin + (bv_mode == 3 ? bv_stack + bv_gap : 0)), ImGuiCond_Always);
    }
    const Theme &look = theme();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, vec(look.panel));
    ImGui::PushStyleColor(ImGuiCol_Text, vec(look.text));
    ImGui::PushStyleColor(ImGuiCol_Border, vec(look.edge));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,
                        look.bar ? 12.f : look.game ? 0.f : ImGui::GetStyle().WindowRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,
                        look.bar ? 1.5f : look.game ? 2.f : ImGui::GetStyle().WindowBorderSize);
    ImGui::Begin("Settings##main", nullptr,
                 (sized ? 0 : ImGuiWindowFlags_AlwaysAutoResize) | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize);
    ImGui::SetWindowFontScale(scale);
    if (s.restore_scroll) {
        ImGui::SetScrollY(s.scroll);
        s.restore_scroll = false;
    }
    // A finger drag scrolls the open dropdown or the list behind it, never both. A drag past
    // the end asks for the end again on the next frames until the list reaches it: the content's scroll height
    // (the scrollbar, wrapped text) is only known after this frame.
    float touch_dy = touch_scroll_delta.exchange(0.f, std::memory_order_relaxed);
    {
        bool can_scroll = !s.dropdown.open;  // (every view's list: the main tab, Keybinds, Game actions, Mods, Cheats, ...)
        if (touch_dy != 0.f) {
            s.focus_scroll_frames = 0;
            s.touch_scroll_end = 0;
            if (can_scroll) {
                float max_y = ImGui::GetScrollMaxY(), target = ImGui::GetScrollY() + touch_dy;
                if (max_y > 0.f)
                    ImGui::SetScrollY(ImGui::GetCurrentWindow(), std::clamp(target, 0.f, max_y));
                if (target > max_y + .5f)
                    s.touch_scroll_end = 1;
                else if (target < -.5f)
                    s.touch_scroll_end = -1;
            }
        } else if (s.touch_scroll_end && can_scroll) {
            float max_y = ImGui::GetScrollMaxY(), y = ImGui::GetScrollY();
            if (s.touch_scroll_end > 0) {
                if (y < max_y - .5f)
                    ImGui::SetScrollY(ImGui::GetCurrentWindow(), max_y);
                else
                    s.touch_scroll_end = 0;
            } else {
                if (y > .5f)
                    ImGui::SetScrollY(ImGui::GetCurrentWindow(), 0.f);
                else
                    s.touch_scroll_end = 0;
            }
        } else {
            s.touch_scroll_end = 0;
        }
    }
    if (request_back.exchange(false) || pressed(ImGuiKey_GamepadFaceRight) || pressed(ImGuiKey_Escape))
        ask_back(open);
    if (s.view == View::Actions && !s.dropdown.open) {  // (what the list and the drawing show)
        if (pressed(ImGuiKey_GamepadR1))
            tab_step(1);
        if (pressed(ImGuiKey_GamepadL1))
            tab_step(-1);
    }
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        s.dropdown_click = s.dropdown.open && !s.dropdown.hovered;
        if (s.dropdown_click)
            close_dropdown();  // (a click elsewhere: on a row, it acts as it does with no dropdown open)
    }
    bool touch = touch_ui();
    bool pinned_guides = can_save_here() || s.view == View::RmMods;
    bool pinned_footer = pinned_guides || touch;  // (touch: Back and Save stay pinned in every view)
    bool clipped_body = false;
#ifdef MHGU_OHOS
    float ohos_nav_left = 0.f;  // right edge of the vertical tab column: where the rows begin
#endif
    auto *window = ImGui::GetCurrentWindow();
    float spacing = ImGui::GetStyle().ItemSpacing.y;
    GuideLayout guides = {};
    if (pinned_guides && !touch)
        guides = guide_layout(ImGui::GetContentRegionAvail().x);
    float footer_h = pinned_footer ? (touch ? touch_footer_height() : guides.height) : 0.f;
    // pinned above the guides: the help of the row focused or pointed at, with room for the longest of the tab
    // (capped to a share of the room left above the footer: on a small window at a large scale, or with a long
    // translation, the tallest help of a tab could otherwise leave no room for the rows at all. The help is clipped
    // to its area below; this keeps the list and its pinned footer usable.)
    float help_room = std::max(0.f, window->InnerClipRect.GetHeight() - footer_h - spacing * 3.f);
    float help_cap = help_room * (phone ? .22f : .45f);
    float help_area = pinned_guides && s.help_height > 0 ? std::min(s.help_height, help_cap) + spacing * 2 : 0;
    s.guide_height = pinned_footer ? footer_h + help_area : 0;
    float guide_top =
        std::max(window->Pos.y + window->Size.y - ImGui::GetStyle().WindowPadding.y - footer_h,
                 window->InnerClipRect.Min.y);
    float help_top = std::max(guide_top - help_area, window->InnerClipRect.Min.y);
    if (pinned_footer)
        ImGui::PushClipRect(
            window->InnerClipRect.Min,
            ImVec2(window->InnerClipRect.Max.x, std::max(window->InnerClipRect.Min.y, help_top - spacing)), true);
    // Save from a tab or an editable mod subview: the top face button, or Ctrl+S.
    if (can_save_here() && !s.dropdown.open && s.dragged_mod.empty() &&
        (pressed(ImGuiKey_GamepadFaceUp) || (ImGui::GetIO().KeyCtrl && pressed(ImGuiKey_S))) && dirty())
        s.command = Command::Save;
    if (s.view == View::Main) {
        if (pressed(ImGuiKey_GamepadR1))
            first_page((s.page + 1) % PAGES);
        if (pressed(ImGuiKey_GamepadL1))
            first_page((s.page + PAGES - 1) % PAGES);
        const char *pages[] = {"Display", "Graphics & Audio", "Controls", "Network", "Friends", "Misc", "Mods", "Cheats",
                               "Menu Options", "Touch"
#ifdef __ANDROID__
                               , "Android"
#elif defined(MHGU_OHOS)
                               , "HMOS"
#endif
        };
        float avail = ImGui::GetContentRegionAvail().x;
        float fw = ImGui::GetFontSize();
        ImVec2 scrolling_start = ImGui::GetCursorScreenPos();
        ImVec2 tabs_start(scrolling_start.x, window->Pos.y + ImGui::GetStyle().WindowPadding.y);
        ImGui::SetCursorScreenPos(tabs_start);
        float gutter = phone ? 0.f : fw * 2.1f;
        float tabs_width = avail - gutter * 2;
        int columns = tabs_width / fw < (phone ? 58 : 50) ? (PAGES + 1) / 2 : PAGES;
        float tabw = (tabs_width - ImGui::GetStyle().ItemSpacing.x * (columns - 1)) / columns;
        float tabh = touch ? std::ceil(fw * 3.f) : fw * (columns == PAGES ? 2.7f : 2.1f);
        int lines = (PAGES + columns - 1) / columns;
        float header_height = tabh * lines + ImGui::GetStyle().ItemSpacing.y * (lines - 1);
        auto *header = ImGui::GetWindowDrawList();
        {  // (over the rows scrolled under the tabs; inside the border, with the window's rounded top corners - the
           // right one left to the window where the scrollbar is)
            float border = window->WindowBorderSize;
            bool scrollbar = window->ScrollbarY;
            header->AddRectFilled(
                ImVec2(window->Pos.x + border, window->Pos.y + border),
                ImVec2(scrollbar ? window->InnerRect.Max.x : window->Pos.x + window->Size.x - border,
                       tabs_start.y + header_height + ImGui::GetStyle().ItemSpacing.y),
                look.game ? look.header : ImGui::GetColorU32(ImGuiCol_WindowBg) | IM_COL32_A_MASK, std::max(0.f, window->WindowRounding - border),
                scrollbar ? ImDrawFlags_RoundCornersTopLeft : ImDrawFlags_RoundCornersTop);
        }
        if (!phone) {
            SettingsIcons::draw(header, ImVec2(tabs_start.x, tabs_start.y + (header_height - fw) * .5f), fw,
                                s.draft.button_icons, SettingsIcons::Left, 0);
            SettingsIcons::draw(
                header, ImVec2(tabs_start.x + avail - fw * 1.5f, tabs_start.y + (header_height - fw) * .5f), fw,
                s.draft.button_icons, SettingsIcons::Right, 0);
        }
        for (int i = 0; i < PAGES; i++) {
            if (i % columns)
                ImGui::SameLine();
            else
                ImGui::SetCursorPosX(tabs_start.x - ImGui::GetWindowPos().x + gutter);
            ImGui::PushID(i);
            ImVec2 p = ImGui::GetCursorScreenPos();
            bool active = s.page == i;
            ImGui::PushStyleColor(ImGuiCol_Button, vec(active ? look.tab_active : look.tab));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, vec(look.row_hover));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, look.rounding);
            ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
            if (ImGui::Button("###tab", ImVec2(tabw, tabh)) && !s.dragged)
                first_page(i);
            ImGui::PopItemFlag();
            ImGui::PopStyleVar();
            const char *name = tr(pages[i]);
            float room = tabw - fw * .5f, size = fw;
            float word = ImGui::CalcTextSize(name).x;
            if (!strchr(name, ' ') && word > room) size = fw * room / word;
            auto label = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, room, name);
            bool named = look.bar || look.game;
            float indent = named ? (tabw - label.x) * .5f : fw * .25f;
            ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), size,
                                                ImVec2(p.x + indent, p.y + (tabh - label.y) * .5f),
                                                named ? (active ? look.accent_bright : look.text_dim) : look.text,
                                                name, nullptr, room);
            float inset = named ? tabw * .18f : 0;
            if (active)
                ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x + inset, p.y + tabh - 3),
                                                          ImVec2(p.x + tabw - inset, p.y + tabh), look.accent,
                                                          named && !look.game ? 2.f : 0.f);
            ImGui::PopStyleColor(2);
            ImGui::PopID();
        }
        if (look.bar) {  // (Gold: a rule under the tabs, gold at the sides and fading out in the middle)
            float y = tabs_start.y + header_height + ImGui::GetStyle().ItemSpacing.y * .5f;
            float mid = (window->InnerRect.Min.x + window->InnerRect.Max.x) * .5f;
            ImU32 clear = look.accent & ~IM_COL32_A_MASK;
            header->AddRectFilledMultiColor(ImVec2(tabs_start.x, y), ImVec2(mid, y + 2), look.accent, clear, clear,
                                            look.accent);
            header->AddRectFilledMultiColor(ImVec2(mid, y), ImVec2(tabs_start.x + avail, y + 2), clear, look.accent,
                                            look.accent, clear);
        }
        ImGui::SetCursorScreenPos(
            ImVec2(scrolling_start.x, scrolling_start.y + header_height + ImGui::GetStyle().ItemSpacing.y));
        float body_top = tabs_start.y + header_height + ImGui::GetStyle().ItemSpacing.y;
        s.header_bottom = body_top - window->Pos.y;
        ImGui::PushClipRect(ImVec2(window->ClipRect.Min.x, std::min(body_top, window->ClipRect.Max.y)),
                            window->ClipRect.Max, true);
        clipped_body = true;
    } else {
        std::string title = s.view == View::ForgeMods ? "Forge-Mod"
                            : s.view == View::RmList ? "Runtime-Mod"
                            : s.view == View::RmSettings ? s.rm_title
                            : s.view == View::Keyboard ? s.keyboard.title
                            : s.view == View::KeyCapture && s.capture_combo >= 0
                                ? (s.capture_combo_dev == 0
                                       ? fmt("Press a controller button for Combo %d (Esc or wait: cancel)", s.capture_combo + 1)
                                       : fmt("Press a key for Combo %d (Esc: cancel)", s.capture_combo + 1))
                            : s.view == View::KeyCapture && acts().capture >= 0
                                ? fmt(acts().dev == 0
                                          ? "Press the controller buttons for: %s (hold them together, release to set; Esc or wait: cancel)"
                                          : "Press the keys or mouse buttons for: %s (hold them together, release to set; Esc: cancel)",
                                      tr(acts().capture_row >= 0 ? act_row(acts().capture_row)->label : act_label(acts().capture)))
                            : s.view == View::Actions ? fmt("Game actions: %s", scheme_name(acts().dev))
                            : s.view == View::Changelog ? fmt("What's new in %s", MHGU_VERSION)
                            : s.view == View::KeyCapture && s.capture_bind >= 0
                                ? fmt("Press a key or mouse button for %s (Esc: cancel)", tr(bind_titles[s.capture_bind]))
                                : tr(s.view == View::Exit         ? "Exit game?"
                                     : s.view == View::Restart    ? "Restart game?"
                                     : s.view == View::Reset      ? "Reset this tab?"
                                     : s.view == View::KeepScreens
                                         ? "Keep the screens like this? If nothing is chosen, they switch back by themselves."
                                     : s.view == View::Move       ? "Move menu"
                                     : s.view == View::Conflicts  ? "Mod conflicts"
                                     : s.view == View::RmMods     ? "Runtime Mods"
                                     : s.view == View::OfflineFriends ? "Offline friends"
                                     : s.view == View::PadPick ? "Press a button on the controller this window should use (Esc: cancel)"
                                     : s.view == View::Keybinds   ? "Keybinds"
                                     : s.view == View::KeyCapture && s.capture_bind == CAPTURE_PAUSE
                                         ? "Press the key for Pause/Suspend (Esc: cancel)"
                                     : s.view == View::KeyCapture && s.capture_bind == CAPTURE_FORGE
                                         ? "Press the key for the Forge menu (Esc: cancel)"
                                     : s.view == View::KeyCapture && s.capture_bind == CAPTURE_TALK
                                         ? "Press the key for push to talk (Esc: cancel)"
                                     : s.view == View::KeyCapture ? "Press the key for chat (Esc: cancel)"
                                                                  : "Unsaved changes");
        ImGui::TextWrapped("%s", title.c_str());
    }
    if (s.view == View::Changelog)  // (the room under the title the window has, less the Back row's)
        changelog_box(vp->WorkSize.y - 2 * margin - ImGui::GetCursorPosY() - ImGui::GetFontSize() * 4);
    if (s.view == View::Keyboard && s.keyboard.editor == Editor::ComboButtons) {
        ImGui::TextWrapped("%s", s.keyboard.buffer.empty() ? tr("None") : s.keyboard.buffer.c_str());
    } else if (s.view == View::Keyboard && s.keyboard.editor == Editor::ComboName) {
        // InputText requests the phone IME through overlay_wants_text() and textinput_update().
        char name[TOUCH_COMBO_NAME];
        SDL_strlcpy(name, s.keyboard.buffer.c_str(), sizeof name);
        float padding = ImGui::GetFontSize() * .6f;
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padding, padding));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, vec(look.row_hover));
        ImGui::SetNextItemWidth(-FLT_MIN);
        bool enter = ImGui::InputText("##combo-name", name, sizeof name, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        if (s.keyboard.buffer != name) {
            s.keyboard.buffer = name;
            s.error.clear();
        }
        if (enter)
            accept_keyboard();
    } else if (s.view == View::Keyboard) {
        ImGuiIO &io = ImGui::GetIO();
        for (ImWchar ch : io.InputQueueCharacters) {
            char utf8[5];
            int n = ImTextCharToUtf8(utf8, ch);
            utf8[n] = 0;
            insert(utf8);
        }
        if (pressed(ImGuiKey_Backspace, true))
            erase_previous();
        if (io.KeyCtrl && pressed(ImGuiKey_V))
            paste_clipboard();
        if (io.KeyCtrl && pressed(ImGuiKey_A))
            s.keyboard.select_all = true;
        if (pressed(ImGuiKey_Delete, true) && s.keyboard.select_all)
            erase_previous();
        else if (pressed(ImGuiKey_Delete, true) && s.keyboard.cursor < s.keyboard.buffer.size()) {
            size_t n = s.keyboard.cursor + 1;
            while (n < s.keyboard.buffer.size() && ((unsigned char)s.keyboard.buffer[n] & 0xc0) == 0x80)
                ++n;
            s.keyboard.buffer.erase(s.keyboard.cursor, n - s.keyboard.cursor);
        }
        if (pressed(ImGuiKey_GamepadL1, true) && s.keyboard.cursor) {
            --s.keyboard.cursor;
            while (s.keyboard.cursor && ((unsigned char)s.keyboard.buffer[s.keyboard.cursor] & 0xc0) == 0x80)
                --s.keyboard.cursor;
        }
        if (pressed(ImGuiKey_GamepadR1, true) && s.keyboard.cursor < s.keyboard.buffer.size()) {
            ++s.keyboard.cursor;
            while (s.keyboard.cursor < s.keyboard.buffer.size() &&
                   ((unsigned char)s.keyboard.buffer[s.keyboard.cursor] & 0xc0) == 0x80)
                ++s.keyboard.cursor;
        }
        if (pressed(ImGuiKey_Enter))
            accept_keyboard();
        if (s.view == View::Keyboard) {
            auto text = s.keyboard.buffer;
            text.insert(s.keyboard.cursor, "|");
            ImGui::TextWrapped("%s", text.c_str());
        }
    }
    g_bv_pointing = false;
    if (bv_mode == 1)
        draw_bind_view(ImGui::GetContentRegionAvail().x, std::max(base * scale * 18, (vp->WorkSize.y - 2 * margin) * .5f), false);
    auto rows = rows_for_view(open);
    if (bv_view && s.view == View::Actions) {  // (the help of the row moved to, or pointed at, for under the drawing)
        static std::string last_focus, help_row;
        if (s.focus != last_focus)
            last_focus = help_row = s.focus;
        ImVec2 moved = ImGui::GetIO().MouseDelta;
        if ((moved.x || moved.y) && !s.hovered.empty())
            help_row = s.hovered;
        g_bv_help.clear();
        for (const Row &r : rows)
            if (r.id == help_row)
                g_bv_help = help_text(r);
    }
    std::vector<Row> options;  // (a dropdown open: the controller moves in it)
    if (s.dropdown.open)
        options = dropdown_rows();
    if (s.view == View::Move)
        focus("move.accept");
    else
        navigate(s.dropdown.open ? options : rows, s.dropdown.open);
    draw_rows(rows);
    float help_wrap = window->InnerRect.GetWidth() - 2 * ImGui::GetStyle().WindowPadding.x;
    std::string help;
    if (pinned_guides) {  // (the row moved to, or the one the mouse moved onto)
        static std::string last_focus;
        if (s.focus != last_focus)
            last_focus = s.help_row = s.focus;
        ImVec2 moved = ImGui::GetIO().MouseDelta;
        if ((moved.x || moved.y) && !s.hovered.empty())
            s.help_row = s.hovered;
        const std::string &id = s.dropdown.open ? s.dropdown.row : s.help_row;
        float tallest = 0;
        for (const auto &r : rows) {
            std::string text = help_text(r);
            if (!text.empty())
                tallest = std::max(tallest, ImGui::CalcTextSize(text.c_str(), nullptr, false, help_wrap).y);
            if (r.id == id)
                help = text;
        }
        s.help_height = tallest;
    } else
        s.help_height = 0;
    if (s.command != Command::None) {
        auto cmd = s.command;
        s.command = Command::None;
        if (cmd == Command::Save && save() && !screens_asking() && s.view == View::Main)
            focus("reset");
    }
    if (!equal(before, s.draft) && dirty())
        s.saved_notice = false;
    {  // (the folder Save folder's or Game files folder's picker chose: the picker ran on the window's thread)
        char folder[sizeof s.draft.save_dir];
        int which = ui_take_picked_folder(folder, sizeof folder);
#if defined(__ANDROID__) || defined(MHGU_OHOS)
        if (which == 4) SDL_strlcpy(s.draft.save_dir, folder, sizeof s.draft.save_dir);
        if (which == 7) SDL_strlcpy(s.draft.game_dir, folder, sizeof s.draft.game_dir);
#ifdef MHGU_OHOS
        // The shell also offers 8 (the files folder = MHGU_HOME) and 11 (the save backups' folder). Without these the
        // picker ran, the player chose a folder, and nothing happened (the flag was already cleared by the take).
        if (which == 8) ohos_set_home(folder);
        if (which == 11) SDL_strlcpy(s.draft.backup_location, folder, sizeof s.draft.backup_location);
#endif
#else
        Config temp = s.draft;  // (a folder whose path the settings file can't hold, with ';' or '#', is not taken)
        if (which == 4 && SDL_strlcpy(temp.save_location, folder, sizeof temp.save_location) < sizeof temp.save_location &&
            config_validate(&temp, nullptr, 0))
            s.draft = temp;
        if (which == 11 && SDL_strlcpy(temp.backup_location, folder, sizeof temp.backup_location) < sizeof temp.backup_location &&
            config_validate(&temp, nullptr, 0))
            s.draft = temp;
#endif
    }
    if (ui_action_failed())
        s.error = tr("Restart failed. The game is still running.");
    if (!s.error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, vec(look.warn));
        ImGui::TextWrapped("%s", s.error.c_str());
        ImGui::PopStyleColor();
    } else if (s.saved_notice)
        ImGui::TextUnformatted(tr((config_restart_required(&s.draft) || mods_restart()) ? "Saved - restart pending" : "Saved"));
    if (s.view == View::Main) {
        if (s.page == 1 && (s.draft.fsr || g_config.fsr))
            ImGui::TextWrapped("%s", tr("FSR overrides MSAA and FXAA while active."));
        if (s.page == MODS_PAGE)
            ImGui::TextWrapped("%s", tr("Mods load from top to bottom: a later mod wins. Select a conflict to choose which mod is used. Press Save, then restart."));
        if (s.page == CHEATS_PAGE) {
            ImGui::PushStyleColor(ImGuiCol_Text, vec(theme().warn));
            ImGui::TextWrapped("%s", tr("Online: only use cheats when everyone in the lobby agrees to it."));
            ImGui::PopStyleColor();
            ImGui::TextWrapped("%s", tr("Cheats turn on and off when you press Save, no restart needed. Turning one off undoes its changes to the game's code; values it already changed (money, items) stay. Cheats added with Add a cheat work right away; cheat files added or edited in the folder show up the next time this menu opens."));
        }
        if (s.page == MODS_PAGE || std::any_of(rows.begin(), rows.end(), [](const Row &r) { return r.cold; }))  // (the rows with " *")
            ImGui::TextUnformatted(tr("* Restart required"));
    }
    // Keep scroll space for the pinned hints so the last action can scroll fully above them.
    if (pinned_footer)
        ImGui::Dummy(ImVec2(1, footer_h + help_area + ImGui::GetStyle().ItemSpacing.y));
    if (clipped_body)
        ImGui::PopClipRect();
    if (pinned_footer)
        ImGui::PopClipRect();
    if (pinned_guides && help_area > 0) {
        auto *draw = window->DrawList;
        float x0 = window->InnerRect.Min.x, x1 = window->InnerRect.Max.x, pad = ImGui::GetStyle().WindowPadding.x;
        draw->AddRectFilled(ImVec2(x0, help_top - spacing), ImVec2(x1, guide_top),
                            ImGui::GetColorU32(ImGuiCol_WindowBg) | IM_COL32_A_MASK);
        draw->AddLine(ImVec2(x0 + pad, help_top), ImVec2(x1 - pad, help_top), look.divider);
        if (!help.empty())
            draw_help(draw, ImVec2(x0 + pad, help_top + spacing), look.text_dim, help, help_wrap,
                      guide_top - 1.f);
    }
    if (pinned_footer) {
        if (touch)  // (large Back / Save buttons, replacing the controller guide glyphs)
            draw_touch_footer(window, footer_h, guide_top, open);
        else
            draw_guides(window, guides, guide_top);
    }
    if (s.view != View::Main)
        s.header_bottom = ImGui::GetStyle().WindowPadding.y + ImGui::GetFontSize() * 1.5f;
    draw_frame(window, look);
    draw_grip(window, look);
    ImVec2 main_pos = window->Pos, main_size = window->Size;
    ImGui::End();
    if (bv_mode == 3)
        draw_bind_window(ImVec2(main_pos.x, vp->WorkPos.y + margin), width, 0, bv_stack, scale, margin, look);
    if (bv_mode == 2)
        draw_bind_window(ImVec2(main_pos.x + main_size.x + bv_gap, main_pos.y), bv_width, main_size.y, 0, scale, margin, look);
    // (a click on the drawing does not take the list's keyboard and controller: when the button is let go, not when it goes
    // down: focusing the list's window at the press would end the press of the tab or input under the pointer)
    if (bv_mode >= 2 && g_bv_pointing && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
        ImGui::SetWindowFocus("Settings##main");
    if (s.dropdown.open && s.dropdown.anchored && !options.empty())
        draw_dropdown(options, scale, base, touch_dy, guide_top);
    else
        s.dropdown.hovered = false;
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(3);
    is_dirty = *open && (dirty() || pending_text());
    is_confirming = *open && confirmation();
    is_capturing = *open && s.view == View::KeyCapture;
    // (a left click on the capture view's buttons is theirs; any other button, or a left click anywhere else, is the
    // mouse button chosen)
    bool for_action = is_capturing && acts().capture >= 0;
    bool for_combo = is_capturing && s.capture_combo >= 0;
    capture_mouse = is_capturing && (for_action ? acts().dev == 1 : for_combo ? false : s.capture_bind >= 0);
    capture_pointing = s.pointing || g_bv_pointing;
    capture_wheel = capture_mouse.load();  // (the capture view doesn't scroll)
    capture_pad = (for_action && acts().dev == 0) || (for_combo && s.capture_combo_dev == 0);
    capture_chord = for_action;
    capture_controller = *open && s.view == View::PadPick;
    if (!*open) {
        publish_mod_grips({});
        s.editing = false;
    }
}

void settings_panel_mod_reload(const char *(*blocked)(void), bool (*request)(void), int (*status)(int *, int *, int *)) {
    reload_api = {blocked, request, status};
}
