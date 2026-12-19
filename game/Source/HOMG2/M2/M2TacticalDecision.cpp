#include "M2/M2TacticalDecision.h"

#include "M2/M2SuppressionSimulation.h"
#include "M2/M2SquadSafety.h"

#include "Engine/World.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2TeamCoordination.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

namespace
{
constexpr uint32 UtilityFnv32Offset = 2166136261u;
constexpr uint32 UtilityFnv32Prime = 16777619u;
constexpr float UtilityScoreSortPrecision = 100000.f;
constexpr float UtilityCoordinateSortPrecision = 1000.f;
constexpr float UtilityOrderProgressScale = 3500.f;
constexpr float UtilityPathCostScale = 3500.f;
constexpr float UtilityNearbyAllyRadius = 700.f;

uint32 UtilityMix32(uint32 Hash, uint32 Value)
{
    Hash ^= Value;
    Hash *= UtilityFnv32Prime;
    return Hash;
}

uint32 QuantizeUtilityCoordinate(float Value)
{
    return static_cast<uint32>(FMath::RoundToInt(Value * 100.0));
}

uint32 GuidMix(uint32 Hash, const FGuid& Guid)
{
    Hash = UtilityMix32(Hash, Guid.A);
    Hash = UtilityMix32(Hash, Guid.B);
    Hash = UtilityMix32(Hash, Guid.C);
    Hash = UtilityMix32(Hash, Guid.D);
    return Hash;
}

float DeterministicNoise(uint32 StepSeed, const FGuid& MemberId, int32 Revision,
    EM2LocalCandidateKind Action, const FVector& Goal, const FGuid& CoverId)
{
    uint32 Hash = UtilityMix32(UtilityFnv32Offset, StepSeed);
    Hash = GuidMix(Hash, MemberId);
    Hash = UtilityMix32(Hash, static_cast<uint32>(Revision + 0x9E3779B9));
    Hash = UtilityMix32(Hash, static_cast<uint32>(Action));
    Hash = UtilityMix32(Hash, QuantizeUtilityCoordinate(Goal.X));
    Hash = UtilityMix32(Hash, QuantizeUtilityCoordinate(Goal.Y));
    Hash = GuidMix(Hash, CoverId);
    return (static_cast<float>((Hash >> 8) & 0xFFFFu) / 65535.f) * 2.f - 1.f;
}

uint32 CoverReservationPriority(uint32 StepSeed, const FUnitSimulationSnapshot& Sample)
{
    uint32 Hash = UtilityMix32(UtilityFnv32Offset, StepSeed);
    Hash = UtilityMix32(Hash, static_cast<uint32>(Sample.Team));
    return GuidMix(Hash, Sample.MemberId);
}

bool SameAction(const FM2TacticalActionEvaluation& Left, const FM2TacticalActionEvaluation& Right)
{
    return Left.Action == Right.Action && Left.CoverId == Right.CoverId &&
        Left.RelatedMemberId == Right.RelatedMemberId &&
        FVector::DistSquared2D(Left.GoalLocation, Right.GoalLocation) <= FMath::Square(25.f);
}

bool SameOrder(const FM2TacticalActionDecision& Decision, const FM2BattalionOrder& Order)
{
    return FVector::DistSquared(Decision.OrderTarget, Order.TargetLocation) <= FMath::Square(0.01f) &&
        Decision.OrderType == Order.Type &&
        Decision.Tactic == Order.Tactic &&
        Decision.bUseFormationLanes == Order.bUseFormationLanes;
}

const FM2TacticalActionEvaluation* FindMatchingEvaluation(
    const TArray<FM2TacticalActionEvaluation>& Evaluations, const FM2TacticalActionEvaluation& Current)
{
    return Evaluations.FindByPredicate([&Current](const FM2TacticalActionEvaluation& Candidate)
    {
        return SameAction(Candidate, Current);
    });
}


int32 UtilityScoreSortKey(const float Score)
{
    return FMath::RoundToInt(Score * UtilityScoreSortPrecision);
}

int32 UtilityCoordinateSortKey(const float Coordinate)
{
    return FMath::RoundToInt(Coordinate * UtilityCoordinateSortPrecision);
}

bool UtilityEvaluationLess(const FM2TacticalActionEvaluation& Left, const FM2TacticalActionEvaluation& Right)
{
    // Quantization yields one strict score key and avoids epsilon-pair non-transitivity.
    const int32 LeftKey = UtilityScoreSortKey(Left.Score);
    const int32 RightKey = UtilityScoreSortKey(Right.Score);
    if (LeftKey != RightKey)
    {
        return LeftKey > RightKey;
    }
    // Same quantized score bucket: exact score preserves a strict total order.
    if (Left.Score != Right.Score)
    {
        return Left.Score > Right.Score;
    }
    if (Left.Action != Right.Action)
    {
        return static_cast<uint8>(Left.Action) < static_cast<uint8>(Right.Action);
    }
    if (Left.CoverId != Right.CoverId)
    {
        return Left.CoverId < Right.CoverId;
    }
    if (Left.RelatedMemberId != Right.RelatedMemberId)
    {
        return Left.RelatedMemberId < Right.RelatedMemberId;
    }
    const int32 LeftXKey = UtilityCoordinateSortKey(Left.GoalLocation.X);
    const int32 RightXKey = UtilityCoordinateSortKey(Right.GoalLocation.X);
    if (LeftXKey != RightXKey)
    {
        return LeftXKey < RightXKey;
    }
    if (Left.GoalLocation.X != Right.GoalLocation.X)
    {
        return Left.GoalLocation.X < Right.GoalLocation.X;
    }
    const int32 LeftYKey = UtilityCoordinateSortKey(Left.GoalLocation.Y);
    const int32 RightYKey = UtilityCoordinateSortKey(Right.GoalLocation.Y);
    if (LeftYKey != RightYKey)
    {
        return LeftYKey < RightYKey;
    }
    if (Left.GoalLocation.Y != Right.GoalLocation.Y)
    {
        return Left.GoalLocation.Y < Right.GoalLocation.Y;
    }
    const int32 LeftZKey = UtilityCoordinateSortKey(Left.GoalLocation.Z);
    const int32 RightZKey = UtilityCoordinateSortKey(Right.GoalLocation.Z);
    if (LeftZKey != RightZKey)
    {
        return LeftZKey < RightZKey;
    }
    if (Left.GoalLocation.Z != Right.GoalLocation.Z)
    {
        return Left.GoalLocation.Z < Right.GoalLocation.Z;
    }
    return false;
}

FString MakeScoreBreakdown(const TArray<FM2TacticalScoreComponent>& Components)
{
    FString Result;
    for (const FM2TacticalScoreComponent& Component : Components)
    {
        Result += FString::Printf(TEXT("%s%s=%.4f(weight=%.3f,raw=%.3f)"),
            Result.IsEmpty() ? TEXT("") : TEXT("|"), *Component.Name, Component.Contribution,
            Component.Weight, Component.RawValue);
    }
    return Result;
}
}

bool UM2TacticalDecisionSubsystem::Configure(const FM2TacticalConfiguration& InConfiguration)
{
    if (!FMath::IsFinite(InConfiguration.SwitchMargin) || InConfiguration.SwitchMargin < 0.f ||
        InConfiguration.SwitchMargin > 0.5f || !FMath::IsFinite(InConfiguration.OrderArrivalTolerance) ||
        InConfiguration.OrderArrivalTolerance < 0.f || InConfiguration.OrderArrivalTolerance > 1000.f ||
        InConfiguration.CoverCommitSteps < 1 || InConfiguration.CoverCommitSteps > 200 ||
        !FMath::IsFinite(InConfiguration.OrderFormationSpacingUU) ||
        InConfiguration.OrderFormationSpacingUU < 100.f || InConfiguration.OrderFormationSpacingUU > 2000.f ||
        !FMath::IsFinite(InConfiguration.SquadCohesionRadiusUU) ||
        InConfiguration.SquadCohesionRadiusUU < 100.f ||
        InConfiguration.SquadCohesionRadiusUU > 5000.f ||
        !FMath::IsFinite(InConfiguration.EnemyFrontlineStandoffUU) ||
        InConfiguration.EnemyFrontlineStandoffUU < 0.f || InConfiguration.EnemyFrontlineStandoffUU > 5000.f ||
        InConfiguration.DecisionRingCapacity < 1)
    {
        return false;
    }
    Configuration = InConfiguration;
    bConfigured = true;
    return true;
}

bool UM2TacticalDecisionSubsystem::IsConfigured() const
{
    return bConfigured;
}

