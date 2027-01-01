#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/CombatBlastSheet.h"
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
    void UpdateScreen(const FCombatSmoke& Cloud,float Now,const FVector& Wind,bool bPuffs);
    void Report(ECombatPayload Kind,FVector Position,bool bImpact);
    void Bounce(FVector Position,float Speed,bool Hard);
    // Map surface colour is sampled in the shader, including on a cooked build.
    void SetGroundColour(UTexture2D* Map,float SpanCm);
    void SetBlastVariation(uint32 Variation) { BlastVariation=Variation; }
    void SetExplosionStyle(ECombatExplosionStyle Style);
    bool UsesBlastSheets() const { return BlastSheets.Num()==2; }
    float BlastDuration(const FCombatBlast& Blast) const;
    void Gunshot(const FCombatShot& Shot,FVector Muzzle,bool Heavy,bool BodyHit,const FHitResult& Block,
        const FCombatRouteProvider& Routes,const UCombatGroundComponent& Ground);
    void Reset();
    int32 GetVisiblePlumeCount() const;
    const UCombatBlastVolume* FindActiveBlast(const FCombatBlast& Blast) const;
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
    TObjectPtr<UStaticMesh> PuffPlane;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> PuffMaterial;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> ChunkMaterial;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> EmberMaterial;
    UPROPERTY()
    TObjectPtr<UStaticMesh> ImpactBox;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UCombatBlastVolume>> ImpactVolumes;
    // Shared turbulence for muzzle gas and tactical smoke only.
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> ImpactEddies;
    void PrepareBlastSheets();
    uint32 BurstSeed(const FCombatBlast& Blast) const;
    UCombatBlastSheet* SelectBlastSheet(const FCombatBlast& Blast) const;
    void PrepareScreens();
    void RenderScreen(int32 Index,const FCombatSmoke& Cloud,float Now,const FVector& Wind,bool bPuffs=false);
    ECombatExplosionStyle ExplosionStyle=ECombatExplosionStyle::Standard;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> SheetMaterial;
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInterface> ScreenMaterial;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UCombatBlastSheet>> BlastSheets;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UCombatBlastSheet>> ScreenSheets;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> Screens;
    // A live cloud can move to another slot when an older cloud expires.
    TSet<TPair<int32,float>> LoggedScreens;
    bool bScreensPrepared=false;
    FVector ScreenSun=FVector(.85,.21,.48);
    void RenderImpacts(TConstArrayView<FCombatBlast> Blasts,float Now,const FVector& Wind);
    UCombatBlastVolume* CreateImpactVolume();
    void LoadGunEffects();
    void PrimeGunEffects();
    void RenderGunEffects(const ACombatBattleSimulation& Sim,float Now);
    void ResetGunEffects();
    UPROPERTY()
    TObjectPtr<UTexture2D> GroundColour;
    float GroundSpan=0.f;
    uint32 BlastVariation=0;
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
    TArray<TWeakObjectPtr<UAudioComponent>> Voices;
    UStaticMeshComponent* Acquire(TArray<TObjectPtr<UStaticMeshComponent>>& Pool,int32 Index);
    void PlayReport(int32 Index,FVector Position,float Level,float Pitch=1.f);
    void RenderFlow(const ACombatBattleSimulation& Sim,float Now);
    void Volume(int32 Index,FVector Center,FVector Size,float Age,float Density,bool bDust);
};
