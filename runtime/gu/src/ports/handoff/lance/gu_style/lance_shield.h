#ifndef FRONTIER_LANCE_SHIELD_H
#define FRONTIER_LANCE_SHIELD_H
#include "../lance_area_guard.h"
#include "../s4_runtime/fx/guard_dispatch.h"
#include "../s4_runtime/fx/layers.h"

/* The registered InPlaceGuardV1 selector applies only to this hunter.
 * This adapter never advertises a protection radius or touches a peer. */
enum { SHIELD_INDEX = 26, GU_BUTTON_Y = 0x10 };
typedef struct {
    LanceAreaGuard gauge;
    S4GuardFx fx;

    bool exiting, impact_pending, recoil;
    float release_age;
    float arm, age, remainder;
    bool strong;
    uint8_t limit;
    LanceAreaRecovery rate;
} LocalShield;
static LocalShield shield;
static S4Pool local_pool;
#include "../s4_runtime/fx/native4001.h"
/* Retire previous phases without touching active engine objects. The last
 * short segment dies on its own. Keep accounting through CPU expiry. */
static void s4_stop_stages(unsigned mask)
{
    for (unsigned i=0;i<96;++i) {
        S4Instance *a=&local_pool.slots[i];
        if (a->row && (mask & (1u<<a->row->event))) a->sent=255;
    }
}
static uint8_t s4_pool_area;
static float s4_charge_time;
static unsigned s4_next_pulse;
static void s4_clear_pool(void)
{
    for (unsigned i=0;i<96;++i) local_pool.slots[i].row=0;
    local_pool.queued=local_pool.started=local_pool.expired=local_pool.dropped=0;
}
/* Additional source group 4001 entries. Lifetime and delay use the same
 * units as 7..12. Never use the shield's clock for an attack emission. */
static void s4_attack_fx(void *player,unsigned event,unsigned cursor,float late)
{
    static const S4GuardLayer layers[]={
#include "extra_layers.inc"
    };
    static const uint8_t first[]={0,6,9,19,25,35,44,49};
    _Static_assert(sizeof(layers)/sizeof(layers[0])==49,"4001 source row drift");
    if (!player || player!=stock_owner || event>=7) return;
    if (event==1 || event==5) s4_stop_stages(0x1d);
    for (unsigned i=first[event];i<first[event+1];++i)
        s4_add(&local_pool,layers+i,late);
    s4_render_pool(player);
    STYLE_TRACE("[S4] trigger group=4001 event=%u cursor=%u layers=%u",event,cursor,
              (unsigned)(first[event+1]-first[event]));
}
static void on_fx(void *player,unsigned event,unsigned cursor,const S4GuardLayer *rows,unsigned count)
{
    if (player!=stock_owner || !rows || !count) return;
    if (event==11 || event==12) s4_stop_stages(0x780);
    if (event>=8 && event<=10) s4_stop_stages(0x700u & ~(1u<<event));
    for (unsigned i=0;i<count;++i)
        s4_add(&local_pool,rows+i,shield.fx.age-(float)cursor);
    s4_render_pool(player);
    STYLE_TRACE("[S4] trigger group=4001 event=%u cursor=%u layers=%u",event,cursor,count);
}

static void shield_reset(void)
{
    lance_guard_shield_window(0, false);
    s4_clear_pool();
    shield = (LocalShield){.gauge.charge = LANCE_AREA_GUARD_READY, .limit = 2};
}

static void shield_skills(void *player)
{
    typedef int (*Active)(void *, unsigned);
    const uint8_t *equip = *(const uint8_t *const *)((const uint8_t *)player+0x13c4);
    if (!equip || !read_word(equip, 0x18c))
        return;
    const Active has = (Active)(game+0x2864c4);
    shield.limit = has(player,168) || has(player,279) || has(player,297) ? 6 :
                   has(player,169) ? 4 : 2;
    /* GU's active Focus is a single +25% rate. The closest documented
     * Frontier entry is 47/37. Never infer an active skill from points. */
    shield.rate = has(player,152) || has(player,266) || has(player,284) || has(player,293)
        ? LANCE_GUARD_RECOVERY_FOCUS_2 : has(player,153) ? LANCE_GUARD_RECOVERY_SLOW
                                                        : LANCE_GUARD_RECOVERY_NORMAL;
}

