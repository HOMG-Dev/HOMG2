#include "M2/M2SceneService.h"

#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "M2/M2SceneActors.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"

namespace
{
constexpr float CoverOccupancyRadius = 300.f;

bool QueryNavigationSegment(UWorld* World, const FVector& Start, const FVector& End, FString& OutDiagnostic)
{
    UNavigationSystemV1* NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    if (!NavigationSystem)
    {
        OutDiagnostic = TEXT("navigation system is unavailable");
        return false;
    }

    FNavLocation ProjectedStart;
    FNavLocation ProjectedEnd;
    const FVector ProjectionExtent(250.f, 250.f, 600.f);
    if (!NavigationSystem->ProjectPointToNavigation(Start, ProjectedStart, ProjectionExtent))
    {
        OutDiagnostic = FString::Printf(TEXT("start point %s is outside the navigation mesh"), *Start.ToCompactString());
        return false;
    }
    if (!NavigationSystem->ProjectPointToNavigation(End, ProjectedEnd, ProjectionExtent))
    {
        OutDiagnostic = FString::Printf(TEXT("end point %s is outside the navigation mesh"), *End.ToCompactString());
        return false;
    }

    if (FVector::DistSquared(ProjectedStart.Location, ProjectedEnd.Location) <= 1.f)
    {
        OutDiagnostic = TEXT("zero-length navigation segment");
        return true;
    }

    UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
        World, ProjectedStart.Location, ProjectedEnd.Location);
    if (!Path || !Path->IsValid() || Path->IsPartial())
    {
        OutDiagnostic = FString::Printf(TEXT("no complete navigation path from %s to %s"),
            *Start.ToCompactString(), *End.ToCompactString());
        return false;
    }

    OutDiagnostic = FString::Printf(TEXT("path length %.1f"), Path->GetPathLength());
    return true;
}
}

AM2SceneService::AM2SceneService()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    bReplicates = false;
}

void AM2SceneService::BeginPlay()
{
    Super::BeginPlay();
    RefreshScene();
    SetActorTickEnabled(bDebugDrawingEnabled);
}

void AM2SceneService::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (bDebugDrawingEnabled)
    {
        DrawDebugScene();
    }
}

void AM2SceneService::RefreshScene()
{
    SpawnPoints.Reset();
    Targets.Reset();
    Blockers.Reset();
    Covers.Reset();
    Routes.Reset();
    Wires.Reset();
    Mines.Reset();
    DebugMarkers.Reset();
    Composition = FM2SceneCompositionSnapshot();

    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    TSet<FGuid> SeenIds;
    auto RecordId = [this, &SeenIds](const AM2SceneIdentityActor* Actor) -> bool
    {
        if (!Actor)
        {
            return false;
        }
        const FGuid Id = Actor->GetStableId();
        if (!Id.IsValid())
        {
            UE_LOG(LogTemp, Warning, TEXT("M2 scene actor %s has an invalid stable GUID"), *Actor->GetName());
            return false;
        }
        if (SeenIds.Contains(Id))
        {
            UE_LOG(LogTemp, Error, TEXT("M2 scene contains duplicate stable GUID %s"), *Id.ToString());
            return false;
        }
        SeenIds.Add(Id);
        return true;
    };

    for (TActorIterator<AM2SceneSpawnPoint> It(World); It; ++It)
    {
        if (!RecordId(*It))
        {
            continue;
        }
        SpawnPoints.Add(*It);
        FM2SpawnPointSnapshot Snapshot;
        Snapshot.Id = It->GetStableId();
        Snapshot.Team = It->GetTeam();
        Snapshot.Location = It->GetActorLocation();
        Snapshot.Label = It->GetSceneLabel();
        Composition.SpawnPoints.Add(Snapshot);
    }

    for (TActorIterator<AM2SceneTarget> It(World); It; ++It)
    {
        if (!RecordId(*It))
        {
            continue;
        }
        Targets.Add(*It);
        FM2TargetSnapshot Snapshot;
        Snapshot.Id = It->GetStableId();
        Snapshot.Team = It->GetTeam();
        Snapshot.Location = It->GetActorLocation();
        Snapshot.Label = It->GetSceneLabel();
        Composition.Targets.Add(Snapshot);
    }

    for (TActorIterator<AM2SceneBlocker> It(World); It; ++It)
    {
        if (!RecordId(*It))
        {
            continue;
        }
        Blockers.Add(*It);
        FM2BlockerSnapshot Snapshot;
        Snapshot.Id = It->GetStableId();
        Snapshot.Location = It->GetActorLocation();
        Snapshot.Extent = It->GetBlockingExtent();
        Snapshot.Label = It->GetSceneLabel();
        Composition.Blockers.Add(Snapshot);
    }

    for (TActorIterator<AM2SceneCover> It(World); It; ++It)
    {
        if (!RecordId(*It))
        {
            continue;
        }
        Covers.Add(*It);
        FM2CoverSnapshot Snapshot;
        Snapshot.Id = It->GetStableId();
        Snapshot.Location = It->GetActorLocation();
        Snapshot.CoverLocation = It->GetCoverLocation();
        Snapshot.bAvailable = It->IsCoverAvailable();
        Snapshot.Label = It->GetSceneLabel();
        Composition.Covers.Add(Snapshot);
    }

    for (TActorIterator<AM2SceneRoute> It(World); It; ++It)
    {
        if (!RecordId(*It))
        {
            continue;
        }
        Routes.Add(*It);
        FM2RouteSnapshot Snapshot;
        Snapshot.Id = It->GetStableId();
        Snapshot.bAlternateRoute = It->IsAlternateRoute();
        Snapshot.Points = It->GetRoutePoints();
        Snapshot.Label = It->GetSceneLabel();
        Composition.Routes.Add(Snapshot);
    }

    for (TActorIterator<AM2SceneWire> It(World); It; ++It)
    {
        if (!RecordId(*It))
        {
            continue;
        }
        Wires.Add(*It);
        FM2WireSnapshot Snapshot;
        Snapshot.Id = It->GetStableId();
        Snapshot.Location = It->GetActorLocation();
        Snapshot.Rotation = It->GetActorRotation();
        Snapshot.Extent = It->GetWireExtent();
        Snapshot.TraversalCostMultiplier = It->GetTraversalCostMultiplier();
        Snapshot.bAvailable = It->IsWireAvailable();
        Snapshot.Label = It->GetSceneLabel();
        Composition.Wires.Add(Snapshot);
    }

    for (TActorIterator<AM2SceneMine> It(World); It; ++It)
    {
        if (!RecordId(*It))
        {
            continue;
        }
        Mines.Add(*It);
        FM2MineSnapshot Snapshot;
        Snapshot.Id = It->GetStableId();
        Snapshot.Kind = It->GetMineKind();
        Snapshot.Location = It->GetActorLocation();
        Snapshot.TriggerRadius = It->GetTriggerRadius();
        Snapshot.OwnerTeam = It->GetOwnerTeam();
        Snapshot.bConsumed = It->IsConsumed();
        Snapshot.Label = It->GetSceneLabel();
        Composition.Mines.Add(Snapshot);
    }

    for (TActorIterator<AM2SceneDebugMarker> It(World); It; ++It)
    {
        if (!RecordId(*It))
        {
            continue;
        }
        DebugMarkers.Add(*It);
        It->SetActorHiddenInGame(!bDebugDrawingEnabled);
    }
    Wires.Sort([](const AM2SceneWire& Left, const AM2SceneWire& Right)
    {
        return Left.GetStableId().ToString(EGuidFormats::DigitsWithHyphens) <
            Right.GetStableId().ToString(EGuidFormats::DigitsWithHyphens);
    });
    Composition.Wires.Sort([](const FM2WireSnapshot& Left, const FM2WireSnapshot& Right)
    {
        return Left.Id.ToString(EGuidFormats::DigitsWithHyphens) <
            Right.Id.ToString(EGuidFormats::DigitsWithHyphens);
    });
    Mines.Sort([](const AM2SceneMine& Left, const AM2SceneMine& Right)
    {
        return Left.GetStableId().ToString(EGuidFormats::DigitsWithHyphens) <
            Right.GetStableId().ToString(EGuidFormats::DigitsWithHyphens);
    });
    Composition.Mines.Sort([](const FM2MineSnapshot& Left, const FM2MineSnapshot& Right)
    {
        return Left.Id.ToString(EGuidFormats::DigitsWithHyphens) <
            Right.Id.ToString(EGuidFormats::DigitsWithHyphens);
    });
    Composition.DebugMarkerCount = DebugMarkers.Num();

    UE_LOG(LogTemp, Display,
        TEXT("M2 scene discovered: spawns=%d targets=%d blockers=%d covers=%d routes=%d wires=%d mines=%d debugMarkers=%d"),
        Composition.SpawnPoints.Num(), Composition.Targets.Num(), Composition.Blockers.Num(),
        Composition.Covers.Num(), Composition.Routes.Num(), Composition.Wires.Num(),
        Composition.Mines.Num(), Composition.DebugMarkerCount);
}

