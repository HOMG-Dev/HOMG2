#pragma once

#include "CoreMinimal.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2SceneTypes.h"
#include "M2/M2TacticalDecision.h"
#include "Subsystems/WorldSubsystem.h"
#include "M2NavigationController.generated.h"

class AM2SceneService;

USTRUCT(BlueprintType)
struct HOMG2_API FM2NavigationConfiguration
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation", meta = (ClampMin = "1.0"))
    float MaxSpeedUUPerSecond = 420.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation", meta = (ClampMin = "1.0"))
    float AgentRadius = 35.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation", meta = (ClampMin = "0.0"))
    float SeparationPadding = 12.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation", meta = (ClampMin = "1.0"))
    float WaypointTolerance = 45.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation", meta = (ClampMin = "1.0"))
    float ArrivalTolerance = 100.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation", meta = (ClampMin = "100.0"))
    float SquadCohesionRadiusUU = 650.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation", meta = (ClampMin = "0.0"))
    float EnemyFrontlineStandoffUU = 250.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation")
    FVector ProjectionExtent = FVector(160.f, 160.f, 220.f);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation", meta = (ClampMin = "1"))
    int32 StallReplanSteps = 20;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation", meta = (ClampMin = "1"))
    int32 BlockedReplanSteps = 6;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation", meta = (ClampMin = "1"))
    int32 RepathCooldownSteps = 2;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "M2|Navigation", meta = (ClampMin = "0.05", ClampMax = "1.0"))
    float WireSpeedMultiplier = 0.35f;
};

UENUM()
enum class EM2NavigationEventKind : uint8
{
    PathBuilt,
    PathRejected,
    PathReplaced,
    Blocked,
    Waiting,
    Arrived,
    WireSlowdown
};

struct FM2NavigationEvent
{
    int32 StepIndex = 0;
    FGuid MemberId;
    EM2NavigationEventKind Kind = EM2NavigationEventKind::Waiting;
    uint32 PreviousPathFingerprint = 0;
    uint32 NewPathFingerprint = 0;
    int32 PathPointCount = 0;
    FVector GoalLocation = FVector::ZeroVector;
    FString Detail;
    TArray<FVector> PathPoints;
};

struct FM2NavigationParticipantState
{
    TArray<FVector> PathPoints;
    int32 NextPathPointIndex = INDEX_NONE;
    FVector GoalLocation = FVector::ZeroVector;
    uint32 PathFingerprint = 0;
    int32 LastPlannedStep = INDEX_NONE;
    int32 NoProgressSteps = 0;
    FVector LastMoveDirection = FVector::ZeroVector;
    int32 LastMoveStep = INDEX_NONE;
    int32 ReverseStartStep = INDEX_NONE;
    int32 ReverseLastStep = INDEX_NONE;
    int32 BlockedSteps = 0;
    int32 ReplanCount = 0;
    float BestDistanceToWaypoint = 0.f;
    int32 WireSlowdownSteps = 0;
    bool bInWireCost = false;
    bool bHasPath = false;
    bool bArrived = false;
    int32 LastPressureGoalRevision = INDEX_NONE;
};

struct FM2NavigationRunSummary
{
    int32 DecisionCount = 0;
    int32 PathBuildCount = 0;
    int32 PathRejectionCount = 0;
    int32 PathReplacementCount = 0;
    int32 StallReplanCount = 0;
    int32 BlockedDecisionCount = 0;
    int32 WaitingDecisionCount = 0;
    int32 ArrivalCount = 0;
    int32 EventLogCount = 0;
    int32 WireSlowdownDecisionCount = 0;
};

// M2 navigation is a fixed-step policy. It only emits intents; UM2FixedStepSimulation
// remains the sole writer to Mass.
UCLASS()
class HOMG2_API UM2NavigationController : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    bool Configure(AM2SceneService* InSceneService, const FM2NavigationConfiguration& InConfiguration,
        float InFixedStepSeconds);
    void ResetRun();
    bool IsConfigured() const { return SceneService.IsValid() && FixedStepSeconds > 0.f; }

    void BuildDecisionIntent(const FM2ParticipantDecisionInput& Input, FM2UnitDecisionIntent& OutIntent);

    const FM2NavigationConfiguration& GetConfiguration() const { return Configuration; }
    const FM2NavigationRunSummary& GetRunSummary() const { return Summary; }
    const TArray<FM2NavigationEvent>& GetEvents() const { return EventLog; }
    bool GetParticipantState(const FGuid& MemberId, FM2NavigationParticipantState& OutState) const;
    FString GetEventTranscript() const;
    static uint32 ComputePathFingerprint(const TArray<FVector>& Points);

#if WITH_DEV_AUTOMATION_TESTS
    void SetTestTeamGoalOverride(EUnitTeam Team, const FVector& Goal);
    void ClearTestTeamGoalOverrides();
    void SetTestPathQueriesEnabled(bool bEnabled) { bTestPathQueriesEnabled = bEnabled; }
#endif

private:
    struct FPathSearchResult
    {
        TArray<FVector> Points;
        uint32 Fingerprint = 0;
        bool bSuccess = false;
        FString Detail;
    };

    bool ResolveGoalForTeam(EUnitTeam Team, FVector& OutGoal) const;
    FVector ResolveParticipantGoal(const FM2ParticipantDecisionInput& Input, const FVector& TeamGoal) const;
    bool FindPath(const FVector& Start, const FVector& Goal, FPathSearchResult& OutResult);
    bool ProjectCandidate(const FVector& Candidate, FVector& OutProjected) const;
    bool SweepCandidate(const FVector& Start, const FVector& End) const;
    bool IsNeighborClear(const FGuid& MemberId, const FVector& Candidate,
        const TConstArrayView<FUnitSimulationSnapshot>& Samples, float& OutClearance,
        FGuid& OutNearestId) const;
    bool PreparePath(FM2NavigationParticipantState& State, const FM2ParticipantDecisionInput& Input,
        const FVector& Goal, bool bForceReplan, FString& OutDetail);
    FVector ChooseDesiredDirection(const FM2ParticipantDecisionInput& Input,
        FM2NavigationParticipantState& State) const;
    float ComputeWireSpeedMultiplier(const FVector& SegmentStart, const FVector& SegmentEnd) const;
    void RecordEvent(int32 StepIndex, const FGuid& MemberId, EM2NavigationEventKind Kind,
        uint32 PreviousPathFingerprint, uint32 NewPathFingerprint,
        const FM2NavigationParticipantState& State, const FString& Detail);

    TWeakObjectPtr<AM2SceneService> SceneService;
    FM2NavigationConfiguration Configuration;
    float FixedStepSeconds = 0.f;
    TMap<FGuid, FM2NavigationParticipantState> ParticipantStates;
#if WITH_DEV_AUTOMATION_TESTS
    TMap<EUnitTeam, FVector> TestTeamGoalOverrides;
    bool bTestPathQueriesEnabled = true;
#endif
    TArray<FM2NavigationEvent> EventLog;
    FM2NavigationRunSummary Summary;
};
