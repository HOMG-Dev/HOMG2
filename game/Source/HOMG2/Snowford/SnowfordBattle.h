#pragma once
#include "Combat/CombatBattle.h"
#include "Snowford/SnowfordRoutes.h"
#include "SnowfordBattle.generated.h"

class UStaticMesh;
class UCombatGroundData;
class ACombatInfantry;
class FSnowfordLighting;

/** Snowford map adapter. It supplies collision routes and authored map props. */
UCLASS()
class HOMG2_API ASnowfordBattle : public ACombatBattleSimulation
{
    GENERATED_BODY()
public:
    ASnowfordBattle();
    virtual FCombatRouteProvider* CreateRouteProvider() override { return &Routes; }
    virtual ACombatInfantry* SpawnInfantry() override;
    void EnableRoomLighting(bool bEnable);
protected:
    virtual void SetupMap() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    TSharedPtr<FSnowfordLighting> RoomLighting;
    FSnowfordRoutes Routes;
    UPROPERTY()
    TObjectPtr<UCombatGroundData> GroundAtlas;
    UPROPERTY()
    TObjectPtr<UTexture2D> GroundColour;
    UPROPERTY()
    TObjectPtr<UCombatGroundData> FractureAtlas;
    UPROPERTY()
    TArray<TObjectPtr<UMaterialInterface>> Finishes;
    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> StreetProps;
};
