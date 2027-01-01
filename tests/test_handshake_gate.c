// SPDX-License-Identifier: MulanPSL-2.0
// Host-only test of the game-side B4-min depart gate glue (runtime/hle/handshake_gate.c).
//
// The real handshake_gate.c is compiled into this test (via #include, so its static helpers and g_dep are visible)
// on top of:
//   - a fake guest-memory window (G2H redirected at a malloc'd window covering guest 0x01800000..0x08200000) holding
//     the sQuestSelector / area / main / sQuest objects and the gate's fixed globals;
//   - stub hle_register / fnhook_set_outer capturing the three installed hooks, stub fnhook_call_original (scripted
//     return value for FN_START) and stub guest_call (re-enters the hooked FN_START like FN_ENTER does at run time);
//   - a scripted handshake_gate_begin/poll/cancel host, stub ldn_net_up/ldn_players and a notice recorder.
// No game dump, SDL, network or real machine: the test covers what can be checked offline after the gate moved from
// FN_TOWN_DEPART (0x8c02a4, after HUD hide/input lock) to FN_START (0x5bf934, before them):
//   - pending/BLOCK at FN_START returns 0 (the game's own cancel path 0x986a14) and touches NO game object;
//   - OK/DEGRADE resumes on the next FN_SEL_UPDATE: re-enters FN_START, sets READY|DEPART (the request=4 mechanism
//     quickhunt.c uses), and the later 0x8c02a4 call passes straight through without a second QUERY;
//   - the 0x8c02a4 fallback still queries when FN_START was bypassed, and restore its own cancel state + HUD/input
//     fields (selector request/flags, area mode, main+0x199) on BLOCK/cancel.
// Build:
//   clang -std=gnu11 -O2 -g -Wall -Wextra -Werror -Iruntime tests/test_handshake_gate.c -o test-handshake-gate
#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hle.h"
#include "mod_handshake_host.h"
#include "net/net.h"
#include "overlay_notice.h"

// The gate's LD/ST macros expand G2H(a) = GUEST_BASE + a (1 TB on Linux). Redirect that macro at a small malloc'd
// window so the test never maps the runtime's real guest address space; handshake_gate.c is compiled below with this
// definition in effect (its "../hle.h" include is already done thanks to #pragma once).
static uint64_t g_fake_base;
#undef G2H
#define G2H(a) ((void *)(uintptr_t)(g_fake_base + (uint32_t)(a)))

#include "hle/handshake_gate.c"

// ---- game facts the gate hard-codes (kept in sync with runtime/hle/handshake_gate.c) --------------------------
#define FN_SEL_UPDATE_  0x5b7b94u
#define FN_BOARD_ENTRY_ 0x5bd8c0u
#define FN_START_       0x5bf934u
#define FN_TOWN_DEPART_ 0x8c02a4u
#define FN_BOARD_JOIN_  0x980808u

_Static_assert(G_SELECTOR == 0x1a8ae38u && G_SQUEST_PP == 0x1a38d28u &&
               G_AREA == 0x1a979f0u && G_MAIN == 0x1a99458u, "guest globals");
_Static_assert(SEL_REQUEST == 0x1e0u && SEL_FLAGS == 0xd65u && SEL_ORDERED == 0xd68u, "selector layout");
_Static_assert(FLAG_READY == 4 && FLAG_DEPART == 8 && SQ_ACTIVE == 0xd0u, "selector bits / quest state");
_Static_assert(AREA_MODE == 0x1e0u && AREA_NEXT == 0x1e4u && AREA_READY == 0x384u &&
               MAIN_DEPLOCK == 0x199u, "cancel restore layout");
_Static_assert(JOIN_REQ_STATE == 0x1u && JOIN_REQ_ROW == 0x5u && JOIN_REQ_RECORD == 0x14u &&
               BOARD_ENTRY_QUEST == 0x14u && BOARD_ENTRY_SLOT == 0x2828u, "board join layout");

// Test objects inside the fake guest window (all >= 0x08000000 so the gate's sane_ptr accepts them).
#define T_SEL    0x08000000u
#define T_AREA   0x08010000u
#define T_MAIN   0x08020000u
#define T_SQPP   0x08030000u
#define T_SQ     0x08031000u
#define T_STACK  0x08040000u
#define T_JREQ   0x08050000u
#define T_BENTRY 0x08070000u  // 4 entries, stride 0x3000 (covers +0x2828 poster_slot; disjoint from T_CTX)
#define T_BSTRIDE 0x3000u
#define QID     11401u
#define QID2    11402u
#define SUMMARY "verdict=BLOCK missing=map:akumi/map/bird"

static int checks, failures;
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(cond)) {                                                                                                 \
            failures++;                                                                                                \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

// ---- stub runtime ---------------------------------------------------------------------------------------------
static struct {
    uint32_t id;
    HostFn fn;
    const char *name;
} g_regs[8];
static int g_nregs;
static struct {
    uint32_t addr, detour;
    const char *name;
} g_installed[8];
static int g_ninstalled;
static HostFn g_fn_start, g_fn_sel, g_fn_depart, g_fn_join;

static int g_orig_start, g_orig_sel, g_orig_depart, g_orig_join, g_orig_other;
static int g_guest_start, g_guest_entry, g_guest_other;
static uint32_t g_fn_start_ret, g_fn_join_ret;
static uint32_t g_slot_ips[4];
static uint32_t g_board_entries[4];
static int g_reenter;

static int g_notices;
static char g_notice_title[64], g_notice_text[256];
static uint32_t g_notice_ms;

static uint32_t g_fail_hook;
static char g_room;
static uint64_t fake_now, begin_elapsed;
static bool g_net_up;
static int g_nplayers;
static uint32_t g_players[4];

static struct {
    int begins, cancels, polls;
    uint8_t mode;
    uint32_t quest, target;
    uint32_t map;
    int begin_ret;
    int seq[8], nseq, iseq;
    RmHsGateResult res;
} gate_fake;

void rt_log(const char *fmt, ...) { (void)fmt; }

uint32_t hle_register(const char *name, HostFn fn) {
    uint32_t id = 0x03000000u + 16u * (uint32_t)g_nregs;
    if (g_nregs < 8) {
        g_regs[g_nregs].id = id;
        g_regs[g_nregs].fn = fn;
        g_regs[g_nregs].name = name;
        g_nregs++;
    }
    return id;
}

bool fnhook_set_outer(uint32_t addr, uint32_t detour) {
    if (addr == g_fail_hook) return false;
    if (g_ninstalled < 8) {
        g_installed[g_ninstalled].addr = addr;
        g_installed[g_ninstalled].detour = detour;
        g_installed[g_ninstalled].name = NULL;
        g_ninstalled++;
    }
    for (int i = 0; i < g_nregs; i++) {
        if (g_regs[i].id != detour) continue;
        g_installed[g_ninstalled - 1].name = g_regs[i].name;
        if (addr == FN_START) g_fn_start = g_regs[i].fn;
        else if (addr == FN_SEL_UPDATE) g_fn_sel = g_regs[i].fn;
        else if (addr == FN_TOWN_DEPART) g_fn_depart = g_regs[i].fn;
        else if (addr == FN_BOARD_JOIN) g_fn_join = g_regs[i].fn;
    }
    return true;
}

void fnhook_call_original(Cpu *c, uint32_t addr) {
    if (addr == FN_START) {
        g_orig_start++;
        c->r[0] = g_fn_start_ret;
    } else if (addr == FN_SEL_UPDATE) {
        g_orig_sel++;
    } else if (addr == FN_TOWN_DEPART) {
        g_orig_depart++;
    } else if (addr == FN_BOARD_JOIN) {
        g_orig_join++;
        if (sane_ptr(c->r[1]) && (int8_t)LD8(c->r[1] + JOIN_REQ_STATE) == 0 && g_fn_join_ret == 0u)
            ST8(c->r[1] + JOIN_REQ_STATE, 1);
        c->r[0] = g_fn_join_ret;
    } else {
        g_orig_other++;
    }
}

// The real guest_call(FN_START) goes through the function's entry (FN_ENTER -> fnhook_enter) and runs the installed
// outer hook again; the gate's resume path relies on that re-entry ("approved_start" branch).
void guest_call(Cpu *c, uint32_t addr) {
    if (addr == FN_START) {
        g_guest_start++;
        if (g_reenter++ > 4 || !g_fn_start) return;
        g_fn_start(c);
        g_reenter--;
    } else if (addr == FN_BOARD_ENTRY) {
        g_guest_entry++;
        uint32_t row = c->r[1];
        c->r[0] = row < 4u ? g_board_entries[row] : 0u;
    } else {
        g_guest_other++;
    }
}

bool ldn_net_up(void) { return g_net_up; }

bool ldn_party(int *count, int *max, char *id, size_t size) {
    *count = g_nplayers + 1;
    *max = 4;
    snprintf(id, size, "%c", g_room);
    return g_net_up;
}

int ldn_players(uint32_t *ips, char (*names)[33], int max) {
    int n = g_nplayers < max ? g_nplayers : max;
    for (int i = 0; i < n; i++) {
        if (ips) ips[i] = g_players[i];
        if (names) {
            names[i][0] = 0;
            names[i][32] = 0;
        }
    }
    return n;
}

uint32_t ldn_slot_ip(int slot) {
    return (slot >= 0 && slot < 4) ? g_slot_ips[slot] : 0u;
}

void overlay_notice_for(const char *title, const char *text, uint32_t ms) {
    g_notices++;
    snprintf(g_notice_title, sizeof g_notice_title, "%s", title ? title : "");
    snprintf(g_notice_text, sizeof g_notice_text, "%s", text ? text : "");
    g_notice_ms = ms;
}

int handshake_gate_begin(uint8_t mode, const struct RmHsTaskInfo *task, uint32_t target_ip) {
    fake_now += begin_elapsed;
    gate_fake.begins++;
    gate_fake.mode = mode;
    gate_fake.quest = task ? task->quest_id : 0;
    gate_fake.target = target_ip;
    gate_fake.map = task ? task->map_id : 0;
    if (gate_fake.begin_ret != RMHS_ERR_OK) return gate_fake.begin_ret;
    gate_fake.res.mode = mode;
    gate_fake.res.quest_id = gate_fake.quest;
    gate_fake.res.request_id = gate_fake.begins;
    gate_fake.iseq = 0;
    return RMHS_ERR_OK;
}

int handshake_gate_poll(struct RmHsGateResult *out) {
    int st;
    gate_fake.polls++;
    if (gate_fake.nseq == 0) {
        st = RMHS_GATE_IDLE;
    } else {
        int i = gate_fake.iseq < gate_fake.nseq ? gate_fake.iseq : gate_fake.nseq - 1;
        st = gate_fake.seq[i];
        if (gate_fake.iseq < gate_fake.nseq) gate_fake.iseq++;
    }
    if (out) *out = gate_fake.res;
    return st;
}

void handshake_gate_cancel(void) { gate_fake.cancels++; }

// ---- helpers --------------------------------------------------------------------------------------------------
static uint8_t g_snap[0x30000];  // T_SEL + T_AREA + T_MAIN

static void gate_script(int begin_ret, int st0, int st1) {
    gate_fake.begin_ret = begin_ret;
    gate_fake.nseq = 0;
    gate_fake.iseq = 0;
    gate_fake.seq[gate_fake.nseq++] = st0;
    if (st1 >= 0) gate_fake.seq[gate_fake.nseq++] = st1;
}

// Append one more scripted poll result (the last entry repeats once the sequence is exhausted).
static void gate_more(int st) {
    if (gate_fake.nseq < 8) gate_fake.seq[gate_fake.nseq++] = st;
}

static void gate_done(uint8_t verdict, const char *summary) {
    memset(&gate_fake.res, 0, sizeof gate_fake.res);
    gate_fake.res.verdict = verdict;
    snprintf(gate_fake.res.summary, sizeof gate_fake.res.summary, "%s", summary ? summary : "");
}

static void fake_reset(void) {
    memset(&gate_fake, 0, sizeof gate_fake);
    begin_elapsed = 0;
    gate_fake.begin_ret = RMHS_ERR_OK;
    g_orig_start = g_orig_sel = g_orig_depart = g_orig_join = g_orig_other = 0;
    g_guest_start = g_guest_entry = g_guest_other = 0;
    g_fn_start_ret = 1;
    g_fn_join_ret = 0;
    memset(g_slot_ips, 0, sizeof g_slot_ips);
    memset(g_board_entries, 0, sizeof g_board_entries);
    g_reenter = 0;
    g_notices = 0;
    g_notice_title[0] = g_notice_text[0] = 0;
    g_notice_ms = 0;
    g_net_up = true;
    g_room = 'A';
    g_nplayers = 1;
    g_players[0] = 0xA9FE0002u;
}

// Fresh game objects and gate state for one scenario.
static void scenario(uint32_t qid) {
    fake_reset();
    memset(G2H(T_SEL), 0, 0x1000);
    memset(G2H(T_AREA), 0, 0x1000);
    memset(G2H(T_MAIN), 0, 0x1000);
    memset(G2H(T_SQPP), 0, 0x2000);  // includes T_SQ
    memset(G2H(T_STACK), 0, 0x1000);
    ST32(T_SQPP, T_SQ);              // sQuest * is set while in a quest
    ST32(G_SELECTOR, T_SEL);
    ST32(G_SQUEST_PP, T_SQPP);
    ST32(G_AREA, T_AREA);
    ST32(G_MAIN, T_MAIN);
    ST32(T_SEL + SEL_ORDERED, qid);
    ST8(T_SEL + SEL_FLAGS, 0x01);
    memset(&g_dep, 0, sizeof g_dep);
    memset(&g_join, 0, sizeof g_join);
}

static void snap_game(void) { memcpy(g_snap, G2H(T_SEL), sizeof g_snap); }
static bool game_untouched(void) { return memcmp(g_snap, G2H(T_SEL), sizeof g_snap) == 0; }

static uint32_t call_start(uint32_t sel) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = sel;
    c.r[13] = T_STACK;
    g_fn_start(&c);
    return c.r[0];
}

