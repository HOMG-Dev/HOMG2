#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include "CollisionQueryParams.h"
#include "Components/BoxComponent.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Simulation/UnitModel.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M2/M2BehaviorEvidence.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2NavigationController.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "M2/M2WireNavArea.h"
#include "NavModifierComponent.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationData.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
constexpr float TestFixedStep = 0.05f;
constexpr float TestAgentRadius = 35.f;
constexpr float TestGateHalfWidth = 160.f;
constexpr float SouthLane = -1200.f;
constexpr float NorthLane = 1200.f;
constexpr int32 ReplayStepCount = 600;
constexpr int32 ClosureStepLimit = 3000;

struct FReplayResult
{
    int32 Steps = 0;
    uint32 KeyEventChecksum = 0;
    uint64 TerminalChecksum = 0;
    FString SimulationTranscript;
    FString NavigationTranscript;
    FString FinalTransformTranscript;
    TMap<FGuid, FM2NavigationParticipantState> ParticipantStates;
    int32 VanguardGoalCount = 0;
    int32 OppositionGoalCount = 0;
    int32 VanguardGateCount = 0;
    int32 OppositionGateCount = 0;
    int32 BlockedDecisionCount = 0;
    int32 StallReplanCount = 0;
    int32 PathRejectionCount = 0;
    int32 PathReplacementCount = 0;
    TArray<FGuid> NorthAfterClosureMembers;
    TMap<FGuid, int32> NorthAfterClosureCrossingStep;
    TMap<FGuid, uint32> NorthAfterClosureCrossingFingerprint;
};

UWorld* FindPIEWorld()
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

AM2SceneBlocker* SpawnBlocker(UWorld* World, const FVector& Location, const FVector& Scale)
{
    const FTransform Transform(FRotator::ZeroRotator, Location, Scale);
    AM2SceneBlocker* Blocker = World->SpawnActorDeferred<AM2SceneBlocker>(
        AM2SceneBlocker::StaticClass(), Transform);
    if (Blocker)
    {
        Blocker->SetStableId(FGuid::NewGuid());
        Blocker->SetSceneLabel(FString::Printf(TEXT("B2 test blocker %s"), *Blocker->GetName()));
        Blocker->FinishSpawning(Transform);
    }
    return Blocker;
}

void CreateTwoGateFixture(UWorld* World)
{
    // The stock central wall ends at +/-800. These walls extend it to the map edges
    // and leave two 160uu openings centred at y=-1200 and y=+1200.
    SpawnBlocker(World, FVector(0.f, -2480.f, 200.f), FVector(2.f, 22.4f, 4.f));
    SpawnBlocker(World, FVector(0.f, -920.f, 200.f), FVector(2.f, 2.4f, 4.f));
    SpawnBlocker(World, FVector(0.f, 920.f, 200.f), FVector(2.f, 2.4f, 4.f));
    SpawnBlocker(World, FVector(0.f, 2480.f, 200.f), FVector(2.f, 22.4f, 4.f));
}

bool ProjectPoint(UNavigationSystemV1* NavigationSystem, const FVector& Point)
{
    FNavLocation Projected;
    return NavigationSystem && NavigationSystem->ProjectPointToNavigation(
        Point, Projected, FVector(160.f, 160.f, 220.f));
}

bool HasSynchronousPath(UWorld* World, const FVector& Start, const FVector& End)
{
    UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(World, Start, End);
    return Path && Path->IsValid() && !Path->IsPartial();
}

bool PathCrossesGate(const TArray<FVector>& Points, float Lane, float HalfWidth)
{
    for (int32 Index = 1; Index < Points.Num(); ++Index)
    {
        const FVector& Previous = Points[Index - 1];
        const FVector& Current = Points[Index];
        if ((Previous.X < 0.f && Current.X >= 0.f) || (Previous.X > 0.f && Current.X <= 0.f))
        {
            const float DeltaX = Current.X - Previous.X;
            const float Alpha = FMath::IsNearlyZero(DeltaX) ? 0.f : -Previous.X / DeltaX;
            const float CrossY = FMath::Lerp(Previous.Y, Current.Y, FMath::Clamp(Alpha, 0.f, 1.f));
            if (FMath::Abs(CrossY - Lane) <= HalfWidth)
            {
                return true;
            }
        }
    }
    return false;
}

bool SweepClear(UWorld* World, const FVector& Start, const FVector& End)
{
    FCollisionQueryParams Params(SCENE_QUERY_STAT(M2NavigationTestSweep), false);
    FHitResult Hit;
    return !World->SweepSingleByChannel(Hit, Start, End, FQuat::Identity, ECC_Pawn,
        FCollisionShape::MakeSphere(TestAgentRadius), Params);
}

FString MakeTransformTranscript(const TArray<FGuid>& MemberIds, UUnitModel* UnitModel)
{
    FString Result;
    for (const FGuid& MemberId : MemberIds)
    {
        FUnitSimulationSnapshot Snapshot;
        if (UnitModel->ReadSimulationUnit(MemberId, Snapshot))
        {
            Result += FString::Printf(TEXT("%.5f,%.5f,%.5f;"),
                Snapshot.Location.X, Snapshot.Location.Y, Snapshot.Location.Z);
        }
    }
    return Result;
}
}

class FM2StartPIELatentCommand final : public IAutomationLatentCommand
{
public:
    FM2StartPIELatentCommand(FAutomationTestBase& InTest, const FString& MapPackage)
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
            Test.AddError(TEXT("Requesting M2 navigation PIE session timed out"));
            return true;
        }
        if (!bRequested)
        {
            bRequested = true;
            GEditor->RequestPlaySession(Params);
            return false;
        }
        return FindPIEWorld() != nullptr;
    }

private:
    FAutomationTestBase& Test;
    TStrongObjectPtr<ULevelEditorPlaySettings> EditorPlaySettings;
    FRequestPlaySessionParams Params;
    double StartTime = 0.0;
    bool bRequested = false;
};

