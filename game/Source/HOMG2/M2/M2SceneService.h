#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "M2/M2SceneTypes.h"
#include "M2SceneService.generated.h"

class AM2SceneBlocker;
class AM2SceneCover;
class AM2SceneDebugMarker;
class AM2SceneMine;
class AM2SceneRoute;
class AM2SceneSpawnPoint;
class AM2SceneTarget;
class AM2SceneWire;

UCLASS()
class HOMG2_API AM2SceneService : public AActor
{
    GENERATED_BODY()

public:
    AM2SceneService();

    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void RefreshScene();

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    FM2SceneCompositionSnapshot GetCompositionSnapshot() const { return Composition; }

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    bool IsSceneComplete(FString& OutDiagnostic) const;

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    bool QueryTargetReachability(const FGuid& TargetId, const FVector& StartLocation, FString& OutDiagnostic) const;

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    bool QueryRouteReachability(const FGuid& RouteId, const FGuid& TargetId, const FVector& StartLocation,
        FString& OutDiagnostic) const;

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    bool QueryLineOfSight(const FVector& From, const FVector& To, FM2SceneLineOfSightResult& OutResult,
        const AActor* IgnoreActor = nullptr) const;

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    TArray<FM2CoverCandidateSnapshot> QueryCurrentCoverCandidates(const FVector& ObserverLocation,
        const FVector& ThreatLocation, float MaxDistance = 3000.f) const;

    // Builds threat-opposite cover approach points, validates real LOS and a complete Recast path,
    // then returns stable-distance candidates plus explicit rejection diagnostics.
    bool QueryPotentialCoverCandidates(const FVector& ObserverLocation, const FVector& ThreatLocation,
        const TArray<FVector>& OccupiedLocations, float MaxDistance,
        TArray<FM2CoverApproachCandidateSnapshot>& OutCandidates,
        TArray<FM2CoverCandidateDiagnosticSnapshot>& OutDiagnostics) const;

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    bool SetCoverAvailable(const FGuid& CoverId, bool bAvailable);

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    AM2SceneWire* PlaceWire(const FVector& Location, const FVector& InExtent,
        const FRotator& InRotation, const FGuid& InStableId);

    AM2SceneWire* PlaceWire(const FVector& Location);

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    bool SetWireAvailable(const FGuid& WireId, bool bAvailable);

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    bool RemoveWire(const FGuid& WireId, bool bDestroyActor = true);

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    AM2SceneMine* PlaceMine(const FVector& Location, EM2MineKind Kind, EUnitTeam OwnerTeam,
        float TriggerRadius, const FGuid& InStableId);

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    bool SetMineConsumed(const FGuid& MineId, bool bConsumed);

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    bool RemoveMine(const FGuid& MineId, bool bDestroyActor = true);

    AM2SceneMine* FindMineById(const FGuid& MineId) const;

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    bool ValidateScene(FM2SceneValidationResult& OutResult);

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void SetDebugDrawingEnabled(bool bEnabled);

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    bool IsDebugDrawingEnabled() const { return bDebugDrawingEnabled; }

    UFUNCTION(BlueprintCallable, Category = "M2|Scene")
    void ToggleDebugDrawing();

    void SetValidationCoverId(const FGuid& InCoverId);
    void SetValidationLineOfSight(const FVector& InStart, const FVector& InEnd);

    const TArray<TObjectPtr<AM2SceneSpawnPoint>>& GetSpawnPoints() const { return SpawnPoints; }
    const TArray<TObjectPtr<AM2SceneTarget>>& GetTargets() const { return Targets; }
    const TArray<TObjectPtr<AM2SceneBlocker>>& GetBlockers() const { return Blockers; }
    const TArray<TObjectPtr<AM2SceneCover>>& GetCovers() const { return Covers; }
    const TArray<TObjectPtr<AM2SceneRoute>>& GetRoutes() const { return Routes; }
    const TArray<TObjectPtr<AM2SceneWire>>& GetWires() const { return Wires; }
    const TArray<TObjectPtr<AM2SceneMine>>& GetMines() const { return Mines; }

private:
    FGuid ResolveSceneId(const AActor* Actor) const;
    AM2SceneTarget* FindTargetById(const FGuid& TargetId) const;
    AM2SceneCover* FindCoverById(const FGuid& CoverId) const;
    AM2SceneRoute* FindRouteById(const FGuid& RouteId) const;
    AM2SceneWire* FindWireById(const FGuid& WireId) const;
    AM2SceneSpawnPoint* FindSpawnPointByTeam(EM2SceneTeam Team) const;
    AM2SceneTarget* FindTargetByTeam(EM2SceneTeam Team) const;
    FGuid FindBlockingSceneId(const AActor* HitActor) const;
    void DrawDebugScene() const;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene", meta = (AllowPrivateAccess = "true"))
    bool bDebugDrawingEnabled = false;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene", meta = (AllowPrivateAccess = "true"))
    FVector ValidationLosStart = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene", meta = (AllowPrivateAccess = "true"))
    FVector ValidationLosEnd = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene", meta = (AllowPrivateAccess = "true"))
    FString ValidationCoverGuid;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AM2SceneSpawnPoint>> SpawnPoints;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AM2SceneTarget>> Targets;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AM2SceneBlocker>> Blockers;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AM2SceneCover>> Covers;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AM2SceneRoute>> Routes;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AM2SceneWire>> Wires;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AM2SceneMine>> Mines;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AM2SceneDebugMarker>> DebugMarkers;

    UPROPERTY(Transient)
    FM2SceneCompositionSnapshot Composition;
};
