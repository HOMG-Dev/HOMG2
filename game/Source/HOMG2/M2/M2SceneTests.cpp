#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "EngineUtils.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "M2/M2SceneTypes.h"
#include "Misc/PackageName.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2FieldMapAssetTest, "HOMG2.M2.FieldMapStage",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2FieldMapAssetTest::RunTest(const FString&)
{
    const FString M1Map = TEXT("/Game/Maps/M1/L_M1_Field");
    const FString M2Map = TEXT("/Game/Maps/M2/L_M2_Field");
    TestTrue(TEXT("M2 field map package exists"), FPackageName::DoesPackageExist(M2Map));
    TestTrue(TEXT("M1 field map remains present"), FPackageName::DoesPackageExist(M1Map));
    TestFalse(TEXT("M2 uses an independent map package"), M1Map.Equals(M2Map, ESearchCase::CaseSensitive));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2SceneCoverAndLineOfSightTest, "HOMG2.M2.SceneCoverAndLineOfSight",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2SceneCoverAndLineOfSightTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create M2 scene test world"), Wrapper.CreateTestWorld(EWorldType::Game))) return false;
    UWorld* World = Wrapper.GetTestWorld();
    if (!TestNotNull(TEXT("M2 scene test world"), World)) return false;

    AM2SceneService* Service = World->SpawnActor<AM2SceneService>();
    if (!TestNotNull(TEXT("Spawn scene service"), Service)) return false;

    AM2SceneSpawnPoint* VanguardSpawn = World->SpawnActor<AM2SceneSpawnPoint>();
    AM2SceneSpawnPoint* OppositionSpawn = World->SpawnActor<AM2SceneSpawnPoint>();
    AM2SceneTarget* VanguardTarget = World->SpawnActor<AM2SceneTarget>();
    AM2SceneTarget* OppositionTarget = World->SpawnActor<AM2SceneTarget>();
    if (!TestNotNull(TEXT("Spawn vanguard spawn"), VanguardSpawn) ||
        !TestNotNull(TEXT("Spawn opposition spawn"), OppositionSpawn) ||
        !TestNotNull(TEXT("Spawn vanguard target"), VanguardTarget) ||
        !TestNotNull(TEXT("Spawn opposition target"), OppositionTarget))
    {
        return false;
    }

    const FGuid VanguardSpawnId = FGuid::NewGuid();
    const FGuid OppositionSpawnId = FGuid::NewGuid();
    const FGuid VanguardTargetId = FGuid::NewGuid();
    const FGuid OppositionTargetId = FGuid::NewGuid();
    VanguardSpawn->SetStableId(VanguardSpawnId);
    OppositionSpawn->SetStableId(OppositionSpawnId);
    VanguardTarget->SetStableId(VanguardTargetId);
    OppositionTarget->SetStableId(OppositionTargetId);
    VanguardSpawn->SetActorLocation(FVector(-2800.f, -300.f, 80.f));
    OppositionSpawn->SetActorLocation(FVector(2800.f, 300.f, 80.f));
    VanguardTarget->SetActorLocation(FVector(2800.f, -300.f, 80.f));
    OppositionTarget->SetActorLocation(FVector(-2800.f, 300.f, 80.f));
    VanguardSpawn->SetTeam(EM2SceneTeam::Vanguard);
    OppositionSpawn->SetTeam(EM2SceneTeam::Opposition);
    VanguardTarget->SetTeam(EM2SceneTeam::Vanguard);
    OppositionTarget->SetTeam(EM2SceneTeam::Opposition);
    VanguardSpawn->SetMarkerLabel(TEXT("Vanguard spawn"));
    OppositionSpawn->SetMarkerLabel(TEXT("Opposition spawn"));
    VanguardTarget->SetMarkerLabel(TEXT("Vanguard objective"));
    OppositionTarget->SetMarkerLabel(TEXT("Opposition objective"));

    AM2SceneBlocker* CentralBlocker = World->SpawnActor<AM2SceneBlocker>();
    AM2SceneBlocker* ProbeBlocker = World->SpawnActor<AM2SceneBlocker>();
    if (!TestNotNull(TEXT("Spawn central blocker"), CentralBlocker) ||
        !TestNotNull(TEXT("Spawn probe blocker"), ProbeBlocker))
    {
        return false;
    }
    CentralBlocker->SetStableId(FGuid::NewGuid());
    CentralBlocker->SetSceneLabel(TEXT("Central blocker"));
    CentralBlocker->SetActorLocation(FVector(0.f, 0.f, 0.f));
    CentralBlocker->SetActorScale3D(FVector(0.01f, 0.01f, 0.01f));
    ProbeBlocker->SetStableId(FGuid::NewGuid());
    ProbeBlocker->SetSceneLabel(TEXT("Real collision blocker"));
    ProbeBlocker->SetActorLocation(FVector(1200.f, 1000.f, 200.f));
    ProbeBlocker->SetActorScale3D(FVector(4.f, 4.f, 4.f));

    AM2SceneCover* LosCover = World->SpawnActor<AM2SceneCover>();
    AM2SceneCover* OtherCover = World->SpawnActor<AM2SceneCover>();
    if (!TestNotNull(TEXT("Spawn LOS cover"), LosCover) ||
        !TestNotNull(TEXT("Spawn secondary cover"), OtherCover))
    {
        return false;
    }
    const FGuid LosCoverId = FGuid::NewGuid();
    LosCover->SetStableId(LosCoverId);
    LosCover->SetSceneLabel(TEXT("Stable LOS cover"));
    LosCover->SetActorLocation(FVector(0.f, 0.f, 120.f));
    LosCover->SetActorScale3D(FVector(4.f, 4.f, 2.4f));
    OtherCover->SetStableId(FGuid::NewGuid());
    OtherCover->SetSceneLabel(TEXT("Secondary cover"));
    OtherCover->SetActorLocation(FVector(-1800.f, 1600.f, 120.f));
    OtherCover->SetActorScale3D(FVector(2.f, 2.f, 2.f));

    AM2SceneRoute* MainRoute = World->SpawnActor<AM2SceneRoute>();
    AM2SceneRoute* AlternateRoute = World->SpawnActor<AM2SceneRoute>();
    if (!TestNotNull(TEXT("Spawn main route"), MainRoute) ||
        !TestNotNull(TEXT("Spawn alternate route"), AlternateRoute))
    {
        return false;
    }
    MainRoute->SetStableId(FGuid::NewGuid());
    MainRoute->SetSceneLabel(TEXT("Main route"));
    MainRoute->SetAlternateRoute(false);
    MainRoute->SetRoutePointsForSetup({
        FVector(-2800.f, -300.f, 80.f), FVector(0.f, -300.f, 80.f), FVector(2800.f, -300.f, 80.f)
    });
    AlternateRoute->SetStableId(FGuid::NewGuid());
    AlternateRoute->SetSceneLabel(TEXT("Alternate route"));
    AlternateRoute->SetAlternateRoute(true);
    AlternateRoute->SetRoutePointsForSetup({
        FVector(-2800.f, -300.f, 80.f), FVector(-2200.f, -1900.f, 80.f),
        FVector(1200.f, -1900.f, 80.f), FVector(2400.f, -1200.f, 80.f)
    });

    AM2SceneDebugMarker* DebugMarker = World->SpawnActor<AM2SceneDebugMarker>();
    if (!TestNotNull(TEXT("Spawn debug marker"), DebugMarker)) return false;
    DebugMarker->SetStableId(FGuid::NewGuid());
    DebugMarker->SetSceneLabel(TEXT("Debug marker"));
    DebugMarker->SetDebugText(TEXT("M2 automation debug"));

    if (!TestTrue(TEXT("Begin M2 scene test world"), Wrapper.BeginPlayInTestWorld())) return false;
    Service->RefreshScene();

    FString Diagnostic;
    TestTrue(TEXT("Scene composition is complete"), Service->IsSceneComplete(Diagnostic));
    const FM2SceneCompositionSnapshot Composition = Service->GetCompositionSnapshot();
    TestEqual(TEXT("Two spawn points discovered"), Composition.SpawnPoints.Num(), 2);
    TestEqual(TEXT("Two targets discovered"), Composition.Targets.Num(), 2);
    TestEqual(TEXT("Blockers are registered"), Composition.Blockers.Num(), 2);
    TestEqual(TEXT("Covers are registered"), Composition.Covers.Num(), 2);
    TestEqual(TEXT("Routes are registered"), Composition.Routes.Num(), 2);
    TestTrue(TEXT("Debug markers are registered"), Composition.DebugMarkerCount >= 1);

    const FVector Observer(-1000.f, 0.f, 120.f);
    const FVector Threat(1000.f, 0.f, 120.f);
    FM2SceneLineOfSightResult BlockedLos;
    TestTrue(TEXT("LOS query executes"), Service->QueryLineOfSight(Observer, Threat, BlockedLos));
    TestTrue(TEXT("Stable cover blocks real LOS"), BlockedLos.bBlocked);
    TestEqual(TEXT("LOS reports the stable cover GUID"), BlockedLos.BlockingSceneId, LosCoverId);

    const TArray<FM2CoverCandidateSnapshot> BeforeCandidates =
        Service->QueryCurrentCoverCandidates(Observer, Threat);
    TestTrue(TEXT("Stable cover appears as a current cover candidate"),
        BeforeCandidates.ContainsByPredicate([LosCoverId](const FM2CoverCandidateSnapshot& Candidate)
        {
            return Candidate.Id == LosCoverId;
        }));

    FM2SceneLineOfSightResult ProbeLos;
    TestTrue(TEXT("Separate collision probe executes"),
        Service->QueryLineOfSight(FVector(1200.f, 1000.f, 100.f), FVector(1200.f, 1000.f, 300.f), ProbeLos));
    TestTrue(TEXT("Real blocker collision affects LOS"), ProbeLos.bBlocked);

    TestTrue(TEXT("Remove the stable cover"), Service->SetCoverAvailable(LosCoverId, false));
    FM2SceneLineOfSightResult RestoredLos;
    TestTrue(TEXT("Post-removal LOS query executes"), Service->QueryLineOfSight(Observer, Threat, RestoredLos));
    TestFalse(TEXT("Removing the cover restores LOS"), RestoredLos.bBlocked);
    const TArray<FM2CoverCandidateSnapshot> AfterCandidates =
        Service->QueryCurrentCoverCandidates(Observer, Threat);
    TestFalse(TEXT("Removed cover disappears from candidates"),
        AfterCandidates.ContainsByPredicate([LosCoverId](const FM2CoverCandidateSnapshot& Candidate)
        {
            return Candidate.Id == LosCoverId;
        }));

    TestTrue(TEXT("Restore the stable cover"), Service->SetCoverAvailable(LosCoverId, true));
    TestEqual(TEXT("Cover GUID stays stable after availability changes"), LosCover->GetStableId(), LosCoverId);
    Service->SetDebugDrawingEnabled(true);
    TestTrue(TEXT("M2 debug drawing can be enabled"), Service->IsDebugDrawingEnabled());
    Service->SetDebugDrawingEnabled(false);
    TestFalse(TEXT("M2 debug drawing can be disabled"), Service->IsDebugDrawingEnabled());
    return true;
}



#endif
