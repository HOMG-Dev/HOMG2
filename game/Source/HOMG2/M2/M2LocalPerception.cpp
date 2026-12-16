#include "M2/M2LocalPerception.h"

#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "M2/M2SceneService.h"
#include "M2/M2TacticalDecision.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Stats/Stats.h"

namespace
{
constexpr int32 LastKnownContactMemorySteps = 80;

FColor CandidateColor(const EM2LocalCandidateKind Kind, const bool bFeasible)
{
    if (!bFeasible)
    {
        return FColor(90, 90, 90);
    }
    switch (Kind)
    {
    case EM2LocalCandidateKind::Advance:
        return FColor(70, 210, 235);
    case EM2LocalCandidateKind::ApproachVisibleThreat:
        return FColor(70, 230, 100);
    case EM2LocalCandidateKind::SeekCover:
        return FColor(240, 205, 65);
    case EM2LocalCandidateKind::Disengage:
        return FColor(225, 90, 210);
    default:
        return FColor(210, 210, 210);
    }
}

FString CandidateKindText(const EM2LocalCandidateKind Kind)
{
    switch (Kind)
    {
    case EM2LocalCandidateKind::Advance:
        return TEXT("Advance");
    case EM2LocalCandidateKind::ApproachVisibleThreat:
        return TEXT("ApproachVisibleThreat");
    case EM2LocalCandidateKind::SeekCover:
        return TEXT("SeekCover");
    case EM2LocalCandidateKind::Disengage:
        return TEXT("Disengage");
    case EM2LocalCandidateKind::PeekFromCover:
        return TEXT("PeekFromCover");
    default:
        return TEXT("Hold");
    }
}

FString CoverStatusText(const EM2CoverCandidateStatus Status)
{
    switch (Status)
    {
    case EM2CoverCandidateStatus::Candidate:
        return TEXT("candidate");
    case EM2CoverCandidateStatus::Occupied:
        return TEXT("occupied");
    case EM2CoverCandidateStatus::InvalidGeometry:
        return TEXT("invalid-geometry");
    case EM2CoverCandidateStatus::DistanceExceeded:
        return TEXT("distance-exceeded");
    case EM2CoverCandidateStatus::NavigationUnavailable:
        return TEXT("navigation-unavailable");
    case EM2CoverCandidateStatus::ProjectionFailed:
        return TEXT("projection-failed");
    case EM2CoverCandidateStatus::PathFailed:
        return TEXT("path-failed");
    case EM2CoverCandidateStatus::LosNotBlocked:
        return TEXT("los-not-blocked");
    default:
        return TEXT("inactive");
    }
}
}

void UM2LocalPerceptionSubsystem::Tick(float DeltaTime)
{
    if (bDebugDrawingEnabled)
    {
        DrawDebugObservations();
#if WITH_DEV_AUTOMATION_TESTS
        ++DebugDrawTickCount;
#endif
    }
}

TStatId UM2LocalPerceptionSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(UM2LocalPerceptionSubsystem, STATGROUP_Tickables);
}

bool UM2LocalPerceptionSubsystem::Configure(AM2SceneService* InSceneService, const float InObservationRadius,
    const float InMaxCoverSearchDistance, const float InAdvanceDistance, const float InDisengageDistance,
    const float InContactRelayRadius)
{
    SceneService = InSceneService;
    ObservationRadius = InObservationRadius;
    MaxCoverSearchDistance = InMaxCoverSearchDistance;
    AdvanceDistance = InAdvanceDistance;
    DisengageDistance = InDisengageDistance;
    ContactRelayRadius = InContactRelayRadius;
    return IsConfigured();

}

void UM2LocalPerceptionSubsystem::ResetObservations()
{
    Observations.Reset();
}

