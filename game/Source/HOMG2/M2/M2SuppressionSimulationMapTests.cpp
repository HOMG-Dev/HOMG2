#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Simulation/UnitModel.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M2/M2BehaviorEvidence.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2LocalPerception.h"
#include "M2/M2NavigationController.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "M2/M2SuppressionSimulation.h"
#include "M2/M2TacticalDecision.h"
#include "M2/M2UnitStateResolver.h"
#include "NavigationSystem.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
const TCHAR* C4MapPackage = TEXT("/Game/Maps/M2/L_M2_Field");
constexpr float C4FixedStep = 0.05f;
constexpr int32 C4SeedCount = 3;

UWorld* FindC4PIEWorld()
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

FGuid C4Guid(const uint32 Index)
{
    return FGuid(0xC4006000u + Index, 0xC4007000u + Index, 0xC4008000u + Index, 0xC4009000u + Index);
}

AM2SceneCover* SpawnC4Cover(UWorld* World, const FVector& Location, const FGuid& StableId,
    const FRotator& Rotation)
{
    const FTransform Transform(Rotation, Location, FVector(1.6f, 0.65f, 1.8f));
    AM2SceneCover* Cover = World->SpawnActorDeferred<AM2SceneCover>(AM2SceneCover::StaticClass(), Transform);
    if (Cover)
    {
        Cover->SetStableId(StableId);
        Cover->SetSceneLabel(FString::Printf(TEXT("C4 cover %s"), *StableId.ToString(EGuidFormats::Short)));
        Cover->FinishSpawning(Transform);
    }
    return Cover;
}

AM2SceneBlocker* SpawnC4Blocker(UWorld* World, const FVector& Location, const FGuid& StableId)
{
    const FTransform Transform(FRotator::ZeroRotator, Location, FVector(1.2f, 1.2f, 3.0f));
    AM2SceneBlocker* Blocker = World->SpawnActorDeferred<AM2SceneBlocker>(AM2SceneBlocker::StaticClass(), Transform);
    if (Blocker)
    {
        Blocker->SetStableId(StableId);
        Blocker->SetSceneLabel(FString::Printf(TEXT("C4 dynamic blocker %s"),
            *StableId.ToString(EGuidFormats::Short)));
        Blocker->FinishSpawning(Transform);
    }
    return Blocker;
}

FUnitEquipmentProfile MakeC4Equipment(const float Damage, const float Range)
{
    FUnitEquipmentProfile Equipment;
    Equipment.Kind = EUnitEquipmentKind::DirectFire;
    Equipment.Damage = Damage;
    Equipment.Range = Range;
    Equipment.Radius = 0.f;
    Equipment.HitProbability = 1.f;
    return Equipment;
}

struct FC4MapRunEvidence
{
    uint32 Seed = 0;
    int32 DisengagingMembers = 0;
    int32 ControlledMembers = 0;
    FGuid FirstDisabledCover;
    FGuid CoverAfterDisable;
    int32 CoverReselectRevision = 0;
    int32 ObstacleRevision = 0;
    int32 NavigationReplansAtCover = 0;
    int32 NavigationReplansAfterObstacle = 0;
    int32 ReorganizationEvents = 0;
    int32 ReengagedEvents = 0;
    int32 ReorganizeFireEvents = 0;
    float OrganizationBeforeReengage = 0.f;
    float OrganizationAfterReengage = 0.f;
    float MaxOrganization = 100.f;
    float ReorganizeMovementDistance = 0.f;
    uint32 SuppressionChecksum = 0;
    uint32 KeyEventChecksum = 0;
    uint64 TerminalChecksum = 0;
    FString SuppressionTranscript;
};
}
class FC4StartPIECommand final : public IAutomationLatentCommand
{
public:
    explicit FC4StartPIECommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
        EditorPlaySettings = TStrongObjectPtr<ULevelEditorPlaySettings>(
            NewObject<ULevelEditorPlaySettings>(GetTransientPackage()));
        EditorPlaySettings->SetPlayNetMode(PIE_Standalone);
        EditorPlaySettings->SetRunUnderOneProcess(true);
        EditorPlaySettings->SetPlayNumberOfClients(1);

        Params.EditorPlaySettings = EditorPlaySettings.Get();
        Params.GlobalMapOverride = C4MapPackage;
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
            Test.AddError(TEXT("C4 suppression PIE start timed out"));
            return true;
        }
        if (!bRequested)
        {
            bRequested = true;
            GEditor->RequestPlaySession(Params);
            return false;
        }
        return FindC4PIEWorld() != nullptr;
    }

private:
    FAutomationTestBase& Test;
    TStrongObjectPtr<ULevelEditorPlaySettings> EditorPlaySettings;
    FRequestPlaySessionParams Params;
    double StartTime = 0.0;
    bool bRequested = false;
};

class FC4SuppressionPIEScenarioCommand final : public IAutomationLatentCommand
{
public:
    explicit FC4SuppressionPIEScenarioCommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
    }

    virtual bool Update() override;

