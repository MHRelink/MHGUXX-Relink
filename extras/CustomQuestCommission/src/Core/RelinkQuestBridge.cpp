#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif

#include "CustomQuestCommission/NativeQuestBridge.hpp"
#include "CustomQuestCommission/QuestCommissionManager.hpp"

#include "mod_ldn_status.h"
#include "mod_native.h"
#include "mod_native_content.h"
#include "mod_native_lookup.h"
#include "mod_native_net.h"
#include "mod_quest_party.h"

#include <cstring>

namespace CustomQuestCommission {
namespace {

QuestBridgeCallbacks g_callbacks;

void HostFrameTrampoline(const RmHostApi* /*api*/, void* /*user*/, const char* /*name*/, double dt) {
    if (g_callbacks.on_frame) g_callbacks.on_frame(dt);
}

void SceneEnterTrampoline(RmCallHandle* call, const RmHostApi* api, void* /*user*/) {
    if (!g_callbacks.on_scene_enter) return;
    uint32_t area_ptr = 0;
    if (api && api->call_arg) api->call_arg(api, call, 0, &area_ptr);
    g_callbacks.on_scene_enter(area_ptr);
}

void SceneChangeTrampoline(RmCallHandle* call, const RmHostApi* api, void* /*user*/) {
    if (!g_callbacks.on_scene_change) return;
    uint32_t area_ptr = 0;
    if (api && api->call_arg) api->call_arg(api, call, 0, &area_ptr);
    uint32_t kind = 0;
    uint8_t dest_loc = 0xFF;
    uint8_t dest_sub = 0;
    if (api && api->guest_read_u32 && area_ptr != 0) {
        api->guest_read_u32(api, area_ptr + 0xCCu, &kind);
        uint32_t word = 0;
        if (api->guest_read_u32(api, area_ptr + 0xC8u, &word) == 0) {
            dest_loc = static_cast<uint8_t>(word & 0xFFu);
            dest_sub = static_cast<uint8_t>((word >> 8) & 0xFFu);
        }
    }
    g_callbacks.on_scene_change(area_ptr, kind, dest_loc, dest_sub);
}

void QuestEndTrampoline(RmCallHandle* call, const RmHostApi* api, void* /*user*/) {
    if (!g_callbacks.on_quest_end || !api || !api->call_arg || !api->guest_read_u32) return;
    uint32_t squest_ptr = 0;
    uint32_t record_ptr = 0;
    api->call_arg(api, call, 0, &squest_ptr);
    api->call_arg(api, call, 1, &record_ptr);
    if (squest_ptr == 0 || record_ptr == 0) return;
    uint32_t quest_id = 0;
    api->guest_read_u32(api, squest_ptr + 0xE0u, &quest_id);
    uint32_t end_word = 0;
    api->guest_read_u32(api, record_ptr + 0x28u, &end_word);
    const uint8_t end_state = static_cast<uint8_t>(end_word & 0xFFu);
    const uint8_t end_reason = static_cast<uint8_t>((end_word >> 8) & 0xFFu);
    const uint8_t is_final = static_cast<uint8_t>((end_word >> 16) & 0xFFu);
    if (is_final != 0 && quest_id != 0) {
        g_callbacks.on_quest_end(quest_id, end_state, end_reason);
    }
}

void QuestClearCommitTrampoline(RmCallHandle* /*call*/, const RmHostApi* api, void* /*user*/) {
    if (!g_callbacks.on_quest_clear_commit || !api || !api->game_base || !api->guest_read_u32) return;
    const uint32_t base = api->game_base(api);
    uint32_t squest = 0;
    if (api->guest_read_u32(api, base + RelinkQuestBridge::kOffsetQuest, &squest) == 0 && squest != 0) {
        uint32_t qid = 0;
        if (api->guest_read_u32(api, squest + 0xE0u, &qid) == 0 && qid != 0) {
            g_callbacks.on_quest_clear_commit(qid);
        }
    }
}

void QuestReturnTrampoline(RmCallHandle* /*call*/, const RmHostApi* api, void* /*user*/) {
    if (!g_callbacks.on_quest_return || !api || !api->game_base || !api->guest_read_u32) return;
    const uint32_t base = api->game_base(api);
    uint32_t squest = 0;
    if (api->guest_read_u32(api, base + RelinkQuestBridge::kOffsetQuest, &squest) == 0 && squest != 0) {
        uint32_t qid = 0;
        if (api->guest_read_u32(api, squest + 0xE0u, &qid) == 0 && qid != 0) {
            g_callbacks.on_quest_return(qid);
        }
    }
}

} // namespace

RelinkQuestBridge::~RelinkQuestBridge() {
    Shutdown();
}

ErrorCode RelinkQuestBridge::Initialize(const RmHostApi* api) {
    if (!api) return ErrorCode::InvalidArgument;
    if ((api->version != 17 && api->version != 18) ||
        api->size < (api->version == 17 ? 992u : 1016u) || !api->game_base || !api->guest_read_u32) {
        return ErrorCode::HostUnavailable;
    }
    const uint32_t base = api->game_base(api);
    if (base == 0) return ErrorCode::HostUnavailable;

    api_ = api;
    game_base_ = base;
    generation_ = 0;

    // Dynamically probe optional independent exports (works cleanly on ABI v17 & v18).
    register_content_ = reinterpret_cast<void*>(rm_native_lookup(api_, "rm_native_register_content_v1"));
    town_query_ = reinterpret_cast<void*>(rm_native_lookup(api_, "rm_native_town_query_v1"));
    town_request_ = reinterpret_cast<void*>(rm_native_lookup(api_, "rm_native_town_request_v1"));
    quest_party_ = reinterpret_cast<void*>(rm_native_lookup(api_, RM_NATIVE_QUEST_PARTY_V1_NAME));
    ldn_status_ = reinterpret_cast<void*>(rm_native_lookup(api_, RM_NATIVE_NET_LDN_STATUS_V1_NAME));
    return ErrorCode::Ok;
}

void RelinkQuestBridge::Shutdown() {
    RemoveHooks();
    api_ = nullptr;
    game_base_ = 0;
    register_content_ = nullptr;
    town_query_ = nullptr;
    town_request_ = nullptr;
    quest_party_ = nullptr;
    ldn_status_ = nullptr;
}

uint32_t RelinkQuestBridge::HostAbiVersion() const noexcept {
    return api_ ? api_->version : 0u;
}

bool RelinkQuestBridge::ReadU32(uint32_t addr, uint32_t& out) const noexcept {
    if (!api_ || !api_->guest_read_u32 || addr == 0) return false;
    return api_->guest_read_u32(api_, addr, &out) == 0;
}

bool RelinkQuestBridge::ReadU16(uint32_t addr, uint16_t& out) const noexcept {
    uint8_t buf[2] = {0, 0};
    if (api_ && api_->guest_read_bytes && addr != 0 &&
        api_->guest_read_bytes(api_, addr, buf, 2) == 0) {
        out = static_cast<uint16_t>(buf[0]) | (static_cast<uint16_t>(buf[1]) << 8);
        return true;
    }
    uint32_t w = 0;
    if (!ReadU32(addr & ~3u, w)) return false;
    out = static_cast<uint16_t>((w >> ((addr & 3u) * 8u)) & 0xFFFFu);
    return true;
}

bool RelinkQuestBridge::ReadU8(uint32_t addr, uint8_t& out) const noexcept {
    if (!api_ || addr == 0) return false;
    if (api_->guest_read_bytes) {
        return api_->guest_read_bytes(api_, addr, &out, 1) == 0;
    }
    uint32_t w = 0;
    if (!ReadU32(addr & ~3u, w)) return false;
    out = static_cast<uint8_t>((w >> ((addr & 3u) * 8u)) & 0xFFu);
    return true;
}

bool RelinkQuestBridge::WriteU32(uint32_t addr, uint32_t val) const noexcept {
    if (!api_ || !api_->guest_write_u32 || addr == 0) return false;
    return api_->guest_write_u32(api_, addr, val) == 0;
}

bool RelinkQuestBridge::WriteU8(uint32_t addr, uint8_t val) const noexcept {
    if (!api_ || addr == 0) return false;
    if (api_->guest_write_bytes) {
        return api_->guest_write_bytes(api_, addr, &val, 1) == 0;
    }
    uint32_t w = 0;
    const uint32_t aligned = addr & ~3u;
    if (!ReadU32(aligned, w)) return false;
    const uint32_t shift = (addr & 3u) * 8u;
    w = (w & ~(0xFFu << shift)) | (static_cast<uint32_t>(val) << shift);
    return WriteU32(aligned, w);
}

ErrorCode RelinkQuestBridge::InstallHooks(const QuestBridgeCallbacks& callbacks) {
    if (!api_) return ErrorCode::HostUnavailable;
    if (hooks_installed_) return ErrorCode::Ok;

    g_callbacks = callbacks;
    if (api_->event_add) {
        if (api_->event_add(api_, "host.frame", 0, HostFrameTrampoline, this, &event_frame_handle_) != 0) {
            event_frame_handle_ = 0;
        }
    }
    if (api_->hook_add_addr) {
        if (api_->hook_add_addr(api_, game_base_ + kOffsetFnSceneEnter, RM_HOOK_AFTER, 0,
                                SceneEnterTrampoline, this, 0, &hook_enter_handle_) != 0) {
            hook_enter_handle_ = 0;
        }
        if (api_->hook_add_addr(api_, game_base_ + kOffsetFnSceneChange, RM_HOOK_BEFORE, 0,
                                SceneChangeTrampoline, this, 0, &hook_change_handle_) != 0) {
            hook_change_handle_ = 0;
        }
        if (api_->hook_add_addr(api_, game_base_ + kOffsetFnQuestReturn, RM_HOOK_AFTER, 0,
                                QuestReturnTrampoline, this, 0, &hook_return_handle_) != 0) {
            hook_return_handle_ = 0;
        }
        if (api_->hook_add_addr(api_, game_base_ + kOffsetFnQuestEnd, RM_HOOK_AFTER, 0,
                                QuestEndTrampoline, this, 0, &hook_quest_end_handle_) != 0) {
            hook_quest_end_handle_ = 0;
        }
        if (api_->hook_add_addr(api_, game_base_ + kOffsetFnQuestClearCommit, RM_HOOK_AFTER, 0,
                                QuestClearCommitTrampoline, this, 0, &hook_clear_commit_handle_) != 0) {
            hook_clear_commit_handle_ = 0;
        }
    }
    hooks_installed_ = true;
    return ErrorCode::Ok;
}

void RelinkQuestBridge::RemoveHooks() {
    if (!hooks_installed_) return;
    if (api_) {
        if (event_frame_handle_ != 0 && api_->event_remove) api_->event_remove(api_, event_frame_handle_);
        if (hook_enter_handle_ != 0 && api_->hook_remove) api_->hook_remove(api_, hook_enter_handle_);
        if (hook_change_handle_ != 0 && api_->hook_remove) api_->hook_remove(api_, hook_change_handle_);
        if (hook_return_handle_ != 0 && api_->hook_remove) api_->hook_remove(api_, hook_return_handle_);
        if (hook_quest_end_handle_ != 0 && api_->hook_remove) api_->hook_remove(api_, hook_quest_end_handle_);
        if (hook_clear_commit_handle_ != 0 && api_->hook_remove) api_->hook_remove(api_, hook_clear_commit_handle_);
    }
    event_frame_handle_ = 0;
    hook_enter_handle_ = 0;
    hook_change_handle_ = 0;
    hook_return_handle_ = 0;
    hook_quest_end_handle_ = 0;
    hook_clear_commit_handle_ = 0;
    g_callbacks = QuestBridgeCallbacks{};
    hooks_installed_ = false;
}

ErrorCode RelinkQuestBridge::RegisterContentJson(const std::string& json) {
    if (!api_) return ErrorCode::HostUnavailable;
    if (!register_content_) return ErrorCode::UnsupportedOperation;
    if (json.empty()) return ErrorCode::InvalidArgument;
    auto fn = reinterpret_cast<RmNativeRegisterContentFn>(register_content_);
    const int rc = fn(api_, json.c_str(), static_cast<uint32_t>(json.size()));
    return rc == 0 ? ErrorCode::Ok : ErrorCode::NativeLaunchFailed;
}

// Only change an empty selection or the order owned by this quest. Never
// interpret a failed read as an empty selector or ID zero as a wildcard.
ErrorCode RelinkQuestBridge::ChangeOrder(uint32_t native_id, OrderChange change) {
    if (!api_ || game_base_ == 0) return ErrorCode::HostUnavailable;
    if (!IsCustomNativeQuestId(native_id)) return ErrorCode::RetailIdProtected;
    uint32_t sel = 0, current = 0;
    uint8_t flags = 0;
    if (!ReadU32(game_base_ + kOffsetQuestSelector, sel) || !sel ||
        !ReadU32(sel + 0xD68u, current) || !ReadU8(sel + 0xD65u, flags)) {
        return ErrorCode::HostUnavailable;
    }
    if (current && current != native_id) return ErrorCode::QuestAlreadyActive;
    if (change == OrderChange::Depart && current != native_id) return ErrorCode::InvalidState;
    if (change == OrderChange::Cancel && !current) return ErrorCode::Ok;
    if (change == OrderChange::Accept && !current && (flags & 0x09u)) return ErrorCode::InvalidState;

    const bool cancel = change == OrderChange::Cancel;
    const uint32_t next = cancel ? 0u : native_id;
    const uint8_t next_flags = static_cast<uint8_t>(
        cancel ? flags & ~0x09u : flags | (change == OrderChange::Depart ? 0x09u : 0x01u));
    if (current != next && !WriteU32(sel + 0xD68u, next)) return ErrorCode::NativeLaunchFailed;
    if (next_flags != flags && !WriteU8(sel + 0xD65u, next_flags)) {
        if (current != next && !WriteU32(sel + 0xD68u, current))
            Log(2, "CQC: failed to restore quest order after flag write failed");
        return ErrorCode::NativeLaunchFailed;
    }
    return ErrorCode::Ok;
}

ErrorCode RelinkQuestBridge::RequestNativeQuestAccept(uint32_t id) {
    return ChangeOrder(id, OrderChange::Accept);
}

ErrorCode RelinkQuestBridge::RequestNativeQuestCancel(uint32_t id) {
    return ChangeOrder(id, OrderChange::Cancel);
}

ErrorCode RelinkQuestBridge::RequestNativeQuestDepart(uint32_t id) {
    return ChangeOrder(id, OrderChange::Depart);
}

ErrorCode RelinkQuestBridge::PollNativeSnapshot(NativeQuestRuntimeSnapshot& out) {
    out = NativeQuestRuntimeSnapshot{};
    if (!api_ || game_base_ == 0) return ErrorCode::HostUnavailable;

    uint32_t gc = 0;
    if (!ReadU32(game_base_ + kOffsetGameControl, gc) || gc == 0) {
        return ErrorCode::HostUnavailable;
    }
    if (!ReadU32(gc + 0x1Cu, out.mode)) return ErrorCode::HostUnavailable;
    out.valid = true;
    out.generation = generation_;
    ReadU32(gc + 0x30u, out.local_seat);
    ReadU8(gc + 0x4Cu, out.location_id);
    ReadU8(gc + 0x50u, out.prev_location_id);
    out.in_quest = (out.mode == 5 || out.mode == 6 || out.mode == 8);
    ReadU8(gc + (out.in_quest ? 0x49u : 0x4Du), out.area_id);

    // sQuestSelector
    uint32_t sel = 0;
    if (ReadU32(game_base_ + kOffsetQuestSelector, sel) && sel != 0) {
        ReadU32(sel + 0xD68u, out.ordered_quest_id);
        ReadU8(sel + 0xD65u, out.depart_flags);
    }

    // sQuest live execution state
    uint32_t sq = 0;
    if (ReadU32(game_base_ + kOffsetQuest, sq) && sq != 0) {
        ReadU32(sq + 0xE0u, out.active_quest_id);
        ReadU8(sq + 0x50u, out.quest_state);
        ReadU32(sq + 0xB8u, out.quest_flags);
        ReadU32(sq + 0x1Cu, out.clock_frames);
        if (!ReadU32(sq + 0xC0u, out.current_reward)) return ErrorCode::HostUnavailable;
        ReadU8(sq + 0x166Au, out.paid_faints);

        uint32_t qdata = 0;
        if (ReadU32(sq + 0xA4u, qdata) && qdata != 0) {
            if (out.active_quest_id == 0) ReadU32(qdata + 0x08u, out.active_quest_id);
            ReadU8(qdata + 0x10u, out.quest_map_id);
            ReadU8(qdata + 0x2Cu, out.quest_rank);
        }

        // 3 native objective structs (12 bytes each at sQuest + 0xEC)
        for (uint32_t i = 0; i < 3; ++i) {
            const uint32_t base_off = sq + 0xECu + i * 12u;
            ReadU32(base_off + 0u, out.objectives[i].flags);
            ReadU16(base_off + 4u, out.objectives[i].target_id);
            ReadU16(base_off + 6u, out.objectives[i].remaining);
            ReadU16(base_off + 8u, out.objectives[i].total);
        }
    }

    // sEnemy monster slots (up to 10 active monsters at +0x1C)
    uint32_t sen = 0;
    if (ReadU32(game_base_ + kOffsetEnemies, sen) && sen != 0) {
        for (uint32_t i = 0; i < 10; ++i) {
            uint32_t actor = 0;
            if (!ReadU32(sen + 0x1Cu + i * 4u, actor) || actor == 0) continue;
            uint32_t info = 0;
            if (!ReadU32(actor + 0x1428u, info) || info == 0) continue;
            NativeMonsterSlot m;
            m.actor_addr = actor;
            ReadU16(info + 0x1B6u, m.monster_id);
            uint32_t hp_raw = 0;
            ReadU32(info + 0x370u, hp_raw);
            m.hp = static_cast<int32_t>(hp_raw);
            out.monsters.push_back(m);
        }
    }

    // sNetwork online flag + optional quest_party mask
    uint32_t net = 0;
    if (ReadU32(game_base_ + kOffsetNetwork, net) && net != 0) {
        uint32_t flag = 0;
        if (ReadU32(net + 0x04u, flag)) out.online = (flag != 0u);
    }
    if (quest_party_) {
        PartySnapshot ps;
        if (QueryQuestParty(ps) == ErrorCode::Ok && ps.valid) {
            out.party_connected_mask = ps.connected_mask;
            out.party_ready_mask = ps.ready_mask;
            out.local_seat = ps.local_seat;
        }
    }
    return ErrorCode::Ok;
}

ErrorCode RelinkQuestBridge::QueryCurrentTown(TownInfo& out) {
    out = TownInfo{};
    if (!api_ || !town_query_) return ErrorCode::UnsupportedOperation;
    auto fn = reinterpret_cast<RmNativeTownQueryV1>(town_query_);
    RmTownV1 row{};
    row.size = sizeof(RmTownV1);
    if (fn(api_, 0u, &row) != 0) return ErrorCode::HostUnavailable;
    out.valid = true;
    out.slot = row.slot;
    out.retail = row.retail;
    out.area = row.area;
    out.generation = row.generation;
    out.key = row.key;
    out.name = row.name;
    return ErrorCode::Ok;
}

ErrorCode RelinkQuestBridge::QueryQuestParty(PartySnapshot& out) {
    out = PartySnapshot{};
    if (!api_ || !quest_party_) return ErrorCode::MultiplayerUnavailable;
    using Fn = int (*)(const RmHostApi*, RmQuestPartyV1*);
    auto fn = reinterpret_cast<Fn>(quest_party_);
    RmQuestPartyV1 party{};
    party.size = sizeof(RmQuestPartyV1);
    if (fn(api_, &party) != 0) return ErrorCode::MultiplayerUnavailable;
    out.valid = true;
    out.quest_id = party.quest_id;
    out.local_seat = party.local_seat;
    out.connected_mask = party.connected_mask;
    out.ready_mask = party.ready_mask;
    for (int i = 0; i < 4; ++i) {
        out.member_ids[i] = party.members[i].member_id;
        out.areas[i] = party.members[i].area;
        out.alive[i] = party.members[i].alive;
    }
    return ErrorCode::Ok;
}

ErrorCode RelinkQuestBridge::QueryLdnStatus(LdnStatusSnapshot& out) {
    out = LdnStatusSnapshot{};
    if (!api_ || !ldn_status_) return ErrorCode::MultiplayerUnavailable;
    using Fn = int (*)(const RmHostApi*, RmNetLdnStatusV1*);
    auto fn = reinterpret_cast<Fn>(ldn_status_);
    RmNetLdnStatusV1 status{};
    status.size = sizeof(RmNetLdnStatusV1);
    if (fn(api_, &status) != 0) return ErrorCode::MultiplayerUnavailable;
    out.valid = true;
    out.bound = true;
    out.connected = status.connected != 0u;
    return ErrorCode::Ok;
}

ErrorCode RelinkQuestBridge::SaveWriteTx(const std::string& rel_path, const std::string& content) {
    if (!api_) return ErrorCode::HostUnavailable;
    if (api_->save_tx_begin && api_->save_tx_write && api_->save_tx_commit) {
        if (api_->save_tx_begin(api_) != 0) return ErrorCode::SaveError;
        if (api_->save_tx_write(api_, rel_path.c_str(), content.data(), static_cast<int>(content.size())) != 0) {
            if (api_->save_tx_discard) api_->save_tx_discard(api_);
            return ErrorCode::SaveError;
        }
        if (api_->save_tx_commit(api_) != 0) {
            if (api_->save_tx_discard) api_->save_tx_discard(api_);
            return ErrorCode::SaveError;
        }
        return ErrorCode::Ok;
    }
    if (api_->save_write) {
        const int rc = api_->save_write(api_, rel_path.c_str(), content.data(), static_cast<int>(content.size()));
        return rc == 0 ? ErrorCode::Ok : ErrorCode::SaveError;
    }
    return ErrorCode::UnsupportedOperation;
}

ErrorCode RelinkQuestBridge::SaveRead(const std::string& rel_path, std::string& out_content) {
    out_content.clear();
    if (!api_ || !api_->save_read) return ErrorCode::HostUnavailable;
    void* buf = nullptr;
    int len = 0;
    const int rc = api_->save_read(api_, rel_path.c_str(), &buf, &len, static_cast<int>(SaveAdapter::kMaxSaveBytes));
    if (rc != 0 || !buf || len < 0) return ErrorCode::SaveError;
    out_content.assign(static_cast<const char*>(buf), static_cast<size_t>(len));
    if (api_->asset_free) api_->asset_free(buf);
    return ErrorCode::Ok;
}

ErrorCode RelinkQuestBridge::SaveRecover() {
    if (api_ && api_->save_tx_recover) {
        if (api_->save_tx_recover(api_) != 0) return ErrorCode::SaveError;
    }
    return ErrorCode::Ok;
}

void RelinkQuestBridge::Log(int level, const char* msg) const noexcept {
    if (api_ && api_->log && msg) api_->log(api_, level, msg);
}

} // namespace CustomQuestCommission

