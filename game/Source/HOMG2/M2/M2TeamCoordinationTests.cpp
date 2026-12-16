#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2TeamCoordination.h"
#include "M2/M2TacticalDecision.h"
#include "Tests/AutomationCommon.h"

namespace
{
constexpr uint32 CoordinationTestMemberA = 0xC3000001u;
constexpr uint32 CoordinationTestMemberB = 0xC3000002u;
constexpr uint32 CoordinationTestBattalion = 0xC3001001u;
constexpr uint32 CoordinationTestStepSeed = 0xC300A001u;

FGuid CoordinationGuid(uint32 Value)
{
    return FGuid(Value, 0xC3002000u, 0xC3003000u, 0xC3004000u);
}

FUnitSimulationSnapshot MakeCoordinationSample(const FGuid& MemberId, const FGuid& BattalionId,
    const FVector& Location, float Health = 100.f)
{
    FUnitSimulationSnapshot Sample;
    Sample.MemberId = MemberId;
    Sample.BattalionId = BattalionId;
    Sample.Team = EUnitTeam::Vanguard;
    Sample.Location = Location;
    Sample.CurrentHealth = Health;
    Sample.MaximumHealth = 100.f;
    Sample.Equipment.Kind = EUnitEquipmentKind::DirectFire;
    Sample.Equipment.Damage = 20.f;
    Sample.Equipment.Range = 1600.f;
    Sample.Equipment.Radius = 0.f;
    return Sample;
}

FM2LocalCandidate MakeCoordinationCandidate(const EM2LocalCandidateKind Kind, const FVector& Location,
    const float PathCost, const FGuid& CoverId = FGuid(), const FGuid& RelatedMemberId = FGuid())
{
    FM2LocalCandidate Candidate;
    Candidate.Kind = Kind;
    Candidate.Location = Location;
    Candidate.PathCost = PathCost;
    Candidate.CoverId = CoverId;
    Candidate.RelatedMemberId = RelatedMemberId;
    Candidate.bFeasible = true;
    Candidate.bNavigationProjected = true;
    Candidate.bCompletePath = true;
    Candidate.Reason = FString::Printf(TEXT("coordination-test:%s"),
        *UM2TacticalDecisionSubsystem::ActionKindText(Kind));
    Candidate.CoverageDiagnostic = TEXT("coordination-test:complete-path");
    return Candidate;
}

FM2LocalUnitObservation MakeCoordinationObservation(const FUnitSimulationSnapshot& Observer,
    const FUnitSimulationSnapshot& Ally, const FUnitSimulationSnapshot& Enemy, const FGuid& CoverId)
{
    FM2LocalUnitObservation Observation;
    Observation.StepIndex = 0;
    Observation.ObserverId = Observer.MemberId;
    Observation.BattalionId = Observer.BattalionId;
    Observation.Team = Observer.Team;
    Observation.ObserverLocation = Observer.Location;
    Observation.ObservationRadius = 3500.f;
    Observation.bSceneBacked = true;

    FM2LocalObservedMember AllyObservation;
    AllyObservation.MemberId = Ally.MemberId;
    AllyObservation.BattalionId = Ally.BattalionId;
    AllyObservation.Team = Ally.Team;
    AllyObservation.Location = Ally.Location;
    AllyObservation.Distance = FVector::Dist2D(Observer.Location, Ally.Location);
    Observation.Allies.Add(AllyObservation);

    FM2LocalObservedMember EnemyObservation;
    EnemyObservation.MemberId = Enemy.MemberId;
    EnemyObservation.BattalionId = Enemy.BattalionId;
    EnemyObservation.Team = Enemy.Team;
    EnemyObservation.Location = Enemy.Location;
    EnemyObservation.Distance = FVector::Dist2D(Observer.Location, Enemy.Location);
    Observation.LocallyVisibleEnemies.Add(EnemyObservation);
    Observation.VisibleEnemies.Add(EnemyObservation);

    Observation.Candidates.Add(MakeCoordinationCandidate(
        EM2LocalCandidateKind::Hold, Observer.Location, 0.f, FGuid(), Enemy.MemberId));
    Observation.Candidates.Add(MakeCoordinationCandidate(
        EM2LocalCandidateKind::Advance, Observer.Location + FVector(500.f, 0.f, 0.f), 500.f,
        FGuid(), Enemy.MemberId));
    Observation.Candidates.Add(MakeCoordinationCandidate(
        EM2LocalCandidateKind::ApproachVisibleThreat, Enemy.Location, EnemyObservation.Distance,
        FGuid(), Enemy.MemberId));
    Observation.Candidates.Add(MakeCoordinationCandidate(
        EM2LocalCandidateKind::SeekCover, Observer.Location + FVector(450.f, -200.f, 0.f), 450.f,
        CoverId, Enemy.MemberId));
    Observation.Candidates.Add(MakeCoordinationCandidate(
        EM2LocalCandidateKind::Disengage, Observer.Location + FVector(-450.f, 200.f, 0.f), 450.f,
        FGuid(), Enemy.MemberId));
    Observation.CoverageDiagnostic = TEXT("coordination-test:scene-backed");
    return Observation;
}

FM2BattalionOrder MakeCoordinationOrder(const FGuid& BattalionId, const FVector& Target,
    EM2TacticalPreference Tactic)
{
    FM2BattalionOrder Order;
    Order.BattalionId = BattalionId;
    Order.TargetLocation = Target;
    Order.Type = EM2BattalionOrderType::Attack;
    Order.Tactic = Tactic;
    return Order;
}

const FM2TacticalActionEvaluation* FindCoordinationEvaluation(const FM2TacticalActionDecision& Decision,
    EM2LocalCandidateKind Action, const FGuid& CoverId = FGuid())
{
    const auto Matches = [Action, &CoverId](const FM2TacticalActionEvaluation& Evaluation)
    {
        return Evaluation.Action == Action && (!CoverId.IsValid() || Evaluation.CoverId == CoverId);
    };
    if (const FM2TacticalActionEvaluation* Evaluation = Decision.Evaluations.FindByPredicate(Matches))
    {
        return Evaluation;
    }
    return Decision.RejectedEvaluations.FindByPredicate(Matches);
}

const FM2TacticalScoreComponent* FindCoordinationComponent(const FM2TacticalActionEvaluation& Evaluation,
    const TCHAR* Name)
{
    return Evaluation.Components.FindByPredicate([Name](const FM2TacticalScoreComponent& Component)
    {
        return Component.Name == Name;
    });
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2CoordinationRoleAndReplayTest,
    "HOMG2.M2.Coordination.RoleSignalsFireEligibilityAndReplay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2CoordinationRoleAndReplayTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create coordination test world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }

    UM2TeamCoordinationSubsystem* Coordination =
        Wrapper.GetTestWorld()->GetSubsystem<UM2TeamCoordinationSubsystem>();
    UM2TacticalDecisionSubsystem* Tactical =
        Wrapper.GetTestWorld()->GetSubsystem<UM2TacticalDecisionSubsystem>();
    FM2TeamCoordinationConfiguration CoordinationConfiguration;
    CoordinationConfiguration.UncoveredMoverSelfDefenseRange = 1400.f;
    if (!TestNotNull(TEXT("Coordination subsystem exists"), Coordination) ||
        !TestNotNull(TEXT("Tactical subsystem exists"), Tactical) ||
        !TestTrue(TEXT("Configure coordination"), Coordination->Configure(CoordinationConfiguration)) ||
        !TestTrue(TEXT("Configure tactical scorer"), Tactical->Configure(FM2TacticalConfiguration{})))
    {
        return false;
    }

    const FGuid BattalionId = CoordinationGuid(CoordinationTestBattalion);
    const FGuid MemberAId = CoordinationGuid(CoordinationTestMemberA);
    const FGuid MemberBId = CoordinationGuid(CoordinationTestMemberB);
    const FGuid EnemyId = CoordinationGuid(0xC3000003u);
    const FGuid CoverId = CoordinationGuid(0xC3005001u);
    const FUnitSimulationSnapshot MemberA = MakeCoordinationSample(MemberAId, BattalionId, FVector(0.f, 0.f, 60.f));
    const FUnitSimulationSnapshot MemberB = MakeCoordinationSample(MemberBId, BattalionId, FVector(250.f, 120.f, 60.f));
    const FUnitSimulationSnapshot Enemy = MakeCoordinationSample(EnemyId, CoordinationGuid(0xC3001002u),
        FVector(1200.f, 0.f, 60.f));
    TArray<FUnitSimulationSnapshot> Samples{MemberA, MemberB, Enemy};
    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(MemberAId, MakeCoordinationObservation(MemberA, MemberB, Enemy, CoverId));
    Observations.Add(MemberBId, MakeCoordinationObservation(MemberB, MemberA, Enemy, CoverId));
    Tactical->SetCoordinationSubsystem(Coordination);
    Tactical->SetTestOrderPathOverride(true, 750.f);
    if (!TestTrue(TEXT("Set aggressive coordination order"), Tactical->SetBattalionOrders(
        {MakeCoordinationOrder(BattalionId, FVector(1800.f, 0.f, 60.f), EM2TacticalPreference::Aggressive)})))
    {
        return false;
    }

    Coordination->UpdateCoordination(0, CoordinationTestStepSeed, Samples, Observations, Tactical, nullptr);
    Tactical->UpdateDecisions(0, CoordinationTestStepSeed, Samples, Observations);
    const FM2TacticalActionDecision* DecisionA = Tactical->GetDecision(MemberAId);
    const FM2TacticalActionDecision* DecisionB = Tactical->GetDecision(MemberBId);
    if (!TestNotNull(TEXT("Mover/supporter decisions exist"), DecisionA) ||
        !TestNotNull(TEXT("Mover/supporter decisions exist"), DecisionB))
    {
        return false;
    }

    const EM2CoordinationRole RoleA = Coordination->GetRole(MemberAId);
    const EM2CoordinationRole RoleB = Coordination->GetRole(MemberBId);
    TestTrue(TEXT("Coordination forms one mover and one fire supporter"),
        (RoleA == EM2CoordinationRole::Mover && RoleB == EM2CoordinationRole::FireSupport) ||
        (RoleA == EM2CoordinationRole::FireSupport && RoleB == EM2CoordinationRole::Mover));
    TestEqual(TEXT("Exactly one participant is fire eligible"), Coordination->GetFireEligibility().Num(), 1);
    TestTrue(TEXT("Fire eligibility names the assigned supporter"),
        Coordination->IsFireEligible(RoleA == EM2CoordinationRole::FireSupport ? MemberAId : MemberBId));
    const FGuid SupportId = RoleA == EM2CoordinationRole::FireSupport ? MemberAId : MemberBId;
    const FGuid* PreferredTarget = Coordination->GetPreferredFireTargets().Find(SupportId);
    TestNotNull(TEXT("Fire supporter receives a target shared with its mover"), PreferredTarget);
    if (PreferredTarget)
    {
        TestEqual(TEXT("Fire supporter is directed at the mover's visible enemy"), *PreferredTarget, EnemyId);
    }
    TestNotNull(TEXT("Mover receives local ally signal"), Coordination->FindLocalSignal(MemberAId, MemberBId));
    TestNotNull(TEXT("Supporter receives local ally signal"), Coordination->FindLocalSignal(MemberBId, MemberAId));

    const FM2TacticalActionDecision& MoverDecision = RoleA == EM2CoordinationRole::Mover ? *DecisionA : *DecisionB;
    const FM2TacticalActionDecision& SupportDecision = RoleA == EM2CoordinationRole::FireSupport ? *DecisionA : *DecisionB;
    TestTrue(TEXT("Mover action is an actual tactical movement"),
        MoverDecision.Action == EM2LocalCandidateKind::Advance ||
        MoverDecision.Action == EM2LocalCandidateKind::ApproachVisibleThreat ||
        MoverDecision.Action == EM2LocalCandidateKind::SeekCover);
    TestEqual(TEXT("Fire supporter also moves to a protected position before firing"),
        SupportDecision.Action, EM2LocalCandidateKind::SeekCover);
    if (const FM2TacticalActionEvaluation* MoverEvaluation = FindCoordinationEvaluation(
        MoverDecision, MoverDecision.Action, MoverDecision.CoverId))
    {
        TestNotNull(TEXT("Mover evaluation records team role signal"),
            FindCoordinationComponent(*MoverEvaluation, TEXT("team_role")));
    }
    if (const FM2TacticalActionEvaluation* SupportEvaluation = FindCoordinationEvaluation(
        SupportDecision, SupportDecision.Action, SupportDecision.CoverId))
    {
        TestNotNull(TEXT("Supporter evaluation records team role signal"),
            FindCoordinationComponent(*SupportEvaluation, TEXT("team_role")));
    }

    const uint32 FirstChecksum = Coordination->GetCoordinationChecksum();
    const FString FirstTranscript = Coordination->GetCoordinationTranscript();
    const uint32 FirstDecisionChecksum = Tactical->GetDecisionChecksum();
    Coordination->ResetRun();
    Tactical->ResetRun();
    Tactical->SetBattalionOrders({MakeCoordinationOrder(
        BattalionId, FVector(1800.f, 0.f, 60.f), EM2TacticalPreference::Aggressive)});
    Coordination->UpdateCoordination(0, CoordinationTestStepSeed, Samples, Observations, Tactical, nullptr);
    Tactical->UpdateDecisions(0, CoordinationTestStepSeed, Samples, Observations);
    TestEqual(TEXT("Coordination replay checksum is deterministic"), Coordination->GetCoordinationChecksum(), FirstChecksum);
    TestEqual(TEXT("Coordination replay transcript is deterministic"), Coordination->GetCoordinationTranscript(), FirstTranscript);
    TestEqual(TEXT("C2 decisions with local signals replay deterministically"),
        Tactical->GetDecisionChecksum(), FirstDecisionChecksum);

    const FGuid MoverId = RoleA == EM2CoordinationRole::Mover ? MemberAId : MemberBId;
    const FGuid SupportIdForFlank = MoverId == MemberAId ? MemberBId : MemberAId;
    TMap<FGuid, FM2LocalUnitObservation> UncoveredFlankObservations = Observations;
    UncoveredFlankObservations.FindChecked(SupportIdForFlank).VisibleEnemies.Reset();
    UncoveredFlankObservations.FindChecked(SupportIdForFlank).LocallyVisibleEnemies.Reset();
    UncoveredFlankObservations.FindChecked(MoverId).bHasExpectedThreatDirection = true;
    UncoveredFlankObservations.FindChecked(MoverId).ExpectedThreatLocation = FVector(1800.f, 0.f, 60.f);
    Coordination->ResetRun();
    Tactical->ResetRun();
    Tactical->SetBattalionOrders({MakeCoordinationOrder(
        BattalionId, FVector(1800.f, 0.f, 60.f), EM2TacticalPreference::Aggressive)});
    Coordination->UpdateCoordination(
        0, CoordinationTestStepSeed, Samples, UncoveredFlankObservations, Tactical, nullptr);
    TestTrue(TEXT("Mover may defend against a frontal threat its supporter cannot see"),
        Coordination->IsFireEligible(MoverId));
    const FGuid* MoverEmergencyTarget = Coordination->GetPreferredFireTargets().Find(MoverId);
    TestNotNull(TEXT("Mover emergency fire is focused on the uncovered threat"), MoverEmergencyTarget);
    if (MoverEmergencyTarget)
    {
        TestEqual(TEXT("Mover self-defense targets the uncovered frontal threat"), *MoverEmergencyTarget, EnemyId);
    }

    TMap<FGuid, FM2LocalUnitObservation> SupportOnlyContact = Observations;
    SupportOnlyContact.FindChecked(MoverId).VisibleEnemies.Reset();
    SupportOnlyContact.FindChecked(MoverId).LocallyVisibleEnemies.Reset();
    Coordination->ResetRun();
    Tactical->ResetRun();
    Coordination->UpdateCoordination(
        0, CoordinationTestStepSeed, Samples, SupportOnlyContact, Tactical, nullptr);
    const FGuid* SupportOnlyTarget = Coordination->GetPreferredFireTargets().Find(SupportIdForFlank);
    TestTrue(TEXT("Fire supporter reacts to a threat only it can currently observe"),
        Coordination->IsFireEligible(SupportIdForFlank));
    TestNotNull(TEXT("Support-only contact receives a target"), SupportOnlyTarget);
    if (SupportOnlyTarget)
    {
        TestEqual(TEXT("Support-only reaction targets that local threat"), *SupportOnlyTarget, EnemyId);
    }

    const FGuid LoneMemberId = CoordinationGuid(0xC3000004u);
    const FGuid LoneBattalionId = CoordinationGuid(0xC3001003u);
    FUnitSimulationSnapshot LoneMember = MakeCoordinationSample(
        LoneMemberId, LoneBattalionId, FVector(4000.f, 0.f, 60.f));
    FUnitSimulationSnapshot LoneThreat = MakeCoordinationSample(
        CoordinationGuid(0xC3000005u), CoordinationGuid(0xC3001004u),
        FVector(5200.f, 0.f, 60.f));
    LoneThreat.Team = EUnitTeam::Opposition;
    TArray<FUnitSimulationSnapshot> LoneSamples{MemberA, MemberB, Enemy, LoneMember, LoneThreat};
    TMap<FGuid, FM2LocalUnitObservation> LoneObservations = UncoveredFlankObservations;
    LoneObservations.FindChecked(MemberAId).VisibleEnemies.Reset();
    LoneObservations.FindChecked(MemberBId).VisibleEnemies.Reset();
    FM2LocalUnitObservation LoneObservation;
    LoneObservation.ObserverId = LoneMemberId;
    LoneObservation.BattalionId = LoneBattalionId;
    LoneObservation.Team = EUnitTeam::Vanguard;
    LoneObservation.ObserverLocation = LoneMember.Location;
    LoneObservation.ObservationRadius = 3500.f;
    FM2LocalObservedMember LoneThreatObservation;
    LoneThreatObservation.MemberId = LoneThreat.MemberId;
    LoneThreatObservation.BattalionId = LoneThreat.BattalionId;
    LoneThreatObservation.Team = LoneThreat.Team;
    LoneThreatObservation.Location = LoneThreat.Location;
    LoneThreatObservation.Distance = 1200.f;
    LoneObservation.VisibleEnemies.Add(LoneThreatObservation);
    LoneObservation.LocallyVisibleEnemies.Add(LoneThreatObservation);
    LoneObservations.Add(LoneMemberId, LoneObservation);

    const FGuid SecondLoneMemberId = CoordinationGuid(0xC3000006u);
    const FGuid SecondLoneBattalionId = CoordinationGuid(0xC3001005u);
    FUnitSimulationSnapshot SecondLoneMember = MakeCoordinationSample(
        SecondLoneMemberId, SecondLoneBattalionId, FVector(3500.f, 0.f, 60.f));
    SecondLoneMember.Equipment.Range = 1800.f;
    LoneSamples.Add(SecondLoneMember);
    FM2LocalUnitObservation SecondLoneObservation = LoneObservation;
    SecondLoneObservation.ObserverId = SecondLoneMemberId;
    SecondLoneObservation.BattalionId = SecondLoneBattalionId;
    SecondLoneObservation.ObserverLocation = SecondLoneMember.Location;
    SecondLoneObservation.VisibleEnemies[0].Distance = 1700.f;
    LoneObservations.Add(SecondLoneMemberId, SecondLoneObservation);

    const FGuid ThirdLoneMemberId = CoordinationGuid(0xC3000007u);
    const FGuid ThirdLoneBattalionId = CoordinationGuid(0xC3001006u);
    FUnitSimulationSnapshot ThirdLoneMember = MakeCoordinationSample(
        ThirdLoneMemberId, ThirdLoneBattalionId, FVector(3400.f, 0.f, 60.f));
    ThirdLoneMember.Equipment.Range = 1900.f;
    LoneSamples.Add(ThirdLoneMember);
    FM2LocalUnitObservation ThirdLoneObservation = LoneObservation;
    ThirdLoneObservation.ObserverId = ThirdLoneMemberId;
    ThirdLoneObservation.BattalionId = ThirdLoneBattalionId;
    ThirdLoneObservation.ObserverLocation = ThirdLoneMember.Location;
    ThirdLoneObservation.VisibleEnemies[0].Distance = 1800.f;
    ThirdLoneObservation.LocallyVisibleEnemies[0].Distance = 1800.f;
    LoneObservations.Add(ThirdLoneMemberId, ThirdLoneObservation);

    Coordination->ResetRun();
    Tactical->ResetRun();
    Tactical->SetBattalionOrders({MakeCoordinationOrder(
        BattalionId, FVector(1800.f, 0.f, 60.f), EM2TacticalPreference::Aggressive)});
    Coordination->UpdateCoordination(
        0, CoordinationTestStepSeed, LoneSamples, LoneObservations, Tactical, nullptr);
    TestTrue(TEXT("Unpaired member can fire at a battalion contact it sees directly"),
        Coordination->IsFireEligible(LoneMemberId));
    const FGuid* LoneTarget = Coordination->GetPreferredFireTargets().Find(LoneMemberId);
    TestNotNull(TEXT("Unpaired self-defense targets the locally observed threat"), LoneTarget);
    if (LoneTarget)
    {
        TestEqual(TEXT("Unpaired target is the shared contact with a clear local sight line"),
            *LoneTarget, LoneThreat.MemberId);
    }
    TestEqual(TEXT("The battalion assigns up to two responders to one threatening contact per fixed step"),
        static_cast<int32>(Coordination->IsFireEligible(LoneMemberId)) +
            static_cast<int32>(Coordination->IsFireEligible(SecondLoneMemberId)) +
            static_cast<int32>(Coordination->IsFireEligible(ThirdLoneMemberId)),
        2);
    TestTrue(TEXT("A second local responder may reinforce the threatened contact"),
        Coordination->IsFireEligible(SecondLoneMemberId));
    TestFalse(TEXT("A third unpaired member moves for a firing lane instead of over-concentrating"),
        Coordination->IsFireEligible(ThirdLoneMemberId));

    TMap<FGuid, FM2LocalUnitObservation> SharedOnlyContact = LoneObservations;
    SharedOnlyContact.FindChecked(LoneMemberId).LocallyVisibleEnemies.Reset();
    SharedOnlyContact.FindChecked(SecondLoneMemberId).LocallyVisibleEnemies.Reset();
    SharedOnlyContact.FindChecked(ThirdLoneMemberId).LocallyVisibleEnemies.Reset();
    Coordination->ResetRun();
    Tactical->ResetRun();
    Coordination->UpdateCoordination(
        0, CoordinationTestStepSeed, LoneSamples, SharedOnlyContact, Tactical, nullptr);
    const bool bFirstSharedResponder = Coordination->IsFireEligible(LoneMemberId);
    const bool bSecondSharedResponder = Coordination->IsFireEligible(SecondLoneMemberId);
    TestTrue(TEXT("Shared target coordinates assign at least one suppressive responder"),
        bFirstSharedResponder || bSecondSharedResponder);
    TestEqual(TEXT("Shared-contact suppression remains bounded to two assigned responders"),
        static_cast<int32>(bFirstSharedResponder) + static_cast<int32>(bSecondSharedResponder), 2);
    TestFalse(TEXT("The third unit also waits for its own clear firing line"),
        Coordination->IsFireEligible(ThirdLoneMemberId));
    const FGuid AssignedSharedResponder = bFirstSharedResponder ? LoneMemberId : SecondLoneMemberId;
    TestEqual(TEXT("Shared-contact suppressive fire stays assigned to the known target"),
        Coordination->GetPreferredFireTargets().FindRef(AssignedSharedResponder), LoneThreat.MemberId);
    const FGuid OtherSharedResponder = bFirstSharedResponder ? SecondLoneMemberId : LoneMemberId;
    TestEqual(TEXT("Second suppression shooter covers the same flank instead of idling"),
        Coordination->GetPreferredFireTargets().FindRef(OtherSharedResponder), LoneThreat.MemberId);

    FM2TeamCoordinationConfiguration Limited = Coordination->GetConfiguration();
    Limited.MaximumRespondersPerThreat = 1;
    if (!TestTrue(TEXT("A one-responder limit can be selected"), Coordination->Configure(Limited))) return false;
    Coordination->UpdateCoordination(
        0, CoordinationTestStepSeed, LoneSamples, SharedOnlyContact, Tactical, nullptr);
    TestEqual(TEXT("Configured limit also applies to shared contacts"),
        Coordination->GetPreferredFireTargets().Num(), 1);
    Limited.MaximumRespondersPerThreat = 0;
    TestFalse(TEXT("Reject zero responders"), Coordination->Configure(Limited));
    Limited.MaximumRespondersPerThreat = 13;
    TestFalse(TEXT("Reject more responders than participants"), Coordination->Configure(Limited));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2CoordinationMissedShotCompletesCoverPairTest,
    "HOMG2.M2.Coordination.MissedShotCompletesCoverPair",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2CoordinationMissedShotCompletesCoverPairTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create missed-shot coordination world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }

