#include "CustomWorldMap/WorldMapTravel.hpp"

namespace CustomWorldMap {

WorldMapTravelManager::WorldMapTravelManager(WorldMapRegistry& registry,
                                             WorldMapConditionEvaluator& conditions,
                                             EventDispatcher& events)
    : registry_(registry), conditions_(conditions), events_(events) {}

ConditionContext WorldMapTravelManager::BuildConditionContext(const RuntimeProgressionSnapshot& snap) const {
    ConditionContext ctx;
    ctx.snapshot = snap;
    ctx.cqc_api = cqc_api_;
    ctx.visited_villages = &conditions_.VisitedVillages();
    ctx.triggered_story_events = &conditions_.TriggeredStoryEvents();
    return ctx;
}

ConditionEvalResult WorldMapTravelManager::EvaluateUnlock(const WorldMapDestination& dest,
                                                          const RuntimeProgressionSnapshot& snap) const {
    if (dest.is_vanilla) {
        return {true, {}};
    }
    if (dest.unlocked_override.has_value()) {
        if (*dest.unlocked_override) return {true, {}};
        return {false, {"Destination is locked by provider"}};
    }
    return conditions_.Evaluate(dest.unlock_conditions, BuildConditionContext(snap));
}

ConditionEvalResult WorldMapTravelManager::EvaluateTravel(const WorldMapDestination& dest,
                                                          const RuntimeProgressionSnapshot& snap) const {
    if (!snap.can_move) {
        return {false, {"Cannot travel right now"}};
    }
    if (snap.has_posted_quest) {
        return {false, {"Cannot travel while a quest is posted"}};
    }
    if (snap.is_online && !dest.travel_policy.allow_while_online) {
        return {false, {"Destination is offline-only"}};
    }

    const bool currently_in_custom = !snap.current_town_key.empty() ||
                                     !snap.current_hub_id.empty() ||
                                     !snap.current_scene_id.empty();
    if (!currently_in_custom && !dest.travel_policy.allow_from_vanilla) {
        return {false, {"Cannot travel here from a vanilla location"}};
    }
    if (currently_in_custom && !dest.travel_policy.allow_from_custom) {
        return {false, {"Cannot travel here from a custom location"}};
    }

    if (dest.travel_policy.require_unlocked) {
        auto unlock = EvaluateUnlock(dest, snap);
        if (!unlock.satisfied) return unlock;
    }

    if (!dest.travel_policy.allow_same_destination) {
        if (dest.destination_type == DestinationType::VanillaVillage &&
            !currently_in_custom &&
            snap.current_location_id == dest.retail_location_id &&
            snap.current_sub_area == 0) {
            return {false, {"Already at destination"}};
        }
        if (dest.destination_type == DestinationType::CustomVillage &&
            snap.current_town_key == dest.target_village_id) {
            return {false, {"Already at destination"}};
        }
        if (dest.destination_type == DestinationType::CustomGatheringHub &&
            snap.current_hub_id == dest.target_gathering_hub_id) {
            return {false, {"Already at destination"}};
        }
        if (dest.destination_type == DestinationType::StandaloneScene &&
            snap.current_scene_id == dest.target_scene_id) {
            return {false, {"Already at destination"}};
        }
    }

    return conditions_.Evaluate(dest.travel_conditions, BuildConditionContext(snap));
}

void WorldMapTravelManager::TransitionTo(TravelState next,
                                         ErrorCode err,
                                         const std::string& message) {
    const TravelState prev = session_.state;
    session_.state = next;
    session_.last_error = err;
    session_.error_message = message;
    session_.state_history.push_back(next);

    WorldMapEvent ev;
    ev.type = WorldMapEventType::TravelStateChanged;
    ev.destination_id = session_.target_destination_id;
    ev.provider_id = session_.target_provider_id;
    ev.spawn_point_id = session_.resolved_spawn_point_id;
    ev.request_id = session_.request_id;
    ev.previous_state = prev;
    ev.current_state = next;
    ev.error_code = err;
    ev.message = message;
    events_.Emit(ev);
}

void WorldMapTravelManager::CaptureRecoverySnapshot(const RuntimeProgressionSnapshot& snap) {
    RecoverySnapshot rec;
    rec.valid = true;
    rec.origin_retail_location_id = snap.current_location_id;
    rec.origin_town_slot = snap.current_town_slot;
    rec.origin_village_key = snap.current_town_key;
    rec.origin_hub_id = snap.current_hub_id;
    rec.origin_scene_id = snap.current_scene_id;

    if (!snap.current_hub_id.empty()) {
        rec.origin_type = DestinationType::CustomGatheringHub;
        if (const auto* d = registry_.FindByGatheringHubId(snap.current_hub_id)) {
            rec.origin_destination_id = d->destination_id;
        }
    } else if (!snap.current_town_key.empty()) {
        rec.origin_type = DestinationType::CustomVillage;
        if (const auto* d = registry_.FindByVillageKey(snap.current_town_key)) {
            rec.origin_destination_id = d->destination_id;
        }
    } else if (!snap.current_scene_id.empty()) {
        rec.origin_type = DestinationType::StandaloneScene;
    } else {
        rec.origin_type = DestinationType::VanillaVillage;
        if (const auto* d = registry_.FindVanillaByRetailLocation(snap.current_location_id)) {
            rec.origin_destination_id = d->destination_id;
        }
    }
    session_.recovery = std::move(rec);
}

std::string WorldMapTravelManager::ResolveSpawnPointId(const WorldMapDestination& dest,
                                                       const std::string& requested_override) const {
    if (!requested_override.empty()) {
        return requested_override;
    }
    return dest.spawn_point_id;
}

ErrorCode WorldMapTravelManager::LeaveCurrentScene(const RecoverySnapshot& origin,
                                                   const WorldMapDestination& target) {
    // If leaving a CustomGatheringHub for a non-hub destination, coordinate unload via CghApiV1.
    if (origin.origin_type == DestinationType::CustomGatheringHub &&
        target.destination_type != DestinationType::CustomGatheringHub &&
        cgh_api_ && cgh_api_->unload_scene && !origin.origin_hub_id.empty()) {
        (void)cgh_api_->unload_scene(origin.origin_hub_id.c_str());
    }
    return ErrorCode::Ok;
}

ErrorCode WorldMapTravelManager::DispatchDestinationLoad(const WorldMapDestination& dest,
                                                         const std::string& spawn_id) {
    if (dest.destination_type == DestinationType::VanillaVillage) {
        if (!bridge_ || !bridge_->HasTownApi()) {
            return ErrorCode::HostUnavailable;
        }
        session_.target_town_slot = 0;
        session_.target_retail_location_id = dest.retail_location_id;
        return bridge_->RequestTownTravel(0, dest.retail_location_id);
    }

    if (dest.destination_type == DestinationType::CustomVillage) {
        if (!bridge_ || !bridge_->HasTownApi()) {
            return ErrorCode::HostUnavailable;
        }
        uint32_t slot = 0;
        auto err = bridge_->FindCustomTownSlotByKey(dest.target_village_id, slot);
        if (err != ErrorCode::Ok || slot == 0) {
            return (err != ErrorCode::Ok) ? err : ErrorCode::NotFound;
        }
        session_.target_town_slot = slot;
        return bridge_->RequestTownTravel(slot, 0);
    }

    if (dest.destination_type == DestinationType::CustomGatheringHub) {
        if (!cgh_api_ || cgh_api_->version < 1u) {
            return ErrorCode::HostUnavailable;
        }
        if (cgh_api_->has_hub && cgh_api_->has_hub(dest.target_gathering_hub_id.c_str()) == 0) {
            return ErrorCode::NotFound;
        }
        int32_t rc = -1;
        if (!session_.recovery.origin_hub_id.empty() && cgh_api_->switch_scene) {
            rc = cgh_api_->switch_scene(dest.target_gathering_hub_id.c_str());
        } else if (cgh_api_->load_scene) {
            rc = cgh_api_->load_scene(dest.target_gathering_hub_id.c_str());
        }
        return (rc == 0) ? ErrorCode::Ok : ErrorCode::SceneLoadFailed;
    }

    if (dest.destination_type == DestinationType::StandaloneScene) {
        if (!bridge_) {
            return ErrorCode::HostUnavailable;
        }
        const SpawnPointDescriptor* sp = spawn_id.empty() ? nullptr : dest.FindSpawnPoint(spawn_id);
        return bridge_->RequestStandaloneSceneLoad(dest.target_scene_id, sp);
    }

    return ErrorCode::InvalidArgument;
}

ErrorCode WorldMapTravelManager::RequestTravel(const TravelRequest& request) {
    if (!events_.IsOnGameThread()) {
        return ErrorCode::WrongThread;
    }
    if (session_.state == TravelState::RecoveryRequired) {
        return ErrorCode::RecoveryRequired;
    }
    if (IsActiveTravelState(session_.state)) {
        return ErrorCode::TravelInProgress;
    }

    session_ = TravelSession{};
    session_.request_id = next_request_id_++;
    session_.target_destination_id = request.destination_id;
    TransitionTo(TravelState::Requested, ErrorCode::Ok, "Travel requested");

    TransitionTo(TravelState::Validating, ErrorCode::Ok, "Validating destination and conditions");
    const WorldMapDestination* dest = registry_.GetDestination(request.destination_id);
    if (!dest) {
        TransitionTo(TravelState::Rejected, ErrorCode::NotFound, "Destination not found");
        WorldMapEvent fail;
        fail.type = WorldMapEventType::TravelFailed;
        fail.destination_id = request.destination_id;
        fail.request_id = session_.request_id;
        fail.current_state = TravelState::Rejected;
        fail.error_code = ErrorCode::NotFound;
        fail.message = session_.error_message;
        events_.Emit(fail);
        return ErrorCode::NotFound;
    }

    session_.target_provider_id = dest->provider_id;
    session_.target_type = dest->destination_type;
    session_.resolved_spawn_point_id = ResolveSpawnPointId(*dest, request.spawn_point_id);

    RuntimeProgressionSnapshot snap{};
    if (bridge_) {
        auto poll_err = bridge_->PollSnapshot(snap);
        if (poll_err != ErrorCode::Ok) {
            TransitionTo(TravelState::Rejected, poll_err, "Failed to read runtime state snapshot");
            return poll_err;
        }
    }

    if (!request.force_skip_conditions) {
        auto eval = EvaluateTravel(*dest, snap);
        if (!eval.satisfied) {
            const std::string reason = eval.FirstReason().empty()
                                           ? "Travel conditions not satisfied"
                                           : eval.FirstReason();
            TransitionTo(TravelState::Rejected, ErrorCode::ConditionNotMet, reason);
            WorldMapEvent fail;
            fail.type = WorldMapEventType::TravelFailed;
            fail.destination_id = dest->destination_id;
            fail.provider_id = dest->provider_id;
            fail.request_id = session_.request_id;
            fail.current_state = TravelState::Rejected;
            fail.error_code = ErrorCode::ConditionNotMet;
            fail.message = reason;
            events_.Emit(fail);
            return ErrorCode::ConditionNotMet;
        }
    }

    TransitionTo(TravelState::Preparing, ErrorCode::Ok, "Preparing recovery snapshot");
    CaptureRecoverySnapshot(snap);

    TransitionTo(TravelState::LeavingCurrentScene, ErrorCode::Ok, "Leaving current scene");
    auto leave_err = LeaveCurrentScene(session_.recovery, *dest);
    if (leave_err != ErrorCode::Ok) {
        TransitionTo(TravelState::LoadFailed, leave_err, "Failed to leave current scene");
        TransitionTo(TravelState::RecoveryRequired, leave_err, "Recovery required");
        return leave_err;
    }

    TransitionTo(TravelState::LoadingDestination, ErrorCode::Ok, "Loading destination scene");
    auto load_err = DispatchDestinationLoad(*dest, session_.resolved_spawn_point_id);
    if (load_err != ErrorCode::Ok) {
        TransitionTo(TravelState::LoadFailed, load_err, "Destination load request failed");
        TransitionTo(TravelState::RecoveryRequired, load_err, "Scene load failed; recovery required");

        WorldMapEvent fail;
        fail.type = WorldMapEventType::TravelFailed;
        fail.destination_id = dest->destination_id;
        fail.provider_id = dest->provider_id;
        fail.request_id = session_.request_id;
        fail.current_state = TravelState::RecoveryRequired;
        fail.error_code = load_err;
        fail.message = session_.error_message;
        events_.Emit(fail);
        return load_err;
    }

    return ErrorCode::Ok;
}

ErrorCode WorldMapTravelManager::CancelTravel(const std::string& reason) {
    if (!events_.IsOnGameThread()) {
        return ErrorCode::WrongThread;
    }
    if (!IsActiveTravelState(session_.state)) {
        return ErrorCode::InvalidArgument;
    }
    TransitionTo(TravelState::Cancelled, ErrorCode::TravelRejected, reason);
    return ErrorCode::Ok;
}

ErrorCode WorldMapTravelManager::OnSceneLoadResult(bool succeeded, const std::string& error_message) {
    if (!events_.IsOnGameThread()) {
        return ErrorCode::WrongThread;
    }
    if (session_.state != TravelState::LoadingDestination) {
        return ErrorCode::InvalidArgument;
    }

    if (!succeeded) {
        const std::string msg = error_message.empty() ? "Target scene failed to load" : error_message;
        TransitionTo(TravelState::LoadFailed, ErrorCode::SceneLoadFailed, msg);
        TransitionTo(TravelState::RecoveryRequired, ErrorCode::RecoveryRequired, "Recovery required after load failure");

        WorldMapEvent fail;
        fail.type = WorldMapEventType::TravelFailed;
        fail.destination_id = session_.target_destination_id;
        fail.provider_id = session_.target_provider_id;
        fail.request_id = session_.request_id;
        fail.current_state = TravelState::RecoveryRequired;
        fail.error_code = ErrorCode::SceneLoadFailed;
        fail.message = msg;
        events_.Emit(fail);
        return ErrorCode::SceneLoadFailed;
    }

    TransitionTo(TravelState::ApplyingSpawnPoint, ErrorCode::Ok, "Applying spawn point");

    const WorldMapDestination* dest = registry_.GetDestination(session_.target_destination_id);
    if (dest && !session_.resolved_spawn_point_id.empty()) {
        const SpawnPointDescriptor* sp = dest->FindSpawnPoint(session_.resolved_spawn_point_id);
        if (sp && bridge_ && dest->destination_type == DestinationType::CustomVillage) {
            TownLocationInfo town{};
            (void)bridge_->QueryCurrentTown(town);
            (void)bridge_->ApplyTownArrivalPose(dest->target_village_id,
                                                session_.target_town_slot,
                                                town.generation,
                                                *sp);
        }
    }

    conditions_.MarkVillageVisited(session_.target_destination_id);
    if (dest && !dest->target_village_id.empty()) {
        conditions_.MarkVillageVisited(dest->target_village_id);
    }

    TransitionTo(TravelState::Completed, ErrorCode::Ok, "Travel completed");

    WorldMapEvent done;
    done.type = WorldMapEventType::TravelCompleted;
    done.destination_id = session_.target_destination_id;
    done.provider_id = session_.target_provider_id;
    done.spawn_point_id = session_.resolved_spawn_point_id;
    done.request_id = session_.request_id;
    done.current_state = TravelState::Completed;
    done.error_code = ErrorCode::Ok;
    events_.Emit(done);
    return ErrorCode::Ok;
}

ErrorCode WorldMapTravelManager::AttemptRecovery() {
    if (!events_.IsOnGameThread()) {
        return ErrorCode::WrongThread;
    }
    if (session_.state != TravelState::RecoveryRequired &&
        session_.state != TravelState::LoadFailed) {
        return ErrorCode::InvalidArgument;
    }
    if (!session_.recovery.valid) {
        session_.state = TravelState::Idle;
        return ErrorCode::NotFound;
    }

    ErrorCode rc = ErrorCode::Ok;
    const auto& origin = session_.recovery;

    if (origin.origin_type == DestinationType::VanillaVillage) {
        if (bridge_ && bridge_->HasTownApi()) {
            rc = bridge_->RequestTownTravel(0, origin.origin_retail_location_id);
        }
    } else if (origin.origin_type == DestinationType::CustomVillage) {
        if (bridge_ && bridge_->HasTownApi()) {
            uint32_t slot = origin.origin_town_slot;
            if (slot == 0) {
                (void)bridge_->FindCustomTownSlotByKey(origin.origin_village_key, slot);
            }
            if (slot != 0) {
                rc = bridge_->RequestTownTravel(slot, 0);
            } else {
                rc = bridge_->RequestTownTravel(0, 1); // Fallback to Bherna Village
            }
        }
    } else if (origin.origin_type == DestinationType::CustomGatheringHub) {
        if (cgh_api_ && cgh_api_->load_scene && !origin.origin_hub_id.empty()) {
            rc = (cgh_api_->load_scene(origin.origin_hub_id.c_str()) == 0)
                     ? ErrorCode::Ok
                     : ErrorCode::SceneLoadFailed;
        }
    } else if (origin.origin_type == DestinationType::StandaloneScene) {
        if (bridge_) {
            rc = bridge_->RequestStandaloneSceneLoad(origin.origin_scene_id, nullptr);
        }
    }

    if (rc == ErrorCode::Ok) {
        WorldMapEvent ev;
        ev.type = WorldMapEventType::TravelRecovered;
        ev.destination_id = origin.origin_destination_id;
        ev.request_id = session_.request_id;
        ev.current_state = TravelState::Idle;
        ev.error_code = ErrorCode::Ok;
        ev.message = "Recovered previous scene";
        session_.state = TravelState::Idle;
        session_.last_error = ErrorCode::Ok;
        session_.error_message.clear();
        session_.state_history.push_back(TravelState::Idle);
        events_.Emit(ev);
    }
    return rc;
}

void WorldMapTravelManager::ResetSession() {
    session_ = TravelSession{};
}

void WorldMapTravelManager::Clear() {
    session_ = TravelSession{};
    next_request_id_ = 1;
}

} // namespace CustomWorldMap