void UM2LocalPerceptionSubsystem::UpdateObservations(const int32 StepIndex,
    const TConstArrayView<FUnitSimulationSnapshot> Samples)
{
    ResetObservations();
    if (!IsConfigured() || Samples.IsEmpty())
    {
        return;
    }
    if (StepIndex == 0)
    {
        LastKnownContactsByObserver.Reset();
        LastKnownAllyContactsByObserver.Reset();
    }

    const float RadiusSquared = FMath::Square(ObservationRadius);
    const FVector TraceOffset(0.f, 0.f, 60.f);
    for (int32 ObserverIndex = 0; ObserverIndex < Samples.Num(); ++ObserverIndex)
    {
        const FUnitSimulationSnapshot& Observer = Samples[ObserverIndex];
        if (!Observer.MemberId.IsValid() || Observer.CurrentHealth <= 0.f)
        {
            continue;
        }

        FM2LocalUnitObservation Observation;
        Observation.StepIndex = StepIndex;
        Observation.ObserverId = Observer.MemberId;
        Observation.BattalionId = Observer.BattalionId;
        Observation.Team = Observer.Team;
        Observation.ObserverLocation = Observer.Location;
        Observation.ObservationRadius = ObservationRadius;
        Observation.bSceneBacked = true;
        TMap<FGuid, FLastKnownEnemyContact>& LastKnownContacts =
            LastKnownContactsByObserver.FindOrAdd(Observer.MemberId);
        if (const UM2TacticalDecisionSubsystem* Tactical = GetWorld()->GetSubsystem<UM2TacticalDecisionSubsystem>())
        {
            if (const FM2BattalionOrder* Order = Tactical->FindBattalionOrder(Observer.BattalionId);
                Order && Order->bUseFormationLanes && Order->Type == EM2BattalionOrderType::Attack)
            {
                Observation.bHasExpectedThreatDirection = true;
                Observation.ExpectedThreatLocation = Order->TargetLocation;
            }
        }

        for (const FUnitSimulationSnapshot& Candidate : Samples)
        {
            if (Candidate.MemberId == Observer.MemberId || !Candidate.MemberId.IsValid() ||
                Candidate.CurrentHealth <= 0.f)
            {
                continue;
            }

            const float DistanceSquared = FVector::DistSquared(Observer.Location, Candidate.Location);
            if (DistanceSquared > RadiusSquared)
            {
                continue;
            }

            FM2LocalObservedMember Observed;
            Observed.MemberId = Candidate.MemberId;
            Observed.BattalionId = Candidate.BattalionId;
            Observed.Team = Candidate.Team;
            Observed.Location = Candidate.Location;
            Observed.Distance = FMath::Sqrt(DistanceSquared);

            if (Candidate.Team == Observer.Team)
            {
                // Allies are local read-only information; they do not grant remote team vision.
                Observation.Allies.Add(Observed);
                continue;
            }

            FM2LocalEnemyObservation Enemy;
            FM2SceneLineOfSightResult LineOfSight;
            if (!SceneService->QueryLineOfSight(Observer.Location + TraceOffset, Candidate.Location + TraceOffset,
                LineOfSight))
            {
                // A failed trace is not evidence of a live enemy at its authoritative location.
                if (const FLastKnownEnemyContact* LastKnown = LastKnownContacts.Find(Candidate.MemberId);
                    LastKnown && StepIndex - LastKnown->LastSeenStep <= LastKnownContactMemorySteps)
                {
                    Enemy.Member = Observed;
                    Enemy.Member.Location = LastKnown->Location;
                    Enemy.Member.Distance = FVector::Dist2D(Observer.Location, LastKnown->Location);
                    Enemy.LastSeenStep = LastKnown->LastSeenStep;
                    Enemy.Reason = TEXT("los-query-failed:using-last-known-contact");
                    Observation.EnemyObservations.Add(MoveTemp(Enemy));
                }
                continue;
            }

            Enemy.bVisible = !LineOfSight.bBlocked;
            if (Enemy.bVisible)
            {
                Enemy.Member = Observed;
                FLastKnownEnemyContact& LastKnown = LastKnownContacts.FindOrAdd(Candidate.MemberId);
                LastKnown.Location = Candidate.Location;
                LastKnown.LastSeenStep = StepIndex;
                LastKnown.ReporterId = Observer.MemberId;
                Enemy.LastSeenStep = StepIndex;
                Enemy.Reason = TEXT("visible-clear-line-of-sight");
                Observation.VisibleEnemies.Add(Observed);
            }
            else
            {
                const FLastKnownEnemyContact* LastKnown = LastKnownContacts.Find(Candidate.MemberId);
                if (!LastKnown || StepIndex - LastKnown->LastSeenStep > LastKnownContactMemorySteps)
                {
                    // Do not reveal newly occluded units or track their through-wall movement.
                    continue;
                }
                Enemy.Member = Observed;
                Enemy.Member.Location = LastKnown->Location;
                Enemy.Member.Distance = FVector::Dist2D(Observer.Location, LastKnown->Location);
                Enemy.LastSeenStep = LastKnown->LastSeenStep;
                Enemy.BlockingSceneId = LineOfSight.BlockingSceneId;
                Enemy.BlockingActorName = LineOfSight.BlockingActorName;
                Enemy.Reason = LineOfSight.BlockingSceneId.IsValid()
                    ? FString::Printf(TEXT("last-known-occluded-by-scene:%s age=%d"),
                        *LineOfSight.BlockingSceneId.ToString(EGuidFormats::Short), StepIndex - LastKnown->LastSeenStep)
                    : FString::Printf(TEXT("last-known-occluded-by-world:%s age=%d"),
                        *LineOfSight.BlockingActorName, StepIndex - LastKnown->LastSeenStep);
            }
            Observation.EnemyObservations.Add(MoveTemp(Enemy));
        }

        Observation.EnemyObservations.Sort([](const FM2LocalEnemyObservation& Left,
            const FM2LocalEnemyObservation& Right)
        {
            if (!FMath::IsNearlyEqual(Left.Member.Distance, Right.Member.Distance, 0.01f))
            {
                return Left.Member.Distance < Right.Member.Distance;
            }
            return Left.Member.MemberId < Right.Member.MemberId;
        });
        Observation.bHasLocalOccludedThreat = Observation.EnemyObservations.ContainsByPredicate(
            [](const FM2LocalEnemyObservation& Enemy) { return !Enemy.bVisible; });
        Observation.VisibleEnemies.Sort([](const FM2LocalObservedMember& Left, const FM2LocalObservedMember& Right)
        {
            if (!FMath::IsNearlyEqual(Left.Distance, Right.Distance, 0.01f))
            {
                return Left.Distance < Right.Distance;
            }
            return Left.MemberId < Right.MemberId;
        });
        Observation.Allies.Sort([](const FM2LocalObservedMember& Left, const FM2LocalObservedMember& Right)
        {
            if (!FMath::IsNearlyEqual(Left.Distance, Right.Distance, 0.01f))
            {
                return Left.Distance < Right.Distance;
            }
            return Left.MemberId < Right.MemberId;
        });

        Observation.CoverageDiagnostic = FString::Printf(
            TEXT("scene=1 enemies=%d visible=%d allies=%d candidates=%d covers=%d"),
            Observation.EnemyObservations.Num(), Observation.VisibleEnemies.Num(), Observation.Allies.Num(),
            Observation.Candidates.Num(), Observation.CoverDiagnostics.Num());
        Observation.Candidates.Sort([](const FM2LocalCandidate& Left, const FM2LocalCandidate& Right)
        {
            if (Left.Kind != Right.Kind)
            {
                return static_cast<uint8>(Left.Kind) < static_cast<uint8>(Right.Kind);
            }
            if (Left.bFeasible != Right.bFeasible)
            {
                return Left.bFeasible;
            }
            if (!FMath::IsNearlyEqual(Left.Location.X, Right.Location.X, 0.01f))
            {
                return Left.Location.X < Right.Location.X;
            }
            if (!FMath::IsNearlyEqual(Left.Location.Y, Right.Location.Y, 0.01f))
            {
                return Left.Location.Y < Right.Location.Y;
            }
            return Left.CoverId < Right.CoverId;
        });

        Observations.Add(Observer.MemberId, MoveTemp(Observation));
    }

    // Battalion members share current sightings as common operational intel. Keep each
    // member's direct LOS list separately so combat can still respect physical cover.
    TMap<FGuid, TMap<FGuid, FM2LocalObservedMember>> CurrentContactsByBattalion;
    for (TPair<FGuid, FM2LocalUnitObservation>& Pair : Observations)
    {
        FM2LocalUnitObservation& Observation = Pair.Value;
        Observation.LocallyVisibleEnemies = Observation.VisibleEnemies;
        if (!Observation.BattalionId.IsValid())
        {
            continue;
        }
        TMap<FGuid, FM2LocalObservedMember>& BattalionContacts =
            CurrentContactsByBattalion.FindOrAdd(Observation.BattalionId);
        for (const FM2LocalObservedMember& Enemy : Observation.LocallyVisibleEnemies)
        {
            if (Enemy.Team != Observation.Team)
            {
                BattalionContacts.Add(Enemy.MemberId, Enemy);
            }
        }
    }
    for (TPair<FGuid, FM2LocalUnitObservation>& Pair : Observations)
    {
        FM2LocalUnitObservation& Observation = Pair.Value;
        if (!Observation.BattalionId.IsValid())
        {
            continue;
        }
        const TMap<FGuid, FM2LocalObservedMember>* BattalionContacts =
            CurrentContactsByBattalion.Find(Observation.BattalionId);
        if (!BattalionContacts)
        {
            continue;
        }
        Observation.VisibleEnemies.Reset(BattalionContacts->Num());
        for (const TPair<FGuid, FM2LocalObservedMember>& ContactPair : *BattalionContacts)
        {
            FM2LocalObservedMember Contact = ContactPair.Value;
            if (Contact.Team == Observation.Team)
            {
                continue;
            }
            Contact.Distance = FVector::Dist2D(Observation.ObserverLocation, Contact.Location);
            Observation.VisibleEnemies.Add(MoveTemp(Contact));
        }
        Observation.VisibleEnemies.Sort([](const FM2LocalObservedMember& Left,
            const FM2LocalObservedMember& Right)
        {
            if (!FMath::IsNearlyEqual(Left.Distance, Right.Distance, 0.01f))
            {
                return Left.Distance < Right.Distance;
            }
            return Left.MemberId < Right.MemberId;
        });
    }

    // Relay older last-seen information only to nearby allies. Current sightings
    // have already been shared battalion-wide above; stale reports stay approximate.
    const float RelayRadiusSquared = FMath::Square(ContactRelayRadius);
    for (const TPair<FGuid, FM2LocalUnitObservation>& SourcePair : Observations)
    {
        const FM2LocalUnitObservation& Source = SourcePair.Value;
        for (const FM2LocalObservedMember& Ally : Source.Allies)
        {
            if (Ally.BattalionId != Source.BattalionId ||
                FVector::DistSquared2D(Source.ObserverLocation, Ally.Location) > RelayRadiusSquared)
            {
                continue;
            }
            FM2LocalUnitObservation* Recipient = Observations.Find(Ally.MemberId);
            if (!Recipient || Recipient->Team != Source.Team)
            {
                continue;
            }

            TMap<FGuid, FLastKnownEnemyContact>& RecipientContacts =
                LastKnownAllyContactsByObserver.FindOrAdd(Ally.MemberId);
            for (const FM2LocalObservedMember& VisibleEnemy : Source.VisibleEnemies)
            {
                if (Recipient->VisibleEnemies.ContainsByPredicate(
                    [&VisibleEnemy](const FM2LocalObservedMember& Existing)
                    {
                        return Existing.MemberId == VisibleEnemy.MemberId;
                    }))
                {
                    RecipientContacts.Remove(VisibleEnemy.MemberId);
                    continue;
                }
                FLastKnownEnemyContact& Callout = RecipientContacts.FindOrAdd(VisibleEnemy.MemberId);
                Callout.Location = VisibleEnemy.Location;
                Callout.LastSeenStep = StepIndex;
                Callout.ReporterId = Source.ObserverId;
            }
        }
    }

    for (auto RecipientContactsIt = LastKnownAllyContactsByObserver.CreateIterator();
        RecipientContactsIt; ++RecipientContactsIt)
    {
        FM2LocalUnitObservation* Recipient = Observations.Find(RecipientContactsIt.Key());
        if (!Recipient)
        {
            continue;
        }
        for (auto ContactIt = RecipientContactsIt.Value().CreateIterator(); ContactIt; ++ContactIt)
        {
            if (StepIndex - ContactIt.Value().LastSeenStep > LastKnownContactMemorySteps)
            {
                ContactIt.RemoveCurrent();
                continue;
            }
            const FGuid EnemyId = ContactIt.Key();
            if (Recipient->VisibleEnemies.ContainsByPredicate([&EnemyId](const FM2LocalObservedMember& Enemy)
                { return Enemy.MemberId == EnemyId; }))
            {
                continue;
            }

            FM2LocalEnemyObservation Callout;
            Callout.Member.MemberId = EnemyId;
            Callout.Member.Team = Recipient->Team == EUnitTeam::Vanguard
                ? EUnitTeam::Opposition : EUnitTeam::Vanguard;
            Callout.Member.Location = ContactIt.Value().Location;
            Callout.Member.Distance = FVector::Dist2D(Recipient->ObserverLocation, Callout.Member.Location);
            Callout.LastSeenStep = ContactIt.Value().LastSeenStep;
            Callout.bSharedByAlly = true;
            Callout.Reason = FString::Printf(TEXT("ally-last-seen-callout:%s age=%d"),
                *ContactIt.Value().ReporterId.ToString(EGuidFormats::Short),
                StepIndex - ContactIt.Value().LastSeenStep);
            FM2LocalEnemyObservation* ExistingCallout = Recipient->EnemyObservations.FindByPredicate(
                [&EnemyId](const FM2LocalEnemyObservation& Existing)
                { return Existing.Member.MemberId == EnemyId; });
            if (ExistingCallout)
            {
                if (!ExistingCallout->bVisible && ExistingCallout->LastSeenStep <= Callout.LastSeenStep)
                {
                    *ExistingCallout = MoveTemp(Callout);
                }
            }
            else
            {
                Recipient->EnemyObservations.Add(MoveTemp(Callout));
            }
            Recipient->bHasLocalOccludedThreat = true;
        }
    }

    for (TPair<FGuid, FM2LocalUnitObservation>& Pair : Observations)
    {
        Pair.Value.EnemyObservations.Sort([](const FM2LocalEnemyObservation& Left,
            const FM2LocalEnemyObservation& Right)
        {
            if (!FMath::IsNearlyEqual(Left.Member.Distance, Right.Member.Distance, 0.01f))
            {
                return Left.Member.Distance < Right.Member.Distance;
            }
            return Left.Member.MemberId < Right.Member.MemberId;
        });
        BuildCandidates(Pair.Value, Samples);
    }
}