void UM2TacticalDecisionSubsystem::ResetRun()
{
    ParticipantStates.Reset();
    DecisionEvents.Reset();
    DecisionChecksum = UtilityFnv32Offset;
}

void UM2TacticalDecisionSubsystem::SetCoordinationSubsystem(UM2TeamCoordinationSubsystem* InSubsystem)
{
    CoordinationSubsystem = InSubsystem;
}

bool UM2TacticalDecisionSubsystem::SetBattalionOrders(const TConstArrayView<FM2BattalionOrder> InOrders,
    FString* OutDiagnostic)
{
    TArray<FM2BattalionOrder> Normalized;
    Normalized.Append(InOrders.GetData(), InOrders.Num());
    Normalized.Sort([](const FM2BattalionOrder& Left, const FM2BattalionOrder& Right)
    {
        return Left.BattalionId < Right.BattalionId;
    });

    TSet<FGuid> UniqueBattalions;
    for (const FM2BattalionOrder& Order : Normalized)
    {
        if (!Order.BattalionId.IsValid() || !FMath::IsFinite(Order.TargetLocation.X) ||
            !FMath::IsFinite(Order.TargetLocation.Y) || !FMath::IsFinite(Order.TargetLocation.Z))
        {
            if (OutDiagnostic)
            {
                *OutDiagnostic = TEXT("invalid-battalion-or-target");
            }
            return false;
        }
        if (UniqueBattalions.Contains(Order.BattalionId))
        {
            if (OutDiagnostic)
            {
                *OutDiagnostic = TEXT("duplicate-battalion-order");
            }
            return false;
        }
        UniqueBattalions.Add(Order.BattalionId);
    }

    const uint32 NewChecksum = ComputeOrdersChecksum(Normalized);
    if (NewChecksum != OrdersChecksum)
    {
        ++OrdersRevision;
        Orders = MoveTemp(Normalized);
        OrdersChecksum = NewChecksum;
        for (TPair<FGuid, FM2TacticalParticipantState>& Pair : ParticipantStates)
        {
            Pair.Value.bRequiresReselection = true;
        }
    }
    if (OutDiagnostic)
    {
        *OutDiagnostic = TEXT("ok");
    }
    return true;
}

void UM2TacticalDecisionSubsystem::ClearBattalionOrders()
{
    if (!Orders.IsEmpty())
    {
        Orders.Reset();
        OrdersChecksum = 0;
        ++OrdersRevision;
        for (TPair<FGuid, FM2TacticalParticipantState>& Pair : ParticipantStates)
        {
            Pair.Value.bRequiresReselection = true;
        }
    }
}

const FM2BattalionOrder* UM2TacticalDecisionSubsystem::FindBattalionOrder(const FGuid& BattalionId) const
{
    return Orders.FindByPredicate([&BattalionId](const FM2BattalionOrder& Order)
    {
        return Order.BattalionId == BattalionId;
    });
}

