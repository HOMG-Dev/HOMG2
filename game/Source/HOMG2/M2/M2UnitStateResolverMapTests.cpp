#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "Framework/Simulation/UnitModel.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2LocalPerception.h"
#include "M2/M2SceneService.h"
#include "M2/M2TeamCoordination.h"
#include "M2/M2UnitStateResolver.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
const TCHAR* D2MapPackage = TEXT("/Game/Maps/M2/L_M2_Field");
constexpr float D2FixedStepSeconds = 0.05f;

UWorld* FindD2PIEWorld()
{
    if (!GEngine) return nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (Context.WorldType == EWorldType::PIE && Context.World() && Context.World()->HasBegunPlay())
        {
            return Context.World();
        }
    }
    return nullptr;
}

EFieldUnitCondition ToFieldConditionForD2(const EUnitCondition Condition)
{
    switch (Condition)
    {
    case EUnitCondition::Incapacitated: return EFieldUnitCondition::Incapacitated;
    case EUnitCondition::Critical: return EFieldUnitCondition::Critical;
    case EUnitCondition::Wounded: return EFieldUnitCondition::Wounded;
    default: return EFieldUnitCondition::Healthy;
    }
}

bool FindFieldMemberCondition(const FFieldMatchSnapshot& Snapshot, const FGuid& MemberId,
    EFieldUnitCondition& OutCondition)
{
    for (const FFieldBattalionSnapshot& Battalion : Snapshot.Battalions)
    {
        for (const FFieldMemberSnapshot& Member : Battalion.Members)
        {
            if (Member.Id == MemberId)
            {
                OutCondition = Member.Condition;
                return true;
            }
        }
    }
    return false;
}

FUnitEquipmentProfile MakeD2MapEquipment(EUnitEquipmentKind Kind, float Damage, float Range, float Radius)
{
    FUnitEquipmentProfile Equipment;
    Equipment.Kind = Kind;
    Equipment.Damage = Damage;
    Equipment.Range = Range;
    Equipment.Radius = Radius;
    Equipment.HitProbability = 1.f;
    return Equipment;
}
}

class FD2StartPIECommand final : public IAutomationLatentCommand
{
public:
    explicit FD2StartPIECommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
        EditorPlaySettings = TStrongObjectPtr<ULevelEditorPlaySettings>(
            NewObject<ULevelEditorPlaySettings>(GetTransientPackage()));
        EditorPlaySettings->SetPlayNetMode(PIE_Standalone);
        EditorPlaySettings->SetRunUnderOneProcess(true);
        EditorPlaySettings->SetPlayNumberOfClients(1);

        Params.EditorPlaySettings = EditorPlaySettings.Get();
        Params.GlobalMapOverride = D2MapPackage;
        Params.bAllowOnlineSubsystem = false;
        const FName ServerOptionsProperty(TEXT("AdditionalServerGameOptions"));
        if (FStrProperty* ServerOptions = CastField<FStrProperty>(
            ULevelEditorPlaySettings::StaticClass()->FindPropertyByName(ServerOptionsProperty)))
        {
            ServerOptions->SetPropertyValue_InContainer(EditorPlaySettings.Get(), TEXT("?M2SingleRound"));
        }
    }

    virtual bool Update() override
    {
        if (FPlatformTime::Seconds() - StartTime > 60.0)
        {
            Test.AddError(TEXT("D2 unit-state PIE start timed out"));
            return true;
        }
        if (!bRequested)
        {
            bRequested = true;
            GEditor->RequestPlaySession(Params);
            return false;
        }
        return FindD2PIEWorld() != nullptr;
    }

private:
    FAutomationTestBase& Test;
    TStrongObjectPtr<ULevelEditorPlaySettings> EditorPlaySettings;
    FRequestPlaySessionParams Params;
    double StartTime = 0.0;
    bool bRequested = false;
};

class FD2UnitStatePIEScenarioCommand final : public IAutomationLatentCommand
{
public:
    explicit FD2UnitStatePIEScenarioCommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
    }

    virtual bool Update() override
    {
        if (FPlatformTime::Seconds() - StartTime > 300.0)
        {
            Test.AddError(TEXT("D2 unit-state PIE scenario timed out"));
            return true;
        }
        UWorld* World = FindD2PIEWorld();
        if (!World) return false;
        if (Stage == 0)
        {
            if (!InitializeSubsystems(World)) return true;
            if (!RunSeedScenario(0xD200A001u, 0)) return true;
            Stage = 1;
            return false;
        }
        if (Stage == 1)
        {
            if (!RunSeedScenario(0xD200A002u, 1)) return true;
            Stage = 2;
            return false;
        }
        if (Stage == 2)
        {
            if (!RunSeedScenario(0xD200A003u, 2)) return true;
            Test.TestEqual(TEXT("D2 PIE three seeds produce distinct state checksums"), SeedChecksums.Num(), 3);
            Stage = 3;
            return true;
        }
        return false;
    }

