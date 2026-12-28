#include "relink.h"
#include "s4_motion_ids.h"
#include "gu_style/lance_run_motion.h"
#include "gu_style/lance_jump_motion.h"
#include "gu_style/lance_remote.h"
#include "lance_run_gesture.h"
#include "lance_run_stamina.h"
#include "guard_events/lance_guard_events.h"
#include "guard_events/guard_point.h"
#include "guard_events/guard_charge.h"
#include "attack_adapter/lance_attack.h"
#include "attack_adapter/lance_attack_event.h"
#include "lance_combat.h"
#include "stock_adapter/stock_adapter.h"
#include "lance_input.h"
#include "gu_style/lance_charge_input.h"
#include "lance_hud.h"
#include "lance_transition.h"

#include <stddef.h>

enum {
    FRONTIER_LANCE_STYLE = 51003,
    NATIVE_LANCE = 3,
    GAME_DTI_LOOKUP = 0x7aef68,
    GAME_DTI_HASH = 0x7cbdb4,
    QUEST_MANAGER = 0x188ad90,
    PLAYER_MANAGER = 0x1885b58,
    GAME_CONTROL = 0x188ca48,
    LOCAL_SLOT = 0x30,
    PLAYER_SLOTS = 0x1c,
    QUEST_STATE = 80,
    QUEST_RECORD = 164,
    QUEST_RECORD_ID = 8,
    QUEST_IN_PROGRESS = 2,
    QUEST_RETURN_TIMER = 3,
    PLAYER_HP = 0x13d6,
    PLAYER_STAMINA = 0x13e0,
    PLAYER_FRAME_DELTA = 0x1c,
    GU_BUTTON_MINUS = 0x4000,
    GU_BUTTON_SPECIAL = 0x2000,
    STOCK_RECOVERY = 104,
    STOCK_POSE_ENTER = S4_MOT_1435,
    STOCK_POSE_HOLD = S4_MOT_1422,
    FINISH_INDEX = 3,
    FINISH_MASK = 1u << FINISH_INDEX,
    THRUST_ODD_INDEX = 4,
    THRUST_EVEN_INDEX = 5,
    HIGH_ODD_INDEX = 9,
    HIGH_EVEN_INDEX = 10,
    CEILING_ODD_INDEX = 11,
    CEILING_EVEN_INDEX = 12,
    BRACE_INDEX = 13,
    BRACE_STILL_INDEX = 14,
    BRACE_FORWARD_INDEX = 15,
    BRACE_MASK = (1u << BRACE_INDEX) | (1u << BRACE_STILL_INDEX) | (1u << BRACE_FORWARD_INDEX),
    BRACE_GU_MOTION = 0x13ed,
    BRACE_FORWARD_GU_MOTION = 0x13f8,
    CHARGE_INDEX = 16,
    CHARGE_MASK = 1u << CHARGE_INDEX,
    FRONTIER_CHARGE = 46,
    CHARGE_GU_MOTION = 0x13fe,
    CHARGE_FOLLOWUP = 66,
    CHARGE_RECOVERY = 132,
    THRUST_MASK = (1u << THRUST_ODD_INDEX) | (1u << THRUST_EVEN_INDEX) |
                  (1u << HIGH_ODD_INDEX) | (1u << HIGH_EVEN_INDEX) |
                  (1u << CEILING_ODD_INDEX) | (1u << CEILING_EVEN_INDEX),
    DASH_SHIELD_INDEX = 6,
    DASH_SHIELD_MASK = 1u << DASH_SHIELD_INDEX,
    FRONTIER_DASH_SHIELD = 55,
    DASH_SHIELD_GU_MOTION = 0x13fe,
    DASH_SHIELD_RECOVERY = 46,
    DASH_SHIELD_TIMEOUT = 100,
    EVADE_THRUST_INDEX = 8,
    EVADE_THRUST_MASK = 1u << EVADE_THRUST_INDEX,
    FRONTIER_JUMP_THRUST = 48,
    FRONTIER_EVADE_THRUST = 49,
    EVADE_THRUST_GU_MOTION = 0x13e7,
    EVADE_THRUST_RECOVERY = 50,
    EVADE_GU_TIMER = 0x2b40,
    NATIVE_EVASION = 0x2a69dc,
    NATIVE_STAMINA_SPEND = 0x2a3e50,
    EVADE_GU_STAMINA = 150,
    FRONTIER_STEP = 56,
    FRONTIER_STANCE = 57,
    GU_MOVEMENT_WORLD_YAW = 0x27f5d0,
    GU_HUNTER_YAW = 0xfec,
    BACK_INDEX = 18, RIGHT_INDEX = 20, LEFT_INDEX = 22,
    BACK_MOTION = S4_MOT_1016, RIGHT_MOTION = S4_MOT_1014, LEFT_MOTION = S4_MOT_1015,
    BIG_BACK_INDEX = 25,
    STEP_MASK = (3u << BACK_INDEX) | (3u << RIGHT_INDEX) | (3u << LEFT_INDEX) | (1u << BIG_BACK_INDEX),
    STEP_CHAIN_LIMIT = 3, STEP_ATTACK_LEAD = 30, STEP_MOVE_LEAD = 20, STEP_EXECUTE_LEAD = 10,
    FRONTIER_DRAW_HIGH = 47,
    DRAW_HIGH_MOTION = 0x140c,
    FRONTIER_ROLL = 52,
    FRONTIER_DRAW_MIDDLE = 8,
    FRONTIER_RUN_THRUST = 6,
    FRONTIER_RESUME_RUN = 59,
    FRONTIER_FINISH = 51,
    FINISH_GU_MOTION = 0x140a,
    MIDDLE_GU_MOTION = 0x13f1,
    HIGH_GU_MOTION = 0x13f2,
    CEILING_GU_MOTION = 0x144b,
    CEILING_GU_START = 40,
    CEILING_GU_RECOVERY_START = 66,
    CEILING_RECOVERY_CURSOR = 44,
    JUMP_EARLIEST_END = 98,
    THRUST_LAST_RECOVERY = 62,
    THRUST_TIMEOUT = 130,
    FINISH_LAST_RECOVERY = 150,
    FINISH_TIMEOUT = 200,
};

typedef struct {
    uint32_t base[8];
    uint32_t magic;
    const void *api;
} RegistryDti;

typedef uint32_t (*DtiHash)(const char *, int);
typedef const RegistryDti *(*DtiLookup)(uint32_t);
typedef int (__attribute__((pcs("aapcs-vfp"))) *SpendStamina)(void *, float, int);

_Static_assert(offsetof(RegistryDti, api) == 0x24, "ARM style registry ABI");

static uintptr_t game;
static FlPlayback playback;
static LanceCombat combat;
static void *stock_owner;
static const uint8_t *stock_quest;
static uint32_t stock_quest_id;
static bool stock_ready;
static bool dash_guard_ready;
static bool charge_guard_ready;
static uint8_t stock_pose;
static float stock_cursor;
static LanceRunGesture run_taps;
static bool chord_dash;
static bool stamina_supported;
static bool attack_moving;
static bool ceiling_recovery;
static bool charge_followup;
static float brace_charge;
static float attack_cursor;
static float draw_thrust_cursor;
static uint8_t step_count;
static float step_elapsed;
static bool step_moving;
static uint8_t step_attack, step_direction;
static const char style_description[] = "拔刀后向同一方向快速推两次摇杆，\r\n第二次保持即可奔跑。防御成功可积攒三色槽。";

