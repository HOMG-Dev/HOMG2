#pragma once

#include "CoreMinimal.h"
#include "Framework/Simulation/UnitModel.h"
#include "Subsystems/WorldSubsystem.h"
#include "M2FixedStepSimulation.generated.h"

class UUnitModel;
class UM2NavigationController;
class UM2TacticalDecisionSubsystem;
class UM2CombatSimulationSubsystem;
class UM2MineSimulationSubsystem;
class UM2TeamCoordinationSubsystem;
class UM2UnitStateResolverSubsystem;
class UM2SuppressionSimulationSubsystem;
struct FM2LocalUnitObservation;
struct FM2TacticalActionDecision;
struct FM2PressureDirective;

UENUM()
enum class EM2DecisionKind : uint8
{
    Hold,
    Advance,
    ShiftLeft,
    ShiftRight
};

UENUM()
enum class EM2IntentCommitState : uint8
{
    NotAttempted,
    Applied,
    Rejected,
    Skipped
};

UENUM()
enum class EM2SimulationEndReason : uint8
{
    None,
    ManualStop,
    MatchDeploymentPhase,
    MatchSettlementPhase,
    ParticipantUnavailable,
    WorldTeardown
};

USTRUCT(BlueprintType)
struct HOMG2_API FM2FixedStepConfiguration
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Fixed Step", meta = (ClampMin = "0.001"))
    float FixedStepSeconds = 0.05f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Fixed Step", meta = (ClampMin = "1"))
    int32 MaxCatchUpStepsPerTick = 8;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Fixed Step", meta = (ClampMin = "1"))
    int32 DiagnosticRingCapacity = 128;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Fixed Step")
    int32 Seed = 1337;
};

struct FM2UnitDecisionIntent
{
    FGuid MemberId;
    uint32 RandomSeed = 0;
    EM2DecisionKind Kind = EM2DecisionKind::Hold;
    FVector TargetLocation = FVector::ZeroVector;
    bool bObjectiveContestEligible = false;
    FString Reason;
    EM2IntentCommitState CommitState = EM2IntentCommitState::NotAttempted;
    FString CommitDetail;
};

struct FM2ParticipantDecisionInput
{
    int32 StepIndex = 0;
    double StepStartTime = 0.0;
    uint32 StepSeed = 0;
    TConstArrayView<FUnitSimulationSnapshot> SampledParticipants;
    FUnitSimulationSnapshot Current;
    const FM2LocalUnitObservation* Observation = nullptr;
    FRandomStream& Random;
    const FM2TacticalActionDecision* TacticalDecision = nullptr;
    const FM2PressureDirective* PressureDirective = nullptr;
};

struct FM2FixedStepDiagnostic
{
    int32 StepIndex = 0;
    double StepStartTime = 0.0;
    uint32 StepSeed = 0;
    uint32 SampledStateChecksum = 0;
    uint32 PostDamageStateChecksum = 0;
    uint32 IntentChecksum = 0;
    TArray<FGuid> ParticipantIds;
    TArray<FGuid> ResolvedDamageEventIds;
    TArray<FM2UnitDecisionIntent> Intents;
};

struct FM2FixedStepRunSummary
{
    uint32 Seed = 0;
    int32 TotalSteps = 0;
    double SimulationTime = 0.0;
    double UnconsumedRenderTime = 0.0;
    uint32 CatchUpOverloadCount = 0;
    int32 DroppedDiagnosticCount = 0;
    int32 RetainedDiagnosticCount = 0;
    uint32 KeyEventChecksum = 0;
    uint64 TerminalStateChecksum = 0;
    EM2SimulationEndReason EndReason = EM2SimulationEndReason::None;
};

struct FM2InterpolatedUnitState
{
    FUnitSimulationSnapshot Previous;
    FUnitSimulationSnapshot Current;
    float RenderAlpha = 0.f;
    FVector InterpolatedLocation = FVector::ZeroVector;
};

using FM2ParticipantDecisionPolicy =
    TFunction<void(const FM2ParticipantDecisionInput&, FM2UnitDecisionIntent&)>;

DECLARE_MULTICAST_DELEGATE(FM2FixedStepCompleted);
#if WITH_DEV_AUTOMATION_TESTS
using FM2FixedStepTestObserver =
    TFunction<void(int32, TConstArrayView<FUnitSimulationSnapshot>)>;
