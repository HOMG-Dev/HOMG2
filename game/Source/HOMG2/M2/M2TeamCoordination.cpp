#include "M2/M2TeamCoordination.h"

#include "M2/M2CombatSimulation.h"
#include "M2/M2TacticalDecision.h"

namespace
{
constexpr uint32 CoordinationFnvOffset = 2166136261u;
constexpr uint32 CoordinationFnvPrime = 16777619u;
constexpr float MovementEvidenceThreshold = 1.f;
}

bool UM2TeamCoordinationSubsystem::Configure(const FM2TeamCoordinationConfiguration& InConfiguration)
{
    if (!FMath::IsFinite(InConfiguration.SupportRadius) || InConfiguration.SupportRadius <= 0.f ||
        !FMath::IsFinite(InConfiguration.UncoveredThreatSelfDefenseRange) ||
        InConfiguration.UncoveredThreatSelfDefenseRange <= 0.f ||
        !FMath::IsFinite(InConfiguration.UncoveredMoverSelfDefenseRange) ||
        InConfiguration.UncoveredMoverSelfDefenseRange <= 0.f ||
        InConfiguration.MaximumRespondersPerThreat < 1 || InConfiguration.MaximumRespondersPerThreat > 12 ||
        InConfiguration.MinimumRoleSteps <= 0 || InConfiguration.MaximumRoleSteps < InConfiguration.MinimumRoleSteps ||
        InConfiguration.CoverLeaseSteps <= 0 || InConfiguration.EventRingCapacity <= 0 ||
        !FMath::IsFinite(InConfiguration.RoleScoreWeight) || InConfiguration.RoleScoreWeight < 0.f ||
        !FMath::IsFinite(InConfiguration.CoverLeaseScoreWeight) || InConfiguration.CoverLeaseScoreWeight < 0.f)
    {
        bConfigured = false;
        return false;
    }

    Configuration = InConfiguration;
    bConfigured = true;
    bSharedSignalsEnabled = InConfiguration.bEnableSharedSignals;
    ResetRun();
    return true;
}

bool UM2TeamCoordinationSubsystem::IsConfigured() const
{
    return bConfigured &&
        FMath::IsFinite(Configuration.SupportRadius) && Configuration.SupportRadius > 0.f &&
        FMath::IsFinite(Configuration.UncoveredThreatSelfDefenseRange) &&
        Configuration.UncoveredThreatSelfDefenseRange > 0.f &&
        FMath::IsFinite(Configuration.UncoveredMoverSelfDefenseRange) &&
        Configuration.UncoveredMoverSelfDefenseRange > 0.f &&
        Configuration.MaximumRespondersPerThreat >= 1 && Configuration.MaximumRespondersPerThreat <= 12 &&
        Configuration.MinimumRoleSteps > 0 &&
        Configuration.MaximumRoleSteps >= Configuration.MinimumRoleSteps &&
        Configuration.CoverLeaseSteps > 0 &&
        Configuration.EventRingCapacity > 0;
}

void UM2TeamCoordinationSubsystem::ResetRun()
{
    Roles.Reset();
    Partners.Reset();
    RoleStartSteps.Reset();
    RoleCycles.Reset();
    PreviousPositions.Reset();
    CurrentPositions.Reset();
    PreviousVisibleEnemyIds.Reset();
    CoverLeases.Reset();
    FireEligibility.Reset();
    PreferredFireTargets.Reset();
    StepEvidence.Reset();
    RoleSwapMembers.Reset();
    Signals.Reset();
    SignalRing.Reset();
    CoordinationChecksum = Mix(CoordinationFnvOffset, 0xC3000001u);
    TotalSignalsAppended = 0;
    DroppedSignalCount = 0;
}

void UM2TeamCoordinationSubsystem::SetSharedSignalsEnabledInternal(const bool bEnabled)
{
    bSharedSignalsEnabled = bEnabled;
    if (!bEnabled)
    {
        Roles.Reset();
        Partners.Reset();
        RoleStartSteps.Reset();
        RoleCycles.Reset();
        CoverLeases.Reset();
        FireEligibility.Reset();
        PreferredFireTargets.Reset();
        StepEvidence.Reset();
        RoleSwapMembers.Reset();
        Signals.Reset();
    }
}

#if WITH_DEV_AUTOMATION_TESTS
void UM2TeamCoordinationSubsystem::SetTestSharedSignalsEnabled(const bool bEnabled)
{
    SetSharedSignalsEnabledInternal(bEnabled);
}
#endif

