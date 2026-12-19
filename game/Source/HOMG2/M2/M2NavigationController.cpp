#include "M2/M2NavigationController.h"

#include "M2/M2SuppressionSimulation.h"

#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "M2/M2SquadSafety.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

namespace
{
constexpr uint32 NavigationFnv32Offset = 2166136261u;
constexpr uint32 NavigationFnv32Prime = 16777619u;
constexpr int32 MaxNavigationEvents = 4096;

uint32 NavigationMix32(uint32 Hash, uint32 Value)
{
    Hash ^= Value;
    Hash *= NavigationFnv32Prime;
    return Hash;
}

uint32 QuantizeCoordinate(const float Value)
{
    return static_cast<uint32>(FMath::RoundToInt(Value * 10.0));
}

EM2SceneTeam ToSceneTeam(const EUnitTeam Team)
{
    return Team == EUnitTeam::Vanguard ? EM2SceneTeam::Vanguard :
        Team == EUnitTeam::Opposition ? EM2SceneTeam::Opposition : EM2SceneTeam::Neutral;
}
}

bool UM2NavigationController::Configure(AM2SceneService* InSceneService,
    const FM2NavigationConfiguration& InConfiguration, const float InFixedStepSeconds)
{
    if (!IsValid(InSceneService) || !FMath::IsFinite(InFixedStepSeconds) || InFixedStepSeconds < 0.001f ||
        !FMath::IsFinite(InConfiguration.MaxSpeedUUPerSecond) || InConfiguration.MaxSpeedUUPerSecond <= 0.f ||
        !FMath::IsFinite(InConfiguration.AgentRadius) || InConfiguration.AgentRadius <= 0.f ||
        !FMath::IsFinite(InConfiguration.SquadCohesionRadiusUU) ||
        InConfiguration.SquadCohesionRadiusUU < InConfiguration.AgentRadius * 2.f ||
        !FMath::IsFinite(InConfiguration.EnemyFrontlineStandoffUU) ||
        InConfiguration.EnemyFrontlineStandoffUU < 0.f ||
        InConfiguration.ProjectionExtent.X <= 0.f || InConfiguration.ProjectionExtent.Y <= 0.f ||
        InConfiguration.ProjectionExtent.Z <= 0.f)
    {
        SceneService.Reset();
        FixedStepSeconds = 0.f;
        return false;
    }

    SceneService = InSceneService;
    Configuration = InConfiguration;
    FixedStepSeconds = InFixedStepSeconds;
    ResetRun();
    return true;
}

void UM2NavigationController::ResetRun()
{
    ParticipantStates.Reset();
    EventLog.Reset();
    Summary = FM2NavigationRunSummary{};
}

bool UM2NavigationController::GetParticipantState(const FGuid& MemberId,
    FM2NavigationParticipantState& OutState) const
{
    OutState = {};
    const FM2NavigationParticipantState* State = ParticipantStates.Find(MemberId);
    if (!State)
    {
        return false;
    }
    OutState = *State;
    return true;
}

FString UM2NavigationController::GetEventTranscript() const
{
    FString Result;
    for (const FM2NavigationEvent& Event : EventLog)
    {
        Result += FString::Printf(
            TEXT("S%d|%s|K=%d|OLD=%08X|NEW=%08X|PTS=%d|GOAL=(%.1f,%.1f,%.1f)|%s\n"),
            Event.StepIndex, *Event.MemberId.ToString(EGuidFormats::Short), static_cast<int32>(Event.Kind),
            Event.PreviousPathFingerprint, Event.NewPathFingerprint, Event.PathPointCount,
            Event.GoalLocation.X, Event.GoalLocation.Y, Event.GoalLocation.Z, *Event.Detail);
    }
    return Result;
}

void UM2NavigationController::RecordEvent(const int32 StepIndex, const FGuid& MemberId,
    const EM2NavigationEventKind Kind, const uint32 PreviousPathFingerprint,
    const uint32 NewPathFingerprint, const FM2NavigationParticipantState& State, const FString& Detail)
{
    if (EventLog.Num() >= MaxNavigationEvents)
    {
        EventLog.RemoveAt(0, 1, EAllowShrinking::No);
    }

    FM2NavigationEvent Event;
    Event.StepIndex = StepIndex;
    Event.MemberId = MemberId;
    Event.Kind = Kind;
    Event.PreviousPathFingerprint = PreviousPathFingerprint;
    Event.NewPathFingerprint = NewPathFingerprint;
    Event.PathPointCount = State.PathPoints.Num();
    Event.GoalLocation = State.GoalLocation;
    Event.Detail = Detail;
    if (Kind == EM2NavigationEventKind::PathBuilt || Kind == EM2NavigationEventKind::PathReplaced)
    {
        Event.PathPoints = State.PathPoints;
    }
    EventLog.Add(MoveTemp(Event));
    ++Summary.EventLogCount;
}

