#pragma once

#include "CustomGatheringHub/CApi.h"
#include "CustomQuestCommission/NativeQuestBridge.hpp"
#include "CustomQuestCommission/Types.hpp"
#include "mod_native.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

// Simulates MHGU 1.4.0 guest memory layout and Relink host services using verified offsets.
struct MockQuestRelinkHost {
    static constexpr uint32_t kGameBase = 0x00200000u;
    static constexpr uint32_t kGameCtrlPtr = 0x04000000u;
    static constexpr uint32_t kQuestPtr = 0x04001000u;
    static constexpr uint32_t kQuestDataPtr = 0x04002000u;
    static constexpr uint32_t kSelectorPtr = 0x04003000u;
    static constexpr uint32_t kEnemiesPtr = 0x04004000u;
    static constexpr uint32_t kEnemyActor0Ptr = 0x04005000u;
    static constexpr uint32_t kEnemyInfo0Ptr = 0x04006000u;
    static constexpr uint32_t kNetworkPtr = 0x04007000u;
    static constexpr uint32_t kSaveDataPtr = 0x04008000u;

    std::unordered_map<uint32_t, uint8_t> mem;
    std::unordered_map<std::string, std::string> save_files;
    std::unordered_map<std::string, std::string> tx_pending;
    bool tx_active = false;
    bool inject_save_fail = false;

    std::vector<std::string> registered_content_batches;
    CustomQuestCommission::TownInfo mock_town;
    bool has_town_api = true;
    CustomQuestCommission::PartySnapshot mock_party;
    bool has_party_api = true;
    CustomQuestCommission::LdnStatusSnapshot mock_ldn;

    uint32_t last_accepted_native_id = 0;
    uint32_t last_departed_native_id = 0;
    uint32_t last_cancelled_native_id = 0;

