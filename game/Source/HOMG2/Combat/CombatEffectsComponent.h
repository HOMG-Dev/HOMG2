#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/CombatOrdnance.h"
#include "CombatEffectsComponent.generated.h"

class ACombatBattleSimulation;
class UCombatBlastVolume;
class UTextureRenderTargetVolume;
class UCombatGroundComponent;
class UTexture2D;
class UInstancedStaticMeshComponent;
class UDecalComponent;
struct FCombatFireState;
struct FCombatShot;
struct FCombatRouteProvider;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;
class UPointLightComponent;
class USoundBase;
class USoundAttenuation;

/** One small pool per encounter. Visuals are driven by the authoritative simulation clock. */
UCLASS()
class HOMG2_API UCombatEffectsComponent final : public UActorComponent
{
    GENERATED_BODY()
public:
    UCombatEffectsComponent();
    virtual void BeginPlay() override;
    void Update(const ACombatBattleSimulation& Sim);
    // Standalone playback shares the presentation with the battle simulation.
    void UpdateBlasts(TConstArrayView<FCombatBlast> Blasts,float Now,const FVector& Wind);
    void Report(ECombatPayload Kind,FVector Position,bool bImpact);
    void Bounce(FVector Position,float Speed,bool Hard);
    // Map surface colour is sampled in the shader, including on a cooked build.
    void SetGroundColour(UTexture2D* Map,float SpanCm);
    void SetBlastSmokeAppearance(float Width,float Rise,float Density)
    {
        BlastSmokeShape=FVector2f(FMath::Clamp(Width,.60f,1.f),FMath::Clamp(Rise,.55f,1.f));
        BlastSootDensity=FMath::Clamp(Density,.60f,1.80f);
    }
    static constexpr float PlumeDuration=4.f;
    void SetBlastVariation(uint32 Variation) { BlastVariation=Variation; }
    float BlastDuration(const FCombatBlast& Blast) const { return bUseHighCostBlast?Blast.Lifetime():PlumeDuration; }
    void Gunshot(const FCombatShot& Shot,FVector Muzzle,bool Heavy,bool BodyHit,const FHitResult& Block,
        const FCombatRouteProvider& Routes,const UCombatGroundComponent& Ground);
    void Reset();
    int32 GetVisiblePlumeCount() const;
    bool UsesParticleBlasts() const {return !bUseHighCostBlast;}
    const UCombatBlastVolume* ParticlePlume(const FCombatBlast& Blast) const;
    void CollapseDust(const FBox& Bounds,float Now) { StructuralDust.Emplace(Bounds,Now); }
private:
    static constexpr int32 MaxVisibleBlasts=16;
    TArray<TPair<FBox,float>> StructuralDust;
    UPROPERTY()
    TObjectPtr<UStaticMesh> Shell;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> CloudMaterial;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> FlowMaterial;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> RefractionMaterial;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> WaveShells;
    void RenderPressureFronts(TConstArrayView<FCombatBlast> Blasts,float Now);
    void RenderImpactLights(TConstArrayView<FCombatBlast> Blasts,float Now);
    UPROPERTY()
    TObjectPtr<UMaterialInterface> ImpactMaterial;
    UPROPERTY()
    TObjectPtr<UStaticMesh> ImpactBox;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UCombatBlastVolume>> ImpactVolumes;
    // Periodic detail is built once per encounter, shared by every blast.
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> ImpactEddies;
    void RenderImpacts(TConstArrayView<FCombatBlast> Blasts,float Now,const FVector& Wind);
    UCombatBlastVolume* CreateImpactVolume();
    void LoadGunEffects();
    void PrimeGunEffects();
    void RenderGunEffects(const ACombatBattleSimulation& Sim,float Now);
    void ResetGunEffects();
    UPROPERTY()
    TObjectPtr<UTexture2D> GroundColour;
    float GroundSpan=0.f;
    FVector2f BlastSmokeShape=FVector2f(1.f,.78f);
    float BlastSootDensity=1.36f;
    bool bUseHighCostBlast=false;
    uint32 BlastVariation=0;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> PlumeMaterial;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> PowderMaterial;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> FleckMaterial;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> GlintMaterial;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> StrikeMaterial;
    UPROPERTY()
    TObjectPtr<UStaticMesh> FleckMesh;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> Powder;
    UPROPERTY(Transient)
    TObjectPtr<UInstancedStaticMeshComponent> Glints;
    UPROPERTY(Transient)
    TObjectPtr<UInstancedStaticMeshComponent> Flecks;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UDecalComponent>> Strikes;
    TSharedPtr<FCombatFireState> GunFX;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> Plumes;
    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> Models;
    UPROPERTY()
    TArray<TObjectPtr<USoundBase>> Reports;
    UPROPERTY()
    TObjectPtr<USoundAttenuation> Spatial;
    UPROPERTY()
    TObjectPtr<USoundAttenuation> BlastSpatial;
    UPROPERTY()
    TObjectPtr<USoundAttenuation> ContactSpatial;
    uint32 ImpactSequence=0;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> Bodies;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> Volumes;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UPointLightComponent>> Flashes;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> ImpactFlashMask;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMaterialInstanceDynamic>> FlashMasks;
    TArray<TWeakObjectPtr<UAudioComponent>> Voices;
    UStaticMeshComponent* Acquire(TArray<TObjectPtr<UStaticMeshComponent>>& Pool,int32 Index);
    void PlayReport(int32 Index,FVector Position,float Level,float Pitch=1.f);
    void RenderFlow(const ACombatBattleSimulation& Sim,float Now);
    void Volume(int32 Index,FVector Center,FVector Size,float Age,float Density,bool bDust);
};
