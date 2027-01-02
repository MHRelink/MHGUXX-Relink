#pragma once

#include "CustomWorldMap/Types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace CustomWorldMap {

enum class DestinationType : uint32_t {
    VanillaVillage = 0,
    CustomVillage = 1,
    CustomGatheringHub = 2,
    StandaloneScene = 3
};

const char* DestinationTypeToString(DestinationType type) noexcept;

enum class VisibilityPolicy : uint32_t {
    AlwaysVisible = 0,
    VisibleWhenUnlocked = 1,
    VisibleAsLockedPlaceholder = 2,
    Hidden = 3
};

const char* VisibilityPolicyToString(VisibilityPolicy policy) noexcept;

enum class MapCoordinateSpace : uint32_t {
    Normalized = 0,    // [0.0, 1.0] relative to screen/map bounds
    Design1280x720 = 1 // 1280x720 reference pixels, scaled to frame->width/height
};

struct MapPosition {
    float x = 0.0f;
    float y = 0.0f;
    uint32_t layer = 0;
    int32_t sort_order = 0;
    MapCoordinateSpace coordinate_space = MapCoordinateSpace::Design1280x720;
};

struct IconResource {
    std::string asset_path;      // Relative to mod assets/ (e.g. "ui/outpost_icon.png")
    uint32_t fallback_icon_id = 0;
    int32_t texture_handle = 0;  // Populated by UI extension when loaded via ui_texture_file
};

struct SpawnPointDescriptor {
    std::string spawn_point_id;
    float position[3] = {0.0f, 0.0f, 0.0f};
    uint16_t yaw = 0;
    bool has_camera = false;
    uint32_t camera_preset = 0;
    float fov = 45.0f;
    float eye[3] = {0.0f, 0.0f, 0.0f};
    float target[3] = {0.0f, 0.0f, 0.0f};
};

struct TravelPolicy {
    bool allow_from_vanilla = true;
    bool allow_from_custom = true;
    bool allow_while_online = false;
    bool require_unlocked = true;
    bool allow_same_destination = false;
};

enum class WorldMapConditionType : uint32_t {
    QuestCompleted = 0,
    CommissionCompleted = 1,
    VillageVisited = 2,
    RankReached = 3,
    StoryEventTriggered = 4,
    CustomCondition = 5
};

const char* ConditionTypeToString(WorldMapConditionType type) noexcept;

enum class RankKind : uint32_t {
    HunterRank = 0,
    VillageStars = 1,
    GRank = 2
};

struct ConditionDescriptor {
    WorldMapConditionType type = WorldMapConditionType::QuestCompleted;
    std::string target_id;     // Quest ID, Commission ID, Village/Destination ID, Story Event ID, or Custom Condition ID
    uint32_t min_value = 1;    // Threshold for RankReached
    RankKind rank_kind = RankKind::HunterRank;
    bool negate = false;
    std::string description;   // Optional player-facing description for locked tooltip
};

enum class ConditionLogicOp : uint32_t {
    All = 0, // Logical AND
    Any = 1  // Logical OR
};

struct ConditionGroup {
    ConditionLogicOp logic_op = ConditionLogicOp::All;
    std::vector<ConditionDescriptor> conditions;
    std::vector<ConditionGroup> child_groups;
    bool always_satisfied = false;

    bool IsEmpty() const noexcept {
        return conditions.empty() && child_groups.empty();
    }
};

struct WorldMapDestination {
    std::string destination_id;
    std::string provider_id;
    std::string display_name;
    std::string description;

    DestinationType destination_type = DestinationType::CustomVillage;
    MapPosition map_position{};
    IconResource icon_resource{};

    // Mutually exclusive target routing fields based on destination_type:
    // - VanillaVillage:     retail_location_id in [0..7], others empty.
    // - CustomVillage:      target_village_id non-empty (matches RmTownV1::key), hub & scene empty.
    // - CustomGatheringHub: target_gathering_hub_id non-empty (matches CghApiV1 hub_id), village & scene empty.
    // - StandaloneScene:    target_scene_id non-empty, village & hub empty.
    std::string target_village_id;
    std::string target_gathering_hub_id;
    std::string target_scene_id;
    uint8_t retail_location_id = 0;

    std::string spawn_point_id;
    std::vector<SpawnPointDescriptor> spawn_points;

    ConditionGroup unlock_conditions{};
    ConditionGroup travel_conditions{};

    VisibilityPolicy visibility_policy = VisibilityPolicy::VisibleAsLockedPlaceholder;
    TravelPolicy travel_policy{};

    bool is_vanilla = false;
    std::optional<bool> unlocked_override;

    const SpawnPointDescriptor* FindSpawnPoint(const std::string& id) const noexcept {
        for (const auto& sp : spawn_points) {
            if (sp.spawn_point_id == id) return &sp;
        }
        return nullptr;
    }
};

struct ValidationResult {
    ErrorCode code = ErrorCode::Ok;
    std::string message;

    bool IsValid() const noexcept { return code == ErrorCode::Ok; }

    static ValidationResult Valid() { return {ErrorCode::Ok, {}}; }
    static ValidationResult Invalid(ErrorCode c, std::string msg) { return {c, std::move(msg)}; }
};

} // namespace CustomWorldMap
