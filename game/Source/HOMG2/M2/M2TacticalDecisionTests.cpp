#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2TacticalDecision.h"
#include "M2/M2SquadSafety.h"
#include "M2/M2TeamCoordination.h"
#include "Tests/AutomationCommon.h"

namespace
{
constexpr uint32 UtilityTestMemberA = 0xC2000001u;
constexpr uint32 UtilityTestMemberB = 0xC2000002u;
constexpr uint32 UtilityTestBattalion = 0xC2001001u;

FGuid TestGuid(uint32 A)
{
    return FGuid(A, 0xC2002000u, 0xC2003000u, 0xC2004000u);
}

FUnitSimulationSnapshot MakeUtilitySample(const FGuid& MemberId, const FGuid& BattalionId,
    EUnitTeam Team, const FVector& Location, float CurrentHealth = 100.f,
    float CurrentOrganization = 100.f)
{
    FUnitSimulationSnapshot Sample;
    Sample.MemberId = MemberId;
    Sample.BattalionId = BattalionId;
    Sample.Team = Team;
    Sample.Location = Location;
    Sample.CurrentHealth = CurrentHealth;
    Sample.MaximumHealth = 100.f;
    Sample.CurrentOrganization = CurrentOrganization;
    Sample.MaximumOrganization = 100.f;
    Sample.Equipment.Kind = EUnitEquipmentKind::DirectFire;
    Sample.Equipment.Damage = 32.f;
    Sample.Equipment.Range = 1400.f;
    Sample.Equipment.Radius = 0.f;
    return Sample;
}

FM2LocalCandidate MakeCandidate(EM2LocalCandidateKind Kind, const FVector& Location, float PathCost,
    const FGuid& CoverId = FGuid(), const FGuid& RelatedMemberId = FGuid(), bool bFeasible = true)
{
    FM2LocalCandidate Candidate;
    Candidate.Kind = Kind;
    Candidate.Location = Location;
    Candidate.CoverId = CoverId;
    Candidate.RelatedMemberId = RelatedMemberId;
    Candidate.PathCost = PathCost;
    Candidate.bFeasible = bFeasible;
    Candidate.bNavigationProjected = bFeasible;
    Candidate.bCompletePath = bFeasible;
    Candidate.Reason = FString::Printf(TEXT("test:%s"), *UM2TacticalDecisionSubsystem::ActionKindText(Kind));
    Candidate.CoverageDiagnostic = FString::Printf(TEXT("test:path=%.1f"), PathCost);
    return Candidate;
}

FM2LocalUnitObservation MakeUtilityObservation(const FUnitSimulationSnapshot& Sample, const FGuid& CoverA,
    const FGuid& CoverB, bool bIncludeCoverA, bool bIncludeCoverB, float CoverAPath = 900.f,
    float CoverBPath = 850.f)
{
    FM2LocalUnitObservation Observation;
    Observation.StepIndex = 0;
    Observation.ObserverId = Sample.MemberId;
    Observation.BattalionId = Sample.BattalionId;
    Observation.Team = Sample.Team;
    Observation.ObserverLocation = Sample.Location;
    Observation.ObservationRadius = 3500.f;
    Observation.bSceneBacked = true;

    FM2LocalObservedMember Enemy;
    Enemy.MemberId = TestGuid(UtilityTestMemberB);
    Enemy.BattalionId = TestGuid(0xC2001002u);
    Enemy.Team = Sample.Team == EUnitTeam::Vanguard ? EUnitTeam::Opposition : EUnitTeam::Vanguard;
    Enemy.Location = Sample.Location + FVector(1200.f, 300.f, 0.f);
    Enemy.Distance = FVector::Dist2D(Sample.Location, Enemy.Location);
    Observation.VisibleEnemies.Add(Enemy);

    FM2LocalObservedMember Ally;
    Ally.MemberId = TestGuid(0xC2000003u);
    Ally.BattalionId = Sample.BattalionId;
    Ally.Team = Sample.Team;
    Ally.Location = Sample.Location + FVector(350.f, 100.f, 0.f);
    Ally.Distance = FVector::Dist2D(Sample.Location, Ally.Location);
    Observation.Allies.Add(Ally);

    Observation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::Hold, Sample.Location, 0.f));
    Observation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::Advance,
        Sample.Location + FVector(650.f, 0.f, 0.f), 650.f, FGuid(), Enemy.MemberId));
    Observation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::ApproachVisibleThreat,
        Enemy.Location, 1235.f, FGuid(), Enemy.MemberId));
    if (bIncludeCoverA)
    {
        Observation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::SeekCover,
            Sample.Location + FVector(500.f, -350.f, 0.f), CoverAPath, CoverA, Enemy.MemberId));
    }
    if (bIncludeCoverB)
    {
        Observation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::SeekCover,
            Sample.Location + FVector(700.f, -250.f, 0.f), CoverBPath, CoverB, Enemy.MemberId));
    }
    Observation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::Disengage,
        Sample.Location + FVector(-600.f, 200.f, 0.f), 632.f, FGuid(), Enemy.MemberId));
    return Observation;
}

const FM2TacticalActionEvaluation* FindEvaluation(const FM2TacticalActionDecision& Decision,
    EM2LocalCandidateKind Action, const FGuid& CoverId = FGuid())
{
    return Decision.Evaluations.FindByPredicate([Action, &CoverId](const FM2TacticalActionEvaluation& Evaluation)
    {
        return Evaluation.Action == Action && (!CoverId.IsValid() || Evaluation.CoverId == CoverId);
    });
}

const FM2TacticalActionEvaluation* FindRejectedEvaluation(const FM2TacticalActionDecision& Decision,
    EM2LocalCandidateKind Action, const FGuid& CoverId = FGuid())
{
    return Decision.RejectedEvaluations.FindByPredicate(
        [Action, &CoverId](const FM2TacticalActionEvaluation& Evaluation)
        {
            return Evaluation.Action == Action && (!CoverId.IsValid() || Evaluation.CoverId == CoverId);
        });
}

const FM2TacticalScoreComponent* FindComponent(const FM2TacticalActionEvaluation& Evaluation, const FString& Name)
{
    return Evaluation.Components.FindByPredicate([&Name](const FM2TacticalScoreComponent& Component)
    {
        return Component.Name == Name;
    });
}

