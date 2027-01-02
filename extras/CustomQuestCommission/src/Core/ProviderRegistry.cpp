#include "CustomQuestCommission/ProviderRegistry.hpp"

#include <algorithm>

namespace CustomQuestCommission {

ErrorCode ProviderRegistry::RegisterProvider(const ProviderDescriptor& descriptor) {
    if (!IsValidIdentifier(descriptor.provider_id) || descriptor.display_name.empty()) {
        return ErrorCode::InvalidArgument;
    }
    if (providers_.find(descriptor.provider_id) != providers_.end()) {
        return ErrorCode::AlreadyExists;
    }
    std::string missing;
    if (!ValidateDependencies(descriptor, missing)) {
        return ErrorCode::PrerequisiteNotMet;
    }
    providers_.emplace(descriptor.provider_id, descriptor);
    return ErrorCode::Ok;
}

ErrorCode ProviderRegistry::UnregisterProvider(const std::string& provider_id) {
    auto it = providers_.find(provider_id);
    if (it == providers_.end()) {
        return ErrorCode::NotFound;
    }
    std::string dependent;
    if (HasDependents(provider_id, dependent)) {
        return ErrorCode::InvalidState;
    }
    providers_.erase(it);
    return ErrorCode::Ok;
}

bool ProviderRegistry::HasProvider(const std::string& provider_id) const noexcept {
    return providers_.find(provider_id) != providers_.end();
}

const ProviderDescriptor* ProviderRegistry::GetProvider(const std::string& provider_id) const noexcept {
    auto it = providers_.find(provider_id);
    return it == providers_.end() ? nullptr : &it->second;
}

std::vector<ProviderDescriptor> ProviderRegistry::ListProviders() const {
    std::vector<ProviderDescriptor> out;
    out.reserve(providers_.size());
    for (const auto& kv : providers_) {
        out.push_back(kv.second);
    }
    std::sort(out.begin(), out.end(), [](const ProviderDescriptor& a, const ProviderDescriptor& b) {
        return a.provider_id < b.provider_id;
    });
    return out;
}

void ProviderRegistry::Clear() {
    providers_.clear();
}

bool ProviderRegistry::ValidateDependencies(const ProviderDescriptor& descriptor, std::string& out_missing) const {
    for (const auto& dep : descriptor.dependencies) {
        if (dep == descriptor.provider_id || providers_.find(dep) == providers_.end()) {
            out_missing = dep;
            return false;
        }
    }
    return true;
}

bool ProviderRegistry::HasDependents(const std::string& provider_id, std::string& out_dependent) const {
    for (const auto& kv : providers_) {
        if (kv.first == provider_id) continue;
        for (const auto& dep : kv.second.dependencies) {
            if (dep == provider_id) {
                out_dependent = kv.first;
                return true;
            }
        }
    }
    return false;
}

} // namespace CustomQuestCommission