void UM2TeamCoordinationSubsystem::UpdateCoordination(const int32 StepIndex, const uint32 StepSeed,
    const TConstArrayView<FUnitSimulationSnapshot> Samples,
    const TMap<FGuid, FM2LocalUnitObservation>& Observations,
    const UM2TacticalDecisionSubsystem* Tactical,
    const UM2CombatSimulationSubsystem* Combat)
{
    Signals.Reset();
    StepEvidence.Reset();
    RoleSwapMembers.Reset();
    CurrentPositions.Reset();

    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        if (Sample.MemberId.IsValid() && FMath::IsFinite(Sample.CurrentHealth) && Sample.CurrentHealth > 0.f)
        {
            CurrentPositions.Add(Sample.MemberId, Sample.Location);
        }
    }

    if (!IsConfigured())
    {
        return;
    }

    if (!bSharedSignalsEnabled)
    {
        Roles.Reset();
        Partners.Reset();
        RoleStartSteps.Reset();
        RoleCycles.Reset();
        CoverLeases.Reset();
        FireEligibility.Reset();
        PreviousPositions = CurrentPositions;
        PreviousVisibleEnemyIds.Reset();
        for (const TPair<FGuid, FM2LocalUnitObservation>& Pair : Observations)
        {
            TSet<FGuid>& VisibleIds = PreviousVisibleEnemyIds.FindOrAdd(Pair.Key);
            for (const FM2LocalObservedMember& Enemy : Pair.Value.VisibleEnemies)
            {
                VisibleIds.Add(Enemy.MemberId);
            }
        }
        return;
    }

    BuildLocalPairs(StepIndex, StepSeed, Samples, Observations, Tactical, Combat);
    RefreshCoverLeases(StepIndex, Tactical);

    FireEligibility.Reset();
    PreferredFireTargets.Reset();
    TMap<FGuid, bool> SupportCanEngage;
    TArray<FGuid> RoleMembers;
    for (const TPair<FGuid, EM2CoordinationRole>& Pair : Roles)
    {
        if (Pair.Value == EM2CoordinationRole::FireSupport)
        {
            const auto* Decision = Tactical ? Tactical->GetDecision(Pair.Key) : nullptr;
            const auto* Observation = Observations.Find(Pair.Key);
            const bool bMovingToCover = Decision && Decision->bValid && Observation &&
                Decision->Action == EM2LocalCandidateKind::SeekCover && Decision->CoverId.IsValid() &&
                FVector::DistSquared2D(Observation->ObserverLocation, Decision->GoalLocation) > FMath::Square(100.f);
            SupportCanEngage.Add(Pair.Key, !bMovingToCover);
            FireEligibility.Add(Pair.Key, false);
        }
        if (Pair.Value != EM2CoordinationRole::None)
        {
            RoleMembers.Add(Pair.Key);
        }
    }
    RoleMembers.Sort([](const FGuid& Left, const FGuid& Right) { return Left < Right; });
    TMap<FGuid, int32> RespondersPerThreat;
    const auto RecordThreatResponse = [&RespondersPerThreat](const FGuid& ThreatId)
    {
        ++RespondersPerThreat.FindOrAdd(ThreatId);
    };
    // Fire-support members select local or shared current contacts. Shared-only
    // assignments are resolved as suppressive fire by the combat subsystem.
    // Spread shooters across threats first and cap any one target at two responders.
    for (const FGuid& SupportId : RoleMembers)
    {
        if (Roles.FindRef(SupportId) != EM2CoordinationRole::FireSupport ||
            !SupportCanEngage.FindRef(SupportId))
        {
            continue;
        }
        const FGuid MoverId = Partners.FindRef(SupportId);
        const FM2LocalUnitObservation* SupportObservation = Observations.Find(SupportId);
        const FUnitSimulationSnapshot* SupportSample = Samples.FindByPredicate(
            [&SupportId](const FUnitSimulationSnapshot& Sample) { return Sample.MemberId == SupportId; });
        if (!MoverId.IsValid() || !SupportObservation || !SupportSample ||
            !FMath::IsFinite(SupportSample->Equipment.Range) || SupportSample->Equipment.Range <= 0.f)
        {
            continue;
        }

        const FM2LocalObservedMember* BestThreat = nullptr;
        const FM2LocalObservedMember* BestUnclaimedThreat = nullptr;
        const FM2LocalObservedMember* BestUnderCapacityThreat = nullptr;
        for (const FM2LocalObservedMember& SupportThreat : SupportObservation->VisibleEnemies)
        {
            const int32 Responders = RespondersPerThreat.FindRef(SupportThreat.MemberId);
            if (!SupportThreat.MemberId.IsValid() || SupportThreat.Distance > SupportSample->Equipment.Range ||
                Responders >= Configuration.MaximumRespondersPerThreat)
            {
                continue;
            }
            if (!BestThreat || SupportThreat.Distance < BestThreat->Distance ||
                (FMath::IsNearlyEqual(SupportThreat.Distance, BestThreat->Distance, 0.01f) &&
                    SupportThreat.MemberId < BestThreat->MemberId))
            {
                BestThreat = &SupportThreat;
            }
            if (Responders == 0 &&
                (!BestUnclaimedThreat || SupportThreat.Distance < BestUnclaimedThreat->Distance ||
                    (FMath::IsNearlyEqual(SupportThreat.Distance, BestUnclaimedThreat->Distance, 0.01f) &&
                        SupportThreat.MemberId < BestUnclaimedThreat->MemberId)))
            {
                BestUnclaimedThreat = &SupportThreat;
            }
            else if (Responders > 0 &&
                (!BestUnderCapacityThreat || SupportThreat.Distance < BestUnderCapacityThreat->Distance ||
                    (FMath::IsNearlyEqual(SupportThreat.Distance, BestUnderCapacityThreat->Distance, 0.01f) &&
                        SupportThreat.MemberId < BestUnderCapacityThreat->MemberId)))
            {
                BestUnderCapacityThreat = &SupportThreat;
            }
        }
        BestThreat = BestUnclaimedThreat ? BestUnclaimedThreat : BestUnderCapacityThreat;
        if (BestThreat)
        {
            PreferredFireTargets.Add(SupportId, BestThreat->MemberId);
            FireEligibility.Add(SupportId, true);
            RecordThreatResponse(BestThreat->MemberId);
        }
    }

    // The mover normally stays off the firing schedule while its partner covers it.
    // If a shared contact is not assigned to its supporter,
    // allow bounded self-defense regardless of which direction the threat approaches.
    for (const FGuid& MoverId : RoleMembers)
    {
        if (Roles.FindRef(MoverId) != EM2CoordinationRole::Mover)
        {
            continue;
        }

        const FGuid SupportId = Partners.FindRef(MoverId);
        const FM2LocalUnitObservation* MoverObservation = Observations.Find(MoverId);
        const FUnitSimulationSnapshot* MoverSample = Samples.FindByPredicate(
            [&MoverId](const FUnitSimulationSnapshot& Sample) { return Sample.MemberId == MoverId; });
        if (!SupportId.IsValid() || !MoverObservation || !MoverSample ||
            !FMath::IsFinite(MoverSample->Equipment.Range) || MoverSample->Equipment.Range <= 0.f)
        {
            continue;
        }

        const FM2LocalObservedMember* BestThreat = nullptr;
        for (const FM2LocalObservedMember& Threat : MoverObservation->VisibleEnemies)
        {
            const float SelfDefenseRange = FMath::Min(MoverSample->Equipment.Range,
                Configuration.UncoveredMoverSelfDefenseRange);
            if (!Threat.MemberId.IsValid() || RespondersPerThreat.FindRef(Threat.MemberId) >= Configuration.MaximumRespondersPerThreat ||
                Threat.Distance > SelfDefenseRange)
            {
                continue;
            }

            const bool bSupportCanCoverThreat = FireEligibility.FindRef(SupportId) &&
                PreferredFireTargets.FindRef(SupportId) == Threat.MemberId;
            if (bSupportCanCoverThreat)
            {
                continue;
            }
            if (!BestThreat || Threat.Distance < BestThreat->Distance ||
                (FMath::IsNearlyEqual(Threat.Distance, BestThreat->Distance, 0.01f) &&
                    Threat.MemberId < BestThreat->MemberId))
            {
                BestThreat = &Threat;
            }
        }
        if (BestThreat)
        {
            FireEligibility.Add(MoverId, true);
            PreferredFireTargets.Add(MoverId, BestThreat->MemberId);
            RecordThreatResponse(BestThreat->MemberId);
        }
    }

    // The battalion commander assigns unpaired members from shared current contacts.
    // Prefer uncovered targets first, then use the remaining configured response
    // slot to reinforce a shared or flanking threat without forming a firing mob.
    TArray<const FUnitSimulationSnapshot*> UnpairedMembers;
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        if (!Sample.MemberId.IsValid() || Sample.CurrentHealth <= 0.f ||
            Roles.Contains(Sample.MemberId) || !FMath::IsFinite(Sample.Equipment.Range) ||
            Sample.Equipment.Range <= 0.f)
        {
            continue;
        }
        UnpairedMembers.Add(&Sample);
    }
    UnpairedMembers.Sort([](const FUnitSimulationSnapshot& Left, const FUnitSimulationSnapshot& Right)
    {
        return Left.MemberId < Right.MemberId;
    });

    for (const FUnitSimulationSnapshot* SamplePtr : UnpairedMembers)
    {
        const FUnitSimulationSnapshot& Sample = *SamplePtr;
        const FM2LocalUnitObservation* Observation = Observations.Find(Sample.MemberId);
        if (!Observation)
        {
            continue;
        }
        const float SelfDefenseRange = FMath::Min(Sample.Equipment.Range,
            Configuration.UncoveredThreatSelfDefenseRange);
        const FM2LocalObservedMember* BestThreat = nullptr;
        const FM2LocalObservedMember* BestUnclaimedThreat = nullptr;
        const FM2LocalObservedMember* BestUnderCapacityThreat = nullptr;
        for (const FM2LocalObservedMember& Threat : Observation->VisibleEnemies)
        {
            const int32 Responders = RespondersPerThreat.FindRef(Threat.MemberId);
            if (Threat.MemberId.IsValid() && Responders < Configuration.MaximumRespondersPerThreat &&
                Threat.Distance <= SelfDefenseRange &&
                (!BestThreat || Threat.Distance < BestThreat->Distance ||
                    (FMath::IsNearlyEqual(Threat.Distance, BestThreat->Distance, 0.01f) &&
                        Threat.MemberId < BestThreat->MemberId)))
            {
                BestThreat = &Threat;
            }
            if (Threat.MemberId.IsValid() && Threat.Distance <= SelfDefenseRange && Responders < Configuration.MaximumRespondersPerThreat &&
                Responders == 0 &&
                (!BestUnclaimedThreat || Threat.Distance < BestUnclaimedThreat->Distance ||
                    (FMath::IsNearlyEqual(Threat.Distance, BestUnclaimedThreat->Distance, 0.01f) &&
                        Threat.MemberId < BestUnclaimedThreat->MemberId)))
            {
                BestUnclaimedThreat = &Threat;
            }
            else if (Threat.MemberId.IsValid() && Responders > 0 && Responders < Configuration.MaximumRespondersPerThreat &&
                Threat.Distance <= SelfDefenseRange &&
                (!BestUnderCapacityThreat || Threat.Distance < BestUnderCapacityThreat->Distance ||
                    (FMath::IsNearlyEqual(Threat.Distance, BestUnderCapacityThreat->Distance, 0.01f) &&
                        Threat.MemberId < BestUnderCapacityThreat->MemberId)))
            {
                BestUnderCapacityThreat = &Threat;
            }
        }
        BestThreat = BestUnclaimedThreat ? BestUnclaimedThreat : BestUnderCapacityThreat;
        if (BestThreat)
        {
            FireEligibility.Add(Sample.MemberId, true);
            PreferredFireTargets.Add(Sample.MemberId, BestThreat->MemberId);
            RecordThreatResponse(BestThreat->MemberId);
        }
    }

    // Emit only directed signals whose source is present in the observer's C1 ally view.
    for (const FGuid& MemberA : RoleMembers)
    {
        const FGuid MemberB = Partners.FindRef(MemberA);
        if (!MemberB.IsValid() || !(MemberA < MemberB))
        {
            continue;
        }

        for (int32 Direction = 0; Direction < 2; ++Direction)
        {
            const FGuid& ObserverId = Direction == 0 ? MemberA : MemberB;
            const FGuid& SourceMemberId = Direction == 0 ? MemberB : MemberA;
            const FM2LocalUnitObservation* Observation = Observations.Find(ObserverId);
            if (!Observation || !IsLocalAlly(*Observation, SourceMemberId, ObserverId))
            {
                continue;
            }

            const FStepPairEvidence& Evidence = StepEvidence.FindRef(SourceMemberId);
            FGuid ReservedCoverId;
            int32 LeaseUntilStep = INDEX_NONE;
            for (const TPair<FGuid, FCoverLeaseState>& LeasePair : CoverLeases)
            {
                if (LeasePair.Value.OwnerId == SourceMemberId && LeasePair.Value.UntilStep > StepIndex)
                {
                    if (!ReservedCoverId.IsValid() || LeasePair.Key < ReservedCoverId)
                    {
                        ReservedCoverId = LeasePair.Key;
                        LeaseUntilStep = LeasePair.Value.UntilStep;
                    }
                }
            }

            FM2TeamCoordinationSignal Signal;
            Signal.StepIndex = StepIndex;
            Signal.StepSeed = static_cast<int64>(StepSeed);
            Signal.ObserverId = ObserverId;
            Signal.SourceMemberId = SourceMemberId;
            Signal.PartnerId = ObserverId;
            Signal.Role = GetRole(SourceMemberId);
            Signal.bRoleSwap = RoleSwapMembers.Contains(SourceMemberId);
            Signal.bActualMovementPreviousStep = Evidence.bActualMovement;
            Signal.bActualFireSupportPreviousStep = Evidence.bActualFireSupport;
            Signal.bPairCompletePreviousStep = Evidence.bPairComplete;
            Signal.D1ProjectileId = Evidence.ProjectileId;
            Signal.D1DamageEventId = Evidence.DamageEventId;
            Signal.FireTargetId = Evidence.FireTargetId;
            Signal.ReservedCoverId = ReservedCoverId;
            Signal.CoverLeaseUntilStep = LeaseUntilStep;
            Signal.Detail = FString::Printf(
                TEXT("pair=%s/%s previousStep=%d moved=%d fired=%d cover=%s until=%d"),
                *MemberA.ToString(EGuidFormats::Short), *MemberB.ToString(EGuidFormats::Short),
                StepIndex - 1, Signal.bActualMovementPreviousStep ? 1 : 0,
                Signal.bActualFireSupportPreviousStep ? 1 : 0,
                *ReservedCoverId.ToString(EGuidFormats::Short), LeaseUntilStep);
            Signals.Add(MoveTemp(Signal));
        }
    }

    Signals.Sort([](const FM2TeamCoordinationSignal& Left, const FM2TeamCoordinationSignal& Right)
    {
        if (Left.ObserverId != Right.ObserverId)
        {
            return Left.ObserverId < Right.ObserverId;
        }
        return Left.SourceMemberId < Right.SourceMemberId;
    });
    for (FM2TeamCoordinationSignal& Signal : Signals)
    {
        AppendSignal(MoveTemp(Signal));
    }

    PreviousPositions = CurrentPositions;
    PreviousVisibleEnemyIds.Reset();
    for (const TPair<FGuid, FM2LocalUnitObservation>& Pair : Observations)
    {
        TSet<FGuid>& VisibleIds = PreviousVisibleEnemyIds.FindOrAdd(Pair.Key);
        for (const FM2LocalObservedMember& Enemy : Pair.Value.VisibleEnemies)
        {
            VisibleIds.Add(Enemy.MemberId);
        }
    }
}

