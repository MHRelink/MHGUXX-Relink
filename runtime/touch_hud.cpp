// Touch controls' HUD and layout editor, drawn with Dear ImGui in the overlay's frame (runtime/overlay.cpp).
// Icons come from the active 32-set selection (runtime/touch_icons.c), rasterized on first use and cached as ImGui
// user textures (ImTextureData); a style change re-rasterizes the cached ones in place (ImTextureStatus_WantUpdates),
// so nothing has to be destroyed while the game runs.
#include "touch_hud.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

#include "imgui.h"
#include "imgui_internal.h"

#include "config.h"
#include "hud_touch.h"
#include "lock_on.h"
#include "settings_locale.h"
#include "settings_panel.h"
#include "touch.h"
#include "touch_buttons.h"
#include "touch_icons.h"
#include "touch_displays.h"
#include "hle/input_view.h"

namespace {

int current_style(void) {
    int set = config_live_touch_icon_set(), look = config_live_touch_look();
    if (set < 0 || set > 3) set = 0;
    if (look < 0 || look > 7) look = 0;
    return set * 8 + look;
}

float current_opacity(void) {
    int o = config_live_touch_opacity();
    if (o < 30) o = 30;
    if (o > 100) o = 100;
    return (float)o / 100.f;
}

TouchIconState icon_state(void) {
    TouchIconState st;
    st.weapon = input_view_weapon();
    st.style = input_view_style();
    st.prowler_type = input_view_prowler_type();
    st.beast = input_view_beast_state();
    const char *ctx = input_view_context();
    st.drawn = input_view_weapon_drawn() && ctx && !strcmp(ctx, "FIELD");
    return st;
}

// ---- icon textures (one per asset name; the raster size is fixed per name, see icon_tex)
struct IconTex {
    ImTextureData *tex;
    int style;  // -1: never rasterized; -2: the last raster failed
    int px;
};
std::unordered_map<std::string, IconTex> g_tex;
int g_logged;

ImTextureData *icon_tex(int style, const char *name) {
    int px = (!strcmp(name, "stick-base") || !strcmp(name, "stick-knob")) ? 384 : 192;
    auto it = g_tex.find(name);
    if (it == g_tex.end()) {
        unsigned char *rgba = touch_icon_raster(style, name, px, nullptr, nullptr);
        if (!rgba) {
            if (g_logged++ < 8) std::fprintf(stderr, "[touch] icon %s (style %d) not rasterized\n", name, style);
            g_tex.emplace(name, IconTex{nullptr, -2, px});
            return nullptr;
        }
        ImTextureData *tex = IM_NEW(ImTextureData)();
        tex->Create(ImTextureFormat_RGBA32, px, px);
        std::memcpy(tex->Pixels, rgba, (size_t)px * px * 4);
        std::free(rgba);
        // (the first frame it is used: the texture is WantCreate; overlay.cpp's loop uploads it after Render, which
        // also happens for the draw list's first reference: the command names the ImTextureData, resolved at render.)
        ImGui::RegisterUserTexture(tex);
        g_tex.emplace(name, IconTex{tex, style, px});
        return tex;
    }
    IconTex &e = it->second;
    if (!e.tex) {
        if (e.style == style)
            return nullptr;
        unsigned char *rgba = touch_icon_raster(style, name, e.px, nullptr, nullptr);
        if (!rgba) {
            e.style = style;
            return nullptr;
        }
        ImTextureData *tex = IM_NEW(ImTextureData)();
        tex->Create(ImTextureFormat_RGBA32, e.px, e.px);
        std::memcpy(tex->Pixels, rgba, (size_t)e.px * e.px * 4);
        std::free(rgba);
        ImGui::RegisterUserTexture(tex);
        e.tex = tex;
        e.style = style;
        return tex;
    }
    if (e.style != style) {
        unsigned char *rgba = touch_icon_raster(style, name, e.px, nullptr, nullptr);
        if (rgba) {
            std::memcpy(e.tex->Pixels, rgba, (size_t)e.px * e.px * 4);
            std::free(rgba);
            e.tex->UpdateRect.x = 0;
            e.tex->UpdateRect.y = 0;
            e.tex->UpdateRect.w = (unsigned short)e.px;
            e.tex->UpdateRect.h = (unsigned short)e.px;
            e.tex->SetStatus(ImTextureStatus_WantUpdates);
            e.style = style;
        }
    }
    return e.tex;
}

// The outer plate is shared by the drawing and the layout editor (not the knob, label or toggle glyph).
ImTextureData *control_tex(int ctl, int style, const TouchIconState &st) {
    if (ctl == TOUCH_CTL_DPAD_TOGGLE) return icon_tex(style, "stick-base");
    if (ctl == TOUCH_CTL_LOCK && lock_on_locked()) return icon_tex(style, "lock-on");
    char name[48];
    return touch_icon_for_control(ctl, &st, name, sizeof name) ? icon_tex(style, name) : nullptr;
}

void draw_icon(ImDrawList *dl, ImTextureData *tex, float cx, float cy, float half, float alpha) {
    if (!tex || half <= 0.5f || alpha <= 0.0f)
        return;
    if (alpha > 1.0f)
        alpha = 1.0f;
    const ImU32 col = IM_COL32(255, 255, 255, (int)(alpha * 255.f + 0.5f));
    dl->AddImage(tex->GetTexRef(), ImVec2(cx - half, cy - half), ImVec2(cx + half, cy + half), ImVec2(0, 0),
                 ImVec2(1, 1), col);
}

// Text fitted inside a (max_w x max_h) box, centred on (cx, cy), with a dark drop shadow so it reads on any style.
void draw_text_fit(ImDrawList *dl, const char *text, float cx, float cy, float max_w, float max_h, float alpha) {
    if (!text || !*text || alpha <= 0.0f || max_w <= 1.0f || max_h <= 1.0f) return;
    ImFont *font = ImGui::GetFont();
    if (!font) return;
    float size = max_h;
    ImVec2 sz = font->CalcTextSizeA(size, 1e30f, 0.0f, text);
    if (sz.x > max_w && sz.x > 0.0f) {
        size *= max_w / sz.x;
        sz = font->CalcTextSizeA(size, 1e30f, 0.0f, text);
    }
    if (sz.y > max_h && sz.y > 0.0f) {
        size *= max_h / sz.y;
        sz = font->CalcTextSizeA(size, 1e30f, 0.0f, text);
    }
    if (size < 7.0f) size = 7.0f;
    const float a = std::clamp(alpha, 0.0f, 1.0f);
    const ImVec2 p(cx - sz.x * 0.5f, cy - sz.y * 0.5f);
    dl->AddText(font, size, ImVec2(p.x + std::max(1.0f, size * 0.06f), p.y + std::max(1.0f, size * 0.06f)),
                IM_COL32(20, 14, 10, (int)(210 * a)), text);
    dl->AddText(font, size, p, IM_COL32(244, 232, 200, (int)(255 * a)), text);
}

// A combined button: the configured (or "Combo N") label over the active style's stick-base disc.
void draw_combo_label(ImDrawList *dl, int ctl, float cx, float cy, float r, float alpha) {
    char label[TOUCH_COMBO_LABEL_MAX];
    const int index = ctl - TOUCH_CTL_COMBO1;
    if (!touch_combo_defined(index))  // (only the editor draws an unset button: its placeholder in the menu's language)
        std::snprintf(label, sizeof label, settings_text(settings_panel_language(), "Combo %d"), index + 1);
    else
        touch_combo_label_at(index, label, sizeof label);
    draw_text_fit(dl, label, cx, cy, r * 1.45f, r * 0.60f, alpha);
}

// The right stick / D-pad visibility toggle: its icon on a disc, a gold ring when shown, a slash when hidden.
void draw_toggle(ImDrawList *dl, int ctl, float cx, float cy, float half, int style, float alpha) {
    const bool on = touch_control_toggled(ctl);
    const float a = std::clamp(alpha, 0.0f, 1.0f);
    if (ctl == TOUCH_CTL_DPAD_TOGGLE)
        draw_icon(dl, icon_tex(style, "dpad"), cx, cy, half * 0.72f, a * (on ? 1.0f : 0.55f));
    else
        draw_icon(dl, icon_tex(style, "stick-knob"), cx, cy, half * 0.62f, a * (on ? 1.0f : 0.55f));
    if (on) {
        dl->AddCircle(ImVec2(cx, cy), half * 0.98f, IM_COL32(255, 214, 92, (int)(235 * a)), 40,
                      std::max(2.0f, half * 0.07f));
    } else {  // (hidden: a slash across the icon)
        const float q = half * 0.62f;
        dl->AddLine(ImVec2(cx - q, cy + q), ImVec2(cx + q, cy - q), IM_COL32(20, 14, 10, (int)(225 * a)),
                    std::max(3.0f, half * 0.13f));
        dl->AddLine(ImVec2(cx - q, cy + q), ImVec2(cx + q, cy - q), IM_COL32(244, 232, 200, (int)(190 * a)),
                    std::max(1.0f, half * 0.035f));
    }
}

// A padlock centred at (cx, cy) in a box `s` across (old touch.cpp padlock(): closed shackle, keyhole in the deep
// colour; open swings the shackle up and right).
void draw_padlock(ImDrawList *dl, float cx, float cy, float s, bool closed, ImU32 col, ImU32 deep) {
    auto P = [&](float x, float y) { return ImVec2(cx + x * s, cy + y * s); };
    const float sx = closed ? 0.0f : 0.28f;
    dl->PathArcTo(P(sx, -0.18f), 0.34f * s, IM_PI, 2.0f * IM_PI, 16);
    dl->PathStroke(col, 0, 0.13f * s);
    dl->AddLine(P(sx + 0.34f, -0.18f), P(sx + 0.34f, closed ? 0.02f : -0.10f), col, 0.13f * s);
    dl->AddLine(P(sx - 0.34f, -0.18f), P(sx - 0.34f, 0.02f), col, 0.13f * s);
    dl->AddRectFilled(P(-0.5f, -0.02f), P(0.5f, 0.72f), col, 0.1f * s);
    dl->AddCircleFilled(P(0.0f, 0.3f), 0.11f * s, deep, 12);
    dl->AddLine(P(0.0f, 0.3f), P(0.0f, 0.52f), deep, 0.08f * s);
}

// A speech-bubble glyph for the touch Chat button, drawn over the active style's stick-base disc.
void draw_chat_glyph(ImDrawList *dl, float cx, float cy, float r, float alpha) {
    const float a = std::clamp(alpha, 0.0f, 1.0f);
    if (a <= 0.0f || r <= 1.0f) return;
    const float bw = r * 0.54f, bh = r * 0.36f, by = cy - r * 0.06f;
    const float rounding = std::max(3.0f, r * 0.16f);
    const float sh = std::max(1.0f, r * 0.04f);
    const ImU32 shadow = IM_COL32(20, 14, 10, (int)(190 * a));
    const ImU32 fg = IM_COL32(244, 232, 200, (int)(245 * a));
    const ImU32 dot = IM_COL32(36, 26, 18, (int)(230 * a));
    // Drop shadow
    dl->AddRectFilled(ImVec2(cx - bw + sh, by - bh + sh), ImVec2(cx + bw + sh, by + bh + sh), shadow, rounding);
    dl->AddTriangleFilled(ImVec2(cx - bw * 0.42f + sh, by + bh - 1.0f + sh),
                          ImVec2(cx - bw * 0.05f + sh, by + bh - 1.0f + sh),
                          ImVec2(cx - bw * 0.56f + sh, by + bh + r * 0.24f + sh), shadow);
    // Bubble body + tail
    dl->AddRectFilled(ImVec2(cx - bw, by - bh), ImVec2(cx + bw, by + bh), fg, rounding);
    dl->AddTriangleFilled(ImVec2(cx - bw * 0.42f, by + bh - 1.0f),
                          ImVec2(cx - bw * 0.05f, by + bh - 1.0f),
                          ImVec2(cx - bw * 0.56f, by + bh + r * 0.24f), fg);
    // Three typing dots inside
    const float dr = std::max(1.5f, r * 0.075f), dx = bw * 0.46f;
    dl->AddCircleFilled(ImVec2(cx - dx, by), dr, dot, 10);
    dl->AddCircleFilled(ImVec2(cx, by), dr, dot, 10);
    dl->AddCircleFilled(ImVec2(cx + dx, by), dr, dot, 10);
}

// One control at (cx, cy) with radius r (half the icon's square), in display pixels. pressed: the live state; knob
// offset: the live stick offset (0 for the editor's preview).
void draw_control(ImDrawList *dl, int ctl, float cx, float cy, float r, int style, float alpha,
                  const TouchIconState &st, bool pressed, float knob_dx, float knob_dy) {
    if (r <= 0.5f)
        return;
    const bool stick = ctl == TOUCH_CTL_STICK_L || ctl == TOUCH_CTL_STICK_R;
    const float half = r * (pressed && !stick ? 0.93f : 1.0f);
    draw_icon(dl, control_tex(ctl, style, st), cx, cy, half, alpha);
    if (stick) {
        // (the knob's own 128 px canvas has the knob at ~0.48 of its width: draw it a little larger than the base to
        // match the combined stick-left / stick-right art, and keep its travel inside the base ring)
        draw_icon(dl, icon_tex(style, "stick-knob"), cx + knob_dx * r * 0.42f, cy + knob_dy * r * 0.42f, r * 1.15f, alpha);
    } else if (ctl >= TOUCH_CTL_COMBO1 && ctl <= TOUCH_CTL_COMBO6) {
        draw_combo_label(dl, ctl, cx, cy, r, alpha);
    } else if (ctl == TOUCH_CTL_RSTICK_TOGGLE || ctl == TOUCH_CTL_DPAD_TOGGLE) {
        draw_toggle(dl, ctl, cx, cy, half, style, alpha);
    } else if (ctl == TOUCH_CTL_CHAT) {
        draw_chat_glyph(dl, cx, cy, half, alpha);
    }
}

// Distance to the outer edge along a unit direction, in icon half-widths. Scan inward through the transparent
// padding of the cached RGBA square, independent of the HUD opacity and any interior markings.
float icon_edge(const ImTextureData *tex, float dx, float dy) {
    if (!tex || !tex->Pixels) return 1.f;
    const float mid = tex->Width * 0.5f;
    for (float d = (mid - 0.5f) / std::max(std::fabs(dx), std::fabs(dy)); d > 0.f; d -= 0.5f) {
        int x = (int)(mid + dx * d), y = (int)(mid + dy * d);
        if (tex->Pixels[4 * (y * tex->Width + x) + 3] >= 32) return (d + 0.25f) / mid;
    }
    return 1.f;  // Missing/empty artwork must still be selectable.
}

void draw_selection(ImDrawList *dl, const ImTextureData *tex, int style, float cx, float cy, float r, float thickness) {
    // All bundled plates (including the cross) have one outer edge per ray. Cache the selected plate in local
    // coordinates: moving/resizing only transforms its vertices. Style changes replace pixels in the same texture.
    constexpr int count = 128;
    static ImVec2 edge[count];
    static const ImTextureData *last_tex;
    static int last_style = -1;
    if (tex != last_tex || style != last_style) {
        last_tex = tex, last_style = style;
        for (int i = 0; i < count; ++i) {
            const float a = (2.f * IM_PI / count) * i, dx = std::cos(a), dy = std::sin(a);
            const float d = icon_edge(tex, dx, dy);
            edge[i] = ImVec2(dx * d, dy * d);
        }
    }
    // Smooth out the half-pixel steps in the raster without rounding off the D-pad's notches.
    const float scale = (r + thickness) * 0.25f;
    for (int i = 0; i < count; ++i) {
        const ImVec2 a = edge[(i + count - 1) % count], b = edge[i], c = edge[(i + 1) % count];
        dl->PathLineTo(ImVec2(cx + (a.x + 2 * b.x + c.x) * scale, cy + (a.y + 2 * b.y + c.y) * scale));
    }
    dl->PathStroke(IM_COL32(255, 220, 110, 245), thickness, ImDrawFlags_Closed);
}

// The menu's current language (settings_locale.h; the editor is opened from the settings panel, so the picked
// language applies even before Save).
const char *ed_tr(const char *english) { return settings_text(settings_panel_language(), english); }

const char *zone_name(int zone) {
    switch (zone) {
    case HUD_TOUCH_ITEM: return ed_tr("Items bar");
    case HUD_TOUCH_ARTS: return ed_tr("Hunter Arts");
    case HUD_TOUCH_TARGET: return ed_tr("Lock-on");
    case HUD_TOUCH_MAP: return ed_tr("Map");
    case HUD_TOUCH_STATUS: return ed_tr("Clock / HP / Stamina");
    case HUD_TOUCH_ROSTER: return ed_tr("Party list");
    default: return "?";
    }
}

const char *zone_hint(int zone) {
    switch (zone) {
    case HUD_TOUCH_ITEM: return ed_tr("Items: tap to use, swipe to change - drag to move");
    case HUD_TOUCH_ARTS: return ed_tr("Hunter Arts - drag to move");
    case HUD_TOUCH_TARGET: return ed_tr("Lock-on - drag to move");
    case HUD_TOUCH_MAP: return ed_tr("Map - drag to move");
    case HUD_TOUCH_STATUS: return ed_tr("Clock / HP / Stamina - drag to move");
    case HUD_TOUCH_ROSTER: return ed_tr("Party list - drag to move");
    default: return "";
    }
}

const char *control_label(int ctl) {
    static char combo[32];
    switch (ctl) {
    case TOUCH_CTL_STICK_L: return ed_tr("Move stick");
    case TOUCH_CTL_STICK_R: return ed_tr("Camera stick");
    case TOUCH_CTL_A: return "A";
    case TOUCH_CTL_B: return "B";
    case TOUCH_CTL_X: return "X";
    case TOUCH_CTL_Y: return "Y";
    case TOUCH_CTL_XA: return "X+A";
    case TOUCH_CTL_L: return "L";
    case TOUCH_CTL_R: return "R";
    case TOUCH_CTL_ZL: return "ZL";
    case TOUCH_CTL_ZR: return "ZR";
    case TOUCH_CTL_PLUS: return "Plus";
    case TOUCH_CTL_MINUS: return "Minus";
    case TOUCH_CTL_DPAD: return ed_tr("D-pad");
    case TOUCH_CTL_L3: return "L3";
    case TOUCH_CTL_R3: return "R3";
    case TOUCH_CTL_AUTORUN: return ed_tr("Auto-run");
    case TOUCH_CTL_HOME: return ed_tr("Home / menu");
    case TOUCH_CTL_CAPTURE: return ed_tr("Screenshot");
    case TOUCH_CTL_ANVIL: return ed_tr("Forge menu");
    case TOUCH_CTL_COMBO1: case TOUCH_CTL_COMBO2: case TOUCH_CTL_COMBO3:
    case TOUCH_CTL_COMBO4: case TOUCH_CTL_COMBO5: case TOUCH_CTL_COMBO6:
        std::snprintf(combo, sizeof combo, ed_tr("Combo %d"), ctl - TOUCH_CTL_COMBO1 + 1);
        return combo;
    case TOUCH_CTL_RSTICK_TOGGLE: return ed_tr("Right stick toggle");
    case TOUCH_CTL_DPAD_TOGGLE: return ed_tr("D-pad toggle");
    case TOUCH_CTL_LOCK: return ed_tr("Lock large monster");
    case TOUCH_CTL_CHAT: return ed_tr("Chat");
    default: return "?";
    }
}

// The picture's squeeze and extent for turning a window-pixel drag into the HUD's 1280x720 canvas units (old
// touch.cpp editor_zone_rect: dx * 1280 / picture width / horizontal squeeze).
void item_drag_to_canvas(float dx, float dy, float w, float h, float *cdx, float *cdy) {
    float a = g_render_aspect > 0.0f ? g_render_aspect : w / h;
    float pw = w, ph = w / a;
    if (ph > h) ph = h, pw = h * a;
    const float sx = a > 16.0f / 9.0f ? (16.0f / 9.0f) / a : 1.0f;
    const float sy = a > 0.0f && a < 16.0f / 9.0f ? a / (16.0f / 9.0f) : 1.0f;
    *cdx = pw > 0.0f ? dx * 1280.0f / pw / sx : 0.0f;
    *cdy = ph > 0.0f ? dy * 720.0f / ph / sy : 0.0f;
}

void dashed_rect(ImDrawList *dl, float x0, float y0, float x1, float y1, ImU32 col, float th) {
    const float seg = std::max(8.0f, (x1 - x0) * 0.055f);
    for (float x = x0; x < x1; x += seg * 2.0f) {
        dl->AddLine(ImVec2(x, y0), ImVec2(std::min(x + seg, x1), y0), col, th);
        dl->AddLine(ImVec2(x, y1), ImVec2(std::min(x + seg, x1), y1), col, th);
    }
    for (float y = y0; y < y1; y += seg * 2.0f) {
        dl->AddLine(ImVec2(x0, y), ImVec2(x0, std::min(y + seg, y1)), col, th);
        dl->AddLine(ImVec2(x1, y), ImVec2(x1, std::min(y + seg, y1)), col, th);
    }
}

}  // namespace