private:
    bool InitializeWorld(UWorld* World);
    bool BeginSeed(uint32 Seed);
    bool RunUntilPressure();
    bool RunUntilStableReorganization();
    bool RunUntilReengagement();
    bool Advance(int32 StepCount);
    bool ReadUnit(const FGuid& MemberId, FUnitSimulationSnapshot& Out) const;
    bool IsNavigationReady(UWorld* World, double MinimumBuildTime) const;
    void CleanupScenario();
    int32 CountShooterProjectiles(const FGuid& ShooterId, int32 EarliestStep) const;

    FAutomationTestBase& Test;
    double StartTime = 0.0;
    double BuildStart = 0.0;
    int32 Stage = 0;
    int32 SeedIndex = 0;
    int32 CurrentDisabledRevision = 0;
    uint32 Seeds[C4SeedCount] = {0xC400A001u, 0xC400A002u, 0xC400A003u};
    UWorld* World = nullptr;
    AM2SceneService* SceneService = nullptr;
    AFieldGameMode* GameMode = nullptr;
    UFieldMatchSession* Session = nullptr;
    UUnitModel* UnitModel = nullptr;
    UM2FixedStepSimulation* Simulation = nullptr;
    UM2LocalPerceptionSubsystem* Perception = nullptr;
    UM2CombatSimulationSubsystem* Combat = nullptr;
    UM2TacticalDecisionSubsystem* Tactical = nullptr;
    UM2NavigationController* Navigation = nullptr;
    UM2UnitStateResolverSubsystem* Resolver = nullptr;
    UM2SuppressionSimulationSubsystem* Suppression = nullptr;
    UNavigationSystemV1* NavigationSystem = nullptr;
    AM2SceneBlocker* DynamicBlocker = nullptr;
    FC4MapRunEvidence RunEvidence;
    TArray<FC4MapRunEvidence> EvidenceBySeed;
    TArray<FGuid> MemberIds;
    TArray<FGuid> PressureIds;
    TArray<FGuid> ThreatIds;
    TArray<FGuid> CoverIds;
    TArray<AM2SceneCover*> Covers;
    TMap<FGuid, FVector> InitialLocations;
};
bool FC4SuppressionPIEScenarioCommand::InitializeWorld(UWorld* InWorld)
{
    World = InWorld;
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
    Tactical = World->GetSubsystem<UM2TacticalDecisionSubsystem>();
    Navigation = World->GetSubsystem<UM2NavigationController>();
    Resolver = World->GetSubsystem<UM2UnitStateResolverSubsystem>();
    Suppression = World->GetSubsystem<UM2SuppressionSimulationSubsystem>();
    NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);

    if (!SceneService || !GameMode || !Session || !UnitModel || !Simulation || !Perception || !Combat ||
        !Tactical || !Navigation || !Resolver || !Suppression || !NavigationSystem)
    {
        Test.AddError(TEXT("C4 PIE is missing scene, match, unit, fixed-step, combat, navigation, or suppression subsystem"));
        return false;
    }
    if (GameMode->GetM2MemberIds().IsEmpty() && !GameMode->InitializeM2ForcesForTest())
    {
        Test.AddError(TEXT("C4 PIE could not initialize the 12-unit M2 fixture"));
        return false;
    }
    MemberIds = GameMode->GetM2MemberIds();
    UM2SuppressionSimulationSubsystem* ProductionSuppression =
        GameMode->GetM2SuppressionSimulationSubsystem();
    if (!Test.TestNotNull(TEXT("Production GameMode exposes C4 after ConfigureM2FixedStepSimulation"),
            ProductionSuppression) ||
        !Test.TestTrue(TEXT("Production scene-backed GameMode configured C4 defaults"),
            ProductionSuppression && ProductionSuppression->IsConfigured()) ||
        !Test.TestTrue(TEXT("Production GameMode bound C4 to its fixed-step simulation"),
            Simulation->GetSuppressionSimulationSubsystem() == ProductionSuppression))
    {
        return false;
    }
    if (!Test.TestEqual(TEXT("C4 PIE runs the full 12-unit fixture"), MemberIds.Num(), 12))
    {
        return false;
    }

    Session->Ready();
    Session->StopClock();
    Simulation->SetTestAutomaticTickEnabled(false);
    Simulation->ClearParticipantDecisionPolicy();
    Simulation->ClearCoordinationSubsystem();
    Simulation->ClearMineSimulationSubsystem();
    if (Simulation->IsRunning())
    {
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
    }

    FM2FixedStepConfiguration FixedConfiguration;
    FixedConfiguration.FixedStepSeconds = C4FixedStep;
    FixedConfiguration.MaxCatchUpStepsPerTick = 8;
    FixedConfiguration.DiagnosticRingCapacity = 1024;
    FixedConfiguration.Seed = 0xC4000001u;
    if (!Test.TestTrue(TEXT("Configure C4 fixed step"), Simulation->Configure(FixedConfiguration)) ||
        !Test.TestTrue(TEXT("Configure C4 local perception"),
            Perception->Configure(SceneService, 3500.f, 3000.f, 500.f, 600.f)))
    {
        return false;
    }

    FM2CombatSimulationConfiguration CombatConfiguration;
    CombatConfiguration.DirectFireCooldownSteps = 4;
    CombatConfiguration.AreaEffectCooldownSteps = 40;
    CombatConfiguration.ProjectileRingCapacity = 2048;
    CombatConfiguration.DamageRingCapacity = 2048;
    CombatConfiguration.DiagnosticRingCapacity = 4096;
    if (!Test.TestTrue(TEXT("Configure C4 combat"), Combat->Configure(SceneService, CombatConfiguration)) ||
        !Test.TestTrue(TEXT("Configure C4 tactical utility"), Tactical->Configure(FM2TacticalConfiguration{})))
    {
        return false;
    }
    FM2UnitStateResolverConfiguration ResolverConfiguration;
    ResolverConfiguration.OrganizationLossPerHealthDamage = 0.25f;
    ResolverConfiguration.EventRingCapacity = 2048;
    ResolverConfiguration.DiagnosticRingCapacity = 2048;
    if (!Test.TestTrue(TEXT("Configure C4 unit-state resolver"), Resolver->Configure(ResolverConfiguration)))
    {
        return false;
    }
    FM2NavigationConfiguration NavigationConfiguration;
    NavigationConfiguration.MaxSpeedUUPerSecond = 420.f;
    NavigationConfiguration.ArrivalTolerance = 75.f;
    if (!Test.TestTrue(TEXT("Configure C4 navigation"),
        Navigation->Configure(SceneService, NavigationConfiguration, C4FixedStep)))
    {
        return false;
    }
    FM2SuppressionConfiguration SuppressionConfiguration;
    SuppressionConfiguration.EvidenceWindowSteps = 12;
    SuppressionConfiguration.ThreatRadius = 1800.f;
    SuppressionConfiguration.PressureWarningThreshold = 0.25f;
    SuppressionConfiguration.RetreatBaseThreshold = 0.55f;
    SuppressionConfiguration.RetreatThresholdJitter = 0.f;
    SuppressionConfiguration.PressureRecoverySteps = 6;
    SuppressionConfiguration.ReorganizeDurationSteps = 40;
    SuppressionConfiguration.ConservativeHoldDurationSteps = 20;
    SuppressionConfiguration.RecenterPathCostDelta = 30.f;
    SuppressionConfiguration.EventRingCapacity = 16384;
    if (!Test.TestTrue(TEXT("Configure C4 suppression state machine"),
        Suppression->Configure(SuppressionConfiguration)))
    {
        return false;
    }

    Simulation->SetLocalObservationSubsystem(Perception);
    Simulation->SetCombatSimulationSubsystem(Combat);
    Simulation->SetCoordinationSubsystem(nullptr);
    Simulation->SetTacticalDecisionSubsystem(Tactical);
    Simulation->SetNavigationController(Navigation);
    Simulation->SetUnitStateResolverSubsystem(Resolver);

    PressureIds.Reset();
    ThreatIds.Reset();
    TMap<EUnitTeam, FGuid> BattalionByTeam;
    for (const FGuid& MemberId : MemberIds)
    {
        FUnitSimulationSnapshot Unit;
        if (!ReadUnit(MemberId, Unit))
        {
            Test.AddError(FString::Printf(TEXT("C4 PIE cannot read unit %s"),
                *MemberId.ToString(EGuidFormats::Short)));
            return false;
        }
        if (!BattalionByTeam.Contains(Unit.Team))
        {
            BattalionByTeam.Add(Unit.Team, Unit.BattalionId);
        }
        if (Unit.Team == EUnitTeam::Vanguard && PressureIds.Num() < 3)
        {
            PressureIds.Add(MemberId);
        }
        else if (Unit.Team == EUnitTeam::Opposition && ThreatIds.Num() < 3)
        {
            ThreatIds.Add(MemberId);
        }
    }
    if (!Test.TestEqual(TEXT("C4 PIE pressure cohort size"), PressureIds.Num(), 3) ||
        !Test.TestEqual(TEXT("C4 PIE threat cohort size"), ThreatIds.Num(), 3))
    {
        return false;
    }

    TArray<FM2BattalionOrder> Orders;
    for (const TPair<EUnitTeam, FGuid>& Pair : BattalionByTeam)
    {
        if (Pair.Key == EUnitTeam::Neutral)
        {
            continue;
        }
        FM2BattalionOrder Order;
        Order.BattalionId = Pair.Value;
        Order.TargetLocation = Pair.Key == EUnitTeam::Vanguard ? FVector(-1200.f, -1200.f, 100.f) :
            FVector(-2500.f, -1200.f, 100.f);
        Order.Type = EM2BattalionOrderType::Attack;
        Order.Tactic = EM2TacticalPreference::Aggressive;
        Orders.Add(Order);
    }
    if (!Test.TestTrue(TEXT("C4 PIE sets deterministic battalion orders"),
        Tactical->SetBattalionOrders(Orders)))
    {
        return false;
    }

    InitialLocations.Add(PressureIds[0], FVector(-2500.f, -1200.f, 100.f));
    InitialLocations.Add(PressureIds[1], FVector(-2450.f, -900.f, 100.f));
    InitialLocations.Add(PressureIds[2], FVector(-2500.f, -1500.f, 100.f));
    InitialLocations.Add(ThreatIds[0], FVector(-1200.f, -1200.f, 100.f));
    InitialLocations.Add(ThreatIds[1], FVector(-1250.f, -900.f, 100.f));
    InitialLocations.Add(ThreatIds[2], FVector(-1200.f, -1500.f, 100.f));
    int32 ExtraVanguard = 0;
    int32 ExtraOpposition = 0;
    for (const FGuid& MemberId : MemberIds)
    {
        if (InitialLocations.Contains(MemberId))
        {
            continue;
        }
        FUnitSimulationSnapshot Unit;
        ReadUnit(MemberId, Unit);
        if (Unit.Team == EUnitTeam::Vanguard)
        {
            InitialLocations.Add(MemberId, FVector(-3200.f, 1600.f + ExtraVanguard++ * 250.f, 100.f));
        }
        else
        {
            InitialLocations.Add(MemberId, FVector(2800.f, 1600.f + ExtraOpposition++ * 250.f, 100.f));
        }
    }

    CoverIds = {C4Guid(1), C4Guid(2), C4Guid(3)};
    Covers.Add(SpawnC4Cover(World, FVector(-1850.f, -1000.f, 120.f), CoverIds[0], FRotator::ZeroRotator));
    Covers.Add(SpawnC4Cover(World, FVector(-1650.f, -850.f, 120.f), CoverIds[1], FRotator(0.f, 45.f, 0.f)));
    Covers.Add(SpawnC4Cover(World, FVector(-1450.f, -700.f, 120.f), CoverIds[2], FRotator(0.f, 90.f, 0.f)));
    if (Covers.Contains(nullptr))
    {
        Test.AddError(TEXT("C4 PIE failed to spawn deterministic covers"));
        return false;
    }
    SceneService->RefreshScene();
    NavigationSystem->Build();
    BuildStart = FPlatformTime::Seconds();
    return true;
}

