// Forge's ImGui overlay: its "forge" window (About, Loaded Plugins, Plugin UI: each plugin's settings) and whatever
// plugins draw every frame. On the console Forge draws it with its own NVN renderer onto the image about to be shown;
// here Dear ImGui's Vulkan backend draws it into the window image, over the game (runtime/nvn/vulkan/device.c).
//
// Threads:
//   - the game's thread builds the frame (runtime/forge.c's frame update, after the plugins' forge_onUpdate): the
//     plugins' ImGui code runs there (their calls: runtime/forge_imgui.c); texture uploads too, under the Vulkan lock
//   - the render thread draws a copy of the last frame's draw lists (taken under a lock of its own, so it never
//     waits for plugin code)
//   - the host's main thread passes input on: while the menu is open, keyboard and mouse go to ImGui, and the
//     controller moves through the menu (runtime/host_input.c then gives the game none)
// The menu opens and closes with [Controls] ForgeMenuKey (Insert by default; Numpad 0 with Num Lock off counts as Insert:
// some keyboards have no Insert key of their own). Forge's own config.ini [menu] key is not used (runtime/forge.c).
// With a controller alone (an Android TV box): the settings' Mods tab opens it, over the settings, which wait under
// it (g_forge_over); Cancel in the Forge window (nothing else to cancel) or Start + Back closes it, back to them.
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cstdarg>
#include <cmath>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#ifdef MHGU_CLOUD_PC
#include "cloud_panel.h"
#endif
#include "mod_native.h"
#include "runtime_mod.h"
#include "imgui.h"
#include "imgui_internal.h"  // (the Forge window's Cancel: ImGui's active item, popups and nav window)
// stb_truetype's own copy (ImGui's is static to imgui_draw.cpp): a font file is checked with it before ImGui gets it,
// since ImGui stops the program on one it can't read (font_merge)
namespace font_check {
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#endif
#include "imstb_truetype.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
#undef STB_TRUETYPE_IMPLEMENTATION
#undef STBTT_STATIC
}  // namespace font_check
#ifndef MHGU_NULL_BACKEND
#include "backends/imgui_impl_vulkan.h"
#else  // (no renderer: no overlay)
struct ImGui_ImplVulkan_InitInfo { int unused; };
static void ImGui_ImplVulkan_NewFrame() {}
static void ImGui_ImplVulkan_UpdateTexture(ImTextureData *) {}
#endif

#include "actions.h"
#include "binding_view.h"
#include "config.h"
#if defined(__ANDROID__) || defined(__OHOS__)
#include "android_files.h"
#endif
#include "hdr_stats.h"
#include "forge.h"
#include "log.h"
#include "menu_confirm.h"
#include "overlay.h"
#ifdef VK_NO_PROTOTYPES
extern "C" {
#include "nvn/vulkan/vk_driver.h"
}
#endif
#include "pause.h"
#include "hle/chat.h"
#include "net/net.h"
#include "voice.h"
#include "settings_locale.h"
#include "settings_panel.h"
#include "touch.h"
#include "touch_hud.h"
#include "touch_buttons.h"
#include "perfstats.h"
#include "touch_displays.h"


extern "C" volatile uint64_t g_present_count;  // (runtime/rt.h: frames the game presented)
#if defined(__OHOS__)
extern "C" uint64_t vk_framegen_shown(void);  // (runtime/nvn/vulkan/ohos_framegen.c: real + predicted presents)
#endif

#define LOG(...) rt_log(__VA_ARGS__)  // (log.c: each line stamped with the local time)

extern "C" {
void vk_lock(void);
void vk_queue_lock(void);
void vk_queue_unlock(void);
void vk_unlock(void);
SDL_Window *ui_window(void);
bool shader_prewarm_progress(uint64_t *done, uint64_t *total);  // (runtime/nvn/vulkan/exec.c)
bool romfs_mods_progress(int *done, int *total);                // (runtime/romfs.c)
bool plat_exe_path(char *buf, size_t size);                     // (runtime/platform.h)
const char *plat_utf8_path(const char *path, char *buf, size_t size);
}

// The fonts' paths here are the runtime's (a mod's folder, the program's, WINDIR): in the ANSI code page on Windows,
// where SDL and ImGui open files by UTF-8 ones (a mod folder named in Chinese would not open)
static std::string utf8_path(const char *path) {
    char buf[1400];
    return plat_utf8_path(path, buf, sizeof buf);
}

static std::atomic<bool> g_enabled, g_ready, g_open, g_wants_text;
static std::atomic<bool> g_settings_open, g_forge_open;
// Never tear down the parent settings transaction just to preview a mod.
static std::atomic<bool> g_mod_focus, g_mod_front, g_swap_mod;
static std::atomic<bool> g_forge_over;  // the Forge menu was opened from the settings: they wait under it, not drawn
static std::mutex g_frame_lock;  // ImGui's frame: the game's thread, or the loading screen's before the game's first
static float g_font_size;
static ImGuiStyle g_base_style;  // (unscaled; scaled copies follow the window's height)
static float g_scale;

// ------------------------------------------------------------------ input (main thread -> game thread)
// Is this key press the Forge menu's key ([Controls] ForgeMenuKey)? Also a keypad key that stands for it with Num Lock
// off: Numpad 0 is Insert then (on keyboards without an Insert key of their own), Numpad . Delete, 7 Home, 1 End...
static bool is_menu_key(const SDL_KeyboardEvent &k) {
    int key = config_live_forge_key();
    if (!key)
        return false;
    if ((int)k.scancode == key)
        return true;
    if (k.mod & SDL_KMOD_NUM)
        return false;
    static const struct { SDL_Scancode pad, nav; } pads[] = {
        {SDL_SCANCODE_KP_0, SDL_SCANCODE_INSERT},   {SDL_SCANCODE_KP_PERIOD, SDL_SCANCODE_DELETE},
        {SDL_SCANCODE_KP_7, SDL_SCANCODE_HOME},     {SDL_SCANCODE_KP_1, SDL_SCANCODE_END},
        {SDL_SCANCODE_KP_9, SDL_SCANCODE_PAGEUP},   {SDL_SCANCODE_KP_3, SDL_SCANCODE_PAGEDOWN},
        {SDL_SCANCODE_KP_8, SDL_SCANCODE_UP},       {SDL_SCANCODE_KP_2, SDL_SCANCODE_DOWN},
        {SDL_SCANCODE_KP_4, SDL_SCANCODE_LEFT},     {SDL_SCANCODE_KP_6, SDL_SCANCODE_RIGHT},
    };
    for (const auto &p : pads)
        if (k.scancode == p.pad)
            return (int)p.nav == key;
    return false;
}

struct Ev {
    enum { POS, BUTTON, WHEEL, KEY, TEXT, IME_HIDDEN, FOCUS, CLEAR } kind;
    bool down;
    int button;
    float x, y;
    ImGuiKey key;
    SDL_Keymod mods;
    char text[64];  // a whole combined-button name can arrive in one IME commit
};
static std::mutex g_in_lock;
static std::vector<Ev> g_in;
static OverlayPad g_pad;

static void queue(const Ev &e) {
    std::lock_guard<std::mutex> l(g_in_lock);
    if (g_in.size() < 4096) g_in.push_back(e);
}

static ImGuiKey key_of(SDL_Scancode sc, SDL_Keycode kc) {
    if (kc >= SDLK_A && kc <= SDLK_Z) return (ImGuiKey)(ImGuiKey_A + (int)(kc - SDLK_A));  // (letters as labelled)
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return (ImGuiKey)(ImGuiKey_A + (sc - SDL_SCANCODE_A));
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return (ImGuiKey)(ImGuiKey_1 + (sc - SDL_SCANCODE_1));
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) return (ImGuiKey)(ImGuiKey_F1 + (sc - SDL_SCANCODE_F1));
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) return (ImGuiKey)(ImGuiKey_Keypad1 + (sc - SDL_SCANCODE_KP_1));
    switch (sc) {
    case SDL_SCANCODE_0: return ImGuiKey_0;
    case SDL_SCANCODE_TAB: return ImGuiKey_Tab;
    case SDL_SCANCODE_LEFT: return ImGuiKey_LeftArrow;
    case SDL_SCANCODE_RIGHT: return ImGuiKey_RightArrow;
    case SDL_SCANCODE_UP: return ImGuiKey_UpArrow;
    case SDL_SCANCODE_DOWN: return ImGuiKey_DownArrow;
    case SDL_SCANCODE_PAGEUP: return ImGuiKey_PageUp;
    case SDL_SCANCODE_PAGEDOWN: return ImGuiKey_PageDown;
    case SDL_SCANCODE_HOME: return ImGuiKey_Home;
    case SDL_SCANCODE_END: return ImGuiKey_End;
    case SDL_SCANCODE_INSERT: return ImGuiKey_Insert;
    case SDL_SCANCODE_DELETE: return ImGuiKey_Delete;
    case SDL_SCANCODE_BACKSPACE: return ImGuiKey_Backspace;
    case SDL_SCANCODE_SPACE: return ImGuiKey_Space;
    case SDL_SCANCODE_RETURN: return ImGuiKey_Enter;
    case SDL_SCANCODE_ESCAPE: return ImGuiKey_Escape;
    case SDL_SCANCODE_APOSTROPHE: return ImGuiKey_Apostrophe;
    case SDL_SCANCODE_COMMA: return ImGuiKey_Comma;
    case SDL_SCANCODE_MINUS: return ImGuiKey_Minus;
    case SDL_SCANCODE_PERIOD: return ImGuiKey_Period;
    case SDL_SCANCODE_SLASH: return ImGuiKey_Slash;
    case SDL_SCANCODE_SEMICOLON: return ImGuiKey_Semicolon;
    case SDL_SCANCODE_EQUALS: return ImGuiKey_Equal;
    case SDL_SCANCODE_LEFTBRACKET: return ImGuiKey_LeftBracket;
    case SDL_SCANCODE_BACKSLASH: return ImGuiKey_Backslash;
    case SDL_SCANCODE_RIGHTBRACKET: return ImGuiKey_RightBracket;
    case SDL_SCANCODE_GRAVE: return ImGuiKey_GraveAccent;
    case SDL_SCANCODE_CAPSLOCK: return ImGuiKey_CapsLock;
    case SDL_SCANCODE_SCROLLLOCK: return ImGuiKey_ScrollLock;
    case SDL_SCANCODE_NUMLOCKCLEAR: return ImGuiKey_NumLock;
    case SDL_SCANCODE_PRINTSCREEN: return ImGuiKey_PrintScreen;
    case SDL_SCANCODE_PAUSE: return ImGuiKey_Pause;
    case SDL_SCANCODE_KP_0: return ImGuiKey_Keypad0;
    case SDL_SCANCODE_KP_PERIOD: return ImGuiKey_KeypadDecimal;
    case SDL_SCANCODE_KP_DIVIDE: return ImGuiKey_KeypadDivide;
    case SDL_SCANCODE_KP_MULTIPLY: return ImGuiKey_KeypadMultiply;
    case SDL_SCANCODE_KP_MINUS: return ImGuiKey_KeypadSubtract;
    case SDL_SCANCODE_KP_PLUS: return ImGuiKey_KeypadAdd;
    case SDL_SCANCODE_KP_ENTER: return ImGuiKey_KeypadEnter;
    case SDL_SCANCODE_KP_EQUALS: return ImGuiKey_KeypadEqual;
    case SDL_SCANCODE_LCTRL: return ImGuiKey_LeftCtrl;
    case SDL_SCANCODE_LSHIFT: return ImGuiKey_LeftShift;
    case SDL_SCANCODE_LALT: return ImGuiKey_LeftAlt;
    case SDL_SCANCODE_LGUI: return ImGuiKey_LeftSuper;
    case SDL_SCANCODE_RCTRL: return ImGuiKey_RightCtrl;
    case SDL_SCANCODE_RSHIFT: return ImGuiKey_RightShift;
    case SDL_SCANCODE_RALT: return ImGuiKey_RightAlt;
    case SDL_SCANCODE_RGUI: return ImGuiKey_RightSuper;
    case SDL_SCANCODE_APPLICATION: return ImGuiKey_Menu;
    default: return ImGuiKey_None;
    }
}

static void set_open(bool open) {
    g_forge_open = open;
    if (!open) g_forge_over = false;  // (the settings under it, if any, come back)
#ifdef MHGU_OHOS
    g_open = open || g_settings_open;
#else
    g_open = open || g_settings_open;
#endif
    SDL_Window *w = ui_window();
    if (g_open) SDL_ShowCursor();  // (full screen hides it: runtime/ui.c)
    else if (w && (SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN)) SDL_HideCursor();
    Ev e = {};
    e.kind = Ev::CLEAR;  // (keys and buttons held as it opens or closes: released)
    queue(e);
    LOG("[overlay] forge %s, settings %s\n", open ? "open" : "closed", g_settings_open ? "open" : "closed");
}

static std::atomic<int> g_face_positions[4] = {1, 0, 3, 2};
void overlay_face_positions(const int positions[4]) {
    for (int i = 0; i < 4; ++i) g_face_positions[i] = positions[i];
}
int overlay_face_position(int semantic) { return g_face_positions[semantic & 3]; }
void overlay_request_close(void) {
    g_mod_front = false;
    settings_panel_request_close();
    g_forge_over = false;  // (the exit question shows, beside the Forge window if it is open)
    g_settings_open = true;
    set_open(g_forge_open);
}
bool overlay_settings_dirty(void) { return settings_panel_dirty(); }
void overlay_toggle_settings(void) {
    if (!g_enabled) return;
    if (g_forge_over) { set_open(false); return; }  // (back to the settings under it)
    if (g_settings_open && g_mod_focus && !g_forge_open) { g_swap_mod = true; return; }
    if (g_settings_open) { settings_panel_request_back(); return; }
    g_settings_open = true;
    set_open(g_forge_open);
}
void overlay_toggle_forge(void) {  // host main thread: the Forge menu key, or the touch controls' anvil button
    if (!g_enabled) return;
    set_open(!g_forge_open);
}
void overlay_menu_chord(void) {
    if (!g_enabled) return;
    if (g_forge_open && !g_settings_open) { set_open(false); return; }  // (Forge's menu alone: closed)
    overlay_toggle_settings();
}

// Touch on the settings menu (host_input.c on Android forwards fingers as mouse events with SDL_TOUCH_MOUSEID): a
// finger is buffered here so a tap becomes a click (one down + up at its place, so a scroll drag never presses a
// row), and a drag scrolls the list (settings_panel_touch_scroll; the panel applies it to its own window). The layout
// editor and Forge's menu take the touch mouse events straight (their controls drag with a finger).
static bool touch_menu_down, touch_menu_dragged, touch_menu_grip;
static float touch_menu_x, touch_menu_y, touch_menu_last_y;
static void touch_menu_reset(void) { touch_menu_down = touch_menu_dragged = touch_menu_grip = false; }

bool overlay_event(const SDL_Event *e) {
    if (!g_enabled) return false;
    if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat && settings_panel_key((int)e->key.scancode)) return true;
    if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN && settings_panel_mouse(e->button.button)) return true;
    if (e->type == SDL_EVENT_MOUSE_WHEEL &&
        settings_panel_wheel(e->wheel.integer_y * (e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1)))
        return true;
    if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat && e->key.scancode == SDL_SCANCODE_F1) {
        overlay_toggle_settings();
        return true;
    }
    if (e->type == SDL_EVENT_KEY_DOWN && !e->key.repeat && is_menu_key(e->key)) {
        set_open(!g_forge_open);
        return true;
    }
    if (!g_open) return false;
    SDL_Window *w = ui_window();
    float density = w ? SDL_GetWindowPixelDensity(w) : 1.0f;  // (ImGui works in the image's pixels)
    const bool touch_mouse = (e->type == SDL_EVENT_MOUSE_MOTION && e->motion.which == SDL_TOUCH_MOUSEID) ||
                             ((e->type == SDL_EVENT_MOUSE_BUTTON_DOWN || e->type == SDL_EVENT_MOUSE_BUTTON_UP) &&
                              e->button.which == SDL_TOUCH_MOUSEID);
    const bool touch_menu = g_settings_open && !g_forge_open && !g_forge_over && !touch_edit_active();
    if (!touch_menu || e->type == SDL_EVENT_WINDOW_FOCUS_LOST) touch_menu_reset();
    // Route the entire gesture like a mouse drag only when it starts on a mod's grip.
    if (touch_mouse && touch_menu && e->type == SDL_EVENT_MOUSE_BUTTON_DOWN && e->button.button == SDL_BUTTON_LEFT)
        touch_menu_grip = settings_panel_mod_grip(e->button.x * density, e->button.y * density);
    if (touch_mouse && touch_menu && touch_menu_grip) {
        if (e->type == SDL_EVENT_MOUSE_BUTTON_UP) touch_menu_reset();
    } else if (touch_mouse && touch_menu) {
        if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN && e->button.button == SDL_BUTTON_LEFT) {
            touch_menu_down = true, touch_menu_dragged = false;
            touch_menu_x = e->button.x * density, touch_menu_y = touch_menu_last_y = e->button.y * density;
            Ev pos = {};
            pos.kind = Ev::POS, pos.x = touch_menu_x, pos.y = touch_menu_y;
            queue(pos);
            return true;
        }
        if (e->type == SDL_EVENT_MOUSE_BUTTON_UP && e->button.button == SDL_BUTTON_LEFT && touch_menu_down) {
            const bool dragged = touch_menu_dragged;
            touch_menu_down = touch_menu_dragged = false;
            if (!dragged) {  // (a tap: down + up at the place it touched)
                const float x = e->button.x * density, y = e->button.y * density;
                Ev pos = {};
                pos.kind = Ev::POS, pos.x = x, pos.y = y;
                queue(pos);
                Ev dn = {};
                dn.kind = Ev::BUTTON, dn.button = ImGuiMouseButton_Left, dn.down = true, dn.x = x, dn.y = y;
                queue(dn);
                dn.down = false;
                queue(dn);
            }
            return true;
        }
        if (e->type == SDL_EVENT_MOUSE_MOTION) {
            const float x = e->motion.x * density, y = e->motion.y * density;
            Ev pos = {};
            pos.kind = Ev::POS, pos.x = x, pos.y = y;
            queue(pos);
            if (touch_menu_down) {
                if (!touch_menu_dragged) {
                    const float dx = x - touch_menu_x, dy = y - touch_menu_y;
                    const float thresh = 12.f * (density > 0.f ? density : 1.f);
                    if (dx * dx + dy * dy > thresh * thresh)
                        touch_menu_dragged = true, touch_menu_last_y = y;
                }
                if (touch_menu_dragged) {
                    const float dy = y - touch_menu_last_y;
                    touch_menu_last_y = y;
                    if (dy != 0.f) settings_panel_touch_scroll(-dy);  // (finger up: the list goes down)
                }
            }
            return true;
        }
        return true;
    }
    Ev v = {};
    switch (e->type) {
    case SDL_EVENT_MOUSE_MOTION:
        v.kind = Ev::POS, v.x = e->motion.x * density, v.y = e->motion.y * density;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: {
        static const int map[] = {-1, ImGuiMouseButton_Left, ImGuiMouseButton_Middle, ImGuiMouseButton_Right, 3, 4};
        if (e->button.button >= 6 || map[e->button.button] < 0) return true;
        v.kind = Ev::BUTTON, v.button = map[e->button.button], v.down = e->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        v.x = e->button.x * density, v.y = e->button.y * density;
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        v.kind = Ev::WHEEL, v.x = -e->wheel.x, v.y = e->wheel.y;
        break;
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: {
        v.kind = Ev::KEY, v.down = e->type == SDL_EVENT_KEY_DOWN, v.mods = e->key.mod;
        v.key = key_of(e->key.scancode, e->key.key);
        queue(v);
        // the port's own keys still work (screenshots, Alt+Enter full screen)
        bool port_key = (e->key.scancode >= SDL_SCANCODE_F1 && e->key.scancode <= SDL_SCANCODE_F12) ||
                        ((e->key.scancode == SDL_SCANCODE_RETURN || e->key.scancode == SDL_SCANCODE_KP_ENTER) &&
                         (e->key.mod & SDL_KMOD_ALT));
        return !port_key;
    }
    case SDL_EVENT_TEXT_INPUT:
        v.kind = Ev::TEXT;
        SDL_utf8strlcpy(v.text, e->text.text, sizeof v.text);
        break;
#ifdef __ANDROID__
    case SDL_EVENT_SCREEN_KEYBOARD_HIDDEN:
        if (!touch_menu || !w || SDL_TextInputActive(w)) return false;
        v.kind = Ev::IME_HIDDEN;
        break;
#endif
    case SDL_EVENT_WINDOW_FOCUS_LOST: case SDL_EVENT_WINDOW_FOCUS_GAINED:
        v.kind = Ev::FOCUS, v.down = e->type == SDL_EVENT_WINDOW_FOCUS_GAINED;
        queue(v);
        return false;  // (the game's input sees it too)
    default:
        return false;
    }
    queue(v);
    return true;
}

static bool g_pad_fresh;  // (g_in_lock) the host has given the controller since the last frame took it

void overlay_pad(const OverlayPad *p) {
    std::lock_guard<std::mutex> l(g_in_lock);
    g_pad = *p;
    g_pad_fresh = true;
}

bool overlay_enabled(void) { return g_enabled; }
bool overlay_menu_open(void) { return g_open; }
bool overlay_wants_text(void) { return g_wants_text; }