static void shield_block(void *player)
{
    if (fl_custom_active(player, SHIELD_INDEX) && lance_area_guard_accept(&shield.gauge)) {
        s4_guard_block(&shield.fx);
        shield.impact_pending=true;
        STYLE_TRACE("[Frontier Lance] shield accepted left=%u", (unsigned)shield.gauge.blocks_left);
        if (!shield.gauge.blocks_left)
            lance_guard_shield_window(player, false);
    }
}

static void shield_end(void *player)
{
    s4_guard_end(&shield.fx,shield.gauge.blocks_left,player,on_fx);
    lance_guard_shield_window(player, false);
    if (!shield.gauge.active && shield.limit) {
        shield.arm = shield.age = shield.remainder = 0;
        STYLE_TRACE("[Frontier Lance] shield charging");
    }
}

static void shield_interrupt(void *player)
{
    shield.exiting=shield.impact_pending=shield.recoil=false;
    if (shield.strong) {
        shield.strong = false;
        shield.arm = 0;
        shield.gauge.arm_polls = 0;
        lance_guard_shield_window(player, false);
    }
    if (shield.gauge.active) {
        shield.gauge.active = false;
        shield_end(player);
    }
}

static void shield_recover(float delta)
{
    LanceAreaGuard *g = &shield.gauge;
    if (g->active || g->charge >= LANCE_AREA_GUARD_READY)
        return;
    const unsigned old = g->charge;
    shield.remainder += delta;
    /* GU logical time uses 60 units per second. Preserve fractional time
     * across updates. Never count render calls or use a wall-clock timer. */
    const unsigned ticks = (unsigned)(shield.remainder * 0.5f);
    shield.remainder -= (float)(ticks * 2);
    lance_area_guard_recover(g,shield.rate,ticks);
    static const unsigned marks[] = {25000,50000,75000,95000};
    for (unsigned i=0; i<4; ++i)
        if (old < marks[i] && g->charge >= marks[i])
            STYLE_TRACE("[Frontier Lance] shield progress=%u", marks[i]);
    if (g->charge == LANCE_AREA_GUARD_READY)
        STYLE_TRACE("[Frontier Lance] shield ready");
}

