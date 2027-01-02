#pragma once

#include "CustomQuestCommission/Types.hpp"

#include <cstdint>
#include <functional>
#include <string>

struct RmHostApi;
struct RmTownV1;
struct RmQuestPartyV1;
struct RmNetLdnStatusV1;

namespace CustomQuestCommission {

struct QuestBridgeCallbacks {
    std::function<void(double dt)> on_frame;
    std::function<void(uint32_t area_ptr)> on_scene_enter;
    std::function<void(uint32_t area_ptr, uint32_t kind, uint8_t dest_loc, uint8_t dest_sub)> on_scene_change;
    std::function<void(uint32_t native_quest_id, uint8_t end_state, uint8_t end_reason)> on_quest_end;
    std::function<void(uint32_t native_quest_id)> on_quest_clear_commit;
    std::function<void(uint32_t native_quest_id)> on_quest_return;
};

struct TownInfo {
    bool valid = false;
    uint32_t slot = 0;
    uint32_t retail = 0;
    uint32_t area = 0;
    uint32_t generation = 0;
    std::string key;
    std::string name;
};

struct PartySnapshot {
    bool valid = false;
    uint32_t quest_id = 0;
    uint32_t local_seat = 0;
    uint32_t connected_mask = 0;
    uint32_t ready_mask = 0;
    uint32_t member_ids[4] = {0, 0, 0, 0};
    uint32_t areas[4] = {0, 0, 0, 0};
    uint32_t alive[4] = {0, 0, 0, 0};
};

struct LdnStatusSnapshot {
    bool valid = false;
    bool bound = false;
    bool connected = false;
};

class IQuestHostBridge {
public:
    virtual ~IQuestHostBridge() = default;

    virtual ErrorCode Initialize(const RmHostApi* api) = 0;
    virtual void Shutdown() = 0;
    virtual bool IsAttached() const noexcept = 0;
    virtual uint32_t HostAbiVersion() const noexcept { return 0; }

    virtual ErrorCode InstallHooks(const QuestBridgeCallbacks& callbacks) = 0;
    virtual void RemoveHooks() = 0;

    // Submit a Relink `register_content` JSON batch (init time only).
    virtual ErrorCode RegisterContentJson(const std::string& json) = 0;

    // Real MHGU 1.4.0 native quest execution bridge via sQuestSelector.
    virtual ErrorCode RequestNativeQuestAccept(uint32_t native_quest_id) = 0;
    virtual ErrorCode RequestNativeQuestCancel(uint32_t native_quest_id) = 0;
    virtual ErrorCode RequestNativeQuestDepart(uint32_t native_quest_id) = 0;
    virtual ErrorCode PollNativeSnapshot(NativeQuestRuntimeSnapshot& out) = 0;

    // Reuse existing Custom Village API (PR #79 / #148).
    virtual bool HasTownApi() const noexcept { return false; }
    virtual ErrorCode QueryCurrentTown(TownInfo& out) = 0;

    // Reuse existing Relink Multiplayer / LDN APIs.
    virtual bool HasQuestPartyApi() const noexcept { return false; }
    virtual ErrorCode QueryQuestParty(PartySnapshot& out) = 0;
    virtual ErrorCode QueryLdnStatus(LdnStatusSnapshot& out) = 0;

    // Transactional sidecar save storage (never modifies retail save format).
    virtual ErrorCode SaveWriteTx(const std::string& rel_path, const std::string& content) = 0;
    virtual ErrorCode SaveRead(const std::string& rel_path, std::string& out_content) = 0;
    virtual ErrorCode SaveRecover() = 0;

