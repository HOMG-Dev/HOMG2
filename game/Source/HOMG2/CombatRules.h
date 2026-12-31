#pragma once
#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "CombatRules.generated.h"

UENUM(BlueprintType)
enum class ECombatRole : uint8 { Infantry, Heavy, Scout, Medic, Support };

UENUM(BlueprintType)
enum class ECombatVehicleRole : uint8 { Recon, FireSupport, Supply };

USTRUCT(BlueprintType)
struct FCombatSectionSpec
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) int32 Team=0;
    UPROPERTY(EditAnywhere) int32 Commander=0;
    UPROPERTY(EditAnywhere) TArray<ECombatRole> Members;
    UPROPERTY(EditAnywhere) FVector Offset=FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct FCombatVehicleSpec
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) int32 Team=0;
    UPROPERTY(EditAnywhere) ECombatVehicleRole Role=ECombatVehicleRole::Recon;
    UPROPERTY(EditAnywhere) FVector Spawn=FVector::ZeroVector;
    UPROPERTY(EditAnywhere) float Speed=460.f;
    UPROPERTY(EditAnywhere) float Sight=21000.f;
    UPROPERTY(EditAnywhere) int32 Stores=16;
};

USTRUCT(BlueprintType)
struct FCombatWeaponSpec
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) int32 Magazine=30;
    UPROPERTY(EditAnywhere) int32 BurstMin=3;
    UPROPERTY(EditAnywhere) int32 BurstMax=5;
    UPROPERTY(EditAnywhere) int32 ShotTicks=14; // Fallback for older weapon definitions.
    UPROPERTY(EditAnywhere) float ReloadSeconds=2.3f;
    UPROPERTY(EditAnywhere) float SpreadScale=1.f;
    UPROPERTY(EditAnywhere) float SuppressionScale=1.f;
    UPROPERTY(EditAnywhere) double NearMissCm=190.;
    UPROPERTY(EditAnywhere) float PauseMin=.18f;
    UPROPERTY(EditAnywhere) float PauseMax=.50f;
    // The simulation quantizes individual releases, carrying the fractional
    // tick across the burst. Custom weapons can use ShotTicks instead.
    UPROPERTY(EditAnywhere) float FireInterval=.115f;
    UPROPERTY(EditAnywhere) float Damage=15.f;
    UPROPERTY(EditAnywhere) float SettleSeconds=1.6f;
    UPROPERTY(EditAnywhere) float SettleGain=.48f;
    UPROPERTY(EditAnywhere) float IdealRangeCm=1500.f;
    float Seconds(int32 Hz) const {return FireInterval>0?FireInterval:float(ShotTicks)/Hz;}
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
    // -1 preserves unlimited reserves. Zero means just the magazine in the gun.
    UPROPERTY(EditAnywhere) int32 SpareMagazines=2;
    UPROPERTY(EditAnywhere) float SightScale=1.f;
    UPROPERTY(EditAnywhere) float TreatmentScale=1.f;
    UPROPERTY(EditAnywhere) float Discipline=.62f;
    UPROPERTY(EditAnywhere) float Aggression=.55f;
    UPROPERTY(EditAnywhere) float SupportWeight=0.f;
    UPROPERTY(EditAnywhere) int32 SupplyMagazines=0;
};

