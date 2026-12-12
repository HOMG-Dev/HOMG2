#pragma once

#include "CoreMinimal.h"
#include "Framework/Simulation/UnitFragments.h"
#include "M2SceneTypes.generated.h"

UENUM(BlueprintType)
enum class EM2SceneTeam : uint8
{
    Vanguard,
    Opposition,
    Neutral
};

USTRUCT(BlueprintType)
struct FM2SpawnPointSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FGuid Id;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    EM2SceneTeam Team = EM2SceneTeam::Neutral;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FVector Location = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FString Label;
};

USTRUCT(BlueprintType)
struct FM2TargetSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FGuid Id;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    EM2SceneTeam Team = EM2SceneTeam::Neutral;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FVector Location = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FString Label;
};

USTRUCT(BlueprintType)
struct FM2BlockerSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FGuid Id;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FVector Location = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FVector Extent = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FString Label;
};

USTRUCT(BlueprintType)
struct FM2CoverSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FGuid Id;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FVector Location = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FVector CoverLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bAvailable = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FString Label;
};

USTRUCT(BlueprintType)
struct FM2RouteSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FGuid Id;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bAlternateRoute = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    TArray<FVector> Points;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FString Label;
};

USTRUCT(BlueprintType)
struct FM2WireSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FGuid Id;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FVector Location = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FRotator Rotation = FRotator::ZeroRotator;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FVector Extent = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    float TraversalCostMultiplier = 1.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bAvailable = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FString Label;
};

UENUM(BlueprintType)
enum class EM2MineKind : uint8
{
	AntiPersonnel,
	AntiTank
};

USTRUCT(BlueprintType)
struct FM2MineSnapshot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
	FGuid Id;

	UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
	EM2MineKind Kind = EM2MineKind::AntiPersonnel;

	UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
	FVector Location = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
	float TriggerRadius = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
	EUnitTeam OwnerTeam = EUnitTeam::Neutral;

	UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
	bool bConsumed = false;

	UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
	FString Label;
};

USTRUCT(BlueprintType)
struct FM2SceneCompositionSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    TArray<FM2SpawnPointSnapshot> SpawnPoints;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    TArray<FM2TargetSnapshot> Targets;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    TArray<FM2BlockerSnapshot> Blockers;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    TArray<FM2CoverSnapshot> Covers;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    TArray<FM2RouteSnapshot> Routes;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    TArray<FM2WireSnapshot> Wires;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    TArray<FM2MineSnapshot> Mines;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    int32 DebugMarkerCount = 0;
};

USTRUCT(BlueprintType)
struct FM2CoverCandidateSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FGuid Id;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FVector CoverLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    float DistanceFromObserver = 0.f;
};

USTRUCT(BlueprintType)
struct FM2SceneLineOfSightResult
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bBlocked = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FGuid BlockingSceneId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FString BlockingActorName;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    FVector ImpactPoint = FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct FM2SceneValidationResult
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bCompositionComplete = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bVanguardTargetReachable = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bOppositionTargetReachable = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bAlternateRouteReachable = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bDirectLineOfSightBlocked = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bValidationCoverCandidatePresent = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bLineOfSightUnblockedAfterCoverRemoved = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    bool bValidationCoverCandidateRemoved = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Scene")
    TArray<FString> Failures;

    bool Succeeded() const
    {
        return bCompositionComplete && bVanguardTargetReachable && bOppositionTargetReachable &&
            bAlternateRouteReachable && bDirectLineOfSightBlocked && bValidationCoverCandidatePresent &&
            bLineOfSightUnblockedAfterCoverRemoved && bValidationCoverCandidateRemoved && Failures.IsEmpty();
    }
};

UENUM(BlueprintType)
enum class EM2CoverCandidateStatus : uint8
{
    Candidate,
    Inactive,
    Occupied,
    InvalidGeometry,
    DistanceExceeded,
    NavigationUnavailable,
    ProjectionFailed,
    PathFailed,
    LosNotBlocked
};

USTRUCT(BlueprintType)
struct FM2CoverApproachCandidateSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    FGuid CoverId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    FVector CoverLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    FVector ApproachLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    FVector FiringLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    bool bHasFiringLocation = false;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    float DistanceFromObserver = 0.f;
};

USTRUCT(BlueprintType)
struct FM2CoverCandidateDiagnosticSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    FGuid CoverId;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    FVector CoverLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    FVector ApproachLocation = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    float DistanceFromObserver = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    EM2CoverCandidateStatus Status = EM2CoverCandidateStatus::Inactive;

    UPROPERTY(BlueprintReadOnly, Category = "M2|Perception")
    FString Reason;
};