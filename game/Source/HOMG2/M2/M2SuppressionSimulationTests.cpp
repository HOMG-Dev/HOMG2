#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2SuppressionSimulation.h"
#include "Tests/AutomationCommon.h"

namespace
{
FGuid SuppressionGuid(const uint32 Index)
{
    return FGuid(0xC400A001u + Index, 0xC400B001u + Index, 0xC400C001u + Index, 0xC400D001u + Index);
}

FUnitSimulationSnapshot MakeSuppressionSample(const FGuid& MemberId, const EUnitTeam Team,
    const FVector& Location, const float Health = 100.f, const float Organization = 100.f)
{
    FUnitSimulationSnapshot Sample;
    Sample.MemberId = MemberId;
    Sample.BattalionId = SuppressionGuid(100 + static_cast<uint32>(Team));
    Sample.Team = Team;
    Sample.Location = Location;
    Sample.CurrentHealth = Health;
    Sample.MaximumHealth = 100.f;
    Sample.CurrentOrganization = Organization;
    Sample.MaximumOrganization = 100.f;
    Sample.Equipment.Kind = EUnitEquipmentKind::DirectFire;
    Sample.Equipment.Damage = 25.f;
    Sample.Equipment.Range = 1400.f;
    Sample.Equipment.Radius = 0.f;
    return Sample;
}

FM2LocalObservedMember MakeSuppressionObserved(const FGuid& MemberId, const EUnitTeam Team,
    const FVector& Location, const FVector& ObserverLocation)
{
    FM2LocalObservedMember Observed;
    Observed.MemberId = MemberId;
    Observed.BattalionId = SuppressionGuid(200 + static_cast<uint32>(Team));
    Observed.Team = Team;
    Observed.Location = Location;
    Observed.Distance = FVector::Dist(ObserverLocation, Location);
    return Observed;
}

FM2LocalCandidate MakeSuppressionCover(const FVector& Location, const FGuid& CoverId,
    const FGuid& ThreatId, const float PathCost)
{
    FM2LocalCandidate Candidate;
    Candidate.Kind = EM2LocalCandidateKind::SeekCover;
    Candidate.Location = Location;
    Candidate.CoverId = CoverId;
    Candidate.RelatedMemberId = ThreatId;
    Candidate.PathCost = PathCost;
    Candidate.bFeasible = true;
    Candidate.bNavigationProjected = true;
    Candidate.bCompletePath = true;
    Candidate.Reason = TEXT("suppression-test-cover");
    return Candidate;
}

FM2LocalUnitObservation MakeSuppressionObservation(const FUnitSimulationSnapshot& Observer,
    const FVector& ThreatLocation, const TArray<FM2LocalCandidate>& Covers,
    const bool bIncludeAlly = false)
{
    FM2LocalUnitObservation Observation;
    Observation.StepIndex = 0;
    Observation.ObserverId = Observer.MemberId;
    Observation.BattalionId = Observer.BattalionId;
    Observation.Team = Observer.Team;
    Observation.ObserverLocation = Observer.Location;
    Observation.ObservationRadius = 3500.f;
    Observation.bSceneBacked = true;

    const EUnitTeam EnemyTeam = Observer.Team == EUnitTeam::Vanguard ? EUnitTeam::Opposition : EUnitTeam::Vanguard;
    Observation.VisibleEnemies.Add(MakeSuppressionObserved(SuppressionGuid(8), EnemyTeam,
        ThreatLocation, Observer.Location));
    if (bIncludeAlly)
    {
        Observation.Allies.Add(MakeSuppressionObserved(SuppressionGuid(9), Observer.Team,
            Observer.Location + FVector(-250.f, 100.f, 0.f), Observer.Location));
    }
    FM2LocalCandidate Hold;
    Hold.Kind = EM2LocalCandidateKind::Hold;
    Hold.Location = Observer.Location;
    Hold.bFeasible = true;
    Hold.bNavigationProjected = true;
    Hold.bCompletePath = true;
    Observation.Candidates.Add(Hold);
    for (const FM2LocalCandidate& Cover : Covers)
    {
        Observation.Candidates.Add(Cover);
    }
    return Observation;
}

FM2CombatDamageEvent MakeReceivedDirectFire(const FGuid& TargetId, const FGuid& ShooterId,
    const int32 StepIndex, const float Damage = 30.f, const int32 EventOrdinal = 0)
{
    FM2CombatDamageEvent Event;
    const uint32 EventIndex = static_cast<uint32>(StepIndex) * 16u + static_cast<uint32>(EventOrdinal);
    Event.DamageEventId = SuppressionGuid(300u + EventIndex);
    Event.ProjectileId = SuppressionGuid(400u + EventIndex);
    Event.StepIndex = StepIndex;
    Event.StepSeed = 0xC4000001u + static_cast<uint32>(StepIndex);
    Event.ShooterId = ShooterId;
    Event.TargetId = TargetId;
    Event.TargetTeam = EUnitTeam::Vanguard;
    Event.WeaponKind = EUnitEquipmentKind::DirectFire;
    Event.ImpactLocation = FVector::ZeroVector;
    Event.Damage = Damage;
    return Event;
}

FM2SuppressionConfiguration MakeTestConfiguration()
{
    FM2SuppressionConfiguration Configuration;
    Configuration.EvidenceWindowSteps = 1;
    Configuration.ThreatRadius = 1800.f;
    Configuration.NearbyFireRadius = 900.f;
    Configuration.PressureWarningThreshold = 0.18f;
    Configuration.RetreatBaseThreshold = 0.55f;
    Configuration.RetreatThresholdJitter = 0.f;
    Configuration.PressureRecoverySteps = 3;
    Configuration.ReorganizeDurationSteps = 8;
    Configuration.ConservativeHoldDurationSteps = 4;
    Configuration.RetreatArrivalTolerance = 50.f;
    Configuration.RecenterPathCostDelta = 30.f;
    return Configuration;
}

void AddCoverCandidates(FM2LocalUnitObservation& Observation, const FGuid& ThreatId,
    const TArray<TPair<FVector, FGuid>>& Covers, const TArray<float>& Costs)
{
    for (int32 Index = 0; Index < Covers.Num(); ++Index)
    {
        Observation.Candidates.Add(MakeSuppressionCover(Covers[Index].Key, Covers[Index].Value,
            ThreatId, Costs[Index]));
    }
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2SuppressionC4StateMachineTest, "HOMG2.M2.SuppressionC4StateMachine",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2SuppressionC4StateMachineTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create C4 suppression world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }

    UM2SuppressionSimulationSubsystem* Suppression =
        Wrapper.GetTestWorld()->GetSubsystem<UM2SuppressionSimulationSubsystem>();
    UM2CombatSimulationSubsystem* Combat =
        Wrapper.GetTestWorld()->GetSubsystem<UM2CombatSimulationSubsystem>();
    if (!TestNotNull(TEXT("Suppression subsystem exists"), Suppression) ||
        !TestNotNull(TEXT("Combat subsystem exists"), Combat) ||
        !TestTrue(TEXT("Configure C4 state machine"), Suppression->Configure(MakeTestConfiguration())))
    {
        return false;
    }

    const FGuid MemberA = SuppressionGuid(1);
    const FGuid MemberB = SuppressionGuid(2);
    const FGuid MemberC = SuppressionGuid(3);
    const FGuid MemberD = SuppressionGuid(4);
    const FGuid Enemy = SuppressionGuid(8);
    const FGuid CoverA = SuppressionGuid(21);
    const FGuid CoverB = SuppressionGuid(22);
    const FGuid CoverC = SuppressionGuid(23);
    const FVector BaseA(0.f, 0.f, 60.f);
    const FVector BaseB(300.f, 0.f, 60.f);
    const FVector BaseC(600.f, 0.f, 60.f);
    const FVector ThreatA(1200.f, 0.f, 60.f);
    const FVector CoverALocation = BaseA + FVector(500.f, -200.f, 0.f);
    const FVector CoverBLocation = BaseA + FVector(700.f, -300.f, 0.f);
    const FVector CoverCLocation = BaseA + FVector(650.f, -350.f, 0.f);

    TArray<FUnitSimulationSnapshot> Samples;
    Samples.Add(MakeSuppressionSample(MemberA, EUnitTeam::Vanguard, BaseA, 70.f, 20.f));
    Samples.Add(MakeSuppressionSample(MemberB, EUnitTeam::Vanguard, BaseB, 100.f, 50.f));
    Samples.Add(MakeSuppressionSample(MemberC, EUnitTeam::Vanguard, BaseC, 100.f, 100.f));
    Samples.Add(MakeSuppressionSample(MemberD, EUnitTeam::Vanguard,
        FVector(900.f, 500.f, 60.f), 100.f, 20.f));