void UM2LocalPerceptionSubsystem::BuildCandidates(FM2LocalUnitObservation& Observation,
    const TConstArrayView<FUnitSimulationSnapshot> Samples) const
{
    AddCandidate(Observation, EM2LocalCandidateKind::Hold, Observation.ObserverLocation, true,
        TEXT("hold:authoritative-local-station"), FGuid(), FGuid(), true, true,
        TEXT("coverage:no-movement"));

    if (Observation.VisibleEnemies.IsEmpty())
    {
        const FM2LocalEnemyObservation* LastKnownOccludedThreat = Observation.EnemyObservations.FindByPredicate(
            [](const FM2LocalEnemyObservation& Enemy)
            {
                return !Enemy.bVisible && (Enemy.bSharedByAlly || Enemy.LastSeenStep != INDEX_NONE);
            });
        if (LastKnownOccludedThreat)
        {
            const FVector ThreatLocation = LastKnownOccludedThreat->Member.Location;
            TArray<FVector> OccupiedLocations;
            OccupiedLocations.Reserve(Samples.Num() - 1);
            for (const FUnitSimulationSnapshot& Sample : Samples)
            {
                if (Sample.MemberId != Observation.ObserverId && Sample.CurrentHealth > 0.f)
                    OccupiedLocations.Add(Sample.Location);
            }
            TArray<FM2CoverApproachCandidateSnapshot> CoverCandidates;
            TArray<FM2CoverCandidateDiagnosticSnapshot> CoverDiagnostics;
            if (const AM2SceneService* Scene = SceneService.Get())
            {
                Scene->QueryPotentialCoverCandidates(Observation.ObserverLocation,
                    ThreatLocation, OccupiedLocations, MaxCoverSearchDistance,
                    CoverCandidates, CoverDiagnostics);
            }
            for (const FM2CoverCandidateDiagnosticSnapshot& Source : CoverDiagnostics)
            {
                FM2LocalCoverDiagnostic& Diagnostic = Observation.CoverDiagnostics.AddDefaulted_GetRef();
                Diagnostic.CoverId = Source.CoverId;
                Diagnostic.CoverLocation = Source.CoverLocation;
                Diagnostic.ApproachLocation = Source.ApproachLocation;
                Diagnostic.DistanceFromObserver = Source.DistanceFromObserver;
                Diagnostic.Status = Source.Status;
                Diagnostic.Reason = Source.Reason;
            }
            for (const FM2CoverApproachCandidateSnapshot& Candidate : CoverCandidates)
            {
                ++Observation.PotentialCoverCount;
                Observation.FiringPositionCount += Candidate.bHasFiringLocation ? 1 : 0;
                AddCandidate(Observation, EM2LocalCandidateKind::SeekCover, Candidate.ApproachLocation, true,
                    FString::Printf(TEXT("seek-cover:blocks-expected-threat:%s"),
                        *Candidate.CoverId.ToString(EGuidFormats::Short)), FGuid(), Candidate.CoverId,
                    true, true, TEXT("cover-path+los-valid-from-command-direction"), Candidate.DistanceFromObserver);

                const FUnitSimulationSnapshot* ObserverSample = Samples.FindByPredicate(
                    [&Observation](const FUnitSimulationSnapshot& Sample)
                    {
                        return Sample.MemberId == Observation.ObserverId;
                    });
                const bool bAtProtectedApproach = FVector::Dist2D(
                    Observation.ObserverLocation, Candidate.ApproachLocation) <= 160.f;
                const bool bPeekWithinLastKnownRange = ObserverSample && Candidate.bHasFiringLocation &&
                    ObserverSample->Equipment.Range > 0.f &&
                    FVector::Dist2D(Candidate.FiringLocation, ThreatLocation) <= ObserverSample->Equipment.Range;
                Observation.AtProtectedApproachCount += bAtProtectedApproach ? 1 : 0;
                Observation.FiringPositionInRangeCount += bPeekWithinLastKnownRange ? 1 : 0;
                if (bAtProtectedApproach && bPeekWithinLastKnownRange)
                {
                    AddCandidate(Observation, EM2LocalCandidateKind::PeekFromCover,
                        Candidate.FiringLocation, true,
                        FString::Printf(TEXT("peek-from-cover:last-known-threat:%s"),
                            *Candidate.CoverId.ToString(EGuidFormats::Short)),
                        LastKnownOccludedThreat->Member.MemberId, Candidate.CoverId, true, true,
                        TEXT("one-step-firing-peek-reacquires-last-known-contact"),
                        FVector::Dist2D(Observation.ObserverLocation, Candidate.FiringLocation));
                }
            }
        }
        AddCandidate(Observation, EM2LocalCandidateKind::Advance, Observation.ObserverLocation, false,
            TEXT("advance:no-visible-threat"));
        AddCandidate(Observation, EM2LocalCandidateKind::ApproachVisibleThreat, Observation.ObserverLocation,
            false, TEXT("approach:no-visible-threat"));
        AddCandidate(Observation, EM2LocalCandidateKind::SeekCover, Observation.ObserverLocation, false,
            TEXT("seek-cover:no-visible-threat"));
        AddCandidate(Observation, EM2LocalCandidateKind::Disengage, Observation.ObserverLocation, false,
            TEXT("disengage:no-visible-threat"));
        return;
    }

    const FM2LocalObservedMember& NearestThreat = Observation.VisibleEnemies[0];
    const FVector ToThreat = (NearestThreat.Location - Observation.ObserverLocation).GetSafeNormal2D();
    const float AdvanceStep = FMath::Min(AdvanceDistance, FMath::Max(1.f, NearestThreat.Distance * 0.5f));
    const FVector AdvanceTarget = Observation.ObserverLocation + ToThreat * AdvanceStep;
    FVector ProjectedAdvance = AdvanceTarget;
    bool bAdvanceProjected = false;
    bool bAdvancePath = false;
    FString AdvanceCoverage;
    float AdvancePathCost = 0.f;
    QueryNavigationCoverage(Observation.ObserverLocation, AdvanceTarget, ProjectedAdvance,
        bAdvanceProjected, bAdvancePath, AdvancePathCost, AdvanceCoverage);
    AddCandidate(Observation, EM2LocalCandidateKind::Advance,
        bAdvanceProjected ? ProjectedAdvance : AdvanceTarget, bAdvanceProjected && bAdvancePath,
        FString::Printf(TEXT("advance:toward-nearest-visible:%s"), *NearestThreat.MemberId.ToString(EGuidFormats::Short)),
        NearestThreat.MemberId, FGuid(), bAdvanceProjected, bAdvancePath, AdvanceCoverage, AdvancePathCost);

    FVector ProjectedThreat = NearestThreat.Location;
    bool bThreatProjected = false;
    bool bThreatPath = false;
    FString ApproachCoverage;
    float ApproachPathCost = 0.f;
    QueryNavigationCoverage(Observation.ObserverLocation, NearestThreat.Location, ProjectedThreat,
        bThreatProjected, bThreatPath, ApproachPathCost, ApproachCoverage);
    AddCandidate(Observation, EM2LocalCandidateKind::ApproachVisibleThreat,
        bThreatProjected ? ProjectedThreat : NearestThreat.Location, bThreatProjected && bThreatPath,
        FString::Printf(TEXT("approach:visible-threat-distance=%.1f:%s"), NearestThreat.Distance,
            *NearestThreat.MemberId.ToString(EGuidFormats::Short)),
        NearestThreat.MemberId, FGuid(), bThreatProjected, bThreatPath, ApproachCoverage, ApproachPathCost);

    const FVector AwayFromThreat = (Observation.ObserverLocation - NearestThreat.Location).GetSafeNormal2D();
    const FVector DisengageTarget = Observation.ObserverLocation +
        (AwayFromThreat.IsNearlyZero() ? FVector(-1.f, 0.f, 0.f) : AwayFromThreat) * DisengageDistance;
    FVector ProjectedDisengage = DisengageTarget;
    bool bDisengageProjected = false;
    bool bDisengagePath = false;
    FString DisengageCoverage;
    float DisengagePathCost = 0.f;
    QueryNavigationCoverage(Observation.ObserverLocation, DisengageTarget, ProjectedDisengage,
        bDisengageProjected, bDisengagePath, DisengagePathCost, DisengageCoverage);
    AddCandidate(Observation, EM2LocalCandidateKind::Disengage,
        bDisengageProjected ? ProjectedDisengage : DisengageTarget, bDisengageProjected && bDisengagePath,
        FString::Printf(TEXT("disengage:away-from-visible:%s"), *NearestThreat.MemberId.ToString(EGuidFormats::Short)),
        NearestThreat.MemberId, FGuid(), bDisengageProjected, bDisengagePath, DisengageCoverage,
        DisengagePathCost);

    TArray<FVector> OccupiedLocations;
    OccupiedLocations.Reserve(Samples.Num() - 1);
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        if (Sample.MemberId != Observation.ObserverId && Sample.CurrentHealth > 0.f)
        {
            OccupiedLocations.Add(Sample.Location);
        }
    }

    TArray<FM2CoverApproachCandidateSnapshot> CoverCandidates;
    TArray<FM2CoverCandidateDiagnosticSnapshot> CoverDiagnostics;
    SceneService->QueryPotentialCoverCandidates(Observation.ObserverLocation, NearestThreat.Location,
        OccupiedLocations, MaxCoverSearchDistance, CoverCandidates, CoverDiagnostics);

    for (const FM2CoverCandidateDiagnosticSnapshot& Source : CoverDiagnostics)
    {
        FM2LocalCoverDiagnostic Diagnostic;
        Diagnostic.CoverId = Source.CoverId;
        Diagnostic.CoverLocation = Source.CoverLocation;
        Diagnostic.ApproachLocation = Source.ApproachLocation;
        Diagnostic.DistanceFromObserver = Source.DistanceFromObserver;
        Diagnostic.Status = Source.Status;
        Diagnostic.Reason = Source.Reason;
        Observation.CoverDiagnostics.Add(MoveTemp(Diagnostic));
    }

    const FUnitSimulationSnapshot* ObserverSample = Samples.FindByPredicate(
        [&Observation](const FUnitSimulationSnapshot& Sample)
        {
            return Sample.MemberId == Observation.ObserverId;
        });
    for (const FM2CoverApproachCandidateSnapshot& Candidate : CoverCandidates)
    {
        ++Observation.PotentialCoverCount;
        if (Candidate.bHasFiringLocation) ++Observation.FiringPositionCount;
        const float ObservedWeaponRange = ObserverSample
            ? FMath::Max(ObserverSample->Equipment.Range, 0.f) : 0.f;
        const bool bFiringPositionInRange = Candidate.bHasFiringLocation && ObservedWeaponRange > 0.f &&
            FVector::Dist2D(Candidate.FiringLocation, NearestThreat.Location) <= ObservedWeaponRange;
        // Autonomous contact orders advance to the effective engagement band first.
        // Occupying a distant cover with no reachable firing point would pin both sides
        // behind separate lines and prevent the contact from ever developing.
        if (Observation.bHasExpectedThreatDirection && !bFiringPositionInRange)
        {
            continue;
        }
        AddCandidate(Observation, EM2LocalCandidateKind::SeekCover, Candidate.ApproachLocation, true,
            FString::Printf(TEXT("seek-cover:blocks-visible-threat:%s:%s"),
                *Candidate.CoverId.ToString(EGuidFormats::Short),
                *NearestThreat.MemberId.ToString(EGuidFormats::Short)),
            NearestThreat.MemberId, Candidate.CoverId, true, true,
            FString::Printf(TEXT("cover-path+los-valid distance=%.1f"), Candidate.DistanceFromObserver),
            Candidate.DistanceFromObserver);

        constexpr float CoverArrivalTolerance = 160.f;
        const bool bAtProtectedApproach = FVector::Dist2D(Observation.ObserverLocation,
            Candidate.ApproachLocation) <= CoverArrivalTolerance;
        const FVector& ThreatForPeek = Observation.VisibleEnemies.IsEmpty()
            ? Observation.ExpectedThreatLocation : NearestThreat.Location;
        const bool bPeekInWeaponRange = ObserverSample && Candidate.bHasFiringLocation &&
            ObserverSample->Equipment.Range > 0.f &&
            FVector::Dist2D(Candidate.FiringLocation, ThreatForPeek) <= ObserverSample->Equipment.Range;
        Observation.AtProtectedApproachCount += bAtProtectedApproach ? 1 : 0;
        Observation.FiringPositionInRangeCount += bPeekInWeaponRange ? 1 : 0;
        const bool bCanPeekForKnownContact = !Observation.VisibleEnemies.IsEmpty() ||
            Observation.bHasLocalOccludedThreat;
        if (bAtProtectedApproach && bPeekInWeaponRange && bCanPeekForKnownContact)
        {
            AddCandidate(Observation, EM2LocalCandidateKind::PeekFromCover, Candidate.FiringLocation, true,
                FString::Printf(TEXT("peek-from-cover:validated-los:%s"),
                    *Candidate.CoverId.ToString(EGuidFormats::Short)),
                Observation.VisibleEnemies.IsEmpty() ? FGuid() : NearestThreat.MemberId,
                Candidate.CoverId, true, true,
                TEXT("one-step-firing-peek-has-clear-los-and-return-cover"),
                FVector::Dist2D(Observation.ObserverLocation, Candidate.FiringLocation));
        }
    }
    if (CoverCandidates.IsEmpty())
    {
        AddCandidate(Observation, EM2LocalCandidateKind::SeekCover, Observation.ObserverLocation, false,
            TEXT("seek-cover:no-valid-cover"), NearestThreat.MemberId, FGuid(), false, false,
            FString::Printf(TEXT("cover-diagnostics=%d"), CoverDiagnostics.Num()));
    }
}