bool AM2SceneService::IsSceneComplete(FString& OutDiagnostic) const
{
    bool bHasVanguardSpawn = false;
    bool bHasOppositionSpawn = false;
    for (const FM2SpawnPointSnapshot& Spawn : Composition.SpawnPoints)
    {
        bHasVanguardSpawn |= Spawn.Team == EM2SceneTeam::Vanguard;
        bHasOppositionSpawn |= Spawn.Team == EM2SceneTeam::Opposition;
    }

    bool bHasVanguardTarget = false;
    bool bHasOppositionTarget = false;
    for (const FM2TargetSnapshot& Target : Composition.Targets)
    {
        bHasVanguardTarget |= Target.Team == EM2SceneTeam::Vanguard;
        bHasOppositionTarget |= Target.Team == EM2SceneTeam::Opposition;
    }

    bool bHasAlternateRoute = false;
    for (const FM2RouteSnapshot& Route : Composition.Routes)
    {
        bHasAlternateRoute |= Route.bAlternateRoute;
    }

    if (!bHasVanguardSpawn || !bHasOppositionSpawn || !bHasVanguardTarget || !bHasOppositionTarget ||
        Composition.Blockers.Num() < 1 || Composition.Covers.Num() < 2 || Composition.Routes.Num() < 2 ||
        !bHasAlternateRoute || Composition.DebugMarkerCount < 1)
    {
        OutDiagnostic = FString::Printf(
            TEXT("scene composition incomplete: spawns=%d targets=%d blockers=%d covers=%d routes=%d alternate=%d debug=%d"),
            Composition.SpawnPoints.Num(), Composition.Targets.Num(), Composition.Blockers.Num(), Composition.Covers.Num(),
            Composition.Routes.Num(), bHasAlternateRoute ? 1 : 0, Composition.DebugMarkerCount);
        return false;
    }

    OutDiagnostic = TEXT("scene composition complete");
    return true;
}

bool AM2SceneService::QueryTargetReachability(const FGuid& TargetId, const FVector& StartLocation,
    FString& OutDiagnostic) const
{
    AM2SceneTarget* Target = FindTargetById(TargetId);
    if (!Target)
    {
        OutDiagnostic = FString::Printf(TEXT("target %s was not found"), *TargetId.ToString());
        return false;
    }
    return QueryNavigationSegment(GetWorld(), StartLocation, Target->GetActorLocation(), OutDiagnostic);
}