void UM2TeamCoordinationSubsystem::ApplyAuthoritativeAvailability(
    const TConstArrayView<FUnitSimulationSnapshot> Samples)
{
    TSet<FGuid> IncapacitatedIds;
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        if (Sample.MemberId.IsValid() && (!FMath::IsFinite(Sample.CurrentHealth) || Sample.CurrentHealth <= 0.f))
        {
            IncapacitatedIds.Add(Sample.MemberId);
        }
    }
    if (IncapacitatedIds.IsEmpty()) return;

    TSet<FGuid> AffectedIds = IncapacitatedIds;
    for (const TPair<FGuid, FGuid>& Pair : Partners)
    {
        if (IncapacitatedIds.Contains(Pair.Key) && Pair.Value.IsValid())
        {
            AffectedIds.Add(Pair.Value);
        }
    }
    for (const FGuid& MemberId : AffectedIds)
    {
        Roles.Remove(MemberId);
        Partners.Remove(MemberId);
        RoleStartSteps.Remove(MemberId);
        RoleCycles.Remove(MemberId);
        FireEligibility.Remove(MemberId);
        PreferredFireTargets.Remove(MemberId);
        CurrentPositions.Remove(MemberId);
        PreviousPositions.Remove(MemberId);
        StepEvidence.Remove(MemberId);
        RoleSwapMembers.Remove(MemberId);
    }

    TArray<FGuid> ExpiredLeaseIds;
    for (const TPair<FGuid, FCoverLeaseState>& Pair : CoverLeases)
    {
        if (IncapacitatedIds.Contains(Pair.Value.OwnerId))
        {
            ExpiredLeaseIds.Add(Pair.Key);
        }
    }
    for (const FGuid& CoverId : ExpiredLeaseIds) CoverLeases.Remove(CoverId);

    Signals.RemoveAll([&IncapacitatedIds](const FM2TeamCoordinationSignal& Signal)
    {
        return IncapacitatedIds.Contains(Signal.SourceMemberId);
    });
}