    void WriteU8(uint32_t addr, uint8_t v) { mem[addr] = v; }
    void WriteU16(uint32_t addr, uint16_t v) {
        mem[addr] = static_cast<uint8_t>(v & 0xFFu);
        mem[addr + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    }
    void WriteU32(uint32_t addr, uint32_t v) {
        for (uint32_t i = 0; i < 4; ++i) {
            mem[addr + i] = static_cast<uint8_t>((v >> (i * 8)) & 0xFFu);
        }
    }
    uint32_t ReadU32(uint32_t addr) const {
        uint32_t v = 0;
        for (uint32_t i = 0; i < 4; ++i) {
            auto it = mem.find(addr + i);
            if (it != mem.end()) v |= static_cast<uint32_t>(it->second) << (i * 8);
        }
        return v;
    }

    void SetupDefaults() {
        WriteU32(kGameBase + CustomQuestCommission::RelinkQuestBridge::kOffsetGameControl, kGameCtrlPtr);
        WriteU32(kGameBase + CustomQuestCommission::RelinkQuestBridge::kOffsetQuest, kQuestPtr);
        WriteU32(kGameBase + CustomQuestCommission::RelinkQuestBridge::kOffsetQuestSelector, kSelectorPtr);
        WriteU32(kGameBase + CustomQuestCommission::RelinkQuestBridge::kOffsetEnemies, kEnemiesPtr);
        WriteU32(kGameBase + CustomQuestCommission::RelinkQuestBridge::kOffsetNetwork, kNetworkPtr);
        WriteU32(kGameBase + CustomQuestCommission::RelinkQuestBridge::kOffsetSaveData, kSaveDataPtr);

        WriteU32(kGameCtrlPtr + 0x1Cu, 2u); // village/hub mode
        WriteU8(kGameCtrlPtr + 0x4Cu, 1u);  // village 1
        WriteU8(kGameCtrlPtr + 0x4Du, 0u);  // outdoor area 0
        WriteU32(kQuestPtr + 0xA4u, kQuestDataPtr);
        WriteU32(kEnemiesPtr + 0x1Cu, kEnemyActor0Ptr);
        WriteU32(kEnemyActor0Ptr + 0x1428u, kEnemyInfo0Ptr);

        mock_town.valid = true;
        mock_town.slot = 1;
        mock_town.retail = 1;
        mock_town.area = 0;
        mock_town.key = "sample-village-provider/alpine_outpost";
        mock_town.name = "Alpine Outpost";

        mock_party.valid = true;
        mock_party.local_seat = 0;
        mock_party.connected_mask = 0x1u;
        mock_party.ready_mask = 0x1u;
        mock_party.member_ids[0] = 1001u;

        mock_ldn.valid = true;
        mock_ldn.bound = true;
        mock_ldn.connected = false;
    }

    void EnterQuest(uint32_t native_quest_id, uint8_t map_id = 1, uint32_t reward_zenny = 3600, uint32_t clock_sec = 3000) {
        WriteU32(kGameCtrlPtr + 0x1Cu, 5u);
        WriteU8(kGameCtrlPtr + 0x4Cu, 0xFFu);
        WriteU8(kGameCtrlPtr + 0x49u, 0u);
        WriteU32(kQuestPtr + 0xE0u, native_quest_id);
        WriteU8(kQuestPtr + 0x50u, 2u); // active hunt
        WriteU32(kQuestPtr + 0x1Cu, clock_sec * 60u);
        WriteU32(kQuestPtr + 0xC0u, reward_zenny);
        WriteU8(kQuestPtr + 0x166Au, 0u);
        WriteU32(kQuestDataPtr + 0x08u, native_quest_id);
        WriteU8(kQuestDataPtr + 0x10u, map_id);
        WriteU8(kQuestDataPtr + 0x2Cu, 1u);
        WriteU16(kEnemyInfo0Ptr + 0x1B6u, 101u);
        WriteU32(kEnemyInfo0Ptr + 0x370u, 1800u);
    }

    void SetObjective(uint32_t index, uint32_t flags, uint16_t target_id, uint16_t remaining, uint16_t total) {
        if (index >= 3) return;
        const uint32_t off = kQuestPtr + 0xECu + index * 12u;
        WriteU32(off + 0u, flags);
        WriteU16(off + 4u, target_id);
        WriteU16(off + 6u, remaining);
        WriteU16(off + 8u, total);
    }

    void ReturnToTown(uint8_t location_id = 1) {
        WriteU32(kGameCtrlPtr + 0x1Cu, 2u);
        WriteU8(kGameCtrlPtr + 0x4Cu, location_id);
        WriteU8(kGameCtrlPtr + 0x4Du, 0u);
        WriteU32(kQuestPtr + 0xE0u, 0u);
        WriteU8(kQuestPtr + 0x50u, 0u);
    }

    RmHostApi BuildHostApi(uint32_t version) {
        RmHostApi api{};
        std::memset(&api, 0, sizeof(api));
        api.version = version;
        api.size = (version >= 18) ? sizeof(RmHostApi) : 992u;
        api.ctx = this;
        api.game_base = [](const RmHostApi*) -> uint32_t { return kGameBase; };
        api.guest_read_u32 = [](const RmHostApi* a, uint32_t addr, uint32_t* out) -> int {
            auto* self = static_cast<MockQuestRelinkHost*>(a->ctx);
            if (!self || !out || addr == 0) return -1;
            *out = self->ReadU32(addr);
            return 0;
        };
        api.guest_write_u32 = [](const RmHostApi* a, uint32_t addr, uint32_t val) -> int {
            auto* self = static_cast<MockQuestRelinkHost*>(a->ctx);
            if (!self || addr == 0) return -1;
            self->WriteU32(addr, val);
            return 0;
        };
        api.guest_read_bytes = [](const RmHostApi* a, uint32_t addr, void* out, int len) -> int {
            auto* self = static_cast<MockQuestRelinkHost*>(a->ctx);
            if (!self || !out || len < 0 || addr == 0) return -1;
            auto* dst = static_cast<uint8_t*>(out);
            for (int i = 0; i < len; ++i) {
                auto it = self->mem.find(addr + static_cast<uint32_t>(i));
                dst[i] = (it != self->mem.end()) ? it->second : 0;
            }
            return 0;
        };
        api.guest_write_bytes = [](const RmHostApi* a, uint32_t addr, const void* data, int len) -> int {
            auto* self = static_cast<MockQuestRelinkHost*>(a->ctx);
            if (!self || !data || len < 0 || addr == 0) return -1;
            const auto* src = static_cast<const uint8_t*>(data);
            for (int i = 0; i < len; ++i) self->mem[addr + static_cast<uint32_t>(i)] = src[i];
            return 0;
        };
        return api;
    }
};

class MockQuestBridge : public CustomQuestCommission::IQuestHostBridge {
public:
    explicit MockQuestBridge(MockQuestRelinkHost& host, uint32_t abi_version = 18u)
        : host_(host), abi_version_(abi_version) {}

