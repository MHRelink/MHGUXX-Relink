#include "CustomQuestCommission/CommissionRegistry.hpp"

#include <algorithm>

namespace CustomQuestCommission {

const char* CommissionTypeToString(CommissionType type) noexcept {
    switch (type) {
        case CommissionType::NpcHunt: return "npc_hunt";
        case CommissionType::NpcCapture: return "npc_capture";
        case CommissionType::NpcSlay: return "npc_slay";
        case CommissionType::NpcGather: return "npc_gather";
        case CommissionType::NpcDelivery: return "npc_delivery";
        case CommissionType::NpcInvestigation: return "npc_investigation";
        case CommissionType::Facility: return "facility";
        case CommissionType::Story: return "story";
        case CommissionType::Special: return "special";
        case CommissionType::MultiStage: return "multi_stage";
        case CommissionType::OneTime: return "one_time";
        case CommissionType::Repeatable: return "repeatable";
    }
    return "special";
}

ErrorCode CommissionRegistry::ValidateDescriptor(const CommissionDescriptor& d) {
    if (!ValidateNamespacedId(d.commission_id) && !IsValidIdentifier(d.commission_id)) {
        return ErrorCode::InvalidArgument;
    }
    if (!IsValidIdentifier(d.provider_id) || d.issuer_npc_id.empty() || d.display_name.empty()) {
        return ErrorCode::InvalidArgument;
    }
    return ErrorCode::Ok;
}

ErrorCode CommissionRegistry::RegisterCommission(const CommissionDescriptor& descriptor) {
    const ErrorCode vc = ValidateDescriptor(descriptor);
    if (vc != ErrorCode::Ok) return vc;
    if (commissions_.find(descriptor.commission_id) != commissions_.end()) {
        return ErrorCode::AlreadyExists;
    }
    commissions_.emplace(descriptor.commission_id, descriptor);
    return ErrorCode::Ok;
}

ErrorCode CommissionRegistry::UnregisterCommission(const std::string& commission_id, const std::string& provider_id) {
    auto it = commissions_.find(commission_id);
    if (it == commissions_.end()) {
        return ErrorCode::NotFound;
    }
    if (!provider_id.empty() && it->second.provider_id != provider_id) {
        return ErrorCode::ProviderOwnershipMismatch;
    }
    commissions_.erase(it);
    return ErrorCode::Ok;
}

ErrorCode CommissionRegistry::UpdateCommission(const CommissionDescriptor& descriptor) {
    const ErrorCode vc = ValidateDescriptor(descriptor);
    if (vc != ErrorCode::Ok) return vc;
    auto it = commissions_.find(descriptor.commission_id);
    if (it == commissions_.end()) {
        return ErrorCode::NotFound;
    }
    if (it->second.provider_id != descriptor.provider_id) {
        return ErrorCode::ProviderOwnershipMismatch;
    }
    it->second = descriptor;
    return ErrorCode::Ok;
}

bool CommissionRegistry::HasCommission(const std::string& commission_id) const noexcept {
    return commissions_.find(commission_id) != commissions_.end();
}

const CommissionDescriptor* CommissionRegistry::GetCommission(const std::string& commission_id) const noexcept {
    auto it = commissions_.find(commission_id);
    return it == commissions_.end() ? nullptr : &it->second;
}

std::vector<CommissionDescriptor> CommissionRegistry::FindByIssuerNpc(const std::string& npc_id) const {
    std::vector<CommissionDescriptor> out;
    for (const auto& kv : commissions_) {
        if (kv.second.issuer_npc_id == npc_id) {
            out.push_back(kv.second);
        }
    }
    std::sort(out.begin(), out.end(), [](const CommissionDescriptor& a, const CommissionDescriptor& b) {
        return a.commission_id < b.commission_id;
    });
    return out;
}

std::vector<CommissionDescriptor> CommissionRegistry::FindByLinkedQuest(const std::string& quest_id) const {
    std::vector<CommissionDescriptor> out;
    for (const auto& kv : commissions_) {
        const auto& linked = kv.second.linked_quest_ids;
        if (std::find(linked.begin(), linked.end(), quest_id) != linked.end()) {
            out.push_back(kv.second);
        }
    }
    std::sort(out.begin(), out.end(), [](const CommissionDescriptor& a, const CommissionDescriptor& b) {
        return a.commission_id < b.commission_id;
    });
    return out;
}

std::vector<CommissionDescriptor> CommissionRegistry::ListAll() const {
    std::vector<CommissionDescriptor> out;
    out.reserve(commissions_.size());
    for (const auto& kv : commissions_) {
        out.push_back(kv.second);
    }
    std::sort(out.begin(), out.end(), [](const CommissionDescriptor& a, const CommissionDescriptor& b) {
        return a.commission_id < b.commission_id;
    });
    return out;
}

std::vector<CommissionDescriptor> CommissionRegistry::Query(
    const CommissionQueryFilter& filter,
    const std::unordered_map<std::string, CommissionRuntimeState>* states) const {
    std::vector<CommissionDescriptor> out;
    for (const auto& kv : commissions_) {
        const CommissionDescriptor& c = kv.second;
        if (!filter.provider_id.empty() && c.provider_id != filter.provider_id) continue;
        if (!filter.issuer_npc_id.empty() && c.issuer_npc_id != filter.issuer_npc_id) continue;
        if (!filter.linked_quest_id.empty()) {
            const auto& lq = c.linked_quest_ids;
            if (std::find(lq.begin(), lq.end(), filter.linked_quest_id) == lq.end()) continue;
        }
        if (filter.filter_type && c.commission_type != filter.commission_type) continue;
        if (filter.filter_state && states) {
            auto sit = states->find(c.commission_id);
            if (sit == states->end() || sit->second.state != filter.state) continue;
        }
        out.push_back(c);
    }
    std::sort(out.begin(), out.end(), [](const CommissionDescriptor& a, const CommissionDescriptor& b) {
        return a.commission_id < b.commission_id;
    });
    return out;
}

size_t CommissionRegistry::RemoveByProvider(const std::string& provider_id) {
    size_t removed = 0;
    for (auto it = commissions_.begin(); it != commissions_.end();) {
        if (it->second.provider_id == provider_id) {
            it = commissions_.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}

void CommissionRegistry::Clear() {
    commissions_.clear();
}

} // namespace CustomQuestCommission