    virtual void Log(int level, const char* msg) const noexcept = 0;
};

class RelinkQuestBridge : public IQuestHostBridge {
public:
    // Verified MHGU 1.4.0 offsets relative to api->game_base(api).
    static constexpr uint32_t kOffsetGameControl = 0x188CA48u;
    static constexpr uint32_t kOffsetQuest = 0x188AD90u;
    static constexpr uint32_t kOffsetQuestSelector = 0x188AE38u;
    static constexpr uint32_t kOffsetEnemies = 0x1851FE0u;
    static constexpr uint32_t kOffsetLobby = 0x18979F0u;
    static constexpr uint32_t kOffsetMain = 0x2126498u;
    static constexpr uint32_t kOffsetNetwork = 0x18843F0u;
    static constexpr uint32_t kOffsetSaveData = 0x1897F78u;

    // Verified MHGU 1.4.0 function offsets relative to api->game_base(api).
    static constexpr uint32_t kOffsetFnSceneEnter = 0x6BCAE8u;
    static constexpr uint32_t kOffsetFnSceneChange = 0x6BDFD0u;
    static constexpr uint32_t kOffsetFnQuestReturn = 0x6A2380u;
    static constexpr uint32_t kOffsetFnQuestEnd = 0x3A9490u;
    static constexpr uint32_t kOffsetFnQuestClearCommit = 0x388D40u;
    static constexpr uint32_t kOffsetFnPostQuest = 0x3BE7E4u;
    static constexpr uint32_t kOffsetFnJoinPostedQuest = 0x3BF558u;

    RelinkQuestBridge() = default;
    ~RelinkQuestBridge() override;

    ErrorCode Initialize(const RmHostApi* api) override;
    void Shutdown() override;
    bool IsAttached() const noexcept override { return api_ != nullptr; }
    uint32_t HostAbiVersion() const noexcept override;

    ErrorCode InstallHooks(const QuestBridgeCallbacks& callbacks) override;
    void RemoveHooks() override;

    ErrorCode RegisterContentJson(const std::string& json) override;
    ErrorCode RequestNativeQuestAccept(uint32_t native_quest_id) override;
    ErrorCode RequestNativeQuestCancel(uint32_t native_quest_id) override;
    ErrorCode RequestNativeQuestDepart(uint32_t native_quest_id) override;
    ErrorCode PollNativeSnapshot(NativeQuestRuntimeSnapshot& out) override;

    bool HasTownApi() const noexcept override { return town_query_ != nullptr; }
    ErrorCode QueryCurrentTown(TownInfo& out) override;

    bool HasQuestPartyApi() const noexcept override { return quest_party_ != nullptr; }
    ErrorCode QueryQuestParty(PartySnapshot& out) override;
    ErrorCode QueryLdnStatus(LdnStatusSnapshot& out) override;

    ErrorCode SaveWriteTx(const std::string& rel_path, const std::string& content) override;
    ErrorCode SaveRead(const std::string& rel_path, std::string& out_content) override;
    ErrorCode SaveRecover() override;

    void Log(int level, const char* msg) const noexcept override;

private:
    bool ReadU32(uint32_t addr, uint32_t& out) const noexcept;
    bool ReadU16(uint32_t addr, uint16_t& out) const noexcept;
    bool ReadU8(uint32_t addr, uint8_t& out) const noexcept;
    enum class OrderChange { Accept, Depart, Cancel };
    ErrorCode ChangeOrder(uint32_t native_id, OrderChange change);
    bool WriteU32(uint32_t addr, uint32_t val) const noexcept;
    bool WriteU8(uint32_t addr, uint8_t val) const noexcept;

    const RmHostApi* api_ = nullptr;
    uint32_t game_base_ = 0;
    uint32_t generation_ = 0;
    bool hooks_installed_ = false;
    int event_frame_handle_ = 0;
    int hook_enter_handle_ = 0;
    int hook_change_handle_ = 0;
    int hook_return_handle_ = 0;
    int hook_quest_end_handle_ = 0;
    int hook_clear_commit_handle_ = 0;

    void* register_content_ = nullptr;
    void* town_query_ = nullptr;
    void* town_request_ = nullptr;
    void* quest_party_ = nullptr;
    void* ldn_status_ = nullptr;
};

} // namespace CustomQuestCommission
