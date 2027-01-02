#include "CustomWorldMap/WorldMapUiExtension.hpp"

#include "mod_native.h"

#include <algorithm>
#include <cmath>

namespace CustomWorldMap {

WorldMapUiExtension::WorldMapUiExtension(WorldMapRegistry& registry, WorldMapTravelManager& travel)
    : registry_(registry), travel_(travel) {}

void WorldMapUiExtension::SetPageSize(size_t page_size) {
    page_size_ = (page_size == 0) ? 1 : page_size;
    current_page_ = 0;
    scroll_offset_ = 0;
}

size_t WorldMapUiExtension::TotalPages(size_t total_visible_items) const noexcept {
    if (total_visible_items == 0 || page_size_ == 0) return 1;
    return (total_visible_items + page_size_ - 1) / page_size_;
}

void WorldMapUiExtension::NextPage() {
    ++current_page_;
    scroll_offset_ = current_page_ * page_size_;
}

void WorldMapUiExtension::PrevPage() {
    if (current_page_ > 0) --current_page_;
    scroll_offset_ = current_page_ * page_size_;
}

void WorldMapUiExtension::SetPage(size_t page) {
    current_page_ = page;
    scroll_offset_ = current_page_ * page_size_;
}

void WorldMapUiExtension::SetScrollOffset(size_t offset) {
    scroll_offset_ = offset;
    current_page_ = (page_size_ > 0) ? (offset / page_size_) : 0;
}

void WorldMapUiExtension::SelectDestination(const std::string& destination_id) {
    selected_destination_id_ = destination_id;
}

WorldMapUiSnapshot WorldMapUiExtension::BuildSnapshot(const RuntimeProgressionSnapshot& snap) const {
    WorldMapUiSnapshot out;
    out.page_size = page_size_;
    out.selected_destination_id = selected_destination_id_;

    auto all = registry_.GetAllDestinations();
    std::stable_sort(all.begin(), all.end(),
                     [](const WorldMapDestination& a, const WorldMapDestination& b) {
                         if (a.map_position.layer != b.map_position.layer) {
                             return a.map_position.layer < b.map_position.layer;
                         }
                         if (a.map_position.sort_order != b.map_position.sort_order) {
                             return a.map_position.sort_order < b.map_position.sort_order;
                         }
                         return a.destination_id < b.destination_id;
                     });

    for (const auto& dest : all) {
        const auto unlock_res = travel_.EvaluateUnlock(dest, snap);
        const bool unlocked = unlock_res.satisfied;

        bool visible = true;
        switch (dest.visibility_policy) {
            case VisibilityPolicy::AlwaysVisible:
                visible = true;
                break;
            case VisibilityPolicy::VisibleWhenUnlocked:
                visible = unlocked;
                break;
            case VisibilityPolicy::VisibleAsLockedPlaceholder:
                visible = true;
                break;
            case VisibilityPolicy::Hidden:
                visible = false;
                break;
        }
        if (!visible) continue;

        const auto travel_res = travel_.EvaluateTravel(dest, snap);

        WorldMapMarkerView m;
        m.destination_id = dest.destination_id;
        m.provider_id = dest.provider_id;
        m.display_name = dest.display_name;
        m.description = dest.description;
        m.destination_type = dest.destination_type;
        m.position = dest.map_position;
        m.icon_resource = dest.icon_resource;
        auto tex_it = icon_textures_.find(dest.destination_id);
        if (tex_it != icon_textures_.end()) {
            m.icon_resource.texture_handle = tex_it->second.handle;
        }
        m.visible = true;
        m.unlocked = unlocked;
        m.travelable = travel_res.satisfied;
        m.is_vanilla = dest.is_vanilla;
        m.selected = (dest.destination_id == selected_destination_id_);
        if (!unlocked) {
            m.locked_reason = unlock_res.FirstReason();
        } else if (!travel_res.satisfied) {
            m.locked_reason = travel_res.FirstReason();
        }
        out.markers.push_back(std::move(m));
    }

    out.total_pages = TotalPages(out.markers.size());
    out.current_page = std::min(current_page_, out.total_pages - 1);
    out.scroll_offset = std::min(scroll_offset_,
                                 out.markers.empty() ? 0 : out.markers.size() - 1);
    return out;
}

std::vector<WorldMapMarkerView> WorldMapUiExtension::GetPageItems(const WorldMapUiSnapshot& snapshot) const {
    std::vector<WorldMapMarkerView> page;
    if (snapshot.markers.empty() || page_size_ == 0) return page;
    const size_t start = std::min(snapshot.scroll_offset, snapshot.markers.size());
    const size_t end = std::min(start + page_size_, snapshot.markers.size());
    for (size_t i = start; i < end; ++i) {
        page.push_back(snapshot.markers[i]);
    }
    return page;
}

std::string WorldMapUiExtension::HitTestMarker(float screen_x,
                                               float screen_y,
                                               float screen_w,
                                               float screen_h,
                                               const RuntimeProgressionSnapshot& snap) const {
    if (screen_w <= 0.0f || screen_h <= 0.0f) return {};
    const auto ui = BuildSnapshot(snap);
    const float sx = screen_w / kDesignWidth;
    const float sy = screen_h / kDesignHeight;
    const float hit_r = kMarkerHitRadius * std::max(sx, sy);
    const float hit_r2 = hit_r * hit_r;

    for (auto it = ui.markers.rbegin(); it != ui.markers.rend(); ++it) {
        float mx = (it->position.coordinate_space == MapCoordinateSpace::Normalized)
                       ? (it->position.x * screen_w)
                       : (it->position.x * sx);
        float my = (it->position.coordinate_space == MapCoordinateSpace::Normalized)
                       ? (it->position.y * screen_h)
                       : (it->position.y * sy);
        const float dx = screen_x - mx;
        const float dy = screen_y - my;
        if ((dx * dx + dy * dy) <= hit_r2) {
            return it->destination_id;
        }
    }
    return {};
}

bool WorldMapUiExtension::QueueTravelFromUi(const std::string& destination_id) {
    if (destination_id.empty()) return false;
    selected_destination_id_ = destination_id;
    queued_travel_destination_id_ = destination_id;
    return true;
}

ErrorCode WorldMapUiExtension::ConsumeQueuedTravel() {
    if (queued_travel_destination_id_.empty()) {
        return ErrorCode::NotFound;
    }
    TravelRequest req;
    req.destination_id = std::move(queued_travel_destination_id_);
    queued_travel_destination_id_.clear();
    return travel_.RequestTravel(req);
}

int32_t WorldMapUiExtension::EnsureIconTexture(const std::string& destination_id,
                                               const std::string& provider_id,
                                               const std::string& asset_path) {
    if (!bridge_ || asset_path.empty()) return 0;
    auto it = icon_textures_.find(destination_id);
    if (it != icon_textures_.end() && it->second.handle > 0) {
        return it->second.handle;
    }
    const int32_t handle = bridge_->LoadUiTexture(asset_path);
    if (handle > 0) {
        icon_textures_[destination_id] = TextureEntry{provider_id, handle};
    }
    return handle;
}

void WorldMapUiExtension::ReleaseProviderTextures(const std::string& provider_id) {
    for (auto it = icon_textures_.begin(); it != icon_textures_.end();) {
        if (it->second.provider_id == provider_id) {
            if (bridge_ && it->second.handle > 0) {
                bridge_->DestroyUiTexture(it->second.handle);
            }
            it = icon_textures_.erase(it);
        } else {
            ++it;
        }
    }
}

void WorldMapUiExtension::ReleaseAllTextures() {
    for (auto& kv : icon_textures_) {
        if (bridge_ && kv.second.handle > 0) {
            bridge_->DestroyUiTexture(kv.second.handle);
        }
    }
    icon_textures_.clear();
}

void WorldMapUiExtension::RenderHud(const RmHudFrame* frame,
                                    const RuntimeProgressionSnapshot& snap) const {
    if (!frame || !snap.world_map_open || !frame->menu_open) return;

    const float sx = frame->width / kDesignWidth;
    const float sy = frame->height / kDesignHeight;
    const auto ui = BuildSnapshot(snap);

    // Draw composable custom destination markers (vanilla rows stay untouched)
    for (const auto& m : ui.markers) {
        if (m.is_vanilla) continue;
        const float mx = (m.position.coordinate_space == MapCoordinateSpace::Normalized)
                             ? (m.position.x * frame->width)
                             : (m.position.x * sx);
        const float my = (m.position.coordinate_space == MapCoordinateSpace::Normalized)
                             ? (m.position.y * frame->height)
                             : (m.position.y * sy);
        const uint32_t marker_col = !m.unlocked
                                        ? 0x7A7A7AE0u
                                        : (m.travelable ? 0xE8C26AFFu : 0x5588AAFFu);
        if (frame->circle) {
            frame->circle(mx, my, 12.0f * std::min(sx, sy), marker_col);
        }
        if (m.icon_resource.texture_handle > 0 && frame->image) {
            const float half = 16.0f * std::min(sx, sy);
            frame->image(m.icon_resource.texture_handle,
                         mx - half, my - half, mx + half, my + half,
                         0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFFu);
        }
        if (frame->text) {
            frame->text(mx + 16.0f * sx, my - 8.0f * sy, 16.0f * sy,
                        m.unlocked ? 0xFFFFFFFFu : 0xB0B0B0FFu, m.display_name.c_str());
        }
    }

    // Draw paginated/scrollable side list for multi-provider scalability
    const float list_x = 960.0f * sx;
    const float list_y = 140.0f * sy;
    const float list_w = 290.0f * sx;
    const float row_h = 54.0f * sy;
    const auto items = GetPageItems(ui);
    const float list_h = (static_cast<float>(items.size()) * row_h) + 46.0f * sy;

    if (frame->rect) {
        frame->rect(list_x, list_y, list_x + list_w, list_y + list_h, 0x101820D8u, 8.0f);
    }
    if (frame->text) {
        const std::string header = "Destinations (" + std::to_string(ui.current_page + 1) +
                                   "/" + std::to_string(ui.total_pages) + ")";
        frame->text(list_x + 12.0f * sx, list_y + 10.0f * sy, 16.0f * sy, 0xE8C26AFFu, header.c_str());
    }

    float ry = list_y + 36.0f * sy;
    for (const auto& item : items) {
        const uint32_t bg = item.selected ? 0x2B3F56E0u : 0x1A2430B8u;
        if (frame->rect) {
            frame->rect(list_x + 8.0f * sx, ry, list_x + list_w - 8.0f * sx, ry + row_h - 6.0f * sy, bg, 6.0f);
        }
        if (frame->text) {
            const uint32_t name_col = item.unlocked ? 0xFFFFFFFFu : 0x999999FFu;
            const std::string status = !item.unlocked
                                           ? ("[Locked] " + item.locked_reason)
                                           : (item.travelable ? "Ready" : item.locked_reason);
            frame->text(list_x + 16.0f * sx, ry + 6.0f * sy, 15.0f * sy, name_col, item.display_name.c_str());
            frame->text(list_x + 16.0f * sx, ry + 26.0f * sy, 12.0f * sy,
                        item.travelable ? 0x80E0A0FFu : 0xC09070FFu, status.c_str());
        }
        ry += row_h;
    }
}

void WorldMapUiExtension::Clear() {
    ReleaseAllTextures();
    selected_destination_id_.clear();
    queued_travel_destination_id_.clear();
    current_page_ = 0;
    scroll_offset_ = 0;
}

} // namespace CustomWorldMap