static void call_sel(uint32_t sel) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = sel;
    c.r[13] = T_STACK;
    g_fn_sel(&c);
}

static void call_depart(void) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = T_AREA;
    c.r[13] = T_STACK;
    g_fn_depart(&c);
}

static uint32_t call_join(uint32_t req) {
    Cpu c;
    memset(&c, 0, sizeof c);
    c.r[0] = T_AREA;
    c.r[1] = req;
    c.r[13] = T_STACK;
    g_fn_join(&c);
    return c.r[0];
}

static void setup_board_join(int row, uint32_t rec_id, uint32_t qid, uint32_t poster_slot, uint32_t poster_ip) {
    uint32_t entry = T_BENTRY + (uint32_t)row * T_BSTRIDE;
    memset(G2H(T_JREQ), 0, 0x100);
    memset(G2H(entry), 0, T_BSTRIDE);
    ST8(T_JREQ + JOIN_REQ_STATE, 0);
    ST8(T_JREQ + JOIN_REQ_ROW, (uint8_t)row);
    ST32(T_JREQ + JOIN_REQ_RECORD, rec_id);
    ST32(entry, rec_id);
    ST32(entry + BOARD_ENTRY_QUEST, qid);
    ST32(entry + BOARD_ENTRY_SLOT, poster_slot);
    g_board_entries[row] = entry;
    if (poster_slot < 4u) g_slot_ips[poster_slot] = poster_ip;
}

// ---- tests ----------------------------------------------------------------------------------------------------
static void test_hooks_installed(void) {
    puts("== hooks ==");
    g_nregs = 0;
    g_ninstalled = 0;
    g_fn_start = g_fn_sel = g_fn_depart = g_fn_join = NULL;
    handshake_gate_init();
    CHECK(g_ninstalled == 4, "four hooks installed (%d)", g_ninstalled);
    CHECK(g_fn_start != NULL && g_fn_sel != NULL && g_fn_depart != NULL && g_fn_join != NULL, "hook functions captured");
    for (int i = 0; i < g_ninstalled; i++) {
        if (g_installed[i].addr == FN_START_)
            CHECK(g_installed[i].name && !strcmp(g_installed[i].name, "handshake:start_gate"), "start hook name");
        else if (g_installed[i].addr == FN_SEL_UPDATE_)
            CHECK(g_installed[i].name && !strcmp(g_installed[i].name, "handshake:sel_tick"), "selector tick hook name");
        else if (g_installed[i].addr == FN_TOWN_DEPART_)
            CHECK(g_installed[i].name && !strcmp(g_installed[i].name, "handshake:depart_gate"), "depart gate hook name");
        else if (g_installed[i].addr == FN_BOARD_JOIN_)
            CHECK(g_installed[i].name && !strcmp(g_installed[i].name, "handshake:join_gate"), "join gate hook name");
    }
    CHECK(g_installed[0].addr == FN_START_ && g_installed[1].addr == FN_SEL_UPDATE_ &&
              g_installed[2].addr == FN_TOWN_DEPART_ && g_installed[3].addr == FN_BOARD_JOIN_,
          "install order start -> selector -> depart -> join");
}

// FN_START passthroughs: offline, in quest, no peers, no ordered quest, gate-begin failure.
static void test_start_passthroughs(void) {
    puts("== FN_START passthroughs ==");
    scenario(QID);
    g_net_up = false;
    snap_game();
    CHECK(call_start(T_SEL) == 1, "offline: original result returned");
    CHECK(g_orig_start == 1 && gate_fake.begins == 0, "offline: original only, no gate");
    CHECK(game_untouched() && !g_dep.pending, "offline: no state or memory writes");

    scenario(QID);
    ST32(T_SQ + SQ_ACTIVE, 1);  // latejoin.c starting a quest for newcomers while in a quest
    snap_game();
    CHECK(call_start(T_SEL) == 1, "in quest: original result returned");
    CHECK(g_orig_start == 1 && gate_fake.begins == 0, "in quest: no gate");
    CHECK(game_untouched(), "in quest: no memory writes");

    scenario(QID);
    g_nplayers = 0;
    snap_game();
    CHECK(call_start(T_SEL) == 1, "solo: original result returned");
    CHECK(g_orig_start == 1 && gate_fake.begins == 0, "solo: no gate, zero waits");
    CHECK(game_untouched(), "solo: no memory writes");

    scenario(0);  // nothing ordered at the counter
    snap_game();
    CHECK(call_start(T_SEL) == 1, "no ordered quest: original result");
    CHECK(g_orig_start == 1 && gate_fake.begins == 0, "no ordered quest: no gate");
    CHECK(game_untouched(), "no ordered quest: no memory writes");

    scenario(QID);
    gate_script(RMHS_ERR_ARG, RMHS_GATE_DONE, -1);
    CHECK(call_start(T_SEL) == 1, "gate-begin failure: original result");
    CHECK(gate_fake.begins == 1 && g_orig_start == 1, "gate-begin failure: fell through to original");
    CHECK(!g_dep.pending && g_dep.ctx.quest_id == 0, "gate-begin failure: no pending state");

    // r0 is not a sane selector pointer: the gate reads the selector from *G_SELECTOR instead.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    snap_game();
    CHECK(call_start(0) == 0, "bad sel pointer: still gated (cancel)");
    CHECK(gate_fake.begins == 1 && gate_fake.quest == QID && g_dep.pending && g_dep.ctx.quest_id == QID,
          "bad sel pointer: quest id read from *G_SELECTOR");
    CHECK(game_untouched(), "bad sel pointer: no memory writes");
}