void UM2TacticalDecisionSubsystem::UpdateDecisions(const int32 StepIndex, const uint32 StepSeed,
    const TConstArrayView<FUnitSimulationSnapshot> Samples,
    const TMap<FGuid, FM2LocalUnitObservation>& Observations)
{
    if (!IsConfigured())
    {
        return;
    }

    FRandomStream UnusedRandom(static_cast<int32>(StepSeed));
    TArray<const FUnitSimulationSnapshot*> DecisionOrder;
    DecisionOrder.Reserve(Samples.Num());
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        DecisionOrder.Add(&Sample);
    }
    DecisionOrder.Sort([StepSeed](const FUnitSimulationSnapshot& Left, const FUnitSimulationSnapshot& Right)
    {
        const uint32 LeftPriority = CoverReservationPriority(StepSeed, Left);
        const uint32 RightPriority = CoverReservationPriority(StepSeed, Right);
        return LeftPriority != RightPriority ? LeftPriority < RightPriority : Left.MemberId < Right.MemberId;
    });

    // Preserve valid claims from the prior step before making new choices. Samples are
    // ordered by a seed-derived rotating priority, so legacy duplicate claims are resolved
    // reproducibly without giving the same GUID permanent first choice.
    TMap<EUnitTeam, TMap<FGuid, FGuid>> CoverOwnersByTeam;
    for (const FUnitSimulationSnapshot* SamplePtr : DecisionOrder)
    {
        const FUnitSimulationSnapshot& Sample = *SamplePtr;
        const FM2TacticalParticipantState* State = ParticipantStates.Find(Sample.MemberId);
        if (Sample.CurrentHealth <= 0.f || !State || !State->Current.bValid ||
            (State->Current.Action != EM2LocalCandidateKind::SeekCover &&
                State->Current.Action != EM2LocalCandidateKind::PeekFromCover) ||
            !State->Current.CoverId.IsValid())
        {
            continue;
        }
        const FM2LocalUnitObservation* Observation = Observations.Find(Sample.MemberId);
        const bool bCoverStillFeasible = Observation && Observation->Candidates.ContainsByPredicate(
            [&State](const FM2LocalCandidate& Candidate)
            {
                return Candidate.Kind == EM2LocalCandidateKind::SeekCover && Candidate.bFeasible &&
                    Candidate.CoverId == State->Current.CoverId;
            });
        if (bCoverStillFeasible)
        {
            auto& TeamOwners = CoverOwnersByTeam.FindOrAdd(Sample.Team);
            if (!TeamOwners.Contains(State->Current.CoverId))
            {
                TeamOwners.Add(State->Current.CoverId, Sample.MemberId);
            }
        }
    }

    for (const FUnitSimulationSnapshot* SamplePtr : DecisionOrder)
    {
        const FUnitSimulationSnapshot& Sample = *SamplePtr;
        if (Sample.CurrentHealth <= 0.f)
        {
            ParticipantStates.Remove(Sample.MemberId);
            continue;
        }

        const FM2BattalionOrder* Order = FindBattalionOrder(Sample.BattalionId);
        FM2TacticalParticipantState& State = ParticipantStates.FindOrAdd(Sample.MemberId);
        if (!Order)
        {
            State.Current.bValid = false;
            State.Current.SelectedStep = StepIndex;
            State.Current.MemberId = Sample.MemberId;
            State.Current.BattalionId = Sample.BattalionId;
            State.bRequiresReselection = true;
            continue;
        }

        const FM2LocalUnitObservation* Observation = Observations.Find(Sample.MemberId);
        if (!Observation)
        {
            State.Current.bValid = false;
            State.Current.SelectedStep = StepIndex;
            State.bRequiresReselection = true;
            continue;
        }

        const FM2ParticipantDecisionInput Input{
            StepIndex, StepIndex * 0.0, StepSeed, Samples, Sample, Observation, UnusedRandom
        };

        const auto& TeamOwners = CoverOwnersByTeam.FindOrAdd(Sample.Team);
        FEvaluationBuildResult Build;
        BuildEvaluations(Input, *Order, TeamOwners, Build);
        if (State.Current.Action != EM2LocalCandidateKind::PeekFromCover && State.LastPeekStep != INDEX_NONE &&
            StepIndex - State.LastPeekStep < 20)
        {
            Build.Evaluations.RemoveAll([](const FM2TacticalActionEvaluation& Evaluation)
            {
                return Evaluation.Action == EM2LocalCandidateKind::PeekFromCover;
            });
        }
        if (Build.Evaluations.IsEmpty())
        {
            State.Current.bValid = false;
            State.Current.SelectedStep = StepIndex;
            State.bRequiresReselection = true;
            continue;
        }

        // Filtering can remove the original winner. Only choose from live, unclaimed slots.
        Build.Best = Build.Evaluations[0];
        const auto* Regroup = Build.bRequiresRegroup
            ? Build.Evaluations.FindByPredicate([](const FM2TacticalActionEvaluation& Evaluation)
                {
                    return Evaluation.Action == EM2LocalCandidateKind::Advance;
                })
            : nullptr;
        // Actual battalion contact always triggers cover seeking. Formation-lane
        // orders may add a threat direction, but must not gate this response.
        const bool bContact = !Observation->VisibleEnemies.IsEmpty() || Observation->bHasLocalOccludedThreat;
        const auto* AvailableCover = Build.Evaluations.FindByPredicate([](const FM2TacticalActionEvaluation& E)
        {
            return E.Action == EM2LocalCandidateKind::SeekCover && E.CoverId.IsValid();
        });
        const bool bAtProtectedCover = Observation->AtProtectedApproachCount > 0;
        const bool bHasCoverApproach = AvailableCover != nullptr;
        const bool bCurrentCoverRouteStillFeasible = State.Current.bValid &&
            (State.Current.Action == EM2LocalCandidateKind::SeekCover ||
             State.Current.Action == EM2LocalCandidateKind::PeekFromCover) &&
            State.Current.CoverId.IsValid() &&
            Build.Evaluations.ContainsByPredicate([&State](const FM2TacticalActionEvaluation& E)
            {
                return E.Action == EM2LocalCandidateKind::SeekCover && E.bFeasible &&
                    E.CoverId == State.Current.CoverId;
            });
        const bool bMustReachCover = bContact && bHasCoverApproach && !bAtProtectedCover &&
            !bCurrentCoverRouteStillFeasible;
        const bool bAssignedFireSupport = CoordinationSubsystem &&
            CoordinationSubsystem->GetRole(Sample.MemberId) == EM2CoordinationRole::FireSupport;
        const bool bHasLocalShootableThreat = Observation && Sample.Equipment.Range > 0.f &&
            Observation->LocallyVisibleEnemies.ContainsByPredicate([&Sample](const FM2LocalObservedMember& Threat)
            {
                return Threat.Distance <= Sample.Equipment.Range;
            });
        const bool bSupportMovingToCommittedCover =
            State.Current.Action == EM2LocalCandidateKind::SeekCover &&
            State.Current.CoverId.IsValid() &&
            FVector::DistSquared2D(Sample.Location, State.Current.GoalLocation) >
                FMath::Square(Configuration.OrderArrivalTolerance);
        const bool bAssignedFireTarget = bAssignedFireSupport && CoordinationSubsystem &&
            CoordinationSubsystem->IsFireEligible(Sample.MemberId);
        const auto* SupportStation = bAssignedFireTarget && bHasLocalShootableThreat &&
            (!bHasCoverApproach || bAtProtectedCover) &&
            !bSupportMovingToCommittedCover
            ? Build.Evaluations.FindByPredicate([](const FM2TacticalActionEvaluation& E)
                {
                    return E.Action == EM2LocalCandidateKind::Hold;
                })
            : nullptr;
        const bool bPreferCover = bMustReachCover || (bContact && AvailableCover &&
            (!bAssignedFireTarget || !bHasLocalShootableThreat || !bAtProtectedCover) &&
            (Build.Best.Action == EM2LocalCandidateKind::Hold ||
             Build.Best.Action == EM2LocalCandidateKind::ApproachVisibleThreat ||
             Build.Best.Action == EM2LocalCandidateKind::Advance));
        if (bPreferCover)
        {
            Build.Best = *AvailableCover;
        }

        FM2TacticalActionEvaluation RetainedKey;
        RetainedKey.Action = State.Current.Action;
        RetainedKey.GoalLocation = State.Current.GoalLocation;
        RetainedKey.RelatedMemberId = State.Current.RelatedMemberId;
        RetainedKey.CoverId = State.Current.CoverId;
        const FM2TacticalActionEvaluation* RevalidatedCurrent = State.Current.bValid
            ? FindMatchingEvaluation(Build.Evaluations, RetainedKey) : nullptr;

        const bool bHadPrevious = State.Current.bValid;
        const int32 PreviousSelectedStep = State.Current.SelectedStep;
        const EM2LocalCandidateKind PreviousAction = State.Current.Action;
        const float PreviousScore = State.Current.Score;
        bool bCurrentValid = RevalidatedCurrent != nullptr && !State.bRequiresReselection &&
            SameOrder(State.Current, *Order);
        const bool bImmediateInvalidation = bHadPrevious && !bCurrentValid;
        bool bChanged = !bHadPrevious;

        FM2TacticalActionEvaluation Selected = RevalidatedCurrent ? *RevalidatedCurrent : Build.Best;
        const bool bHasAlternativeFeasibleCover = State.CommittedCoverId.IsValid() &&
            Build.Evaluations.ContainsByPredicate([&State](const FM2TacticalActionEvaluation& E)
            {
                return E.Action == EM2LocalCandidateKind::SeekCover && E.bFeasible &&
                    E.CoverId.IsValid() && E.CoverId != State.CommittedCoverId;
            });
        // A brief perception gap may keep a route, but never reclaim a slot
        // already granted to another teammate earlier in this step.
        const FGuid* CommittedOwner = TeamOwners.Find(State.CommittedCoverId);
        const bool bCoverCommitActive = !Build.bCommittedGoalUnsafe && (!CommittedOwner || *CommittedOwner == Sample.MemberId) &&
            bHadPrevious && !State.bRequiresReselection &&
            !(bImmediateInvalidation && bHasAlternativeFeasibleCover) &&
            SameOrder(State.Current, *Order) && State.CommittedCoverId.IsValid() &&
            StepIndex <= State.CoverCommitUntilStep;
        const FM2TacticalActionEvaluation* CommittedCover = bCoverCommitActive
            ? Build.Evaluations.FindByPredicate([&State](const FM2TacticalActionEvaluation& E)
                {
                    return E.Action == EM2LocalCandidateKind::SeekCover &&
                        E.CoverId == State.CommittedCoverId;
                })
            : nullptr;
        FM2TacticalActionEvaluation RetainedCover;
        if (bCoverCommitActive && !CommittedCover &&
            PreviousAction == EM2LocalCandidateKind::SeekCover)
        {
            RetainedCover.Action = EM2LocalCandidateKind::SeekCover;
            RetainedCover.GoalLocation = State.CommittedCoverGoal;
            RetainedCover.CoverId = State.CommittedCoverId;
            RetainedCover.Score = PreviousScore;
            RetainedCover.bFeasible = true;
            RetainedCover.CandidateReason = TEXT("retained-cover-commitment");
            CommittedCover = &RetainedCover;
        }
        const bool bNearCommittedCover = bCoverCommitActive &&
            FVector::DistSquared2D(Sample.Location, State.CommittedCoverGoal) <=
                FMath::Square(Configuration.OrderArrivalTolerance);
        const FM2TacticalActionEvaluation* CommittedPeek = bNearCommittedCover
            ? Build.Evaluations.FindByPredicate([&State](const FM2TacticalActionEvaluation& E)
                {
                    return E.Action == EM2LocalCandidateKind::PeekFromCover &&
                        E.CoverId == State.CommittedCoverId;
                })
            : nullptr;
        const bool bPeekStepComplete = bCurrentValid && PreviousAction == EM2LocalCandidateKind::PeekFromCover &&
            StepIndex > PreviousSelectedStep;
        const FM2TacticalActionEvaluation* ReturnToCover = bPeekStepComplete
            ? Build.Evaluations.FindByPredicate([&RetainedKey](const FM2TacticalActionEvaluation& Candidate)
                {
                    return Candidate.Action == EM2LocalCandidateKind::SeekCover &&
                        Candidate.CoverId == RetainedKey.CoverId;
                })
            : nullptr;
        const auto* SameSlot = bHadPrevious && !State.bRequiresReselection && SameOrder(State.Current, *Order) &&
            PreviousAction == EM2LocalCandidateKind::SeekCover && RetainedKey.CoverId.IsValid()
            ? Build.Evaluations.FindByPredicate([&](const FM2TacticalActionEvaluation& E)
            {
                return E.Action == EM2LocalCandidateKind::SeekCover && E.CoverId == RetainedKey.CoverId &&
                    FVector::DistSquared2D(E.GoalLocation, RetainedKey.GoalLocation) <= FMath::Square(Configuration.OrderArrivalTolerance);
            }) : nullptr;
        if (Build.bRequiresRegroup)
        {
            State.CommittedCoverId.Invalidate();
            State.CoverCommitUntilStep = INDEX_NONE;
            if (Regroup)
            {
                Selected = *Regroup;
            }
            else if (const auto* Hold = Build.Evaluations.FindByPredicate([](const FM2TacticalActionEvaluation& E)
                { return E.Action == EM2LocalCandidateKind::Hold; }))
            {
                Selected = *Hold;
            }
            bChanged = !bHadPrevious || !SameAction(RetainedKey, Selected);
        }
        else if (Build.Best.Action == EM2LocalCandidateKind::Disengage)
        {
            Selected = Build.Best;
        }
        else if (SupportStation)
        {
            // A designated supporter stays in place and remains eligible to cover
            // its mover. Only a real pressure retreat can pull it off this station.
            Selected = *SupportStation;
            bChanged = !bHadPrevious || !SameAction(RetainedKey, Selected);
        }
        else if (bMustReachCover)
        {
            Selected = *AvailableCover;
            bChanged = !bHadPrevious || !SameAction(RetainedKey, Selected);
        }
        else if (CommittedCover && PreviousAction != EM2LocalCandidateKind::PeekFromCover)
        {
            if (CommittedPeek)
            {
                // Keep the leased slot, but expose the unit for one validated firing
                // step once it has reached that cover's protected approach.
                Selected = *CommittedPeek;
                bChanged = !bHadPrevious || !SameAction(RetainedKey, Selected);
            }
            else
            {
                Selected = *CommittedCover;
                Selected.GoalLocation = State.CommittedCoverGoal;
            }
        }
        else if (bNearCommittedCover && !CommittedCover &&
            Build.Best.Action != EM2LocalCandidateKind::Disengage)
        {
            const auto* Hold = Build.Evaluations.FindByPredicate([](const FM2TacticalActionEvaluation& E)
            {
                return E.Action == EM2LocalCandidateKind::Hold;
            });
            if (Hold) Selected = *Hold;
        }
        else if (SameSlot && Build.Best.Action != EM2LocalCandidateKind::Disengage &&
            (bContact || Build.Best.Action == EM2LocalCandidateKind::SeekCover) &&
            (Build.Best.Action != EM2LocalCandidateKind::PeekFromCover ||
             FVector::DistSquared2D(Sample.Location, SameSlot->GoalLocation) > FMath::Square(Configuration.OrderArrivalTolerance)))
        {
            Selected = *SameSlot;
            Selected.GoalLocation = RetainedKey.GoalLocation;
        }
        else if (ReturnToCover)
        {
            Selected = *ReturnToCover;
            bChanged = !SameAction(RetainedKey, Selected);
        }
        else if (!bCurrentValid || (bPreferCover && PreviousAction != EM2LocalCandidateKind::SeekCover))
        {
            Selected = Build.Best;
            bChanged = !bHadPrevious || !SameAction(RetainedKey, Selected);
        }
        else if (!SameAction(Build.Best, Selected) &&
            Build.Best.Score >= Selected.Score + Configuration.SwitchMargin)
        {
            Selected = Build.Best;
            bChanged = !SameAction(RetainedKey, Selected);
        }

        const FM2TacticalActionEvaluation* Alternative = Build.Evaluations.FindByPredicate(
            [&Selected](const FM2TacticalActionEvaluation& Candidate)
            {
                return !SameAction(Candidate, Selected);
            });
        const float AlternativeScore = Alternative ? Alternative->Score : Selected.Score;

        State.Current.bValid = true;
        State.Current.SelectedStep = StepIndex;
        State.Current.MemberId = Sample.MemberId;
        State.Current.BattalionId = Sample.BattalionId;
        State.Current.OrderTarget = Order->TargetLocation;
        State.Current.OrderType = Order->Type;
        State.Current.Tactic = Order->Tactic;
        State.Current.bUseFormationLanes = Order->bUseFormationLanes;
        State.Current.Action = Selected.Action;
        if (Selected.Action == EM2LocalCandidateKind::PeekFromCover)
        {
            State.LastPeekStep = StepIndex;
        }
        State.Current.GoalLocation = Selected.GoalLocation;
        State.Current.RelatedMemberId = Selected.RelatedMemberId;
        State.Current.CoverId = Selected.CoverId;
        if (Selected.Action == EM2LocalCandidateKind::SeekCover && Selected.CoverId.IsValid())
        {
            State.CommittedCoverId = Selected.CoverId;
            State.CommittedCoverGoal = Selected.GoalLocation;
            State.CoverCommitUntilStep = StepIndex + Configuration.CoverCommitSteps;
        }
        else if (Selected.Action == EM2LocalCandidateKind::Disengage)
        {
            State.CommittedCoverId.Invalidate();
            State.CoverCommitUntilStep = INDEX_NONE;
        }
        else if (bAssignedFireSupport && Selected.Action == EM2LocalCandidateKind::Hold)
        {
            State.CommittedCoverId.Invalidate();
            State.CoverCommitUntilStep = INDEX_NONE;
        }
        State.Current.Score = Selected.Score;
        State.Current.BestAlternativeScore = AlternativeScore;
        State.Current.Rationale = FString::Printf(
            TEXT("tactic=%s action=%s order=%s goal=(%.1f,%.1f,%.1f) source=%s"),
            Order->Tactic == EM2TacticalPreference::Aggressive ? TEXT("Aggressive") : TEXT("Conservative"),
            *ActionKindText(Selected.Action), Order->Type == EM2BattalionOrderType::Attack ? TEXT("Attack") : TEXT("Defend"),
            Selected.GoalLocation.X, Selected.GoalLocation.Y, Selected.GoalLocation.Z, *Selected.CandidateReason);
        State.Current.ScoreBreakdown = Selected.ScoreBreakdown;
        State.Current.Evaluations = Build.Evaluations;
        State.Current.RejectedEvaluations = Build.RejectedEvaluations;
        State.bRequiresReselection = false;

        auto& UpdatedTeamOwners = CoverOwnersByTeam.FindOrAdd(Sample.Team);
        for (auto It = UpdatedTeamOwners.CreateIterator(); It; ++It)
        {
            if (It.Value() == Sample.MemberId && It.Key() != Selected.CoverId)
            {
                It.RemoveCurrent();
            }
        }
        if ((Selected.Action == EM2LocalCandidateKind::SeekCover ||
            Selected.Action == EM2LocalCandidateKind::PeekFromCover) && Selected.CoverId.IsValid() &&
            !UpdatedTeamOwners.Contains(Selected.CoverId))
        {
            UpdatedTeamOwners.Add(Selected.CoverId, Sample.MemberId);
        }

        FM2TacticalDecisionEvent Event;
        Event.StepIndex = StepIndex;
        Event.StepSeed = StepSeed;
        Event.MemberId = Sample.MemberId;
        Event.PreviousAction = PreviousAction;
        Event.Action = Selected.Action;
        Event.GoalLocation = Selected.GoalLocation;
        Event.OrderTarget = Order->TargetLocation;
        Event.CoverId = Selected.CoverId;
        Event.OrderType = Order->Type;
        Event.Tactic = Order->Tactic;
        Event.PreviousScore = PreviousScore;
        Event.Score = Selected.Score;
        Event.BestOtherScore = AlternativeScore;
        Event.bChanged = bChanged;
        Event.bImmediateInvalidation = bImmediateInvalidation;
        Event.Detail = FString::Printf(TEXT("tactic=%d|order=%d|source=%s|breakdown=%s"),
            static_cast<int32>(Order->Tactic), static_cast<int32>(Order->Type),
            *Selected.CandidateReason, *Selected.ScoreBreakdown);
        AppendDecisionEvent(MoveTemp(Event));
    }
}

