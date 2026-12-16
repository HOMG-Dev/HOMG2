#pragma once

#include "CoreMinimal.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2LocalPerception.h"
#include "Subsystems/WorldSubsystem.h"
#include "M2TeamCoordination.generated.h"

class UM2CombatSimulationSubsystem;
class UM2TacticalDecisionSubsystem;

UENUM(BlueprintType)
enum class EM2CoordinationRole : uint8
{
    None,
    Mover,
    FireSupport
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2TeamCoordinationConfiguration
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Coordination", meta = (ClampMin = "1.0"))
    float SupportRadius = 900.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Coordination", meta = (ClampMin = "1.0"))
    float UncoveredThreatSelfDefenseRange = 3500.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Coordination", meta = (ClampMin = "1.0"))
    float UncoveredMoverSelfDefenseRange = 1800.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Coordination",
        meta = (ClampMin = "1", ClampMax = "12"))
    int32 MaximumRespondersPerThreat = 2;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Coordination", meta = (ClampMin = "1"))
    int32 MinimumRoleSteps = 3;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Coordination", meta = (ClampMin = "1"))
    int32 MaximumRoleSteps = 9;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Coordination", meta = (ClampMin = "1"))
    int32 CoverLeaseSteps = 6;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Coordination", meta = (ClampMin = "1"))
    int32 EventRingCapacity = 8192;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Coordination", meta = (ClampMin = "0.0"))
    float RoleScoreWeight = 1.45f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Coordination", meta = (ClampMin = "0.0"))
    float CoverLeaseScoreWeight = 1.10f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Coordination")
    bool bEnableSharedSignals = true;
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2TeamCoordinationSignal
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    int32 StepIndex = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    int64 StepSeed = 0;

    // The local observer receiving this signal.
    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    FGuid ObserverId;

    // The locally observed ally whose role/evidence is described by this signal.
    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    FGuid SourceMemberId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    FGuid PartnerId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    EM2CoordinationRole Role = EM2CoordinationRole::None;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    bool bRoleSwap = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    bool bActualMovementPreviousStep = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    bool bActualFireSupportPreviousStep = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    bool bPairCompletePreviousStep = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    FGuid D1ProjectileId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    FGuid D1DamageEventId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    FGuid FireTargetId;

    // Active short-term reservation copied into the local signal.
    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    FGuid ReservedCoverId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    int32 CoverLeaseUntilStep = INDEX_NONE;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Coordination")
    FString Detail;
};

UCLASS()
class HOMG2_API UM2TeamCoordinationSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    bool Configure(const FM2TeamCoordinationConfiguration& InConfiguration);
    bool IsConfigured() const;
    void ResetRun();

    bool AreSharedSignalsEnabled() const { return bSharedSignalsEnabled && IsConfigured(); }

    // Executes after C1 observations and before C2 tactical decisions. All inputs are from the
    // same immutable pre-commit sample set; combat evidence is from the previous fixed step.
    void UpdateCoordination(int32 StepIndex, uint32 StepSeed,
        TConstArrayView<FUnitSimulationSnapshot> Samples,
        const TMap<FGuid, FM2LocalUnitObservation>& Observations,
        const UM2TacticalDecisionSubsystem* Tactical,
        const UM2CombatSimulationSubsystem* Combat);

    // D2 calls this after authoritative damage. Incapacitated members and their pairs are
    // removed before tactical decisions so they cannot retain fire, cover, or role eligibility.
    void ApplyAuthoritativeAvailability(TConstArrayView<FUnitSimulationSnapshot> Samples);

    EM2CoordinationRole GetRole(const FGuid& MemberId) const;
    const TMap<FGuid, bool>& GetFireEligibility() const { return FireEligibility; }
    const TMap<FGuid, FGuid>& GetPreferredFireTargets() const { return PreferredFireTargets; }
    bool IsFireEligible(const FGuid& MemberId) const;

    const FM2TeamCoordinationSignal* FindLocalSignal(const FGuid& ObserverId,
        const FGuid& SourceMemberId) const;
    const TArray<FM2TeamCoordinationSignal>& GetSignals() const { return Signals; }
    const TArray<FM2TeamCoordinationSignal>& GetSignalRing() const { return SignalRing; }
    int64 GetTotalSignalsAppended() const { return TotalSignalsAppended; }
    uint32 GetCoordinationChecksum() const { return CoordinationChecksum; }
    FString GetCoordinationTranscript() const;
    const FM2TeamCoordinationConfiguration& GetConfiguration() const { return Configuration; }

    // A lease can be consumed only when its owner is currently visible to the observer as a
    // same-battalion ally inside the configured support radius.
    bool HasActiveCoverLeaseFromLocalAlly(const FGuid& ObserverId, const FGuid& CoverId,
        const FM2LocalUnitObservation& Observation, int32 StepIndex, FGuid& OutOwnerId) const;

    static FString RoleText(EM2CoordinationRole Role);

