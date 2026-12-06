#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2TacticalDecision.h"
#include "Tests/AutomationCommon.h"

namespace
{
FGuid OrderingGuid(uint32 A)
{
    return FGuid(A, 0xD3002000u, 0xD3003000u, 0xD3004000u);
}

FUnitSimulationSnapshot MakeOrderingSample(const FGuid& MemberId, const FGuid& BattalionId,
    const FVector& Location)
{
    FUnitSimulationSnapshot Sample;
    Sample.MemberId = MemberId;
    Sample.BattalionId = BattalionId;
    Sample.Team = EUnitTeam::Vanguard;
    Sample.Location = Location;
    Sample.CurrentHealth = 60.f;
    Sample.MaximumHealth = 100.f;
    Sample.Equipment.Kind = EUnitEquipmentKind::DirectFire;
    Sample.Equipment.Damage = 32.f;
    Sample.Equipment.Range = 1400.f;
    return Sample;
}

FM2LocalUnitObservation MakeOrderingObservation(const FUnitSimulationSnapshot& Sample)
{
    FM2LocalUnitObservation Observation;
    Observation.StepIndex = 0;
    Observation.ObserverId = Sample.MemberId;
    Observation.BattalionId = Sample.BattalionId;
    Observation.Team = Sample.Team;
    Observation.ObserverLocation = Sample.Location;
    Observation.ObservationRadius = 3500.f;
    Observation.bSceneBacked = true;

    FM2LocalCandidate Hold;
    Hold.Kind = EM2LocalCandidateKind::Hold;
    Hold.Location = Sample.Location;
    Hold.bFeasible = true;
    Hold.bNavigationProjected = true;
    Hold.bCompletePath = true;
    Hold.Reason = TEXT("ordering-test:hold");
    Observation.Candidates.Add(Hold);
    return Observation;
}

FM2BattalionOrder MakeOrderingOrder(const FGuid& BattalionId, const FVector& Target,
    EM2TacticalPreference Tactic)
{
    FM2BattalionOrder Order;
    Order.BattalionId = BattalionId;
    Order.TargetLocation = Target;
    Order.Type = EM2BattalionOrderType::Attack;
    Order.Tactic = Tactic;
    return Order;
}

const FM2TacticalActionEvaluation* FindOrderingAdvance(
    const TArray<FM2TacticalActionEvaluation>& Evaluations)
{
    return Evaluations.FindByPredicate([](const FM2TacticalActionEvaluation& Evaluation)
    {
        return Evaluation.Action == EM2LocalCandidateKind::Advance;
    });
}

FM2TacticalActionEvaluation MakeNearEqualEvaluation(float X, float Y, float Z, float Score)
{
    FM2TacticalActionEvaluation Evaluation;
    Evaluation.Action = EM2LocalCandidateKind::SeekCover;
    Evaluation.GoalLocation = FVector(X, Y, Z);
    Evaluation.RelatedMemberId = OrderingGuid(0xD3000001u);
    Evaluation.CoverId = OrderingGuid(0xD3000002u);
    Evaluation.bFeasible = true;
    Evaluation.Score = Score;
    return Evaluation;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2TacticalOrderToleranceTest, "HOMG2.M2.TacticalOrderTolerance",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2TacticalOrderToleranceTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create order tolerance world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }
    UWorld* World = Wrapper.GetTestWorld();
    UM2TacticalDecisionSubsystem* Utility = World ? World->GetSubsystem<UM2TacticalDecisionSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("Order tolerance utility exists"), Utility))
    {
        return false;
    }
    Utility->SetTestOrderPathOverride(true, 500.f);

    const FGuid MemberId = OrderingGuid(0xD3000001u);
    const FGuid BattalionId = OrderingGuid(0xD3001001u);
    const FUnitSimulationSnapshot Sample = MakeOrderingSample(
        MemberId, BattalionId, FVector(0.f, 0.f, 60.f));
    TArray<FUnitSimulationSnapshot> Samples{Sample};
    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(MemberId, MakeOrderingObservation(Sample));

    const float Tolerances[] = {100.f, 125.f, 150.f};
    for (float Tolerance : Tolerances)
    {
        FM2TacticalConfiguration Configuration;
        Configuration.OrderArrivalTolerance = Tolerance;
        if (!TestTrue(FString::Printf(TEXT("Configure tolerance %.1f"), Tolerance),
            Utility->Configure(Configuration)))
        {
            return false;
        }

        const FVector AtBoundary(Tolerance, 0.f, 60.f);
        Utility->ResetRun();
        Utility->SetBattalionOrders({MakeOrderingOrder(
            BattalionId, AtBoundary, EM2TacticalPreference::Conservative)});
        Utility->UpdateDecisions(0, 0xD3000001u, Samples, Observations);
        const FM2TacticalActionDecision* BoundaryDecision = Utility->GetDecision(MemberId);
        if (!TestNotNull(FString::Printf(TEXT("Decision exists at %.1f"), Tolerance), BoundaryDecision))
        {
            return false;
        }
        TestNull(FString::Printf(TEXT("Advance omitted at %.1f boundary"), Tolerance),
            FindOrderingAdvance(BoundaryDecision->Evaluations));

        const FVector BeyondBoundary(Tolerance + 25.f, 0.f, 60.f);
        Utility->ResetRun();
        Utility->SetBattalionOrders({MakeOrderingOrder(
            BattalionId, BeyondBoundary, EM2TacticalPreference::Conservative)});
        Utility->UpdateDecisions(1, 0xD3000002u, Samples, Observations);
        const FM2TacticalActionDecision* BeyondDecision = Utility->GetDecision(MemberId);
        if (!TestNotNull(FString::Printf(TEXT("Decision exists beyond %.1f"), Tolerance), BeyondDecision))
        {
            return false;
        }
        const FM2TacticalActionEvaluation* Advance = FindOrderingAdvance(BeyondDecision->Evaluations);
        if (TestNotNull(FString::Printf(TEXT("Advance exists beyond %.1f"), Tolerance), Advance))
        {
            TestTrue(FString::Printf(TEXT("Advance feasible beyond %.1f"), Tolerance), Advance->bFeasible);
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2TacticalStrictSortTest, "HOMG2.M2.TacticalStrictSort",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2TacticalStrictSortTest::RunTest(const FString&)
{
    const TArray<float> InputScores = {0.500001f, 0.500002f, 0.500003f};
    const TArray<float> InputCoordinates = {0.f, 0.015f, 0.03f};
    const TArray<TArray<int32>> Permutations = {
        {0, 1, 2},
        {1, 0, 2},
        {0, 2, 1},
        {2, 0, 1},
        {1, 2, 0},
        {2, 1, 0}
    };

    TArray<FM2TacticalActionEvaluation> Expected;
    for (int32 Index = 0; Index < 3; ++Index)
    {
        Expected.Add(MakeNearEqualEvaluation(InputCoordinates[Index], 0.f, 0.f, InputScores[Index]));
    }
    UM2TacticalDecisionSubsystem::SortEvaluationsForTest(Expected);

    for (int32 PermutationIndex = 0; PermutationIndex < Permutations.Num(); ++PermutationIndex)
    {
        TArray<FM2TacticalActionEvaluation> Shuffled;
        for (const int32 SourceIndex : Permutations[PermutationIndex])
        {
            Shuffled.Add(MakeNearEqualEvaluation(
                InputCoordinates[SourceIndex], 0.f, 0.f, InputScores[SourceIndex]));
        }
        UM2TacticalDecisionSubsystem::SortEvaluationsForTest(Shuffled);
        TestEqual(FString::Printf(TEXT("Permutation %d retains candidate count"), PermutationIndex),
            Shuffled.Num(), Expected.Num());
        for (int32 Index = 0; Index < FMath::Min(Shuffled.Num(), Expected.Num()); ++Index)
        {
            TestTrue(FString::Printf(TEXT("Permutation %d coordinate order is stable at %d"),
                PermutationIndex, Index),
                Shuffled[Index].GoalLocation.X == Expected[Index].GoalLocation.X);
            TestTrue(FString::Printf(TEXT("Permutation %d action order is stable at %d"),
                PermutationIndex, Index), Shuffled[Index].Action == Expected[Index].Action);
            TestTrue(FString::Printf(TEXT("Permutation %d cover order is stable at %d"),
                PermutationIndex, Index), Shuffled[Index].CoverId == Expected[Index].CoverId);
        }
    }

    if (TestEqual(TEXT("Strict sort retains all near-equal candidates"), Expected.Num(), 3))
    {
        TestTrue(TEXT("Near-equal score bucket falls back to exact score first"), FMath::IsNearlyEqual(
            static_cast<float>(Expected[0].GoalLocation.X), 0.03f));
        TestTrue(TEXT("Near-equal score bucket exact fallback remains deterministic"), FMath::IsNearlyEqual(
            static_cast<float>(Expected[1].GoalLocation.X), 0.015f));
        TestTrue(TEXT("Near-equal score bucket exact fallback orders lower score last"), FMath::IsNearlyEqual(
            static_cast<float>(Expected[2].GoalLocation.X), 0.f));
    }

    TArray<FM2TacticalActionEvaluation> CoordinateChain;
    CoordinateChain.Add(MakeNearEqualEvaluation(0.03f, 0.f, 0.f, 0.5f));
    CoordinateChain.Add(MakeNearEqualEvaluation(0.f, 0.f, 0.f, 0.5f));
    CoordinateChain.Add(MakeNearEqualEvaluation(0.015f, 0.f, 0.f, 0.5f));
    UM2TacticalDecisionSubsystem::SortEvaluationsForTest(CoordinateChain);
    TestTrue(TEXT("Coordinate chain orders increasing X"), CoordinateChain[0].GoalLocation.X <
        CoordinateChain[1].GoalLocation.X && CoordinateChain[1].GoalLocation.X < CoordinateChain[2].GoalLocation.X);

    TArray<FM2TacticalActionEvaluation> ZBucketChain;
    ZBucketChain.Add(MakeNearEqualEvaluation(0.f, 0.f, 0.0003f, 0.5f));
    ZBucketChain.Add(MakeNearEqualEvaluation(0.f, 0.f, 0.0001f, 0.5f));
    ZBucketChain.Add(MakeNearEqualEvaluation(0.f, 0.f, 0.0002f, 0.5f));
    UM2TacticalDecisionSubsystem::SortEvaluationsForTest(ZBucketChain);
    TestTrue(TEXT("Equal XY quantization falling back to exact Z order"),
        ZBucketChain[0].GoalLocation.Z < ZBucketChain[1].GoalLocation.Z &&
        ZBucketChain[1].GoalLocation.Z < ZBucketChain[2].GoalLocation.Z);
    return true;
}

#endif