extern "C" void touch_hud_draw(void) {
    if (!touch_controls_active())
        return;
    if (touch_edit_active())
        return;
    ImGuiIO &io = ImGui::GetIO();
    const float w = io.DisplaySize.x, h = io.DisplaySize.y;
    if (w <= 1.0f || h <= 1.0f)
        return;
    const TouchLayout *lay = touch_layout_current();
    if (!lay)
        return;
    const int style = current_style();
    const float alpha = current_opacity();
    const TouchIconState st = icon_state();
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    const bool pad_active = touch_pad_active();  // OHOS: hardware controller in use - only Home stays on screen
    for (int ctl = 0; ctl < TOUCH_CTL_COUNT; ++ctl) {
        if (pad_active && ctl != TOUCH_CTL_HOME)
            continue;
        const TouchLayoutEntry &e = lay->ctl[ctl];
        if (e.hidden)
            continue;
        float cx, cy, r;
        if (!touch_control_rect(ctl, w, h, &cx, &cy, &r))
            continue;
        float kx = 0, ky = 0;
        if (ctl == TOUCH_CTL_STICK_L || ctl == TOUCH_CTL_STICK_R)
            touch_stick_offset(ctl, &kx, &ky);
        draw_control(dl, ctl, cx, cy, r, style, alpha, st, touch_control_pressed(ctl), kx, ky);
    }
    // Hunter Art tap feedback: an outline around the tapped row while the flash lasts (old touch.cpp art_flash).
    {
        uint64_t remaining = 0;
        const int row = hud_touch_art_flash_row(&remaining);
        float ax0, ay0, ax1, ay1, rx0, ry0, rx1, ry1;
        if (row >= 0 && hud_touch_arts_rect(w, h, &ax0, &ay0, &ax1, &ay1) &&
            hud_touch_art_row_rect(row, w, h, &rx0, &ry0, &rx1, &ry1)) {
            const float th = std::max(2.0f, 0.005f * h), a = std::clamp(alpha, 0.0f, 1.0f);
            dl->AddRect(ImVec2(ax0, ry0), ImVec2(ax1, ry1), IM_COL32(255, 214, 92, (int)(230 * a)), 6.0f, 0, th);
        }
    }
    // The lock-on by the target camera icon: a padlock (gold and ringed while locked), old touch.cpp's target overlay.
    if (config_live_lock_on() && !pad_active) {
        float tx0, ty0, tx1, ty1;
        if (hud_touch_target_rect(w, h, &tx0, &ty0, &tx1, &ty1)) {
            const bool locked = lock_on_locked();
            const float a = std::clamp(alpha, 0.0f, 1.0f);
            const float rr = std::max(tx1 - tx0, ty1 - ty0) * 0.52f, th = std::max(2.0f, 0.005f * h);
            if (locked) {
                const float pulse = 0.6f + 0.3f * std::sin((float)ImGui::GetTime() * 4.0f);
                dl->AddCircle(ImVec2((tx0 + tx1) * 0.5f, (ty0 + ty1) * 0.5f), rr,
                              IM_COL32(255, 214, 92, (int)(255 * a * pulse)), 40, th);
            }
            const float pcx = tx0 - 0.02f * h, pcy = ty1 - 0.02f * h, pr = 0.022f * h;
            dl->AddCircleFilled(ImVec2(pcx, pcy), pr, IM_COL32(28, 20, 15, (int)(217 * a)), 20);
            dl->AddCircle(ImVec2(pcx, pcy), pr, IM_COL32(222, 186, 96, (int)(255 * a)), 20, std::max(1.0f, 0.003f * h));
            draw_padlock(dl, pcx, pcy, 0.026f * h, locked, locked ? IM_COL32(255, 214, 92, (int)(255 * a))
                                                                  : IM_COL32(244, 232, 200, (int)(255 * a)),
                         IM_COL32(28, 20, 15, (int)(255 * a)));
        }
    }
}