bool AM2SceneService::QueryRouteReachability(const FGuid& RouteId, const FGuid& TargetId,
    const FVector& StartLocation, FString& OutDiagnostic) const
{
    AM2SceneRoute* Route = FindRouteById(RouteId);
    AM2SceneTarget* Target = FindTargetById(TargetId);
    if (!Route || !Target)
    {
        OutDiagnostic = TEXT("route or target was not found");
        return false;
    }

    const TArray<FVector> Points = Route->GetRoutePoints();
    if (Points.Num() < 2)
    {
        OutDiagnostic = TEXT("route has fewer than two waypoints");
        return false;
    }

    FVector Cursor = StartLocation;
    FString SegmentDiagnostic;
    for (const FVector& Point : Points)
    {
        if (!QueryNavigationSegment(GetWorld(), Cursor, Point, SegmentDiagnostic))
        {
            OutDiagnostic = FString::Printf(TEXT("route waypoint failed: %s"), *SegmentDiagnostic);
            return false;
        }
        Cursor = Point;
    }
    return QueryNavigationSegment(GetWorld(), Cursor, Target->GetActorLocation(), OutDiagnostic);
}

bool AM2SceneService::QueryLineOfSight(const FVector& From, const FVector& To, FM2SceneLineOfSightResult& OutResult,
    const AActor* IgnoreActor) const
{
    OutResult = FM2SceneLineOfSightResult();
    UWorld* World = GetWorld();
    if (!World)
    {
        return false;
    }

    FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(M2SceneLineOfSight), false);
    if (IgnoreActor)
    {
        QueryParams.AddIgnoredActor(IgnoreActor);
    }
    // Wire footprints stay selectable by direct UI ECC_Visibility traces, but they are
    // traversal cost zones and never block simulation line of sight.
    for (const TObjectPtr<AM2SceneWire>& Wire : Wires)
    {
        if (IsValid(Wire) && Wire->IsWireAvailable())
        {
            QueryParams.AddIgnoredActor(Wire);
        }
    }
    for (const TObjectPtr<AM2SceneMine>& Mine : Mines)
    {
        if (IsValid(Mine))
        {
            QueryParams.AddIgnoredActor(Mine);
        }
    }

    FHitResult Hit;
    const bool bHit = World->LineTraceSingleByChannel(Hit, From, To, ECC_Visibility, QueryParams);
    OutResult.bBlocked = bHit;
    if (bHit)
    {
        OutResult.ImpactPoint = Hit.ImpactPoint;
        OutResult.BlockingActorName = GetNameSafe(Hit.GetActor());
        OutResult.BlockingSceneId = FindBlockingSceneId(Hit.GetActor());
    }
    return true;
}
TArray<FM2CoverCandidateSnapshot> AM2SceneService::QueryCurrentCoverCandidates(const FVector& ObserverLocation,
    const FVector& ThreatLocation, const float MaxDistance) const
{
    TArray<FM2CoverCandidateSnapshot> Candidates;
    for (const TObjectPtr<AM2SceneCover>& Cover : Covers)
    {
        if (!IsValid(Cover) || !Cover->IsCoverAvailable())
        {
            continue;
        }

        const FVector CoverLocation = Cover->GetCoverLocation();
        const float Distance = FVector::Dist(ObserverLocation, CoverLocation);
        if (Distance > MaxDistance)
        {
            continue;
        }

        FM2SceneLineOfSightResult ObserverTrace;
        if (!QueryLineOfSight(ObserverLocation, ThreatLocation, ObserverTrace) ||
            !ObserverTrace.bBlocked || ObserverTrace.BlockingSceneId != Cover->GetStableId())
        {
            continue;
        }

        FM2CoverCandidateSnapshot Candidate;
        Candidate.Id = Cover->GetStableId();
        Candidate.CoverLocation = CoverLocation;
        Candidate.DistanceFromObserver = Distance;
        Candidates.Add(Candidate);
    }

    Candidates.Sort([](const FM2CoverCandidateSnapshot& A, const FM2CoverCandidateSnapshot& B)
    {
        return A.DistanceFromObserver < B.DistanceFromObserver;
    });
    return Candidates;
}