static void apply_input(ImGuiIO &io) {
    std::vector<Ev> evs;
    OverlayPad pad;
    bool fresh;
    {
        std::lock_guard<std::mutex> l(g_in_lock);
        evs.swap(g_in);
        pad = g_pad;
        fresh = g_pad_fresh;
        g_pad_fresh = false;
    }
    for (const Ev &e : evs) {
        switch (e.kind) {
        case Ev::POS: io.AddMousePosEvent(e.x, e.y); break;
        case Ev::BUTTON:
            io.AddMousePosEvent(e.x, e.y);
            io.AddMouseButtonEvent(e.button, e.down);
            break;
        case Ev::WHEEL: io.AddMouseWheelEvent(e.x, e.y); break;
        case Ev::KEY:
            io.AddKeyEvent(ImGuiMod_Ctrl, (e.mods & SDL_KMOD_CTRL) != 0);
            io.AddKeyEvent(ImGuiMod_Shift, (e.mods & SDL_KMOD_SHIFT) != 0);
            io.AddKeyEvent(ImGuiMod_Alt, (e.mods & SDL_KMOD_ALT) != 0);
            io.AddKeyEvent(ImGuiMod_Super, (e.mods & SDL_KMOD_GUI) != 0);
            if (e.key != ImGuiKey_None) io.AddKeyEvent(e.key, e.down);
            break;
        case Ev::TEXT: io.AddInputCharactersUTF8(e.text); break;
        case Ev::IME_HIDDEN:  // Android Back stopped SDL text input. A new tap should request it again.
            if (ImGui::GetInputTextState(ImGui::GetActiveID())) ImGui::ClearActiveID();
            break;
        case Ev::FOCUS: io.AddFocusEvent(e.down); break;
        case Ev::CLEAR:
            io.ClearInputKeys();
            io.ClearInputMouse();
            memset(&g_pad, 0, sizeof g_pad);
            pad = {};
            fresh = false;  // (the zeros above are no reading: a button held through it is still held)
            break;
        }
    }
    // the controller (as Forge maps it: A activates, B cancels, the left stick and the d-pad move)
    if (!g_open) pad = {};
    // Confirm and Cancel where the host menus have them (menu_confirm.h: the game's MenuConfirm binding, else
    // [Controls] MenuConfirm), in the settings and in Forge's menu alike, so that one button confirms in both (#417).
    // Only Forge's menu: what plugins read (forge_input_*) stays the game's own A and B.
    bool settings = g_settings_open && !g_forge_over && !g_mod_front;  // (the settings have the controller)
    int owner = settings ? 1 : g_forge_open ? 2 : g_mod_front ? 3 : 0;
    int policy = owner ? menu_confirm_policy_now() : MENU_CONFIRM_ORIGINAL;
    if (owner) {
        int a = overlay_face_position(0), b = overlay_face_position(1);
        int confirm, cancel;
        menu_confirm_buttons(policy, a, b, pad.a, pad.b, &confirm, &cancel);
        pad.a = confirm; pad.b = cancel;
    }
    // A or B held from the menu that had the controller (the settings' row that opened Forge's menu, Cancel that
    // closed it) does nothing in the next one until let go: as the host reads the controller, not as the clear left it
    static int last_policy = -1, was_owner;
    static bool wait_release;
    if (owner && owner != was_owner) wait_release = true;
    was_owner = owner;
    if (last_policy >= 0 && policy != last_policy) wait_release = true;
    last_policy = policy;
    if (wait_release) {
        if (fresh && !pad.a && !pad.b) wait_release = false;
        pad.a = pad.b = false;
    }
    io.AddKeyEvent(ImGuiKey_GamepadFaceDown, pad.a);
    io.AddKeyEvent(ImGuiKey_GamepadFaceRight, pad.b);
    io.AddKeyEvent(ImGuiKey_GamepadFaceUp, pad.x);
    io.AddKeyEvent(ImGuiKey_GamepadFaceLeft, pad.y);
    io.AddKeyEvent(ImGuiKey_GamepadDpadUp, pad.up);
    io.AddKeyEvent(ImGuiKey_GamepadDpadDown, pad.down);
    io.AddKeyEvent(ImGuiKey_GamepadDpadLeft, pad.left);
    io.AddKeyEvent(ImGuiKey_GamepadDpadRight, pad.right);
    io.AddKeyEvent(ImGuiKey_GamepadL1, pad.l);
    io.AddKeyEvent(ImGuiKey_GamepadR1, pad.r);
    io.AddKeyEvent(ImGuiKey_GamepadStart, pad.plus);
    io.AddKeyEvent(ImGuiKey_GamepadBack, pad.minus);
    auto axis = [&](ImGuiKey k, float v) { io.AddKeyAnalogEvent(k, v > 0.2f, std::min(v, 1.0f)); };
    axis(ImGuiKey_GamepadLStickLeft, -pad.lx);
    axis(ImGuiKey_GamepadLStickRight, pad.lx);
    axis(ImGuiKey_GamepadLStickUp, pad.ly);
    axis(ImGuiKey_GamepadLStickDown, -pad.ly);
}

// ------------------------------------------------------------------ setup
static void forge_style(ImGuiStyle &style) {  // Forge's own (source/forge/graphics.cpp, Graphics::setupStyle)
    style.WindowPadding = {12.0f, 12.0f};
    style.WindowRounding = 2.0f;
    style.WindowBorderSize = 1.0f;
    style.WindowMinSize = {20.0f, 20.0f};
    style.WindowTitleAlign = {0.5f, 0.5f};
    style.WindowMenuButtonPosition = ImGuiDir_None;
    style.ChildRounding = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupRounding = 0.0f;
    style.PopupBorderSize = 1.0f;
    style.FramePadding = {6.0f, 6.0f};
    style.FrameRounding = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.ItemSpacing = {12.0f, 6.0f};
    style.ItemInnerSpacing = {6.0f, 3.0f};
    style.CellPadding = {12.0f, 6.0f};
    style.IndentSpacing = 20.0f;
    style.ColumnsMinSpacing = 6.0f;
    style.ScrollbarSize = 12.0f;
    style.ScrollbarRounding = 0.0f;
    style.GrabMinSize = 12.0f;
    style.GrabRounding = 1.0f;
    style.TabRounding = 0.0f;
    style.TabBorderSize = 0.0f;
    style.TabCloseButtonMinWidthUnselected = 0.0f;
    style.ColorButtonPosition = ImGuiDir_Right;
    style.ButtonTextAlign = {0.5f, 0.5f};
    style.SelectableTextAlign = {0.0f, 0.0f};
    const ImVec4 bg = {0.078f, 0.086f, 0.102f, 1.0f}, dark = {0.047f, 0.055f, 0.071f, 1.0f},
                 frame = {0.118f, 0.133f, 0.149f, 1.0f}, line = {0.157f, 0.169f, 0.192f, 1.0f},
                 hover = {0.196f, 0.176f, 0.545f, 1.0f}, active = {0.235f, 0.216f, 0.596f, 1.0f},
                 accent = {0.498f, 0.514f, 1.0f, 1.0f}, bar = {0.098f, 0.106f, 0.122f, 1.0f},
                 dim = {0.196f, 0.176f, 0.545f, 0.502f}, sep = {0.157f, 0.184f, 0.251f, 1.0f};
    ImVec4 *c = style.Colors;
    c[ImGuiCol_Text] = {1.0f, 1.0f, 1.0f, 1.0f};
    c[ImGuiCol_TextDisabled] = {0.275f, 0.318f, 0.451f, 1.0f};
    c[ImGuiCol_WindowBg] = c[ImGuiCol_ChildBg] = c[ImGuiCol_PopupBg] = c[ImGuiCol_BorderShadow] = bg;
    c[ImGuiCol_Border] = line;
    c[ImGuiCol_FrameBg] = frame;
    c[ImGuiCol_FrameBgHovered] = line;
    c[ImGuiCol_FrameBgActive] = active;
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = dark;
    c[ImGuiCol_TitleBgCollapsed] = bg;
    c[ImGuiCol_MenuBarBg] = bar;
    c[ImGuiCol_ScrollbarBg] = dark;
    c[ImGuiCol_ScrollbarGrab] = c[ImGuiCol_ScrollbarGrabActive] = frame;
    c[ImGuiCol_ScrollbarGrabHovered] = line;
    c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = accent;
    c[ImGuiCol_SliderGrabActive] = {0.537f, 0.553f, 1.0f, 1.0f};
    c[ImGuiCol_Button] = {0.257f, 0.267f, 0.554f, 1.0f};
    c[ImGuiCol_ButtonHovered] = c[ImGuiCol_HeaderHovered] = c[ImGuiCol_ResizeGripHovered] = hover;
    c[ImGuiCol_ButtonActive] = c[ImGuiCol_HeaderActive] = c[ImGuiCol_ResizeGripActive] = active;
    c[ImGuiCol_Header] = c[ImGuiCol_ResizeGrip] = frame;
    c[ImGuiCol_Separator] = c[ImGuiCol_SeparatorHovered] = c[ImGuiCol_SeparatorActive] = sep;
    c[ImGuiCol_Tab] = c[ImGuiCol_TabDimmed] = dark;
    c[ImGuiCol_TabHovered] = frame;
    c[ImGuiCol_TabSelected] = bar;
    c[ImGuiCol_TabDimmedSelected] = bg;
    c[ImGuiCol_PlotLines] = {0.522f, 0.600f, 0.702f, 1.0f};
    c[ImGuiCol_PlotLinesHovered] = {0.039f, 0.980f, 0.980f, 1.0f};
    c[ImGuiCol_PlotHistogram] = {1.0f, 0.290f, 0.596f, 1.0f};
    c[ImGuiCol_PlotHistogramHovered] = {0.996f, 0.475f, 0.698f, 1.0f};
    c[ImGuiCol_TableHeaderBg] = c[ImGuiCol_TableBorderStrong] = dark;
    c[ImGuiCol_TableBorderLight] = {0.0f, 0.0f, 0.0f, 1.0f};
    c[ImGuiCol_TableRowBg] = frame;
    c[ImGuiCol_TableRowBgAlt] = bar;
    c[ImGuiCol_TextSelectedBg] = active;
    c[ImGuiCol_DragDropTarget] = c[ImGuiCol_NavCursor] = c[ImGuiCol_NavWindowingHighlight] = accent;
    c[ImGuiCol_NavWindowingDimBg] = c[ImGuiCol_ModalWindowDimBg] = dim;
}

// The font the menus draw with (ImGui's default), which the glyphs of a translation are merged into
static ImFont *g_ui_font;
static std::string g_ui_cjk;  // a mod's MHGU-CJK.ttf merged into g_ui_font ("": none)
static bool g_ui_release;     // the release's mhguxx-relink-cjk.otf was merged into g_ui_font
static bool g_ui_jetbrains;   // the bundled JetBrainsMapleMono-Regular.ttf is the main UI font
static bool g_ui_emoji;       // the bundled NotoEmoji-Regular.ttf was merged into g_ui_font
static bool g_ui_thai;        // the bundled NotoSansThai-Regular.ttf was merged into g_ui_font
static bool g_han_tried;      // the system's Chinese glyphs were merged into g_ui_font, or no font for them was found
static bool g_hangul_tried;   // the Korean glyphs were merged into g_ui_font, or no font for them was found
static bool g_japanese_tried; // the Japanese glyphs were merged into g_ui_font, or no font for them was found
static bool g_cyrillic_tried; // the Russian (Cyrillic) glyphs were merged into g_ui_font, or no font for them was found
static bool g_thai_tried;     // the Thai glyphs were merged into g_ui_font, or no font for them was found

static bool can_read(const char *path) {  // (an absolute path; SDL: UTF-8 on Windows too)
    SDL_IOStream *io = SDL_IOFromFile(utf8_path(path).c_str(), "rb");
    if (io) SDL_CloseIO(io);
    return io != NULL;
}

// A file beside the program (the release's fonts): the game's folder is not always the program's (MHGU_HOME, a game
// folder given on the command line), so not a path relative to the current one. (Not on Android: the program there is
// the system's app_process.)
#ifndef __ANDROID__
static std::string beside_program(const char *name) {
    char exe[1024];
    if (!plat_exe_path(exe, sizeof exe)) return name;
    char *s = strrchr(exe, '/'), *s2 = strrchr(exe, '\\');
    if (s2 > s) s = s2;
    if (!s) return name;
    *s = 0;
    return std::string(exe) + "/" + name;
}
#endif

// The release's glyphs beyond ImGui's font, beside the program: mhguxx-relink-cjk.otf, a subset of Noto Sans CJK SC
// (made by tools/subset_cjk_font.py) with the translations' Chinese, Korean, Japanese and Russian
// (runtime/settings_locale*.h), kana, Cyrillic, and the arrows and shapes cheats and mods name buttons with. Merged
// from the start, the loading box included, so the Language list's 中文, 한국어, 日本語 and Русский show in every
// language. NotoSansThai-Regular.ttf (Noto Sans Thai, unmodified, 37 KB) is the same for ไทย/Traditional Chinese/Meme
// Chinese (CJK text uses the CJK font; Thai uses this one). On Android they are in the APK's assets (android/apk.mk):
// the name alone, which font_file finds there. ("": not there)
static std::string release_font(const char *name) {
#if defined(__ANDROID__) || defined(__OHOS__)
    // OHOS: the same relative name, from the working directory (the launcher puts the font in MHGU_HOME).
    SDL_IOStream *io = SDL_IOFromFile(name, "rb");  // (a relative path: the APK's assets)
    if (io) SDL_CloseIO(io);
    return io ? std::string(name) : std::string();
#else
    std::string p = beside_program(name);
    return can_read(p.c_str()) ? p : std::string();
#endif
}

// A font file's bytes (SDL_free them), or NULL. (SDL_LoadFile: a UTF-8 path on Windows too.) On Android a path that
// is not a file is looked for in the APK's assets (the release's fonts); SDL would look there first for a relative
// path, and a mod's font path may be relative to the app's folder, so stdio comes first.
#define FONT_MAX (64u << 20)  // (the largest font file read: Noto Sans CJK's .ttc is about 20 MB)
static void *font_load_io(SDL_IOStream *io, size_t *n, const char *path) {
    if (!io) return nullptr;
    Sint64 size = SDL_GetIOSize(io);
    if (size > (Sint64)FONT_MAX) {
        LOG("[overlay] %s: a font file larger than %u MB, not read\n", path, FONT_MAX >> 20);
        SDL_CloseIO(io);
        return nullptr;
    }
    return SDL_LoadFile_IO(io, n, true);
}
static void *font_file(const char *path, size_t *n) {
#ifndef __ANDROID__
    return font_load_io(SDL_IOFromFile(utf8_path(path).c_str(), "rb"), n, path);
#else
    void *data = nullptr;
    if (FILE *f = fopen(path, "rb")) {
        long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
        if (size > (long)FONT_MAX) LOG("[overlay] %s: a font file larger than %u MB, not read\n", path, FONT_MAX >> 20);
        else if (size > 0 && fseek(f, 0, SEEK_SET) == 0 && (data = SDL_malloc((size_t)size)) &&
                 fread(data, 1, (size_t)size, f) != (size_t)size) {
            SDL_free(data);
            data = nullptr;
        }
        if (data) *n = (size_t)size;
        fclose(f);
        if (size > 0) return data;
    }
    return font_load_io(SDL_IOFromFile(path, "rb"), n, path);
#endif
}

