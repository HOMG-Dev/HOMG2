#include "M2/M2SuppressionSimulation.h"

#include "M2/M2TacticalDecision.h"

namespace
{
constexpr uint32 SuppressionFnvOffset = 2166136261u;
constexpr uint32 SuppressionFnvPrime = 16777619u;

uint32 QuantizeSuppressionCoordinate(const float Value)
{
    return static_cast<uint32>(FMath::RoundToInt(Value * 10.f));
}

uint32 QuantizeSuppressionRatio(const float Value)
{
    return static_cast<uint32>(FMath::RoundToInt(FMath::Clamp(Value, 0.f, 1.f) * 10000.f));
}

uint32 HashSuppressionGuid(uint32 Hash, const FGuid& Guid)
{
    Hash = (Hash ^ static_cast<uint32>(Guid.A)) * SuppressionFnvPrime;
    Hash = (Hash ^ static_cast<uint32>(Guid.B)) * SuppressionFnvPrime;
    Hash = (Hash ^ static_cast<uint32>(Guid.C)) * SuppressionFnvPrime;
    Hash = (Hash ^ static_cast<uint32>(Guid.D)) * SuppressionFnvPrime;
    return Hash;
}

bool IsOpposing(const EUnitTeam Left, const EUnitTeam Right)
{
    return (Left == EUnitTeam::Vanguard && Right == EUnitTeam::Opposition) ||
        (Left == EUnitTeam::Opposition && Right == EUnitTeam::Vanguard);
}
}

bool UM2SuppressionSimulationSubsystem::Configure(const FM2SuppressionConfiguration& InConfiguration,
    FString* OutDiagnostic)
{
    const bool bThresholdsValid = InConfiguration.PressureWarningThreshold >= 0.f &&
        InConfiguration.PressureWarningThreshold <= 1.f &&
        InConfiguration.RetreatBaseThreshold >= 0.f && InConfiguration.RetreatBaseThreshold <= 1.f &&
        InConfiguration.PressureRecoveryThreshold >= 0.f && InConfiguration.PressureRecoveryThreshold <= 1.f &&
        InConfiguration.RetreatBaseThreshold >= InConfiguration.PressureWarningThreshold;
    const bool bWeightsValid = InConfiguration.OrganizationPressureWeight >= 0.f &&
        InConfiguration.HealthPressureWeight >= 0.f && InConfiguration.ReceivedFirePressureWeight >= 0.f &&
        InConfiguration.NearbyFirePressureWeight >= 0.f &&
        InConfiguration.LocalDisadvantagePressureWeight >= 0.f && InConfiguration.SentFireEngagementWeight >= 0.f;
    const bool bAccuracyValid = FMath::IsFinite(InConfiguration.SuppressedAccuracyMultiplier) &&
        InConfiguration.SuppressedAccuracyMultiplier >= 0.f && InConfiguration.SuppressedAccuracyMultiplier <= 1.f;
    const bool bRangesValid = FMath::IsFinite(InConfiguration.ThreatRadius) && InConfiguration.ThreatRadius > 0.f &&
        FMath::IsFinite(InConfiguration.NearbyFireRadius) && InConfiguration.NearbyFireRadius > 0.f &&
        FMath::IsFinite(InConfiguration.RetreatArrivalTolerance) && InConfiguration.RetreatArrivalTolerance > 0.f &&
        FMath::IsFinite(InConfiguration.RecenterPathCostDelta) && InConfiguration.RecenterPathCostDelta > 0.f;
    const bool bDurationsValid = InConfiguration.EvidenceWindowSteps > 0 && InConfiguration.PressureRecoverySteps > 0 &&
        InConfiguration.ReorganizeDurationSteps > 0 && InConfiguration.ConservativeHoldDurationSteps > 0 &&
        InConfiguration.EventRingCapacity > 0;

    if (!bThresholdsValid || !bWeightsValid || !bAccuracyValid || !bRangesValid || !bDurationsValid)
    {
        if (OutDiagnostic) *OutDiagnostic = TEXT("invalid-suppression-configuration");
        bConfigured = false;
        return false;
    }

    Configuration = InConfiguration;
    bConfigured = true;
    ResetRun();
    if (OutDiagnostic) OutDiagnostic->Reset();
    return true;
}

