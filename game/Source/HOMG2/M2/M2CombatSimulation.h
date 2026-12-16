#pragma once

#include "CoreMinimal.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2LocalPerception.h"
#include "Subsystems/WorldSubsystem.h"
#include "M2CombatSimulation.generated.h"

class AM2SceneService;
struct FUnitSimulationSnapshot;
struct FM2LocalUnitObservation;

UENUM(BlueprintType)
enum class EM2CombatOutcome : uint8
{
    Hit,
    Missed,
    Blocked,
    NoDamage
};

UENUM(BlueprintType)
enum class EM2CombatDiagnosticCode : uint8
{
    Cooldown,
    NoObservation,
    NoTarget,
    OutOfRange,
    InvalidEquipment,
    DuplicateProjectile,
    Blocked,
    Resolved,
    TargetInvalid,
    LosQueryFailed,
    ShooterDead,
    CoordinationRestricted
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2CombatSimulationConfiguration
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat", meta = (ClampMin = "1"))
    int32 DirectFireCooldownSteps = 20;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat", meta = (ClampMin = "1"))
    int32 AreaEffectCooldownSteps = 40;

    // Distance, movement, and low organization reduce the authored weapon probability.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat|Ballistics",
        meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MinimumHitProbability = 0.0025f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat|Ballistics",
        meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float HitProbabilityAtMaximumRange = 0.20f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat|Ballistics",
        meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MovingShooterHitMultiplier = 0.25f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat|Ballistics",
        meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MovingTargetHitMultiplier = 0.65f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat|Ballistics",
        meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float MinimumOrganizationHitMultiplier = 0.20f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat|Ballistics",
        meta = (ClampMin = "0.0", ClampMax = "5.0"))
    float DirectFireDispersionRangeMultiplier = 0.15f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat|Ballistics",
        meta = (ClampMin = "1.0"))
    float MovementDetectionDistance = 3.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat", meta = (ClampMin = "1"))
    int32 ProjectileRingCapacity = 4096;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat", meta = (ClampMin = "1"))
    int32 DamageRingCapacity = 4096;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Combat", meta = (ClampMin = "1"))
    int32 DiagnosticRingCapacity = 8192;
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2CombatProjectileEvent
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid ProjectileId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    int32 StepIndex = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    int64 StepSeed = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid ShooterId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    EUnitEquipmentKind WeaponKind = EUnitEquipmentKind::DirectFire;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    EUnitTeam ShooterTeam = EUnitTeam::Neutral;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid PrimaryTargetId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    TArray<FGuid> AffectedTargetIds;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FVector ShooterLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FVector AimLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FVector ImpactLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    float Damage = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    float Range = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    float Radius = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    float HitProbability = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    float HitRoll = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    float DispersionRadius = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    float ShotDistanceUU = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    float ShooterOrganizationRatio = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    float ShooterAccuracyMultiplier = 1.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    bool bShooterMoving = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    bool bTargetMoving = false;

    // Shared-contact fire is deliberately suppressive: it can affect nearby
    // enemy pressure but can never resolve as direct damage without local LOS.
    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    bool bSuppressiveFire = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    EM2CombatOutcome Outcome = EM2CombatOutcome::NoDamage;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid BlockingSceneId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FString BlockingActorName;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FString Diagnostic;
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2CombatDamageEvent
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid DamageEventId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid ProjectileId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    int32 StepIndex = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    int64 StepSeed = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid ShooterId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid TargetId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    EUnitTeam TargetTeam = EUnitTeam::Neutral;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    EUnitEquipmentKind WeaponKind = EUnitEquipmentKind::DirectFire;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FVector ImpactLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    float Damage = 0.f;
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2CombatDiagnostic
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid DiagnosticId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    int32 StepIndex = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    int64 StepSeed = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid ShooterId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid TargetId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    EM2CombatDiagnosticCode Code = EM2CombatDiagnosticCode::NoTarget;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FGuid BlockingSceneId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Combat")
    FString Detail;
};

UCLASS()
class HOMG2_API UM2CombatSimulationSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    bool Configure(AM2SceneService* InSceneService, const FM2CombatSimulationConfiguration& InConfiguration,
        FString* OutDiagnostic = nullptr);
    bool IsConfigured() const;

    // Consumes one immutable pre-commit sample set. It never mutates Mass state or reads VisibleIntel.
    bool ProcessFire(int32 StepIndex, uint32 StepSeed,
        TConstArrayView<FUnitSimulationSnapshot> Samples,
        const TMap<FGuid, FM2LocalUnitObservation>& Observations,
        const TMap<FGuid, bool>* FireEligibility = nullptr,
        const TMap<FGuid, FGuid>* PreferredFireTargets = nullptr,
        const TMap<FGuid, float>* FireAccuracyMultipliers = nullptr);

    void ResetRun();

    // Canonical ingress for non-projectile damage sources (for example mines).
    // The event is admitted once by DamageEventId and enters the same D2 queue/checksum.
    bool AppendExternalDamageEvent(const FM2CombatDamageEvent& Event, FString* OutDiagnostic = nullptr);

    const FM2CombatSimulationConfiguration& GetConfiguration() const { return Configuration; }
    AM2SceneService* GetSceneService() const { return SceneService; }
    const TArray<FM2CombatProjectileEvent>& GetProjectileEvents() const { return ProjectileEvents; }
    const TArray<FM2CombatDamageEvent>& GetDamageEvents() const { return DamageEvents; }
    const TArray<FM2CombatDiagnostic>& GetDiagnostics() const { return Diagnostics; }
    const TSet<FGuid>& GetResolvedProjectileIds() const { return ResolvedProjectileIds; }
    uint32 GetProjectileChecksum() const { return ProjectileChecksum; }
    uint32 GetDamageChecksum() const { return DamageChecksum; }
    uint32 GetDiagnosticChecksum() const { return DiagnosticChecksum; }
    uint32 GetCombatChecksum() const { return CombatChecksum; }
    int32 GetLastProcessedStepIndex() const { return LastProcessedStepIndex; }
    int32 GetDroppedProjectileCount() const { return DroppedProjectileCount; }
    int32 GetDroppedDamageCount() const { return DroppedDamageCount; }
    int32 GetDroppedDiagnosticCount() const { return DroppedDiagnosticCount; }
    int64 GetTotalProjectileEventsAppended() const { return TotalProjectileEventsAppended; }
    int64 GetTotalDamageEventsAppended() const { return TotalDamageEventsAppended; }
    int32 GetRunGeneration() const { return RunGeneration; }
    FString GetCombatTranscript() const;