    UWorld* World = Wrapper.GetTestWorld();
    UM2TeamCoordinationSubsystem* Coordination = World->GetSubsystem<UM2TeamCoordinationSubsystem>();
    UM2TacticalDecisionSubsystem* Tactical = World->GetSubsystem<UM2TacticalDecisionSubsystem>();
    UM2CombatSimulationSubsystem* Combat = World->GetSubsystem<UM2CombatSimulationSubsystem>();
    FM2TeamCoordinationConfiguration CoordinationConfig;
    CoordinationConfig.MinimumRoleSteps = 1;
    CoordinationConfig.MaximumRoleSteps = 2;
    if (!TestNotNull(TEXT("Coordination subsystem exists"), Coordination) ||
        !TestNotNull(TEXT("Tactical subsystem exists"), Tactical) ||
        !TestNotNull(TEXT("Combat subsystem exists"), Combat) ||
        !TestTrue(TEXT("Configure coordination"), Coordination->Configure(CoordinationConfig)) ||
        !TestTrue(TEXT("Configure tactical scorer"), Tactical->Configure(FM2TacticalConfiguration{})))
    {
        return false;
    }

    const FGuid BattalionId = CoordinationGuid(CoordinationTestBattalion);
    const FGuid MemberAId = CoordinationGuid(CoordinationTestMemberA);
    const FGuid MemberBId = CoordinationGuid(CoordinationTestMemberB);
    const FGuid EnemyId = CoordinationGuid(0xC3000003u);
    const FGuid CoverId = CoordinationGuid(0xC3005001u);
    TArray<FUnitSimulationSnapshot> Samples{
        MakeCoordinationSample(MemberAId, BattalionId, FVector(0.f, 0.f, 60.f)),
        MakeCoordinationSample(MemberBId, BattalionId, FVector(250.f, 120.f, 60.f)),
        MakeCoordinationSample(EnemyId, CoordinationGuid(0xC3001002u), FVector(1200.f, 0.f, 60.f))};
    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(MemberAId, MakeCoordinationObservation(Samples[0], Samples[1], Samples[2], CoverId));
    Observations.Add(MemberBId, MakeCoordinationObservation(Samples[1], Samples[0], Samples[2], CoverId));
    Tactical->SetCoordinationSubsystem(Coordination);
    Tactical->SetTestOrderPathOverride(true, 750.f);
    Tactical->SetBattalionOrders({MakeCoordinationOrder(
        BattalionId, FVector(1800.f, 0.f, 60.f), EM2TacticalPreference::Aggressive)});