// A font file checked before ImGui's stb_truetype reads it. stb_truetype follows the offsets in a font with no bounds
// (its header says not to give it untrusted fonts), and a mod's font may be anything. Checked here: the size, the
// table directory (every table inside the file), the tables stbtt_InitFont needs at the sizes it reads them, every
// glyph's place in glyf (loca) and every cmap subtable's, and stbtt_InitFont itself. CFF (.otf) outlines are read
// through stb_truetype's bounded buffers, which our copy of it (imstb_truetype.h, "MHGU") gives the CFF table's own
// length (stock: 512 MB) and lets refuse damaged INDEXes and dicts instead of asserting: the table being inside the
// file is what that needs. (Refused from mods for a day in 0.23.3: WishFinder and the Skill Simulator ship Noto CJK
// .otf subsets.) Not checked: each glyph's own outline; ImGui gets the file with FONT_PAD zero bytes after it, which covers what
// stb_truetype reads past a glyph index's metrics (hmtx) when the cmap names glyphs the font doesn't have.
// Returns NULL if the font passes, else what is wrong with it.
#define FONT_PAD (256u << 10)
static uint32_t be16(const unsigned char *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static const char *font_problem(const unsigned char *d, size_t n, int font_no, bool from_mod) {
    if (n < 12) return "too short";
    if (n > FONT_MAX) return "too large";
    size_t off = 0;
    if (!memcmp(d, "ttcf", 4)) {
        if (font_no < 0 || 12 + 4 * ((size_t)font_no + 1) > n || (uint32_t)font_no >= be32(d + 8)) return "no such face";
        off = be32(d + 12 + 4 * (size_t)font_no);
    } else if (font_no != 0) {
        return "no such face";
    }
    if (off + 12 > n) return "its table directory is outside the file";
    uint32_t version = be32(d + off);
    if (version != 0x00010000 && version != 0x74727565 && version != 0x4F54544F)  // (1.0, 'true', 'OTTO')
        return "not a TrueType / OpenType font";
    size_t nt = be16(d + off + 4);
    if (!nt || off + 12 + 16 * nt > n) return "its table directory is outside the file";
    struct Table { char tag[5]; size_t at, len; bool found; };
    Table t[] = {{"cmap"}, {"head"}, {"hhea"}, {"hmtx"}, {"maxp"}, {"loca"}, {"glyf"}, {"CFF "}};
    enum { CMAP, HEAD, HHEA, HMTX, MAXP, LOCA, GLYF, CFF };
    for (size_t i = 0; i < nt; i++) {
        const unsigned char *r = d + off + 12 + 16 * i;
        size_t at = be32(r + 8), len = be32(r + 12);
        if (at > n || len > n - at) return "a table is outside the file";
        for (Table &e : t)  // (the first of a tag, as stb_truetype takes)
            if (!e.found && !memcmp(r, e.tag, 4)) e.at = at, e.len = len, e.found = true;
    }
    for (int k : {CMAP, HEAD, HHEA, HMTX, MAXP})
        if (!t[k].found) return "a table it needs is missing";
    if (!t[GLYF].found && !t[CFF].found) return "no glyphs (glyf / CFF)";
    if (!t[GLYF].found && t[CFF].len < 4) return "its CFF table is too short";
    if (t[HEAD].len < 54 || t[HHEA].len < 36 || t[MAXP].len < 6 || t[CMAP].len < 4) return "a table is too short";
    size_t glyphs = be16(d + t[MAXP].at + 4), metrics = be16(d + t[HHEA].at + 34);
    if (!metrics || metrics > glyphs || 4 * metrics + 2 * (glyphs - metrics) > t[HMTX].len)
        return "its metrics (hmtx) don't cover its glyphs";
    // the cmap's subtables (stb_truetype picks one of them)
    const unsigned char *cmap = d + t[CMAP].at;
    size_t subtables = be16(cmap + 2);
    if (4 + 8 * subtables > t[CMAP].len) return "its cmap is too short";
    for (size_t i = 0; i < subtables; i++) {
        size_t at = be32(cmap + 4 + 8 * i + 4);
        if (at + 8 > t[CMAP].len) return "a cmap subtable is outside the cmap";
        uint32_t format = be16(cmap + at);
        size_t len = format == 8 || format == 10 || format == 12 || format == 13 ? be32(cmap + at + 4)
                   : format == 14 ? be32(cmap + at + 2) : be16(cmap + at + 2);
        if (from_mod && len > t[CMAP].len - at) return "a cmap subtable is outside the cmap";
    }
    if (t[GLYF].found) {  // (TrueType outlines: every glyph's place in glyf, from loca)
        uint32_t format = be16(d + t[HEAD].at + 50);
        if (!t[LOCA].found || format > 1) return "no glyph index (loca)";
        size_t size = format ? 4 : 2;
        if ((glyphs + 1) * size > t[LOCA].len) return "its glyph index (loca) is too short";
        const unsigned char *loca = d + t[LOCA].at;
        for (size_t g = 0; g < glyphs; g++) {
            size_t a = format ? be32(loca + 4 * g) : 2 * be16(loca + 2 * g);
            size_t b = format ? be32(loca + 4 * g + 4) : 2 * be16(loca + 2 * g + 2);
            if (a > t[GLYF].len || b > t[GLYF].len || (a != b && a + 10 > t[GLYF].len)) return "a glyph is outside glyf";
        }
    }
    font_check::stbtt_fontinfo info;
    if (!font_check::stbtt_InitFont(&info, d, (int)off)) return "stb_truetype can't read it";
    return nullptr;
}

// The font for ImGui: a copy in ImGui's memory (the atlas keeps it for the glyphs it loads later, and frees it with
// IM_FREE), FONT_PAD zero bytes after it (font_problem)
static void *font_for_imgui(const void *file, size_t n) {
    unsigned char *owned = (unsigned char *)IM_ALLOC(n + FONT_PAD);
    memcpy(owned, file, n);
    memset(owned + n, 0, FONT_PAD);
    return owned;
}

// A plugin's font (runtime/forge_imgui.c: AddFontFromFileTTF / AddFontFromMemoryTTF), checked as a mod's is, and the
// copy for ImGui (font_for_imgui); NULL, logged, if it is not one ImGui can read
extern "C" void *overlay_font_copy(const void *data, size_t n, int font_no, const char *what) {
    if (const char *why = font_problem((const unsigned char *)data, n, font_no, true)) {
        LOG("[forge] a plugin's font %s: not one ImGui can read: %s\n", what, why);
        return nullptr;
    }
    return font_for_imgui(data, n);
}

// Merges a font's glyphs into the menus' font (font_no: the face in a .ttc). Read here rather than by ImGui (which
// reads only files, not the APK's assets), and checked first (font_problem): ImGui stops the program on a font it
// can't read (an assert, not an error), and some can't be: Android 13 and later have Noto Sans CJK as a variable font
// (CFF2), which stb_truetype does not read, and a mod's MHGU-CJK.ttf (from_mod) may be anything.
static bool font_merge_at(ImFont *into, const char *path, int font_no, bool from_mod, float size) {
    if (size <= 0) size = g_font_size;
    size_t n = 0;
    void *file = font_file(path, &n);
    if (!file) return false;
    if (const char *why = font_problem((const unsigned char *)file, n, font_no, from_mod)) {
        LOG("[overlay] %s (face %d): not a font ImGui can read: %s\n", path, font_no, why);
        SDL_free(file);
        return false;
    }
    void *owned = font_for_imgui(file, n);
    SDL_free(file);
    ImFontConfig cfg;
    cfg.MergeMode = true;
    cfg.DstFont = into;
    cfg.FontNo = font_no;
    cfg.SizePixels = size;  // (the same size, so the menu's rows keep the height they have in English)
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(owned, (int)n, size, &cfg) != nullptr;
}
static bool font_merge(ImFont *into, const char *path, int font_no = 0, bool from_mod = false) {
    return font_merge_at(into, path, font_no, from_mod, g_font_size);
}

struct FontFile {
    std::string path;
    int font_no;  // (Noto Sans CJK's .ttc: 0 Japanese, 1 Korean, 2 Simplified Chinese)
};

// A font the system has, the first of these that can be read
static FontFile system_font(const std::vector<FontFile> &files) {
    for (const FontFile &f : files)
        if (can_read(f.path.c_str())) return f;
    return {};
}

#ifdef _WIN32
static std::string windows_font(const char *name) {
    const char *windir = getenv("WINDIR");
    return std::string(windir ? windir : "C:\\Windows") + "\\Fonts\\" + name;
}
#endif

// The Chinese menu's glyphs when the release's font is not there (a build folder made without it): the system's own
// Chinese font (Microsoft YaHei on Windows, Noto Sans CJK on Android and most Linux desktops; Android 13's and later
// is a variable font ImGui can't read, which font_merge leaves out).
static FontFile han_font_find(void) {
    return system_font({
#ifdef _WIN32
        {windows_font("msyh.ttc"), 0}, {windows_font("msyh.ttf"), 0}, {windows_font("simsun.ttc"), 0},
#elif defined(__ANDROID__)
        {"/system/fonts/NotoSansCJK-Regular.ttc", 2}, {"/system/fonts/NotoSansSC-Regular.otf", 0},
        {"/system/fonts/DroidSansFallback.ttf", 0},
#else
        {"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", 2},  // (Debian, Ubuntu)
        {"/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc", 2},       // (Arch)
        {"/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc", 2},
        {"/usr/share/fonts/wenquanyi/wqy-microhei/wqy-microhei.ttc", 0},
        {"/usr/share/fonts/truetype/wqy/wqy-microhei.ttc", 0},
#endif
    });
}

// The Korean menu's glyphs when the release's font is not there (as for Chinese): the system's own Korean font (Malgun
// Gothic on Windows, Noto Sans CJK on Android and most Linux desktops, else Nanum Gothic).
static FontFile hangul_font_find(void) {
    return system_font({
#ifdef _WIN32
        {windows_font("malgun.ttf"), 0},
#elif defined(__ANDROID__)
        {"/system/fonts/NotoSansCJK-Regular.ttc", 1}, {"/system/fonts/NotoSansKR-Regular.otf", 0},
        {"/system/fonts/NanumGothic.ttf", 0},
#else
        {"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", 1},  // (Debian, Ubuntu)
        {"/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc", 1},       // (Arch)
        {"/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc", 1},
        {"/usr/share/fonts/truetype/nanum/NanumGothic.ttf", 0}, {"/usr/share/fonts/nanum/NanumGothic.ttf", 0},
        {"/usr/share/fonts/truetype/noto/NotoSansKR-Regular.ttf", 0},
#endif
    });
}

// The Thai menu's glyphs when the release's font is not there: a system Thai font (Leelawadee UI on Windows,
// Noto Sans Thai on Android/Linux desktops, TLWG on some Linux distributions).
static FontFile thai_font_find(void) {
    return system_font({
#ifdef _WIN32
        {windows_font("leelawui.ttf"), 0}, {windows_font("leelawad.ttf"), 0}, {windows_font("tahoma.ttf"), 0},
#elif defined(__ANDROID__)
        {"/system/fonts/NotoSansThai-Regular.ttf", 0}, {"/system/fonts/NotoSansThaiUI-Regular.ttf", 0},
        {"/system/fonts/DroidSansThai.ttf", 0},
#else
        {"/usr/share/fonts/noto/NotoSansThai-Regular.ttf", 0},
        {"/usr/share/fonts/truetype/noto/NotoSansThai-Regular.ttf", 0},
        {"/usr/share/fonts/truetype/tlwg/Loma.ttf", 0}, {"/usr/share/fonts/tlwg/Loma.ttf", 0},
#endif
    });
}

// The Russian menu's glyphs when the release's font is not there: a system font with Cyrillic (Segoe UI / Arial on
// Windows, Roboto on Android, DejaVu Sans / Liberation Sans / Noto Sans on Linux desktops).
static FontFile cyrillic_font_find(void) {
    return system_font({
#ifdef _WIN32
        {windows_font("segoeui.ttf"), 0}, {windows_font("arial.ttf"), 0}, {windows_font("tahoma.ttf"), 0},
#elif defined(__ANDROID__)
        {"/system/fonts/Roboto-Regular.ttf", 0}, {"/system/fonts/NotoSans-Regular.ttf", 0},
        {"/system/fonts/DroidSans.ttf", 0},
#else
        {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 0},
        {"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf", 0},
        {"/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", 0},
        {"/usr/share/fonts/noto/NotoSans-Regular.ttf", 0},
#endif
    });
}

// A system font for a translation, merged the first time the menu is in that language (before a NewFrame, under
// g_frame_lock), not at the start: a system's font is large (Malgun Gothic is 13 MB in memory), and ImGui loads only
// the glyphs that are drawn. Not when the menus' font has the glyphs already (the release's, a mod's MHGU-CJK.ttf).
static void language_font_merge(int language) {
    if (!g_ui_font) return;
    // Traditional (8), Meme (9), and Classical (11) Chinese share the CJK system font fallback with Simplified (2).
    if (language == 8 || language == 9 || language == 11) language = 2;
    struct Script {
        int language;
        bool *tried;
        ImWchar probe;
        const char *name;
        FontFile (*find)(void);
    };
    static const Script scripts[] = {
        {2, &g_han_tried, 0x8BBE, "Chinese", han_font_find},       // (设)
        {3, &g_hangul_tried, 0xD55C, "Korean", hangul_font_find},  // (한)
        {4, &g_japanese_tried, 0x65E5, "Japanese", han_font_find}, // (日; the CJK system font has kana and kanji)
        {7, &g_cyrillic_tried, 0x0420, "Russian", cyrillic_font_find},  // (Р)
        {10, &g_thai_tried, 0x0E44, "Thai", thai_font_find},            // (ไ)
    };
    for (const Script &s : scripts) {
        if (language != s.language || *s.tried) continue;
        *s.tried = true;  // (once: a font that does not load is not read again every frame)
        if (g_ui_font->IsGlyphInFont(s.probe)) return;
        FontFile f = s.find();
        if (f.path.empty()) {
            LOG("[overlay] No %s font found (beside the program, or the system's): %s shows as boxes\n", s.name, s.name);
            return;
        }
        bool ok = font_merge(g_ui_font, f.path.c_str(), f.font_no);
        LOG("[overlay] %s glyphs from %s%s\n", s.name, f.path.c_str(), ok ? "" : ": the file did not load");
    }
}

// A mod's font for the menus (Forge's Roboto-Medium.ttf), checked as font_merge's are; NULL if it is not one
static ImFont *font_add(const char *path, ImFontConfig cfg) {
    size_t n = 0;
    void *file = font_file(path, &n);
    if (!file) return nullptr;
    if (const char *why = font_problem((const unsigned char *)file, n, 0, true)) {
        LOG("[overlay] %s: not a font ImGui can read: %s\n", path, why);
        SDL_free(file);
        return nullptr;
    }
    void *owned = font_for_imgui(file, n);
    SDL_free(file);
    const char *name = path;  // (the file's name, as AddFontFromFileTTF names a font)
    for (const char *s = path; *s; s++)
        if (*s == '/' || *s == '\\') name = s + 1;
    snprintf(cfg.Name, sizeof cfg.Name, "%s", name);
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(owned, (int)n, cfg.SizePixels, &cfg);
}

// ------------------------------------------------------------------ forge_imgui.ini
// Window positions and table layouts (the overlay's and the plugins'), in the game folder beside mhguxx-relink.ini.
// ImGui doesn't read it itself (io.IniFilename NULL): its reader trusts the file (a [Table] header's column count sizes
// memory with no check), and a settings file is something mod packs share. Read here instead, at most 1 MiB with no NUL
// in it, and ImGui gets text rebuilt from what parses: [Window] and [Table] sections, every value in range, a table's
// columns 1-512 (IMGUI_TABLE_MAX_COLUMNS); anything else in the file is left out. Plugins' LoadIniSettingsFromMemory /
// FromDisk go through the same (overlay_ini_load). Written here when ImGui asks (io.WantSaveIniSettings), as ImGui did.
#define INI_PATH "forge_imgui.ini"
#define INI_MAX (1u << 20)

static bool ini_lit(const char *&p, const char *lit) {
    size_t n = strlen(lit);
    if (strncmp(p, lit, n)) return false;
    p += n;
    return true;
}
static bool ini_int(const char *&p, long lo, long hi, long *v) {  // (decimal, at most 9 digits)
    const char *s = p + (*p == '-');
    long x = 0;
    int digits = 0;
    for (; *s >= '0' && *s <= '9'; s++, digits++) x = x * 10 + (*s - '0');
    if (!digits || digits > 9) return false;
    if (*p == '-') x = -x;
    if (x < lo || x > hi) return false;
    *v = x, p = s;
    return true;
}
static bool ini_hex(const char *&p, uint32_t *v) {
    uint32_t x = 0;
    int digits = 0;
    for (;; p++, digits++) {
        int d = *p >= '0' && *p <= '9' ? *p - '0' : *p >= 'a' && *p <= 'f' ? *p - 'a' + 10 : *p >= 'A' && *p <= 'F' ? *p - 'A' + 10 : -1;
        if (d < 0) break;
        x = x << 4 | (uint32_t)d;
    }
    *v = x;
    return digits >= 1 && digits <= 8;
}
static bool ini_float(const char *&p, float lo, float hi, float *v) {
    if (!(*p == '-' || *p == '.' || (*p >= '0' && *p <= '9'))) return false;  // (no "inf", "nan", hex floats)
    char *e;
    float f = strtof(p, &e);
    if (e == p || !(f >= lo && f <= hi)) return false;
    *v = f, p = e;
    return true;
}

static std::string ini_filter(const char *data, size_t n) {
    std::string out;
    if (n > INI_MAX || memchr(data, 0, n)) {
        LOG("[overlay] ImGui settings %s: not read\n", n > INI_MAX ? "larger than 1 MiB" : "with a NUL byte in them");
        return out;
    }
    enum { NONE, WINDOW, TABLE } section = NONE;
    long columns = 0;
    char buf[192];
    for (size_t i = 0; i < n;) {
        size_t j = i;
        while (j < n && data[j] != '\n') j++;
        std::string line(data + i, j - i);
        i = j + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        const char *p = line.c_str();
        long a, b;
        float f;
        uint32_t id;
        if (*p == '[') {  // a section: [Window][name] or [Table][0x<id>,<columns>]
            section = NONE;
            if (ini_lit(p, "[Window][") && line.size() > 10 && line.size() <= 1024 && line.back() == ']') {
                bool printable = true;
                for (unsigned char ch : line) printable &= ch >= 0x20 && ch != 0x7f;
                if (printable) out += "\n" + line + "\n", section = WINDOW;
            } else if (ini_lit(p, "[Table][0x") && ini_hex(p, &id) && ini_lit(p, ",") && ini_int(p, 1, 512, &columns) &&
                       !strcmp(p, "]")) {
                snprintf(buf, sizeof buf, "\n[Table][0x%08X,%ld]\n", id, columns);
                out += buf, section = TABLE;
            }
            continue;
        }
        const char *q = p;
        if (section == WINDOW) {
            if (ini_lit(q = p, "Pos=") && ini_int(q, -32768, 32767, &a) && ini_lit(q, ",") && ini_int(q, -32768, 32767, &b) && !*q)
                snprintf(buf, sizeof buf, "Pos=%ld,%ld\n", a, b), out += buf;
            else if (ini_lit(q = p, "Size=") && ini_int(q, 0, 32767, &a) && ini_lit(q, ",") && ini_int(q, 0, 32767, &b) && !*q)
                snprintf(buf, sizeof buf, "Size=%ld,%ld\n", a, b), out += buf;
            else if (ini_lit(q = p, "Collapsed=") && ini_int(q, 0, 1, &a) && !*q)
                snprintf(buf, sizeof buf, "Collapsed=%ld\n", a), out += buf;
            else if (ini_lit(q = p, "IsChild=") && ini_int(q, 0, 1, &a) && !*q)
                snprintf(buf, sizeof buf, "IsChild=%ld\n", a), out += buf;
        } else if (section == TABLE) {
            if (ini_lit(q = p, "RefScale=") && ini_float(q, 0.01f, 100.0f, &f) && !*q) {
                snprintf(buf, sizeof buf, "RefScale=%g\n", f), out += buf;
                continue;
            }
            // Column <n> [UserID=<hex>] [Width=<px> | Weight=<w>] [Visible=0|1] [Order=<n>] [Sort=<n>v|^]
            long column, width = -1, visible = -1, order = -1, sort = -1;
            float weight = -1;
            uint32_t user = 0;
            char dir = 0;
            if (!ini_lit(q = p, "Column") || (*q != ' ' && *q != '\t')) continue;
            while (*q == ' ' || *q == '\t') q++;
            if (!ini_int(q, 0, columns - 1, &column)) continue;
            bool ok = true;
            while (ok) {
                while (*q == ' ' || *q == '\t') q++;
                if (!*q) break;
                if (ini_lit(q, "UserID=")) ini_lit(q, "0x"), ok = ini_hex(q, &user);
                else if (ini_lit(q, "Width=")) ok = ini_int(q, 0, 100000, &width), weight = -1;
                else if (ini_lit(q, "Weight=")) ok = ini_float(q, 0.0f, 1e6f, &weight), width = -1;
                else if (ini_lit(q, "Visible=")) ok = ini_int(q, 0, 1, &visible);
                else if (ini_lit(q, "Order=")) ok = ini_int(q, 0, columns - 1, &order);
                else if (ini_lit(q, "Sort=")) {  // (ImGui keeps sort orders in a 64-bit mask)
                    ok = ini_int(q, 0, std::min(columns, 64L) - 1, &sort) && (*q == 'v' || *q == '^');
                    if (ok) dir = *q++;
                } else {
                    ok = false;
                }
                ok &= !*q || *q == ' ' || *q == '\t';
            }
            if (!ok) continue;
            std::string s = "Column " + std::to_string(column);
            if (user) snprintf(buf, sizeof buf, " UserID=0x%08X", user), s += buf;
            if (width >= 0) s += " Width=" + std::to_string(width);
            if (weight >= 0) snprintf(buf, sizeof buf, " Weight=%.4f", weight), s += buf;
            if (visible >= 0) s += " Visible=" + std::to_string(visible);
            if (order >= 0) s += " Order=" + std::to_string(order);
            if (sort >= 0) s += " Sort=" + std::to_string(sort) + dir;
            out += s + "\n";
        }
    }
    return out;
}

// (the caller holds ImGui's frame: g_frame_lock, or a plugin's call within the frame)
extern "C" void overlay_ini_load(const char *data, size_t n) {
    std::string s = ini_filter(data, n);
    ImGui::LoadIniSettingsFromMemory(s.c_str(), s.size());
}

static void ini_read(void) {
    FILE *f = fopen(INI_PATH, "rb");
    if (!f) return;
    std::string data;
    char buf[65536];
    size_t got;
    while (data.size() <= INI_MAX && (got = fread(buf, 1, sizeof buf, f)) > 0) data.append(buf, got);
    fclose(f);
    overlay_ini_load(data.data(), data.size());
}

static void ini_save_if_wanted(void) {  // (after the frame's Render)
    ImGuiIO &io = ImGui::GetIO();
    if (!io.WantSaveIniSettings) return;
    io.WantSaveIniSettings = false;
    size_t n = 0;
    const char *s = ImGui::SaveIniSettingsToMemory(&n);
    if (FILE *f = fopen(INI_PATH, "wt")) {
        fwrite(s, 1, n, f);
        fclose(f);
    }
}

static void rm_ui_font_bind_overlay(void);

// The context, ImGui's own font and Forge's style at 12 px: from the start (overlay_init_early), Forge's settings
// once its config is read (overlay_init). (Under g_frame_lock: the loading screen may be drawing.)
// cjk_font: a mod's Chinese font (NULL: none), merged into the menus' font ahead of the release's, which still gives
// what the mod's has not (Hangul, symbols). Returns whether font_path loaded.
static bool context_init(const char *font_path, const char *cjk_font, float font_size) {
    if (!ImGui::GetCurrentContext()) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO &io = ImGui::GetIO();
        io.IniFilename = nullptr;  // (forge_imgui.ini: read and written above)
        io.LogFilename = nullptr;  // (ImGui's log goes to no file: plugins' LogToFile opens nothing)
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
#ifdef __ANDROID__
        io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
#endif
        io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
        io.BackendPlatformName = "mhguxx-relink";
        // A link a plugin draws (TextLinkOpenURL) opens nothing: the OS would open whatever it names
        ImGui::GetPlatformIO().Platform_OpenInShellFn = [](ImGuiContext *, const char *path) {
            LOG("[forge] a plugin's link to %.200s: not opened\n", path ? path : "");
            return false;
        };
        ini_read();
    }
    ImGuiIO &io = ImGui::GetIO();
    g_font_size = font_size > 0 ? font_size : 12.0f;
    ImFontConfig cfg;
    cfg.SizePixels = g_font_size;
    std::string mod = cjk_font ? cjk_font : "";
    // Bundled UI font first (the release ships JetBrainsMapleMono-Regular.ttf; CJK subset and monochrome emoji merge
    // below). A Forge mod's Roboto-Medium.ttf and ImGui's own vector font stay as fallbacks for builds without it.
    std::string bundled_ui = release_font("JetBrainsMapleMono-Regular.ttf");
    bool bundled_used = false;
    ImFont *font = nullptr;
    if (!bundled_ui.empty()) {
        font = font_add(bundled_ui.c_str(), cfg);
        bundled_used = font != nullptr;
        if (!font) LOG("[overlay] bundled UI font %s did not load; falling back\n", bundled_ui.c_str());
    }
    if (!font && font_path) font = font_add(font_path, cfg);
    if (font) io.FontDefault = font;
    // (ImGui's own; again when a mod's Chinese font comes after another was merged: the first source that has a glyph
    // is the one drawn, so the mod's goes into a font of its own, ahead of the release's)
    else if (io.Fonts->Fonts.Size == 0 || (!mod.empty() && g_ui_cjk != mod && (g_ui_release || !g_ui_cjk.empty())))
        io.FontDefault = io.Fonts->AddFontDefaultVector(&cfg);
    ImFont *ui = io.FontDefault ? io.FontDefault : io.Fonts->Fonts[0];
    if (ui != g_ui_font) {  // (a new font for the menus: the translations' glyphs merge into it again)
        g_ui_cjk.clear();
        g_ui_release = g_ui_emoji = g_ui_jetbrains = g_ui_thai = false;
        g_han_tried = g_hangul_tried = g_japanese_tried = g_cyrillic_tried = g_thai_tried = false;
    }
    g_ui_font = ui;
    g_ui_jetbrains = bundled_used;
    if (!mod.empty() && g_ui_cjk.empty()) {
        if (font_merge(ui, mod.c_str(), 0, true)) g_ui_cjk = mod;
        else LOG("[overlay] Chinese glyphs: %s did not load\n", mod.c_str());
    }
    std::string release = g_ui_release ? std::string() : release_font("mhguxx-relink-cjk.otf");
    if (!release.empty()) {
        if (font_merge(ui, release.c_str())) g_ui_release = true;
        else LOG("[overlay] CJK glyphs: %s did not load\n", release.c_str());
    }
    std::string emoji = g_ui_emoji ? std::string() : release_font("NotoEmoji-Regular.ttf");
    if (!emoji.empty()) {
        if (font_merge(ui, emoji.c_str())) g_ui_emoji = true;
        else LOG("[overlay] emoji glyphs: %s did not load\n", emoji.c_str());
    }
    std::string thai = g_ui_thai ? std::string() : release_font("NotoSansThai-Regular.ttf");
    if (!thai.empty()) {
        if (font_merge(ui, thai.c_str())) g_ui_thai = true;
        else LOG("[overlay] Thai glyphs: %s did not load\n", thai.c_str());
    }
    ImGuiStyle style;
    ImGui::StyleColorsDark(&style);
    forge_style(style);
    style.FontSizeBase = g_font_size;
    ImGui::GetStyle() = g_base_style = style;
    g_scale = 0;  // (frame_setup scales it again)
    rm_ui_font_bind_overlay();  // (mod custom UI fonts; handles are ImGui fonts in this overlay's atlas)
    return font != nullptr;
}

void overlay_init_early(void) {
#ifndef MHGU_NULL_BACKEND
    std::lock_guard<std::mutex> l(g_frame_lock);
    context_init(nullptr, nullptr, 0);
    g_enabled = true;
#endif
#ifdef MHGU_OHOS
#endif
}