bool FC4SuppressionPIEScenarioCommand::BeginSeed(const uint32 Seed)
{
    if (Simulation->IsRunning())
    {
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
    }
    if (DynamicBlocker)
    {
        DynamicBlocker->Destroy();
        DynamicBlocker = nullptr;
    }
    for (const FGuid& CoverId : CoverIds)
    {
        if (!SceneService->SetCoverAvailable(CoverId, true))
        {
            Test.AddError(TEXT("C4 PIE failed to restore a cover"));
            return false;
        }
    }
    SceneService->RefreshScene();

    for (const FGuid& MemberId : MemberIds)
    {
        const FVector* Location = InitialLocations.Find(MemberId);
        if (!Location)
        {
            Test.AddError(TEXT("C4 PIE is missing an initial unit location"));
            return false;
        }
        float Health = 100.f;
        float Organization = 100.f;
        if (MemberId == PressureIds[0])
        {
            Health = 60.f;
            Organization = 20.f;
        }
        else if (MemberId == PressureIds[1])
        {
            Organization = 45.f;
        }
        if (!Test.TestTrue(TEXT("C4 PIE restores unit state"),
                UnitModel->SetUnitStateForTest(MemberId, Health, Organization)) ||
            !Test.TestTrue(TEXT("C4 PIE restores unit location"), UnitModel->SetUnitLocation(MemberId, *Location)) ||
            !Test.TestTrue(TEXT("C4 PIE restores equipment"),
                UnitModel->SetUnitEquipment(MemberId, MakeC4Equipment(5.f, 1500.f))))
        {
            return false;
        }
    }
    SceneService->RefreshScene();
    Session->StopClock();
    if (Simulation->IsRunning())
    {
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
    }
    for (const FGuid& MemberId : MemberIds)
    {
        FUnitSimulationSnapshot Readback;
        if (!ReadUnit(MemberId, Readback))
        {
            Test.AddError(FString::Printf(TEXT("C4 PIE cannot read participant %s before start"),
                *MemberId.ToString(EGuidFormats::Short)));
            return false;
        }
    }
    if (!Test.TestTrue(FString::Printf(TEXT("C4 PIE starts seed %u"), Seed),
            Simulation->StartSimulation(MemberIds, Seed)))
    {
        Test.AddError(FString::Printf(TEXT("C4 PIE start seed %u rejected: running=%d participants=%d"),
            Seed, Simulation->IsRunning() ? 1 : 0, MemberIds.Num()));
        return false;
    }
    RunEvidence = {};
    RunEvidence.Seed = Seed;
    CurrentDisabledRevision = 0;
    return true;
}
bool FC4SuppressionPIEScenarioCommand::Advance(const int32 StepCount)
{
    for (int32 Step = 0; Step < StepCount && Simulation->IsRunning(); ++Step)
    {
        Simulation->AdvanceRenderTime(C4FixedStep);
    }
    return true;
}