bool UM2NavigationController::ResolveGoalForTeam(const EUnitTeam Team, FVector& OutGoal) const
{
    OutGoal = FVector::ZeroVector;
#if WITH_DEV_AUTOMATION_TESTS
    if (const FVector* Override = TestTeamGoalOverrides.Find(Team))
    {
        OutGoal = *Override;
        return true;
    }
#endif
    const AM2SceneService* Service = SceneService.Get();
    if (!Service)
    {
        return false;
    }

    const EM2SceneTeam SceneTeam = ToSceneTeam(Team);
    const FM2TargetSnapshot* Target = Service->GetCompositionSnapshot().Targets.FindByPredicate(
        [SceneTeam](const FM2TargetSnapshot& Candidate)
        {
            return Candidate.Team == SceneTeam;
        });
    if (!Target)
    {
        return false;
    }

    OutGoal = Target->Location;
    return true;
}

FVector UM2NavigationController::ResolveParticipantGoal(const FM2ParticipantDecisionInput& Input,
    const FVector& TeamGoal) const
{
    TArray<FGuid> TeamMemberIds;
    for (const FUnitSimulationSnapshot& Sample : Input.SampledParticipants)
    {
        if (Sample.Team == Input.Current.Team)
        {
            TeamMemberIds.Add(Sample.MemberId);
        }
    }
    TeamMemberIds.Sort([](const FGuid& Left, const FGuid& Right) { return Left < Right; });

    const int32 SlotCount = TeamMemberIds.Num();
    const int32 SlotIndex = TeamMemberIds.IndexOfByKey(Input.Current.MemberId);
    if (SlotCount <= 1 || SlotIndex == INDEX_NONE)
    {
        return TeamGoal;
    }

    const float SlotRadius = (Configuration.AgentRadius * 2.f + Configuration.SeparationPadding) * 1.2f;
    const double Angle = 2.0 * PI * static_cast<double>(SlotIndex) / static_cast<double>(SlotCount);
    FVector Goal = TeamGoal;
    Goal.X += FMath::Cos(Angle) * SlotRadius;
    Goal.Y += FMath::Sin(Angle) * SlotRadius;
    return Goal;
}

bool UM2NavigationController::FindPath(const FVector& Start, const FVector& Goal,
    FPathSearchResult& OutResult)
{
    OutResult = {};
#if WITH_DEV_AUTOMATION_TESTS
    if (!bTestPathQueriesEnabled)
    {
        OutResult.Detail = TEXT("test-path-queries-disabled");
        return false;
    }
#endif

    UWorld* World = GetWorld();
    UNavigationSystemV1* NavigationSystem = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
    if (!NavigationSystem)
    {
        OutResult.Detail = TEXT("navigation-system-unavailable");
        return false;
    }

    FNavLocation ProjectedStart;
    FNavLocation ProjectedGoal;
    if (!NavigationSystem->ProjectPointToNavigation(Start, ProjectedStart, Configuration.ProjectionExtent))
    {
        OutResult.Detail = TEXT("start-outside-navmesh");
        return false;
    }
    if (!NavigationSystem->ProjectPointToNavigation(Goal, ProjectedGoal, Configuration.ProjectionExtent))
    {
        OutResult.Detail = TEXT("goal-outside-navmesh");
        return false;
    }

    UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
        World, ProjectedStart.Location, ProjectedGoal.Location);
    if (!Path || !Path->IsValid() || Path->IsPartial() || Path->PathPoints.Num() < 2)
    {
        OutResult.Detail = Path && Path->IsPartial() ? TEXT("partial-path") : TEXT("no-path");
        return false;
    }

    OutResult.Points = Path->PathPoints;
    const FVector GoalDelta = OutResult.Points.Last() - ProjectedGoal.Location;
    if (GoalDelta.SizeSquared2D() > FMath::Square(Configuration.ArrivalTolerance))
    {
        OutResult.Detail = TEXT("path-endpoint-mismatch");
        return false;
    }

    OutResult.Fingerprint = ComputePathFingerprint(OutResult.Points);
    OutResult.Detail = FString::Printf(TEXT("path-points=%d"), OutResult.Points.Num());
    OutResult.bSuccess = true;
    return true;
}