void UM2TeamCoordinationSubsystem::BuildLocalPairs(const int32 StepIndex, const uint32 StepSeed,
    const TConstArrayView<FUnitSimulationSnapshot> Samples,
    const TMap<FGuid, FM2LocalUnitObservation>& Observations,
    const UM2TacticalDecisionSubsystem* Tactical,
    const UM2CombatSimulationSubsystem* Combat)
{
    const TMap<FGuid, EM2CoordinationRole> OldRoles = Roles;
    const TMap<FGuid, FGuid> OldPartners = Partners;
    const TMap<FGuid, int32> OldRoleStartSteps = RoleStartSteps;
    const TMap<FGuid, int32> OldRoleCycles = RoleCycles;

    TArray<FGuid> AvailableMembers;
    TMap<FGuid, const FUnitSimulationSnapshot*> SamplesById;
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        if (Sample.MemberId.IsValid() && FMath::IsFinite(Sample.CurrentHealth) && Sample.CurrentHealth > 0.f)
        {
            AvailableMembers.Add(Sample.MemberId);
            SamplesById.Add(Sample.MemberId, &Sample);
        }
    }
    AvailableMembers.Sort([](const FGuid& Left, const FGuid& Right) { return Left < Right; });

    struct FLocalPair
    {
        FGuid MemberA;
        FGuid MemberB;
    };

    TArray<FLocalPair> Pairs;
    TSet<FGuid> Assigned;
    for (const FGuid& MemberId : AvailableMembers)
    {
        if (Assigned.Contains(MemberId))
        {
            continue;
        }
        const FM2LocalUnitObservation* Observation = Observations.Find(MemberId);
        const FUnitSimulationSnapshot* const* MemberSample = SamplesById.Find(MemberId);
        if (!Observation || !MemberSample)
        {
            continue;
        }

        const FM2LocalObservedMember* BestAlly = nullptr;
        for (const FM2LocalObservedMember& Ally : Observation->Allies)
        {
            if (Assigned.Contains(Ally.MemberId) || Ally.MemberId == MemberId ||
                Ally.BattalionId != (*MemberSample)->BattalionId || Ally.Distance > Configuration.SupportRadius)
            {
                continue;
            }
            const FM2LocalUnitObservation* AllyObservation = Observations.Find(Ally.MemberId);
            if (!AllyObservation || !IsLocalAlly(*AllyObservation, MemberId, Ally.MemberId))
            {
                continue;
            }
            if (!BestAlly || Ally.Distance < BestAlly->Distance ||
                (FMath::IsNearlyEqual(Ally.Distance, BestAlly->Distance, 0.01f) && Ally.MemberId < BestAlly->MemberId))
            {
                BestAlly = &Ally;
            }
        }

        if (!BestAlly)
        {
            continue;
        }
        FLocalPair Pair;
        Pair.MemberA = MemberId < BestAlly->MemberId ? MemberId : BestAlly->MemberId;
        Pair.MemberB = MemberId < BestAlly->MemberId ? BestAlly->MemberId : MemberId;
        Pairs.Add(Pair);
        Assigned.Add(Pair.MemberA);
        Assigned.Add(Pair.MemberB);
    }

    TMap<FGuid, FGuid> NewPartners;
    TMap<FGuid, EM2CoordinationRole> NewRoles;
    TMap<FGuid, int32> NewRoleStartSteps;
    TMap<FGuid, int32> NewRoleCycles;
    for (const FLocalPair& Pair : Pairs)
    {
        EM2CoordinationRole RoleA = EM2CoordinationRole::None;
        EM2CoordinationRole RoleB = EM2CoordinationRole::None;
        int32 RoleStartStep = StepIndex;
        int32 RoleCycle = 0;
        const FGuid* OldPartnerA = OldPartners.Find(Pair.MemberA);
        const bool bRetainedPair = OldPartnerA && *OldPartnerA == Pair.MemberB &&
            OldRoles.Contains(Pair.MemberA) && OldRoles.Contains(Pair.MemberB);
        if (bRetainedPair)
        {
            RoleA = OldRoles.FindRef(Pair.MemberA);
            RoleB = OldRoles.FindRef(Pair.MemberB);
            RoleStartStep = OldRoleStartSteps.FindRef(Pair.MemberA);
            RoleCycle = OldRoleCycles.FindRef(Pair.MemberA);
            if (RoleA == EM2CoordinationRole::None || RoleB == EM2CoordinationRole::None || RoleA == RoleB)
            {
                RoleA = EM2CoordinationRole::None;
                RoleB = EM2CoordinationRole::None;
            }
        }

        if (RoleA == EM2CoordinationRole::None || RoleB == EM2CoordinationRole::None)
        {
            const bool bAMoves = (ComputePairRoleSeed(StepSeed, Pair.MemberA, Pair.MemberB) & 1u) != 0;
            RoleA = bAMoves ? EM2CoordinationRole::Mover : EM2CoordinationRole::FireSupport;
            RoleB = bAMoves ? EM2CoordinationRole::FireSupport : EM2CoordinationRole::Mover;
            RoleStartStep = StepIndex;
            RoleCycle = 0;
        }
        else
        {
            const FGuid MoverId = RoleA == EM2CoordinationRole::Mover ? Pair.MemberA : Pair.MemberB;
            const FGuid SupportId = MoverId == Pair.MemberA ? Pair.MemberB : Pair.MemberA;
            bool bMoverActuallyMoved = false;
            const FVector* PreviousLocation = PreviousPositions.Find(MoverId);
            const FVector* CurrentLocation = CurrentPositions.Find(MoverId);
            if (PreviousLocation && CurrentLocation)
            {
                bMoverActuallyMoved = FVector::DistSquared2D(*PreviousLocation, *CurrentLocation) >
                    FMath::Square(MovementEvidenceThreshold);
            }

            const TSet<FGuid>* CoveredTargets = PreviousVisibleEnemyIds.Find(MoverId);
            FGuid ProjectileId;
            FGuid DamageEventId;
            FGuid FireTargetId;
            const bool bSupportActuallyFired = CoveredTargets && FindPreviousStepFire(
                Combat, StepIndex - 1, SupportId, *CoveredTargets, ProjectileId, DamageEventId, FireTargetId);
            const bool bPairComplete = bMoverActuallyMoved && bSupportActuallyFired;

            FStepPairEvidence MoverEvidence;
            MoverEvidence.bActualMovement = bMoverActuallyMoved;
            MoverEvidence.bPairComplete = bPairComplete;
            MoverEvidence.ProjectileId = ProjectileId;
            MoverEvidence.DamageEventId = DamageEventId;
            MoverEvidence.FireTargetId = FireTargetId;
            StepEvidence.Add(MoverId, MoverEvidence);

            FStepPairEvidence SupportEvidence;
            SupportEvidence.bActualFireSupport = bSupportActuallyFired;
            SupportEvidence.bPairComplete = bPairComplete;
            SupportEvidence.ProjectileId = ProjectileId;
            SupportEvidence.DamageEventId = DamageEventId;
            SupportEvidence.FireTargetId = FireTargetId;
            StepEvidence.Add(SupportId, SupportEvidence);

            const int32 ElapsedRoleSteps = FMath::Max(0, StepIndex - FMath::Max(0, RoleStartStep));
            const bool bEvidenceSwap = ElapsedRoleSteps >= Configuration.MinimumRoleSteps && bPairComplete;
            const FGuid CurrentSupportId = RoleA == EM2CoordinationRole::FireSupport
                ? Pair.MemberA : Pair.MemberB;
            const FM2TacticalActionDecision* SupportDecision = Tactical
                ? Tactical->GetDecision(CurrentSupportId) : nullptr;
            const FM2LocalUnitObservation* SupportObservation = Observations.Find(CurrentSupportId);
            const bool bSupportStillMovingToCover = SupportDecision && SupportObservation &&
                SupportDecision->Action == EM2LocalCandidateKind::SeekCover &&
                SupportDecision->CoverId.IsValid() &&
                FVector::DistSquared2D(SupportObservation->ObserverLocation, SupportDecision->GoalLocation) >
                    FMath::Square(100.f);
            const bool bMaximumDwellSwap = ElapsedRoleSteps >= Configuration.MaximumRoleSteps &&
                !bSupportStillMovingToCover;
            if (bEvidenceSwap || bMaximumDwellSwap)
            {
                RoleA = RoleA == EM2CoordinationRole::Mover
                    ? EM2CoordinationRole::FireSupport : EM2CoordinationRole::Mover;
                RoleB = RoleB == EM2CoordinationRole::Mover
                    ? EM2CoordinationRole::FireSupport : EM2CoordinationRole::Mover;
                RoleStartStep = StepIndex;
                ++RoleCycle;
                RoleSwapMembers.Add(Pair.MemberA);
                RoleSwapMembers.Add(Pair.MemberB);
            }
        }

        NewPartners.Add(Pair.MemberA, Pair.MemberB);
        NewPartners.Add(Pair.MemberB, Pair.MemberA);
        NewRoles.Add(Pair.MemberA, RoleA);
        NewRoles.Add(Pair.MemberB, RoleB);
        NewRoleStartSteps.Add(Pair.MemberA, RoleStartStep);
        NewRoleStartSteps.Add(Pair.MemberB, RoleStartStep);
        NewRoleCycles.Add(Pair.MemberA, RoleCycle);
        NewRoleCycles.Add(Pair.MemberB, RoleCycle);
    }

    Partners = MoveTemp(NewPartners);
    Roles = MoveTemp(NewRoles);
    RoleStartSteps = MoveTemp(NewRoleStartSteps);
    RoleCycles = MoveTemp(NewRoleCycles);
}