    TMap<FGuid, FM2LocalUnitObservation> Observations;
    TArray<FM2LocalCandidate> InitialCovers;
    InitialCovers.Add(MakeSuppressionCover(CoverALocation, CoverA, Enemy, 500.f));
    InitialCovers.Add(MakeSuppressionCover(CoverBLocation, CoverB, Enemy, 700.f));
    Observations.Add(MemberA, MakeSuppressionObservation(Samples[0], ThreatA, InitialCovers));
    Observations.Add(MemberB, MakeSuppressionObservation(Samples[1], ThreatA, {}));
    TArray<FM2LocalCandidate> CalloutCovers;
    CalloutCovers.Add(MakeSuppressionCover(FVector(1200.f, 300.f, 60.f), CoverC, Enemy, 400.f));
    FM2LocalUnitObservation CalloutObservation = MakeSuppressionObservation(
        Samples[3], FVector(1500.f, 500.f, 60.f), CalloutCovers);
    CalloutObservation.VisibleEnemies.Reset();
    CalloutObservation.bHasLocalOccludedThreat = true;
    FM2LocalEnemyObservation SharedContact;
    SharedContact.Member = MakeSuppressionObserved(
        Enemy, EUnitTeam::Opposition, FVector(1500.f, 500.f, 60.f), Samples[3].Location);
    SharedContact.bSharedByAlly = true;
    SharedContact.LastSeenStep = 0;
    SharedContact.Reason = TEXT("ally-last-seen-callout:test-reporter");
    CalloutObservation.EnemyObservations.Add(SharedContact);
    Observations.Add(MemberD, MoveTemp(CalloutObservation));

    if (!TestTrue(TEXT("Inject real D1 received-fire evidence"),
        Combat->AppendExternalDamageEvent(MakeReceivedDirectFire(MemberA, Enemy, 0))))
    {
        return false;
    }
    if (!TestTrue(TEXT("Inject partial-suppression received D1 evidence"),
        Combat->AppendExternalDamageEvent(MakeReceivedDirectFire(MemberB, Enemy, 0, 10.f, 1))))
    {
        return false;
    }
    if (!TestTrue(TEXT("Inject received fire while threat is only an ally callout"),
        Combat->AppendExternalDamageEvent(MakeReceivedDirectFire(MemberD, Enemy, 0, 50.f, 2))))
    {
        return false;
    }

    Suppression->UpdateState(0, 0xC4000001u, Samples, Observations, Combat, nullptr);
    const FM2SuppressionUnitState* StateA = Suppression->GetUnitState(MemberA);
    const FM2SuppressionUnitState* StateB = Suppression->GetUnitState(MemberB);
    const FM2SuppressionUnitState* StateD = Suppression->GetUnitState(MemberD);
    const FM2PressureDirective* DirectiveA = Suppression->GetDirective(MemberA);
    const FM2PressureDirective* DirectiveB = Suppression->GetDirective(MemberB);
    if (!TestNotNull(TEXT("Member A state exists"), StateA) || !TestNotNull(TEXT("Member B state exists"), StateB) ||
        !TestNotNull(TEXT("Member A directive exists"), DirectiveA) ||
        !TestNotNull(TEXT("Member B directive exists"), DirectiveB))
    {
        return false;
    }
    TestEqual(TEXT("High-pressure member disengages"), StateA->State, EM2PressureState::Disengaging);
    TestEqual(TEXT("Same volley partially leaves another member suppressed"), StateB->State,
        EM2PressureState::Suppressed);
    TestNotNull(TEXT("Occluded-callout member state exists"), StateD);
    if (StateD)
    {
        TestEqual(TEXT("Known last-seen contact and recent fire can trigger retreat without direct sight"),
            StateD->State, EM2PressureState::Disengaging);
        TestEqual(TEXT("Callout retreat chooses a real cover goal"), StateD->RetreatCoverId, CoverC);
    }
    TestTrue(TEXT("Retreat selects the best real cover"), StateA->RetreatCoverId == CoverA);
    TestTrue(TEXT("Retreat directive forces navigation retreat"), DirectiveA->bForceRetreat && DirectiveA->bCanMove);
    TestFalse(TEXT("Retreating member does not fire"), DirectiveA->bCanFire);
    TestTrue(TEXT("Suppressed member holds but can return fire"), DirectiveB->bForceHold && DirectiveB->bCanFire);
    TestEqual(TEXT("Suppression lowers return-fire hit probability"), DirectiveB->HitProbabilityMultiplier,
        0.55f);