    CustomQuestCommission::ErrorCode Initialize(const RmHostApi*) override {
        attached_ = true;
        return CustomQuestCommission::ErrorCode::Ok;
    }
    void Shutdown() override { attached_ = false; }
    bool IsAttached() const noexcept override { return attached_; }
    uint32_t HostAbiVersion() const noexcept override { return abi_version_; }

    CustomQuestCommission::ErrorCode InstallHooks(const CustomQuestCommission::QuestBridgeCallbacks& cbs) override {
        callbacks = cbs;
        return CustomQuestCommission::ErrorCode::Ok;
    }
    void RemoveHooks() override { callbacks = CustomQuestCommission::QuestBridgeCallbacks{}; }

    CustomQuestCommission::ErrorCode RegisterContentJson(const std::string& json) override {
        if (json.empty()) return CustomQuestCommission::ErrorCode::InvalidArgument;
        host_.registered_content_batches.push_back(json);
        return CustomQuestCommission::ErrorCode::Ok;
    }

    CustomQuestCommission::ErrorCode RequestNativeQuestAccept(uint32_t nid) override {
        if (!CustomQuestCommission::IsCustomNativeQuestId(nid)) {
            return CustomQuestCommission::ErrorCode::RetailIdProtected;
        }
        host_.WriteU32(MockQuestRelinkHost::kSelectorPtr + 0xD68u, nid);
        host_.WriteU8(MockQuestRelinkHost::kSelectorPtr + 0xD65u, 0x01u);
        host_.last_accepted_native_id = nid;
        return CustomQuestCommission::ErrorCode::Ok;
    }

    CustomQuestCommission::ErrorCode RequestNativeQuestCancel(uint32_t nid) override {
        host_.WriteU32(MockQuestRelinkHost::kSelectorPtr + 0xD68u, 0u);
        host_.WriteU8(MockQuestRelinkHost::kSelectorPtr + 0xD65u, 0x00u);
        host_.last_cancelled_native_id = nid;
        return CustomQuestCommission::ErrorCode::Ok;
    }

    CustomQuestCommission::ErrorCode RequestNativeQuestDepart(uint32_t nid) override {
        if (!CustomQuestCommission::IsCustomNativeQuestId(nid)) {
            return CustomQuestCommission::ErrorCode::RetailIdProtected;
        }
        host_.WriteU32(MockQuestRelinkHost::kSelectorPtr + 0xD68u, nid);
        host_.WriteU8(MockQuestRelinkHost::kSelectorPtr + 0xD65u, 0x09u);
        host_.last_departed_native_id = nid;
        return CustomQuestCommission::ErrorCode::Ok;
    }