static bool shield_update(void *player, bool hunt, unsigned group, unsigned sub,
                          const LanceControls *controls)
{
    const bool in_slot = fl_custom_active(player, SHIELD_INDEX);
    if (!hunt || !dash_guard_ready || !stamina_supported) {
        shield_interrupt(player);
        if (local_pool.queued) s4_clear_pool();
        if (in_slot) fl_custom_finish(player, game);
        return in_slot;
    }
    LanceAreaGuard *g = &shield.gauge;
    const float dt = fl_custom_frame_value(player,PLAYER_FRAME_DELTA);
    const float delta = dt > 0 && dt <= 8 ? dt : 0;
    const unsigned chord = GU_LANCE_BUTTON_R | GU_BUTTON_Y;
    const bool guard = (controls->held & GU_LANCE_BUTTON_R) != 0;
    const bool held = (controls->held & chord) == chord;
    const bool other = (controls->held & (GU_LANCE_BUTTON_A|GU_LANCE_BUTTON_B|
                                         GU_LANCE_BUTTON_X|GU_BUTTON_MINUS|GU_BUTTON_SPECIAL)) != 0;
    const uint8_t area=((const uint8_t *)player)[0x1054];
    if (area!=s4_pool_area) {
        s4_pool_area=area;
        if (local_pool.queued) s4_clear_pool();
    }
    if (local_pool.queued && (!(((const uint8_t *)player)[0x2749]&1) || group==0x40)) {
        s4_clear_pool();
    }
    if (s4_expire(&local_pool,delta)) {
        STYLE_TRACE("[S4] CPU layers queued=%u started=%u expired=%u dropped=%u",
                  local_pool.queued,local_pool.started,local_pool.expired,local_pool.dropped);
        s4_clear_pool();
    }
    if (delta>0) s4_render_pool(player);
    if (in_slot && shield.exiting) {
        shield_recover(delta);
        shield.release_age+=delta;
        if (fl_custom_cursor(player).done || shield.release_age>=185) {
            shield.exiting=false;
            fl_custom_finish(player,game);
        }
        return true;
    }
    if (in_slot && g->active) {
        shield.age += delta;
        s4_guard_update(&shield.fx,delta,g->blocks_left,player,on_fx);
        if (shield.impact_pending) {
            shield.impact_pending=false;
            const FlMotionRequest hit={.motion=S4_MOT_1434,.blend=0};
            shield.recoil=fl_custom_submit(player,game,&hit)!=0;
            if (shield.recoil) return true;
        }
        if (shield.recoil) {
            if (!fl_custom_cursor(player).done) return true;
            shield.recoil=false;
            if (g->blocks_left && held && controls->can_evade) {
                const FlMotionRequest resume={.motion=S4_MOT_1431,.start=120,.blend=2};
                fl_custom_submit(player,game,&resume);
            }
        }
        if (lance_area_guard_exit(g, shield.age >= 120 ? 120 : (uint16_t)shield.age,
                                  held,controls->can_evade) != LANCE_AREA_HOLD) {
            shield_end(player);
            const FlMotionRequest close={.motion=g->blocked ? S4_MOT_1433 : S4_MOT_1432,.blend=2};
            shield.exiting=fl_custom_submit(player,game,&close)!=0;
            shield.release_age=0;
            if (shield.exiting) return true;
            fl_custom_finish(player,game);
        }
        return true;
    }
    if (!in_slot) shield_interrupt(player);
    shield_recover(delta);
    if (!in_slot) {
        if (group != 0x20 || sub > 1 || !held || other || !controls->can_evade ||
            !(controls->pressed & GU_BUTTON_Y) || !fl_custom_start(player, game, SHIELD_INDEX))
            return false;
        const FlMotionRequest row = {.motion=STOCK_POSE_HOLD,.blend=4};
        if (!fl_custom_submit(player,game,&row) || !fl_custom_active(player,SHIELD_INDEX)) {
            if (fl_custom_active(player,SHIELD_INDEX)) fl_custom_finish(player,game);
            return true;
        }
        shield.strong = true;
        lance_guard_strong_window(player);
        STYLE_TRACE("[Frontier Lance] strong guard entered");
    }
    if (!shield.strong || !guard || other || fl_custom_frame_value(player,PLAYER_STAMINA)<=0) {
        if (shield.strong && !guard && !other) {
            shield_interrupt(player);
            const FlMotionRequest release={.motion=S4_MOT_1423,.blend=1};
            shield.exiting=fl_custom_submit(player,game,&release)!=0;
            shield.release_age=0;
            if (shield.exiting) return true;
        }
        shield_interrupt(player);
        fl_custom_finish(player,game);
        return true;
    }
    if (delta<=0) return true;
    lance_run_stamina_drain(player,-delta);
    if (!held || !controls->can_evade || g->charge != LANCE_AREA_GUARD_READY) {
        shield.arm = 0;
        g->arm_polls = 0;
        return true;
    }
    shield.arm += delta;
    if (!lance_area_guard_arm(g,true,shield.arm >= 30)) return true;
    shield_skills(player);
    const FlMotionRequest expand={.motion=S4_MOT_1431,.blend=2,.start=30};
    if (!fl_custom_submit(player,game,&expand) || !fl_custom_active(player,SHIELD_INDEX))
        return true;
    if (!lance_area_guard_enter(g,(shield.limit-2u)/2u)) return true;
    shield.strong = false;
    shield.age = shield.arm = 0;
    s4_guard_begin(&shield.fx);
    shield.fx.age=30;
    shield.age=30;
    lance_guard_shield_window(player,true);
    STYLE_TRACE("[Frontier Lance] shield start limit=%u", (unsigned)shield.limit);
    return true;
}
#endif
