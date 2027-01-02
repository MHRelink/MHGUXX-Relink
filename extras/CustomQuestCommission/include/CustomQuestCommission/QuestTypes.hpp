#pragma once

#include "CustomQuestCommission/Types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace CustomQuestCommission {

enum class QuestType : uint32_t {
    Hunt = 0,
    Slay = 1,
    Capture = 2,
    Gather = 3,
    Delivery = 4,
    MultiTarget = 5,
    Arena = 6,
    Training = 7,
    SpecialPermit = 8,
    Custom = 9
};

const char* QuestTypeToString(QuestType type) noexcept;

enum class QuestCategory : uint32_t {
    Village = 0,
    Hub = 1,
    Arena = 2,
    Training = 3,
    SpecialPermit = 4,
    Event = 5,
    Custom = 6
};

const char* QuestCategoryToString(QuestCategory category) noexcept;

enum class RankTier : uint32_t {
    Low = 0,
    High = 1,
    GRank = 2,
    Special = 3
};

const char* RankTierToString(RankTier tier) noexcept;

struct QuestRank {
    RankTier tier = RankTier::Low;
    uint8_t stars = 1;
};

struct TargetDefinition {
    std::string target_id;
    std::string kind;      // e.g. "monster", "item", "object", "custom"
    uint32_t entity_id = 0;
    uint32_t required_count = 1;
    uint8_t spawn_area = 0;
    CustomFields metadata;
};

struct ObjectiveDefinition {
    std::string objective_id;
    std::string description;
    std::string kind;      // e.g. "hunt", "slay", "capture", "gather", "deliver", "investigate", "custom"
    uint32_t target_entity_id = 0;
    uint32_t required_count = 1;
    bool is_subquest = false;
    bool optional = false;
    CustomFields metadata;
};

struct FailureConditions {
    uint32_t max_faints = 3;
    bool fail_on_timeout = true;
    bool allow_abandon = true;
    bool fail_on_target_escape = false;
    CustomFields custom_rules;
};

struct RewardItem {
    uint32_t item_id = 0;
    uint32_t quantity = 1;
    uint32_t chance_percent = 100;
    std::string reward_pool; // e.g. "main", "sub", "bonus"
};

struct RewardDefinition {
    std::string reward_id;
    uint32_t zenny = 0;
    uint32_t hr_points = 0;
    uint32_t wycademy_points = 0;
    bool one_time = false;
    std::vector<RewardItem> items;
    std::vector<std::string> unlock_flags;
    CustomFields custom_rewards;
};

struct UnlockConditions {
    bool always_unlocked = false;
    bool is_urgent = false;
    uint16_t min_hunter_rank = 0;
    QuestCategory required_star_category = QuestCategory::Village;
    uint8_t required_star_level = 0;
    std::vector<std::string> prerequisite_quest_ids;
    std::vector<std::string> prerequisite_commission_ids;
    std::vector<std::string> required_flags;
    uint32_t mirror_native_quest_id = 0;
    CustomFields custom_conditions;
};

struct NativeQuestBinding {
    uint32_t native_quest_id = 0;       // Must be >= 10,000,000 (kFirstCustomNativeQuestId)
    uint8_t group[3] = {0, 0, 0};       // rQuestGroup metadata bytes
    bool prowler = false;
    uint8_t required_map_id = 0;        // 0 = stock map, 28..=99 = custom Relink map
    int8_t player_start_area = -1;      // -1 = native default
    std::vector<uint16_t> required_species;
    bool auto_register_content = true;  // Submit to rm_native_register_content_v1 during init
};

struct QuestDescriptor {
    std::string quest_id;
    std::string provider_id;
    QuestType quest_type = QuestType::Hunt;
    std::string display_name;
    std::string description;
    QuestCategory category = QuestCategory::Village;
    QuestRank rank{};
    uint8_t map_id = 1;
    std::vector<TargetDefinition> target_definitions;
    std::vector<ObjectiveDefinition> objective_definitions;
    uint32_t time_limit = 3000; // seconds (50 min default)
    uint8_t player_limit = 4;
    FailureConditions failure_conditions;
    RewardDefinition reward_definition;
    UnlockConditions unlock_conditions;
    NativeQuestBinding native_quest_binding;
    CustomFields custom_fields;
};

struct QuestObjectiveProgress {
    std::string objective_id;
    uint32_t current = 0;
    uint32_t required = 1;
    bool completed = false;
    bool failed = false;
};

struct QuestRuntimeState {
    std::string quest_id;
    QuestState state = QuestState::Registered;
    bool unlocked = false;
    uint32_t completion_count = 0;
    uint32_t failure_count = 0;
    uint32_t cancel_count = 0;
    uint32_t remaining_seconds = 0;
    uint32_t current_reward_zenny = 0;
    uint8_t faints_used = 0;
    std::string last_failure_reason;
    std::vector<QuestObjectiveProgress> objective_progress;
    std::string bound_hub_id;
    uint32_t bound_session_id = 0;
};

struct QuestQueryFilter {
    std::string provider_id;
    bool filter_category = false;
    QuestCategory category = QuestCategory::Village;
    bool filter_type = false;
    QuestType quest_type = QuestType::Hunt;
    bool filter_tier = false;
    RankTier tier = RankTier::Low;
    uint8_t stars = 0; // 0 = any
    bool filter_unlocked = false;
    bool unlocked_only = false;
    bool filter_state = false;
    QuestState state = QuestState::Available;
};

} // namespace CustomQuestCommission
