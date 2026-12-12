#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Simulation/UnitModel.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M2/M2BehaviorEvidence.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2LocalPerception.h"
#include "M2/M2NavigationController.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "M2/M2TacticalDecision.h"
#include "NavigationSystem.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
constexpr float C2FixedStep = 0.05f;
constexpr int32 C2StepCount = 24;
constexpr int32 C2SeedCount = 3;
const TCHAR* C2MapPackage = TEXT("/Game/Maps/M2/L_M2_Field");

UWorld* FindC2PIEWorld()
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

AM2SceneCover* SpawnC2Cover(UWorld* World, const FVector& Location, const FGuid& StableId,
    const FRotator& Rotation)
{
    const FTransform Transform(Rotation, Location, FVector(1.6f, 0.65f, 1.8f));
    AM2SceneCover* Cover = World->SpawnActorDeferred<AM2SceneCover>(AM2SceneCover::StaticClass(), Transform);
    if (Cover)
    {
        Cover->SetStableId(StableId);
        Cover->SetSceneLabel(FString::Printf(TEXT("C2 cover %s"), *StableId.ToString(EGuidFormats::Short)));
        Cover->FinishSpawning(Transform);
    }
    return Cover;
}

const FM2LocalCandidate* FindC2CoverCandidate(const FM2LocalUnitObservation& Observation, const FGuid& CoverId)
{
    return Observation.Candidates.FindByPredicate([&CoverId](const FM2LocalCandidate& Candidate)
    {
        return Candidate.Kind == EM2LocalCandidateKind::SeekCover && Candidate.CoverId == CoverId &&
            Candidate.bFeasible;
    });
}

const FM2TacticalDecisionEvent* FindC2DecisionEvent(const UM2TacticalDecisionSubsystem* Utility,
    const FGuid& MemberId, int32 StepIndex)
{
    return Utility->GetDecisionEvents().FindByPredicate(
        [&MemberId, StepIndex](const FM2TacticalDecisionEvent& Event)
        {
            return Event.MemberId == MemberId && Event.StepIndex == StepIndex;
        });
}

bool IsC2PushAction(EM2LocalCandidateKind Action)
{
    return Action == EM2LocalCandidateKind::Advance || Action == EM2LocalCandidateKind::ApproachVisibleThreat;
}

struct FC2RunResult
{
    uint32 Seed = 0;
    EM2TacticalPreference Tactic = EM2TacticalPreference::Conservative;
    int32 ObservedEvents = 0;
    int32 PushEvents = 0;
    int32 CoverEvents = 0;
    int32 MovedObservers = 0;
    int32 FormationOverlapSteps = 0;
    int32 MaxFormationOverlapPairs = 0;
    int32 MaxDuplicateCoverClaims = 0;
    int32 StallReplans = 0;
    int32 BlockedNavigationDecisions = 0;
    int32 WaitingNavigationDecisions = 0;
    int32 ArrivalEvents = 0;
    float MeanOrderProgressUU = 0.f;
    uint32 KeyEventChecksum = 0;
    uint64 TerminalChecksum = 0;
    FVector OrderTarget = FVector::ZeroVector;
    FString TacticalTranscript;
    FString SimulationTranscript;
    FString NavigationTranscript;
};
}

class FC2StartPIECommand final : public IAutomationLatentCommand
{
public:
    FC2StartPIECommand(FAutomationTestBase& InTest, const FString& MapPackage)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
        EditorPlaySettings = TStrongObjectPtr<ULevelEditorPlaySettings>(
            NewObject<ULevelEditorPlaySettings>(GetTransientPackage()));
        EditorPlaySettings->SetPlayNetMode(PIE_Standalone);
        EditorPlaySettings->SetRunUnderOneProcess(true);
        EditorPlaySettings->SetPlayNumberOfClients(1);

        Params.EditorPlaySettings = EditorPlaySettings.Get();
        Params.GlobalMapOverride = MapPackage;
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
            Test.AddError(TEXT("Requesting C2 PIE session timed out"));
            return true;
        }
        if (!bRequested)
        {
            bRequested = true;
            GEditor->RequestPlaySession(Params);
            return false;
        }
        return FindC2PIEWorld() != nullptr;
    }

private:
    FAutomationTestBase& Test;
    TStrongObjectPtr<ULevelEditorPlaySettings> EditorPlaySettings;
    FRequestPlaySessionParams Params;
    double StartTime = 0.0;
    bool bRequested = false;
};