bool UM2TeamCoordinationSubsystem::IsLocalAlly(const FM2LocalUnitObservation& Observation,
    const FGuid& AllyId, const FGuid& ObserverId) const
{
    if (Observation.ObserverId != ObserverId || !AllyId.IsValid() || AllyId == ObserverId)
    {
        return false;
    }
    for (const FM2LocalObservedMember& Ally : Observation.Allies)
    {
        if (Ally.MemberId == AllyId && Ally.BattalionId == Observation.BattalionId &&
            Ally.Distance <= Configuration.SupportRadius)
        {
            return true;
        }
    }
    return false;
}

bool UM2TeamCoordinationSubsystem::FindPreviousStepFire(const UM2CombatSimulationSubsystem* Combat,
    const int32 EvidenceStep, const FGuid& ShooterId, const TSet<FGuid>& CoveredTargets,
    FGuid& OutProjectileId, FGuid& OutDamageEventId, FGuid& OutTargetId) const
{
    OutProjectileId = FGuid();
    OutDamageEventId = FGuid();
    OutTargetId = FGuid();
    if (!Combat || CoveredTargets.IsEmpty())
    {
        return false;
    }

    for (const FM2CombatProjectileEvent& Projectile : Combat->GetProjectileEvents())
    {
        if (Projectile.StepIndex == EvidenceStep && Projectile.ShooterId == ShooterId &&
            Projectile.ProjectileId.IsValid() && Projectile.Outcome != EM2CombatOutcome::Blocked &&
            CoveredTargets.Contains(Projectile.PrimaryTargetId))
        {
            // A suppressive round is support even when a low-probability shot misses.
            OutProjectileId = Projectile.ProjectileId;
            OutTargetId = Projectile.PrimaryTargetId;
            for (const FM2CombatDamageEvent& Damage : Combat->GetDamageEvents())
            {
                if (Damage.StepIndex == EvidenceStep && Damage.ShooterId == ShooterId &&
                    Damage.ProjectileId == Projectile.ProjectileId && Damage.TargetId == Projectile.PrimaryTargetId &&
                    Damage.DamageEventId.IsValid())
                {
                    OutDamageEventId = Damage.DamageEventId;
                    break;
                }
            }
            return true;
        }
    }
    return false;
}

