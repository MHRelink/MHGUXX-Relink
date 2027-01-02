#include "CustomQuestCommission/QuestCommissionManager.hpp"

namespace CustomQuestCommission {

QuestCommissionManager& QuestCommissionManager::Instance() {
    static QuestCommissionManager inst;
    return inst;
}

QuestCommissionManager::QuestCommissionManager()
    : quest_lifecycle_(quest_registry_, events_),
      commission_lifecycle_(commission_registry_, events_),
      progression_(quest_registry_, quest_lifecycle_, commission_registry_, commission_lifecycle_),
      rewards_(progression_, events_),
      tracker_(quest_registry_, quest_lifecycle_, commission_registry_, commission_lifecycle_,
               events_, progression_, rewards_),
      village_(quest_registry_, commission_registry_, commission_lifecycle_),
      hub_(quest_registry_, quest_lifecycle_, events_) {}

QuestCommissionManager::~QuestCommissionManager() {
    Shutdown();
}

void QuestCommissionManager::SetError(ErrorCode code, const std::string& msg) {
    last_error_ = msg.empty() ? ErrorCodeToString(code) : msg;
}

ErrorCode QuestCommissionManager::EnsureGameThread() const noexcept {
    if (!initialized_) return ErrorCode::NotInitialized;
    if (std::this_thread::get_id() != game_thread_id_) return ErrorCode::WrongThread;
    return ErrorCode::Ok;
}

ErrorCode QuestCommissionManager::Initialize(const RmHostApi* api) {
    if (!api) {
        SetError(ErrorCode::InvalidArgument, "RmHostApi pointer is null");
        return ErrorCode::InvalidArgument;
    }
    auto bridge = std::make_shared<RelinkQuestBridge>();
    const ErrorCode rc = bridge->Initialize(api);
    if (rc != ErrorCode::Ok) {
        SetError(rc, "Failed to initialize RelinkQuestBridge");
        return rc;
    }
    return InitializeWithBridge(std::move(bridge));
}

ErrorCode QuestCommissionManager::InitializeWithBridge(std::shared_ptr<IQuestHostBridge> bridge) {
    if (initialized_) {
        SetError(ErrorCode::AlreadyInitialized, "QuestCommissionManager is already initialized");
        return ErrorCode::AlreadyInitialized;
    }
    if (!bridge) {
        SetError(ErrorCode::InvalidArgument, "Bridge pointer is null");
        return ErrorCode::InvalidArgument;
    }

    phase_ = LifecyclePhase::Initializing;
    game_thread_id_ = std::this_thread::get_id();
    bridge_ = std::move(bridge);

    events_.SetGameThreadId(game_thread_id_);
    quest_lifecycle_.SetBridge(bridge_.get());
    village_.SetBridge(bridge_.get());
    hub_.SetBridge(bridge_.get());
    tracker_.AttachEventListeners();

    QuestBridgeCallbacks cbs;
    cbs.on_frame = [this](double dt) { Tick(dt); };
    cbs.on_quest_end = [this](uint32_t qid, uint8_t state, uint8_t reason) {
        quest_lifecycle_.HandleNativeQuestEnd(qid, state, reason);
    };
    cbs.on_quest_clear_commit = [this](uint32_t qid) {
        if (const QuestDescriptor* q = quest_registry_.FindByNativeQuestId(qid)) {
            if (const auto* st = quest_lifecycle_.GetState(q->quest_id)) {
                if (st->state == QuestState::Settling || st->state == QuestState::Running) {
                    quest_lifecycle_.CompleteQuest(q->quest_id);
                }
            }
        }
    };
    cbs.on_quest_return = [this](uint32_t qid) {
        if (const QuestDescriptor* q = quest_registry_.FindByNativeQuestId(qid)) {
            if (const auto* st = quest_lifecycle_.GetState(q->quest_id)) {
                if (st->state == QuestState::Running || st->state == QuestState::Preparing) {
                    quest_lifecycle_.RecoverAbnormalExit(q->quest_id, "returned_to_base_without_end");
                }
            }
        }
    };
    bridge_->InstallHooks(cbs);

    initialized_ = true;
    phase_ = LifecyclePhase::Running;
    last_error_.clear();
    return ErrorCode::Ok;
}

void QuestCommissionManager::Shutdown() {
    if (!initialized_ && phase_ == LifecyclePhase::Uninitialized) return;
    phase_ = LifecyclePhase::ShuttingDown;

    tracker_.DetachEventListeners();
    if (bridge_) {
        bridge_->RemoveHooks();
        bridge_->Shutdown();
        bridge_.reset();
    }
    quest_lifecycle_.SetBridge(nullptr);
    village_.SetBridge(nullptr);
    hub_.SetBridge(nullptr);

    hub_.Clear();
    village_.Clear();
    rewards_.Clear();
    rewards_.SetDeliveryHandler(nullptr);
    active_save_slot_ = 0;
    progression_.Clear();
    commission_lifecycle_.Clear();
    commission_registry_.Clear();
    quest_lifecycle_.Clear();
    quest_registry_.Clear();
    providers_.Clear();
    events_.Clear();
    events_.ClearGameThreadId();

    initialized_ = false;
    phase_ = LifecyclePhase::Uninitialized;
    last_error_.clear();
}

void QuestCommissionManager::Tick(double dt) {
    if (!initialized_ || phase_ != LifecyclePhase::Running) return;
    if (std::this_thread::get_id() != game_thread_id_) return;

    commission_lifecycle_.TickExpiration(dt);

    if (bridge_) {
        NativeQuestRuntimeSnapshot snap;
        if (bridge_->PollNativeSnapshot(snap) == ErrorCode::Ok && snap.valid) {
            quest_lifecycle_.SyncFromNativeSnapshot(snap);
        }
        TownInfo town;
        if (bridge_->HasTownApi() && bridge_->QueryCurrentTown(town) == ErrorCode::Ok && town.valid) {
            progression_.SetCurrentVillageKey(town.key);
        }
    }
}

ErrorCode QuestCommissionManager::RegisterProvider(const ProviderDescriptor& descriptor) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "RegisterProvider failed"); return tc; }
    const ErrorCode rc = providers_.RegisterProvider(descriptor);
    if (rc != ErrorCode::Ok) SetError(rc, "RegisterProvider failed for " + descriptor.provider_id);
    return rc;
}

