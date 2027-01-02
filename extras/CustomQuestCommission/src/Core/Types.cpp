#include "CustomQuestCommission/Types.hpp"

#include <cctype>

namespace CustomQuestCommission {

const char* ErrorCodeToString(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::Ok: return "Ok";
        case ErrorCode::NotInitialized: return "NotInitialized";
        case ErrorCode::AlreadyInitialized: return "AlreadyInitialized";
        case ErrorCode::InvalidArgument: return "InvalidArgument";
        case ErrorCode::NotFound: return "NotFound";
        case ErrorCode::AlreadyExists: return "AlreadyExists";
        case ErrorCode::InvalidState: return "InvalidState";
        case ErrorCode::InvalidTransition: return "InvalidTransition";
        case ErrorCode::WrongThread: return "WrongThread";
        case ErrorCode::RetailIdProtected: return "RetailIdProtected";
        case ErrorCode::ProviderNotFound: return "ProviderNotFound";
        case ErrorCode::ProviderOwnershipMismatch: return "ProviderOwnershipMismatch";
        case ErrorCode::PrerequisiteNotMet: return "PrerequisiteNotMet";
        case ErrorCode::QuestLocked: return "QuestLocked";
        case ErrorCode::QuestAlreadyActive: return "QuestAlreadyActive";
        case ErrorCode::CommissionLocked: return "CommissionLocked";
        case ErrorCode::CommissionExpired: return "CommissionExpired";
        case ErrorCode::RepeatLimitReached: return "RepeatLimitReached";
        case ErrorCode::IssuerMismatch: return "IssuerMismatch";
        case ErrorCode::HostUnavailable: return "HostUnavailable";
        case ErrorCode::NativeLaunchFailed: return "NativeLaunchFailed";
        case ErrorCode::MultiplayerUnavailable: return "MultiplayerUnavailable";
        case ErrorCode::SaveError: return "SaveError";
        case ErrorCode::ParseError: return "ParseError";
        case ErrorCode::UnsupportedOperation: return "UnsupportedOperation";
    }
    return "UnknownError";
}

const char* QuestStateToString(QuestState state) noexcept {
    switch (state) {
        case QuestState::Registered: return "REGISTERED";
        case QuestState::Available: return "AVAILABLE";
        case QuestState::Accepted: return "ACCEPTED";
        case QuestState::Preparing: return "PREPARING";
        case QuestState::Running: return "RUNNING";
        case QuestState::Settling: return "SETTLING";
        case QuestState::Completed: return "COMPLETED";
        case QuestState::Failed: return "FAILED";
        case QuestState::Cancelled: return "CANCELLED";
    }
    return "UNKNOWN";
}

const char* CommissionStateToString(CommissionState state) noexcept {
    switch (state) {
        case CommissionState::Locked: return "LOCKED";
        case CommissionState::Available: return "AVAILABLE";
        case CommissionState::Accepted: return "ACCEPTED";
        case CommissionState::InProgress: return "IN_PROGRESS";
        case CommissionState::ReadyToReport: return "READY_TO_REPORT";
        case CommissionState::Rewarded: return "REWARDED";
        case CommissionState::Failed: return "FAILED";
        case CommissionState::Cancelled: return "CANCELLED";
        case CommissionState::Expired: return "EXPIRED";
        case CommissionState::Repeatable: return "REPEATABLE";
    }
    return "UNKNOWN";
}

const char* LifecyclePhaseToString(LifecyclePhase phase) noexcept {
    switch (phase) {
        case LifecyclePhase::Uninitialized: return "Uninitialized";
        case LifecyclePhase::Initializing: return "Initializing";
        case LifecyclePhase::Running: return "Running";
        case LifecyclePhase::ShuttingDown: return "ShuttingDown";
    }
    return "Unknown";
}

bool IsValidIdentifier(const std::string& id) noexcept {
    if (id.empty() || id.size() > 96u) return false;
    for (unsigned char c : id) {
        const bool ok = std::isalnum(c) || c == '_' || c == '-' || c == '.';
        if (!ok) return false;
    }
    return true;
}

bool ValidateNamespacedId(const std::string& id) noexcept {
    if (id.empty() || id.size() > 160u) return false;
    const size_t sep = id.find(':');
    if (sep == std::string::npos || sep == 0 || sep + 1 >= id.size()) return false;
    if (id.find(':', sep + 1) != std::string::npos) return false;
    return IsValidIdentifier(id.substr(0, sep)) && IsValidIdentifier(id.substr(sep + 1));
}

std::string MakeNamespacedId(const std::string& provider_id, const std::string& local_id) {
    return provider_id + ":" + local_id;
}

std::string ExtractProviderFromId(const std::string& namespaced_id) {
    const size_t sep = namespaced_id.find(':');
    if (sep == std::string::npos) return {};
    return namespaced_id.substr(0, sep);
}

} // namespace CustomQuestCommission