    const int32 FirstCoverRevision = StateA->RetreatGoalRevision;
    Samples[0].Location = BaseA;
    Observations.FindChecked(MemberA) = MakeSuppressionObservation(Samples[0], ThreatA, {});
    TArray<FM2LocalCandidate> ReplacementCovers;
    ReplacementCovers.Add(MakeSuppressionCover(CoverBLocation, CoverB, Enemy, 700.f));
    Observations.FindChecked(MemberA) = MakeSuppressionObservation(Samples[0], ThreatA, ReplacementCovers);
    Suppression->UpdateState(1, 0xC4000002u, Samples, Observations, Combat, nullptr);
    StateA = Suppression->GetUnitState(MemberA);
    if (!TestNotNull(TEXT("Replacement cover state exists"), StateA))
    {
        return false;
    }
    TestTrue(TEXT("Disabled cover is replaced by another feasible cover"), StateA->RetreatCoverId == CoverB);
    TestTrue(TEXT("Cover loss revision forces navigation repath"),
        StateA->RetreatGoalRevision > FirstCoverRevision);

    const int32 ReplacementRevision = StateA->RetreatGoalRevision;
    TArray<FM2LocalCandidate> TopologyCovers;
    TopologyCovers.Add(MakeSuppressionCover(CoverBLocation, CoverB, Enemy, 900.f));
    TopologyCovers.Add(MakeSuppressionCover(CoverCLocation, CoverC, Enemy, 650.f));
    Observations.FindChecked(MemberA) = MakeSuppressionObservation(Samples[0], ThreatA, TopologyCovers);
    Suppression->UpdateState(2, 0xC4000003u, Samples, Observations, Combat, nullptr);
    StateA = Suppression->GetUnitState(MemberA);
    if (!TestNotNull(TEXT("Topology reassessment state exists"), StateA))
    {
        return false;
    }
    TestTrue(TEXT("Obstacle path-cost change reselects the current best cover"), StateA->RetreatCoverId == CoverC);
    TestTrue(TEXT("Topology change increments pressure goal revision"),
        StateA->RetreatGoalRevision > ReplacementRevision);

    Samples[0].Location = CoverCLocation;
    const FVector FarThreat(3000.f, 0.f, 60.f);
    TopologyCovers.Reset();
    TopologyCovers.Add(MakeSuppressionCover(CoverCLocation, CoverC, Enemy, 650.f));
    Observations.FindChecked(MemberA) = MakeSuppressionObservation(Samples[0], FarThreat, TopologyCovers);
    Suppression->UpdateState(3, 0xC4000004u, Samples, Observations, Combat, nullptr);
    Suppression->UpdateState(4, 0xC4000005u, Samples, Observations, Combat, nullptr);
    Suppression->UpdateState(5, 0xC4000006u, Samples, Observations, Combat, nullptr);
    StateA = Suppression->GetUnitState(MemberA);
    DirectiveA = Suppression->GetDirective(MemberA);
    if (!TestNotNull(TEXT("Safe-cover state exists"), StateA) || !TestNotNull(TEXT("Safe-cover directive exists"), DirectiveA))
    {
        return false;
    }
    TestEqual(TEXT("Safe pressure decay transitions into bounded reorganization"), StateA->State,
        EM2PressureState::Reorganizing);
    TestTrue(TEXT("Reorganization can move and fire again"), DirectiveA->bCanMove && DirectiveA->bCanFire);
    TestEqual(TEXT("C4 never restores organization"), Samples[0].CurrentOrganization, 20.f);

