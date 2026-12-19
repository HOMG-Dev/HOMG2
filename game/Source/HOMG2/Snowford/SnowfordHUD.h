#pragma once
#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "SnowfordHUD.generated.h"

/** Shared spectator HUD for combat units, objectives and casualty state. */
UCLASS()
class HOMG2_API ASnowfordHUD : public AHUD
{
    GENERATED_BODY()
public:
    virtual void DrawHUD() override;
};