bool AM2SceneService::QueryPotentialCoverCandidates(const FVector& ObserverLocation,
    const FVector& ThreatLocation, const TArray<FVector>& OccupiedLocations, const float MaxDistance,
    TArray<FM2CoverApproachCandidateSnapshot>& OutCandidates,
    TArray<FM2CoverCandidateDiagnosticSnapshot>& OutDiagnostics) const
{
    OutCandidates.Reset();
    OutDiagnostics.Reset();

    constexpr float ApproachPadding = 70.f;
    constexpr float EyeOffset = 60.f;
    constexpr float PathStartAtApproachTolerance = 25.f;
    const FVector ProjectionExtent(260.f, 260.f, 500.f);
    UWorld* World = GetWorld();
    UNavigationSystemV1* NavigationSystem = World
        ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;

    auto IsOccupied = [&OccupiedLocations](const FVector& Location)
    {
        return OccupiedLocations.ContainsByPredicate([&Location](const FVector& Occupied)
        {
            return FVector::DistSquared2D(Location, Occupied) <= FMath::Square(CoverOccupancyRadius);
        });
    };

    for (const TObjectPtr<AM2SceneCover>& Cover : Covers)
    {
        if (!IsValid(Cover))
        {
            continue;
        }

        FM2CoverCandidateDiagnosticSnapshot Diagnostic;
        Diagnostic.CoverId = Cover->GetStableId();
        Diagnostic.CoverLocation = Cover->GetActorLocation();
        Diagnostic.Status = EM2CoverCandidateStatus::InvalidGeometry;

        if (!Cover->IsCoverAvailable())
        {
            Diagnostic.Status = EM2CoverCandidateStatus::Inactive;
            Diagnostic.Reason = TEXT("cover-inactive-or-hidden");
            OutDiagnostics.Add(Diagnostic);
            continue;
        }

        FVector WorldCoverCenter = Cover->GetActorLocation();
        FVector CoverExtent(80.f, 40.f, 80.f);
        FVector CoverScale = Cover->GetActorScale3D();
        FQuat CoverRotation = Cover->GetActorQuat();
        if (const UStaticMeshComponent* Mesh = Cover->GetCoverMesh())
        {
            FVector LocalMin;
            FVector LocalMax;
            Mesh->GetLocalBounds(LocalMin, LocalMax);
            const FTransform MeshTransform = Mesh->GetComponentTransform();
            const FVector LocalCenter = (LocalMin + LocalMax) * 0.5f;
            CoverExtent = (LocalMax - LocalMin) * 0.5f;
            WorldCoverCenter = MeshTransform.TransformPosition(LocalCenter);
            CoverRotation = MeshTransform.GetRotation();
            CoverScale = MeshTransform.GetScale3D();
        }
        Diagnostic.CoverLocation = WorldCoverCenter;

        const FVector AwayDirection = (WorldCoverCenter - ThreatLocation).GetSafeNormal2D();
        if (AwayDirection.IsNearlyZero())
        {
            Diagnostic.Reason = TEXT("cover-threat-centers-coincident");
            OutDiagnostics.Add(Diagnostic);
            continue;
        }

        // Local bounds are unscaled. Multiply each local extent axis by the mesh
        // component scale before projecting support along the rotated world direction.
        const FVector ScaledCoverExtent = CoverExtent * CoverScale.GetAbs();
        const FVector LocalAway = CoverRotation.Inverse().RotateVector(AwayDirection);
        const float ProjectedHalfExtent = FMath::Abs(LocalAway.X) * ScaledCoverExtent.X +
            FMath::Abs(LocalAway.Y) * ScaledCoverExtent.Y +
            FMath::Abs(LocalAway.Z) * ScaledCoverExtent.Z;
        FVector ApproachLocation = WorldCoverCenter + AwayDirection * (ProjectedHalfExtent + ApproachPadding);
        ApproachLocation.Z = ObserverLocation.Z;
        Diagnostic.ApproachLocation = ApproachLocation;
        Diagnostic.DistanceFromObserver = FVector::Dist(ObserverLocation, ApproachLocation);

        if (Diagnostic.DistanceFromObserver > MaxDistance)
        {
            Diagnostic.Status = EM2CoverCandidateStatus::DistanceExceeded;
            Diagnostic.Reason = FString::Printf(TEXT("unprojected-approach-distance %.1f > %.1f"),
                Diagnostic.DistanceFromObserver, MaxDistance);
            OutDiagnostics.Add(Diagnostic);
            continue;
        }

        if (!NavigationSystem)
        {
            Diagnostic.Status = EM2CoverCandidateStatus::NavigationUnavailable;
            Diagnostic.Reason = TEXT("navigation-system-unavailable");
            OutDiagnostics.Add(Diagnostic);
            continue;
        }

        FNavLocation ProjectedObserver;
        if (!NavigationSystem->ProjectPointToNavigation(ObserverLocation, ProjectedObserver, ProjectionExtent))
        {
            Diagnostic.Status = EM2CoverCandidateStatus::ProjectionFailed;
            Diagnostic.Reason = TEXT("observer-outside-recast-navmesh");
            OutDiagnostics.Add(Diagnostic);
            continue;
        }

        FNavLocation ProjectedApproach;
        if (!NavigationSystem->ProjectPointToNavigation(ApproachLocation, ProjectedApproach, ProjectionExtent))
        {
            Diagnostic.Status = EM2CoverCandidateStatus::ProjectionFailed;
            Diagnostic.Reason = TEXT("approach-outside-recast-navmesh");
            OutDiagnostics.Add(Diagnostic);
            continue;
        }
        Diagnostic.ApproachLocation = ProjectedApproach.Location;
        Diagnostic.DistanceFromObserver = FVector::Dist(ObserverLocation, ProjectedApproach.Location);
        if (Diagnostic.DistanceFromObserver > MaxDistance)
        {
            Diagnostic.Status = EM2CoverCandidateStatus::DistanceExceeded;
            Diagnostic.Reason = FString::Printf(TEXT("projected-approach-distance %.1f > %.1f"),
                Diagnostic.DistanceFromObserver, MaxDistance);
            OutDiagnostics.Add(Diagnostic);
            continue;
        }

        if (IsOccupied(ProjectedApproach.Location))
        {
            Diagnostic.Status = EM2CoverCandidateStatus::Occupied;
            Diagnostic.Reason = FString::Printf(TEXT("approach-occupied radius=%.1f"), CoverOccupancyRadius);
            OutDiagnostics.Add(Diagnostic);
            continue;
        }

        FM2SceneLineOfSightResult Los;
        if (!QueryLineOfSight(ProjectedApproach.Location + FVector(0.f, 0.f, EyeOffset),
            ThreatLocation + FVector(0.f, 0.f, EyeOffset), Los) || !Los.bBlocked ||
            Los.BlockingSceneId != Cover->GetStableId())
        {
            Diagnostic.Status = EM2CoverCandidateStatus::LosNotBlocked;
            Diagnostic.Reason = Los.bBlocked
                ? FString::Printf(TEXT("los-blocked-by-other:%s"), *Los.BlockingActorName)
                : TEXT("los-not-blocked-by-cover");
            OutDiagnostics.Add(Diagnostic);
            continue;
        }

        float CoverPathLength = FVector::Dist2D(ProjectedObserver.Location, ProjectedApproach.Location);
        if (CoverPathLength > PathStartAtApproachTolerance)
        {
            UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(
                World, ProjectedObserver.Location, ProjectedApproach.Location);
            if (!Path || !Path->IsValid() || Path->IsPartial())
            {
                Diagnostic.Status = EM2CoverCandidateStatus::PathFailed;
                Diagnostic.Reason = Path && Path->IsPartial()
                    ? TEXT("recast-path-partial") : TEXT("recast-path-unavailable");
                OutDiagnostics.Add(Diagnostic);
                continue;
            }
            CoverPathLength = Path->GetPathLength();
        }
        Diagnostic.DistanceFromObserver = CoverPathLength;

        FM2CoverApproachCandidateSnapshot Candidate;
        Candidate.CoverId = Cover->GetStableId();
        Candidate.CoverLocation = WorldCoverCenter;
        Candidate.ApproachLocation = ProjectedApproach.Location;
        Candidate.DistanceFromObserver = CoverPathLength;

        // Select a navigable firing peek just around either end of the same cover.
        // The unit spends one fixed step exposed there, fires with validated LOS,
        // then returns to the protected approach point on the next decision.
        const FVector ToThreat = (ThreatLocation - WorldCoverCenter).GetSafeNormal2D();
        const FVector Lateral(-ToThreat.Y, ToThreat.X, 0.f);
        const FVector LocalLateral = CoverRotation.Inverse().RotateVector(Lateral);
        const float LateralHalfExtent = FMath::Abs(LocalLateral.X) * ScaledCoverExtent.X +
            FMath::Abs(LocalLateral.Y) * ScaledCoverExtent.Y +
            FMath::Abs(LocalLateral.Z) * ScaledCoverExtent.Z;
        float BestPeekPathLength = TNumericLimits<float>::Max();
        for (const float Side : {-1.f, 1.f})
        {
            for (const float SidePadding : {ApproachPadding, 180.f, 320.f, 480.f})
            {
                FVector PeekLocation = WorldCoverCenter + AwayDirection * (ProjectedHalfExtent + ApproachPadding) +
                    Lateral * Side * (LateralHalfExtent + SidePadding);
                PeekLocation.Z = ObserverLocation.Z;
                FNavLocation ProjectedPeek;
                if (!NavigationSystem->ProjectPointToNavigation(PeekLocation, ProjectedPeek, ProjectionExtent) ||
                    IsOccupied(ProjectedPeek.Location))
                {
                    continue;
                }
                FM2SceneLineOfSightResult PeekLos;
                if (!QueryLineOfSight(ProjectedPeek.Location + FVector(0.f, 0.f, EyeOffset),
                    ThreatLocation + FVector(0.f, 0.f, EyeOffset), PeekLos) || PeekLos.bBlocked)
                {
                    continue;
                }
                UNavigationPath* PeekPath = UNavigationSystemV1::FindPathToLocationSynchronously(
                    World, ProjectedApproach.Location, ProjectedPeek.Location);
                if (!PeekPath || !PeekPath->IsValid() || PeekPath->IsPartial()) continue;
                const float PeekPathLength = PeekPath->GetPathLength();
                if (PeekPathLength < BestPeekPathLength)
                {
                    BestPeekPathLength = PeekPathLength;
                    Candidate.FiringLocation = ProjectedPeek.Location;
                    Candidate.bHasFiringLocation = true;
                }
            }
        }
        OutCandidates.Add(Candidate);

        Diagnostic.Status = EM2CoverCandidateStatus::Candidate;
        Diagnostic.Reason = FString::Printf(TEXT("cover-blocks-threat path=%.1f"), CoverPathLength);
        OutDiagnostics.Add(Diagnostic);
    }

    OutCandidates.Sort([](const FM2CoverApproachCandidateSnapshot& Left,
        const FM2CoverApproachCandidateSnapshot& Right)
    {
        if (!FMath::IsNearlyEqual(Left.DistanceFromObserver, Right.DistanceFromObserver, 0.01f))
        {
            return Left.DistanceFromObserver < Right.DistanceFromObserver;
        }
        return Left.CoverId < Right.CoverId;
    });
    OutDiagnostics.Sort([](const FM2CoverCandidateDiagnosticSnapshot& Left,
        const FM2CoverCandidateDiagnosticSnapshot& Right)
    {
        return Left.CoverId < Right.CoverId;
    });
    return NavigationSystem != nullptr;
}
bool AM2SceneService::SetCoverAvailable(const FGuid& CoverId, const bool bAvailable)
{
    AM2SceneCover* Cover = FindCoverById(CoverId);
    if (!Cover)
    {
        return false;
    }
    Cover->SetCoverAvailable(bAvailable);
    for (FM2CoverSnapshot& Snapshot : Composition.Covers)
    {
        if (Snapshot.Id == CoverId)
        {
            Snapshot.bAvailable = Cover->IsCoverAvailable();
            break;
        }
    }
    return true;
}