bool UM2NavigationController::PreparePath(FM2NavigationParticipantState& State,
    const FM2ParticipantDecisionInput& Input, const FVector& Goal, const bool bForceReplan,
    FString& OutDetail)
{
    const bool bGoalChanged = State.LastPlannedStep == INDEX_NONE ||
        FVector::DistSquared2D(State.GoalLocation, Goal) > FMath::Square(50.f);
    // A failed search must be retried after the deterministic cooldown, even when the goal is unchanged.
    if (!bForceReplan && !bGoalChanged && State.LastPlannedStep != INDEX_NONE &&
        Input.StepIndex - State.LastPlannedStep < Configuration.RepathCooldownSteps)
    {
        OutDetail = TEXT("path-cooldown");
        return State.bHasPath;
    }

    const uint32 PreviousFingerprint = State.PathFingerprint;
    State.GoalLocation = Goal;
    State.LastPlannedStep = Input.StepIndex;

    FPathSearchResult Search;
    if (!FindPath(Input.Current.Location, Goal, Search))
    {
        State.bHasPath = false;
        State.PathPoints.Reset();
        State.NextPathPointIndex = INDEX_NONE;
        ++Summary.PathBuildCount;
        ++Summary.PathRejectionCount;
        const FString ReplanCause = bForceReplan
            ? (State.NoProgressSteps >= Configuration.StallReplanSteps ? TEXT("stall") : TEXT("blocked"))
            : TEXT("initial");
        RecordEvent(Input.StepIndex, Input.Current.MemberId, EM2NavigationEventKind::PathRejected,
            PreviousFingerprint, 0, State,
            FString::Printf(TEXT("cause=%s %s"), *ReplanCause, *Search.Detail));
        OutDetail = Search.Detail;
        return false;
    }

    State.PathPoints = MoveTemp(Search.Points);
    State.PathFingerprint = Search.Fingerprint;
    State.NextPathPointIndex = 1;
    State.NoProgressSteps = 0;
    State.BlockedSteps = 0;
    State.BestDistanceToWaypoint = TNumericLimits<float>::Max();
    State.bHasPath = true;
    State.bArrived = false;
    ++Summary.PathBuildCount;

    const bool bReplaced = PreviousFingerprint != 0 && PreviousFingerprint != Search.Fingerprint;
    if (bReplaced)
    {
        ++Summary.PathReplacementCount;
        ++State.ReplanCount;
        RecordEvent(Input.StepIndex, Input.Current.MemberId, EM2NavigationEventKind::PathReplaced,
            PreviousFingerprint, Search.Fingerprint, State,
            FString::Printf(TEXT("previous=%08X %s"), PreviousFingerprint, *Search.Detail));
    }
    else
    {
        RecordEvent(Input.StepIndex, Input.Current.MemberId, EM2NavigationEventKind::PathBuilt,
            PreviousFingerprint, Search.Fingerprint, State, Search.Detail);
    }

    OutDetail = Search.Detail;
    return true;
}

FVector UM2NavigationController::ChooseDesiredDirection(const FM2ParticipantDecisionInput& Input,
    FM2NavigationParticipantState& State) const
{
    if (!State.bHasPath || !State.PathPoints.IsValidIndex(State.NextPathPointIndex))
    {
        return FVector::ZeroVector;
    }

    while (State.PathPoints.IsValidIndex(State.NextPathPointIndex) &&
        FVector::DistSquared2D(Input.Current.Location, State.PathPoints[State.NextPathPointIndex]) <=
            FMath::Square(Configuration.WaypointTolerance))
    {
        ++State.NextPathPointIndex;
        State.BestDistanceToWaypoint = TNumericLimits<float>::Max();
        State.NoProgressSteps = 0;
    }

    if (!State.PathPoints.IsValidIndex(State.NextPathPointIndex))
    {
        return FVector::ZeroVector;
    }

    FVector Direction = State.PathPoints[State.NextPathPointIndex] - Input.Current.Location;
    Direction.Z = 0.f;
    return Direction.GetSafeNormal();
}

