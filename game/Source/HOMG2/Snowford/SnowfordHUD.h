#pragma once
#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "Snowford/SnowfordDeployment.h"
#include "SnowfordHUD.generated.h"

/** Shared spectator HUD for combat units, objectives and casualty state. */
UCLASS()
class HOMG2_API ASnowfordHUD : public AHUD
{
    GENERATED_BODY()
public:
    ASnowfordHUD();
    virtual void DrawHUD() override;
    FDeploymentTarget Pick(FVector2D Screen) const;
#if !UE_BUILD_SHIPPING
    FVector2D TestPoint(FDeploymentTarget Target) const;
#endif
private:
    UPROPERTY()
    TObjectPtr<class UTexture2D> DeploymentArt;
    TArray<FDeploymentRegion> Regions;
    TArray<int32> LastShownSelection;
    float SelectionChangedAt=-1.f;
    void DrawCommandPanel(float X,float Y,float Width,float Height,float Scale);
    void DrawResult(const class ACombatBattleSimulation& Battle,float Scale);
    void DrawDeployment(class ASnowfordController& PC,class ACombatBattleSimulation& Battle);
    struct FRocketSector
    {
        FVector Origin=FVector::ZeroVector;
        TArray<FVector> Rim;
        float Updated=-1.f;
    };
    TMap<int32,FRocketSector> RocketSectors;
    void DrawRocketReach(class ASnowfordController& PC,class ACombatBattleSimulation& Battle,float Scale);
    void DrawOrderLines(class ASnowfordController& PC,class ACombatBattleSimulation& Battle,TArray<FBox2D>& Reserved);
    void DrawOrderControls(class ASnowfordController& PC,class ACombatBattleSimulation& Battle);
};