AM2SceneWire* AM2SceneService::PlaceWire(const FVector& Location)
{
    return PlaceWire(Location, FVector(25.f, 400.f, 100.f), FRotator::ZeroRotator, FGuid());
}

AM2SceneWire* AM2SceneService::PlaceWire(const FVector& Location, const FVector& InExtent,
    const FRotator& InRotation, const FGuid& InStableId)
{
    UWorld* World = GetWorld();
    if (!World || !FMath::IsFinite(Location.X) || !FMath::IsFinite(Location.Y) || !FMath::IsFinite(Location.Z))
    {
        return nullptr;
    }

    const FGuid WireId = InStableId.IsValid() ? InStableId : FGuid::NewGuid();
    if (AM2SceneWire* Existing = FindWireById(WireId))
    {
        Existing->SetWireAvailable(true);
        RefreshScene();
        return Existing;
    }

    const FTransform Transform(InRotation, Location);
    AM2SceneWire* Wire = World->SpawnActorDeferred<AM2SceneWire>(
        AM2SceneWire::StaticClass(), Transform, this, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Wire)
    {
        return nullptr;
    }

    Wire->SetStableId(WireId);
    Wire->SetSceneLabel(FString::Printf(TEXT("M2 Wire %s"), *WireId.ToString(EGuidFormats::Short)));
    Wire->FinishSpawning(Transform);
    Wire->SetWireExtent(InExtent);
    Wire->SetWireAvailable(true);
    RefreshScene();
    return Wire;
}

bool AM2SceneService::SetWireAvailable(const FGuid& WireId, const bool bAvailable)
{
    AM2SceneWire* Wire = FindWireById(WireId);
    if (!Wire)
    {
        return false;
    }

    Wire->SetWireAvailable(bAvailable);
    for (FM2WireSnapshot& Snapshot : Composition.Wires)
    {
        if (Snapshot.Id == WireId)
        {
            Snapshot.bAvailable = Wire->IsWireAvailable();
            break;
        }
    }
    return true;
}

