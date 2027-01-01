// SPDX-License-Identifier: MulanPSL-2.0
// B4-min handshake depart gate (Slice 2c): non-blocking two-phase gate on multiplayer quest departure.
//
// Primary host path hooks FN_START (0x5bf934, called from 0x9868b8 when the host confirms "Depart on Quest? Yes" at
// the hub stairs, BEFORE any hub start packet, NET_MEMBER=3 transition, HUD hide, or movement lock). Returning 0
// jumps cleanly to 0x986a14 (the game's own "No" cancel path), keeping the HUD, movement, and hub state 100% intact
// while QUERY/ANSWER is in flight or when BLOCKed. On OK/DEGRADE, the next town tick in FN_SEL_UPDATE (0x5b7b94)
// resumes FN_START and sets FLAG_DEPART seamlessly on the game thread.
//
// Secondary fallback hooks FN_TOWN_DEPART (0x8c02a4) for paths that bypass FN_START (such as Native LateJoin guests),
// skipping re-query when FN_START already approved the quest and running the game's L_8bd330 HUD/input restore on
// BLOCK. Offline / solo (0 connected peers) and in-quest calls (latejoin.c letting latecomers in) pass straight
// through with zero packets and zero delay.
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "../hle.h"
#include "../mod_handshake_host.h"
#include "../net/net.h"
#include "../overlay_notice.h"

#define FN_SEL_UPDATE     0x5b7b94u  // sQuestSelector::update(sel) (runs every town frame on game thread)
#define FN_BOARD_ENTRY    0x5bd8c0u  // (hall, row) -> Quest Board entry ptr or 0 (read-only)
#define FN_START          0x5bf934u  // host depart confirm: returns 1 to start quest, 0 to cancel cleanly (0x986a14)
#define FN_TOWN_DEPART    0x8c02a4u  // town/lobby area depart method (called from 0x8bd0fc mode 1)
#define FN_BOARD_JOIN     0x980808u  // Quest Board join poll (this, req): 0 pending, 1 joined, 3 failed/cancelled

#define G_SELECTOR        0x1a8ae38u // sQuestSelector *
#define G_SQUEST_PP       0x1a38d28u // sQuest **
#define G_AREA            0x1a979f0u // town area object * (same as autojoin.c)
#define G_MAIN            0x1a99458u // town input/depart lock owner * (L_8bd330)

#define SEL_REQUEST       0x1e0u     // u32: 4 = depart request for one update, 3 = cancel depart
#define SEL_FLAGS         0xd65u     // u8: bit 0 ordered, bit 2 ready, bit 3 depart
#define SEL_ORDERED       0xd68u     // u32: ordered quest id
#define SQ_ACTIVE         0xd0u      // sQuest +0xd0: nonzero while inside a quest
#define AREA_MODE         0x1e0u     // town area UI/input mode (8 = depart lock, 1 = normal walking)
#define AREA_NEXT         0x1e4u     // pending town area mode when AREA_MODE == 2
#define AREA_READY        0x384u     // u8: nonzero when area accepts mode changes (f_70adfc)
#define MAIN_DEPLOCK      0x199u     // u8: 1 while depart transition locks input (cleared in L_8bd330)
#define JOIN_REQ_STATE    0x1u       // i8: 0 initial (pre-f_5bf558), 1 waiting reply, 2 post-join
#define JOIN_REQ_ROW      0x5u       // i8: Quest Board row 0..3
#define JOIN_REQ_RECORD   0x14u      // u32: expected record id at entry+0x00
#define BOARD_ENTRY_QUEST 0x14u      // u32: quest id inside Quest Board entry
#define BOARD_ENTRY_SLOT  0x2828u    // u32: poster slot 0..3 inside Quest Board entry

#define FLAG_READY        0x04u
#define FLAG_DEPART       0x08u

typedef struct {
    uint32_t sel, quest_id;
    char room[33];
    int count;
    uint32_t ips[RMHS_MAX_PEERS];
} DepartContext;

typedef struct {
    uint32_t sel, req, record_id, quest_id, poster_slot, target_ip;
    int row;
    char room[33];
    int count;
    uint32_t ips[RMHS_MAX_PEERS];
} JoinContext;

static bool selector_hooked, fallback_hooked;
static struct {
    bool pending;
    bool from_start;
    bool resume_start;
    bool approved_start;
    bool approved_depart;
    uint32_t request_id;
    DepartContext ctx;
    // Independent of from_start: a town departure may arrive while FN_START is waiting.
    bool parked;
    uint32_t area, main_obj;
} g_dep;

static struct {
    bool pending;
    uint32_t request_id;
    JoinContext ctx;
} g_join;