class FC2TacticalPIEScenarioCommand final : public IAutomationLatentCommand
{
public:
    explicit FC2TacticalPIEScenarioCommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
    }

    virtual bool Update() override
    {
        if (FPlatformTime::Seconds() - StartTime > 300.0)
        {
            Test.AddError(TEXT("C2 tactical PIE scenario timed out"));
            return true;
        }

        UWorld* World = FindC2PIEWorld();
        if (!World)
        {
            return false;
        }

        if (Stage == 0)
        {
            for (TActorIterator<AM2SceneService> It(World); It; ++It)
            {
                SceneService = *It;
                break;
            }
            GameMode = World->GetAuthGameMode<AFieldGameMode>();
            UnitModel = World->GetSubsystem<UUnitModel>();
            Simulation = World->GetSubsystem<UM2FixedStepSimulation>();
            Tactical = World->GetSubsystem<UM2TacticalDecisionSubsystem>();
            Navigation = World->GetSubsystem<UM2NavigationController>();
            Perception = World->GetSubsystem<UM2LocalPerceptionSubsystem>();
            NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);

            if (!SceneService || !GameMode || !UnitModel || !Simulation || !Tactical || !Navigation ||
                !Perception || !NavigationSystem)
            {
                if (FPlatformTime::Seconds() - StartTime > 20.0)
                {
                    Test.AddError(TEXT("C2 PIE is missing required scene or simulation subsystems"));
                    return true;
                }
                return false;
            }

            if (!GameMode->IsSingleRoundMode() && !GameMode->InitializeM2ForcesForTest())
            {
                Test.AddError(TEXT("C2 PIE failed to initialize single-round forces"));
                return true;
            }

            Session = GameMode->GetMatchSession();
            MemberIds = GameMode->GetM2MemberIds();
            if (!Test.TestNotNull(TEXT("C2 PIE MatchSession exists"), Session) ||
                !Test.TestTrue(TEXT("C2 PIE has full M2 force"), MemberIds.Num() == 12))
            {
                return true;
            }

            Session->StopClock();
            Session->SetTestDetailsAuthorization(true);
            if (!Session->ConfigureAndStartClock(World, 15.f, 95.f, 10.f, true))
            {
                Test.AddError(TEXT("C2 PIE failed to configure its deterministic MatchSession clock"));
                return true;
            }
            // Keep ClockWorld valid for deployment commands. The scenario runs synchronously
            // inside one latent command, so the real-time phase timer cannot tick mid-run.
            Simulation->ClearCoordinationSubsystem();
            // C2 tactic comparison is a single-variable fixture. D2 damage changes
            // organization between policy runs and is covered by dedicated D2 tests.
            Simulation->ClearCombatSimulationSubsystem();
            Simulation->ClearUnitStateResolverSubsystem();
            Simulation->SetTestAutomaticTickEnabled(false);
            if (Simulation->IsRunning())
            {
                Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
            }
            Tactical->SetTestDecisionRingCapacity(8192);

            const FFieldMatchSnapshot Snapshot = Session->GetSnapshot();
            if (Snapshot.Battalions.Num() != 2)
            {
                Test.AddError(TEXT("C2 PIE requires two committed-order battalions"));
                return true;
            }
            BattalionId = Snapshot.Battalions[0].Id;

            TArray<FGuid> VanguardIds;
            TArray<FGuid> OppositionIds;
            for (const FGuid& MemberId : MemberIds)
            {
                FUnitSimulationSnapshot Unit;
                if (!UnitModel->ReadSimulationUnit(MemberId, Unit))
                {
                    Test.AddError(FString::Printf(TEXT("Cannot read C2 unit %s"), *MemberId.ToString()));
                    return true;
                }
                (Unit.Team == EUnitTeam::Vanguard ? VanguardIds : OppositionIds).Add(MemberId);
            }
            if (VanguardIds.Num() < 2 || OppositionIds.Num() < 2)
            {
                Test.AddError(TEXT("C2 PIE requires at least two units per team"));
                return true;
            }
            ObserverIds = {VanguardIds[0], VanguardIds[1]};
            ThreatIds = {OppositionIds[0], OppositionIds[1]};

            InitialLocations.Add(ObserverIds[0], FVector(-2500.f, -1200.f, 100.f));
            InitialLocations.Add(ObserverIds[1], FVector(-2450.f, -900.f, 100.f));
            InitialLocations.Add(ThreatIds[0], FVector(-1200.f, -1200.f, 100.f));
            InitialLocations.Add(ThreatIds[1], FVector(-1250.f, -900.f, 100.f));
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

            CoverIds = {
                FGuid(0xC2006001u, 0xC2007001u, 0xC2008001u, 0xC2009001u),
                FGuid(0xC2006002u, 0xC2007002u, 0xC2008002u, 0xC2009002u),
                FGuid(0xC2006003u, 0xC2007003u, 0xC2008003u, 0xC2009003u)
            };
            Covers.Add(SpawnC2Cover(World, FVector(-1850.f, -1000.f, 120.f), CoverIds[0], FRotator::ZeroRotator));
            Covers.Add(SpawnC2Cover(World, FVector(-1650.f, -850.f, 120.f), CoverIds[1], FRotator(0.f, 45.f, 0.f)));
            Covers.Add(SpawnC2Cover(World, FVector(-1450.f, -700.f, 120.f), CoverIds[2], FRotator(0.f, 90.f, 0.f)));
            if (Covers.Contains(nullptr))
            {
                Test.AddError(TEXT("C2 PIE failed to spawn deterministic cover fixture"));
                return true;
            }

            SceneService->RefreshScene();
            if (!RestoreInitialMass(100.f))
            {
                return true;
            }
            NavigationSystem->Build();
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

            RunOpenFieldComparison();
            RunTacticComparison();
            RunRetargetTest();
            RunCoverInvalidationTest();
            RunDeterminismReplayTest();
            return true;
        }
        return false;
    }