private:
    bool InitializeSubsystems(UWorld* World)
    {
        for (TActorIterator<AM2SceneService> It(World); It; ++It)
        {
            SceneService = *It;
            break;
        }
        GameMode = World->GetAuthGameMode<AFieldGameMode>();
        Session = GameMode ? GameMode->GetMatchSession() : nullptr;
        UnitModel = World->GetSubsystem<UUnitModel>();
        Simulation = World->GetSubsystem<UM2FixedStepSimulation>();
        Perception = World->GetSubsystem<UM2LocalPerceptionSubsystem>();
        Combat = World->GetSubsystem<UM2CombatSimulationSubsystem>();
        Coordination = World->GetSubsystem<UM2TeamCoordinationSubsystem>();
        Resolver = World->GetSubsystem<UM2UnitStateResolverSubsystem>();
        if (!SceneService || !GameMode || !Session || !UnitModel || !Simulation || !Perception ||
            !Combat || !Coordination || !Resolver)
        {
            Test.AddError(TEXT("D2 PIE is missing scene, match, unit, combat, coordination, or resolver subsystems"));
            return false;
        }
        if (GameMode->GetM2MemberIds().IsEmpty() && !GameMode->InitializeM2ForcesForTest())
        {
            Test.AddError(TEXT("D2 PIE could not initialize the 12-unit M2 fixture"));
            return false;
        }
        MemberIds = GameMode->GetM2MemberIds();
        if (!Test.TestEqual(TEXT("D2 PIE runs the full 12-unit fixture"), MemberIds.Num(), 12)) return false;

        Session->Ready();
        Session->StopClock();
        Simulation->SetTestAutomaticTickEnabled(false);
        if (Simulation->IsRunning()) Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);

        FM2FixedStepConfiguration FixedConfiguration;
        FixedConfiguration.FixedStepSeconds = D2FixedStepSeconds;
        FixedConfiguration.MaxCatchUpStepsPerTick = 8;
        FixedConfiguration.DiagnosticRingCapacity = 512;
        FixedConfiguration.Seed = 0xD2000001;
        if (!Simulation->Configure(FixedConfiguration))
        {
            Test.AddError(TEXT("D2 PIE fixed-step configuration failed"));
            return false;
        }
        if (!Perception->Configure(SceneService, 3500.f, 3000.f, 500.f, 600.f))
        {
            Test.AddError(TEXT("D2 PIE perception configuration failed"));
            return false;
        }
        FM2CombatSimulationConfiguration CombatConfiguration;
        CombatConfiguration.DirectFireCooldownSteps = 2;
        CombatConfiguration.AreaEffectCooldownSteps = 2;
        CombatConfiguration.ProjectileRingCapacity = 64;
        CombatConfiguration.DamageRingCapacity = 64;
        CombatConfiguration.DiagnosticRingCapacity = 256;
        if (!Combat->Configure(SceneService, CombatConfiguration) ||
            !Coordination->Configure(FM2TeamCoordinationConfiguration{}) ||
            !Resolver->Configure(FM2UnitStateResolverConfiguration{}))
        {
            Test.AddError(TEXT("D2 PIE combat, coordination, or resolver configuration failed"));
            return false;
        }
        Simulation->ClearNavigationController();
        Simulation->ClearTacticalDecisionSubsystem();
        Simulation->SetLocalObservationSubsystem(Perception);
        Simulation->SetCombatSimulationSubsystem(Combat);
        Simulation->SetCoordinationSubsystem(Coordination);
        Simulation->SetUnitStateResolverSubsystem(Resolver);
        Simulation->SetParticipantDecisionPolicy([](const FM2ParticipantDecisionInput& Input,
            FM2UnitDecisionIntent& OutIntent)
        {
            OutIntent.Kind = EM2DecisionKind::Hold;
            OutIntent.TargetLocation = Input.Current.Location;
            OutIntent.Reason = TEXT("d2-pie-hold");
        });
        SceneService->RefreshScene();

        VanguardIds.Reset();
        OppositionIds.Reset();
        for (const FGuid& MemberId : MemberIds)
        {
            FUnitSimulationSnapshot Unit;
            if (!UnitModel->ReadSimulationUnit(MemberId, Unit))
            {
                Test.AddError(TEXT("D2 PIE cannot read an M2 member"));
                return false;
            }
            (Unit.Team == EUnitTeam::Vanguard ? VanguardIds : OppositionIds).Add(MemberId);
        }
        return Test.TestTrue(TEXT("D2 PIE has six members per team"),
            VanguardIds.Num() == 6 && OppositionIds.Num() == 6);
    }

    bool ResetScenario(const int32 ScenarioIndex)
    {
        if (Simulation->IsRunning()) Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        const bool bVanguardArea = ScenarioIndex == 1;
        const bool bOppositionArea = ScenarioIndex == 2;
        const FVector VanguardCenter(-2500.f, -1200.f, 100.f);
        const FVector OppositionCenter(-1400.f, -1200.f, 100.f);
        auto SetSide = [this](const TArray<FGuid>& Ids, const FVector& Center,
            const bool bUseArea, const float DirectDamage)
        {
            for (int32 Index = 0; Index < Ids.Num(); ++Index)
            {
                const FVector Location = Center + FVector((Index % 2) * 70.f, (Index / 2 - 1) * 130.f, 0.f);
                const FUnitEquipmentProfile Equipment = bUseArea
                    ? MakeD2MapEquipment(EUnitEquipmentKind::AreaEffect, 20.f, 1800.f, 350.f)
                    : MakeD2MapEquipment(EUnitEquipmentKind::DirectFire, DirectDamage, 1400.f, 0.f);
                if (!Test.TestTrue(TEXT("D2 PIE restores Mass health and organization"),
                        UnitModel->SetUnitStateForTest(Ids[Index], 100.f, 100.f)) ||
                    !Test.TestTrue(TEXT("D2 PIE assigns scenario equipment"),
                        UnitModel->SetUnitEquipment(Ids[Index], Equipment)) ||
                    !Test.TestTrue(TEXT("D2 PIE places scenario unit"),
                        UnitModel->SetUnitLocation(Ids[Index], Location)))
                {
                    return false;
                }
            }
            return true;
        };
        if (!SetSide(VanguardIds, VanguardCenter, bVanguardArea, 30.f) ||
            !SetSide(OppositionIds, OppositionCenter, bOppositionArea, 15.f))
        {
            return false;
        }
        SceneService->RefreshScene();
        if (Simulation->IsRunning()) Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        return true;
    }

    bool RunSeedScenario(const uint32 Seed, const int32 ScenarioIndex)
    {
        if (!ResetScenario(ScenarioIndex) || !Test.TestTrue(TEXT("D2 PIE starts fixed-step seed"),
            Simulation->StartSimulation(MemberIds, Seed)))
        {
            return false;
        }
        Simulation->AdvanceRenderTime(D2FixedStepSeconds);
        if (!Test.TestTrue(TEXT("D2 PIE D1 emitted damage events"), !Combat->GetDamageEvents().IsEmpty()) ||
            !Test.TestTrue(TEXT("D2 PIE resolver applied real D1 damage"),
                Resolver->GetTotalAppliedDamageEvents() > 0))
        {
            return false;
        }

        bool bSawDirect = false;
        bool bSawArea = false;
        for (const FM2CombatDamageEvent& Event : Combat->GetDamageEvents())
        {
            bSawDirect = bSawDirect || Event.WeaponKind == EUnitEquipmentKind::DirectFire;
            bSawArea = bSawArea || Event.WeaponKind == EUnitEquipmentKind::AreaEffect;
        }
        bool bHasCoordinationRole = false;
        int32 FireSupportCount = 0;
        for (const FGuid& MemberId : MemberIds)
        {
            bHasCoordinationRole = bHasCoordinationRole || Coordination->GetRole(MemberId) == EM2CoordinationRole::Mover ||
                Coordination->GetRole(MemberId) == EM2CoordinationRole::FireSupport;
            FireSupportCount += Coordination->IsFireEligible(MemberId) ? 1 : 0;
        }
        Test.TestTrue(TEXT("D2 PIE C3 creates real mover/support roles"), bHasCoordinationRole);
        if (ScenarioIndex == 0) Test.TestTrue(TEXT("D2 PIE direct-fire scenario saw direct damage"), bSawDirect);
        if (ScenarioIndex > 0) Test.TestTrue(TEXT("D2 PIE area scenario saw area damage"), bSawArea);

        const FFieldMatchSnapshot FieldSnapshot = Session->GetSnapshot();
        int32 ConditionsChanged = 0;
        for (const FM2UnitStateDamageEvent& Event : Resolver->GetAppliedEvents())
        {
            FUnitSnapshot SafeCondition;
            EFieldUnitCondition FieldCondition;
            if (!UnitModel->ReadUnit(Event.TargetId, SafeCondition) ||
                !FindFieldMemberCondition(FieldSnapshot, Event.TargetId, FieldCondition))
            {
                Test.AddError(TEXT("D2 PIE cannot resolve applied target in authoritative safe snapshots"));
                return false;
            }
            Test.TestEqual(TEXT("D2 PIE M1 condition matches UnitModel safe condition"),
                FieldCondition, ToFieldConditionForD2(SafeCondition.Condition));
            FUnitSimulationSnapshot SimulationSnapshot;
            Test.TestTrue(TEXT("D2 PIE applied target remains readable"),
                UnitModel->ReadSimulationUnit(Event.TargetId, SimulationSnapshot));
            Test.TestTrue(TEXT("D2 PIE hit reduces server-only organization"),
                SimulationSnapshot.CurrentOrganization < SimulationSnapshot.MaximumOrganization);
            if (SafeCondition.Condition != EUnitCondition::Healthy) ++ConditionsChanged;
        }
        Test.TestTrue(TEXT("D2 PIE hit produces readable M1 condition change"), ConditionsChanged > 0);

        const int64 AppliedCount = Resolver->GetTotalAppliedDamageEvents();
        const uint32 StateChecksum = Resolver->GetStateChecksum();
        const FString StateTranscript = Resolver->GetStateTranscript();
        SeedChecksums.Add(StateChecksum);
        UE_LOG(LogTemp, Display,
            TEXT("D2 PIE seed=%u scenario=%d projectiles=%d damage=%d applied=%lld safeConditions=%d fireSupport=%d checksum=%08X"),
            Seed, ScenarioIndex, Combat->GetProjectileEvents().Num(), Combat->GetDamageEvents().Num(),
            AppliedCount, ConditionsChanged, FireSupportCount, StateChecksum);
        const FFieldMatchSnapshot ConditionAfterFirstStep = Session->GetSnapshot();
        Simulation->AdvanceRenderTime(D2FixedStepSeconds);
        Test.TestEqual(TEXT("D2 PIE cooldown keeps applied-event count stable"),
            Resolver->GetTotalAppliedDamageEvents(), AppliedCount);
        const FFieldMatchSnapshot ConditionAfterSecondStep = Session->GetSnapshot();
        for (const FM2UnitStateDamageEvent& Event : Resolver->GetAppliedEvents())
        {
            EFieldUnitCondition BeforeSecond;
            EFieldUnitCondition AfterSecond;
            Test.TestTrue(TEXT("D2 PIE finds applied target before second step"),
                FindFieldMemberCondition(ConditionAfterFirstStep, Event.TargetId, BeforeSecond));
            Test.TestTrue(TEXT("D2 PIE finds applied target after second step"),
                FindFieldMemberCondition(ConditionAfterSecondStep, Event.TargetId, AfterSecond));
            Test.TestEqual(TEXT("D2 PIE cooldown does not restore visible condition"),
                AfterSecond, BeforeSecond);
        }
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);

        if (!ResetScenario(ScenarioIndex) || !Test.TestTrue(TEXT("D2 PIE replays same seed"),
            Simulation->StartSimulation(MemberIds, Seed)))
        {
            return false;
        }
        Simulation->AdvanceRenderTime(D2FixedStepSeconds);
        Test.TestEqual(TEXT("D2 PIE same-seed state checksum is deterministic"),
            Resolver->GetStateChecksum(), StateChecksum);
        Test.TestEqual(TEXT("D2 PIE same-seed state transcript is deterministic"),
            Resolver->GetStateTranscript(), StateTranscript);
        Test.TestEqual(TEXT("D2 PIE replay applies each damage event once"),
            Resolver->GetTotalAppliedDamageEvents(), AppliedCount);
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        return true;
    }

private:
    FAutomationTestBase& Test;
    double StartTime = 0.0;
    int32 Stage = 0;
    AM2SceneService* SceneService = nullptr;
    AFieldGameMode* GameMode = nullptr;
    UFieldMatchSession* Session = nullptr;
    UUnitModel* UnitModel = nullptr;
    UM2FixedStepSimulation* Simulation = nullptr;
    UM2LocalPerceptionSubsystem* Perception = nullptr;
    UM2CombatSimulationSubsystem* Combat = nullptr;
    UM2TeamCoordinationSubsystem* Coordination = nullptr;
    UM2UnitStateResolverSubsystem* Resolver = nullptr;
    TArray<FGuid> MemberIds;
    TArray<FGuid> VanguardIds;
    TArray<FGuid> OppositionIds;
    TSet<uint32> SeedChecksums;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2UnitStateMapTest, "HOMG2.M2.UnitState.MapPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2UnitStateMapTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->PlayWorld)
    {
        AddError(TEXT("Start D2 unit-state PIE test outside PIE"));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(D2MapPackage));
    ADD_LATENT_AUTOMATION_COMMAND(FD2StartPIECommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FD2UnitStatePIEScenarioCommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
