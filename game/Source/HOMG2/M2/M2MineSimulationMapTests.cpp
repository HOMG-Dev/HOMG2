#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Simulation/UnitModel.h"
#include "HOMG2GameplayTags.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2MineSimulation.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "M2/M2UnitStateResolver.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
const TCHAR* B4MapPackage = TEXT("/Game/Maps/M2/L_M2_Field");
constexpr float B4FixedStepSeconds = 0.05f;
constexpr uint32 B4ReplaySeed = 0xB400A401u;

UWorld* FindB4PIEWorld()
{
    if (!GEngine)
    {
        return nullptr;
    }
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (Context.WorldType == EWorldType::PIE && Context.World() && Context.World()->HasBegunPlay())
        {
            return Context.World();
        }
    }
    return nullptr;
}

const FFieldSkillPreview* FindPreview(const FFieldMatchSnapshot& Snapshot, const EFieldSkillType Type,
    const FVector& Location)
{
    return Snapshot.SkillPreviews.FindByPredicate([Type, &Location](const FFieldSkillPreview& Preview)
    {
        return Preview.Type == Type && FVector::DistSquared(Preview.Location, Location) <= 1.f;
    });
}

const FM2CombatDamageEvent* FindCombatDamageById(const UM2CombatSimulationSubsystem* Combat,
    const FGuid& DamageEventId)
{
    return Combat->GetDamageEvents().FindByPredicate([&DamageEventId](const FM2CombatDamageEvent& Event)
    {
        return Event.DamageEventId == DamageEventId;
    });
}

const FM2UnitStateDamageEvent* FindAppliedDamageById(const UM2UnitStateResolverSubsystem* Resolver,
    const FGuid& DamageEventId)
{
    return Resolver->GetAppliedEvents().FindByPredicate([&DamageEventId](const FM2UnitStateDamageEvent& Event)
    {
        return Event.DamageEventId == DamageEventId;
    });
}

bool HasMineMapDiagnostic(const UM2MineSimulationSubsystem* MineSimulation,
    const EM2MineDiagnosticCode Code)
{
    return MineSimulation->GetDiagnostics().ContainsByPredicate(
        [Code](const FM2MineDiagnostic& Diagnostic) { return Diagnostic.Code == Code; });
}
}

class FB4StartPIECommand final : public IAutomationLatentCommand
{
public:
    explicit FB4StartPIECommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
        EditorPlaySettings = TStrongObjectPtr<ULevelEditorPlaySettings>(
            NewObject<ULevelEditorPlaySettings>(GetTransientPackage()));
        EditorPlaySettings->SetPlayNetMode(PIE_Standalone);
        EditorPlaySettings->SetRunUnderOneProcess(true);
        EditorPlaySettings->SetPlayNumberOfClients(1);

        Params.EditorPlaySettings = EditorPlaySettings.Get();
        Params.GlobalMapOverride = B4MapPackage;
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
            Test.AddError(TEXT("B4 mine PIE start timed out"));
            return true;
        }
        if (!bRequested)
        {
            bRequested = true;
            GEditor->RequestPlaySession(Params);
            return false;
        }
        return FindB4PIEWorld() != nullptr;
    }

private:
    FAutomationTestBase& Test;
    TStrongObjectPtr<ULevelEditorPlaySettings> EditorPlaySettings;
    FRequestPlaySessionParams Params;
    double StartTime = 0.0;
    bool bRequested = false;
};

class FB4MinePIEScenarioCommand final : public IAutomationLatentCommand
{
public:
    explicit FB4MinePIEScenarioCommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
    }

    virtual bool Update() override
    {
        if (FPlatformTime::Seconds() - StartTime > 300.0)
        {
            Test.AddError(TEXT("B4 mine PIE scenario timed out"));
            return true;
        }
        UWorld* World = FindB4PIEWorld();
        if (!World)
        {
            return false;
        }
        return RunScenario(World);
    }