void overlay_init(const char *font_path, const char *cjk_font, float font_size) {
#ifdef MHGU_NULL_BACKEND
    return;
#endif
    std::lock_guard<std::mutex> l(g_frame_lock);
    bool font = context_init(font_path, cjk_font, font_size);
    g_enabled = true;
    LOG("[forge] ImGui %s overlay: %s opens the menu (font %s, %.0f px; mod's Chinese glyphs %s; CJK glyphs %s; emoji %s; Thai glyphs %s)\n",
        IMGUI_VERSION, config_live_forge_key() ? SDL_GetScancodeName((SDL_Scancode)config_live_forge_key()) : "(no key) the settings' Mods tab",
        g_ui_jetbrains ? "bundled JetBrains Maple Mono" : (font ? font_path : "ImGui's"), g_font_size,
        g_ui_cjk.empty() ? "none" : g_ui_cjk.c_str(),
        g_ui_release ? "bundled mhguxx-relink-cjk.otf" : "none", g_ui_emoji ? "bundled NotoEmoji-Regular.ttf" : "none",
        g_ui_thai ? "bundled NotoSansThai-Regular.ttf" : "none");
}

// ------------------------------------------------------------------ notices (any thread -> game thread)
// A few seconds at the top of the screen, menus open or not (runtime/net/ldn.c: the hub server's failures, friends).
// Drawn on the foreground draw list: over every window, taking no input or focus. They queue: one at a time, each for
// its own time from when it is first drawn (NOTICE_MS unless given; a loading screen doesn't use it up), the same one
// not twice in the queue, at most NOTICES_MAX waiting (the oldest waiting one goes).
struct Notice {
    std::string title, text;
    uint64_t shown;  // when it was first drawn (SDL_GetTicksNS); 0: not yet
    uint64_t ns;     // how long it stays, fade-out included
};
static std::mutex g_notice_lock;
static std::deque<Notice> g_notices;
static const uint32_t NOTICE_MS = 7000;
static const size_t NOTICES_MAX = 6;

static Notice notice_make(const char *title, const char *text, uint32_t ms) {
    return Notice{title ? title : "", text ? text : "", 0, (uint64_t)std::max<uint32_t>(ms, 1000) * 1000000ull};
}

void overlay_notice(const char *title, const char *text) { overlay_notice_for(title, text, NOTICE_MS); }
void overlay_notice_for(const char *title, const char *text, uint32_t ms) {
    std::lock_guard<std::mutex> l(g_notice_lock);
    Notice n = notice_make(title, text, ms);
    for (const Notice &q : g_notices)
        if (q.title == n.title && q.text == n.text) return;
    if (g_notices.size() >= NOTICES_MAX) g_notices.erase(g_notices.begin() + 1);  // (not the one on screen)
    g_notices.push_back(std::move(n));
}

// As overlay_notice_for, but a notice with the same title is replaced (screenshots taken one after another: the
// latest one's, not a queue of them). One on screen keeps its place and shows the new text for its full time again.
void overlay_notice_replace(const char *title, const char *text, uint32_t ms) {
    std::lock_guard<std::mutex> l(g_notice_lock);
    Notice n = notice_make(title, text, ms);
    if (!g_notices.empty() && g_notices.front().title == n.title && g_notices.front().shown) {
        Notice &f = g_notices.front();
        uint64_t now = SDL_GetTicksNS(), in = 150000000ull;  // (already faded in: no new fade-in)
        f.text = n.text, f.ns = n.ns, f.shown = std::max<uint64_t>(now > in ? now - in : 1, 1);
        return;
    }
    for (auto it = g_notices.begin(); it != g_notices.end();)
        it = it->title == n.title ? g_notices.erase(it) : it + 1;
    if (g_notices.size() >= NOTICES_MAX) g_notices.erase(g_notices.begin() + 1);
    g_notices.push_back(std::move(n));
}

static bool notice_due(uint64_t now) {
    std::lock_guard<std::mutex> l(g_notice_lock);
    if (!g_notices.empty() && g_notices.front().shown && now - g_notices.front().shown >= g_notices.front().ns)
        g_notices.pop_front();
    return !g_notices.empty();
}

static void draw_notice(uint64_t now, float scale) {
    std::string title, text;
    uint64_t at, ns;
    {
        std::lock_guard<std::mutex> l(g_notice_lock);
        if (g_notices.empty()) return;
        Notice &n = g_notices.front();
        if (!n.shown) n.shown = std::max<uint64_t>(now, 1);
        title = n.title, text = n.text, at = n.shown, ns = n.ns;
    }
    float age = (now - at) / 1e9f, alpha = std::clamp(std::min(age / .15f, (ns / 1e9f - age) / .5f), 0.f, 1.f);
    auto color = [alpha](float r, float g, float b, float a) {
        return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a * alpha));
    };
    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImFont *font = ImGui::GetFont();
    float size = ImGui::GetFontSize() * 1.25f, pad = 10 * scale, bar = 4 * scale, gap = 3 * scale;
    float wrap = std::min(vp->WorkSize.x * .6f, 620 * scale);
    ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, wrap, title.c_str());
    ImVec2 xs = font->CalcTextSizeA(size, FLT_MAX, wrap, text.c_str());
    float w = std::max(ts.x, xs.x) + bar + 2 * pad, h = ts.y + gap + xs.y + 2 * pad;
    ImVec2 p0(vp->WorkPos.x + (vp->WorkSize.x - w) * .5f, vp->WorkPos.y + 20 * scale), p1(p0.x + w, p0.y + h);
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(p0, p1, color(.025f, .04f, .065f, .92f), 6 * scale);
    dl->AddRectFilled(p0, ImVec2(p0.x + bar, p1.y), color(1, .72f, .3f, 1), 6 * scale, ImDrawFlags_RoundCornersLeft);
    ImVec2 at_text(p0.x + bar + pad, p0.y + pad);
    dl->AddText(font, size, at_text, color(1, .8f, .45f, 1), title.c_str(), nullptr, wrap);
    dl->AddText(font, size, ImVec2(at_text.x, at_text.y + ts.y + gap), color(.96f, .97f, 1, 1), text.c_str(), nullptr, wrap);
}

// Voice chat (voice.c): who is talking now, by the left edge - this player ("You") while their voice is sent, the
// others by the names the network gives them. Not a window to move or click.
static bool voice_marks() { return voice_sending() || voice_talking() > 0; }
static void draw_voice(float scale) {
    uint32_t ids[8];
    int n = voice_speakers(ids, 8);
    bool me = voice_sending();
    if (!n && !me) return;
    uint32_t ips[8];
    char names[8][33];
    int np = ldn_players(ips, names, 8);
    ImGui::SetNextWindowPos(ImVec2(10 * scale, ImGui::GetIO().DisplaySize.y * 0.35f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.55f);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Voice##talking", nullptr, flags)) {
        const ImVec4 green(0.45f, 0.95f, 0.45f, 1.0f);
        if (me) ImGui::TextColored(green, "%s  %s", ">>", settings_text(config_language(), "You"));
        for (int i = 0; i < n; i++) {
            const char *name = "?";
            for (int k = 0; k < np; k++)
                if (ips[k] == ids[i] && names[k][0]) name = names[k];
            ImGui::TextColored(green, "%s  %s", "<<", name);
        }
    }
    ImGui::End();
}

// The line of chat being typed ("/", runtime/hle/chat.c): where the player dragged it (at first above the game's
// chat window), wrapped
static void draw_chat(const char *line, uint64_t now, float scale) {
    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImFont *font = ImGui::GetFont();
    float size = ImGui::GetFontSize() * 1.25f, pad = 8 * scale, bar = 4 * scale;
    std::string text = std::string("Chat: ") + line + ((now / 500000000ull) & 1 ? "_" : " ");
    float wrap = std::min(vp->WorkSize.x * .45f, 560 * scale);  // (a long line wraps; the box grows upwards)
    ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, wrap, text.c_str());
    float w = std::max(ts.x, 320 * scale) + bar + 2 * pad, h = ts.y + 2 * pad;
    float left, low;
    chat_position(&left, &low);
    float bottom = vp->WorkPos.y + vp->WorkSize.y * low;
    ImVec2 p0(vp->WorkPos.x + vp->WorkSize.x * left, bottom - h), p1(p0.x + w, bottom);
    chat_set_box((p0.x - vp->WorkPos.x) / vp->WorkSize.x, (p0.y - vp->WorkPos.y) / vp->WorkSize.y,
                 (p1.x - vp->WorkPos.x) / vp->WorkSize.x, (p1.y - vp->WorkPos.y) / vp->WorkSize.y);
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    // In the settings menu's colours ([Application] Theme, runtime/settings_panel.cpp theme()): Blue and Gold a panel
    // with a bar at its left, Hunter the game's window with a red and green rule along its top and bottom
    int theme = settings_panel_theme();
    if (theme == THEME_HUNTER) {
        float line = 2 * scale;
        dl->AddRectFilled(p0, p1, IM_COL32(50, 25, 24, 236));
        dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 255), 0, 0, 2 * scale);
        dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + line), IM_COL32(176, 34, 30, 255));
        dl->AddRectFilled(ImVec2(p0.x, p0.y + line), ImVec2(p1.x, p0.y + line * 1.7f), IM_COL32(80, 142, 54, 255));
        dl->AddRectFilled(ImVec2(p0.x, p1.y - line * 1.7f), ImVec2(p1.x, p1.y - line), IM_COL32(80, 142, 54, 255));
        dl->AddRectFilled(ImVec2(p0.x, p1.y - line), p1, IM_COL32(176, 34, 30, 255));
    } else {
        bool gold = theme == THEME_GOLD;
        dl->AddRectFilled(p0, p1, gold ? IM_COL32(34, 25, 19, 240) : IM_COL32(6, 10, 17, 235), 6 * scale);
        dl->AddRectFilled(p0, ImVec2(p0.x + bar, p1.y), gold ? IM_COL32(213, 162, 79, 255) : IM_COL32(111, 216, 255, 255),
                          6 * scale, ImDrawFlags_RoundCornersLeft);
    }
    ImU32 ink = theme == THEME_GOLD ? IM_COL32(242, 216, 170, 255) : IM_COL32(244, 247, 252, 255);
    dl->AddText(font, size, ImVec2(p0.x + bar + pad, p0.y + pad), ink, text.c_str(), nullptr, wrap);
    // Touch/mouse action pills (Send / Cancel) to the right of the compose box so mobile users are never stuck
    // if their soft keyboard lacks an Enter/Send key or they want to dismiss the box cleanly.
    const char *send_lbl = "OK";
    const char *cancel_lbl = settings_text(settings_panel_language(), "Cancel");
    float btn_fs = size * 0.88f, gap = 6 * scale, bpad = 10 * scale;
    ImVec2 s_ts = font->CalcTextSizeA(btn_fs, FLT_MAX, 0.0f, send_lbl);
    ImVec2 c_ts = font->CalcTextSizeA(btn_fs, FLT_MAX, 0.0f, cancel_lbl);
    float bh = std::max(h, btn_fs + 2 * pad);
    float sw = std::max(s_ts.x + 2 * bpad, 52 * scale);
    float cw = std::max(c_ts.x + 2 * bpad, 52 * scale);
    float by0 = bottom - bh, by1 = bottom;
    // Place beside the box if there is room, otherwise directly below it.
    float sx0 = p1.x + gap, sy0 = by0;
    if (sx0 + sw + gap + cw > vp->WorkPos.x + vp->WorkSize.x - gap) {
        sx0 = p0.x;
        sy0 = bottom + gap;
        by0 = sy0;
        by1 = sy0 + bh;
    }
    ImVec2 sp0(sx0, by0), sp1(sx0 + sw, by1);
    ImVec2 cp0(sp1.x + gap, by0), cp1(sp1.x + gap + cw, by1);
    ImU32 send_bg = theme == THEME_GOLD ? IM_COL32(168, 122, 48, 240)
                  : theme == THEME_HUNTER ? IM_COL32(66, 124, 46, 240) : IM_COL32(42, 118, 168, 240);
    ImU32 cancel_bg = theme == THEME_GOLD ? IM_COL32(68, 46, 34, 236)
                    : theme == THEME_HUNTER ? IM_COL32(110, 32, 28, 236) : IM_COL32(40, 48, 62, 236);
    float br = theme == THEME_HUNTER ? 0.0f : 6 * scale;
    dl->AddRectFilled(sp0, sp1, send_bg, br);
    dl->AddRectFilled(cp0, cp1, cancel_bg, br);
    dl->AddText(font, btn_fs, ImVec2(sp0.x + (sw - s_ts.x) * 0.5f, sp0.y + (bh - s_ts.y) * 0.5f), ink, send_lbl);
    dl->AddText(font, btn_fs, ImVec2(cp0.x + (cw - c_ts.x) * 0.5f, cp0.y + (bh - c_ts.y) * 0.5f), ink, cancel_lbl);
    chat_set_actions((sp0.x - vp->WorkPos.x) / vp->WorkSize.x, (sp0.y - vp->WorkPos.y) / vp->WorkSize.y,
                     (sp1.x - vp->WorkPos.x) / vp->WorkSize.x, (sp1.y - vp->WorkPos.y) / vp->WorkSize.y,
                     (cp0.x - vp->WorkPos.x) / vp->WorkSize.x, (cp0.y - vp->WorkPos.y) / vp->WorkSize.y,
                     (cp1.x - vp->WorkPos.x) / vp->WorkSize.x, (cp1.y - vp->WorkPos.y) / vp->WorkSize.y);
}

// The battery's charge, "87%" ("87% +" while charging); false when there is no battery to tell of (a desktop PC). Asked
// every few seconds: SDL goes through Java on Android.
static bool battery_text(uint64_t now, char *out, size_t size) {
    static uint64_t last;
    static int percent = -1;
    static bool charging;
    if (!last || now - last >= 5000000000ull) {
        last = now;
        int secs;
        SDL_PowerState st = SDL_GetPowerInfo(&secs, &percent);
        charging = st == SDL_POWERSTATE_CHARGING || st == SDL_POWERSTATE_CHARGED;
        if (st == SDL_POWERSTATE_NO_BATTERY || st == SDL_POWERSTATE_ERROR) percent = -1;
    }
    if (percent < 0) return false;
    snprintf(out, size, "%d%%%s", percent, charging ? " +" : "");
    return true;
}

#if defined(__ANDROID__) || defined(__OHOS__)
// The device's temperature ([Performance] ShowTemperature), "36°C": the battery's (Android: JNI in
// runtime/platform/android.c, OHOS: the shell polls batteryInfo into runtime/platform/ohos.c), the number and unit
// only. false while it isn't known.
static bool temperature_text(int unit, char *out, size_t size) {
    int tenths = android_temperature();
    if (tenths == INT_MIN) return false;
    if (unit == TEMP_FAHRENHEIT) snprintf(out, size, "%.0f\xC2\xB0" "F", tenths * 0.18f + 32);
    else snprintf(out, size, "%.0f\xC2\xB0" "C", tenths * 0.1f);
    return true;
}
#endif

// Presented frames per half second. On phones Customize layout places each box; desktop keeps ImGui dragging.
static void draw_fps(uint64_t now) {
    static uint64_t t0, f0;
    static float fps, ms;
    // Frame generation (framegen.c) presents a predicted frame in front of every real one: the readout is the
    // frames that actually reached the screen (real + predicted), counted by the renderer itself.
#if defined(__OHOS__)
    uint64_t frames = vk_framegen_shown();
#else
    uint64_t frames = g_present_count;
#endif
    if (!t0 || frames < f0) t0 = now, f0 = frames;
    if (now - t0 >= 500000000ull) {
        uint64_t n = frames - f0;
        fps = n * 1e9f / (float)(now - t0);
        ms = n ? (now - t0) / 1e6f / n : 0;
        t0 = now, f0 = frames;
    }
#if defined(__ANDROID__) || defined(__OHOS__)  // (a phone's battery and temperature: mobile-only settings)
    int battery = config_show_battery(), unit = config_show_temperature(), power = config_show_power();
    char temps[16];
    bool have_temps = unit != TEMP_OFF && temperature_text(unit, temps, sizeof temps);
#else
    int battery = BATTERY_OFF, power = POWER_OFF;
    char temps[1] = "";
    bool have_temps = false;
#endif
    char charge[32];
    bool have_charge = battery != BATTERY_OFF && battery_text(now, charge, sizeof charge);
    // [Performance] ShowPower: the battery's draw in watts, "chg" while the charger is in. The gauge is the
    // battery's side, so the number is only meaningful while unplugged (perfstats.c smooths it).
    char pwr[16] = "";
    bool have_pwr = false;
    if (power != POWER_OFF) {
        double w = perfstats_watts();
        if (w >= 0) {
            snprintf(pwr, sizeof pwr, "%.1f W", w);
            have_pwr = true;
        } else if (perfstats_charging()) {
            snprintf(pwr, sizeof pwr, "chg");
            have_pwr = true;
        }
    }
    const bool show_fps = config_show_fps();
    if (show_fps) {
        // (frame generation running: the number above is the on-screen rate; "FG" says it is real + predicted)
        const char *fg = "";
#if defined(__OHOS__)
        if (vk_framegen_shown() > (uint64_t)g_present_count) fg = "  FG";
#endif
        if (TouchDisplays::begin(TOUCH_DISPLAY_FPS)) {
            if (have_pwr && power == POWER_WITH_FPS) ImGui::Text("%.0f FPS  %.1f ms  %s%s", fps, ms, pwr, fg);
            else if (have_charge && battery == BATTERY_WITH_FPS) ImGui::Text("%.0f FPS  %.1f ms  %s%s", fps, ms, charge, fg);
            else ImGui::Text("%.0f FPS  %.1f ms%s", fps, ms, fg);
            if (have_temps) ImGui::TextUnformatted(temps);
        }
        ImGui::End();
    } else if (have_temps) {
        if (TouchDisplays::begin(TOUCH_DISPLAY_TEMP)) ImGui::TextUnformatted(temps);
        ImGui::End();
    }
    if (have_charge && battery == BATTERY_ALONE) {
        if (TouchDisplays::begin(TOUCH_DISPLAY_BATTERY, show_fps || have_temps)) ImGui::Text("%s", charge);
        ImGui::End();
    }
    if (have_pwr && power == POWER_ALONE) {
        if (TouchDisplays::begin(TOUCH_DISPLAY_POWER,
                                 show_fps || have_temps || (have_charge && battery == BATTERY_ALONE))) ImGui::Text("%s", pwr);
        ImGui::End();
    }
}

