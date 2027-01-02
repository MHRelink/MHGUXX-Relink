#pragma once

#include "CustomWorldMap/DestinationTypes.hpp"
#include "CustomWorldMap/EventDispatcher.hpp"
#include "CustomWorldMap/Types.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace CustomWorldMap {

class WorldMapRegistry {
public:
    static constexpr const char* kVanillaProviderId = "vanilla";

    explicit WorldMapRegistry(EventDispatcher& events);

    void SeedVanillaDestinations();

    // Provider lifecycle & isolation
    ErrorCode RegisterProvider(const ProviderDescriptor& provider);
    ErrorCode UnregisterProvider(const std::string& provider_id,
                                 std::vector<std::string>* out_removed_destinations = nullptr);
    bool HasProvider(const std::string& provider_id) const;
    std::vector<ProviderDescriptor> GetProviders() const;
    size_t ProviderCount() const noexcept { return providers_.size(); }

    // Destination Registry API
    ValidationResult ValidateDestination(const WorldMapDestination& dest) const;
    ErrorCode RegisterDestination(const WorldMapDestination& dest);
    ErrorCode UnregisterDestination(const std::string& destination_id,
                                    const std::string& provider_id = {});
    const WorldMapDestination* GetDestination(const std::string& destination_id) const;
    std::vector<WorldMapDestination> GetAllDestinations() const;
    std::vector<WorldMapDestination> GetDestinationsByProvider(const std::string& provider_id) const;
    ErrorCode UpdateDestination(const WorldMapDestination& dest);
    ErrorCode SetDestinationVisibility(const std::string& destination_id,
                                       VisibilityPolicy policy,
                                       const std::string& provider_id = {});
    ErrorCode SetDestinationUnlocked(const std::string& destination_id,
                                     bool unlocked,
                                     const std::string& provider_id = {});

    bool HasDestination(const std::string& destination_id) const;
    const WorldMapDestination* FindVanillaByRetailLocation(uint8_t retail_location_id) const;
    const WorldMapDestination* FindByVillageKey(const std::string& village_key) const;
    const WorldMapDestination* FindByGatheringHubId(const std::string& hub_id) const;
    size_t DestinationCount() const noexcept { return destinations_.size(); }
    size_t CustomDestinationCount() const noexcept;

    void Clear();

private:
    bool IsVanillaReservedId(const std::string& destination_id) const noexcept;
    void AddVanillaDestination(const std::string& id,
                               const std::string& name,
                               const std::string& desc,
                               uint8_t retail_loc,
                               float x,
                               float y,
                               int32_t sort_order);

    EventDispatcher& events_;
    std::unordered_map<std::string, ProviderDescriptor> providers_;
    std::unordered_map<std::string, WorldMapDestination> destinations_;
    std::vector<std::string> insertion_order_;
};

} // namespace CustomWorldMap
