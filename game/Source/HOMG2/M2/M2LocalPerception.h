#pragma once

#include "CoreMinimal.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2SceneTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "M2LocalPerception.generated.h"

class AM2SceneService;

enum class EM2LocalCandidateKind : uint8
{
    Hold,
    Advance,
    ApproachVisibleThreat,
    SeekCover,
    Disengage,
    PeekFromCover
};

struct HOMG2_API FM2LocalObservedMember
{
    FGuid MemberId;
    FGuid BattalionId;
    EUnitTeam Team = EUnitTeam::Neutral;
    FVector Location = FVector::ZeroVector;
    float Distance = 0.f;
};

struct HOMG2_API FM2LocalEnemyObservation
{
    FM2LocalObservedMember Member;
    bool bVisible = false;
    bool bSharedByAlly = false;
    int32 LastSeenStep = INDEX_NONE;
    FGuid BlockingSceneId;
    FString BlockingActorName;
    FString Reason;
};

struct HOMG2_API FM2LocalCandidate
{
    EM2LocalCandidateKind Kind = EM2LocalCandidateKind::Hold;
    FVector Location = FVector::ZeroVector;
    FGuid RelatedMemberId;
    FGuid CoverId;
    float PathCost = 0.f;
    bool bFeasible = false;
    bool bNavigationProjected = false;
    bool bCompletePath = false;
    FString Reason;
    FString CoverageDiagnostic;
};

struct HOMG2_API FM2LocalCoverDiagnostic
{
    FGuid CoverId;
    FVector CoverLocation = FVector::ZeroVector;
    FVector ApproachLocation = FVector::ZeroVector;
    float DistanceFromObserver = 0.f;
    EM2CoverCandidateStatus Status = EM2CoverCandidateStatus::Inactive;
    FString Reason;
};

struct HOMG2_API FM2LocalUnitObservation
{
    int32 StepIndex = 0;
    FGuid ObserverId;
    FGuid BattalionId;
    EUnitTeam Team = EUnitTeam::Neutral;
    FVector ObserverLocation = FVector::ZeroVector;
    float ObservationRadius = 0.f;
    bool bSceneBacked = false;
    bool bHasExpectedThreatDirection = false;
    bool bHasLocalOccludedThreat = false;
    FVector ExpectedThreatLocation = FVector::ZeroVector;
    int32 PotentialCoverCount = 0;
    int32 FiringPositionCount = 0;
    int32 FiringPositionInRangeCount = 0;
    int32 AtProtectedApproachCount = 0;
    FString CoverageDiagnostic;
    TArray<FM2LocalEnemyObservation> EnemyObservations;
    // Direct per-unit LOS results stay separate from battalion-shared current contacts.
    TArray<FM2LocalObservedMember> LocallyVisibleEnemies;
    // Current enemy contacts seen by any living member of this battalion.
    TArray<FM2LocalObservedMember> VisibleEnemies;
    TArray<FM2LocalObservedMember> Allies;
    TArray<FM2LocalCandidate> Candidates;
    TArray<FM2LocalCoverDiagnostic> CoverDiagnostics;
};

UCLASS()
class HOMG2_API UM2LocalPerceptionSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    virtual void Tick(float DeltaTime) override;
    virtual bool IsTickable() const override { return bDebugDrawingEnabled && Observations.Num() > 0; }
    virtual TStatId GetStatId() const override;

    bool Configure(AM2SceneService* InSceneService, float InObservationRadius = 3500.f,
        float InMaxCoverSearchDistance = 3000.f, float InAdvanceDistance = 500.f,
        float InDisengageDistance = 600.f, float InContactRelayRadius = 1200.f);
    void ResetObservations();
    bool IsConfigured() const
    {
        return SceneService.IsValid() &&
            FMath::IsFinite(ObservationRadius) && ObservationRadius > 0.f &&
            FMath::IsFinite(MaxCoverSearchDistance) && MaxCoverSearchDistance > 0.f &&
            FMath::IsFinite(AdvanceDistance) && AdvanceDistance > 0.f &&
            FMath::IsFinite(DisengageDistance) && DisengageDistance > 0.f &&
            FMath::IsFinite(ContactRelayRadius) && ContactRelayRadius > 0.f &&
            ContactRelayRadius <= ObservationRadius;
    }

    // Called once per fixed simulation step with the authoritative pre-decision sample.
    void UpdateObservations(int32 StepIndex, TConstArrayView<FUnitSimulationSnapshot> Samples);

    const FM2LocalUnitObservation* GetObservation(const FGuid& MemberId) const;
    const TMap<FGuid, FM2LocalUnitObservation>& GetObservations() const { return Observations; }
    int32 Num() const { return Observations.Num(); }

    void SetDebugDrawingEnabled(bool bEnabled);
    void ToggleDebugDrawing();
    bool IsDebugDrawingEnabled() const { return bDebugDrawingEnabled; }
#if WITH_DEV_AUTOMATION_TESTS
    int32 GetDebugDrawTickCount() const { return DebugDrawTickCount; }
    void ResetDebugDrawTickCount() { DebugDrawTickCount = 0; }
#endif

private:
    struct FLastKnownEnemyContact
    {
        FVector Location = FVector::ZeroVector;
        int32 LastSeenStep = INDEX_NONE;
        FGuid ReporterId;
    };

    void BuildCandidates(FM2LocalUnitObservation& Observation,
        TConstArrayView<FUnitSimulationSnapshot> Samples) const;
    bool QueryNavigationCoverage(const FVector& Start, const FVector& End, FVector& OutProjectedEnd,
        bool& bOutProjected, bool& bOutCompletePath, float& OutPathCost, FString& OutDiagnostic) const;
    void AddCandidate(FM2LocalUnitObservation& Observation, EM2LocalCandidateKind Kind,
        const FVector& Location, bool bFeasible, const FString& Reason, const FGuid& RelatedMemberId = FGuid(),
        const FGuid& CoverId = FGuid(), bool bNavigationProjected = false, bool bCompletePath = false,
        const FString& CoverageDiagnostic = FString(), float PathCost = 0.f) const;
    void DrawDebugObservations() const;

    TWeakObjectPtr<AM2SceneService> SceneService;
    TMap<FGuid, FM2LocalUnitObservation> Observations;
    TMap<FGuid, TMap<FGuid, FLastKnownEnemyContact>> LastKnownContactsByObserver;
    TMap<FGuid, TMap<FGuid, FLastKnownEnemyContact>> LastKnownAllyContactsByObserver;
    float ObservationRadius = 3500.f;
    float MaxCoverSearchDistance = 3000.f;
    float AdvanceDistance = 500.f;
    float DisengageDistance = 600.f;
    float ContactRelayRadius = 1200.f;
    bool bDebugDrawingEnabled = false;
#if WITH_DEV_AUTOMATION_TESTS
    int32 DebugDrawTickCount = 0;
#endif
};
