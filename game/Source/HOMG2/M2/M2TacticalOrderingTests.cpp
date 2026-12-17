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


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2TacticalOrderFormationSpacingTest,
    "HOMG2.M2.TacticalOrderFormationSpacing",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2TacticalOrderFormationSpacingTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create formation-spacing world"), Wrapper.CreateTestWorld(EWorldType::Game))) return false;
    UM2TacticalDecisionSubsystem* Utility = Wrapper.GetTestWorld()->GetSubsystem<UM2TacticalDecisionSubsystem>();
    if (!TestNotNull(TEXT("Tactical decision subsystem exists"), Utility)) return false;
    Utility->SetTestOrderPathOverride(true, 800.f);
    FM2TacticalConfiguration Configuration;
    Configuration.OrderFormationSpacingUU = 400.f;
    if (!TestTrue(TEXT("Configure formation spacing"), Utility->Configure(Configuration))) return false;

    const FGuid BattalionId = OrderingGuid(0xD3001002u);
    TArray<FUnitSimulationSnapshot> Samples;
    TMap<FGuid, FM2LocalUnitObservation> Observations;
    for (uint32 Index = 0; Index < 6; ++Index)
    {
        const FGuid MemberId = OrderingGuid(0xD3000100u + Index);
        const FUnitSimulationSnapshot Sample = MakeOrderingSample(MemberId, BattalionId,
            FVector(0.f, 0.f, 60.f));
        Samples.Add(Sample);
        Observations.Add(MemberId, MakeOrderingObservation(Sample));
    }
    FM2BattalionOrder FormationOrder = MakeOrderingOrder(BattalionId, FVector(2800.f, 0.f, 60.f),
        EM2TacticalPreference::Conservative);
    FormationOrder.bUseFormationLanes = true;
    Utility->SetBattalionOrders({FormationOrder});
    Utility->UpdateDecisions(1, 0xD3000003u, Samples, Observations);

    TArray<FVector> AdvanceGoals;
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        const FM2TacticalActionDecision* Decision = Utility->GetDecision(Sample.MemberId);
        if (!TestNotNull(TEXT("Member decision exists"), Decision)) return false;
        const FM2TacticalActionEvaluation* Advance = FindOrderingAdvance(Decision->Evaluations);
        if (!TestNotNull(TEXT("Order advance evaluation exists"), Advance)) return false;
        AdvanceGoals.Add(Advance->GoalLocation);
    }
    for (int32 LeftIndex = 0; LeftIndex < AdvanceGoals.Num(); ++LeftIndex)
    {
        TestTrue(TEXT("Every member has a stable separate two-column slot"),
            FVector::Dist2D(AdvanceGoals[LeftIndex], FVector(2800.f, 0.f, 60.f)) <= 450.f);
        for (int32 RightIndex = LeftIndex + 1; RightIndex < AdvanceGoals.Num(); ++RightIndex)
        {
            TestTrue(TEXT("Member slots maintain formation spacing"),
                FVector::Dist2D(AdvanceGoals[LeftIndex], AdvanceGoals[RightIndex]) >= 399.f);
        }
    }
    FVector FormationCenter = FVector::ZeroVector;
    for (const FVector& Goal : AdvanceGoals) FormationCenter += Goal;
    FormationCenter /= static_cast<double>(AdvanceGoals.Num());
    TestTrue(TEXT("Formation lanes remain centered around the order target"),
        FVector::Dist2D(FormationCenter, FVector(2800.f, 0.f, 60.f)) <= 1.f);

    TMap<FGuid, FM2LocalUnitObservation> ContactObservations;
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        FM2LocalUnitObservation Observation = MakeOrderingObservation(Sample);
        FM2LocalObservedMember VisibleEnemy;
        VisibleEnemy.MemberId = OrderingGuid(0xD3000200u);
        VisibleEnemy.Team = EUnitTeam::Opposition;
        VisibleEnemy.Location = FVector(1000.f, 0.f, 60.f);
        VisibleEnemy.Distance = 1000.f;
        Observation.VisibleEnemies.Add(VisibleEnemy);
        ContactObservations.Add(Sample.MemberId, MoveTemp(Observation));
    }
    Utility->ResetRun();
    Utility->UpdateDecisions(2, 0xD3000004u, Samples, ContactObservations);
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        const FM2TacticalActionDecision* Decision = Utility->GetDecision(Sample.MemberId);
        if (!TestNotNull(TEXT("Contact decision exists"), Decision)) return false;
        TestNull(TEXT("Members stop advancing inside standoff range"), FindOrderingAdvance(Decision->Evaluations));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2TacticalCoverPeekCycleTest,
    "HOMG2.M2.TacticalCoverPeekCycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2TacticalCoverPeekCycleTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create cover-peek world"), Wrapper.CreateTestWorld(EWorldType::Game))) return false;
    UM2TacticalDecisionSubsystem* Utility = Wrapper.GetTestWorld()->GetSubsystem<UM2TacticalDecisionSubsystem>();
    if (!TestNotNull(TEXT("Tactical decision subsystem exists"), Utility)) return false;
    Utility->SetTestOrderPathOverride(true, 300.f);
    TestTrue(TEXT("Configure cover-peek tactical utility"), Utility->Configure(FM2TacticalConfiguration{}));

    const FGuid BattalionId = OrderingGuid(0xD3001003u);
    const FGuid MemberId = OrderingGuid(0xD3000103u);
    const FGuid CoverId = OrderingGuid(0xD3000303u);
    FUnitSimulationSnapshot Sample = MakeOrderingSample(MemberId, BattalionId, FVector(0.f, 0.f, 60.f));
    TArray<FUnitSimulationSnapshot> Samples{Sample};
    FM2BattalionOrder Order = MakeOrderingOrder(BattalionId, FVector(2800.f, 0.f, 60.f),
        EM2TacticalPreference::Conservative);
    Order.bUseFormationLanes = true;
    Utility->SetBattalionOrders({Order});

    auto MakeContactObservation = [&](const FVector& Location, const bool bIncludePeek = true)
    {
        FM2LocalUnitObservation Observation = MakeOrderingObservation(Sample);
        Observation.ObserverLocation = Location;
        Observation.bHasExpectedThreatDirection = true;
        FM2LocalObservedMember Enemy;
        Enemy.MemberId = OrderingGuid(0xD3000203u);
        Enemy.Team = EUnitTeam::Opposition;
        Enemy.Location = FVector(1000.f, 0.f, 60.f);
        Enemy.Distance = FVector::Dist2D(Location, Enemy.Location);
        Observation.VisibleEnemies.Add(Enemy);
        FM2LocalCandidate Seek;
        Seek.Kind = EM2LocalCandidateKind::SeekCover;
        Seek.Location = FVector(0.f, 0.f, 60.f);
        Seek.CoverId = CoverId;
        Seek.bFeasible = true;
        Seek.bNavigationProjected = true;
        Seek.bCompletePath = true;
        Observation.Candidates.Add(Seek);
        if (bIncludePeek)
        {
            FM2LocalCandidate Peek;
            Peek.Kind = EM2LocalCandidateKind::PeekFromCover;
            Peek.Location = FVector(0.f, 200.f, 60.f);
            Peek.CoverId = CoverId;
            Peek.RelatedMemberId = Enemy.MemberId;
            Peek.bFeasible = true;
            Peek.bNavigationProjected = true;
            Peek.bCompletePath = true;
            Observation.Candidates.Add(Peek);
        }
        return Observation;
    };

    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(MemberId, MakeContactObservation(Sample.Location, false));
    Utility->UpdateDecisions(1, 0xD3000301u, Samples, Observations);
    const FM2TacticalActionDecision* First = Utility->GetDecision(MemberId);
    if (!TestNotNull(TEXT("First cover decision exists"), First)) return false;
    for (const FM2TacticalActionEvaluation& Evaluation : First->Evaluations)
    {
        AddInfo(FString::Printf(TEXT("action=%s feasible=%d score=%.3f goal=(%.1f,%.1f) cover=%s"),
            *UM2TacticalDecisionSubsystem::ActionKindText(Evaluation.Action), Evaluation.bFeasible ? 1 : 0,
            Evaluation.Score, Evaluation.GoalLocation.X, Evaluation.GoalLocation.Y,
            *Evaluation.CoverId.ToString(EGuidFormats::Short)));
    }
    TestEqual(TEXT("Unit first reaches and commits to the protected cover approach"),
        First->Action, EM2LocalCandidateKind::SeekCover);

    Observations.Reset();
    Observations.Add(MemberId, MakeContactObservation(Sample.Location));
    Utility->UpdateDecisions(2, 0xD3000302u, Samples, Observations);
    const FM2TacticalActionDecision* Second = Utility->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Firing peek decision exists"), Second)) return false;
    TestEqual(TEXT("Cover commitment allows one validated firing peek"),
        Second->Action, EM2LocalCandidateKind::PeekFromCover);

    Sample.Location = FVector(0.f, 200.f, 60.f);
    Samples[0] = Sample;
    Observations.Reset();
    Observations.Add(MemberId, MakeContactObservation(Sample.Location));
    Utility->UpdateDecisions(3, 0xD3000303u, Samples, Observations);
    const FM2TacticalActionDecision* Third = Utility->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Return decision exists"), Third)) return false;
    TestEqual(TEXT("One-step firing peek returns behind the same cover"),
        Third->Action, EM2LocalCandidateKind::SeekCover);
    TestEqual(TEXT("Return uses the leased cover"), Third->CoverId, CoverId);

    // A transiently different approach point for the same cover must not reverse the
    // route mid-step, and a one-step visibility/candidate gap must retain the commitment.
    Observations.Reset();
    FM2LocalUnitObservation Retargeted = MakeContactObservation(Sample.Location);
    for (FM2LocalCandidate& Candidate : Retargeted.Candidates)
    {
        if (Candidate.Kind == EM2LocalCandidateKind::SeekCover)
        {
            Candidate.Location = FVector(800.f, 0.f, 60.f);
        }
    }
    Observations.Add(MemberId, Retargeted);
    Utility->UpdateDecisions(4, 0xD3000304u, Samples, Observations);
    const FM2TacticalActionDecision* Fourth = Utility->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Committed cover decision survives retargeting"), Fourth)) return false;
    TestEqual(TEXT("Transient approach change keeps the committed cover action"),
        Fourth->Action, EM2LocalCandidateKind::SeekCover);
    TestTrue(TEXT("Transient approach change keeps the original committed goal"),
        FVector::DistSquared2D(Fourth->GoalLocation, FVector(0.f, 0.f, 60.f)) < FMath::Square(1.f));

    FM2LocalUnitObservation BriefGap = MakeOrderingObservation(Sample);
    BriefGap.ObserverLocation = Sample.Location;
    Observations.Reset();
    Observations.Add(MemberId, BriefGap);
    Utility->UpdateDecisions(5, 0xD3000305u, Samples, Observations);
    const FM2TacticalActionDecision* Fifth = Utility->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Committed cover survives a brief candidate gap"), Fifth)) return false;
    TestEqual(TEXT("Brief candidate gap does not switch a moving unit to Hold"),
        Fifth->Action, EM2LocalCandidateKind::SeekCover);
    TestEqual(TEXT("Brief candidate gap retains the committed cover id"), Fifth->CoverId, CoverId);

    // Vary the step priority. A teammate can acquire the slot before the member
    // whose perception lost it tries to retain its last approach.
    const FGuid OtherId = OrderingGuid(0xD3000104u);
    FUnitSimulationSnapshot Other = MakeOrderingSample(OtherId, BattalionId, FVector(-500.f, 0.f, 60.f));
    FM2LocalUnitObservation OtherContact = MakeContactObservation(Other.Location, false);
    OtherContact.ObserverId = OtherId;
    Samples.Add(Other);
    bool bOtherClaimed = false;
    for (uint32 Priority = 1; Priority <= 16; ++Priority)
    {
        Utility->ResetRun();
        Utility->SetBattalionOrders({Order});
        Observations.Reset();
        Observations.Add(MemberId, MakeContactObservation(Sample.Location, false));
        Utility->UpdateDecisions(1, 0xD3000301u, Samples, Observations);
        Observations.Add(MemberId, BriefGap);
        Observations.Add(OtherId, OtherContact);
        Utility->UpdateDecisions(2, Priority, Samples, Observations);
        const auto* Original = Utility->GetDecision(MemberId);
        const auto* Teammate = Utility->GetDecision(OtherId);
        if (!TestNotNull(TEXT("Original member has a decision"), Original) ||
            !TestNotNull(TEXT("Teammate has a decision"), Teammate)) return false;
        bOtherClaimed |= Teammate->CoverId == CoverId;
        if (!TestEqual(TEXT("A candidate gap cannot duplicate a teammate's cover claim"),
            int32(Original->CoverId == CoverId) + int32(Teammate->CoverId == CoverId), 1)) return false;
    }
    TestTrue(TEXT("The new claimant won at least one priority order"), bOtherClaimed);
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
