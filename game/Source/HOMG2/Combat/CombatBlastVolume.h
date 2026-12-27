#pragma once

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "Combat/CombatOrdnance.h"
#include "RenderCommandFence.h"
#include "CombatBlastVolume.generated.h"

class UTextureRenderTargetVolume;
struct FImpactEnvironment;
struct FImpactStep;
struct FImpactParticles;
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
    // Rapidly decaying, pressure-driven part of the launch (cm, 1/s).
    FVector Kick=FVector::ZeroVector;
    float Resistance=0.f;
    float Delay=0.f;
    float FirstContact=-1.f;
    FVector Contact,ContactNormal;
    int32 Bounces=0;
    bool Resting=false;
};

struct FImpactSpray
{
    FVector Kick, Coasting;
    float Width, Strength, Phase, Resistance, Delay;
    float Obstruction;
};

struct FSmokeBillow
{
    FVector3f Kick, Radial;
    float Delay, Radius, Lift, Roll, Phase, Density;
    bool bDust;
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
    void SampleBillows(float Age,TArray<FVector4f>& Out,FBox3f* Region=nullptr) const;
    float SootScale() const {return ActiveSoot;}
    bool IsFree() const { return Born<0.f; }
    void Prime(UMaterialInterface* Material,UStaticMesh* Shell,UTextureRenderTargetVolume* Eddies);
    void ActivateBlast(const FCombatBlast& B,FVector Wind,UTexture2D* GroundColour,float GroundSpan,
        FVector2f SmokeShape,float SootDensity,uint32 Variation,FIntVector ParticleGrid);
    void Simulate(float Age);
    void ReleaseBlast();
    FIntVector GetGridSize() const {return Grid;}

private:
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> Air;
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> Medium;
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> FlowLight;
    // Keep the source textures alive until the GPU has finished promoting a
    // distant plume to a denser grid after the camera zooms toward it.
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> RetiredAir;
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> RetiredMedium;
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> RetiredFlowLight;
    FRenderCommandFence GridResampleFence;
    bool bGridResamplePending=false;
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
    TArray<FImpactSpray> Sprays;
    void LaunchSprays(const FCombatBlast& Blast);
    void SampleSprays(FImpactStep& Step) const;
    TArray<FSmokeBillow> Billows;
    bool bParticleBlast=false;
    float ActiveSoot=1.f;
    void EmitBillows();
    void DrawParticles(float Age);
    float GritTime=0.f;
    void Scatter(const FCombatBlast& Blast);
    void UpdateChips(float Age);
    void UpdateGridForView(float DistanceCm);
    void ReleaseResampleSources();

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
