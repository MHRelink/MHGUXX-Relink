#ifndef FRONTIER_LANCE_GETUP_H
#define FRONTIER_LANCE_GETUP_H

/* This adapter runs in the local style callback only. Never enter 40/19 or
 * 40/24 from the ground: both start with a new airborne phase. Ask GU for
 * the corresponding short clips inside 04 -> 77 and 05 -> 78 instead.
 * The state machine, knockdown flags, combat immunity and final transition
 * are GU's. Never claim a native update or request a custom action here. */
typedef struct {
    void *owner;
    const void *quest;
    uint32_t quest_id;
    uint16_t sub;
} FlGetup;
static FlGetup getup;

static bool getup_supported(void)
{
    const void *base = (const void *)game;
    if (!fl_playback_supported(game) ||
        read_word(base, 0x2ba82c) != 0xe92d48f0 || read_word(base, 0x2baf28) != 0xebffb778 ||
        read_word(base, 0x2bb064) != 0xebffb729 || read_word(base, 0x2bb0f0) != 0xe3a02078 ||
        read_word(base, 0x2bb114) != 0xe3a02077 || read_word(base, 0x2c165c) != 0xe92d4070 ||
        read_word(base, 0x2c19e4) != 0xe92d4830 || read_word(base, 0x2c1a7c) != 0xe7841000 ||
        /* lance_run_stamina_bind already checked the original +2a3e50
         * and installed our own hook there. Do not recheck patched text. */
        !stamina_supported)
        return false;
    for (unsigned i = 0; i < 2; ++i) {
        const FlMotionRequest *land = (const FlMotionRequest *)(game + 0x1628ae4) + i;
        const FlMotionRequest *rise = (const FlMotionRequest *)(game + 0x1628ba4) + i;
        if (land->motion != 1028 + 2*i || land->blend || land->start || land->yaw_delta ||
            land->event || land->weapon_event || rise->motion != 1029 + 2*i || rise->blend != 6 ||
            rise->start || rise->yaw_delta || rise->event || rise->weapon_event)
            return false;
    }
    return true;
}

static void update_getup(void *player, bool in_hunt, unsigned group, unsigned sub,
                         const LanceControls *controls)
{
    const uint8_t *p = (const uint8_t *)player;
    if (!in_hunt || group != 0x40 || !(p[0x2749] & 1) || (p[0x2515] & 4) ||
        (sub != 4 && sub != 5 && sub != 0x77 && sub != 0x78)) {
        getup.owner = 0;
        return;
    }
    const unsigned clip = fl_native_half(p, 0x4b4);
    const FlCursor cursor = fl_custom_cursor(p);
    const FlSubmit submit = (FlSubmit)(game + 0x2a8d10);
    if (getup.owner == player && getup.quest == stock_quest && getup.quest_id == stock_quest_id) {
        const unsigned side = getup.sub - 4;
        if (sub == getup.sub && p[5] == 2 && clip == 0x11c + 2*side)
            return;
        if (sub == 0x77 + side && p[5] == 0)
            return;
        if (sub == 0x77 + side && p[5] == 1 && p[0x2505] == 4 && !cursor.done &&
            clip == (side ? 0x110u : 0x107u) && cursor.current >= 0 && cursor.current < 6 &&
            getup_supported()) {
            getup.owner = 0;
            submit(player, (const FlMotionRequest *)(game + 0x1628ba4) + side);
            STYLE_TRACE("[Frontier Lance] getup rise %04x clip=%04x", sub,
                      (unsigned)fl_native_half(p, 0x4b4));
            return;
        }
    }
    getup.owner = 0;
    if (sub > 5 || p[5] != 2 || p[0x2505] != 4 || p[0x2749] != 3 || p[0x274a] > 1 ||
        !(controls->pressed & GU_LANCE_BUTTON_B) || !controls->can_evade ||
        !(fl_custom_frame_value(p, 0x2528) <= 0) || !getup_supported() ||
        clip != (sub == 5 ? 0x109u : 0x106u) || cursor.done ||
        !(cursor.current >= 0 && cursor.current < 26) ||
        cursor.last != (sub == 5 ? 128.0f : 122.0f) ||
        fl_custom_frame_value(p, 0x27bc) != 90.0f ||
        ((FlNativeBlocked)(game + 0x2f1900))(player) ||
        ((FlNativeBlocked)(game + 0x2a98ac))(player))
        return;
    const unsigned side = sub - 4;
    FlMotionRequest row = *((const FlMotionRequest *)(game + 0x1628ae4) + side);
    row.start = (int)cursor.current;
    submit(player, &row);
    const unsigned raw = fl_native_half(p, 0x4b4);
    STYLE_TRACE("[Frontier Lance] getup landing %04x clip=%04x at=%u", sub, raw, (unsigned)row.start);
    if (raw != 0x11c + 2*side || p[5] != 2 || fl_native_half(p, 0x2506) != 0x40 ||
        fl_native_half(p, 0x250a) != sub)
        return;
    getup = (FlGetup){player, stock_quest, stock_quest_id, sub};
    /* Carry the early B edge to the optional prone wait. +2c19e4 still
     * evaluates the natural clip end and decides the next action itself. */
    const float no_wait = 0;
    __builtin_memcpy((uint8_t *)player + 0x27bc, &no_wait, sizeof(no_wait));
    ((SpendStamina)(game + NATIVE_STAMINA_SPEND))(player, -EVADE_GU_STAMINA, 1);
}
#endif