// PENDING at FN_START: returns 0 (clean cancel 0x986a14) without touching game state; repeated confirm ignored;
// tick BLOCK shows the notice and never resumes.
static void test_start_pending_then_block(void) {
    puts("== FN_START pending -> BLOCK ==");
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    gate_more(RMHS_GATE_DONE);
    gate_done(RMHS_BLOCK, SUMMARY);
    snap_game();
    CHECK(call_start(T_SEL) == 0, "pending: returns 0 (cancel)");
    CHECK(g_orig_start == 0, "pending: original FN_START not called");
    CHECK(!g_notices, "pending: no notice yet");
    CHECK(game_untouched(), "pending: HUD/input/menu objects untouched");
    CHECK(gate_fake.begins == 1 && gate_fake.mode == RMHS_MODE_DEPART && gate_fake.quest == QID && gate_fake.target == 0,
          "pending: depart gate for the ordered quest, all peers");
    CHECK(g_dep.pending && g_dep.from_start && g_dep.ctx.quest_id == QID && !g_dep.resume_start, "pending: state");

    // The player confirms again while the QUERY is in flight: cancel again, no second gate.
    CHECK(call_start(T_SEL) == 0, "pending re-confirm: returns 0");
    CHECK(gate_fake.begins == 1 && g_orig_start == 0, "pending re-confirm: no second QUERY");
    CHECK(game_untouched(), "pending re-confirm: objects untouched");

    handshake_gate_tick();  // still PENDING
    CHECK(g_dep.pending && !g_notices && g_orig_start == 0, "tick PENDING: keeps waiting");
    handshake_gate_tick();  // DONE BLOCK
    CHECK(!g_dep.pending && !g_dep.from_start && g_dep.ctx.quest_id == 0 && !g_dep.resume_start, "tick BLOCK: cleared");
    CHECK(g_notices == 1 && !strcmp(g_notice_title, "Quest Blocked (Mod Handshake)"), "tick BLOCK: notice title");
    CHECK(!strcmp(g_notice_text, SUMMARY) && g_notice_ms == 7000, "tick BLOCK: summary + duration");
    CHECK(game_untouched(), "tick BLOCK: objects untouched (player keeps walking)");

    // Next selector update: nothing to resume, only the game's own update runs.
    call_sel(T_SEL);
    CHECK(g_orig_sel == 1 && g_guest_start == 0 && g_orig_start == 0, "after BLOCK: selector update passes through");
    CHECK(LD8(T_SEL + SEL_FLAGS) == 0x01 && game_untouched(), "after BLOCK: selector flags unchanged");

    // Not pending: tick is a no-op.
    int polls = gate_fake.polls;
    handshake_gate_tick();
    CHECK(gate_fake.polls == polls, "tick idle: no poll");
}

// PENDING -> OK: selector tick re-enters FN_START, sets READY|DEPART; 0x8c02a4 then passes through.
static void test_start_resume_ok(void) {
    puts("== FN_START pending -> OK -> resume -> depart ==");
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_OK, "verdict=OK");
    snap_game();
    CHECK(call_start(T_SEL) == 0, "pending: cancel");
    CHECK(g_dep.pending && g_dep.from_start, "pending state");
    handshake_gate_tick();
    CHECK(!g_dep.pending && g_dep.resume_start && g_dep.ctx.quest_id == QID, "tick OK: resume armed");
    CHECK(!g_notices, "tick OK: no notice");
    CHECK(game_untouched(), "tick OK: objects still untouched before the game tick");

    g_fn_start_ret = 1;
    call_sel(T_SEL);
    CHECK(g_guest_start == 1 && g_reenter == 0, "resume: selector tick re-entered FN_START once");
    CHECK(g_orig_start == 1, "resume: re-entry ran the original FN_START");
    CHECK((LD8(T_SEL + SEL_FLAGS) & (FLAG_DEPART | 0x04u)) == (FLAG_DEPART | 0x04u),
          "resume: READY|DEPART set (flags=0x%02x)", LD8(T_SEL + SEL_FLAGS));
    CHECK(LD8(T_SEL + SEL_FLAGS) == 0x0d, "resume: other selector bits preserved (0x%02x)", LD8(T_SEL + SEL_FLAGS));
    CHECK(g_orig_sel == 1, "resume: original selector update ran after the flags");
    CHECK(!g_dep.resume_start && !g_dep.approved_start && g_dep.approved_depart && g_dep.ctx.quest_id == QID,
          "resume: approved_depart armed");
    CHECK(gate_fake.begins == 1, "resume: no extra QUERY");

    // The town walk update sees request=4 and calls 0x8c02a4: the fallback hook passes it through.
    call_depart();
    CHECK(g_orig_depart == 1 && gate_fake.begins == 1, "depart after approval: passes through without a second QUERY");
    CHECK(!g_dep.approved_depart && g_dep.ctx.quest_id == 0, "depart after approval: approval consumed");
    CHECK(!g_notices, "depart after approval: no notice");

    // A later 0x8c02a4 call for the same quest (no fresh approval) queries again.
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    gate_more(RMHS_GATE_DONE);
    gate_done(RMHS_OK, "verdict=OK");
    ST8(T_SEL + SEL_FLAGS, 0x0d);
    ST32(T_SEL + SEL_REQUEST, 4u);
    call_depart();
    CHECK(gate_fake.begins == 2 && gate_fake.mode == RMHS_MODE_DEPART && gate_fake.quest == QID,
          "unapproved depart: gate runs");
    CHECK(g_orig_depart == 1, "unapproved depart: original not called while pending");
    CHECK(g_dep.pending && !g_dep.from_start && (LD8(T_SEL + SEL_FLAGS) & FLAG_DEPART) == 0,
          "unapproved depart pending: DEPART flag cleared");
    CHECK(LD32(T_SEL + SEL_REQUEST) == 0, "unapproved depart pending: request cleared");
    handshake_gate_tick();  // PENDING again
    handshake_gate_tick();  // DONE OK
    CHECK(!g_dep.pending && g_dep.approved_depart && (LD8(T_SEL + SEL_FLAGS) & FLAG_DEPART) != 0,
          "fallback OK: approval + DEPART flag restored on the same quest");
    call_depart();
    CHECK(g_orig_depart == 2 && gate_fake.begins == 2, "fallback OK: passes through");
}

// Immediate (synchronous) gate results at FN_START: OK, DEGRADE, OK-then-original-refuses, BLOCK.
static void test_start_immediate_results(void) {
    puts("== FN_START immediate results (disabled switch / self-block) ==");
    // DONE OK (e.g. MHGU_RM_HANDSHAKE=0 legacy v1): the game proceeds directly, no notice.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_OK, "verdict=OK advisory");
    g_fn_start_ret = 1;
    CHECK(call_start(T_SEL) == 1, "immediate OK: original result");
    CHECK(g_orig_start == 1 && gate_fake.begins == 1 && !g_notices, "immediate OK: original ran, no notice");
    CHECK(g_dep.approved_depart && g_dep.ctx.quest_id == QID && !g_dep.pending, "immediate OK: approval armed");
    call_depart();
    CHECK(g_orig_depart == 1 && gate_fake.begins == 1, "immediate OK: 0x8c02a4 passes through");
    CHECK(!g_dep.approved_depart && g_dep.ctx.quest_id == 0, "immediate OK: approval consumed");

    // DONE DEGRADE: warning + proceed.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_DEGRADE, "verdict=DEGRADE cosmetic=equipment:mod/wpn/fx");
    CHECK(call_start(T_SEL) == 1, "immediate DEGRADE: original result");
    CHECK(g_orig_start == 1 && g_dep.approved_depart, "immediate DEGRADE: proceeds");
    CHECK(g_notices == 1 && !strcmp(g_notice_title, "Mod Handshake Warning") && g_notice_ms == 5000,
          "immediate DEGRADE: warning notice");
    CHECK(!strcmp(g_notice_text, "verdict=DEGRADE cosmetic=equipment:mod/wpn/fx"), "immediate DEGRADE: summary text");

    // DONE OK but the game itself refuses (FN_START returns 0): no stale pass-through for the fallback gate.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_OK, "verdict=OK");
    g_fn_start_ret = 0;
    CHECK(call_start(T_SEL) == 0, "immediate OK + game refuses: returns 0");
    CHECK(g_orig_start == 1 && !g_dep.approved_depart && g_dep.ctx.quest_id == 0, "game refuses: approval cleared");
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    gate_done(RMHS_OK, "verdict=OK");
    call_depart();
    CHECK(gate_fake.begins == 2, "game refuses: later 0x8c02a4 re-queries instead of passing through");
    CHECK(g_orig_depart == 0, "game refuses: 0x8c02a4 held while pending");

    // DONE BLOCK (self-block / disabled switch with a v2-only task): cancel cleanly, no game-object writes.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_BLOCK, "verdict=BLOCK format_unsupported");
    snap_game();
    CHECK(call_start(T_SEL) == 0, "immediate BLOCK: returns 0");
    CHECK(g_orig_start == 0, "immediate BLOCK: original FN_START never ran");
    CHECK(g_notices == 1 && !strcmp(g_notice_title, "Quest Blocked (Mod Handshake)") && g_notice_ms == 7000,
          "immediate BLOCK: notice");
    CHECK(!strcmp(g_notice_text, "verdict=BLOCK format_unsupported"), "immediate BLOCK: summary text");
    CHECK(game_untouched() && !g_dep.pending && !g_dep.approved_depart && g_dep.ctx.quest_id == 0,
          "immediate BLOCK: objects untouched, nothing armed");
}

