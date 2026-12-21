#pragma once

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "Combat/CombatOrdnance.h"
#include "CombatBlastVolume.generated.h"

class UTextureRenderTargetVolume;
struct FImpactEnvironment;
class UInstancedStaticMeshComponent;
class UDecalComponent;

struct FImpactSpark
{
    FVector Start,Velocity;
    float Delay,Life,Width,Shutter,Drag;
    float EndTime;
};

struct FImpactChip
{
    FVector P, V, Axis, Size;
    FQuat Rotation;
    float Spin;
    int32 Bounces=0;
    bool Resting=false;
};

/** Persistent GPU fields for a single impact, kept in world space across camera changes. */
UCLASS()
class UCombatBlastVolume final : public UStaticMeshComponent
{
    GENERATED_BODY()
public:
    UCombatBlastVolume();
    // Sparks, flame emission and amber light cool together. The initial white
    // flash and the gas simulation keep their original clock.
    static constexpr float HotPhaseDurationScale=1.5f;
    bool Matches(const FCombatBlast& B) const;
    bool IsFree() const { return Born<0.f; }
    void Prime(UMaterialInterface* Material,UStaticMesh* Shell,UTextureRenderTargetVolume* Eddies);
    void ActivateBlast(const FCombatBlast& B,FVector Wind);
    void Simulate(float Age);
    void ReleaseBlast();

private:
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> Air;
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> Medium;
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> FlowLight;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> Display;
    UPROPERTY(Transient)
    TObjectPtr<UInstancedStaticMeshComponent> Grit;
    UPROPERTY(Transient)
    TObjectPtr<UDecalComponent> Residue;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> Stain;
    UPROPERTY()
    TObjectPtr<UStaticMesh> ChipModel;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> ChipSurface;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> DirtSurface;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> PavingSurface;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> ResidueMaterial;
    UPROPERTY()
    TObjectPtr<UStaticMesh> SparkModel;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> SparkSurface;
    UPROPERTY(Transient)
    TObjectPtr<UInstancedStaticMeshComponent> Sparks;
    TArray<FImpactSpark> Embers;
    void PrimeSparks();
    void Ignite(const FCombatBlast& Blast);
    void UpdateSparks(float Age);
    TArray<FImpactChip> Chips;
    float GritTime=0.f;
    void Scatter(const FCombatBlast& Blast);
    void UpdateChips(float Age);

    TSharedPtr<FImpactEnvironment> Scene;
    FVector Origin=FVector::ZeroVector;
    float Born=-1.f;
    float Lifetime=0.f;
    float Integrated=0.f;
#if WITH_EDITOR
    int32 ProbeStep=0;
#endif
    FIntVector Grid=FIntVector::ZeroValue;
};
