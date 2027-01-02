#include "CustomWorldMap/WorldMapRegistry.hpp"

#include <algorithm>

namespace CustomWorldMap {

WorldMapRegistry::WorldMapRegistry(EventDispatcher& events) : events_(events) {}

void WorldMapRegistry::SeedVanillaDestinations() {
    if (providers_.find(kVanillaProviderId) == providers_.end()) {
        providers_[kVanillaProviderId] = ProviderDescriptor{
            kVanillaProviderId,
            "MHGU Vanilla World Map",
            "1.4.0"
        };
    }
    // MHGU 1.4.0 stock sGameControl+0x4c location IDs:
    // 0 Hub (offline), 1 Bherna, 2 Kokoto, 3 Pokke, 4 Yukumo, 5 Palico Ranch, 6 Soaratorium, 7 Hunters' Pub
    AddVanillaDestination("vanilla:bherna", "Bherna Village", "Mountain village and Wycademy outpost.", 1, 520.0f, 340.0f, 10);
    AddVanillaDestination("vanilla:kokoto", "Kokoto Village", "Historic frontier village.", 2, 260.0f, 430.0f, 20);
    AddVanillaDestination("vanilla:pokke", "Pokke Village", "Snowbound mountain village.", 3, 290.0f, 180.0f, 30);
    AddVanillaDestination("vanilla:yukumo", "Yukumo Village", "Hot-spring village of the Misty Peaks.", 4, 810.0f, 260.0f, 40);
    AddVanillaDestination("vanilla:palico_ranch", "Palico Ranch", "Palico training and trading ranch.", 5, 580.0f, 460.0f, 50);
    AddVanillaDestination("vanilla:soaratorium", "Soaratorium", "Airship research base.", 6, 700.0f, 150.0f, 60);
    AddVanillaDestination("vanilla:hunters_pub", "Hunters' Pub", "G-Rank guild pub atop the Soaratorium.", 7, 860.0f, 150.0f, 70);
    AddVanillaDestination("vanilla:hunters_hub", "Hunters' Hub", "Offline/online Guild gathering hub.", 0, 920.0f, 390.0f, 80);
}

void WorldMapRegistry::AddVanillaDestination(const std::string& id,
                                             const std::string& name,
                                             const std::string& desc,
                                             uint8_t retail_loc,
                                             float x,
                                             float y,
                                             int32_t sort_order) {
    if (destinations_.find(id) != destinations_.end()) return;
    WorldMapDestination d;
    d.destination_id = id;
    d.provider_id = kVanillaProviderId;
    d.display_name = name;
    d.description = desc;
    d.destination_type = DestinationType::VanillaVillage;
    d.retail_location_id = retail_loc;
    d.map_position = MapPosition{x, y, 0, sort_order, MapCoordinateSpace::Design1280x720};
    d.unlock_conditions.always_satisfied = true;
    d.travel_conditions.always_satisfied = true;
    d.visibility_policy = VisibilityPolicy::AlwaysVisible;
    d.is_vanilla = true;
    destinations_[id] = std::move(d);
    insertion_order_.push_back(id);
}

bool WorldMapRegistry::IsVanillaReservedId(const std::string& destination_id) const noexcept {
    return destination_id.rfind("vanilla:", 0) == 0;
}

ErrorCode WorldMapRegistry::RegisterProvider(const ProviderDescriptor& provider) {
    if (!IsValidIdentifier(provider.provider_id) || provider.display_name.empty()) {
        return ErrorCode::InvalidArgument;
    }
    if (provider.provider_id == kVanillaProviderId) {
        return ErrorCode::ReservedVanillaId;
    }
    if (providers_.find(provider.provider_id) != providers_.end()) {
        return ErrorCode::AlreadyExists;
    }
    providers_[provider.provider_id] = provider;
    return ErrorCode::Ok;
}

ErrorCode WorldMapRegistry::UnregisterProvider(const std::string& provider_id,
                                               std::vector<std::string>* out_removed_destinations) {
    if (provider_id == kVanillaProviderId) {
        return ErrorCode::ReservedVanillaId;
    }
    auto pit = providers_.find(provider_id);
    if (pit == providers_.end()) {
        return ErrorCode::ProviderNotFound;
    }

    std::vector<std::string> to_remove;
    for (const auto& id : insertion_order_) {
        auto it = destinations_.find(id);
        if (it != destinations_.end() && it->second.provider_id == provider_id) {
            to_remove.push_back(id);
        }
    }

    for (const auto& id : to_remove) {
        destinations_.erase(id);
        insertion_order_.erase(
            std::remove(insertion_order_.begin(), insertion_order_.end(), id),
            insertion_order_.end());
        WorldMapEvent ev;
        ev.type = WorldMapEventType::DestinationUnregistered;
        ev.destination_id = id;
        ev.provider_id = provider_id;
        events_.Emit(ev);
    }

    if (out_removed_destinations) {
        *out_removed_destinations = std::move(to_remove);
    }
    providers_.erase(pit);
    return ErrorCode::Ok;
}

bool WorldMapRegistry::HasProvider(const std::string& provider_id) const {
    return providers_.find(provider_id) != providers_.end();
}

std::vector<ProviderDescriptor> WorldMapRegistry::GetProviders() const {
    std::vector<ProviderDescriptor> list;
    list.reserve(providers_.size());
    for (const auto& kv : providers_) {
        list.push_back(kv.second);
    }
    return list;
}

ValidationResult WorldMapRegistry::ValidateDestination(const WorldMapDestination& dest) const {
    if (!IsValidNamespacedId(dest.destination_id)) {
        return ValidationResult::Invalid(
            ErrorCode::InvalidArgument,
            "destination_id must be a valid namespaced ID (<namespace>:<id>)");
    }
    if (!IsValidIdentifier(dest.provider_id)) {
        return ValidationResult::Invalid(ErrorCode::InvalidArgument, "provider_id is invalid");
    }
    if (dest.display_name.empty()) {
        return ValidationResult::Invalid(ErrorCode::InvalidArgument, "display_name must not be empty");
    }
    if (dest.provider_id != kVanillaProviderId && IsVanillaReservedId(dest.destination_id)) {
        return ValidationResult::Invalid(
            ErrorCode::ReservedVanillaId,
            "Cannot register or modify destinations in the reserved 'vanilla:' namespace");
    }
    if (dest.is_vanilla && dest.provider_id != kVanillaProviderId) {
        return ValidationResult::Invalid(
            ErrorCode::ReservedVanillaId,
            "Non-vanilla providers cannot set is_vanilla=true");
    }

    const bool has_village = !dest.target_village_id.empty();
    const bool has_hub = !dest.target_gathering_hub_id.empty();
    const bool has_scene = !dest.target_scene_id.empty();
    const int target_count = (has_village ? 1 : 0) + (has_hub ? 1 : 0) + (has_scene ? 1 : 0);

    switch (dest.destination_type) {
        case DestinationType::VanillaVillage:
            if (target_count > 0) {
                return ValidationResult::Invalid(
                    ErrorCode::AmbiguousTarget,
                    "VanillaVillage cannot specify custom village, gathering hub, or standalone scene targets");
            }
            if (dest.retail_location_id > 7) {
                return ValidationResult::Invalid(
                    ErrorCode::InvalidArgument,
                    "VanillaVillage retail_location_id must be in range 0..7");
            }
            break;
        case DestinationType::CustomVillage:
            if (has_hub || has_scene) {
                return ValidationResult::Invalid(
                    ErrorCode::AmbiguousTarget,
                    "CustomVillage cannot set target_gathering_hub_id or target_scene_id (mutually exclusive)");
            }
            if (!has_village) {
                return ValidationResult::Invalid(
                    ErrorCode::InvalidArgument,
                    "CustomVillage requires target_village_id matching RmTownV1::key");
            }
            break;
        case DestinationType::CustomGatheringHub:
            if (has_village || has_scene) {
                return ValidationResult::Invalid(
                    ErrorCode::AmbiguousTarget,
                    "CustomGatheringHub cannot set target_village_id or target_scene_id (mutually exclusive)");
            }
            if (!has_hub) {
                return ValidationResult::Invalid(
                    ErrorCode::InvalidArgument,
                    "CustomGatheringHub requires target_gathering_hub_id matching CghApiV1 hub_id");
            }
            break;
        case DestinationType::StandaloneScene:
            if (has_village || has_hub) {
                return ValidationResult::Invalid(
                    ErrorCode::AmbiguousTarget,
                    "StandaloneScene cannot set target_village_id or target_gathering_hub_id (mutually exclusive)");
            }
            if (!has_scene) {
                return ValidationResult::Invalid(
                    ErrorCode::InvalidArgument,
                    "StandaloneScene requires target_scene_id");
            }
            break;
        default:
            return ValidationResult::Invalid(ErrorCode::InvalidArgument, "Unknown destination_type");
    }

    if (!dest.spawn_point_id.empty() && !dest.spawn_points.empty() &&
        dest.FindSpawnPoint(dest.spawn_point_id) == nullptr) {
        return ValidationResult::Invalid(
            ErrorCode::InvalidArgument,
            "spawn_point_id does not match any entry in spawn_points");
    }

    return ValidationResult::Valid();
}

ErrorCode WorldMapRegistry::RegisterDestination(const WorldMapDestination& dest) {
    if (!HasProvider(dest.provider_id)) {
        return ErrorCode::ProviderNotFound;
    }
    auto vr = ValidateDestination(dest);
    if (!vr.IsValid()) {
        return vr.code;
    }
    if (destinations_.find(dest.destination_id) != destinations_.end()) {
        return ErrorCode::AlreadyExists;
    }
    destinations_[dest.destination_id] = dest;
    insertion_order_.push_back(dest.destination_id);

    WorldMapEvent ev;
    ev.type = WorldMapEventType::DestinationRegistered;
    ev.destination_id = dest.destination_id;
    ev.provider_id = dest.provider_id;
    events_.Emit(ev);
    return ErrorCode::Ok;
}

ErrorCode WorldMapRegistry::UnregisterDestination(const std::string& destination_id,
                                                  const std::string& provider_id) {
    auto it = destinations_.find(destination_id);
    if (it == destinations_.end()) {
        return ErrorCode::NotFound;
    }
    if (it->second.is_vanilla || it->second.provider_id == kVanillaProviderId) {
        return ErrorCode::ReservedVanillaId;
    }
    if (!provider_id.empty() && it->second.provider_id != provider_id) {
        return ErrorCode::PermissionDenied;
    }
    const std::string owner = it->second.provider_id;
    destinations_.erase(it);
    insertion_order_.erase(
        std::remove(insertion_order_.begin(), insertion_order_.end(), destination_id),
        insertion_order_.end());

    WorldMapEvent ev;
    ev.type = WorldMapEventType::DestinationUnregistered;
    ev.destination_id = destination_id;
    ev.provider_id = owner;
    events_.Emit(ev);
    return ErrorCode::Ok;
}

const WorldMapDestination* WorldMapRegistry::GetDestination(const std::string& destination_id) const {
    auto it = destinations_.find(destination_id);
    return (it == destinations_.end()) ? nullptr : &it->second;
}

std::vector<WorldMapDestination> WorldMapRegistry::GetAllDestinations() const {
    std::vector<WorldMapDestination> result;
    result.reserve(destinations_.size());
    for (const auto& id : insertion_order_) {
        auto it = destinations_.find(id);
        if (it != destinations_.end()) {
            result.push_back(it->second);
        }
    }
    return result;
}

std::vector<WorldMapDestination> WorldMapRegistry::GetDestinationsByProvider(const std::string& provider_id) const {
    std::vector<WorldMapDestination> result;
    for (const auto& id : insertion_order_) {
        auto it = destinations_.find(id);
        if (it != destinations_.end() && it->second.provider_id == provider_id) {
            result.push_back(it->second);
        }
    }
    return result;
}

ErrorCode WorldMapRegistry::UpdateDestination(const WorldMapDestination& dest) {
    auto it = destinations_.find(dest.destination_id);
    if (it == destinations_.end()) {
        return ErrorCode::NotFound;
    }
    if (it->second.is_vanilla || it->second.provider_id == kVanillaProviderId) {
        return ErrorCode::ReservedVanillaId;
    }
    if (it->second.provider_id != dest.provider_id) {
        return ErrorCode::PermissionDenied;
    }
    auto vr = ValidateDestination(dest);
    if (!vr.IsValid()) {
        return vr.code;
    }
    it->second = dest;

    WorldMapEvent ev;
    ev.type = WorldMapEventType::DestinationUpdated;
    ev.destination_id = dest.destination_id;
    ev.provider_id = dest.provider_id;
    events_.Emit(ev);
    return ErrorCode::Ok;
}

ErrorCode WorldMapRegistry::SetDestinationVisibility(const std::string& destination_id,
                                                     VisibilityPolicy policy,
                                                     const std::string& provider_id) {
    auto it = destinations_.find(destination_id);
    if (it == destinations_.end()) {
        return ErrorCode::NotFound;
    }
    if (it->second.is_vanilla) {
        return ErrorCode::ReservedVanillaId;
    }
    if (!provider_id.empty() && it->second.provider_id != provider_id) {
        return ErrorCode::PermissionDenied;
    }
    it->second.visibility_policy = policy;

    WorldMapEvent ev;
    ev.type = WorldMapEventType::DestinationUpdated;
    ev.destination_id = destination_id;
    ev.provider_id = it->second.provider_id;
    events_.Emit(ev);
    return ErrorCode::Ok;
}

ErrorCode WorldMapRegistry::SetDestinationUnlocked(const std::string& destination_id,
                                                   bool unlocked,
                                                   const std::string& provider_id) {
    auto it = destinations_.find(destination_id);
    if (it == destinations_.end()) {
        return ErrorCode::NotFound;
    }
    if (it->second.is_vanilla) {
        return ErrorCode::ReservedVanillaId;
    }
    if (!provider_id.empty() && it->second.provider_id != provider_id) {
        return ErrorCode::PermissionDenied;
    }
    it->second.unlocked_override = unlocked;

    WorldMapEvent ev;
    ev.type = WorldMapEventType::DestinationUnlockChanged;
    ev.destination_id = destination_id;
    ev.provider_id = it->second.provider_id;
    ev.unlocked = unlocked;
    events_.Emit(ev);
    return ErrorCode::Ok;
}

bool WorldMapRegistry::HasDestination(const std::string& destination_id) const {
    return destinations_.find(destination_id) != destinations_.end();
}

const WorldMapDestination* WorldMapRegistry::FindVanillaByRetailLocation(uint8_t retail_location_id) const {
    for (const auto& kv : destinations_) {
        if (kv.second.is_vanilla && kv.second.retail_location_id == retail_location_id) {
            return &kv.second;
        }
    }
    return nullptr;
}

const WorldMapDestination* WorldMapRegistry::FindByVillageKey(const std::string& village_key) const {
    if (village_key.empty()) return nullptr;
    for (const auto& kv : destinations_) {
        if (kv.second.destination_type == DestinationType::CustomVillage &&
            kv.second.target_village_id == village_key) {
            return &kv.second;
        }
    }
    return nullptr;
}

const WorldMapDestination* WorldMapRegistry::FindByGatheringHubId(const std::string& hub_id) const {
    if (hub_id.empty()) return nullptr;
    for (const auto& kv : destinations_) {
        if (kv.second.destination_type == DestinationType::CustomGatheringHub &&
            kv.second.target_gathering_hub_id == hub_id) {
            return &kv.second;
        }
    }
    return nullptr;
}

size_t WorldMapRegistry::CustomDestinationCount() const noexcept {
    size_t count = 0;
    for (const auto& kv : destinations_) {
        if (!kv.second.is_vanilla) ++count;
    }
    return count;
}

void WorldMapRegistry::Clear() {
    providers_.clear();
    destinations_.clear();
    insertion_order_.clear();
}

} // namespace CustomWorldMap