#endif

UCLASS()
class HOMG2_API UM2FixedStepSimulation : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaTime) override;
    virtual bool IsTickable() const override { return bRunning; }
    virtual TStatId GetStatId() const override;

    bool Configure(const FM2FixedStepConfiguration& InConfiguration);
    bool StartSimulation(const TArray<FGuid>& ParticipantIds, uint32 InSeed);
    void FreezeSimulation(EM2SimulationEndReason Reason);
    void StopSimulation() { FreezeSimulation(EM2SimulationEndReason::ManualStop); }

    // Replay contracts: one seeded step seed, then one participant-local stream per stable GUID.
    static uint32 ComputeStepSeed(uint32 BaseSeed, int32 StepIndex);
    static uint32 DeriveParticipantRandomSeed(uint32 StepSeed, const FGuid& MemberId);

    // Test and runtime seam: render time is accumulated, never fed directly to decisions.
    void AdvanceRenderTime(double DeltaSeconds);

    bool GetPreviousSimulationUnit(FGuid MemberId, FUnitSimulationSnapshot& Out) const;
    bool GetCurrentSimulationUnit(FGuid MemberId, FUnitSimulationSnapshot& Out) const;
    bool GetInterpolatedSimulationUnit(FGuid MemberId, FM2InterpolatedUnitState& Out,
        float AlphaOverride = -1.f) const;
    float GetRenderAlpha() const;

    const FM2FixedStepConfiguration& GetConfiguration() const { return Configuration; }
    const FM2FixedStepRunSummary& GetSummary() const { return Summary; }
    const TArray<FM2FixedStepDiagnostic>& GetDiagnostics() const { return DiagnosticRing; }
    FM2FixedStepCompleted& OnFixedStepCompleted() { return FixedStepCompleted; }
    const TArray<FGuid>& GetParticipantIds() const { return SortedParticipantIds; }
    bool IsRunning() const { return bRunning; }
    int32 GetStepIndex() const { return StepIndex; }
    double GetSimulationTime() const { return SimulationTime; }
    double GetRenderAccumulator() const { return RenderAccumulator; }
    uint32 GetCatchUpOverloadCount() const { return Summary.CatchUpOverloadCount; }
    uint32 GetKeyEventChecksum() const { return Summary.KeyEventChecksum; }
    uint64 GetTerminalStateChecksum() const { return Summary.TerminalStateChecksum; }
    EM2SimulationEndReason GetEndReason() const { return Summary.EndReason; }
    bool IsFrozen() const { return Summary.EndReason != EM2SimulationEndReason::None; }
    int32 GetDroppedDiagnosticCount() const { return Summary.DroppedDiagnosticCount; }

    // Bounded replay view built from the retained diagnostic ring only.
    FString GetKeyEventTranscript() const;

    // A policy receives only a read-only snapshot and a participant-local random stream.
    // It cannot commit Mass state; commit is performed centrally in stable GUID order.
    void SetParticipantDecisionPolicy(FM2ParticipantDecisionPolicy&& InPolicy);
    void ClearParticipantDecisionPolicy();
    void SetNavigationController(UM2NavigationController* InController);
    void SetLocalObservationSubsystem(class UM2LocalPerceptionSubsystem* InSubsystem);
    void SetTacticalDecisionSubsystem(UM2TacticalDecisionSubsystem* InSubsystem);
    void SetCoordinationSubsystem(UM2TeamCoordinationSubsystem* InSubsystem);
    void SetCombatSimulationSubsystem(UM2CombatSimulationSubsystem* InSubsystem);
    void SetMineSimulationSubsystem(UM2MineSimulationSubsystem* InSubsystem);
    void SetUnitStateResolverSubsystem(UM2UnitStateResolverSubsystem* InSubsystem);
    void SetSuppressionSimulationSubsystem(UM2SuppressionSimulationSubsystem* InSubsystem);
#if WITH_DEV_AUTOMATION_TESTS
    void SetTestAutomaticTickEnabled(bool bEnabled) { bTestAutomaticTickEnabled = bEnabled; }
    void SetTestFixedStepObserver(FM2FixedStepTestObserver&& InObserver) { TestFixedStepObserver = MoveTemp(InObserver); }
    void ClearTestFixedStepObserver() { TestFixedStepObserver = nullptr; }