USTRUCT(BlueprintType)
struct FCombatDecisionSpec
{
    GENERATED_BODY()
    // Number of 30 Hz movement updates between squad coordination passes.
    UPROPERTY(EditAnywhere) int32 MovementSteps=6;
    UPROPERTY(EditAnywhere) float MemorySeconds=9.f;
    UPROPERTY(EditAnywhere) float FireWindow=3.5f;
    UPROPERTY(EditAnywhere) float SearchSeconds=6.5f;
    UPROPERTY(EditAnywhere) float RetreatSuppression=72.f;
    UPROPERTY(EditAnywhere) float RadioDelay=.28f;
    UPROPERTY(EditAnywhere) float ReportRelay=.85f;
    UPROPERTY(EditAnywhere) float SightCm=4600.f;
    UPROPERTY(EditAnywhere) float FullViewDegrees=219.75375f;
    UPROPERTY(EditAnywhere) int32 ScanBudget=12;
    UPROPERTY(EditAnywhere) float HeatHalfLife=4.6f;
    UPROPERTY(EditAnywhere) float CloseAwarenessCm=500.f;
    UPROPERTY(EditAnywhere) float PerceptionHz=11.f;
    UPROPERTY(EditAnywhere) float IdlePerceptionHz=6.f;
    UPROPERTY(EditAnywhere) float ThinkHz=6.5f;
    UPROPERTY(EditAnywhere) float IdleThinkHz=2.f;
    UPROPERTY(EditAnywhere) float ReactionMin=.20f;
    UPROPERTY(EditAnywhere) float ReactionMax=.48f;
    UPROPERTY(EditAnywhere) float VeteranMemorySeconds=14.f;
    UPROPERTY(EditAnywhere) float VeteranRadioDelay=.10f;
    UPROPERTY(EditAnywhere) float CoverCommit=2.2f;
    UPROPERTY(EditAnywhere) float CoverSettle=6.f;
    UPROPERTY(EditAnywhere) float CoverDwell=6.5f;
    UPROPERTY(EditAnywhere) float CoverSearchCm=2000.f;
    UPROPERTY(EditAnywhere) float BoundMaxCm=1300.f;
    // Continuous visible distance requiring a screen, with or without a report.
    UPROPERTY(EditAnywhere) float ExposedRunCm=325.f;
    UPROPERTY(EditAnywhere) float OpenGroundCm=820.f;
    UPROPERTY(EditAnywhere) float PositionMarginCm=260.f;
    UPROPERTY(EditAnywhere) float StallSeconds=5.f;
    UPROPERTY(EditAnywhere) float WalkSpeed=174.f;
    UPROPERTY(EditAnywhere) float RunSpeed=448.f;
    UPROPERTY(EditAnywhere) float StrafeSpeed=224.f;
    UPROPERTY(EditAnywhere) float RescueRangeCm=3200.f;
    UPROPERTY(EditAnywhere) float DragBlockGrace=1.4f;
    UPROPERTY(EditAnywhere) float DragPathGrace=1.6f;
    UPROPERTY(EditAnywhere) float CalmSuppression=22.f;
    UPROPERTY(EditAnywhere) float BlindSuppression=26.f;
    // Per opportunity, conditional on a covered head and a clear weapon path.
    UPROPERTY(EditAnywhere) float BlindFireChance=.64f;
    UPROPERTY(EditAnywhere) float CoveredFragChance=.52f;
    UPROPERTY(EditAnywhere) float BurstSpacingSeconds=.19f;
    UPROPERTY(EditAnywhere) float BaseSpread=.031f;
    UPROPERTY(EditAnywhere) float SuppressedSpread=.052f;
    UPROPERTY(EditAnywhere) float MovingSpread=.02f;
    UPROPERTY(EditAnywhere) float UnsettledScale=1.4f;
    UPROPERTY(EditAnywhere) float CrouchSpreadScale=.78f;
    UPROPERTY(EditAnywhere) float ProneSpreadScale=.60f;
    UPROPERTY(EditAnywhere) float ProneSettleScale=.70f;
    UPROPERTY(EditAnywhere) float BracedSpreadScale=.68f;
    UPROPERTY(EditAnywhere) float PeekDown=62.f;
    UPROPERTY(EditAnywhere) float PeekUp=48.f;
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
    UPROPERTY(EditAnywhere) TArray<FCombatSectionSpec> AdditionalSquads;
    UPROPERTY(EditAnywhere) TArray<FCombatVehicleSpec> Vehicles;
    // A rear supply route brings fresh magazines to the starting positions.
    // Set false for scenarios with a fixed total ammunition budget.
    UPROPERTY(EditAnywhere) bool bRearSupply=true;
    // Depot capacity is shared by smoke re-issue and emergency screens.
    UPROPERTY(EditAnywhere,meta=(ClampMin="0")) int32 DepotSmokesPerSoldier=4;
    // Zero keeps only the initial depot stock.
    UPROPERTY(EditAnywhere,meta=(ClampMin="0")) float SmokeDeliverySeconds=90.f;
};

USTRUCT(BlueprintType)
struct FCombatRuleSet
{
    GENERATED_BODY()
    FCombatRuleSet();
    UPROPERTY(EditAnywhere) FCombatRoleSpec Infantry;
    UPROPERTY(EditAnywhere) FCombatRoleSpec Heavy;
    UPROPERTY(EditAnywhere) TMap<ECombatRole,FCombatRoleSpec> Specialists;
    FCombatRoleSpec ForRole(ECombatRole Role) const;
    UPROPERTY(EditAnywhere) FCombatDecisionSpec Decisions;
    UPROPERTY(EditAnywhere) FCombatScenarioSpec Scenario;
    UPROPERTY(EditAnywhere) float RescueWindow=104.f;
    UPROPERTY(EditAnywhere) float TreatmentSeconds=11.5f;
    UPROPERTY(EditAnywhere) float DragSpeed=165.f;
    UPROPERTY(EditAnywhere) float RepeatWoundSeconds=27.f;
    UPROPERTY(EditAnywhere) float ReviveHealth=58.f;
    UPROPERTY(EditAnywhere) float WoundTimeFactor=.6f;
    UPROPERTY(EditAnywhere) float WoundHealthFactor=.7f;
};

UCLASS(BlueprintType)
class HOMG2_API UCombatRules : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, Category="Combat", meta=(ShowOnlyInnerProperties)) FCombatRuleSet Rules;
    virtual void PostLoad() override;
    FString CheckRules() const;
};