ErrorCode QuestCommissionManager::UnregisterProvider(const std::string& provider_id) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "UnregisterProvider failed"); return tc; }
    if (!providers_.HasProvider(provider_id)) {
        SetError(ErrorCode::ProviderNotFound, "Provider not found: " + provider_id);
        return ErrorCode::ProviderNotFound;
    }
    const ErrorCode rc = providers_.UnregisterProvider(provider_id);
    if (rc != ErrorCode::Ok) {
        SetError(rc, "UnregisterProvider failed for " + provider_id);
        return rc;
    }
    // Cascade clean removal of owned quests and commissions.
    for (const auto& q : quest_registry_.ListAll()) {
        if (q.provider_id == provider_id) quest_lifecycle_.UntrackQuest(q.quest_id);
    }
    for (const auto& c : commission_registry_.ListAll()) {
        if (c.provider_id == provider_id) commission_lifecycle_.UntrackCommission(c.commission_id);
    }
    quest_registry_.RemoveByProvider(provider_id);
    commission_registry_.RemoveByProvider(provider_id);
    return ErrorCode::Ok;
}

ErrorCode QuestCommissionManager::RegisterQuest(const QuestDescriptor& descriptor) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "RegisterQuest failed"); return tc; }
    if (!providers_.HasProvider(descriptor.provider_id)) {
        SetError(ErrorCode::ProviderNotFound, "Quest provider not registered: " + descriptor.provider_id);
        return ErrorCode::ProviderNotFound;
    }
    const ErrorCode rc = quest_registry_.RegisterQuest(descriptor);
    if (rc != ErrorCode::Ok) { SetError(rc, "RegisterQuest failed for " + descriptor.quest_id); return rc; }

    quest_lifecycle_.TrackQuest(descriptor.quest_id);
    if (progression_.EvaluateQuestUnlocked(descriptor)) {
        quest_lifecycle_.SetUnlocked(descriptor.quest_id, true, "initial_unlock");
    }
    return ErrorCode::Ok;
}

ErrorCode QuestCommissionManager::UnregisterQuest(const std::string& quest_id, const std::string& provider_id) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "UnregisterQuest failed"); return tc; }
    const ErrorCode rc = quest_registry_.UnregisterQuest(quest_id, provider_id);
    if (rc != ErrorCode::Ok) { SetError(rc, "UnregisterQuest failed for " + quest_id); return rc; }
    quest_lifecycle_.UntrackQuest(quest_id);
    return ErrorCode::Ok;
}

ErrorCode QuestCommissionManager::AcceptQuest(const std::string& quest_id) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "AcceptQuest failed"); return tc; }
    const ErrorCode rc = quest_lifecycle_.AcceptQuest(quest_id);
    if (rc != ErrorCode::Ok) SetError(rc, "AcceptQuest failed for " + quest_id);
    return rc;
}

ErrorCode QuestCommissionManager::StartQuest(const std::string& quest_id) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "StartQuest failed"); return tc; }
    const ErrorCode rc = quest_lifecycle_.StartQuest(quest_id);
    if (rc != ErrorCode::Ok) SetError(rc, "StartQuest failed for " + quest_id);
    return rc;
}