// Streamer mode ([Display] StreamerMode): the inputs held now, drawn in a box at the corner/size chosen for the device
// shown. Auto follows the device last used (host_input_last_device); Controller / Keyboard force one. The controller or
// keyboard and mouse is binding_view's drawing (the Game actions screen's), passive and with only the held inputs lit;
// the controller's sticks also show a dot where they are pushed and the mouse a movement gauge. Face buttons carry the
// Switch positions' letters or, with [Controls] FaceButtons = Label, the controller's own physical letters. Extra
// buttons that have no place on the drawing (back paddles, misc) are named in a line under it. With [Display]
// StreamerHistory on, a strip of the inputs pressed most recently (last 8), APM (presses a minute over the last 5
// seconds), the total presses (KEYS) and the best press streak (COMBO) sit with the box. Colours are [Display]
// StreamerTheme; [Display] StreamerOpacity fades the whole box. Hidden while a menu is open, the touch layout editor
// runs or the on-screen touch controls are shown.
#define STREAMER_HISTORY 8
#define STREAMER_PRESS_RING 64
static int streamer_prev[128], streamer_prev_n;
static bool streamer_prev_pad;
static int streamer_hist[STREAMER_HISTORY], streamer_hist_n;  // oldest .. newest
static uint64_t streamer_press_ns[STREAMER_PRESS_RING];
static int streamer_press_n, streamer_press_head;
static int streamer_total, streamer_streak, streamer_best;  // presses since streamer mode came on / best press streak
static uint64_t streamer_last_press_ns;
static float streamer_mvx, streamer_mvy;  // smoothed mouse movement (-1..1; x right, y down)
static uint64_t streamer_mv_ns;
static float streamer_trail[24][2];  // recent mouse movement path (-1..1), oldest first
static int streamer_trail_n;
static float streamer_trail_x, streamer_trail_y;
static bool streamer_stats_loaded, streamer_stats_dirty;  // KEYS/COMBO persisted in <config>.streamer-stats
static uint64_t streamer_stats_saved_ns;
static ImDrawList *streamer_dl;  // the box's window draw list, for the opacity pass after ImGui::Render
static float streamer_dl_alpha = 1.f;
// The box's palette per [Display] StreamerTheme (panel/line/text/dim/accent/accent_bright/live for binding_view, plus
// the box's own background, border, title, APM and history chip colours).
struct StreamerPalette {
    ImU32 bg, border, title, apm, panel, line, text, dim, accent, accent_bright, live;
    ImU32 chip_bg, chip_bd, chip_text, new_bg, new_bd, new_text;
};
static ImU32 rgb_pack(uint32_t rgb, unsigned alpha) { return (rgb & 0xFFFFFFu) | ((ImU32)alpha << 24); }
static uint32_t rgb_mix(uint32_t a, uint32_t b, float t) {
    float u = 1.f - t;
    auto ch = [&](int s) { return (unsigned)(((a >> s) & 255) * u + ((b >> s) & 255) * t + .5f); };
    return ch(0) | ch(8) << 8 | ch(16) << 16;
}
static float rgb_lum(uint32_t c) {
    return .2126f * (c & 255) / 255.f + .7152f * ((c >> 8) & 255) / 255.f + .0722f * ((c >> 16) & 255) / 255.f;
}
// StreamerTheme = Custom: background, accent and held-input colours chosen by the user; text/line/chips derive from
// the background's brightness (dark text and lines on a light background).
static StreamerPalette streamer_custom_palette(uint32_t bg, uint32_t acc, uint32_t live) {
    bool light = rgb_lum(bg) > .55f;
    uint32_t text = light ? 0x14181Fu : 0xF5F8FFu, dim = light ? 0x4E5866u : 0xB4C0CEu;
    uint32_t line = rgb_mix(acc, bg, light ? .15f : .35f);
    uint32_t title = light ? rgb_mix(acc, 0x000000u, .25f) : rgb_mix(acc, 0xFFFFFFu, .35f);
    uint32_t chip_bg = light ? rgb_mix(bg, 0x000000u, .08f) : rgb_mix(bg, 0xFFFFFFu, .08f);
    uint32_t new_bg = light ? rgb_mix(acc, 0xFFFFFFu, .55f) : rgb_mix(acc, 0x000000u, .45f);
    uint32_t new_text = rgb_lum(acc) > .6f ? 0x0A0E14u : 0xF6FBFFu;
    if (light && rgb_lum(acc) < .45f) new_text = 0xF6FBFFu;
    StreamerPalette p;
    p.bg = rgb_pack(bg, 215);
    p.panel = rgb_pack(bg, 255);
    p.border = rgb_pack(acc, 150);
    p.title = rgb_pack(title, 240);
    p.apm = rgb_pack(dim, 235);
    p.line = rgb_pack(line, 175);
    p.text = rgb_pack(text, 255);
    p.dim = rgb_pack(dim, 230);
    p.accent = rgb_pack(acc, 255);
    p.accent_bright = rgb_pack(title, 255);
    p.live = rgb_pack(live, 255);
    p.chip_bg = rgb_pack(chip_bg, 205);
    p.chip_bd = rgb_pack(rgb_mix(acc, bg, .35f), 130);
    p.chip_text = rgb_pack(dim, 225);
    p.new_bg = rgb_pack(new_bg, 240);
    p.new_bd = rgb_pack(acc, 220);
    p.new_text = rgb_pack(new_text, 255);
    return p;
}
static StreamerPalette streamer_palette(int theme) {
    switch (theme) {
    case STREAMER_THEME_BLUE:
        return {IM_COL32(6, 12, 26, 215), IM_COL32(90, 160, 255, 140), IM_COL32(150, 205, 255, 235), IM_COL32(180, 215, 250, 230),
                IM_COL32(8, 14, 28, 255), IM_COL32(150, 185, 230, 170), IM_COL32(240, 247, 255, 255), IM_COL32(160, 182, 208, 230),
                IM_COL32(90, 170, 255, 255), IM_COL32(150, 210, 255, 255), IM_COL32(110, 255, 190, 255),
                IM_COL32(18, 26, 42, 200), IM_COL32(100, 130, 170, 120), IM_COL32(180, 200, 225, 220),
                IM_COL32(24, 55, 105, 235), IM_COL32(120, 190, 255, 200), IM_COL32(246, 252, 255, 255)};
    case STREAMER_THEME_GOLD:
        return {IM_COL32(24, 17, 10, 215), IM_COL32(220, 170, 90, 150), IM_COL32(250, 215, 150, 235), IM_COL32(235, 210, 170, 230),
                IM_COL32(20, 14, 8, 255), IM_COL32(210, 180, 130, 170), IM_COL32(255, 245, 225, 255), IM_COL32(200, 175, 140, 230),
                IM_COL32(235, 185, 100, 255), IM_COL32(255, 220, 150, 255), IM_COL32(150, 245, 180, 255),
                IM_COL32(40, 30, 16, 205), IM_COL32(180, 140, 80, 120), IM_COL32(225, 205, 170, 220),
                IM_COL32(80, 52, 18, 235), IM_COL32(245, 205, 130, 200), IM_COL32(255, 248, 235, 255)};
    case STREAMER_THEME_HUNTER:
        return {IM_COL32(50, 25, 24, 225), IM_COL32(176, 34, 30, 210), IM_COL32(250, 225, 160, 235), IM_COL32(235, 210, 180, 230),
                IM_COL32(40, 20, 19, 255), IM_COL32(225, 175, 150, 165), IM_COL32(255, 243, 230, 255), IM_COL32(215, 180, 155, 230),
                IM_COL32(213, 162, 79, 255), IM_COL32(250, 225, 160, 255), IM_COL32(130, 245, 175, 255),
                IM_COL32(70, 35, 31, 215), IM_COL32(180, 80, 65, 150), IM_COL32(235, 205, 185, 220),
                IM_COL32(110, 42, 34, 240), IM_COL32(250, 225, 160, 210), IM_COL32(255, 248, 238, 255)};
    case STREAMER_THEME_LIGHT:
        return {IM_COL32(242, 244, 248, 225), IM_COL32(80, 100, 125, 175), IM_COL32(20, 60, 95, 235), IM_COL32(45, 70, 95, 230),
                IM_COL32(236, 239, 245, 255), IM_COL32(95, 110, 130, 185), IM_COL32(22, 28, 38, 255), IM_COL32(85, 95, 110, 230),
                IM_COL32(15, 105, 175, 255), IM_COL32(0, 80, 150, 255), IM_COL32(0, 150, 85, 255),
                IM_COL32(220, 225, 232, 230), IM_COL32(130, 145, 165, 150), IM_COL32(55, 65, 80, 220),
                IM_COL32(185, 215, 245, 240), IM_COL32(15, 105, 175, 210), IM_COL32(12, 35, 60, 255)};
    case STREAMER_THEME_CUSTOM:
        return streamer_custom_palette(config_live_streamer_custom_bg(), config_live_streamer_custom_accent(),
                                       config_live_streamer_custom_live());
    default:  // Dark
        return {IM_COL32(7, 11, 17, 208), IM_COL32(111, 216, 255, 100), IM_COL32(160, 235, 255, 235), IM_COL32(190, 225, 242, 225),
                IM_COL32(10, 14, 20, 255), IM_COL32(210, 220, 232, 160), IM_COL32(245, 248, 255, 255), IM_COL32(180, 192, 208, 220),
                IM_COL32(111, 216, 255, 255), IM_COL32(160, 235, 255, 255), IM_COL32(120, 240, 170, 255),
                IM_COL32(21, 28, 37, 195), IM_COL32(120, 140, 160, 110), IM_COL32(190, 205, 220, 215),
                IM_COL32(28, 78, 102, 225), IM_COL32(111, 216, 255, 190), IM_COL32(246, 252, 255, 255)};
    }
}
static void streamer_clear_presses(void) {
    streamer_prev_n = 0;
    streamer_hist_n = 0;
    streamer_press_n = 0;
    streamer_press_head = 0;
    streamer_streak = 0;
    streamer_last_press_ns = 0;
    streamer_mvx = streamer_mvy = 0;
    streamer_mv_ns = 0;
    streamer_trail_n = 0;
    streamer_trail_x = streamer_trail_y = 0;
}
// Hidden with the mode still on: the recent history/APM/streak start fresh, the saved KEYS/COMBO totals stay.
static void streamer_clear_hidden(void) { streamer_clear_presses(); }
static void streamer_reset_state(void) {
    streamer_clear_presses();
    streamer_prev_pad = false;
}
// KEYS (total presses) and COMBO (best streak) outlive a run: a small text file beside the settings file
// ("<config>.streamer-stats": keys=N / combo=N). Written at most once a second while they change, and when the box
// hides or is turned off; Reset input statistics in the menu clears it at once.
static void streamer_stats_path(char *out, size_t size) {
    char cfg[1024];
    config_path(cfg, sizeof cfg);
    snprintf(out, size, "%s.streamer-stats", cfg);
}
static void streamer_stats_load(void) {
    if (streamer_stats_loaded) return;
    streamer_stats_loaded = true;
    char path[1100];
    streamer_stats_path(path, sizeof path);
    if (FILE *f = fopen(path, "rb")) {
        char line[128];
        while (fgets(line, sizeof line, f)) {
            int v = 0;
            if (sscanf(line, "keys=%d", &v) == 1 && v > 0) streamer_total = v;
            else if (sscanf(line, "combo=%d", &v) == 1 && v > 0) streamer_best = v;
        }
        fclose(f);
    }
    streamer_stats_dirty = false;
    streamer_stats_saved_ns = SDL_GetTicksNS();
}
static void streamer_stats_save(void) {
    char path[1100];
    streamer_stats_path(path, sizeof path);
    if (FILE *f = fopen(path, "wb")) {
        fprintf(f, "keys=%d\ncombo=%d\n", streamer_total, streamer_best);
        fclose(f);
    }
    streamer_stats_dirty = false;
    streamer_stats_saved_ns = SDL_GetTicksNS();
}
void streamer_stats_reset(void) {  // (the Display tab's Reset input statistics; settings_panel.h)
    streamer_total = streamer_best = 0;
    streamer_stats_loaded = true;
    streamer_stats_dirty = false;
    streamer_stats_save();
}
static bool streamer_is_stick(int code) { return code >= BV_STICK_L_UP && code <= BV_STICK_R_RIGHT; }
static bool streamer_has_code(const int *a, int n, int code) {
    for (int i = 0; i < n; i++)
        if (a[i] == code) return true;
    return false;
}
// What the history strip prints for an input: short and readable (W, Space, L2, D-pad Up, X/Y/A/B, Left paddle 1)
static void streamer_token(int code, bool pad, const char face[4][8], char *out, size_t size) {
    if (pad) {
        switch (code) {
        case ACT_PAD + SDL_GAMEPAD_BUTTON_NORTH: snprintf(out, size, "%s", face[0]); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_WEST: snprintf(out, size, "%s", face[1]); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_EAST: snprintf(out, size, "%s", face[2]); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_SOUTH: snprintf(out, size, "%s", face[3]); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: snprintf(out, size, "L1"); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: snprintf(out, size, "R1"); return;
        case ACT_PAD_LT: snprintf(out, size, "L2"); return;
        case ACT_PAD_RT: snprintf(out, size, "R2"); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_LEFT_STICK: snprintf(out, size, "L3"); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_RIGHT_STICK: snprintf(out, size, "R3"); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_DPAD_UP: snprintf(out, size, "D-pad Up"); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_DPAD_DOWN: snprintf(out, size, "D-pad Down"); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_DPAD_LEFT: snprintf(out, size, "D-pad Left"); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_DPAD_RIGHT: snprintf(out, size, "D-pad Right"); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_START: snprintf(out, size, "Start"); return;
        case ACT_PAD + SDL_GAMEPAD_BUTTON_BACK: snprintf(out, size, "Back"); return;
        default: break;
        }
    } else {
        switch (code) {
        case SDL_SCANCODE_LSHIFT: snprintf(out, size, "LShift"); return;
        case SDL_SCANCODE_RSHIFT: snprintf(out, size, "RShift"); return;
        case SDL_SCANCODE_LCTRL: snprintf(out, size, "LCtrl"); return;
        case SDL_SCANCODE_RCTRL: snprintf(out, size, "RCtrl"); return;
        case SDL_SCANCODE_LALT: snprintf(out, size, "LAlt"); return;
        case SDL_SCANCODE_RALT: snprintf(out, size, "RAlt"); return;
        case SDL_SCANCODE_RETURN: snprintf(out, size, "Enter"); return;
        default: break;
        }
    }
    bv_input_name(code, out, (int)size);
}
static void draw_streamer(uint64_t now, float scale, float mouse_dx, float mouse_dy) {
    int mode = config_live_streamer_mode();
    if (mode == STREAMER_OFF) return;
    bool pad = mode == STREAMER_CONTROLLER ? true : mode == STREAMER_KEYBOARD ? false : host_input_last_device() == 0;
    int raw[96];
    int nraw = host_input_held(raw, 96);
    int held[112], nh = 0;
    auto add = [&](int code) {
        for (int i = 0; i < nh; i++)
            if (held[i] == code) return;
        if (nh < (int)(sizeof held / sizeof *held)) held[nh++] = code;
    };
    int ax[4] = {0, 0, 0, 0};
    if (pad) {
        for (int i = 0; i < nraw; i++) {
            int c = raw[i];
            if (c >= ACT_PAD && (c < ACT_PAD + 0x40 || c == ACT_PAD_LT || c == ACT_PAD_RT)) add(c);
        }
        host_input_pad_axes(ax);
        const int dz = 12000;  // (about 37% of full tilt)
        if (ax[1] > dz) add(BV_STICK_L_UP);
        if (ax[1] < -dz) add(BV_STICK_L_DOWN);
        if (ax[0] < -dz) add(BV_STICK_L_LEFT);
        if (ax[0] > dz) add(BV_STICK_L_RIGHT);
        if (ax[3] > dz) add(BV_STICK_R_UP);
        if (ax[3] < -dz) add(BV_STICK_R_DOWN);
        if (ax[2] < -dz) add(BV_STICK_R_LEFT);
        if (ax[2] > dz) add(BV_STICK_R_RIGHT);
    } else {
        for (int i = 0; i < nraw; i++) {
            int c = raw[i];
            if (c > 0 && c < ACT_PAD) add(c);
        }
    }
    char fn[4][8];
    if (config_live_face_buttons() == FACE_LABEL) {
        host_input_pad_face_labels(fn);
    } else {  // (Switch positions: north X, west Y, east A, south B)
        snprintf(fn[0], sizeof fn[0], "X"), snprintf(fn[1], sizeof fn[1], "Y");
        snprintf(fn[2], sizeof fn[2], "A"), snprintf(fn[3], sizeof fn[3], "B");
    }
    // recent inputs + APM + totals: edges of the inputs that are not stick directions (those are shown by the drawing)
    int ev[112], nev = 0;
    for (int i = 0; i < nh; i++)
        if (!streamer_is_stick(held[i])) ev[nev++] = held[i];
    bool history_on = config_live_streamer_history();
    int apm = 0;
    if (!history_on) {
        streamer_reset_state();
    } else {
        streamer_stats_load();
        if (pad != streamer_prev_pad) streamer_prev_n = 0;
        streamer_prev_pad = pad;
        for (int i = 0; i < nev; i++) {
            if (streamer_has_code(streamer_prev, streamer_prev_n, ev[i])) continue;
            if (streamer_hist_n == STREAMER_HISTORY) {
                memmove(streamer_hist, streamer_hist + 1, sizeof(int) * (STREAMER_HISTORY - 1));
                streamer_hist_n--;
            }
            streamer_hist[streamer_hist_n++] = ev[i];
            streamer_press_ns[streamer_press_head] = now;
            streamer_press_head = (streamer_press_head + 1) % STREAMER_PRESS_RING;
            if (streamer_press_n < STREAMER_PRESS_RING) streamer_press_n++;
            streamer_total++;
            if (streamer_last_press_ns && now - streamer_last_press_ns <= 1500000000ull) streamer_streak++;
            else streamer_streak = 1;
            streamer_last_press_ns = now;
            if (streamer_streak > streamer_best) streamer_best = streamer_streak;
            streamer_stats_dirty = true;
        }
        for (int i = 0; i < nev; i++) streamer_prev[i] = ev[i];
        streamer_prev_n = nev;
        uint64_t cutoff = now > 5000000000ull ? now - 5000000000ull : 0;
        int recent = 0;
        for (int i = 0; i < streamer_press_n; i++) {
            int slot = (streamer_press_head - 1 - i + 2 * STREAMER_PRESS_RING) % STREAMER_PRESS_RING;
            if (streamer_press_ns[slot] >= cutoff) recent++;
        }
        apm = recent * 12;  // (over 5 s: presses * 60 / 5)
        if (streamer_stats_dirty && now - streamer_stats_saved_ns >= 1000000000ull) streamer_stats_save();
    }
    // mouse movement gauge: counts/s smoothed over ~60 ms, clamped to -1..1 (x right, y down)
    float mdt = streamer_mv_ns && now > streamer_mv_ns ? (float)(now - streamer_mv_ns) * 1e-9f : 1.f / 60.f;
    mdt = std::clamp(mdt, 0.001f, 0.1f);
    streamer_mv_ns = now;
    if (!pad) {
        float tx = std::clamp(mouse_dx / mdt / 1800.f, -1.f, 1.f), ty = std::clamp(mouse_dy / mdt / 1800.f, -1.f, 1.f);
        float a = 1.f - expf(-mdt / 0.06f);
        streamer_mvx += (tx - streamer_mvx) * a, streamer_mvy += (ty - streamer_mvy) * a;
        if (fabsf(streamer_mvx) < .015f) streamer_mvx = 0.f;
        if (fabsf(streamer_mvy) < .015f) streamer_mvy = 0.f;
    } else {
        streamer_mvx = streamer_mvy = 0.f;
    }
    bool trail_on = config_live_streamer_mouse_trail() && !pad;
    if (trail_on) {
        streamer_trail_x += mouse_dx * .006f;
        streamer_trail_y += mouse_dy * .006f;
        float tm = sqrtf(streamer_trail_x * streamer_trail_x + streamer_trail_y * streamer_trail_y);
        if (tm > .92f) streamer_trail_x *= .92f / tm, streamer_trail_y *= .92f / tm;
        if (mouse_dx == 0 && mouse_dy == 0) streamer_trail_x *= .85f, streamer_trail_y *= .85f;
        if (fabsf(streamer_trail_x) < .025f && fabsf(streamer_trail_y) < .025f && mouse_dx == 0 && mouse_dy == 0) {
            streamer_trail_x = streamer_trail_y = 0.f;
            streamer_trail_n = 0;
        } else {
            if (streamer_trail_n == 24) {
                memmove(streamer_trail, streamer_trail + 1, sizeof(float) * 2 * 23);
                streamer_trail_n = 23;
            }
            streamer_trail[streamer_trail_n][0] = streamer_trail_x;
            streamer_trail[streamer_trail_n][1] = streamer_trail_y;
            streamer_trail_n++;
        }
    } else {
        streamer_trail_n = 0;
        streamer_trail_x = streamer_trail_y = 0.f;
    }
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    int size_choice = pad ? config_live_streamer_pad_size() : config_live_streamer_key_size();
    int place = pad ? config_live_streamer_pad_position() : config_live_streamer_key_position();
    float k = size_choice == STREAMER_SIZE_SMALL ? .78f : size_choice == STREAMER_SIZE_LARGE ? 1.28f : 1.f;
    float ui = scale * k;
    float margin = std::max(8.f, 12.f * scale);
    float padpx = std::max(5.f, 9.f * ui);
    float title_h = 14.f * ui, gap = 5.f * ui;
    float view_w = std::min((pad ? 320.f : 560.f) * ui, vp->WorkSize.x * (pad ? .34f : .56f));
    if (view_w < 160.f || vp->WorkSize.y < 120.f) return;
    StreamerPalette pal = streamer_palette(config_live_streamer_theme());
    BVParams p;
    p.scheme = pad ? BV_CONTROLLER : BV_KEYBOARD;
    p.held = held;
    p.n_held = nh;
    p.time_s = (float)(now / 1e9);
    p.font_px = (pad ? 13.f : 12.f) * ui;
    p.passive = true;
    p.click_hint = nullptr;
    p.compact_keyboard = !pad && config_live_streamer_compact_keyboard();
    if (pad) {
        for (int i = 0; i < 4; i++) p.face_labels[i] = fn[i];
        p.stick_l[0] = std::clamp(ax[0] / 32767.f, -1.f, 1.f);
        p.stick_l[1] = std::clamp(ax[1] / 32767.f, -1.f, 1.f);
        p.stick_r[0] = std::clamp(ax[2] / 32767.f, -1.f, 1.f);
        p.stick_r[1] = std::clamp(ax[3] / 32767.f, -1.f, 1.f);
    } else {
        p.mouse_dx = streamer_mvx;
        p.mouse_dy = streamer_mvy;
        if (trail_on)
            for (int i = 0; i < streamer_trail_n && i < 24; i++)
                p.mouse_trail[i][0] = streamer_trail[i][0], p.mouse_trail[i][1] = streamer_trail[i][1], p.mouse_trail_n = i + 1;
    }
    p.colors = bv_colors_from(pal.panel, pal.line, pal.text, pal.dim, pal.accent, pal.accent_bright, IM_COL32(255, 140, 90, 255),
                              pal.live);
    float view_h = bv_height(p, view_w);
    std::string extra;
    for (int i = 0; i < nh; i++) {
        if (bv_input_center(p, view_w, held[i], nullptr)) continue;
        char nb[48];
        bv_input_name(held[i], nb, sizeof nb);
        if (!extra.empty()) extra += "  ";
        extra += nb;
    }
    float extra_h = extra.empty() ? 0.f : 15.f * ui + 2.f * ui;
    float hist_h = history_on ? 19.f * ui : 0.f;
    float panel_w = view_w + 2 * padpx, panel_h = padpx + title_h + gap + view_h + extra_h + hist_h + padpx;
    if (panel_h > vp->WorkSize.y - 2 * margin || panel_w > vp->WorkSize.x - 2 * margin) return;
    ImVec2 pos((place == STREAMER_POS_BL || place == STREAMER_POS_TL) ? vp->WorkPos.x + margin
                                                                    : vp->WorkPos.x + vp->WorkSize.x - panel_w - margin,
               (place == STREAMER_POS_BL || place == STREAMER_POS_BR) ? vp->WorkPos.y + vp->WorkSize.y - panel_h - margin
                                                                      : vp->WorkPos.y + margin);
    pos.x = std::clamp(pos.x, vp->WorkPos.x, vp->WorkPos.x + std::max(0.f, vp->WorkSize.x - panel_w));
    pos.y = std::clamp(pos.y, vp->WorkPos.y, vp->WorkPos.y + std::max(0.f, vp->WorkSize.y - panel_h));
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(ImVec2(panel_w, panel_h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::Begin("##streamer_input", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs |
                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse);
    streamer_dl = ImGui::GetWindowDrawList();
    streamer_dl_alpha = std::clamp((pad ? config_live_streamer_pad_opacity() : config_live_streamer_key_opacity()) / 100.f, 0.f, 1.f);
    ImDrawList *dl = streamer_dl;
    ImVec2 p1(pos.x + panel_w, pos.y + panel_h);
    float round = 8.f * ui;
    dl->AddRectFilled(pos, p1, pal.bg, round);
    if (config_live_streamer_theme() == STREAMER_THEME_HUNTER) {  // the game's own window: a red and a green rule
        dl->AddRectFilled(ImVec2(pos.x + round, pos.y), ImVec2(p1.x - round, pos.y + 2 * scale), IM_COL32(176, 34, 30, 255));
        dl->AddRectFilled(ImVec2(pos.x + round, p1.y - 2 * scale), ImVec2(p1.x - round, p1.y), IM_COL32(80, 142, 54, 255));
    }
    dl->AddRect(pos, p1, pal.border, round, 0, std::max(1.f, 1.4f * scale));
    const char *title = settings_text(config_language(), pad ? "Controller" : "Keyboard");
    dl->AddText(ImGui::GetFont(), 12.5f * ui, ImVec2(pos.x + padpx, pos.y + padpx - scale), pal.title, title);
    if (history_on) {
        char stats[96];
        snprintf(stats, sizeof stats, "APM %d  KEYS %d  COMBO %d", apm, streamer_total, streamer_best);
        float ts = 10.5f * ui;
        ImVec2 sz = ImGui::GetFont()->CalcTextSizeA(ts, FLT_MAX, 0.f, stats);
        dl->AddText(ImGui::GetFont(), ts, ImVec2(pos.x + panel_w - padpx - sz.x, pos.y + padpx + (title_h - ts * 1.25f) * .5f - scale),
                    pal.apm, stats);
    }
    ImGui::SetCursorPos(ImVec2(padpx, padpx + title_h + gap));
    bv_draw("##streamer_view", view_w, view_h, p);
    ImGui::Dummy(ImVec2(view_w, view_h));  // (the passive drawing submits no item: keep the cursor inside the window)
    float y = pos.y + padpx + title_h + gap + view_h + 3.f * ui;
    if (!extra.empty()) {
        dl->AddText(ImGui::GetFont(), 11.5f * ui, ImVec2(pos.x + padpx, y), pal.apm, extra.c_str());
        y += 13.f * ui + 2.f * ui;
    }
    if (history_on && streamer_hist_n > 0) {
        float ts = 10.5f * ui, cp = 5.f * ui, ch = ts + 4.5f * ui, cg = 4.f * ui;
        struct HChip { char text[48]; bool newest; };
        std::vector<HChip> chips;
        float used = 0;
        for (int i = streamer_hist_n - 1; i >= 0; i--) {
            char tok[48];
            streamer_token(streamer_hist[i], pad, fn, tok, sizeof tok);
            float tw = ImGui::GetFont()->CalcTextSizeA(ts, FLT_MAX, 0.f, tok).x + 2 * cp;
            float addw = tw + (chips.empty() ? 0.f : cg);
            if (used + addw > view_w) break;
            HChip c;
            snprintf(c.text, sizeof c.text, "%s", tok);
            c.newest = i == streamer_hist_n - 1;
            chips.push_back(c);
            used += addw;
        }
        float x = pos.x + padpx + view_w - used;
        for (int i = (int)chips.size() - 1; i >= 0; i--) {
            float tw = ImGui::GetFont()->CalcTextSizeA(ts, FLT_MAX, 0.f, chips[i].text).x + 2 * cp;
            ImU32 bg = chips[i].newest ? pal.new_bg : pal.chip_bg;
            ImU32 bd = chips[i].newest ? pal.new_bd : pal.chip_bd;
            ImU32 tc = chips[i].newest ? pal.new_text : pal.chip_text;
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + tw, y + ch), bg, ch * .35f);
            dl->AddRect(ImVec2(x, y), ImVec2(x + tw, y + ch), bd, ch * .35f, 0, std::max(1.f, 1.2f * scale));
            dl->AddText(ImGui::GetFont(), ts, ImVec2(x + cp, y + (ch - ts * 1.25f) * .5f), tc, chips[i].text);
            x += tw + cg;
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}

// ------------------------------------------------------------------ HDR analysis ([HDR] Analysis)
// Lilium's HDR analysis, roughly: the picture's nits and gamut in the top left, a waveform (brightness by screen
// column, log scale) in the bottom right, from what the GPU measured (nvn/vulkan/hdr.c vk_hdr_analyze). Drawn at UI
// brightness and not measured itself.
static HdrStats g_hdr_stats;
static void draw_hdr_analysis(const HdrStats &st, float scale) {
    ImGuiIO &io = ImGui::GetIO();
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
    float top = config_show_fps() ? 50 * scale : 10 * scale;
    ImGui::SetNextWindowPos(ImVec2(10 * scale, top), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.6f);
    if (ImGui::Begin("HDR analysis##stats", nullptr, flags)) {
        ImGui::Text("HDR analysis (%s)", st.pq ? "HDR10" : "scRGB");
        ImGui::Text("        %10s %10s", "nits", "CLL");
        ImGui::Text("max     %10.2f %10.2f", st.max_nits, st.max_cll);
        ImGui::Text("avg     %10.2f %10.2f", st.avg_nits, st.avg_cll);
        ImGui::Text("min     %10.4f", st.min_nits);
        ImGui::Text("centre  %10.2f %10.2f", st.center_nits, st.center_cll);
        ImGui::Text("BT.709  %9.3f%%", st.bt709);
        ImGui::Text("DCI-P3  %9.3f%%", st.p3);
        ImGui::Text("BT.2020 %9.3f%%", st.bt2020);
        if (st.outside > 0) ImGui::Text("outside %9.3f%%", st.outside);
        ImGui::Text("peak %.0f  game %.0f  UI %.0f", st.peak, st.game, st.ui);
    }
    ImGui::End();
    // the centre's spot
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    ImVec2 c(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
    float r = 6 * scale;
    dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x + r, c.y), IM_COL32(255, 255, 255, 160), 1.0f);
    dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r), IM_COL32(255, 255, 255, 160), 1.0f);
    // the waveform
    float gw = io.DisplaySize.x * 0.34f, gh = io.DisplaySize.y * 0.30f, label = ImGui::CalcTextSize("10000").x + 8 * scale;
    ImVec2 p1(io.DisplaySize.x - 10 * scale, io.DisplaySize.y - 10 * scale), p0(p1.x - gw, p1.y - gh);
    dl->AddRectFilled(ImVec2(p0.x - label, p0.y - 4 * scale), ImVec2(p1.x + 4 * scale, p1.y + 4 * scale), IM_COL32(0, 0, 0, 170));
    auto y_of = [&](float nits) {
        float v = (log10f(fmaxf(nits, 1e-6f)) - HDR_WF_LO) / (HDR_WF_HI - HDR_WF_LO);
        return p1.y - fminf(fmaxf(v, 0.f), 1.f) * gh;
    };
    static const float marks[] = {0.01f, 0.05f, 0.25f, 1, 2.5f, 10, 25, 100, 400, 1000, 4000, 10000};
    for (float m : marks) {
        float y = y_of(m);
        dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), IM_COL32(255, 255, 255, 40));
        char t[16];
        snprintf(t, sizeof t, m < 1 ? "%.2f" : m < 10 && m != floorf(m) ? "%.1f" : "%.0f", m);
        dl->AddText(ImVec2(p0.x - label + 2 * scale, y - ImGui::GetFontSize() * 0.5f), IM_COL32(200, 200, 200, 255), t);
    }
    float cw = gw / HDR_WF_W, ch = gh / HDR_WF_H, lmax = logf(1.0f + (float)st.wf_max);
    for (int row = 0; row < HDR_WF_H; row++)
        for (int col = 0; col < HDR_WF_W; col++) {
            uint32_t v = st.wf[row][col];
            if (!v) continue;
            float a = lmax > 0 ? logf(1.0f + (float)v) / lmax : 1.0f;
            int alpha = (int)(60 + 195 * a);
            ImVec2 q0(p0.x + col * cw, p1.y - (row + 1) * ch);
            dl->AddRectFilled(q0, ImVec2(q0.x + cw + 0.5f, q0.y + ch + 0.5f), IM_COL32(255, 255, 255, alpha));
        }
    float yp = y_of(st.peak), yg = y_of(st.game);  // (the peak: red; the game's white: yellow)
    dl->AddLine(ImVec2(p0.x, yp), ImVec2(p1.x, yp), IM_COL32(255, 60, 60, 220), 1.5f);
    dl->AddLine(ImVec2(p0.x, yg), ImVec2(p1.x, yg), IM_COL32(255, 210, 60, 160), 1.0f);
}