const FM2TacticalActionDecision* UM2TacticalDecisionSubsystem::GetDecision(const FGuid& MemberId) const
{
    const FM2TacticalParticipantState* State = ParticipantStates.Find(MemberId);
    return State && State->Current.bValid ? &State->Current : nullptr;
}

void UM2TacticalDecisionSubsystem::BuildEvaluations(const FM2ParticipantDecisionInput& Input,
    const FM2BattalionOrder& Order, const TMap<FGuid, FGuid>& ReservedCoverOwners,
    FEvaluationBuildResult& OutResult) const
{
    OutResult = {};
    const FM2LocalUnitObservation* Observation = Input.Observation;
    if (!Observation)
    {
        OutResult.Detail = TEXT("observation-missing");
        return;
    }

    const M2SquadSafety::FBattalionBounds SquadBounds = M2SquadSafety::CalculateBounds(
        Input.SampledParticipants, Input.Current.BattalionId, Input.Current.Team, Input.Current.MemberId,
        Configuration.EnemyFrontlineStandoffUU);
    const float MaxFormationRadius = Configuration.SquadCohesionRadiusUU;
    OutResult.bRequiresRegroup = SquadBounds.MaximumMemberRadius > MaxFormationRadius ||
        SquadBounds.MaximumMemberForwardProjection > SquadBounds.EnemyFrontlineLimit + 1.f;

    if (const auto* State = ParticipantStates.Find(Input.Current.MemberId); State && State->CommittedCoverId.IsValid())
    {
        OutResult.bCommittedGoalUnsafe = M2SquadSafety::IsBeyondEnemyFrontline(SquadBounds, State->CommittedCoverGoal) ||
            FVector::Dist2D(State->CommittedCoverGoal, SquadBounds.Center) > MaxFormationRadius;
    }
    bool bApproachAdded = false;
    bool bDisengageAdded = false;
    for (const FM2LocalCandidate& Candidate : Observation->Candidates)
    {
        if (!Candidate.bFeasible && Candidate.Kind != EM2LocalCandidateKind::Hold)
        {
            continue;
        }

        bool bShouldAdd = true;
        switch (Candidate.Kind)
        {
        case EM2LocalCandidateKind::Advance:
            // C1 Advance is a short local steering candidate. Its path/feasibility
            // cannot represent the authoritative command target, which is evaluated
            // independently below.
            bShouldAdd = false;
            break;
        case EM2LocalCandidateKind::ApproachVisibleThreat:
        {
            const FM2LocalObservedMember* Threat = Observation->VisibleEnemies.FindByPredicate(
                [&Candidate](const FM2LocalObservedMember& Enemy)
                {
                    return Enemy.MemberId == Candidate.RelatedMemberId;
                });
            const float StandoffRange = FMath::Max(0.f, Input.Current.Equipment.Range * 0.85f);
            const bool bAtContactRange = Order.bUseFormationLanes && Threat &&
                Threat->Distance <= StandoffRange;
            bShouldAdd = !bApproachAdded && !bAtContactRange;
            bApproachAdded = bApproachAdded || bShouldAdd;
            break;
        }
        case EM2LocalCandidateKind::SeekCover:
        case EM2LocalCandidateKind::PeekFromCover:
            break;
        case EM2LocalCandidateKind::Disengage:
            bShouldAdd = !bDisengageAdded;
            bDisengageAdded = bDisengageAdded || bShouldAdd;
            break;
        case EM2LocalCandidateKind::Hold:
        default:
            break;
        }
        if (!bShouldAdd)
        {
            continue;
        }

        const FVector Goal = Candidate.Location;
        FM2TacticalActionEvaluation Evaluation = EvaluateAction(Input, Order, Candidate.Kind, Goal, &Candidate,
            Candidate.RelatedMemberId, Candidate.CoverId, true);
        if (Candidate.Kind != EM2LocalCandidateKind::Hold)
        {
            if (OutResult.bRequiresRegroup)
            {
                Evaluation.bFeasible = false;
                Evaluation.CandidateReason = TEXT("squad-regroup-in-progress");
            }
            else if (M2SquadSafety::IsBeyondEnemyFrontline(SquadBounds, Goal))
            {
                Evaluation.bFeasible = false;
                Evaluation.CandidateReason = TEXT("opposing-frontline-boundary");
            }
            else if (FVector::Dist2D(Goal, SquadBounds.Center) > MaxFormationRadius)
            {
                Evaluation.bFeasible = false;
                Evaluation.CandidateReason = TEXT("squad-cohesion-radius");
            }
        }
        if ((Candidate.Kind == EM2LocalCandidateKind::SeekCover ||
            Candidate.Kind == EM2LocalCandidateKind::PeekFromCover) && Candidate.CoverId.IsValid())
        {
            if (const FGuid* Owner = ReservedCoverOwners.Find(Candidate.CoverId);
                Owner && *Owner != Input.Current.MemberId)
            {
                Evaluation.bFeasible = false;
                Evaluation.CandidateReason = FString::Printf(TEXT("cover-reserved-by:%s"),
                    *Owner->ToString(EGuidFormats::Short));
            }
        }
        OutResult.Evaluations.Add(MoveTemp(Evaluation));
    }

    if (OutResult.bRequiresRegroup)
    {
        const float FormationSpacing = FMath::Min(Configuration.OrderFormationSpacingUU,
            Configuration.SquadCohesionRadiusUU * 0.7f);
        const FVector RegroupCenter = M2SquadSafety::GetRegroupCenter(
            SquadBounds, FormationSpacing);
        const FVector RegroupGoal = RegroupCenter + M2SquadSafety::GetFormationSlotOffset(
            SquadBounds, FormationSpacing);
        if (FVector::DistSquared2D(Input.Current.Location, RegroupGoal) >
            FMath::Square(Configuration.OrderArrivalTolerance))
        {
            FM2TacticalActionEvaluation Regroup = EvaluateAction(Input, Order,
                EM2LocalCandidateKind::Advance, RegroupGoal, nullptr, FGuid(), FGuid(), false);
            Regroup.CandidateReason = TEXT("squad-regroup:compact-two-column-formation");
            OutResult.Evaluations.Add(MoveTemp(Regroup));
        }
    }
    else
    {
        AddOrderAdvanceIfNeeded(Input, Order, OutResult.Evaluations);
    }

    TArray<FM2TacticalActionEvaluation> AllEvaluations = MoveTemp(OutResult.Evaluations);
    OutResult.Evaluations.Reset();
    for (FM2TacticalActionEvaluation Evaluation : AllEvaluations)
    {
        if (Evaluation.bFeasible)
        {
            OutResult.Evaluations.Add(MoveTemp(Evaluation));
        }
        else
        {
            OutResult.RejectedEvaluations.Add(MoveTemp(Evaluation));
        }
    }

    OutResult.Evaluations.Sort([](const FM2TacticalActionEvaluation& Left,
        const FM2TacticalActionEvaluation& Right)
    {
        return UtilityEvaluationLess(Left, Right);
    });
    OutResult.RejectedEvaluations.Sort([](const FM2TacticalActionEvaluation& Left,
        const FM2TacticalActionEvaluation& Right)
    {
        return UtilityEvaluationLess(Left, Right);
    });

    if (OutResult.Evaluations.IsEmpty())
    {
        OutResult.Detail = TEXT("no-feasible-action");
        return;
    }
    OutResult.bHasBest = true;
    OutResult.Best = OutResult.Evaluations[0];
}