#if WITH_DEV_AUTOMATION_TESTS
    FGuid GetCoverLeaseOwnerForTest(const FGuid& CoverId, int32 StepIndex) const
    {
        return GetCoverLeaseOwner(CoverId, StepIndex);
    }
    void SetTestSharedSignalsEnabled(bool bEnabled);
#endif

private:
    struct FCoverLeaseState
    {
        FGuid OwnerId;
        int32 UntilStep = INDEX_NONE;
    };

    struct FStepPairEvidence
    {
        bool bActualMovement = false;
        bool bActualFireSupport = false;
        bool bPairComplete = false;
        FGuid ProjectileId;
        FGuid DamageEventId;
        FGuid FireTargetId;
    };

    void SetSharedSignalsEnabledInternal(bool bEnabled);
    void BuildLocalPairs(int32 StepIndex, uint32 StepSeed,
        TConstArrayView<FUnitSimulationSnapshot> Samples,
        const TMap<FGuid, FM2LocalUnitObservation>& Observations,
        const UM2TacticalDecisionSubsystem* Tactical,
        const UM2CombatSimulationSubsystem* Combat);
    bool IsLocalAlly(const FM2LocalUnitObservation& Observation, const FGuid& AllyId,
        const FGuid& ObserverId) const;
    bool FindPreviousStepFire(const UM2CombatSimulationSubsystem* Combat, int32 EvidenceStep,
        const FGuid& ShooterId, const TSet<FGuid>& CoveredTargets,
        FGuid& OutProjectileId, FGuid& OutDamageEventId, FGuid& OutTargetId) const;
    void RefreshCoverLeases(int32 StepIndex, const UM2TacticalDecisionSubsystem* Tactical);
    FGuid GetCoverLeaseOwner(const FGuid& CoverId, int32 StepIndex) const;
    void AppendSignal(FM2TeamCoordinationSignal&& Signal);
    uint32 Mix(uint32 Hash, uint32 Value) const;
    uint32 MixGuid(uint32 Hash, const FGuid& Guid) const;
    uint32 ComputePairRoleSeed(uint32 StepSeed, const FGuid& MemberA, const FGuid& MemberB) const;

    FM2TeamCoordinationConfiguration Configuration;
    TMap<FGuid, EM2CoordinationRole> Roles;
    TMap<FGuid, FGuid> Partners;
    TMap<FGuid, int32> RoleStartSteps;
    TMap<FGuid, int32> RoleCycles;
    TMap<FGuid, FVector> PreviousPositions;
    TMap<FGuid, FVector> CurrentPositions;
    TMap<FGuid, TSet<FGuid>> PreviousVisibleEnemyIds;
    TMap<FGuid, FCoverLeaseState> CoverLeases;
    TMap<FGuid, bool> FireEligibility;
    TMap<FGuid, FGuid> PreferredFireTargets;
    TMap<FGuid, FStepPairEvidence> StepEvidence;
    TSet<FGuid> RoleSwapMembers;
    TArray<FM2TeamCoordinationSignal> Signals;
    TArray<FM2TeamCoordinationSignal> SignalRing;
    uint32 CoordinationChecksum = 0;
    int64 TotalSignalsAppended = 0;
    int32 DroppedSignalCount = 0;
    bool bConfigured = false;
    bool bSharedSignalsEnabled = true;
};