// ------------------------------------------------------------------ loading indicator
// A spinner and "Loading" in the bottom right corner, with the mods' count while romfs.c layers them and then the
// shader prewarm's while it runs: on the black
// window until the game's first frame (overlay_loading: device.c's loading screen), then over the game while the
// prewarm still has programs left, and for the game's first second at least (its own first frames are black too).
// Then it fades and stays gone. (Under g_frame_lock: the loading screen's thread and the game's both draw it.)
static const uint64_t LOADING_HOLD_NS = 1000000000ull, LOADING_FADE_NS = 400000000ull;
static uint64_t g_loading_t0, g_loading_fade;  // the game's first overlay frame; when the fade began (0: not yet)
static bool g_loading_over;

static float loading_alpha(uint64_t now) {  // (the game's frames)
    if (!g_config.loading_indicator) g_loading_over = true;  // ([Performance] LoadingIndicator = Off: never)
    if (g_loading_over) return 0;
    if (!g_loading_t0) g_loading_t0 = now;
    if (!g_loading_fade && now - g_loading_t0 >= LOADING_HOLD_NS && !shader_prewarm_progress(nullptr, nullptr))
        g_loading_fade = now;
    if (!g_loading_fade) return 1;
    float a = 1 - (now - g_loading_fade) / (float)LOADING_FADE_NS;
    if (a <= 0) g_loading_over = true;
    return std::max(a, 0.0f);
}

// Pause/Suspend (runtime/pause.h): the held picture dimmed, PAUSED in the middle. Behind every window (the settings
// menu, Forge's), which stay usable meanwhile.
static void draw_paused() {
    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    ImVec2 p0 = vp->Pos, p1(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y);
    dl->AddRectFilled(p0, p1, IM_COL32(0, 0, 0, 140));
    const char *text = settings_text(config_language(), "PAUSED");
    ImFont *font = ImGui::GetFont();
    float size = std::max(vp->Size.y * .075f, 24.f);  // (a fixed share of the window's height)
    ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0, text);
    ImVec2 at(p0.x + (vp->Size.x - ts.x) * .5f, p0.y + (vp->Size.y - ts.y) * .5f);
    float sh = std::max(size * .05f, 1.f);
    dl->AddText(font, size, ImVec2(at.x + sh, at.y + sh), IM_COL32(0, 0, 0, 200), text);
    dl->AddText(font, size, at, IM_COL32(255, 255, 255, 255), text);
}

static void draw_loading(uint64_t now, float scale, float alpha) {
    auto color = [alpha](float r, float g, float b, float a) {
        return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, a * alpha));
    };
    int language = config_language();
    const char *title = settings_text(language, "Loading");
    uint64_t done, total;
    int mods_done, mods_total;
    char line[128] = "", widest[128] = "";
    if (romfs_mods_progress(&mods_done, &mods_total)) {  // (before the game's first frame: a big mod can take a while)
        if (!mods_total) {
            snprintf(line, sizeof line, "%s  %d %s", settings_text(language, "Reading mods"), mods_done,
                     settings_text(language, "files"));
            snprintf(widest, sizeof widest, "%s", line);
        } else {
            const char *what = settings_text(language, "Applying mods");
            snprintf(line, sizeof line, "%s  %d / %d", what, mods_done, mods_total);
            snprintf(widest, sizeof widest, "%s  %d / %d", what, mods_total, mods_total);
        }
    } else if (shader_prewarm_progress(&done, &total) && total) {
        const char *what = settings_text(language, "Compiling shaders");
        snprintf(line, sizeof line, "%s  %llu / %llu", what, (unsigned long long)done, (unsigned long long)total);
        snprintf(widest, sizeof widest, "%s  %llu / %llu", what, (unsigned long long)total, (unsigned long long)total);
    }
    ImGuiViewport *vp = ImGui::GetMainViewport();
    ImFont *font = ImGui::GetFont();
    float size = ImGui::GetFontSize() * 1.25f, small = ImGui::GetFontSize(), pad = 10 * scale, gap = 3 * scale;
    float r = size * 0.55f, margin = 24 * scale;
    ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0, title);
    ImVec2 ls = line[0] ? font->CalcTextSizeA(small, FLT_MAX, 0, widest) : ImVec2(0, 0);  // (no jitter as it counts)
    float w = pad + 2 * r + pad + std::max(ts.x, ls.x) + pad, h = pad + ts.y + (line[0] ? gap + ls.y : 0) + pad;
    ImVec2 p1(vp->WorkPos.x + vp->WorkSize.x - margin, vp->WorkPos.y + vp->WorkSize.y - margin), p0(p1.x - w, p1.y - h);
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(p0, p1, color(.025f, .04f, .065f, .85f), 6 * scale);
    ImVec2 c(p0.x + pad + r, (p0.y + p1.y) * 0.5f);  // (a three-quarter ring, once round a second)
    const float pi = 3.14159265f;
    float a0 = (float)(now % 1000000000ull) / 1e9f * 2 * pi;
    dl->PathArcTo(c, r, a0, a0 + pi * 1.5f, 32);
    dl->PathStroke(color(1, .72f, .3f, 1), ImDrawFlags_None, 3 * scale);
    ImVec2 at(c.x + r + pad, p0.y + pad);
    dl->AddText(font, size, at, color(.96f, .97f, 1, 1), title);
    if (line[0]) dl->AddText(font, small, ImVec2(at.x, at.y + ts.y + gap), color(.72f, .76f, .84f, 1), line);
}

// ------------------------------------------------------------------ frames (game thread)
static std::mutex g_snap_lock;  // the copy the render thread draws
static ImDrawData g_snap;
static bool g_snap_notice;  // (under g_snap_lock) g_snap draws a notice
static std::atomic<bool> g_notice_hold;  // notices left out of the frames built (overlay_notice_hold)
static std::atomic<uint32_t> g_disp_w, g_disp_h;
static bool g_plugins_init;
static uint64_t g_last_ns;

// The display's size and scale, the style scaled to it, the time step (under g_frame_lock)
static float frame_setup(ImGuiIO &io, uint32_t w, uint32_t h, uint64_t now) {
    io.DisplaySize = ImVec2((float)w, (float)h);
    io.DisplayFramebufferScale = ImVec2(1, 1);
    float scale = std::max(1.0f, h / 720.0f);  // (Forge's sizes are for the console's 720p screen)
    if (scale != g_scale) {
        ImGuiStyle &style = ImGui::GetStyle();
        style = g_base_style;
        style.ScaleAllSizes(scale);
        style.FontScaleDpi = scale;
        g_scale = scale;
    }
    io.DeltaTime = g_last_ns ? std::clamp((now - g_last_ns) / 1e9f, 1e-4f, 0.1f) : 1.0f / 30;
    g_last_ns = now;
    return scale;
}

// The Forge window at [Application] ForgeMenuScale (k: 1 = 100%): the style's sizes and its fonts, for the window, the
// plugins' settings in it and the popups they open. Not for the rest of the frame: the settings menu has a scale of its
// own, and what plugins draw over the game (forge_onImGuiFreeRender) is placed to the game's picture. FontScaleDpi
// rather than a pushed font size, so that a plugin's own PushFont sizes grow too.
struct ForgeStyle { ImGuiStyle before, scaled; };
static void forge_scale_begin(ForgeStyle &f, float k) {
    ImGuiStyle &style = ImGui::GetStyle();
    f.before = style;
    style.ScaleAllSizes(k);
    style.FontScaleDpi *= k;
    ImGui::UpdateCurrentFontSize(0.0f);
    f.scaled = style;
}
// Back to the sizes before, but for what a plugin has changed in the style itself meanwhile (igGetStyle), which stays
static void forge_scale_end(const ForgeStyle &f) {
    static_assert(sizeof(ImGuiStyle) % 4 == 0, "the style is compared in words");
    char *now = (char *)&ImGui::GetStyle();
    const char *before = (const char *)&f.before, *scaled = (const char *)&f.scaled;
    for (size_t i = 0; i < sizeof(ImGuiStyle); i += 4)
        if (!memcmp(now + i, scaled + i, 4)) memcpy(now + i, before + i, 4);
    ImGui::UpdateCurrentFontSize(0.0f);
}

// The Forge window's size follows the scale when it changes, within the screen. The size wanted is kept beside the one
// that fitted, so that a scale tried and taken back gives the window its size back.
static float g_forge_k;  // the scale the window's size is for (0: no frame yet)
static void forge_window_rescale(float k) {  // (in the window)
    static ImVec2 wanted, given;
    if (k == g_forge_k) return;
    ImGuiWindow *w = ImGui::GetCurrentWindow();
    ImVec2 from = w->SizeFull.x == given.x && w->SizeFull.y == given.y ? wanted : w->SizeFull;
    ImVec2 screen = ImGui::GetIO().DisplaySize;
    wanted = ImVec2(from.x * k / g_forge_k, from.y * k / g_forge_k);
    given.x = (float)(int)(std::min(wanted.x, std::max(screen.x - w->Pos.x, screen.x * 0.5f)) + 0.5f);
    given.y = (float)(int)(std::min(wanted.y, std::max(screen.y - w->Pos.y, screen.y * 0.5f)) + 0.5f);
    ImGui::SetWindowSize(given);
    g_forge_k = k;
}

static void snap_clear(void) {
    for (ImDrawList *l : g_snap.CmdLists) IM_DELETE(l);
    g_snap.CmdLists.resize(0);
    g_snap.CmdListsCount = g_snap.TotalIdxCount = g_snap.TotalVtxCount = 0;
    g_snap.Valid = false;
    g_snap_notice = false;
}

// The screenshot key's picture is taken without a notice on it (the last one's "Screenshot saved"): device.c holds
// the shot while the frame drawn has one, and asks for the frames built from now on to leave notices out.
void overlay_notice_hold(bool hold) { g_notice_hold = hold; }
bool overlay_notice_drawn(void) {
    std::lock_guard<std::mutex> l(g_snap_lock);
    return g_snap.Valid && g_snap_notice;
}

// A texture ImGui wants made whose descriptor set could not be had (VK_ERROR_OUT_OF_POOL_MEMORY: the backend's pool
// full). The backend still made its image, gave it a null set and marked it ready, and the next draw naming it
// asserts ("ImDrawCmd is referring to ImTextureData that wasn't uploaded"). Undo it and ask again next frame, by
// when textures ImGui let go of (an outgrown font atlas: freed after ImageCount frames) have freed their sets.
// VkOverlayTex: the backend's ImGui_ImplVulkan_Texture (imgui_impl_vulkan.cpp, internal to it), field for field.
#ifndef MHGU_NULL_BACKEND
struct VkOverlayTex { VkDeviceMemory memory; VkImage image; VkImageView view; VkDescriptorSet set; };
static VkDevice g_dev;
static bool tex_create_failed(ImTextureData *tex) {
    VkOverlayTex *bt = (VkOverlayTex *)tex->BackendUserData;
    if (!bt || bt->set != VK_NULL_HANDLE) return false;
    static int logged;
    if (logged++ < 8) LOG("[forge] ImGui texture %dx%d: no descriptor set free, again next frame\n", tex->Width, tex->Height);
    vkDestroyImageView(g_dev, bt->view, nullptr);
    vkDestroyImage(g_dev, bt->image, nullptr);
    vkFreeMemory(g_dev, bt->memory, nullptr);
    IM_FREE(bt);
    tex->BackendUserData = nullptr;
    tex->SetStatus(ImTextureStatus_WantCreate);
    return true;
}
#else
static bool tex_create_failed(ImTextureData *) { return false; }
#endif

// Plugins reach ImGui's textures (their mirrors, runtime/forge_imgui.c) and draw with texture references of their own.
// A texture's update rectangle is kept inside it (the backend copies that rectangle of its pixels), and a draw naming a
// texture by a bare ID (no ImTextureData) must name one of ImGui's textures or a plugin's registered one (a tag):
// anything else would reach the Vulkan driver as a descriptor set handle. Such a draw is left out (an empty clip, as
// draw_snap does).
static void tex_update_rect_clamp(ImTextureData *tex) {
    ImTextureRect &r = tex->UpdateRect;
    int w = tex->Width > 0 ? tex->Width : 0, h = tex->Height > 0 ? tex->Height : 0;
    if (r.x > w) r.x = (unsigned short)w;
    if (r.y > h) r.y = (unsigned short)h;
    if (r.x + r.w > w) r.w = (unsigned short)(w - r.x);
    if (r.y + r.h > h) r.h = (unsigned short)(h - r.y);
}
static bool user_tex_tagged(uint64_t id);
static void snap_texids_check(void) {
    std::vector<ImTextureID> known;
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures)
        if (tex->TexID != ImTextureID_Invalid) known.push_back(tex->TexID);
    for (ImDrawList *list : g_snap.CmdLists)
        for (ImDrawCmd &cmd : list->CmdBuffer) {
            if (cmd.UserCallback || cmd.TexRef._TexData || user_tex_tagged(cmd.TexRef._TexID)) continue;
            if (std::find(known.begin(), known.end(), cmd.TexRef._TexID) != known.end()) continue;
            static bool told;
            if (!told) told = true, LOG("[forge] a plugin draws with texture %llx, which is none of ImGui's: left out\n",
                                        (unsigned long long)cmd.TexRef._TexID);
            cmd.ClipRect = ImVec4(0, 0, 0, 0);
        }
}