void UM2SuppressionSimulationSubsystem::ResetRun()
{
    UnitStates.Reset();
    Directives.Reset();
    FireEligibility.Reset();
    EventRing.Reset();
    StateChecksum = Mix(SuppressionFnvOffset, 0xC4000001u);
    DroppedEventCount = 0;
}

const FM2PressureDirective* UM2SuppressionSimulationSubsystem::GetDirective(const FGuid& MemberId) const
{
    return Directives.Find(MemberId);
}

const FM2SuppressionUnitState* UM2SuppressionSimulationSubsystem::GetUnitState(const FGuid& MemberId) const
{
    return UnitStates.Find(MemberId);
}
void UM2SuppressionSimulationSubsystem::ComputeEvidence(const FUnitSimulationSnapshot& Sample,
    const FM2LocalUnitObservation* Observation, const UM2CombatSimulationSubsystem* Combat,
    const int32 StepIndex, FM2SuppressionEvidence& OutEvidence) const
{
    OutEvidence = {};
    OutEvidence.HealthRatio = FMath::Clamp(Sample.CurrentHealth / FMath::Max(1.f, Sample.MaximumHealth), 0.f, 1.f);
    OutEvidence.OrganizationRatio = FMath::Clamp(
        Sample.CurrentOrganization / FMath::Max(1.f, Sample.MaximumOrganization), 0.f, 1.f);
    OutEvidence.HealthRisk = 1.f - OutEvidence.HealthRatio;
    OutEvidence.OrganizationRisk = 1.f - OutEvidence.OrganizationRatio;

    const int32 EarliestEvidenceStep = FMath::Max(0, StepIndex - Configuration.EvidenceWindowSteps + 1);
    if (Combat)
    {
        for (const FM2CombatDamageEvent& Event : Combat->GetDamageEvents())
        {
            if (Event.StepIndex < EarliestEvidenceStep || Event.StepIndex > StepIndex ||
                (Event.WeaponKind != EUnitEquipmentKind::DirectFire &&
                    Event.WeaponKind != EUnitEquipmentKind::AreaEffect) || !FMath::IsFinite(Event.Damage))
            {
                continue;
            }
            if (Event.TargetId == Sample.MemberId)
            {
                OutEvidence.ReceivedDirectFireDamage += FMath::Max(0.f, Event.Damage);
                ++OutEvidence.ReceivedDirectFireHits;
            }
            if (Event.ShooterId == Sample.MemberId)
            {
                OutEvidence.SentDirectFireDamage += FMath::Max(0.f, Event.Damage);
                ++OutEvidence.SentDirectFireHits;
            }
        }

        for (const FM2CombatProjectileEvent& Projectile : Combat->GetProjectileEvents())
        {
            if (Projectile.StepIndex < EarliestEvidenceStep || Projectile.StepIndex > StepIndex ||
                (Projectile.WeaponKind != EUnitEquipmentKind::DirectFire &&
                    Projectile.WeaponKind != EUnitEquipmentKind::AreaEffect) ||
                (Projectile.Outcome != EM2CombatOutcome::Hit && Projectile.Outcome != EM2CombatOutcome::Missed) ||
                !IsOpposing(Projectile.ShooterTeam, Sample.Team))
            {
                continue;
            }
            const bool bLocallyObserved = Observation &&
                FVector::Dist2D(Observation->ObserverLocation, Projectile.ShooterLocation) <=
                    Observation->ObservationRadius;
            if (bLocallyObserved &&
                FVector::Dist2D(Sample.Location, Projectile.ImpactLocation) <= Configuration.NearbyFireRadius)
            {
                ++OutEvidence.NearbyEnemyDirectFireCount;
                OutEvidence.bUnderSuppressiveFire |= Projectile.bSuppressiveFire &&
                    Projectile.PrimaryTargetId == Sample.MemberId;
            }
        }
    }

    if (Observation)
    {
        for (const FM2LocalObservedMember& Enemy : Observation->VisibleEnemies)
        {
            if (Enemy.Distance <= Configuration.ThreatRadius)
            {
                ++OutEvidence.NearbyVisibleEnemies;
            }
        }
        for (const FM2LocalObservedMember& Ally : Observation->Allies)
        {
            if (Ally.Distance <= Configuration.ThreatRadius)
            {
                ++OutEvidence.NearbyAllies;
            }
        }
        OutEvidence.bVisibleThreat = OutEvidence.NearbyVisibleEnemies > 0;
    }

    OutEvidence.LocalDisadvantage = OutEvidence.NearbyVisibleEnemies > 0
        ? FMath::Clamp(static_cast<float>(OutEvidence.NearbyVisibleEnemies - OutEvidence.NearbyAllies) /
            static_cast<float>(OutEvidence.NearbyVisibleEnemies), 0.f, 1.f) : 0.f;
    OutEvidence.bRecentFire = OutEvidence.ReceivedDirectFireHits > 0 ||
        OutEvidence.NearbyEnemyDirectFireCount > 0 || OutEvidence.SentDirectFireHits > 0;

    const float ReceiptSeverity = FMath::Clamp(OutEvidence.ReceivedDirectFireDamage / 50.f, 0.f, 1.f);
    const float NearbyFireSeverity = FMath::Clamp(
        static_cast<float>(OutEvidence.NearbyEnemyDirectFireCount) / 3.f, 0.f, 1.f);
    const float SentEngagementSeverity = FMath::Clamp(OutEvidence.SentDirectFireDamage / 50.f, 0.f, 1.f);
    OutEvidence.PressureScore = FMath::Clamp(
        OutEvidence.OrganizationRisk * Configuration.OrganizationPressureWeight +
        OutEvidence.HealthRisk * Configuration.HealthPressureWeight +
        ReceiptSeverity * Configuration.ReceivedFirePressureWeight +
        NearbyFireSeverity * Configuration.NearbyFirePressureWeight +
        OutEvidence.LocalDisadvantage * Configuration.LocalDisadvantagePressureWeight +
        SentEngagementSeverity * Configuration.SentFireEngagementWeight, 0.f, 1.f);
}