static uint32_t read_word(const void *object, unsigned offset)
{
    const uint8_t *b = (const uint8_t *)object + offset;
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
           ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

/* Recomp FB08F1D2. Match native UI ownership rather than checking HUD
 * visibility. Raw button words remain populated while inventories are open. */
static bool ui_suspended;
/* Remember only a fresh, unmodified thrust during recovery. GU can keep
 * that edge for a few more updates after the hunter returns to idle. */
static struct { uint16_t group, sub; uint32_t buttons; float left; } late_thrust;
static bool ui_has_input(void)
{
    const uint8_t *menu=*(const uint8_t *const *)(game+0x18991a0);
    const uint8_t *ui=*(const uint8_t *const *)(game+0x1899458);
    const uint8_t *control=*(const uint8_t *const *)(game+GAME_CONTROL);
    if ((menu && (menu[0x19] || menu[0x1a])) || (control && read_word(control,0xa0)))
        return true;
    if (!ui) return false;
    const uint8_t *start=(const uint8_t *)(uintptr_t)read_word(ui,0x154);
    if (ui[0x1a2] || (start && (start[0x370] || read_word(start,0x69c)==1))) return true;
    const uint8_t *p=(const uint8_t *)(uintptr_t)read_word(ui,0x148);
    if (p) p=(const uint8_t *)(uintptr_t)read_word(p,0x34);
    if (p) p=(const uint8_t *)(uintptr_t)read_word(p,0x1c);
    return p && read_word(p,0x4c)!=0xff;
}

#include "gu_style/lance_shield.h"
#include "s4_runtime/dispatch.h"

static const uint8_t *active_quest(void)
{
    const uint8_t *quest = *(const uint8_t *const *)(game + QUEST_MANAGER);
    if (!quest || quest[QUEST_STATE] == QUEST_IN_PROGRESS) return quest;
    /* Only continue a previously selected style in this same quest. */
    if (quest[QUEST_STATE] != QUEST_RETURN_TIMER || !stock_owner || quest != stock_quest)
        return 0;
    const uint8_t *record = *(const uint8_t *const *)(quest + QUEST_RECORD);
    return record && read_word(record, QUEST_RECORD_ID) == stock_quest_id ? quest : 0;
}

static void *current_local_hunter(void)
{
    const uint8_t *const manager = *(const uint8_t *const *)(game + PLAYER_MANAGER);
    const uint8_t *const control = *(const uint8_t *const *)(game + GAME_CONTROL);
    if (!manager || !control) {
        return 0;
    }
    const uint32_t slot = read_word(control, LOCAL_SLOT);
    return slot < 4 ? *(void *const *)(manager + PLAYER_SLOTS + 4 * slot) : 0;
}

static bool update_stock_owner(void *player)
{
    const uint8_t *quest = active_quest();
    const uint8_t *record = quest ? *(const uint8_t *const *)(quest + QUEST_RECORD) : 0;
    const uint32_t quest_id = record ? read_word(record, QUEST_RECORD_ID) : 0;
    if (!quest_id || !player || player != current_local_hunter() ||
        (quest[QUEST_STATE] == QUEST_RETURN_TIMER && player != stock_owner) ||
        (int16_t)fl_native_half(player, PLAYER_HP) <= 0) {
        late_thrust.buttons = 0;
        fl_running_last=fl_on_ledge=fl_run_resuming=false;
        if (stock_owner) {
            lance_combat_reset(&combat);
            shield_reset();
            chord_dash = false;
            run_taps = (LanceRunGesture){0};
            stock_owner = 0;
        }
        return false;
    }
    if (stock_owner != player || stock_quest != quest || stock_quest_id != quest_id) {
        late_thrust.buttons = 0;
        fl_running_last=fl_on_ledge=fl_run_resuming=false;
        lance_combat_reset(&combat);
        shield_reset();
        chord_dash = false;
        run_taps = (LanceRunGesture){0};
        if (dash_guard_ready) shield_skills(player);
        stock_owner = player;
        stock_quest = quest;
        stock_quest_id = quest_id;
    }
    return true;
}

static bool water_owns_lance(const void *player);

void lance_style_accepted_guard(void *player)
{
    if (stock_ready && update_stock_owner(player) && !water_owns_lance(player)) {
        shield_block(player);
        lance_guard_stock_on_guard(&combat.stock, false);
        STYLE_TRACE("[Frontier Lance] guard stock=%u pending=%u",
                  (unsigned)combat.stock.bars, (unsigned)combat.stock.pending_guards);
    }
}

#include "s4_runtime/fx/stock_visual.h"
static void release_stock(void *owner, LanceGuardStock *stock, uint8_t saved_bars)
{
    const unsigned applied = lance_stock_commit(owner, stock, saved_bars);
    if (applied >= 1 && applied <= 3) {
        const int visual = lance_stock_visual(game, owner, applied);
        STYLE_TRACE("[LanceStock] bars=%u effect=%d", applied, visual);
    }
    STYLE_TRACE("[Frontier Lance] released stock=%u", applied);
}

static bool follow_action(void *player, uint8_t target);

static int update_stock_action(void *player, uint32_t requests)
{
    if (!stock_pose) {
        /* 5087 contained a timed red placeholder even if consumption failed.
         * Play the common pose and attach the real feedback at settlement. */
        const FlMotionRequest row = {.motion = STOCK_POSE_ENTER, .blend = 2};
        if (!fl_custom_submit(player, game, &row)) {
            fl_custom_finish(player, game);
            lance_combat_enter(&combat, LANCE_NO_ACTION);
            return 0;
        }
        stock_pose = 1;
        return 0;
    }

    const float delta = fl_custom_frame_value(player, PLAYER_FRAME_DELTA);
    if (delta > 0 && delta <= 8.0f) {
        stock_cursor += delta;
    }
    const LanceCombatEffects effects = {.release = release_stock};
    const LanceCombatFrame frame = {
        .cursor = (uint16_t)stock_cursor, .motion_ready = true,
        .requests = requests, .eligible_edges = UINT16_MAX,
    };
    const uint8_t next = lance_combat_step(&combat, frame, &effects, player);
    if (next != LANCE_NO_ACTION && follow_action(player, next)) {
        return 0;
    }
    if (stock_cursor >= STOCK_RECOVERY) {
        fl_custom_finish(player, game);
        lance_combat_enter(&combat, LANCE_NO_ACTION);
    }
    return 0;
}

static bool read_run_gesture(void *player, const void *inputs, bool in_hunt, bool drawn)
{
    if (!in_hunt || !drawn || !inputs || !stamina_supported) {
        run_taps = (LanceRunGesture){0};
        return false;
    }
    const float delta = fl_custom_frame_value(player, PLAYER_FRAME_DELTA);
    const int magnitude = (int16_t)fl_native_half(inputs, 0x22);
    const uint16_t angle = fl_native_half(inputs, 0x20);
    bool request = false;
    if (!fl_custom_active(player, FL_RUN_INDEX) && delta > 0 && delta <= 8.0f) {
        const uint8_t analog = magnitude < 0 ? 0 : magnitude <= 127 ? (uint8_t)magnitude : 127;
        request = lance_run_gesture_poll(&run_taps, analog, angle, delta);
    }
    return request;
}

static int update_drawn_run(void *player, const void *inputs, bool in_hunt, bool drawn, bool request)
{
    const bool was_running = fl_custom_active(player, FL_RUN_INDEX);
    const float delta = fl_custom_frame_value(player, PLAYER_FRAME_DELTA);
    const float stamina = fl_custom_frame_value(player, PLAYER_STAMINA);
    const bool keep = in_hunt && drawn && inputs && stamina > 0.0f &&
                      (chord_dash || (int16_t)fl_native_half(inputs, 0x22) >= 50);
    if (was_running && !keep && !chord_dash && in_hunt && drawn && inputs &&
        fl_custom_start(player,game,S4_STOP_INDEX)) {
        const FlMotionRequest stop={.motion=S4_MOT_1031,.blend=2};
        if (!fl_custom_submit(player,game,&stop)) fl_custom_finish(player,game);
        else if (fl_s4_ground_supported(game)) {
            ((FlPrepare)(game+0x282fd8))(player,0,1,0);
            ((FlPrepare)(game+0x28321c))(player,0,0x100000,0);
        }
        run_taps=(LanceRunGesture){0};
        lance_run_gesture_step(&run_taps,0,0);
        STYLE_TRACE("[Frontier Lance] drawn run ended (1031)");
        return 0;
    }
    const int result = fl_run_motion_update_ex(player, game, request && keep, keep, chord_dash);
    const bool running = fl_custom_active(player, FL_RUN_INDEX);
    if (running && was_running && delta > 0 && delta <= 8.0f) {
        if (!chord_dash && fl_s4_ground_supported(game))
            lance_run_stamina_sprint(player);
        else
            lance_run_stamina_drain(player,-0.5f * delta);
    }
    if (running != was_running) {
        fl_run_resuming=false;
        run_taps = (LanceRunGesture){0};
        chord_dash = false;
        if (!running && in_hunt && drawn && inputs && (int16_t)fl_native_half(inputs,0x22)<48)
            lance_run_gesture_step(&run_taps,0,0);
        STYLE_TRACE("[Frontier Lance] drawn run %s position=(%.1f,%.1f,%.1f) stamina=%.2f",
                  running ? "started" : "ended", (double)fl_custom_frame_value(player, 0xe0),
                  (double)fl_custom_frame_value(player, 0xe4), (double)fl_custom_frame_value(player, 0xe8),
                  (double)stamina);
    }
    return result;
}

static uint16_t attack_motion(uint8_t action)
{
    switch (action) {
    case 0: case FRONTIER_RUN_THRUST: case 9: case 10: case 19: return MIDDLE_GU_MOTION;
    case 1: case 12: case 13: case 18: return HIGH_GU_MOTION;
    case 17: case 20: case 21: case 22: return CEILING_GU_MOTION;
    case FRONTIER_FINISH: return FINISH_GU_MOTION;
    case FRONTIER_DASH_SHIELD: return DASH_SHIELD_GU_MOTION;
    case FRONTIER_CHARGE: return CHARGE_GU_MOTION;
    case FRONTIER_EVADE_THRUST: return EVADE_THRUST_GU_MOTION;
    case FRONTIER_ROLL: return FL_ROLL_MOTION;
    case FRONTIER_JUMP_THRUST: return 0x141e;
    case 24: case 25: case 26: case 31: case 36: case 41: return BRACE_GU_MOTION;
    case 27: case 28: case 32: case 33: case 37: case 38: case 42: case 43:
        return HIGH_GU_MOTION;
    case 29: case 30: case 34: case 35: case 39: case 40: case 44: case 45:
        return BRACE_FORWARD_GU_MOTION;
    default: return 0;
    }
}

static bool in_attack_slot(const void *player)
{
    return fl_custom_active(player, FL_ROLL_INDEX) ||
           fl_custom_active(player, FINISH_INDEX) || fl_custom_active(player, DASH_SHIELD_INDEX) ||
           fl_custom_active(player, EVADE_THRUST_INDEX) || fl_custom_active(player, FL_JUMP_INDEX) ||
           fl_custom_active(player, THRUST_ODD_INDEX) || fl_custom_active(player, THRUST_EVEN_INDEX) ||
           fl_custom_active(player, HIGH_ODD_INDEX) || fl_custom_active(player, HIGH_EVEN_INDEX) ||
           fl_custom_active(player, CEILING_ODD_INDEX) || fl_custom_active(player, CEILING_EVEN_INDEX) ||
           fl_custom_active(player, BRACE_INDEX) || fl_custom_active(player, BRACE_STILL_INDEX) ||
           fl_custom_active(player, BRACE_FORWARD_INDEX) || fl_custom_active(player, CHARGE_INDEX);
}

static bool start_attack(void *player, uint8_t action)
{
    unsigned index;
    switch (attack_motion(action)) {
    case MIDDLE_GU_MOTION:
        index = fl_custom_active(player, THRUST_ODD_INDEX) ? THRUST_EVEN_INDEX : THRUST_ODD_INDEX;
        break;
    case HIGH_GU_MOTION:
        index = action >= 27 && action <= 43 ? BRACE_STILL_INDEX :
                fl_custom_active(player, HIGH_ODD_INDEX) ? HIGH_EVEN_INDEX : HIGH_ODD_INDEX;
        break;
    case BRACE_GU_MOTION: index = BRACE_INDEX; break;
    case BRACE_FORWARD_GU_MOTION: index = BRACE_FORWARD_INDEX; break;
    case CEILING_GU_MOTION:
        index = fl_custom_active(player, CEILING_ODD_INDEX) ? CEILING_EVEN_INDEX : CEILING_ODD_INDEX;
        break;
    case FINISH_GU_MOTION: index = FINISH_INDEX; break;
    case DASH_SHIELD_GU_MOTION:
        index = action == FRONTIER_CHARGE ? CHARGE_INDEX : DASH_SHIELD_INDEX;
        break;
    case EVADE_THRUST_GU_MOTION: index = EVADE_THRUST_INDEX; break;
    case FL_ROLL_MOTION: index = FL_ROLL_INDEX; break;
    default: index = FL_JUMP_INDEX; break;
    }
    const uint16_t before_group = fl_native_half(player, 0x2506);
    const uint16_t before = fl_native_half(player, 0x250a);
    bool started;
    if (action == FRONTIER_JUMP_THRUST) {
        index = FL_JUMP_INDEX;
        started = fl_jump_motion_start(player, game);
    } else {
        started = attack_motion(action) && fl_custom_start(player, game, index);
    }
    if (!started) {
        return false;
    }
    lance_combat_enter(&combat, action);
    attack_moving = false;
    ceiling_recovery = false;
    attack_cursor = lance_transition_start_cursor(action, 0);
    s4_next_pulse=0;
    if (index == BRACE_INDEX) {
        brace_charge = 0;
    }
    if (action == FRONTIER_DASH_SHIELD) {
        lance_guard_point_window(player, 0);
    } else if (action == FRONTIER_CHARGE) {
        charge_followup = false;
        lance_guard_charge_window(player, 0);
    }
    STYLE_TRACE("[Frontier Lance] commit %04x/%04x -> 0010/%04x action=%u",
              (unsigned)before_group, (unsigned)before, (unsigned)(0x8000u + index), (unsigned)action);
    return true;
}

static void evade_window(void *player, unsigned base)
{
    const int skill = ((int (*)(void *))(game + NATIVE_EVASION))(player);
    const float duration = (float)(2 * (base + (skill >= 2 ? 5 : skill == 1 ? 3 : 0)));
    if (fl_custom_frame_value(player, EVADE_GU_TIMER) < duration) {
        __builtin_memcpy((uint8_t *)player + EVADE_GU_TIMER, &duration, sizeof(duration));
    }
}

static void publish_attack(void *player, uint8_t kind, uint16_t value)
{
    if (kind==19 && value<2) {
        const unsigned cursor=fl_custom_active(player,BRACE_FORWARD_INDEX) ? 26 : 14;
        s4_attack_fx(player,value ? 5 : 1,cursor,attack_cursor>cursor ? attack_cursor-cursor : 0);
        return;
    }
    if (combat.timeline.action == FRONTIER_EVADE_THRUST || combat.timeline.action == FRONTIER_ROLL) {
        if (kind == LANCE_EVENT_EVADE) {
            evade_window(player, value);
            return;
        }
        if (kind == LANCE_EVENT_STAMINA) {
            ((SpendStamina)(game + NATIVE_STAMINA_SPEND))(player, -EVADE_GU_STAMINA, 1);
            return;
        }
    }
    if (combat.timeline.action == FRONTIER_CHARGE && kind == LANCE_EVENT_STAMINA) {
        ((SpendStamina)(game + NATIVE_STAMINA_SPEND))(player, -EVADE_GU_STAMINA, 1);
        return;
    }

    const uint16_t attack = lance_attack_event_id(kind, value);
    if (!attack) {
        return;
    }
    /* Return timer keeps the moves, never starts new damage events. */
    if (stock_owner && stock_quest && stock_quest[QUEST_STATE] == QUEST_RETURN_TIMER)
        return;
    if (!lance_attack_publish(player, game, attack))
        relink_warning("[Frontier Lance] failed to publish attack");
}

/* GU 01/38 uses the ordinary 1396 clip plus the native displacement
 * below. Only the local hunter runs the movement part. */
static bool big_back_supported(void)
{
    const void *base = (const void *)game;
    return read_word(base, 0x280e4c) == 0xe30014f4 && read_word(base, 0x280e50) == 0xe0801001 &&
           read_word(base, 0x28015c) == 0xe92d4010 && read_word(base, 0x280160) == 0xed2d8b10 &&
           read_word(base, 0x2dfff0) == 0xeeb30a0c && read_word(base, 0x2dfff8) == 0xebfe8393 &&
           read_word(base, 0x2e0004) == 0xeeb90a00 && read_word(base, 0x2e000c) == 0xebfe8052;
}

static unsigned step_slot(void *player, bool directional)
{
    unsigned slot = BACK_INDEX;
    if (directional && (int16_t)fl_native_half(player, 0x1410) >= 50) {
        const unsigned heading = ((unsigned (*)(void *))(game + GU_MOVEMENT_WORLD_YAW))(player);
        const int16_t relative = (int16_t)(heading - fl_native_half(player, GU_HUNTER_YAW));
        if (relative > 0x6000 || relative < -0x6000) {
            slot = BIG_BACK_INDEX;
        } else if (relative >= 0x2000) {
            slot = RIGHT_INDEX;
        } else if (relative < -0x2000) {
            slot = LEFT_INDEX;
        }
    }
    return slot;
}

static bool start_step(void *player, unsigned slot, unsigned count)
{
    /* The GU daily skill table has no Lance Secret Art rank 4 provider.
     * Frontier's numeric skill ID 329 is Fortress here. */
    if (count > STEP_CHAIN_LIMIT ||
        !(fl_custom_frame_value(player, PLAYER_STAMINA) >= EVADE_GU_STAMINA))
        return false;
    if (slot == BIG_BACK_INDEX) {
        if (count != 1)
            return false;
        if (!big_back_supported())
            slot = BACK_INDEX;
    }
    const uint16_t group = fl_native_half(player, 0x2506);
    const uint16_t sub = fl_native_half(player, 0x250a);
    if (fl_custom_active(player, slot)) {
        ++slot;
    }
    if (!fl_custom_start(player, game, slot)) {
        return false;
    }
    lance_combat_enter(&combat, LANCE_NO_ACTION);
    step_count = (uint8_t)count;
    step_attack = LANCE_NO_ACTION;
    step_direction = 0;
    step_moving = false;
    step_elapsed = 0;
    STYLE_TRACE("[Frontier Lance] commit %04x/%04x -> 0010/%04x step=%u",
              (unsigned)group, (unsigned)sub, 0x8000u + slot, count);
    return true;
}

static int update_step(void *player, bool in_hunt, unsigned slot, uint32_t requests)
{
    if (!in_hunt || !step_count) {
        fl_custom_finish(player, game);
        return 0;
    }
    if (!step_moving) {
        const FlMotionRequest row = {
            .motion = slot == BIG_BACK_INDEX || slot < RIGHT_INDEX ? BACK_MOTION :
                      slot < LEFT_INDEX ? RIGHT_MOTION : LEFT_MOTION,
            .blend = 2,
        };
        if (!fl_custom_submit(player, game, &row) || !fl_custom_active(player, slot)) {
            if (fl_custom_active(player, slot)) {
                fl_custom_finish(player, game);
            }
            return 0;
        }
        step_moving = true;
        ((SpendStamina)(game + NATIVE_STAMINA_SPEND))(player, -EVADE_GU_STAMINA, 1);
        evade_window(player, 7);
        return 0;
    }
    const float delta = fl_custom_frame_value(player, PLAYER_FRAME_DELTA);
    if (delta > 0 && delta <= 8.0f) {
        step_elapsed += delta;
    }
    const FlCursor cursor = fl_custom_cursor(player);
    if (slot == BIG_BACK_INDEX && !cursor.done && big_back_supported()) {
        typedef int (__attribute__((pcs("aapcs-vfp"))) *Reached)(void *, float);
        typedef void (__attribute__((pcs("aapcs-vfp"))) *Move)(void *, float);
        if (!((Reached)(game + 0x280e4c))(player, 28.0f))
            ((Move)(game + 0x28015c))(player, -4.0f);
    }
    /* PSV 817DBCF4 tests remaining motion cursor (not elapsed polls).
     * Use the actual loaded GU clip length. Remember the direction on the
     * input edge, even if the stick is neutral when the action commits. */
    if (cursor.last >= STEP_ATTACK_LEAD && cursor.current >= cursor.last - STEP_ATTACK_LEAD) {
        const uint8_t attack = requests & (1u << LANCE_CEILING) ? 17 :
                               requests & (1u << LANCE_MIDDLE) ? 0 :
                               requests & (1u << LANCE_BRACE) ? 25 :
                               requests & (1u << LANCE_HIGH) ? 1 : LANCE_NO_ACTION;
        if (attack != LANCE_NO_ACTION) {
            step_attack = attack;
            step_direction = 0;
        } else if (cursor.current >= cursor.last - STEP_MOVE_LEAD && slot != BIG_BACK_INDEX &&
                   step_count < STEP_CHAIN_LIMIT && (requests & (1u << LANCE_STEP))) {
            const unsigned direction = step_slot(player, true);
            if (direction != BIG_BACK_INDEX) {
                step_direction = (uint8_t)direction;
                step_attack = LANCE_NO_ACTION;
            }
        }
        if (cursor.current >= cursor.last - STEP_EXECUTE_LEAD) {
            const uint8_t target = step_attack, direction = step_direction;
            step_attack = LANCE_NO_ACTION;
            step_direction = 0;
            if (target != LANCE_NO_ACTION && start_attack(player, target))
                return 0;
            if (direction && start_step(player, direction, step_count + 1u))
                return 0;
        }
    }
    if (cursor.done || step_elapsed >= 80) {
        fl_custom_finish(player, game);
        step_count = 0;
    }
    return 0;
}

static bool follow_action(void *player, uint8_t target)
{
    if (target == FRONTIER_RESUME_RUN) {
        if (ui_suspended || (int16_t)fl_native_half(player, 0x1410) < 50 || !fl_run_supported(game) ||
            fl_custom_frame_value(player, PLAYER_STAMINA) <= 0 ||
            !fl_custom_start(player, game, FL_RUN_INDEX)) {
            return false;
        }
        run_taps = (LanceRunGesture){0};
        chord_dash = false;
        lance_combat_enter(&combat, LANCE_NO_ACTION);
        return true;
    }
    if (target >= 62 && target <= 69) {
        const bool forward = target >= 66;
        const unsigned stage = forward ? target - 66u : target - 62u;
        return start_attack(player, (uint8_t)(27 + stage * 5 + (forward ? 2 : 0) +
                                             (brace_charge >= 62.0f)));
    }
    uint16_t group, action;
    if (target == FRONTIER_STANCE) {
        group = 0x20;
        action = 0;
    } else if (target == FRONTIER_STEP) {
        return start_step(player, step_slot(player, true), 1);
    } else {
        return start_attack(player, target);
    }

    const uint16_t original_group = fl_native_half(player, 0x2506);
    const uint16_t original_action = fl_native_half(player, 0x250a);
    ((FlNativeChange)(game + 0x2831e0))(player, group, action, 0);
    if (fl_native_half(player, 0x2506) != group || fl_native_half(player, 0x250a) != action) {
        return false;
    }
    lance_combat_enter(&combat, LANCE_NO_ACTION);
    STYLE_TRACE("[Frontier Lance] exit %04x/%04x -> %04x/%04x",
              (unsigned)original_group, (unsigned)original_action, (unsigned)group, (unsigned)action);
    return true;
}

static uint32_t thrust_requests(uint32_t requests)
{
    return requests & ((1u << LANCE_MIDDLE) | (1u << LANCE_HIGH) | (1u << LANCE_CEILING) |
                       (1u << LANCE_FINISH) | (1u << LANCE_EVADE_THRUST) |
                       (1u << LANCE_STEP) | (1u << LANCE_GUARD) | (1u << LANCE_BRACE) |
                       (1u << LANCE_BRACE_FORWARD) | (1u << LANCE_DRAWN_RUN));
}

static int update_attack(void *player, uint32_t requests)
{
    const uint8_t action = combat.timeline.action;
    const bool finisher = action == FRONTIER_FINISH;
    const bool shield = action == FRONTIER_DASH_SHIELD;
    const bool charging = action == FRONTIER_CHARGE;
    const bool jumping = action == FRONTIER_JUMP_THRUST;
    const bool bracing = attack_motion(action) == BRACE_GU_MOTION;
    const bool brace_strike = fl_custom_active(player, BRACE_STILL_INDEX) ||
                              fl_custom_active(player, BRACE_FORWARD_INDEX);
    const unsigned recovery = finisher ? FINISH_LAST_RECOVERY : shield ? DASH_SHIELD_RECOVERY :
                              action == FRONTIER_EVADE_THRUST || action == FRONTIER_ROLL ? EVADE_THRUST_RECOVERY :
                              charging ? CHARGE_RECOVERY : brace_strike ? 80 :
                              action == FRONTIER_RUN_THRUST ? 72 : THRUST_LAST_RECOVERY;
    const unsigned timeout = finisher ? FINISH_TIMEOUT :
                             shield ? DASH_SHIELD_TIMEOUT : charging ? 174 : THRUST_TIMEOUT;
    int jump_status = 0;
    if (jumping) {
        jump_status = fl_jump_motion_update_with_rise(player, game, 23.0f);
        if (jump_status < 0) {
            fl_custom_finish(player, game);
            lance_combat_enter(&combat, LANCE_NO_ACTION);
            return 0;
        }
        if (jump_status == FL_JUMP_LANDED) {
            STYLE_TRACE("[Frontier Lance] jump landed at cursor %.1f", (double)attack_cursor);
        }
    }
    if (!attack_moving) {
        const unsigned start = lance_transition_start_cursor(action,0);
        uint16_t motion = s4_attack(action);
        if (motion == S4_MOT_1421 && action % 5u == 3) motion = 5088;
        if (motion == S4_MOT_1429 && action % 5u == 0) motion = 5089;
        const FlMotionRequest row = {.motion=motion,.blend=2,.start=start};
        attack_moving = jumping || (row.motion && fl_custom_submit(player, game, &row));
        if (!attack_moving) {
            if (shield) {
                lance_guard_point_window(0, 30);
            }
            if (charging) {
                lance_guard_charge_window(player, CHARGE_FOLLOWUP);
            }
            fl_custom_finish(player, game);
            lance_combat_enter(&combat, LANCE_NO_ACTION);
            return 0;
        }
        if (start && !jumping) fl_custom_seek(player,game,(float)start);
    } else {
        const float delta = fl_custom_frame_value(player, PLAYER_FRAME_DELTA);
        if (delta > 0 && delta <= 8.0f) {
            attack_cursor += delta;
        }
    }
    if (shield) {
        lance_guard_point_window(player, (uint16_t)attack_cursor);
        const float delta = fl_custom_frame_value(player,PLAYER_FRAME_DELTA);
        if (delta > 0 && delta <= 8) lance_run_stamina_drain(player,-0.5f*delta);
    }
    if (charging) {
        lance_guard_charge_window(player, (uint16_t)attack_cursor);
    }
    if (bracing) {
        const float delta = fl_custom_frame_value(player, PLAYER_FRAME_DELTA);
        if (delta > 0 && delta <= 8.0f) {
            brace_charge += delta;
            lance_run_stamina_drain(player, -delta);
        }
        if (brace_charge >= 20 && attack_cursor >= 46 &&
            fl_custom_frame_value(player, PLAYER_STAMINA) <= 0) {
            requests = 1u << LANCE_BRACE_RELEASE;
        }
        if (attack_cursor >= 65000) {
            attack_cursor = 65000;
        }
    }
    if ((bracing || fl_custom_active(player,BRACE_FORWARD_INDEX)) && attack_moving) {
        const float age=bracing ? brace_charge : attack_cursor;
        while (s4_next_pulse<32768 && 2.0f*s4_next_pulse<=age) {
            const unsigned tick=s4_next_pulse++;
            const float late=age-2.0f*tick;
            if (bracing && tick==0 && action!=26) s4_attack_fx(player,2,0,late);
            if (bracing && tick==30) s4_attack_fx(player,4,60,late);
            if ((tick&3u)==3 && (bracing || tick<13)) {
                const bool strong=bracing ? tick>30 : action%5u==0;
                s4_attack_fx(player,strong ? 3 : 0,tick*2,late);
            }
        }
    }
    const LanceCombatEffects effects = {.event = publish_attack};
    const LanceCombatFrame frame = {
        .cursor = (uint16_t)attack_cursor, .motion_ready = true,
        .requests = shield ? requests & ((1u << LANCE_HIGH) | (1u << LANCE_MIDDLE) | (1u << LANCE_STEP)) :
                    bracing ? requests & ((1u << LANCE_BRACE_RELEASE) | (1u << LANCE_BRACE_RELEASE_FORWARD)) :
                    jumping && jump_status == FL_JUMP_AIR ? requests & (1u << LANCE_DRAWN_RUN) :
                    thrust_requests(requests),
        .eligible_edges = jumping && jump_status == FL_JUMP_AIR && attack_cursor >= 80 ? 0 : UINT16_MAX,
    };
    const uint8_t next = lance_combat_step(&combat, frame, &effects, player);
    if (next != LANCE_NO_ACTION && follow_action(player, next)) {
        return 0;
    }
    const bool finished = !bracing && (jumping ? jump_status == FL_JUMP_DONE && attack_cursor >= JUMP_EARLIEST_END :
                          (attack_cursor >= recovery && fl_custom_cursor(player).done) ||
                          attack_cursor >= timeout);
    if (next != LANCE_NO_ACTION || finished) {
        bool resumed = false;
        if (shield) {
            lance_guard_point_window(0, 30);
            resumed = !ui_suspended && (int16_t)fl_native_half(player, 0x1410) >= 50 &&
                      fl_custom_frame_value(player, PLAYER_STAMINA) > 0.0f &&
                      fl_custom_start(player, game, FL_RUN_INDEX);
            fl_run_resuming=resumed;
        }
        if (charging) {
            lance_guard_charge_window(player, CHARGE_FOLLOWUP);
        }
        if (!resumed) {
            fl_custom_finish(player, game);
        }
        lance_combat_enter(&combat, LANCE_NO_ACTION);
        attack_moving = false;
    }
    return 0;
}

static bool try_draw_followup(void *player, uint32_t requests)
{
    if (!playback.phase || !fl_playback_in_slot(player) ||
        (combat.timeline.action != FRONTIER_DRAW_MIDDLE &&
         combat.timeline.action != FRONTIER_DRAW_HIGH)) {
        return false;
    }
    const float delta = fl_custom_frame_value(player, PLAYER_FRAME_DELTA);
    if (delta > 0 && delta <= 8.0f) {
        draw_thrust_cursor += delta;
    }
    const LanceCombatEffects effects = {.event = publish_attack};
    const LanceCombatFrame frame = {
        .phase = playback.phase - 1, .cursor = (uint16_t)draw_thrust_cursor, .motion_ready = true,
        .requests = thrust_requests(requests), .eligible_edges = UINT16_MAX,
    };
    const LanceCombat before = combat;
    const uint8_t next = lance_combat_step(&combat, frame, &effects, player);
    if (next == LANCE_NO_ACTION) {
        return false;
    }
    if (!follow_action(player, next)) {
        combat = before;
        return false;
    }
    fl_playback_clear(&playback, player);
    return true;
}

static void configure_draw_motion(void *player, const FlPlayback *state, FlMotionRequest *row)
{
    row->event = 0;
    row->weapon_event = 0;
    const bool high = fl_custom_active(player,FL_DRAW_HIGH_INDEX);
    row->motion = state->phase==1 ? (high ? S4_MOT_1426 : S4_MOT_1010) :
                                     (high ? S4_MOT_1406 : S4_MOT_1405);
    row->start = state->phase==1 ? 0 : high ? 30 : 34;
}

#include "gu_style/lance_getup.h"

#include "s4_runtime/sound/voice.h"
#include "gu_style/lance_water.h"
_Static_assert(offsetof(FlWaterPrefix, accepts) == 0x2c, "WaterRuntimeV1 ABI");
static bool swimming;

static bool water_quest(void)
{
    const uint8_t *quest = active_quest();
    const uint8_t *record = quest ? *(const uint8_t *const *)(quest+QUEST_RECORD) : 0;
    if (!record) return false;
    /* Lazy lookup because WaterRuntime can initialize after the style. */
    const DtiLookup lookup = (DtiLookup)(game + GAME_DTI_LOOKUP);
    const DtiHash hash = (DtiHash)(game + GAME_DTI_HASH);
    const RegistryDti *dti = lookup(hash("mhgu::WaterRuntimeV1",-1) & 0x7fffffffu);
    return dti && fl_water_registered(dti->magic,dti->api,read_word(record,QUEST_RECORD_ID));
}

static bool water_owns_lance(const void *player)
{
    return player && fl_water_pose(fl_native_half(player,0x2506),
        fl_native_half(player,0x250a),fl_native_half(player,0x4b4)) && water_quest();
}

static void water_transition(void *player, bool wet)
{
    if (swimming == wet) return;
    swimming = wet;
    STYLE_TRACE("[Frontier Lance] WaterRuntimeV1 swimming=%u quest=%u",
              (unsigned)wet,(unsigned)stock_quest_id);
    if (!player || player != stock_owner) return;
    /* Preserve earned stock and existing cooldown across a shoreline.
     * Drop transient land requests without writing any GU motion or flags. */
    late_thrust.buttons = 0;
    run_taps = (LanceRunGesture){0};
    chord_dash = step_moving = attack_moving = ceiling_recovery = charge_followup = false;
    step_count = step_direction = 0;
    step_attack = LANCE_NO_ACTION;
    step_elapsed = brace_charge = attack_cursor = draw_thrust_cursor = 0;
    fl_playback_clear(&playback,player);
    lance_combat_enter(&combat,LANCE_NO_ACTION);
    lance_guard_point_window(player,30);
    lance_guard_charge_window(player,CHARGE_FOLLOWUP);
    lance_guard_shield_window(player,false);
    shield.strong = false;
    shield.arm = shield.age = 0;
    shield.gauge.arm_polls = 0;
    shield.gauge.active = false;
    fl_running_last=fl_on_ledge=fl_run_resuming=false;
    s4_clear_pool();
    shield.fx=(S4GuardFx){0};
    shield.exiting=shield.impact_pending=shield.recoil=false;
    s4_voice_tick(0);
}

static int update(void *player, const void *inputs)
{
    if (!player) {
        return -1;
    }
    const bool in_hunt = update_stock_owner(player);
    static unsigned closing;
    static uint32_t consumed;
    if (in_hunt && water_owns_lance(player)) {
        water_transition(player,true);
        closing=consumed=0;
        ui_suspended=false;
        return -1;
    }
    if (in_hunt && swimming) water_transition(player,false);
    s4_voice_tick(in_hunt ? player : 0);
    if (!fl_custom_active(player, FL_RUN_INDEX)) chord_dash = false;
    const uint16_t old_group = fl_native_half(player, 0x2506);
    const uint16_t old_sub = fl_native_half(player, 0x250a);
    const bool drawn = (((const uint8_t *)player)[0x2749] & 1) != 0;
    const uint32_t raw=read_word(player,0x13fc);
    const uint32_t edge=read_word(player,0x1404);
    const bool focus=in_hunt && (ui_has_input() || (edge & GU_BUTTON_MINUS));
    if (!in_hunt) { closing=0; consumed=0; }
    if (focus) closing=2;
    ui_suspended=closing!=0;
    if (ui_suspended) {
        if (!focus) --closing;
        consumed=raw;
        step_attack=LANCE_NO_ACTION;
        step_direction=0;
        combat.transitions.buffered_edge=LANCE_NO_ACTION;
        run_taps=(LanceRunGesture){0};
        inputs=0;
    } else consumed &= raw;
    const uint32_t held=ui_suspended ? 0 : raw & ~consumed;
    const uint32_t pressed=ui_suspended ? 0 : edge & ~consumed;
    const uint32_t previous=ui_suspended ? 0 : read_word(player,0x1408) & ~consumed;
    const bool run_request = read_run_gesture(player, inputs, in_hunt, drawn);
    const uint32_t pair = GU_LANCE_BUTTON_X | GU_LANCE_BUTTON_A;
    const bool neutral = (old_group == 1 || old_group == 2) && !old_sub;
    const bool recovery = (old_group == 0x20 && old_sub == 2) ||
        (old_group == 0x10 && (old_sub == 0x8000 + FINISH_INDEX ||
         (old_sub >= 0x8000 + THRUST_ODD_INDEX && old_sub <= 0x8000 + THRUST_EVEN_INDEX) ||
         (old_sub >= 0x8000 + HIGH_ODD_INDEX && old_sub <= 0x8000 + CEILING_EVEN_INDEX) ||
         old_sub == 7 || old_sub == 8 || old_sub == 9 || old_sub == 0xb));
    const float elapsed = fl_custom_frame_value(player, PLAYER_FRAME_DELTA);
    const bool plain = in_hunt && drawn && !ui_suspended && !run_request &&
        !(held & (GU_LANCE_BUTTON_R | GU_LANCE_BUTTON_B | GU_BUTTON_SPECIAL)) &&
        !(pressed & ~pair);
    uint32_t buffered = 0;
    if (!plain || pressed || !(elapsed > 0 && elapsed <= 8)) {
        late_thrust.buttons = 0;
    } else if (late_thrust.buttons) {
        late_thrust.left -= elapsed;
        if (late_thrust.left >= 0 && neutral)
            buffered = late_thrust.buttons;
        if (late_thrust.left <= 0 || old_group != late_thrust.group || old_sub != late_thrust.sub)
            late_thrust.buttons = 0;
    }
    if (plain && recovery && (pressed & pair)) {
        late_thrust.buttons = (pressed | held) & pair;
        late_thrust.group = old_group;
        late_thrust.sub = old_sub;
        late_thrust.left = 6.0f;
    }
    const bool chord = (held & pair) == pair && (pressed & pair);
    const LanceControls controls = {
        .pressed = pressed,
        .held = held,
        .can_evade = fl_custom_frame_value(player, PLAYER_STAMINA) >= EVADE_GU_STAMINA,
        .direction = !ui_suspended && (int16_t)fl_native_half(player, 0x1410) >= 50,
        .run_pulse = run_request,
        .brace_released = !ui_suspended && !(held & GU_LANCE_BUTTON_A),
        .ceiling_pulse = drawn && chord,
        .draw_high_pulse = !drawn && chord,
    };

    if (shield_update(player,in_hunt,old_group,old_sub,&controls))
        return 0;
    /* Let GU handle the climb/fall and landing. Rejoin the MHFZ loop only
     * on a neutral or walking frame with uninterrupted movement input. */
    const bool can_resume=in_hunt && drawn && inputs && controls.direction &&
        !controls.pressed && !(controls.held & (pair | GU_LANCE_BUTTON_R)) &&
        fl_custom_frame_value(player, PLAYER_STAMINA)>0.0f;
    if (fl_running_last && old_group==4 && old_sub==1) fl_on_ledge=true;
    fl_running_last=fl_custom_active(player,FL_RUN_INDEX) && !chord_dash;
    if (fl_on_ledge) {
        const bool walking=(old_group==1 && old_sub==0) ||
            (old_group==2 && (old_sub==0 || old_sub==0x1e));
        const bool crossing=(old_group==1 && old_sub==FL_LEDGE_UP) ||
            (old_group==4 && (old_sub==1 || old_sub==3));
        fl_on_ledge=crossing && can_resume;
        if (walking && can_resume && fl_custom_start(player,game,FL_RUN_INDEX)) {
            fl_run_resuming=true;
            run_taps=(LanceRunGesture){0};
            return 0;
        }
    }
    if (fl_custom_active(player,S4_STOP_INDEX)) {
        if (in_hunt && drawn && !controls.direction && !controls.pressed &&
            !fl_custom_cursor(player).done) return 0;
        fl_custom_finish(player,game);
        return 0;
    }
    update_getup(player, in_hunt, old_group, old_sub, &controls);
    const uint32_t requests = lance_input_candidates(controls);
    if (fl_custom_active(player, FL_CUSTOM_STOCK_INDEX)) {
        if (!in_hunt || combat.timeline.action != LANCE_STOCK_ACTION) {
            fl_custom_finish(player, game);
            return 0;
        }
        return update_stock_action(player, requests);
    }
    if (combat.timeline.action == LANCE_STOCK_ACTION) {
        lance_combat_enter(&combat, LANCE_NO_ACTION);
    }
    if (old_group == 0x10 && ((old_sub >= 0x8000 + BACK_INDEX && old_sub <= 0x8001 + LEFT_INDEX) ||
                             old_sub == 0x8000 + BIG_BACK_INDEX)) {
        return update_step(player, in_hunt, old_sub - 0x8000u, requests);
    }
    if (in_attack_slot(player)) {
        if (!in_hunt || !attack_motion(combat.timeline.action)) {
            fl_custom_finish(player, game);
            return 0;
        }
        return update_attack(player, requests);
    }
    if (attack_motion(combat.timeline.action)) {
        lance_combat_enter(&combat, LANCE_NO_ACTION);
    }
    const bool guard = (controls.held & GU_LANCE_BUTTON_R) != 0;
    const bool release_posture = (old_group == 1 && old_sub == 0 && drawn) ||
                                 (old_group == 0x20 && old_sub <= 2);
    /* GU can enter its own counter 10/11 on the A edge before our guard
     * update. Only take that entry on the same or immediately next poll,
     * with both buttons still held. Leave an ongoing native move alone. */
    const bool counter_entry = drawn && old_group == 0x10 && old_sub == 0x11 && guard &&
        (controls.held & GU_LANCE_BUTTON_A) &&
        ((controls.pressed | previous) & GU_LANCE_BUTTON_A);
    /* User's dedicated dash chord. Keep the original double tap, the guard
     * advance (46) and normal run thrust (6) independent. */
    /* The native lance can claim 10/03 before the style callback. Only
     * reclaim its entry, never its loop or an unrelated running action. */
    const bool native_entry = drawn && old_group == 0x10 && old_sub == 3 &&
        (fl_native_half(player,0x4b4) != 0x566) &&
        (fl_native_half(player,0x4b4) != 0x565 || fl_custom_cursor(player).current < 6);
    /* Reclaim a native sweep only on its opening input, never mid-swing. */
    const bool sweep_entry = drawn && old_group == 0x10 &&
        (old_sub == 0x19 || old_sub == 0x5e) && (held & pair) == pair &&
        !(held & GU_LANCE_BUTTON_B) && ((pressed | previous) & pair) &&
        fl_custom_cursor(player).current < 6;
    const bool preempted = counter_entry || native_entry || (guard && sweep_entry);
    LanceControls dash_controls = controls;
    if (preempted) dash_controls.pressed |= previous;
    if (in_hunt && stamina_supported && fl_run_supported(game) &&
        fl_charge_chord(dash_controls,drawn,preempted ? 0x20 : old_group,preempted ? 0 : old_sub)) {
        if (!controls.can_evade || !fl_custom_start(player,game,FL_RUN_INDEX))
            return preempted ? -1 : 0;
        chord_dash = true;
        run_taps = (LanceRunGesture){0};
        STYLE_TRACE("[Frontier Lance] chord dash started");
        return 0;
    }
    if (in_hunt && sweep_entry && !guard && plain && start_attack(player,17))
        return 0;
    if (in_hunt && drawn && chord_dash && fl_custom_active(player,FL_RUN_INDEX)) {
        if (fl_charge_finish(controls) && start_attack(player,FRONTIER_FINISH)) {
            chord_dash = false;
            return 0;
        }
        /* The dedicated charge has its own finisher and no roll. */
        const bool starting = ((const uint8_t *)player)[5] == 2;
        const int result = update_drawn_run(player,inputs,in_hunt,drawn,false);
        /* S4 action 3 emits event 12/17 once at phase 1 entry, not
           on each tick of the looping 1402 animation. */
        if (chord_dash && fl_custom_active(player, FL_RUN_INDEX) &&
            ((const uint8_t *)player)[5] == 1) {
            if (starting) {
                s4_charge_time=0;
                publish_attack(player,12,17);
            } else {
                const float dt=fl_custom_frame_value(player,PLAYER_FRAME_DELTA);
                if (dt>0 && dt<=8 && s4_charge_time<120) {
                    const float before=s4_charge_time;
                    s4_charge_time+=dt;
                    for (unsigned cursor=60;cursor<=120;cursor+=60)
                        if (before<cursor && s4_charge_time>=cursor)
                            s4_attack_fx(player,6,cursor,s4_charge_time-cursor);
                }
            }
        }
        return result;
    }
    /* Plus is the remapped special. A vanilla charge can claim the press
     * one poll before this callback. Never take over its loop or R+X+A. */
    const bool stock_posture=release_posture || (old_group==2 && !old_sub) ||
                             (old_group==0x20 && old_sub==6);
    const uint32_t special_edges=controls.pressed | (native_entry ? previous : 0);
    if (stock_ready && in_hunt && drawn && (stock_posture || native_entry) &&
        !(controls.held & (pair|GU_BUTTON_MINUS)) && (special_edges & GU_BUTTON_SPECIAL)) {
        if (stock_quest[QUEST_STATE] == QUEST_IN_PROGRESS &&
            combat.stock.bars && fl_custom_start(player, game, FL_CUSTOM_STOCK_INDEX)) {
            lance_combat_enter(&combat, LANCE_STOCK_ACTION);
            stock_pose = 0;
            stock_cursor = 0;
        } else if (native_entry && fl_playback_supported(game)) {
            ((FlNativeChange)(game+0x2831e0))(player,guard ? 0x20 : 1,0,0);
        }
        STYLE_TRACE("[Frontier Lance] special bars=%u native=%u",
            (unsigned)combat.stock.bars,(unsigned)native_entry);
        return 0;
    }
    /* Both runs ignore B. Continue updating motion, stamina and the legal
     * run attacks even on this poll. Never queue a step for the stop. */
    if (in_hunt && fl_custom_active(player, FL_RUN_INDEX) &&
        (requests & (1u << LANCE_MIDDLE)) && start_attack(player, FRONTIER_RUN_THRUST)) {
        return 0;
    }
    if (in_hunt && fl_custom_active(player, FL_RUN_INDEX) &&
        (requests & (1u << LANCE_HIGH)) && start_attack(player, FRONTIER_JUMP_THRUST)) {
        return 0;
    }
    if (dash_guard_ready && in_hunt && fl_custom_active(player, FL_RUN_INDEX) &&
        (controls.pressed & GU_LANCE_BUTTON_R) && start_attack(player, FRONTIER_DASH_SHIELD)) {
        return 0;
    }
    const int run = update_drawn_run(player, inputs, in_hunt, drawn, run_request);
    if (run >= 0) {
        return run;
    }
    if (in_hunt && try_draw_followup(player, requests)) {
        return 0;
    }
    if (charge_guard_ready && in_hunt && old_group == 0x20 && old_sub <= 2 && guard &&
        controls.can_evade && (controls.pressed & GU_LANCE_BUTTON_X) &&
        start_attack(player, FRONTIER_CHARGE)) {
        return 0;
    }
    if (stamina_supported && in_hunt &&
        ((release_posture && (requests & (1u << LANCE_BRACE))) || counter_entry) &&
        start_attack(player, controls.direction ? 26 : (old_group == 0x20 || counter_entry) ? 24 : 25)) {
        return 0;
    }
    if (in_hunt && drawn && release_posture &&
        (requests & (1u << LANCE_EVADE_THRUST)) && start_attack(player, FRONTIER_EVADE_THRUST)) {
        return 0;
    }
    if (in_hunt && drawn && neutral && !guard) {
        if (old_group == 1 && (requests & (1u << LANCE_STEP)) && start_step(player, BACK_INDEX, 1)) {
            return 0;
        }
        if (buffered && start_attack(player, buffered == pair ? 17 :
                                    buffered == GU_LANCE_BUTTON_X ? 0 : 1)) {
            STYLE_TRACE("[Frontier Lance] recovery thrust buttons=%x", (unsigned)buffered);
            return 0;
        }
        const bool middle = (requests & (1u << LANCE_MIDDLE)) != 0;
        const bool high = (requests & (1u << LANCE_HIGH)) != 0;
        const bool ceiling = (requests & (1u << LANCE_CEILING)) != 0;
        if ((middle || high || ceiling) && start_attack(player, ceiling ? 17 : middle ? 0 : 1)) {
            return 0;
        }
    }
    const bool moving_sheathed = fl_sheathed_gait(player, old_group, old_sub);
    const bool draw_from_ground = (old_group==1 && old_sub==0) || moving_sheathed;
    /* R is sprint while sheathed. Do not steal a stationary guard draw,
     * the three-button chord, or the guard advance with weapon drawn. */
    const bool sprint_draw = moving_sheathed && controls.direction &&
        !(held & (GU_LANCE_BUTTON_A | GU_LANCE_BUTTON_B | GU_BUTTON_SPECIAL));
    if (in_hunt && draw_from_ground && !drawn && !guard &&
        (requests & (1u << LANCE_DRAW_HIGH)) && fl_custom_start(player, game, FL_DRAW_HIGH_INDEX)) {
        STYLE_TRACE("[Frontier Lance] commit 0001/0000 -> 0010/8011 action=47");
        return 0;
    }
    const int entry = in_hunt && draw_from_ground && !drawn &&
        (requests & (1u << LANCE_MIDDLE)) && (!guard || sprint_draw);
    const uint8_t phase_before = playback.phase;
    const uint16_t updates_before = playback.updates;
    const int result = fl_playback_update_ex(
        &playback, player, game, entry ? FL_NATIVE_REQUEST_ENTRY : FL_NATIVE_NO_REQUEST,
        in_hunt ? configure_draw_motion : 0);
    const uint16_t new_group = fl_native_half(player, 0x2506);
    const uint16_t new_sub = fl_native_half(player, 0x250a);
    if (result >= 0 && (old_group != new_group || old_sub != new_sub)) {
        STYLE_TRACE("[Frontier Lance] commit %04x/%04x -> %04x/%04x",
                  (unsigned)old_group, (unsigned)old_sub, (unsigned)new_group, (unsigned)new_sub);
    }
    if (phase_before != playback.phase) {
        if (playback.phase && in_hunt) {
            const uint8_t action = fl_custom_active(player, FL_DRAW_HIGH_INDEX) ?
                                   FRONTIER_DRAW_HIGH : FRONTIER_DRAW_MIDDLE;
            if (playback.phase == 1) {
                lance_combat_enter(&combat, action);
            }
            const uint8_t phase = playback.phase - 1;
            draw_thrust_cursor = lance_transition_start_cursor(action, phase);
            const LanceCombatEffects effects = {.event = publish_attack};
            const LanceCombatFrame start = {
                .phase = phase, .cursor = (uint16_t)draw_thrust_cursor, .motion_ready = true,
                .eligible_edges = UINT16_MAX,
            };
            lance_combat_step(&combat, start, &effects, player);
        } else if (!playback.phase && (combat.timeline.action == FRONTIER_DRAW_MIDDLE ||
                                      combat.timeline.action == FRONTIER_DRAW_HIGH)) {
            lance_combat_enter(&combat, LANCE_NO_ACTION);
        }
        STYLE_TRACE("[Frontier Lance] playback phase %u -> %u after %u updates, timeout=%u",
                  (unsigned)phase_before, (unsigned)playback.phase, (unsigned)updates_before,
                  (unsigned)playback.timed_out);
    }
    return result;
}

static void cleanup(void *player, uint32_t reason)
{
    if (reason == RETIRED) {
        // Only compare keys: a retired hunter is not safe to read or update.
        fl_playback_clear(&playback, player);
        if (player == stock_owner) {
            stock_owner = 0;
            lance_combat_reset(&combat);
            shield_reset();
            lance_guard_point_window(0, 30);
            lance_guard_charge_window(0, CHARGE_FOLLOWUP);
            lance_hud_snapshot(0, false, 0, 0, 0);
        }
        return;
    }
    if (player == stock_owner && !fl_custom_active(player, SHIELD_INDEX))
        shield_interrupt(player);
    fl_playback_clear(&playback, player);
    if (!fl_custom_active(player, DASH_SHIELD_INDEX)) {
        lance_guard_point_window(player, 30);
    }
    if (!fl_custom_active(player, CHARGE_INDEX)) {
        lance_guard_charge_window(player, CHARGE_FOLLOWUP);
    }
    if (player == stock_owner && combat.timeline.action == LANCE_STOCK_ACTION &&
        !fl_custom_active(player, FL_CUSTOM_STOCK_INDEX)) {
        lance_combat_enter(&combat, LANCE_NO_ACTION);
    }
}

static bool prepare(uintptr_t base)
{
    game = base;
    if (!fl_playback_supported(game)) return false;
    const uint32_t *lookup = (const uint32_t *)(game + GAME_DTI_LOOKUP);
    const uint32_t *hash = (const uint32_t *)(game + GAME_DTI_HASH);
    if (lookup[0] != 0xe1a01000 || lookup[1] != 0xe59f0030 ||
        hash[0] != 0xe5d02000 || hash[1] != 0xe3520000) return false;
    return lance_stock_bind(game) && lance_guard_events_init(game) &&
        lance_run_stamina_bind(game, 0x8000u + FL_RUN_INDEX, 0x8000u + DASH_SHIELD_INDEX, 0x8000u + BRACE_INDEX) &&
        lance_guard_point_init(game, 0x8000u + DASH_SHIELD_INDEX) && lance_guard_charge_init(game, 0x8000u + CHARGE_INDEX);
}

static void activate(void)
{
    fl_remote_main = game;
    fl_remote_rows = remote_motions;
    lance_stock_activate();
    lance_guard_events_activate();
    lance_run_stamina_activate();
    stock_ready = dash_guard_ready = charge_guard_ready = stamina_supported = true;
}

static void lance_frame(void);
const RelinkStyle LANCE = {
    NATIVE_LANCE, 0x434e4c46,
    FL_NATIVE_ACTION_MASK | FL_CUSTOM_STOCK_MASK | FL_RUN_MASK | FINISH_MASK | THRUST_MASK |
          DASH_SHIELD_MASK | EVADE_THRUST_MASK | FL_JUMP_MASK | BRACE_MASK | CHARGE_MASK |
          (1u << S4_STOP_INDEX) |
          (1u << FL_DRAW_HIGH_INDEX) | STEP_MASK | (1u << FL_ROLL_INDEX) | (1u << SHIELD_INDEX),
    style_description, update, cleanup, fl_action_map,
    prepare, activate, lance_frame, lance_draw
};

static void lance_frame(void)
{
    lance_stock_poll();
    void *const local = current_local_hunter();
    const bool selected = active_quest() && lance_style_local_player(local) && relink_lance_selected(local);
    /* Combat eligibility still requires positive HP. Keep empty HUD sockets
     * through the same local hunter's cart animation, never across quests. */
    static const void *hud_hunter;
    static const uint8_t *hud_quest;
    static uint32_t hud_id;
    static unsigned hud_limit;
    const bool live = update_stock_owner(selected ? local : 0);
    const bool wet = selected && water_owns_lance(local);
    water_transition(live ? local : 0,wet);
    if (live) {
        hud_hunter=local;
        hud_quest=stock_quest;
        hud_id=stock_quest_id;
        hud_limit=dash_guard_ready ? shield.limit : 0;
    } else {
        const uint8_t *quest=active_quest();
        const uint8_t *record=quest ? *(const uint8_t *const *)(quest+QUEST_RECORD) : 0;
        const bool same=record && quest==hud_quest && hud_id==read_word(record,QUEST_RECORD_ID) &&
                        local && local==hud_hunter;
        if (!same || ((int16_t)fl_native_half(local,PLAYER_HP)>0 &&
                     fl_native_half(local,0x2506)!=0x100 && fl_native_half(local,0x2506)!=0x200))
            hud_hunter=0;
    }
    /* The water intro leaves a stationary actor at motion 1, cursor 0.
     * Hide only the overlay. This is not evidence of submersion. */
    const bool intro = live && fl_native_half(local,0x4b4)==1 &&
        fl_native_half(local,0x2506)==1 && fl_native_half(local,0x250a)==0 &&
        fl_custom_frame_value(local,0x500)==0 && water_quest();
    const bool visible=!wet && !intro && (live || hud_hunter);
    const LanceAreaGuard *g = &shield.gauge;
    lance_hud_snapshot(&combat.stock,visible,hud_limit,
                       g->active ? g->blocks_left : hud_limit,
                       g->active ? LANCE_AREA_GUARD_READY : g->charge);
}