private:
    bool RestoreInitialMass(float ObserverHealth, const bool bCoversAvailable = true)
    {
        for (const FGuid& MemberId : MemberIds)
        {
            const FVector* InitialLocation = InitialLocations.Find(MemberId);
            if (!InitialLocation || !UnitModel->SetHealth(MemberId,
                ObserverIds.Contains(MemberId) ? ObserverHealth : 100.f) ||
                !UnitModel->SetUnitLocation(MemberId, *InitialLocation))
            {
                Test.AddError(FString::Printf(TEXT("Cannot restore C2 initial Mass state for %s"),
                    *MemberId.ToString(EGuidFormats::Short)));
                return false;
            }
        }
        // Toggle every authored and test cover. The map contains authored covers in
        // addition to the three C2 fixture covers; leaving those enabled invalidates
        // the open-ground control.
        for (const TObjectPtr<AM2SceneCover>& Cover : SceneService->GetCovers())
        {
            if (IsValid(Cover) && !SceneService->SetCoverAvailable(Cover->GetStableId(), bCoversAvailable))
            {
                Test.AddError(FString::Printf(TEXT("Cannot set C2 cover availability for %s"),
                    *Cover->GetStableId().ToString(EGuidFormats::Short)));
                return false;
            }
        }
        SceneService->RefreshScene();
        return true;
    }

    bool CommitTacticOrder(EM2TacticalPreference Tactic, const FVector& Target)
    {
        if (Simulation->IsRunning())
        {
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        }
        if (Session->GetSnapshot().Phase != EFieldMatchPhase::Deployment &&
            !Session->SetTestMatchPhase(EFieldMatchPhase::Deployment))
        {
            Test.AddError(FString::Printf(
                TEXT("C2 PIE could not enter Deployment from phase %d for committed order"),
                static_cast<int32>(Session->GetSnapshot().Phase)));
            return false;
        }
        // A phase callback may have started the default-seed run. Keep the order commit
        // phase mutation-free, then explicitly start the requested seed below.
        if (Simulation->IsRunning())
        {
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        }
        auto ReportFailure = [this](const TCHAR* StageName, const FFieldCommandResult& CommandResult)
        {
            Test.AddError(FString::Printf(TEXT("C2 order %s failed: code=%d reason=%s"), StageName,
                static_cast<int32>(CommandResult.Code), *CommandResult.Reason.ToString()));
        };
        const FFieldCommandResult BeginResult = Session->BeginBattalionTargetSelection(BattalionId);
        if (!BeginResult.Succeeded())
        {
            ReportFailure(TEXT("begin"), BeginResult);
            return false;
        }
        const FFieldCommandResult TargetResult = Session->SetBattalionOrderDraftTarget(Target);
        if (!TargetResult.Succeeded())
        {
            ReportFailure(TEXT("target"), TargetResult);
            return false;
        }
        const FFieldCommandResult TacticResult = Session->SetBattalionOrderDraftTactic(BattalionId,
            Tactic == EM2TacticalPreference::Aggressive ? EFieldBattalionTactic::Aggressive :
                EFieldBattalionTactic::Conservative);
        if (!TacticResult.Succeeded())
        {
            ReportFailure(TEXT("tactic"), TacticResult);
            return false;
        }
        const FFieldCommandResult CommitResult = Session->CommitBattalionOrderDraft(BattalionId);
        if (!CommitResult.Succeeded())
        {
            ReportFailure(TEXT("commit"), CommitResult);
            return false;
        }
        if (!Session->SetTestMatchPhase(EFieldMatchPhase::Spectating))
        {
            Test.AddError(TEXT("C2 PIE could not set Spectating after committed order"));
            return false;
        }
        // The phase-change callback may start the configured default run. Freeze it before
        // starting the explicit seed used by this replay.
        if (Simulation->IsRunning())
        {
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        }
        return true;
    }

    bool StartExplicitRun(uint32 Seed)
    {
        if (!Simulation->StartSimulation(MemberIds, Seed))
        {
            Test.AddError(FString::Printf(TEXT("C2 PIE failed to start seed %u"), Seed));
            return false;
        }
        return true;
    }

    bool RunFixedSteps(int32 StepCount)
    {
        for (int32 Step = 0; Step < StepCount; ++Step)
        {
            Simulation->AdvanceRenderTime(C2FixedStep);
        }
        return true;
    }

    FC2RunResult RunOne(uint32 Seed, EM2TacticalPreference Tactic, const FVector& Target,
        float ObserverHealth = 60.f, const bool bCoversAvailable = true)
    {
        FC2RunResult Result;
        Result.Seed = Seed;
        Result.Tactic = Tactic;
        if (!RestoreInitialMass(ObserverHealth, bCoversAvailable) ||
            !CommitTacticOrder(Tactic, Target) || !StartExplicitRun(Seed))
        {
            return Result;
        }
        Simulation->SetTestFixedStepObserver([this, &Result](const int32,
            const TConstArrayView<FUnitSimulationSnapshot> Samples)
        {
            int32 OverlapPairs = 0;
            const float MinimumSpacing = 2.f * Navigation->GetConfiguration().AgentRadius +
                Navigation->GetConfiguration().SeparationPadding;
            for (int32 LeftIndex = 0; LeftIndex < Samples.Num(); ++LeftIndex)
            {
                for (int32 RightIndex = LeftIndex + 1; RightIndex < Samples.Num(); ++RightIndex)
                {
                    if (Samples[LeftIndex].Team == Samples[RightIndex].Team &&
                        FVector::DistSquared2D(Samples[LeftIndex].Location, Samples[RightIndex].Location) <
                            FMath::Square(MinimumSpacing))
                    {
                        ++OverlapPairs;
                    }
                }
            }
            if (OverlapPairs > 0) ++Result.FormationOverlapSteps;
            Result.MaxFormationOverlapPairs = FMath::Max(Result.MaxFormationOverlapPairs, OverlapPairs);

            TMap<FGuid, int32> CoverClaimCounts;
            for (const FUnitSimulationSnapshot& Sample : Samples)
            {
                const FM2TacticalActionDecision* Decision = Tactical->GetDecision(Sample.MemberId);
                if (Decision && Decision->Action == EM2LocalCandidateKind::SeekCover && Decision->CoverId.IsValid())
                {
                    ++CoverClaimCounts.FindOrAdd(Decision->CoverId);
                }
            }
            for (const TPair<FGuid, int32>& Claim : CoverClaimCounts)
            {
                Result.MaxDuplicateCoverClaims = FMath::Max(Result.MaxDuplicateCoverClaims,
                    FMath::Max(0, Claim.Value - 1));
            }
        });
        RunFixedSteps(C2StepCount);
        Simulation->ClearTestFixedStepObserver();
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);

        const FM2NavigationRunSummary& NavigationSummary = Navigation->GetRunSummary();
        Result.StallReplans = NavigationSummary.StallReplanCount;
        Result.BlockedNavigationDecisions = NavigationSummary.BlockedDecisionCount;
        Result.WaitingNavigationDecisions = NavigationSummary.WaitingDecisionCount;
        Result.ArrivalEvents = NavigationSummary.ArrivalCount;
        float ProgressTotal = 0.f;
        int32 ProgressSamples = 0;
        for (const FGuid& ObserverId : ObserverIds)
        {
            const FVector* InitialLocation = InitialLocations.Find(ObserverId);
            FUnitSimulationSnapshot FinalUnit;
            const FM2TacticalActionDecision* Decision = Tactical->GetDecision(ObserverId);
            if (InitialLocation && UnitModel->ReadSimulationUnit(ObserverId, FinalUnit))
            {
                Result.MovedObservers += FVector::DistSquared2D(*InitialLocation, FinalUnit.Location) > 1.f ? 1 : 0;
                if (Decision && FMath::IsFinite(Decision->OrderTarget.X) &&
                    FMath::IsFinite(Decision->OrderTarget.Y) && FMath::IsFinite(Decision->OrderTarget.Z))
                {
                    ProgressTotal += FVector::Dist2D(*InitialLocation, Decision->OrderTarget) -
                        FVector::Dist2D(FinalUnit.Location, Decision->OrderTarget);
                    ++ProgressSamples;
                }
            }
        }
        Result.MeanOrderProgressUU = ProgressSamples > 0 ? ProgressTotal / ProgressSamples : 0.f;

        for (const FM2TacticalDecisionEvent& Event : Tactical->GetDecisionEvents())
        {
            if (!ObserverIds.Contains(Event.MemberId))
            {
                continue;
            }
            ++Result.ObservedEvents;
            Result.PushEvents += IsC2PushAction(Event.Action) ? 1 : 0;
            Result.CoverEvents += Event.Action == EM2LocalCandidateKind::SeekCover ? 1 : 0;
        }
        if (const FM2TacticalActionDecision* Decision = Tactical->GetDecision(ObserverIds[0]))
        {
            Result.OrderTarget = Decision->OrderTarget;
        }
        Result.KeyEventChecksum = Simulation->GetKeyEventChecksum();
        Result.TerminalChecksum = Simulation->GetTerminalStateChecksum();
        Result.TacticalTranscript = Tactical->GetDecisionTranscript();
        Result.SimulationTranscript = Simulation->GetKeyEventTranscript();
        Result.NavigationTranscript = Navigation->GetEventTranscript();
        const FString ScenarioLabel = bCoversAvailable ? TEXT("covered") : TEXT("open");
        const FString Evidence = FString::Printf(
            TEXT("seed=%u\ntactic=%d\nobserver_health=%d\ncover_available=%d\n"),
            Seed, static_cast<int32>(Tactic), FMath::RoundToInt(ObserverHealth), bCoversAvailable ? 1 : 0) +
            Result.TacticalTranscript + TEXT("\n--NAVIGATION--\n") + Result.NavigationTranscript +
            TEXT("\n--FIXED_STEP--\n") + Result.SimulationTranscript;
        Test.TestTrue(TEXT("C2 saves the deterministic action/navigation event record"),
            M2BehaviorEvidence::SaveRun(FString::Printf(TEXT("C2_%s_seed_%08X_tactic_%d"),
                *ScenarioLabel, Seed, static_cast<int32>(Tactic)), Evidence));
        return Result;
    }

    void RunOpenFieldComparison()
    {
        const uint32 Seeds[C2SeedCount] = {0xC200A001u, 0xC200A002u, 0xC200A003u};
        const FVector CommandTarget(1800.f, -1200.f, 100.f);
        int32 CoveredCoverActions = 0;
        int32 OpenCoverActions = 0;
        for (const uint32 Seed : Seeds)
        {
            const FC2RunResult Covered = RunOne(Seed, EM2TacticalPreference::Conservative,
                CommandTarget, 60.f, true);
            const FC2RunResult Open = RunOne(Seed, EM2TacticalPreference::Conservative,
                CommandTarget, 60.f, false);
            CoveredCoverActions += Covered.CoverEvents;
            OpenCoverActions += Open.CoverEvents;
            Test.TestEqual(FString::Printf(TEXT("Open-field seed %u has no available cover candidates"), Seed),
                Open.CoverEvents, 0);
            Test.TestTrue(FString::Printf(TEXT("Seed %u records cover use only in covered terrain"), Seed),
                Covered.CoverEvents > Open.CoverEvents);
            Test.TestEqual(FString::Printf(TEXT("Open-field seed %u stays deterministic"), Seed),
                RunOne(Seed, EM2TacticalPreference::Conservative, CommandTarget, 60.f, false).KeyEventChecksum,
                Open.KeyEventChecksum);
        }
        Test.TestTrue(TEXT("Paired terrain experiment changes cover use"),
            CoveredCoverActions > OpenCoverActions);
        Test.AddInfo(FString::Printf(TEXT("E1 open-ground vs covered approach: openCoverActions=%d coveredCoverActions=%d"),
            OpenCoverActions, CoveredCoverActions));
    }

    void RunTacticComparison()
    {
        const uint32 Seeds[C2SeedCount] = {0xC200A001u, 0xC200A002u, 0xC200A003u};
        const FVector CommandTarget(1800.f, -1200.f, 100.f);
        FC2RunResult Results[C2SeedCount][2];
        for (int32 SeedIndex = 0; SeedIndex < C2SeedCount; ++SeedIndex)
        {
            Results[SeedIndex][0] = RunOne(Seeds[SeedIndex], EM2TacticalPreference::Conservative, CommandTarget);
            Results[SeedIndex][1] = RunOne(Seeds[SeedIndex], EM2TacticalPreference::Aggressive, CommandTarget);
            Test.TestTrue(FString::Printf(TEXT("Seed %u recorded actual action events"), Seeds[SeedIndex]),
                Results[SeedIndex][0].ObservedEvents > 0 && Results[SeedIndex][1].ObservedEvents > 0);
            Test.TestTrue(FString::Printf(TEXT("Seed %u Aggressive push tendency exceeds Conservative"), Seeds[SeedIndex]),
                Results[SeedIndex][1].PushEvents > Results[SeedIndex][0].PushEvents);
            Test.TestTrue(FString::Printf(TEXT("Seed %u Conservative cover tendency exceeds Aggressive"), Seeds[SeedIndex]),
                Results[SeedIndex][0].CoverEvents > Results[SeedIndex][1].CoverEvents);
            Test.TestEqual(FString::Printf(TEXT("Seed %u Conservative decisions use committed target"), Seeds[SeedIndex]),
                Results[SeedIndex][0].OrderTarget, CommandTarget);
            Test.TestEqual(FString::Printf(TEXT("Seed %u Aggressive decisions use committed target"), Seeds[SeedIndex]),
                Results[SeedIndex][1].OrderTarget, CommandTarget);
        }

        int32 AggressivePush = 0;
        int32 ConservativePush = 0;
        int32 AggressiveCover = 0;
        int32 ConservativeCover = 0;
        for (int32 SeedIndex = 0; SeedIndex < C2SeedCount; ++SeedIndex)
        {
            AggressivePush += Results[SeedIndex][1].PushEvents;
            ConservativePush += Results[SeedIndex][0].PushEvents;
            AggressiveCover += Results[SeedIndex][1].CoverEvents;
            ConservativeCover += Results[SeedIndex][0].CoverEvents;
        }
        Test.TestTrue(TEXT("Aggregated Aggressive Advance/Approach tendency is higher"), AggressivePush > ConservativePush);
        Test.TestTrue(TEXT("Aggregated Conservative feasible SeekCover tendency is higher"), ConservativeCover > AggressiveCover);
        Test.AddInfo(FString::Printf(
            TEXT("C2 multi-seed action evidence: Aggressive push=%d cover=%d; Conservative push=%d cover=%d"),
            AggressivePush, AggressiveCover, ConservativePush, ConservativeCover));
        for (int32 SeedIndex = 0; SeedIndex < C2SeedCount; ++SeedIndex)
        {
            for (int32 TacticIndex = 0; TacticIndex < 2; ++TacticIndex)
            {
                const FC2RunResult& Result = Results[SeedIndex][TacticIndex];
                Test.AddInfo(FString::Printf(TEXT("E1 C2 seed=%u tactic=%d moved=%d progressUU=%.1f coverActions=%d overlapSteps=%d maxOverlapPairs=%d duplicateCoverClaims=%d stallReplans=%d blocked=%d waiting=%d arrivals=%d"),
                    Result.Seed, static_cast<int32>(Result.Tactic), Result.MovedObservers,
                    Result.MeanOrderProgressUU, Result.CoverEvents, Result.FormationOverlapSteps,
                    Result.MaxFormationOverlapPairs, Result.MaxDuplicateCoverClaims, Result.StallReplans,
                    Result.BlockedNavigationDecisions, Result.WaitingNavigationDecisions, Result.ArrivalEvents));
            }
        }
    }

    void RunRetargetTest()
    {
        const uint32 Seed = 0xC200A010u;
        const FVector FirstTarget(1800.f, -1200.f, 100.f);
        const FVector NewTarget(2400.f, -600.f, 100.f);
        if (!RestoreInitialMass(100.f))
        {
            return;
        }
        // This sub-test isolates the command target as the sole Advance goal. The
        // aggressive utility then deterministically prefers order advance, making
        // the Navigation path goal directly observable.
        for (int32 ThreatIndex = 0; ThreatIndex < ThreatIds.Num(); ++ThreatIndex)
        {
            if (!UnitModel->SetUnitLocation(ThreatIds[ThreatIndex],
                FVector(2800.f, 1800.f + ThreatIndex * 250.f, 100.f)))
            {
                Test.AddError(TEXT("C2 retarget test could not move threats outside observation radius"));
                return;
            }
        }
        SceneService->RefreshScene();
        if (!CommitTacticOrder(EM2TacticalPreference::Aggressive, FirstTarget) || !StartExplicitRun(Seed))
        {
            return;
        }
        RunFixedSteps(5);
        const FM2TacticalActionDecision* Before = Tactical->GetDecision(ObserverIds[0]);
        FM2NavigationParticipantState BeforePath;
        if (!Test.TestNotNull(TEXT("Retarget test has an initial decision"), Before) ||
            !Navigation->GetParticipantState(ObserverIds[0], BeforePath))
        {
            return;
        }
        Test.TestEqual(TEXT("Initial tactical goal comes from MatchSession target"), Before->OrderTarget, FirstTarget);
        if (!Test.TestEqual(TEXT("Retarget setup chooses Advance"), Before->Action, EM2LocalCandidateKind::Advance))
        {
            return;
        }

        if (!Session->SetTestCommittedBattalionOrder(BattalionId, NewTarget))
        {
            Test.AddError(TEXT("Retarget test failed to update committed MatchSession order"));
            return;
        }
        const int32 RetargetStep = Simulation->GetStepIndex();
        RunFixedSteps(1);
        const FM2TacticalActionDecision* After = Tactical->GetDecision(ObserverIds[0]);
        FM2NavigationParticipantState AfterPath;
        if (!Test.TestNotNull(TEXT("Retarget test has a post-command decision"), After) ||
            !Navigation->GetParticipantState(ObserverIds[0], AfterPath))
        {
            return;
        }
        Test.TestEqual(TEXT("Tactical order target updates from committed MatchSession order"), After->OrderTarget, NewTarget);
        Test.TestEqual(TEXT("Tactical goal updates to the new command target"), After->GoalLocation, NewTarget);
        Test.TestEqual(TEXT("Navigation path goal updates in the next fixed step"), AfterPath.GoalLocation, NewTarget);
        Test.TestTrue(TEXT("Navigation path fingerprint changes after retarget"), AfterPath.PathFingerprint != BeforePath.PathFingerprint);
        const FM2TacticalDecisionEvent* Event = FindC2DecisionEvent(Tactical, ObserverIds[0], RetargetStep);
        if (Test.TestNotNull(TEXT("Retarget decision event exists"), Event))
        {
            Test.TestTrue(TEXT("Retarget invalidates retained action immediately"), Event->bImmediateInvalidation);
            Test.TestEqual(TEXT("Retarget event records the new order target"), Event->OrderTarget, NewTarget);
        }
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
    }

    void RunCoverInvalidationTest()
    {
        const uint32 Seed = 0xC200A020u;
        const FVector Target(1800.f, -1200.f, 100.f);
        if (!RestoreInitialMass(20.f) || !CommitTacticOrder(EM2TacticalPreference::Conservative, Target) ||
            !StartExplicitRun(Seed))
        {
            return;
        }
        RunFixedSteps(1);
        FGuid ObserverWithCover;
        FGuid FirstCover;
        for (const FGuid& ObserverId : ObserverIds)
        {
            const FM2TacticalActionDecision* Decision = Tactical->GetDecision(ObserverId);
            if (Decision && Decision->Action == EM2LocalCandidateKind::SeekCover && Decision->CoverId.IsValid())
            {
                ObserverWithCover = ObserverId;
                FirstCover = Decision->CoverId;
                break;
            }
        }
        if (!Test.TestTrue(TEXT("Real scene produces a Conservative SeekCover action"), ObserverWithCover.IsValid()))
        {
            return;
        }

        Test.TestTrue(TEXT("Disable the selected real cover"), SceneService->SetCoverAvailable(FirstCover, false));
        const int32 DisabledStep = Simulation->GetStepIndex();
        RunFixedSteps(1);
        const FM2TacticalActionDecision* AfterDisable = Tactical->GetDecision(ObserverWithCover);
        if (!Test.TestNotNull(TEXT("Decision exists after cover disable"), AfterDisable))
        {
            return;
        }
        Test.TestTrue(TEXT("Cover disable immediately reselects another feasible cover"),
            AfterDisable->Action == EM2LocalCandidateKind::SeekCover &&
            AfterDisable->CoverId.IsValid() && AfterDisable->CoverId != FirstCover);
        const FM2TacticalDecisionEvent* DisabledEvent = FindC2DecisionEvent(Tactical, ObserverWithCover, DisabledStep);
        if (Test.TestNotNull(TEXT("Cover disable decision event exists"), DisabledEvent))
        {
            Test.TestTrue(TEXT("Cover disable event is immediate invalidation"), DisabledEvent->bImmediateInvalidation);
        }

        const FM2LocalUnitObservation* Observation = Perception->GetObservation(ObserverWithCover);
        const FM2LocalCandidate* SelectedCandidate = Observation
            ? FindC2CoverCandidate(*Observation, AfterDisable->CoverId) : nullptr;
        if (!Test.TestNotNull(TEXT("Reselected cover has a real approach candidate"), SelectedCandidate))
        {
            return;
        }
        const FGuid OccupantId = ObserverIds[0] == ObserverWithCover ? ObserverIds[1] : ObserverIds[0];
        if (!Test.TestTrue(TEXT("Place a living unit on the reselected cover approach"),
            UnitModel->SetUnitLocation(OccupantId, SelectedCandidate->Location)))
        {
            return;
        }
        const FGuid OccupiedCover = AfterDisable->CoverId;
        const int32 OccupiedStep = Simulation->GetStepIndex();
        RunFixedSteps(1);
        const FM2TacticalActionDecision* AfterOccupancy = Tactical->GetDecision(ObserverWithCover);
        if (!Test.TestNotNull(TEXT("Decision exists after cover occupancy"), AfterOccupancy))
        {
            return;
        }
        Test.TestTrue(TEXT("Cover occupancy immediately reselects another feasible cover"),
            AfterOccupancy->Action == EM2LocalCandidateKind::SeekCover &&
            AfterOccupancy->CoverId.IsValid() && AfterOccupancy->CoverId != OccupiedCover);
        const FM2TacticalDecisionEvent* OccupiedEvent = FindC2DecisionEvent(Tactical, ObserverWithCover, OccupiedStep);
        if (Test.TestNotNull(TEXT("Cover occupancy decision event exists"), OccupiedEvent))
        {
            Test.TestTrue(TEXT("Cover occupancy event is immediate invalidation"), OccupiedEvent->bImmediateInvalidation);
        }
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
    }

    void RunDeterminismReplayTest()
    {
        const uint32 Seed = 0xC200A001u;
        const FVector Target(1800.f, -1200.f, 100.f);
        const FC2RunResult First = RunOne(Seed, EM2TacticalPreference::Aggressive, Target);
        const FC2RunResult Repeat = RunOne(Seed, EM2TacticalPreference::Aggressive, Target);
        Test.TestEqual(TEXT("C2 replay key-event checksum is deterministic"), Repeat.KeyEventChecksum, First.KeyEventChecksum);
        Test.TestEqual(TEXT("C2 replay terminal checksum is deterministic"), Repeat.TerminalChecksum, First.TerminalChecksum);
        Test.TestEqual(TEXT("C2 replay simulation transcript is deterministic"), Repeat.SimulationTranscript, First.SimulationTranscript);
        Test.TestEqual(TEXT("C2 replay tactical action transcript is deterministic"), Repeat.TacticalTranscript, First.TacticalTranscript);
        Test.TestEqual(TEXT("C2 replay navigation transcript is deterministic"), Repeat.NavigationTranscript, First.NavigationTranscript);
        Test.AddInfo(FString::Printf(TEXT("C2 replay determinism checksum=%08X terminal=%016llX"),
            First.KeyEventChecksum, First.TerminalChecksum));
    }