void UM2SuppressionSimulationSubsystem::UpdateState(const int32 StepIndex, const uint32 StepSeed,
    const TConstArrayView<FUnitSimulationSnapshot> Samples,
    const TMap<FGuid, FM2LocalUnitObservation>& Observations,
    const UM2CombatSimulationSubsystem* Combat, const UM2TacticalDecisionSubsystem* Tactical)
{
    if (!IsConfigured())
    {
        return;
    }

    TArray<FUnitSimulationSnapshot> OrderedSamples;
    OrderedSamples.Reserve(Samples.Num());
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        OrderedSamples.Add(Sample);
    }
    OrderedSamples.Sort([](const FUnitSimulationSnapshot& Left, const FUnitSimulationSnapshot& Right)
    {
        return Left.MemberId < Right.MemberId;
    });

    for (const FUnitSimulationSnapshot& Sample : OrderedSamples)
    {
        FM2SuppressionUnitState& State = UnitStates.FindOrAdd(Sample.MemberId);
        if (State.RetreatThreshold <= 0.f)
        {
            const uint32 JitterHash = HashSuppressionGuid(Mix(SuppressionFnvOffset, StepSeed), Sample.MemberId);
            const float SignedJitter = (static_cast<float>(JitterHash & 0xffffu) / 65535.f) * 2.f - 1.f;
            State.RetreatThreshold = FMath::Clamp(Configuration.RetreatBaseThreshold +
                SignedJitter * Configuration.RetreatThresholdJitter,
                Configuration.PressureWarningThreshold, 1.f);
        }

        const EM2PressureState PreviousState = State.State;
        const FM2LocalUnitObservation* Observation = Observations.Find(Sample.MemberId);
        ComputeEvidence(Sample, Observation, Combat, StepIndex, State.Evidence);

        if (State.bPermanentlyIncapacitated || !FMath::IsFinite(Sample.CurrentHealth) ||
            Sample.CurrentHealth <= 0.f)
        {
            if (!State.bPermanentlyIncapacitated)
            {
                State.bPermanentlyIncapacitated = true;
                Transition(State, EM2PressureState::Incapacitated, StepIndex, TEXT("incapacitated-blocks-all-actions"));
            }
            else
            {
                State.Reason = TEXT("incapacitated-blocks-all-actions");
            }
            RefreshDirective(Sample.MemberId);
            AppendEvent(StepIndex, StepSeed, Sample.MemberId, PreviousState, State, State.Reason);
            continue;
        }

        const float OrganizationRatio = State.Evidence.OrganizationRatio;
        const float DynamicPressure = FMath::Max(0.f, State.Evidence.PressureScore -
            State.Evidence.OrganizationRisk * Configuration.OrganizationPressureWeight -
            State.Evidence.HealthRisk * Configuration.HealthPressureWeight);
        // Battalion sightings still guide navigation. Once behind cover, another
        // member's sight line alone cannot trap this member in Disengaging.
        const bool bPersonallyExposed = Observation && Observation->LocallyVisibleEnemies.ContainsByPredicate(
            [this](const FM2LocalObservedMember& Enemy) { return Enemy.Distance <= Configuration.ThreatRadius; });
        const bool bSheltered = Observation && Observation->AtProtectedApproachCount > 0 && !bPersonallyExposed;
        const bool bHasActionableThreatEvidence = State.Evidence.bRecentFire ||
            (State.Evidence.bVisibleThreat && !bSheltered);
        const bool bPressureReceded = !State.Evidence.bRecentFire && !bPersonallyExposed &&
            DynamicPressure <= Configuration.PressureRecoveryThreshold;
        const bool bSuppressAtCover = State.Evidence.bUnderSuppressiveFire &&
            Observation && Observation->AtProtectedApproachCount > 0;
        const bool bSuppressed = bSuppressAtCover ||
            (DynamicPressure >= Configuration.PressureWarningThreshold && bHasActionableThreatEvidence);

        switch (State.State)
        {
        case EM2PressureState::Disengaging:
            RefreshRetreatGoal(Sample, Observation, State);
            if (State.bAtValidCover && bPressureReceded)
            {
                ++State.SafePressureSteps;
            }
            else
            {
                State.SafePressureSteps = 0;
            }

            if (State.SafePressureSteps >= Configuration.PressureRecoverySteps)
            {
                const FM2TacticalActionDecision* Decision = Tactical ? Tactical->GetDecision(Sample.MemberId) : nullptr;
                const bool bReorganize = OrganizationRatio < Configuration.ReorganizeOrganizationThreshold ||
                    !Decision || Decision->Tactic == EM2TacticalPreference::Aggressive;
                Transition(State, bReorganize ? EM2PressureState::Reorganizing : EM2PressureState::ConservativeHold,
                    StepIndex, bReorganize ? TEXT("safe-pressure-receded-reorganize") :
                    TEXT("safe-pressure-receded-conservative-hold"));
                if (bReorganize)
                {
                    State.StateEndsStep = StepIndex + Configuration.ReorganizeDurationSteps;
                }
                else
                {
                    State.StateEndsStep = StepIndex + Configuration.ConservativeHoldDurationSteps;
                }
            }
            else if (State.Evidence.PressureScore >= State.RetreatThreshold &&
                bHasActionableThreatEvidence)
            {
                State.Reason = TEXT("continue-retreat-under-pressure");
            }
            else
            {
                State.Reason = State.bAtValidCover ? TEXT("retreat-hold-safe-point-await-pressure-decay") :
                    TEXT("retreat-moving-to-cover");
            }
            break;

        case EM2PressureState::Reorganizing:
            if (State.Evidence.PressureScore >= State.RetreatThreshold && bHasActionableThreatEvidence)
            {
                Transition(State, EM2PressureState::Disengaging, StepIndex,
                    TEXT("reengage-pressure-returned-retreat"));
                RefreshRetreatGoal(Sample, Observation, State);
            }
            else if (StepIndex >= State.StateEndsStep)
            {
                Transition(State, EM2PressureState::ConservativeHold, StepIndex,
                    TEXT("reorganization-window-complete-conservative-hold"));
                State.StateEndsStep = StepIndex + Configuration.ConservativeHoldDurationSteps;
            }
            else
            {
                State.Reason = TEXT("reorganizing-can-fire-and-move");
            }
            break;

        case EM2PressureState::ConservativeHold:
            if (State.Evidence.PressureScore >= State.RetreatThreshold && bHasActionableThreatEvidence)
            {
                Transition(State, EM2PressureState::Disengaging, StepIndex,
                    TEXT("conservative-hold-pressure-returned-retreat"));
                RefreshRetreatGoal(Sample, Observation, State);
            }
            else if (bSuppressed)
            {
                Transition(State, EM2PressureState::Suppressed, StepIndex,
                    TEXT("conservative-hold-local-pressure-suppressed"));
            }
            else if (StepIndex >= State.StateEndsStep)
            {
                Transition(State, EM2PressureState::Steady, StepIndex,
                    TEXT("conservative-hold-window-complete"));
            }
            else
            {
                State.Reason = TEXT("conservative-hold-can-fire-not-move");
            }
            break;

        case EM2PressureState::Suppressed:
        case EM2PressureState::Steady:
        case EM2PressureState::Incapacitated:
        default:
            if (State.Evidence.PressureScore >= State.RetreatThreshold && bHasActionableThreatEvidence)
            {
                Transition(State, EM2PressureState::Disengaging, StepIndex,
                    TEXT("pressure-threshold-retreat"));
                RefreshRetreatGoal(Sample, Observation, State);
            }
            else if (bSuppressed)
            {
                Transition(State, EM2PressureState::Suppressed, StepIndex,
                    TEXT("local-pressure-hold"));
            }
            else
            {
                State.SafePressureSteps = 0;
                Transition(State, EM2PressureState::Steady, StepIndex, TEXT("pressure-normal"));
            }
            break;
        }

        RefreshDirective(Sample.MemberId);
        AppendEvent(StepIndex, StepSeed, Sample.MemberId, PreviousState, State, State.Reason);
    }
}
bool UM2SuppressionSimulationSubsystem::RefreshRetreatGoal(const FUnitSimulationSnapshot& Sample,
    const FM2LocalUnitObservation* Observation, FM2SuppressionUnitState& State)
{
    if (!Observation)
    {
        State.RetreatGoal = Sample.Location;
        State.RetreatCoverId.Invalidate();
        State.bAtValidCover = false;
        State.Reason = TEXT("retreat-no-local-observation");
        return false;
    }

    // C1 cannot regenerate cover candidates once no enemy is visible. Preserve the real,
    // previously validated cover point for pressure decay while the unit is already there.
    if (Observation->VisibleEnemies.IsEmpty() && State.RetreatCoverId.IsValid() &&
        FVector::Dist2D(Sample.Location, State.RetreatGoal) <= Configuration.RetreatArrivalTolerance)
    {
        State.bAtValidCover = true;
        State.Reason = TEXT("retreat-safe-cover-threat-cleared");
        return true;
    }

    const FM2LocalObservedMember* NearestThreat = Observation->VisibleEnemies.IsEmpty()
        ? nullptr : &Observation->VisibleEnemies[0];
    auto ScoreCandidate = [NearestThreat, &Sample](const FM2LocalCandidate& Candidate)
    {
        const float PathCost = Candidate.PathCost > 0.f ? Candidate.PathCost : FVector::Dist2D(Sample.Location, Candidate.Location);
        const float ThreatDistance = NearestThreat ? FVector::Dist2D(Candidate.Location, NearestThreat->Location) : 3000.f;
        return PathCost - FMath::Min(ThreatDistance, 3000.f) * 0.35f;
    };

    const FM2LocalCandidate* CurrentCover = nullptr;
    if (State.RetreatCoverId.IsValid())
    {
        CurrentCover = Observation->Candidates.FindByPredicate([&State](const FM2LocalCandidate& Candidate)
        {
            return Candidate.Kind == EM2LocalCandidateKind::SeekCover && Candidate.CoverId == State.RetreatCoverId &&
                Candidate.bFeasible && Candidate.bNavigationProjected && Candidate.bCompletePath;
        });
    }

    const FM2LocalCandidate* BestCover = nullptr;
    const FM2LocalCandidate* BestFallback = nullptr;
    for (const FM2LocalCandidate& Candidate : Observation->Candidates)
    {
        if (!Candidate.bFeasible || !Candidate.bNavigationProjected || !Candidate.bCompletePath)
        {
            continue;
        }
        if (Candidate.Kind == EM2LocalCandidateKind::SeekCover)
        {
            if (!BestCover || ScoreCandidate(Candidate) < ScoreCandidate(*BestCover) ||
                (FMath::IsNearlyEqual(ScoreCandidate(Candidate), ScoreCandidate(*BestCover)) &&
                    Candidate.CoverId < BestCover->CoverId))
            {
                BestCover = &Candidate;
            }
        }
        else if (Candidate.Kind == EM2LocalCandidateKind::Disengage)
        {
            if (!BestFallback || Candidate.PathCost < BestFallback->PathCost ||
                (FMath::IsNearlyEqual(Candidate.PathCost, BestFallback->PathCost) &&
                    Candidate.CoverId < BestFallback->CoverId))
            {
                BestFallback = &Candidate;
            }
        }
    }

    bool bTopologyChanged = false;
    if (CurrentCover && FMath::Abs(CurrentCover->PathCost - State.RetreatPathCost) >
        Configuration.RecenterPathCostDelta)
    {
        bTopologyChanged = true;
    }

    const FM2LocalCandidate* Selected = CurrentCover;
    if (BestCover)
    {
        if (!Selected || ScoreCandidate(*BestCover) + Configuration.RecenterPathCostDelta <
            ScoreCandidate(*Selected))
        {
            Selected = BestCover;
        }
    }
    else if (!Selected)
    {
        Selected = BestFallback;
    }

    if (!Selected)
    {
        State.RetreatGoal = Sample.Location;
        State.RetreatCoverId.Invalidate();
        State.RetreatPathCost = 0.f;
        State.bAtValidCover = false;
        State.Reason = TEXT("retreat-no-feasible-route");
        return false;
    }

    const bool bGoalChanged = !FVector::PointsAreNear(State.RetreatGoal, Selected->Location, 1.f) ||
        State.RetreatCoverId != Selected->CoverId;
    if (bGoalChanged || bTopologyChanged)
    {
        ++State.RetreatGoalRevision;
        State.Reason = bGoalChanged ? TEXT("retreat-cover-goal-reselected") :
            TEXT("retreat-path-topology-changed-replan");
    }
    State.RetreatGoal = Selected->Location;
    State.RetreatCoverId = Selected->CoverId;
    State.RetreatPathCost = Selected->PathCost;
    State.bAtValidCover = Selected->CoverId.IsValid() &&
        FVector::Dist2D(Sample.Location, Selected->Location) <= Configuration.RetreatArrivalTolerance;
    return true;
}