#endif
    void ClearNavigationController();
    void ClearTacticalDecisionSubsystem();
    void ClearCoordinationSubsystem();
    void ClearCombatSimulationSubsystem();
    void ClearMineSimulationSubsystem();
    void ClearUnitStateResolverSubsystem();
    void ClearSuppressionSimulationSubsystem();
    UM2NavigationController* GetNavigationController() const { return NavigationController; }
    UM2LocalPerceptionSubsystem* GetLocalObservationSubsystem() const { return LocalObservationSubsystem; }
    UM2TacticalDecisionSubsystem* GetTacticalDecisionSubsystem() const { return TacticalDecisionSubsystem; }
    UM2CombatSimulationSubsystem* GetCombatSimulationSubsystem() const { return CombatSimulationSubsystem; }
    UM2MineSimulationSubsystem* GetMineSimulationSubsystem() const { return MineSimulationSubsystem; }
    UM2TeamCoordinationSubsystem* GetCoordinationSubsystem() const { return CoordinationSubsystem; }
    UM2UnitStateResolverSubsystem* GetUnitStateResolverSubsystem() const { return UnitStateResolverSubsystem; }
    UM2SuppressionSimulationSubsystem* GetSuppressionSimulationSubsystem() const { return SuppressionSimulationSubsystem; }

private:
    struct FParticipantRuntimeState
    {
        FUnitSimulationSnapshot Previous;
        FUnitSimulationSnapshot Current;
    };

    UUnitModel* GetUnitModel() const;
    bool SampleSortedParticipants(TArray<FUnitSimulationSnapshot>& OutSamples) const;
    void ExecuteFixedStep();
    void BuildNoPolicyIntent(const FM2ParticipantDecisionInput& Input, FM2UnitDecisionIntent& OutIntent) const;
    uint32 ComputeSampledStateChecksum(const TArray<FUnitSimulationSnapshot>& Samples) const;
    uint32 ComputeIntentChecksum(const TArray<FM2UnitDecisionIntent>& Intents) const;
    uint64 ComputeTerminalStateChecksum() const;
    void SubmitIntent(FM2UnitDecisionIntent& Intent);
    void AppendDiagnostic(FM2FixedStepDiagnostic&& Diagnostic);
    void UpdateKeyEventHash(const FM2UnitDecisionIntent& Intent);
    void RefreshSummary();

    FM2FixedStepConfiguration Configuration;
    FM2FixedStepRunSummary Summary;
    FM2ParticipantDecisionPolicy ParticipantDecision;
    FM2FixedStepCompleted FixedStepCompleted;
    UPROPERTY(Transient)
    TObjectPtr<UM2NavigationController> NavigationController;
    UPROPERTY(Transient)
    TObjectPtr<UM2LocalPerceptionSubsystem> LocalObservationSubsystem;
    UPROPERTY(Transient)
    TObjectPtr<UM2TacticalDecisionSubsystem> TacticalDecisionSubsystem;
    UPROPERTY(Transient)
    TObjectPtr<UM2CombatSimulationSubsystem> CombatSimulationSubsystem;
    UPROPERTY(Transient)
    TObjectPtr<UM2MineSimulationSubsystem> MineSimulationSubsystem;
    UPROPERTY(Transient)
    TObjectPtr<UM2TeamCoordinationSubsystem> CoordinationSubsystem;
    UPROPERTY(Transient)
    TObjectPtr<UM2UnitStateResolverSubsystem> UnitStateResolverSubsystem;
    UPROPERTY(Transient)
    TObjectPtr<UM2SuppressionSimulationSubsystem> SuppressionSimulationSubsystem;
    TMap<FGuid, FParticipantRuntimeState> RuntimeStates;
    TArray<FGuid> SortedParticipantIds;
    TArray<FM2FixedStepDiagnostic> DiagnosticRing;
    uint32 RunSeed = 0;
    int32 StepIndex = 0;
    double SimulationTime = 0.0;
    double RenderAccumulator = 0.0;
    bool bRunning = false;
#if WITH_DEV_AUTOMATION_TESTS
    bool bTestAutomaticTickEnabled = true;
    FM2FixedStepTestObserver TestFixedStepObserver;
#endif
};