    Coordination->UpdateCoordination(0, CoordinationTestStepSeed, Samples, Observations, Tactical, Combat);
    Tactical->UpdateDecisions(0, CoordinationTestStepSeed, Samples, Observations);
    const FGuid InitialMover = Coordination->GetRole(MemberAId) == EM2CoordinationRole::Mover
        ? MemberAId : MemberBId;
    const FGuid InitialSupport = InitialMover == MemberAId ? MemberBId : MemberAId;

    FM2CombatProjectileEvent MissedShot;
    MissedShot.ProjectileId = CoordinationGuid(0xC3006001u);
    MissedShot.StepIndex = 0;
    MissedShot.ShooterId = InitialSupport;
    MissedShot.PrimaryTargetId = EnemyId;
    MissedShot.Outcome = EM2CombatOutcome::Missed;
    Combat->AppendProjectileForTest(MissedShot);
    TestTrue(TEXT("Fixture contains a miss without damage"), Combat->GetDamageEvents().IsEmpty());

    for (FUnitSimulationSnapshot& Sample : Samples)
    {
        if (Sample.MemberId == InitialMover)
        {
            Sample.Location += FVector(100.f, 0.f, 0.f);
        }
    }
    Coordination->UpdateCoordination(1, CoordinationTestStepSeed + 1u, Samples, Observations, Tactical, Combat);