// 0x8c02a4 fallback: synchronous BLOCK restores selector/area/main fields; passthroughs; pending-same-quest.
static void test_depart_fallback_block_restore(void) {
    puts("== 0x8c02a4 fallback: BLOCK restore ==");
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_BLOCK, SUMMARY);
    // State as the game has it when it reaches the area's depart method after the player confirmed.
    ST8(T_SEL + SEL_FLAGS, 0x0du);  // DEPART|READY + ordered
    ST32(T_SEL + SEL_REQUEST, 4u);
    ST32(T_AREA + AREA_MODE, 2u);
    ST32(T_AREA + AREA_NEXT, 0x30u);
    ST8(T_AREA + AREA_READY, 0);
    ST8(T_MAIN + MAIN_DEPLOCK, 1);
    call_depart();
    CHECK(gate_fake.begins == 1 && gate_fake.mode == RMHS_MODE_DEPART && gate_fake.quest == QID, "fallback gate ran");
    CHECK(g_orig_depart == 0, "fallback BLOCK: original depart not called");
    CHECK(g_notices == 1 && !strcmp(g_notice_title, "Quest Blocked (Mod Handshake)") && g_notice_ms == 7000,
          "fallback BLOCK: notice");
    CHECK(LD32(T_SEL + SEL_REQUEST) == 3u, "restore: selector request=3 (cancel), was 4");
    CHECK((LD8(T_SEL + SEL_FLAGS) & (FLAG_DEPART | 0x04u)) == 0, "restore: DEPART|READY cleared");
    CHECK(LD8(T_SEL + SEL_FLAGS) == 0x01, "restore: ordered bit kept (0x%02x)", LD8(T_SEL + SEL_FLAGS));
    CHECK(LD32(T_AREA + AREA_MODE) == 0x30u, "restore: area mode <- pending next (0x%x)", LD32(T_AREA + AREA_MODE));
    CHECK(LD32(T_AREA + AREA_NEXT) == 0x20u, "restore: area next <- 0x20");
    CHECK(LD8(T_MAIN + MAIN_DEPLOCK) == 0, "restore: HUD/movement lock cleared");
    CHECK(!g_dep.pending && g_dep.ctx.quest_id == 0, "fallback BLOCK: no pending state");
    // The game's own update can now walk again: nothing left armed.
    call_sel(T_SEL);
    CHECK(g_orig_sel == 1 && g_guest_start == 0, "after restore: selector tick is a plain pass-through");

    // Area ready path: mode 8 + ready -> mode 2 / next 1 (the f_70adfc handshake the restore mirrors).
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_BLOCK, SUMMARY);
    ST8(T_SEL + SEL_FLAGS, 0x0du);
    ST32(T_AREA + AREA_MODE, 8u);
    ST32(T_AREA + AREA_NEXT, 0x20u);
    ST8(T_AREA + AREA_READY, 1);
    ST8(T_MAIN + MAIN_DEPLOCK, 1);
    call_depart();
    CHECK(LD32(T_AREA + AREA_MODE) == 2u, "restore ready: area mode <- 2");
    CHECK(LD32(T_AREA + AREA_NEXT) == 1u, "restore ready: area next <- 1 (normal walking)");
    CHECK(LD8(T_MAIN + MAIN_DEPLOCK) == 0 && g_orig_depart == 0, "restore ready: input unlocked, original not called");

    // Area ready 0 + mode 8: neither branch touches the area; selector/main still restored.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_BLOCK, SUMMARY);
    ST8(T_SEL + SEL_FLAGS, 0x0du);
    ST32(T_AREA + AREA_MODE, 8u);
    ST8(T_AREA + AREA_READY, 0);
    ST8(T_MAIN + MAIN_DEPLOCK, 1);
    call_depart();
    CHECK(LD32(T_AREA + AREA_MODE) == 8u && LD32(T_AREA + AREA_NEXT) == 0, "restore plain: area untouched");
    CHECK(LD32(T_SEL + SEL_REQUEST) == 3u && LD8(T_MAIN + MAIN_DEPLOCK) == 0, "restore plain: selector/main restored");
}

static void test_depart_fallback_paths(void) {
    puts("== 0x8c02a4 fallback: passthroughs, pending, cancel ==");
    // Passthroughs: offline / no peers / no ordered quest / gate-begin failure.
    scenario(QID);
    g_net_up = false;
    call_depart();
    CHECK(g_orig_depart == 1 && gate_fake.begins == 0, "fallback offline: passthrough");
    scenario(QID);
    g_nplayers = 0;
    call_depart();
    CHECK(g_orig_depart == 1 && gate_fake.begins == 0, "fallback solo: passthrough");
    scenario(0);
    call_depart();
    CHECK(g_orig_depart == 1 && gate_fake.begins == 0, "fallback no ordered quest: passthrough");
    scenario(QID);
    gate_script(RMHS_ERR_ARG, RMHS_GATE_DONE, -1);
    call_depart();
    CHECK(g_orig_depart == 1 && gate_fake.begins == 1, "fallback gate-begin failure: passthrough");

    // PENDING from FN_START: the fallback hook only clears the depart bits and waits for the selector tick.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    gate_more(RMHS_GATE_DONE);
    gate_done(RMHS_OK, "verdict=OK");
    CHECK(call_start(T_SEL) == 0 && g_dep.pending && g_dep.from_start, "start pending for the fallback check");
    ST8(T_SEL + SEL_FLAGS, 0x0du);
    ST32(T_SEL + SEL_REQUEST, 4u);
    call_depart();
    CHECK(g_orig_depart == 0 && gate_fake.begins == 1, "fallback while start-pending: no second QUERY, no depart");
    CHECK(LD8(T_SEL + SEL_FLAGS) == 0x05 && LD32(T_SEL + SEL_REQUEST) == 0, "fallback while pending: bits cleared");
    CHECK(g_dep.pending && g_dep.from_start, "fallback while pending: gate state kept (from_start)");
    handshake_gate_tick();  // still pending
    handshake_gate_tick();  // DONE OK
    CHECK(g_dep.resume_start && !g_dep.pending, "start-pending OK: resumes through the selector tick");
    g_fn_start_ret = 1;
    call_sel(T_SEL);
    CHECK(g_guest_start == 1 && (LD8(T_SEL + SEL_FLAGS) & FLAG_DEPART) != 0, "resume after fallback detour: departs");

    // PENDING from the fallback itself, then tick DONE OK re-arms the DEPART flag; depart then passes through.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    gate_more(RMHS_GATE_DONE);
    gate_done(RMHS_OK, "verdict=OK");
    ST8(T_SEL + SEL_FLAGS, 0x0du);
    ST32(T_SEL + SEL_REQUEST, 4u);
    call_depart();
    CHECK(gate_fake.begins == 1 && g_dep.pending && !g_dep.from_start && g_orig_depart == 0, "fallback pending state");
    CHECK(LD8(T_SEL + SEL_FLAGS) == 0x05 && LD32(T_SEL + SEL_REQUEST) == 0, "fallback pending: bits cleared");
    handshake_gate_tick();  // PENDING
    CHECK(g_dep.pending && !g_dep.approved_depart, "fallback still pending");
    handshake_gate_tick();  // DONE OK
    CHECK(!g_dep.pending && g_dep.approved_depart && g_dep.ctx.quest_id == QID, "fallback OK: approved");
    CHECK(LD8(T_SEL + SEL_FLAGS) == 0x0d, "fallback OK: DEPART flag set again (0x%02x)", LD8(T_SEL + SEL_FLAGS));
    call_depart();
    CHECK(g_orig_depart == 1 && gate_fake.begins == 1, "fallback after OK: passes through");
    CHECK(!g_dep.approved_depart && g_dep.ctx.quest_id == 0, "fallback after OK: approval consumed");

    // Fallback pending, tick DONE DEGRADE: warning + DEPART flag re-armed.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_DEGRADE, "verdict=DEGRADE cosmetic=reward:mod/item/x");
    ST8(T_SEL + SEL_FLAGS, 0x0du);
    call_depart();
    handshake_gate_tick();
    CHECK(g_notices == 1 && !strcmp(g_notice_title, "Mod Handshake Warning") && g_notice_ms == 5000,
          "fallback DEGRADE: warning on tick");
    CHECK(g_dep.approved_depart && (LD8(T_SEL + SEL_FLAGS) & FLAG_DEPART) != 0, "fallback DEGRADE: departs");

    // Fallback pending, tick BLOCK: restore happens on the tick (from_start=false), notice shown.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_BLOCK, SUMMARY);
    ST8(T_SEL + SEL_FLAGS, 0x0du);
    ST32(T_SEL + SEL_REQUEST, 4u);
    ST32(T_AREA + AREA_MODE, 2u);
    ST32(T_AREA + AREA_NEXT, 0x30u);
    ST8(T_MAIN + MAIN_DEPLOCK, 1);
    call_depart();
    CHECK(g_dep.pending && !g_dep.from_start && g_notices == 0, "fallback BLOCK pending: no notice yet");
    handshake_gate_tick();
    CHECK(!g_dep.pending && g_dep.ctx.quest_id == 0, "fallback tick BLOCK: cleared");
    CHECK(g_notices == 1 && !strcmp(g_notice_title, "Quest Blocked (Mod Handshake)"), "fallback tick BLOCK: notice");
    CHECK(LD32(T_SEL + SEL_REQUEST) == 3u && LD8(T_MAIN + MAIN_DEPLOCK) == 0 && LD32(T_AREA + AREA_MODE) == 0x30u,
          "fallback tick BLOCK: state restored on the game thread");

    // Fallback pending, gate cancelled (IDLE, e.g. network down): restore + clean state, no notice.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_IDLE);
    ST8(T_SEL + SEL_FLAGS, 0x0du);
    ST32(T_SEL + SEL_REQUEST, 4u);
    ST8(T_MAIN + MAIN_DEPLOCK, 1);
    call_depart();
    handshake_gate_tick();
    CHECK(!g_dep.pending && g_dep.ctx.quest_id == 0 && !g_notices, "fallback IDLE: cleared without notice");
    CHECK(LD32(T_SEL + SEL_REQUEST) == 3u && LD8(T_MAIN + MAIN_DEPLOCK) == 0, "fallback IDLE: state restored");

    // Start pending, gate cancelled (IDLE): no restore needed (nothing was changed), no notice, resume disarmed.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_IDLE);
    CHECK(call_start(T_SEL) == 0, "start pending for IDLE");
    snap_game();
    handshake_gate_tick();
    CHECK(!g_dep.pending && !g_dep.resume_start && g_dep.ctx.quest_id == 0 && !g_notices, "start IDLE: cleared, no notice");
    CHECK(game_untouched(), "start IDLE: objects untouched (no restore on the FN_START path)");
}