bool UM2LocalPerceptionSubsystem::QueryNavigationCoverage(const FVector& Start, const FVector& End,
    FVector& OutProjectedEnd, bool& bOutProjected, bool& bOutCompletePath, float& OutPathCost,
    FString& OutDiagnostic) const
{
    OutProjectedEnd = End;
    bOutProjected = false;
    bOutCompletePath = false;
    OutPathCost = FVector::Dist2D(Start, End);

    UWorld* World = GetWorld();
    UNavigationSystemV1* NavigationSystem = World
        ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
    if (!NavigationSystem)
    {
        OutDiagnostic = TEXT("coverage:navigation-system-unavailable");
        return false;
    }

    const FVector ProjectionExtent(260.f, 260.f, 500.f);
    FNavLocation ProjectedStart;
    FNavLocation ProjectedEnd;
    if (!NavigationSystem->ProjectPointToNavigation(Start, ProjectedStart, ProjectionExtent))
    {
        OutDiagnostic = TEXT("coverage:observer-outside-recast-navmesh");
        return false;
    }
    if (!NavigationSystem->ProjectPointToNavigation(End, ProjectedEnd, ProjectionExtent))
    {
        OutDiagnostic = TEXT("coverage:target-outside-recast-navmesh");
        return false;
    }

    OutProjectedEnd = ProjectedEnd.Location;
    bOutProjected = true;
    if (FVector::DistSquared2D(ProjectedStart.Location, ProjectedEnd.Location) <= 1.f)
    {
        bOutCompletePath = true;
        OutPathCost = 0.f;
        OutDiagnostic = TEXT("coverage:projected-zero-length");
        return true;
    }

    UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
        World, ProjectedStart.Location, ProjectedEnd.Location);
    if (!Path || !Path->IsValid() || Path->IsPartial())
    {
        OutDiagnostic = Path && Path->IsPartial() ? TEXT("coverage:recast-path-partial") :
            TEXT("coverage:recast-path-unavailable");
        return false;
    }

    bOutCompletePath = true;
    OutPathCost = Path->GetPathLength();
    OutDiagnostic = FString::Printf(TEXT("coverage:projected+complete-path length=%.1f"), OutPathCost);
    return true;
}