void UM2TeamCoordinationSubsystem::RefreshCoverLeases(const int32 StepIndex,
    const UM2TacticalDecisionSubsystem* Tactical)
{
    for (auto It = CoverLeases.CreateIterator(); It; ++It)
    {
        if (It.Value().UntilStep <= StepIndex)
        {
            It.RemoveCurrent();
        }
    }
    if (!Tactical)
    {
        return;
    }

    TArray<FGuid> RoleMembers;
    for (const TPair<FGuid, EM2CoordinationRole>& Pair : Roles)
    {
        if (Pair.Value != EM2CoordinationRole::None)
        {
            RoleMembers.Add(Pair.Key);
        }
    }
    RoleMembers.Sort([](const FGuid& Left, const FGuid& Right) { return Left < Right; });
    for (const FGuid& MemberId : RoleMembers)
    {
        const FM2TacticalActionDecision* Decision = Tactical->GetDecision(MemberId);
        if (!Decision || Decision->Action != EM2LocalCandidateKind::SeekCover || !Decision->CoverId.IsValid())
        {
            continue;
        }
        FCoverLeaseState Lease;
        Lease.OwnerId = MemberId;
        Lease.UntilStep = StepIndex + Configuration.CoverLeaseSteps;
        FCoverLeaseState* ExistingLease = CoverLeases.Find(Decision->CoverId);
        if (!ExistingLease || ExistingLease->OwnerId == MemberId)
        {
            CoverLeases.Add(Decision->CoverId, Lease);
        }
        // A live teammate reservation wins over a competing same-step request. Do not
        // let a second seeker overwrite an already valid local lease.
    }
}