bool FC4SuppressionPIEScenarioCommand::ReadUnit(const FGuid& MemberId,
    FUnitSimulationSnapshot& Out) const
{
    return UnitModel && UnitModel->ReadSimulationUnit(MemberId, Out);
}

bool FC4SuppressionPIEScenarioCommand::IsNavigationReady(UWorld* InWorld,
    const double MinimumBuildTime) const
{
    return InWorld && !UNavigationSystemV1::IsNavigationBeingBuilt(InWorld) &&
        FPlatformTime::Seconds() - BuildStart >= MinimumBuildTime;
}

int32 FC4SuppressionPIEScenarioCommand::CountShooterProjectiles(const FGuid& ShooterId,
    const int32 EarliestStep) const
{
    int32 Count = 0;
    for (const FM2CombatProjectileEvent& Projectile : Combat->GetProjectileEvents())
    {
        if (Projectile.ShooterId == ShooterId && Projectile.StepIndex >= EarliestStep)
        {
            ++Count;
        }
    }
    return Count;
}

bool FC4SuppressionPIEScenarioCommand::RunUntilPressure()
{
    // The live-fire pressure fixture now obeys the same cover-first rule as
    // production, so let both sides reach protected firing positions first.
    for (int32 Attempt = 0; Attempt < 80; ++Attempt)
    {
        Advance(1);
        if (const FM2SuppressionUnitState* State = Suppression->GetUnitState(PressureIds[0]))
        {
            if (State->State == EM2PressureState::Disengaging)
            {
                break;
            }
        }
    }
    const FM2SuppressionUnitState* State = Suppression->GetUnitState(PressureIds[0]);
    if (!Test.TestNotNull(TEXT("C4 PIE pressure member has state"), State) ||
        !Test.TestEqual(TEXT("C4 PIE pressure member disengages under real D1 fire"),
            State->State, EM2PressureState::Disengaging))
    {
        return false;
    }
    for (const FGuid& PressureId : PressureIds)
    {
        const FM2SuppressionUnitState* CohortState = Suppression->GetUnitState(PressureId);
        if (!CohortState)
        {
            continue;
        }
        if (CohortState->State == EM2PressureState::Disengaging)
        {
            ++RunEvidence.DisengagingMembers;
        }
        else if (CohortState->State == EM2PressureState::Suppressed ||
            CohortState->State == EM2PressureState::Steady)
        {
            ++RunEvidence.ControlledMembers;
        }
    }
    if (!Test.TestTrue(TEXT("C4 PIE pressure causes only part of the cohort to retreat"),
        RunEvidence.DisengagingMembers > 0 && RunEvidence.ControlledMembers > 0))
    {
        return false;
    }

    RunEvidence.FirstDisabledCover = State->RetreatCoverId;
    if (!Test.TestTrue(TEXT("C4 PIE selects a real cover before invalidation"),
            RunEvidence.FirstDisabledCover.IsValid()) ||
        !Test.TestTrue(TEXT("C4 PIE disables selected cover"),
            SceneService->SetCoverAvailable(RunEvidence.FirstDisabledCover, false)))
    {
        return false;
    }
    Advance(1);
    State = Suppression->GetUnitState(PressureIds[0]);
    if (!Test.TestNotNull(TEXT("C4 PIE state exists after cover disable"), State) ||
        !Test.TestTrue(TEXT("C4 PIE cover invalidation selects a replacement"),
            State->RetreatCoverId.IsValid() && State->RetreatCoverId != RunEvidence.FirstDisabledCover))
    {
        return false;
    }
    RunEvidence.CoverAfterDisable = State->RetreatCoverId;
    RunEvidence.CoverReselectRevision = State->RetreatGoalRevision;
    RunEvidence.NavigationReplansAtCover = Navigation->GetRunSummary().PathReplacementCount;
    CurrentDisabledRevision = State->RetreatGoalRevision;

    const FM2LocalUnitObservation* Observation = Perception->GetObservation(PressureIds[0]);
    const FM2LocalCandidate* GoalCandidate = Observation ? Observation->Candidates.FindByPredicate(
        [this, State](const FM2LocalCandidate& Candidate)
        {
            return Candidate.Kind == EM2LocalCandidateKind::SeekCover &&
                Candidate.CoverId == State->RetreatCoverId && Candidate.bFeasible;
        }) : nullptr;
    if (!Test.TestNotNull(TEXT("C4 PIE replacement cover has a real local candidate"), GoalCandidate))
    {
        return false;
    }

    FUnitSimulationSnapshot PressureUnit;
    if (!ReadUnit(PressureIds[0], PressureUnit))
    {
        return false;
    }
    const FVector BlockerLocation = FVector::Dist2D(PressureUnit.Location, GoalCandidate->Location) > 120.f
        ? (PressureUnit.Location + GoalCandidate->Location) * 0.5f : GoalCandidate->Location;
    DynamicBlocker = SpawnC4Blocker(World, BlockerLocation, C4Guid(100 + SeedIndex));
    if (!Test.TestNotNull(TEXT("C4 PIE spawns a dynamic route blocker"), DynamicBlocker))
    {
        return false;
    }
    SceneService->RefreshScene();
    NavigationSystem->Build();
    BuildStart = FPlatformTime::Seconds();
    return true;
}