class FM2NavigationPIESetupCommand final : public IAutomationLatentCommand
{
public:
    explicit FM2NavigationPIESetupCommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
    }

    virtual bool Update() override
    {
        if (FPlatformTime::Seconds() - StartTime > 30.0)
        {
            Test.AddError(TEXT("M2 navigation PIE setup timed out after 30 seconds"));
            return true;
        }

        UWorld* World = FindPIEWorld();
        if (!World)
        {
            return false;
        }

        AM2SceneService* SceneService = nullptr;
        for (TActorIterator<AM2SceneService> It(World); It; ++It)
        {
            SceneService = *It;
            break;
        }

        AFieldGameMode* GameMode = World->GetAuthGameMode<AFieldGameMode>();
        UUnitModel* UnitModel = World->GetSubsystem<UUnitModel>();
        UM2FixedStepSimulation* Simulation = World->GetSubsystem<UM2FixedStepSimulation>();
        UM2NavigationController* NavigationController = World->GetSubsystem<UM2NavigationController>();
        UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
        UNavigationSystemV1* NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);

        if (!SceneService || !GameMode || !UnitModel || !Simulation || !NavigationController || !NavigationSystem)
        {
            if (FPlatformTime::Seconds() - StartTime > 10.0)
            {
                TArray<FString> Missing;
                if (!SceneService) Missing.Add(TEXT("AM2SceneService"));
                if (!GameMode) Missing.Add(TEXT("AFieldGameMode"));
                if (!UnitModel) Missing.Add(TEXT("UUnitModel"));
                if (!Simulation) Missing.Add(TEXT("UM2FixedStepSimulation"));
                if (!NavigationController) Missing.Add(TEXT("UM2NavigationController"));
                if (!NavigationSystem) Missing.Add(TEXT("UNavigationSystemV1"));
                Test.AddError(FString::Printf(TEXT("M2 navigation PIE missing required objects: %s"),
                    *FString::Join(Missing, TEXT(", "))));
                return true;
            }
            return false;
        }

        if (Stage == 0)
        {
            if (!GameMode->IsSingleRoundMode() && !GameMode->InitializeM2ForcesForTest())
            {
                Test.AddError(TEXT("AFieldGameMode failed to initialize M2 forces/navigation for the scene-backed map"));
                return true;
            }
            Session = GameMode->GetMatchSession();
            if (!Test.TestNotNull(TEXT("Test helper created the local M2 match session"), Session))
            {
                return true;
            }
            Test.TestNotNull(TEXT("Scene-backed M2 world binds navigation controller"), Simulation->GetNavigationController());
            Test.TestTrue(TEXT("Navigation controller configured on real M2 map"), NavigationController->IsConfigured());
            CreateTwoGateFixture(World);
            SceneService->RefreshScene();
            NavigationSystem->Build();
            BuildStart = FPlatformTime::Seconds();
            Stage = 1;
            return false;
        }

        if (Stage == 1)
        {
            if (UNavigationSystemV1::IsNavigationBeingBuilt(World) || FPlatformTime::Seconds() - BuildStart < 1.0)
            {
                return false;
            }

            Test.TestTrue(TEXT("Vanguard gate endpoints project to Recast NavMesh"),
                ProjectPoint(NavigationSystem, FVector(-2750.f, SouthLane, 100.f)) &&
                ProjectPoint(NavigationSystem, FVector(2600.f, SouthLane, 100.f)));
            Test.TestTrue(TEXT("Opposition gate endpoints project to Recast NavMesh"),
                ProjectPoint(NavigationSystem, FVector(2750.f, NorthLane, 100.f)) &&
                ProjectPoint(NavigationSystem, FVector(-2600.f, NorthLane, 100.f)));
            Test.TestTrue(TEXT("Vanguard has a complete Recast path"),
                HasSynchronousPath(World, FVector(-2750.f, SouthLane, 100.f), FVector(2600.f, SouthLane, 100.f)));
            Test.TestTrue(TEXT("Opposition has a complete Recast path"),
                HasSynchronousPath(World, FVector(2750.f, NorthLane, 100.f), FVector(-2600.f, NorthLane, 100.f)));

            UNavigationPath* VanguardPathA = UNavigationSystemV1::FindPathToLocationSynchronously(
                World, FVector(-2750.f, SouthLane, 100.f), FVector(2600.f, SouthLane, 100.f));
            UNavigationPath* VanguardPathB = UNavigationSystemV1::FindPathToLocationSynchronously(
                World, FVector(-2650.f, SouthLane, 100.f), FVector(2600.f, SouthLane, 100.f));
            Test.TestTrue(TEXT("Both start variants produce complete routes"),
                VanguardPathA && VanguardPathA->IsValid() && !VanguardPathA->IsPartial() &&
                VanguardPathB && VanguardPathB->IsValid() && !VanguardPathB->IsPartial());
            if (VanguardPathA && VanguardPathB)
            {
                Test.TestEqual(TEXT("Route fingerprint ignores participant start point"),
                    UM2NavigationController::ComputePathFingerprint(VanguardPathA->PathPoints),
                    UM2NavigationController::ComputePathFingerprint(VanguardPathB->PathPoints));
            }

            const FFieldMatchSnapshot Snapshot = Session->GetSnapshot();
            if (Snapshot.Battalions.Num() != 2)
            {
                Test.AddError(TEXT("M2 PIE did not initialize two battalions"));
                return true;
            }

            NavigationController->SetTestTeamGoalOverride(EUnitTeam::Vanguard, FVector(2600.f, SouthLane, 100.f));
            NavigationController->SetTestTeamGoalOverride(EUnitTeam::Opposition, FVector(-2600.f, NorthLane, 100.f));
            NavigationController->SetTestPathQueriesEnabled(true);
            Simulation->SetTestAutomaticTickEnabled(false);

            int32 TeamMemberIndex[2] = {0, 0};
            for (const FGuid& MemberId : GameMode->GetM2MemberIds())
            {
                FUnitSimulationSnapshot Unit;
                if (!UnitModel->ReadSimulationUnit(MemberId, Unit))
                {
                    Test.AddError(FString::Printf(TEXT("Cannot position initialized M2 member %s"), *MemberId.ToString()));
                    return true;
                }
                const int32 Side = Unit.Team == EUnitTeam::Vanguard ? 0 : 1;
                const float Lane = Unit.Team == EUnitTeam::Vanguard ? SouthLane : NorthLane;
                const float StartX = Unit.Team == EUnitTeam::Vanguard ? -2750.f : 2750.f;
                const int32 MemberIndex = TeamMemberIndex[Side]++;
                const int32 MemberRow = MemberIndex / 2;
                const int32 Column = MemberIndex % 2;
                const FVector Location(StartX + (StartX < 0.f ? -1.f : 1.f) * MemberRow * 150.f,
                    Lane + (Column == 0 ? -45.f : 45.f), 100.f);
                Test.TestTrue(TEXT("Reposition M2 unit for gate test"), UnitModel->SetUnitLocation(MemberId, Location));
            }

            if (!Test.TestTrue(TEXT("Ready enters Spectating"), Session->Ready()))
            {
                return true;
            }
            Stage = 2;
            return false;
        }

        if (Stage == 2)
        {
            Test.TestTrue(TEXT("Fixed-step simulation running after Ready"), Simulation->IsRunning());
            Test.TestEqual(TEXT("Match entered Spectating"), Session->GetSnapshot().Phase, EFieldMatchPhase::Spectating);
            Test.TestNotNull(TEXT("Navigation remains bound while running"), Simulation->GetNavigationController());
            Session->StopClock();
            Test.TestFalse(TEXT("Synthetic replay clock is stopped to prevent real-time Settlement"), Session->IsClockRunning());
            return true;
        }
        return false;
    }

private:
    FAutomationTestBase& Test;
    double StartTime = 0.0;
    double BuildStart = 0.0;
    int32 Stage = 0;
};

class FM2NavigationScenarioCommand final : public IAutomationLatentCommand
{
public:
    explicit FM2NavigationScenarioCommand(FAutomationTestBase& InTest)
        : Test(InTest)
    {
    }

