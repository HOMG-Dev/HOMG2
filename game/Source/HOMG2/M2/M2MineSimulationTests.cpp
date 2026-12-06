#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "Framework/Simulation/UnitModel.h"
#include "HOMG2GameplayTags.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2MineSimulation.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "M2/M2UnitStateResolver.h"
#include "Tests/AutomationCommon.h"

namespace
{
FGuid MineGuid(const uint32 Index)
{
    return FGuid(0xB400A001u + Index, 0xB400B001u + Index, 0xB400C001u + Index, 0xB400D001u + Index);
}

FUnitSpawnDefinition MakeMineDefinition(const FGuid& MemberId, const EUnitTeam Team,
    const FVector& Location, const FGameplayTag& CategoryTag)
{
    FUnitSpawnDefinition Definition;
    Definition.MemberId = MemberId;
    Definition.BattalionId = MineGuid(900);
    Definition.Team = Team;
    Definition.Location = Location;
    Definition.MaximumHealth = 100.f;
    Definition.MaximumOrganization = 100.f;
    Definition.Equipment.Kind = EUnitEquipmentKind::DirectFire;
    Definition.Equipment.Damage = 1.f;
    Definition.Equipment.Range = 1.f;
    Definition.Equipment.Radius = 0.f;
    Definition.TriggerTags.AddTag(CategoryTag);
    return Definition;
}

FM2MineSimulationConfiguration MakeMineConfiguration(const float ApDamage, const float AtDamage)
{
    FM2MineSimulationConfiguration Configuration;
    Configuration.AntiPersonnelDamage = ApDamage;
    Configuration.AntiTankDamage = AtDamage;
    Configuration.AntiPersonnelTriggerRadius = 100.f;
    Configuration.AntiTankTriggerRadius = 130.f;
    Configuration.EventRingCapacity = 64;
    Configuration.DiagnosticRingCapacity = 256;
    return Configuration;
}

bool ConfigureMineFixedStep(UWorld* World, const TArray<FGuid>& Participants,
    UM2MineSimulationSubsystem* MineSimulation, UM2CombatSimulationSubsystem* Combat,
    UM2UnitStateResolverSubsystem* Resolver, const uint32 Seed)
{
    UM2FixedStepSimulation* Simulation = World ? World->GetSubsystem<UM2FixedStepSimulation>() : nullptr;
    if (!Simulation || !MineSimulation || !Combat || !Resolver)
    {
        return false;
    }
    Simulation->SetTestAutomaticTickEnabled(false);
    if (Simulation->IsRunning()) Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
    FString CombatDiagnostic;
    FM2CombatSimulationConfiguration CombatConfiguration;
    CombatConfiguration.DirectFireCooldownSteps = 10;
    CombatConfiguration.AreaEffectCooldownSteps = 10;
    CombatConfiguration.ProjectileRingCapacity = 64;
    CombatConfiguration.DamageRingCapacity = 128;
    CombatConfiguration.DiagnosticRingCapacity = 256;
    if (!MineSimulation->GetSceneService() ||
        !Combat->Configure(MineSimulation->GetSceneService(), CombatConfiguration, &CombatDiagnostic))
    {
        return false;
    }
    if (!Resolver->Configure(FM2UnitStateResolverConfiguration{}))
    {
        return false;
    }
    Simulation->SetLocalObservationSubsystem(nullptr);
    Simulation->SetCombatSimulationSubsystem(Combat);
    Simulation->SetMineSimulationSubsystem(MineSimulation);
    Simulation->SetUnitStateResolverSubsystem(Resolver);
    Simulation->SetParticipantDecisionPolicy([](const FM2ParticipantDecisionInput& Input,
        FM2UnitDecisionIntent& OutIntent)
    {
        OutIntent.Kind = EM2DecisionKind::Hold;
        OutIntent.TargetLocation = Input.Current.Location;
        OutIntent.Reason = TEXT("mine-fixed-step-hold");
    });
    FM2FixedStepConfiguration FixedConfiguration;
    FixedConfiguration.FixedStepSeconds = 0.05f;
    FixedConfiguration.MaxCatchUpStepsPerTick = 1;
    FixedConfiguration.DiagnosticRingCapacity = 128;
    FixedConfiguration.Seed = static_cast<int32>(Seed);
    return Simulation->Configure(FixedConfiguration) && Simulation->StartSimulation(Participants, Seed);
}

bool HasMineDiagnostic(const UM2MineSimulationSubsystem* MineSimulation,
    const EM2MineDiagnosticCode Code)
{
    return MineSimulation->GetDiagnostics().ContainsByPredicate(
        [Code](const FM2MineDiagnostic& Diagnostic) { return Diagnostic.Code == Code; });
}

const FM2UnitStateDamageEvent* FindAppliedMineDamage(const UM2UnitStateResolverSubsystem* Resolver,
    const FGuid& DamageEventId)
{
    return Resolver->GetAppliedEvents().FindByPredicate(
        [&DamageEventId](const FM2UnitStateDamageEvent& Event)
        {
            return Event.DamageEventId == DamageEventId;
        });
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2MineTriggerConsumeReplayTest,
    "HOMG2.M2.MineSimulation.TriggerConsumeExactlyOnceAndReplay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2MineTriggerConsumeReplayTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create mine trigger world"), Wrapper.CreateTestWorld(EWorldType::Game))) return false;
    UWorld* World = Wrapper.GetTestWorld();
    AM2SceneService* Scene = World ? World->SpawnActor<AM2SceneService>() : nullptr;
    UUnitModel* UnitModel = World ? World->GetSubsystem<UUnitModel>() : nullptr;
    UM2CombatSimulationSubsystem* Combat = World ? World->GetSubsystem<UM2CombatSimulationSubsystem>() : nullptr;
    UM2MineSimulationSubsystem* MineSimulation = World ? World->GetSubsystem<UM2MineSimulationSubsystem>() : nullptr;
    UM2UnitStateResolverSubsystem* Resolver = World ? World->GetSubsystem<UM2UnitStateResolverSubsystem>() : nullptr;
    UM2FixedStepSimulation* Simulation = World ? World->GetSubsystem<UM2FixedStepSimulation>() : nullptr;
    if (!TestNotNull(TEXT("Mine scene service"), Scene) || !TestNotNull(TEXT("Mine unit model"), UnitModel) ||
        !TestNotNull(TEXT("Mine combat subsystem"), Combat) || !TestNotNull(TEXT("Mine simulation subsystem"), MineSimulation) ||
        !TestNotNull(TEXT("Mine resolver subsystem"), Resolver) || !TestNotNull(TEXT("Mine fixed step"), Simulation) ||
        !TestTrue(TEXT("Begin mine world"), Wrapper.BeginPlayInTestWorld()))
    {
        return false;
    }

    const FGuid TargetId = MineGuid(1);
    const FUnitSpawnDefinition Definition = MakeMineDefinition(
        TargetId, EUnitTeam::Opposition, FVector::ZeroVector, HOMG2GameplayTags::Unit_Infantry);
    if (!TestTrue(TEXT("Create mine target"), UnitModel->CreateUnit(Definition).IsValid())) return false;
    const uint32 Seed = 0xB4005101u;
    const FGuid MineId = MineGuid(2);
    AM2SceneMine* Mine = Scene->PlaceMine(FVector::ZeroVector, EM2MineKind::AntiPersonnel,
        EUnitTeam::Vanguard, 100.f, MineId);
    if (!TestNotNull(TEXT("Place AP mine"), Mine)) return false;
    FString ConfigureDiagnostic;
    if (!TestTrue(TEXT("Configure mine subsystem"), MineSimulation->Configure(
            Scene, Combat, MakeMineConfiguration(30.f, 50.f), &ConfigureDiagnostic)) ||
        !TestTrue(TEXT("Configure and start mine fixed step"), ConfigureMineFixedStep(
            World, {TargetId}, MineSimulation, Combat, Resolver, Seed)))
    {
        return false;
    }

    Simulation->AdvanceRenderTime(0.05f);
    if (!TestEqual(TEXT("AP mine emits one trigger event"), MineSimulation->GetTriggerEvents().Num(), 1) ||
        !TestEqual(TEXT("AP mine appends one damage event"), Combat->GetDamageEvents().Num(), 1) ||
        !TestEqual(TEXT("AP mine applies one D2 damage event"), Resolver->GetTotalAppliedDamageEvents(), static_cast<int64>(1)) ||
        !TestTrue(TEXT("AP mine consumes its stable actor"), Mine->IsConsumed()) ||
        !TestTrue(TEXT("AP mine shows the triggered effect"), Mine->IsTriggerEffectVisible()) ||
        !TestEqual(TEXT("AP mine event identity matches actor"), MineSimulation->GetTriggerEvents()[0].MineId, MineId) ||
        !TestEqual(TEXT("AP mine damage identity matches event"), MineSimulation->GetTriggerEvents()[0].DamageEventId,
            Combat->GetDamageEvents()[0].DamageEventId) ||
        !TestNotNull(TEXT("AP mine damage reaches D2 applied transcript"),
            FindAppliedMineDamage(Resolver, MineSimulation->GetTriggerEvents()[0].DamageEventId)))
    {
        return false;
    }
    FUnitSimulationSnapshot DamageSnapshot;
    TestTrue(TEXT("AP mine damage remains readable"),
        UnitModel->ReadSimulationUnit(TargetId, DamageSnapshot));
    TestEqual(TEXT("AP mine damage reduces authoritative health"), DamageSnapshot.CurrentHealth, 70.f);
    const uint32 FirstMineChecksum = MineSimulation->GetMineChecksum();
    const FString FirstMineTranscript = MineSimulation->GetMineTranscript();
    const FGuid FirstDamageEventId = Combat->GetDamageEvents()[0].DamageEventId;

    TArray<FUnitSimulationSnapshot> Samples;
    FUnitSimulationSnapshot Sample;
    UnitModel->ReadSimulationUnit(TargetId, Sample);
    Samples.Add(Sample);
    const bool bDuplicateStepRejected = !MineSimulation->ProcessMines(0,
        UM2FixedStepSimulation::ComputeStepSeed(Seed, 0), Samples);
    TestTrue(TEXT("Same fixed step mine re-entry is rejected"), bDuplicateStepRejected);
    TestTrue(TEXT("Same fixed step re-entry records DuplicateStep"),
        HasMineDiagnostic(MineSimulation, EM2MineDiagnosticCode::DuplicateStep));
    TestEqual(TEXT("Same fixed step re-entry cannot append damage"), Combat->GetDamageEvents().Num(), 1);

    Simulation->AdvanceRenderTime(0.05f);
    TestEqual(TEXT("Cross-step overlap cannot retrigger consumed mine"), MineSimulation->GetTriggerEvents().Num(), 1);
    TestEqual(TEXT("Cross-step overlap keeps D2 applied count stable"), Resolver->GetTotalAppliedDamageEvents(),
        static_cast<int64>(1));
    TestEqual(TEXT("Cross-step overlap keeps actor consumed"), Mine->IsConsumed(), true);

    Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
    TestTrue(TEXT("Restore target for same-seed replay"), UnitModel->SetUnitStateForTest(TargetId, 100.f, 100.f));
    TestTrue(TEXT("Same-seed replay starts"), Simulation->StartSimulation({TargetId}, Seed));
    TestFalse(TEXT("Run reset rearms mine visual state"), Mine->IsConsumed());
    TestFalse(TEXT("Run reset hides the mine trigger effect"), Mine->IsTriggerEffectVisible());
    TestEqual(TEXT("Run reset clears mine consumed ledger"), MineSimulation->GetConsumedMineIds().Num(), 0);
    TestEqual(TEXT("Run reset clears mine trigger transcript"), MineSimulation->GetTriggerEvents().Num(), 0);
    TestEqual(TEXT("Run reset clears combat damage queue"), Combat->GetDamageEvents().Num(), 0);
    TestEqual(TEXT("Run reset clears D2 applied ledger"), Resolver->GetTotalAppliedDamageEvents(), static_cast<int64>(0));
    Simulation->AdvanceRenderTime(0.05f);
    TestEqual(TEXT("Same-seed mine checksum is deterministic"), MineSimulation->GetMineChecksum(), FirstMineChecksum);
    TestEqual(TEXT("Same-seed mine transcript is deterministic"), MineSimulation->GetMineTranscript(), FirstMineTranscript);
    TestEqual(TEXT("Same-seed replay triggers one mine event"), MineSimulation->GetTriggerEvents().Num(), 1);
    TestEqual(TEXT("Same-seed replay applies one mine damage once"), Resolver->GetTotalAppliedDamageEvents(),
        static_cast<int64>(1));
    TestEqual(TEXT("Same-seed replay preserves canonical damage identity"),
        Combat->GetDamageEvents()[0].DamageEventId, FirstDamageEventId);
    TestTrue(TEXT("Same-seed replay reconsumes the visual actor exactly once"), Mine->IsConsumed());
    TestTrue(TEXT("Same-seed replay restores the trigger effect"), Mine->IsTriggerEffectVisible());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2MineTagGateAndDeadTriggerTest,
    "HOMG2.M2.MineSimulation.TagGateAtProxyAndDeadTrigger",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2MineTagGateAndDeadTriggerTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create mine tag world"), Wrapper.CreateTestWorld(EWorldType::Game))) return false;
    UWorld* World = Wrapper.GetTestWorld();
    AM2SceneService* Scene = World ? World->SpawnActor<AM2SceneService>() : nullptr;
    UUnitModel* UnitModel = World ? World->GetSubsystem<UUnitModel>() : nullptr;
    UM2CombatSimulationSubsystem* Combat = World ? World->GetSubsystem<UM2CombatSimulationSubsystem>() : nullptr;
    UM2MineSimulationSubsystem* MineSimulation = World ? World->GetSubsystem<UM2MineSimulationSubsystem>() : nullptr;
    UM2UnitStateResolverSubsystem* Resolver = World ? World->GetSubsystem<UM2UnitStateResolverSubsystem>() : nullptr;
    UM2FixedStepSimulation* Simulation = World ? World->GetSubsystem<UM2FixedStepSimulation>() : nullptr;
    if (!Scene || !UnitModel || !Combat || !MineSimulation || !Resolver || !Simulation ||
        !TestTrue(TEXT("Begin mine tag world"), Wrapper.BeginPlayInTestWorld()))
    {
        AddError(TEXT("Mine tag scenario is missing required world services"));
        return false;
    }

    const FGuid ProxyId = MineGuid(20);
    FGameplayTagContainer VehicleProxyTags;
    VehicleProxyTags.AddTag(HOMG2GameplayTags::Unit_VehicleProxy);
    FUnitSpawnDefinition Definition = MakeMineDefinition(
        ProxyId, EUnitTeam::Opposition, FVector::ZeroVector, HOMG2GameplayTags::Unit_VehicleProxy);
    Definition.TriggerTags = VehicleProxyTags;
    if (!TestTrue(TEXT("Create vehicle-proxy trigger unit"), UnitModel->CreateUnit(Definition).IsValid())) return false;

    const FGuid ApMineId = MineGuid(21);
    const FGuid AtMineId = MineGuid(22);
    const FGuid DeadMineId = MineGuid(23);
    AM2SceneMine* ApMine = Scene->PlaceMine(FVector::ZeroVector, EM2MineKind::AntiPersonnel,
        EUnitTeam::Vanguard, 100.f, ApMineId);
    AM2SceneMine* AtMine = Scene->PlaceMine(FVector::ZeroVector, EM2MineKind::AntiTank,
        EUnitTeam::Vanguard, 130.f, AtMineId);
    if (!TestNotNull(TEXT("Place AP mismatch mine"), ApMine) || !TestNotNull(TEXT("Place AT proxy mine"), AtMine))
    {
        return false;
    }
    const uint32 Seed = 0xB4005102u;
    if (!TestTrue(TEXT("Configure mine tag subsystem"), MineSimulation->Configure(
            Scene, Combat, MakeMineConfiguration(20.f, 30.f))) ||
        !TestTrue(TEXT("Start mine tag fixed step"), ConfigureMineFixedStep(
            World, {ProxyId}, MineSimulation, Combat, Resolver, Seed)))
    {
        return false;
    }

    Simulation->AdvanceRenderTime(0.05f);
    if (!TestEqual(TEXT("AT proxy mine triggers once"), MineSimulation->GetTriggerEvents().Num(), 1) ||
        !TestEqual(TEXT("AT proxy event records AntiTank"), MineSimulation->GetTriggerEvents()[0].MineKind,
            EM2MineKind::AntiTank) ||
        !TestTrue(TEXT("AT proxy mine consumes"), AtMine->IsConsumed()) ||
        !TestTrue(TEXT("AP tag mismatch never consumes"), ApMine->IsArmed()) ||
        !TestTrue(TEXT("Tag mismatch is recorded"), HasMineDiagnostic(MineSimulation, EM2MineDiagnosticCode::TagMismatch)))
    {
        return false;
    }

    FGameplayTagContainer InfantryTags;
    InfantryTags.AddTag(HOMG2GameplayTags::Unit_Infantry);
    TestTrue(TEXT("Switch proxy to infantry only"), UnitModel->SetUnitTriggerTagsForTest(ProxyId, InfantryTags));
    Simulation->AdvanceRenderTime(0.05f);
    if (!TestEqual(TEXT("AP mine triggers after tag match"), MineSimulation->GetTriggerEvents().Num(), 2) ||
        !TestEqual(TEXT("Second trigger is AP"), MineSimulation->GetTriggerEvents()[1].MineKind,
            EM2MineKind::AntiPersonnel) ||
        !TestTrue(TEXT("AP mine is consumed after later match"), ApMine->IsConsumed()))
    {
        return false;
    }

    const FVector DeadMineLocation(300.f, 0.f, 0.f);
    AM2SceneMine* DeadMine = Scene->PlaceMine(DeadMineLocation, EM2MineKind::AntiPersonnel,
        EUnitTeam::Vanguard, 100.f, DeadMineId);
    TestNotNull(TEXT("Place dead-trigger mine"), DeadMine);
    TestTrue(TEXT("Place unit in dead-trigger mine volume"), UnitModel->SetUnitLocation(ProxyId, DeadMineLocation));
    TestTrue(TEXT("Set trigger unit incapacitated"), UnitModel->SetUnitStateForTest(ProxyId, 0.f, 0.f));
    Simulation->AdvanceRenderTime(0.05f);
    TestEqual(TEXT("Incapacitated unit does not create a trigger event"), MineSimulation->GetTriggerEvents().Num(), 2);
    TestTrue(TEXT("Dead-trigger mine stays armed"), DeadMine && DeadMine->IsArmed());
    TestTrue(TEXT("Dead trigger is explicitly diagnosed"),
        HasMineDiagnostic(MineSimulation, EM2MineDiagnosticCode::DeadTrigger));
    AM2SceneMine* EventVisual = Scene->FindMineById(MineSimulation->GetTriggerEvents()[0].MineId);
    TestTrue(TEXT("Mine event and actor visual identity remain aligned for AT"),
        EventVisual && EventVisual->IsConsumed());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2MineDeterministicIdentityTest,
    "HOMG2.M2.MineSimulation.DeterministicIdentityAndDefaultConfiguration",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2MineDeterministicIdentityTest::RunTest(const FString&)
{
    const FM2MineSimulationConfiguration Defaults;
    TestEqual(TEXT("AP mine default damage is the reviewed lethal-strike budget"), Defaults.AntiPersonnelDamage, 55.f);
    TestEqual(TEXT("AT mine default damage is the reviewed anti-armor budget"), Defaults.AntiTankDamage, 140.f);
    TestEqual(TEXT("AP mine default trigger radius is the reviewed volume"), Defaults.AntiPersonnelTriggerRadius, 100.f);
    TestEqual(TEXT("AT mine default trigger radius is the reviewed volume"), Defaults.AntiTankTriggerRadius, 130.f);
    const FGameplayTag ExpectedApTag = HOMG2GameplayTags::Unit_Infantry;
    const FGameplayTag ExpectedAtTag = HOMG2GameplayTags::Unit_VehicleProxy;
    TestEqual(TEXT("AP default tag selects infantry"), Defaults.AntiPersonnelUnitTag.ToString(),
        ExpectedApTag.ToString());
    TestEqual(TEXT("AT default tag selects the vehicle proxy"), Defaults.AntiTankUnitTag.ToString(),
        ExpectedAtTag.ToString());

    constexpr int32 TupleCount = 8192;
    TSet<FGuid> EventIds;
    TSet<FGuid> DamageIds;
    TSet<FGuid> AllIds;
    EventIds.Reserve(TupleCount);
    DamageIds.Reserve(TupleCount);
    AllIds.Reserve(TupleCount * 2);
    for (int32 Index = 0; Index < TupleCount; ++Index)
    {
        const FGuid MineId(0xB4400000u + static_cast<uint32>(Index),
            0xB4410000u + static_cast<uint32>(Index * 3),
            0xB4420000u + static_cast<uint32>(Index * 5),
            0xB4430000u + static_cast<uint32>(Index * 7));
        const FGuid UnitId(0xB4500000u + static_cast<uint32>(Index * 11),
            0xB4510000u + static_cast<uint32>(Index * 13),
            0xB4520000u + static_cast<uint32>(Index * 17),
            0xB4530000u + static_cast<uint32>(Index * 19));
        const int32 StepIndex = Index % 97;
        const uint32 Seed = 0xB4600000u + static_cast<uint32>(Index) * 2654435761u;

        const FGuid EventId = UM2MineSimulationSubsystem::ComputeTriggerEventId(
            MineId, StepIndex, Seed, UnitId);
        const FGuid DamageId = UM2MineSimulationSubsystem::ComputeMineDamageEventId(
            MineId, StepIndex, Seed, UnitId);
        TestTrue(TEXT("Mine event ID is valid"), EventId.IsValid());
        TestTrue(TEXT("Mine damage ID is valid"), DamageId.IsValid());
        TestTrue(TEXT("Mine event tuple has no collision"), !EventIds.Contains(EventId));
        TestTrue(TEXT("Mine damage tuple has no collision"), !DamageIds.Contains(DamageId));
        TestTrue(TEXT("Mine event and damage domains do not alias"), !AllIds.Contains(EventId) && !AllIds.Contains(DamageId));
        EventIds.Add(EventId);
        DamageIds.Add(DamageId);
        AllIds.Add(EventId);
        AllIds.Add(DamageId);
    }
    TestEqual(TEXT("Mine identity test covers eight thousand tuples"), EventIds.Num(), TupleCount);
    TestEqual(TEXT("Mine damage identity covers eight thousand tuples"), DamageIds.Num(), TupleCount);
    TestEqual(TEXT("Combined event and damage identity space is collision-free"), AllIds.Num(), TupleCount * 2);

    const FGuid SameMine(0xB4700001u, 0xB4700002u, 0xB4700003u, 0xB4700004u);
    const FGuid SameUnit(0xB4710001u, 0xB4710002u, 0xB4710003u, 0xB4710004u);
    const FGuid DeterministicA = UM2MineSimulationSubsystem::ComputeTriggerEventId(
        SameMine, 17, 0xB4720001u, SameUnit);
    const FGuid DeterministicB = UM2MineSimulationSubsystem::ComputeTriggerEventId(
        SameMine, 17, 0xB4720001u, SameUnit);
    TestEqual(TEXT("Same canonical tuple reproduces the exact 128-bit mine event ID"),
        DeterministicA, DeterministicB);
    TestNotEqual(TEXT("Different step changes the full mine event ID"),
        DeterministicA, UM2MineSimulationSubsystem::ComputeTriggerEventId(
            SameMine, 18, 0xB4720001u, SameUnit));
    TestNotEqual(TEXT("Different seed changes the full mine event ID"),
        DeterministicA, UM2MineSimulationSubsystem::ComputeTriggerEventId(
            SameMine, 17, 0xB4720002u, SameUnit));
    TestNotEqual(TEXT("Different trigger unit changes the full mine event ID"),
        DeterministicA, UM2MineSimulationSubsystem::ComputeTriggerEventId(
            SameMine, 17, 0xB4720001u, FGuid(0xB4710011u, 0xB4710012u, 0xB4710013u, 0xB4710014u)));
    return true;
}

#endif