FGuid UM2TeamCoordinationSubsystem::GetCoverLeaseOwner(const FGuid& CoverId, const int32 StepIndex) const
{
    const FCoverLeaseState* Lease = CoverLeases.Find(CoverId);
    return Lease && Lease->UntilStep > StepIndex ? Lease->OwnerId : FGuid();
}

bool UM2TeamCoordinationSubsystem::HasActiveCoverLeaseFromLocalAlly(const FGuid& ObserverId,
    const FGuid& CoverId, const FM2LocalUnitObservation& Observation, const int32 StepIndex,
    FGuid& OutOwnerId) const
{
    OutOwnerId = FGuid();
    const FGuid OwnerId = GetCoverLeaseOwner(CoverId, StepIndex);
    if (!OwnerId.IsValid() || OwnerId == ObserverId || !IsLocalAlly(Observation, OwnerId, ObserverId))
    {
        return false;
    }
    OutOwnerId = OwnerId;
    return true;
}

EM2CoordinationRole UM2TeamCoordinationSubsystem::GetRole(const FGuid& MemberId) const
{
    return AreSharedSignalsEnabled() ? Roles.FindRef(MemberId) : EM2CoordinationRole::None;
}

bool UM2TeamCoordinationSubsystem::IsFireEligible(const FGuid& MemberId) const
{
    if (!AreSharedSignalsEnabled())
    {
        return false;
    }
    const bool* Eligible = FireEligibility.Find(MemberId);
    return Eligible && *Eligible;
}