float UM2NavigationController::ComputeWireSpeedMultiplier(const FVector& SegmentStart,
    const FVector& SegmentEnd) const
{
    const AM2SceneService* Service = SceneService.Get();
    if (!Service || Configuration.WireSpeedMultiplier >= 1.f)
    {
        return 1.f;
    }

    float Result = 1.f;
    for (const TObjectPtr<AM2SceneWire>& WireActor : Service->GetWires())
    {
        if (!IsValid(WireActor) || !WireActor->IsWireAvailable())
        {
            continue;
        }

        const FVector WireLocation = WireActor->GetActorLocation();
        const FRotator WireRotation = WireActor->GetActorRotation();
        const FVector WireExtent = WireActor->GetWireExtent();
        const FVector LocalStart = WireRotation.UnrotateVector(SegmentStart - WireLocation);
        const FVector LocalEnd = WireRotation.UnrotateVector(SegmentEnd - WireLocation);
        const float HalfX = WireExtent.X + Configuration.AgentRadius;
        const float HalfY = WireExtent.Y + Configuration.AgentRadius;

        float Enter = 0.f;
        float Exit = 1.f;
        auto ClipAxis = [&Enter, &Exit](const float Start, const float End, const float HalfExtent) -> bool
        {
            const float Delta = End - Start;
            if (FMath::IsNearlyZero(Delta))
            {
                return FMath::Abs(Start) <= HalfExtent;
            }
            float First = (-HalfExtent - Start) / Delta;
            float Second = (HalfExtent - Start) / Delta;
            if (First > Second)
            {
                Swap(First, Second);
            }
            Enter = FMath::Max(Enter, First);
            Exit = FMath::Min(Exit, Second);
            return Enter <= Exit;
        };

        if (ClipAxis(LocalStart.X, LocalEnd.X, HalfX) && ClipAxis(LocalStart.Y, LocalEnd.Y, HalfY))
        {
            Result = FMath::Min(Result, Configuration.WireSpeedMultiplier);
        }
    }
    return Result;
}

bool UM2NavigationController::ProjectCandidate(const FVector& Candidate, FVector& OutProjected) const
{
    const FVector QueryCandidate = Candidate;
    OutProjected = FVector::ZeroVector;
    UWorld* World = GetWorld();
    UNavigationSystemV1* NavigationSystem = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
    if (!NavigationSystem)
    {
        return false;
    }

    FNavLocation Projected;
    if (!NavigationSystem->ProjectPointToNavigation(QueryCandidate, Projected, Configuration.ProjectionExtent))
    {
        return false;
    }
    if (FVector::DistSquared2D(QueryCandidate, Projected.Location) >
        FMath::Square(Configuration.AgentRadius * 0.3f))
    {
        return false;
    }

    // A NavMesh hit is on the walkable ground plane. Simulation units retain their
    // configured body-centre Z so the 35uu sweep does not intersect the ground.
    OutProjected = FVector(Projected.Location.X, Projected.Location.Y, QueryCandidate.Z);
    return true;
}

bool UM2NavigationController::SweepCandidate(const FVector& Start, const FVector& End) const
{
    UWorld* World = GetWorld();
    if (!World || FVector::DistSquared(Start, End) <= 0.01f)
    {
        return true;
    }

    FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(M2NavigationCandidateSweep), false);
    if (const AM2SceneService* Service = SceneService.Get())
    {
        QueryParams.AddIgnoredActor(Service);
    }

    FHitResult Hit;
    return !World->SweepSingleByChannel(Hit, Start, End, FQuat::Identity, ECC_Pawn,
        FCollisionShape::MakeSphere(Configuration.AgentRadius), QueryParams);
}

bool UM2NavigationController::IsNeighborClear(const FGuid& MemberId, const FVector& Candidate,
    const TConstArrayView<FUnitSimulationSnapshot>& Samples, float& OutClearance, FGuid& OutNearestId) const
{
    const float RequiredSeparation = Configuration.AgentRadius * 2.f + Configuration.SeparationPadding;
    OutClearance = TNumericLimits<float>::Max();
    OutNearestId.Invalidate();

    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        if (Sample.MemberId == MemberId)
        {
            continue;
        }

        const float Clearance = FVector::Dist2D(Candidate, Sample.Location);
        if (Clearance < OutClearance)
        {
            OutClearance = Clearance;
            OutNearestId = Sample.MemberId;
        }
        if (Clearance < RequiredSeparation)
        {
            return false;
        }
    }

    return true;
}

