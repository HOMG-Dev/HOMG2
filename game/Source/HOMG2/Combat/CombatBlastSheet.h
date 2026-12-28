#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "CombatBlastSheet.generated.h"

class UMaterialInstanceDynamic;
class UTexture2D;

/** Visuals for the standalone actor. The battle still chooses its real payload. */
UENUM(BlueprintType)
enum class ECombatExplosionStyle : uint8
{
    Standard,
    Vehicle,
    HeavyArtillery,
    AirBomb,
    SmokeScreen,
    SmokePuffs
};

/** One baked take, including the original non-uniform frame clock. */
UCLASS()
class HOMG2_API UCombatBlastSheet final : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="Atlas")
    TObjectPtr<UTexture2D> ColorAtlas;
    UPROPERTY(EditAnywhere, Category="Atlas")
    TObjectPtr<UTexture2D> LightAtlas;
    UPROPERTY(EditAnywhere, Category="Atlas")
    TObjectPtr<UTexture2D> MotionAtlas;
    UPROPERTY(EditAnywhere, Category="Atlas")
    TObjectPtr<UTexture2D> GroundAtlas;
    UPROPERTY(EditAnywhere, Category="Atlas")
    int32 Columns=0;
    UPROPERTY(EditAnywhere, Category="Atlas")
    int32 Rows=0;
    UPROPERTY(EditAnywhere, Category="Atlas")
    float AspectRatio=1.f;
    UPROPERTY(EditAnywhere, Category="Atlas")
    FVector2D OriginUV=FVector2D(.5,.9);
    UPROPERTY(EditAnywhere, Category="Atlas")
    float FlowScale=.03f;
    UPROPERTY(EditAnywhere, Category="Atlas")
    FVector2D DepthRange=FVector2D::ZeroVector;
    UPROPERTY(EditAnywhere, Category="Playback")
    float Duration=0.f;
    UPROPERTY(EditAnywhere, Category="Playback")
    TArray<float> FrameTimes;
    /** Three source rates followed by the two transition times, in seconds. */
    UPROPERTY(EditAnywhere, Category="Playback")
    TArray<float> SpeedCurve;
    UPROPERTY(EditAnywhere, Category="Playback")
    float ContentWidth=0.f;
    UPROPERTY(EditAnywhere, Category="Playback")
    float ColumnSpan=0.f;
    UPROPERTY(EditAnywhere, Category="Playback")
    FLinearColor SmokeTint=FLinearColor::White;
    // Standard combat takes only. The camera can forecast visibility without a GPU readback.
    static constexpr int32 MaskSide=24;
    UPROPERTY(EditAnywhere, Category="Playback")
    TArray<uint8> DirectorOpacity;

    bool IsReady() const;
    void Bind(UMaterialInstanceDynamic& Material) const;
    float FrameAt(float Progress) const;
    float OpacityAt(float Progress,float U,float V) const;
};

/** Smooth approximation of one drawn puff for spectator visibility. Distances are in metres. */
struct FCombatBlastPuff
{
    FVector3f Centre;
    float Radius,Extinction;
    bool bDust;
};

/** Absolute time allows pooled effects to resume at the correct frame after a camera cut. */
struct FCombatBurstTiming
{
    float Duration=0.f;
    float Tail=.8f;
    float Span=0.f;
    float Size=1.f;
    float Reach=0.f;
    float Dome=0.f;
    float Hold=1.f;
    float SmokeSpan=0.f;
    float SmokeLife=0.f;
    float Life=0.f;
    float Normalization=1.f;
    FVector3f Rate=FVector3f::OneVector;
    FVector2f Transition=FVector2f::ZeroVector;
    bool bHeavy=false;
    static FCombatBurstTiming For(const UCombatBlastSheet& Take,ECombatExplosionStyle Style,bool Rocket);
    float Progress(float Age) const;
};
