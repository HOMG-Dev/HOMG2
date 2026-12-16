#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Simulation/UnitModel.h"
#include "M1/FieldGameMode.h"
#include "M2/M2BehaviorEvidence.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2LocalPerception.h"
#include "M2/M2NavigationController.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "M2/M2TacticalDecision.h"
#include "M2/M2TeamCoordination.h"
#include "NavigationSystem.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
const TCHAR* C3MapPackage = TEXT("/Game/Maps/M2/L_M2_Field");
constexpr float C3FixedStepSeconds = 0.05f;
constexpr int32 C3StepCount = 18;
constexpr int32 C3SeedCount = 3;

UWorld* FindC3PIEWorld()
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

AM2SceneCover* SpawnC3Cover(UWorld* World, const FVector& Location, const FGuid& StableId,
    const FRotator& Rotation)
{
    const FTransform Transform(Rotation, Location, FVector(1.6f, 0.65f, 1.8f));
    AM2SceneCover* Cover = World->SpawnActorDeferred<AM2SceneCover>(AM2SceneCover::StaticClass(), Transform);
    if (Cover)
    {
        Cover->SetStableId(StableId);
        Cover->SetSceneLabel(FString::Printf(TEXT("C3 cover %s"), *StableId.ToString(EGuidFormats::Short)));
        Cover->FinishSpawning(Transform);
    }
    return Cover;
}

FUnitEquipmentProfile MakeC3Equipment(float Damage, float Range)
{
    FUnitEquipmentProfile Equipment;
    Equipment.Kind = EUnitEquipmentKind::DirectFire;
    Equipment.Damage = Damage;
    Equipment.Range = Range;
    Equipment.Radius = 0.f;
    Equipment.HitProbability = 1.f;
    return Equipment;
}

FM2BattalionOrder MakeC3Order(const FGuid& BattalionId, const FVector& Target,
    EM2TacticalPreference Tactic = EM2TacticalPreference::Aggressive)
{
    FM2BattalionOrder Order;
    Order.BattalionId = BattalionId;
    Order.TargetLocation = Target;
    Order.Type = EM2BattalionOrderType::Attack;
    Order.Tactic = Tactic;
    return Order;
}

struct FC3RunResult
{
    uint32 Seed = 0;
    bool bSignalsEnabled = false;
    int32 SignalCount = 0;
    int32 PairCompleteSignals = 0;
    int32 ValidD1CoverageSignals = 0;
    int32 RoleSwapSteps = 0;
    int32 DistinctMovers = 0;
    int32 DistinctSupporters = 0;
    int32 FormationOverlapSteps = 0;
    int32 MaxFormationOverlapPairs = 0;
    int32 MaxDuplicateCoverClaims = 0;
    int32 DamageEvents = 0;
    int32 ProjectileEvents = 0;
    int32 RestrictedDiagnostics = 0;
    uint32 CoordinationChecksum = 0;
    uint32 CombatChecksum = 0;
    uint32 KeyEventChecksum = 0;
    uint64 TerminalChecksum = 0;
    FString CoordinationTranscript;
    FString TacticalTranscript;
    FString CombatTranscript;
};
}

class FC3StartPIECommand final : public IAutomationLatentCommand
{
public:
    explicit FC3StartPIECommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
        EditorPlaySettings = TStrongObjectPtr<ULevelEditorPlaySettings>(
            NewObject<ULevelEditorPlaySettings>(GetTransientPackage()));
        EditorPlaySettings->SetPlayNetMode(PIE_Standalone);
        EditorPlaySettings->SetRunUnderOneProcess(true);
        EditorPlaySettings->SetPlayNumberOfClients(1);

        Params.EditorPlaySettings = EditorPlaySettings.Get();
        Params.GlobalMapOverride = C3MapPackage;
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
            Test.AddError(TEXT("C3 coordination PIE start timed out"));
            return true;
        }
        if (!bRequested)
        {
            bRequested = true;
            GEditor->RequestPlaySession(Params);
            return false;
        }
        return FindC3PIEWorld() != nullptr;
    }

private:
    FAutomationTestBase& Test;
    TStrongObjectPtr<ULevelEditorPlaySettings> EditorPlaySettings;
    FRequestPlaySessionParams Params;
    double StartTime = 0.0;
    bool bRequested = false;
};

