#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Simulation/UnitModel.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2LocalPerception.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
const TCHAR* D1MapPackage = TEXT("/Game/Maps/M2/L_M2_Field");
constexpr float D1FixedStepSeconds = 0.05f;

UWorld* FindD1PIEWorld()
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

FUnitEquipmentProfile MakeD1Equipment(EUnitEquipmentKind Kind, float Damage, float Range, float Radius,
    float DispersionRadius = 0.f)
{
    FUnitEquipmentProfile Equipment;
    Equipment.Kind = Kind;
    Equipment.Damage = Damage;
    Equipment.Range = Range;
    Equipment.Radius = Radius;
    Equipment.HitProbability = 1.f;
    Equipment.DispersionRadius = DispersionRadius;
    return Equipment;
}

AM2SceneBlocker* SpawnD1Blocker(UWorld* World, const FVector& Location)
{
    // Assets authored with a Static BlockerMesh cannot be moved after registration.
    // Finalize the test actor transform before SpawnActor registers its collision.
    const FTransform Transform(FRotator::ZeroRotator, Location, FVector(0.4f, 4.f, 3.f));
    AM2SceneBlocker* Blocker = World->SpawnActorDeferred<AM2SceneBlocker>(
        AM2SceneBlocker::StaticClass(), Transform, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (Blocker)
    {
        Blocker->SetStableId(FGuid(0xD1B00001u, 0xD1B00002u, 0xD1B00003u, 0xD1B00004u));
        Blocker->SetSceneLabel(TEXT("D1 PIE LOS blocker"));
        Blocker->FinishSpawning(Transform);
    }
    return Blocker;
}

FString MakeD1VisibleIntelTranscript(const FFieldMatchSnapshot& Snapshot)
{
    FString Transcript = FString::Printf(TEXT("count=%d\n"), Snapshot.VisibleIntel.Num());
    for (const FFieldIntelSnapshot& Intel : Snapshot.VisibleIntel)
    {
        Transcript += FString::Printf(TEXT("%.5f,%.5f,%.5f|%s\n"),
            Intel.Location.X, Intel.Location.Y, Intel.Location.Z, *Intel.Label.ToString());
    }
    return Transcript;
}

bool D1HasDiagnostic(const UM2CombatSimulationSubsystem* Combat, EM2CombatDiagnosticCode Code,
    const FGuid& ShooterId = FGuid())
{
    return Combat->GetDiagnostics().ContainsByPredicate([Code, &ShooterId](const FM2CombatDiagnostic& Diagnostic)
    {
        return Diagnostic.Code == Code && (!ShooterId.IsValid() || Diagnostic.ShooterId == ShooterId);
    });
}
}

class FD1StartPIECommand final : public IAutomationLatentCommand
{
public:
    explicit FD1StartPIECommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
        EditorPlaySettings = TStrongObjectPtr<ULevelEditorPlaySettings>(
            NewObject<ULevelEditorPlaySettings>(GetTransientPackage()));
        EditorPlaySettings->SetPlayNetMode(PIE_Standalone);
        EditorPlaySettings->SetRunUnderOneProcess(true);
        EditorPlaySettings->SetPlayNumberOfClients(1);

        Params.EditorPlaySettings = EditorPlaySettings.Get();
        Params.GlobalMapOverride = D1MapPackage;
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
            Test.AddError(TEXT("D1 combat PIE start timed out"));
            return true;
        }
        if (!bRequested)
        {
            bRequested = true;
            GEditor->RequestPlaySession(Params);
            return false;
        }
        return FindD1PIEWorld() != nullptr;
    }

private:
    FAutomationTestBase& Test;
    TStrongObjectPtr<ULevelEditorPlaySettings> EditorPlaySettings;
    FRequestPlaySessionParams Params;
    double StartTime = 0.0;
    bool bRequested = false;
};