// ---- P4 RM textures + custom drawing (origin-relative coordinates, colors 0xRRGGBBAA) ---------------------------
#define RM_TEX_MAX 64
struct RmTexSlot { ImTextureData *tex; int alive; int w, h; };
static RmTexSlot g_rm_tex[RM_TEX_MAX];
static ImVec2 g_rm_origin, g_rm_content;
static ImU32 rm_col(uint32_t c) { return IM_COL32((c >> 24) & 255, (c >> 16) & 255, (c >> 8) & 255, c & 255); }
static ImVec2 rm_pt(float x, float y) { return ImVec2(g_rm_origin.x + x, g_rm_origin.y + y); }
static RmTexSlot *rm_tex_slot(int handle) {
    if (handle < 1 || handle > RM_TEX_MAX) return NULL;
    RmTexSlot *s = &g_rm_tex[handle - 1];
    return s->tex && s->alive ? s : NULL;
}
int rm_ui_texture_create_raw(const void *rgba, int w, int h) {
    if (!rgba || w < 1 || h < 1 || w > 2048 || h > 2048) return 0;
    if (!ImGui::GetCurrentContext()) return 0;
    for (int i = 0; i < RM_TEX_MAX; i++) {
        if (g_rm_tex[i].tex) continue;
        ImTextureData *t = IM_NEW(ImTextureData)();
        t->Create(ImTextureFormat_RGBA32, w, h);
        memcpy(t->Pixels, rgba, (size_t)w * h * 4);
        ImGui::RegisterUserTexture(t);
        g_rm_tex[i].tex = t;
        g_rm_tex[i].alive = 1;
        g_rm_tex[i].w = w;
        g_rm_tex[i].h = h;
        return i + 1;
    }
    return 0;
}
void rm_ui_texture_destroy(int handle) {
    if (handle < 1 || handle > RM_TEX_MAX) return;
    RmTexSlot *s = &g_rm_tex[handle - 1];
    if (!s->tex || !s->alive) return;
    s->alive = 0;
    s->tex->WantDestroyNextFrame = true;  // ImGui sets WantDestroy, backend frees after ImageCount frames
}
void rm_ui_textures_reset(void) {
    for (int i = 0; i < RM_TEX_MAX; i++)
        if (g_rm_tex[i].tex && g_rm_tex[i].alive) {
            g_rm_tex[i].alive = 0;
            g_rm_tex[i].tex->WantDestroyNextFrame = true;
        }
}
static void rm_tex_cleanup(void) {
    if (!ImGui::GetCurrentContext()) return;
    for (int i = 0; i < RM_TEX_MAX; i++) {
        RmTexSlot *s = &g_rm_tex[i];
        if (!s->tex || s->alive) continue;
        if (s->tex->Status == ImTextureStatus_Destroyed) {
            ImGui::UnregisterUserTexture(s->tex);
            IM_DELETE(s->tex);
            memset(s, 0, sizeof *s);
        }
    }
}
static void rm_ui_space_draw(float h) { ImGui::Dummy(ImVec2(0, h > 0 ? h : 0)); }
static void rm_ui_rect_draw(float x, float y, float w, float h, uint32_t c) {
    if (w > 0 && h > 0) ImGui::GetWindowDrawList()->AddRectFilled(rm_pt(x, y), rm_pt(x + w, y + h), rm_col(c));
}
static void rm_ui_line_draw(float x1, float y1, float x2, float y2, float th, uint32_t c) {
    ImGui::GetWindowDrawList()->AddLine(rm_pt(x1, y1), rm_pt(x2, y2), rm_col(c), th > 0 ? th : 1.0f);
}
static void rm_ui_text_at_draw(float x, float y, const char *s, uint32_t c) {
    if (s && *s) ImGui::GetWindowDrawList()->AddText(rm_pt(x, y), rm_col(c), s);
}
static void rm_ui_image_draw(int handle, float w, float h) {
    RmTexSlot *s = rm_tex_slot(handle);
    if (!s) return;
    if (w <= 0) w = (float)s->w;
    if (h <= 0) h = (float)s->h;
    ImGui::Image(s->tex->GetTexRef(), ImVec2(w, h));
}
static void rm_ui_image_at_draw(int handle, float x, float y, float w, float h) {
    RmTexSlot *s = rm_tex_slot(handle);
    if (!s) return;
    if (w <= 0) w = (float)s->w;
    if (h <= 0) h = (float)s->h;
    ImGui::GetWindowDrawList()->AddImage(s->tex->GetTexRef(), rm_pt(x, y), rm_pt(x + w, y + h));
}
static void hud_image(int handle, float x, float y, float x2, float y2,
                      float u, float v, float u2, float v2, uint32_t color) {
    RmTexSlot *s = rm_tex_slot(handle);
    if (s) ImGui::GetForegroundDrawList()->AddImage(s->tex->GetTexRef(), {x,y}, {x2,y2}, {u,v}, {u2,v2}, rm_col(color));
}
static void hud_rect(float x, float y, float x2, float y2, uint32_t color, float rounding) {
    ImGui::GetForegroundDrawList()->AddRectFilled({x,y}, {x2,y2}, rm_col(color), rounding);
}
static void hud_circle(float x, float y, float r, uint32_t color) {
    if (r > 0) ImGui::GetForegroundDrawList()->AddCircleFilled({x,y}, r, rm_col(color));
}
static void hud_triangle(float x, float y, float x2, float y2, float x3, float y3, uint32_t color) {
    ImGui::GetForegroundDrawList()->AddTriangleFilled({x,y}, {x2,y2}, {x3,y3}, rm_col(color));
}
static void hud_text(float x, float y, float size, uint32_t color, const char *text) {
    if (text && size > 0) ImGui::GetForegroundDrawList()->AddText(ImGui::GetFont(), size, {x,y}, rm_col(color), text);
}
static void hud_measure(float size, const char *text, float *w, float *h) {
    ImVec2 m = text && size > 0 ? ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, text) : ImVec2();
    if (w) *w = m.x;
    if (h) *h = m.y;
}
static void rm_ui_progress_draw(float x, float y, float w, float h, float frac, uint32_t fg, uint32_t bg) {
    if (w <= 0) return;
    if (h <= 0) h = 8;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(rm_pt(x, y), rm_pt(x + w, y + h), rm_col(bg));
    if (frac > 0) dl->AddRectFilled(rm_pt(x, y), rm_pt(x + w * frac, y + h), rm_col(fg));
}
static float rm_ui_content_w_draw(void) { return g_rm_content.x; }
static float rm_ui_content_h_draw(void) { return g_rm_content.y; }

// ---- RM custom UI fonts (rm.ui_font* / native rm_native_ui_font_v1 / WASM rm_ui_font*) -------------------------
#define RM_FONT_MAX RM_UI_FONT_MAX
struct RmFontSlot { ImFont *font; float size; int alive; };
static RmFontSlot g_rm_fonts[RM_FONT_MAX];
static char g_rm_font_err[240];
static int g_rm_font_push_depth;
static bool g_rm_in_panel_draw;  // (set around mod UI callbacks: a font cannot be added while a frame is being built)

static void rm_font_fail(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_rm_font_err, sizeof g_rm_font_err, fmt, ap);
    va_end(ap);
    LOG("[rm] ui font: %s\n", g_rm_font_err);
}
static int rm_ui_font_add_data(const void *data, uint32_t len, float size_px) {
    g_rm_font_err[0] = 0;
    if (!ImGui::GetCurrentContext()) { rm_font_fail("overlay is not initialized"); return 0; }
    if (g_rm_in_panel_draw) { rm_font_fail("load fonts in rmod_init or host.frame, not inside a panel/HUD draw"); return 0; }
    if (!data || len < 128 || len > FONT_MAX) { rm_font_fail("font data must be 128 B .. 64 MiB"); return 0; }
    float size = size_px > 0 ? size_px : g_font_size;
    if (size < 6 || size > 128) { rm_font_fail("font size must be 6..128 px (got %.1f)", (double)size); return 0; }
    const char *why = font_problem((const unsigned char *)data, len, 0, true);
    if (why) { rm_font_fail("not a font ImGui can read: %s", why); return 0; }
    int slot = -1;
    for (int i = 0; i < RM_FONT_MAX; i++) if (!g_rm_fonts[i].alive) { slot = i; break; }
    if (slot < 0) { rm_font_fail("no free font slot (at most %d custom fonts)", RM_FONT_MAX); return 0; }
    void *owned = font_for_imgui(data, len);
    if (!owned) { rm_font_fail("out of memory"); return 0; }
    ImFontConfig cfg;
    cfg.SizePixels = size;
    ImFont *f = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(owned, (int)len, size, &cfg);
    if (!f) { rm_font_fail("ImGui rejected the font"); return 0; }
    // Missing glyphs fall back to the bundled CJK subset (Korean etc.), the bundled monochrome emoji and ImGui's
    // default Latin vector font; the custom font's own glyphs come first.
    std::string cjk = release_font("mhguxx-relink-cjk.otf");
    if (!cjk.empty()) font_merge_at(f, cjk.c_str(), 0, false, size);
    std::string emoji = release_font("NotoEmoji-Regular.ttf");
    if (!emoji.empty()) font_merge_at(f, emoji.c_str(), 0, false, size);
    std::string thai = release_font("NotoSansThai-Regular.ttf");
    if (!thai.empty()) font_merge_at(f, thai.c_str(), 0, false, size);
    ImFontConfig def;
    def.MergeMode = true;
    def.DstFont = f;
    def.SizePixels = size;
    ImGui::GetIO().Fonts->AddFontDefault(&def);
    g_rm_fonts[slot] = {f, size, 1};
    LOG("[rm] ui font #%d loaded (%u bytes, %.0f px; fallbacks CJK %s, emoji %s)\n", slot + 1, len, (double)size,
        cjk.empty() ? "none" : "bundled", emoji.empty() ? "none" : "bundled");
    return slot + 1;
}
static int rm_ui_font_add(const void *data, uint32_t len, float size_px) {
    return rm_ui_font_add_data(data, len, size_px);
}
static int rm_ui_font_add_builtin(const char *name, float size_px) {
    g_rm_font_err[0] = 0;
    if (!name || !*name) { rm_font_fail("builtin font name required (jetbrains, cjk, emoji)"); return 0; }
    const char *base = name;
    while (*base == '@') base++;
    char low[32];
    size_t i = 0;
    for (; base[i] && i + 1 < sizeof low; i++) low[i] = (char)tolower((unsigned char)base[i]);
    low[i] = 0;
    const char *file = NULL;
    if (!strcmp(low, "jetbrains") || !strcmp(low, "ui") || !strcmp(low, "default")) file = "JetBrainsMapleMono-Regular.ttf";
    else if (!strcmp(low, "cjk")) file = "mhguxx-relink-cjk.otf";
    else if (!strcmp(low, "emoji")) file = "NotoEmoji-Regular.ttf";
    else { rm_font_fail("unknown bundled font '%s' (use jetbrains, cjk or emoji)", name); return 0; }
    std::string path = release_font(file);
    if (path.empty()) { rm_font_fail("bundled font %s is not installed beside the program/assets", file); return 0; }
    size_t n = 0;
    void *bytes = font_file(path.c_str(), &n);
    if (!bytes) { rm_font_fail("cannot read bundled font %s", path.c_str()); return 0; }
    int h = rm_ui_font_add_data(bytes, (uint32_t)n, size_px);
    SDL_free(bytes);
    return h;
}
static int rm_ui_font_push(int handle) {
    if (handle < 1 || handle > RM_FONT_MAX) return 0;
    RmFontSlot *s = &g_rm_fonts[handle - 1];
    if (!s->alive || !s->font) return 0;
    ImGui::PushFont(s->font, s->size);
    g_rm_font_push_depth++;
    return 1;
}
static void rm_ui_font_pop(void) {
    if (g_rm_font_push_depth > 0) {
        ImGui::PopFont();
        g_rm_font_push_depth--;
    }
}
static const char *rm_ui_font_last_error(void) { return g_rm_font_err; }
static const RmUiFontOps g_rm_font_ops = {rm_ui_font_add, rm_ui_font_add_builtin, rm_ui_font_push, rm_ui_font_pop,
                                          rm_ui_font_last_error};
static void rm_ui_font_bind_overlay(void) { rm_ui_font_bind(&g_rm_font_ops); }

static void rm_ui_text_draw(const char *s) { ImGui::TextUnformatted(s ? s : ""); }
static int rm_ui_button_draw(const char *l) { return ImGui::Button(l ? l : "") ? 1 : 0; }
static int rm_ui_checkbox_draw(const char *l, int v) {
    bool b = v != 0;
    ImGui::Checkbox(l ? l : "", &b);
    return b ? 1 : 0;
}
static double rm_ui_slider_draw(const char *l, double v, double mn, double mx, double st) {
    float f = (float)v;
    if (g_mod_front && l) {
        const float w = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(std::max(w * .32f, std::min(w * .58f,
            w - ImGui::CalcTextSize(l, nullptr, true).x - ImGui::GetStyle().ItemInnerSpacing.x)));
    }
    ImGui::DragFloat(l ? l : "", &f, (float)(st > 0 ? st : 0.1), (float)mn, (float)mx, "%.2f");
    return (double)f;
}
static int rm_ui_input_draw(const char *l, char *buf, int size) {
    if (!buf || size < 2) return 0;
    return ImGui::InputText(l ? l : "", buf, (size_t)size) ? 1 : 0;
}
static bool g_rm_tree[16];
static int g_rm_tree_n;
static int rm_ui_table_draw(const char *l, const char *data) {
    char tmp[2048];
    snprintf(tmp, sizeof tmp, "%s", data ? data : "");
    const char *rows[33][8];
    int ncols = 0, nrows = 0;
    char *line = tmp;
    while (line && *line && nrows < 33) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        if (*line) {
            int c = 0;
            char *p = line;
            while (p && c < 8) {
                char *bar = strchr(p, '|');
                if (bar) *bar = 0;
                rows[nrows][c++] = p;
                p = bar ? bar + 1 : nullptr;
            }
            if (nrows == 0) ncols = c;
            nrows++;
        }
        line = nl ? nl + 1 : nullptr;
    }
    if (nrows < 2 || ncols < 1) return -1;
    int clicked = -1;
    char id[160];
    snprintf(id, sizeof id, "%s##rmtable", (l && *l) ? l : "table");
    if (ImGui::BeginTable(id, ncols, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY, ImVec2(0, 120))) {
        for (int c = 0; c < ncols; c++) ImGui::TableSetupColumn(rows[0][c]);
        ImGui::TableHeadersRow();
        for (int r = 1; r < nrows; r++) {
            ImGui::TableNextRow();
            for (int c = 0; c < ncols; c++) {
                ImGui::TableSetColumnIndex(c);
                if (ImGui::Selectable(rows[r][c], false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) clicked = r - 1;
            }
        }
        ImGui::EndTable();
    }
    return clicked;
}
static int rm_ui_tree_draw(const char *l) {
    bool open = ImGui::TreeNode(l ? l : "tree");
    if (g_rm_tree_n < 16) g_rm_tree[g_rm_tree_n++] = open;
    return open ? 1 : 0;
}
static void rm_ui_tree_end_draw(void) {
    if (g_rm_tree_n > 0) {
        if (g_rm_tree[--g_rm_tree_n]) ImGui::TreePop();
    }
}
static int rm_ui_select_draw(const char *l, const char *opts, int idx) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", opts ? opts : "");
    const char *items[32];
    int n = 0;
    char *p = tmp;
    while (p && *p && n < 32) {
        char *bar = strchr(p, '|');
        if (bar) *bar = 0;
        if (*p) items[n++] = p;
        p = bar ? bar + 1 : nullptr;
    }
    if (n < 1) return idx;
    if (idx < 0 || idx >= n) idx = 0;
    ImGui::Combo(l ? l : "", &idx, items, n);
    return idx;
}

static uint32_t gu_style_draw(unsigned op, const void *data, unsigned count, uint32_t value, float width) {
    if (op == 7) {
        ImVec2 origin;
        memcpy(&origin, data, sizeof origin);
        if (!std::isfinite(origin.x) || !std::isfinite(origin.y) || !(width > 0 && width < 512)) return 0;
        const char *s = static_cast<const char *>(data) + sizeof origin;
        ImGui::GetForegroundDrawList()->AddText(nullptr, width, origin, value, s, s + count);
        return 1;
    }
    if (op != 6 || count != 2 || !(width >= 0 && width < 128)) return 0;
    ImVec2 points[2];
    memcpy(points, data, sizeof points);
    for (const auto &p : points)
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) return 0;
    ImGui::GetForegroundDrawList()->AddRectFilled(points[0], points[1], value, width);
    return 1;
}