bool FC4SuppressionPIEScenarioCommand::RunUntilStableReorganization()
{
    for (int32 Step = 0; Step < 260; ++Step)
    {
        Advance(1);
        const FM2SuppressionUnitState* State = Suppression->GetUnitState(PressureIds[0]);
        if (!State)
        {
            return false;
        }
        if (State->State == EM2PressureState::Reorganizing)
        {
            ++RunEvidence.ReorganizationEvents;
            return true;
        }
        if (State->State == EM2PressureState::ConservativeHold)
        {
            Test.AddError(TEXT("C4 PIE low-organization member unexpectedly chose conservative hold instead of reorganization"));
            return false;
        }
    }
    if (const FM2SuppressionUnitState* State = Suppression->GetUnitState(PressureIds[0]))
    {
        FUnitSimulationSnapshot Unit;
        ReadUnit(PressureIds[0], Unit);
        Test.AddInfo(FString::Printf(TEXT("C4 no-reorg state=%s pressure=%.4f recentFire=%d visible=%d atCover=%d loc=(%.1f,%.1f) goal=(%.1f,%.1f) rev=%d reason=%s"),
            *UM2SuppressionSimulationSubsystem::StateText(State->State), State->Evidence.PressureScore,
            State->Evidence.bRecentFire ? 1 : 0, State->Evidence.bVisibleThreat ? 1 : 0, State->bAtValidCover ? 1 : 0,
            Unit.Location.X, Unit.Location.Y, State->RetreatGoal.X, State->RetreatGoal.Y,
            State->RetreatGoalRevision, *State->Reason));
    }
    Test.AddError(TEXT("C4 PIE never reached reorganization after pressure decayed"));
    return false;
}

bool FC4SuppressionPIEScenarioCommand::RunUntilReengagement()
{
    for (int32 Step = 0; Step < 100; ++Step)
    {
        Advance(1);
        const FM2SuppressionUnitState* State = Suppression->GetUnitState(PressureIds[0]);
        const FM2PressureDirective* Directive = Suppression->GetDirective(PressureIds[0]);
        const FM2LocalUnitObservation* Observation = Perception->GetObservation(PressureIds[0]);
        if (!State || !Directive)
        {
            return false;
        }
        // Reaching Disengaging again means the returning threat still overwhelms
        // the unit; it is not re-engagement. Wait until pressure policy permits
        // fire and C1 confirms the threat is visible from the current position.
        if (Directive->bCanFire && Observation && !Observation->VisibleEnemies.IsEmpty() &&
            State->State != EM2PressureState::Disengaging &&
            State->State != EM2PressureState::Incapacitated)
        {
            ++RunEvidence.ReengagedEvents;
            return true;
        }
    }
    Test.AddError(TEXT("C4 PIE did not re-engage after the threat returned"));
    return false;
}

