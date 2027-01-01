#pragma once

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "Combat/CombatBlastSheet.h"
#include "Combat/CombatOrdnance.h"
#include "CombatBlastVolume.generated.h"

class UInstancedStaticMeshComponent;
class UPointLightComponent;
struct FCombatBurstParticles;

/** One pooled, world-anchored take and its independently timed emitters. */
UCLASS()
class UCombatBlastVolume final : public UStaticMeshComponent
{
    GENERATED_BODY()
public:
    UCombatBlastVolume();
    bool Matches(const FCombatBlast& B) const;
    bool IsFree() const {return !ActiveSheet;}
    void Prime(UMaterialInterface* Material,UStaticMesh* Box,UStaticMesh* Plane,
        UMaterialInterface* Clouds,UMaterialInterface* Chunks,UMaterialInterface* Embers);
    void ActivateBlast(const FCombatBlast& B,UCombatBlastSheet* Take,const FCombatBurstTiming& Timing,
        uint32 Seed,const FVector& Sun,const FVector& Wind);
    void Simulate(float Age,const FRotator& View);
    void ReleaseBlast();
    float GetPlateDuration() const {return Timing.Duration;}
    float GetLifetime() const {return Timing.Life;}
    // Spectator queries are read-only and use metres relative to the impact.
    void SampleSmoke(float Age,TArray<FCombatBlastPuff>& Out) const;
    float PlateOpacity(float Age,const FVector& From,const FVector& To) const;

private:
    void StartEmitters(uint32 Seed,const FVector& Wind);
    void DrawEmitters(float Age,const FRotator& View);
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> Display;
    UPROPERTY(Transient)
    TObjectPtr<UCombatBlastSheet> ActiveSheet;
    UPROPERTY(Transient)
    TObjectPtr<UInstancedStaticMeshComponent> Puffs;
    UPROPERTY(Transient)
    TObjectPtr<UInstancedStaticMeshComponent> Chunks;
    UPROPERTY(Transient)
    TObjectPtr<UInstancedStaticMeshComponent> Embers;
    UPROPERTY(Transient)
    TObjectPtr<UPointLightComponent> Glow;
    TSharedPtr<FCombatBurstParticles> Particles;
    FCombatBlast Hit;
    FCombatBurstTiming Timing;
    bool bWall=false;
};
