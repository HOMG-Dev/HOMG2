#pragma once

#include "CoreMinimal.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2CombatSimulation.h"
#include "M2UnitStateResolver.generated.h"

UENUM(BlueprintType)
enum class EM2UnitStateDiagnosticCode : uint8
{
    Applied,
    DuplicateDamageEvent,
    InvalidDamageEvent,
    InvalidTarget,
    InvalidDamage,
    TargetAlreadyIncapacitated,
    ModelWriteRejected
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2UnitStateResolverConfiguration
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Unit State", meta = (ClampMin = "0.0"))
    float OrganizationLossPerHealthDamage = 0.75f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Unit State", meta = (ClampMin = "1"))
    int32 EventRingCapacity = 4096;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Unit State", meta = (ClampMin = "1"))
    int32 DiagnosticRingCapacity = 4096;
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2UnitStateDamageEvent
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    FGuid DamageEventId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    FGuid ProjectileId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    int32 StepIndex = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    int64 StepSeed = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    FGuid TargetId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    float HealthDamage = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    float OrganizationDamage = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    float HealthBefore = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    float HealthAfter = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    float OrganizationBefore = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    float OrganizationAfter = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    EUnitCondition ConditionBefore = EUnitCondition::Healthy;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    EUnitCondition ConditionAfter = EUnitCondition::Healthy;
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2UnitStateDiagnostic
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    int32 StepIndex = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    FGuid DamageEventId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    FGuid TargetId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    EM2UnitStateDiagnosticCode Code = EM2UnitStateDiagnosticCode::InvalidDamageEvent;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Unit State")
    FString Detail;
};

UCLASS()
class HOMG2_API UM2UnitStateResolverSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    bool Configure(const FM2UnitStateResolverConfiguration& InConfiguration, FString* OutDiagnostic = nullptr);
    bool IsConfigured() const { return bConfigured; }
    void ResetRun();

    // The only D2 Mass mutation phase. Events are filtered by StepIndex and sorted by stable ID.
    bool ResolveDamageEvents(int32 StepIndex, TConstArrayView<FM2CombatDamageEvent> DamageEvents,
        FString* OutDiagnostic = nullptr);

    const FM2UnitStateResolverConfiguration& GetConfiguration() const { return Configuration; }
    const TArray<FM2UnitStateDamageEvent>& GetAppliedEvents() const { return AppliedEvents; }
    const TArray<FM2UnitStateDiagnostic>& GetDiagnostics() const { return Diagnostics; }
    uint32 GetStateChecksum() const { return StateChecksum; }
    int64 GetTotalAppliedDamageEvents() const { return TotalAppliedDamageEvents; }
    int32 GetRunGeneration() const { return RunGeneration; }
    int32 GetLastProcessedStepIndex() const { return LastProcessedStepIndex; }
    int32 GetDroppedEventCount() const { return DroppedEventCount; }
    int32 GetDroppedDiagnosticCount() const { return DroppedDiagnosticCount; }
    FString GetStateTranscript() const;

    static FString DiagnosticCodeText(EM2UnitStateDiagnosticCode Code);

private:
    void AddDiagnostic(int32 StepIndex, const FGuid& DamageEventId, const FGuid& TargetId,
        EM2UnitStateDiagnosticCode Code, const FString& Detail);
    void AppendAppliedEvent(const FM2UnitStateDamageEvent& Event);
    void AppendDiagnostic(const FM2UnitStateDiagnostic& Diagnostic);
    void HashAppliedEvent(const FM2UnitStateDamageEvent& Event);
    uint32 Mix(uint32 Hash, uint32 Value) const;
    uint32 MixGuid(uint32 Hash, const FGuid& Guid) const;

    FM2UnitStateResolverConfiguration Configuration;
    TArray<FM2UnitStateDamageEvent> AppliedEvents;
    TArray<FM2UnitStateDiagnostic> Diagnostics;
    TSet<FGuid> HandledDamageEventIds;
    uint32 StateChecksum = 2166136261u;
    int64 TotalAppliedDamageEvents = 0;
    int32 LastProcessedStepIndex = INDEX_NONE;
    int32 DroppedEventCount = 0;
    int32 DroppedDiagnosticCount = 0;
    int32 RunGeneration = 0;
    bool bConfigured = false;
};