void UM2LocalPerceptionSubsystem::AddCandidate(FM2LocalUnitObservation& Observation,
    const EM2LocalCandidateKind Kind, const FVector& Location, const bool bFeasible, const FString& Reason,
    const FGuid& RelatedMemberId, const FGuid& CoverId, const bool bNavigationProjected,
    const bool bCompletePath, const FString& CoverageDiagnostic, const float PathCost) const
{
    FM2LocalCandidate Candidate;
    Candidate.Kind = Kind;
    Candidate.Location = Location;
    Candidate.RelatedMemberId = RelatedMemberId;
    Candidate.CoverId = CoverId;
    Candidate.PathCost = PathCost;
    Candidate.bFeasible = bFeasible;
    Candidate.bNavigationProjected = bNavigationProjected;
    Candidate.bCompletePath = bCompletePath;
    Candidate.Reason = Reason;
    Candidate.CoverageDiagnostic = CoverageDiagnostic;
    Observation.Candidates.Add(MoveTemp(Candidate));
}

const FM2LocalUnitObservation* UM2LocalPerceptionSubsystem::GetObservation(const FGuid& MemberId) const
{
    return Observations.Find(MemberId);
}

void UM2LocalPerceptionSubsystem::SetDebugDrawingEnabled(const bool bEnabled)
{
    bDebugDrawingEnabled = bEnabled;
}

