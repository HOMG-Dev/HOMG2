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
    void InitVisuals(int32 Team,bool bHeavy);
    void Discharge(FVector ImpactPoint,int32 Variant,int32 BurstLength);
    void StopReport();
    FVector Muzzle() const;
    FVector ReleasePoint(ECombatPayload Kind) const;
    void ConfigurePresentation(const TArray<USoundBase*>& InReports,
        UMaterialInterface* FlashMaterial,UMaterialInterface* TracerMaterial);
    void Present(const FCombatFighter& Unit,float Time,float Delta,float MotionAlpha);
    bool IsRagdoll() const { return bRagdoll; }
    FVector DragAnchor() const;
    bool IsHeld() const;
private:
    UPROPERTY()
    TObjectPtr<UPhysicsHandleComponent> DragHandle;
    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> LMG;
    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> Launcher;
    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> LoadedRocket;
    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> Pack;
    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> HandItem;
    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> GauzeRoll;
    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> Dressing;
    void UpdateDressing(float Progress,bool bWrapped);
    UPROPERTY()
    TObjectPtr<UStaticMesh> HandFrag;
    UPROPERTY()
    TObjectPtr<UStaticMesh> HandSmoke;
    UPROPERTY()
    TArray<TObjectPtr<USoundBase>> SupportReports;
    bool bHeavyWeapon=false;
    void SetEquipment(bool bHelping,bool bToss,bool bLaunch,bool bReleased,bool bSmoke);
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
    int32 Gait=INDEX_NONE;
    float PreviousPace=0, InitialPhase=0;
    void UpdateStride(struct FRiflePose& Frame,FVector Delta,float Dt);
    void AddClip(const TCHAR* Relative);
};
