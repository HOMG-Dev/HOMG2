#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "CombatRules.generated.h"

UENUM(BlueprintType)
enum class ECombatRole : uint8 { Infantry, Heavy };

USTRUCT(BlueprintType)
struct FCombatWeaponSpec
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) int32 Magazine=24;
    UPROPERTY(EditAnywhere) int32 BurstMin=3;
    UPROPERTY(EditAnywhere) int32 BurstMax=5;
    UPROPERTY(EditAnywhere) int32 ShotTicks=9; // 120 Hz simulation clock
    UPROPERTY(EditAnywhere) float ReloadSeconds=2.35f;
    UPROPERTY(EditAnywhere) float SpreadScale=1.f;
    UPROPERTY(EditAnywhere) float SuppressionScale=1.f;
    UPROPERTY(EditAnywhere) double NearMissCm=330.;
    UPROPERTY(EditAnywhere) float PauseMin=1.65f;
    UPROPERTY(EditAnywhere) float PauseMax=3.48f;
};

USTRUCT(BlueprintType)
struct FCombatRoleSpec
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) FCombatWeaponSpec Weapon;
    UPROPERTY(EditAnywhere) double PaceScale=1.;
    UPROPERTY(EditAnywhere) int32 Frags=4;
    UPROPERTY(EditAnywhere) int32 Smokes=2;
    UPROPERTY(EditAnywhere) int32 Rockets=0;
};

USTRUCT(BlueprintType)
struct FCombatDecisionSpec
{
    GENERATED_BODY()
    // Number of 30 Hz movement updates between decisions.
    UPROPERTY(EditAnywhere) int32 MovementSteps=6;
    UPROPERTY(EditAnywhere) float MemorySeconds=9.f;
    UPROPERTY(EditAnywhere) float FireWindow=3.5f;
    UPROPERTY(EditAnywhere) float SearchSeconds=6.5f;
    UPROPERTY(EditAnywhere) float RetreatSuppression=66.f;
};

USTRUCT(BlueprintType)
struct FCombatScenarioSpec
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) int32 InitialSeed=323;
    UPROPERTY(EditAnywhere) FVector Wind=FVector(117.,-57.,0.);
    UPROPERTY(EditAnywhere) float FirstShotSeconds=1.5f;
    UPROPERTY(EditAnywhere) float SlotDelaySeconds=.09f;
    UPROPERTY(EditAnywhere) float StaminaMin=94.f;
    UPROPERTY(EditAnywhere) float StaminaMax=100.f;
    UPROPERTY(EditAnywhere) TArray<ECombatRole> Blue;
    UPROPERTY(EditAnywhere) TArray<ECombatRole> Red;
};

USTRUCT(BlueprintType)
struct FCombatRuleSet
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) FCombatRoleSpec Infantry;
    UPROPERTY(EditAnywhere) FCombatRoleSpec Heavy;
    UPROPERTY(EditAnywhere) FCombatDecisionSpec Decisions;
    UPROPERTY(EditAnywhere) FCombatScenarioSpec Scenario;
    UPROPERTY(EditAnywhere) float RescueWindow=60.f;
    UPROPERTY(EditAnywhere) float TreatmentSeconds=3.2f;
    UPROPERTY(EditAnywhere) float DragSpeed=139.f;
    UPROPERTY(EditAnywhere) float RepeatWoundSeconds=27.f;
};

UCLASS(BlueprintType)
class HOMG2_API UCombatRules : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="Combat", meta=(ShowOnlyInnerProperties)) FCombatRuleSet Rules;
    FString CheckRules() const;
};