void UM2TacticalDecisionSubsystem::AddOrderAdvanceIfNeeded(const FM2ParticipantDecisionInput& Input,
    const FM2BattalionOrder& Order, TArray<FM2TacticalActionEvaluation>& OutEvaluations) const
{
    const M2SquadSafety::FBattalionBounds SquadBounds = M2SquadSafety::CalculateBounds(
        Input.SampledParticipants, Input.Current.BattalionId, Input.Current.Team, Input.Current.MemberId,
        Configuration.EnemyFrontlineStandoffUU);
    const float FormationSpacing = FMath::Min(Configuration.OrderFormationSpacingUU,
        Configuration.SquadCohesionRadiusUU * 0.7f);
    const float ForwardOffset = Order.bUseFormationLanes
        ? M2SquadSafety::GetMaximumFormationForwardOffset(SquadBounds, FormationSpacing) : 0.f;
    FVector AdvanceCenter = Order.TargetLocation;
    const double Excess = FVector::DotProduct(AdvanceCenter - SquadBounds.Center, SquadBounds.Forward)
        + ForwardOffset - SquadBounds.EnemyFrontlineLimit;
    if (SquadBounds.bHasLivingOpposition && Excess > 0.0)
    {
        AdvanceCenter -= SquadBounds.Forward * Excess;
    }
    const FVector AdvanceGoal = Order.bUseFormationLanes
        ? AdvanceCenter + M2SquadSafety::GetFormationSlotOffset(SquadBounds, FormationSpacing) : AdvanceCenter;
    if (FVector::DistSquared2D(Input.Current.Location, AdvanceGoal) <= FMath::Square(Configuration.OrderArrivalTolerance))
    {
        return;
    }

    if (Order.bUseFormationLanes && Input.Observation &&
        Input.Current.Equipment.Range > 0.f)
    {
        const float StandoffRange = Input.Current.Equipment.Range * 0.85f;
        const bool bInContact = Input.Observation->VisibleEnemies.ContainsByPredicate(
            [StandoffRange](const FM2LocalObservedMember& Enemy)
            {
                return Enemy.Distance <= StandoffRange;
            });
        if (bInContact) return;
    }
    OutEvaluations.Add(EvaluateAction(Input, Order, EM2LocalCandidateKind::Advance, AdvanceGoal,
        nullptr, FGuid(), FGuid(), false));
}

bool UM2TacticalDecisionSubsystem::QueryCommandTargetPath(const FVector& Start, const FVector& Goal,
    float& OutPathCost, FString& OutDiagnostic) const
{
    OutPathCost = FVector::Dist2D(Start, Goal);
    OutDiagnostic = TEXT("command-path-not-queried");
#if WITH_DEV_AUTOMATION_TESTS
    if (bTestOrderPathOverrideSet)
    {
        OutPathCost = TestOrderPathCost;
        OutDiagnostic = bTestOrderPathReachable ? TEXT("test-command-path-reachable") :
            TEXT("test-command-path-unreachable");
        return bTestOrderPathReachable;
    }
#endif
    UWorld* World = GetWorld();
    UNavigationSystemV1* NavigationSystem = World
        ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
    if (!NavigationSystem)
    {
        OutDiagnostic = TEXT("command-navigation-unavailable");
        return false;
    }

    FNavLocation ProjectedStart;
    FNavLocation ProjectedGoal;
    const FVector ProjectionExtent(160.f, 160.f, 220.f);
    if (!NavigationSystem->ProjectPointToNavigation(Start, ProjectedStart, ProjectionExtent))
    {
        OutDiagnostic = TEXT("command-start-outside-navmesh");
        return false;
    }
    if (!NavigationSystem->ProjectPointToNavigation(Goal, ProjectedGoal, ProjectionExtent))
    {
        OutDiagnostic = TEXT("command-target-outside-navmesh");
        return false;
    }

    UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
        World, ProjectedStart.Location, ProjectedGoal.Location);
    if (!Path || !Path->IsValid() || Path->IsPartial() || Path->PathPoints.Num() < 2)
    {
        OutDiagnostic = Path && Path->IsPartial() ? TEXT("command-path-partial") : TEXT("command-path-unavailable");
        return false;
    }
    OutPathCost = Path->GetPathLength();
    OutDiagnostic = FString::Printf(TEXT("command-path-complete cost=%.1f"), OutPathCost);
    return true;
}