    const int32 ReorganizeEndStep = StateA->StateEndsStep;
    TestTrue(TEXT("Reorganization has a finite end step"), ReorganizeEndStep > 5);
    for (int32 StepIndex = 6; StepIndex < ReorganizeEndStep; ++StepIndex)
    {
        Suppression->UpdateState(StepIndex, 0xC4001000u + static_cast<uint32>(StepIndex),
            Samples, Observations, Combat, nullptr);
    }
    Suppression->UpdateState(ReorganizeEndStep, 0xC4001000u + static_cast<uint32>(ReorganizeEndStep),
        Samples, Observations, Combat, nullptr);
    StateA = Suppression->GetUnitState(MemberA);
    DirectiveA = Suppression->GetDirective(MemberA);
    if (!TestNotNull(TEXT("Bounded hold state exists"), StateA) ||
        !TestNotNull(TEXT("Bounded hold directive exists"), DirectiveA))
    {
        return false;
    }
    TestEqual(TEXT("Finite reorganization transitions to conservative hold"), StateA->State,
        EM2PressureState::ConservativeHold);
    TestTrue(TEXT("Conservative hold can fire but not move"), DirectiveA->bCanFire && !DirectiveA->bCanMove);
    const int32 HoldEndStep = StateA->StateEndsStep;
    TestTrue(TEXT("Conservative hold also has a finite end step"), HoldEndStep > ReorganizeEndStep);
    for (int32 StepIndex = ReorganizeEndStep + 1; StepIndex <= HoldEndStep; ++StepIndex)
    {
        Suppression->UpdateState(StepIndex, 0xC4001000u + static_cast<uint32>(StepIndex),
            Samples, Observations, Combat, nullptr);
    }
    StateA = Suppression->GetUnitState(MemberA);
    DirectiveA = Suppression->GetDirective(MemberA);
    if (!TestNotNull(TEXT("Post-hold steady state exists"), StateA) ||
        !TestNotNull(TEXT("Post-hold steady directive exists"), DirectiveA))
    {
        return false;
    }
    TestEqual(TEXT("Finite conservative hold returns to steady"), StateA->State, EM2PressureState::Steady);
    TestTrue(TEXT("Steady state can move and fire"), DirectiveA->bCanMove && DirectiveA->bCanFire);

