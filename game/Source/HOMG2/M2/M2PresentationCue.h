#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "M2PresentationCue.generated.h"

class UMaterialInstanceDynamic;
class USceneComponent;
class UStaticMesh;
class UStaticMeshComponent;
class UTextRenderComponent;

UENUM()
enum class EM2PresentationCueKind : uint8
{
    MuzzleFlash,
    DirectTrace,
    AreaProjectile,
    Impact,
    DamageHit,
    Condition
};

// Short-lived, collision-free world cue. It only reads data copied into it by the
// presentation consumer and cannot reach the simulation subsystems.
UCLASS()
class HOMG2_API AM2PresentationCue : public AActor
{
    GENERATED_BODY()

public:
    AM2PresentationCue();

    virtual void Tick(float DeltaSeconds) override;

    void InitializeCue(const FGuid& InEventId, EM2PresentationCueKind InKind,
        const FVector& InStart, const FVector& InEnd, const FLinearColor& InColor,
        const FString& InLabel, float InDurationSeconds, float InVisualScale = 1.f);

    EM2PresentationCueKind GetCueKind() const { return CueKind; }
    FGuid GetEventId() const { return EventId; }
    float GetAgeSeconds() const { return AgeSeconds; }
    float GetDurationSeconds() const { return DurationSeconds; }
    bool IsExpired() const { return AgeSeconds >= DurationSeconds; }
    bool HasInteractionVolumesDisabled() const;
    FString GetLabelText() const;
    UStaticMeshComponent* GetEffectMesh() const { return EffectMesh; }
    UTextRenderComponent* GetCueLabel() const { return CueLabel; }

protected:
    UStaticMeshComponent* SetEffectMesh(UStaticMesh* Mesh);

private:
    void UpdateLabelFacing();

    UPROPERTY(VisibleAnywhere, Category = "M2|Presentation")
    TObjectPtr<USceneComponent> SceneRoot;

    UPROPERTY(VisibleAnywhere, Category = "M2|Presentation")
    TObjectPtr<UStaticMeshComponent> EffectMesh;

    UPROPERTY(VisibleAnywhere, Category = "M2|Presentation")
    TObjectPtr<UTextRenderComponent> CueLabel;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> EffectMaterial;

    UPROPERTY()
    TObjectPtr<UStaticMesh> SphereMesh;

    UPROPERTY()
    TObjectPtr<UStaticMesh> CylinderMesh;

    UPROPERTY()
    TObjectPtr<UStaticMesh> CubeMesh;

    EM2PresentationCueKind CueKind = EM2PresentationCueKind::MuzzleFlash;
    FGuid EventId;
    FVector StartLocation = FVector::ZeroVector;
    FVector EndLocation = FVector::ZeroVector;
    FString LabelText;
    float DurationSeconds = 0.25f;
    float VisualScale = 1.f;
    float AgeSeconds = 0.f;
};
