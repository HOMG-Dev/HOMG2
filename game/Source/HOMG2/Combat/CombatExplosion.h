#pragma once

#include "CoreMinimal.h"
#include "Combat/CombatOrdnance.h"
#include "Combat/CombatBlastSheet.h"
#include "GameFramework/Actor.h"
#include "TimerManager.h"
#include "CombatExplosion.generated.h"

class UCombatEffectsComponent;

UENUM(BlueprintType)
enum class ECombatExplosionSurface : uint8
{
    Soil,
    Pavement,
    SolidSurface,
    Air
};

/** The blast presentation in isolation. Its origin and up vector mark the contact point and normal. */
UCLASS(Blueprintable, BlueprintType)
class HOMG2_API ACombatExplosion : public AActor
{
    GENERATED_BODY()

public:
    ACombatExplosion();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void Tick(float DeltaSeconds) override;

    /** Starts at the beginning and clears any previous blast from this actor. */
    UFUNCTION(BlueprintCallable, Category="Explosion")
    void PlayExplosion();

    /** Clears the effect and cancels a pending automatic play. */
    UFUNCTION(BlueprintCallable, Category="Explosion")
    void StopExplosion();

    UFUNCTION(BlueprintPure, Category="Explosion")
    bool IsExplosionPlaying() const {return bPlaying;}

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Explosion")
    bool bAutoPlay=false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Explosion|Playback")
    bool bLoopPlayback=false;

    /** Change the launch, debris and smoke together once per play. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Explosion|Playback")
    bool bVaryPlayback=true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Explosion|Playback", meta=(ClampMin="0"))
    int32 VariationSeed=0;

    float GetPlaybackAge() const {return float(Age);}

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Explosion", meta=(ClampMin="0", Units="s", EditCondition="bAutoPlay"))
    float AutoPlayDelay=.6f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Explosion")
    bool bPlaySound=true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Explosion")
    bool bLargeBlast=true;

    /** Optional cinematic variations. Standard uses the RPG or grenade pair. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Explosion")
    ECombatExplosionStyle ExplosionStyle=ECombatExplosionStyle::Standard;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Explosion")
    ECombatExplosionSurface Surface=ECombatExplosionSurface::Soil;

    /** Wind in world space, in centimetres per second. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Explosion")
    FVector Wind=FVector(117.,-57.,0.);

private:
    void StartPlayback(double InitialAge);
    void DrawPlayback();

    UPROPERTY(VisibleAnywhere, Category="Explosion")
    TObjectPtr<UCombatEffectsComponent> Effects;

    FCombatBlast Blast;
    bool bPuffs=false;
    float PlaybackDuration=0.f;
    FVector BlastWind=FVector::ZeroVector;
    FTimerHandle AutoPlayTimer;
    double Age=0.;
    uint64 StartFrame=0;
    uint32 PlaybackNumber=0;
    bool bPlaying=false;
};