    CustomQuestCommission::ErrorCode PollNativeSnapshot(CustomQuestCommission::NativeQuestRuntimeSnapshot& out) override {
        out = CustomQuestCommission::NativeQuestRuntimeSnapshot{};
        out.valid = true;
        out.mode = host_.ReadU32(MockQuestRelinkHost::kGameCtrlPtr + 0x1Cu);
        out.in_quest = (out.mode == 5 || out.mode == 6 || out.mode == 8);
        out.location_id = static_cast<uint8_t>(host_.mem[MockQuestRelinkHost::kGameCtrlPtr + 0x4Cu]);
        out.ordered_quest_id = host_.ReadU32(MockQuestRelinkHost::kSelectorPtr + 0xD68u);
        out.depart_flags = host_.mem[MockQuestRelinkHost::kSelectorPtr + 0xD65u];
        out.active_quest_id = host_.ReadU32(MockQuestRelinkHost::kQuestPtr + 0xE0u);
        out.quest_state = host_.mem[MockQuestRelinkHost::kQuestPtr + 0x50u];
        out.clock_frames = host_.ReadU32(MockQuestRelinkHost::kQuestPtr + 0x1Cu);
        out.current_reward = host_.ReadU32(MockQuestRelinkHost::kQuestPtr + 0xC0u);
        out.paid_faints = host_.mem[MockQuestRelinkHost::kQuestPtr + 0x166Au];
        for (uint32_t i = 0; i < 3; ++i) {
            const uint32_t off = MockQuestRelinkHost::kQuestPtr + 0xECu + i * 12u;
            out.objectives[i].flags = host_.ReadU32(off);
            out.objectives[i].target_id = static_cast<uint16_t>(host_.mem[off + 4] | (host_.mem[off + 5] << 8));
            out.objectives[i].remaining = static_cast<uint16_t>(host_.mem[off + 6] | (host_.mem[off + 7] << 8));
            out.objectives[i].total = static_cast<uint16_t>(host_.mem[off + 8] | (host_.mem[off + 9] << 8));
        }
        return CustomQuestCommission::ErrorCode::Ok;
    }

    bool HasTownApi() const noexcept override { return host_.has_town_api; }
    CustomQuestCommission::ErrorCode QueryCurrentTown(CustomQuestCommission::TownInfo& out) override {
        if (!host_.has_town_api) return CustomQuestCommission::ErrorCode::UnsupportedOperation;
        out = host_.mock_town;
        return CustomQuestCommission::ErrorCode::Ok;
    }

    bool HasQuestPartyApi() const noexcept override { return host_.has_party_api; }
    CustomQuestCommission::ErrorCode QueryQuestParty(CustomQuestCommission::PartySnapshot& out) override {
        if (!host_.has_party_api) return CustomQuestCommission::ErrorCode::MultiplayerUnavailable;
        out = host_.mock_party;
        return CustomQuestCommission::ErrorCode::Ok;
    }
    CustomQuestCommission::ErrorCode QueryLdnStatus(CustomQuestCommission::LdnStatusSnapshot& out) override {
        out = host_.mock_ldn;
        return CustomQuestCommission::ErrorCode::Ok;
    }

    CustomQuestCommission::ErrorCode SaveWriteTx(const std::string& rel_path, const std::string& content) override {
        if (host_.inject_save_fail) return CustomQuestCommission::ErrorCode::SaveError;
        host_.tx_active = true;
        host_.tx_pending[rel_path] = content;
        // Atomic commit
        for (const auto& kv : host_.tx_pending) host_.save_files[kv.first] = kv.second;
        host_.tx_pending.clear();
        host_.tx_active = false;
        return CustomQuestCommission::ErrorCode::Ok;
    }

    CustomQuestCommission::ErrorCode SaveRead(const std::string& rel_path, std::string& out_content) override {
        auto it = host_.save_files.find(rel_path);
        if (it == host_.save_files.end()) return CustomQuestCommission::ErrorCode::SaveError;
        out_content = it->second;
        return CustomQuestCommission::ErrorCode::Ok;
    }

    CustomQuestCommission::ErrorCode SaveRecover() override {
        host_.tx_pending.clear();
        host_.tx_active = false;
        return CustomQuestCommission::ErrorCode::Ok;
    }

    void Log(int, const char*) const noexcept override {}

    CustomQuestCommission::QuestBridgeCallbacks callbacks;

private:
    MockQuestRelinkHost& host_;
    uint32_t abi_version_ = 18u;
    bool attached_ = true;
};
