#pragma once

#include "CustomQuestCommission/Types.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace CustomQuestCommission {

struct ProviderDescriptor {
    std::string provider_id;
    std::string display_name;
    std::string version = "1.0.0";
    std::vector<std::string> dependencies;
    CustomFields metadata;
};

class ProviderRegistry {
public:
    ProviderRegistry() = default;

    ErrorCode RegisterProvider(const ProviderDescriptor& descriptor);
    ErrorCode UnregisterProvider(const std::string& provider_id);

    bool HasProvider(const std::string& provider_id) const noexcept;
    const ProviderDescriptor* GetProvider(const std::string& provider_id) const noexcept;
    std::vector<ProviderDescriptor> ListProviders() const;
    size_t Count() const noexcept { return providers_.size(); }

    void Clear();

private:
    bool ValidateDependencies(const ProviderDescriptor& descriptor, std::string& out_missing) const;
    bool HasDependents(const std::string& provider_id, std::string& out_dependent) const;

    std::unordered_map<std::string, ProviderDescriptor> providers_;
};

} // namespace CustomQuestCommission
