#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/CombatOrdnance.h"
#include "CombatEffectsComponent.generated.h"

class ACombatBattleSimulation;
class UCombatBlastVolume;
class UTextureRenderTargetVolume;
class UMaterialInterface;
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
    void Report(ECombatPayload Kind,FVector Position,bool bImpact);
    void Bounce(FVector Position,float Speed,bool Hard);
    void Reset();
    void CollapseDust(const FBox& Bounds,float Now) { StructuralDust.Emplace(Bounds,Now); }
private:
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
    void RenderPressureFronts(const ACombatBattleSimulation& Sim,float Now);
    UPROPERTY()
    TObjectPtr<UMaterialInterface> ImpactMaterial;
    UPROPERTY()
    TObjectPtr<UStaticMesh> ImpactBox;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UCombatBlastVolume>> ImpactVolumes;
    // Periodic detail is built once per encounter, shared by every blast.
    UPROPERTY(Transient)
    TObjectPtr<UTextureRenderTargetVolume> ImpactEddies;
    void RenderImpacts(const ACombatBattleSimulation& Sim,float Now);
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
    TArray<TWeakObjectPtr<UAudioComponent>> Voices;
    UStaticMeshComponent* Acquire(TArray<TObjectPtr<UStaticMeshComponent>>& Pool,int32 Index);
    void PlayReport(int32 Index,FVector Position,float Level,float Pitch=1.f);
    void RenderFlow(const ACombatBattleSimulation& Sim,float Now);
    void Volume(int32 Index,FVector Center,FVector Size,float Age,float Density,bool bDust);
};
