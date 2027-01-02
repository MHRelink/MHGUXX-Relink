#include "CustomQuestCommission/QuestRegistry.hpp"

#include <algorithm>
#include <sstream>

namespace CustomQuestCommission {

const char* QuestTypeToString(QuestType type) noexcept {
    switch (type) {
        case QuestType::Hunt: return "hunt";
        case QuestType::Slay: return "slay";
        case QuestType::Capture: return "capture";
        case QuestType::Gather: return "gather";
        case QuestType::Delivery: return "delivery";
        case QuestType::MultiTarget: return "multi_target";
        case QuestType::Arena: return "arena";
        case QuestType::Training: return "training";
        case QuestType::SpecialPermit: return "special_permit";
        case QuestType::Custom: return "custom";
    }
    return "custom";
}

const char* QuestCategoryToString(QuestCategory category) noexcept {
    switch (category) {
        case QuestCategory::Village: return "village";
        case QuestCategory::Hub: return "hub";
        case QuestCategory::Arena: return "arena";
        case QuestCategory::Training: return "training";
        case QuestCategory::SpecialPermit: return "special_permit";
        case QuestCategory::Event: return "event";
        case QuestCategory::Custom: return "custom";
    }
    return "custom";
}

const char* RankTierToString(RankTier tier) noexcept {
    switch (tier) {
        case RankTier::Low: return "low";
        case RankTier::High: return "high";
        case RankTier::GRank: return "g_rank";
        case RankTier::Special: return "special";
    }
    return "low";
}

namespace {

const char* ToRelinkCategory(QuestCategory category) noexcept {
    switch (category) {
        case QuestCategory::Village: return "village";
        case QuestCategory::Hub:
        case QuestCategory::Event:
        case QuestCategory::Custom: return "hub";
        case QuestCategory::Arena: return "arena";
        case QuestCategory::Training: return "training";
        case QuestCategory::SpecialPermit: return "special_permit";
    }
    return "hub";
}

uint8_t ClampRelinkStar(QuestCategory category, uint8_t stars) noexcept {
    switch (category) {
        case QuestCategory::Village:
            return (stars >= 1 && stars <= 10) ? stars : 1;
        case QuestCategory::Hub:
        case QuestCategory::Event:
        case QuestCategory::Custom:
            if ((stars >= 1 && stars <= 7) || (stars >= 11 && stars <= 14)) return stars;
            return 1;
        case QuestCategory::Arena:
            return 0;
        case QuestCategory::Training:
            return (stars >= 1 && stars <= 3) ? stars : 1;
        case QuestCategory::SpecialPermit:
            return (stars >= 1 && stars <= 18) ? stars : 1;
    }
    return 1;
}

} // namespace

ErrorCode QuestRegistry::ValidateDescriptor(const QuestDescriptor& d) {
    if (!ValidateNamespacedId(d.quest_id) && !IsValidIdentifier(d.quest_id)) {
        return ErrorCode::InvalidArgument;
    }
    if (!IsValidIdentifier(d.provider_id)) {
        return ErrorCode::InvalidArgument;
    }
    if (d.display_name.empty()) {
        return ErrorCode::InvalidArgument;
    }
    if (d.time_limit == 0 || d.player_limit == 0 || d.player_limit > 4) {
        return ErrorCode::InvalidArgument;
    }
    if (d.native_quest_binding.native_quest_id != 0 &&
        !IsCustomNativeQuestId(d.native_quest_binding.native_quest_id)) {
        return ErrorCode::RetailIdProtected;
    }
    if (d.native_quest_binding.required_map_id != 0 &&
        (d.native_quest_binding.required_map_id < 28 || d.native_quest_binding.required_map_id > 99)) {
        return ErrorCode::InvalidArgument;
    }
    return ErrorCode::Ok;
}

ErrorCode QuestRegistry::RegisterQuest(const QuestDescriptor& descriptor) {
    const ErrorCode vc = ValidateDescriptor(descriptor);
    if (vc != ErrorCode::Ok) return vc;

    if (quests_.find(descriptor.quest_id) != quests_.end()) {
        return ErrorCode::AlreadyExists;
    }
    const uint32_t nid = descriptor.native_quest_binding.native_quest_id;
    if (nid != 0 && native_id_index_.find(nid) != native_id_index_.end()) {
        return ErrorCode::AlreadyExists;
    }
    quests_.emplace(descriptor.quest_id, descriptor);
    if (nid != 0) {
        native_id_index_.emplace(nid, descriptor.quest_id);
    }
    return ErrorCode::Ok;
}

ErrorCode QuestRegistry::UnregisterQuest(const std::string& quest_id, const std::string& provider_id) {
    auto it = quests_.find(quest_id);
    if (it == quests_.end()) {
        return ErrorCode::NotFound;
    }
    if (!provider_id.empty() && it->second.provider_id != provider_id) {
        return ErrorCode::ProviderOwnershipMismatch;
    }
    const uint32_t nid = it->second.native_quest_binding.native_quest_id;
    if (nid != 0) {
        native_id_index_.erase(nid);
    }
    quests_.erase(it);
    return ErrorCode::Ok;
}

ErrorCode QuestRegistry::UpdateQuestDescription(const std::string& quest_id,
                                                const std::string& display_name,
                                                const std::string& description,
                                                const std::string& provider_id) {
    auto it = quests_.find(quest_id);
    if (it == quests_.end()) {
        return ErrorCode::NotFound;
    }
    if (!provider_id.empty() && it->second.provider_id != provider_id) {
        return ErrorCode::ProviderOwnershipMismatch;
    }
    if (display_name.empty()) {
        return ErrorCode::InvalidArgument;
    }
    it->second.display_name = display_name;
    it->second.description = description;
    return ErrorCode::Ok;
}

ErrorCode QuestRegistry::UpdateQuest(const QuestDescriptor& descriptor) {
    const ErrorCode vc = ValidateDescriptor(descriptor);
    if (vc != ErrorCode::Ok) return vc;

    auto it = quests_.find(descriptor.quest_id);
    if (it == quests_.end()) {
        return ErrorCode::NotFound;
    }
    if (it->second.provider_id != descriptor.provider_id) {
        return ErrorCode::ProviderOwnershipMismatch;
    }
    const uint32_t old_nid = it->second.native_quest_binding.native_quest_id;
    const uint32_t new_nid = descriptor.native_quest_binding.native_quest_id;
    if (new_nid != old_nid) {
        if (new_nid != 0 && native_id_index_.find(new_nid) != native_id_index_.end()) {
            return ErrorCode::AlreadyExists;
        }
        if (old_nid != 0) native_id_index_.erase(old_nid);
        if (new_nid != 0) native_id_index_.emplace(new_nid, descriptor.quest_id);
    }
    it->second = descriptor;
    return ErrorCode::Ok;
}

bool QuestRegistry::HasQuest(const std::string& quest_id) const noexcept {
    return quests_.find(quest_id) != quests_.end();
}

const QuestDescriptor* QuestRegistry::GetQuest(const std::string& quest_id) const noexcept {
    auto it = quests_.find(quest_id);
    return it == quests_.end() ? nullptr : &it->second;
}

const QuestDescriptor* QuestRegistry::FindByNativeQuestId(uint32_t native_quest_id) const noexcept {
    auto idx = native_id_index_.find(native_quest_id);
    if (idx == native_id_index_.end()) return nullptr;
    return GetQuest(idx->second);
}

std::vector<QuestDescriptor> QuestRegistry::ListAll() const {
    std::vector<QuestDescriptor> out;
    out.reserve(quests_.size());
    for (const auto& kv : quests_) {
        out.push_back(kv.second);
    }
    std::sort(out.begin(), out.end(), [](const QuestDescriptor& a, const QuestDescriptor& b) {
        return a.quest_id < b.quest_id;
    });
    return out;
}

std::vector<QuestDescriptor> QuestRegistry::Query(
    const QuestQueryFilter& filter,
    const std::unordered_map<std::string, QuestRuntimeState>* states) const {
    std::vector<QuestDescriptor> out;
    for (const auto& kv : quests_) {
        const QuestDescriptor& q = kv.second;
        if (!filter.provider_id.empty() && q.provider_id != filter.provider_id) continue;
        if (filter.filter_category && q.category != filter.category) continue;
        if (filter.filter_type && q.quest_type != filter.quest_type) continue;
        if (filter.filter_tier && q.rank.tier != filter.tier) continue;
        if (filter.stars != 0 && q.rank.stars != filter.stars) continue;
        if (states && (filter.filter_unlocked || filter.filter_state)) {
            auto sit = states->find(q.quest_id);
            if (sit == states->end()) continue;
            if (filter.filter_unlocked && sit->second.unlocked != filter.unlocked_only) continue;
            if (filter.filter_state && sit->second.state != filter.state) continue;
        }
        out.push_back(q);
    }
    std::sort(out.begin(), out.end(), [](const QuestDescriptor& a, const QuestDescriptor& b) {
        return a.quest_id < b.quest_id;
    });
    return out;
}

size_t QuestRegistry::RemoveByProvider(const std::string& provider_id) {
    size_t removed = 0;
    for (auto it = quests_.begin(); it != quests_.end();) {
        if (it->second.provider_id == provider_id) {
            const uint32_t nid = it->second.native_quest_binding.native_quest_id;
            if (nid != 0) native_id_index_.erase(nid);
            it = quests_.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}

void QuestRegistry::Clear() {
    quests_.clear();
    native_id_index_.clear();
}

std::string QuestRegistry::BuildRelinkContentJson() const {
    std::vector<QuestDescriptor> sorted = ListAll();
    std::ostringstream os;
    os << "{\"quests\":[";
    bool first = true;
    for (const auto& q : sorted) {
        const auto& b = q.native_quest_binding;
        if (!b.auto_register_content || !IsCustomNativeQuestId(b.native_quest_id)) {
            continue;
        }
        if (!first) os << ",";
        first = false;
        os << "{\"quest_id\":" << b.native_quest_id
           << ",\"category\":\"" << ToRelinkCategory(q.category) << "\""
           << ",\"star\":" << static_cast<unsigned>(ClampRelinkStar(q.category, q.rank.stars))
           << ",\"prowler\":" << (b.prowler ? "true" : "false")
           << ",\"group\":[" << static_cast<unsigned>(b.group[0]) << ","
           << static_cast<unsigned>(b.group[1]) << ","
           << static_cast<unsigned>(b.group[2]) << "]";
        if (q.unlock_conditions.always_unlocked) {
            os << ",\"unlock\":{\"kind\":\"always\"}";
        } else if (q.unlock_conditions.mirror_native_quest_id != 0) {
            os << ",\"unlock\":{\"kind\":\"mirror\",\"quest_id\":"
               << q.unlock_conditions.mirror_native_quest_id << "}";
        } else {
            os << ",\"unlock\":{\"kind\":\"locked\"}";
        }
        if (b.required_map_id >= 28 && b.required_map_id <= 99) {
            os << ",\"required_map\":" << static_cast<unsigned>(b.required_map_id);
        }
        if (b.player_start_area >= 0) {
            os << ",\"player_start_area\":" << static_cast<int>(b.player_start_area);
        }
        if (!b.required_species.empty()) {
            os << ",\"required_species\":[";
            for (size_t i = 0; i < b.required_species.size(); ++i) {
                if (i > 0) os << ",";
                os << b.required_species[i];
            }
            os << "]";
        }
        os << "}";
    }
    os << "]}";
    return os.str();
}

} // namespace CustomQuestCommission