private:
    bool RunScenario(UWorld* World)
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
        Combat = World->GetSubsystem<UM2CombatSimulationSubsystem>();
        MineSimulation = World->GetSubsystem<UM2MineSimulationSubsystem>();
        Resolver = World->GetSubsystem<UM2UnitStateResolverSubsystem>();
        if (!SceneService || !GameMode || !Session || !UnitModel || !Simulation || !Combat ||
            !MineSimulation || !Resolver)
        {
            Test.AddError(TEXT("B4 PIE is missing scene, match, unit, simulation, combat, mine, or resolver services"));
            return true;
        }

        Simulation->SetTestAutomaticTickEnabled(false);
        if (!GameMode->InitializeM2ForcesForTest())
        {
            Test.AddError(TEXT("B4 PIE could not initialize the real-map 12-unit fixture"));
            return true;
        }
        const TArray<FGuid>& Participants = GameMode->GetM2MemberIds();
        if (!Test.TestEqual(TEXT("B4 PIE runs the complete 12-unit fixture"), Participants.Num(), 12))
        {
            return true;
        }
        if (Session->GetSnapshot().Phase != EFieldMatchPhase::Deployment)
        {
            Test.AddError(TEXT("B4 PIE expects the deterministic fixture in Deployment"));
            return true;
        }

        const FVector ApLocation(-3500.f, 500.f, 60.f);
        const FVector AtLocation(-3500.f, -500.f, 60.f);
        const FVector MismatchLocation = AtLocation;
        const FVector DeadLocation(-3000.f, 0.f, 60.f);
        Session->SampleControl(TArray<FVector>{ApLocation, AtLocation, DeadLocation}, {});
        if (!CommitMinePreview(EFieldSkillType::AntiPersonnelMine, ApLocation) ||
            !CommitMinePreview(EFieldSkillType::AntiPersonnelMine, MismatchLocation) ||
            !CommitMinePreview(EFieldSkillType::AntiTankMine, AtLocation) ||
            !CommitMinePreview(EFieldSkillType::AntiPersonnelMine, DeadLocation))
        {
            return true;
        }

        const FFieldMatchSnapshot PreviewSnapshot = Session->GetSnapshot();
        const FFieldSkillPreview* ApPreview = FindPreview(PreviewSnapshot, EFieldSkillType::AntiPersonnelMine, ApLocation);
        const FFieldSkillPreview* MismatchPreview = FindPreview(
            PreviewSnapshot, EFieldSkillType::AntiPersonnelMine, MismatchLocation);
        const FFieldSkillPreview* AtPreview = FindPreview(PreviewSnapshot, EFieldSkillType::AntiTankMine, AtLocation);
        const FFieldSkillPreview* DeadPreview = FindPreview(
            PreviewSnapshot, EFieldSkillType::AntiPersonnelMine, DeadLocation);
        if (!Test.TestTrue(TEXT("B4 PIE all mine previews carry stable identities"),
            ApPreview && MismatchPreview && AtPreview && DeadPreview &&
            ApPreview->StableId.IsValid() && MismatchPreview->StableId.IsValid() &&
            AtPreview->StableId.IsValid() && DeadPreview->StableId.IsValid() &&
            ApPreview->StableId != MismatchPreview->StableId && AtPreview->StableId != DeadPreview->StableId))
        {
            return true;
        }
        ApMine = SceneService->FindMineById(ApPreview->StableId);
        MismatchMine = SceneService->FindMineById(MismatchPreview->StableId);
        AtMine = SceneService->FindMineById(AtPreview->StableId);
        DeadMine = SceneService->FindMineById(DeadPreview->StableId);
        if (!Test.TestTrue(TEXT("B4 PIE preview materializes each visual actor by the same stable identity"),
            ApMine && MismatchMine && AtMine && DeadMine &&
            ApMine->GetStableId() == ApPreview->StableId &&
            MismatchMine->GetStableId() == MismatchPreview->StableId &&
            AtMine->GetStableId() == AtPreview->StableId &&
            DeadMine->GetStableId() == DeadPreview->StableId))
        {
            return true;
        }

        TArray<FGuid> VanguardIds;
        TArray<FGuid> OppositionIds;
        for (const FGuid& MemberId : Participants)
        {
            FUnitSimulationSnapshot Unit;
            if (!UnitModel->ReadSimulationUnit(MemberId, Unit))
            {
                Test.AddError(TEXT("B4 PIE cannot read a fixture unit"));
                return true;
            }
            (Unit.Team == EUnitTeam::Vanguard ? VanguardIds : OppositionIds).Add(MemberId);
        }
        if (!Test.TestTrue(TEXT("B4 PIE finds six members per team"),
            VanguardIds.Num() == 6 && OppositionIds.Num() == 6))
        {
            return true;
        }
        ApTargetId = OppositionIds[0];
        AtTargetId = OppositionIds[1];
        DeadTargetId = OppositionIds[2];
        if (!PlaceTarget(ApTargetId, ApLocation, HOMG2GameplayTags::Unit_Infantry, 100.f) ||
            !PlaceTarget(AtTargetId, AtLocation, HOMG2GameplayTags::Unit_VehicleProxy, 100.f) ||
            !PlaceTarget(DeadTargetId, DeadLocation, HOMG2GameplayTags::Unit_Infantry, 100.f) ||
            !Test.TestTrue(TEXT("B4 PIE incapacitates only the dead-trigger target"),
                UnitModel->SetUnitStateForTest(DeadTargetId, 0.f, 0.f)))
        {
            return true;
        }

        FM2CombatSimulationConfiguration CombatConfiguration;
        CombatConfiguration.DirectFireCooldownSteps = 10;
        CombatConfiguration.AreaEffectCooldownSteps = 10;
        CombatConfiguration.ProjectileRingCapacity = 128;
        CombatConfiguration.DamageRingCapacity = 256;
        CombatConfiguration.DiagnosticRingCapacity = 512;
        FM2MineSimulationConfiguration MineConfiguration;
        MineConfiguration.AntiPersonnelDamage = 20.f;
        MineConfiguration.AntiTankDamage = 30.f;
        MineConfiguration.AntiPersonnelTriggerRadius = 100.f;
        MineConfiguration.AntiTankTriggerRadius = 130.f;
        MineConfiguration.EventRingCapacity = 64;
        MineConfiguration.DiagnosticRingCapacity = 256;
        if (!Test.TestTrue(TEXT("B4 PIE configures combat"),
                Combat->Configure(SceneService, CombatConfiguration)) ||
            !Test.TestTrue(TEXT("B4 PIE configures mine simulation"),
                MineSimulation->Configure(SceneService, Combat, MineConfiguration)) ||
            !Test.TestTrue(TEXT("B4 PIE configures D2 resolver"),
                Resolver->Configure(FM2UnitStateResolverConfiguration{})))
        {
            return true;
        }
        FM2FixedStepConfiguration FixedConfiguration;
        FixedConfiguration.FixedStepSeconds = B4FixedStepSeconds;
        FixedConfiguration.MaxCatchUpStepsPerTick = 1;
        FixedConfiguration.DiagnosticRingCapacity = 256;
        FixedConfiguration.Seed = static_cast<int32>(B4ReplaySeed);
        if (!Test.TestTrue(TEXT("B4 PIE configures fixed step"), Simulation->Configure(FixedConfiguration)))
        {
            return true;
        }
        Simulation->ClearNavigationController();
        Simulation->ClearTacticalDecisionSubsystem();
        Simulation->ClearCoordinationSubsystem();
        Simulation->SetLocalObservationSubsystem(nullptr);
        Simulation->SetCombatSimulationSubsystem(Combat);
        Simulation->SetMineSimulationSubsystem(MineSimulation);
        Simulation->SetUnitStateResolverSubsystem(Resolver);
        Simulation->SetParticipantDecisionPolicy([](const FM2ParticipantDecisionInput& Input,
            FM2UnitDecisionIntent& OutIntent)
        {
            OutIntent.Kind = EM2DecisionKind::Hold;
            OutIntent.TargetLocation = Input.Current.Location;
            OutIntent.Reason = TEXT("b4-pie-hold");
        });
        SceneService->RefreshScene();

        if (!Session->Ready())
        {
            Test.AddError(TEXT("B4 PIE could not enter Spectating"));
            return true;
        }
        Session->StopClock();
        if (Simulation->IsRunning())
        {
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        }
        if (!Test.TestTrue(TEXT("B4 PIE starts the seeded real-map simulation"),
            Simulation->StartSimulation(Participants, B4ReplaySeed)))
        {
            return true;
        }
        Simulation->AdvanceRenderTime(B4FixedStepSeconds);
        if (!ValidateFirstStep())
        {
            return true;
        }
        const uint32 FirstChecksum = MineSimulation->GetMineChecksum();
        const FString FirstTranscript = MineSimulation->GetMineTranscript();
        const int32 FirstEventCount = MineSimulation->GetTriggerEvents().Num();
        const int64 FirstAppliedCount = Resolver->GetTotalAppliedDamageEvents();

        Simulation->AdvanceRenderTime(B4FixedStepSeconds);
        Test.TestEqual(TEXT("B4 PIE overlapping next fixed step cannot retrigger consumed mines"),
            MineSimulation->GetTriggerEvents().Num(), FirstEventCount);
        Test.TestEqual(TEXT("B4 PIE overlapping next fixed step cannot reapply mine damage"),
            Resolver->GetTotalAppliedDamageEvents(), FirstAppliedCount);
        Test.TestTrue(TEXT("B4 PIE AP positive mine remains consumed"), ApMine && ApMine->IsConsumed());
        Test.TestTrue(TEXT("B4 PIE AT proxy mine remains consumed"), AtMine && AtMine->IsConsumed());
        Test.TestTrue(TEXT("B4 PIE AP tag-mismatch mine remains armed"), MismatchMine && MismatchMine->IsArmed());
        Test.TestTrue(TEXT("B4 PIE dead-trigger mine remains armed"), DeadMine && DeadMine->IsArmed());

        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        if (!ResetReplayFixture())
        {
            return true;
        }
        // M1 condition mirroring can trigger GameMode's spectating auto-start during reset.
        if (Simulation->IsRunning())
        {
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        }
        if (!Test.TestTrue(TEXT("B4 PIE restarts same-seed scenario"),
                Simulation->StartSimulation(Participants, B4ReplaySeed)))
        {
            return true;
        }
        Test.TestFalse(TEXT("B4 PIE reset rearms AP visual"), ApMine->IsConsumed());
        Test.TestFalse(TEXT("B4 PIE reset hides AP trigger effect"), ApMine->IsTriggerEffectVisible());
        Test.TestFalse(TEXT("B4 PIE reset rearms AT visual"), AtMine->IsConsumed());
        Test.TestFalse(TEXT("B4 PIE reset hides AT trigger effect"), AtMine->IsTriggerEffectVisible());
        Test.TestEqual(TEXT("B4 PIE reset clears combat canonical damage IDs"),
            Combat->GetDamageEvents().Num(), 0);
        Test.TestEqual(TEXT("B4 PIE reset clears D2 applied damage IDs"),
            Resolver->GetTotalAppliedDamageEvents(), static_cast<int64>(0));
        Simulation->AdvanceRenderTime(B4FixedStepSeconds);
        Test.TestEqual(TEXT("B4 PIE same-seed mine checksum is deterministic"),
            MineSimulation->GetMineChecksum(), FirstChecksum);
        Test.TestEqual(TEXT("B4 PIE same-seed mine transcript is deterministic"),
            MineSimulation->GetMineTranscript(), FirstTranscript);
        Test.TestEqual(TEXT("B4 PIE same-seed trigger event count is deterministic"),
            MineSimulation->GetTriggerEvents().Num(), FirstEventCount);
        Test.TestTrue(TEXT("B4 PIE same-seed visual identity remains stable"),
            SceneService->FindMineById(ApPreview->StableId) == ApMine &&
            SceneService->FindMineById(AtPreview->StableId) == AtMine);
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        return true;
    }

    bool CommitMinePreview(const EFieldSkillType Type, const FVector& Location)
    {
        if (!Test.TestTrue(TEXT("B4 PIE starts mine preview selection"),
                Session->BeginSkillSelection(Type).Succeeded()) ||
            !Test.TestTrue(TEXT("B4 PIE commits mine preview"), Session->CommitSkillSelection(Location).Succeeded()))
        {
            return false;
        }
        return true;
    }

    bool PlaceTarget(const FGuid& TargetId, const FVector& Location, const FGameplayTag& CategoryTag,
        const float Health)
    {
        FGameplayTagContainer Tags;
        Tags.AddTag(CategoryTag);
        return Test.TestTrue(TEXT("B4 PIE restores matching target health"),
                UnitModel->SetUnitStateForTest(TargetId, Health, 100.f)) &&
            Test.TestTrue(TEXT("B4 PIE assigns target classification tag"),
                UnitModel->SetUnitTriggerTagsForTest(TargetId, Tags)) &&
            Test.TestTrue(TEXT("B4 PIE moves target into mine volume"),
                UnitModel->SetUnitLocation(TargetId, Location));
    }

    bool ValidateFirstStep()
    {
        if (!Test.TestEqual(TEXT("B4 PIE emits exactly two trigger events"), MineSimulation->GetTriggerEvents().Num(), 2) ||
            !Test.TestEqual(TEXT("B4 PIE consumes exactly two stable mine entities"),
                MineSimulation->GetConsumedMineIds().Num(), 2) ||
            !Test.TestEqual(TEXT("B4 PIE D2 applies exactly two damage events"),
                Resolver->GetTotalAppliedDamageEvents(), static_cast<int64>(2)) ||
            !Test.TestTrue(TEXT("B4 PIE records AP tag mismatch"), HasMineMapDiagnostic(
                MineSimulation, EM2MineDiagnosticCode::TagMismatch)) ||
            !Test.TestTrue(TEXT("B4 PIE records incapacitated trigger gate"), HasMineMapDiagnostic(
                MineSimulation, EM2MineDiagnosticCode::DeadTrigger)) ||
            !Test.TestTrue(TEXT("B4 PIE AP tag-mismatch visual stays armed"), MismatchMine->IsArmed()) ||
            !Test.TestTrue(TEXT("B4 PIE dead-trigger visual stays armed"), DeadMine->IsArmed()))
        {
            return false;
        }

        bool bSawAp = false;
        bool bSawAt = false;
        for (const FM2MineTriggerEvent& Event : MineSimulation->GetTriggerEvents())
        {
            bSawAp |= Event.MineKind == EM2MineKind::AntiPersonnel && Event.TriggeringUnitId == ApTargetId;
            bSawAt |= Event.MineKind == EM2MineKind::AntiTank && Event.TriggeringUnitId == AtTargetId;
            AM2SceneMine* EventVisual = SceneService->FindMineById(Event.MineId);
            const FM2CombatDamageEvent* QueuedDamage = FindCombatDamageById(Combat, Event.DamageEventId);
            const FM2UnitStateDamageEvent* AppliedDamage = FindAppliedDamageById(Resolver, Event.DamageEventId);
            if (!Test.TestTrue(TEXT("B4 PIE trigger event mine identity maps to the consumed visual actor"),
                    EventVisual && EventVisual->GetStableId() == Event.MineId &&
                    EventVisual->IsConsumed() && EventVisual->IsTriggerEffectVisible()) ||
                !Test.TestTrue(TEXT("B4 PIE trigger event damage identity exists in the D1/D2 combat queue"),
                    QueuedDamage && QueuedDamage->ProjectileId == Event.MineId &&
                    QueuedDamage->ShooterId == Event.MineId &&
                    QueuedDamage->TargetId == Event.TriggeringUnitId &&
                    QueuedDamage->StepIndex == Event.StepIndex) ||
                !Test.TestTrue(TEXT("B4 PIE trigger event damage identity reaches D2 Applied"),
                    AppliedDamage && AppliedDamage->ProjectileId == Event.MineId &&
                    AppliedDamage->TargetId == Event.TriggeringUnitId))
            {
                return false;
            }
        }
        if (!Test.TestTrue(TEXT("B4 PIE validates AP and AT proxy trigger paths"), bSawAp && bSawAt))
        {
            return false;
        }

        FUnitSimulationSnapshot ApAfter;
        FUnitSimulationSnapshot AtAfter;
        Test.TestTrue(TEXT("B4 PIE AP target remains readable"), UnitModel->ReadSimulationUnit(ApTargetId, ApAfter));
        Test.TestTrue(TEXT("B4 PIE AT target remains readable"), UnitModel->ReadSimulationUnit(AtTargetId, AtAfter));
        Test.TestEqual(TEXT("B4 PIE AP D2 damage reaches Mass health"), ApAfter.CurrentHealth, 80.f);
        Test.TestEqual(TEXT("B4 PIE AT D2 damage reaches Mass health"), AtAfter.CurrentHealth, 70.f);
        return true;
    }

    bool ResetReplayFixture()
    {
        return PlaceTarget(ApTargetId, FVector(-3500.f, 500.f, 60.f), HOMG2GameplayTags::Unit_Infantry, 100.f) &&
            PlaceTarget(AtTargetId, FVector(-3500.f, -500.f, 60.f), HOMG2GameplayTags::Unit_VehicleProxy, 100.f) &&
            PlaceTarget(DeadTargetId, FVector(-3000.f, 0.f, 60.f), HOMG2GameplayTags::Unit_Infantry, 100.f) &&
            UnitModel->SetUnitStateForTest(DeadTargetId, 0.f, 0.f);
    }

    FAutomationTestBase& Test;
    double StartTime = 0.0;
    AM2SceneService* SceneService = nullptr;
    AFieldGameMode* GameMode = nullptr;
    UFieldMatchSession* Session = nullptr;
    UUnitModel* UnitModel = nullptr;
    UM2FixedStepSimulation* Simulation = nullptr;
    UM2CombatSimulationSubsystem* Combat = nullptr;
    UM2MineSimulationSubsystem* MineSimulation = nullptr;
    UM2UnitStateResolverSubsystem* Resolver = nullptr;
    AM2SceneMine* ApMine = nullptr;
    AM2SceneMine* MismatchMine = nullptr;
    AM2SceneMine* AtMine = nullptr;
    AM2SceneMine* DeadMine = nullptr;
    FGuid ApTargetId;
    FGuid AtTargetId;
    FGuid DeadTargetId;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2MineMapTest, "HOMG2.M2.MineSimulation.MapPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2MineMapTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->PlayWorld)
    {
        AddError(TEXT("Start B4 mine PIE test outside PIE"));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(B4MapPackage));
    ADD_LATENT_AUTOMATION_COMMAND(FB4StartPIECommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FB4MinePIEScenarioCommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
