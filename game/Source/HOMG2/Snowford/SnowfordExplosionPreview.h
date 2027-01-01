#pragma once

#include "CoreMinimal.h"
#include "Combat/CombatOrdnance.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "SnowfordExplosionPreview.generated.h"

class ACombatExplosion;

UCLASS()
class HOMG2_API ASnowfordExplosionPreviewController : public APlayerController
{
    GENERATED_BODY()

protected:
    virtual void BeginPlay() override;
    virtual void SetupInputComponent() override;
#if WITH_EDITOR
    virtual void Tick(float DeltaSeconds) override;
#endif

private:
    void ReplayExplosion();
    void SelectPreset(int32 Number);
    void FramePreset();
    FRotator OriginalView=FRotator::ZeroRotator;
    FVector OriginalLocation=FVector::ZeroVector;
    float OriginalFOV=27.2f;

    UPROPERTY(Transient)
    TObjectPtr<ACombatExplosion> Explosion;

#if WITH_EDITOR
    bool SaveCapturedAudio();
    TArray<FCombatBlast> ProfileBlasts;
    int32 ProfileFrame=INDEX_NONE;

    FString CaptureDirectory;
    int32 WarmupFrames=0;
    int32 CaptureFrame=0;
    int32 CaptureLength=120;
    int32 ImpactFrame=0;
    FVector OrbitCenter=FVector::ZeroVector;
    FVector OrbitStart=FVector::ZeroVector;
    float OrbitDegrees=0.f;
    bool bAudioOnly=false;
#endif
};

/** Used only by the standalone explosion preview map. */
UCLASS()
class HOMG2_API ASnowfordExplosionPreviewMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    ASnowfordExplosionPreviewMode();
};