bool AM2SceneService::RemoveWire(const FGuid& WireId, const bool bDestroyActor)
{
    AM2SceneWire* Wire = FindWireById(WireId);
    if (!Wire)
    {
        return false;
    }

    Wire->SetWireAvailable(false);
    if (bDestroyActor)
    {
        Wire->Destroy();
        RefreshScene();
    }
    else
    {
        for (FM2WireSnapshot& Snapshot : Composition.Wires)
        {
            if (Snapshot.Id == WireId)
            {
                Snapshot.bAvailable = false;
                break;
            }
        }
    }
    return true;
}

bool AM2SceneService::ValidateScene(FM2SceneValidationResult& OutResult)
{
    OutResult = FM2SceneValidationResult();

    if (UNavigationSystemV1* NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld()))
    {
        // RuntimeGeneration=Dynamic still needs a synchronous build in unattended packaged smoke,
        // where no navigation invokers advance before the first scenario query.
        NavigationSystem->Build();
    }

    FString Diagnostic;
    OutResult.bCompositionComplete = IsSceneComplete(Diagnostic);
    if (!OutResult.bCompositionComplete)
    {
        OutResult.Failures.Add(Diagnostic);
        return false;
    }

    AM2SceneSpawnPoint* VanguardSpawn = FindSpawnPointByTeam(EM2SceneTeam::Vanguard);
    AM2SceneSpawnPoint* OppositionSpawn = FindSpawnPointByTeam(EM2SceneTeam::Opposition);
    AM2SceneTarget* VanguardTarget = FindTargetByTeam(EM2SceneTeam::Vanguard);
    AM2SceneTarget* OppositionTarget = FindTargetByTeam(EM2SceneTeam::Opposition);
    if (!VanguardSpawn || !OppositionSpawn || !VanguardTarget || !OppositionTarget)
    {
        OutResult.Failures.Add(TEXT("team spawns or targets could not be resolved"));
        return false;
    }

    if (QueryTargetReachability(VanguardTarget->GetStableId(), VanguardSpawn->GetActorLocation(), Diagnostic))
    {
        OutResult.bVanguardTargetReachable = true;
    }
    else
    {
        OutResult.Failures.Add(FString::Printf(TEXT("vanguard target unreachable: %s"), *Diagnostic));
    }

    if (QueryTargetReachability(OppositionTarget->GetStableId(), OppositionSpawn->GetActorLocation(), Diagnostic))
    {
        OutResult.bOppositionTargetReachable = true;
    }
    else
    {
        OutResult.Failures.Add(FString::Printf(TEXT("opposition target unreachable: %s"), *Diagnostic));
    }

    for (const TObjectPtr<AM2SceneRoute>& Route : Routes)
    {
        if (!IsValid(Route) || !Route->IsAlternateRoute())
        {
            continue;
        }
        if (QueryRouteReachability(Route->GetStableId(), VanguardTarget->GetStableId(),
            VanguardSpawn->GetActorLocation(), Diagnostic))
        {
            OutResult.bAlternateRouteReachable = true;
            break;
        }
    }
    if (!OutResult.bAlternateRouteReachable)
    {
        OutResult.Failures.Add(FString::Printf(TEXT("alternate route unreachable: %s"), *Diagnostic));
    }

    FGuid ValidationCoverId;
    FGuid::Parse(ValidationCoverGuid, ValidationCoverId);
    if (!ValidationCoverId.IsValid())
    {
        OutResult.Failures.Add(TEXT("validation cover GUID is invalid"));
        return false;
    }

    FM2SceneLineOfSightResult BeforeLos;
    if (QueryLineOfSight(ValidationLosStart, ValidationLosEnd, BeforeLos) && BeforeLos.bBlocked &&
        BeforeLos.BlockingSceneId == ValidationCoverId)
    {
        OutResult.bDirectLineOfSightBlocked = true;
    }
    else
    {
        OutResult.Failures.Add(FString::Printf(TEXT("validation LOS was not blocked by cover %s; blocker=%s"),
            *ValidationCoverId.ToString(), *BeforeLos.BlockingActorName));
    }

    const TArray<FM2CoverCandidateSnapshot> BeforeCandidates = QueryCurrentCoverCandidates(
        ValidationLosStart, ValidationLosEnd);
    OutResult.bValidationCoverCandidatePresent = BeforeCandidates.ContainsByPredicate(
        [&ValidationCoverId](const FM2CoverCandidateSnapshot& Candidate)
        {
            return Candidate.Id == ValidationCoverId;
        });
    if (!OutResult.bValidationCoverCandidatePresent)
    {
        OutResult.Failures.Add(TEXT("validation cover is not an active current cover candidate"));
    }

    if (!SetCoverAvailable(ValidationCoverId, false))
    {
        OutResult.Failures.Add(TEXT("validation cover could not be removed"));
        return false;
    }

    FM2SceneLineOfSightResult AfterLos;
    OutResult.bLineOfSightUnblockedAfterCoverRemoved =
        QueryLineOfSight(ValidationLosStart, ValidationLosEnd, AfterLos) && !AfterLos.bBlocked;

    const TArray<FM2CoverCandidateSnapshot> AfterCandidates = QueryCurrentCoverCandidates(
        ValidationLosStart, ValidationLosEnd);
    OutResult.bValidationCoverCandidateRemoved = !AfterCandidates.ContainsByPredicate(
        [&ValidationCoverId](const FM2CoverCandidateSnapshot& Candidate)
        {
            return Candidate.Id == ValidationCoverId;
        });

    SetCoverAvailable(ValidationCoverId, true);

    if (!OutResult.bLineOfSightUnblockedAfterCoverRemoved)
    {
        OutResult.Failures.Add(TEXT("LOS stayed blocked after the validation cover was removed"));
    }
    if (!OutResult.bValidationCoverCandidateRemoved)
    {
        OutResult.Failures.Add(TEXT("validation cover remained in the active candidate query after removal"));
    }

    return OutResult.Succeeded();
}

