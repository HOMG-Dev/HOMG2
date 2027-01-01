#pragma once
#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "CombatRifleAnimation.generated.h"

class UAnimSequence;

struct FRiflePose
{
    UAnimSequence* Idle = nullptr;
    UAnimSequence* Stride = nullptr;
    UAnimSequence* PreviousStride = nullptr;
    UAnimSequence* Action = nullptr;
    UAnimSequence* Recoil = nullptr;
    UAnimSequence* Impact = nullptr;
    float Crouch = 0, IdleTime = 0, StrideTime = 0, SpeedAlpha = 0;
    float PreviousTime=0, StrideBlend=1, Dressing=0, DeltaSeconds=0;
    FTransform MeshToWorld=FTransform::Identity;
    FTransform RifleInHand=FTransform::Identity;
    float ActionTime = 0, ActionAlpha = 0, FireTime = 0, HitTime = 0;
    FVector HelpTarget=FVector::ZeroVector;
    float Reach=0, Treatment=0, Recovery=0;
    float Toss=0, LaunchPitch=0;
    float Prone=0, Fold=0, Lift=0, Lean=0, Side=0, Brace=0, Flinch=0;
    float Crawl=0, CrawlCycle=0, Roll=0, Slope=0, Pitch=0;
    FVector CrawlDirection=FVector::RightVector;
    bool bDiving=false;
    TArray<FTransform> FallenPose;
};

/** Thread-safe evaluation of the template's in-place and additive mannequin clips. */
UCLASS(Transient)
class HOMG2_API UCombatRifleAnimation final : public UAnimInstance
{
    GENERATED_BODY()
public:
    FRiflePose Frame;
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
    virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* InProxy) override;
};