class FC3CoordinationPIEScenarioCommand final : public IAutomationLatentCommand
{
public:
    explicit FC3CoordinationPIEScenarioCommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
    }

    virtual bool Update() override
    {
        if (FPlatformTime::Seconds() - StartTime > 300.0)
        {
            Test.AddError(TEXT("C3 coordination PIE scenario timed out"));
            return true;
        }
        UWorld* World = FindC3PIEWorld();
        if (!World)
        {
            return false;
        }
        if (Stage == 0)
        {
            if (!Initialize(World))
            {
                return true;
            }
            BuildStart = FPlatformTime::Seconds();
            Stage = 1;
            return false;
        }
        if (Stage == 1)
        {
            if (UNavigationSystemV1::IsNavigationBeingBuilt(World) ||
                FPlatformTime::Seconds() - BuildStart < 1.0)
            {
                return false;
            }
            RunSeedComparison();
            return true;
        }
        return false;
    }

private:
    bool Initialize(UWorld* World)
    {
        for (TActorIterator<AM2SceneService> It(World); It; ++It)
        {
            SceneService = *It;
            break;
        }
        GameMode = World->GetAuthGameMode<AFieldGameMode>();
        UnitModel = World->GetSubsystem<UUnitModel>();
        Simulation = World->GetSubsystem<UM2FixedStepSimulation>();
        Perception = World->GetSubsystem<UM2LocalPerceptionSubsystem>();
        Tactical = World->GetSubsystem<UM2TacticalDecisionSubsystem>();
        Coordination = World->GetSubsystem<UM2TeamCoordinationSubsystem>();
        Combat = World->GetSubsystem<UM2CombatSimulationSubsystem>();
        Navigation = World->GetSubsystem<UM2NavigationController>();
        NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
        if (!SceneService || !GameMode || !UnitModel || !Simulation || !Perception || !Tactical ||
            !Coordination || !Combat || !Navigation || !NavigationSystem)
        {
            Test.AddError(TEXT("C3 PIE missing scene, unit, simulation, tactical, combat, or coordination subsystem"));
            return false;
        }
        // Disable the production fortification rows before the editor rebuilds navigation.
        // This controlled C3 scenario owns its three fixture covers below; leaving the
        // authored grid in the Recast bake makes this signal comparison depend on map art.
        for (const TObjectPtr<AM2SceneCover>& Cover : SceneService->GetCovers())
        {
            if (IsValid(Cover)) SceneService->SetCoverAvailable(Cover->GetStableId(), false);
        }
        SceneService->RefreshScene();
        NavigationSystem->Build();
        if (GameMode->GetM2MemberIds().IsEmpty() && !GameMode->InitializeM2ForcesForTest())
        {
            Test.AddError(TEXT("C3 PIE could not initialize the full M2 force"));
            return false;
        }
        MemberIds = GameMode->GetM2MemberIds();
        if (!Test.TestEqual(TEXT("C3 PIE runs the full 12-unit M2 fixture"), MemberIds.Num(), 12))
        {
            return false;
        }

        if (Simulation->IsRunning())
        {
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        }
        FM2FixedStepConfiguration FixedConfiguration;
        FixedConfiguration.FixedStepSeconds = C3FixedStepSeconds;
        FixedConfiguration.MaxCatchUpStepsPerTick = 8;
        FixedConfiguration.DiagnosticRingCapacity = 512;
        FixedConfiguration.Seed = 0xC300C001u;
        FM2TacticalConfiguration TacticalConfiguration;
        TacticalConfiguration.OrderArrivalTolerance = Navigation->GetConfiguration().ArrivalTolerance;
        TacticalConfiguration.DecisionRingCapacity = 8192;
        FM2TeamCoordinationConfiguration CoordinationConfiguration;
        CoordinationConfiguration.MinimumRoleSteps = 3;
        CoordinationConfiguration.MaximumRoleSteps = 9;
        CoordinationConfiguration.CoverLeaseSteps = 6;
        CoordinationConfiguration.EventRingCapacity = 8192;
        FM2CombatSimulationConfiguration CombatConfiguration;
        CombatConfiguration.DirectFireCooldownSteps = 3;
        CombatConfiguration.AreaEffectCooldownSteps = 2;
        CombatConfiguration.ProjectileRingCapacity = 256;
        CombatConfiguration.DamageRingCapacity = 256;
        CombatConfiguration.DiagnosticRingCapacity = 2048;
        if (!Simulation->Configure(FixedConfiguration) ||
            !Perception->Configure(SceneService, 3500.f, 3000.f, 500.f, 600.f, 1.f) ||
            !Tactical->Configure(TacticalConfiguration) ||
            !Coordination->Configure(CoordinationConfiguration) ||
            !Combat->Configure(SceneService, CombatConfiguration))
        {
            Test.AddError(TEXT("C3 PIE subsystem configuration failed"));
            return false;
        }

        VanguardIds.Reset();
        OppositionIds.Reset();
        for (const FGuid& MemberId : MemberIds)
        {
            FUnitSimulationSnapshot Unit;
            if (!UnitModel->ReadSimulationUnit(MemberId, Unit))
            {
                return false;
            }
            (Unit.Team == EUnitTeam::Vanguard ? VanguardIds : OppositionIds).Add(MemberId);
        }
        if (!Test.TestTrue(TEXT("C3 PIE has at least two units per team"), VanguardIds.Num() >= 2 && OppositionIds.Num() >= 2))
        {
            return false;
        }
        FriendA = VanguardIds[0];
        FriendB = VanguardIds[1];
        EnemyA = OppositionIds[0];
        EnemyB = OppositionIds[1];

        // This is a one-time actor-state fixture, not a per-step coordinate script.
        // The existing C2 fixture supplies the local pair, cover geometry, and distant extra actors.
        InitialLocations.Reset();
        InitialLocations.Add(FriendA, FVector(-2500.f, -1200.f, 100.f));
        InitialLocations.Add(FriendB, FVector(-2450.f, -900.f, 100.f));
        InitialLocations.Add(EnemyA, FVector(-1200.f, -1200.f, 100.f));
        InitialLocations.Add(EnemyB, FVector(-1250.f, -900.f, 100.f));
        int32 ExtraVanguard = 0;
        int32 ExtraOpposition = 0;
        for (const FGuid& MemberId : MemberIds)
        {
            if (InitialLocations.Contains(MemberId))
            {
                continue;
            }
            FUnitSimulationSnapshot Unit;
            UnitModel->ReadSimulationUnit(MemberId, Unit);
            if (Unit.Team == EUnitTeam::Vanguard)
            {
                InitialLocations.Add(MemberId, FVector(-3200.f, 1600.f + ExtraVanguard++ * 250.f, 100.f));
            }
            else
            {
                InitialLocations.Add(MemberId, FVector(2800.f, 1600.f + ExtraOpposition++ * 250.f, 100.f));
            }
        }

        EquipmentByMember.Reset();
        for (const FGuid& MemberId : MemberIds)
        {
            EquipmentByMember.Add(MemberId, MakeC3Equipment(1.f, 10.f));
        }
        EquipmentByMember.FindOrAdd(FriendA) = MakeC3Equipment(20.f, 1600.f);
        EquipmentByMember.FindOrAdd(FriendB) = MakeC3Equipment(20.f, 1600.f);
        EquipmentByMember.FindOrAdd(EnemyA) = MakeC3Equipment(20.f, 1600.f);
        EquipmentByMember.FindOrAdd(EnemyB) = MakeC3Equipment(20.f, 1600.f);

        CoverIds = {
            FGuid(0xC3006001u, 0xC3007001u, 0xC3008001u, 0xC3009001u),
            FGuid(0xC3006002u, 0xC3007002u, 0xC3008002u, 0xC3009002u),
            FGuid(0xC3006003u, 0xC3007003u, 0xC3008003u, 0xC3009003u)
        };
        Covers.Add(SpawnC3Cover(World, FVector(-1850.f, -1000.f, 120.f), CoverIds[0], FRotator::ZeroRotator));
        Covers.Add(SpawnC3Cover(World, FVector(-1650.f, -850.f, 120.f), CoverIds[1], FRotator(0.f, 45.f, 0.f)));
        Covers.Add(SpawnC3Cover(World, FVector(-1450.f, -700.f, 120.f), CoverIds[2], FRotator(0.f, 90.f, 0.f)));
        if (Covers.Contains(nullptr))
        {
            Test.AddError(TEXT("C3 PIE failed to spawn deterministic cover fixture"));
            return false;
        }

        Simulation->SetLocalObservationSubsystem(Perception);
        Simulation->SetTacticalDecisionSubsystem(Tactical);
        Simulation->SetCoordinationSubsystem(Coordination);
        Simulation->SetCombatSimulationSubsystem(Combat);
        // C3 PIE validates coordination over a stable health population. D2 damage
        // application is covered by its own map PIE.
        Simulation->ClearUnitStateResolverSubsystem();
        if (!Navigation->IsConfigured() && !Navigation->Configure(SceneService, FM2NavigationConfiguration{}, C3FixedStepSeconds))
        {
            Test.AddError(TEXT("C3 PIE navigation configuration failed"));
            return false;
        }
        Simulation->SetNavigationController(Navigation);
        Simulation->SetTestAutomaticTickEnabled(false);
        SceneService->RefreshScene();
        NavigationSystem->Build();
        return true;
    }

    bool SetFixtureState()
    {
        for (const FGuid& MemberId : MemberIds)
        {
            const FVector* Location = InitialLocations.Find(MemberId);
            const FUnitEquipmentProfile* Equipment = EquipmentByMember.Find(MemberId);
            if (!Location || !Equipment || !UnitModel->SetHealth(MemberId, 100.f) ||
                !UnitModel->SetUnitLocation(MemberId, *Location) || !UnitModel->SetUnitEquipment(MemberId, *Equipment))
            {
                Test.AddError(FString::Printf(TEXT("C3 PIE failed to restore fixture member %s"),
                    *MemberId.ToString(EGuidFormats::Short)));
                return false;
            }
        }
        // Keep this deterministic C3 fixture isolated from production authored
        // fortification grids added to L_M2_Field. Only its three controlled covers
        // participate in the enabled/disabled signal comparison.
        for (const TObjectPtr<AM2SceneCover>& Cover : SceneService->GetCovers())
        {
            if (!IsValid(Cover)) continue;
            const bool bFixtureCover = CoverIds.Contains(Cover->GetStableId());
            SceneService->SetCoverAvailable(Cover->GetStableId(), bFixtureCover);
        }
        SceneService->RefreshScene();
        return true;
    }

    void SetOrders()
    {
        TArray<FM2BattalionOrder> Orders;
        TSet<FGuid> BattalionIds;
        for (const FGuid& MemberId : MemberIds)
        {
            FUnitSimulationSnapshot Unit;
            if (UnitModel->ReadSimulationUnit(MemberId, Unit))
            {
                BattalionIds.Add(Unit.BattalionId);
            }
        }
        for (const FGuid& BattalionId : BattalionIds)
        {
            Orders.Add(MakeC3Order(BattalionId, FVector(1800.f, -1200.f, 100.f)));
        }
        Tactical->SetBattalionOrders(Orders);
    }

    bool TargetPairSignal(const FM2TeamCoordinationSignal& Signal) const
    {
        return (Signal.ObserverId == FriendA && Signal.SourceMemberId == FriendB) ||
            (Signal.ObserverId == FriendB && Signal.SourceMemberId == FriendA);
    }

    bool PairActuallyMoved(int32 EvidenceStep) const
    {
        const TMap<FGuid, FVector>* Before = ActualLocationsByStep.Find(EvidenceStep - 1);
        const TMap<FGuid, FVector>* After = ActualLocationsByStep.Find(EvidenceStep);
        if (!Before || !After)
        {
            return false;
        }
        const FVector* BeforeA = Before->Find(FriendA);
        const FVector* BeforeB = Before->Find(FriendB);
        const FVector* AfterA = After->Find(FriendA);
        const FVector* AfterB = After->Find(FriendB);
        return (BeforeA && AfterA && FVector::DistSquared2D(*BeforeA, *AfterA) > 1.f) ||
            (BeforeB && AfterB && FVector::DistSquared2D(*BeforeB, *AfterB) > 1.f);
    }

    FC3RunResult RunOne(uint32 Seed, bool bSignalsEnabled)
    {
        FC3RunResult Result;
        Result.Seed = Seed;
        Result.bSignalsEnabled = bSignalsEnabled;
        if (!SetFixtureState())
        {
            return Result;
        }
        Tactical->ResetRun();
        Coordination->ResetRun();
        Coordination->SetTestSharedSignalsEnabled(bSignalsEnabled);
        Combat->ResetRun();
        SetOrders();
        ActualLocationsByStep.Reset();
        TMap<FGuid, FVector> StepStartLocations;
        for (const FGuid& MemberId : MemberIds)
        {
            FUnitSimulationSnapshot Unit;
            if (UnitModel->ReadSimulationUnit(MemberId, Unit)) StepStartLocations.Add(MemberId, Unit.Location);
        }
        ActualLocationsByStep.Add(-1, StepStartLocations);
        RunOverlapSteps = 0;
        MaxOverlapPairs = 0;
        Simulation->SetTestFixedStepObserver([this, &Result](int32 CompletedStep,
            TConstArrayView<FUnitSimulationSnapshot> Samples)
        {
            TMap<FGuid, FVector> Locations;
            for (const FUnitSimulationSnapshot& Unit : Samples) Locations.Add(Unit.MemberId, Unit.Location);
            const float MinimumSpacing = 2.f * Navigation->GetConfiguration().AgentRadius +
                Navigation->GetConfiguration().SeparationPadding;
            int32 OverlapPairs = 0;
            for (int32 Left = 0; Left < Samples.Num(); ++Left)
            {
                for (int32 Right = Left + 1; Right < Samples.Num(); ++Right)
                {
                    if (Samples[Left].Team == Samples[Right].Team &&
                        FVector::DistSquared2D(Samples[Left].Location, Samples[Right].Location) <
                            FMath::Square(MinimumSpacing)) ++OverlapPairs;
                }
            }
            if (OverlapPairs > 0) ++RunOverlapSteps;
            MaxOverlapPairs = FMath::Max(MaxOverlapPairs, OverlapPairs);
            TMap<FGuid, int32> CoverClaimCounts;
            for (const FUnitSimulationSnapshot& Sample : Samples)
            {
                const FM2TacticalActionDecision* Decision = Tactical->GetDecision(Sample.MemberId);
                if (Decision && Decision->Action == EM2LocalCandidateKind::SeekCover && Decision->CoverId.IsValid())
                    ++CoverClaimCounts.FindOrAdd(Decision->CoverId);
            }
            for (const TPair<FGuid, int32>& Claim : CoverClaimCounts)
            {
                Result.MaxDuplicateCoverClaims = FMath::Max(Result.MaxDuplicateCoverClaims,
                    FMath::Max(0, Claim.Value - 1));
            }
            ActualLocationsByStep.Add(CompletedStep - 1, MoveTemp(Locations));
        });
        if (!Simulation->StartSimulation(MemberIds, Seed))
        {
            Test.AddError(FString::Printf(TEXT("C3 PIE failed to start seed %u"), Seed));
            return Result;
        }
        for (int32 Step = 0; Step < C3StepCount && Simulation->IsRunning(); ++Step)
        {
            Simulation->AdvanceRenderTime(C3FixedStepSeconds);
        }
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        Simulation->ClearTestFixedStepObserver();
        Result.FormationOverlapSteps = RunOverlapSteps;
        Result.MaxFormationOverlapPairs = MaxOverlapPairs;
        TMap<FGuid, int32> CoverClaimCounts;
        for (const FGuid& MemberId : MemberIds)
        {
            const FM2TacticalActionDecision* Decision = Tactical->GetDecision(MemberId);
            if (Decision && Decision->Action == EM2LocalCandidateKind::SeekCover && Decision->CoverId.IsValid())
                ++CoverClaimCounts.FindOrAdd(Decision->CoverId);
        }
        for (const TPair<FGuid, int32>& Claim : CoverClaimCounts)
        {
            Result.MaxDuplicateCoverClaims = FMath::Max(Result.MaxDuplicateCoverClaims,
                FMath::Max(0, Claim.Value - 1));
        }

        TSet<FGuid> Movers;
        TSet<FGuid> Supporters;
        TSet<int32> SwapSteps;
        for (const FM2TeamCoordinationSignal& Signal : Coordination->GetSignalRing())
        {
            if (!TargetPairSignal(Signal))
            {
                continue;
            }
            ++Result.SignalCount;
            if (Signal.Role == EM2CoordinationRole::Mover)
            {
                Movers.Add(Signal.SourceMemberId);
            }
            else if (Signal.Role == EM2CoordinationRole::FireSupport)
            {
                Supporters.Add(Signal.SourceMemberId);
            }
            if (Signal.bRoleSwap)
            {
                SwapSteps.Add(Signal.StepIndex);
            }
            if (Signal.bPairCompletePreviousStep)
            {
                ++Result.PairCompleteSignals;
                const int32 EvidenceStep = Signal.StepIndex - 1;
                const FM2CombatDamageEvent* Damage = Combat->GetDamageEvents().FindByPredicate(
                    [&Signal, EvidenceStep](const FM2CombatDamageEvent& DamageEvent)
                    {
                        return DamageEvent.StepIndex == EvidenceStep &&
                            DamageEvent.DamageEventId == Signal.D1DamageEventId;
                    });
                if (Damage && PairActuallyMoved(EvidenceStep))
                {
                    ++Result.ValidD1CoverageSignals;
                }
            }
        }
        Result.RoleSwapSteps = SwapSteps.Num();
        Result.DistinctMovers = Movers.Num();
        Result.DistinctSupporters = Supporters.Num();
        Result.DamageEvents = Combat->GetDamageEvents().Num();
        Result.ProjectileEvents = Combat->GetProjectileEvents().Num();
        Result.RestrictedDiagnostics = Combat->GetDiagnostics().ContainsByPredicate(
            [](const FM2CombatDiagnostic& Diagnostic)
            {
                return Diagnostic.Code == EM2CombatDiagnosticCode::CoordinationRestricted;
            }) ? 1 : 0;
        Result.CoordinationChecksum = Coordination->GetCoordinationChecksum();
        Result.CombatChecksum = Combat->GetCombatChecksum();
        Result.KeyEventChecksum = Simulation->GetKeyEventChecksum();
        Result.TerminalChecksum = Simulation->GetTerminalStateChecksum();
        Result.CoordinationTranscript = Coordination->GetCoordinationTranscript();
        Result.TacticalTranscript = Tactical->GetDecisionTranscript();
        Result.CombatTranscript = Combat->GetCombatTranscript();
        const FString Evidence = FString::Printf(TEXT("seed=%u\nshared_signals=%d\n"),
            Seed, bSignalsEnabled ? 1 : 0) + Result.CoordinationTranscript +
            TEXT("\n--TACTICAL--\n") + Result.TacticalTranscript +
            TEXT("\n--COMBAT--\n") + Result.CombatTranscript;
        Test.TestTrue(TEXT("C3 saves coordination, tactical, and fire-support events"),
            M2BehaviorEvidence::SaveRun(FString::Printf(TEXT("C3_seed_%08X_signals_%d"),
                Seed, bSignalsEnabled ? 1 : 0), Evidence));
        Test.AddInfo(FString::Printf(
            TEXT("C3 seed=%u enabled=%d signals=%d pairComplete=%d validD1Pair=%d swaps=%d movers=%d supporters=%d dmg=%d proj=%d overlapSteps=%d maxOverlapPairs=%d maxDuplicateCoverClaims=%d restricted=%d coord=%08X combat=%08X key=%08X terminal=%016llX"),
            Seed, bSignalsEnabled ? 1 : 0, Result.SignalCount, Result.PairCompleteSignals,
            Result.ValidD1CoverageSignals, Result.RoleSwapSteps, Result.DistinctMovers,
            Result.DistinctSupporters, Result.DamageEvents, Result.ProjectileEvents,
            Result.FormationOverlapSteps, Result.MaxFormationOverlapPairs, Result.MaxDuplicateCoverClaims,
            Result.RestrictedDiagnostics, Result.CoordinationChecksum, Result.CombatChecksum,
            Result.KeyEventChecksum, Result.TerminalChecksum));
        return Result;
    }

    void RunSeedComparison()
    {
        const uint32 Seeds[C3SeedCount] = {0xC300B001u, 0xC300B002u, 0xC300B003u};
        int32 PassingSeeds = 0;
        for (int32 SeedIndex = 0; SeedIndex < C3SeedCount; ++SeedIndex)
        {
            const FC3RunResult Enabled = RunOne(Seeds[SeedIndex], true);
            const FC3RunResult Disabled = RunOne(Seeds[SeedIndex], false);
            const bool bHasEvidence = Enabled.PairCompleteSignals > 0 &&
                Enabled.ValidD1CoverageSignals > 0 &&
                Enabled.DistinctMovers >= 2 && Enabled.DistinctSupporters >= 2 &&
                Enabled.RoleSwapSteps > 0;
            if (bHasEvidence)
            {
                ++PassingSeeds;
            }
            Test.AddInfo(FString::Printf(TEXT("C3 seed %u paired movement/fire evidence: %s"),
                Seeds[SeedIndex], bHasEvidence ? TEXT("present") : TEXT("missing")));
            Test.TestEqual(FString::Printf(TEXT("C3 disabled seed %u emits no coordination signals"),
                Seeds[SeedIndex]), Disabled.SignalCount, 0);
            Test.TestEqual(FString::Printf(TEXT("C3 disabled seed %u has no role swaps"),
                Seeds[SeedIndex]), Disabled.RoleSwapSteps, 0);
            Test.TestFalse(FString::Printf(TEXT("C3 enabled seed %u contributes restricted-fire diagnostics"),
                Seeds[SeedIndex]), Enabled.RestrictedDiagnostics == 0);
            if (Test.TestTrue(FString::Printf(TEXT("C3 enabled seed %u and disabled control differ in combat"),
                Seeds[SeedIndex]), Enabled.CombatChecksum != Disabled.CombatChecksum ||
                Enabled.DamageEvents != Disabled.DamageEvents))
            {
                Test.TestTrue(FString::Printf(TEXT("C3 enabled seed %u and disabled control differ in fixed-step state"),
                    Seeds[SeedIndex]), Enabled.KeyEventChecksum != Disabled.KeyEventChecksum ||
                    Enabled.TerminalChecksum != Disabled.TerminalChecksum);
            }
        }
        Test.TestTrue(TEXT("At least two of three fixed seeds satisfy C3 acceptance"),
            PassingSeeds >= 2);
        Test.AddInfo(FString::Printf(TEXT("C3 multi-seed result: passing=%d/%d"), PassingSeeds, C3SeedCount));
    }