FM2TacticalActionEvaluation UM2TacticalDecisionSubsystem::EvaluateAction(
    const FM2ParticipantDecisionInput& Input, const FM2BattalionOrder& Order, const EM2LocalCandidateKind Action,
    const FVector& Goal, const FM2LocalCandidate* SourceCandidate, const FGuid& RelatedMemberId,
    const FGuid& CoverId, const bool bFromLocalCandidate) const
{
    FM2TacticalActionEvaluation Evaluation;
    Evaluation.Action = Action;
    Evaluation.GoalLocation = Goal;
    Evaluation.RelatedMemberId = RelatedMemberId;
    Evaluation.CoverId = CoverId;
    Evaluation.bFromLocalCandidate = bFromLocalCandidate;
    if (Action == EM2LocalCandidateKind::Advance)
    {
        // Command advance owns its own projection/path result. Never inherit the short
        // C1 local steering candidate's cost or feasibility here.
        FString PathDiagnostic;
        Evaluation.bFeasible = QueryCommandTargetPath(Input.Current.Location, Goal,
            Evaluation.EstimatedPathCost, PathDiagnostic);
        Evaluation.CandidateReason = FString::Printf(TEXT("order-goal:%s"), *PathDiagnostic);
    }
    else
    {
        Evaluation.bFeasible = SourceCandidate ? SourceCandidate->bFeasible : true;
        Evaluation.CandidateReason = SourceCandidate ? SourceCandidate->Reason :
            TEXT("local-candidate:missing-source");
        Evaluation.EstimatedPathCost = SourceCandidate && SourceCandidate->PathCost > 0.f
            ? SourceCandidate->PathCost : FVector::Dist2D(Input.Current.Location, Goal);
    }

    const float MaximumHealth = FMath::Max(1.f, Input.Current.MaximumHealth);
    const float HealthRatio = FMath::Clamp(Input.Current.CurrentHealth / MaximumHealth, 0.f, 1.f);
    const float HealthRisk = 1.f - HealthRatio;
    const float MaximumOrganization = FMath::Max(1.f, Input.Current.MaximumOrganization);
    const float OrganizationRatio = FMath::Clamp(
        Input.Current.CurrentOrganization / MaximumOrganization, 0.f, 1.f);
    const float OrganizationRisk = 1.f - OrganizationRatio;
    const float OrderDistance = FVector::Dist2D(Input.Current.Location, Order.TargetLocation);
    const float OrderProgressPotential = 1.f - FMath::Clamp(OrderDistance / UtilityOrderProgressScale, 0.f, 1.f);
    const float ObservationRadius = FMath::Max(1.f, Input.Observation ? Input.Observation->ObservationRadius : 3500.f);
    const FM2LocalObservedMember* NearestThreat = Input.Observation && !Input.Observation->VisibleEnemies.IsEmpty()
        ? &Input.Observation->VisibleEnemies[0] : nullptr;
    const float ThreatDistance = NearestThreat ? NearestThreat->Distance : ObservationRadius;
    const float ThreatProximity = NearestThreat
        ? 1.f - FMath::Clamp(ThreatDistance / ObservationRadius, 0.f, 1.f) : 0.f;
    const float EquipmentRange = FMath::Max(1.f, Input.Current.Equipment.Range);
    const float GoalThreatDistance = NearestThreat
        ? FVector::Dist2D(Goal, NearestThreat->Location) : ObservationRadius;
    const bool bGoalInsideEquipmentRange = GoalThreatDistance <= EquipmentRange;
    int32 NearbyAllies = 0;
    if (Input.Observation)
    {
        for (const FM2LocalObservedMember& Ally : Input.Observation->Allies)
        {
            if (Ally.Distance <= UtilityNearbyAllyRadius)
            {
                ++NearbyAllies;
            }
        }
    }
    const float SupportRatio = Input.Observation && Input.Observation->Allies.Num() > 0
        ? static_cast<float>(NearbyAllies) / static_cast<float>(Input.Observation->Allies.Num()) : 0.f;

    float ActionBase = 0.f;
    // These raw features depend only on the action, never on the tactic.
    float PushPreferenceRaw = 0.f;
    float CoverPreferenceRaw = 0.f;
    float OrderFit = 0.f;
    float OrderProgress = 0.f;
    float ThreatPressure = 0.f;
    float HealthSafety = 0.f;
    float LocalSupport = 0.f;
    float EquipmentFit = 0.f;
    switch (Action)
    {
    case EM2LocalCandidateKind::Hold:
        ActionBase = 0.42f;
        PushPreferenceRaw = 0.f;
        CoverPreferenceRaw = 0.f;
        OrderFit = Order.Type == EM2BattalionOrderType::Attack ? -0.12f : 0.18f;
        OrderProgress = -OrderProgressPotential;
        ThreatPressure = NearestThreat ? -0.45f : 0.05f;
        HealthSafety = HealthRisk * 0.12f;
        LocalSupport = SupportRatio * 0.12f;
        EquipmentFit = 0.f;
        break;
    case EM2LocalCandidateKind::Advance:
        ActionBase = 0.54f;
        PushPreferenceRaw = 1.f;
        CoverPreferenceRaw = 0.f;
        OrderFit = Order.Type == EM2BattalionOrderType::Attack ? 0.20f : 0.05f;
        OrderProgress = OrderProgressPotential;
        ThreatPressure = NearestThreat ? 0.26f + ThreatProximity * 0.35f : 0.18f;
        HealthSafety = -HealthRisk * 0.65f;
        LocalSupport = SupportRatio * 0.85f;
        EquipmentFit = bGoalInsideEquipmentRange ? 0.55f : 0.18f;
        break;
    case EM2LocalCandidateKind::ApproachVisibleThreat:
        ActionBase = 0.58f;
        PushPreferenceRaw = 1.f;
        CoverPreferenceRaw = 0.f;
        OrderFit = Order.Type == EM2BattalionOrderType::Attack ? 0.16f : -0.10f;
        OrderProgress = OrderProgressPotential * 0.22f;
        ThreatPressure = NearestThreat ? ThreatProximity : 0.f;
        HealthSafety = -HealthRisk;
        LocalSupport = SupportRatio * 0.75f;
        EquipmentFit = bGoalInsideEquipmentRange ? 0.70f : 0.10f;
        break;
    case EM2LocalCandidateKind::SeekCover:
        ActionBase = 0.50f;
        PushPreferenceRaw = -1.f;
        CoverPreferenceRaw = 1.f;
        OrderFit = Order.Type == EM2BattalionOrderType::Attack ? -0.02f : 0.14f;
        if (Order.Type == EM2BattalionOrderType::Attack)
        {
            const float GoalDistance = FVector::Dist2D(Goal, Order.TargetLocation);
            const float ProgressDistance = OrderDistance - GoalDistance;
            const float CandidatePathCost = FMath::Max(Evaluation.EstimatedPathCost,
                FVector::Dist2D(Input.Current.Location, Goal));
            OrderProgress = FMath::Clamp(ProgressDistance / FMath::Max(1.f, CandidatePathCost), -1.f, 1.f);
        }
        ThreatPressure = NearestThreat
            ? 0.20f + FMath::Clamp(1.f - ThreatDistance / FMath::Max(EquipmentRange + 600.f, 1.f), 0.f, 1.f) * 0.65f
            : 0.f;
        HealthSafety = HealthRisk;
        LocalSupport = -SupportRatio * 0.12f;
        EquipmentFit = bGoalInsideEquipmentRange ? 0.45f : 0.f;
        break;
    case EM2LocalCandidateKind::PeekFromCover:
        ActionBase = 1.10f;
        PushPreferenceRaw = 0.f;
        CoverPreferenceRaw = 1.f;
        OrderFit = Order.Type == EM2BattalionOrderType::Attack ? 0.08f : 0.04f;
        OrderProgress = 0.f;
        ThreatPressure = NearestThreat ? 0.35f + ThreatProximity * 0.25f : 0.25f;
        HealthSafety = 0.f;
        LocalSupport = SupportRatio * 0.08f;
        EquipmentFit = 0.85f;
        break;
    case EM2LocalCandidateKind::Disengage:
        ActionBase = 0.18f;
        PushPreferenceRaw = -1.f;
        CoverPreferenceRaw = 0.f;
        OrderFit = Order.Type == EM2BattalionOrderType::Attack ? -0.22f : 0.08f;
        OrderProgress = -OrderProgressPotential * 0.55f;
        ThreatPressure = NearestThreat
            ? 0.15f + FMath::Clamp(1.f - ThreatDistance / FMath::Max(EquipmentRange + 600.f, 1.f), 0.f, 1.f) * 0.45f
            : 0.f;
        HealthSafety = HealthRisk * 1.35f;
        LocalSupport = -SupportRatio * 0.70f;
        EquipmentFit = bGoalInsideEquipmentRange ? -0.20f : 0.10f;
        break;
    default:
        break;
    }

    const float PathCost = Action == EM2LocalCandidateKind::Hold ? 0.f : Evaluation.EstimatedPathCost;
    const float PathCostRaw = -FMath::Clamp(PathCost / UtilityPathCostScale, 0.f, 1.f);
    const float NoiseRaw = DeterministicNoise(Input.StepSeed, Input.Current.MemberId, static_cast<int32>(OrdersChecksum),
        Action, Goal, CoverId);
    const bool bAggressive = Order.Tactic == EM2TacticalPreference::Aggressive;
    const float PushPreferenceWeight = bAggressive ? 0.24f : -0.08f;
    const float CoverPreferenceWeight = bAggressive ? 0.f :
        (Order.bUseFormationLanes ? 0.30f : 0.14f);
    const float TacticThreatWeight = bAggressive ? 0.82f : 1.18f;
    const float TacticSafetyWeight = bAggressive ? 0.78f : 1.28f;
    const float OrderProgressWeight = bAggressive ? 0.92f : 0.58f;
    const float SupportWeight = bAggressive ? 0.48f : 0.34f;

    auto AddComponent = [&Evaluation](const FString& Name, float Raw, float Weight, const FString& Rationale)
    {
        FM2TacticalScoreComponent Component;
        Component.Name = Name;
        Component.RawValue = Raw;
        Component.Weight = Weight;
        Component.Contribution = Raw * Weight;
        Component.Rationale = Rationale;
        Evaluation.Score += Component.Contribution;
        Evaluation.Components.Add(MoveTemp(Component));
    };

    AddComponent(TEXT("action"), ActionBase, 1.f,
        FString::Printf(TEXT("base=%s"), *ActionKindText(Action)));
    AddComponent(TEXT("push_preference"), PushPreferenceRaw, PushPreferenceWeight,
        FString::Printf(TEXT("%s preference weight"),
            bAggressive ? TEXT("aggressive") : TEXT("conservative")));
    AddComponent(TEXT("cover_preference"), CoverPreferenceRaw, CoverPreferenceWeight,
        FString::Printf(TEXT("%s preference weight"),
            bAggressive ? TEXT("aggressive") : TEXT("conservative")));
    AddComponent(TEXT("order"), OrderFit, 0.78f,
        Order.Type == EM2BattalionOrderType::Attack ? TEXT("attack order affinity") : TEXT("defend order affinity"));
    AddComponent(TEXT("progress"), OrderProgress, OrderProgressWeight,
        Action == EM2LocalCandidateKind::SeekCover
            ? FString::Printf(TEXT("target-distance=%.1f cover-progress-per-path=%.3f"),
                OrderDistance, OrderProgress)
            : FString::Printf(TEXT("target-distance=%.1f"), OrderDistance));
    AddComponent(TEXT("path"), PathCostRaw, 0.62f,
        FString::Printf(TEXT("estimated-path-cost=%.1f"), PathCost));
    AddComponent(TEXT("threat"), ThreatPressure, TacticThreatWeight,
        NearestThreat ? FString::Printf(TEXT("nearest-visible-distance=%.1f"), ThreatDistance) :
            TEXT("no-visible-threat"));
    AddComponent(TEXT("health"), HealthSafety, TacticSafetyWeight,
        FString::Printf(TEXT("health=%.1f/%.1f severity=%.3f"), Input.Current.CurrentHealth,
            Input.Current.MaximumHealth, HealthRisk));
    const float OrganizationSafety =
        Action == EM2LocalCandidateKind::Disengage ? OrganizationRisk * 1.25f :
        Action == EM2LocalCandidateKind::SeekCover ? OrganizationRisk * 0.90f :
        Action == EM2LocalCandidateKind::Hold ? OrganizationRisk * 0.20f : 0.f;
    AddComponent(TEXT("organization"), OrganizationSafety, TacticSafetyWeight,
        FString::Printf(TEXT("organization=%.1f/%.1f severity=%.3f"),
            Input.Current.CurrentOrganization, Input.Current.MaximumOrganization, OrganizationRisk));
    AddComponent(TEXT("support"), LocalSupport, SupportWeight,
        FString::Printf(TEXT("nearby-allies=%d/%d"), NearbyAllies,
            Input.Observation ? Input.Observation->Allies.Num() : 0));
    AddComponent(TEXT("equipment"), EquipmentFit, 0.48f,
        FString::Printf(TEXT("kind=%d range=%.1f goal-threat-distance=%.1f"),
            static_cast<int32>(Input.Current.Equipment.Kind), EquipmentRange, GoalThreatDistance));
    if (CoordinationSubsystem && CoordinationSubsystem->AreSharedSignalsEnabled())
    {
        const EM2CoordinationRole Role = CoordinationSubsystem->GetRole(Input.Current.MemberId);
        if (Role != EM2CoordinationRole::None)
        {
            float RoleFit = 0.f;
            if (Role == EM2CoordinationRole::Mover)
            {
                RoleFit = Action == EM2LocalCandidateKind::Advance || Action == EM2LocalCandidateKind::ApproachVisibleThreat ||
                    Action == EM2LocalCandidateKind::SeekCover ? 1.f : (Action == EM2LocalCandidateKind::Disengage ? -0.8f : -1.f);
            }
            else
            {
                RoleFit = Action == EM2LocalCandidateKind::PeekFromCover ||
                    Action == EM2LocalCandidateKind::Hold ? 1.f :
                    (Action == EM2LocalCandidateKind::SeekCover ? -0.45f : -1.f);
            }
            AddComponent(TEXT("team_role"), RoleFit, CoordinationSubsystem->GetConfiguration().RoleScoreWeight,
                FString::Printf(TEXT("role=%s local-shared-signal"), *UM2TeamCoordinationSubsystem::RoleText(Role)));
        }

        int32 LocallyReadMovingAllies = 0;
        int32 LocallyReadSupportingAllies = 0;
        if (Input.Observation)
        {
            for (const FM2LocalObservedMember& Ally : Input.Observation->Allies)
            {
                const FM2TeamCoordinationSignal* Signal = CoordinationSubsystem->FindLocalSignal(
                    Input.Current.MemberId, Ally.MemberId);
                if (!Signal)
                {
                    continue;
                }
                LocallyReadMovingAllies += Signal->Role == EM2CoordinationRole::Mover ? 1 : 0;
                LocallyReadSupportingAllies += Signal->Role == EM2CoordinationRole::FireSupport ? 1 : 0;
            }
        }

        if (Role == EM2CoordinationRole::FireSupport && LocallyReadMovingAllies > 0)
        {
            const float CoverSignalFit = Action == EM2LocalCandidateKind::PeekFromCover ||
                Action == EM2LocalCandidateKind::Hold ? 1.f :
                (Action == EM2LocalCandidateKind::SeekCover ? -0.25f : -0.75f);
            AddComponent(TEXT("ally_signal"), CoverSignalFit, 0.24f,
                FString::Printf(TEXT("locally-observed-movers=%d"), LocallyReadMovingAllies));
        }
        else if (Role == EM2CoordinationRole::Mover && LocallyReadSupportingAllies > 0)
        {
            const float PushSignalFit = Action == EM2LocalCandidateKind::Advance || Action == EM2LocalCandidateKind::ApproachVisibleThreat ||
                Action == EM2LocalCandidateKind::SeekCover ? 1.f : -0.5f;
            AddComponent(TEXT("ally_signal"), PushSignalFit, 0.24f,
                FString::Printf(TEXT("locally-observed-supporters=%d"), LocallyReadSupportingAllies));
        }

        if (Action == EM2LocalCandidateKind::SeekCover && CoverId.IsValid() && Input.Observation)
        {
            FGuid LeaseOwner;
            if (CoordinationSubsystem->HasActiveCoverLeaseFromLocalAlly(Input.Current.MemberId, CoverId,
                *Input.Observation, Input.StepIndex, LeaseOwner))
            {
                AddComponent(TEXT("cover_lease"), -1.f, CoordinationSubsystem->GetConfiguration().CoverLeaseScoreWeight,
                    FString::Printf(TEXT("reserved-by-local-ally=%s"), *LeaseOwner.ToString(EGuidFormats::Short)));
            }
        }
    }
    if (Input.PressureDirective)
    {
        float PressureBehaviorFit = 0.f;
        FString PressureRationale;
        switch (Input.PressureDirective->State)
        {
        case EM2PressureState::Disengaging:
            PressureBehaviorFit = Action == EM2LocalCandidateKind::SeekCover || Action == EM2LocalCandidateKind::Disengage
                ? 1.f : (Action == EM2LocalCandidateKind::Hold ? 0.35f : -1.f);
            PressureRationale = TEXT("pressure-disengaging-cover-retreat-priority");
            break;
        case EM2PressureState::Suppressed:
            PressureBehaviorFit = Action == EM2LocalCandidateKind::Hold || Action == EM2LocalCandidateKind::SeekCover
                ? 1.f : (Action == EM2LocalCandidateKind::Disengage ? 0.2f : -1.f);
            PressureRationale = TEXT("suppressed-hold-return-fire-no-push");
            break;
        case EM2PressureState::ConservativeHold:
            PressureBehaviorFit = Action == EM2LocalCandidateKind::Hold
                ? 1.f : (Action == EM2LocalCandidateKind::SeekCover ? 0.15f : -0.8f);
            PressureRationale = TEXT("conservative-hold-after-reorganization");
            break;
        case EM2PressureState::Reorganizing:
            PressureBehaviorFit = Action == EM2LocalCandidateKind::Hold ? 0.15f : 0.f;
            PressureRationale = TEXT("reorganizing-allows-normal-post-damage-utility");
            break;
        default:
            PressureRationale = TEXT("steady-normal-utility");
            break;
        }
        AddComponent(TEXT("pressure_behavior"), PressureBehaviorFit, 0.34f, PressureRationale);
    }
    AddComponent(TEXT("noise"), NoiseRaw, 0.025f, TEXT("deterministic seeded tie-break"));

    Evaluation.ScoreBreakdown = MakeScoreBreakdown(Evaluation.Components);
    return Evaluation;
}