private:
    FAutomationTestBase& Test;
    double StartTime = 0.0;
    double BuildStart = 0.0;
    int32 Stage = 0;
    AM2SceneService* SceneService = nullptr;
    AFieldGameMode* GameMode = nullptr;
    UFieldMatchSession* Session = nullptr;
    UUnitModel* UnitModel = nullptr;
    UM2FixedStepSimulation* Simulation = nullptr;
    UM2TacticalDecisionSubsystem* Tactical = nullptr;
    UM2NavigationController* Navigation = nullptr;
    UM2LocalPerceptionSubsystem* Perception = nullptr;
    UNavigationSystemV1* NavigationSystem = nullptr;
    FGuid BattalionId;
    TArray<FGuid> MemberIds;
    TArray<FGuid> ObserverIds;
    TArray<FGuid> ThreatIds;
    TMap<FGuid, FVector> InitialLocations;
    TArray<FGuid> CoverIds;
    TArray<AM2SceneCover*> Covers;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2TacticalUtilityMapTest, "HOMG2.M2.TacticalUtilityMapPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2TacticalUtilityMapTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->PlayWorld)
    {
        AddError(TEXT("Start C2 tactical PIE test outside PIE"));
        return false;
    }

    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(C2MapPackage));
    ADD_LATENT_AUTOMATION_COMMAND(FC2StartPIECommand(*this, C2MapPackage));
    ADD_LATENT_AUTOMATION_COMMAND(FC2TacticalPIEScenarioCommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
