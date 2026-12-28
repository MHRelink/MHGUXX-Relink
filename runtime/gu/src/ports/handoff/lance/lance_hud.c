#include "relink.h"
#include "lance_hud.h"

enum { HUD_VISIBLE = 1u << 4 };
static uint32_t hud_state;

void lance_hud_snapshot(const LanceGuardStock *stock, bool visible, unsigned limit,
                        unsigned left, unsigned charge)
{
    /* Pack one coherent snapshot. Render code never reads the hunter. */
    const uint32_t state = visible && stock ? HUD_VISIBLE | (stock->bars & 3u) |
        ((stock->pending_guards & 3u) << 2) | ((limit & 7u) << 5) |
        ((left & 7u) << 8) | ((charge & 0x1ffffu) << 11) : 0;
    __atomic_store_n(&hud_state, state, __ATOMIC_RELAXED);
}

/* Original stepped silhouettes, authored in 720p logical coordinates.
 * Reuse the registered draw primitive. All colours below are ImGui ABGR. */
typedef struct {
    float x, y, scale;
} Panel;

static inline void rect(Panel p, float x, float y, float w, float h, uint32_t color)
{
    const Point a = {p.x + x * p.scale, p.y + y * p.scale};
    const Point b = {a.x + w * p.scale, a.y + h * p.scale};
    relink_rect(a, b, color, 0);
}

#include "gu_style/lance_shield_icons.h"

static void socket(Panel p, unsigned index, unsigned fills)
{
    static const uint32_t cores[] = {0xfffffff9, 0xff54edff, 0xff5789ff};
    static const uint32_t shadows[] = {0xffc7b495, 0xff2675db, 0xff3446ce};
    static const uint32_t lights[] = {0xffffffff, 0xffbdffff, 0xff9bd5ff};
    const uint32_t color = cores[index], black = 0xff161210;
    const bool full = fills == LANCE_GUARD_STANDARD_THRESHOLD;
    if (full) {
        rect(p, -2, 0, 19, 18, (color & 0xffffffu) | 0x27000000u);
        rect(p, -1, 1, 17, 16, (color & 0xffffffu) | 0x55000000u);
    }
    rect(p, 1, 1, 13, 16, black);
    rect(p, 0, 2, 15, 14, black);
    rect(p, 4, 16, 7, 2, black);
    rect(p, 6, 17, 3, 2, black);
    rect(p, 1, 2, 13, 13, 0xff56493e);
    rect(p, 3, 15, 9, 1, 0xff56493e);
    rect(p, 2, 3, 11, 12, 0xff211918);
    for (int i = 2; i <= 10; i += 4)
        rect(p, (float)i, 0, 3, 1, full ? lights[index] : 0xff362f29);
    if (fills) {
        const float height = (float)(4 * fills);
        rect(p, 2, 15-height, 11, height, shadows[index]);
        rect(p, 3, 15-height, 9, height-1, color);
        rect(p, 3, 15-height, 9, 1, lights[index]);
        if (full) {
            rect(p, 2, 3, 1, 10, color);
            rect(p, 12, 3, 1, 10, color);
            rect(p, 4, 4, 1, 4, lights[index]);
            rect(p, 5, 15, 5, 1, color);
        }
    }
}

void lance_draw(float width, float height)
{
    const uint32_t state = __atomic_load_n(&hud_state, __ATOMIC_RELAXED);
    if (!(state & HUD_VISIBLE))
        return;
    const float sx = width / 1280.0f, sy = height / 720.0f;
    const float scale = sx < sy ? sx : sy;
    /* Align with the default centered 16:9 game HUD on wide displays. */
    Panel p = { (width - 1280*scale)*0.5f + 218*scale,
                     (height - 720*scale)*0.5f + 42*scale, scale};
    const unsigned limit = (state >> 5) & 7u;
    if (limit)
        shield_row(p, limit, (state >> 8) & 7u, state >> 11);
    p.y += 24 * scale;
    const unsigned bars = state & 3u;
    const unsigned pending = (state >> 2) & 3u;
    for (unsigned i = 0; i < LANCE_GUARD_MAX_BARS; ++i) {
        const unsigned fills = i < bars ? LANCE_GUARD_STANDARD_THRESHOLD :
            i == bars && pending < LANCE_GUARD_STANDARD_THRESHOLD ? pending : 0;
        socket(p, i, fills);
        p.x += 18 * scale;
    }
}
