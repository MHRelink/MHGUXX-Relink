#pragma once

#include "CustomWorldMap/DestinationTypes.hpp"
#include "CustomWorldMap/NativeWorldMapBridge.hpp"
#include "CustomWorldMap/Types.hpp"
#include "CustomWorldMap/WorldMapRegistry.hpp"
#include "CustomWorldMap/WorldMapTravel.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct RmHudFrame;

namespace CustomWorldMap {

struct WorldMapMarkerView {
    std::string destination_id;
    std::string provider_id;
    std::string display_name;
    std::string description;
    DestinationType destination_type = DestinationType::CustomVillage;
    MapPosition position{};
    IconResource icon_resource{};
    bool visible = true;
    bool unlocked = true;
    bool travelable = true;
    bool is_vanilla = false;
    bool selected = false;
    std::string locked_reason;
};

struct WorldMapUiSnapshot {
    std::vector<WorldMapMarkerView> markers;
    size_t page_size = 6;
    size_t current_page = 0;
    size_t total_pages = 1;
    size_t scroll_offset = 0;
    std::string selected_destination_id;
};

// Composable, non-destructive UI extension layer.
// Never overwrites vanilla map assets; renders overlay markers and a paginated/scrollable list
// using RmHudFrame primitives when the world map is open.
class WorldMapUiExtension {
public:
    static constexpr float kDesignWidth = 1280.0f;
    static constexpr float kDesignHeight = 720.0f;
    static constexpr float kMarkerHitRadius = 24.0f;

    WorldMapUiExtension(WorldMapRegistry& registry, WorldMapTravelManager& travel);

    void SetHostBridge(IWorldMapHostBridge* bridge) noexcept { bridge_ = bridge; }

    // Pagination & scrolling for multi-provider capacity scalability
    void SetPageSize(size_t page_size);
    size_t PageSize() const noexcept { return page_size_; }
    size_t CurrentPage() const noexcept { return current_page_; }
    size_t TotalPages(size_t total_visible_items) const noexcept;
    void NextPage();
    void PrevPage();
    void SetPage(size_t page);
    void SetScrollOffset(size_t offset);
    size_t ScrollOffset() const noexcept { return scroll_offset_; }

    void SelectDestination(const std::string& destination_id);
    const std::string& SelectedDestinationId() const noexcept { return selected_destination_id_; }

    // Build view model snapshot without mutating game state
    WorldMapUiSnapshot BuildSnapshot(const RuntimeProgressionSnapshot& snap) const;
    std::vector<WorldMapMarkerView> GetPageItems(const WorldMapUiSnapshot& snapshot) const;

    // Input hit-testing and deferred travel queueing (never calls scene transition inside draw callback)
    std::string HitTestMarker(float screen_x,
                              float screen_y,
                              float screen_w,
                              float screen_h,
                              const RuntimeProgressionSnapshot& snap) const;
    bool QueueTravelFromUi(const std::string& destination_id);
    bool HasQueuedTravel() const noexcept { return !queued_travel_destination_id_.empty(); }
    ErrorCode ConsumeQueuedTravel();

    // Texture lifecycle helpers (per-provider cleanup supported)
    int32_t EnsureIconTexture(const std::string& destination_id,
                              const std::string& provider_id,
                              const std::string& asset_path);
    void ReleaseProviderTextures(const std::string& provider_id);
    void ReleaseAllTextures();

    // Draw callback using RmHudFrame primitives
    void RenderHud(const RmHudFrame* frame, const RuntimeProgressionSnapshot& snap) const;

    void Clear();

private:
    struct TextureEntry {
        std::string provider_id;
        int32_t handle = 0;
    };

    WorldMapRegistry& registry_;
    WorldMapTravelManager& travel_;
    IWorldMapHostBridge* bridge_ = nullptr;

    size_t page_size_ = 6;
    size_t current_page_ = 0;
    size_t scroll_offset_ = 0;
    std::string selected_destination_id_;
    std::string queued_travel_destination_id_;
    std::unordered_map<std::string, TextureEntry> icon_textures_;
};

} // namespace CustomWorldMap
