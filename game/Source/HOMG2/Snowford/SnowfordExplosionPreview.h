#pragma once

#include "CoreMinimal.h"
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

    UPROPERTY(Transient)
    TObjectPtr<ACombatExplosion> Explosion;

#if WITH_EDITOR
    bool SaveCapturedAudio();

    FString CaptureDirectory;
    int32 WarmupFrames=0;
    int32 CaptureFrame=0;
    int32 CaptureLength=420;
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