    const int32 ReengageStep = HoldEndStep + 1;
    Samples[0].Location = CoverCLocation;
    Observations.FindChecked(MemberA) = MakeSuppressionObservation(Samples[0],
        CoverCLocation + FVector(1200.f, 0.f, 0.f), TopologyCovers);
    if (!TestTrue(TEXT("Inject re-engagement D1 damage"),
        Combat->AppendExternalDamageEvent(MakeReceivedDirectFire(MemberA, Enemy, ReengageStep, 10.f))))
    {
        return false;
    }
    Suppression->UpdateState(ReengageStep, 0xC4001000u + static_cast<uint32>(ReengageStep),
        Samples, Observations, Combat, nullptr);
    StateA = Suppression->GetUnitState(MemberA);
    if (!TestNotNull(TEXT("Re-engagement state exists"), StateA))
    {
        return false;
    }
    TestEqual(TEXT("Re-engagement can return a steady member to disengaging"), StateA->State,
        EM2PressureState::Disengaging);
    TestEqual(TEXT("Re-engagement does not refill organization"), Samples[0].CurrentOrganization, 20.f);
    TestFalse(TEXT("Organization cannot equal maximum after re-engagement"),
        FMath::IsNearlyEqual(Samples[0].CurrentOrganization, Samples[0].MaximumOrganization));
    TestTrue(TEXT("Transcript contains pressure state transitions"),
        Suppression->GetStateTranscript().Contains(TEXT("Disengaging")) &&
        Suppression->GetStateTranscript().Contains(TEXT("Reorganizing")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2SuppressionContactRecoveryTest,
    "HOMG2.M2.SuppressionContactRecovery", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2SuppressionContactRecoveryTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create contact recovery world"), Wrapper.CreateTestWorld(EWorldType::Game))) return false;
    auto* Suppression = Wrapper.GetTestWorld()->GetSubsystem<UM2SuppressionSimulationSubsystem>();
    auto* Combat = Wrapper.GetTestWorld()->GetSubsystem<UM2CombatSimulationSubsystem>();
    FM2SuppressionConfiguration Config;
    Config.RetreatThresholdJitter = 0.f;
    Config.PressureRecoverySteps = 3;
    Config.EvidenceWindowSteps = 2;
    if (!TestNotNull(TEXT("Combat exists"), Combat) || !TestNotNull(TEXT("Pressure exists"), Suppression) ||
        !TestTrue(TEXT("Configure contact recovery"), Suppression->Configure(Config))) return false;

    const FGuid Member = SuppressionGuid(1);
    const FGuid Other = SuppressionGuid(2);
    const FGuid Enemy = SuppressionGuid(8);
    const FVector Threat(1100.f, 0.f, 60.f);
    const FVector Cover(-400.f, 0.f, 60.f);
    TArray<FUnitSimulationSnapshot> Samples{
        MakeSuppressionSample(Member, EUnitTeam::Vanguard, FVector::ZeroVector, 60.f, 10.f),
        MakeSuppressionSample(Other, EUnitTeam::Vanguard, FVector(150.f, 0.f, 60.f))};
    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(Member, MakeSuppressionObservation(Samples[0], Threat,
        {MakeSuppressionCover(Cover, SuppressionGuid(21), Enemy, 400.f)}));
    Observations.Add(Other, MakeSuppressionObservation(Samples[1], Threat, {}));
    auto& Observer = Observations.FindChecked(Member);
    Observer.LocallyVisibleEnemies = Observer.VisibleEnemies;
    auto Step = [&](int32 Index)
    {
        Suppression->UpdateState(Index, 0xC4000041u + Index, Samples, Observations, Combat, nullptr);
    };
    Step(0);
    TestEqual(TEXT("Exposed member starts withdrawing"), Suppression->GetDirective(Member)->State,
        EM2PressureState::Disengaging);
    TestEqual(TEXT("Intact ally is free to cover the withdrawal"), Suppression->GetDirective(Other)->State,
        EM2PressureState::Steady);
    Samples[0].Location = Observer.ObserverLocation = Cover;
    Observer.AtProtectedApproachCount = 1;
    for (int32 I = 1; I <= 3; ++I) Step(I);
    TestEqual(TEXT("Direct exposure prevents premature recovery"), Suppression->GetDirective(Member)->State,
        EM2PressureState::Disengaging);
    Observer.LocallyVisibleEnemies.Reset();
    FM2CombatProjectileEvent NearMiss;
    NearMiss.ProjectileId = SuppressionGuid(51);
    NearMiss.ShooterId = Enemy;
    NearMiss.ShooterTeam = EUnitTeam::Opposition;
    NearMiss.PrimaryTargetId = Member;
    NearMiss.ShooterLocation = Threat;
    NearMiss.ImpactLocation = Cover;
    NearMiss.StepIndex = 4;
    NearMiss.WeaponKind = EUnitEquipmentKind::DirectFire;
    NearMiss.bSuppressiveFire = true;
    NearMiss.Outcome = EM2CombatOutcome::Missed;
    Combat->AppendProjectileForTest(NearMiss);
    for (int32 I = 4; I <= 7; ++I) Step(I);
    TestEqual(TEXT("Recent incoming fire delays recovery"), Suppression->GetDirective(Member)->State,
        EM2PressureState::Disengaging);
    Step(8);
    TestEqual(TEXT("Sheltered unit regroups despite a teammate still seeing the contact"),
        Suppression->GetDirective(Member)->State, EM2PressureState::Reorganizing);
    Step(9);
    TestEqual(TEXT("A shared contact alone cannot restart retreat"), Suppression->GetDirective(Member)->State,
        EM2PressureState::Reorganizing);

    Suppression->ResetRun();
    Samples[0].CurrentHealth = Samples[0].CurrentOrganization = 100.f;
    Step(4);
    const auto* Directive = Suppression->GetDirective(Member);
    TestEqual(TEXT("Targeted near miss suppresses at cover"), Directive->State, EM2PressureState::Suppressed);
    TestTrue(TEXT("Suppression allows reduced-accuracy return fire"),
        Directive->bCanFire && Directive->HitProbabilityMultiplier == Config.SuppressedAccuracyMultiplier);
    TestEqual(TEXT("Adjacent teammate is not the target"), Suppression->GetDirective(Other)->HitProbabilityMultiplier, 1.f);
    Observer.AtProtectedApproachCount = 0;
    Step(5);
    TestTrue(TEXT("A moving target can still reach shelter"), Suppression->GetDirective(Member)->bCanMove);
    Step(6);
    TestEqual(TEXT("Accuracy recovers as the near miss leaves the evidence window"),
        Suppression->GetDirective(Member)->HitProbabilityMultiplier, 1.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2SuppressionC4NoObservationAndReplayTest,
    "HOMG2.M2.SuppressionC4NoObservationAndReplay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2SuppressionC4NoObservationAndReplayTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create C4 no-observation world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }
    UM2SuppressionSimulationSubsystem* Suppression =
        Wrapper.GetTestWorld()->GetSubsystem<UM2SuppressionSimulationSubsystem>();
    if (!TestNotNull(TEXT("No-observation suppression subsystem exists"), Suppression))
    {
        return false;
    }
    FM2SuppressionConfiguration Configuration = MakeTestConfiguration();
    Configuration.EventRingCapacity = 2;
    if (!TestTrue(TEXT("Configure bounded C4 state machine"), Suppression->Configure(Configuration)))
    {
        return false;
    }

    const FGuid Member = SuppressionGuid(31);
    TArray<FUnitSimulationSnapshot> Samples;
    Samples.Add(MakeSuppressionSample(Member, EUnitTeam::Vanguard, FVector::ZeroVector, 100.f, 40.f));
    TMap<FGuid, FM2LocalUnitObservation> EmptyObservations;

    Suppression->UpdateState(0, 0xC4000101u, Samples, EmptyObservations, nullptr, nullptr);
    const FM2SuppressionUnitState* State = Suppression->GetUnitState(Member);
    const FM2PressureDirective* Directive = Suppression->GetDirective(Member);
    if (!TestNotNull(TEXT("No-observation state exists"), State) ||
        !TestNotNull(TEXT("No-observation directive exists"), Directive))
    {
        return false;
    }
    TestEqual(TEXT("No observation cannot invent pressure or a retreat route"), State->State, EM2PressureState::Steady);
    TestTrue(TEXT("No observation remains action-safe without a fabricated threat"),
        Directive->bCanAct && !Directive->bForceRetreat && !Directive->bForceHold);

    Samples[0].CurrentHealth = 0.f;
    Suppression->UpdateState(1, 0xC4000102u, Samples, EmptyObservations, nullptr, nullptr);
    State = Suppression->GetUnitState(Member);
    Directive = Suppression->GetDirective(Member);
    if (!TestNotNull(TEXT("Incapacitated state exists"), State) || !TestNotNull(TEXT("Incapacitated directive exists"), Directive))
    {
        return false;
    }
    TestEqual(TEXT("Incapacitation enters permanent blocked state"), State->State, EM2PressureState::Incapacitated);
    TestTrue(TEXT("Incapacitated member cannot act or fire"), !Directive->bCanAct && !Directive->bCanFire && !Directive->bCanMove);

    Samples[0].CurrentHealth = 100.f;
    Suppression->UpdateState(2, 0xC4000103u, Samples, EmptyObservations, nullptr, nullptr);
    State = Suppression->GetUnitState(Member);
    TestEqual(TEXT("Incapacitation cannot be bypassed by restoring health"), State->State,
        EM2PressureState::Incapacitated);
    TestTrue(TEXT("Bounded transcript drops old events"), Suppression->GetDroppedEventCount() > 0);

    Suppression->ResetRun();
    TArray<FUnitSimulationSnapshot> ReplaySamples;
    ReplaySamples.Add(MakeSuppressionSample(Member, EUnitTeam::Vanguard, FVector::ZeroVector, 100.f, 40.f));
    Suppression->UpdateState(0, 0xC4000104u, ReplaySamples, EmptyObservations, nullptr, nullptr);
    const uint32 FirstChecksum = Suppression->GetStateChecksum();
    const FString FirstTranscript = Suppression->GetStateTranscript();
    Suppression->ResetRun();
    Suppression->UpdateState(0, 0xC4000104u, ReplaySamples, EmptyObservations, nullptr, nullptr);
    TestEqual(TEXT("Same C4 evidence replay produces identical checksum"), Suppression->GetStateChecksum(), FirstChecksum);
    TestEqual(TEXT("Same C4 evidence replay produces identical transcript"), Suppression->GetStateTranscript(), FirstTranscript);
    return true;
}
#endif