    TestEqual(TEXT("Actual movement plus a supporting miss completes the pair"),
        Coordination->GetRole(InitialMover), EM2CoordinationRole::FireSupport);
    TestEqual(TEXT("The former supporter takes the next mover role"),
        Coordination->GetRole(InitialSupport), EM2CoordinationRole::Mover);
    const FM2TeamCoordinationSignal* SupportEvidence = Coordination->FindLocalSignal(InitialMover, InitialSupport);
    TestNotNull(TEXT("Pair evidence reaches the local ally signal"), SupportEvidence);
    if (SupportEvidence)
    {
        TestTrue(TEXT("Fire support records a projectile even when it misses"),
            SupportEvidence->bActualFireSupportPreviousStep);
        TestTrue(TEXT("The movement/fire pair is marked complete"),
            SupportEvidence->bPairCompletePreviousStep);
        TestTrue(TEXT("Role swap is tied to completed movement and fire"), SupportEvidence->bRoleSwap);
        TestEqual(TEXT("Missed support projectile is preserved in the signal"),
            SupportEvidence->D1ProjectileId, MissedShot.ProjectileId);
        TestEqual(TEXT("A miss does not fabricate a damage event"),
            SupportEvidence->D1DamageEventId, FGuid());
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2CoordinationCoverLeaseAndLegacyDisableTest,
    "HOMG2.M2.Coordination.CoverLeaseAndLegacyDisable",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2CoordinationCoverLeaseAndLegacyDisableTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create cover lease test world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }

    UM2TeamCoordinationSubsystem* Coordination =
        Wrapper.GetTestWorld()->GetSubsystem<UM2TeamCoordinationSubsystem>();
    UM2TacticalDecisionSubsystem* Tactical =
        Wrapper.GetTestWorld()->GetSubsystem<UM2TacticalDecisionSubsystem>();
    if (!TestNotNull(TEXT("Coordination subsystem exists"), Coordination) ||
        !TestNotNull(TEXT("Tactical subsystem exists"), Tactical) ||
        !TestTrue(TEXT("Configure coordination"), Coordination->Configure(FM2TeamCoordinationConfiguration{})) ||
        !TestTrue(TEXT("Configure tactical scorer"), Tactical->Configure(FM2TacticalConfiguration{})))
    {
        return false;
    }

    const FGuid BattalionId = CoordinationGuid(CoordinationTestBattalion);
    const FGuid MemberAId = CoordinationGuid(CoordinationTestMemberA);
    const FGuid MemberBId = CoordinationGuid(CoordinationTestMemberB);
    const FGuid EnemyId = CoordinationGuid(0xC3000003u);
    const FGuid CoverId = CoordinationGuid(0xC3005001u);
    const FUnitSimulationSnapshot MemberA = MakeCoordinationSample(
        MemberAId, BattalionId, FVector(0.f, 0.f, 60.f), 20.f);
    const FUnitSimulationSnapshot MemberB = MakeCoordinationSample(
        MemberBId, BattalionId, FVector(250.f, 120.f, 60.f), 20.f);
    const FUnitSimulationSnapshot Enemy = MakeCoordinationSample(EnemyId, CoordinationGuid(0xC3001002u),
        FVector(1200.f, 0.f, 60.f));
    TArray<FUnitSimulationSnapshot> Samples{MemberA, MemberB, Enemy};
    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(MemberAId, MakeCoordinationObservation(MemberA, MemberB, Enemy, CoverId));
    Observations.Add(MemberBId, MakeCoordinationObservation(MemberB, MemberA, Enemy, CoverId));
    Tactical->SetCoordinationSubsystem(Coordination);
    Tactical->SetTestOrderPathOverride(true, 2800.f);
    Tactical->SetBattalionOrders({MakeCoordinationOrder(
        BattalionId, FVector(1800.f, 0.f, 60.f), EM2TacticalPreference::Conservative)});

