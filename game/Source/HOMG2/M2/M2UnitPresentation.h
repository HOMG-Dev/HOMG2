#pragma once

#include "CoreMinimal.h"
#include "Framework/UnitSnapshot.h"
#include "GameFramework/Actor.h"
#include "M2PresentationCue.h"
#include "M2UnitPresentation.generated.h"

class AM2UnitMarker;
class UFieldMatchSession;
class UM2CombatSimulationSubsystem;
class UM2FixedStepSimulation;
class UM2LocalPerceptionSubsystem;
class UM2UnitStateResolverSubsystem;
class UUnitModel;
struct FM2CombatProjectileEvent;
struct FM2CombatDamageEvent;
struct FM2UnitStateDamageEvent;

// Per-round, presentation-only consumer of canonical D1/D2 events. It never writes
// Mass, intents, combat queues, or resolver ledgers.
UCLASS()
class HOMG2_API AM2UnitPresentation : public AActor
{
    GENERATED_BODY()

public:
    AM2UnitPresentation();

    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    bool Initialize(UUnitModel* InModel, UM2FixedStepSimulation* InSimulation,
        UM2CombatSimulationSubsystem* InCombat, UM2UnitStateResolverSubsystem* InResolver,
        UM2LocalPerceptionSubsystem* InPerception, UFieldMatchSession* InSession,
        const TArray<TObjectPtr<AM2UnitMarker>>& InMarkers);
    void Shutdown();

    // Production round transitions. Existing marker state remains visible after the
    // round freezes, while transient trajectories are cleared.
    void ActivateRound();
    void DeactivateRound();

    UFUNCTION(BlueprintCallable, Category = "M2|Presentation")
    void SetPresentationEnabled(bool bEnabled);

    UFUNCTION(BlueprintPure, Category = "M2|Presentation")
    bool IsPresentationEnabled() const { return bPresentationEnabled; }

    void SetFullMapDebugEnabled(bool bEnabled);
    bool IsFullMapDebugEnabled() const { return bFullMapDebugEnabled; }
    bool IsMemberVisibleToObserver(const FGuid& MemberId) const { return AuthorizedMemberIds.Contains(MemberId); }
    int32 GetObserverVisibleMemberCount() const { return AuthorizedMemberIds.Num(); }
    bool IsProjectileAuthorizedForObserver(const FM2CombatProjectileEvent& Event) const;

    // Public so deterministic tests and offline frame capture can advance the same
    // presentation path as Tick without introducing a render-only alternative.
    void AdvancePresentation(float DeltaSeconds);

    bool IsInitialized() const { return bInitialized; }
    bool IsRoundActive() const { return bRoundActive; }
    int32 GetBoundMarkerCount() const { return MarkersByMember.Num(); }
    int32 GetActiveCueCount() const { return ActiveCues.Num(); }
    int64 GetConsumedProjectileCount() const { return NextProjectileTotal; }
    int64 GetConsumedDamageCount() const { return NextDamageTotal; }
    int64 GetConsumedAppliedDamageCount() const { return NextAppliedTotal; }
    int64 GetSpawnedProjectileCueCount() const { return SpawnedProjectileCues; }
    int64 GetFilteredProjectileEventCount() const { return FilteredProjectileEvents; }
    int64 GetSpawnedDamageCueCount() const { return SpawnedDamageCues; }
    int64 GetSpawnedAppliedCueCount() const { return SpawnedAppliedCues; }
    int64 GetSkippedProjectileEventCount() const { return SkippedProjectileEvents; }
    int64 GetSkippedDamageEventCount() const { return SkippedDamageEvents; }
    int64 GetSkippedAppliedEventCount() const { return SkippedAppliedEvents; }
    int32 GetMaxActiveCues() const { return MaxActiveCues; }
    bool HasOnlyCollisionFreeCues() const;
    AM2UnitMarker* FindMarker(const FGuid& MemberId) const;

private:
    void ResetCursorsToCurrent();
    void ResetForNewRun();
    bool DetectRunGenerationChange();
    void ConsumeProjectileEvents();
    void ConsumeDamageEvents();
    void ConsumeAppliedDamageEvents();
    void HandleProjectileEvent(const FM2CombatProjectileEvent& Event);
    void HandleDamageEvent(const FM2CombatDamageEvent& Event);
    void HandleAppliedDamageEvent(const FM2UnitStateDamageEvent& Event);
    void SpawnCue(EM2PresentationCueKind Kind, const FGuid& EventId, const FVector& Start,
        const FVector& End, const FLinearColor& Color, const FString& Label,
        float DurationSeconds, float VisualScale = 1.f);
    void PruneCues();
    void ClearActiveCues();
    void RefreshMarkerPresentationMode();
    void RefreshObserverProjection();
    bool IsDamageTargetAuthorized(const FGuid& MemberId) const;
    FString GetConditionText(EUnitCondition Condition) const;

    UPROPERTY(EditDefaultsOnly, Category = "M2|Presentation")
    bool bPresentationEnabled = true;

    UPROPERTY(EditDefaultsOnly, Category = "M2|Presentation", meta = (ClampMin = "8"))
    int32 MaxActiveCues = 96;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AM2PresentationCue>> ActiveCues;

    TWeakObjectPtr<UUnitModel> Model;
    TWeakObjectPtr<UM2FixedStepSimulation> Simulation;
    TWeakObjectPtr<UM2CombatSimulationSubsystem> Combat;
    TWeakObjectPtr<UM2UnitStateResolverSubsystem> Resolver;
    TWeakObjectPtr<UM2LocalPerceptionSubsystem> Perception;
    TWeakObjectPtr<UFieldMatchSession> Session;
    TMap<FGuid, TWeakObjectPtr<AM2UnitMarker>> MarkersByMember;
    TSet<FGuid> AuthorizedMemberIds;
    TMap<FGuid, FVector> LastKnownEnemyLocations;
    TMap<FGuid, EUnitCondition> LastKnownEnemyConditions;

    int32 ObservedCombatRunGeneration = INDEX_NONE;
    int32 ObservedResolverRunGeneration = INDEX_NONE;
    int64 NextProjectileTotal = 0;
    int64 NextDamageTotal = 0;
    int64 NextAppliedTotal = 0;
    int64 SpawnedProjectileCues = 0;
    int64 FilteredProjectileEvents = 0;
    int64 SpawnedDamageCues = 0;
    int64 SpawnedAppliedCues = 0;
    int64 SkippedProjectileEvents = 0;
    int64 SkippedDamageEvents = 0;
    int64 SkippedAppliedEvents = 0;
    bool bInitialized = false;
    bool bRoundActive = false;
    bool bFullMapDebugEnabled = false;
};
