#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Framework/UnitSnapshot.h"
#include "Framework/Simulation/UnitFragments.h"
#include "M2UnitMarker.generated.h"

class UMaterialInstanceDynamic;
class USceneComponent;
class UStaticMeshComponent;
class UTextRenderComponent;
class UUnitModel;
class UM2FixedStepSimulation;

// Local presentation for an M2 member. It reads the Mass-backed model by stable member GUID.
UCLASS()
class HOMG2_API AM2UnitMarker : public AActor
{
    GENERATED_BODY()

public:
    AM2UnitMarker();

    bool Initialize(UUnitModel* InModel, const FGuid& InMemberId, const FGuid& InBattalionId,
        EUnitTeam InTeam, const FText& InLabel);
    void BindFixedStepSimulation(UM2FixedStepSimulation* InSimulation);
    FGuid GetMemberId() const { return MemberId; }
    FGuid GetBattalionId() const { return BattalionId; }
    EUnitTeam GetTeam() const { return Team; }

    // Presentation-only controls. They never write simulation or Mass state.
    void SetPresentationEnabled(bool bEnabled);
    bool IsPresentationEnabled() const { return bPresentationEnabled; }
    void SetObserverAuthorizedVisible(bool bVisible);
    bool IsObserverAuthorizedVisible() const { return bObserverAuthorizedVisible; }
    void ShowFiringPulse(float DurationSeconds);
    bool IsFiringPulseActive() const { return FiringPulseRemaining > 0.f; }
    bool IsPresentationMoving() const { return bLastMoving; }
    bool IsPresentationIncapacitated() const;
    EUnitCondition GetPresentationCondition() const { return PresentationCondition; }
    FString GetPresentationStatusText() const { return PresentationStatusText; }
    FRotator GetPresentationMarkerRotation() const;
    bool IsPresentationIndicatorVisible() const;

protected:
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    void HandleModelChanged(FGuid ChangedMemberId);
    void Refresh();
    void RefreshPresentation(bool bIsMoving, const FString& BehaviorStatus);
    void RefreshStatusLabel();
    void UpdateLabelsFacingCamera();

    UPROPERTY(VisibleAnywhere, Category = "M2|Unit")
    TObjectPtr<USceneComponent> SceneRoot;

    UPROPERTY(VisibleAnywhere, Category = "M2|Unit")
    TObjectPtr<UStaticMeshComponent> MarkerMesh;

    UPROPERTY(VisibleAnywhere, Category = "M2|Unit")
    TObjectPtr<UStaticMeshComponent> ConditionRing;

    UPROPERTY(VisibleAnywhere, Category = "M2|Unit")
    TObjectPtr<UTextRenderComponent> UnitLabel;

    UPROPERTY(VisibleAnywhere, Category = "M2|Unit")
    TObjectPtr<UTextRenderComponent> StatusLabel;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> TeamMaterial;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> ConditionMaterial;

    TWeakObjectPtr<UUnitModel> Model;
    TWeakObjectPtr<UM2FixedStepSimulation> FixedStepSimulation;
    bool bSimulationWasRunning = false;
    bool bPresentationEnabled = true;
    bool bObserverAuthorizedVisible = true;
    bool bPresentationIncapacitated = false;
    bool bLastMoving = false;
    float FiringPulseRemaining = 0.f;
    FGuid MemberId;
    FGuid BattalionId;
    EUnitTeam Team = EUnitTeam::Neutral;
    EUnitCondition PresentationCondition = EUnitCondition::Healthy;
    FText Label;
    FString PresentationStatusText;
};