void FC4SuppressionPIEScenarioCommand::CleanupScenario()
{
    if (Simulation->IsRunning())
    {
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
    }
    if (DynamicBlocker)
    {
        DynamicBlocker->Destroy();
        DynamicBlocker = nullptr;
    }
    for (const FGuid& CoverId : CoverIds)
    {
        SceneService->SetCoverAvailable(CoverId, true);
    }
    SceneService->RefreshScene();
    NavigationSystem->Build();
    BuildStart = FPlatformTime::Seconds();
}
bool FC4SuppressionPIEScenarioCommand::Update()
{
    if (FPlatformTime::Seconds() - StartTime > 420.0)
    {
        Test.AddError(TEXT("C4 suppression PIE scenario timed out"));
        return true;
    }
    World = FindC4PIEWorld();
    if (!World)
    {
        return false;
    }

    if (Stage == 0)
    {
        if (!InitializeWorld(World))
        {
            return true;
        }
        Stage = 1;
        return false;
    }
    if (Stage == 1)
    {
        if (!IsNavigationReady(World, 1.0))
        {
            return false;
        }
        if (!BeginSeed(Seeds[0]))
        {
            return true;
        }
        Stage = 2;
        return false;
    }
    if (Stage == 2)
    {
        if (!RunUntilPressure())
        {
            return true;
        }
        Stage = 3;
        return false;
    }
    if (Stage == 3)
    {
        if (!IsNavigationReady(World, 1.0))
        {
            return false;
        }

        Advance(3);
        const FM2SuppressionUnitState* State = Suppression->GetUnitState(PressureIds[0]);
        if (!Test.TestNotNull(TEXT("C4 PIE obstacle state exists"), State))
        {
            return true;
        }
        RunEvidence.ObstacleRevision = State->RetreatGoalRevision;
        RunEvidence.NavigationReplansAfterObstacle = Navigation->GetRunSummary().PathReplacementCount;
        if (!Test.TestTrue(TEXT("C4 PIE obstacle or cover topology increment forces navigation goal reassessment"),
                State->RetreatGoalRevision > CurrentDisabledRevision || State->RetreatCoverId != RunEvidence.CoverAfterDisable) ||
            !Test.TestTrue(TEXT("C4 PIE dynamic obstacle causes an actual navigation path replacement"),
                RunEvidence.NavigationReplansAfterObstacle > RunEvidence.NavigationReplansAtCover))
        {
            return true;
        }

        // The obstacle contract is now proven. Remove it and rebuild the NavMesh so the
        // remaining acceptance path can move to a real cover without a test-induced dead end.
        DynamicBlocker->Destroy();
        DynamicBlocker = nullptr;
        SceneService->RefreshScene();
        NavigationSystem->Build();
        BuildStart = FPlatformTime::Seconds();
        Stage = 5;
        return false;
    }
    if (Stage == 5)
    {
        if (!IsNavigationReady(World, 1.0))
        {
            return false;
        }

        for (int32 ThreatIndex = 0; ThreatIndex < ThreatIds.Num(); ++ThreatIndex)
        {
            if (!UnitModel->SetUnitLocation(ThreatIds[ThreatIndex],
                FVector(2800.f, 1800.f + ThreatIndex * 250.f, 100.f)))
            {
                Test.AddError(TEXT("C4 PIE failed to withdraw threats for pressure decay"));
                return true;
            }
        }
        SceneService->RefreshScene();
        if (!RunUntilStableReorganization())
        {
            return true;
        }

        const FM2SuppressionUnitState* State = Suppression->GetUnitState(PressureIds[0]);
        const FM2PressureDirective* Directive = Suppression->GetDirective(PressureIds[0]);
        if (!Test.TestNotNull(TEXT("C4 PIE reorganization state exists"), State) ||
            !Test.TestNotNull(TEXT("C4 PIE reorganization directive exists"), Directive) ||
            !Test.TestTrue(TEXT("C4 PIE reorganization can move and fire"),
                Directive->bCanMove && Directive->bCanFire))
        {
            return true;
        }
        FUnitSimulationSnapshot UnitBeforeMovement;
        if (!ReadUnit(PressureIds[0], UnitBeforeMovement))
        {
            return true;
        }
        Advance(2);
        FUnitSimulationSnapshot UnitAfterMovement;
        if (!ReadUnit(PressureIds[0], UnitAfterMovement))
        {
            return true;
        }
        RunEvidence.ReorganizeMovementDistance = FVector::Dist2D(UnitBeforeMovement.Location,
            UnitAfterMovement.Location);
        if (!Test.TestTrue(TEXT("C4 PIE reorganization actually moves"),
            RunEvidence.ReorganizeMovementDistance > 2.f))
        {
            return true;
        }

        FUnitSimulationSnapshot UnitState;
        if (!ReadUnit(PressureIds[0], UnitState))
        {
            return true;
        }
        RunEvidence.OrganizationBeforeReengage = UnitState.CurrentOrganization;
        RunEvidence.MaxOrganization = UnitState.MaximumOrganization;
        const int32 ReengageStartStep = Simulation->GetStepIndex();
        if (!UnitModel->SetUnitLocation(PressureIds[0], FVector(-2500.f, -1200.f, 100.f)) ||
            !UnitModel->SetUnitLocation(ThreatIds[0], FVector(-1300.f, -1200.f, 100.f)))
        {
            Test.AddError(TEXT("C4 PIE failed to restore re-engagement geometry"));
            return true;
        }
        for (int32 ThreatIndex = 1; ThreatIndex < ThreatIds.Num(); ++ThreatIndex)
        {
            UnitModel->SetUnitLocation(ThreatIds[ThreatIndex],
                FVector(2800.f, 1800.f + ThreatIndex * 250.f, 100.f));
        }
        SceneService->RefreshScene();
        if (!RunUntilReengagement())
        {
            return true;
        }
        Advance(40);
        if (!ReadUnit(PressureIds[0], UnitState))
        {
            return true;
        }
        RunEvidence.OrganizationAfterReengage = UnitState.CurrentOrganization;
        RunEvidence.ReorganizeFireEvents = CountShooterProjectiles(PressureIds[0], ReengageStartStep);
        if (RunEvidence.ReorganizeFireEvents == 0)
        {
            const FM2SuppressionUnitState* DebugPressure = Suppression->GetUnitState(PressureIds[0]);
            const FM2PressureDirective* DebugDirective = Suppression->GetDirective(PressureIds[0]);
            const FM2LocalUnitObservation* DebugObservation = Perception->GetObservation(PressureIds[0]);
            const FM2TacticalActionDecision* DebugDecision = Tactical->GetDecision(PressureIds[0]);
            FString CandidateSummary;
            if (DebugObservation)
            {
                for (const FM2LocalCandidate& Candidate : DebugObservation->Candidates)
                {
                    if (Candidate.Kind == EM2LocalCandidateKind::SeekCover ||
                        Candidate.Kind == EM2LocalCandidateKind::PeekFromCover)
                    {
                        CandidateSummary += FString::Printf(TEXT(" %s:%s:%s"),
                            Candidate.Kind == EM2LocalCandidateKind::SeekCover ? TEXT("cover") : TEXT("peek"),
                            *Candidate.CoverId.ToString(EGuidFormats::Short),
                            Candidate.bFeasible ? TEXT("ok") : TEXT("no"));
                    }
                }
            }
            FString ShooterDiagnostics;
            for (const FM2CombatDiagnostic& Diagnostic : Combat->GetDiagnostics())
            {
                if (Diagnostic.ShooterId == PressureIds[0] && Diagnostic.StepIndex >= ReengageStartStep)
                {
                    ShooterDiagnostics += FString::Printf(TEXT(" s%d:%s:%s"), Diagnostic.StepIndex,
                        *UM2CombatSimulationSubsystem::DiagnosticCodeText(Diagnostic.Code), *Diagnostic.Detail);
                }
            }
            Test.AddInfo(FString::Printf(
                TEXT("C4 reengagement debug: start=%d end=%d pos=(%.1f,%.1f) state=%s pressure=%.3f directiveFire=%d action=%s localVisible=%d battalionVisible=%d candidates=%s diagnostics=%s"),
                ReengageStartStep, Simulation->GetStepIndex(), UnitState.Location.X, UnitState.Location.Y,
                DebugPressure ? *UM2SuppressionSimulationSubsystem::StateText(DebugPressure->State) : TEXT("missing"),
                DebugPressure ? DebugPressure->Evidence.PressureScore : -1.f,
                DebugDirective && DebugDirective->bCanFire ? 1 : 0,
                DebugDecision ? *FString::FromInt(static_cast<int32>(DebugDecision->Action)) : TEXT("missing"),
                DebugObservation ? DebugObservation->LocallyVisibleEnemies.Num() : -1,
                DebugObservation ? DebugObservation->VisibleEnemies.Num() : -1,
                *CandidateSummary, *ShooterDiagnostics));
        }
        if (!Test.TestTrue(TEXT("C4 PIE reorganized member fires after pressure clears"),
                RunEvidence.ReorganizeFireEvents > 0) ||
            !Test.TestTrue(TEXT("C4 PIE re-engagement does not refill organization"),
                RunEvidence.OrganizationAfterReengage <= RunEvidence.OrganizationBeforeReengage) ||
            !Test.TestTrue(TEXT("C4 PIE organization remains below maximum after re-engagement"),
                RunEvidence.OrganizationAfterReengage < RunEvidence.MaxOrganization))
        {
            return true;
        }

        RunEvidence.SuppressionChecksum = Suppression->GetStateChecksum();
        RunEvidence.KeyEventChecksum = Simulation->GetKeyEventChecksum();
        RunEvidence.TerminalChecksum = Simulation->GetTerminalStateChecksum();
        RunEvidence.SuppressionTranscript = Suppression->GetStateTranscript();
        EvidenceBySeed.Add(RunEvidence);
        const FString C4Evidence = FString::Printf(
            TEXT("seed=%u\ndisengaging=%d\ncontrolled=%d\nfirst_cover=%s\nreplacement_cover=%s\ncover_revision=%d\nobstacle_revision=%d\nreplans_at_cover=%d\nreplans_after_obstacle=%d\nreorganization_events=%d\nreengaged_events=%d\nreorganize_fire_events=%d\nreorganization_move_uu=%.1f\norganization=%.2f/%.2f->%.2f\n"),
            RunEvidence.Seed, RunEvidence.DisengagingMembers, RunEvidence.ControlledMembers,
            *RunEvidence.FirstDisabledCover.ToString(EGuidFormats::DigitsWithHyphens),
            *RunEvidence.CoverAfterDisable.ToString(EGuidFormats::DigitsWithHyphens),
            RunEvidence.CoverReselectRevision, RunEvidence.ObstacleRevision,
            RunEvidence.NavigationReplansAtCover, RunEvidence.NavigationReplansAfterObstacle,
            RunEvidence.ReorganizationEvents, RunEvidence.ReengagedEvents, RunEvidence.ReorganizeFireEvents,
            RunEvidence.ReorganizeMovementDistance, RunEvidence.OrganizationBeforeReengage,
            RunEvidence.MaxOrganization, RunEvidence.OrganizationAfterReengage) +
            TEXT("\n--SUPPRESSION--\n") + RunEvidence.SuppressionTranscript +
            TEXT("\n--TACTICAL--\n") + Tactical->GetDecisionTranscript() +
            TEXT("\n--NAVIGATION--\n") + Navigation->GetEventTranscript() +
            TEXT("\n--COMBAT--\n") + Combat->GetCombatTranscript();
        Test.TestTrue(TEXT("C4 saves retreat, cover, navigation, and reorganization events"),
            M2BehaviorEvidence::SaveRun(FString::Printf(TEXT("C4_seed_%08X"), RunEvidence.Seed), C4Evidence));
        CleanupScenario();
        Stage = 4;
        return false;
    }
    if (Stage == 4)
    {
        if (!IsNavigationReady(World, 1.0))
        {
            return false;
        }
        if (SeedIndex + 1 < C4SeedCount)
        {
            ++SeedIndex;
            if (!BeginSeed(Seeds[SeedIndex]))
            {
                return true;
            }
            Stage = 2;
            return false;
        }

        if (!Test.TestEqual(TEXT("C4 PIE completed all three seeds"), EvidenceBySeed.Num(), C4SeedCount))
        {
            return true;
        }
        for (const FC4MapRunEvidence& Evidence : EvidenceBySeed)
        {
            Test.TestTrue(FString::Printf(TEXT("Seed %u has partial-retreat negative control"), Evidence.Seed),
                Evidence.DisengagingMembers > 0 && Evidence.ControlledMembers > 0);
            Test.TestTrue(FString::Printf(TEXT("Seed %u replaced invalidated cover"), Evidence.Seed),
                Evidence.CoverAfterDisable.IsValid() &&
                    Evidence.CoverAfterDisable != Evidence.FirstDisabledCover);
            Test.TestTrue(FString::Printf(TEXT("Seed %u replanned after dynamic obstacle"), Evidence.Seed),
                Evidence.ObstacleRevision > Evidence.CoverReselectRevision);
            Test.TestTrue(FString::Printf(TEXT("Seed %u reorganized and resumed action"), Evidence.Seed),
                Evidence.ReorganizationEvents > 0 && Evidence.ReorganizeMovementDistance > 2.f);
            Test.TestTrue(FString::Printf(TEXT("Seed %u resumed fire without refilling organization"), Evidence.Seed),
                Evidence.ReorganizeFireEvents > 0 &&
                    Evidence.OrganizationAfterReengage <= Evidence.OrganizationBeforeReengage &&
                    Evidence.OrganizationAfterReengage < Evidence.MaxOrganization);
            Test.TestTrue(FString::Printf(TEXT("Seed %u transcript contains acceptance states"), Evidence.Seed),
                Evidence.SuppressionTranscript.Contains(TEXT("Disengaging")) &&
                Evidence.SuppressionTranscript.Contains(TEXT("Reorganizing")));
            Test.AddInfo(FString::Printf(
                TEXT("C4 seed=%u disengage=%d control=%d cover=%s>%s coverRev=%d obstacleRev=%d reorg=%d move=%.1f fire=%d org=%.2f/%.2f suppression=%08X key=%08X terminal=%016llX"),
                Evidence.Seed, Evidence.DisengagingMembers, Evidence.ControlledMembers,
                *Evidence.FirstDisabledCover.ToString(EGuidFormats::Short),
                *Evidence.CoverAfterDisable.ToString(EGuidFormats::Short),
                Evidence.CoverReselectRevision, Evidence.ObstacleRevision, Evidence.ReorganizationEvents,
                Evidence.ReorganizeMovementDistance, Evidence.ReorganizeFireEvents,
                Evidence.OrganizationAfterReengage, Evidence.MaxOrganization,
                Evidence.SuppressionChecksum, Evidence.KeyEventChecksum, Evidence.TerminalChecksum));
        }
        GameMode->ClearM2ForcesForTest();
        if (!Test.TestTrue(TEXT("Production ClearM2Forces unbinds C4"),
                Simulation->GetSuppressionSimulationSubsystem() == nullptr) ||
            !Test.TestTrue(TEXT("Production ClearM2Forces resets C4 state and transcript"),
                Suppression->GetUnitStates().IsEmpty() && Suppression->GetStateTranscript().IsEmpty()))
        {
            return true;
        }
        return true;
    }
    return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2SuppressionC4MapTest,
    "HOMG2.M2.SuppressionC4MapPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2SuppressionC4MapTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->PlayWorld)
    {
        AddError(TEXT("Start C4 suppression PIE test outside PIE"));
        return false;
    }

    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(C4MapPackage));
    ADD_LATENT_AUTOMATION_COMMAND(FC4StartPIECommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FC4SuppressionPIEScenarioCommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