// Resume aborts: selector changed, in quest, or the game's FN_START refuses at resume time.
static void test_resume_aborts(void) {
    puts("== resume aborts / selector tick ==");
    // Ordered quest changed before the resume tick: nothing to resume.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_OK, "verdict=OK");
    CHECK(call_start(T_SEL) == 0, "arm pending");
    handshake_gate_tick();
    CHECK(g_dep.resume_start, "resume armed");
    ST32(T_SEL + SEL_ORDERED, QID2);
    call_sel(T_SEL);
    CHECK(g_guest_start == 0 && g_orig_start == 0 && g_orig_sel == 1, "selector changed: no FN_START re-entry");
    CHECK(!g_dep.resume_start && g_dep.ctx.quest_id == 0, "selector changed: state cleared");
    CHECK(LD8(T_SEL + SEL_FLAGS) == 0x01, "selector changed: flags untouched");

    // In quest by the time of the resume tick (e.g. late join started something): nothing to resume.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_OK, "verdict=OK");
    CHECK(call_start(T_SEL) == 0, "arm pending (in-quest abort)");
    handshake_gate_tick();
    ST32(T_SQ + SQ_ACTIVE, 1);
    call_sel(T_SEL);
    CHECK(g_guest_start == 0 && g_orig_start == 0 && g_orig_sel == 1, "in quest at resume: no re-entry");
    CHECK(!g_dep.resume_start && g_dep.ctx.quest_id == 0 && LD8(T_SEL + SEL_FLAGS) == 0x01, "in quest at resume: cleared");

    // Invalid selector pointer at the resume tick: disarmed without touching anything.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_OK, "verdict=OK");
    CHECK(call_start(T_SEL) == 0, "arm pending (bad sel at resume)");
    handshake_gate_tick();
    snap_game();
    call_sel(0);
    CHECK(g_guest_start == 0 && g_orig_start == 0 && g_orig_sel == 1, "bad sel at resume: no re-entry");
    CHECK(!g_dep.resume_start && g_dep.ctx.quest_id == 0 && game_untouched(), "bad sel at resume: cleared, untouched");

    // The game refuses FN_START at resume time (returns 0): flags are not set and the approval is dropped.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_OK, "verdict=OK");
    CHECK(call_start(T_SEL) == 0, "arm pending (refuse at resume)");
    handshake_gate_tick();
    g_fn_start_ret = 0;
    call_sel(T_SEL);
    CHECK(g_guest_start == 1 && g_orig_start == 1 && g_orig_sel == 1, "resume refused: re-entry ran the original");
    CHECK(LD8(T_SEL + SEL_FLAGS) == 0x01, "resume refused: READY|DEPART not set (0x%02x)", LD8(T_SEL + SEL_FLAGS));
    CHECK(!g_dep.resume_start && !g_dep.approved_start && !g_dep.approved_depart && g_dep.ctx.quest_id == 0,
          "resume refused: approval dropped");
    call_depart();  // a later 0x8c02a4 without approval must query, not pass through
    CHECK(gate_fake.begins == 2, "resume refused: later 0x8c02a4 re-queries");

    // DEGRADE at tick time: notice then resume; selector tick runs the original update when nothing is armed.
    scenario(QID);
    call_sel(T_SEL);
    CHECK(g_orig_sel == 1 && g_guest_start == 0 && g_orig_start == 0, "idle selector tick: plain pass-through");
}

// A new confirm for another quest replaces the pending gate's quest (host begin is called again).
static void test_other_quest_resets_pending(void) {
    puts("== another quest while pending ==");
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    CHECK(call_start(T_SEL) == 0 && g_dep.ctx.quest_id == QID, "first quest pending");
    ST32(T_SEL + SEL_ORDERED, QID2);
    CHECK(call_start(T_SEL) == 0, "other quest pending: cancel");
    CHECK(gate_fake.begins == 2 && gate_fake.quest == QID2, "other quest: a new gate runs for the new quest");
    CHECK(g_dep.pending && g_dep.ctx.quest_id == QID2 && g_dep.from_start, "other quest: state replaced");

    // Fallback pending on QID, then the area calls 0x8c02a4 for QID2: it is not "pending same quest" -> new gate.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    ST8(T_SEL + SEL_FLAGS, 0x0du);
    call_depart();
    CHECK(g_dep.pending && g_dep.ctx.quest_id == QID && !g_dep.from_start, "fallback pending QID");
    ST32(T_SEL + SEL_ORDERED, QID2);
    call_depart();
    CHECK(gate_fake.begins == 2 && gate_fake.quest == QID2 && g_dep.ctx.quest_id == QID2, "depart for another quest: new gate");
    CHECK(g_orig_depart == 0, "depart for another quest (pending): held");
}

static void test_depart_transitions(void) {
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_OK, "ok");
    call_start(T_SEL);
    ST32(T_SEL + SEL_ORDERED, QID2);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    call_start(T_SEL);
    handshake_gate_tick();
    call_sel(T_SEL);
    CHECK(g_orig_start == 1, "A pending B sync OK original calls=%d", g_orig_start);

    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_OK, "ok");
    call_start(T_SEL);
    handshake_gate_tick();
    g_nplayers = 0;
    call_sel(T_SEL);
    g_nplayers = 1;
    call_start(T_SEL);
    CHECK(gate_fake.begins == 2, "zero peers during resume then reconfirm begins=%d", gate_fake.begins);
}

static void test_replacement_results(void) {
    const int results[] = {RMHS_OK, RMHS_DEGRADE, RMHS_BLOCK, -1};
    for (int fallback = 0; fallback <= 1; fallback++) {
        for (unsigned i = 0; i < sizeof results / sizeof results[0]; i++) {
            int result = results[i];
            scenario(QID);
            gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
            if (fallback) call_depart();
            else call_start(T_SEL);
            ST32(T_SEL + SEL_ORDERED, QID2);
            gate_script(result < 0 ? RMHS_ERR_ARG : RMHS_ERR_OK, RMHS_GATE_DONE, -1);
            gate_done(result < 0 ? RMHS_OK : result, SUMMARY);
            if (fallback) call_depart();
            else call_start(T_SEL);
            int polls = gate_fake.polls;
            handshake_gate_tick();
            call_sel(T_SEL);
            CHECK(!g_dep.pending && !g_dep.resume_start && polls == gate_fake.polls && !g_guest_start,
                  "no continuation from A (fallback=%d result=%d)", fallback, result);
            CHECK(g_orig_depart + g_orig_start == (result != RMHS_BLOCK) && gate_fake.begins == 2,
                  "B runs at most once (fallback=%d result=%d)", fallback, result);
            CHECK(g_notices == (result == RMHS_BLOCK || result == RMHS_DEGRADE), "B notice count");
            CHECK(g_dep.approved_depart == (!fallback && (result == RMHS_OK || result == RMHS_DEGRADE)),
                  "only a successful B start can arm the fallback");
        }
    }
}

static void test_context_changes(void) {
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_OK, "ok");
    call_start(T_SEL);
    handshake_gate_tick();
    ST32(T_SEL + SEL_REQUEST, 3);
    call_sel(T_SEL);
    CHECK(!g_guest_start && !g_dep.ctx.quest_id, "cancel between tick and resume");

    for (int change = 0; change < 5; change++) {
        scenario(QID);
        gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
        gate_done(RMHS_OK, "ok");
        call_start(T_SEL);
        if (change == 0) g_net_up = false;
        if (change == 1) g_room++;
        if (change == 2) g_players[0]++;
        if (change == 3) gate_fake.res.request_id++;
        if (change == 4) gate_fake.res.mode = RMHS_MODE_MIDJOIN;
        snap_game();
        handshake_gate_tick();
        call_sel(T_SEL);
        CHECK(!g_orig_start && !g_dep.ctx.quest_id && game_untouched(), "stale pending context %d", change);
        g_net_up = true;
        call_start(T_SEL);
        CHECK(gate_fake.begins == 2 && g_dep.pending, "fresh query after change %d", change);
    }

    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_BLOCK, SUMMARY);
    call_depart();
    uint32_t replacement = T_SEL + 0x2000;
    ST32(replacement + SEL_ORDERED, QID);
    ST32(G_SELECTOR, replacement);
    snap_game();
    handshake_gate_tick();
    CHECK(game_untouched() && !g_notices && !g_dep.pending, "do not restore into a replacement selector");

    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    ST8(T_MAIN + MAIN_DEPLOCK, 1);
    call_depart();
    g_net_up = false;
    handshake_gate_tick();
    CHECK(!g_dep.pending && !LD8(T_MAIN + MAIN_DEPLOCK) && LD32(T_SEL + SEL_REQUEST) == 3,
          "disconnect releases the fallback lock on its own selector");

    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_OK, "ok");
    call_start(T_SEL);
    ST32(T_SEL + SEL_REQUEST, 3);
    handshake_gate_tick();
    ST32(T_SEL + SEL_REQUEST, 4);
    call_depart();
    CHECK(gate_fake.begins == 2, "a cancelled start cannot approve a later fallback");

    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_OK, "ok");
    call_start(T_SEL);
    g_players[0]++;
    gate_done(RMHS_BLOCK, SUMMARY);
    call_depart();
    CHECK(gate_fake.begins == 2 && !g_orig_depart && g_notices == 1, "new peer needs a new verdict");

    scenario(QID);
    g_nplayers = 2;
    g_players[1] = g_players[0] + 1;
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_DEGRADE, "warning");
    call_start(T_SEL);
    g_players[0]++;
    g_players[1]--;
    handshake_gate_tick();
    CHECK(g_dep.resume_start && g_notices == 1, "slot reorder keeps verdict");
    CHECK(call_start(T_SEL) == 0 && gate_fake.begins == 1, "confirm between approval and resume waits");
    Cpu c = {0};
    for (unsigned i = 0; i < 16; i++) c.r[i] = 100 + i;
    c.r[0] = T_SEL;
    c.r[13] = T_STACK;
    Cpu saved = c;
    g_fn_sel(&c);
    CHECK(!memcmp(c.r, saved.r, sizeof c.r) && g_orig_start == 1, "resume preserves all selector GPRs");
}