// -----------------------------------------------------------------------------
// MHGUXX-Relink Runtime Mod Native Entry Points (ABI v17 & v18 compatible)
// -----------------------------------------------------------------------------
// A static consumer supplies its own rmod_init / shutdown. Exporting these
// entry points from the archive makes a real provider fail to link.
#ifndef CQC_STATIC
extern "C" {

static char g_cqc_rmod_err[256] = {};

RM_NATIVE_EXPORT uint32_t rmod_abi_min(void) { return 17u; }
RM_NATIVE_EXPORT uint32_t rmod_abi_max(void) { return 18u; }
RM_NATIVE_EXPORT const char* rmod_last_error(void) { return g_cqc_rmod_err; }

RM_NATIVE_EXPORT int rmod_init(const RmHostApi* api) {
    const auto ec = CustomQuestCommission::QuestCommissionManager::Instance().Initialize(api);
    if (ec != CustomQuestCommission::ErrorCode::Ok) {
        const std::string& msg = CustomQuestCommission::QuestCommissionManager::Instance().GetLastError();
        std::strncpy(g_cqc_rmod_err, msg.c_str(), sizeof(g_cqc_rmod_err) - 1);
        g_cqc_rmod_err[sizeof(g_cqc_rmod_err) - 1] = '\0';
        return -1;
    }
    g_cqc_rmod_err[0] = '\0';
    return 0;
}

RM_NATIVE_EXPORT void rmod_shutdown(void) {
    CustomQuestCommission::QuestCommissionManager::Instance().Shutdown();
    g_cqc_rmod_err[0] = '\0';
}

} // extern "C"
#endif // !CQC_STATIC