// Runtime Mod virtual buttons (runtime/touch_buttons.c): drawn with the host touch style on the background draw list,
// independent of [Touch] Enable; host_input.c routes fingers and desktop mouse clicks to them.
extern "C" void touch_buttons_draw(void) {
    ImGuiIO &io = ImGui::GetIO();
    const float w = io.DisplaySize.x, h = io.DisplaySize.y;
    if (w <= 1.0f || h <= 1.0f) return;
    RmTouchButtonView bt[TOUCH_BUTTON_MAX];
    const int n = touch_buttons_list(bt, (int)TOUCH_BUTTON_MAX);
    if (n <= 0) return;
    const float base = current_opacity();
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    for (int i = 0; i < n; i++) {
        const RmTouchButtonView &b = bt[i];
        if (!b.visible) continue;
        const float cx = b.x * w, cy = b.y * h, r = b.size * h * 0.5f;
        const float a = std::clamp(base * b.opacity, 0.0f, 1.0f);
        if (a <= 0.001f || r < 2.0f) continue;
        const float th = std::max(2.0f, 0.004f * h);
        const ImU32 bg = b.down ? IM_COL32(214, 172, 82, (int)(230 * a)) : IM_COL32(24, 20, 16, (int)(195 * a));
        const ImU32 edge = b.down ? IM_COL32(255, 236, 170, (int)(255 * a)) : IM_COL32(222, 186, 96, (int)(255 * a));
        const float fg_a = b.down ? 0.98f : 0.94f;
        dl->AddCircleFilled(ImVec2(cx, cy), r, bg, 32);
        dl->AddCircle(ImVec2(cx, cy), r, edge, 32, th);
        draw_text_fit(dl, b.label, cx, cy, r * 1.55f, r * 0.95f, a * fg_a);
    }
}

