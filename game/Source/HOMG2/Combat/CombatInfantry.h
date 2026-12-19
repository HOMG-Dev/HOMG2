#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Combat/CombatTypes.h"

class USkeletalMeshComponent;
class UAnimSequence;
class USoundBase;
class USoundAttenuation;
class UAudioComponent;
class UPointLightComponent;
class UStaticMeshComponent;
class UPhysicsHandleComponent;
class UMaterialInterface;

#include "CombatInfantry.generated.h"

/** Shared infantry visuals, firing effects and casualty physics. */
UCLASS()
class HOMG2_API ACombatInfantry : public AActor
{
    GENERATED_BODY()
public:
    ACombatInfantry();
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<USkeletalMeshComponent> Body;
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<USkeletalMeshComponent> Gun;
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UPointLightComponent> Flash;
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UStaticMeshComponent> Streak;
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UStaticMeshComponent> Spark;
    void InitVisuals(int32 Team);
    void Discharge(FVector ImpactPoint,int32 Variant,int32 BurstLength);
    void StopReport();
    FVector Muzzle() const;
    void ConfigurePresentation(const TArray<USoundBase*>& InReports,
        UMaterialInterface* FlashMaterial,UMaterialInterface* TracerMaterial);
    void Present(FCombatFighter& Unit,float Time,float Delta);
    bool IsRagdoll() const { return bRagdoll; }
    FVector DragAnchor() const;
    bool IsHeld() const;
private:
    UPROPERTY()
    TObjectPtr<UPhysicsHandleComponent> DragHandle;
    bool bRagdoll=false;
    void StartRagdoll(const FCombatFighter& Unit);
    void StopRagdoll();
    void UpdateDrag(const FCombatFighter& Unit);
    UPROPERTY()
    TArray<TObjectPtr<UAnimSequence>> Clips;
    UPROPERTY()
    TArray<TObjectPtr<USoundBase>> Reports;
    UPROPERTY()
    TObjectPtr<USoundAttenuation> RifleSpatial;
    TWeakObjectPtr<UAudioComponent> ReportVoice;
    float LightTime=0;
    float Facing=0;
    void AddClip(const TCHAR* Relative);
};