    Coordination->SetTestSharedSignalsEnabled(false);
    Coordination->UpdateCoordination(0, CoordinationTestStepSeed, Samples, Observations, Tactical, nullptr);
    Tactical->UpdateDecisions(0, CoordinationTestStepSeed, Samples, Observations);
    TestTrue(TEXT("Negative control has no shared roles"), Coordination->GetRole(MemberAId) == EM2CoordinationRole::None &&
        Coordination->GetRole(MemberBId) == EM2CoordinationRole::None);
    TestTrue(TEXT("Negative control has no fire eligibility map"), Coordination->GetFireEligibility().IsEmpty());

    const FM2TacticalActionDecision* NegativeA = Tactical->GetDecision(MemberAId);
    const FM2TacticalActionDecision* NegativeB = Tactical->GetDecision(MemberBId);
    if (!TestNotNull(TEXT("Negative-control decisions exist"), NegativeA) ||
        !TestNotNull(TEXT("Negative-control decisions exist"), NegativeB))
    {
        return false;
    }

    TestTrue(TEXT("Legacy C2 selects the shared cover before C3 leases"),
        NegativeA->CoverId == CoverId || NegativeB->CoverId == CoverId);

    Coordination->SetTestSharedSignalsEnabled(true);
    Coordination->UpdateCoordination(1, CoordinationTestStepSeed, Samples, Observations, Tactical, nullptr);
    // The lease owner is authoritative in the coordination map; use it rather than guessing
    // from a previous decision pointer. A competing seeker must not overwrite this owner.
    const FGuid LeaseOwner = Coordination->GetCoverLeaseOwnerForTest(CoverId, 1);
    const FM2TacticalActionDecision* OwnerDecision = LeaseOwner == MemberAId
        ? Tactical->GetDecision(MemberAId) : (LeaseOwner == MemberBId ? Tactical->GetDecision(MemberBId) : nullptr);
    if (!TestTrue(TEXT("Coordination records the first valid cover owner"), LeaseOwner.IsValid()) ||
        !TestNotNull(TEXT("Lease owner has a retained C2 decision"), OwnerDecision) ||
        !TestEqual(TEXT("Lease owner decision still seeks the leased cover"),
            OwnerDecision->CoverId, CoverId) ||
        !TestEqual(TEXT("Lease owner decision remains SeekCover"), OwnerDecision->Action,
            EM2LocalCandidateKind::SeekCover))
    {
        return false;
    }
    const FGuid OtherMember = LeaseOwner == MemberAId ? MemberBId : MemberAId;
    FGuid ObservedOwner;
    TestTrue(TEXT("Short-lived cover lease is visible to the local ally"),
        Coordination->HasActiveCoverLeaseFromLocalAlly(OtherMember, CoverId,
            Observations.FindChecked(OtherMember), 1, ObservedOwner));
    TestEqual(TEXT("Cover lease owner is the previous seeking participant"), ObservedOwner, LeaseOwner);

    Tactical->UpdateDecisions(1, CoordinationTestStepSeed, Samples, Observations);
    const FM2TacticalActionDecision* OtherDecision = Tactical->GetDecision(OtherMember);
    if (TestNotNull(TEXT("Allied decision exists under lease"), OtherDecision))
    {
        const FM2TacticalActionEvaluation* CoverEvaluation =
            FindCoordinationEvaluation(*OtherDecision, EM2LocalCandidateKind::SeekCover, CoverId);
        if (TestNotNull(TEXT("Leased cover remains in C2 evaluation diagnostics"), CoverEvaluation))
        {
            TestFalse(TEXT("A teammate leased cover is retained as an infeasible diagnostic"),
                CoverEvaluation->bFeasible);
            const FM2TacticalScoreComponent* LeaseComponent =
                FindCoordinationComponent(*CoverEvaluation, TEXT("cover_lease"));
            TestNotNull(TEXT("C2 score is materially reduced by local cover lease"), LeaseComponent);
            if (LeaseComponent)
            {
                TestTrue(TEXT("Lease penalty is active"), LeaseComponent->Contribution < 0.f);
            }
        }
    }
    return true;
}

#endif