static void test_partial_install(void) {
    const uint32_t failures_at[] = {FN_START_, FN_SEL_UPDATE_, FN_TOWN_DEPART_, FN_BOARD_JOIN_};
    for (unsigned i = 0; i < 4; i++) {
        scenario(QID);
        g_nregs = g_ninstalled = 0;
        g_fn_start = g_fn_sel = g_fn_depart = g_fn_join = NULL;
        g_fail_hook = failures_at[i];
        handshake_gate_init();
        CHECK(g_ninstalled == 3, "three hooks remain when hook %u fails", i);
        gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
        gate_done(RMHS_OK, "ok");
        if (!g_fn_start || !g_fn_sel) {
            if (g_fn_start)
                CHECK(call_start(T_SEL) == 1 && !gate_fake.begins, "no pending start without selector hook");
            call_depart();
            CHECK(g_dep.pending && !g_dep.from_start, "fallback remains usable");
        } else {
            call_start(T_SEL);
            handshake_gate_tick();
            call_sel(T_SEL);
            CHECK(g_orig_start == 1 && (fallback_hooked ? g_dep.approved_depart : !g_dep.ctx.quest_id),
                  "start can resume even if hook %u failed", i);
        }
    }
    g_fail_hook = 0;
    g_nregs = g_ninstalled = 0;
    g_fn_start = g_fn_sel = g_fn_depart = g_fn_join = NULL;
    handshake_gate_init();
}

// Use the production native slot/GUID checks with a small live peer table in the fake guest window.
static bool trace_pointer(uint32_t a, uint32_t extent) {
    return a >= T_SEL && a <= 0x08200000u && extent <= 0x08200000u - a;
}
bool ldn_join_has_peer(uint32_t ip) {
    return g_net_up && g_nplayers && g_players[0] == ip;
}
#include "hle/quest_party_identity.h"
static struct { unsigned phase, owner, newcomer; uint32_t task, map, gate_request; uint64_t until; } pj;
uint64_t plat_now_ns(void) { return fake_now; }
static struct { uint32_t ip; struct { uint32_t guid; } hello; } pj_peers[4];

#define T_CTX 0x08060000u
static void owner_setup(void) {
    fake_now = 100;
    pj.until = 1000;
    pj.phase = 1;
    pj.newcomer = 0;
    pj_enabled = 1;
    pj.owner = pj_native_peer = 1;
    pj_peers[1].ip = pj_native_ip = g_players[0];
    pj_peers[1].hello.guid = pj_native_guid = 0x12345678;
    ST32(0x1a8ca48u, T_MAIN);
    ST32(T_MAIN + 48, 0);
    ST32(T_SEL + 3452, 0);
    ST32(0x23267d4u, T_AREA);
    ST32(T_AREA + 520, T_AREA + 0x400);
    ST32(T_AREA + 0x408, T_CTX);
    ST32(T_CTX + 16844, 0);
    ST8(T_CTX + 12336, 1);
    ST8(T_CTX + 12336 + 296, 1);
    ST32(T_CTX + 12236 + 296, pj_native_guid);
}
static atomic_int lj_display;
static int entries;
static const char *stop_reason;
void quest_B_entry_request(void) { entries++; }
static void pj_stop(const char *reason) { stop_reason = reason; pj.phase = 99; }
#include "hle/quest_party_gate.h"

static void test_midjoin_gate(void) {
    for (int i = 0; i < 3; i++) {
        scenario(QID);
        owner_setup();
        pj.task = QID;
        entries = 0;
        gate_script(i == 2 ? RMHS_ERR_ARG : RMHS_ERR_OK, RMHS_GATE_DONE, -1);
        gate_done(i == 0 ? RMHS_BLOCK : RMHS_DEGRADE, SUMMARY);
        pj_gate_begin(g_players[0]);
        CHECK(i == 0 ? (pj.phase == 99 && !entries) : (pj.phase == 3 && entries == 1),
              "sync midjoin block / warn / unavailable (%d)", i);
        CHECK(g_notices == (i != 2), "sync midjoin notices (%d)", i);
    }

    const int results[] = {RMHS_OK, RMHS_DEGRADE, RMHS_BLOCK, -1, -2, -3};
    for (unsigned i = 0; i < sizeof results / sizeof results[0]; i++) {
        int result = results[i];
        scenario(QID);
        owner_setup();
        pj.task = QID;
        pj.map = 42;
        entries = 0;
        stop_reason = NULL;
        atomic_store(&lj_display, 0);
        gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
        gate_more(result == -1 ? RMHS_GATE_IDLE : RMHS_GATE_DONE);
        gate_done(result < 0 ? RMHS_OK : result, SUMMARY);
        pj_gate_begin(g_players[0]);
        CHECK(pj.phase == 8 && atomic_load(&lj_display) == 1 && entries == 0, "phase 8 waits");
        CHECK(gate_fake.mode == RMHS_MODE_MIDJOIN && gate_fake.quest == QID && gate_fake.map == 42 &&
              gate_fake.target == g_players[0],
              "midjoin targets the owner");
        pj_gate_poll();
        CHECK(pj.phase == 8 && !entries && !stop_reason, "pending does not enter");
        if (result == -2) gate_fake.res.mode = RMHS_MODE_DEPART;
        if (result == -3) gate_fake.res.request_id++;
        pj_gate_poll();
        if (result == RMHS_OK || result == RMHS_DEGRADE) {
            CHECK(pj.phase == 3 && entries == 1 && atomic_load(&lj_display) == 2, "phase 8 enters once");
            CHECK(g_notices == (result == RMHS_DEGRADE), "only DEGRADE warns");
        } else {
            CHECK(pj.phase == 99 && !entries && stop_reason &&
                  !strcmp(stop_reason, result < 0 ? "handshake_cancelled" : "handshake_blocked"), "phase 8 stops");
            CHECK(g_notices == (result == RMHS_BLOCK), "only BLOCK shows refusal");
        }
    }
}

static void test_midjoin_owner_changes(void) {
    for (int i = 0; i < 6; i++) {
        scenario(QID);
        owner_setup();
        pj.task = QID;
        entries = 0;
        stop_reason = NULL;
        gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, i == 5 ? RMHS_GATE_PENDING : RMHS_GATE_DONE);
        gate_done(RMHS_OK, "ok");
        pj_gate_begin(g_players[0]);
        unsigned local, owner;
        CHECK(pj_pair(&local, &owner) && local == 0 && owner == 1, "native owner initially valid");
        CHECK(pj.phase == 8 && !entries, "valid grant starts waiting");
        switch (i) {
        case 0: g_nplayers = 0; break;
        case 1: ST8(T_CTX + 12336 + 296, 0); break;
        case 2: ST32(T_CTX + 12236 + 296, pj_native_guid + 1); break; // same IP, new native GUID
        case 3: pj_peers[1].ip++; break;
        case 4: pj_peers[1].hello.guid++; break;
        case 5: g_net_up = false; break;
        }
        pj_gate_poll();
        CHECK(pj.phase == 99 && !entries && stop_reason && !strcmp(stop_reason, "owner_identity"),
              "owner change %d must stop before resource preparation", i);
    }
}

// A start-originated request can also own a parked town departure.
static void test_parked_depart_cleanup(void) {
    for (int i = 0; i < 3; ++i) {
        scenario(QID);
        gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, i == 1 ? RMHS_GATE_IDLE : RMHS_GATE_DONE);
        gate_done(i == 0 ? RMHS_BLOCK : RMHS_OK, SUMMARY);
        call_start(T_SEL);
        ST8(T_SEL + SEL_FLAGS, 0x0d);
        ST32(T_SEL + SEL_REQUEST, 4);
        ST8(T_MAIN + MAIN_DEPLOCK, 1);
        call_depart();
        handshake_gate_tick();
        if (i == 2) {
            g_fn_start_ret = 0;
            call_sel(T_SEL);
        }
        CHECK(!LD8(T_MAIN + MAIN_DEPLOCK) && LD32(T_SEL + SEL_REQUEST) == 3 && LD8(T_SEL + SEL_FLAGS) == 1,
              "parked start case %d: lock=%u request=%u flags=%x", i, LD8(T_MAIN + MAIN_DEPLOCK),
              LD32(T_SEL + SEL_REQUEST), LD8(T_SEL + SEL_FLAGS));
    }

    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_BLOCK, SUMMARY);
    call_depart();
    uint32_t new_main = T_MAIN + 0x2000, new_area = T_AREA + 0x2000;
    ST32(G_AREA, new_area);
    ST32(G_MAIN, new_main);
    ST8(new_main + MAIN_DEPLOCK, 1);
    ST32(new_area + AREA_MODE, 2);
    ST32(new_area + AREA_NEXT, 0x30);
    handshake_gate_tick();
    CHECK(LD8(new_main + MAIN_DEPLOCK) == 1 && LD32(new_area + AREA_MODE) == 2,
          "replacement objects: lock=%u mode=%x", LD8(new_main + MAIN_DEPLOCK), LD32(new_area + AREA_MODE));

    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_BLOCK, SUMMARY);
    ST8(T_MAIN + MAIN_DEPLOCK, 1);
    call_depart();
    ST32(T_SEL + SEL_ORDERED, 0);
    handshake_gate_tick();
    CHECK(!LD8(T_MAIN + MAIN_DEPLOCK), "order removed: lock=%u", LD8(T_MAIN + MAIN_DEPLOCK));
}

