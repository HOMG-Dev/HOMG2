#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/CombatOrdnance.h"
#include "CombatEffectsComponent.generated.h"

class ACombatBattleSimulation;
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
    void Update(const ACombatBattleSimulation& Sim);
    void Report(ECombatPayload Kind,FVector Position,bool bImpact);
    void Reset();
private:
    UPROPERTY()
    TObjectPtr<UStaticMesh> Shell;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> CloudMaterial;
    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> Models;
    UPROPERTY()
    TArray<TObjectPtr<USoundBase>> Reports;
    UPROPERTY()
    TObjectPtr<USoundAttenuation> Spatial;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> Bodies;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> Volumes;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UPointLightComponent>> Flashes;
    TArray<TWeakObjectPtr<UAudioComponent>> Voices;
    UStaticMeshComponent* Acquire(TArray<TObjectPtr<UStaticMeshComponent>>& Pool,int32 Index);
    void Volume(int32 Index,FVector Center,FVector Size,float Age,float Density,bool bDust);
};