void UM2TacticalDecisionSubsystem::AppendDecisionEvent(FM2TacticalDecisionEvent&& Event)
{
    DecisionChecksum = UtilityMix32(DecisionChecksum, static_cast<uint32>(Event.StepIndex));
    DecisionChecksum = UtilityMix32(DecisionChecksum, Event.StepSeed);
    DecisionChecksum = GuidMix(DecisionChecksum, Event.MemberId);
    DecisionChecksum = UtilityMix32(DecisionChecksum, static_cast<uint32>(Event.Action));
    DecisionChecksum = UtilityMix32(DecisionChecksum, QuantizeUtilityCoordinate(Event.GoalLocation.X));
    DecisionChecksum = UtilityMix32(DecisionChecksum, QuantizeUtilityCoordinate(Event.GoalLocation.Y));
    DecisionChecksum = UtilityMix32(DecisionChecksum, QuantizeUtilityCoordinate(Event.OrderTarget.X));
    DecisionChecksum = UtilityMix32(DecisionChecksum, QuantizeUtilityCoordinate(Event.OrderTarget.Y));
    DecisionChecksum = GuidMix(DecisionChecksum, Event.CoverId);
    DecisionChecksum = UtilityMix32(DecisionChecksum, static_cast<uint32>(Event.Tactic));
    DecisionChecksum = UtilityMix32(DecisionChecksum,
        static_cast<uint32>(FMath::RoundToInt(Event.Score * 10000.f)));
    DecisionChecksum = UtilityMix32(DecisionChecksum, Event.bChanged ? 1u : 0u);
    for (const TCHAR Character : Event.Detail)
    {
        DecisionChecksum = UtilityMix32(DecisionChecksum, static_cast<uint32>(Character));
    }
    if (DecisionEvents.Num() >= Configuration.DecisionRingCapacity)
    {
        DecisionEvents.RemoveAt(0, 1, EAllowShrinking::No);
    }
    DecisionEvents.Add(MoveTemp(Event));
}