static void test_parked_lifetime(void) {
    for (int i = 0; i < 9; i++) {
        scenario(QID);
        gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
        gate_done(RMHS_OK, "ok");
        ST8(T_MAIN + MAIN_DEPLOCK, 1);
        ST32(T_AREA + AREA_MODE, 2);
        ST32(T_AREA + AREA_NEXT, 1);
        ST8(T_SEL + SEL_FLAGS, 0x0d);
        ST32(T_SEL + SEL_REQUEST, 4);
        if (i == 0 || i == 1) call_start(T_SEL);
        call_depart();
        CHECK(g_dep.parked && g_dep.pending && !g_orig_depart, "fallback parked %d", i);
        switch (i) {
        case 0:
            handshake_gate_tick();
            g_net_up = false;
            call_sel(T_SEL);
            break;
        case 1:
            handshake_gate_tick();
            call_sel(T_SEL);
            call_depart();
            CHECK(!g_dep.parked && g_orig_start == 1 && g_orig_depart == 1 &&
                  LD8(T_MAIN + MAIN_DEPLOCK) == 1 && LD32(T_AREA + AREA_MODE) == 2,
                  "successful handoff must not run cancel restore");
            continue;
        case 2:
            g_net_up = false;
            call_depart();
            break;
        case 3:
            ST32(G_AREA, T_AREA + 0x3000);
            ST32(T_AREA + 0x3000 + AREA_MODE, 2);
            handshake_gate_tick();
            CHECK(LD32(T_AREA + 0x3000 + AREA_MODE) == 2, "replacement area untouched");
            break;
        case 4:
            ST32(G_MAIN, T_MAIN + 0x3000);
            ST8(T_MAIN + 0x3000 + MAIN_DEPLOCK, 1);
            handshake_gate_tick();
            CHECK(LD8(T_MAIN + 0x3000 + MAIN_DEPLOCK) == 1, "replacement main untouched");
            break;
        case 5:
            ST32(T_SEL + SEL_ORDERED, QID2);
            ST32(T_SEL + SEL_REQUEST, 4);
            handshake_gate_tick();
            CHECK(LD32(T_SEL + SEL_REQUEST) == 4, "replacement order untouched");
            break;
        case 6:
            handshake_gate_tick();
            ST32(T_SEL + SEL_REQUEST, 3);
            handshake_gate_tick();
            break;
        case 7:
            gate_fake.res.mode = RMHS_MODE_MIDJOIN;
            handshake_gate_tick();
            break;
        case 8:
            ST32(T_SQ + SQ_ACTIVE, 1);
            snap_game();
            handshake_gate_tick();
            CHECK(!g_dep.parked && game_untouched(), "no town restore inside a quest");
            continue;
        }
        CHECK(!g_dep.parked && !g_dep.ctx.quest_id && !g_orig_depart && !g_orig_start,
              "cancelled departure cleared %d", i);
        CHECK(LD8(T_MAIN + MAIN_DEPLOCK) == (i == 4) && LD32(T_AREA + AREA_MODE) == (i == 3 ? 2u : 1u),
              "restore only still-owned objects %d", i);
        snap_game();
        handshake_gate_tick();
        CHECK(game_untouched(), "restore performed only once %d", i);
    }
}

static void test_ordering_edges(void) {
    // Cancellation reaches the selector before the input tick does.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_OK, "ok");
    call_start(T_SEL);
    ST32(T_SEL + SEL_REQUEST, 3);
    call_depart();
    handshake_gate_tick();
    call_sel(T_SEL);
    CHECK(g_orig_start == 0 && !g_dep.ctx.quest_id, "cancel before fallback: original starts=%d request=%u flags=%x",
          g_orig_start, LD32(T_SEL + SEL_REQUEST), LD8(T_SEL + SEL_FLAGS));

    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_OK, "ok");
    call_start(T_SEL);
    ST32(T_SEL + SEL_REQUEST, 3);
    call_depart();
    CHECK(!g_orig_depart && !g_dep.ctx.quest_id, "cancel after sync approval before tick: depart=%d", g_orig_depart);

    CHECK(call_start(T_SEL) == 0 && gate_fake.begins == 1, "do not reopen while cancel is outstanding");
    call_depart();
    CHECK(!g_orig_depart && gate_fake.begins == 1 && LD32(T_SEL + SEL_REQUEST) == 3,
          "repeated fallback preserves the cancel until the game consumes it");

    scenario(QID);
    ST32(T_SEL + SEL_REQUEST, 3);
    g_nplayers = 0;
    call_depart();
    CHECK(call_start(T_SEL) == 1 && g_orig_depart == 1 && !gate_fake.begins, "unrelated solo path passes through");

    // Same ordered quest, new peer set, explicit confirm before tick invalidates the previous context.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_OK, "ok");
    ST8(T_MAIN + MAIN_DEPLOCK, 1);
    ST8(T_SEL + SEL_FLAGS, 0x0d);
    call_depart();
    g_players[0]++;
    call_start(T_SEL);
    CHECK(!LD8(T_MAIN + MAIN_DEPLOCK) && LD8(T_SEL + SEL_FLAGS) == 1 && !LD32(T_SEL + SEL_REQUEST),
          "replacing the parked attempt releases the lock without posting cancel");
    CHECK(gate_fake.begins == 2 && g_dep.pending, "reconfirmation starts a fresh request");
    handshake_gate_tick();
    call_sel(T_SEL);
    CHECK(g_orig_start == 1, "new attempt inherits previous cancel: starts=%d request=%u polls=%d",
          g_orig_start, LD32(T_SEL + SEL_REQUEST), gate_fake.polls);

    // Positive control. Same replacement and confirm, but input tick runs between the two attempts.
    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_OK, "ok");
    call_depart();
    g_players[0]++;
    handshake_gate_tick();
    ST32(T_SEL + SEL_REQUEST, 0);
    call_start(T_SEL);
    handshake_gate_tick();
    call_sel(T_SEL);
    CHECK(g_orig_start == 1 && gate_fake.begins == 2, "after cancel consumed, next attempt resumes once");
}

static void test_midjoin_deadline(void) {
    // Expiry wins over an approval in the same frame. One nanosecond earlier still succeeds.
    const uint64_t times[] = {999, 1000, 1001};
    for (unsigned i = 0; i < 3; ++i) {
        for (int warn = 0; warn <= 1; ++warn) {
            scenario(QID);
            owner_setup();
            pj.task = QID;
            entries = 0;
            stop_reason = NULL;
            gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
            gate_done(warn ? RMHS_DEGRADE : RMHS_OK, "deadline");
            pj_gate_begin(g_players[0]);
            CHECK(pj.phase == 8 && !entries, "deadline test starts pending");
            fake_now = times[i];
            pj_gate_poll();
            if (i == 0) {
                CHECK(pj.phase == 3 && entries == 1 && !stop_reason && g_notices == warn,
                      "approval just before deadline enters once");
            } else {
                CHECK(pj.phase == 99 && stop_reason && !strcmp(stop_reason, "timeout") && !entries && !g_notices,
                      "expired phase 8 must not enqueue entry (time index %u, warning %d)", i, warn);
            }
        }
    }
    for (int unavailable = 0; unavailable <= 1; ++unavailable) {
        scenario(QID);
        owner_setup();
        pj.task = QID;
        entries = 0;
        stop_reason = NULL;
        fake_now = pj.until;
        gate_script(unavailable ? RMHS_ERR_ARG : RMHS_ERR_OK, RMHS_GATE_DONE, -1);
        gate_done(RMHS_OK, "ok");
        pj_gate_begin(g_players[0]);
        CHECK(pj.phase == 99 && stop_reason && !strcmp(stop_reason, "timeout") && !entries && !gate_fake.begins,
              "expired grant cannot start or bypass a handshake");

        owner_setup();
        stop_reason = NULL;
        begin_elapsed = pj.until - fake_now;
        pj_gate_begin(g_players[0]);
        CHECK(pj.phase == 99 && stop_reason && !strcmp(stop_reason, "timeout") && !entries && gate_fake.begins == 1,
              "deadline crossed inside begin must win over immediate approval or unavailable host");
    }
}