static bool sane_ptr(uint32_t a) {
    return a >= 0x08000000u && a < 0xe0000000u && (a & 3u) == 0;
}

static bool in_quest(void) {
    uint32_t pp = LD32(G_SQUEST_PP);
    uint32_t q = sane_ptr(pp) ? LD32(pp) : 0;
    return sane_ptr(q) && LD32(q + SQ_ACTIVE) != 0;
}

static uint32_t call2(Cpu *c, uint32_t fn, uint32_t a0, uint32_t a1) {
    uint32_t saved[16];
    memcpy(saved, c->r, sizeof saved);
    c->r[13] = (c->r[13] - 32u) & ~7u;
    for (int i = 0; i < 8; i++) ST32(c->r[13] + 4u * (uint32_t)i, 0);
    c->r[0] = a0;
    c->r[1] = a1;
    c->r[2] = 0;
    c->r[3] = 0;
    guest_call(c, fn);
    uint32_t r = c->r[0];
    memcpy(c->r, saved, sizeof saved);
    return r;
}

static uint32_t call1(Cpu *c, uint32_t fn, uint32_t a0) {
    return call2(c, fn, a0, 0);
}

/* Restore town HUD and player movement if a depart was cancelled after 0x8c02a4 (mirrors L_8bd330 without leaving hub). */
static void depart_cancel_restore(uint32_t sel, uint32_t area, uint32_t main_obj, bool restarting) {
    if (sane_ptr(sel)) {
        // A fresh confirmation owns the request slot. Do not inject the old attempt's cancel into it.
        if (!restarting) ST32(sel + SEL_REQUEST, 3u);
        ST8(sel + SEL_FLAGS, (uint8_t)(LD8(sel + SEL_FLAGS) & ~(FLAG_DEPART | FLAG_READY)));
    }
    if (sane_ptr(area) && area == LD32(G_AREA)) {
        if (LD32(area + AREA_MODE) == 2u) {
            ST32(area + AREA_MODE, LD32(area + AREA_NEXT));
            ST32(area + AREA_NEXT, 0x20u);
        }
        if (LD8(area + AREA_READY) != 0) {
            ST32(area + AREA_MODE, 2u);
            ST32(area + AREA_NEXT, 1u);
        }
    }
    if (sane_ptr(main_obj) && main_obj == LD32(G_MAIN)) ST8(main_obj + MAIN_DEPLOCK, 0);
}

static void depart_reset(void) {
    // The host gate is shared with mid-join. Only discard our local continuation.
    memset(&g_dep, 0, sizeof g_dep);
}

static bool parked_objects_current(void) {
    return !g_dep.parked || (LD32(G_AREA) == g_dep.area && LD32(G_MAIN) == g_dep.main_obj);
}

static void depart_release(bool restarting) {
    if (g_dep.parked && !in_quest()) {
        // A cancelled order may already be zero. Never edit the selector of a different order.
        uint32_t sel = LD32(G_SELECTOR);
        if (sel != g_dep.ctx.sel) sel = 0;
        if (sel) {
            uint32_t ordered = LD32(sel + SEL_ORDERED);
            if (ordered && ordered != g_dep.ctx.quest_id) sel = 0;
        }
        depart_cancel_restore(sel, g_dep.area, g_dep.main_obj, restarting);
    }
    depart_reset();
}

static void depart_abort(void) {
    depart_release(false);
}

static bool depart_cancelled(uint32_t sel) {
    return sane_ptr(sel) && LD32(sel + SEL_REQUEST) == 3u;
}

static bool depart_context(uint32_t sel, DepartContext *ctx) {
    int count, max;
    if (!sane_ptr(sel) || !ldn_net_up()) return false;
    ctx->sel = sel;
    ctx->quest_id = LD32(sel + SEL_ORDERED);
    if (!ctx->quest_id) return false;
    ctx->count = ldn_players(ctx->ips, NULL, RMHS_MAX_PEERS);
    if (ctx->count <= 0 || !ldn_party(&count, &max, ctx->room, sizeof ctx->room)) return false;
    // A slot reorder alone does not change the set of participants.
    for (int i = 1; i < ctx->count; i++) {
        uint32_t ip = ctx->ips[i];
        int j = i;
        while (j && ctx->ips[j - 1] > ip) {
            ctx->ips[j] = ctx->ips[j - 1];
            j--;
        }
        ctx->ips[j] = ip;
    }
    return true;
}

