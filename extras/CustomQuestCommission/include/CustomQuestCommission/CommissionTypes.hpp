#pragma once

#include "CustomQuestCommission/QuestTypes.hpp"
#include "CustomQuestCommission/Types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace CustomQuestCommission {

enum class CommissionType : uint32_t {
    NpcHunt = 0,
    NpcCapture = 1,
    NpcSlay = 2,
    NpcGather = 3,
    NpcDelivery = 4,
    NpcInvestigation = 5,
    Facility = 6,
    Story = 7,
    Special = 8,
    MultiStage = 9,
    OneTime = 10,
    Repeatable = 11
};

const char* CommissionTypeToString(CommissionType type) noexcept;

enum class RepeatMode : uint32_t {
    None = 0,
    Unlimited = 1,
    MaxCount = 2
};

struct RepeatPolicy {
    RepeatMode mode = RepeatMode::None;
    uint32_t max_completions = 0; // Used when mode == MaxCount
    uint32_t cooldown_seconds = 0;
};

enum class ExpirationMode : uint32_t {
    Never = 0,
    DurationSeconds = 1,
    EventFlag = 2
};

struct ExpirationPolicy {
    ExpirationMode mode = ExpirationMode::Never;
    uint32_t duration_seconds = 0;
    std::string expire_on_flag;
};

enum class StoryTriggerPhase : uint32_t {
    OnUnlocked = 0,
    OnAccepted = 1,
    OnReadyToReport = 2,
    OnRewarded = 3,
    OnFailed = 4,
    OnCancelled = 5,
    OnExpired = 6
};

struct StoryEventReference {
    std::string event_id;
    StoryTriggerPhase phase = StoryTriggerPhase::OnRewarded;
    CustomFields parameters;
};

struct AcceptanceConditions {
    bool always_available = false;
    uint16_t min_hunter_rank = 0;
    std::vector<std::string> required_quest_ids;
    std::vector<std::string> required_commission_ids;
    std::vector<std::string> required_flags;
    std::string required_village_key;
    CustomFields custom_conditions;
};

struct CompletionConditions {
    bool require_all_objectives = true;
    bool require_all_linked_quests = false;
    uint32_t required_linked_quest_count = 0; // 0 = auto (all if require_all_linked_quests else 1 when linked)
    bool allow_non_quest_completion = true;
    bool require_npc_report = true;
    CustomFields custom_conditions;
};

struct CommissionDescriptor {
    std::string commission_id;
    std::string provider_id;
    std::string issuer_npc_id;
    std::string display_name;
    std::string description;
    CommissionType commission_type = CommissionType::NpcHunt;
    AcceptanceConditions acceptance_conditions;
    std::vector<ObjectiveDefinition> objective_definitions;
    std::vector<std::string> linked_quest_ids;
    std::vector<std::string> prerequisite_commission_ids;
    CompletionConditions completion_conditions;
    RewardDefinition reward_definition;
    RepeatPolicy repeat_policy;
    ExpirationPolicy expiration_policy;
    std::vector<StoryEventReference> story_event_references;
    std::vector<std::string> unlocks_commission_ids;
    std::vector<std::string> unlocks_quest_ids;
    std::vector<std::string> unlocks_facility_ids;
    CustomFields custom_fields;
};

struct CommissionObjectiveProgress {
    std::string objective_id;
    uint32_t current = 0;
    uint32_t required = 1;
    bool completed = false;
};

struct CommissionRuntimeState {
    std::string commission_id;
    CommissionState state = CommissionState::Locked;
    uint32_t completion_count = 0;
    uint32_t accepted_count = 0;
    uint64_t elapsed_seconds = 0;
    std::vector<std::string> completed_linked_quest_ids;
    std::vector<CommissionObjectiveProgress> objective_progress;
    std::string last_reason;
};

struct CommissionQueryFilter {
    std::string provider_id;
    std::string issuer_npc_id;
    std::string linked_quest_id;
    bool filter_type = false;
    CommissionType commission_type = CommissionType::NpcHunt;
    bool filter_state = false;
    CommissionState state = CommissionState::Available;
};

} // namespace CustomQuestCommission
