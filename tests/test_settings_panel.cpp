// Controller navigation exercised against the real ImGui frame loop.
#include "settings_panel.h"
#include "runtime_mod_ui.h"
#include "config.h"
#include "hle/input.h"
#include "touch.h"
#include "touch_combo.h"
#include "app_actions.h"
#include "actions.h"
#include "overlay.h"
#include "modorder.h"
#include "net/net.h"
#include "platform.h"
#include "imgui_internal.h"
#include <SDL3/SDL.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <thread>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
static int requested;
extern "C" const char *g_game_dir = "obj/settings-test/game";  // (modorder.c compares archives with the game's)
extern "C" volatile uint64_t g_present_count = 0;  // (runtime/ui.c's frame counter: config.c's model previews read it)
extern "C" void ui_request_action(bool restart) { requested = restart ? 2 : 1; }
extern "C" bool ui_action_failed(void) { return false; }
extern "C" int host_input_last_device(void) { return 0; }
extern "C" int host_input_sw_sources(int, int, int *, int) { return 0; }
static int held_test[16], held_test_n;
extern "C" int host_input_held(int *out, int max) {
    int n = held_test_n < max ? held_test_n : max;
    for (int i = 0; i < n; i++) out[i] = held_test[i];
    return n;
}
extern "C" int host_input_controllers(HostPad *, int) { return 0; }
extern "C" bool input_view_dash_zr(void) { return false; }
extern "C" void input_view_apply(void) {}  // (the game side of the action layer: nothing to hook here)
static int stats_resets;
void streamer_stats_reset(void) { stats_resets++; }
static int import_requested;
static const char *picked_folder;  // (what the folder picker "chose": ui_take_picked_folder hands it out once)
extern "C" void ui_request_import(int what) { import_requested = what; }
extern "C" int ui_take_picked_folder(char *out, size_t size) {
    if (!picked_folder) return 0;
    SDL_strlcpy(out, picked_folder, size);
    picked_folder = nullptr;
    return import_requested == 11 ? 11 : 4;  // (the picker last asked for: the save's folder or the backups')
}
extern "C" const char *plat_utf8_path(const char *path, char *buf, size_t size) {  // (runtime/platform: the same on Linux)
    SDL_strlcpy(buf, path, size);
    return buf;
}
// (runtime/platform, for arcmerge.c: a file's change stamp is its time here)
extern "C" uint64_t plat_now_ns(void) {
    return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
extern "C" void plat_sleep_until_ns(uint64_t t) {
    uint64_t now = plat_now_ns();
    if (t > now) std::this_thread::sleep_for(std::chrono::nanoseconds(t - now));
}
extern "C" unsigned long plat_process_id(void) { return 1; }
extern "C" bool plat_file_stamp(const char *path, uint64_t *size, int64_t *mtime, int64_t *change) {
    std::error_code e1, e2;
    uintmax_t bytes = std::filesystem::file_size(path, e1);
    auto time = std::filesystem::last_write_time(path, e2);
    if (e1 || e2) return false;
    *size = (uint64_t)bytes;
    *mtime = *change = (int64_t)time.time_since_epoch().count();
    return true;
}
extern "C" bool plat_list_dir(const char *, PlatListFn, void *) { return false; }  // (no merges made here)
extern "C" bool plat_use_begin(const char *) { return false; }
extern "C" void plat_use_share(void) {}
extern "C" int ldn_hub_status(const char *, const char *, int *, int *) { return 0; }
extern "C" bool voice_test_on(void) { return false; }
extern "C" void voice_test(bool) {}
extern "C" void voice_preview(int, int) {}
extern "C" float voice_mic_level(void) { return 0; }
extern "C" const char *voice_error(void) { return ""; }
extern "C" int voice_player_volume(uint32_t) { return 100; }
extern "C" void voice_set_player_volume(uint32_t, int) {}
extern "C" int ldn_players(uint32_t *, char (*)[33], int) { return 0; }
extern "C" void ldn_hub_check(const char *, const char *) {}
static int livejoin_requests, notices;
static bool latejoin_open;
extern "C" void quest_live_join_request(void) { livejoin_requests++; }  // (XTH mid-join: the row only fires the request; no game thread here)
extern "C" bool latejoin_open_quest(void) { return latejoin_open; }  // (Late Join: no game thread here)
extern "C" void overlay_notice(const char *, const char *) { notices++; }  // (the F1 join action may show a notice)
extern "C" bool ldn_session_code(char *, size_t) { return false; }
extern "C" bool ldn_join_code(const char *, const char *) { return true; }
extern "C" int ldn_invite_state(char *code, size_t size) { if (code) snprintf(code, size, "ABCD-EFGH"); return 0; }
extern "C" void ldn_my_friend_code(char *out, size_t size) { snprintf(out, size, "ABCD-EFGH-JKMN-PQRS"); }
extern "C" int ldn_friends(LdnFriend *, int, int *server_state) { if (server_state) *server_state = 0; return 0; }
extern "C" const char *ldn_friend_add(const char *) { return nullptr; }
extern "C" void ldn_friend_remove(const char *) {}
extern "C" bool ldn_can_invite(void) { return false; }
extern "C" const char *ldn_friend_invite(const char *) { return nullptr; }
extern "C" int ldn_friend_requests(LdnRequest *, int) { return 0; }
extern "C" void ldn_friend_request_answer(const char *, bool) {}
extern "C" int ldn_hub_hunters(LdnHunter *, int) { return 0; }
extern "C" int ldn_rooms_found(LdnFoundRoom *out, int max) {
    if (!out || max < 2) return 0;
    snprintf(out[0].host, sizeof out[0].host, "Vanilla Host");
    out[0].kind = ROOM_KIND_NO_MODS;
    snprintf(out[1].host, sizeof out[1].host, "Modded Host");
    out[1].kind = ROOM_KIND_MODDED;
    return 2;
}
extern "C" bool forge_plugins_have(int) { return false; }  // (no Forge plugins started)
extern "C" int forge_plugin_titles(const char **, int) { return 0; }
// (cheats.c: a master code and two that can be turned off, until the test reads the list again)
struct TestCheat { std::string name; bool on; };
static std::vector<TestCheat> cheat_list = {{"Master", true}, {"First", true}, {"Second", true}};
static unsigned cheat_version;
extern "C" int cheats_count(void) { return (int)cheat_list.size(); }
extern "C" void cheats_rescan(void) { cheat_version++; }
extern "C" unsigned cheats_version(void) { return cheat_version; }
extern "C" const char *cheats_name(int i) { return cheat_list[i].name.c_str(); }
extern "C" const char *cheats_file(int i) { (void)i; return "test.txt"; }
extern "C" bool cheats_master(int i) { return cheat_list[i].name == "Master"; }
extern "C" bool cheats_on(int i) { return cheat_list[i].on; }
extern "C" bool cheats_set(const bool *on, int n, char *, size_t) {
    for (int i = 0; i < n && i < (int)cheat_list.size(); i++)
        cheat_list[i].on = on[i];
    return true;
}
extern "C" bool cheats_add(const char *, char *err, size_t n) {  // (Add a cheat: not reached here)
    snprintf(err, n, "not in the test");
    return false;
}
extern "C" int overlay_face_position(int semantic) {
    const int p[] = {1, 0, 3, 2};
    return p[semantic];
}
static bool opened = true;
static void frame() {
    settings_panel_before_frame(opened);
    ImGui::NewFrame();
    settings_panel(&opened);
    ImGui::Render();
}
static void idle(int n = 3) {
    while (n--)
        frame();
}
static void press(ImGuiKey key) {
    ImGui::GetIO().AddKeyEvent(key, true);
    idle();
    ImGui::GetIO().AddKeyEvent(key, false);
    idle();
}
static ImGuiID id(const char *name) {  // (a dropdown's choices are in a window of their own)
    auto *w = ImGui::FindWindowByName(strncmp(name, "choice.", 7) ? "Settings##main" : "Settings##dropdown");
    assert(w);
    return ImHashStr("###row", 0, ImHashStr(name, 0, w->ID));
}
static void selected(const char *name) {
    auto &g = *ImGui::GetCurrentContext();
    if (g.NavId != id(name))
        fprintf(stderr, "focus %s: %x != %x\n", name, g.NavId, id(name));
    assert(g.NavId == id(name));
    assert(g.NavCursorVisible);
}
static float pinned_content_bottom() {
    auto *w = ImGui::FindWindowByName("Settings##main");
    float bottom = 0;
    for (const auto &command : w->DrawList->CmdBuffer) {
        auto clip = command.ClipRect;
        if (command.ElemCount && clip.x == w->InnerClipRect.Min.x && clip.z == w->InnerClipRect.Max.x &&
            clip.w < w->InnerClipRect.Max.y - 1 && clip.w > bottom)
            bottom = clip.w;
    }
    assert(bottom > w->InnerClipRect.Min.y);
    return bottom;
}
static float pinned_content_top() {
    auto *w = ImGui::FindWindowByName("Settings##main");
    float top = 0;
    for (const auto &command : w->DrawList->CmdBuffer) {
        auto clip = command.ClipRect;
        if (command.ElemCount && clip.x == w->InnerClipRect.Min.x && clip.z == w->InnerClipRect.Max.x &&
            clip.w < w->InnerClipRect.Max.y - 1 && clip.y > top)
            top = clip.y;
    }
    assert(top > w->InnerClipRect.Min.y);
    return top;
}
static void down(int n = 1) {
    while (n--)
        press(ImGuiKey_GamepadDpadDown);
}
static void tab() { press(ImGuiKey_GamepadR1); }
// A mouse click at a point, as the touch overlay's taps arrive: hover, press, release
static void click_at(float x, float y) {
    auto &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    idle();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    idle(4);
}
static ImGuiID hovered_at(float x, float y) {
    ImGui::GetIO().AddMousePosEvent(x, y);
    idle(2);
    return ImGui::GetCurrentContext()->HoveredId;
}
static void clear_mouse() {
    ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    idle();
}
static void drag_mod(ImRect from, ImVec2 to, bool cancel = false) {
    auto &io = ImGui::GetIO();
    float x = from.Min.x + from.GetHeight() * .4f;
    assert(settings_panel_mod_grip(x, from.GetCenter().y));
    assert(!settings_panel_mod_grip(from.GetCenter().x, from.GetCenter().y));  // finger scroll
    io.AddMousePosEvent(x, from.GetCenter().y);
    idle();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    idle();
    io.AddMousePosEvent(to.x, to.y);
    idle();
    if (cancel)
        press(ImGuiKey_Escape);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    idle(4);
    clear_mouse();
}
// The focused row's screen rect (the panel sets NavRectRel for it while it is selected)
static ImRect focused_row_rect(const char *name) {
    selected(name);
    auto *w = ImGui::FindWindowByName("Settings##main");
    assert(w);
    return ImGui::WindowRectRelToAbs(w, w->NavRectRel[ImGuiNavLayer_Main]);
}
// Click a row's - or + stepper button (touch mode): find it by its id, with the pointer, inside the row's right side
static bool click_stepper(const char *row, const char *button) {
    ImRect r = focused_row_rect(row);
    auto *w = ImGui::FindWindowByName("Settings##main");
    ImGuiID want = ImHashStr(button, 0, ImHashStr(row, 0, w->ID));
    for (float x = r.Min.x + r.GetWidth() * .35f; x <= r.Max.x - 1; x += 3) {
        if (hovered_at(x, r.GetCenter().y) == want) {
            click_at(x, r.GetCenter().y);
            return true;
        }
    }
    return false;
}
// The touch footer's Back / Save button centre (menu scale is 100 in the touch tests: FontRefSize is the font)
static ImVec2 touch_footer_center(bool save) {
    auto *w = ImGui::FindWindowByName("Settings##main");
    assert(w);
    float f = w->FontRefSize;
    const ImGuiStyle &st = ImGui::GetStyle();
    float left = w->InnerRect.Min.x + st.WindowPadding.x;
    float right = w->InnerRect.Max.x - std::max(st.WindowPadding.x, f * 1.3f);
    float gap = std::max(f * .5f, 8.f);
    float bw = (right - left - gap) * .5f;
    float y = w->Pos.y + w->Size.y - st.WindowPadding.y - f * 1.6f;
    return ImVec2(save ? left + bw + gap + bw * .5f : left + bw * .5f, y);
}
static void click_touch_footer(bool save, ImGuiWindow *root) {
    ImVec2 c = touch_footer_center(save);
    ImGuiID want = ImHashStr(save ? "touch.save" : "touch.back", 0, root->ID);
    assert(hovered_at(c.x, c.y) == want);
    click_at(c.x, c.y);
    clear_mouse();
}
// Down until a row has the focus, or across tabs (R1, or L1 backwards) until one does: the rows and tabs between
// come and go as settings are added, so walks that only count rows go through these
static void down_to(const char *name) {
    for (int i = 0; i < 60 && ImGui::GetCurrentContext()->NavId != id(name); i++)
        down();
    selected(name);
}
static void tab_to(const char *name, ImGuiKey key = ImGuiKey_GamepadR1) {
    for (int i = 0; i < 16 && ImGui::GetCurrentContext()->NavId != id(name); i++)
        press(key);
    selected(name);
}
static void back() { press(ImGuiKey_GamepadFaceRight); }
static void confirm() { press(ImGuiKey_GamepadFaceDown); }
// Runtime Mods F1 rows: a fake ops table so the panel's append/dirty/save/reset/discard/dropdown path is exercised
// without Lua/game objects (the real runtime is covered by test-runtime-mod and the game smoke test).
static int rm_bool_cur = 1, rm_bool_saved = 1, rm_choice_cur = 0, rm_choice_saved = 0;
static int rm_dirty_flag, rm_saves, rm_resets, rm_discards, rm_toggles, rm_runs;
static bool rm_reverse, rm_second_settings;
static double rm_float_cur = 1.5;
static char rm_text_cur[64] = "Abc";
static void rm_fake_rows(int page, int language, RmUiEmit emit, void *ctx) {
    if (page == RM_UI_PAGE_MANAGE) {
        RmUiRow h = {};
        snprintf(h.id, sizeof h.id, "rm.manage.order.0");
        snprintf(h.title, sizeof h.title, "1. Test");
        snprintf(h.help, sizeof h.help, "test");
        h.kind = RM_UI_HEADER, h.header = 1;
        emit(ctx, &h);
        return;
    }
    if (page == RM_UI_PAGE_LIST) {
        RmUiRow h;
        for (int i = 0; i < 2; ++i) {
            memset(&h, 0, sizeof h);
            snprintf(h.id, sizeof h.id, "rm.manage:priority:%d", i ^ rm_reverse);
            snprintf(h.title, sizeof h.title, "Mod %d", i ^ rm_reverse);
            h.kind = RM_UI_ORDER, h.enabled = h.movable = h.on = 1;
            if ((i ^ rm_reverse) == 0) h.settings_page = RM_UI_PAGE_SETTINGS;
            else if (rm_second_settings) h.settings_page = RM_UI_PAGE_SETTINGS + 1;
            emit(ctx, &h);
        }
        return;
    }
    if (page == RM_UI_PAGE_SETTINGS + 1) {
        RmUiRow g = {};
        snprintf(g.id, sizeof g.id, "rm-group.test.advanced:more");
        snprintf(g.title, sizeof g.title, "More");
        g.kind = RM_UI_SETTING_GROUP, g.enabled = 1;
        emit(ctx, &g);
        RmUiRow child = {};
        snprintf(child.id, sizeof child.id, "rm.test.advanced.flag");
        snprintf(child.title, sizeof child.title, "Second flag");
        child.kind = RM_UI_BOOL, child.enabled = 1;
        emit(ctx, &child);
        return;
    }
    if (page != RM_UI_PAGE_SETTINGS) return;
    RmUiRow r = {};
    snprintf(r.id, sizeof r.id, "rm.test.flag");
    snprintf(r.title, sizeof r.title, "Test flag");
    snprintf(r.value, sizeof r.value, "%s", rm_bool_cur ? "On" : "Off");
    r.kind = RM_UI_BOOL, r.enabled = 1;
    emit(ctx, &r);
    memset(&r, 0, sizeof r);
    snprintf(r.id, sizeof r.id, "rm-group.test:advanced.more");
    snprintf(r.title, sizeof r.title, "Advanced settings");
    r.kind = RM_UI_SETTING_GROUP, r.enabled = 1;
    emit(ctx, &r);
    memset(&r, 0, sizeof r);
    snprintf(r.id, sizeof r.id, "rm.test.mode");
    snprintf(r.title, sizeof r.title, "Test mode");
    snprintf(r.value, sizeof r.value, "%s", rm_choice_cur ? "Beta" : "Alpha");
    r.kind = RM_UI_CHOICE, r.enabled = 1, r.menu = 1, r.nchoices = 2, r.selected = rm_choice_cur;
    snprintf(r.choices[0], sizeof r.choices[0], "Alpha");
    snprintf(r.choices[1], sizeof r.choices[1], "Beta");
    emit(ctx, &r);
    memset(&r, 0, sizeof r);
    snprintf(r.id, sizeof r.id, "rm.test.text");
    snprintf(r.title, sizeof r.title, "Test text");
    snprintf(r.value, sizeof r.value, "%s", rm_text_cur);
    r.kind = RM_UI_TEXT, r.enabled = 1;
    emit(ctx, &r);
    memset(&r, 0, sizeof r);
    snprintf(r.id, sizeof r.id, "rm.test.rate");
    snprintf(r.title, sizeof r.title, "Test rate");
    snprintf(r.value, sizeof r.value, "%.2f", rm_float_cur);
    r.kind = RM_UI_FLOAT, r.enabled = 1, r.fmin = 0, r.fmax = 10, r.fstep = 0.5, r.fdefault = 1.5;
    emit(ctx, &r);
    memset(&r, 0, sizeof r);
    snprintf(r.id, sizeof r.id, "rm.test.run");
    snprintf(r.title, sizeof r.title, "Run test");
    r.kind = RM_UI_ACTION, r.action = 1, r.enabled = 1;
    emit(ctx, &r);
}
static void rm_fake_adjust(const char *id, int delta) {
    if (!strcmp(id, "rm.manage:priority:0")) {
        assert(delta == (rm_reverse ? -1 : 1));
        rm_reverse = !rm_reverse;
        rm_dirty_flag = 1;
        return;
    }
    if (!strcmp(id, "rm.test.flag")) rm_bool_cur = delta > 0 ? 1 : 0;
    else if (!strcmp(id, "rm.test.mode")) rm_choice_cur = ((rm_choice_cur + delta) % 2 + 2) % 2;
    rm_dirty_flag = rm_bool_cur != rm_bool_saved || rm_choice_cur != rm_choice_saved;
}
static void rm_fake_activate(const char *id) {
    if (!strcmp(id, "rm.manage:priority:1")) { rm_toggles++; return; }
    if (!strcmp(id, "rm.test.run")) { rm_runs++; return; }
    if (!strcmp(id, "rm.test.flag")) rm_bool_cur = !rm_bool_cur;
    rm_dirty_flag = rm_bool_cur != rm_bool_saved || rm_choice_cur != rm_choice_saved;
}
static void rm_fake_set_choice(const char *id, int index) {
    if (!strcmp(id, "rm.test.mode") && index >= 0 && index < 2) rm_choice_cur = index;
    rm_dirty_flag = rm_bool_cur != rm_bool_saved || rm_choice_cur != rm_choice_saved;
}
static double rm_fake_get_float(const char *id) { return !strcmp(id, "rm.test.rate") ? rm_float_cur : 0; }
static void rm_fake_set_float(const char *id, double v) { if (!strcmp(id, "rm.test.rate")) { rm_float_cur = v; rm_dirty_flag = 1; } }
static const char *rm_fake_get_text(const char *id) { return !strcmp(id, "rm.test.text") ? rm_text_cur : ""; }
static int rm_fake_set_text(const char *id, const char *text) {
    if (strcmp(id, "rm.test.text")) return -1;
    snprintf(rm_text_cur, sizeof rm_text_cur, "%s", text);
    rm_dirty_flag = 1;
    return 0;
}
static int rm_fake_dirty(void) { return rm_dirty_flag; }
static int rm_fake_save(void) { rm_bool_saved = rm_bool_cur; rm_choice_saved = rm_choice_cur; rm_dirty_flag = 0; rm_saves++; return 0; }
static int rm_fake_reset_page(int page) { if (page == 6) { rm_bool_cur = 1; rm_choice_cur = 0; rm_dirty_flag = 1; rm_resets++; } return 0; }
static void rm_fake_discard(void) { rm_bool_cur = rm_bool_saved; rm_choice_cur = rm_choice_saved; rm_dirty_flag = 0; rm_discards++; }
static const char *rm_fake_last_error(void) { return ""; }
static const RmUiOps rm_fake_ops = {rm_fake_rows, rm_fake_adjust, rm_fake_activate, rm_fake_set_choice,
                                    rm_fake_get_float, rm_fake_set_float, rm_fake_get_text, rm_fake_set_text,
                                    rm_fake_dirty, rm_fake_save, rm_fake_reset_page, rm_fake_discard, rm_fake_last_error};

int main() {
#ifdef _WIN32
    _putenv_s("MHGU_CONFIG", "obj/settings-test/panel-settings.ini");
#else
    setenv("MHGU_CONFIG", "obj/settings-test/panel-settings.ini", 1);
#endif
    // Mods tab fixtures: Aaa (two files) and Bbb (one) both replace a.bin, Ccc stands alone, Ddd is off ('_')
    namespace fs = std::filesystem;
    fs::remove_all("obj/settings-test/mods");
    auto put = [](const char *path, const char *text) {
        fs::create_directories(fs::path(path).parent_path());
        std::ofstream(path, std::ios::binary) << text;
    };
    put("obj/settings-test/mods/Aaa/romfs/a.bin", "1");
    put("obj/settings-test/mods/Aaa/romfs/b.bin", "bb");
    put("obj/settings-test/mods/Bbb/romfs/a.bin", "22");
    put("obj/settings-test/mods/Ccc/romfs/c.bin", "3");
    put("obj/settings-test/mods/_Ddd/romfs/d.bin", "4");
#ifdef _WIN32
    _putenv_s("MHGU_MODS_DIR", "obj/settings-test/mods");
#else
    setenv("MHGU_MODS_DIR", "obj/settings-test/mods", 1);
#endif
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1280, 720);
    io.DeltaTime = 1.f / 60;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    io.Fonts->AddFontDefault();
    io.Fonts->Build();
    Config baseline = config_defaults();
    config_store_loaded(&baseline);
    config_runtime_init(&baseline);

    // Issue #479: a Menus binding chosen while ManageMenus is off must turn it on, and save that way
    {
        const char *ini = "obj/settings-test/panel-479.ini";
        const char *saved = "obj/settings-test/panel-settings.ini";
        {
            std::ofstream f(ini, std::ios::binary);
            f << "[Actions]\nEnable=1\nManageMenus=0\n";
        }
        remove(saved);
        act_init(ini);
        remove(ini);
        idle();
        tab(); tab();  // Display -> Graphics & Audio -> Controls
        down_to("actions");
        confirm();
        selected("act.enable");
        press(ImGuiKey_GamepadR1);
        press(ImGuiKey_GamepadR1);  // Hunt -> Town -> Menus
        down_to("act.MenuConfirm");
        confirm();
        selected("choice.0");  // Set
        confirm();
        assert(settings_panel_pad_capture());
        settings_panel_pad(ACT_PAD + SDL_GAMEPAD_BUTTON_EAST);
        idle();
        back();  // Actions -> Main
        selected("actions");
        press(ImGuiKey_GamepadFaceUp);  // Y saves
        ActProfile p;
        assert(act_load(saved, &p));
        assert(p.enable && p.menus);
        assert(p.dev[0].base[ACT_MENU_CONFIRM].set &&
               p.dev[0].base[ACT_MENU_CONFIRM].alt[0].code[0] == ACT_PAD + SDL_GAMEPAD_BUTTON_EAST);
        remove(saved);
        opened = false;
        frame();
        config_store_loaded(&baseline);
        config_runtime_init(&baseline);
        act_init(nullptr);  // back to the defaults for the tests below
        opened = true;
        idle();
        tab_to("display.mode", ImGuiKey_GamepadL1);  // the page the tests below start from
    }

    // Game actions chords: hold the inputs together, release them to set the chord (controller and keyboard/mouse).
    // A single input still commits when no input is held; the release check only waits while a captured input is down.
    {
        const char *ini = "obj/settings-test/panel-chord.ini";
        const char *saved = "obj/settings-test/panel-settings.ini";
        auto reopen = [&](const char *scheme, const char *layout, const char *extra, const char *row, int menus_tabs) {
            opened = false;
            frame();
            config_store_loaded(&baseline);
            config_runtime_init(&baseline);
            {
                std::ofstream f(ini, std::ios::binary);
                f << "[Actions]\nEnable=1\nManageMenus=1\nScheme=" << scheme << "\nLayout=" << layout << "\n" << extra;
            }
            remove(saved);
            act_init(ini);
            remove(ini);
            held_test_n = 0;
            opened = true;
            idle();
            tab_to("display.mode", ImGuiKey_GamepadL1);  // (reopening may keep the last main tab)
            tab(); tab();  // Display -> Graphics & Audio -> Controls
            down_to("actions");
            confirm();
            for (int i = 0; i < menus_tabs; i++) press(ImGuiKey_GamepadR1);  // Hunt -> Town -> Menus ...
            down_to(row);
            confirm();
            selected("choice.0");  // Set
            confirm();
        };
        const int pad_east = ACT_PAD + SDL_GAMEPAD_BUTTON_EAST, pad_west = ACT_PAD + SDL_GAMEPAD_BUTTON_WEST;
        // Controller: East + West held together, then released: one chord
        reopen("Controller", "Advanced", "", "act.MenuConfirm", 2);
        assert(settings_panel_pad_capture());
        held_test[0] = pad_east;
        held_test_n = 1;
        settings_panel_pad(pad_east);
        idle();
        assert(settings_panel_pad_capture());  // still held: not committed yet
        held_test[1] = pad_west;
        held_test_n = 2;
        settings_panel_pad(pad_west);
        idle();
        assert(settings_panel_pad_capture());
        held_test_n = 0;
        idle();  // all released: commit and pop back to Game actions
        assert(!settings_panel_pad_capture());
        back();
        selected("actions");
        press(ImGuiKey_GamepadFaceUp);  // Y saves
        ActProfile p;
        assert(act_load(saved, &p));
        const ActBinding &cb = p.dev[0].base[ACT_MENU_CONFIRM];
        assert(cb.set && cb.n == 1 && cb.alt[0].n == 2 &&
               ((cb.alt[0].code[0] == pad_east && cb.alt[0].code[1] == pad_west) ||
                (cb.alt[0].code[0] == pad_west && cb.alt[0].code[1] == pad_east)));
        // Keyboard and mouse: Q + E held together, then released
        reopen("Keyboard", "Advanced", "", "act.MenuConfirm", 2);
        assert(!settings_panel_pad_capture());
        held_test[0] = SDL_SCANCODE_Q;
        held_test_n = 1;
        assert(settings_panel_key(SDL_SCANCODE_Q));
        idle();
        held_test[1] = SDL_SCANCODE_E;
        held_test_n = 2;
        assert(settings_panel_key(SDL_SCANCODE_E));
        idle();
        held_test_n = 0;
        idle();
        back();
        selected("actions");
        press(ImGuiKey_GamepadFaceUp);  // Y saves
        assert(act_load(saved, &p));
        const ActBinding &kb = p.dev[1].base[ACT_MENU_CONFIRM];
        assert(kb.set && kb.n == 1 && kb.alt[0].n == 2 &&
               ((kb.alt[0].code[0] == SDL_SCANCODE_Q && kb.alt[0].code[1] == SDL_SCANCODE_E) ||
                (kb.alt[0].code[0] == SDL_SCANCODE_E && kb.alt[0].code[1] == SDL_SCANCODE_Q)));
        // Simple layout: the merged row captures a chord too, and claims both inputs from another row
        reopen("Keyboard", "Simple", "[Actions.Kbm]\nMenuCancel = key:q | key:e\n", "act.row.MenuConfirm", 1);
        held_test[0] = SDL_SCANCODE_Q;
        held_test_n = 1;
        assert(settings_panel_key(SDL_SCANCODE_Q));
        idle();
        held_test[1] = SDL_SCANCODE_E;
        held_test_n = 2;
        assert(settings_panel_key(SDL_SCANCODE_E));
        idle();
        held_test_n = 0;
        idle();
        back();
        selected("actions");
        press(ImGuiKey_GamepadFaceUp);  // Y saves
        assert(act_load(saved, &p));
        const ActBinding &sb = p.dev[1].base[ACT_MENU_CONFIRM], &sc = p.dev[1].base[ACT_MENU_CANCEL];
        assert(sb.set && sb.n == 1 && sb.alt[0].n == 2 &&
               ((sb.alt[0].code[0] == SDL_SCANCODE_Q && sb.alt[0].code[1] == SDL_SCANCODE_E) ||
                (sb.alt[0].code[0] == SDL_SCANCODE_E && sb.alt[0].code[1] == SDL_SCANCODE_Q)));
        assert(sc.set && sc.n == 0);  // (both its inputs were taken by the chord)
        // Clean up for the tests below
        opened = false;
        frame();
        held_test_n = 0;
        config_store_loaded(&baseline);
        config_runtime_init(&baseline);
        act_init(nullptr);
        opened = true;
        idle();
        tab_to("display.mode", ImGuiKey_GamepadL1);
    }

    // [Touch] Combined button triggers: Combo 1 = A+X, with keyboard C and a controller back paddle pressing it.
    // The trigger rows are in the Touch tab (they work with Touch controls off); Set captures, Clear empties; the
    // two inputs are different (keyboard key / controller button) and are saved as Combo1Key / Combo1Pad.
    {
        remove("obj/settings-test/panel-settings.ini");
        remove("obj/settings-test/touch.txt");
        Config fresh = config_defaults();
        snprintf(fresh.touch_combo[0], sizeof fresh.touch_combo[0], "A+X");
        config_store_loaded(&fresh);
        config_runtime_init(&fresh);
        opened = false;
        frame();
        act_init(nullptr);
        opened = true;
        idle();
        tab_to("touch.enable", ImGuiKey_GamepadR1);
        down_to("combo.key.0");
        selected("combo.key.0");
        confirm();  // Set / (no Clear yet)
        selected("choice.0");
        confirm();
        assert(settings_panel_key(SDL_SCANCODE_C));  // keyboard trigger capture
        idle();
        assert(settings_panel_dirty());
        press(ImGuiKey_GamepadFaceUp);  // Y saves
        assert(!settings_panel_dirty());
        assert(!strcmp(config_editable().touch_combo_key[0], "key:C"));
        assert(!config_editable().touch_combo_pad[0][0]);
        // Controller back paddle
        press(ImGuiKey_Home);
        down_to("combo.pad.0");
        confirm();
        selected("choice.0");
        confirm();
        idle();
        assert(settings_panel_pad_capture());
        settings_panel_pad(ACT_PAD + SDL_GAMEPAD_BUTTON_LEFT_PADDLE1);
        idle();
        assert(!settings_panel_pad_capture());
        press(ImGuiKey_GamepadFaceUp);  // Y saves
        assert(!strcmp(config_editable().touch_combo_pad[0], "pad:lpaddle1"));
        assert(!strcmp(config_editable().touch_combo_key[0], "key:C"));
        char pad_text[TOUCH_COMBO_TRIGGER], key_text[TOUCH_COMBO_TRIGGER];
        config_live_touch_combo_triggers(0, pad_text, sizeof pad_text, key_text, sizeof key_text);
        assert(!strcmp(pad_text, "pad:lpaddle1") && !strcmp(key_text, "key:C"));
        // Clear the keyboard trigger through the row's dropdown (Set is current; move to Clear)
        press(ImGuiKey_Home);
        down_to("combo.key.0");
        confirm();
        selected("choice.0");
        down();
        selected("choice.1");
        confirm();
        press(ImGuiKey_GamepadFaceUp);  // Y saves
        assert(!config_editable().touch_combo_key[0][0]);
        assert(!strcmp(config_editable().touch_combo_pad[0], "pad:lpaddle1"));
        // Clean up for the tests below
        opened = false;
        frame();
        config_store_loaded(&baseline);
        config_runtime_init(&baseline);
        act_init(nullptr);
        opened = true;
        idle();
        tab_to("display.mode", ImGuiKey_GamepadL1);
    }

    // [Display] Streamer mode: a saved, live choice (Off, Auto, Controller, Keyboard). The drawing itself is exercised
    // by the real-game smoke runs (the overlay is not built into this headless test).
    {
        remove("obj/settings-test/panel-settings.ini");
        Config fresh = config_defaults();
        config_store_loaded(&fresh);
        config_runtime_init(&fresh);
        opened = false;
        frame();
        act_init(nullptr);
        opened = true;
        idle();
        tab_to("display.mode", ImGuiKey_GamepadL1);
        down_to("streamer.mode");
        confirm();  // (current: Off; the choices are Off, Auto, Controller, Keyboard)
        selected("choice.0");
        down();
        selected("choice.1");
        confirm();
        selected("streamer.mode");
        press(ImGuiKey_GamepadFaceUp);  // Y saves
        assert(!settings_panel_dirty());
        assert(config_editable().streamer_mode == STREAMER_AUTO && config_live_streamer_mode() == STREAMER_AUTO);
        press(ImGuiKey_Home);  // (Save leaves the focus on Reset)
        down_to("streamer.mode");
        confirm();  // (current: Auto, choice 1; move to Keyboard: choice 3)
        selected("choice.1");
        down(2);
        selected("choice.3");
        confirm();
        selected("streamer.mode");
        press(ImGuiKey_GamepadFaceUp);
        assert(!settings_panel_dirty());
        assert(config_editable().streamer_mode == STREAMER_KEYBOARD && config_live_streamer_mode() == STREAMER_KEYBOARD);
        // Per-device position/size/opacity, compact keyboard, history/stats, theme/custom colours, mouse trail,
        // privacy mask and the reset-statistics action
        press(ImGuiKey_Home);
        down_to("streamer.pad.position");
        confirm();  // (current: Bottom left, choice 0; move to Top right: choice 3)
        selected("choice.0");
        down(3);
        selected("choice.3");
        confirm();
        selected("streamer.pad.position");
        press(ImGuiKey_GamepadFaceUp);
        assert(config_editable().streamer_pad_position == STREAMER_POS_TR && config_live_streamer_pad_position() == STREAMER_POS_TR);
        press(ImGuiKey_Home);
        down_to("streamer.pad.size");
        confirm();  // (current: Medium, choice 1; Large: choice 2)
        selected("choice.1");
        down();
        selected("choice.2");
        confirm();
        selected("streamer.pad.size");
        press(ImGuiKey_GamepadFaceUp);
        assert(config_editable().streamer_pad_size == STREAMER_SIZE_LARGE && config_live_streamer_pad_size() == STREAMER_SIZE_LARGE);
        press(ImGuiKey_Home);
        down_to("streamer.pad.opacity");
        selected("streamer.pad.opacity");
        press(ImGuiKey_GamepadDpadLeft);  // 100 -> 95
        press(ImGuiKey_GamepadDpadLeft);  // 90
        press(ImGuiKey_GamepadFaceUp);
        assert(config_editable().streamer_pad_opacity == 90 && config_live_streamer_pad_opacity() == 90);
        press(ImGuiKey_Home);
        down_to("streamer.key.position");
        confirm();  // (current: Bottom left, choice 0; Top left: choice 2)
        selected("choice.0");
        down(2);
        selected("choice.2");
        confirm();
        selected("streamer.key.position");
        press(ImGuiKey_GamepadFaceUp);
        assert(config_editable().streamer_key_position == STREAMER_POS_TL && config_live_streamer_key_position() == STREAMER_POS_TL);
        press(ImGuiKey_Home);
        down_to("streamer.key.size");
        confirm();  // (current: Medium, choice 1; Small: choice 0, up)
        selected("choice.1");
        press(ImGuiKey_GamepadDpadUp);
        selected("choice.0");
        confirm();
        selected("streamer.key.size");
        press(ImGuiKey_GamepadFaceUp);
        assert(config_editable().streamer_key_size == STREAMER_SIZE_SMALL && config_live_streamer_key_size() == STREAMER_SIZE_SMALL);
        press(ImGuiKey_Home);
        down_to("streamer.key.opacity");
        selected("streamer.key.opacity");
        for (int i = 0; i < 5; i++) press(ImGuiKey_GamepadDpadLeft);  // 100 -> 75
        press(ImGuiKey_GamepadFaceUp);
        assert(config_editable().streamer_key_opacity == 75 && config_live_streamer_key_opacity() == 75);
        press(ImGuiKey_Home);
        down_to("streamer.compact");
        confirm();  // On (it is off by default)
        press(ImGuiKey_GamepadFaceUp);
        assert(config_editable().streamer_compact_keyboard && config_live_streamer_compact_keyboard());
        press(ImGuiKey_Home);
        down_to("streamer.history");
        confirm();  // Off (it is on by default)
        press(ImGuiKey_GamepadFaceUp);
        assert(!config_editable().streamer_history && !config_live_streamer_history());
        press(ImGuiKey_Home);
        down_to("streamer.theme");
        confirm();  // (current: Dark, choice 0; Custom: choice 5)
        selected("choice.0");
        down(5);
        selected("choice.5");
        confirm();
        selected("streamer.theme");
        press(ImGuiKey_GamepadFaceUp);
        assert(config_editable().streamer_theme == STREAMER_THEME_CUSTOM && config_live_streamer_theme() == STREAMER_THEME_CUSTOM);
        // The three custom colour rows appear below the theme row when Custom is selected
        press(ImGuiKey_Home);
        down_to("streamer.color.bg");
        selected("streamer.color.bg");
        down_to("streamer.color.accent");
        selected("streamer.color.accent");
        down_to("streamer.color.live");
        selected("streamer.color.live");
        press(ImGuiKey_Home);
        down_to("streamer.mouse.trail");
        confirm();  // Off (it is on by default)
        press(ImGuiKey_GamepadFaceUp);
        assert(!config_editable().streamer_mouse_trail && !config_live_streamer_mouse_trail());
        press(ImGuiKey_Home);
        down_to("streamer.privacy");
        confirm();  // Off (it is on by default)
        press(ImGuiKey_GamepadFaceUp);
        assert(!config_editable().streamer_privacy && !config_live_streamer_privacy());
        press(ImGuiKey_Home);
        down_to("streamer.resetstats");
        selected("streamer.resetstats");
        confirm();  // A: resets the saved KEYS/COMBO counts
        assert(stats_resets == 1);
        opened = false;
        frame();
        config_store_loaded(&baseline);
        config_runtime_init(&baseline);
        opened = true;
        idle();
        tab_to("display.mode", ImGuiKey_GamepadL1);
    }

    idle();
    selected("display.mode");
    // A click outside the menu unfocuses every window; the menu takes its focus back (it used to assert in SetNavID)
    io.AddMousePosEvent(4, 4);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    idle();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    idle();
    selected("display.mode");
    confirm();
    selected("choice.2");
    back();
    selected("display.mode");
    down(2);
    selected("display.width");
    confirm();
    selected("display.width");
    assert(opened && !settings_panel_confirming() &&
           !settings_panel_dirty()); // Numeric activation never opens an editor.
    press(ImGuiKey_GamepadDpadRight);
    assert(settings_panel_dirty());
    back();
    selected("dialog.cancel");
    down(2);
    confirm();
    assert(!opened);
    frame();
    opened = true;
    idle();
    selected("display.mode");
    io.AddKeyEvent(ImGuiKey_GamepadR1, true);
    idle(35);
    selected("volume");  // (Audio first)
    io.AddKeyEvent(ImGuiKey_GamepadR1, false);
    idle();
    down_to("fps");
    idle();
    // The frame rate: Confirm lists the common ones, left / right go a frame at a time
    confirm();
    selected("choice.1");  // (60, the one it has)
    down();
    confirm();
    selected("fps");
    press(ImGuiKey_GamepadDpadRight);
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    selected("save");
    confirm();
    assert(config_editable().fps == 91);
    press(ImGuiKey_Home);
    down_to("fps");
    confirm();
    selected("choice.2");  // (91 is none of them: the one below)
    press(ImGuiKey_GamepadDpadUp);
    confirm();
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    confirm();
    assert(config_editable().fps == 60);
    press(ImGuiKey_Home);
    down_to("fps");
    confirm();
    selected("choice.1");
    back();  // (Back closes the dropdown, nothing changed)
    selected("fps");
    assert(!settings_panel_dirty() && opened);
    tab();
    selected("controller");
    // The Keybinds submenu: a key chosen for B, then a mouse button as its second; the recomp's own keys refused
    press(ImGuiKey_Home);
    down_to("keybinds");
    confirm();
    selected("bind.0");  // (past the section's title)
    down(6);             // (past the Buttons title)
    selected("bind.6");
    confirm();
    selected("choice.0");  // Set key
    confirm();
    selected("capture.cancel");
    assert(settings_panel_key(SDL_SCANCODE_F12));
    idle();
    selected("capture.cancel");  // (refused: still choosing)
    assert(settings_panel_key(SDL_SCANCODE_G));
    idle();
    selected("bind.6");
    confirm();
    down();
    selected("choice.1");  // Add a second key
    confirm();
    assert(settings_panel_mouse(SDL_BUTTON_MIDDLE));
    idle();
    selected("bind.6");
    assert(!settings_panel_mouse(SDL_BUTTON_LEFT));  // (not choosing: a click is the menu's)
    // The pointer on the capture view's Cancel: a left click is that row's, a side button (Mouse 4) still the key
    down();
    selected("bind.7");
    confirm();
    selected("choice.0");  // Set key
    confirm();
    selected("capture.cancel");
    {
        ImGuiWindow *w = ImGui::GetCurrentContext()->NavWindow;
        ImRect r = ImGui::WindowRectRelToAbs(w, w->NavRectRel[0]);
        ImGui::GetIO().AddMousePosEvent(r.GetCenter().x, r.GetCenter().y);
        idle();
    }
    assert(!settings_panel_mouse(SDL_BUTTON_LEFT));
    assert(settings_panel_mouse(SDL_BUTTON_X1));
    idle();
    ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    idle();
    selected("bind.7");
    back();
    selected("keybinds");
    assert(settings_panel_dirty());
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    selected("save");
    confirm();
    assert(config_live_bind(BIND_B, 0) == SDL_SCANCODE_G && config_live_bind(BIND_B, 1) == KEY_MOUSE + SDL_BUTTON_MIDDLE);
    assert(config_live_bind(BIND_X, 0) == KEY_MOUSE + SDL_BUTTON_X1);
    press(ImGuiKey_Home);
    down_to("keybinds");
    confirm();
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    selected("bind.reset");
    confirm();
    back();
    selected("keybinds");
    // The Game actions screen: the tabs over the drawing (Hunt | Town and Hub | Menus | Keys) answer the mouse
    down();
    selected("actions");
    confirm();
    selected("act.enable");
    {
        auto *bw = ImGui::FindWindowByName("Settings##bind");
        assert(bw);
        float y = bw->Pos.y + ImGui::GetStyle().WindowPadding.y + bw->FontWindowScale * ImGui::GetFontSize();
        bool found = false;
        for (float x = bw->Pos.x + 60; x < bw->Pos.x + bw->Size.x - 60 && !found; x += 8) {
            io.AddMousePosEvent(x, y);
            idle();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            frame();
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            idle(4);
            found = ImGui::GetCurrentContext()->NavId == id("act.tab");  // (a tab click puts the focus on the list's Show row)
        }
        assert(found);  // (a tab of the drawing took a click)
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
        idle();
    }
    back();
    selected("actions");
    press(ImGuiKey_GamepadDpadUp);
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    confirm();
    assert(config_live_bind(BIND_B, 0) == SDL_SCANCODE_SPACE && !config_live_bind(BIND_B, 1));
    tab();
    selected("port");
    // Room types: the row exists and the last search's marked hubs are listed with their host names.
    down_to("room.type");
    selected("room.type");
    down_to("rooms.0");
    selected("rooms.0");
    down_to("rooms.1");
    selected("rooms.1");
    press(ImGuiKey_Home);
    selected("port");
    // Joining ongoing quests: one master switch for Late Join and the XTH fallback, then the F1 action.
    down_to("join.allow");
    selected("join.allow");
    down_to("livejoin.join");
    selected("livejoin.join");
    latejoin_open = true;
    confirm();  // LateJoin is open: the row points at the Quest Board and does not start XTH.
    assert(livejoin_requests == 0 && notices == 1);
    latejoin_open = false;
    confirm();  // otherwise the XTH fallback request is the one sent.
    assert(livejoin_requests == 1);
    press(ImGuiKey_Home);
    selected("port");
    press(ImGuiKey_GamepadL1);
    selected("controller");
    // The Forge menu's key (Keybinds; [Controls] ForgeMenuKey): Insert by default, the recomp's own keys refused, the
    // key chosen live once saved, Reset keybinds gives Insert back
    assert(config_live_forge_key() == SDL_SCANCODE_INSERT);
    down_to("keybinds");
    confirm();
    down_to("forge.key");
    confirm();
    selected("capture.cancel");
    assert(settings_panel_key(SDL_SCANCODE_F12));
    idle();
    selected("capture.cancel");  // (refused: still choosing)
    assert(settings_panel_key(SDL_SCANCODE_HOME));
    idle();
    selected("forge.key");
    back();
    selected("keybinds");
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    selected("save");
    confirm();
    assert(config_live_forge_key() == SDL_SCANCODE_HOME);
    press(ImGuiKey_Home);
    down_to("keybinds");
    confirm();
    down_to("bind.reset");
    confirm();
    back();
    selected("keybinds");
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    selected("save");
    confirm();
    assert(config_live_forge_key() == SDL_SCANCODE_INSERT && !settings_panel_dirty());
    press(ImGuiKey_Home);
    selected("controller");
    tab();
    tab();
    selected("code.join");  // (the Friends tab: Session code is disabled without a hub)
    tab();
    selected("sync");  // (the Hub heading first)
    down_to("acceptmodded");
    selected("acceptmodded");
    down_to("rewards.hold");
    // The HP presets: two buttons on one line; left / right go between them, up / down treat the line as one row
    down();
    selected("hp.preset.1");  // (the HP heading passed)
    press(ImGuiKey_GamepadDpadRight);
    selected("hp.preset.2");
    down();
    selected("hp.0");
    press(ImGuiKey_GamepadDpadUp);
    selected("hp.preset.1");  // (up onto the line: its left button)
    down();
    selected("hp.0");  // (down from the left button: past the right one)
    press(ImGuiKey_GamepadDpadUp);
    press(ImGuiKey_GamepadDpadRight);
    press(ImGuiKey_GamepadDpadUp);
    selected("rewards.hold");  // (up from the right button: past the left one)
    down();
    press(ImGuiKey_GamepadDpadRight);
    assert(!settings_panel_dirty());
    confirm();  // Rebalanced
    selected("hp.preset.2");
    assert(settings_panel_dirty());
    press(ImGuiKey_GamepadFaceUp);  // (Y saves)
    {
        Config e = config_editable();
        assert(e.hp.scale[0] == .74f && e.hp.scale[1] == 1.f && e.hp.scale[2] == 1.26f && e.hp.scale[3] == 1.48f);
    }
    press(ImGuiKey_Home);
    down_to("hp.preset.1");
    confirm();  // Original
    press(ImGuiKey_GamepadFaceUp);
    for (float v : config_editable().hp.scale)
        assert(v == 1.f);
    tab();
    selected("mods.open.forge");
    confirm();
    selected("mod.Aaa");
    // The Mods tab: the conflict scan runs on another thread; Aaa and Bbb both replace a.bin
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    idle();
    {
        ImRect a = focused_row_rect("mod.Aaa");
        down(2);
        ImRect c = focused_row_rect("mod.Ccc");
        ImVec2 after_c(c.GetCenter().x, c.Max.y - 3);
        drag_mod(a, after_c, true);
        drag_mod(a, ImVec2(a.Min.x - 10, c.GetCenter().y));
        assert(opened && !settings_panel_dirty());
        drag_mod(a, after_c);
        assert(settings_panel_dirty());
        ImRect moved = focused_row_rect("mod.Aaa");
        assert(moved.Min.y > a.Max.y);
        press(ImGuiKey_GamepadFaceUp);
        ModEntry list[MODS_MAX];
        assert(mods_installed(list, MODS_MAX) == 4);
        assert(!strcmp(list[0].name, "Bbb") && !strcmp(list[1].name, "Ccc") && !strcmp(list[2].name, "Aaa"));
        assert(!list[3].on && !settings_panel_dirty());
        press(ImGuiKey_Home);
        ImRect first = focused_row_rect("mod.Bbb");
        down(2);
        drag_mod(focused_row_rect("mod.Aaa"), ImVec2(first.GetCenter().x, first.Min.y + 3));
        selected("mod.Aaa");
        press(ImGuiKey_GamepadFaceUp);
        press(ImGuiKey_Home);
        a = focused_row_rect("mod.Aaa");
        click_at(a.GetCenter().x, a.GetCenter().y);
        selected("choice.0");
        assert(!settings_panel_mod_grip(a.Min.x + 5, a.GetCenter().y));
        back();
        clear_mouse();
        selected("mod.Aaa");
    }
    down(4);  // (Aaa, Bbb, Ccc, then _Ddd that is off)
    selected("mods.conflicts");  // one row for them all
    down();
    selected("mods.rescan");  // (the suggested order is the one it has: Aaa changes more files, so Bbb comes after)
    // Forge is built in: "Open the Forge menu" must stay available even when no plugin started (test stubs return 0).
    down_to("mods.forge");
    selected("mods.forge");
    confirm();
    assert(settings_panel_take_forge());
    press(ImGuiKey_Home);
    down();
    selected("mod.Bbb");
    confirm();
    down();  // Move up
    confirm();
    selected("mod.Bbb");
    assert(settings_panel_dirty());
    press(ImGuiKey_Home);
    selected("mod.Bbb");
    down(5);  // (Bbb, Aaa, Ccc, _Ddd, the conflict)
    selected("mods.suggest");  // Bbb now wins over the bigger Aaa: the order is suggested back
    confirm();
    press(ImGuiKey_Home);
    selected("mod.Aaa");
    down(2);
    selected("mod.Ccc");
    press(ImGuiKey_GamepadDpadLeft);  // off
    assert(settings_panel_dirty());
    press(ImGuiKey_End);
    selected("mods.forge.back");
    confirm();
    selected("mods.open.forge");
    down(2);
    selected("save");
    confirm();
    assert(!settings_panel_dirty());
    {
        std::ifstream in("obj/settings-test/mods/load_order.txt");
        std::string list((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        assert(list.find("\nAaa\nBbb\n") != std::string::npos);
        assert(list.find("\nCcc\n") == std::string::npos && list.find("# off: Ccc\n") != std::string::npos);
        assert(list.find("\n_Ddd\n") == std::string::npos);
    }
    // The Forge menu's size (the end of the tab): used as set while the menu is open, saved with Save
    assert(settings_panel_forge_scale() == 100);
    press(ImGuiKey_Home);
    confirm();
    down_to("mods.forge.scale");
    press(ImGuiKey_GamepadDpadRight);
    assert(settings_panel_forge_scale() == 110 && config_editable().forge_scale == 100 && settings_panel_dirty());
    press(ImGuiKey_End);
    selected("mods.forge.back");
    confirm();
    selected("mods.open.forge");
    down(2);
    selected("save");
    confirm();
    assert(config_editable().forge_scale == 110 && !settings_panel_dirty());
    press(ImGuiKey_Home);
    confirm();
    down_to("mods.forge.scale");
    press(ImGuiKey_GamepadDpadLeft);
    press(ImGuiKey_End);
    selected("mods.forge.back");
    confirm();
    selected("mods.open.forge");
    down(2);
    selected("save");
    confirm();
    assert(config_editable().forge_scale == 100 && !settings_panel_dirty());
    // Choosing which of two conflicting mods is used moves it below the other
    press(ImGuiKey_Home);
    confirm();
    down(4);  // (Aaa, Bbb, then the off ones _Ddd and Ccc)
    selected("mods.conflicts");
    confirm();
    selected("mods.conflict.0");
    confirm();
    selected("choice.1");  // (Use Bbb, the one used now)
    press(ImGuiKey_GamepadDpadUp);
    selected("choice.0");  // Use Aaa
    confirm();
    selected("mods.conflict.0");
    down();
    selected("conflicts.back");
    confirm();
    selected("mods.conflicts");
    assert(settings_panel_dirty());
    press(ImGuiKey_End);
    selected("mods.forge.back");
    confirm();
    selected("mods.open.forge");
    down(2);
    selected("save");
    confirm();
    {
        std::ifstream in("obj/settings-test/mods/load_order.txt");
        std::string list((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        assert(list.find("\nBbb\nAaa\n") != std::string::npos);
    }
    // A mod that is off keeps its place in the list: turned on again, it loads where it was
    {
        ModEntry order[] = {{"Bbb", true}, {"Ccc", false}, {"Aaa", true}, {"_Ddd", false}};
        char error[256];
        assert(mods_save_order(order, 4, error, sizeof error));
        ModEntry list[MODS_MAX];
        assert(mods_installed(list, MODS_MAX) == 4);
        for (int i = 0; i < 4; i++)
            assert(!strcmp(list[i].name, order[i].name) && list[i].on == order[i].on);
    }
    // A mod folder added after the Mods tab saved loads (on), after the ones it lists
    put("obj/settings-test/mods/Eee/romfs/e.bin", "5");
    {
        ModEntry list[MODS_MAX];
        int n = mods_installed(list, MODS_MAX);
        assert(n == 5);
        const char *want[] = {"Bbb", "Ccc", "Aaa", "_Ddd", "Eee"};
        const bool on[] = {true, false, true, false, true};
        for (int i = 0; i < n; i++)
            assert(!strcmp(list[i].name, want[i]) && list[i].on == on[i]);
    }
    fs::remove_all("obj/settings-test/mods/Eee");
    tab();
    selected("cheats.add");  // (the Cheats tab: Add a cheat, then the cheats)
    // The list read again with the menu open (Reload mods): an unsaved change stays with its cheat, not its place
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    selected("cheat.2");
    confirm();
    assert(settings_panel_dirty());
    cheat_list = {{"Master", true}, {"Second", true}, {"New", true}, {"Newer", true}};
    cheats_rescan();
    idle();
    press(ImGuiKey_GamepadFaceUp);  // (saves)
    assert(!settings_panel_dirty());
    assert(cheat_list[0].on && !cheat_list[1].on && cheat_list[2].on && cheat_list[3].on);
    tab();
    selected("language");
    tab();
    selected("touch.enable");  // (the Touch tab comes after Menu Options; Display follows it)
    tab();
    selected("display.mode");
    tab();
    selected("volume");
    confirm();
    selected("volume");
    press(ImGuiKey_GamepadDpadLeft);
    assert(settings_panel_dirty());
    settings_panel_request_back();
    idle();
    selected("dialog.cancel");
    back();
    selected("volume");
    settings_panel_request_close();
    idle();
    selected("dialog.cancel");
    assert(!requested);
    back();
    selected("volume");
    // Former save/discard shortcuts do nothing, including while held.
    io.AddKeyEvent(ImGuiKey_GamepadFaceLeft, true);
    idle(50);
    assert(!ImGui::GetCurrentContext()->NavWindowingTarget);
    io.AddKeyEvent(ImGuiKey_GamepadFaceLeft, false);
    idle();
    assert(settings_panel_dirty());
    press(ImGuiKey_GamepadFaceUp);  // (Y, the top face button, saves)
    assert(!settings_panel_dirty());
    assert(config_editable().volume == 99);
    selected("reset");  // (as after Save)
    press(ImGuiKey_Home);
    selected("volume");
    press(ImGuiKey_GamepadDpadRight);  // (100 again, not saved)
    assert(settings_panel_dirty());
    press(ImGuiKey_End);
    selected("reset");
    press(ImGuiKey_GamepadDpadUp);
    selected("save");
    confirm();
    assert(!settings_panel_dirty());
    assert(config_editable().volume == 100);
    press(ImGuiKey_Home);
    selected("volume");
    press(ImGuiKey_GamepadDpadLeft);
    back();
    selected("dialog.cancel");
    down(2);
    confirm();
    assert(!opened);
    assert(config_editable().volume == 100);
    frame();
    opened = true;
    idle();
    selected("volume");
    tab();
    tab();
    selected("port");
    confirm();
    selected("port");
    press(ImGuiKey_GamepadDpadRight);
    assert(settings_panel_dirty());
#ifdef _WIN32
    _putenv_s("MHGU_CONFIG", "missing-settings-parent/panel.ini");
#else
    setenv("MHGU_CONFIG", "missing-settings-parent/panel.ini", 1);
#endif
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    selected("save");
    confirm();
    assert(settings_panel_dirty());
    assert(config_editable().ldn_port == 39500);
#ifdef _WIN32
    _putenv_s("MHGU_CONFIG", "obj/settings-test/panel-settings.ini");
#else
    setenv("MHGU_CONFIG", "obj/settings-test/panel-settings.ini", 1);
#endif
    back();
    selected("dialog.cancel");
    down(2);
    confirm();
    assert(!opened);
    frame();
    opened = true;
    idle();
    selected("port");
    down();
    selected("hosts");
    confirm();
    selected("key.0");
    io.AddInputCharactersUTF8("localhost:39500");
    idle();
    settings_panel_request_close();
    idle();
    selected("dialog.cancel");
    assert(settings_panel_dirty());
    back();
    selected("key.0");
    back();
    selected("hosts");
    assert(!settings_panel_dirty());
    settings_panel_request_close();
    idle();
    selected("dialog.cancel");
    down();
    confirm();
    assert(requested == 1);
    back();
    selected("hosts");
    requested = 0;
    tab();
    tab();
    tab();
    tab();
    tab();  // (Friends, Misc, Mods, Cheats, Menu Options)
    selected("language");
    // The menu's confirm button (Menu controls): saved, it applies to the menu right away
    down(4);  // (theme, scale, detach, menu.confirm)
    selected("menu.confirm");
    press(ImGuiKey_GamepadDpadRight);
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    selected("save");
    confirm();
    assert(config_live_menu_confirm() == MENU_CONFIRM_SOUTH);
    assert(config_editable().face_buttons == FACE_POSITION);
    assert(!config_restart_required(&baseline));
    press(ImGuiKey_Home);
    down(4);
    selected("menu.confirm");
    press(ImGuiKey_GamepadDpadLeft);
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    confirm();
    assert(config_live_menu_confirm() == MENU_CONFIRM_ORIGINAL);
    press(ImGuiKey_Home);
    selected("language");
    // Save folder (PC): Choose folder opens the system's picker, whose folder lands in the draft; Save keeps it
    down(9);  // (theme, scale, detach, menu.confirm, icons, confirm.exit, updates, update.notice, bonus)
    selected("bonus");
    down();
    selected("save.location");
    down();
    selected("save.location.pick");
    confirm();
    assert(import_requested == 4);
    picked_folder = "/games/MHGU saves";
    idle();
    picked_folder = "/bad;folder";  // (the settings file can't hold it: not taken)
    idle();
    down();
    selected("save.location.reset");  // (enabled now: a folder is set)
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    selected("save");
    confirm();
    assert(!strcmp(config_editable().save_location, "/games/MHGU saves"));
    { Config saved = config_editable(); assert(config_restart_required(&saved)); }
    press(ImGuiKey_Home);
    down_to("save.location.reset");
    confirm();
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    confirm();
    assert(!config_editable().save_location[0]);
    press(ImGuiKey_Home);
    down_to("save.location.pick");
    down();
    selected("backups");  // (Use the default folder: disabled again, skipped)
    down_to("restart");
    confirm();
    selected("dialog.cancel");
    back();
    selected("restart");
    confirm();
    down();
    confirm();
    assert(requested == 2);
    back();
    requested = 0;
    opened = false;
    frame();
    baseline = config_editable();
    io.DisplaySize = ImVec2(640, 480);
    baseline.menu_scale = 200;
    baseline.language = 1;
    config_store_loaded(&baseline);
    opened = true;
    idle();
    auto *w = ImGui::FindWindowByName("Settings##main");
    assert(w->Size.x <= io.DisplaySize.x);
    assert(w->ContentSize.x <= w->InnerRect.GetWidth() + 1);
    float top = w->Pos.y;
    tab_to("sync", ImGuiKey_GamepadL1);  // (Misc: the Hub heading first)
    down_to("hp.advanced");
    confirm();
    idle();
    assert(w->Pos.y == top);
    press(ImGuiKey_End);
    selected("reset");
    idle(12);
    assert(w->Scroll.y > 0);
    press(ImGuiKey_GamepadDpadUp);
    selected("hp.add");
    confirm();
    assert(settings_panel_dirty());
    down(5);
    confirm();
    selected("hp.add");
    assert(!settings_panel_dirty());
    press(ImGuiKey_Home);
    press(ImGuiKey_GamepadDpadRight);
    press(ImGuiKey_End);
    selected("reset");
    confirm();
    selected("dialog.cancel");
    down();
    confirm();
    selected("reset");
    assert(!settings_panel_dirty());
    // The Friends switches: each one turns Save on, and switching it back turns it off again
    press(ImGuiKey_GamepadL1);  // (Friends)
    press(ImGuiKey_Home);
    for (const char *name : {"friend.requests", "friend.online", "friend.hubs"}) {
        down_to(name);
        confirm();
        assert(settings_panel_dirty());
        confirm();
        assert(!settings_panel_dirty());
    }
    press(ImGuiKey_Home);
    down_to("friend.status");  // (Your status: Online -> Do not disturb and back)
    press(ImGuiKey_GamepadDpadRight);
    assert(settings_panel_dirty());
    press(ImGuiKey_GamepadDpadLeft);
    assert(!settings_panel_dirty());
    io.DisplaySize = ImVec2(640, 480);
    idle(12);
    assert(w->Size.x <= 640);
    assert(w->Size.y <= 480);
    assert(w->ContentSize.x <= w->InnerRect.GetWidth() + 1);
    tab_to("volume", ImGuiKey_GamepadL1);  // (Graphics & Audio)
    down_to("fsr");
    confirm();
    assert(settings_panel_dirty());
    down();
    selected("fsr.method");
    press(ImGuiKey_GamepadDpadRight);  // FSR 3.1 -> SGSR 2
    down();
    selected("fsr.quality");
    press(ImGuiKey_GamepadDpadRight);
    press(ImGuiKey_End);
    press(ImGuiKey_GamepadDpadUp);
    selected("save");
    confirm();
    assert(config_editable().fsr == 1);
    assert(config_editable().upscaler_method == UPSCALER_SGSR2);
    assert(config_editable().fsr_quality == FSR_QUALITY);
    Config fsr_saved = config_editable();
    assert(config_restart_required(&fsr_saved));
    opened = false;
    frame();
    g_config.fsr = 1;
    opened = true;
    idle();
    selected("volume");
    assert(!settings_panel_dirty()); // FSR-owned AA rows are disabled, not misleading live toggles.
    idle(20);
    float pinned_bottom = pinned_content_bottom();
    float pinned_top = pinned_content_top();
    press(ImGuiKey_End);
    idle(40);
    selected("reset");
    auto *root = ImGui::FindWindowByName("Settings##main");
    assert(root->Scroll.y > 0);
    assert(pinned_content_bottom() == pinned_bottom); // Guide position does not follow the scroll.
    assert(pinned_content_top() == pinned_top);
    assert(ImGui::WindowRectRelToAbs(root, root->NavRectRel[ImGuiNavLayer_Main]).Max.y <= pinned_bottom + 1);
    press(ImGuiKey_Home);
    idle(40);
    selected("volume");
    assert(pinned_content_bottom() == pinned_bottom);
    assert(pinned_content_top() == pinned_top);
    assert(ImGui::WindowRectRelToAbs(root, root->NavRectRel[ImGuiNavLayer_Main]).Min.y >= pinned_top - 1);
    press(ImGuiKey_End);
    idle(20);
    float font = root->FontRefSize;
    io.AddMousePosEvent(root->Pos.x + ImGui::GetStyle().WindowPadding.x + font * 2.6f,
                        root->Pos.y + ImGui::GetStyle().WindowPadding.y + font * .8f);
    idle();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMouseButtonEvent(0, false);
    idle(8);
    selected("display.mode"); // Pinned tabs remain clickable when the option list is scrolled.
    press(ImGuiKey_GamepadR1);
    selected("volume");
    opened = false;
    frame();
    assert(!settings_panel_dirty());

    // ---- The Touch tab, and the touch-friendly menu while Touch controls is on ----
    {
        // (a clean default configuration: English, 100% scale, Touch controls off, at 1280x720)
        remove("obj/settings-test/panel-settings.ini");
        remove("obj/settings-test/touch.txt");
        io.DisplaySize = ImVec2(1280, 720);
        {
            Config fresh = config_defaults();
            config_store_loaded(&fresh);
            config_runtime_init(&fresh);
        }
        opened = true;
        idle(4);
        root = ImGui::FindWindowByName("Settings##main");
        float font = root->FontRefSize;
        assert(font > 0 && !settings_panel_dirty());
        // Touch is the last PC tab (after Menu Options): Display wraps after it, and backwards from Display is Touch
        tab_to("touch.enable", ImGuiKey_GamepadR1);
        assert(std::abs(focused_row_rect("touch.enable").GetHeight() - font * 2.1f) < 1.f);  // (normal rows: no touch)
        press(ImGuiKey_GamepadR1);
        selected("display.mode");
        press(ImGuiKey_GamepadL1);
        selected("touch.enable");
        // Touch controls off: Customize layout and Reset layout are disabled and navigation skips them
        down_to("combo.name.5");
        down_to("combo.key.5");  // (the trigger rows)
        down();  // past the disabled actions and Save
        selected("reset");
        assert(!touch_edit_active());
        // Turning Touch controls on in the draft switches the menu to its touch-friendly layout at once
        press(ImGuiKey_Home);
        selected("touch.enable");
        confirm();
        assert(settings_panel_dirty());
        idle();
        assert(std::abs(focused_row_rect("touch.enable").GetHeight() - font * 2.7f) < 1.f);  // (larger rows)
        // Icon set: left / right step it, Confirm opens the dropdown, a tap on a choice picks it
        down();
        selected("touch.iconset");
        press(ImGuiKey_GamepadDpadRight);
        selected("touch.iconset");
        confirm();
        selected("choice.1");  // (White hand-drawn)
        auto *dropdown = ImGui::FindWindowByName("Settings##dropdown");
        assert(dropdown);
        {
            float sp = ImGui::GetStyle().ItemSpacing.y, row_h = std::ceil(font * 2.7f);
            float want = 4 * (row_h + sp) - sp + 2 * ImGui::GetStyle().WindowPadding.y;
            assert(std::abs(dropdown->Size.y - want) < 1.5f);  // (the dropdown's rows are the larger touch rows too)
            assert(!dropdown->ScrollbarY);                     // (and all four choices fit)
        }
        down();
        selected("choice.2");  // (Official)
        {
            ImRect cr = ImGui::WindowRectRelToAbs(dropdown, dropdown->NavRectRel[ImGuiNavLayer_Main]);
            click_at(cr.GetCenter().x, cr.GetCenter().y);
            clear_mouse();
        }
        selected("touch.iconset");
        // Icon look: the eight looks; Back with the dropdown open closes only the dropdown, then Confirm picks the last
        down();
        selected("touch.look");
        confirm();
        selected("choice.0");
        {
            auto *dd = ImGui::FindWindowByName("Settings##dropdown");
            float sp = ImGui::GetStyle().ItemSpacing.y, row_h = std::ceil(font * 2.7f);
            assert(dd && !dd->ScrollbarY);  // (all eight looks fit: the window's height uses the larger rows)
            assert(std::abs(dd->Size.y - (8 * (row_h + sp) - sp + 2 * ImGui::GetStyle().WindowPadding.y)) < 1.5f);
        }
        click_touch_footer(false, root);
        assert(opened);
        selected("touch.look");
        confirm();
        selected("choice.0");
        for (int i = 0; i < 7; i++)
            down();
        selected("choice.7");  // (08 Flat color, no fire)
        confirm();
        selected("touch.look");
        // Opacity: left steps it 100 -> 85, then the - / + buttons beside the row with the mouse (as taps arrive)
        down();
        selected("touch.opacity");
        press(ImGuiKey_GamepadDpadLeft);
        press(ImGuiKey_GamepadDpadLeft);
        press(ImGuiKey_GamepadDpadLeft);
        selected("touch.opacity");
        idle();
        assert(click_stepper("touch.opacity", "plus"));  // 85 -> 90
        selected("touch.opacity");
        assert(click_stepper("touch.opacity", "minus"));  // 90 -> 85
        selected("touch.opacity");
        assert(click_stepper("touch.opacity", "minus"));  // 85 -> 80
        selected("touch.opacity");
        clear_mouse();
        // Clicking a numeric row's body only focuses it (the value stays)
        press(ImGuiKey_Home);
        selected("touch.enable");
        down(3);
        selected("touch.opacity");
        idle();
        ImRect opacity_rect = focused_row_rect("touch.opacity");
        press(ImGuiKey_Home);
        selected("touch.enable");
        click_at(opacity_rect.Min.x + font * 2.f, opacity_rect.GetCenter().y);
        clear_mouse();
        selected("touch.opacity");
        down();
        selected("touch.floating_left");
        confirm();
        assert(!config_live_touch_floating_left());  // waits for Save
        // Camera speed (touch look): 1.0 -> 1.05 with right
        down();
        selected("touch.camera_speed");
        press(ImGuiKey_GamepadDpadRight);
        // Hide with controller (PC default off): toggled on here; a connected controller hides the controls at runtime
        down();
        selected("touch.hidewithcontroller");
        confirm();
        // Combined buttons: Combo 1 presses A+X and shows the custom name Heal
        down();
        selected("combo.buttons.0");
        confirm();
        selected("key.0");
        io.AddInputCharactersUTF8("a+x");
        idle();
        press(ImGuiKey_Enter);
        selected("combo.buttons.0");
        down();
        selected("combo.name.0");
        confirm();
        selected("key.0");
        io.AddInputCharactersUTF8("Heal");
        idle();
        press(ImGuiKey_Enter);
        selected("combo.name.0");
        // An invalid combination (A+Q) is refused by the keyboard: the row is kept, the keyboard stays open
        down();
        selected("combo.buttons.1");
        confirm();
        selected("key.0");
        io.AddInputCharactersUTF8("A+Q");
        idle();
        press(ImGuiKey_Enter);
        selected("key.0");
        back();  // (cancel: Combo 2 stays empty)
        selected("combo.buttons.1");
        // The pinned footer Save: enabled while there are changes, saves everything (and applies it live)
        click_touch_footer(true, root);
        assert(!settings_panel_dirty());
        assert(config_editable().touch_enable == 1 && config_live_touch_enable() == 1);
        assert(config_editable().touch_icon_set == 2 && config_live_touch_icon_set() == 2);
        assert(config_editable().touch_look == 7 && config_live_touch_look() == 7);
        assert(config_editable().touch_opacity == 80 && config_live_touch_opacity() == 80);
        assert(config_editable().touch_floating_left && config_live_touch_floating_left());
        assert(config_editable().touch_camera_speed > 1.0f &&
               config_live_touch_camera_speed() == config_editable().touch_camera_speed);
        assert(config_editable().touch_hide_with_controller && config_live_touch_hide_with_controller());
        assert(!strcmp(config_editable().touch_combo[0], "a+x") && !strcmp(config_editable().touch_combo_name[0], "Heal"));
        assert(!config_editable().touch_combo[1][0] && !config_editable().touch_combo_name[1][0]);
        {
            uint32_t mask = 0;
            char name[TOUCH_COMBO_NAME];
            config_live_touch_combo(0, &mask, name, sizeof name);
            assert(mask == ((1u << BTN_A) | (1u << BTN_X)) && !strcmp(name, "Heal"));
            config_live_touch_combo(1, &mask, name, sizeof name);
            assert(mask == 0 && !name[0]);
        }
        selected("reset");  // (as the Save row: saved, then Reset is focused)
        click_touch_footer(true, root);  // (nothing changed: Save is disabled and does nothing)
        assert(!settings_panel_dirty() && opened);
        // Android: pick game buttons instead of typing. Reopen a+x, tap A off and add L with the controller.
        io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
        press(ImGuiKey_Home);
        down_to("combo.buttons.0");
        confirm();
        assert(!io.WantTextInput);
        ImVec2 a = focused_row_rect("key.0").GetCenter();
        click_at(a.x, a.y);
        clear_mouse();
        down();
        selected("key.4");
        confirm();
        io.AddInputCharactersUTF8("q");  // stray keyboard text must not enter a combo
        idle();
        down_to("key.accept");
        confirm();
        selected("combo.buttons.0");
        down();
        selected("combo.name.0");
        confirm();
        assert(io.WantTextInput);  // SDL opens the phone's IME for the name only
        io.AddInputCharactersUTF8("回复");
        idle();
        ImVec2 caret = ImGui::GetCurrentContext()->PlatformImeData.InputPos;
        ImGui::ClearActiveID();  // as when Android hides the IME
        idle();
        assert(!io.WantTextInput);
        click_at(caret.x + 2, caret.y + 2);
        clear_mouse();
        assert(io.WantTextInput);
        press(ImGuiKey_Enter);
        selected("combo.name.0");
        assert(!io.WantTextInput);
        down();
        selected("combo.buttons.1");
        confirm();
        for (int i = 0; i < 16; ++i) {
            confirm();
            press(ImGuiKey_Tab);
        }
        selected("key.clear");
        down();
        selected("key.accept");
        confirm();
        assert(!config_editable().touch_combo[1][0]);  // still a draft
        click_touch_footer(true, root);
        assert(!strcmp(config_editable().touch_combo[0], "X+L"));
        assert(!strcmp(config_editable().touch_combo_name[0], "回复"));
        assert(touch_combo_mask(config_editable().touch_combo[1]) == 0xffff);
        press(ImGuiKey_Home);
        down_to("combo.buttons.1");
        confirm();
        down_to("key.clear");
        confirm();
        back();
        assert(!settings_panel_dirty());  // cancel discards Clear
        io.ConfigFlags &= ~ImGuiConfigFlags_IsTouchScreen;
        // Customize layout opens the editor; the overlay draws the editor while touch_edit_active() (the panel resumes
        // when it ends)
        press(ImGuiKey_Home);
        selected("touch.enable");
        down_to("touch.edit");
        confirm();
        assert(touch_edit_active() && touch_edit_layout() != nullptr);
        touch_edit_cancel();
        idle();
        assert(!touch_edit_active());
        selected("touch.edit");
        // Reset layout puts a custom touch.txt back to the defaults and removes it (it writes no config)
        {
            TouchLayout custom;
            touch_layout_defaults(&custom, touch_aspect());
            custom.ctl[TOUCH_CTL_A].x = .5f;
            custom.ctl[TOUCH_CTL_A].y = .5f;
            custom.ctl[TOUCH_CTL_A].hidden = true;
            assert(touch_layout_save(&custom));
            assert(fs::exists("obj/settings-test/touch.txt"));
        }
        down();
        selected("touch.reset");
        confirm();
        assert(!fs::exists("obj/settings-test/touch.txt"));
        {
            TouchLayout defaults, live = *touch_layout_current();
            touch_layout_defaults(&defaults, touch_aspect());
            for (int i = 0; i < touch_control_count(); i++) {
                assert(defaults.ctl[i].x == live.ctl[i].x && defaults.ctl[i].y == live.ctl[i].y);
                assert(defaults.ctl[i].size == live.ctl[i].size && defaults.ctl[i].hidden == live.ctl[i].hidden);
            }
            assert(!live.ctl[TOUCH_CTL_A].hidden && live.ctl[TOUCH_CTL_A].x != .5f);
        }
        assert(!settings_panel_dirty());
        selected("touch.reset");
        // Back in a subview goes back (Reset this tab's question) without closing the menu
        press(ImGuiKey_End);
        selected("reset");
        confirm();
        selected("dialog.cancel");
        click_touch_footer(false, root);
        assert(opened);
        selected("reset");
        // Back on the main view with nothing changed closes the panel
        click_touch_footer(false, root);
        assert(!opened);
        // Reopened, the saved Touch controls setting keeps the touch layout and the footer while the menu is open
        opened = true;
        idle(3);
        root = ImGui::FindWindowByName("Settings##main");
        selected("touch.enable");
        down(2);
        selected("touch.look");
        press(ImGuiKey_GamepadDpadRight);  // 7 -> 0 (draft)
        assert(settings_panel_dirty());
        // Back with unsaved changes shows the confirmation (Cancel, Save and close, Discard and close: tappable rows)
        click_touch_footer(false, root);
        assert(opened);
        selected("dialog.cancel");
        assert(settings_panel_confirming());
        down();
        selected("dialog.save");
        {
            ImRect r = focused_row_rect("dialog.save");
            click_at(r.GetCenter().x, r.GetCenter().y);
            clear_mouse();
        }
        assert(!opened);
        assert(config_editable().touch_look == 0 && config_live_touch_look() == 0);
        assert(!settings_panel_dirty());
        // Dirty again: Back, then Discard and close (a tap) drops the draft change and keeps the file's value
        opened = true;
        idle(3);
        root = ImGui::FindWindowByName("Settings##main");
        selected("touch.enable");
        down_to("touch.floating_left");
        confirm();
        assert(settings_panel_dirty() && config_live_touch_floating_left());
        press(ImGuiKey_Home);
        down(2);
        selected("touch.look");
        press(ImGuiKey_GamepadDpadRight);  // 0 -> 1 (draft)
        assert(settings_panel_dirty());
        click_touch_footer(false, root);
        assert(opened);
        selected("dialog.cancel");
        down(2);
        selected("dialog.discard");
        {
            ImRect r = focused_row_rect("dialog.discard");
            click_at(r.GetCenter().x, r.GetCenter().y);
            clear_mouse();
        }
        assert(!opened);
        assert(config_editable().touch_look == 0 && config_live_touch_look() == 0);
        assert(config_editable().touch_floating_left && config_live_touch_floating_left());
        assert(!settings_panel_dirty());
        // Finger drag scrolling: settings_panel_touch_scroll moves the list (down for positive pixels), clamped
        opened = true;
        idle(4);
        root = ImGui::FindWindowByName("Settings##main");
        tab_to("volume", ImGuiKey_GamepadL1);  // (Graphics & Audio, taller than the 720px window)
        idle(8);
        assert(root->ScrollMax.y > 0.f);
        float start_y = root->Scroll.y;
        settings_panel_touch_scroll(160.f);
        idle(3);
        assert(root->Scroll.y > start_y + 100.f);
        float after_one = root->Scroll.y;
        settings_panel_touch_scroll(40.f);
        settings_panel_touch_scroll(40.f);  // (accumulated)
        idle(3);
        assert(root->Scroll.y > after_one + 50.f);
        settings_panel_touch_scroll(-100000.f);
        idle(3);
        assert(root->Scroll.y == 0.f);
        settings_panel_touch_scroll(1000000.f);
        idle(3);
        assert(root->Scroll.y >= root->ScrollMax.y - 1.f);
        // Not while a dropdown is open (the drag is consumed and the list stays put)
        press(ImGuiKey_Home);
        selected("volume");
        down_to("fps");
        confirm();
        selected("choice.1");
        float open_y = root->Scroll.y;
        settings_panel_touch_scroll(120.f);
        idle(3);
        assert(root->Scroll.y == open_y);
        back();
        selected("fps");
        idle(2);
        settings_panel_touch_scroll(120.f);
        idle(3);
        assert(root->Scroll.y > open_y);
        // Android landscape: keep phone sizing and the footer even without virtual controls.
        opened = false;
        frame();
        Config phone = config_defaults();
        phone.touch_enable = 0;
        phone.language = 2;
        config_store_loaded(&phone);
        config_runtime_init(&phone);
        io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
        io.DisplaySize = ImVec2(3168, 1440);
        ImGui::GetStyle().FontScaleDpi = 2.f;
        opened = true;
        idle(6);
        tab_to("display.mode");
        idle(5);
        assert(root->Size.x > 2850 && root->Size.y > 1320 && root->FontRefSize >= 42.f);
        assert(pinned_content_bottom() - pinned_content_top() >= 4 * root->FontRefSize * 2.7f);
        down_to("fov");
        ImRect fov = focused_row_rect("fov");
        assert(fov.GetHeight() >= 115 && fov.Max.y <= pinned_content_bottom() + 1);
        click_at(fov.Max.x - 110, fov.GetCenter().y);
        assert(settings_panel_dirty());
        click_touch_footer(true, root);
        assert(config_editable().fov > phone.fov && !settings_panel_dirty());
        // A pending counter enables the layout editor without enabling the virtual gamepad or saving the switch.
        tab_to("volume");
        down_to("show.fps");
        confirm();
        assert(settings_panel_counters().fps && !config_show_fps());
        tab_to("touch.enable", ImGuiKey_GamepadL1);
        down_to("touch.edit");
        confirm();
        assert(touch_edit_active() && !config_live_touch_enable());
        touch_edit_cancel();
        idle();
        tab_to("volume");
        down_to("show.fps");
        confirm();
        assert(!settings_panel_counters().fps && !settings_panel_dirty());
        tab_to("language", ImGuiKey_GamepadL1);
        confirm();
        auto *choices = ImGui::FindWindowByName("Settings##dropdown");
        assert(choices && choices->ScrollMax.y > 0.f);
        assert(choices->Pos.y + choices->Size.y < touch_footer_center(true).y - root->FontRefSize);
        open_y = root->Scroll.y;
        settings_panel_touch_scroll(100000.f);
        idle(3);
        assert(choices->Scroll.y >= choices->ScrollMax.y - 1.f && root->Scroll.y == open_y);
        settings_panel_touch_scroll(-100000.f);
        idle(3);
        assert(choices->Scroll.y == 0 && root->Scroll.y == open_y);
        back();
        click_touch_footer(false, root);
        assert(!opened);
        ImGui::GetStyle().FontScaleDpi = 1.f;
        io.ConfigFlags &= ~ImGuiConfigFlags_IsTouchScreen;
        // Touch mode at 200% in a 640x480 viewport: the larger rows, wrapped tabs and the footer still fit and work
        opened = false;
        frame();
        {
            Config small = config_defaults();
            small.menu_scale = 200;
            small.language = 1;
            small.touch_enable = 1;
            config_store_loaded(&small);
            config_runtime_init(&small);
        }
        io.DisplaySize = ImVec2(640, 480);
        opened = true;
        idle(6);
        root = ImGui::FindWindowByName("Settings##main");
        assert(root->Size.x <= 640 && root->Size.y <= 480);
        assert(root->ContentSize.x <= root->InnerRect.GetWidth() + 1);
        assert(!settings_panel_dirty());
        float big = root->FontRefSize;
        tab_to("touch.enable", ImGuiKey_GamepadL1);  // (Display -> Touch, backwards)
        assert(std::abs(focused_row_rect("touch.enable").GetHeight() - std::ceil(big * 2.7f)) < 1.f);
        click_touch_footer(false, root);  // (Back on the main view, nothing changed)
        assert(!opened);
        // The phone's largest scale must still leave a scrollable list on a short screen.
        frame();
        io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
        opened = true;
        idle(6);
        assert(pinned_content_bottom() - pinned_content_top() >= root->FontRefSize * 2.7f);
        settings_panel_touch_scroll(100000.f);
        idle(4);
        assert(root->ScrollMax.y > 0 && root->Scroll.y >= root->ScrollMax.y - 1.f);
        click_touch_footer(false, root);
        assert(!opened);
        io.ConfigFlags &= ~ImGuiConfigFlags_IsTouchScreen;
        // (cleanup: close and back to the defaults)
        frame();
        remove("obj/settings-test/panel-settings.ini");
        remove("obj/settings-test/touch.txt");
        {
            Config done = config_defaults();
            config_store_loaded(&done);
            config_runtime_init(&done);
        }
    }
    // The list owns ordering and toggles. Settings and the read-only report are separate subviews.
    {
        rm_ui_bind(&rm_fake_ops);
        opened = true;
        idle(4);
        tab_to("display.mode", ImGuiKey_GamepadL1);
        tab();
        tab();
        tab();
        tab();
        tab();
        tab();  // Mods page
        selected("mods.open.forge");
        down();
        selected("mods.open.runtime");
        confirm();
        selected("rm.manage:priority:0");
        confirm();
        down();
        selected("choice.1");  // Settings
        confirm();
        selected("rm.test.flag");
        assert(!rm_toggles);
        down();
        selected("rm-group.test:advanced.more");
        down();
        selected("rm.settings.back");
        press(ImGuiKey_GamepadDpadUp);
        selected("rm-group.test:advanced.more");
        confirm();
        assert(!settings_panel_dirty());
        down();
        selected("rm.test.mode");
        // test / advanced.more is open. test.advanced / more must start closed.
        rm_second_settings = true;
        back();
        down();
        selected("rm.manage:priority:1");
        confirm();
        down();
        confirm();
        selected("rm-group.test.advanced:more");
        down();
        selected("rm.settings.back");
        press(ImGuiKey_GamepadDpadUp);
        confirm();
        down();
        selected("rm.test.advanced.flag");
        press(ImGuiKey_GamepadDpadUp);
        confirm();  // Closing the second group must leave the first open.
        back();
        rm_second_settings = false;
        press(ImGuiKey_GamepadDpadUp);
        selected("rm.manage:priority:0");
        confirm();
        down();
        confirm();
        down();
        down();
        selected("rm.test.mode");
        assert(!settings_panel_dirty());
        press(ImGuiKey_GamepadDpadUp);
        press(ImGuiKey_GamepadDpadLeft);
        selected("rm-group.test:advanced.more");
        down();
        selected("rm.settings.back");
        press(ImGuiKey_GamepadDpadUp);
        press(ImGuiKey_GamepadDpadRight);
        assert(!settings_panel_dirty());
        press(ImGuiKey_GamepadDpadUp);
        selected("rm.test.flag");
        press(ImGuiKey_GamepadDpadLeft);  // On -> Off
        assert(rm_bool_cur == 0);
        assert(settings_panel_dirty());
        down();
        selected("rm-group.test:advanced.more");
        down();
        selected("rm.test.mode");
        confirm();
        selected("choice.0");  // Alpha (the current choice gets the focus first)
        down();
        selected("choice.1");  // Beta
        confirm();
        idle();
        assert(rm_choice_cur == 1);
        assert(settings_panel_dirty());
        io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
        idle(5);
        back();
        selected("rm.manage:priority:0");
        ImRect first = focused_row_rect("rm.manage:priority:0");
        down();
        ImRect second = focused_row_rect("rm.manage:priority:1");
        drag_mod(first, ImVec2(second.GetCenter().x, second.Max.y - 3));
        selected("rm.manage:priority:0");
        assert(rm_reverse && !rm_toggles && settings_panel_dirty());
        down();
        selected("rm.manage");
        down();
        selected("rm.manage:save");
        down();
        selected("rm.list.back");
        press(ImGuiKey_GamepadDpadUp);
        selected("rm.manage:save");
        confirm();
        assert(rm_saves == 1 && !settings_panel_dirty());
        press(ImGuiKey_Home);
        selected("rm.manage:priority:1");
        confirm();
        press(ImGuiKey_End);
        selected("choice.2");  // no Settings for this mod
        press(ImGuiKey_Home);
        confirm();
        assert(rm_toggles == 1);
        down_to("rm.manage");
        confirm();
        selected("rm.manage.order.0");
        confirm();
        assert(rm_toggles == 1);
        down();
        selected("rm.manage.back");
        confirm();
        io.ConfigFlags &= ~ImGuiConfigFlags_IsTouchScreen;
        idle();
        selected("rm.manage");
        press(ImGuiKey_Home);
        down();
        selected("rm.manage:priority:0");
        confirm();
        down();
        confirm();
        assert(rm_toggles == 1);
        down(3);
        selected("rm.test.text");
        confirm();  // opens the keyboard view
        selected("key.0");
        back();     // close it without changing
        idle();
        selected("rm.test.text");
        down();
        selected("rm.test.rate");
        press(ImGuiKey_GamepadDpadRight);  // 1.5 + 0.5
        assert(rm_float_cur == 2.0);
        idle(4);
        ImRect rate = focused_row_rect("rm.test.rate");
        float cy = rate.GetCenter().y;
        click_at(rate.Min.x + 10, cy);  // label just focuses
        assert(rm_float_cur == 2.0);
        io.AddMousePosEvent(rate.GetCenter().x, cy);
        idle();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        idle();
        io.AddMousePosEvent(rate.Min.x + rate.GetWidth() * .68f, cy);
        idle();
        assert(rm_float_cur > 0 && rm_float_cur < 10 && std::floor(rm_float_cur * 2) == rm_float_cur * 2);
        io.AddMousePosEvent(rate.Max.x + 5, cy);
        idle();
        assert(rm_float_cur == 10);
        io.AddMousePosEvent(rate.Min.x - 5, cy);
        idle();
        assert(rm_float_cur == 0);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        idle();
        clear_mouse();
        selected("rm.test.rate");
        press(ImGuiKey_RightArrow);
        assert(rm_float_cur == .5);
        confirm();  // precise entry also works from a controller
        selected("key.0");
        io.AddInputCharactersUTF8("11");
        idle();
        press(ImGuiKey_Enter);
        selected("key.0");
        assert(rm_float_cur == .5);
        back();
        idle(4);
        rate = focused_row_rect("rm.test.rate");
        float digit = rate.Max.x - rate.GetHeight() * 1.6f;
        click_at(digit, rate.GetCenter().y);
        selected("key.0");
        io.AddInputCharactersUTF8("3.125");
        idle();
        press(ImGuiKey_Enter);
        idle(4);
        selected("rm.test.rate");
        assert(rm_float_cur == 3.125);
        rate = focused_row_rect("rm.test.rate");
        click_at(rate.Max.x - rate.GetHeight() * .45f, rate.GetCenter().y);
        assert(rm_float_cur == 1.5 && rm_bool_cur == 0 && rm_choice_cur == 1);
        clear_mouse();
        down();
        selected("rm.test.run");
        confirm();
        assert(rm_runs == 1);
        press(ImGuiKey_GamepadFaceUp);  // Y saves from the detail page
        idle();
        assert(rm_saves == 2 && !settings_panel_dirty());
        assert(rm_bool_cur == 0 && rm_choice_cur == 1);
        press(ImGuiKey_End);
        selected("rm.settings.back");
        confirm();
        selected("rm.manage:priority:0");
        press(ImGuiKey_End);
        selected("rm.list.back");
        confirm();
        selected("mods.open.runtime");
        press(ImGuiKey_End);
        selected("reset");
        confirm();
        selected("dialog.cancel");
        down();
        selected("dialog.reset");
        confirm();
        idle();
        assert(rm_resets == 1);
        assert(rm_bool_cur == 1 && rm_choice_cur == 0);
        assert(settings_panel_dirty());
        back();
        selected("dialog.cancel");
        down(2);
        confirm();  // Discard and close
        idle();
        assert(rm_discards == 1);
        assert(rm_bool_cur == 0 && rm_choice_cur == 1);
        assert(!settings_panel_dirty());
        assert(!opened);
        rm_ui_bind(nullptr);
        frame();
    }
    ImGui::DestroyContext();
    remove("obj/settings-test/panel-settings.ini");
    puts("settings panel: inline numbers, explicit Save/Reset, Back guide, dirty discard, focus, layout, Touch tab "
         "and touch-friendly controls OK");
}