class FD1CombatPIEScenarioCommand final : public IAutomationLatentCommand
{
public:
    explicit FD1CombatPIEScenarioCommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
    }

    virtual bool Update() override
    {
        if (FPlatformTime::Seconds() - StartTime > 300.0)
        {
            Test.AddError(TEXT("D1 combat PIE scenario timed out"));
            return true;
        }

        UWorld* World = FindD1PIEWorld();
        if (!World)
        {
            return false;
        }
        if (Stage == 0)
        {
            if (!InitializeSubsystems(World))
            {
                return true;
            }
            if (!RunDirectFireScenario())
            {
                return true;
            }
            Stage = 1;
            return false;
        }
        if (Stage == 1)
        {
            if (!RunAreaEffectScenario())
            {
                return true;
            }
            Stage = 2;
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
        if (!SceneService || !GameMode || !Session || !UnitModel || !Simulation || !Perception || !Combat)
        {
            Test.AddError(TEXT("D1 PIE is missing scene, match, unit, or combat subsystems"));
            return false;
        }

        if (GameMode->GetM2MemberIds().IsEmpty() && !GameMode->InitializeM2ForcesForTest())
        {
            Test.AddError(TEXT("D1 PIE could not initialize the 12-unit M2 fixture"));
            return false;
        }
        MemberIds = GameMode->GetM2MemberIds();
        if (!Test.TestEqual(TEXT("D1 PIE runs the full 12-unit fixture"), MemberIds.Num(), 12))
        {
            return false;
        }

        Simulation->SetTestAutomaticTickEnabled(false);
        if (Simulation->IsRunning())
        {
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        }
        FM2FixedStepConfiguration FixedConfiguration;
        FixedConfiguration.FixedStepSeconds = D1FixedStepSeconds;
        FixedConfiguration.MaxCatchUpStepsPerTick = 8;
        FixedConfiguration.DiagnosticRingCapacity = 256;
        FixedConfiguration.Seed = 0x0D100001;
        if (!Simulation->Configure(FixedConfiguration))
        {
            Test.AddError(TEXT("D1 PIE fixed-step configuration failed"));
            return false;
        }

        if (!Perception->Configure(SceneService, 3500.f, 3000.f, 500.f, 600.f))
        {
            Test.AddError(TEXT("D1 PIE local perception configuration failed"));
            return false;
        }
        FM2CombatSimulationConfiguration CombatConfiguration;
        CombatConfiguration.DirectFireCooldownSteps = 3;
        CombatConfiguration.AreaEffectCooldownSteps = 2;
        CombatConfiguration.ProjectileRingCapacity = 64;
        CombatConfiguration.DamageRingCapacity = 64;
        CombatConfiguration.DiagnosticRingCapacity = 256;
        if (!Combat->Configure(SceneService, CombatConfiguration))
        {
            Test.AddError(TEXT("D1 PIE combat configuration failed"));
            return false;
        }

        Simulation->ClearNavigationController();
        Simulation->ClearTacticalDecisionSubsystem();
        Simulation->ClearCoordinationSubsystem();
        Simulation->ClearParticipantDecisionPolicy();
        Simulation->SetLocalObservationSubsystem(Perception);
        Simulation->SetCombatSimulationSubsystem(Combat);
        // D1 PIE isolates combat-event resolution. Mass damage is D2 and would otherwise
        // make this legacy contract observe post-damage health.
        Simulation->ClearUnitStateResolverSubsystem();
        SceneService->RefreshScene();

        VanguardIds.Reset();
        OppositionIds.Reset();
        for (const FGuid& MemberId : MemberIds)
        {
            FUnitSimulationSnapshot Unit;
            if (!UnitModel->ReadSimulationUnit(MemberId, Unit))
            {
                Test.AddError(FString::Printf(TEXT("D1 PIE cannot read unit %s"),
                    *MemberId.ToString(EGuidFormats::Short)));
                return false;
            }
            (Unit.Team == EUnitTeam::Vanguard ? VanguardIds : OppositionIds).Add(MemberId);
        }
        if (!Test.TestTrue(TEXT("D1 PIE has at least two units per team"), VanguardIds.Num() >= 2 && OppositionIds.Num() >= 2))
        {
            return false;
        }
        return true;
    }

    bool SetAllUnitsForScenario(const TMap<FGuid, FVector>& Locations,
        const TMap<FGuid, FUnitEquipmentProfile>& Equipment)
    {
        for (int32 Index = 0; Index < MemberIds.Num(); ++Index)
        {
            const FGuid& MemberId = MemberIds[Index];
            const FVector* Location = Locations.Find(MemberId);
            const FUnitEquipmentProfile* UnitEquipment = Equipment.Find(MemberId);
            if (!Location)
            {
                Test.AddError(FString::Printf(TEXT("D1 PIE missing scenario location for %s"),
                    *MemberId.ToString(EGuidFormats::Short)));
                return false;
            }
            if (!Test.TestTrue(TEXT("D1 PIE restore Mass health"),
                UnitModel->SetHealth(MemberId, 100.f)) ||
                !Test.TestTrue(TEXT("D1 PIE place deterministic unit"),
                    UnitModel->SetUnitLocation(MemberId, *Location)))
            {
                return false;
            }
            if (UnitEquipment && !Test.TestTrue(TEXT("D1 PIE assign deterministic equipment"),
                UnitModel->SetUnitEquipment(MemberId, *UnitEquipment)))
            {
                return false;
            }
        }
        SceneService->RefreshScene();
        return true;
    }

    bool StartD1Simulation(uint32 Seed)
    {
        if (Simulation->IsRunning())
        {
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        }
        if (!Test.TestTrue(TEXT("D1 PIE starts fixed-step simulation"),
            Simulation->StartSimulation(MemberIds, Seed)))
        {
            return false;
        }
        return true;
    }

    void AdvanceD1Steps(int32 Count)
    {
        for (int32 Step = 0; Step < Count && Simulation->IsRunning(); ++Step)
        {
            Simulation->AdvanceRenderTime(D1FixedStepSeconds);
        }
    }

    bool RunDirectFireScenario()
    {
        const FGuid Shooter = VanguardIds[0];
        const FGuid Friendly = VanguardIds[1];
        const FGuid Target = OppositionIds[0];
        const FGuid OtherEnemy = OppositionIds[1];
        TMap<FGuid, FVector> Locations;
        TMap<FGuid, FUnitEquipmentProfile> Equipment;
        for (int32 Index = 0; Index < VanguardIds.Num(); ++Index)
        {
            Locations.Add(VanguardIds[Index], FVector(3800.f, 2600.f + Index * 300.f, 100.f));
            Equipment.Add(VanguardIds[Index], MakeD1Equipment(EUnitEquipmentKind::DirectFire, 1.f, 10.f, 0.f));
        }
        for (int32 Index = 0; Index < OppositionIds.Num(); ++Index)
        {
            Locations.Add(OppositionIds[Index], FVector(-3800.f, 2600.f + Index * 300.f, 100.f));
            Equipment.Add(OppositionIds[Index], MakeD1Equipment(EUnitEquipmentKind::DirectFire, 1.f, 10.f, 0.f));
        }
        Locations.FindOrAdd(Shooter) = FVector(-2500.f, -1200.f, 100.f);
        Locations.FindOrAdd(Friendly) = FVector(-2600.f, -900.f, 100.f);
        Locations.FindOrAdd(Target) = FVector(-1400.f, -1200.f, 100.f);
        // Keep this second enemy outside the 3500uu perception radius so a blocked
        // Target observation reports NoTarget instead of being replaced by an out-of-range enemy.
        Locations.FindOrAdd(OtherEnemy) = FVector(-3800.f, 2600.f, 100.f);
        Equipment.FindOrAdd(Shooter) = MakeD1Equipment(EUnitEquipmentKind::DirectFire, 25.f, 1200.f, 0.f);

        const FString VisibleIntelBefore = MakeD1VisibleIntelTranscript(Session->GetSnapshot());
        if (!SetAllUnitsForScenario(Locations, Equipment))
        {
            return false;
        }

        FM2CombatSimulationConfiguration DirectConfiguration = Combat->GetConfiguration();
        DirectConfiguration.DirectFireCooldownSteps = 3;
        DirectConfiguration.AreaEffectCooldownSteps = 2;
        if (!Combat->Configure(SceneService, DirectConfiguration))
        {
            Test.AddError(TEXT("D1 PIE direct-fire combat reconfiguration failed"));
            return false;
        }
        if (!StartD1Simulation(0x0D100101u))
        {
            return false;
        }
        FUnitSimulationSnapshot TargetBefore;
        if (!Test.TestTrue(TEXT("D1 PIE reads target health before combat"),
            UnitModel->ReadSimulationUnit(Target, TargetBefore)))
        {
            return false;
        }

        AdvanceD1Steps(1);
        if (!Test.TestEqual(TEXT("D1 PIE clear LOS emits one direct projectile"),
            Combat->GetProjectileEvents().Num(), 1) ||
            !Test.TestEqual(TEXT("D1 PIE clear LOS emits one damage event"),
                Combat->GetDamageEvents().Num(), 1))
        {
            return false;
        }
        const FM2CombatProjectileEvent& DirectHit = Combat->GetProjectileEvents()[0];
        Test.TestEqual(TEXT("D1 PIE direct impact targets the visible opposition unit"),
            DirectHit.PrimaryTargetId, Target);
        Test.TestEqual(TEXT("D1 PIE direct fire resolves as hit"), DirectHit.Outcome, EM2CombatOutcome::Hit);
        Test.TestEqual(TEXT("D1 PIE direct damage equals equipment"),
            Combat->GetDamageEvents()[0].Damage, 25.f);

        AdvanceD1Steps(2);
        Test.TestEqual(TEXT("D1 PIE cooldown suppresses two fixed steps"),
            Combat->GetProjectileEvents().Num(), 1);
        Test.TestTrue(TEXT("D1 PIE cooldown is explicitly diagnosed"),
            D1HasDiagnostic(Combat, EM2CombatDiagnosticCode::Cooldown, Shooter));

        AM2SceneBlocker* Blocker = SpawnD1Blocker(WorldFromSimulation(), FVector(-1950.f, -1200.f, 180.f));
        if (!Test.TestNotNull(TEXT("D1 PIE spawns a real LOS blocker"), Blocker))
        {
            return false;
        }
        SceneService->RefreshScene();
        FM2SceneLineOfSightResult BlockerPreflight;
        Test.TestTrue(TEXT("D1 PIE blocker preflight LOS query succeeds"),
            SceneService->QueryLineOfSight(Locations.FindChecked(Shooter) + FVector(0.f, 0.f, 60.f),
                Locations.FindChecked(Target) + FVector(0.f, 0.f, 60.f), BlockerPreflight));
        Test.TestTrue(TEXT("D1 PIE blocker preflight LOS is blocked"), BlockerPreflight.bBlocked);
        Test.TestEqual(TEXT("D1 PIE blocker preflight preserves the scene GUID"),
            BlockerPreflight.BlockingSceneId, Blocker->GetStableId());
        AdvanceD1Steps(1);
        Test.TestEqual(TEXT("D1 PIE perception and combat both omit an occluded target"),
            Combat->GetProjectileEvents().Num(), 1);
        Test.TestTrue(TEXT("D1 PIE occlusion is explicitly diagnosed as no target"),
            D1HasDiagnostic(Combat, EM2CombatDiagnosticCode::NoTarget, Shooter));
        Blocker->Destroy();
        SceneService->RefreshScene();

        AM2SceneWire* Wire = SceneService->PlaceWire(FVector(-1950.f, -1200.f, 180.f),
            FVector(20.f, 300.f, 100.f), FRotator::ZeroRotator,
            FGuid(0xD1A10001u, 0xD1A10002u, 0xD1A10003u, 0xD1A10004u));
        if (!Test.TestNotNull(TEXT("D1 PIE places an active wire across LOS"), Wire))
        {
            return false;
        }
        SceneService->RefreshScene();
        AdvanceD1Steps(1);
        Test.TestEqual(TEXT("D1 PIE cooldown boundary permits a wire-crossing shot"),
            Combat->GetProjectileEvents().Num(), 2);
        Test.TestEqual(TEXT("D1 PIE active wire is not a hard combat blocker"),
            Combat->GetProjectileEvents()[1].Outcome, EM2CombatOutcome::Hit);
        Test.TestEqual(TEXT("D1 PIE wire-crossing hit emits damage"),
            Combat->GetDamageEvents().Num(), 2);

        FUnitSimulationSnapshot TargetAfter;
        Test.TestTrue(TEXT("D1 PIE reads target health after combat"),
            UnitModel->ReadSimulationUnit(Target, TargetAfter));
        Test.TestEqual(TEXT("D1 PIE combat events leave Mass health unchanged"),
            TargetAfter.CurrentHealth, TargetBefore.CurrentHealth);
        Test.TestEqual(TEXT("D1 PIE combat never writes VisibleIntel"),
            MakeD1VisibleIntelTranscript(Session->GetSnapshot()), VisibleIntelBefore);

        SceneService->RemoveWire(Wire->GetStableId(), true);
        SceneService->RefreshScene();
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        return true;
    }

    bool RunAreaEffectScenario()
    {
        const FGuid Shooter = OppositionIds[0];
        const FGuid OppFriendly = OppositionIds[1];
        const FGuid CenterTarget = VanguardIds[0];
        const FGuid NearTarget = VanguardIds[1];
        TMap<FGuid, FVector> Locations;
        TMap<FGuid, FUnitEquipmentProfile> Equipment;
        for (int32 Index = 0; Index < VanguardIds.Num(); ++Index)
        {
            Locations.Add(VanguardIds[Index], FVector(3800.f, 2600.f + Index * 300.f, 100.f));
            Equipment.Add(VanguardIds[Index], MakeD1Equipment(EUnitEquipmentKind::DirectFire, 1.f, 10.f, 0.f));
        }
        for (int32 Index = 0; Index < OppositionIds.Num(); ++Index)
        {
            Locations.Add(OppositionIds[Index], FVector(-3800.f, 2600.f + Index * 300.f, 100.f));
            Equipment.Add(OppositionIds[Index], MakeD1Equipment(EUnitEquipmentKind::DirectFire, 1.f, 10.f, 0.f));
        }
        Locations.FindOrAdd(Shooter) = FVector(-1200.f, -1200.f, 100.f);
        Locations.FindOrAdd(OppFriendly) = FVector(-1580.f, -1250.f, 100.f);
        Locations.FindOrAdd(CenterTarget) = FVector(-1600.f, -1200.f, 100.f);
        // Keep NearTarget inside the 350uu impact radius while farther from the shooter
        // than CenterTarget, making CenterTarget the deterministic impact center.
        Locations.FindOrAdd(NearTarget) = FVector(-1750.f, -1100.f, 100.f);
        Equipment.FindOrAdd(Shooter) = MakeD1Equipment(EUnitEquipmentKind::AreaEffect, 20.f, 1800.f, 350.f);
        if (!SetAllUnitsForScenario(Locations, Equipment))
        {
            return false;
        }

        FM2CombatSimulationConfiguration AreaConfiguration = Combat->GetConfiguration();
        AreaConfiguration.AreaEffectCooldownSteps = 2;
        if (!Combat->Configure(SceneService, AreaConfiguration))
        {
            Test.AddError(TEXT("D1 PIE area-effect combat reconfiguration failed"));
            return false;
        }
        const uint32 Seed = 0x0D100201u;
        if (!StartD1Simulation(Seed))
        {
            return false;
        }
        AdvanceD1Steps(1);
        if (!Test.TestEqual(TEXT("D1 PIE area effect emits one projectile"),
            Combat->GetProjectileEvents().Num(), 1) ||
            !Test.TestEqual(TEXT("D1 PIE area effect produces two enemy damage events"),
                Combat->GetDamageEvents().Num(), 2))
        {
            return false;
        }
        const FM2CombatProjectileEvent& AreaHit = Combat->GetProjectileEvents()[0];
        Test.TestEqual(TEXT("D1 PIE area impact centers on the nearest visible enemy"),
            AreaHit.PrimaryTargetId, CenterTarget);
        Test.TestTrue(TEXT("D1 PIE area effect records both eligible enemies"),
            AreaHit.AffectedTargetIds.Contains(CenterTarget) && AreaHit.AffectedTargetIds.Contains(NearTarget));
        Test.TestFalse(TEXT("D1 PIE area effect excludes the opposition-friendly unit"),
            AreaHit.AffectedTargetIds.Contains(OppFriendly));
        Test.TestTrue(TEXT("D1 PIE area damage is limited to vanguard targets"),
            Combat->GetDamageEvents().ContainsByPredicate([&CenterTarget](const FM2CombatDamageEvent& Event)
            {
                return Event.TargetId == CenterTarget && Event.TargetTeam == EUnitTeam::Vanguard;
            }) && Combat->GetDamageEvents().ContainsByPredicate([&NearTarget](const FM2CombatDamageEvent& Event)
            {
                return Event.TargetId == NearTarget && Event.TargetTeam == EUnitTeam::Vanguard;
            }));

        const uint32 FirstChecksum = Combat->GetCombatChecksum();
        const FString FirstTranscript = Combat->GetCombatTranscript();
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        if (!StartD1Simulation(Seed))
        {
            return false;
        }
        AdvanceD1Steps(1);
        Test.TestEqual(TEXT("D1 PIE same-seed combat checksum is deterministic"),
            Combat->GetCombatChecksum(), FirstChecksum);
        Test.TestEqual(TEXT("D1 PIE same-seed combat transcript is deterministic"),
            Combat->GetCombatTranscript(), FirstTranscript);

        for (const FGuid& Target : {CenterTarget, NearTarget})
        {
            FUnitSimulationSnapshot Health;
            Test.TestTrue(TEXT("D1 PIE reads area target health"), UnitModel->ReadSimulationUnit(Target, Health));
            Test.TestEqual(TEXT("D1 PIE area events leave Mass health unchanged"), Health.CurrentHealth, 100.f);
        }
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);

        FUnitEquipmentProfile DispersedAreaWeapon = MakeD1Equipment(
            EUnitEquipmentKind::AreaEffect, 20.f, 1800.f, 350.f, 1000.f);
        if (!Test.TestTrue(TEXT("D1 PIE equips area weapon with impact dispersion"),
                UnitModel->SetUnitEquipment(Shooter, DispersedAreaWeapon)) ||
            !StartD1Simulation(Seed + 0x100u))
        {
            return false;
        }
        AdvanceD1Steps(40);
        const FString DispersedTranscript = Combat->GetCombatTranscript();
        const uint32 DispersedChecksum = Combat->GetCombatChecksum();
        int32 ScatteredImpacts = 0;
        int32 NoDamageImpacts = 0;
        for (const FM2CombatProjectileEvent& Event : Combat->GetProjectileEvents())
        {
            Test.TestTrue(TEXT("Area impact stays within authored scatter radius"),
                FVector::Dist2D(Event.AimLocation, Event.ImpactLocation) <= Event.DispersionRadius + 0.1f);
            ScatteredImpacts += FVector::DistSquared2D(Event.AimLocation, Event.ImpactLocation) > 1.f ? 1 : 0;
            if (Event.Outcome == EM2CombatOutcome::NoDamage)
            {
                ++NoDamageImpacts;
                Test.TestFalse(TEXT("Area miss appends no damage for its shell"),
                    Combat->GetDamageEvents().ContainsByPredicate([&Event](const FM2CombatDamageEvent& Damage)
                    {
                        return Damage.ProjectileId == Event.ProjectileId;
                    }));
            }
        }
        Test.TestEqual(TEXT("Dispersed area volley emits 20 deterministic impacts"),
            Combat->GetTotalProjectileEventsAppended(), static_cast<int64>(20));
        Test.TestTrue(TEXT("Area rounds visibly land away from the aim point"), ScatteredImpacts > 0);
        Test.TestTrue(TEXT("Area scatter can miss every eligible target"), NoDamageImpacts > 0);
        Test.AddInfo(FString::Printf(TEXT("D1 area-dispersion evidence seed=%u shots=%lld scattered=%d noDamage=%d dispersion=%.1f"),
            Seed + 0x100u, Combat->GetTotalProjectileEventsAppended(), ScatteredImpacts, NoDamageImpacts,
            DispersedAreaWeapon.DispersionRadius));
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        if (!StartD1Simulation(Seed + 0x100u)) return false;
        AdvanceD1Steps(40);
        Test.TestEqual(TEXT("Area scatter replays exactly at the same seed"),
            Combat->GetCombatChecksum(), DispersedChecksum);
        Test.TestEqual(TEXT("Area scatter event transcript replays exactly"),
            Combat->GetCombatTranscript(), DispersedTranscript);
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        if (!StartD1Simulation(Seed + 0x101u)) return false;
        AdvanceD1Steps(40);
        Test.TestNotEqual(TEXT("Different seed changes the dispersed area impact transcript"),
            Combat->GetCombatTranscript(), DispersedTranscript);
        Test.TestNotEqual(TEXT("Different seed changes the dispersed area checksum"),
            Combat->GetCombatChecksum(), DispersedChecksum);
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        return true;
    }

    UWorld* WorldFromSimulation() const
    {
        return Simulation ? Simulation->GetWorld() : nullptr;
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
    TArray<FGuid> MemberIds;
    TArray<FGuid> VanguardIds;
    TArray<FGuid> OppositionIds;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2CombatSimulationMapTest, "HOMG2.M2.CombatSimulationMapPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2CombatSimulationMapTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->PlayWorld)
    {
        AddError(TEXT("Start D1 combat PIE test outside PIE"));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(D1MapPackage));
    ADD_LATENT_AUTOMATION_COMMAND(FD1StartPIECommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FD1CombatPIEScenarioCommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