static bool depart_matches(const DepartContext *ctx) {
    return parked_objects_current() && g_dep.ctx.sel == ctx->sel && g_dep.ctx.quest_id == ctx->quest_id &&
           g_dep.ctx.count == ctx->count && !strcmp(g_dep.ctx.room, ctx->room) &&
           !memcmp(g_dep.ctx.ips, ctx->ips, sizeof(uint32_t) * ctx->count);
}

static void depart_wait(uint32_t sel) {
    if (!g_dep.parked) {
        g_dep.parked = true;
        g_dep.area = LD32(G_AREA);
        g_dep.main_obj = LD32(G_MAIN);
    }
    ST8(sel + SEL_FLAGS, (uint8_t)(LD8(sel + SEL_FLAGS) & ~FLAG_DEPART));
    ST32(sel + SEL_REQUEST, 0);
}

static bool depart_allowed(const RmHsGateResult *gr) {
    const char *msg = gr->detail[0] ? gr->detail : gr->summary;
    if (gr->verdict == RMHS_BLOCK) {
        overlay_notice_for("Quest Blocked (Mod Handshake)", msg, 7000);
        return false;
    }
    if (gr->verdict == RMHS_DEGRADE) overlay_notice_for("Mod Handshake Warning", msg, 5000);
    return true;
}

// Both entry points replace the previous attempt BEFORE begin, including error and immediate-result paths.
static void depart_begin(Cpu *c, const DepartContext *ctx, bool start) {
    RmHsTaskInfo task = {.quest_id = ctx->quest_id};
    RmHsGateResult gr;
    uint32_t fn = start ? FN_START : FN_TOWN_DEPART;
    // A new fallback takes over the current lock. A new start must first release a parked fallback.
    if (start) depart_release(true);
    else depart_reset();
    if (handshake_gate_begin(RMHS_MODE_DEPART, &task, 0) != RMHS_ERR_OK) {
        fnhook_call_original(c, fn);
        return;
    }

    int st = handshake_gate_poll(&gr);
    if (st == RMHS_GATE_PENDING) {
        g_dep.ctx = *ctx;
        g_dep.request_id = gr.request_id;
        g_dep.pending = true;
        g_dep.from_start = start;
        if (start) c->r[0] = 0;
        else depart_wait(ctx->sel);
        return;
    }
    if (st == RMHS_GATE_DONE) {
        if (!depart_allowed(&gr)) {
            if (start) c->r[0] = 0;
            else depart_cancel_restore(ctx->sel, LD32(G_AREA), LD32(G_MAIN), false);
            return;
        }
        if (start && fallback_hooked) {
            g_dep.ctx = *ctx;
            g_dep.approved_depart = true;
        }
    }
    fnhook_call_original(c, fn);
    if (start && c->r[0] != 1u) depart_reset();
}

static void town_start_gate(Cpu *c) {
    uint32_t sel = sane_ptr(c->r[0]) ? c->r[0] : LD32(G_SELECTOR);
    DepartContext ctx = {0};
    if (!selector_hooked) {
        // No selector tick can resume a cancelled start. Leave the fallback in charge.
        fnhook_call_original(c, FN_START);
        return;
    }
    bool online = !in_quest() && depart_context(sel, &ctx);
    if (online && depart_cancelled(sel)) {
        depart_abort();
        c->r[0] = 0;
        return;
    }
    if (!online) {
        bool resuming = g_dep.approved_start;
        depart_abort();
        if (resuming) c->r[0] = 0;
        else fnhook_call_original(c, FN_START);
        return;
    }
    if (g_dep.approved_start) {
        g_dep.approved_start = false;
        if (!depart_matches(&ctx)) {
            depart_abort();
            c->r[0] = 0;
            return;
        }
        g_dep.approved_depart = true;
        fnhook_call_original(c, FN_START);
        return;
    }
    if ((g_dep.pending || g_dep.resume_start) && depart_matches(&ctx)) {
        c->r[0] = 0;
        return;
    }
    depart_begin(c, &ctx, true);
}

static void town_selector_tick(Cpu *c) {
    if (g_dep.resume_start) {
        uint32_t sel = c->r[0];
        DepartContext ctx = {0};
        g_dep.resume_start = false;
        if (!in_quest() && sel == LD32(G_SELECTOR) && depart_context(sel, &ctx) &&
            depart_matches(&ctx) && !depart_cancelled(sel)) {
            // This permission exists only for the synchronous guest_call, even if FN_ENTER is bypassed.
            g_dep.approved_start = true;
            uint32_t result = call1(c, FN_START, sel);
            g_dep.approved_start = false;
            if (result == 1u && g_dep.approved_depart) {
                ST8(sel + SEL_FLAGS, (uint8_t)(LD8(sel + SEL_FLAGS) | FLAG_READY | FLAG_DEPART));
                if (!fallback_hooked) depart_reset();
            } else {
                depart_abort();
            }
        } else {
            depart_abort();
        }
    }
    fnhook_call_original(c, FN_SEL_UPDATE);
}