void UM2SuppressionSimulationSubsystem::Transition(FM2SuppressionUnitState& State,
    const EM2PressureState NewState, const int32 StepIndex, const FString& Reason)
{
    if (State.State != NewState)
    {
        State.State = NewState;
        State.StateEnteredStep = StepIndex;
        State.StateEndsStep = INDEX_NONE;
        State.SafePressureSteps = 0;
    }
    State.Reason = Reason;
}

void UM2SuppressionSimulationSubsystem::RefreshDirective(const FGuid& MemberId)
{
    const FM2SuppressionUnitState* State = UnitStates.Find(MemberId);
    if (!State)
    {
        Directives.Remove(MemberId);
        FireEligibility.Remove(MemberId);
        return;
    }

    FM2PressureDirective Directive;
    Directive.State = State->State;
    Directive.Evidence = State->Evidence;
    Directive.RetreatGoal = State->RetreatGoal;
    Directive.RetreatCoverId = State->RetreatCoverId;
    Directive.GoalRevision = State->RetreatGoalRevision;
    Directive.Reason = State->Reason;
    if (State->Evidence.bUnderSuppressiveFire)
    {
        // Units in transit can still finish moving to cover.
        Directive.HitProbabilityMultiplier = Configuration.SuppressedAccuracyMultiplier;
    }

    switch (State->State)
    {
    case EM2PressureState::Disengaging:
        Directive.bCanAct = true;
        Directive.bCanMove = true;
        Directive.bCanFire = false;
        Directive.bForceRetreat = true;
        break;
    case EM2PressureState::Suppressed:
        Directive.bCanAct = true;
        Directive.bCanMove = false;
        Directive.bCanFire = true;
        Directive.bForceHold = true;
        Directive.HitProbabilityMultiplier = Configuration.SuppressedAccuracyMultiplier;
        break;
    case EM2PressureState::ConservativeHold:
        Directive.bCanAct = true;
        Directive.bCanMove = false;
        Directive.bCanFire = true;
        Directive.bForceHold = true;
        break;
    case EM2PressureState::Reorganizing:
        Directive.bCanAct = true;
        Directive.bCanMove = true;
        Directive.bCanFire = true;
        break;
    case EM2PressureState::Incapacitated:
        Directive.bCanAct = false;
        Directive.bCanMove = false;
        Directive.bCanFire = false;
        break;
    case EM2PressureState::Steady:
    default:
        break;
    }

    Directives.Add(MemberId, MoveTemp(Directive));
    FireEligibility.Add(MemberId, State->State != EM2PressureState::Disengaging &&
        State->State != EM2PressureState::Incapacitated);
}
void UM2SuppressionSimulationSubsystem::AppendEvent(const int32 StepIndex, const uint32 StepSeed,
    const FGuid& MemberId, const EM2PressureState PreviousState, const FM2SuppressionUnitState& State,
    const FString& Reason)
{
    FM2SuppressionEvent Event;
    Event.StepIndex = StepIndex;
    Event.StepSeed = static_cast<int64>(StepSeed);
    Event.MemberId = MemberId;
    Event.PreviousState = PreviousState;
    Event.State = State.State;
    Event.Evidence = State.Evidence;
    Event.RetreatThreshold = State.RetreatThreshold;
    Event.RetreatGoal = State.RetreatGoal;
    Event.RetreatCoverId = State.RetreatCoverId;
    Event.GoalRevision = State.RetreatGoalRevision;
    Event.Reason = Reason;

    StateChecksum = Mix(StateChecksum, static_cast<uint32>(StepIndex));
    StateChecksum = Mix(StateChecksum, StepSeed);
    StateChecksum = MixGuid(StateChecksum, MemberId);
    StateChecksum = Mix(StateChecksum, static_cast<uint32>(Event.PreviousState));
    StateChecksum = Mix(StateChecksum, static_cast<uint32>(Event.State));
    StateChecksum = Mix(StateChecksum, QuantizeSuppressionRatio(Event.Evidence.PressureScore));
    StateChecksum = Mix(StateChecksum, QuantizeSuppressionRatio(Event.Evidence.OrganizationRatio));
    StateChecksum = Mix(StateChecksum, static_cast<uint32>(Event.Evidence.ReceivedDirectFireHits));
    StateChecksum = Mix(StateChecksum, static_cast<uint32>(Event.Evidence.SentDirectFireHits));
    StateChecksum = Mix(StateChecksum, static_cast<uint32>(Event.Evidence.NearbyEnemyDirectFireCount));
    StateChecksum = Mix(StateChecksum, Event.Evidence.bUnderSuppressiveFire ? 1u : 0u);
    StateChecksum = MixVector(StateChecksum, Event.RetreatGoal);
    StateChecksum = MixGuid(StateChecksum, Event.RetreatCoverId);
    StateChecksum = Mix(StateChecksum, static_cast<uint32>(Event.GoalRevision));

    EventRing.Add(MoveTemp(Event));
    if (EventRing.Num() > Configuration.EventRingCapacity)
    {
        EventRing.RemoveAt(0, 1, EAllowShrinking::No);
        ++DroppedEventCount;
    }
}