    virtual bool Update() override
    {
        UWorld* World = FindPIEWorld();
        if (!World)
        {
            Test.AddError(TEXT("M2 navigation scenario lost PIE world"));
            return true;
        }

        UUnitModel* UnitModel = World->GetSubsystem<UUnitModel>();
        UM2FixedStepSimulation* Simulation = World->GetSubsystem<UM2FixedStepSimulation>();
        UM2NavigationController* Navigation = World->GetSubsystem<UM2NavigationController>();
        UNavigationSystemV1* NavSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
        if (!UnitModel || !Simulation || !Navigation || !NavSystem)
        {
            Test.AddError(TEXT("M2 navigation scenario missing required subsystems"));
            return true;
        }

        AFieldGameMode* GameMode = World->GetAuthGameMode<AFieldGameMode>();
        UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
        if (!Session || Session->GetSnapshot().Battalions.Num() != 2)
        {
            Test.AddError(TEXT("M2 navigation scenario missing match battalions"));
            return true;
        }

        TArray<FGuid> MemberIds;
        TArray<FGuid> SessionMemberIds;
        TMap<FGuid, EUnitTeam> Teams;
        TMap<FGuid, FVector> StartLocations;
        const FFieldMatchSnapshot CurrentSnapshot = Session->GetSnapshot();
        for (int32 Side = 0; Side < 2; ++Side)
        {
            const EUnitTeam Team = Side == 0 ? EUnitTeam::Vanguard : EUnitTeam::Opposition;
            for (const FFieldMemberSnapshot& Member : CurrentSnapshot.Battalions[Side].Members)
            {
                SessionMemberIds.Add(Member.Id);
                FUnitSimulationSnapshot Snapshot;
                if (!UnitModel->ReadSimulationUnit(Member.Id, Snapshot))
                {
                    TArray<FString> SessionNotOwned;
                    TArray<FString> OwnedNotSession;
                    for (const FGuid& SessionId : SessionMemberIds)
                    {
                        if (!GameMode->GetM2MemberIds().Contains(SessionId))
                        {
                            SessionNotOwned.Add(SessionId.ToString(EGuidFormats::Short));
                        }
                    }
                    for (const FGuid& OwnedId : GameMode->GetM2MemberIds())
                    {
                        bool bFoundInSession = false;
                        for (int32 OtherSide = 0; OtherSide < 2; ++OtherSide)
                        {
                            for (const FFieldMemberSnapshot& OtherMember : CurrentSnapshot.Battalions[OtherSide].Members)
                            {
                                bFoundInSession |= OtherMember.Id == OwnedId;
                            }
                        }
                        if (!bFoundInSession)
                        {
                            OwnedNotSession.Add(OwnedId.ToString(EGuidFormats::Short));
                        }
                    }
                    Test.AddError(FString::Printf(
                        TEXT("M2 member read failed id=%s hasUnit=%d ownedContains=%d worldCount=%d owned=%d session=%d sessionNotOwned=[%s] ownedNotSession=[%s]"),
                        *Member.Id.ToString(), UnitModel->HasUnit(Member.Id) ? 1 : 0,
                        GameMode->GetM2MemberIds().Contains(Member.Id) ? 1 : 0,
                        UnitModel->GetUnitCount(), GameMode->GetM2MemberIds().Num(), SessionMemberIds.Num(),
                        *FString::Join(SessionNotOwned, TEXT(",")), *FString::Join(OwnedNotSession, TEXT(","))));
                    return true;
                }
                MemberIds.Add(Member.Id);
                Teams.Add(Member.Id, Team);
                StartLocations.Add(Member.Id, Snapshot.Location);
            }
        }

        auto BeginRun = [&](uint32 Seed)
        {
            if (Simulation->IsRunning())
            {
                Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
            }
            for (const FGuid& MemberId : MemberIds)
            {
                UnitModel->SetUnitLocation(MemberId, StartLocations.FindChecked(MemberId));
            }
            Navigation->SetTestPathQueriesEnabled(true);
            return Simulation->StartSimulation(MemberIds, Seed);
        };

        auto ReadLocations = [&]()
        {
            TArray<FVector> Locations;
            Locations.Reserve(MemberIds.Num());
            for (const FGuid& MemberId : MemberIds)
            {
                FUnitSimulationSnapshot Snapshot;
                UnitModel->ReadSimulationUnit(MemberId, Snapshot);
                Locations.Add(Snapshot.Location);
            }
            return Locations;
        };

        auto CaptureResult = [&](FReplayResult& Result)
        {
            Result.Steps = Simulation->GetStepIndex();
            Result.KeyEventChecksum = Simulation->GetKeyEventChecksum();
            Result.TerminalChecksum = Simulation->GetTerminalStateChecksum();
            Result.SimulationTranscript = Simulation->GetKeyEventTranscript();
            Result.NavigationTranscript = Navigation->GetEventTranscript();
            Result.FinalTransformTranscript = MakeTransformTranscript(MemberIds, UnitModel);
            for (const FGuid& MemberId : MemberIds)
            {
                FM2NavigationParticipantState State;
                if (Navigation->GetParticipantState(MemberId, State))
                {
                    Result.ParticipantStates.Add(MemberId, State);
                }
            }
            Result.BlockedDecisionCount = Navigation->GetRunSummary().BlockedDecisionCount;
            Result.StallReplanCount = Navigation->GetRunSummary().StallReplanCount;
            Result.PathRejectionCount = Navigation->GetRunSummary().PathRejectionCount;
            Result.PathReplacementCount = Navigation->GetRunSummary().PathReplacementCount;
        };


        TMap<FGuid, FVector> ClosureStartLocations = StartLocations;
        auto DriveRun = [&](int32 FramesPerSecond, int32 TargetSteps, FReplayResult& Result,
            bool bCheckStepInvariants, bool bCloseSouthRoute)
        {
            if (bCloseSouthRoute)
            {
                Navigation->SetTestTeamGoalOverride(EUnitTeam::Opposition,
                    FVector(2750.f, NorthLane, 100.f));
            }
            if (!BeginRun(1337))
            {
                Test.AddError(TEXT("Could not start M2 navigation replay"));
                return false;
            }

            TArray<FVector> Previous = ReadLocations();
            bool bVanguardCrossedSouth = false;
            bool bOppositionCrossedNorth = false;
            bool bVanguardCrossedNorthAfterClosure = false;
            TSet<FGuid> VanguardGateMembers;
            TSet<FGuid> OppositionGateMembers;
            TSet<FGuid> VanguardNorthAfterClosureMembers;
            bool bClosureSpawned = false;
            bool bInitialClosurePathSouth = false;
            TSet<FGuid> NorthGateReplacementMembers;
            TMap<FGuid, int32> NorthAfterClosureCrossingStep;
            TMap<FGuid, uint32> NorthAfterClosureCrossingFingerprint;
            TMap<FGuid, FVector> ObserverPrevious = StartLocations;
            Simulation->SetTestFixedStepObserver([&](int32 ObservedStep, TConstArrayView<FUnitSimulationSnapshot> Samples)
            {
                for (const FUnitSimulationSnapshot& Sample : Samples)
                {
                    const FVector* PreviousLocation = ObserverPrevious.Find(Sample.MemberId);
                    if (!PreviousLocation)
                    {
                        continue;
                    }
                    const EUnitTeam Team = Teams.FindChecked(Sample.MemberId);
                    const bool bWestToEastCrossing = PreviousLocation->X < 0.f && Sample.Location.X >= 0.f;
                    const bool bEastToWestCrossing = PreviousLocation->X > 0.f && Sample.Location.X <= 0.f;
                    if ((Team == EUnitTeam::Vanguard && bWestToEastCrossing) ||
                        (Team == EUnitTeam::Opposition && bEastToWestCrossing))
                    {
                        if (Team == EUnitTeam::Vanguard &&
                            FMath::Abs(Sample.Location.Y - SouthLane) <= TestGateHalfWidth + TestAgentRadius)
                        {
                            bVanguardCrossedSouth = true;
                            VanguardGateMembers.Add(Sample.MemberId);
                        }
                        if (Team == EUnitTeam::Opposition &&
                            FMath::Abs(Sample.Location.Y - NorthLane) <= TestGateHalfWidth + TestAgentRadius)
                        {
                            bOppositionCrossedNorth = true;
                            OppositionGateMembers.Add(Sample.MemberId);
                        }
                        if (bClosureSpawned && Team == EUnitTeam::Vanguard &&
                            FMath::Abs(Sample.Location.Y - NorthLane) <= TestGateHalfWidth + TestAgentRadius)
                        {
                            bVanguardCrossedNorthAfterClosure = true;
                            VanguardNorthAfterClosureMembers.Add(Sample.MemberId);
                            if (!NorthAfterClosureCrossingStep.Contains(Sample.MemberId))
                            {
                                FM2NavigationParticipantState ParticipantState;
                                Navigation->GetParticipantState(Sample.MemberId, ParticipantState);
                                NorthAfterClosureCrossingStep.Add(Sample.MemberId, ObservedStep);
                                NorthAfterClosureCrossingFingerprint.Add(Sample.MemberId, ParticipantState.PathFingerprint);
                            }
                        }
                    }
                    ObserverPrevious.Add(Sample.MemberId, Sample.Location);
                }
            });
            bool bPathQueriesRestored = false;
            int32 ClosureStep = INDEX_NONE;
            int32 LongestOverlap = 0;
            int32 SeparationViolationSteps = 0;
            TMap<int32, int32> OverlapStreaks;
            TSet<FGuid> ReachedMembers;
            bool bSweepFailure = false;
            bool bStepDistanceFailure = false;
            bool bVerticalDriftFailure = false;

            int32 LastObservedStep = Simulation->GetStepIndex();
            while (Simulation->GetStepIndex() < TargetSteps && Simulation->IsRunning())
            {
                Simulation->AdvanceRenderTime(1.0 / static_cast<double>(FramesPerSecond));
                const int32 CurrentStep = Simulation->GetStepIndex();

                if (CurrentStep != LastObservedStep)
                {
                    const TArray<FVector> Current = ReadLocations();
                    const int32 AdvancedSteps = CurrentStep - LastObservedStep;
                    if (bCheckStepInvariants && AdvancedSteps == 1)
                    {
                        for (int32 Index = 0; Index < Current.Num(); ++Index)
                        {
                            if ((Current[Index] - Previous[Index]).SizeSquared2D() >
                                FMath::Square(420.f * TestFixedStep + 2.f))
                            {
                                bStepDistanceFailure = true;
                            }
                            if (FMath::Abs(Current[Index].Z - 100.f) > 0.01f)
                            {
                                bVerticalDriftFailure = true;
                            }
                            if (!SweepClear(World, Previous[Index], Current[Index]))
                            {
                                bSweepFailure = true;
                            }

                        }

                        bool bSeparationViolationThisStep = false;
                        for (int32 Left = 0; Left < Current.Num(); ++Left)
                        {
                            for (int32 Right = Left + 1; Right < Current.Num(); ++Right)
                            {
                                if (Teams.FindChecked(MemberIds[Left]) == Teams.FindChecked(MemberIds[Right]) &&
                                    FVector::Dist2D(Current[Left], Current[Right]) + KINDA_SMALL_NUMBER <
                                        2.f * TestAgentRadius + Navigation->GetConfiguration().SeparationPadding)
                                {
                                    bSeparationViolationThisStep = true;
                                }
                                const int32 PairKey = Left * 64 + Right;
                                if (FVector::Dist2D(Current[Left], Current[Right]) < 2.f * TestAgentRadius)
                                {
                                    const int32 Streak = OverlapStreaks.FindRef(PairKey) + 1;
                                    OverlapStreaks.Add(PairKey, Streak);
                                    LongestOverlap = FMath::Max(LongestOverlap, Streak);
                                }
                                else
                                {
                                    OverlapStreaks.Remove(PairKey);
                                }
                            }
                        }
                        SeparationViolationSteps += bSeparationViolationThisStep ? 1 : 0;

                        for (int32 Index = 0; Index < Current.Num(); ++Index)
                        {
                            const EUnitTeam Team = Teams.FindChecked(MemberIds[Index]);
                            const FVector Goal = Team == EUnitTeam::Vanguard
                                ? FVector(2600.f, SouthLane, 100.f) : FVector(-2600.f, NorthLane, 100.f);
                            if (!ReachedMembers.Contains(MemberIds[Index]) &&
                                FVector::DistSquared2D(Current[Index], Goal) <= FMath::Square(170.f))
                            {
                                ReachedMembers.Add(MemberIds[Index]);
                            }
                        }
                    }
                    Previous = Current;
                    LastObservedStep = CurrentStep;
                }

                if (bCloseSouthRoute && !bClosureSpawned)
                {
                    for (const FGuid& MemberId : MemberIds)
                    {
                        FUnitSimulationSnapshot Snapshot;
                        UnitModel->ReadSimulationUnit(MemberId, Snapshot);
                        if (Teams.FindRef(MemberId) == EUnitTeam::Vanguard &&
                            FMath::Abs(Snapshot.Location.Y - SouthLane) <= TestGateHalfWidth &&
                            Snapshot.Location.X > -250.f)
                        {
                            Test.TestNotNull(TEXT("Spawn closure blocker on current south path"),
                                SpawnBlocker(World, FVector(0.f, SouthLane, 200.f), FVector(2.f, 3.2f, 4.f)));
                            for (const FGuid& ParticipantId : MemberIds)
                            {
                                if (Teams.FindRef(ParticipantId) == EUnitTeam::Vanguard)
                                {
                                    FM2NavigationParticipantState State;
                                    if (Navigation->GetParticipantState(ParticipantId, State) &&
                                        PathCrossesGate(State.PathPoints, SouthLane,
                                            TestGateHalfWidth + TestAgentRadius))
                                    {
                                        bInitialClosurePathSouth = true;
                                    }
                                }
                            }
                            Navigation->SetTestPathQueriesEnabled(false);
                            NavSystem->Build();
                            if (ANavigationData* NavigationData = NavSystem->GetDefaultNavDataInstance(FNavigationSystem::DontCreate))
                            {
                                NavigationData->EnsureBuildCompletion();
                            }
                            ClosureStep = Simulation->GetStepIndex();
                            bClosureSpawned = true;
                            break;
                        }
                    }
                }

                if (bClosureSpawned && !bPathQueriesRestored && Simulation->GetStepIndex() >= ClosureStep + 30)
                {
                    Navigation->SetTestPathQueriesEnabled(true);
                    bPathQueriesRestored = true;
                }
            }

            Simulation->AdvanceRenderTime(0.0);
            Simulation->ClearTestFixedStepObserver();
            CaptureResult(Result);
            for (const FGuid& MemberId : MemberIds)
            {
                const FM2NavigationParticipantState* State = Result.ParticipantStates.Find(MemberId);
                if (State && State->bArrived)
                {
                    if (Teams.FindChecked(MemberId) == EUnitTeam::Vanguard)
                    {
                        ++Result.VanguardGoalCount;
                    }
                    else
                    {
                        ++Result.OppositionGoalCount;
                    }
                }
            }
            Result.VanguardGateCount = VanguardGateMembers.Num();
            Result.OppositionGateCount = OppositionGateMembers.Num();
            for (const FGuid& MemberId : VanguardNorthAfterClosureMembers)
            {
                Result.NorthAfterClosureMembers.Add(MemberId);
            }
            Result.NorthAfterClosureCrossingStep = NorthAfterClosureCrossingStep;
            Result.NorthAfterClosureCrossingFingerprint = NorthAfterClosureCrossingFingerprint;
            if (bCheckStepInvariants)
            {
                Test.TestFalse(TEXT("Every sampled fixed step remains clear for a 35uu sphere"), bSweepFailure);
                Test.TestFalse(TEXT("Every sampled fixed step respects the speed cap"), bStepDistanceFailure);
                Test.TestFalse(TEXT("Simulation units keep constant Z through NavMesh projection"), bVerticalDriftFailure);
                if (!bCloseSouthRoute)
                {
                    Test.TestEqual(TEXT("All six Vanguard members cross the south gate"), Result.VanguardGateCount, 6);
                    Test.TestEqual(TEXT("All six Opposition members cross the north gate"), Result.OppositionGateCount, 6);
                }
                Test.TestTrue(TEXT("No pair remains below the 70uu cylinder diameter for more than two steps"),
                    LongestOverlap <= 2);
                Test.TestEqual(TEXT("Same-team separation padding is respected at every fixed step"),
                    SeparationViolationSteps, 0);
                Test.AddInfo(FString::Printf(TEXT("M2 navigation 60FPS longest overlap streak=%d padding-violation-steps=%d"),
                    LongestOverlap, SeparationViolationSteps));
            }

            if (bCloseSouthRoute)
            {
                Test.TestTrue(TEXT("Closure blocker was spawned"), bClosureSpawned);
                Test.TestTrue(TEXT("At least five Vanguard members replanned through the north gate after closure"),
                    VanguardNorthAfterClosureMembers.Num() >= 5);
                Test.TestTrue(TEXT("A failed path query is retried after cooldown"), Result.PathRejectionCount > 0);
                Test.TestTrue(TEXT("No-progress detection triggered a stall replan"), Result.StallReplanCount > 0);
                Test.TestTrue(TEXT("Initial closure paths traverse the south gate before it is blocked"),
                    bInitialClosurePathSouth);
                Test.TestTrue(TEXT("A replacement path fingerprint is recorded after closure"), Result.PathReplacementCount > 0);

                bool bHasValidReplacement = false;
                TMap<FGuid, int32> LastRejectedStepByMember;
                int32 RejectedEventCount = 0;
                int32 MinimumRejectedSpacing = TNumericLimits<int32>::Max();
                bool bCooldownViolation = false;
                for (const FM2NavigationEvent& Event : Navigation->GetEvents())
                {
                    if (Event.StepIndex >= ClosureStep && Event.Kind == EM2NavigationEventKind::PathRejected)
                    {
                        ++RejectedEventCount;
                        if (const int32* PreviousStep = LastRejectedStepByMember.Find(Event.MemberId))
                        {
                            const int32 Spacing = Event.StepIndex - *PreviousStep;
                            MinimumRejectedSpacing = FMath::Min(MinimumRejectedSpacing, Spacing);
                            bCooldownViolation |= Spacing < Navigation->GetConfiguration().RepathCooldownSteps;
                        }
                        LastRejectedStepByMember.Add(Event.MemberId, Event.StepIndex);
                    }
                    else if (Event.StepIndex >= ClosureStep && Event.Kind == EM2NavigationEventKind::PathReplaced &&
                        Event.PreviousPathFingerprint != 0 && Event.NewPathFingerprint != 0 &&
                        Event.PreviousPathFingerprint != Event.NewPathFingerprint)
                    {
                        bHasValidReplacement = true;
                        if (Teams.FindRef(Event.MemberId) == EUnitTeam::Vanguard &&
                            PathCrossesGate(Event.PathPoints, NorthLane,
                                TestGateHalfWidth + TestAgentRadius))
                        {
                            NorthGateReplacementMembers.Add(Event.MemberId);
                        }
                    }
                }
                Test.TestTrue(TEXT("Rejected path retries occur while queries are disabled"), RejectedEventCount >= 2);
                Test.TestFalse(TEXT("Per-member path retries respect RepathCooldownSteps"), bCooldownViolation);
                if (MinimumRejectedSpacing != TNumericLimits<int32>::Max())
                {
                    Test.AddInfo(FString::Printf(TEXT("M2 navigation cooldown: rejections=%d minimumStepSpacing=%d"),
                        RejectedEventCount, MinimumRejectedSpacing));
                }
                Test.TestTrue(TEXT("Replan records a distinct previous/new path fingerprint"), bHasValidReplacement);
                Test.TestTrue(TEXT("At least five replacement PathPoints traverse the north gate throughway"),
                    NorthGateReplacementMembers.Num() >= 5);
            }
            return true;
        };

        FReplayResult At30;
        FReplayResult At60;
        FReplayResult At120;
        FReplayResult Closure;
        if (!DriveRun(30, ReplayStepCount, At30, false, false) ||
            !DriveRun(60, ReplayStepCount, At60, true, false) ||
            !DriveRun(120, ReplayStepCount, At120, false, false) ||
            !DriveRun(60, ClosureStepLimit, Closure, true, true))
        {
            return true;
        }

        FString ClosureEvidence = FString::Printf(
            TEXT("scenario=fortified_bypass\nseed=1337\nsteps=%d\nstall_replans=%d\nblocked=%d\npath_rejected=%d\npath_replaced=%d\narrivals=%d\nnorth_gate_vanguard=%d\n"),
            Closure.Steps, Closure.StallReplanCount, Closure.BlockedDecisionCount,
            Closure.PathRejectionCount, Closure.PathReplacementCount,
            Navigation->GetRunSummary().ArrivalCount, Closure.NorthAfterClosureMembers.Num()) +
            Closure.SimulationTranscript + TEXT("\n--NAVIGATION EVENTS--\n") + Closure.NavigationTranscript;
        Test.TestTrue(TEXT("Fortified bypass scenario writes its fixed-seed transcript"),
            M2BehaviorEvidence::SaveRun(TEXT("E1_fortified_bypass_seed_00000539"), ClosureEvidence));

        Test.TestEqual(TEXT("30/60/120 FPS runs execute the same fixed-step count"), At30.Steps, ReplayStepCount);
        Test.TestEqual(TEXT("60 FPS replay step count"), At60.Steps, ReplayStepCount);
        Test.TestEqual(TEXT("120 FPS replay step count"), At120.Steps, ReplayStepCount);
        Test.TestEqual(TEXT("Frame-rate independent key-event checksum"), At30.KeyEventChecksum, At120.KeyEventChecksum);
        Test.TestEqual(TEXT("60/120 FPS key-event checksum equality"), At60.KeyEventChecksum, At120.KeyEventChecksum);
        Test.TestEqual(TEXT("Frame-rate independent terminal checksum"), At30.TerminalChecksum, At120.TerminalChecksum);
        Test.TestEqual(TEXT("60/120 FPS terminal checksum equality"), At60.TerminalChecksum, At120.TerminalChecksum);
        Test.TestTrue(TEXT("Frame-rate independent simulation transcript"), At30.SimulationTranscript == At120.SimulationTranscript);
        Test.TestTrue(TEXT("Frame-rate independent navigation transcript"), At30.NavigationTranscript == At120.NavigationTranscript);
        Test.TestTrue(TEXT("Frame-rate independent final Mass transforms"), At30.FinalTransformTranscript == At120.FinalTransformTranscript);

        Test.TestEqual(TEXT("All replay modes report the same Vanguard arrival count"),
            At30.VanguardGoalCount, At120.VanguardGoalCount);
        Test.TestEqual(TEXT("All replay modes report the same Opposition arrival count"),
            At30.OppositionGoalCount, At120.OppositionGoalCount);
        Test.TestEqual(TEXT("All replay modes report the same Vanguard gate count"),
            At30.VanguardGateCount, At120.VanguardGateCount);
        Test.TestEqual(TEXT("All replay modes report the same Opposition gate count"),
            At30.OppositionGateCount, At120.OppositionGateCount);
        Test.TestEqual(TEXT("30 FPS Vanguard gate count is 6/6"), At30.VanguardGateCount, 6);
        Test.TestEqual(TEXT("30 FPS Opposition gate count is 6/6"), At30.OppositionGateCount, 6);
        Test.TestEqual(TEXT("60 FPS Vanguard gate count is 6/6"), At60.VanguardGateCount, 6);
        Test.TestEqual(TEXT("60 FPS Opposition gate count is 6/6"), At60.OppositionGateCount, 6);
        Test.TestEqual(TEXT("120 FPS Vanguard gate count is 6/6"), At120.VanguardGateCount, 6);
        Test.TestEqual(TEXT("120 FPS Opposition gate count is 6/6"), At120.OppositionGateCount, 6);
        Test.AddInfo(FString::Printf(TEXT("M2 navigation FPS gate counts: 30=V%d/O%d 60=V%d/O%d 120=V%d/O%d"),
            At30.VanguardGateCount, At30.OppositionGateCount,
            At60.VanguardGateCount, At60.OppositionGateCount,
            At120.VanguardGateCount, At120.OppositionGateCount));
        Test.TestTrue(TEXT("At least one Vanguard member reaches the baseline target"),
            At60.VanguardGoalCount >= 1);
        Test.TestTrue(TEXT("At least one Opposition member reaches the baseline target"),
            At60.OppositionGoalCount >= 1);
        Test.AddInfo(FString::Printf(TEXT("M2 navigation baseline gates/arrivals: vanguard gates=%d arrivals=%d opposition gates=%d arrivals=%d"),
            At60.VanguardGateCount, At60.VanguardGoalCount, At60.OppositionGateCount, At60.OppositionGoalCount));
        if (At60.VanguardGoalCount == 0 || At60.OppositionGoalCount == 0)
        {
            Test.AddInfo(FString::Printf(TEXT("M2 navigation intent tail:\n%s"), *At60.SimulationTranscript.Left(5000)));
            Test.AddInfo(FString::Printf(TEXT("M2 navigation event tail:\n%s"), *At60.NavigationTranscript.Left(5000)));
        }
        Test.TestTrue(TEXT("At least one Vanguard reaches the target after closure replan"),
            Closure.VanguardGoalCount > 0);
        Test.TestTrue(TEXT("At least one Opposition continues to the target during closure replay"),
            Closure.OppositionGoalCount > 0);
        Test.TestTrue(TEXT("Navigation records actual arrival diagnostics after replan"),
            Navigation->GetRunSummary().ArrivalCount > 0);

        const TArray<FM2NavigationEvent>& Events = Navigation->GetEvents();
        FString ClosureFinalPositions;
        for (const FGuid& MemberId : MemberIds)
        {
            FUnitSimulationSnapshot Snapshot;
            UnitModel->ReadSimulationUnit(MemberId, Snapshot);
            ClosureFinalPositions += FString::Printf(TEXT("%s:%s(%.1f,%.1f,%.1f); "),
                Teams.FindChecked(MemberId) == EUnitTeam::Vanguard ? TEXT("V") : TEXT("O"),
                *MemberId.ToString(EGuidFormats::Short), Snapshot.Location.X, Snapshot.Location.Y, Snapshot.Location.Z);
        }
        Test.AddInfo(FString::Printf(TEXT("M2 closure final positions: %s"), *ClosureFinalPositions));
        Test.AddInfo(FString::Printf(TEXT("M2 closure counters: stallReplans=%d blocked=%d pathRejected=%d pathReplaced=%d arrivals=%d"),
            Closure.StallReplanCount, Closure.BlockedDecisionCount, Closure.PathRejectionCount,
            Closure.PathReplacementCount, Navigation->GetRunSummary().ArrivalCount));
        Test.AddInfo(FString::Printf(TEXT("M2 closure north-after-closure members: %d/6"),
            Closure.NorthAfterClosureMembers.Num()));
        for (const FGuid& MemberId : MemberIds)
        {
            if (Teams.FindChecked(MemberId) != EUnitTeam::Vanguard)
            {
                continue;
            }
            const int32* CrossingStep = Closure.NorthAfterClosureCrossingStep.Find(MemberId);
            const uint32* CrossingFingerprint = Closure.NorthAfterClosureCrossingFingerprint.Find(MemberId);
            Test.AddInfo(FString::Printf(TEXT("M2 closure north crossing id=%s crossed=%d step=%d fp=%08X"),
                *MemberId.ToString(EGuidFormats::Short), CrossingStep ? 1 : 0,
                CrossingStep ? *CrossingStep : INDEX_NONE, CrossingFingerprint ? *CrossingFingerprint : 0));
        }
        for (const FGuid& MemberId : MemberIds)
        {
            const FM2NavigationParticipantState* State = Closure.ParticipantStates.Find(MemberId);
            if (State && Teams.FindChecked(MemberId) == EUnitTeam::Vanguard)
            {
                FUnitSimulationSnapshot FinalSnapshot;
                UnitModel->ReadSimulationUnit(MemberId, FinalSnapshot);
                FString NextPoint = TEXT("none");
                if (State->PathPoints.IsValidIndex(State->NextPathPointIndex))
                {
                    const FVector& Point = State->PathPoints[State->NextPathPointIndex];
                    NextPoint = FString::Printf(TEXT("(%.1f,%.1f,%.1f)"), Point.X, Point.Y, Point.Z);
                }
                Test.AddInfo(FString::Printf(
                    TEXT("M2 closure V state id=%s pos=(%.1f,%.1f,%.1f) hasPath=%d arrived=%d noProgress=%d blockedSteps=%d replans=%d fp=%08X next=%d point=%s points=%d"),
                    *MemberId.ToString(EGuidFormats::Short), FinalSnapshot.Location.X, FinalSnapshot.Location.Y, FinalSnapshot.Location.Z,
                    State->bHasPath ? 1 : 0, State->bArrived ? 1 : 0, State->NoProgressSteps, State->BlockedSteps,
                    State->ReplanCount, State->PathFingerprint, State->NextPathPointIndex, *NextPoint, State->PathPoints.Num()));
            }
            if (State && Teams.FindChecked(MemberId) == EUnitTeam::Vanguard && State->PathPoints.Num() > 0)
            {
                FString Points;
                for (const FVector& Point : State->PathPoints)
                {
                    Points += FString::Printf(TEXT("(%.1f,%.1f,%.1f) "), Point.X, Point.Y, Point.Z);
                }
                Test.AddInfo(FString::Printf(TEXT("M2 closure Vanguard path %s fp=%08X points=%s"),
                    *MemberId.ToString(EGuidFormats::Short), State->PathFingerprint, *Points));
            }
        }
        Test.AddInfo(FString::Printf(TEXT("M2 navigation verification: 30/60/120 steps=%d/%d/%d checksum=%08X events=%d blocked=%d replacements=%d"),
            At30.Steps, At60.Steps, At120.Steps, At120.KeyEventChecksum, Events.Num(),
            Navigation->GetRunSummary().BlockedDecisionCount, Navigation->GetRunSummary().PathReplacementCount));

        if (Simulation->IsRunning())
        {
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        }
        return true;
    }

private:
    FAutomationTestBase& Test;
};

