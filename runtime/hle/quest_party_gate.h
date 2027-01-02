// SPDX-License-Identifier: MulanPSL-2.0
// Copyright (c) 2026 XTH (mid-join / live-join; adapted from MHGU-Xth 0.2.6)
// Included by quest_party_join.h after pj_stop. The grant and phase 8 share one result handler.
#pragma once

// pj_select saved the grant owner's native IP and GUID. Never reselect a replacement in phase 8.
static bool pj_gate_owner_current(void) {
    unsigned me, owner;
    return pj_pair(&me, &owner) && me == pj.newcomer && owner == pj.owner &&
           pj_peers[owner].ip == pj_native_ip && pj_peers[owner].hello.guid == pj_native_guid;
}

// The outer transaction timeout runs after the gate. Check here before queuing a B-entry request.
static bool pj_gate_expired(void) {
    if (plat_now_ns() < pj.until) return false;
    pj_stop("timeout");
    return true;
}

static void pj_gate_advance(void) {
    pj.phase = 3;
    quest_B_entry_request();
    atomic_store(&lj_display, 2);
}

static void pj_gate_poll(void) {
    RmHsGateResult gr;
    int st = handshake_gate_poll(&gr);
    if (pj_gate_expired()) return;
    if (!pj_gate_owner_current()) {
        pj_stop("owner_identity");
    } else if (st == RMHS_GATE_IDLE || gr.mode != RMHS_MODE_MIDJOIN || gr.quest_id != pj.task ||
               (pj.phase == 8 && gr.request_id != pj.gate_request)) {
        pj_stop("handshake_cancelled");
    } else if (st == RMHS_GATE_PENDING) {
        pj.gate_request = gr.request_id;
        pj.phase = 8;
        atomic_store(&lj_display, 1);
    } else if (gr.verdict == RMHS_BLOCK) {
        overlay_notice_for("Mid-Join Blocked (Mod Handshake)", gr.detail[0] ? gr.detail : gr.summary, 7000);
        pj_stop("handshake_blocked");
    } else {
        if (gr.verdict == RMHS_DEGRADE)
            overlay_notice_for("Mod Handshake Warning", gr.detail[0] ? gr.detail : gr.summary, 5000);
        pj_gate_advance();
    }
}

static void pj_gate_begin(uint32_t ip) {
    if (pj_gate_expired()) return;
    RmHsTaskInfo task = {.quest_id = pj.task, .map_id = pj.map};
    if (handshake_gate_begin(RMHS_MODE_MIDJOIN, &task, ip) == RMHS_ERR_OK) {
        pj_gate_poll();
        return;
    }
    if (pj_gate_expired()) return;
    if (!pj_gate_owner_current())
        pj_stop("owner_identity");
    else
        pj_gate_advance();  // Preserve the unavailable-host passthrough.
}