#if WITH_DEV_AUTOMATION_TESTS
    // Test-only replay seam. Production always enters through ProcessFire.
    bool ResolveProjectileForTest(const FM2CombatProjectileEvent& Projectile,
        TConstArrayView<FUnitSimulationSnapshot> Samples)
    {
        return ResolveProjectile(Projectile, Samples);
    }

    void AppendProjectileForTest(const FM2CombatProjectileEvent& Projectile)
    {
        AppendProjectileEvent(Projectile);
    }
#endif

    static float ComputeHitProbability(float BaseProbability, float Distance, float Range,
        float OrganizationRatio, bool bShooterMoving, bool bTargetMoving,
        const FM2CombatSimulationConfiguration& InConfiguration);
    static float ComputeDeterministicHitRoll(uint32 StepSeed, int32 StepIndex,
        const FGuid& ShooterId, const FGuid& TargetId);
    static uint32 ComputeStepSeed(uint32 BaseSeed, int32 StepIndex);
    static FGuid ComputeProjectileId(uint32 StepSeed, int32 StepIndex, const FGuid& ShooterId,
        EUnitEquipmentKind WeaponKind);
    static FGuid ComputeDamageEventId(const FGuid& ProjectileId, const FGuid& TargetId, int32 DamageOrdinal);
    static FString WeaponKindText(EUnitEquipmentKind Kind);
    static FString OutcomeText(EM2CombatOutcome Outcome);
    static FString DiagnosticCodeText(EM2CombatDiagnosticCode Code);

private:
    const FUnitSimulationSnapshot* FindSample(TConstArrayView<FUnitSimulationSnapshot> Samples,
        const FGuid& MemberId) const;
    void BuildOrderedSamples(TConstArrayView<FUnitSimulationSnapshot> Samples,
        TArray<const FUnitSimulationSnapshot*>& OutSamples) const;
    bool IsMovingThisStep(const FGuid& MemberId) const;
    bool ResolveProjectile(const FM2CombatProjectileEvent& Projectile,
        TConstArrayView<FUnitSimulationSnapshot> Samples);
    void AddDiagnostic(int32 StepIndex, int64 StepSeed, const FGuid& ShooterId,
        EM2CombatDiagnosticCode Code, const FGuid& TargetId = FGuid(), const FString& Detail = FString(),
        const FGuid& BlockingSceneId = FGuid());
    void AppendProjectileEvent(const FM2CombatProjectileEvent& Event);
    void AppendDamageEvent(const FM2CombatDamageEvent& Event);
    void AppendDiagnostic(const FM2CombatDiagnostic& Diagnostic);
    void HashProjectileEvent(const FM2CombatProjectileEvent& Event);
    void HashDamageEvent(const FM2CombatDamageEvent& Event);
    void HashDiagnostic(const FM2CombatDiagnostic& Diagnostic);
    uint32 Mix(uint32 Hash, uint32 Value) const;
    uint32 MixGuid(uint32 Hash, const FGuid& Guid) const;
    uint32 MixVector(uint32 Hash, const FVector& Vector) const;

    UPROPERTY(Transient)
    TObjectPtr<AM2SceneService> SceneService;

    FM2CombatSimulationConfiguration Configuration;
    TArray<FM2CombatProjectileEvent> ProjectileEvents;
    TArray<FM2CombatDamageEvent> DamageEvents;
    TArray<FM2CombatDiagnostic> Diagnostics;
    TMap<FGuid, int32> LastFireStepByShooter;
    TMap<FGuid, FVector> PreviousFireLocations;
    TSet<FGuid> MovingThisStep;
    TSet<FGuid> ResolvedProjectileIds;
    TSet<FGuid> DamageEventIds;
    uint32 ProjectileChecksum = 2166136261u;
    uint32 DamageChecksum = 2166136261u;
    uint32 DiagnosticChecksum = 2166136261u;
    uint32 CombatChecksum = 2166136261u;
    int32 NextDiagnosticOrdinal = 0;
    int32 LastProcessedStepIndex = INDEX_NONE;
    int32 DroppedProjectileCount = 0;
    int32 DroppedDamageCount = 0;
    int32 DroppedDiagnosticCount = 0;
    int64 TotalProjectileEventsAppended = 0;
    int64 TotalDamageEventsAppended = 0;
    int32 RunGeneration = 0;
    bool bConfigured = false;
};