static void test_board_join_gate(void) {
    puts("== W1: FN_BOARD_JOIN (RMHS_MODE_JOIN) ==");

    /* 1. Passthroughs: offline, 0 peers, in_quest, state!=0, mismatched record_id, quest_id==0, begin error. */
    scenario(0);
    setup_board_join(0, 0x1111u, QID, 0, g_players[0]);
    g_net_up = false;
    CHECK(call_join(T_JREQ) == 0u && g_orig_join == 1 && gate_fake.begins == 0, "offline join bypasses gate");

    scenario(0);
    setup_board_join(0, 0x1111u, QID, 0, g_players[0]);
    g_nplayers = 0;
    CHECK(call_join(T_JREQ) == 0u && g_orig_join == 1 && gate_fake.begins == 0, "0-peer join bypasses gate");

    scenario(0);
    setup_board_join(0, 0x1111u, QID, 0, g_players[0]);
    ST32(T_SQ + SQ_ACTIVE, 1);
    CHECK(call_join(T_JREQ) == 0u && g_orig_join == 1 && gate_fake.begins == 0, "in-quest join bypasses gate");

    scenario(0);
    setup_board_join(0, 0x1111u, QID, 0, g_players[0]);
    ST8(T_JREQ + JOIN_REQ_STATE, 1);
    g_fn_join_ret = 1u;
    CHECK(call_join(T_JREQ) == 1u && g_orig_join == 1 && gate_fake.begins == 0, "state!=0 passes straight through");

    scenario(0);
    setup_board_join(0, 0x1111u, QID, 0, g_players[0]);
    ST32(T_JREQ + JOIN_REQ_RECORD, 0x9999u);
    g_fn_join_ret = 3u;
    CHECK(call_join(T_JREQ) == 3u && g_orig_join == 1 && gate_fake.begins == 0, "mismatched record_id bypasses gate");

    scenario(0);
    setup_board_join(0, 0x1111u, 0, 0, g_players[0]);
    CHECK(call_join(T_JREQ) == 0u && g_orig_join == 1 && gate_fake.begins == 0, "quest_id=0 bypasses gate");

    scenario(0);
    setup_board_join(0, 0x1111u, QID, 0, g_players[0]);
    gate_script(RMHS_ERR_ARG, RMHS_GATE_DONE, -1);
    CHECK(call_join(T_JREQ) == 0u && g_orig_join == 1 && gate_fake.begins == 1, "begin error fails open to original");

    /* 2. Immediate OK with exact poster_slot -> IP targeting. */
    scenario(0);
    setup_board_join(1, 0x2222u, QID, 0, 0xA9FE0001u);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_OK, "OK peers=1");
    CHECK(call_join(T_JREQ) == 0u && g_orig_join == 1 && gate_fake.begins == 1, "immediate OK calls original");
    CHECK(gate_fake.mode == RMHS_MODE_JOIN && gate_fake.quest == QID && gate_fake.target == 0xA9FE0001u,
          "immediate OK targets poster IP");
    CHECK(LD8(T_JREQ + JOIN_REQ_STATE) == 1 && g_notices == 0 && !g_join.pending, "state advanced 0->1, no notice");

    /* 3. Immediate DEGRADE warns and allows. */
    scenario(0);
    setup_board_join(2, 0x3333u, QID, 1, 0xA9FE0002u);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_DEGRADE, "DEGRADE peers=1 cosmetic=equipment:100");
    CHECK(call_join(T_JREQ) == 0u && g_orig_join == 1 && g_notices == 1 &&
              !strcmp(g_notice_title, "Mod Handshake Warning") && g_notice_ms == 5000,
          "immediate DEGRADE warns and allows");

    /* 4. Immediate BLOCK cancels cleanly (r0=3), original not called, req->state stays 0. */
    scenario(0);
    setup_board_join(0, 0x4444u, QID, 0, 0xA9FE0001u);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_BLOCK, SUMMARY);
    CHECK(call_join(T_JREQ) == 3u && g_orig_join == 0 && LD8(T_JREQ + JOIN_REQ_STATE) == 0 && !g_join.pending,
          "immediate BLOCK returns 3 without calling original");
    CHECK(g_notices == 1 && !strcmp(g_notice_title, "Quest Join Blocked (Mod Handshake)") &&
              !strcmp(g_notice_text, SUMMARY) && g_notice_ms == 7000,
          "immediate BLOCK shows join blocked notice");

    /* 5. Async PENDING -> PENDING -> OK: non-blocking poll returns 0 twice, then calls original on DONE/OK. */
    scenario(0);
    setup_board_join(0, 0x5555u, QID, 0, 0xA9FE0001u);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    gate_more(RMHS_GATE_DONE);
    gate_done(RMHS_OK, "OK peers=1");
    CHECK(call_join(T_JREQ) == 0u && g_orig_join == 0 && g_join.pending && LD8(T_JREQ + JOIN_REQ_STATE) == 0,
          "async poll 1: returns 0 pending");
    CHECK(call_join(T_JREQ) == 0u && g_orig_join == 0 && g_join.pending && gate_fake.begins == 1,
          "async poll 2: stays pending without re-begin");
    CHECK(call_join(T_JREQ) == 0u && g_orig_join == 1 && !g_join.pending && LD8(T_JREQ + JOIN_REQ_STATE) == 1,
          "async poll 3: DONE/OK calls original and clears pending");

    /* 6. Async PENDING -> BLOCK: returns 3, shows notice, does not call original. */
    scenario(0);
    setup_board_join(0, 0x6666u, QID, 2, 0u);  // unknown slot IP -> fallback target_ip=0
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_BLOCK, SUMMARY);
    CHECK(call_join(T_JREQ) == 0u && g_join.pending && gate_fake.target == 0u,
          "unknown poster slot falls back to target_ip=0");
    CHECK(call_join(T_JREQ) == 3u && g_orig_join == 0 && !g_join.pending && g_notices == 1 &&
              !strcmp(g_notice_title, "Quest Join Blocked (Mod Handshake)"),
          "async BLOCK returns 3 and shows notice");

    /* 7. Async PENDING -> DEGRADE: warns and proceeds. */
    scenario(0);
    setup_board_join(3, 0x7777u, QID, 0, 0xA9FE0001u);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_DONE);
    gate_done(RMHS_DEGRADE, "DEGRADE peers=1 cosmetic=map:78");
    CHECK(call_join(T_JREQ) == 0u && g_join.pending, "async DEGRADE starts pending");
    CHECK(call_join(T_JREQ) == 0u && g_orig_join == 1 && !g_join.pending && g_notices == 1 &&
              !strcmp(g_notice_title, "Mod Handshake Warning"),
          "async DEGRADE warns and calls original");

    /* 8. Context change mid-PENDING (different quest on same row) restarts cleanly with a new begin. */
    scenario(0);
    setup_board_join(0, 0x8888u, QID, 0, 0xA9FE0001u);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    CHECK(call_join(T_JREQ) == 0u && g_join.pending && gate_fake.begins == 1, "initial join pending");
    setup_board_join(0, 0x8889u, QID2, 0, 0xA9FE0001u);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_OK, "OK peers=1");
    CHECK(call_join(T_JREQ) == 0u && gate_fake.begins == 2 && gate_fake.quest == QID2 && g_orig_join == 1 &&
              !g_join.pending,
          "context change restarts join gate for new quest");

    /* 9. Preemption mid-PENDING (host gate switched to another mode/request_id) cancels join cleanly (r0=3). */
    scenario(0);
    setup_board_join(0, 0x9991u, QID, 0, 0xA9FE0001u);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    CHECK(call_join(T_JREQ) == 0u && g_join.pending, "preempt test starts pending");
    gate_fake.res.mode = RMHS_MODE_MIDJOIN;
    CHECK(call_join(T_JREQ) == 3u && g_orig_join == 0 && !g_join.pending && g_notices == 0,
          "preempted join cancels cleanly with r0=3");

    /* 10. handshake_gate_tick cleans up stale g_join when going offline. */
    scenario(0);
    setup_board_join(0, 0x9992u, QID, 0, 0xA9FE0001u);
    gate_script(RMHS_ERR_OK, RMHS_GATE_PENDING, RMHS_GATE_PENDING);
    CHECK(call_join(T_JREQ) == 0u && g_join.pending, "tick cleanup test starts pending");
    g_net_up = false;
    handshake_gate_tick();
    CHECK(!g_join.pending, "handshake_gate_tick clears g_join when offline");

    /* 11. W2 UX: overlay notice prefers per-item detail over coarse summary on BLOCK and DEGRADE. */
    scenario(0);
    setup_board_join(0, 0x9993u, QID, 0, 0xA9FE0001u);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_BLOCK, "BLOCK peers=1");
    snprintf(gate_fake.res.detail, sizeof gate_fake.res.detail,
             "[10.0.0.2] missing map akumi/map/volcano. Align the listed mod(s) or choose a v1-compatible quest.");
    CHECK(call_join(T_JREQ) == 3u && g_notices == 1 &&
              strstr(g_notice_text, "missing map akumi/map/volcano") != NULL,
          "join BLOCK notice shows per-item detail text");

    scenario(QID);
    gate_script(RMHS_ERR_OK, RMHS_GATE_DONE, -1);
    gate_done(RMHS_DEGRADE, "DEGRADE peers=1");
    snprintf(gate_fake.res.detail, sizeof gate_fake.res.detail,
             "[10.0.0.2] cosmetic fallback equipment akumi/equip/cape. Optional behavior may degrade; you may continue.");
    CHECK(call_start(T_SEL) == 1u && g_notices == 1 &&
              strstr(g_notice_text, "cosmetic fallback equipment akumi/equip/cape") != NULL,
          "depart DEGRADE notice shows per-item detail text");
}

int main(void) {
    // Fake guest window: covers the gate's fixed globals (0x1a38d28..0x1a99458) and the test objects (0x08000000..).
    enum { WIN_LO = 0x01800000, WIN_SIZE = 0x06a00000 };
    uint8_t *win = (uint8_t *)calloc(1, WIN_SIZE);
    if (!win) {
        printf("cannot allocate the fake guest window\n");
        return 1;
    }
    g_fake_base = (uint64_t)(uintptr_t)win - (uint64_t)WIN_LO;

    test_hooks_installed();
    if (failures) { free(win); return 1; }
    test_start_passthroughs();
    test_start_pending_then_block();
    test_start_resume_ok();
    test_start_immediate_results();
    test_depart_fallback_block_restore();
    test_depart_fallback_paths();
    test_resume_aborts();
    test_other_quest_resets_pending();
    test_depart_transitions();
    test_replacement_results();
    test_context_changes();
    test_midjoin_gate();
    test_midjoin_owner_changes();
    test_parked_depart_cleanup();
    test_parked_lifetime();
    test_ordering_edges();
    test_midjoin_deadline();
    test_partial_install();
    test_board_join_gate();

    free(win);
    printf("handshake-gate: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