bool IsPushAction(EM2LocalCandidateKind Action)
{
    return Action == EM2LocalCandidateKind::Advance || Action == EM2LocalCandidateKind::ApproachVisibleThreat;
}

FM2BattalionOrder MakeOrder(const FGuid& BattalionId, const FVector& Target,
    EM2TacticalPreference Tactic, EM2BattalionOrderType Type = EM2BattalionOrderType::Attack)
{
    FM2BattalionOrder Order;
    Order.BattalionId = BattalionId;
    Order.TargetLocation = Target;
    Order.Tactic = Tactic;
    Order.Type = Type;
    return Order;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2TacticalUtilityScoringTest, "HOMG2.M2.TacticalUtilityScoring",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2TacticalUtilityScoringTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create utility scoring world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }
    UM2TacticalDecisionSubsystem* Utility =
        Wrapper.GetTestWorld()->GetSubsystem<UM2TacticalDecisionSubsystem>();
    FM2TacticalConfiguration ScoringConfiguration;
    ScoringConfiguration.SquadCohesionRadiusUU = 1000.f;
    if (!TestNotNull(TEXT("Tactical utility subsystem exists"), Utility) ||
        !TestTrue(TEXT("Configure utility"), Utility->Configure(ScoringConfiguration)))
    {
        return false;
    }
    Utility->SetTestOrderPathOverride(true, 2800.f);

    const FGuid MemberId = TestGuid(UtilityTestMemberA);
    const FGuid BattalionId = TestGuid(UtilityTestBattalion);
    const FGuid CoverA = TestGuid(0xC2005001u);
    const FGuid CoverB = TestGuid(0xC2005002u);
    const FUnitSimulationSnapshot Sample = MakeUtilitySample(
        MemberId, BattalionId, EUnitTeam::Vanguard, FVector(0.f, 0.f, 60.f), 60.f);
    TArray<FUnitSimulationSnapshot> Samples{Sample};
    const FM2LocalUnitObservation Observation = MakeUtilityObservation(Sample, CoverA, CoverB, true, true);
    FM2LocalUnitObservation NoContactObservation = Observation;
    NoContactObservation.VisibleEnemies.Reset();
    NoContactObservation.bHasLocalOccludedThreat = false;

    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(MemberId, NoContactObservation);
    const FVector OrderTarget(1800.f, 0.f, 60.f);

    Utility->ResetRun();
    if (!TestTrue(TEXT("Set aggressive order"),
        Utility->SetBattalionOrders({MakeOrder(BattalionId, OrderTarget, EM2TacticalPreference::Aggressive)})))
    {
        return false;
    }
    Utility->UpdateDecisions(0, 0xC2000001u, Samples, Observations);
    const FM2TacticalActionDecision* Aggressive = Utility->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Aggressive decision exists"), Aggressive))
    {
        return false;
    }
    TestTrue(TEXT("Aggressive selects a push-biased action"), IsPushAction(Aggressive->Action));
    TestEqual(TEXT("Aggressive decision retains command target"), Aggressive->OrderTarget, OrderTarget);
    TestTrue(TEXT("Aggressive decision has an explainable score breakdown"),
        Aggressive->ScoreBreakdown.Contains(TEXT("action=")) &&
        Aggressive->ScoreBreakdown.Contains(TEXT("push_preference=")) &&
        Aggressive->ScoreBreakdown.Contains(TEXT("cover_preference=")) &&
        Aggressive->ScoreBreakdown.Contains(TEXT("progress=")) &&
        Aggressive->ScoreBreakdown.Contains(TEXT("path=")) &&
        Aggressive->ScoreBreakdown.Contains(TEXT("threat=")) &&
        Aggressive->ScoreBreakdown.Contains(TEXT("health=")));
    TestTrue(TEXT("All cover candidates remain evaluated"), Aggressive->Evaluations.ContainsByPredicate(
        [&CoverB](const FM2TacticalActionEvaluation& Evaluation)
        {
            return Evaluation.Action == EM2LocalCandidateKind::SeekCover && Evaluation.CoverId == CoverB;
        }));

    const FM2TacticalActionEvaluation* AggressiveAdvance =
        FindEvaluation(*Aggressive, EM2LocalCandidateKind::Advance);
    const FM2TacticalActionEvaluation* AggressiveCover =
        FindEvaluation(*Aggressive, EM2LocalCandidateKind::SeekCover, CoverA);
    TestNotNull(TEXT("Aggressive Advance is evaluated"), AggressiveAdvance);
    TestNotNull(TEXT("Aggressive Cover is evaluated"), AggressiveCover);
    if (AggressiveAdvance)
    {
        TestEqual(TEXT("Command Advance uses command-target path cost, not local C1 cost"),
            AggressiveAdvance->EstimatedPathCost, 2800.f);
        TestTrue(TEXT("Command Advance carries independent target reachability diagnostic"),
            AggressiveAdvance->CandidateReason.Contains(TEXT("command-path")));
    }
    FM2TacticalScoreComponent AggressiveAdvancePush;
    FM2TacticalScoreComponent AggressiveCoverPush;
    FM2TacticalScoreComponent AggressiveCoverAffinity;
    bool bHasAggressiveAdvancePush = false;
    bool bHasAggressiveCoverPush = false;
    bool bHasAggressiveCoverAffinity = false;
    if (AggressiveAdvance)
    {
        const FM2TacticalScoreComponent* AdvancePushComponent = FindComponent(*AggressiveAdvance, TEXT("push_preference"));
        TestNotNull(TEXT("Aggressive Advance push-preference component exists"), AdvancePushComponent);
        if (AdvancePushComponent)
        {
            AggressiveAdvancePush = *AdvancePushComponent;
            bHasAggressiveAdvancePush = true;
        }
        for (const FM2TacticalScoreComponent& Component : AggressiveAdvance->Components)
        {
            TestTrue(FString::Printf(TEXT("%s component is raw*weight"), *Component.Name),
                FMath::IsNearlyEqual(Component.Contribution, Component.RawValue * Component.Weight, 0.0001f));
        }
    }
    if (AggressiveCover)
    {
        const FM2TacticalScoreComponent* Push = FindComponent(*AggressiveCover, TEXT("push_preference"));
        const FM2TacticalScoreComponent* Affinity = FindComponent(*AggressiveCover, TEXT("cover_preference"));
        TestNotNull(TEXT("Aggressive SeekCover push-preference component exists"), Push);
        TestNotNull(TEXT("Aggressive SeekCover cover-affinity component exists"), Affinity);
        if (Push)
        {
            AggressiveCoverPush = *Push;
            bHasAggressiveCoverPush = true;
        }
        if (Affinity)
        {
            AggressiveCoverAffinity = *Affinity;
            bHasAggressiveCoverAffinity = true;
        }
    }

    Utility->ResetRun();
    Observations.Add(MemberId, Observation);
    if (!TestTrue(TEXT("Set conservative order"),
        Utility->SetBattalionOrders({MakeOrder(BattalionId, OrderTarget, EM2TacticalPreference::Conservative)})))
    {
        return false;
    }
    Utility->UpdateDecisions(0, 0xC2000001u, Samples, Observations);
    const FM2TacticalActionDecision* Conservative = Utility->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Conservative decision exists"), Conservative))
    {
        return false;
    }
    TestEqual(TEXT("Conservative selects a feasible cover under pressure"), Conservative->Action,
        EM2LocalCandidateKind::SeekCover);
    TestTrue(TEXT("Conservative cover belongs to a local feasible candidate"),
        Conservative->CoverId == CoverA || Conservative->CoverId == CoverB);
    TestEqual(TEXT("Conservative advances to the cover that makes more order progress"),
        Conservative->CoverId, CoverB);
    const FM2TacticalActionEvaluation* ConservativeAdvance =
        FindEvaluation(*Conservative, EM2LocalCandidateKind::Advance);
    const FM2TacticalActionEvaluation* ConservativeCover =
        FindEvaluation(*Conservative, EM2LocalCandidateKind::SeekCover, CoverA);
    const FM2TacticalActionEvaluation* ConservativeForwardCover =
        FindEvaluation(*Conservative, EM2LocalCandidateKind::SeekCover, CoverB);
    const FM2TacticalScoreComponent* ConservativeAdvancePush = nullptr;
    const FM2TacticalScoreComponent* ConservativeCoverPush = nullptr;
    const FM2TacticalScoreComponent* ConservativeCoverAffinity = nullptr;
    if (TestNotNull(TEXT("Conservative Advance is evaluated"), ConservativeAdvance))
    {
        ConservativeAdvancePush = FindComponent(*ConservativeAdvance, TEXT("push_preference"));
        TestNotNull(TEXT("Conservative Advance push-preference component exists"), ConservativeAdvancePush);
    }
    if (TestNotNull(TEXT("Conservative Cover is evaluated"), ConservativeCover))
    {
        ConservativeCoverPush = FindComponent(*ConservativeCover, TEXT("push_preference"));
        ConservativeCoverAffinity = FindComponent(*ConservativeCover, TEXT("cover_preference"));
        TestNotNull(TEXT("Conservative SeekCover push-preference component exists"), ConservativeCoverPush);
        TestNotNull(TEXT("Conservative SeekCover cover-affinity component exists"), ConservativeCoverAffinity);
    }
    if (TestNotNull(TEXT("Forward cover is evaluated"), ConservativeForwardCover) && ConservativeCover)
    {
        const FM2TacticalScoreComponent* NearCoverProgress =
            FindComponent(*ConservativeCover, TEXT("progress"));
        const FM2TacticalScoreComponent* ForwardCoverProgress =
            FindComponent(*ConservativeForwardCover, TEXT("progress"));
        TestNotNull(TEXT("Near cover records order-progress score"), NearCoverProgress);
        TestNotNull(TEXT("Forward cover records order-progress score"), ForwardCoverProgress);
        if (NearCoverProgress && ForwardCoverProgress)
        {
            TestTrue(TEXT("Cover progress favors the route closer to the battalion objective"),
                ForwardCoverProgress->RawValue > NearCoverProgress->RawValue);
            TestTrue(TEXT("Forward progress offsets the small extra travel cost"),
                ConservativeForwardCover->Score > ConservativeCover->Score);
        }
    }

    if (bHasAggressiveAdvancePush && ConservativeAdvancePush)
    {
        TestEqual(TEXT("Advance push raw feature is tactic-independent"), AggressiveAdvancePush.RawValue, 1.f);
        TestEqual(TEXT("Advance push raw feature remains identical for Conservative"), ConservativeAdvancePush->RawValue, 1.f);
        TestTrue(TEXT("Tactic changes Advance push weight"), !FMath::IsNearlyEqual(
            AggressiveAdvancePush.Weight, ConservativeAdvancePush->Weight, 0.0001f));
        TestTrue(TEXT("Tactic changes Advance push contribution"), !FMath::IsNearlyEqual(
            AggressiveAdvancePush.Contribution, ConservativeAdvancePush->Contribution, 0.0001f));
    }
    if (bHasAggressiveCoverPush && ConservativeCoverPush)
    {
        TestEqual(TEXT("SeekCover push raw feature is tactic-independent"), AggressiveCoverPush.RawValue, -1.f);
        TestEqual(TEXT("SeekCover push raw feature remains identical for Conservative"), ConservativeCoverPush->RawValue, -1.f);
        TestTrue(TEXT("Tactic changes SeekCover push weight"), !FMath::IsNearlyEqual(
            AggressiveCoverPush.Weight, ConservativeCoverPush->Weight, 0.0001f));
        TestTrue(TEXT("Tactic changes SeekCover push contribution"), !FMath::IsNearlyEqual(
            AggressiveCoverPush.Contribution, ConservativeCoverPush->Contribution, 0.0001f));
    }
    if (bHasAggressiveCoverAffinity && ConservativeCoverAffinity)
    {
        TestEqual(TEXT("SeekCover affinity raw feature is tactic-independent"), AggressiveCoverAffinity.RawValue, 1.f);
        TestEqual(TEXT("SeekCover affinity remains identical for Conservative"), ConservativeCoverAffinity->RawValue, 1.f);
        TestTrue(TEXT("Tactic changes cover-affinity weight"), !FMath::IsNearlyEqual(
            AggressiveCoverAffinity.Weight, ConservativeCoverAffinity->Weight, 0.0001f));
        TestTrue(TEXT("Tactic changes cover-affinity contribution"), !FMath::IsNearlyEqual(
            AggressiveCoverAffinity.Contribution, ConservativeCoverAffinity->Contribution, 0.0001f));
    }

    Utility->SetTestOrderPathOverride(false, 2800.f);
    Utility->ResetRun();
    Utility->UpdateDecisions(0, 0xC2000001u, Samples, Observations);
    const FM2TacticalActionDecision* Unreachable = Utility->GetDecision(MemberId);
    if (TestNotNull(TEXT("Decision exists with unreachable command target"), Unreachable))
    {
        const FM2TacticalActionEvaluation* UnreachableAdvance =
            FindRejectedEvaluation(*Unreachable, EM2LocalCandidateKind::Advance);
        if (TestNotNull(TEXT("Unreachable command Advance remains in rejected diagnostics"), UnreachableAdvance))
        {
            TestFalse(TEXT("Local C1 feasibility does not make command target reachable"),
                UnreachableAdvance->bFeasible);
            TestTrue(TEXT("Unreachable command target is diagnosed"),
                UnreachableAdvance->CandidateReason.Contains(TEXT("unreachable")));
        }
        TestTrue(TEXT("Infeasible Advance does not block a feasible candidate"),
            Unreachable->Evaluations.Num() > 0);
        TestEqual(TEXT("Conservative selects feasible SeekCover despite unreachable Advance"),
            Unreachable->Action, EM2LocalCandidateKind::SeekCover);
        TestFalse(TEXT("Unreachable command target is not selected as push"),
            IsPushAction(Unreachable->Action));
        TestFalse(TEXT("Ranked choice list contains only feasible evaluations"),
            Unreachable->Evaluations.ContainsByPredicate([](const FM2TacticalActionEvaluation& Evaluation)
            {
                return !Evaluation.bFeasible;
            }));
    }

    Utility->SetTestOrderPathOverride(true, 2800.f);
    Utility->ResetRun();
    Utility->UpdateDecisions(0, 0xC2000001u, Samples, Observations);
    const uint32 FirstChecksum = Utility->GetDecisionChecksum();
    const FString FirstTranscript = Utility->GetDecisionTranscript();
    Utility->ResetRun();
    Utility->SetBattalionOrders({MakeOrder(BattalionId, OrderTarget, EM2TacticalPreference::Conservative)});
    Utility->UpdateDecisions(0, 0xC2000001u, Samples, Observations);
    TestEqual(TEXT("Repeated utility replay checksum is deterministic"), Utility->GetDecisionChecksum(), FirstChecksum);
    TestEqual(TEXT("Repeated utility replay transcript is deterministic"), Utility->GetDecisionTranscript(), FirstTranscript);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2TacticalFireSupportPeekTest,
    "HOMG2.M2.TacticalFireSupportPrefersPeek",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2TacticalFireSupportPeekTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create fire-support scoring world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }

    UM2TacticalDecisionSubsystem* Tactical =
        Wrapper.GetTestWorld()->GetSubsystem<UM2TacticalDecisionSubsystem>();
    UM2TeamCoordinationSubsystem* Coordination =
        Wrapper.GetTestWorld()->GetSubsystem<UM2TeamCoordinationSubsystem>();
    if (!TestNotNull(TEXT("Tactical subsystem exists"), Tactical) ||
        !TestNotNull(TEXT("Coordination subsystem exists"), Coordination) ||
        !TestTrue(TEXT("Configure tactical subsystem"), Tactical->Configure(FM2TacticalConfiguration{})) ||
        !TestTrue(TEXT("Configure coordination subsystem"),
            Coordination->Configure(FM2TeamCoordinationConfiguration{})))
    {
        return false;
    }

    const FGuid BattalionId = TestGuid(UtilityTestBattalion);
    const FGuid MemberA = TestGuid(UtilityTestMemberA);
    const FGuid MemberB = TestGuid(0xC2000003u);
    const FGuid CoverId = TestGuid(0xC2005001u);
    const FVector LocationA(0.f, 0.f, 60.f);
    const FVector LocationB(350.f, 100.f, 60.f);
    const FUnitSimulationSnapshot SampleA = MakeUtilitySample(
        MemberA, BattalionId, EUnitTeam::Vanguard, LocationA);
    const FUnitSimulationSnapshot SampleB = MakeUtilitySample(
        MemberB, BattalionId, EUnitTeam::Vanguard, LocationB);
    TArray<FUnitSimulationSnapshot> Samples{SampleA, SampleB};

    FM2LocalUnitObservation ObservationA = MakeUtilityObservation(SampleA, CoverId, FGuid(), true, false);
    // Score an available peek first. The shared-slot case is checked separately below.
    const FGuid OtherCoverId = TestGuid(0xC2005002u);
    FM2LocalUnitObservation ObservationB = MakeUtilityObservation(SampleB, OtherCoverId, FGuid(), true, false);
    // C1 offers a peek only after reaching the protected approach.
    ObservationA.AtProtectedApproachCount = 1;
    for (FM2LocalCandidate& Candidate : ObservationA.Candidates)
    {
        if (Candidate.Kind == EM2LocalCandidateKind::SeekCover)
        {
            Candidate.Location = LocationA;
            Candidate.PathCost = 0.f;
        }
    }
    ObservationB.Allies.Reset();
    FM2LocalObservedMember AllyA;
    AllyA.MemberId = MemberA;
    AllyA.BattalionId = BattalionId;
    AllyA.Team = EUnitTeam::Vanguard;
    AllyA.Location = LocationA;
    AllyA.Distance = FVector::Dist2D(LocationA, LocationB);
    ObservationB.Allies.Add(AllyA);
    ObservationA.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::PeekFromCover,
        LocationA + FVector(100.f, 250.f, 0.f), 270.f, CoverId, TestGuid(UtilityTestMemberB)));
    ObservationB.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::PeekFromCover,
        LocationB + FVector(100.f, 250.f, 0.f), 270.f, OtherCoverId, TestGuid(UtilityTestMemberB)));

    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(MemberA, ObservationA);
    Observations.Add(MemberB, ObservationB);
    Tactical->SetCoordinationSubsystem(Coordination);
    Tactical->SetBattalionOrders({MakeOrder(BattalionId, FVector(1800.f, 0.f, 60.f),
        EM2TacticalPreference::Conservative)});
    Coordination->SetTestSharedSignalsEnabled(true);

    uint32 RoleSeed = 0;
    for (; RoleSeed < 32; ++RoleSeed)
    {
        Coordination->ResetRun();
        Coordination->SetTestSharedSignalsEnabled(true);
        Coordination->UpdateCoordination(0, 0xF1A00000u + RoleSeed,
            Samples, Observations, Tactical, nullptr);
        if (Coordination->GetRole(MemberA) == EM2CoordinationRole::FireSupport)
        {
            break;
        }
    }
    if (!TestTrue(TEXT("Fixture assigns a fire-support role"), RoleSeed < 32))
    {
        return false;
    }

    Tactical->UpdateDecisions(0, 0xF1A0C0DEu, Samples, Observations);
    const FM2TacticalActionDecision* Decision = Tactical->GetDecision(MemberA);
    if (!TestNotNull(TEXT("Fire-support decision exists"), Decision))
    {
        return false;
    }
    const FM2TacticalActionEvaluation* Peek = FindEvaluation(
        *Decision, EM2LocalCandidateKind::PeekFromCover, CoverId);
    const FM2TacticalActionEvaluation* Hold = FindEvaluation(*Decision, EM2LocalCandidateKind::Hold);
    if (!TestNotNull(TEXT("Feasible firing peek is evaluated"), Peek) ||
        !TestNotNull(TEXT("Protected hold is evaluated"), Hold))
    {
        return false;
    }
    const FM2TacticalScoreComponent* PeekRole = FindComponent(*Peek, TEXT("team_role"));
    const FM2TacticalScoreComponent* HoldRole = FindComponent(*Hold, TEXT("team_role"));
    TestNotNull(TEXT("Peek has a team-role score"), PeekRole);
    TestNotNull(TEXT("Hold has a team-role score"), HoldRole);
    if (PeekRole && HoldRole)
    {
        TestEqual(TEXT("Fire support positively values the firing peek"), PeekRole->RawValue, 1.f);
        TestEqual(TEXT("Fire support does not penalize remaining in cover"), HoldRole->RawValue, 1.f);
    }
    TestTrue(TEXT("Fire support scores a firing peek above passive holding"), Peek->Score > Hold->Score);
    TestEqual(TEXT("Fire support selects the firing peek"),
        Decision->Action, EM2LocalCandidateKind::PeekFromCover);

    Tactical->ResetRun();
    Tactical->SetBattalionOrders({MakeOrder(BattalionId, FVector(1800.f, 0.f, 60.f),
        EM2TacticalPreference::Conservative)});
    for (FM2LocalCandidate& Candidate : Observations.FindChecked(MemberB).Candidates)
    {
        if (Candidate.CoverId.IsValid()) Candidate.CoverId = CoverId;
    }
    Tactical->UpdateDecisions(0, 0xF1A0C0DEu, Samples, Observations);
    const auto* SharedA = Tactical->GetDecision(MemberA);
    const auto* SharedB = Tactical->GetDecision(MemberB);
    if (!TestNotNull(TEXT("Support has a decision"), SharedA) ||
        !TestNotNull(TEXT("Mover has a decision"), SharedB)) return false;
    TestEqual(TEXT("A firing peek and a cover approach cannot share the same slot"),
        int32(SharedA->CoverId == CoverId) + int32(SharedB->CoverId == CoverId), 1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2TacticalOrganizationRiskTest,
    "HOMG2.M2.TacticalOrganizationRisk",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2TacticalOrganizationRiskTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create organization-risk world"), Wrapper.CreateTestWorld(EWorldType::Game))) return false;
    UM2TacticalDecisionSubsystem* Utility =
        Wrapper.GetTestWorld()->GetSubsystem<UM2TacticalDecisionSubsystem>();
    if (!TestNotNull(TEXT("Organization-risk utility"), Utility) ||
        !TestTrue(TEXT("Configure organization-risk utility"), Utility->Configure(FM2TacticalConfiguration{})))
    {
        return false;
    }
    Utility->SetTestOrderPathOverride(true, 250.f);

    const FGuid MemberId = TestGuid(UtilityTestMemberA);
    const FGuid BattalionId = TestGuid(UtilityTestBattalion);
    const FGuid CoverA = TestGuid(0xC2005001u);
    const FGuid CoverB = TestGuid(0xC2005002u);
    const FM2BattalionOrder DefendOrder = MakeOrder(
        BattalionId, FVector(1000.f, 0.f, 60.f), EM2TacticalPreference::Conservative,
        EM2BattalionOrderType::Defend);

    auto RunDecision = [&](float Organization) -> FM2TacticalActionDecision
    {
        const FUnitSimulationSnapshot Sample = MakeUtilitySample(
            MemberId, BattalionId, EUnitTeam::Vanguard, FVector(0.f, 0.f, 60.f), 100.f, Organization);
        TArray<FUnitSimulationSnapshot> Samples{Sample};
        TMap<FGuid, FM2LocalUnitObservation> Observations;
        Observations.Add(MemberId, MakeUtilityObservation(Sample, CoverA, CoverB, true, true));
        Utility->ResetRun();
        Utility->SetBattalionOrders({DefendOrder});
        Utility->UpdateDecisions(0, 0xC2009001u, Samples, Observations);
        const FM2TacticalActionDecision* Decision = Utility->GetDecision(MemberId);
        return Decision ? *Decision : FM2TacticalActionDecision{};
    };

    const FM2TacticalActionDecision Organized = RunDecision(100.f);
    const FM2TacticalActionDecision Degraded = RunDecision(10.f);
    TestTrue(TEXT("Organized decision exists"), Organized.bValid);
    TestTrue(TEXT("Degraded decision exists"), Degraded.bValid);

    const FM2TacticalActionEvaluation* OrganizedDisengage =
        FindEvaluation(Organized, EM2LocalCandidateKind::Disengage);
    const FM2TacticalActionEvaluation* DegradedDisengage =
        FindEvaluation(Degraded, EM2LocalCandidateKind::Disengage);
    const FM2TacticalActionEvaluation* OrganizedCover =
        FindEvaluation(Organized, EM2LocalCandidateKind::SeekCover, CoverA);
    const FM2TacticalActionEvaluation* DegradedCover =
        FindEvaluation(Degraded, EM2LocalCandidateKind::SeekCover, CoverA);
    const FM2TacticalActionEvaluation* OrganizedAdvance =
        FindEvaluation(Organized, EM2LocalCandidateKind::Advance);
    const FM2TacticalActionEvaluation* DegradedAdvance =
        FindEvaluation(Degraded, EM2LocalCandidateKind::Advance);
    if (!TestNotNull(TEXT("Organized disengage evaluation"), OrganizedDisengage) ||
        !TestNotNull(TEXT("Degraded disengage evaluation"), DegradedDisengage) ||
        !TestNotNull(TEXT("Organized cover evaluation"), OrganizedCover) ||
        !TestNotNull(TEXT("Degraded cover evaluation"), DegradedCover) ||
        !TestNotNull(TEXT("Organized advance evaluation"), OrganizedAdvance) ||
        !TestNotNull(TEXT("Degraded advance evaluation"), DegradedAdvance))
    {
       return false;
    }

    const FM2TacticalScoreComponent* OrganizedDisengageOrg =
        FindComponent(*OrganizedDisengage, TEXT("organization"));
    const FM2TacticalScoreComponent* DegradedDisengageOrg =
        FindComponent(*DegradedDisengage, TEXT("organization"));
    const FM2TacticalScoreComponent* OrganizedCoverOrg =
        FindComponent(*OrganizedCover, TEXT("organization"));
    const FM2TacticalScoreComponent* DegradedCoverOrg =
        FindComponent(*DegradedCover, TEXT("organization"));
    const FM2TacticalScoreComponent* DegradedAdvanceOrg =
        FindComponent(*DegradedAdvance, TEXT("organization"));
    TestNotNull(TEXT("Organized disengage has organization component"), OrganizedDisengageOrg);
    TestNotNull(TEXT("Degraded disengage has organization component"), DegradedDisengageOrg);
    TestNotNull(TEXT("Organized cover has organization component"), OrganizedCoverOrg);
    TestNotNull(TEXT("Degraded cover has organization component"), DegradedCoverOrg);
    TestNotNull(TEXT("Degraded advance has organization component"), DegradedAdvanceOrg);

    if (OrganizedDisengageOrg && DegradedDisengageOrg && OrganizedCoverOrg && DegradedCoverOrg)
    {
        TestTrue(TEXT("Low organization increases retreat contribution"),
            DegradedDisengageOrg->Contribution > OrganizedDisengageOrg->Contribution + 0.01f);
        TestTrue(TEXT("Low organization increases cover contribution"),
            DegradedCoverOrg->Contribution > OrganizedCoverOrg->Contribution + 0.01f);
        TestTrue(TEXT("Low organization raises retreat utility score"),
            DegradedDisengage->Score > OrganizedDisengage->Score + 0.01f);
        TestTrue(TEXT("Low organization raises cover utility score"),
            DegradedCover->Score > OrganizedCover->Score + 0.01f);
    }
    if (DegradedAdvanceOrg)
    {
        TestTrue(TEXT("Organization risk is exposed in C2 diagnostics"),
            DegradedAdvanceOrg->Rationale.Contains(TEXT("organization=")));
        TestTrue(TEXT("Organization risk deliberately does not reward advance"),
            FMath::IsNearlyZero(DegradedAdvanceOrg->RawValue));
    }
    TestTrue(TEXT("Organization risk does not inflate non-defensive advance score"),
        FMath::IsNearlyEqual(DegradedAdvance->Score, OrganizedAdvance->Score, 0.001f));
    TestTrue(TEXT("Degraded organization changes the selected utility score"),
        !FMath::IsNearlyEqual(Degraded.Score, Organized.Score, 0.001f));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2TacticalHysteresisTest, "HOMG2.M2.TacticalHysteresis",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2TacticalHysteresisTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create hysteresis world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }
    UM2TacticalDecisionSubsystem* Utility =
        Wrapper.GetTestWorld()->GetSubsystem<UM2TacticalDecisionSubsystem>();
    FM2TacticalConfiguration Configuration;
    Configuration.SwitchMargin = 0.20f;
    Configuration.SquadCohesionRadiusUU = 1000.f;
    if (!TestNotNull(TEXT("Tactical utility subsystem exists"), Utility) ||
        !TestTrue(TEXT("Configure hysteresis utility"), Utility->Configure(Configuration)))
    {
        return false;
    }

    const FGuid MemberId = TestGuid(UtilityTestMemberA);
    const FGuid BattalionId = TestGuid(UtilityTestBattalion);
    const FGuid CoverA = TestGuid(0xC2005001u);
    const FGuid CoverB = TestGuid(0xC2005002u);
    const FUnitSimulationSnapshot Sample = MakeUtilitySample(
        MemberId, BattalionId, EUnitTeam::Vanguard, FVector(0.f, 0.f, 60.f), 60.f);
    TArray<FUnitSimulationSnapshot> Samples{Sample};
    const FVector InitialTarget = Sample.Location;
    const FM2BattalionOrder DefendOrder = MakeOrder(
        BattalionId, InitialTarget, EM2TacticalPreference::Conservative, EM2BattalionOrderType::Defend);
    Utility->SetBattalionOrders({DefendOrder});

    TMap<FGuid, FM2LocalUnitObservation> FirstObservations;
    FirstObservations.Add(MemberId, MakeUtilityObservation(Sample, CoverA, CoverB, true, false, 900.f, 850.f));
    Utility->UpdateDecisions(0, 0xC2001001u, Samples, FirstObservations);
    const FM2TacticalActionDecision* First = Utility->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Initial cover decision exists"), First) ||
        !TestEqual(TEXT("Initial conservative decision seeks cover"), First->Action, EM2LocalCandidateKind::SeekCover))
    {
        return false;
    }
    TestEqual(TEXT("Initial cover selection uses Cover A"), First->CoverId, CoverA);

    TMap<FGuid, FM2LocalUnitObservation> SlightlyBetterObservations;
    SlightlyBetterObservations.Add(MemberId,
        MakeUtilityObservation(Sample, CoverA, CoverB, true, true, 900.f, 820.f));
    Utility->UpdateDecisions(1, 0xC2001002u, Samples, SlightlyBetterObservations);
    const FM2TacticalActionDecision* Retained = Utility->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Retained cover decision exists"), Retained))
    {
        return false;
    }
    TestEqual(TEXT("Hysteresis retains Cover A inside the switch margin"), Retained->CoverId, CoverA);
    const FM2TacticalDecisionEvent* RetainedEvent = Utility->GetDecisionEvents().FindByPredicate(
        [&MemberId](const FM2TacticalDecisionEvent& Event) { return Event.MemberId == MemberId && Event.StepIndex == 1; });
    if (TestNotNull(TEXT("Hysteresis event exists"), RetainedEvent))
    {
        TestFalse(TEXT("Hysteresis event is not marked changed"), RetainedEvent->bChanged);
    }

    TMap<FGuid, FM2LocalUnitObservation> InvalidatedObservations;
    InvalidatedObservations.Add(MemberId,
        MakeUtilityObservation(Sample, CoverA, CoverB, false, true, 900.f, 820.f));
    Utility->UpdateDecisions(2, 0xC2001003u, Samples, InvalidatedObservations);
    const FM2TacticalActionDecision* Reselected = Utility->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Invalidated cover reselection exists"), Reselected))
    {
        return false;
    }
    TestEqual(TEXT("Cover A removal immediately selects Cover B"), Reselected->CoverId, CoverB);
    const FM2TacticalDecisionEvent* InvalidationEvent = Utility->GetDecisionEvents().FindByPredicate(
        [&MemberId](const FM2TacticalDecisionEvent& Event) { return Event.MemberId == MemberId && Event.StepIndex == 2; });
    if (TestNotNull(TEXT("Cover invalidation event exists"), InvalidationEvent))
    {
        TestTrue(TEXT("Cover invalidation is immediate"), InvalidationEvent->bImmediateInvalidation);
        TestTrue(TEXT("Cover invalidation reports a changed action"), InvalidationEvent->bChanged);
    }

    const FVector NewTarget(500.f, -600.f, 60.f);
    Utility->SetBattalionOrders({MakeOrder(
        BattalionId, NewTarget, EM2TacticalPreference::Conservative, EM2BattalionOrderType::Attack)});
    Utility->UpdateDecisions(3, 0xC2001004u, Samples, InvalidatedObservations);
    const FM2TacticalActionDecision* Retargeted = Utility->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Retargeted decision exists"), Retargeted))
    {
        return false;
    }
    TestEqual(TEXT("Order target change reaches the selected decision"), Retargeted->OrderTarget, NewTarget);
    const FM2TacticalDecisionEvent* RetargetEvent = Utility->GetDecisionEvents().FindByPredicate(
        [&MemberId](const FM2TacticalDecisionEvent& Event) { return Event.MemberId == MemberId && Event.StepIndex == 3; });
    if (TestNotNull(TEXT("Order target change event exists"), RetargetEvent))
    {
        TestTrue(TEXT("Order target change forces immediate reselection"), RetargetEvent->bImmediateInvalidation);
    }

    TArray<FM2BattalionOrder> DuplicateOrders;
    DuplicateOrders.Add(DefendOrder);
    DuplicateOrders.Add(DefendOrder);
    FString Diagnostic;
    TestFalse(TEXT("Duplicate order is rejected atomically"), Utility->SetBattalionOrders(DuplicateOrders, &Diagnostic));
    TestEqual(TEXT("Duplicate order rejection is diagnostic"), Diagnostic, TEXT("duplicate-battalion-order"));
    TestEqual(TEXT("Rejected orders preserve active target"), Utility->GetBattalionOrders()[0].TargetLocation, NewTarget);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2TacticalSquadSafetyTest, "HOMG2.M2.TacticalSquadSafety",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2TacticalSquadSafetyTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create squad-safety world"), Wrapper.CreateTestWorld(EWorldType::Game))) return false;
    UM2TacticalDecisionSubsystem* Tactical =
        Wrapper.GetTestWorld()->GetSubsystem<UM2TacticalDecisionSubsystem>();
    if (!TestNotNull(TEXT("Squad-safety tactical subsystem exists"), Tactical) ||
        !TestTrue(TEXT("Configure squad-safety tactical subsystem"),
            Tactical->Configure(FM2TacticalConfiguration{})))
    {
        return false;
    }
    Tactical->SetTestOrderPathOverride(true, 800.f);

    const FGuid BattalionId = TestGuid(0xC2001100u);
    const FGuid EnemyBattalionId = TestGuid(0xC2001101u);
    const FGuid MemberId = TestGuid(0xC2000010u);
    const FGuid EnemyId = TestGuid(0xC2000011u);
    const FGuid SafeCoverId = TestGuid(0xC2005100u);
    const FGuid DistantCoverId = TestGuid(0xC2005101u);
    const FGuid BehindEnemyCoverId = TestGuid(0xC2005102u);
    const FUnitSimulationSnapshot Member = MakeUtilitySample(
        MemberId, BattalionId, EUnitTeam::Vanguard, FVector(0.f, 0.f, 60.f));
    const FUnitSimulationSnapshot Enemy = MakeUtilitySample(
        EnemyId, EnemyBattalionId, EUnitTeam::Opposition, FVector(4000.f, 0.f, 60.f));
    TArray<FUnitSimulationSnapshot> Samples{Member, Enemy};

    FM2LocalUnitObservation Observation;
    Observation.ObserverId = MemberId;
    Observation.BattalionId = BattalionId;
    Observation.Team = EUnitTeam::Vanguard;
    Observation.ObserverLocation = Member.Location;
    Observation.ObservationRadius = 5000.f;
    Observation.bSceneBacked = true;
    FM2LocalObservedMember ObservedEnemy;
    ObservedEnemy.MemberId = EnemyId;
    ObservedEnemy.BattalionId = EnemyBattalionId;
    ObservedEnemy.Team = EUnitTeam::Opposition;
    ObservedEnemy.Location = Enemy.Location;
    ObservedEnemy.Distance = FVector::Dist2D(Member.Location, Enemy.Location);
    Observation.VisibleEnemies.Add(ObservedEnemy);
    Observation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::Hold, Member.Location, 0.f));
    Observation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::ApproachVisibleThreat,
        Enemy.Location, ObservedEnemy.Distance, FGuid(), EnemyId));
    Observation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::SeekCover,
        FVector(0.f, 400.f, 60.f), 400.f, SafeCoverId, EnemyId));
    Observation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::SeekCover,
        FVector(0.f, 1400.f, 60.f), 1400.f, DistantCoverId, EnemyId));
    Observation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::SeekCover,
        FVector(4800.f, 0.f, 60.f), 4800.f, BehindEnemyCoverId, EnemyId));
    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(MemberId, Observation);

    FM2BattalionOrder Order = MakeOrder(BattalionId, FVector(8000.f, 0.f, 60.f),
        EM2TacticalPreference::Conservative);
    Order.bUseFormationLanes = true;
    Tactical->SetBattalionOrders({Order});
    Tactical->UpdateDecisions(0, 0xC200A001u, Samples, Observations);

    const FM2TacticalActionDecision* Decision = Tactical->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Frontline decision exists"), Decision)) return false;
    const auto* Advance = FindEvaluation(*Decision, EM2LocalCandidateKind::Advance);
    const auto* Approach = FindRejectedEvaluation(*Decision, EM2LocalCandidateKind::ApproachVisibleThreat);
    const auto* DistantCover = FindRejectedEvaluation(
        *Decision, EM2LocalCandidateKind::SeekCover, DistantCoverId);
    const auto* BehindEnemyCover = FindRejectedEvaluation(
        *Decision, EM2LocalCandidateKind::SeekCover, BehindEnemyCoverId);
    if (!TestNotNull(TEXT("A safe command advance remains available"), Advance) ||
        !TestNotNull(TEXT("Approaching through the enemy is rejected"), Approach) ||
        !TestNotNull(TEXT("A cover outside the squad radius is rejected"), DistantCover) ||
        !TestNotNull(TEXT("A cover behind the enemy line is rejected"), BehindEnemyCover))
    {
        return false;
    }
    TestTrue(TEXT("Command advance stops before the enemy frontline"), Advance->GoalLocation.X < Enemy.Location.X);
    TestTrue(TEXT("Distant cover reports the cohesion limit"),
        DistantCover->CandidateReason.Contains(TEXT("squad-cohesion")));
    TestTrue(TEXT("Behind-enemy cover reports the frontline limit"),
        BehindEnemyCover->CandidateReason.Contains(TEXT("opposing-frontline")));
    TestTrue(TEXT("Threat approach reports the frontline limit"),
        Approach->CandidateReason.Contains(TEXT("opposing-frontline")));
    TestTrue(TEXT("Selected tactical goal stays before the enemy"), Decision->GoalLocation.X < Enemy.Location.X);
    TestNotNull(TEXT("A nearby protected position remains selectable"),
        FindEvaluation(*Decision, EM2LocalCandidateKind::SeekCover, SafeCoverId));

    Tactical->ResetRun();
    const FGuid WingMemberId = TestGuid(0xC2000012u);
    const FUnitSimulationSnapshot WingMember = MakeUtilitySample(
        WingMemberId, BattalionId, EUnitTeam::Vanguard, FVector(2400.f, 0.f, 60.f));
    const FUnitSimulationSnapshot FarEnemy = MakeUtilitySample(
        EnemyId, EnemyBattalionId, EUnitTeam::Opposition, FVector(6000.f, 0.f, 60.f));
    TArray<FUnitSimulationSnapshot> DispersedSamples{Member, WingMember, FarEnemy};
    FM2LocalUnitObservation MemberObservation = Observation;
    MemberObservation.VisibleEnemies[0].Location = FarEnemy.Location;
    MemberObservation.VisibleEnemies[0].Distance = FVector::Dist2D(Member.Location, FarEnemy.Location);
    MemberObservation.Candidates.Reset();
    MemberObservation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::Hold, Member.Location, 0.f));
    MemberObservation.Candidates.Add(MakeCandidate(EM2LocalCandidateKind::SeekCover,
        Member.Location + FVector(300.f, 0.f, 0.f), 300.f, SafeCoverId, EnemyId));
    FM2LocalUnitObservation WingObservation = MemberObservation;
    WingObservation.ObserverId = WingMemberId;
    WingObservation.ObserverLocation = WingMember.Location;
    WingObservation.Candidates[0] = MakeCandidate(EM2LocalCandidateKind::Hold, WingMember.Location, 0.f);
    WingObservation.Candidates[1] = MakeCandidate(EM2LocalCandidateKind::SeekCover,
        WingMember.Location + FVector(300.f, 0.f, 0.f), 300.f, DistantCoverId, EnemyId);
    WingObservation.VisibleEnemies[0].Distance = FVector::Dist2D(WingMember.Location, FarEnemy.Location);
    Observations.Reset();
    Observations.Add(MemberId, MemberObservation);
    Observations.Add(WingMemberId, WingObservation);
    Order.TargetLocation = FVector(8000.f, 0.f, 60.f);
    Order.bUseFormationLanes = false;
    Tactical->SetBattalionOrders({Order});
    Tactical->UpdateDecisions(1, 0xC200A002u, DispersedSamples, Observations);

    const FM2TacticalActionDecision* RegroupDecision = Tactical->GetDecision(MemberId);
    if (!TestNotNull(TEXT("Dispersed member decision exists"), RegroupDecision)) return false;
    TestEqual(TEXT("Dispersed member is ordered back into formation"),
        RegroupDecision->Action, EM2LocalCandidateKind::Advance);
    TestTrue(TEXT("Regroup action identifies squad formation"),
        RegroupDecision->Rationale.Contains(TEXT("squad-regroup")));
    const FVector SquadCenter = (Member.Location + WingMember.Location) * 0.5f;
    TestTrue(TEXT("Regroup goal returns within the cohesion radius"),
        FVector::Dist2D(RegroupDecision->GoalLocation, SquadCenter) <= 650.f);
    FUnitSimulationSnapshot Left = Member;
    FUnitSimulationSnapshot Right = Enemy;
    Right.Location.X = 270.f;
    const TArray<FUnitSimulationSnapshot> Closing{Left, Right};
    TestTrue(TEXT("Both sides can close half of the remaining gap"),
        M2SquadSafety::AllowsStep(Left, FVector(10, 0, 60), Closing, 650.f, 250.f) &&
        M2SquadSafety::AllowsStep(Right, FVector(260, 0, 60), Closing, 650.f, 250.f));
    TestFalse(TEXT("A simultaneous step cannot consume the other side's margin"),
        M2SquadSafety::AllowsStep(Right, FVector(259, 0, 60), Closing, 650.f, 250.f));
    Right = WingMember;
    Right.Location.X = 1280.f;
    const TArray<FUnitSimulationSnapshot> Spreading{Left, Right};
    TestFalse(TEXT("Two moving allies cannot split beyond the squad diameter"),
        M2SquadSafety::AllowsStep(Left, FVector(-11, 0, 60), Spreading, 650.f, 250.f));
    TestTrue(TEXT("Separated allies can still move together"),
        M2SquadSafety::AllowsStep(Left, FVector(20, 0, 60), DispersedSamples, 650.f, 250.f));
    return true;
}

#endif