FString UM2SuppressionSimulationSubsystem::GetStateTranscript() const
{
    FString Result;
    for (const FM2SuppressionEvent& Event : EventRing)
    {
        Result += FString::Printf(
            TEXT("S%d|SEED=%08X|%s|%s>%s|P=%.4f|TH=%.4f|ORG=%.3f|H=%.3f|RX=%d/%.1f|TX=%d/%.1f|NF=%d|E=%d|A=%d|D=%.3f|COVER=%s|REV=%d|GOAL=(%.2f,%.2f,%.2f)|%s\n"),
            Event.StepIndex, static_cast<uint32>(Event.StepSeed), *Event.MemberId.ToString(EGuidFormats::Short),
            *StateText(Event.PreviousState), *StateText(Event.State), Event.Evidence.PressureScore,
            Event.RetreatThreshold, Event.Evidence.OrganizationRatio, Event.Evidence.HealthRatio,
            Event.Evidence.ReceivedDirectFireHits, Event.Evidence.ReceivedDirectFireDamage,
            Event.Evidence.SentDirectFireHits, Event.Evidence.SentDirectFireDamage,
            Event.Evidence.NearbyEnemyDirectFireCount, Event.Evidence.NearbyVisibleEnemies,
            Event.Evidence.NearbyAllies, Event.Evidence.LocalDisadvantage,
            *Event.RetreatCoverId.ToString(EGuidFormats::Short), Event.GoalRevision,
            Event.RetreatGoal.X, Event.RetreatGoal.Y, Event.RetreatGoal.Z, *Event.Reason);
    }
    return Result;
}