namespace
{
bool QueryWireTestPath(UWorld* World, const FVector& Start, const FVector& End,
    double& OutCost, double& OutLength, uint32& OutFingerprint)
{
    OutCost = -1.0;
    OutLength = -1.0;
    OutFingerprint = 0;
    UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(World, Start, End);
    if (!Path || !Path->IsValid() || Path->IsPartial())
    {
        return false;
    }
    OutCost = Path->GetPathCost();
    OutLength = Path->GetPathLength();
    OutFingerprint = UM2NavigationController::ComputePathFingerprint(Path->PathPoints);
    return true;
}

bool WireHasPawnOverlap(UWorld* World, const AM2SceneWire* Wire)
{
    if (!World || !IsValid(Wire) || !Wire->GetWireFootprint())
    {
        return false;
    }
    FCollisionQueryParams Params(SCENE_QUERY_STAT(M2WirePawnOverlap), false);
    return World->OverlapAnyTestByChannel(Wire->GetActorLocation(), FQuat::Identity, ECC_Pawn,
        FCollisionShape::MakeSphere(8.f), Params);
}
}

class FM2WireCostPIEScenarioCommand final : public IAutomationLatentCommand
{
public:
    explicit FM2WireCostPIEScenarioCommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
    }

    virtual bool Update() override
    {
        if (FPlatformTime::Seconds() - StartTime > 120.0)
        {
            Test.AddError(TEXT("M2 wire cost PIE scenario timed out"));
            return true;
        }

        UWorld* World = FindPIEWorld();
        if (!World)
        {
            return false;
        }

        if (Stage == 0)
        {
            GameMode = World->GetAuthGameMode<AFieldGameMode>();
            UnitModel = World->GetSubsystem<UUnitModel>();
            Simulation = World->GetSubsystem<UM2FixedStepSimulation>();
            NavigationController = World->GetSubsystem<UM2NavigationController>();
            NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
            for (TActorIterator<AM2SceneService> It(World); It; ++It)
            {
                SceneService = *It;
                break;
            }

            if (!SceneService || !GameMode || !UnitModel || !Simulation || !NavigationController || !NavigationSystem)
            {
                if (FPlatformTime::Seconds() - StartTime > 35.0)
                {
                    TArray<FString> Missing;
                    if (!SceneService) Missing.Add(TEXT("AM2SceneService"));
                    if (!GameMode) Missing.Add(TEXT("AFieldGameMode"));
                    if (!UnitModel) Missing.Add(TEXT("UUnitModel"));
                    if (!Simulation) Missing.Add(TEXT("UM2FixedStepSimulation"));
                    if (!NavigationController) Missing.Add(TEXT("UM2NavigationController"));
                    if (!NavigationSystem) Missing.Add(TEXT("UNavigationSystemV1"));
                    Test.AddError(FString::Printf(TEXT("M2 wire PIE missing required objects: %s"),
                        *FString::Join(Missing, TEXT(", "))));
                    return true;
                }
                return false;
            }

            if (!GameMode->IsSingleRoundMode() && !GameMode->InitializeM2ForcesForTest())
            {
                Test.AddError(TEXT("Wire PIE failed to initialize M2 single-round forces"));
                return true;
            }
            Session = GameMode->GetMatchSession();
            if (!Session)
            {
                return false;
            }
            if (!Test.TestTrue(TEXT("Wire PIE starts in Deployment"),
                Session->GetSnapshot().Phase == EFieldMatchPhase::Deployment))
            {
                return true;
            }

            CreateTwoGateFixture(World);
            SceneService->RefreshScene();
            NavigationSystem->Build();
            BuildStart = FPlatformTime::Seconds();
            Stage = 1;
            return false;
        }

        if (UNavigationSystemV1::IsNavigationBeingBuilt(World) || FPlatformTime::Seconds() - BuildStart < 1.0)
        {
            return false;
        }

        const FVector Start(-2750.f, SouthLane, 100.f);
        const FVector End(2600.f, SouthLane, 100.f);
        const FVector WireLocation(0.f, SouthLane, 0.f);
        Session->SampleControl(TArray<FVector>{WireLocation, WireLocation + FVector(0.f, 200.f, 0.f)}, {});

        if (Stage == 1)
        {
            Test.TestFalse(TEXT("Simulation is not running before baseline path query"), Simulation->IsRunning());
            if (!Test.TestTrue(TEXT("Baseline path query succeeds"), QueryWireTestPath(
                World, Start, End, BaselineCost, BaselineLength, BaselineFingerprint)))
            {
                return true;
            }
            Test.AddInfo(FString::Printf(TEXT("M2 wire baseline: cost=%.3f length=%.3f fingerprint=%08X"),
                BaselineCost, BaselineLength, BaselineFingerprint));

            if (!Test.TestTrue(TEXT("Begin Wire skill selection"),
                Session->BeginSkillSelection(EFieldSkillType::Wire).Succeeded()) ||
                !Test.TestTrue(TEXT("Commit Wire skill selection"),
                    Session->CommitSkillSelection(WireLocation).Succeeded()))
            {
                return true;
            }

            if (!Test.TestEqual(TEXT("One committed Wire preview creates exactly one wire actor"),
                SceneService->GetWires().Num(), 1))
            {
                return true;
            }
            WireActor = SceneService->GetWires()[0];
            if (!Test.TestNotNull(TEXT("Wire actor materialized synchronously from session commit"), WireActor))
            {
                return true;
            }

            WireId = WireActor->GetStableId();
            Test.TestTrue(TEXT("Wire actor has a stable GUID"), WireId.IsValid());
            const FM2SceneCompositionSnapshot Snapshot = SceneService->GetCompositionSnapshot();
            Test.TestEqual(TEXT("Wire composition has one stable snapshot"), Snapshot.Wires.Num(), 1);
            Test.TestTrue(TEXT("Wire snapshot matches materialized stable id"),
                Snapshot.Wires.Num() == 1 && Snapshot.Wires[0].Id == WireId);
            const UM2NavArea_WireCost* WireArea = GetDefault<UM2NavArea_WireCost>();
            Test.TestTrue(TEXT("Snapshot cost comes from the active NavArea CDO"),
                Snapshot.Wires.Num() == 1 && WireArea &&
                FMath::IsNearlyEqual(Snapshot.Wires[0].TraversalCostMultiplier, WireArea->DefaultCost));
            Test.TestTrue(TEXT("Wire visual is active"), !WireActor->IsHidden());
            Test.TestTrue(TEXT("Wire ECC_Pawn footprint overlaps while active"), WireHasPawnOverlap(World, WireActor));
            Test.TestTrue(TEXT("Wire footprint remains query-only and traversable"),
                WireActor->GetWireFootprint()->GetCollisionEnabled() == ECollisionEnabled::QueryOnly);
            Test.TestTrue(TEXT("Wire nav modifier is relevant while active"),
                WireActor->GetWireNavModifier()->IsNavigationRelevant());
            Test.TestTrue(TEXT("Wire nav modifier uses the wire-cost area"),
                WireActor->GetWireNavModifier()->AreaClass == UM2NavArea_WireCost::StaticClass());

            SceneService->RefreshScene();
            Test.TestEqual(TEXT("Scene refresh is idempotent for committed wire"), SceneService->GetWires().Num(), 1);

            NavigationSystem->Build();
            BuildStart = FPlatformTime::Seconds();
            Stage = 2;
            return false;
        }

        if (Stage == 2)
        {
            if (!Test.TestTrue(TEXT("Active-wire path query succeeds"),
                QueryWireTestPath(World, Start, End, ActiveCost, ActiveLength, ActiveFingerprint)))
            {
                return true;
            }
            const bool bCostChanged = ActiveCost > BaselineCost + 0.5;
            const bool bPathChanged = ActiveLength > BaselineLength + 0.5 || ActiveFingerprint != BaselineFingerprint;
            Test.TestTrue(TEXT("Wire placement changes path cost or route"), bCostChanged || bPathChanged);
            Test.AddInfo(FString::Printf(
                TEXT("M2 wire active: cost=%.3f length=%.3f fingerprint=%08X costChanged=%d pathChanged=%d"),
                ActiveCost, ActiveLength, ActiveFingerprint, bCostChanged ? 1 : 0, bPathChanged ? 1 : 0));

            if (ANavigationData* NavigationData = NavigationSystem->GetDefaultNavDataInstance(
                FNavigationSystem::DontCreate))
            {
                const int32 WireAreaId = NavigationData->GetAreaID(UM2NavArea_WireCost::StaticClass());
                Test.TestTrue(TEXT("Wire NavArea is registered in navigation data"), WireAreaId != INDEX_NONE);
                Test.AddInfo(FString::Printf(TEXT("M2 wire nav area id=%d runtime=%d"),
                    WireAreaId, static_cast<int32>(NavigationData->GetRuntimeGenerationMode())));
                if (ARecastNavMesh* Recast = Cast<ARecastNavMesh>(NavigationData))
                {
                    const NavNodeRef Poly = Recast->FindNearestPoly(
                        WireActor->GetActorLocation(), FVector(40.f, 40.f, 220.f));
                    const uint32 PolyAreaId = Recast->GetPolyAreaID(Poly);
                    Test.AddInfo(FString::Printf(TEXT("M2 wire nearest poly=%llu areaId=%u expectedAreaId=%d"),
                        static_cast<unsigned long long>(Poly), PolyAreaId, WireAreaId));
                    Test.TestTrue(TEXT("Nearest NavMesh poly uses the wire cost area"),
                        WireAreaId != INDEX_NONE && static_cast<int32>(PolyAreaId) == WireAreaId);
                }
            }

            const FVector WireNavLocation = WireActor->GetActorLocation();
            const int32 MemberIndex = GameMode->GetM2MemberIds().IsEmpty() ? INDEX_NONE : 0;
            if (!Test.TestTrue(TEXT("Wire PIE has a simulation member for fixed-step slowdown test"),
                GameMode->GetM2MemberIds().IsValidIndex(MemberIndex)))
            {
                return true;
            }

            const FGuid MemberId = GameMode->GetM2MemberIds()[MemberIndex];
            FUnitSimulationSnapshot OriginalUnit;
            if (!Test.TestTrue(TEXT("Read original Mass unit before fixed-step wire slowdown test"),
                UnitModel->ReadSimulationUnit(MemberId, OriginalUnit)))
            {
                return true;
            }

            NavigationController->SetTestTeamGoalOverride(
                OriginalUnit.Team, WireNavLocation + FVector(500.f, 0.f, 0.f));
            if (!Test.TestTrue(TEXT("Move owned Mass unit into the wire footprint"),
                UnitModel->SetUnitLocation(MemberId, WireNavLocation)))
            {
                NavigationController->ClearTestTeamGoalOverrides();
                return true;
            }

            FUnitSimulationSnapshot BeforeStep;
            if (!Test.TestTrue(TEXT("Sample Mass unit immediately before authoritative fixed step"),
                UnitModel->ReadSimulationUnit(MemberId, BeforeStep)))
            {
                NavigationController->ClearTestTeamGoalOverrides();
                return true;
            }

            Test.TestTrue(TEXT("Simulation has the configured M2 navigation controller"),
                Simulation->GetNavigationController() == NavigationController);
            Test.TestFalse(TEXT("Simulation is stopped before the authoritative wire step"), Simulation->IsRunning());
            TArray<FGuid> SingleMember{MemberId};
            if (!Test.TestTrue(TEXT("Start authoritative fixed-step simulation with one owned member"),
                Simulation->StartSimulation(SingleMember, 0x484F4D47u)))
            {
                UnitModel->SetUnitLocation(MemberId, OriginalUnit.Location);
                NavigationController->ClearTestTeamGoalOverrides();
                return true;
            }

            const int32 StepBefore = Simulation->GetStepIndex();
            Simulation->AdvanceRenderTime(Simulation->GetConfiguration().FixedStepSeconds);
            FUnitSimulationSnapshot AfterStep;
            const bool bReadAfterStep = UnitModel->ReadSimulationUnit(MemberId, AfterStep);
            const FM2FixedStepRunSummary& FixedStepSummary = Simulation->GetSummary();
            Test.TestEqual(TEXT("One render fixed-step duration executes exactly one authoritative step"),
                Simulation->GetStepIndex(), StepBefore + 1);
            Test.TestTrue(TEXT("Fixed-step completed with one applied intent"),
                FixedStepSummary.TotalSteps == 1);
            Test.TestTrue(TEXT("Fixed-step navigation records wire slowdown decisions"),
                NavigationController->GetRunSummary().WireSlowdownDecisionCount > 0);
            const float BaseStep = NavigationController->GetConfiguration().MaxSpeedUUPerSecond *
                Simulation->GetConfiguration().FixedStepSeconds;
            const float ActualStep = bReadAfterStep
                ? FVector::Dist2D(BeforeStep.Location, AfterStep.Location) : 0.f;
            Test.TestTrue(TEXT("Mass unit returned after authoritative fixed step"), bReadAfterStep);
            Test.TestTrue(TEXT("Authoritative Mass movement inside wire uses the wire speed multiplier"),
                ActualStep > 0.f && ActualStep <= BaseStep *
                    NavigationController->GetConfiguration().WireSpeedMultiplier + 1.0f);
            Test.AddInfo(FString::Printf(
                TEXT("M2 wire authoritative fixed-step: base=%.3f actual=%.3f multiplier=%.3f step=%d slowdownCount=%d"),
                BaseStep, ActualStep, NavigationController->GetConfiguration().WireSpeedMultiplier,
                Simulation->GetStepIndex(),
                NavigationController->GetRunSummary().WireSlowdownDecisionCount));

            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
            Test.TestFalse(TEXT("No fixed-step simulation remains running after wire slowdown test"), Simulation->IsRunning());
            Test.TestTrue(TEXT("Restore Mass unit location after wire slowdown test"),
                UnitModel->SetUnitLocation(MemberId, OriginalUnit.Location));
            FUnitSimulationSnapshot RestoredUnit;
            Test.TestTrue(TEXT("Read restored Mass unit after wire slowdown test"),
                UnitModel->ReadSimulationUnit(MemberId, RestoredUnit));
            Test.TestTrue(TEXT("Restored Mass unit location matches original"),
                FVector::DistSquared(RestoredUnit.Location, OriginalUnit.Location) <= 0.01f);
            NavigationController->ClearTestTeamGoalOverrides();
            NavigationController->ResetRun();

            if (!Test.TestTrue(TEXT("Disable wire through SceneService"), SceneService->SetWireAvailable(WireId, false)))
            {
                return true;
            }
            Test.TestTrue(TEXT("Disabled wire is hidden"), WireActor->IsHidden());
            Test.TestTrue(TEXT("Disabled wire has no Pawn overlap"), !WireHasPawnOverlap(World, WireActor));
            Test.TestTrue(TEXT("Disabled wire removes nav relevance"),
                !WireActor->GetWireNavModifier()->IsNavigationRelevant());
            const FM2SceneCompositionSnapshot DisabledComposition = SceneService->GetCompositionSnapshot();
            const FM2WireSnapshot* DisabledSnapshot = DisabledComposition.Wires.FindByPredicate(
                [this](const FM2WireSnapshot& Candidate) { return Candidate.Id == WireId; });
            Test.TestTrue(TEXT("Disabled wire remains in stable snapshot as unavailable"),
                !!DisabledSnapshot && !DisabledSnapshot->bAvailable);

            NavigationSystem->Build();
            BuildStart = FPlatformTime::Seconds();
            Stage = 3;
            return false;
        }

        if (Stage == 3)
        {
            Test.TestFalse(TEXT("No simulation remains running before removed-wire path query"), Simulation->IsRunning());
            if (!Test.TestTrue(TEXT("Removed-wire path query succeeds"),
                QueryWireTestPath(World, Start, End, RemovedCost, RemovedLength, RemovedFingerprint)))
            {
                return true;
            }
            const double Tolerance = FMath::Max(1.0, BaselineCost * 0.001);
            Test.TestTrue(TEXT("Removing wire restores baseline path cost"),
                FMath::Abs(RemovedCost - BaselineCost) <= Tolerance);
            Test.TestTrue(TEXT("Removing wire restores baseline path length"),
                FMath::Abs(RemovedLength - BaselineLength) <= Tolerance);
            Test.TestTrue(TEXT("Removing wire restores baseline path fingerprint"),
                RemovedFingerprint == BaselineFingerprint);
            Test.AddInfo(FString::Printf(
                TEXT("M2 wire removed: cost=%.3f length=%.3f fingerprint=%08X tolerance=%.3f"),
                RemovedCost, RemovedLength, RemovedFingerprint, Tolerance));

            Test.TestTrue(TEXT("Destroy unavailable wire actor"), SceneService->RemoveWire(WireId, true));
            Test.TestEqual(TEXT("Destroyed wire leaves no scene actor"), SceneService->GetWires().Num(), 0);

            if (!Test.TestTrue(TEXT("Begin second Wire skill selection"),
                Session->BeginSkillSelection(EFieldSkillType::Wire).Succeeded()) ||
                !Test.TestTrue(TEXT("Commit second Wire skill selection"),
                    Session->CommitSkillSelection(WireLocation + FVector(0.f, 200.f, 0.f)).Succeeded()))
            {
                return true;
            }
            Test.TestEqual(TEXT("Second committed preview materializes one wire"), SceneService->GetWires().Num(), 1);

            Test.TestTrue(TEXT("Test phase transitions to Spectating"), Session->SetTestMatchPhase(EFieldMatchPhase::Spectating));
            Test.TestTrue(TEXT("Test phase transitions to Settlement"), Session->SetTestMatchPhase(EFieldMatchPhase::Settlement));
            Test.TestTrue(TEXT("Test phase restarts Deployment"), Session->SetTestMatchPhase(EFieldMatchPhase::Deployment));
            Test.TestEqual(TEXT("Deployment restart clears materialized wire actors"), SceneService->GetWires().Num(), 0);
            return true;
        }

        return true;
    }