void overlay_frame(void *cpu) {
    if (!g_ready) return;
    std::lock_guard<std::mutex> frame(g_frame_lock);
    const int rm_ui_panels = runtime_mods_ui_panel_count();
    const bool interactive = rm_ui_panels && runtime_mods_ui_input_any();
    if (g_open && !g_settings_open && !g_forge_open && !interactive) set_open(false);
    static uint64_t last_focus;
    uint64_t focus_seq;
    const int focused = runtime_mods_ui_panel_focus(&focus_seq);
    g_mod_focus = focused >= 0;
    const bool swap_mod = g_swap_mod.exchange(false);
    if (focus_seq != last_focus) g_mod_front = focused >= 0;
    else if (swap_mod && g_mod_focus && !settings_panel_confirming()) g_mod_front = !g_mod_front;
    const bool refocus = focus_seq != last_focus || swap_mod;
    last_focus = focus_seq;
    const bool front = g_mod_front && !g_forge_open && !settings_panel_confirming();
    if (!g_settings_open) { bool closed = false; settings_panel(&closed); }
    if (interactive && !g_open && !g_settings_open) {  // capture input only if a panel wants it
        g_open = true;
        SDL_Window *w = ui_window();
        if (w) SDL_ShowCursor();
        Ev e = {};
        e.kind = Ev::CLEAR;
        queue(e);
    }
    const bool style_hud = gu_styles_have_hud();
    bool open = g_open, free_render = forge_plugins_have(FORGE_IMGUI_FREE_RENDER) || style_hud;
    uint64_t now = SDL_GetTicksNS();
    bool notice = notice_due(now) && !g_notice_hold;
    char line[256];
    bool chat = chat_composing(line, sizeof line);
    ImGuiIO &io = ImGui::GetIO();
    g_wants_text = open && io.WantTextInput;  // (as of the last frame; the window side reads it: runtime/textinput.c)
#if defined(__ANDROID__) || defined(__OHOS__)
    bool fps = config_show_fps() || config_show_battery() == BATTERY_ALONE || config_show_temperature() != TEMP_OFF;
#else
    bool fps = config_show_fps();
#endif
    bool voice = voice_marks();
    float loading = loading_alpha(now);
#ifndef MHGU_NULL_BACKEND
    bool hdr_stats = vk_hdr_stats(&g_hdr_stats);
#else
    bool hdr_stats = false;
#endif
    bool paused = pause_held();
    const bool streamer = config_live_streamer_mode() != STREAMER_OFF;  // (the input display; drawn when no menu is open)
    float streamer_mdx = 0, streamer_mdy = 0;
    host_input_mouse_motion(&streamer_mdx, &streamer_mdy);  // (drained every frame, also while off/hidden: no stale moves)
    const bool touch_game = touch_controls_active() && !open && !touch_edit_active();  // (the on-screen controls)
    const bool rm_buttons = !open && !touch_edit_active() && touch_buttons_count() > 0;  // (Runtime Mod virtual buttons)
    if (!open && !free_render && !notice && !chat && !fps && !voice && !loading && !hdr_stats && !paused && !touch_game && !rm_buttons &&
        !streamer && rm_ui_panels == 0) {  // (nothing to draw)
        std::lock_guard<std::mutex> l(g_snap_lock);
        if (g_snap.Valid) snap_clear();
        apply_input(io);  // (keep the queue short)
        g_last_ns = 0;
        return;
    }
#ifdef MHGU_CLOUD_PC
    // The bundled subset lacks some cloud labels and names. Merge before NewFrame.
    static ImFont *cloud_font;
    if (cloud_visible() && g_ui_font && cloud_font != g_ui_font) {
        cloud_font = g_ui_font;
        if (!g_ui_font->IsGlyphInFont(0x6CA7) || !g_ui_font->IsGlyphInFont(0x8D26)) {
            FontFile f = han_font_find();
            if (!f.path.empty()) font_merge(g_ui_font, f.path.c_str(), f.font_no);
        }
    }
#endif
    uint32_t w = g_disp_w, h = g_disp_h;
    if (!w || !h) return;
    touch_set_aspect((float)w / (float)h);  // (the layout editor's defaults and the controls' geometry)
    language_font_merge(settings_panel_language());  // (the menu's language as picked, before Save too)
    float scale = frame_setup(io, w, h, now);
    apply_input(io);
    if (!g_forge_k) g_forge_k = settings_panel_forge_scale() / 100.0f;

    if (!g_plugins_init) {  // (Forge: right after its context is made)
        g_plugins_init = true;
        forge_imgui_init(cpu);
    }
    ImGui_ImplVulkan_NewFrame();
    // Cancel in the Forge window closes it when there is nothing else in it to cancel (an item being edited, a popup,
    // a child window): as of before this frame's NewFrame, which acts on Cancel
    ImGuiContext &g = *ImGui::GetCurrentContext();
    bool forge_idle = g_forge_open && g.ActiveId == 0 && g.OpenPopupStack.Size == 0 && g.NavWindow &&
                      g.NavWindow == g.NavWindow->RootWindow && !strcmp(g.NavWindow->Name, "forge");
    bool under = g_forge_over || front;  // (the settings wait under Forge's menu: neither drawn nor given input)
    const bool editing = touch_edit_active();  // (the layout editor: over the game, instead of the settings panel)
    if (!under && !editing) settings_panel_before_frame(g_settings_open);
    ImGui::NewFrame();
    if (!under && !editing) {
        bool settings = g_settings_open;
        settings_panel(&settings);
        if (settings_panel_confirming()) settings = true;
        if (settings != g_settings_open) {
            if (!settings && focused >= 0) runtime_mods_ui_panel_close(focused);
            g_settings_open = settings;
            set_open(g_forge_open);
        }
        if (settings_panel_take_forge() && g_settings_open) {
            g_forge_over = true;
            set_open(true);
            ImGui::SetNextWindowFocus();  // (the controller moves in it, even if it was open beside the settings)
        }
    } else if (editing) {
        touch_editor_draw();  // (Done / Cancel closes the editor itself: the settings panel resumes next frame)
    }
    if (g_forge_open) {
        bool keep = true;
        if (forge_idle && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) keep = false;
        float k = settings_panel_forge_scale() / 100.0f;
        ForgeStyle normal;
        if (k != 1) forge_scale_begin(normal, k);
        ImGui::SetNextWindowPos(ImVec2(40 * scale, 40 * scale), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(std::min(420 * scale * g_forge_k, w - 80 * scale),
                                        std::min(360 * scale * g_forge_k, h - 80 * scale)), ImGuiCond_FirstUseEver);
        bool shown = ImGui::Begin("forge", &keep);
        forge_window_rescale(k);
        if (shown) {
            if (ImGui::CollapsingHeader("About Forge")) {
                ImGui::Text("Version: %s", FORGE_VERSION_STRING);
                ImGui::SeparatorText("Developers");
                ImGui::BulletText("Fexty");
                ImGui::BulletText("jeffi2287");

                ImGui::SeparatorText("Libraries Used");
                ImGui::BulletText("devkitARM/libnx (32-bit)");
                ImGui::BulletText("NNSDK");
                ImGui::BulletText("switch-tools");
                ImGui::BulletText("iniparser");
                ImGui::BulletText("Dear ImGui");
            }
            if (ImGui::CollapsingHeader("Loaded Plugins")) {
                const char *names[MAX_PLUGINS];
                int n = forge_plugin_titles(names, MAX_PLUGINS);
                for (int i = 0; i < n; i++) ImGui::BulletText("%s", names[i]);
            }
            if (ImGui::CollapsingHeader("Plugin UI")) {
                forge_imgui_run(cpu, FORGE_IMGUI_RENDER);
            }
        }
        ImGui::End();
        if (k != 1) forge_scale_end(normal);
        if (!keep) set_open(false);
    }
    forge_imgui_run(cpu, FORGE_IMGUI_FREE_RENDER);
    if (style_hud) gu_styles_draw(cpu, gu_style_draw, io.DisplaySize.x, io.DisplaySize.y);
#ifdef MHGU_OHOS
#endif
    // Hide the on-screen controls while a hardware controller is being used (ohos_gamepad.c's 8 s idle window):
    // both drive the same virtual gamepad, and dead icons over the picture are only in the way.
    if (!g_open && touch_controls_active() && !touch_edit_active()) touch_hud_draw();
    if (!g_open && !touch_edit_active() && touch_buttons_count() > 0) touch_buttons_draw();
    if (paused) draw_paused();
    streamer_dl = nullptr;
    streamer_dl_alpha = 1.f;
    if (streamer && !g_open && !editing && !touch_controls_active())
        draw_streamer(now, scale, streamer_mdx, streamer_mdy);
    else {
        if (streamer) streamer_clear_hidden();
        else streamer_reset_state();
        if (streamer_stats_dirty) streamer_stats_save();
    }
    if (notice) draw_notice(now, scale);
    if (chat) draw_chat(line, now, scale);
    if (fps && !(editing && TouchDisplays::phone())) draw_fps(now);
    if (voice) draw_voice(scale);
    if (hdr_stats) draw_hdr_analysis(g_hdr_stats, scale);
    if (loading) draw_loading(now, scale, loading);
    if (rm_ui_panels > 0) {  // Phase 2 custom mod panels: drawn on top of the game; callbacks may call rm_ui_text/button
        static const RmUiDrawOps ops = {rm_ui_text_draw, rm_ui_button_draw, rm_ui_checkbox_draw, rm_ui_slider_draw,
                                        rm_ui_input_draw, rm_ui_select_draw, rm_ui_table_draw, rm_ui_tree_draw,
                                        rm_ui_tree_end_draw, rm_ui_space_draw, rm_ui_rect_draw, rm_ui_line_draw,
                                        rm_ui_text_at_draw, rm_ui_image_draw, rm_ui_image_at_draw, rm_ui_progress_draw,
                                        rm_ui_content_w_draw, rm_ui_content_h_draw};
        rm_ui_draw_bind(&ops);
        const RmHudFrame hud = {sizeof(RmHudFrame), RM_HUD_VERSION, (float)w, (float)h, g_open ? 1 : 0,
                                hud_image, hud_rect, hud_circle, hud_triangle, hud_text, hud_measure};
        for (int i = 0; i < rm_ui_panels; i++) {
            const int panel_font = runtime_mods_ui_panel_font(i);
            int pushed = rm_ui_font_push(panel_font);
            g_rm_in_panel_draw = true;
            const int is_hud = runtime_mods_ui_draw_hud(i, &hud);
            g_rm_in_panel_draw = false;
            if (pushed) rm_ui_font_pop();
            if (is_hud) continue;
            const char *title = runtime_mods_ui_panel_title(i);
            if (!title) continue;
            bool keep = true;
            char wtitle[160];
            snprintf(wtitle, sizeof wtitle, "%s##rmui", title);
            const int wants_input = runtime_mods_ui_panel_input(i);
            const int is_page = runtime_mods_ui_panel_page(i);
            const bool editor = focused == i;
            if (wants_input && focused >= 0 && (!editor || !front)) continue;
            if (editor && refocus) ImGui::SetNextWindowFocus();
            float hx = 0, hy = 0, pw = 0, ph = 0;
            int has_pos = runtime_mods_ui_panel_pos(i, &hx, &hy);
            int has_size = runtime_mods_ui_panel_size(i, &pw, &ph);
            if (editor && has_pos && has_size && !is_page) {
                // Also keep the title bar and the bottom of a scrolling panel
                // reachable on small, windowed and unusually narrow displays.
                hx = std::clamp(hx, 0.f, std::max(0.f, w / scale - 100.f));
                hy = std::clamp(hy, 0.f, std::max(0.f, h / scale - 80.f));
                pw = std::min(pw, w / scale - hx - 4);
                ph = std::min(ph, h / scale - hy - 4);
            }
            if (is_page) {
                ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
                ImGui::SetNextWindowSize(ImVec2((float)w, (float)h), ImGuiCond_Always);
            } else if (has_pos) ImGui::SetNextWindowPos(ImVec2(hx * scale, hy * scale), ImGuiCond_Always);
            else ImGui::SetNextWindowPos(ImVec2(48 * scale, 96 * scale + i * 40 * scale), ImGuiCond_FirstUseEver);
            if (is_page) { /* full-page: size set to the display above */ }
            else if (has_size) ImGui::SetNextWindowSize(ImVec2(pw * scale, ph * scale), ImGuiCond_Always);
            else if (!wants_input) ImGui::SetNextWindowSize(ImVec2(240 * scale, 80 * scale), ImGuiCond_Always);
            else ImGui::SetNextWindowSize(ImVec2(380 * scale, 0), ImGuiCond_FirstUseEver);
            ImGuiWindowFlags wf = is_page ? (ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings)
                                : wants_input ? (ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse)
                                : (ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings);
            if (editor && has_size) wf = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse;
            if (ImGui::Begin(wtitle, &keep, wf)) {
                if (editor && !g.ActiveId && !g.OpenPopupStack.Size &&
                    (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                     ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) keep = false;
                g_rm_origin = ImGui::GetCursorScreenPos();
                g_rm_content = ImGui::GetContentRegionAvail();
                int fp = rm_ui_font_push(panel_font);
                g_rm_in_panel_draw = true;
                runtime_mods_ui_panel_draw(i);
                g_rm_in_panel_draw = false;
                if (fp) rm_ui_font_pop();
            }
            ImGui::End();
            if (!keep) runtime_mods_ui_panel_close(i);
        }
        rm_ui_draw_bind(nullptr);
    }
    ImGui::Render();
    ini_save_if_wanted();

    ImDrawData *dd = ImGui::GetDrawData();
    bool tex_failed = false;
    if (dd->Textures)  // (texture uploads: on this thread, between the render thread's submissions)
        for (ImTextureData *tex : *dd->Textures)
            if (tex->Status != ImTextureStatus_OK) {
                bool create = tex->Status == ImTextureStatus_WantCreate;
                tex_update_rect_clamp(tex);
                vk_lock();
                vk_queue_lock();
                ImGui_ImplVulkan_UpdateTexture(tex);
                vk_queue_unlock();
                if (create && tex->TexID == ImTextureID_Invalid) tex_failed |= tex_create_failed(tex);
                vk_unlock();
            }
    rm_tex_cleanup();
    std::lock_guard<std::mutex> l(g_snap_lock);
    snap_clear();
    if (tex_failed) return;  // (nothing drawn this frame: a draw naming a texture with no descriptor set is an assert)
    for (ImDrawList *list : dd->CmdLists) {
        // Streamer opacity: fade every vertex of the input box's window (background, drawing, text and chips).
        if (list == streamer_dl && streamer_dl_alpha < .999f) {
            for (ImDrawVert &v : list->VtxBuffer) {
                ImU32 al = (ImU32)(((v.col >> 24) & 0xFF) * streamer_dl_alpha + .5f);
                v.col = (v.col & 0x00FFFFFFu) | (al << 24);
            }
        }
        g_snap.CmdLists.push_back(list->CloneOutput());
    }
    streamer_dl = nullptr;
    streamer_dl_alpha = 1.f;
    snap_texids_check();
    g_snap.CmdListsCount = dd->CmdListsCount;
    g_snap.TotalIdxCount = dd->TotalIdxCount;
    g_snap.TotalVtxCount = dd->TotalVtxCount;
    g_snap.DisplayPos = dd->DisplayPos;
    g_snap.DisplaySize = dd->DisplaySize;
    g_snap.FramebufferScale = dd->FramebufferScale;
    g_snap.Textures = nullptr;  // (done above)
    g_snap.Valid = true;
    g_snap_notice = notice;
}

// ------------------------------------------------------------------ drawing (render thread)
static VkRenderPass g_pass;

static void vk_check(VkResult r) {
    if (r < 0) LOG("[forge] ImGui Vulkan error %d\n", (int)r);
}

#ifndef MHGU_NULL_BACKEND
// ImGui's Vulkan renderer for the window's render pass (under the Vulkan lock); false: no overlay
static bool backend_ready(const OverlayTarget *t) {
    if (!g_enabled) return false;
    g_disp_w = t->width, g_disp_h = t->height;
    if (g_pass && t->pass != g_pass) {
        // The window's format changed (HDR turned on or off: its render pass draws into the RGBA16F composition image
        // instead). Only the pipeline is made again: shutting the backend down freed the textures' descriptor sets
        // that the frame already built on the game's thread still named, and the game crashed drawing it.
        ImGui_ImplVulkan_PipelineInfo pi = {};
        pi.RenderPass = t->pass;
        pi.Subpass = 0;
        pi.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        ImGui_ImplVulkan_CreateMainPipeline(&pi);
        g_pass = t->pass;
    }
    if (t->pass != g_pass) {  // (the window's render pass: the backend made once)
        ImGui_ImplVulkan_InitInfo info = {};
        info.ApiVersion = VK_API_VERSION_1_2;
        info.Instance = t->inst;
        info.PhysicalDevice = t->phys;
        info.Device = t->dev;
        info.QueueFamily = t->qfam;
        info.Queue = t->queue;
        info.PipelineCache = t->cache;
        // One set per ImGui texture: the font atlases (a new texture each time one grows or is repacked, the old one freed
        // ImageCount frames later; damage numbers at many sizes do that over and over) and the plugins' own. 16 ran out.
        info.DescriptorPoolSize = 1024;
        info.MinImageCount = 2;
        info.ImageCount = 8;  // (vertex buffers in turn: more than the frames ever in flight)
        info.PipelineInfoMain.RenderPass = t->pass;
        info.PipelineInfoMain.Subpass = 0;
        info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        info.CheckVkResultFn = vk_check;
#ifdef VK_NO_PROTOTYPES
        ImGui_ImplVulkan_LoadFunctions(0, [](const char *name, void *) -> PFN_vkVoidFunction {
            PFN_vkGetInstanceProcAddr g = vk_driver_gipa() ? vk_driver_gipa() : vk_driver_system_gipa();
            PFN_vkVoidFunction fn = g ? g(vk_driver_instance(), name) : nullptr;
            if (!fn) LOG("[forge] ImGui Vulkan function missing: %s (gipa=%p inst=%p)\n", name,
                         (void *)(uintptr_t)g, (void *)(uintptr_t)vk_driver_instance());
            return fn;
        }, nullptr);
#endif
        if (!ImGui_ImplVulkan_Init(&info)) {
            LOG("[forge] ImGui's Vulkan renderer did not start: no overlay\n");
            g_enabled = false;
            return false;
        }
        g_pass = t->pass;
        g_dev = t->dev;
        g_ready = true;
    }
    return true;
}
#endif

#ifndef MHGU_NULL_BACKEND
// A frame of its own with only the loading indicator, drawn at once (holding the Vulkan lock and g_frame_lock)
static void loading_frame(VkCommandBuffer cb, const OverlayTarget *t) {
    uint64_t now = SDL_GetTicksNS();
    language_font_merge(config_language());
    float scale = frame_setup(ImGui::GetIO(), t->width, t->height, now);
    ImGui_ImplVulkan_NewFrame();
    ImGui::NewFrame();
    draw_loading(now, scale, 1);
    ImGui::Render();
    ini_save_if_wanted();
    ImDrawData *dd = ImGui::GetDrawData();
    if (dd->Textures)  // (the font atlas, the first time: the Vulkan lock is held already)
        for (ImTextureData *tex : *dd->Textures)
            if (tex->Status != ImTextureStatus_OK) {
                bool create = tex->Status == ImTextureStatus_WantCreate;
                tex_update_rect_clamp(tex);
                vk_queue_lock();
                ImGui_ImplVulkan_UpdateTexture(tex);
                vk_queue_unlock();
                if (create && tex->TexID == ImTextureID_Invalid && tex_create_failed(tex)) return;
            }
    ImGui_ImplVulkan_RenderDrawData(dd, cb);
}
#endif

// ------------------------------------------------------------------ plugins' own textures (Forge 2.0.0)
// forge_graphics_registerTexture(texture, view): an NVNtexture (the plugin's or the game's) for ImGui::Image. Forge
// puts it in its NVN backend's texture pool and hands out the texture handle. Here the plugin gets a tag (USER_TEX_TAG
// | slot), the texture's Vulkan view is looked up each frame the game presents (device.c, outside the render pass:
// the image is made current there, uploaded or resolved), and the overlay's draw turns the tag into an ImGui Vulkan
// descriptor set for that view (a new one when the view changes; the old set is freed frames later, as are the sets
// of unregistered textures). The view is read at registration, as Forge's pool does. A tag with no view this frame
// (a texture finalized before it was unregistered) draws nothing.
#define USER_TEX_MAX 256
#define USER_TEX_TAG 0x7E57000000000000ull
#define USER_TEX_TAG_MASK 0xFFFF000000000000ull
static bool user_tex_tagged(uint64_t id) { return (id & USER_TEX_TAG_MASK) == USER_TEX_TAG; }
#define USER_TEX_FREE_AFTER 10  // presents (the backend's ImageCount is 8)
struct UserTex {
    bool live;
    uint32_t tex;               // guest NVNtexture *
    bool has_view;
    uint8_t view[0x28];         // its NVNtextureView, as registered
    VkImageView vk;             // this frame's (overlay_user_textures_prepare)
    VkImageView set_view;       // what set was made for
    VkDescriptorSet set;
};
static std::mutex g_user_tex_lock;
static UserTex g_user_tex[USER_TEX_MAX];
struct DeadSet { VkDescriptorSet set; uint64_t at; };
static std::vector<DeadSet> g_dead_sets;  // (under g_user_tex_lock)
static uint64_t g_draws;                   // overlay_draw calls

extern "C" uint64_t overlay_user_texture_add(uint32_t tex, const void *view) {
    std::lock_guard<std::mutex> l(g_user_tex_lock);
    for (int i = 0; i < USER_TEX_MAX; i++) {
        UserTex &u = g_user_tex[i];
        if (u.live) continue;
        u = UserTex{};
        u.live = true;
        u.tex = tex;
        u.has_view = view != nullptr;
        if (view) memcpy(u.view, view, sizeof u.view);
        return USER_TEX_TAG | (uint64_t)(i + 1);
    }
    return 0;
}

static UserTex *user_tex_of(uint64_t id) {
    if ((id & USER_TEX_TAG_MASK) != USER_TEX_TAG) return nullptr;
    uint64_t i = (id & ~USER_TEX_TAG_MASK) - 1;
    return i < USER_TEX_MAX && g_user_tex[i].live ? &g_user_tex[i] : nullptr;
}

extern "C" bool overlay_user_texture_remove(uint64_t id) {
    std::lock_guard<std::mutex> l(g_user_tex_lock);
    UserTex *u = user_tex_of(id);
    if (!u) return false;
    u->live = false;
    u->vk = VK_NULL_HANDLE;
    if (u->set) g_dead_sets.push_back({u->set, g_draws});
    u->set = VK_NULL_HANDLE;
    return true;
}

extern "C" void overlay_user_textures_prepare(VkImageView (*view_of)(uint32_t tex, const void *view)) {
    std::lock_guard<std::mutex> l(g_user_tex_lock);
    for (UserTex &u : g_user_tex)
        if (u.live) u.vk = view_of(u.tex, u.has_view ? u.view : nullptr);
}

#ifndef MHGU_NULL_BACKEND
// (render thread, under the Vulkan lock and g_user_tex_lock) Sets for this frame's views; sets nothing draws any more
// freed once the frames that may have drawn them are done
static void user_tex_sets(void) {
    g_draws++;
    for (UserTex &u : g_user_tex) {
        if (!u.live || !u.vk || u.vk == u.set_view) continue;
        if (u.set) g_dead_sets.push_back({u.set, g_draws});
        u.set = ImGui_ImplVulkan_AddTexture(VK_NULL_HANDLE, u.vk, VK_IMAGE_LAYOUT_GENERAL);  // (the renderer's images stay GENERAL)
        u.set_view = u.set ? u.vk : VK_NULL_HANDLE;
    }
    size_t k = 0;
    for (DeadSet &d : g_dead_sets) {
        if (g_draws - d.at > USER_TEX_FREE_AFTER) ImGui_ImplVulkan_RemoveTexture(d.set);
        else g_dead_sets[k++] = d;
    }
    g_dead_sets.resize(k);
}

// g_snap drawn with the plugins' texture tags as their sets (put back after: the copy may be drawn again)
static void draw_snap(VkCommandBuffer cb) {
    std::lock_guard<std::mutex> lt(g_user_tex_lock);
    user_tex_sets();
    struct Patched { ImDrawCmd *cmd; ImTextureID id; ImVec4 clip; };
    std::vector<Patched> patched;
    for (ImDrawList *list : g_snap.CmdLists)
        for (ImDrawCmd &cmd : list->CmdBuffer) {
            if (cmd.UserCallback || cmd.TexRef._TexData || (cmd.TexRef._TexID & USER_TEX_TAG_MASK) != USER_TEX_TAG) continue;
            patched.push_back({&cmd, cmd.TexRef._TexID, cmd.ClipRect});
            UserTex *u = user_tex_of(cmd.TexRef._TexID);
            if (u && u->set && u->vk) cmd.TexRef._TexID = (ImTextureID)(uintptr_t)u->set;
            else cmd.ClipRect = ImVec4(0, 0, 0, 0);  // (the backend skips an empty clip before it binds anything)
        }
    ImGui_ImplVulkan_RenderDrawData(&g_snap, cb);
    for (Patched &p : patched) p.cmd->TexRef._TexID = p.id, p.cmd->ClipRect = p.clip;
}
#endif

// (render thread) The game's overlay frame; before the game's thread has made one (its first frame or two), the
// loading indicator as the loading screen draws it, so it doesn't blink out.
void overlay_draw(VkCommandBuffer cb, const OverlayTarget *t) {
#ifndef MHGU_NULL_BACKEND
    if (!backend_ready(t)) return;
    {
        std::unique_lock<std::mutex> frame(g_frame_lock, std::try_to_lock);  // (see overlay_loading)
        if (frame.owns_lock() && g_config.loading_indicator && !g_loading_t0 && !g_loading_over && g_present_count < 60) {
            loading_frame(cb, t);
            return;
        }
    }
    std::lock_guard<std::mutex> l(g_snap_lock);
    if (g_snap.Valid && g_snap.CmdListsCount) draw_snap(cb);
#endif
}

bool overlay_busy(void) {
#ifndef MHGU_NULL_BACKEND
    if (!g_enabled) return false;
    if (g_present_count < 60) return true;  // (overlay_draw's loading indicator)
    std::lock_guard<std::mutex> l(g_snap_lock);
    return g_snap.Valid && g_snap.CmdListsCount && g_snap.TotalVtxCount;
#else
    return false;
#endif
}

// (the loading screen's thread, holding the Vulkan lock) If the game's thread is building its overlay frame, nothing:
// its frames have begun, the game's first is near. (Only tried, never waited for: the game's thread takes the Vulkan
// lock inside its frame, for texture uploads.)
void overlay_loading(VkCommandBuffer cb, const OverlayTarget *t) {
#ifndef MHGU_NULL_BACKEND
    if (!backend_ready(t)) return;
    std::unique_lock<std::mutex> frame(g_frame_lock, std::try_to_lock);
    if (frame.owns_lock()) loading_frame(cb, t);
#else
    (void)cb, (void)t;
#endif
}