void UM2NavigationController::BuildDecisionIntent(const FM2ParticipantDecisionInput& Input,
    FM2UnitDecisionIntent& OutIntent)
{
    OutIntent.Kind = EM2DecisionKind::Hold;
    OutIntent.TargetLocation = Input.Current.Location;
#if !UE_BUILD_SHIPPING
    static const bool bTraceMotion = FParse::Param(FCommandLine::Get(), TEXT("M2TraceMotion"));
    if (bTraceMotion)
    {
        UE_LOG(LogTemp, Display, TEXT("Motion %d %s %.2f %.2f"), Input.StepIndex,
            *Input.Current.MemberId.ToString(EGuidFormats::Short), Input.Current.Location.X, Input.Current.Location.Y);
    }
#endif
    OutIntent.Reason = TEXT("m2_nav_not_configured");
    ++Summary.DecisionCount;

    if (!IsConfigured())
    {
        return;
    }

    const FM2TacticalActionDecision* TacticalDecision = Input.TacticalDecision;
    const bool bPressureRetreat = Input.PressureDirective && Input.PressureDirective->bForceRetreat &&
        Input.PressureDirective->bCanMove && Input.PressureDirective->bCanAct;
    FString PressurePrefix;
    if (Input.PressureDirective)
    {
        PressurePrefix = FString::Printf(TEXT("pressure=%s|"),
            *UM2SuppressionSimulationSubsystem::StateText(Input.PressureDirective->State));
        if (!Input.PressureDirective->bCanAct || Input.PressureDirective->bForceHold)
        {
            OutIntent.Kind = EM2DecisionKind::Hold;
            OutIntent.TargetLocation = Input.Current.Location;
            OutIntent.Reason = PressurePrefix + TEXT("m2_pressure_forced_hold");
            return;
        }
    }
    if (TacticalDecision && !TacticalDecision->bValid && !bPressureRetreat)
    {
        OutIntent.Reason = PressurePrefix + TEXT("m2_tactical_no_decision");
        ++Summary.WaitingDecisionCount;
        return;
    }

    FString TacticalPrefix;
    if (TacticalDecision)
    {
        TacticalPrefix = FString::Printf(TEXT("tac=%s:score=%.4f|"),
            *UM2TacticalDecisionSubsystem::ActionKindText(TacticalDecision->Action), TacticalDecision->Score);
        if (TacticalDecision->Action == EM2LocalCandidateKind::Hold && !bPressureRetreat)
        {
            OutIntent.Kind = EM2DecisionKind::Hold;
            OutIntent.TargetLocation = Input.Current.Location;
            OutIntent.Reason = PressurePrefix + TacticalPrefix + TEXT("m2_tactical_hold");
            return;
        }
    }

    FVector Goal = FVector::ZeroVector;
    if (bPressureRetreat)
    {
        Goal = Input.PressureDirective->RetreatGoal;
    }
    else if (TacticalDecision)
    {
        Goal = TacticalDecision->GoalLocation;
    }
    else
    {
        FVector TeamGoal;
        if (!ResolveGoalForTeam(Input.Current.Team, TeamGoal))
        {
            OutIntent.Reason = PressurePrefix + TEXT("m2_nav_goal_missing");
            ++Summary.WaitingDecisionCount;
            return;
        }
        Goal = ResolveParticipantGoal(Input, TeamGoal);
    }
    auto SetReason = [&OutIntent, &PressurePrefix, &TacticalPrefix](const FString& NavReason)
    {
        OutIntent.Reason = PressurePrefix + TacticalPrefix + NavReason;
    };

    FM2NavigationParticipantState& State = ParticipantStates.FindOrAdd(Input.Current.MemberId);
    bool bPressureRevisionReplan = false;
    if (bPressureRetreat)
    {
        if (State.LastPressureGoalRevision != Input.PressureDirective->GoalRevision)
        {
            State.LastPressureGoalRevision = Input.PressureDirective->GoalRevision;
            bPressureRevisionReplan = true;
        }
    }
    else
    {
        State.LastPressureGoalRevision = INDEX_NONE;
    }

    if (FVector::DistSquared2D(Input.Current.Location, Goal) <= FMath::Square(Configuration.ArrivalTolerance))
    {
        if (!State.bArrived)
        {
            State.bArrived = true;
            ++Summary.ArrivalCount;
            RecordEvent(Input.StepIndex, Input.Current.MemberId, EM2NavigationEventKind::Arrived,
                State.PathFingerprint, State.PathFingerprint, State, TEXT("goal-reached"));
        }
        SetReason(TEXT("m2_nav_arrived"));
        return;
    }

    if (!State.bHasPath)
    {
        FString Detail;
        PreparePath(State, Input, Goal, false, Detail);
        if (!State.bHasPath)
        {
            SetReason(FString::Printf(TEXT("m2_nav_wait_path:%s"), *Detail));
            ++Summary.WaitingDecisionCount;
            return;
        }
    }
    else if (FVector::DistSquared2D(State.GoalLocation, Goal) > FMath::Square(50.f))
    {
        // Utility actions can change without the participant moving. Replan immediately
        // when the authoritative action/command goal changes; RepathCooldown only applies
        // after a fresh path with an unchanged goal or a rejected query.
        FString Detail;
        PreparePath(State, Input, Goal, false, Detail);
        if (!State.bHasPath)
        {
            SetReason(FString::Printf(TEXT("m2_nav_wait_target_replan:%s"), *Detail));
            ++Summary.WaitingDecisionCount;
            return;
        }
    }

    const bool bStallReplan = State.NoProgressSteps >= Configuration.StallReplanSteps;
    const bool bBlockedReplan = State.BlockedSteps >= Configuration.BlockedReplanSteps;
    const bool bForceReplan = bStallReplan || bBlockedReplan || bPressureRevisionReplan;
    if (bForceReplan)
    {
        if (bStallReplan)
        {
            ++Summary.StallReplanCount;
        }
        FString Detail;
        PreparePath(State, Input, Goal, true, Detail);
        if (!State.bHasPath)
        {
            SetReason(FString::Printf(TEXT("m2_nav_wait_replan:%s"), *Detail));
            ++Summary.WaitingDecisionCount;
            return;
        }
    }

    const FVector DesiredDirection = ChooseDesiredDirection(Input, State);
    if (DesiredDirection.IsNearlyZero())
    {
        State.bArrived = true;
        ++Summary.ArrivalCount;
        RecordEvent(Input.StepIndex, Input.Current.MemberId, EM2NavigationEventKind::Arrived,
            State.PathFingerprint, State.PathFingerprint, State, TEXT("path-exhausted"));
        SetReason(TEXT("m2_nav_arrived"));
        return;
    }

    const float CurrentWaypointDistance = FVector::Dist2D(
        Input.Current.Location, State.PathPoints[State.NextPathPointIndex]);
    if (CurrentWaypointDistance + 2.f < State.BestDistanceToWaypoint)
    {
        State.BestDistanceToWaypoint = CurrentWaypointDistance;
        State.NoProgressSteps = 0;
    }
    else
    {
        ++State.NoProgressSteps;
    }

    const float RequiredSeparation = Configuration.AgentRadius * 2.f + Configuration.SeparationPadding;
    const float MutualStepReach = Configuration.MaxSpeedUUPerSecond * FixedStepSeconds * 2.f;
    FGuid PreferredNeighborId;
    FGuid NearestLowerPriorityId;
    float NearestLowerPriorityDistance = TNumericLimits<float>::Max();
    for (const FUnitSimulationSnapshot& Sample : Input.SampledParticipants)
    {
        if (Sample.MemberId == Input.Current.MemberId)
        {
            continue;
        }
        const float Distance = FVector::Dist2D(Input.Current.Location, Sample.Location);
        if (Distance < RequiredSeparation && !PreferredNeighborId.IsValid())
        {
            PreferredNeighborId = Sample.MemberId;
        }
        // Every neighbor can commit motion from the same pre-decision snapshot.
        // A same-team neighbor can therefore close up to two participant step
        // distances before the next sample, just like an opposing participant.
        const float YieldReach = MutualStepReach;
        if (Sample.MemberId < Input.Current.MemberId && Distance < RequiredSeparation + YieldReach &&
            Distance < NearestLowerPriorityDistance)
        {
            NearestLowerPriorityId = Sample.MemberId;
            NearestLowerPriorityDistance = Distance;
        }
    }

    // Decisions share one pre-commit snapshot. The numerically lower GUID owns the
    // right of way inside this mutual-step reach, preventing two approaching units
    // from choosing compatible-looking but simultaneously overlapping candidates.
    if (NearestLowerPriorityId.IsValid())
    {
        ++Summary.WaitingDecisionCount;
        SetReason(TEXT("m2_nav_stable_guid_yield"));
        return;
    }

    const float PreferredSign = PreferredNeighborId.IsValid() && Input.Current.MemberId < PreferredNeighborId ? 1.f : -1.f;
    const float CandidateAngles[] = {
        0.f, PreferredSign * 30.f, -PreferredSign * 30.f, PreferredSign * 60.f, -PreferredSign * 60.f,
        PreferredSign * 90.f, -PreferredSign * 90.f, PreferredSign * 135.f, -PreferredSign * 135.f, 180.f
    };

    const FVector Current = Input.Current.Location;
    const float BaseMaxStepDistance = Configuration.MaxSpeedUUPerSecond * FixedStepSeconds;
    float BestScore = -TNumericLimits<float>::Max();
    FVector BestCandidate = Current;
    float BestAngle = 0.f;
    float BestWireSpeedMultiplier = 1.f;
    bool bAnySweepBlocked = false;
    bool bAnyNeighborBlocked = false;
    bool bSquadBlocked = false;

    for (const float AngleDegrees : CandidateAngles)
    {
        const FVector Direction = DesiredDirection.RotateAngleAxis(static_cast<double>(AngleDegrees), FVector::UpVector);
        const FVector FullStepCandidate = Current + Direction * BaseMaxStepDistance;
        const float WireSpeedMultiplier = ComputeWireSpeedMultiplier(Current, FullStepCandidate);
        const float MaxStepDistance = BaseMaxStepDistance * WireSpeedMultiplier;
        FVector Candidate = Current + Direction * MaxStepDistance;
        Candidate.Z = Current.Z;
        FVector ProjectedCandidate;
        if (!ProjectCandidate(Candidate, ProjectedCandidate))
        {
            continue;
        }

        // NavMesh projection can move a candidate laterally. Re-clamp the projected
        // offset so the authoritative commit never exceeds the fixed-step speed budget.
        FVector ProjectedOffset = ProjectedCandidate - Current;
        ProjectedOffset.Z = 0.f;
        if (ProjectedOffset.SizeSquared() > FMath::Square(MaxStepDistance))
        {
            Candidate = Current + ProjectedOffset.GetSafeNormal() * MaxStepDistance;
            Candidate.Z = Current.Z;
            FVector ReclampedCandidate;
            if (!ProjectCandidate(Candidate, ReclampedCandidate))
            {
                continue;
            }
            ProjectedCandidate = ReclampedCandidate;
            ProjectedOffset = ProjectedCandidate - Current;
            ProjectedOffset.Z = 0.f;
            if (ProjectedOffset.SizeSquared() > FMath::Square(MaxStepDistance + 0.5f))
            {
                continue;
            }
        }
        Candidate = ProjectedCandidate;

        if ((TacticalDecision || Input.Observation) &&
            !M2SquadSafety::AllowsStep(Input.Current, Candidate, Input.SampledParticipants,
                Configuration.SquadCohesionRadiusUU,
                FMath::Max(Configuration.EnemyFrontlineStandoffUU, 2.f * Configuration.AgentRadius)))
        {
            bSquadBlocked = true;
            continue;
        }

        if (!SweepCandidate(Current, Candidate))
        {
            bAnySweepBlocked = true;
            continue;
        }

        float Clearance = 0.f;
        FGuid NearestId;
        if (!IsNeighborClear(Input.Current.MemberId, Candidate, Input.SampledParticipants, Clearance, NearestId))
        {
            bAnyNeighborBlocked = true;
            continue;
        }

        const float Forward = FVector::DotProduct(Direction, DesiredDirection);
        const float Score = Forward * 1000.f + FMath::Min(Clearance, 200.f) * 2.f -
            FMath::Abs(AngleDegrees) * 0.5f;
        if (Score > BestScore)
        {
            BestScore = Score;
            BestCandidate = Candidate;
            BestAngle = AngleDegrees;
            BestWireSpeedMultiplier = WireSpeedMultiplier;
        }
    }

    if (BestScore == -TNumericLimits<float>::Max())
    {
        ++State.BlockedSteps;
        ++Summary.BlockedDecisionCount;
        if (State.BlockedSteps == 1 || State.BlockedSteps >= Configuration.BlockedReplanSteps)
        {
            RecordEvent(Input.StepIndex, Input.Current.MemberId, EM2NavigationEventKind::Blocked,
                State.PathFingerprint, State.PathFingerprint, State,
                FString::Printf(TEXT("sweep=%d neighbor=%d blocked=%d"), bAnySweepBlocked ? 1 : 0,
                    bAnyNeighborBlocked ? 1 : 0, State.BlockedSteps));
        }
        SetReason(bSquadBlocked ? TEXT("m2_nav_blocked_squad") :
            bAnySweepBlocked ? TEXT("m2_nav_blocked_sweep") : TEXT("m2_nav_blocked_neighbors"));
        return;
    }

    State.BlockedSteps = 0;
    // Require a sustained turn before walking directly back over the last step.
    const FVector MoveDirection = (BestCandidate - Current).GetSafeNormal2D();
    if (!bPressureRetreat && TacticalDecision && State.LastMoveStep != INDEX_NONE &&
        Input.StepIndex - State.LastMoveStep <= 10 &&
        FVector::DotProduct(MoveDirection, State.LastMoveDirection) < -0.5)
    {
        if (State.ReverseLastStep != Input.StepIndex - 1)
        {
            State.ReverseStartStep = Input.StepIndex;
        }
        State.ReverseLastStep = Input.StepIndex;
        if (Input.StepIndex - State.ReverseStartStep < 4)
        {
            ++Summary.WaitingDecisionCount;
            SetReason(TEXT("m2_nav_confirm_turn"));
            return;
        }
    }
    State.ReverseLastStep = INDEX_NONE;
    State.LastMoveStep = Input.StepIndex;
    State.LastMoveDirection = MoveDirection;
    OutIntent.TargetLocation = BestCandidate;
    if (BestWireSpeedMultiplier < 1.f)
    {
        ++Summary.WireSlowdownDecisionCount;
        ++State.WireSlowdownSteps;
        if (!State.bInWireCost)
        {
            State.bInWireCost = true;
            RecordEvent(Input.StepIndex, Input.Current.MemberId, EM2NavigationEventKind::WireSlowdown,
                State.PathFingerprint, State.PathFingerprint, State,
                FString::Printf(TEXT("wire-speed=%.3f step-distance=%.2f"),
                    BestWireSpeedMultiplier, BaseMaxStepDistance * BestWireSpeedMultiplier));
        }
    }
    else
    {
        State.bInWireCost = false;
    }
    if (FMath::IsNearlyZero(BestAngle, 0.1f))
    {
        OutIntent.Kind = EM2DecisionKind::Advance;
        SetReason(FString::Printf(TEXT("m2_nav_advance:p=%08X:%d%s"), State.PathFingerprint,
            State.NextPathPointIndex, BestWireSpeedMultiplier < 1.f ? TEXT(":wire") : TEXT("")));
    }
    else if (BestAngle > 0.f)
    {
        OutIntent.Kind = EM2DecisionKind::ShiftRight;
        SetReason(FString::Printf(TEXT("m2_nav_avoid_right:p=%08X:%d%s"), State.PathFingerprint,
            State.NextPathPointIndex, BestWireSpeedMultiplier < 1.f ? TEXT(":wire") : TEXT("")));
    }
    else
    {
        OutIntent.Kind = EM2DecisionKind::ShiftLeft;
        SetReason(FString::Printf(TEXT("m2_nav_avoid_left:p=%08X:%d%s"), State.PathFingerprint,
            State.NextPathPointIndex, BestWireSpeedMultiplier < 1.f ? TEXT(":wire") : TEXT("")));
    }
}

#if WITH_DEV_AUTOMATION_TESTS
void UM2NavigationController::SetTestTeamGoalOverride(const EUnitTeam Team, const FVector& Goal)
{
    TestTeamGoalOverrides.Add(Team, Goal);
}

void UM2NavigationController::ClearTestTeamGoalOverrides()
{
    TestTeamGoalOverrides.Reset();
}
#endif

uint32 UM2NavigationController::ComputePathFingerprint(const TArray<FVector>& Points)
{
    uint32 Hash = NavigationFnv32Offset;
    int32 HashedPointCount = 0;
    // The first point is the participant-dependent start. Route identity is the
    // remaining topology through waypoints and the goal.
    for (int32 PointIndex = 1; PointIndex < Points.Num(); ++PointIndex)
    {
        Hash = NavigationMix32(Hash, QuantizeCoordinate(Points[PointIndex].X));
        Hash = NavigationMix32(Hash, QuantizeCoordinate(Points[PointIndex].Y));
        Hash = NavigationMix32(Hash, QuantizeCoordinate(Points[PointIndex].Z));
        ++HashedPointCount;
    }
    return NavigationMix32(Hash, static_cast<uint32>(HashedPointCount));
}