private:
    FAutomationTestBase& Test;
    double StartTime = 0.0;
    double BuildStart = 0.0;
    int32 Stage = 0;
    UUnitModel* UnitModel = nullptr;
    UM2FixedStepSimulation* Simulation = nullptr;
    UM2NavigationController* NavigationController = nullptr;
    UNavigationSystemV1* NavigationSystem = nullptr;
    AM2SceneService* SceneService = nullptr;
    AFieldGameMode* GameMode = nullptr;
    UFieldMatchSession* Session = nullptr;
    AM2SceneWire* WireActor = nullptr;
    FGuid WireId;
    double BaselineCost = 0.0;
    double BaselineLength = 0.0;
    uint32 BaselineFingerprint = 0;
    double ActiveCost = 0.0;
    double ActiveLength = 0.0;
    uint32 ActiveFingerprint = 0;
    double RemovedCost = 0.0;
    double RemovedLength = 0.0;
    uint32 RemovedFingerprint = 0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2NavigationMapTest, "HOMG2.M2.NavigationMapPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2NavigationMapTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->PlayWorld)
    {
        AddError(TEXT("Start M2 navigation PIE test outside PIE"));
        return false;
    }

    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/M2/L_M2_Field")));
    ADD_LATENT_AUTOMATION_COMMAND(FM2StartPIELatentCommand(*this, TEXT("/Game/Maps/M2/L_M2_Field")));
    ADD_LATENT_AUTOMATION_COMMAND(FM2NavigationPIESetupCommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FM2NavigationScenarioCommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2WireCostMapTest, "HOMG2.M2.WireCostMapPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2WireCostMapTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->PlayWorld)
    {
        AddError(TEXT("Start M2 wire cost PIE test outside PIE"));
        return false;
    }

    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/M2/L_M2_Field")));
    ADD_LATENT_AUTOMATION_COMMAND(FM2StartPIELatentCommand(*this, TEXT("/Game/Maps/M2/L_M2_Field")));
    ADD_LATENT_AUTOMATION_COMMAND(FM2WireCostPIEScenarioCommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
