// No game offsets or assets. Pass through native actions and show a HUD hint on auxiliary input.
#include "rm_style.h"

static const RmStyleApiV1 *host;
static float remaining;

static bool init(const RmStyleApiV1 *api, uintptr_t game_base) {
    host = api;
    return true;
}
static uint32_t update(void *actor, const RmStyleInput *input) {
    if (input->auxiliary) remaining = 1.0f;
    return RM_STYLE_PASS;
}
static void leave(void *actor, uint32_t reason) { remaining = 0; }
static uint32_t request(void *actor, const RmStyleRequest *route) {
    return route->draw_route ? RM_STYLE_PASS : RM_STYLE_NATIVE;
}
static void frame(float seconds) { if (remaining > 0) remaining -= seconds; }
static void draw(float width, float height) {
    if (remaining <= 0) return;
    host->rect((RmStylePoint){12, 12}, (RmStylePoint){124, 48}, 0xb0000000, 4);
    host->label((RmStylePoint){20, 20}, 0xffffffff, "Ready", 18);
}
RM_STYLE_MODULE const RmStyleModuleV1 example = {
    .id = 59271, .weapon = 7, .init = init, .update = update, .exit = leave,
    .request = request, .frame = frame, .draw = draw,
};