FString UM2SuppressionSimulationSubsystem::StateText(const EM2PressureState State)
{
    switch (State)
    {
    case EM2PressureState::Suppressed: return TEXT("Suppressed");
    case EM2PressureState::Disengaging: return TEXT("Disengaging");
    case EM2PressureState::Reorganizing: return TEXT("Reorganizing");
    case EM2PressureState::ConservativeHold: return TEXT("ConservativeHold");
    case EM2PressureState::Incapacitated: return TEXT("Incapacitated");
    case EM2PressureState::Steady:
    default: return TEXT("Steady");
    }
}

uint32 UM2SuppressionSimulationSubsystem::Mix(const uint32 Hash, const uint32 Value) const
{
    return (Hash ^ Value) * SuppressionFnvPrime;
}

uint32 UM2SuppressionSimulationSubsystem::MixGuid(uint32 Hash, const FGuid& Guid) const
{
    return HashSuppressionGuid(Hash, Guid);
}

uint32 UM2SuppressionSimulationSubsystem::MixVector(uint32 Hash, const FVector& Vector) const
{
    Hash = Mix(Hash, QuantizeSuppressionCoordinate(Vector.X));
    Hash = Mix(Hash, QuantizeSuppressionCoordinate(Vector.Y));
    return Mix(Hash, QuantizeSuppressionCoordinate(Vector.Z));
}