private:
    FAutomationTestBase& Test;
    double StartTime = 0.0;
    double BuildStart = 0.0;
    int32 Stage = 0;
    AM2SceneService* SceneService = nullptr;
    AFieldGameMode* GameMode = nullptr;
    UUnitModel* UnitModel = nullptr;
    UM2FixedStepSimulation* Simulation = nullptr;
    UM2LocalPerceptionSubsystem* Perception = nullptr;
    UM2TacticalDecisionSubsystem* Tactical = nullptr;
    UM2TeamCoordinationSubsystem* Coordination = nullptr;
    UM2CombatSimulationSubsystem* Combat = nullptr;
    UM2NavigationController* Navigation = nullptr;
    UNavigationSystemV1* NavigationSystem = nullptr;
    TArray<FGuid> MemberIds;
    TArray<FGuid> VanguardIds;
    TArray<FGuid> OppositionIds;
    TMap<FGuid, FVector> InitialLocations;
    TMap<FGuid, FUnitEquipmentProfile> EquipmentByMember;
    TMap<int32, TMap<FGuid, FVector>> ActualLocationsByStep;
    int32 RunOverlapSteps = 0;
    int32 MaxOverlapPairs = 0;
    TArray<FGuid> CoverIds;
    TArray<AM2SceneCover*> Covers;
    FGuid FriendA;
    FGuid FriendB;
    FGuid EnemyA;
    FGuid EnemyB;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2CoordinationMapTest,
    "HOMG2.M2.CoordinationMapPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2CoordinationMapTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->PlayWorld)
    {
        AddError(TEXT("Start C3 coordination PIE test outside PIE"));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(C3MapPackage));
    ADD_LATENT_AUTOMATION_COMMAND(FC3StartPIECommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FC3CoordinationPIEScenarioCommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
