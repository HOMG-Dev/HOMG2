#pragma once

#include "CoreMinimal.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2LocalPerception.h"
#include "Subsystems/WorldSubsystem.h"
#include "M2TacticalDecision.generated.h"

UENUM(BlueprintType)
enum class EM2BattalionOrderType : uint8
{
    Defend,
    Attack
};

UENUM(BlueprintType)
enum class EM2TacticalPreference : uint8
{
    Conservative,
    Aggressive
};

struct FM2ParticipantDecisionInput;
class UM2TeamCoordinationSubsystem;

struct HOMG2_API FM2BattalionOrder
{
    FGuid BattalionId;
    FVector TargetLocation = FVector::ZeroVector;
    EM2BattalionOrderType Type = EM2BattalionOrderType::Defend;
    EM2TacticalPreference Tactic = EM2TacticalPreference::Conservative;
    bool bUseFormationLanes = false;
};

struct HOMG2_API FM2TacticalConfiguration
{
    // A new action must beat the retained action by this normalized score margin.
    float SwitchMargin = 0.08f;
    // Shared with FM2NavigationConfiguration::ArrivalTolerance by AFieldGameMode.
    float OrderArrivalTolerance = 100.f;
    // Retain a feasible cover slot through brief contact and occlusion changes (2s at 20Hz).
    int32 CoverCommitSteps = 40;
    // Keeps members on distinct approach lanes as they converge on a battalion target.
    float OrderFormationSpacingUU = 400.f;
    // Keeps tactical goals and navigation inside one compact battalion-sized area.
    float SquadCohesionRadiusUU = 650.f;
    // Leaves room between the formation and the opposing frontline.
    float EnemyFrontlineStandoffUU = 250.f;
    int32 DecisionRingCapacity = 4096;
};

struct HOMG2_API FM2TacticalScoreComponent
{
    FString Name;
    float RawValue = 0.f;
    float Weight = 0.f;
    float Contribution = 0.f;
    FString Rationale;
};

struct HOMG2_API FM2TacticalActionEvaluation
{
    EM2LocalCandidateKind Action = EM2LocalCandidateKind::Hold;
    FVector GoalLocation = FVector::ZeroVector;
    FGuid RelatedMemberId;
    FGuid CoverId;
    bool bFeasible = false;
    bool bFromLocalCandidate = false;
    float EstimatedPathCost = 0.f;
    float Score = 0.f;
    FString CandidateReason;
    FString ScoreBreakdown;
    TArray<FM2TacticalScoreComponent> Components;
};

struct HOMG2_API FM2TacticalActionDecision
{
    bool bValid = false;
    int32 SelectedStep = INDEX_NONE;
    FGuid MemberId;
    FGuid BattalionId;
    FVector OrderTarget = FVector::ZeroVector;
    EM2BattalionOrderType OrderType = EM2BattalionOrderType::Defend;
    EM2TacticalPreference Tactic = EM2TacticalPreference::Conservative;
    bool bUseFormationLanes = false;
    EM2LocalCandidateKind Action = EM2LocalCandidateKind::Hold;
    FVector GoalLocation = FVector::ZeroVector;
    FGuid RelatedMemberId;
    FGuid CoverId;
    float Score = 0.f;
    float BestAlternativeScore = 0.f;
    FString Rationale;
    FString ScoreBreakdown;
    TArray<FM2TacticalActionEvaluation> Evaluations;
    TArray<FM2TacticalActionEvaluation> RejectedEvaluations;
};

struct HOMG2_API FM2TacticalParticipantState
{
    FM2TacticalActionDecision Current;
    FGuid CommittedCoverId;
    FVector CommittedCoverGoal = FVector::ZeroVector;
    int32 CoverCommitUntilStep = INDEX_NONE;
    int32 LastPeekStep = INDEX_NONE;
    bool bRequiresReselection = true;
};

struct HOMG2_API FM2TacticalDecisionEvent
{
    int32 StepIndex = 0;
    uint32 StepSeed = 0;
    FGuid MemberId;
    EM2LocalCandidateKind PreviousAction = EM2LocalCandidateKind::Hold;
    EM2LocalCandidateKind Action = EM2LocalCandidateKind::Hold;
    FVector GoalLocation = FVector::ZeroVector;
    FVector OrderTarget = FVector::ZeroVector;
    FGuid CoverId;
    EM2BattalionOrderType OrderType = EM2BattalionOrderType::Defend;
    EM2TacticalPreference Tactic = EM2TacticalPreference::Conservative;
    float PreviousScore = 0.f;
    float Score = 0.f;
    float BestOtherScore = 0.f;
    bool bChanged = false;
    bool bImmediateInvalidation = false;
    FString Detail;
};