// ---- layout editor (the settings menu's Touch tab: Customize layout)
extern "C" void touch_editor_draw(void) {
    static int selected = -1;
    static int selected_zone = -1;       // the HUD part's placement handle (HUD_TOUCH_*, or -1)
    static int selected_display = -1;
    static bool prev_active = false;
    static bool focus_tools = false;
    // One pointer (a touch becomes the mouse while the editor is open): what the press is doing, and where it began.
    enum { DRAG_NONE, DRAG_MOVE, DRAG_RESIZE, DRAG_ZONE, DRAG_DISPLAY };
    static int drag_kind = DRAG_NONE, drag_ctl = -1, drag_zone = -1;
    static bool drag_moved = false;
    static ImVec2 drag_press;
    static float drag_x0, drag_y0, drag_size0, drag_item_dx, drag_item_dy;
    static float tool_off_x, tool_off_y;
    if (!touch_edit_active()) {
        selected = -1, selected_zone = -1, prev_active = false;
        drag_kind = DRAG_NONE, drag_ctl = -1, drag_zone = -1, drag_moved = false;
        return;
    }
    ImGuiIO &io = ImGui::GetIO();
    const float w = io.DisplaySize.x, h = io.DisplaySize.y;
    if (w <= 1.0f || h <= 1.0f)
        return;
    TouchLayout *lay = touch_edit_layout();
    if (!lay)
        return;
    // The edited layout's item-bar placement previews live while dragging (the native bar moves under the canvas).
    hud_touch_set_move(1);
    hud_touch_set_active(1);
    for (int k = 0; k < HUD_TOUCH_COUNT; k++) hud_touch_set_zone_offset(k, lay->hud_dx[k], lay->hud_dy[k]);
    if (!prev_active) {
        prev_active = true;
        selected = selected_zone = selected_display = -1;
        drag_kind = DRAG_NONE, drag_ctl = -1, drag_zone = -1, drag_moved = false;
        focus_tools = true;  // (brings the toolbar above the canvas once; focusing it every frame would steal a drag)
        tool_off_x = 0.0f, tool_off_y = -ImGui::GetFontSize() * 0.5f;
    }
    if (selected < 0 || selected >= TOUCH_CTL_COUNT) selected = -1;
    ImGuiViewport *vp = ImGui::GetMainViewport();
    const float fs = ImGui::GetFontSize();
    const int style = current_style();
    const float alpha = current_opacity();
    const TouchIconState st = icon_state();
    const float grab_pad = std::max(fs * 0.75f, 8.0f);   // extra room around the icon for a finger
    const float drag_thr = std::max(fs * 0.45f, 5.0f);   // a tap selects; only a real drag moves (no accidental nudges)
    const float outline_width = std::max(2.5f, fs * 0.12f);
    const ImVec2 mouse = io.MousePos;
    TouchDisplays::Frames displays(*lay);
    float zx0[HUD_TOUCH_COUNT], zy0[HUD_TOUCH_COUNT], zx1[HUD_TOUCH_COUNT], zy1[HUD_TOUCH_COUNT];
    bool zok[HUD_TOUCH_COUNT];
    for (int k = 0; k < HUD_TOUCH_COUNT; k++) {
        zok[k] = k == HUD_TOUCH_ITEM ? hud_touch_editor_item_rect(w, h, &zx0[k], &zy0[k], &zx1[k], &zy1[k])
                                     : hud_touch_editor_zone_rect(k, w, h, &zx0[k], &zy0[k], &zx1[k], &zy1[k]);
    }
    // Keep the resize dot just outside the plate so it doesn't cover the button letter.
    struct Handle { float x, y, radius; };
    auto resize_handle = [&](const TouchLayoutEntry &e, const ImTextureData *tex) {
        constexpr float diag = 0.70710678f;
        const float r = e.size * h * 0.5f, hr = std::max(fs * 0.95f, r * 0.25f);
        const float cx = e.x * w, cy = e.y * h;
        // Flip the handle inward at the edges instead of covering the only grabbable part of the button.
        const float dx = cx + r + hr > w ? -diag : diag, dy = cy + r + hr > h ? -diag : diag;
        const float edge = (r + outline_width) * icon_edge(tex, dx, dy);
        const float offset = std::max(edge + hr * 0.75f, fs * 1.6f);
        return Handle{std::clamp(cx + dx * offset, hr + 2.f, w - hr - 2.f),
                      std::clamp(cy + dy * offset, hr + 2.f, h - hr - 2.f), hr};
    };

    // ---- the canvas: everything in the layout being edited (hidden ones ghosted), dragged by one finger / the mouse
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::Begin("Touch layout##canvas", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y), IM_COL32(0, 0, 0, 145));
    // One full-screen hidden button for all canvas presses; the toolbar's own window takes the clicks on its buttons.
    ImGui::SetCursorScreenPos(vp->Pos);
    ImGui::InvisibleButton("##canvas_press", vp->Size);
    const bool pressed = ImGui::IsItemActivated(), held = ImGui::IsItemActive(), released = ImGui::IsItemDeactivated();

    if (pressed) {
        drag_press = mouse, drag_moved = false, drag_kind = DRAG_NONE, drag_ctl = -1, drag_zone = -1;
        bool on_handle = false;
        if (selected >= 0) {  // the selected control's resize dot wins over everything under it
            const TouchLayoutEntry &e = lay->ctl[selected];
            const Handle handle = resize_handle(e, control_tex(selected, style, st));
            const float hr = std::max(fs * 1.05f, e.size * h * 0.15f);
            const float dx = mouse.x - handle.x, dy = mouse.y - handle.y;
            if (dx * dx + dy * dy <= hr * hr) {
                on_handle = true, drag_kind = DRAG_RESIZE, drag_ctl = selected, drag_size0 = lay->ctl[selected].size;
            }
        }
        selected_display = on_handle ? -1 : displays.hit(mouse);
        if (selected_display >= 0) {
            selected = selected_zone = -1;
            drag_kind = DRAG_DISPLAY;
            const ImVec2 pos = displays.boxes[selected_display].rect.Min;
            drag_x0 = pos.x, drag_y0 = pos.y;
        } else if (!on_handle) {
            // Nearest centre within the padded icon. Keep a minimum target for very small controls.
            int hit = -1;
            float best = 1e30f;
            for (int ctl = 0; ctl < TOUCH_CTL_COUNT; ctl++) {
                const TouchLayoutEntry &e = lay->ctl[ctl];
                const float cx = e.x * w, cy = e.y * h;
                const float r = e.size * h * 0.5f, dx = mouse.x - cx, dy = mouse.y - cy;
                const float d = std::hypot(dx, dy);
                if (d >= best) continue;
                if (d > fs * 1.8f) {
                    if (std::max(std::fabs(dx), std::fabs(dy)) > r + grab_pad) continue;
                    if (d > r * icon_edge(control_tex(ctl, style, st), dx / d, dy / d) + grab_pad) continue;
                }
                best = d, hit = ctl;
            }
            if (hit >= 0) {
                selected = hit, selected_zone = -1;
                drag_kind = DRAG_MOVE, drag_ctl = hit;
                drag_x0 = lay->ctl[hit].x, drag_y0 = lay->ctl[hit].y;
            } else {
                hit = -1;
                for (int k = 0; k < HUD_TOUCH_COUNT && hit < 0; k++) {
                    if (zok[k] && mouse.x >= zx0[k] - 6.0f && mouse.x <= zx1[k] + 6.0f && mouse.y >= zy0[k] - 6.0f &&
                        mouse.y <= zy1[k] + 6.0f)
                        hit = k;
                }
                if (hit >= 0) {
                    selected = -1, selected_zone = hit;
                    drag_kind = DRAG_ZONE, drag_zone = hit;
                    drag_item_dx = lay->hud_dx[hit], drag_item_dy = lay->hud_dy[hit];
                } else {
                    selected = -1, selected_zone = -1;
                }
            }
        }
    }
    const bool drop_display = released && drag_kind == DRAG_DISPLAY && ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    if ((held || drop_display) && drag_kind != DRAG_NONE && ImGui::IsMousePosValid(&mouse)) {
        const float dx = mouse.x - drag_press.x, dy = mouse.y - drag_press.y;
        if (!drag_moved && std::hypot(dx, dy) >= drag_thr) drag_moved = true;
        if (drag_moved) {
            if (drag_kind == DRAG_MOVE && drag_ctl >= 0) {
                TouchLayoutEntry &e = lay->ctl[drag_ctl];
                e.x = drag_x0 + dx / w;
                e.y = drag_y0 + dy / h;
            } else if (drag_kind == DRAG_RESIZE && drag_ctl >= 0) {
                TouchLayoutEntry &e = lay->ctl[drag_ctl];
                const float cx = e.x * w, cy = e.y * h;
                const float d0 = std::hypot(drag_press.x - cx, drag_press.y - cy);
                const float d1 = std::hypot(mouse.x - cx, mouse.y - cy);
                e.size = std::clamp(drag_size0 + 2.0f * (d1 - d0) / h, 0.04f, 0.80f);
            } else if (drag_kind == DRAG_DISPLAY) {
                displays.move(*lay, selected_display, ImVec2(drag_x0 + dx, drag_y0 + dy));
            } else if (drag_kind == DRAG_ZONE && drag_zone >= 0 && drag_zone < HUD_TOUCH_COUNT) {
                float cdx, cdy;
                item_drag_to_canvas(dx, dy, w, h, &cdx, &cdy);
                lay->hud_dx[drag_zone] = std::clamp(drag_item_dx + cdx, -1400.0f, 1400.0f);
                lay->hud_dy[drag_zone] = std::clamp(drag_item_dy + cdy, -800.0f, 800.0f);
            }
        }
    }
    if (released) drag_kind = DRAG_NONE, drag_ctl = -1, drag_zone = -1, drag_moved = false;

    // The HUD parts' handles: drawn behind the controls (their labels go on top, after them).
    for (int k = 0; k < HUD_TOUCH_COUNT; k++) {
        if (!zok[k]) continue;
        dashed_rect(dl, zx0[k], zy0[k], zx1[k], zy1[k],
                    selected_zone == k ? IM_COL32(255, 214, 92, 240) : IM_COL32(222, 186, 96, 190),
                    selected_zone == k ? 3.0f : 2.0f);
    }
    // Runtime Mod virtual buttons as non-interactive translucent reference ghosts so built-in controls can be placed around them.
    {
        RmTouchButtonView rm_bt[TOUCH_BUTTON_MAX];
        const int rm_n = touch_buttons_list(rm_bt, (int)TOUCH_BUTTON_MAX);
        for (int i = 0; i < rm_n; i++) {
            const RmTouchButtonView &b = rm_bt[i];
            if (!b.visible) continue;
            const float cx = b.x * w, cy = b.y * h, r = b.size * h * 0.5f;
            if (r < 2.0f) continue;
            dl->AddCircleFilled(ImVec2(cx, cy), r, IM_COL32(42, 74, 88, 70), 32);
            dl->AddCircle(ImVec2(cx, cy), r, IM_COL32(131, 185, 209, 175), 32, std::max(1.5f, 0.003f * h));
            char tag[TOUCH_BUTTON_LABEL_MAX + 8];
            snprintf(tag, sizeof tag, "MOD:%s", b.label);
            draw_text_fit(dl, tag, cx, cy, r * 1.6f, r * 0.8f, 0.72f);
        }
    }
    // Every control at its place (hidden ones ghosted, unset combos dimmer), drawn before the selection extras.
    for (int ctl = 0; ctl < TOUCH_CTL_COUNT; ctl++) {
        const TouchLayoutEntry &e = lay->ctl[ctl];
        const float cx = e.x * w, cy = e.y * h, r = e.size * h * 0.5f;
        float ea = alpha * (e.hidden ? 0.45f : 1.0f);
        if (ctl >= TOUCH_CTL_COMBO1 && ctl <= TOUCH_CTL_COMBO6 && !touch_combo_defined(ctl - TOUCH_CTL_COMBO1))
            ea *= 0.6f;
        draw_control(dl, ctl, cx, cy, r, style, ea, st, false, 0.f, 0.f);
    }
    if (selected >= 0) {
        const TouchLayoutEntry &e = lay->ctl[selected];
        const float cx = e.x * w, cy = e.y * h, r = e.size * h * 0.5f;
        const ImTextureData *tex = control_tex(selected, style, st);
        draw_selection(dl, tex, style, cx, cy, r, outline_width);
        if (drag_kind == DRAG_MOVE && drag_moved) {  // centre guides without snapping
            if (std::fabs(e.x - 0.5f) < 0.012f) dl->AddLine(ImVec2(w * 0.5f, 0.0f), ImVec2(w * 0.5f, h), IM_COL32(255, 214, 92, 90), 1.5f);
            if (std::fabs(e.y - 0.5f) < 0.012f) dl->AddLine(ImVec2(0.0f, h * 0.5f), ImVec2(w, h * 0.5f), IM_COL32(255, 214, 92, 90), 1.5f);
        }
        // Resize handle: a gold dot with a diagonal double arrow; drag it away from / toward the control's centre.
        const auto [hx, hy, hr] = resize_handle(e, tex);
        dl->AddCircleFilled(ImVec2(hx, hy), hr + 2.5f, IM_COL32(20, 15, 10, 235), 24);
        dl->AddCircle(ImVec2(hx, hy), hr, IM_COL32(255, 214, 92, 255), 24, std::max(2.0f, fs * 0.09f));
        const float q = hr * 0.48f, sw = std::max(1.5f, fs * 0.07f);
        const ImU32 c = IM_COL32(255, 232, 170, 255);
        dl->AddLine(ImVec2(hx - q, hy - q), ImVec2(hx + q, hy + q), c, sw);
        dl->AddLine(ImVec2(hx + q, hy + q), ImVec2(hx + q * 0.3f, hy + q), c, sw);
        dl->AddLine(ImVec2(hx + q, hy + q), ImVec2(hx + q, hy + q * 0.3f), c, sw);
        dl->AddLine(ImVec2(hx - q, hy - q), ImVec2(hx - q * 0.3f, hy - q), c, sw);
        dl->AddLine(ImVec2(hx - q, hy - q), ImVec2(hx - q, hy - q * 0.3f), c, sw);
    }
    for (int k = 0; k < HUD_TOUCH_COUNT; k++) {  // HUD part labels on top (a control over a handle does not hide the words)
        if (!zok[k]) continue;
        const char *label = zone_hint(k);
        const ImVec2 ts = ImGui::CalcTextSize(label);
        const float lx = std::clamp(zx0[k] + ((zx1[k] - zx0[k]) - ts.x) * 0.5f, fs * 0.25f, std::max(fs * 0.25f, w - ts.x - fs * 0.25f));
        float ly = k == HUD_TOUCH_ITEM ? zy0[k] - ts.y - fs * 0.25f : zy1[k] + fs * 0.25f;
        if (ly < fs * 0.25f) ly = std::min(h - ts.y - fs * 0.25f, zy1[k] + fs * 0.2f);
        if (ly + ts.y > h - fs * 0.25f) ly = std::max(fs * 0.25f, zy0[k] - ts.y - fs * 0.25f);
        dl->AddRectFilled(ImVec2(lx - fs * 0.3f, ly - fs * 0.12f), ImVec2(lx + ts.x + fs * 0.3f, ly + ts.y + fs * 0.12f),
                          IM_COL32(20, 16, 12, 220), fs * 0.35f);
        dl->AddText(ImVec2(lx, ly), IM_COL32(244, 232, 200, 245), label);
    }
    displays.draw(dl, selected_display);
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    // ---- the toolbar: a two-row touch bar at the bottom (drag its title "Layout tools" to move it out of the way)
    bool done = false, cancel = false, reset = false;
    const float gap = std::max(fs * 0.55f, 6.0f), pad = std::max(fs * 0.75f, 8.0f);
    const float btn_h = std::max(fs * 2.2f, 42.0f);
    const float tw = std::min(w * 0.94f, std::max(fs * 44.0f, 520.0f));
    const float inner = tw - 2.0f * pad;
    const float grip_w = std::max(fs * 6.4f, 86.0f);
    const float row1_bw = std::max(1.0f, (inner - grip_w - 3.0f * gap) / 3.0f);
    const float row3_bw = std::max(1.0f, (inner - 2.0f * gap) / 3.0f);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) cancel = true;
    if (focus_tools) {
        ImGui::SetNextWindowFocus();  // (above the full-screen canvas: its buttons get the click, not a control)
        focus_tools = false;
    }
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f + tool_off_x, vp->Pos.y + vp->Size.y + tool_off_y),
                            ImGuiCond_Always, ImVec2(0.5f, 1.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(tw, 0.0f), ImVec2(tw, vp->Size.y * 0.75f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, pad * 0.8f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(fs * 0.55f, fs * 0.55f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, fs * 0.55f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.5f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.09f, 0.075f, 0.07f, 0.97f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.55f, 0.42f, 0.24f, 0.9f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.96f, 0.91f, 0.80f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.23f, 0.19f, 0.15f, 0.96f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.33f, 0.27f, 0.19f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.43f, 0.34f, 0.21f, 1.0f));
    ImGui::Begin("Touch layout##tools", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoNavFocus);
    ImDrawList *tdl = ImGui::GetWindowDrawList();
    ImGui::PushID("grip");
    ImGui::InvisibleButton("##grip", ImVec2(grip_w, btn_h));
    if (ImGui::IsItemActive()) {  // drag the title bar to move the toolbar (e.g. off controls at the bottom)
        tool_off_x = std::clamp(tool_off_x + io.MouseDelta.x, -w * 0.44f, w * 0.44f);
        tool_off_y = std::clamp(tool_off_y + io.MouseDelta.y, -h * 0.82f, -fs * 0.4f);
    }
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    {
        const ImVec2 ga = ImGui::GetItemRectMin(), gb = ImGui::GetItemRectMax();
        const float gy = (ga.y + gb.y) * 0.5f;
        tdl->PushClipRect(ga, gb, true);
        for (int i = 0; i < 3; i++)
            tdl->AddCircleFilled(ImVec2(ga.x + fs * 0.55f, gy + (i - 1) * fs * 0.28f), fs * 0.09f, IM_COL32(222, 186, 96, 230));
        tdl->AddText(ImVec2(ga.x + fs * 0.95f, gy - fs * 0.5f), IM_COL32(244, 232, 200, 240), ed_tr("Layout tools"));
        tdl->PopClipRect();
    }
    ImGui::PopID();
    auto ed_button = [&](const char *label, const char *id, float bw) {
        const std::string text = std::string(label) + "##" + id;
        return ImGui::Button(text.c_str(), ImVec2(bw, btn_h));
    };
    const char *done_label = ed_tr("Done"), *cancel_label = ed_tr("Cancel"), *reset_label = ed_tr("Reset");
    ImGui::SameLine(0.0f, gap);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.42f, 0.24f, 0.96f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.31f, 0.54f, 0.31f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.20f, 0.36f, 0.20f, 1.0f));
    done = ed_button(done_label, "done", row1_bw);
    ImGui::PopStyleColor(3);
    ImGui::SameLine(0.0f, gap);
    cancel = ed_button(cancel_label, "cancel", row1_bw) || cancel;
    ImGui::SameLine(0.0f, gap);
    reset = ed_button(reset_label, "reset", row1_bw);
    if (reset) {
        touch_edit_reset(0.0f);
        lay = touch_edit_layout();
        if (lay) {
            selected = selected_zone = selected_display = -1;
            drag_kind = DRAG_NONE, drag_ctl = -1, drag_zone = -1, drag_moved = false;
            for (int k = 0; k < HUD_TOUCH_COUNT; k++) hud_touch_set_zone_offset(k, lay->hud_dx[k], lay->hud_dy[k]);
        }
    }
    // Info line: what is selected (name, size, shown/hidden), a HUD part's offset, or how to start.
    {
        char info[256];
        if (selected_display >= 0) {
            std::snprintf(info, sizeof info, "%s: %s", ed_tr("Move"), displays.boxes[selected_display].label.c_str());
        } else if (selected_zone >= 0 && selected_zone < HUD_TOUCH_COUNT && lay) {
            std::snprintf(info, sizeof info, ed_tr("%s   offset %.0f, %.0f   drag to move"), zone_name(selected_zone),
                          (double)lay->hud_dx[selected_zone], (double)lay->hud_dy[selected_zone]);
        } else if (selected >= 0 && lay) {
            const TouchLayoutEntry &e = lay->ctl[selected];
            std::snprintf(info, sizeof info, ed_tr("%s   size %d%%   %s"), control_label(selected),
                          (int)(e.size * 100.f + 0.5f), ed_tr(e.hidden ? "hidden" : "shown"));
            if (touch_control_can_toggle(selected) && e.toggle) {
                size_t n = std::strlen(info);
                std::snprintf(info + n, sizeof info - n, "   %s", ed_tr("toggle"));
            }
        } else {
            std::snprintf(info, sizeof info, "%s",
                          ed_tr("Tap a control or a HUD part to select it, drag to move it. Done saves touch.txt."));
        }
        const bool has_selection = selected >= 0 || selected_zone >= 0 || selected_display >= 0;
        ImGui::PushStyleColor(ImGuiCol_Text, has_selection ? ImVec4(1.0f, 0.86f, 0.50f, 1.0f) : ImVec4(0.96f, 0.91f, 0.80f, 1.0f));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner);
        ImGui::TextUnformatted(info);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    // Size / hide row (disabled without a selected control).
    {
        const bool has_ctl = selected >= 0 && lay;
        ImGui::BeginDisabled(!has_ctl);
        if (ed_button(ed_tr("Shrink"), "shrink", row3_bw) && has_ctl)
            lay->ctl[selected].size = std::clamp(lay->ctl[selected].size * 0.92f, 0.04f, 0.80f);
        ImGui::SameLine(0.0f, gap);
        if (ed_button(ed_tr("Grow"), "grow", row3_bw) && has_ctl)
            lay->ctl[selected].size = std::clamp(lay->ctl[selected].size / 0.92f, 0.04f, 0.80f);
        ImGui::SameLine(0.0f, gap);
        const char *hl = ed_tr(has_ctl && lay->ctl[selected].hidden ? "Show" : "Hide");
        if (ed_button(hl, "hide", row3_bw) && has_ctl) lay->ctl[selected].hidden = !lay->ctl[selected].hidden;
        ImGui::EndDisabled();
    }
    // Per-button toggle/hold mode: only game-button controls can use it.
    {
        const bool has_ctl = selected >= 0 && lay;
        const bool can_toggle = has_ctl && touch_control_can_toggle(selected);
        const bool on = can_toggle && lay->ctl[selected].toggle;
        ImGui::BeginDisabled(!can_toggle);
        if (ed_button(ed_tr(on ? "Mode: Toggle" : "Mode: Hold"), "togglemode", inner) && can_toggle)
            lay->ctl[selected].toggle = !on;
        ImGui::EndDisabled();
    }
    // Short hint line (localized).
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.78f, 0.73f, 0.62f, 0.95f));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner);
        ImGui::TextUnformatted(ed_tr("Tap to select, drag to move. Drag the corner dot to resize; drag the title bar to move these tools."));
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    ImGui::End();
    ImGui::PopStyleColor(6);
    ImGui::PopStyleVar(5);

    if (done) {
        touch_edit_commit();
        selected = -1, selected_zone = -1, prev_active = false;
        drag_kind = DRAG_NONE, drag_ctl = -1, drag_zone = -1, drag_moved = false;
    } else if (cancel) {
        touch_edit_cancel();
        selected = -1, selected_zone = -1, prev_active = false;
        drag_kind = DRAG_NONE, drag_ctl = -1, drag_zone = -1, drag_moved = false;
    }
}