void UM2LocalPerceptionSubsystem::ToggleDebugDrawing()
{
    SetDebugDrawingEnabled(!bDebugDrawingEnabled);
}

void UM2LocalPerceptionSubsystem::DrawDebugObservations() const
{
    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    for (const TPair<FGuid, FM2LocalUnitObservation>& Pair : Observations)
    {
        const FM2LocalUnitObservation& Observation = Pair.Value;
        const FVector Center = Observation.ObserverLocation;
        const FColor ObserverColor = Observation.Team == EUnitTeam::Vanguard
            ? FColor(45, 145, 245) : FColor(235, 75, 55);
        DrawDebugSphere(World, Center, Observation.ObservationRadius, 32, ObserverColor,
            false, -1.f, 0, 1.f);
        DrawDebugString(World, Center + FVector(0.f, 0.f, 180.f), Observation.CoverageDiagnostic,
            nullptr, ObserverColor, -1.f, true);

        for (const FM2LocalEnemyObservation& Enemy : Observation.EnemyObservations)
        {
            const FColor Color = Enemy.bVisible ? FColor::Green : FColor(255, 150, 40);
            const FVector EnemyEye = Enemy.Member.Location + FVector(0.f, 0.f, 60.f);
            DrawDebugLine(World, Center + FVector(0.f, 0.f, 60.f), EnemyEye, Color,
                false, -1.f, 0, Enemy.bVisible ? 3.f : 2.f);
            DrawDebugString(World, Enemy.Member.Location + FVector(0.f, 0.f, 120.f), Enemy.Reason,
                nullptr, Color, -1.f, true);
        }

        int32 CandidateIndex = 0;
        for (const FM2LocalCandidate& Candidate : Observation.Candidates)
        {
            const FColor Color = CandidateColor(Candidate.Kind, Candidate.bFeasible);
            DrawDebugPoint(World, Candidate.Location + FVector(0.f, 0.f, 20.f), 14.f, Color, false, -1.f, 0);
            const FString Label = FString::Printf(TEXT("%s feasible=%d %s | %s"),
                *CandidateKindText(Candidate.Kind), Candidate.bFeasible ? 1 : 0, *Candidate.Reason,
                *Candidate.CoverageDiagnostic);
            DrawDebugString(World, Candidate.Location + FVector(0.f, 0.f, 95.f + CandidateIndex * 22.f),
                Label, nullptr, Color, -1.f, true);
            ++CandidateIndex;
        }

        for (const FM2LocalCoverDiagnostic& Cover : Observation.CoverDiagnostics)
        {
            const FColor Color = Cover.Status == EM2CoverCandidateStatus::Candidate
                ? FColor(240, 205, 65) : FColor(120, 120, 120);
            DrawDebugPoint(World, Cover.CoverLocation + FVector(0.f, 0.f, 80.f), 18.f, Color, false, -1.f, 0);
            DrawDebugString(World, Cover.CoverLocation + FVector(0.f, 0.f, 150.f),
                FString::Printf(TEXT("cover:%s %s"), *CoverStatusText(Cover.Status), *Cover.Reason),
                nullptr, Color, -1.f, true);
        }
    }
}