UCLASS()
class HOMG2_API UM2TacticalDecisionSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    bool Configure(const FM2TacticalConfiguration& InConfiguration);
    bool IsConfigured() const;
    void ResetRun();
    void SetCoordinationSubsystem(UM2TeamCoordinationSubsystem* InSubsystem);
    UM2TeamCoordinationSubsystem* GetCoordinationSubsystem() const { return CoordinationSubsystem; }

    // Orders are already mapped to M2-owned types by the M1 boundary. Invalid/duplicate orders
    // are rejected atomically; a material change invalidates retained actions immediately.
    bool SetBattalionOrders(TConstArrayView<FM2BattalionOrder> InOrders, FString* OutDiagnostic = nullptr);
    void ClearBattalionOrders();
    const TArray<FM2BattalionOrder>& GetBattalionOrders() const { return Orders; }
    const FM2BattalionOrder* FindBattalionOrder(const FGuid& BattalionId) const;
    uint32 GetOrdersChecksum() const { return OrdersChecksum; }
    int32 GetOrdersRevision() const { return OrdersRevision; }

    void UpdateDecisions(int32 StepIndex, uint32 StepSeed,
        TConstArrayView<FUnitSimulationSnapshot> Samples,
        const TMap<FGuid, FM2LocalUnitObservation>& Observations);

    const FM2TacticalActionDecision* GetDecision(const FGuid& MemberId) const;
    const TMap<FGuid, FM2TacticalParticipantState>& GetParticipantStates() const { return ParticipantStates; }
    const TArray<FM2TacticalDecisionEvent>& GetDecisionEvents() const { return DecisionEvents; }
    FString GetDecisionTranscript() const;
    uint32 GetDecisionChecksum() const { return DecisionChecksum; }
    const FM2TacticalConfiguration& GetConfiguration() const { return Configuration; }

    static FString ActionKindText(EM2LocalCandidateKind Action);
    static uint32 ComputeOrdersChecksum(TConstArrayView<FM2BattalionOrder> InOrders);

#if WITH_DEV_AUTOMATION_TESTS
    void SetTestDecisionRingCapacity(int32 Capacity);
    void SetTestOrderPathOverride(bool bReachable, float PathCost);
    void ClearTestOrderPathOverride();
    static void SortEvaluationsForTest(TArray<FM2TacticalActionEvaluation>& Evaluations);
#endif

private:
    struct FEvaluationBuildResult
    {
        TArray<FM2TacticalActionEvaluation> Evaluations;
        TArray<FM2TacticalActionEvaluation> RejectedEvaluations;
        bool bHasBest = false;
        FM2TacticalActionEvaluation Best;
        FM2TacticalActionEvaluation Current;
        bool bCurrentValid = false;
        bool bRequiresImmediateSwitch = false;
        bool bRequiresRegroup = false;
        bool bCommittedGoalUnsafe = false;
        FString Detail;
    };

    void BuildEvaluations(const FM2ParticipantDecisionInput& Input, const FM2BattalionOrder& Order,
        const TMap<FGuid, FGuid>& ReservedCoverOwners, FEvaluationBuildResult& OutResult) const;
    void AddOrderAdvanceIfNeeded(const FM2ParticipantDecisionInput& Input, const FM2BattalionOrder& Order,
        TArray<FM2TacticalActionEvaluation>& OutEvaluations) const;
    bool QueryCommandTargetPath(const FVector& Start, const FVector& Goal, float& OutPathCost,
        FString& OutDiagnostic) const;
    FM2TacticalActionEvaluation EvaluateAction(const FM2ParticipantDecisionInput& Input,
        const FM2BattalionOrder& Order, EM2LocalCandidateKind Action, const FVector& Goal,
        const FM2LocalCandidate* SourceCandidate, const FGuid& RelatedMemberId, const FGuid& CoverId,
        bool bFromLocalCandidate) const;
    void AppendDecisionEvent(FM2TacticalDecisionEvent&& Event);

    FM2TacticalConfiguration Configuration;
    TArray<FM2BattalionOrder> Orders;
    TMap<FGuid, FM2TacticalParticipantState> ParticipantStates;
    TArray<FM2TacticalDecisionEvent> DecisionEvents;
    uint32 OrdersChecksum = 0;
    uint32 DecisionChecksum = 2166136261u;
    UPROPERTY(Transient)
    TObjectPtr<UM2TeamCoordinationSubsystem> CoordinationSubsystem;
    int32 OrdersRevision = 0;
    bool bConfigured = false;
#if WITH_DEV_AUTOMATION_TESTS
    bool bTestOrderPathOverrideSet = false;
    bool bTestOrderPathReachable = false;
    float TestOrderPathCost = 0.f;
#endif
};