void AM2SceneService::SetDebugDrawingEnabled(const bool bEnabled)
{
    bDebugDrawingEnabled = bEnabled;
    for (const TObjectPtr<AM2SceneDebugMarker>& Marker : DebugMarkers)
    {
        if (IsValid(Marker))
        {
            Marker->SetActorHiddenInGame(!bDebugDrawingEnabled);
        }
    }
    SetActorTickEnabled(bDebugDrawingEnabled);
    if (bDebugDrawingEnabled)
    {
        DrawDebugScene();
    }
}

void AM2SceneService::ToggleDebugDrawing()
{
    SetDebugDrawingEnabled(!bDebugDrawingEnabled);
}

void AM2SceneService::SetValidationCoverId(const FGuid& InCoverId)
{
    ValidationCoverGuid = InCoverId.ToString(EGuidFormats::DigitsWithHyphens);
}

void AM2SceneService::SetValidationLineOfSight(const FVector& InStart, const FVector& InEnd)
{
    ValidationLosStart = InStart;
    ValidationLosEnd = InEnd;
}

FGuid AM2SceneService::ResolveSceneId(const AActor* Actor) const
{
    if (const AM2SceneIdentityActor* IdentityActor = Cast<AM2SceneIdentityActor>(Actor))
    {
        return IdentityActor->GetStableId();
    }
    return FGuid();
}

AM2SceneTarget* AM2SceneService::FindTargetById(const FGuid& TargetId) const
{
    for (const TObjectPtr<AM2SceneTarget>& Target : Targets)
    {
        if (IsValid(Target) && Target->GetStableId() == TargetId)
        {
            return Target;
        }
    }
    return nullptr;
}

AM2SceneCover* AM2SceneService::FindCoverById(const FGuid& CoverId) const
{
    for (const TObjectPtr<AM2SceneCover>& Cover : Covers)
    {
        if (IsValid(Cover) && Cover->GetStableId() == CoverId)
        {
            return Cover;
        }
    }
    return nullptr;
}

AM2SceneRoute* AM2SceneService::FindRouteById(const FGuid& RouteId) const
{
    for (const TObjectPtr<AM2SceneRoute>& Route : Routes)
    {
        if (IsValid(Route) && Route->GetStableId() == RouteId)
        {
            return Route;
        }
    }
    return nullptr;
}

AM2SceneMine* AM2SceneService::PlaceMine(const FVector& Location, const EM2MineKind Kind,
    const EUnitTeam OwnerTeam, const float TriggerRadius, const FGuid& InStableId)
{
    UWorld* World = GetWorld();
    if (!World || !FMath::IsFinite(Location.X) || !FMath::IsFinite(Location.Y) ||
        !FMath::IsFinite(Location.Z) || !FMath::IsFinite(TriggerRadius) || TriggerRadius <= 0.f)
    {
        return nullptr;
    }

    const FGuid MineId = InStableId.IsValid() ? InStableId : FGuid::NewGuid();
    if (AM2SceneMine* Existing = FindMineById(MineId))
    {
        Existing->SetMineKind(Kind);
        Existing->SetOwnerTeam(OwnerTeam);
        Existing->SetTriggerRadius(TriggerRadius);
        Existing->SetConsumed(false);
        RefreshScene();
        return Existing;
    }

    const FTransform Transform(FRotator::ZeroRotator, Location);
    AM2SceneMine* Mine = World->SpawnActorDeferred<AM2SceneMine>(
        AM2SceneMine::StaticClass(), Transform, this, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Mine)
    {
        return nullptr;
    }
    Mine->SetStableId(MineId);
    Mine->SetSceneLabel(FString::Printf(TEXT("M2 %s Mine %s"),
        Kind == EM2MineKind::AntiPersonnel ? TEXT("AP") : TEXT("AT"),
        *MineId.ToString(EGuidFormats::Short)));
    Mine->SetMineKind(Kind);
    Mine->SetOwnerTeam(OwnerTeam);
    Mine->SetTriggerRadius(TriggerRadius);
    Mine->FinishSpawning(Transform);
    Mine->SetConsumed(false);
    RefreshScene();
    return Mine;
}

bool AM2SceneService::SetMineConsumed(const FGuid& MineId, const bool bConsumed)
{
    AM2SceneMine* Mine = FindMineById(MineId);
    if (!Mine)
    {
        return false;
    }
    Mine->SetConsumed(bConsumed);
    for (FM2MineSnapshot& Snapshot : Composition.Mines)
    {
        if (Snapshot.Id == MineId)
        {
            Snapshot.bConsumed = Mine->IsConsumed();
            break;
        }
    }
    return true;
}

bool AM2SceneService::RemoveMine(const FGuid& MineId, const bool bDestroyActor)
{
    AM2SceneMine* Mine = FindMineById(MineId);
    if (!Mine)
    {
        return false;
    }
    if (bDestroyActor)
    {
        Mine->Destroy();
        RefreshScene();
    }
    else
    {
        Mine->SetConsumed(true);
        for (FM2MineSnapshot& Snapshot : Composition.Mines)
        {
            if (Snapshot.Id == MineId)
            {
                Snapshot.bConsumed = true;
                break;
            }
        }
    }
    return true;
}

AM2SceneMine* AM2SceneService::FindMineById(const FGuid& MineId) const
{
    for (const TObjectPtr<AM2SceneMine>& Mine : Mines)
    {
        if (IsValid(Mine) && Mine->GetStableId() == MineId)
        {
            return Mine;
        }
    }
    return nullptr;
}

AM2SceneWire* AM2SceneService::FindWireById(const FGuid& WireId) const
{
    for (const TObjectPtr<AM2SceneWire>& Wire : Wires)
    {
        if (IsValid(Wire) && Wire->GetStableId() == WireId)
        {
            return Wire;
        }
    }
    return nullptr;
}