FString UM2TacticalDecisionSubsystem::GetDecisionTranscript() const
{
    FString Result;
    for (const FM2TacticalDecisionEvent& Event : DecisionEvents)
    {
        Result += FString::Printf(
            TEXT("S%d|SEED=%08X|M=%s|TACTIC=%d|ORDER=%d|PREV=%s|ACTION=%s|COVER=%s|GOAL=(%.3f,%.3f,%.3f)|ORDER_TARGET=(%.3f,%.3f,%.3f)|CHANGED=%d|INVALID=%d|SCORE=%.4f|OTHER=%.4f|%s\n"),
            Event.StepIndex, Event.StepSeed, *Event.MemberId.ToString(EGuidFormats::Short),
            static_cast<int32>(Event.Tactic), static_cast<int32>(Event.OrderType),
            *ActionKindText(Event.PreviousAction), *ActionKindText(Event.Action),
            *Event.CoverId.ToString(EGuidFormats::Short), Event.GoalLocation.X, Event.GoalLocation.Y,
            Event.GoalLocation.Z, Event.OrderTarget.X, Event.OrderTarget.Y, Event.OrderTarget.Z,
            Event.bChanged ? 1 : 0, Event.bImmediateInvalidation ? 1 : 0,
            Event.Score, Event.BestOtherScore, *Event.Detail);
    }
    return Result;
}

uint32 UM2TacticalDecisionSubsystem::ComputeOrdersChecksum(const TConstArrayView<FM2BattalionOrder> InOrders)
{
    uint32 Hash = UtilityFnv32Offset;
    for (const FM2BattalionOrder& Order : InOrders)
    {
        Hash = GuidMix(Hash, Order.BattalionId);
        Hash = UtilityMix32(Hash, QuantizeUtilityCoordinate(Order.TargetLocation.X));
        Hash = UtilityMix32(Hash, QuantizeUtilityCoordinate(Order.TargetLocation.Y));
        Hash = UtilityMix32(Hash, QuantizeUtilityCoordinate(Order.TargetLocation.Z));
        Hash = UtilityMix32(Hash, static_cast<uint32>(Order.Type));
        Hash = UtilityMix32(Hash, static_cast<uint32>(Order.Tactic));
        Hash = UtilityMix32(Hash, Order.bUseFormationLanes ? 1u : 0u);
    }
    return Hash;
}

FString UM2TacticalDecisionSubsystem::ActionKindText(const EM2LocalCandidateKind Action)
{
    switch (Action)
    {
    case EM2LocalCandidateKind::Advance:
        return TEXT("Advance");
    case EM2LocalCandidateKind::ApproachVisibleThreat:
        return TEXT("ApproachVisibleThreat");
    case EM2LocalCandidateKind::SeekCover:
        return TEXT("SeekCover");
    case EM2LocalCandidateKind::PeekFromCover:
        return TEXT("PeekFromCover");
    case EM2LocalCandidateKind::Disengage:
        return TEXT("Disengage");
    case EM2LocalCandidateKind::Hold:
    default:
        return TEXT("Hold");
    }
}

#if WITH_DEV_AUTOMATION_TESTS
void UM2TacticalDecisionSubsystem::SetTestDecisionRingCapacity(const int32 Capacity)
{
    if (Capacity > 0)
    {
        Configuration.DecisionRingCapacity = Capacity;
        DecisionEvents.Reset();
    }
}

void UM2TacticalDecisionSubsystem::SetTestOrderPathOverride(const bool bReachable, const float PathCost)
{
    bTestOrderPathOverrideSet = true;
    bTestOrderPathReachable = bReachable;
    TestOrderPathCost = FMath::Max(0.f, PathCost);
}

void UM2TacticalDecisionSubsystem::ClearTestOrderPathOverride()
{
    bTestOrderPathOverrideSet = false;
    bTestOrderPathReachable = false;
    TestOrderPathCost = 0.f;
}

void UM2TacticalDecisionSubsystem::SortEvaluationsForTest(
    TArray<FM2TacticalActionEvaluation>& Evaluations)
{
    Evaluations.Sort([](const FM2TacticalActionEvaluation& Left, const FM2TacticalActionEvaluation& Right)
    {
        return UtilityEvaluationLess(Left, Right);
    });
}
#endif