ErrorCode QuestCommissionManager::CancelQuest(const std::string& quest_id, const std::string& reason) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "CancelQuest failed"); return tc; }
    const ErrorCode rc = quest_lifecycle_.CancelQuest(quest_id, reason);
    if (rc != ErrorCode::Ok) SetError(rc, "CancelQuest failed for " + quest_id);
    return rc;
}

ErrorCode QuestCommissionManager::RegisterCommission(const CommissionDescriptor& descriptor) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "RegisterCommission failed"); return tc; }
    if (!providers_.HasProvider(descriptor.provider_id)) {
        SetError(ErrorCode::ProviderNotFound, "Commission provider not registered: " + descriptor.provider_id);
        return ErrorCode::ProviderNotFound;
    }
    const ErrorCode rc = commission_registry_.RegisterCommission(descriptor);
    if (rc != ErrorCode::Ok) {
        SetError(rc, "RegisterCommission failed for " + descriptor.commission_id);
        return rc;
    }
    commission_lifecycle_.TrackCommission(descriptor.commission_id);
    if (progression_.EvaluateCommissionAvailable(descriptor)) {
        commission_lifecycle_.UnlockCommission(descriptor.commission_id, "initial_available");
    }
    return ErrorCode::Ok;
}

ErrorCode QuestCommissionManager::UnregisterCommission(const std::string& commission_id,
                                                       const std::string& provider_id) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "UnregisterCommission failed"); return tc; }
    const ErrorCode rc = commission_registry_.UnregisterCommission(commission_id, provider_id);
    if (rc != ErrorCode::Ok) {
        SetError(rc, "UnregisterCommission failed for " + commission_id);
        return rc;
    }
    commission_lifecycle_.UntrackCommission(commission_id);
    return ErrorCode::Ok;
}

ErrorCode QuestCommissionManager::AcceptCommission(const std::string& commission_id,
                                                   const std::string& issuer_npc_id) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "AcceptCommission failed"); return tc; }
    const ErrorCode rc = commission_lifecycle_.AcceptCommission(commission_id, issuer_npc_id);
    if (rc != ErrorCode::Ok) SetError(rc, "AcceptCommission failed for " + commission_id);
    return rc;
}

ErrorCode QuestCommissionManager::ReportCommission(const std::string& commission_id,
                                                   const std::string& issuer_npc_id) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "ReportCommission failed"); return tc; }
    const ErrorCode rc = commission_lifecycle_.ReportAndClaimReward(commission_id, issuer_npc_id);
    if (rc != ErrorCode::Ok) SetError(rc, "ReportCommission failed for " + commission_id);
    return rc;
}

ErrorCode QuestCommissionManager::CancelCommission(const std::string& commission_id,
                                                   const std::string& reason) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "CancelCommission failed"); return tc; }
    const ErrorCode rc = commission_lifecycle_.CancelCommission(commission_id, reason);
    if (rc != ErrorCode::Ok) SetError(rc, "CancelCommission failed for " + commission_id);
    return rc;
}

ErrorCode QuestCommissionManager::SaveProgress(uint8_t slot) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "SaveProgress failed"); return tc; }
    const uint8_t target = (slot == 0xFF) ? active_save_slot_ : slot;
    const ErrorCode rc = SaveAdapter::SaveToHost(bridge_.get(), target, progression_.State(),
                                                 quest_lifecycle_, commission_lifecycle_);
    if (rc != ErrorCode::Ok) SetError(rc, "SaveProgress failed");
    return rc;
}

ErrorCode QuestCommissionManager::LoadProgress(uint8_t slot) {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "LoadProgress failed"); return tc; }
    const uint8_t target = (slot == 0xFF) ? active_save_slot_ : slot;
    if (!quest_lifecycle_.ActiveQuestId().empty()) {
        SetError(ErrorCode::QuestAlreadyActive, "Finish or cancel the active quest before loading progress");
        return ErrorCode::QuestAlreadyActive;
    }
    ProgressionState loaded;
    const ErrorCode rc = SaveAdapter::LoadFromHost(bridge_.get(), target, loaded,
                                                   quest_lifecycle_, commission_lifecycle_);
    if (rc != ErrorCode::Ok) { SetError(rc, "LoadProgress failed"); return rc; }
    active_save_slot_ = target;
    hub_.ClearSessions();
    rewards_.Clear();
    progression_.ReplaceState(loaded);
    progression_.RefreshAllUnlocks();
    return ErrorCode::Ok;
}

ErrorCode QuestCommissionManager::FlushContentRegistration() {
    const ErrorCode tc = EnsureGameThread();
    if (tc != ErrorCode::Ok) { SetError(tc, "FlushContentRegistration failed"); return tc; }
    if (!bridge_) return ErrorCode::HostUnavailable;
    const std::string json = quest_registry_.BuildRelinkContentJson();
    if (json == "{\"quests\":[]}") return ErrorCode::Ok;
    return bridge_->RegisterContentJson(json);
}

} // namespace CustomQuestCommission