const FM2TeamCoordinationSignal* UM2TeamCoordinationSubsystem::FindLocalSignal(
    const FGuid& ObserverId, const FGuid& SourceMemberId) const
{
    return Signals.FindByPredicate([&ObserverId, &SourceMemberId](const FM2TeamCoordinationSignal& Signal)
    {
        return Signal.ObserverId == ObserverId && Signal.SourceMemberId == SourceMemberId;
    });
}

void UM2TeamCoordinationSubsystem::AppendSignal(FM2TeamCoordinationSignal&& Signal)
{
    CoordinationChecksum = Mix(CoordinationChecksum, static_cast<uint32>(Signal.StepIndex));
    CoordinationChecksum = Mix(CoordinationChecksum, static_cast<uint32>(Signal.StepSeed));
    CoordinationChecksum = MixGuid(CoordinationChecksum, Signal.ObserverId);
    CoordinationChecksum = MixGuid(CoordinationChecksum, Signal.SourceMemberId);
    CoordinationChecksum = MixGuid(CoordinationChecksum, Signal.PartnerId);
    CoordinationChecksum = Mix(CoordinationChecksum, static_cast<uint32>(Signal.Role));
    CoordinationChecksum = Mix(CoordinationChecksum, Signal.bRoleSwap ? 1u : 0u);
    CoordinationChecksum = Mix(CoordinationChecksum, Signal.bActualMovementPreviousStep ? 1u : 0u);
    CoordinationChecksum = Mix(CoordinationChecksum, Signal.bActualFireSupportPreviousStep ? 1u : 0u);
    CoordinationChecksum = Mix(CoordinationChecksum, Signal.bPairCompletePreviousStep ? 1u : 0u);
    CoordinationChecksum = MixGuid(CoordinationChecksum, Signal.D1ProjectileId);
    CoordinationChecksum = MixGuid(CoordinationChecksum, Signal.D1DamageEventId);
    CoordinationChecksum = MixGuid(CoordinationChecksum, Signal.FireTargetId);
    CoordinationChecksum = MixGuid(CoordinationChecksum, Signal.ReservedCoverId);
    CoordinationChecksum = Mix(CoordinationChecksum, static_cast<uint32>(Signal.CoverLeaseUntilStep));

    ++TotalSignalsAppended;
    if (SignalRing.Num() >= Configuration.EventRingCapacity)
    {
        SignalRing.RemoveAt(0, 1, EAllowShrinking::No);
        ++DroppedSignalCount;
    }
    SignalRing.Add(MoveTemp(Signal));
}

uint32 UM2TeamCoordinationSubsystem::Mix(uint32 Hash, const uint32 Value) const
{
    Hash ^= Value;
    Hash *= CoordinationFnvPrime;
    return Hash;
}

uint32 UM2TeamCoordinationSubsystem::MixGuid(uint32 Hash, const FGuid& Guid) const
{
    Hash = Mix(Hash, Guid.A);
    Hash = Mix(Hash, Guid.B);
    Hash = Mix(Hash, Guid.C);
    Hash = Mix(Hash, Guid.D);
    return Hash;
}

uint32 UM2TeamCoordinationSubsystem::ComputePairRoleSeed(const uint32 StepSeed,
    const FGuid& MemberA, const FGuid& MemberB) const
{
    uint32 Hash = Mix(CoordinationFnvOffset, 0xC300C3C3u);
    Hash = Mix(Hash, StepSeed);
    Hash = MixGuid(Hash, MemberA);
    Hash = MixGuid(Hash, MemberB);
    return Mix(Hash, 0x9E3779B9u);
}

FString UM2TeamCoordinationSubsystem::GetCoordinationTranscript() const
{
    FString Result;
    for (const FM2TeamCoordinationSignal& Signal : SignalRing)
    {
        Result += FString::Printf(
            TEXT("S%d|SEED=%08X|OBS=%s|SRC=%s|PARTNER=%s|ROLE=%s|SWAP=%d|MOVE=%d|FIRE=%d|PAIR=%d|PROJ=%s|DMG=%s|TARGET=%s|LEASE=%s|UNTIL=%d|DETAIL=%s\n"),
            Signal.StepIndex, static_cast<uint32>(Signal.StepSeed), *Signal.ObserverId.ToString(EGuidFormats::Short),
            *Signal.SourceMemberId.ToString(EGuidFormats::Short), *Signal.PartnerId.ToString(EGuidFormats::Short),
            *RoleText(Signal.Role), Signal.bRoleSwap ? 1 : 0, Signal.bActualMovementPreviousStep ? 1 : 0,
            Signal.bActualFireSupportPreviousStep ? 1 : 0, Signal.bPairCompletePreviousStep ? 1 : 0,
            *Signal.D1ProjectileId.ToString(EGuidFormats::Short), *Signal.D1DamageEventId.ToString(EGuidFormats::Short),
            *Signal.FireTargetId.ToString(EGuidFormats::Short), *Signal.ReservedCoverId.ToString(EGuidFormats::Short),
            Signal.CoverLeaseUntilStep, *Signal.Detail);
    }
    return Result;
}

FString UM2TeamCoordinationSubsystem::RoleText(const EM2CoordinationRole Role)
{
    switch (Role)
    {
    case EM2CoordinationRole::Mover:
        return TEXT("Mover");
    case EM2CoordinationRole::FireSupport:
        return TEXT("FireSupport");
    case EM2CoordinationRole::None:
    default:
        return TEXT("None");
    }
}