static void town_depart_gate(Cpu *c) {
    uint32_t sel = LD32(G_SELECTOR);
    DepartContext ctx = {0};
    // The town hook can run before the input tick. Never consume an approval or park over a cancel.
    bool online = depart_context(sel, &ctx);
    if ((online || g_dep.ctx.sel == sel) && depart_cancelled(sel)) {
        depart_abort();
        return;
    }
    if (g_dep.parked && (!online || !parked_objects_current() || sel != g_dep.ctx.sel)) {
        depart_abort();
        return;
    }
    if (!online || (g_dep.approved_depart && depart_matches(&ctx))) {
        depart_reset();
        fnhook_call_original(c, FN_TOWN_DEPART);
        return;
    }
    if ((g_dep.pending || g_dep.resume_start) && depart_matches(&ctx)) {
        depart_wait(sel);
        return;
    }
    depart_begin(c, &ctx, false);
}

static void join_reset(void) {
    memset(&g_join, 0, sizeof g_join);
}

static void sort_ips(uint32_t *ips, int count) {
    for (int i = 1; i < count; i++) {
        uint32_t ip = ips[i];
        int j = i;
        while (j && ips[j - 1] > ip) {
            ips[j] = ips[j - 1];
            j--;
        }
        ips[j] = ip;
    }
}

static bool join_context(Cpu *c, uint32_t req, JoinContext *ctx) {
    int count, max;
    if (!sane_ptr(req) || !ldn_net_up() || in_quest()) return false;
    if ((int8_t)LD8(req + JOIN_REQ_STATE) != 0) return false;
    int row = (int8_t)LD8(req + JOIN_REQ_ROW);
    uint32_t sel = LD32(G_SELECTOR);
    if (row < 0 || row > 3 || !sane_ptr(sel)) return false;
    uint32_t expected_rec = LD32(req + JOIN_REQ_RECORD);
    uint32_t entry = call2(c, FN_BOARD_ENTRY, sel, (uint32_t)(uint16_t)row);
    if (!sane_ptr(entry) || LD32(entry) != expected_rec) return false;
    uint32_t quest_id = LD32(entry + BOARD_ENTRY_QUEST);
    if (!quest_id) return false;
    ctx->count = ldn_players(ctx->ips, NULL, RMHS_MAX_PEERS);
    if (ctx->count <= 0 || !ldn_party(&count, &max, ctx->room, sizeof ctx->room)) return false;
    sort_ips(ctx->ips, ctx->count);
    ctx->sel = sel;
    ctx->req = req;
    ctx->row = row;
    ctx->record_id = expected_rec;
    ctx->quest_id = quest_id;
    ctx->poster_slot = LD32(entry + BOARD_ENTRY_SLOT);
    ctx->target_ip = ctx->poster_slot < 4u ? ldn_slot_ip((int)ctx->poster_slot) : 0u;
    return true;
}

static bool join_matches(const JoinContext *ctx) {
    return g_join.ctx.sel == ctx->sel && g_join.ctx.req == ctx->req && g_join.ctx.row == ctx->row &&
           g_join.ctx.record_id == ctx->record_id && g_join.ctx.quest_id == ctx->quest_id &&
           g_join.ctx.poster_slot == ctx->poster_slot && g_join.ctx.target_ip == ctx->target_ip &&
           g_join.ctx.count == ctx->count && !strcmp(g_join.ctx.room, ctx->room) &&
           !memcmp(g_join.ctx.ips, ctx->ips, sizeof(uint32_t) * ctx->count);
}

static bool join_allowed(const RmHsGateResult *gr) {
    const char *msg = gr->detail[0] ? gr->detail : gr->summary;
    if (gr->verdict == RMHS_BLOCK) {
        overlay_notice_for("Quest Join Blocked (Mod Handshake)", msg, 7000);
        return false;
    }
    if (gr->verdict == RMHS_DEGRADE) overlay_notice_for("Mod Handshake Warning", msg, 5000);
    return true;
}