AM2SceneSpawnPoint* AM2SceneService::FindSpawnPointByTeam(const EM2SceneTeam Team) const
{
    for (const TObjectPtr<AM2SceneSpawnPoint>& Spawn : SpawnPoints)
    {
        if (IsValid(Spawn) && Spawn->GetTeam() == Team)
        {
            return Spawn;
        }
    }
    return nullptr;
}

AM2SceneTarget* AM2SceneService::FindTargetByTeam(const EM2SceneTeam Team) const
{
    for (const TObjectPtr<AM2SceneTarget>& Target : Targets)
    {
        if (IsValid(Target) && Target->GetTeam() == Team)
        {
            return Target;
        }
    }
    return nullptr;
}

FGuid AM2SceneService::FindBlockingSceneId(const AActor* HitActor) const
{
    if (const AM2SceneIdentityActor* IdentityActor = Cast<AM2SceneIdentityActor>(HitActor))
    {
        return IdentityActor->GetStableId();
    }
    return FGuid();
}

void AM2SceneService::DrawDebugScene() const
{
    UWorld* World = GetWorld();
    if (!World)
    {
        return;
    }

    for (const TObjectPtr<AM2SceneSpawnPoint>& Spawn : SpawnPoints)
    {
        if (!IsValid(Spawn))
        {
            continue;
        }
        const FColor Color = Spawn->GetTeam() == EM2SceneTeam::Vanguard ? FColor::Blue : FColor::Red;
        DrawDebugPoint(World, Spawn->GetActorLocation() + FVector(0.f, 0.f, 20.f), 24.f, Color, false, 0.f);
        DrawDebugString(World, Spawn->GetActorLocation() + FVector(0.f, 0.f, 150.f),
            FString::Printf(TEXT("SPAWN %s"), *Spawn->GetSceneLabel()), nullptr, Color, 0.f, true);
    }

    for (const TObjectPtr<AM2SceneTarget>& Target : Targets)
    {
        if (!IsValid(Target))
        {
            continue;
        }
        const FColor Color = Target->GetTeam() == EM2SceneTeam::Vanguard ? FColor(40, 170, 255) : FColor(255, 80, 40);
        DrawDebugPoint(World, Target->GetActorLocation() + FVector(0.f, 0.f, 20.f), 28.f, Color, false, 0.f);
        DrawDebugString(World, Target->GetActorLocation() + FVector(0.f, 0.f, 170.f),
            FString::Printf(TEXT("TARGET %s"), *Target->GetSceneLabel()), nullptr, Color, 0.f, true);
    }

    for (const TObjectPtr<AM2SceneBlocker>& Blocker : Blockers)
    {
        if (IsValid(Blocker))
        {
            DrawDebugBox(World, Blocker->GetActorLocation(), Blocker->GetBlockingExtent(),
                FQuat::Identity, FColor(80, 80, 80), false, 0.f, 0, 2.f);
        }
    }

    for (const TObjectPtr<AM2SceneCover>& Cover : Covers)
    {
        if (!IsValid(Cover))
        {
            continue;
        }
        const FColor Color = Cover->IsCoverAvailable() ? FColor::Orange : FColor(140, 30, 30);
        DrawDebugPoint(World, Cover->GetCoverLocation(), 18.f, Color, false, 0.f);
        DrawDebugString(World, Cover->GetCoverLocation() + FVector(0.f, 0.f, 100.f),
            FString::Printf(TEXT("COVER %s"), *Cover->GetSceneLabel()), nullptr, Color, 0.f, true);
    }

    for (const TObjectPtr<AM2SceneRoute>& Route : Routes)
    {
        if (!IsValid(Route))
        {
            continue;
        }
        const TArray<FVector> Points = Route->GetRoutePoints();
        const FColor Color = Route->IsAlternateRoute() ? FColor::Green : FColor(50, 180, 255);
        for (int32 PointIndex = 0; PointIndex < Points.Num(); ++PointIndex)
        {
            DrawDebugPoint(World, Points[PointIndex], 14.f, Color, false, 0.f);
            if (PointIndex > 0)
            {
                DrawDebugLine(World, Points[PointIndex - 1], Points[PointIndex], Color, false, 0.f, 0, 4.f);
            }
        }
        if (!Points.IsEmpty())
        {
            DrawDebugString(World, Points[0] + FVector(0.f, 0.f, 60.f),
                FString::Printf(TEXT("ROUTE %s%s"), *Route->GetSceneLabel(),
                    Route->IsAlternateRoute() ? TEXT(" (ALTERNATE)") : TEXT("")), nullptr, Color, 0.f, true);
        }
    }

    for (const TObjectPtr<AM2SceneWire>& Wire : Wires)
    {
        if (!IsValid(Wire))
        {
            continue;
        }
        const FColor Color = Wire->IsWireAvailable() ? FColor(210, 205, 200) : FColor(80, 80, 80);
        DrawDebugBox(World, Wire->GetActorLocation(), Wire->GetActorQuat().RotateVector(Wire->GetWireExtent()),
            Wire->GetActorQuat(), Color, false, 0.f, 0, 2.f);
        DrawDebugString(World, Wire->GetActorLocation() + FVector(0.f, 0.f, 130.f),
            FString::Printf(TEXT("WIRE %s cost=%.1fx"), *Wire->GetSceneLabel(), Wire->GetTraversalCostMultiplier()),
            nullptr, Color, 0.f, true);
    }

    if (!ValidationLosStart.IsZero() && !ValidationLosEnd.IsZero())
    {
        FM2SceneLineOfSightResult Result;
        QueryLineOfSight(ValidationLosStart, ValidationLosEnd, Result);
        DrawDebugLine(World, ValidationLosStart, ValidationLosEnd,
            Result.bBlocked ? FColor::Red : FColor::Green, false, 0.f, 0, 5.f);
    }
}
