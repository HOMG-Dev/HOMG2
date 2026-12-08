#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2LocalPerception.h"
#include "M2/M2SceneService.h"
#include "M2/M2TeamCoordination.h"
#include "M2/M2UnitStateResolver.h"
#include "Tests/AutomationCommon.h"

namespace
{
FGuid D2Guid(uint32 Index)
{
    return FGuid(0xD200A001u + Index, 0xD200B001u + Index, 0xD200C001u + Index, 0xD200D001u + Index);
}

FUnitSpawnDefinition MakeD2Definition(const FGuid& MemberId, const FGuid& BattalionId,
    EUnitTeam Team, const FVector& Location, float Damage = 32.f, float Range = 1200.f)
{
    FUnitSpawnDefinition Definition;
    Definition.MemberId = MemberId;
    Definition.BattalionId = BattalionId;
    Definition.Team = Team;
    Definition.Location = Location;
    Definition.MaximumHealth = 100.f;
    Definition.MaximumOrganization = 100.f;
    Definition.Equipment.Kind = EUnitEquipmentKind::DirectFire;
    Definition.Equipment.Damage = Damage;
    Definition.Equipment.Range = Range;
    Definition.Equipment.HitProbability = 1.f;
    return Definition;
}

FUnitDamageApplication MakeD2Application(uint32 EventIndex, const FGuid& TargetId,
    float HealthDamage, float OrganizationDamage)
{
    FUnitDamageApplication Application;
    Application.DamageEventId = D2Guid(EventIndex);
    Application.TargetId = TargetId;
    Application.HealthDamage = HealthDamage;
    Application.OrganizationDamage = OrganizationDamage;
    return Application;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2UnitStateMassContractTest,
    "HOMG2.M2.UnitState.MassDamageContract",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2UnitStateMassContractTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create unit-state world"), Wrapper.CreateTestWorld(EWorldType::Game))) return false;
    UWorld* World = Wrapper.GetTestWorld();
    UUnitModel* UnitModel = World ? World->GetSubsystem<UUnitModel>() : nullptr;
    UM2UnitStateResolverSubsystem* Resolver = World
        ? World->GetSubsystem<UM2UnitStateResolverSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("Unit-state Mass model"), UnitModel) ||
        !TestNotNull(TEXT("Unit-state resolver"), Resolver))
    {
        return false;
    }

    FM2UnitStateResolverConfiguration InvalidConfiguration;
    InvalidConfiguration.OrganizationLossPerHealthDamage = -1.f;
    FString Diagnostic;
    TestFalse(TEXT("Resolver rejects negative organization loss"),
        Resolver->Configure(InvalidConfiguration, &Diagnostic));
    TestTrue(TEXT("Invalid resolver configuration is diagnosed"), !Diagnostic.IsEmpty());
    TestTrue(TEXT("Configure valid resolver"),
        Resolver->Configure(FM2UnitStateResolverConfiguration{}));

    const FGuid TargetId = D2Guid(1);
    const FGuid BattalionId = D2Guid(2);
    const FUnitSpawnDefinition Definition = MakeD2Definition(
        TargetId, BattalionId, EUnitTeam::Opposition, FVector(0.f, 0.f, 100.f));
    if (!TestTrue(TEXT("Create authoritative damage target"), UnitModel->CreateUnits({Definition})))
    {
        return false;
    }

    FUnitSnapshot SafeBefore;
    TestTrue(TEXT("Read safe condition snapshot"), UnitModel->ReadUnit(TargetId, SafeBefore));
    TestEqual(TEXT("Safe snapshot starts Healthy"), SafeBefore.Condition, EUnitCondition::Healthy);
    TestTrue(TEXT("Live conscious unit is objective-contest eligible"),
        UnitModel->CanParticipateInObjectiveContest(TargetId));

    FUnitDamageApplicationResult Result;
    FUnitDamageApplication InvalidEvent = MakeD2Application(3, TargetId, 10.f, 7.5f);
    InvalidEvent.DamageEventId = FGuid();
    TestFalse(TEXT("Reject invalid stable event id"),
        UnitModel->ApplyAuthoritativeDamage(InvalidEvent, &Result));
    TestEqual(TEXT("Invalid event status"), Result.Status, EUnitDamageApplicationStatus::InvalidEvent);

    FUnitDamageApplication InvalidAmount = MakeD2Application(4, TargetId, 10.f, 7.5f);
    InvalidAmount.OrganizationDamage = -1.f;
    TestFalse(TEXT("Reject negative organization damage"),
        UnitModel->ApplyAuthoritativeDamage(InvalidAmount, &Result));
    TestEqual(TEXT("Invalid damage status"), Result.Status, EUnitDamageApplicationStatus::InvalidDamage);

    const FUnitDamageApplication Wound = MakeD2Application(5, TargetId, 33.f, 24.75f);
    TestTrue(TEXT("Apply first authoritative wound"),
        UnitModel->ApplyAuthoritativeDamage(Wound, &Result));
    TestEqual(TEXT("First damage status"), Result.Status, EUnitDamageApplicationStatus::Applied);
    TestTrue(TEXT("First health damage is exact"), FMath::IsNearlyEqual(Result.HealthAfter, 67.f));
    TestTrue(TEXT("Organization loss is exact"), FMath::IsNearlyEqual(Result.OrganizationAfter, 75.25f));
    TestEqual(TEXT("Safe snapshot becomes Wounded"), Result.ConditionAfter, EUnitCondition::Wounded);

    FUnitSimulationSnapshot AfterWound;
    TestTrue(TEXT("Read post-wound simulation state"), UnitModel->ReadSimulationUnit(TargetId, AfterWound));
    FUnitSnapshot SafeWounded;
    TestTrue(TEXT("Read post-wound safe snapshot"), UnitModel->ReadUnit(TargetId, SafeWounded));
    TestEqual(TEXT("Safe snapshot hides health and exposes Wounded"), SafeWounded.Condition, EUnitCondition::Wounded);
    TestTrue(TEXT("Organization remains below maximum"), AfterWound.CurrentOrganization < AfterWound.MaximumOrganization);

    FUnitDamageApplication Duplicate = Wound;
    Duplicate.HealthDamage = 1.f;
    Duplicate.OrganizationDamage = 0.75f;
    TestFalse(TEXT("Duplicate DamageEventId is rejected"),
        UnitModel->ApplyAuthoritativeDamage(Duplicate, &Result));
    TestEqual(TEXT("Duplicate event status"), Result.Status, EUnitDamageApplicationStatus::DuplicateEvent);
    FUnitSimulationSnapshot AfterDuplicate;
    TestTrue(TEXT("Read duplicate target"), UnitModel->ReadSimulationUnit(TargetId, AfterDuplicate));
    TestEqual(TEXT("Duplicate event does not alter health"), AfterDuplicate.CurrentHealth, AfterWound.CurrentHealth);
    TestEqual(TEXT("Duplicate event does not alter organization"),
        AfterDuplicate.CurrentOrganization, AfterWound.CurrentOrganization);

    const FUnitDamageApplication Critical = MakeD2Application(6, TargetId, 50.f, 37.5f);
    TestTrue(TEXT("Apply second authoritative damage"),
        UnitModel->ApplyAuthoritativeDamage(Critical, &Result));
    TestEqual(TEXT("Second hit leaves Critical condition"), Result.ConditionAfter, EUnitCondition::Critical);

    const FUnitDamageApplication Lethal = MakeD2Application(7, TargetId, 20.f, 15.f);
    TestTrue(TEXT("Apply lethal authoritative damage"),
        UnitModel->ApplyAuthoritativeDamage(Lethal, &Result));
    TestEqual(TEXT("Lethal hit incapacitates"), Result.ConditionAfter, EUnitCondition::Incapacitated);
    TestTrue(TEXT("Lethal hit clamps health to zero"), FMath::IsNearlyZero(Result.HealthAfter));
    FUnitSnapshot SafeIncapacitated;
    TestTrue(TEXT("Read incapacitated safe snapshot"), UnitModel->ReadUnit(TargetId, SafeIncapacitated));
    TestEqual(TEXT("Safe snapshot exposes Incapacitated"), SafeIncapacitated.Condition, EUnitCondition::Incapacitated);
    TestFalse(TEXT("Incapacitated unit is objective-contest ineligible"),
        UnitModel->CanParticipateInObjectiveContest(TargetId));
    TestFalse(TEXT("Stale identity is objective-contest ineligible"),
        UnitModel->CanParticipateInObjectiveContest(D2Guid(999)));

    TestFalse(TEXT("Incapacitated Mass unit rejects movement"),
        UnitModel->SetUnitLocation(TargetId, FVector(100.f, 0.f, 100.f)));

    UnitModel->ResetDamageApplicationLedger();
    TestTrue(TEXT("Test fixture restores conscious state"),
        UnitModel->SetUnitStateForTest(TargetId, 100.f, 100.f));
    TestTrue(TEXT("Same event can apply only after an explicit run-ledger reset"),
        UnitModel->ApplyAuthoritativeDamage(Wound, &Result));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2UnitStateFixedStepTest,
    "HOMG2.M2.UnitState.IncapacitatedFixedStepAndReplay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2UnitStateFixedStepTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create D2 fixed-step world"), Wrapper.CreateTestWorld(EWorldType::Game))) return false;
    UWorld* World = Wrapper.GetTestWorld();
    AM2SceneService* SceneService = World ? World->SpawnActor<AM2SceneService>() : nullptr;
    if (!TestNotNull(TEXT("D2 scene service"), SceneService) ||
        !TestTrue(TEXT("Begin D2 fixed-step world"), Wrapper.BeginPlayInTestWorld()))
    {
        return false;
    }

    UUnitModel* UnitModel = World->GetSubsystem<UUnitModel>();
    UM2FixedStepSimulation* Simulation = World->GetSubsystem<UM2FixedStepSimulation>();
    UM2LocalPerceptionSubsystem* Perception = World->GetSubsystem<UM2LocalPerceptionSubsystem>();
    UM2CombatSimulationSubsystem* Combat = World->GetSubsystem<UM2CombatSimulationSubsystem>();
    UM2TeamCoordinationSubsystem* Coordination = World->GetSubsystem<UM2TeamCoordinationSubsystem>();
    UM2UnitStateResolverSubsystem* Resolver = World->GetSubsystem<UM2UnitStateResolverSubsystem>();
    if (!TestNotNull(TEXT("D2 unit model"), UnitModel) ||
        !TestNotNull(TEXT("D2 fixed-step simulation"), Simulation) ||
        !TestNotNull(TEXT("D2 perception"), Perception) ||
        !TestNotNull(TEXT("D2 combat"), Combat) ||
        !TestNotNull(TEXT("D2 coordination"), Coordination) ||
        !TestNotNull(TEXT("D2 resolver"), Resolver))
    {
        return false;
    }

    const FGuid VanguardId = D2Guid(20);
    const FGuid OppositionId = D2Guid(21);
    const FVector VanguardLocation(0.f, 0.f, 100.f);
    const FVector OppositionLocation(500.f, 0.f, 100.f);
    TArray<FUnitSpawnDefinition> Definitions;
    Definitions.Add(MakeD2Definition(VanguardId, D2Guid(22), EUnitTeam::Vanguard,
        VanguardLocation, 32.f, 1000.f));
    Definitions.Add(MakeD2Definition(OppositionId, D2Guid(23), EUnitTeam::Opposition,
        OppositionLocation, 32.f, 1000.f));
    if (!TestTrue(TEXT("Create D2 pair"), UnitModel->CreateUnits(Definitions))) return false;

    FM2FixedStepConfiguration FixedConfiguration;
    FixedConfiguration.FixedStepSeconds = 0.05f;
    FixedConfiguration.DiagnosticRingCapacity = 64;
    FixedConfiguration.Seed = 0xD2000101;
    TestTrue(TEXT("Configure D2 fixed-step"), Simulation->Configure(FixedConfiguration));
    TestTrue(TEXT("Configure D2 perception"), Perception->Configure(SceneService, 3000.f, 3000.f, 500.f, 600.f));
    FM2CombatSimulationConfiguration CombatConfiguration;
    CombatConfiguration.DirectFireCooldownSteps = 2;
    CombatConfiguration.AreaEffectCooldownSteps = 2;
    CombatConfiguration.ProjectileRingCapacity = 32;
    CombatConfiguration.DamageRingCapacity = 32;
    CombatConfiguration.DiagnosticRingCapacity = 64;
    TestTrue(TEXT("Configure D2 combat"), Combat->Configure(SceneService, CombatConfiguration));
    TestTrue(TEXT("Configure D2 coordination"), Coordination->Configure(FM2TeamCoordinationConfiguration{}));
    Coordination->SetTestSharedSignalsEnabled(false);
    TestTrue(TEXT("Configure D2 resolver"), Resolver->Configure(FM2UnitStateResolverConfiguration{}));
    Simulation->SetLocalObservationSubsystem(Perception);
    Simulation->SetCombatSimulationSubsystem(Combat);
    Simulation->SetCoordinationSubsystem(Coordination);
    Simulation->SetUnitStateResolverSubsystem(Resolver);
    SceneService->RefreshScene();

    int32 PolicyCalls = 0;
    TSet<FGuid> PolicyMemberIds;
    Simulation->SetParticipantDecisionPolicy([&](const FM2ParticipantDecisionInput& Input,
        FM2UnitDecisionIntent& OutIntent)
    {
        ++PolicyCalls;
        PolicyMemberIds.Add(Input.Current.MemberId);
        OutIntent.Kind = EM2DecisionKind::Advance;
        OutIntent.TargetLocation = Input.Current.Location + FVector(25.f, 0.f, 0.f);
        OutIntent.Reason = TEXT("d2-test-move");
    });

    const uint32 Seed = 0xD2000201u;
    TestTrue(TEXT("Start non-lethal D2 seed"),
        Simulation->StartSimulation({VanguardId, OppositionId}, Seed));
    Simulation->AdvanceRenderTime(FixedConfiguration.FixedStepSeconds);
    const FM2FixedStepDiagnostic& LiveStep = Simulation->GetDiagnostics().Last();
    if (Combat->GetDamageEvents().Num() != 2)
    {
        AddInfo(FString::Printf(TEXT("D1/D2 live-step combat evidence: %s"), *Combat->GetCombatTranscript()));
    }
    TestEqual(TEXT("Non-lethal D1 emits two projectiles"), Combat->GetProjectileEvents().Num(), 2);
    TestEqual(TEXT("Non-lethal D1 emits two damage events"), Combat->GetDamageEvents().Num(), 2);
    TestEqual(TEXT("D2 applies both non-lethal events exactly once"),
        Resolver->GetTotalAppliedDamageEvents(), static_cast<int64>(2));
    TestEqual(TEXT("Non-lethal step invokes both living-member policies"), PolicyCalls, 2);

    FUnitSimulationSnapshot VanguardLive;
    FUnitSimulationSnapshot OppositionLive;
    TestTrue(TEXT("Read non-lethal vanguard"), UnitModel->ReadSimulationUnit(VanguardId, VanguardLive));
    TestTrue(TEXT("Read non-lethal opposition"), UnitModel->ReadSimulationUnit(OppositionId, OppositionLive));
    TestTrue(TEXT("Non-lethal health remains readable as wounded"),
        VanguardLive.CurrentHealth > 0.f && VanguardLive.CurrentHealth < VanguardLive.MaximumHealth &&
        OppositionLive.CurrentHealth > 0.f && OppositionLive.CurrentHealth < OppositionLive.MaximumHealth);
    TestTrue(TEXT("Both wounded units retain authoritative contest eligibility"),
        UnitModel->CanParticipateInObjectiveContest(VanguardId) &&
        UnitModel->CanParticipateInObjectiveContest(OppositionId));
    const FM2UnitDecisionIntent* VanguardLiveIntent = LiveStep.Intents.FindByPredicate(
        [VanguardId](const FM2UnitDecisionIntent& Intent) { return Intent.MemberId == VanguardId; });
    const FM2UnitDecisionIntent* OppositionLiveIntent = LiveStep.Intents.FindByPredicate(
        [OppositionId](const FM2UnitDecisionIntent& Intent) { return Intent.MemberId == OppositionId; });
    if (TestNotNull(TEXT("Vanguard live intent exists"), VanguardLiveIntent) &&
        TestNotNull(TEXT("Opposition live intent exists"), OppositionLiveIntent))
    {
        TestTrue(TEXT("Vanguard live intent can contest"), VanguardLiveIntent->bObjectiveContestEligible);
        TestTrue(TEXT("Opposition live intent can contest"), OppositionLiveIntent->bObjectiveContestEligible);
        TestEqual(TEXT("Vanguard live intent moves"), VanguardLiveIntent->CommitState, EM2IntentCommitState::Applied);
        TestEqual(TEXT("Opposition live intent moves"), OppositionLiveIntent->CommitState, EM2IntentCommitState::Applied);
    }
    TestTrue(TEXT("Living units actually move"),
        !VanguardLive.Location.Equals(VanguardLocation, 0.01f) &&
        !OppositionLive.Location.Equals(OppositionLocation, 0.01f));

    Simulation->AdvanceRenderTime(FixedConfiguration.FixedStepSeconds);
    TestEqual(TEXT("Cooldown leaves non-lethal projectile count unchanged"),
        Combat->GetProjectileEvents().Num(), 2);
    TestEqual(TEXT("Two non-lethal DamageEventIds remain exactly-once"),
        Resolver->GetTotalAppliedDamageEvents(), static_cast<int64>(2));
    Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);

    PolicyCalls = 0;
    PolicyMemberIds.Reset();
    TestTrue(TEXT("Restore vanguard before lethal run"),
        UnitModel->SetUnitStateForTest(VanguardId, 100.f, 100.f));
    TestTrue(TEXT("Restore opposition before lethal run"),
        UnitModel->SetUnitStateForTest(OppositionId, 100.f, 100.f));
    FUnitEquipmentProfile LethalEquipment;
    LethalEquipment.Kind = EUnitEquipmentKind::DirectFire;
    LethalEquipment.Damage = 120.f;
    LethalEquipment.Range = 1000.f;
    LethalEquipment.HitProbability = 1.f;
    TestTrue(TEXT("Equip lethal vanguard"), UnitModel->SetUnitEquipment(VanguardId, LethalEquipment));
    TestTrue(TEXT("Equip lethal opposition"), UnitModel->SetUnitEquipment(OppositionId, LethalEquipment));
    FUnitSimulationSnapshot LethalProfileCheck;
    TestTrue(TEXT("Read lethal D1 profile"), UnitModel->ReadSimulationUnit(VanguardId, LethalProfileCheck));
    TestEqual(TEXT("Lethal profile retains authored 100 percent fixture accuracy"),
        LethalProfileCheck.Equipment.HitProbability, 1.f);
    TestTrue(TEXT("Restore vanguard lethal position"), UnitModel->SetUnitLocation(VanguardId, VanguardLocation));
    TestTrue(TEXT("Restore opposition lethal position"), UnitModel->SetUnitLocation(OppositionId, OppositionLocation));
    SceneService->RefreshScene();

    TestTrue(TEXT("Start lethal D2 seed"),
        Simulation->StartSimulation({VanguardId, OppositionId}, Seed));
    Simulation->AdvanceRenderTime(FixedConfiguration.FixedStepSeconds);
    const FM2FixedStepDiagnostic& LethalStep = Simulation->GetDiagnostics().Last();
    if (Combat->GetDamageEvents().Num() != 2)
    {
        AddInfo(FString::Printf(TEXT("D1/D2 lethal-step combat evidence: %s"), *Combat->GetCombatTranscript()));
    }
    TestEqual(TEXT("Lethal D1 emits two projectiles"), Combat->GetProjectileEvents().Num(), 2);
    TestEqual(TEXT("Lethal D1 emits two damage events"), Combat->GetDamageEvents().Num(), 2);
    TestEqual(TEXT("Lethal damage applies exactly once per event"),
        Resolver->GetTotalAppliedDamageEvents(), static_cast<int64>(2));
    TestEqual(TEXT("Lethal step invokes no movement policy"), PolicyCalls, 0);

    FUnitSnapshot VanguardSafe;
    FUnitSnapshot OppositionSafe;
    TestTrue(TEXT("Read vanguard safe condition"), UnitModel->ReadUnit(VanguardId, VanguardSafe));
    TestTrue(TEXT("Read opposition safe condition"), UnitModel->ReadUnit(OppositionId, OppositionSafe));
    TestEqual(TEXT("Vanguard safe condition is Incapacitated"),
        VanguardSafe.Condition, EUnitCondition::Incapacitated);
    TestEqual(TEXT("Opposition safe condition is Incapacitated"),
        OppositionSafe.Condition, EUnitCondition::Incapacitated);
    TestFalse(TEXT("Incapacitated vanguard cannot contest"),
        UnitModel->CanParticipateInObjectiveContest(VanguardId));
    TestFalse(TEXT("Incapacitated opposition cannot contest"),
        UnitModel->CanParticipateInObjectiveContest(OppositionId));
    TestEqual(TEXT("Lethal intent list contains both participants"), LethalStep.Intents.Num(), 2);
    for (const FM2UnitDecisionIntent& Intent : LethalStep.Intents)
    {
        TestEqual(TEXT("Lethal intent is Hold"), Intent.Kind, EM2DecisionKind::Hold);
        TestEqual(TEXT("Lethal intent is skipped"), Intent.CommitState, EM2IntentCommitState::Skipped);
        TestFalse(TEXT("Lethal intent has no contest eligibility"), Intent.bObjectiveContestEligible);
    }
    TestTrue(TEXT("Both lethal intents explicitly deny action"),
        LethalStep.Intents[0].Reason == TEXT("m2_incapacitated_no_action") &&
        LethalStep.Intents[1].Reason == TEXT("m2_incapacitated_no_action"));

    FUnitSimulationSnapshot VanguardDead;
    FUnitSimulationSnapshot OppositionDead;
    TestTrue(TEXT("Read dead vanguard"), UnitModel->ReadSimulationUnit(VanguardId, VanguardDead));
    TestTrue(TEXT("Read dead opposition"), UnitModel->ReadSimulationUnit(OppositionId, OppositionDead));
    TestTrue(TEXT("Incapacitated units do not move in damage step"),
        VanguardDead.Location.Equals(VanguardLocation, 0.01f) &&
        OppositionDead.Location.Equals(OppositionLocation, 0.01f));
    const int64 AppliedAfterLethalFirstStep = Resolver->GetTotalAppliedDamageEvents();
    const uint32 LethalChecksum = Resolver->GetStateChecksum();
    const FString LethalTranscript = Resolver->GetStateTranscript();
    TestFalse(TEXT("Re-resolving the same D1 events applies nothing"),
        Resolver->ResolveDamageEvents(0, Combat->GetDamageEvents()));
    TestEqual(TEXT("Duplicate D1 replay leaves applied count unchanged"),
        Resolver->GetTotalAppliedDamageEvents(), AppliedAfterLethalFirstStep);
    TestTrue(TEXT("Duplicate D1 replay is explicitly diagnosed"),
        Resolver->GetDiagnostics().ContainsByPredicate([](const FM2UnitStateDiagnostic& Diagnostic)
        {
            return Diagnostic.Code == EM2UnitStateDiagnosticCode::DuplicateDamageEvent;
        }));

    Simulation->AdvanceRenderTime(FixedConfiguration.FixedStepSeconds);
    TestEqual(TEXT("Next step emits no projectile from incapacitated shooters"),
        Combat->GetProjectileEvents().Num(), 2);
    TestTrue(TEXT("Both incapacitated shooters are diagnosed"), Combat->GetDiagnostics().ContainsByPredicate(
        [VanguardId](const FM2CombatDiagnostic& Diagnostic)
        {
            return Diagnostic.ShooterId == VanguardId &&
                Diagnostic.Code == EM2CombatDiagnosticCode::ShooterDead;
        }) && Combat->GetDiagnostics().ContainsByPredicate(
        [OppositionId](const FM2CombatDiagnostic& Diagnostic)
        {
            return Diagnostic.ShooterId == OppositionId &&
                Diagnostic.Code == EM2CombatDiagnosticCode::ShooterDead;
        }));
    TestEqual(TEXT("Damage ledger is not cleared between fixed steps"),
        Resolver->GetTotalAppliedDamageEvents(), AppliedAfterLethalFirstStep);
    FUnitSimulationSnapshot VanguardAfterSecond;
    FUnitSimulationSnapshot OppositionAfterSecond;
    TestTrue(TEXT("Read vanguard after second step"), UnitModel->ReadSimulationUnit(VanguardId, VanguardAfterSecond));
    TestTrue(TEXT("Read opposition after second step"), UnitModel->ReadSimulationUnit(OppositionId, OppositionAfterSecond));
    TestTrue(TEXT("Incapacitated units remain stationary on later steps"),
        VanguardAfterSecond.Location.Equals(VanguardLocation, 0.01f) &&
        OppositionAfterSecond.Location.Equals(OppositionLocation, 0.01f));
    Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);

    TestTrue(TEXT("Restore replay vanguard health"),
        UnitModel->SetUnitStateForTest(VanguardId, 100.f, 100.f));
    TestTrue(TEXT("Restore replay opposition health"),
        UnitModel->SetUnitStateForTest(OppositionId, 100.f, 100.f));
    TestTrue(TEXT("Restore replay vanguard position"), UnitModel->SetUnitLocation(VanguardId, VanguardLocation));
    TestTrue(TEXT("Restore replay opposition position"), UnitModel->SetUnitLocation(OppositionId, OppositionLocation));
    SceneService->RefreshScene();
    PolicyCalls = 0;
    PolicyMemberIds.Reset();
    TestTrue(TEXT("Start same lethal D2 seed again"),
        Simulation->StartSimulation({VanguardId, OppositionId}, Seed));
    Simulation->AdvanceRenderTime(FixedConfiguration.FixedStepSeconds);
    TestEqual(TEXT("Same-seed lethal D2 checksum is deterministic"), Resolver->GetStateChecksum(), LethalChecksum);
    TestEqual(TEXT("Same-seed lethal D2 transcript is deterministic"), Resolver->GetStateTranscript(), LethalTranscript);
    TestEqual(TEXT("Replay applies each lethal DamageEventId once"),
        Resolver->GetTotalAppliedDamageEvents(), static_cast<int64>(2));
    TestEqual(TEXT("Replay still invokes no dead-unit policy"), PolicyCalls, 0);
    Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
    return true;
}

#endif