// Quest Board join poll (0x980808): gates RMHS_MODE_JOIN while req->state == 0 before f_5bf558 sends any hub join
// request. Returning 0 keeps the game's join poll running non-blockingly; returning 3 cancels cleanly back to the
// Quest Board; OK/DEGRADE falls through to the original 0x980808 which sends f_5bf558 and transitions state 0 -> 1.
static void board_join_gate(Cpu *c) {
    uint32_t req = c->r[1];
    if (!sane_ptr(req) || (int8_t)LD8(req + JOIN_REQ_STATE) != 0 || in_quest()) {
        if (in_quest() || (g_join.pending && g_join.ctx.req == req)) join_reset();
        fnhook_call_original(c, FN_BOARD_JOIN);
        return;
    }

    JoinContext ctx = {0};
    if (!join_context(c, req, &ctx)) {
        join_reset();
        fnhook_call_original(c, FN_BOARD_JOIN);
        return;
    }

    if (g_join.pending && join_matches(&ctx)) {
        RmHsGateResult gr;
        int st = handshake_gate_poll(&gr);
        bool ours = gr.mode == RMHS_MODE_JOIN && gr.quest_id == ctx.quest_id && gr.request_id == g_join.request_id;
        if (ours && st == RMHS_GATE_PENDING) {
            c->r[0] = 0;
            return;
        }
        join_reset();
        if (!ours || st != RMHS_GATE_DONE || !join_allowed(&gr)) {
            c->r[0] = 3u;
            return;
        }
        fnhook_call_original(c, FN_BOARD_JOIN);
        return;
    }

    join_reset();
    RmHsTaskInfo task = {.quest_id = ctx.quest_id};
    if (handshake_gate_begin(RMHS_MODE_JOIN, &task, ctx.target_ip) != RMHS_ERR_OK) {
        fnhook_call_original(c, FN_BOARD_JOIN);
        return;
    }
    RmHsGateResult gr;
    int st = handshake_gate_poll(&gr);
    if (st == RMHS_GATE_PENDING) {
        g_join.pending = true;
        g_join.ctx = ctx;
        g_join.request_id = gr.request_id;
        c->r[0] = 0;
        return;
    }
    if (st == RMHS_GATE_DONE && !join_allowed(&gr)) {
        c->r[0] = 3u;
        return;
    }
    fnhook_call_original(c, FN_BOARD_JOIN);
}

void handshake_gate_tick(void) {
    if (g_join.pending &&
        (in_quest() || !ldn_net_up() || (sane_ptr(g_join.ctx.req) && (int8_t)LD8(g_join.ctx.req + JOIN_REQ_STATE) != 0)))
        join_reset();
    if (!g_dep.ctx.quest_id) return;
    uint32_t sel = LD32(G_SELECTOR);
    DepartContext ctx = {0};
    bool fallback = g_dep.pending && !g_dep.from_start;
    bool same_selector = sel == g_dep.ctx.sel && LD32(sel + SEL_ORDERED) == g_dep.ctx.quest_id;
    bool active = in_quest();
    if (!same_selector || active || depart_cancelled(sel) ||
        !depart_context(sel, &ctx) || !depart_matches(&ctx)) {
        depart_abort();
        return;
    }
    if (!g_dep.pending) return;

    RmHsGateResult gr;
    int st = handshake_gate_poll(&gr);
    bool ours = gr.mode == RMHS_MODE_DEPART && gr.quest_id == ctx.quest_id && gr.request_id == g_dep.request_id;
    if (ours && st == RMHS_GATE_PENDING) return;
    if (!ours || st != RMHS_GATE_DONE || !depart_allowed(&gr)) {
        depart_abort();
        return;
    }
    g_dep.pending = false;
    g_dep.from_start = false;
    if (fallback) {
        g_dep.approved_depart = true;
        ST8(sel + SEL_FLAGS, (uint8_t)(LD8(sel + SEL_FLAGS) | FLAG_DEPART));
    } else {
        g_dep.resume_start = true;
    }
}

void handshake_gate_init(void) {
    if (!fnhook_set_outer(FN_START, hle_register("handshake:start_gate", town_start_gate)))
        LOG("[rm] handshake: start gate hook at 0x%x could not be installed\n", (unsigned)FN_START);
    selector_hooked = fnhook_set_outer(FN_SEL_UPDATE, hle_register("handshake:sel_tick", town_selector_tick));
    if (!selector_hooked)
        LOG("[rm] handshake: selector tick hook at 0x%x could not be installed\n", (unsigned)FN_SEL_UPDATE);
    fallback_hooked = fnhook_set_outer(FN_TOWN_DEPART, hle_register("handshake:depart_gate", town_depart_gate));
    if (!fallback_hooked)
        LOG("[rm] handshake: depart gate hook at 0x%x could not be installed\n", (unsigned)FN_TOWN_DEPART);
    if (!fnhook_set_outer(FN_BOARD_JOIN, hle_register("handshake:join_gate", board_join_gate)))
        LOG("[rm] handshake: join gate hook at 0x%x could not be installed\n", (unsigned)FN_BOARD_JOIN);
}
