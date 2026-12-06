#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2SceneTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "M2MineSimulation.generated.h"

class AM2SceneMine;
class AM2SceneService;

UENUM(BlueprintType)
enum class EM2MineDiagnosticCode : uint8
{
    Resolved,
    TagMismatch,
    DeadTrigger,
    InvalidMine,
    DuplicateStep,
    InvalidConfiguration,
    DamageAppendFailed,
    InvalidDamageEvent
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2MineSimulationConfiguration
{
    GENERATED_BODY()

    FM2MineSimulationConfiguration();

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Mine", meta = (ClampMin = "0.0"))
    float AntiPersonnelDamage = 55.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Mine", meta = (ClampMin = "0.0"))
    float AntiTankDamage = 140.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Mine", meta = (ClampMin = "1.0"))
    float AntiPersonnelTriggerRadius = 100.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Mine", meta = (ClampMin = "1.0"))
    float AntiTankTriggerRadius = 130.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Mine")
    FGameplayTag AntiPersonnelUnitTag;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Mine")
    FGameplayTag AntiTankUnitTag;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Mine", meta = (ClampMin = "1"))
    int32 EventRingCapacity = 512;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Mine", meta = (ClampMin = "1"))
    int32 DiagnosticRingCapacity = 2048;
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2MineTriggerEvent
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    FGuid EventId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    FGuid MineId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    FGuid DamageEventId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    int32 StepIndex = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    int64 StepSeed = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    EM2MineKind MineKind = EM2MineKind::AntiPersonnel;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    EUnitTeam OwnerTeam = EUnitTeam::Neutral;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    FGuid TriggeringUnitId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    EUnitTeam TriggeringUnitTeam = EUnitTeam::Neutral;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    FVector ImpactLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    float Damage = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    FGameplayTag RequiredUnitTag;
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2MineDiagnostic
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    FGuid DiagnosticId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    int32 StepIndex = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    int64 StepSeed = 0;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    FGuid MineId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    FGuid TriggeringUnitId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    EM2MineDiagnosticCode Code = EM2MineDiagnosticCode::InvalidMine;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Mine")
    FString Detail;
};

UCLASS()
class HOMG2_API UM2MineSimulationSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    bool Configure(AM2SceneService* InSceneService, UM2CombatSimulationSubsystem* InCombatSubsystem,
        const FM2MineSimulationConfiguration& InConfiguration, FString* OutDiagnostic = nullptr);
    bool IsConfigured() const { return bConfigured; }
    void ResetRun();

    // Runs after D1 and before the sole D2 application phase. The mine subsystem owns
    // stable-mine consumption and appends canonical damage events to the combat queue.
    bool ProcessMines(int32 StepIndex, uint32 StepSeed,
        TConstArrayView<FUnitSimulationSnapshot> Samples, FString* OutDiagnostic = nullptr);

    const FM2MineSimulationConfiguration& GetConfiguration() const { return Configuration; }
    AM2SceneService* GetSceneService() const { return SceneService; }
    UM2CombatSimulationSubsystem* GetCombatSubsystem() const { return CombatSubsystem; }
    const TArray<FM2MineTriggerEvent>& GetTriggerEvents() const { return TriggerEvents; }
    const TArray<FM2MineDiagnostic>& GetDiagnostics() const { return Diagnostics; }
    const TSet<FGuid>& GetConsumedMineIds() const { return ConsumedMineIds; }
    bool IsMineConsumed(const FGuid& MineId) const { return ConsumedMineIds.Contains(MineId); }
    uint32 GetMineChecksum() const { return MineChecksum; }
    uint32 GetEventChecksum() const { return EventChecksum; }
    uint32 GetDiagnosticChecksum() const { return DiagnosticChecksum; }
    int32 GetLastProcessedStepIndex() const { return LastProcessedStepIndex; }
    int64 GetTotalTriggerEvents() const { return TotalTriggerEvents; }
    int32 GetDroppedEventCount() const { return DroppedEventCount; }
    int32 GetDroppedDiagnosticCount() const { return DroppedDiagnosticCount; }
    FString GetMineTranscript() const;

    FGameplayTag GetRequiredUnitTag(EM2MineKind Kind) const;
    float GetDamage(EM2MineKind Kind) const;
    static FGuid ComputeTriggerEventId(const FGuid& MineId, int32 StepIndex, uint32 StepSeed,
        const FGuid& TriggeringUnitId);
    static FGuid ComputeMineDamageEventId(const FGuid& MineId, int32 StepIndex, uint32 StepSeed,
        const FGuid& TriggeringUnitId);
    static FString MineKindText(EM2MineKind Kind);
    static FString DiagnosticCodeText(EM2MineDiagnosticCode Code);

private:
    void AddDiagnostic(int32 StepIndex, uint32 StepSeed, const FGuid& MineId,
        const FGuid& TriggeringUnitId, EM2MineDiagnosticCode Code, const FString& Detail);
    void AppendTriggerEvent(const FM2MineTriggerEvent& Event);
    void AppendDiagnostic(const FM2MineDiagnostic& Diagnostic);
    void HashTriggerEvent(const FM2MineTriggerEvent& Event);
    void HashDiagnostic(const FM2MineDiagnostic& Diagnostic);
    uint32 Mix(uint32 Hash, uint32 Value) const;
    uint32 MixGuid(uint32 Hash, const FGuid& Guid) const;
    FGuid BuildDiagnosticId(int32 StepIndex, uint32 StepSeed, const FGuid& MineId,
        const FGuid& TriggeringUnitId, EM2MineDiagnosticCode Code);

    UPROPERTY(Transient)
    TObjectPtr<AM2SceneService> SceneService;

    UPROPERTY(Transient)
    TObjectPtr<UM2CombatSimulationSubsystem> CombatSubsystem;

    FM2MineSimulationConfiguration Configuration;
    TArray<FM2MineTriggerEvent> TriggerEvents;
    TArray<FM2MineDiagnostic> Diagnostics;
    TSet<FGuid> ConsumedMineIds;
    uint32 MineChecksum = 2166136261u;
    uint32 EventChecksum = 2166136261u;
    uint32 DiagnosticChecksum = 2166136261u;
    int32 NextDiagnosticOrdinal = 0;
    int32 LastProcessedStepIndex = INDEX_NONE;
    int64 TotalTriggerEvents = 0;
    int32 DroppedEventCount = 0;
    int32 DroppedDiagnosticCount = 0;
    bool bConfigured = false;
};
