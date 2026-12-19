#pragma once

#include "CoreMinimal.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2LocalPerception.h"
#include "Subsystems/WorldSubsystem.h"
#include "M2SuppressionSimulation.generated.h"

class UM2TacticalDecisionSubsystem;

UENUM(BlueprintType)
enum class EM2PressureState : uint8
{
    Steady,
    Suppressed,
    Disengaging,
    Reorganizing,
    ConservativeHold,
    Incapacitated
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2SuppressionConfiguration
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "1"))
    int32 EvidenceWindowSteps = 60;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "1.0"))
    float ThreatRadius = 1800.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "1.0"))
    float NearbyFireRadius = 900.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float OrganizationPressureWeight = 0.45f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float HealthPressureWeight = 0.20f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ReceivedFirePressureWeight = 0.20f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float NearbyFirePressureWeight = 0.10f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float LocalDisadvantagePressureWeight = 0.15f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SentFireEngagementWeight = 0.03f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression",
        meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float SuppressedAccuracyMultiplier = 0.55f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float PressureWarningThreshold = 0.32f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float RetreatBaseThreshold = 0.58f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "0.0", ClampMax = "0.5"))
    float RetreatThresholdJitter = 0.22f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float PressureRecoveryThreshold = 0.42f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "1"))
    int32 PressureRecoverySteps = 6;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "1"))
    int32 ReorganizeDurationSteps = 24;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "1"))
    int32 ConservativeHoldDurationSteps = 12;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float ReorganizeOrganizationThreshold = 0.65f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "1.0"))
    float RetreatArrivalTolerance = 100.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "1.0"))
    float RecenterPathCostDelta = 30.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Suppression", meta = (ClampMin = "1"))
    int32 EventRingCapacity = 8192;
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2SuppressionEvidence
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float HealthRatio = 1.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float OrganizationRatio = 1.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float HealthRisk = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float OrganizationRisk = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float ReceivedDirectFireDamage = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 ReceivedDirectFireHits = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float SentDirectFireDamage = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 SentDirectFireHits = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 NearbyEnemyDirectFireCount = 0;

    // A shared-contact near miss affects its intended recipient without changing Mass health.
    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    bool bUnderSuppressiveFire = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 NearbyVisibleEnemies = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 NearbyAllies = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float LocalDisadvantage = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float PressureScore = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    bool bRecentFire = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    bool bVisibleThreat = false;
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2SuppressionUnitState
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    EM2PressureState State = EM2PressureState::Steady;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FM2SuppressionEvidence Evidence;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 StateEnteredStep = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 StateEndsStep = INDEX_NONE;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 SafePressureSteps = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float RetreatThreshold = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FVector RetreatGoal = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FGuid RetreatCoverId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float RetreatPathCost = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 RetreatGoalRevision = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    bool bAtValidCover = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    bool bPermanentlyIncapacitated = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FString Reason;
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2PressureDirective
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    EM2PressureState State = EM2PressureState::Steady;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    bool bCanAct = true;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    bool bCanMove = true;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    bool bCanFire = true;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    bool bForceRetreat = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    bool bForceHold = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float HitProbabilityMultiplier = 1.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FVector RetreatGoal = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FGuid RetreatCoverId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 GoalRevision = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FM2SuppressionEvidence Evidence;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FString Reason;
};
USTRUCT(BlueprintType)
struct HOMG2_API FM2SuppressionEvent
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 StepIndex = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int64 StepSeed = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FGuid MemberId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    EM2PressureState PreviousState = EM2PressureState::Steady;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    EM2PressureState State = EM2PressureState::Steady;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FM2SuppressionEvidence Evidence;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    float RetreatThreshold = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FVector RetreatGoal = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FGuid RetreatCoverId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    int32 GoalRevision = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Suppression")
    FString Reason;
};

UCLASS()
class HOMG2_API UM2SuppressionSimulationSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    bool Configure(const FM2SuppressionConfiguration& InConfiguration, FString* OutDiagnostic = nullptr);
    bool IsConfigured() const { return bConfigured; }
    void ResetRun();

    // Runs after D2's authoritative damage sample refresh and before C2 decisions.
    void UpdateState(int32 StepIndex, uint32 StepSeed,
        TConstArrayView<FUnitSimulationSnapshot> Samples,
        const TMap<FGuid, FM2LocalUnitObservation>& Observations,
        const UM2CombatSimulationSubsystem* Combat,
        const UM2TacticalDecisionSubsystem* Tactical);

    const FM2PressureDirective* GetDirective(const FGuid& MemberId) const;
    const FM2SuppressionUnitState* GetUnitState(const FGuid& MemberId) const;
    const TMap<FGuid, FM2SuppressionUnitState>& GetUnitStates() const { return UnitStates; }
    const TMap<FGuid, bool>& GetFireEligibility() const { return FireEligibility; }
    const TArray<FM2SuppressionEvent>& GetEvents() const { return EventRing; }
    uint32 GetStateChecksum() const { return StateChecksum; }
    int32 GetDroppedEventCount() const { return DroppedEventCount; }
    FString GetStateTranscript() const;

    static FString StateText(EM2PressureState State);

private:
    void ComputeEvidence(const FUnitSimulationSnapshot& Sample,
        const FM2LocalUnitObservation* Observation,
        const UM2CombatSimulationSubsystem* Combat, int32 StepIndex, FM2SuppressionEvidence& OutEvidence) const;
    void RefreshDirective(const FGuid& MemberId);
    bool RefreshRetreatGoal(const FUnitSimulationSnapshot& Sample,
        const FM2LocalUnitObservation* Observation, FM2SuppressionUnitState& State);
    void Transition(FM2SuppressionUnitState& State, EM2PressureState NewState, int32 StepIndex,
        const FString& Reason);
    void AppendEvent(int32 StepIndex, uint32 StepSeed, const FGuid& MemberId,
        EM2PressureState PreviousState, const FM2SuppressionUnitState& State, const FString& Reason);
    uint32 Mix(uint32 Hash, uint32 Value) const;
    uint32 MixGuid(uint32 Hash, const FGuid& Guid) const;
    uint32 MixVector(uint32 Hash, const FVector& Vector) const;

    FM2SuppressionConfiguration Configuration;
    TMap<FGuid, FM2SuppressionUnitState> UnitStates;
    TMap<FGuid, FM2PressureDirective> Directives;
    TMap<FGuid, bool> FireEligibility;
    TArray<FM2SuppressionEvent> EventRing;
    uint32 StateChecksum = 2166136261u;
    int32 DroppedEventCount = 0;
    bool bConfigured = false;
};
