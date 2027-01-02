#pragma once

#include "CustomQuestCommission/CommissionTypes.hpp"
#include "CustomQuestCommission/Types.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace CustomQuestCommission {

class CommissionRegistry {
public:
    CommissionRegistry() = default;

    ErrorCode RegisterCommission(const CommissionDescriptor& descriptor);
    ErrorCode UnregisterCommission(const std::string& commission_id, const std::string& provider_id = {});
    ErrorCode UpdateCommission(const CommissionDescriptor& descriptor);

    bool HasCommission(const std::string& commission_id) const noexcept;
    const CommissionDescriptor* GetCommission(const std::string& commission_id) const noexcept;

    std::vector<CommissionDescriptor> FindByIssuerNpc(const std::string& npc_id) const;
    std::vector<CommissionDescriptor> FindByLinkedQuest(const std::string& quest_id) const;
    std::vector<CommissionDescriptor> ListAll() const;
    std::vector<CommissionDescriptor> Query(
        const CommissionQueryFilter& filter,
        const std::unordered_map<std::string, CommissionRuntimeState>* states = nullptr) const;
    size_t RemoveByProvider(const std::string& provider_id);
    size_t Count() const noexcept { return commissions_.size(); }

    void Clear();

    static ErrorCode ValidateDescriptor(const CommissionDescriptor& descriptor);

private:
    std::unordered_map<std::string, CommissionDescriptor> commissions_;
};

} // namespace CustomQuestCommission
