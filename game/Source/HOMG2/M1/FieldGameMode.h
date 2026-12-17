#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2LocalPerception.h"
#include "M2/M2MineSimulation.h"
#include "M2/M2NavigationController.h"
#include "M2/M2TacticalDecision.h"
#include "M2/M2TeamCoordination.h"
#include "M2/M2UnitStateResolver.h"
#include "M2/M2SuppressionSimulation.h"
#include "FieldGameMode.generated.h"

class AFieldPlayerController;
class UFieldMatchSession;
struct FFieldMatchSnapshot;
struct FFieldRoundResultSnapshot;
enum class EFieldRoundWinner : uint8;
enum class EFieldRoundEndReason : uint8;
class AFieldBattalionMarker;
class AM2UnitMarker;
class AM2SceneService;
class AM2UnitPresentation;

USTRUCT(BlueprintType)
struct HOMG2_API FM2DefaultForceConfiguration
{
    GENERATED_BODY()

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Forces", meta = (ClampMin = "1.0"))
    float MaximumHealth = 100.f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Forces", meta = (ClampMin = "1.0"))
    float MemberSpacing = 500.f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Forces", meta = (ClampMin = "1.0"))
    float RankSpacing = 350.f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Forces", meta = (ClampMin = "1.0"))
    float DeploymentMemberSpacing = 650.f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Forces", meta = (ClampMin = "1.0"))
    float DeploymentRankSpacing = 350.f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Forces")
    FUnitEquipmentProfile VanguardEquipment;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Forces")
    FUnitEquipmentProfile OppositionEquipment;
};

UCLASS()
class HOMG2_API AFieldGameMode : public AGameModeBase
{
    GENERATED_BODY()

public:
    AFieldGameMode();

    virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
    virtual void PostLogin(APlayerController* NewPlayer) override;
    virtual void Logout(AController* Exiting) override;
    void SubmitFieldSpeed(AFieldPlayerController* Voter, uint8 Speed);
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UFUNCTION(BlueprintPure, Category="M1|Match")
    UFieldMatchSession* GetMatchSession() const { return MatchSession; }
    AFieldBattalionMarker* GetBattalionMarker() const { return BattalionMarker; }
    UUnitModel* GetUnitModel() const;
    UM2FixedStepSimulation* GetM2FixedStepSimulation() const;
    AM2SceneService* GetM2SceneService() const;
    UM2NavigationController* GetM2NavigationController() const;
    UM2LocalPerceptionSubsystem* GetM2LocalPerceptionSubsystem() const;
    UM2TacticalDecisionSubsystem* GetM2TacticalDecisionSubsystem() const;
    UM2CombatSimulationSubsystem* GetM2CombatSimulationSubsystem() const;
    UM2MineSimulationSubsystem* GetM2MineSimulationSubsystem() const;
    UM2TeamCoordinationSubsystem* GetM2TeamCoordinationSubsystem() const;
    UM2UnitStateResolverSubsystem* GetM2UnitStateResolverSubsystem() const;
    UM2SuppressionSimulationSubsystem* GetM2SuppressionSimulationSubsystem() const;
    AM2UnitPresentation* GetM2UnitPresentation() const { return M2UnitPresentation; }
    const FM2NavigationConfiguration& GetM2NavigationConfiguration() const { return M2NavigationConfiguration; }
    const FM2SuppressionConfiguration& GetM2SuppressionConfiguration() const { return M2SuppressionConfiguration; }
    const FM2DefaultForceConfiguration& GetM2DefaultForceConfiguration() const { return M2DefaultForces; }
    const TArray<TObjectPtr<AM2UnitMarker>>& GetM2UnitMarkers() const { return M2UnitMarkers; }
    const TArray<FGuid>& GetM2MemberIds() const { return M2MemberIds; }
    int32 GetM2MaxConcurrentCoverUsers() const { return M2MaxConcurrentCoverUsers; }
    int32 GetM2MaxConcurrentPeekUsers() const { return M2MaxConcurrentPeekUsers; }
    int32 GetM2MaxDistinctCoverClaims() const { return M2MaxDistinctCoverClaims; }
    int32 GetM2MaxDuplicateCoverClaims() const { return M2MaxDuplicateCoverClaims; }
    float GetM2MinimumObservedAllySpacing() const { return M2MinimumObservedAllySpacing; }
    int32 GetM2SpacingViolationSteps() const { return M2SpacingViolationSteps; }
    int32 GetM2MaxVisibleContactsPerStep() const { return M2MaxVisibleContactsPerStep; }
    float GetM2MinimumEnemyDistance() const { return M2MinimumEnemyDistance; }
    int32 GetM2UniqueCoverParticipants() const { return M2UniqueCoverParticipants.Num(); }
    int32 GetM2UniquePeekParticipants() const { return M2UniquePeekParticipants.Num(); }
    FString RestartOptions = TEXT("M2SingleRound");
    bool IsSingleRoundMode() const { return bSingleRoundMode; }
    void SetSelectedBattalionMarker(const FGuid& BattalionId);

    UFUNCTION(BlueprintCallable, Category = "M2|Presentation")
    void SetM2PresentationEnabled(bool bEnabled);

    UFUNCTION(BlueprintPure, Category = "M2|Presentation")
    bool IsM2PresentationEnabled() const;

    void SetM2FullMapDebugEnabled(bool bEnabled);
    bool IsM2FullMapDebugEnabled() const { return bSingleRoundMode && bM2FullMapDebugEnabled; }
#if WITH_DEV_AUTOMATION_TESTS
    void SetM2RoundResolutionEnabledForTest(bool bEnabled) { bM2RoundResolutionEnabled = bEnabled; }
#endif
    bool IsBattalionVisibleToObserver(const FGuid& BattalionId) const;
#if WITH_DEV_AUTOMATION_TESTS
    bool InitializeM2ForcesForTest(TOptional<uint32> ReplayGeneration = {});
    void ClearM2ForcesForTest();
#endif

private:
    void PublishFieldViews();
    TWeakObjectPtr<AFieldPlayerController> FieldSeats[2];
    FTimerHandle FieldPublishTimer;
    FDelegateHandle FrameSampleHandle;
    TSharedPtr<class FFrameGrabber> BattleGrabber;
    FString BattleFrameDirectory;
    int32 PendingBattleStep = INDEX_NONE;
    void DrainBattleFrames();
    TArray<double> FrameIntervals;
    double LastFrameTime = 0;
    uint8 ActiveSpeed = 1;
    uint8 PendingSpeed = 0;
    int32 Proposer = INDEX_NONE;
    double VoteDeadline = 0;
    bool bNetworkStarted = false;
    bool InitializeM2Forces();
    bool ConfigureM2FixedStepSimulation();
    bool StartM2FixedStepSimulation();
    void ClearM2Forces();
    void HandleMatchChanged();
    TSet<FGuid> RosterEntities;
    void SyncRosterEntities(const FFieldMatchSnapshot& Snapshot);
    void HandleM2UnitChanged(FGuid MemberId);
    void SampleM2Control();
    void HandleM2FixedStepCompleted();
    FFieldRoundResultSnapshot BuildM2RoundSummary() const;
    void SyncM2MemberConditions();
    void SyncM2BattalionOrders(const FFieldMatchSnapshot& Snapshot);

    UPROPERTY(Transient)
    TObjectPtr<UFieldMatchSession> MatchSession;

    UPROPERTY(Transient)
    TObjectPtr<AFieldBattalionMarker> BattalionMarker;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Forces", meta = (AllowPrivateAccess = "true"))
    FM2DefaultForceConfiguration M2DefaultForces;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Simulation", meta = (AllowPrivateAccess = "true"))
    FM2FixedStepConfiguration M2FixedStepConfiguration;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Navigation", meta = (AllowPrivateAccess = "true"))
    FM2NavigationConfiguration M2NavigationConfiguration;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Combat", meta = (AllowPrivateAccess = "true"))
    FM2CombatSimulationConfiguration M2CombatSimulationConfiguration;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Mine", meta = (AllowPrivateAccess = "true"))
    FM2MineSimulationConfiguration M2MineSimulationConfiguration;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Coordination", meta = (AllowPrivateAccess = "true"))
    FM2TeamCoordinationConfiguration M2TeamCoordinationConfiguration;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Unit State", meta = (AllowPrivateAccess = "true"))
    FM2UnitStateResolverConfiguration M2UnitStateResolverConfiguration;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Suppression", meta = (AllowPrivateAccess = "true"))
    FM2SuppressionConfiguration M2SuppressionConfiguration;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Round", meta = (ClampMin = "1.0", AllowPrivateAccess = "true"))
    float M2HeadquartersCaptureRadiusUU = 250.f;

    UPROPERTY(Transient)
    TArray<TObjectPtr<AM2UnitMarker>> M2UnitMarkers;

    UPROPERTY(Transient)
    TObjectPtr<AM2UnitPresentation> M2UnitPresentation;

    TArray<FGuid> M2MemberIds;
    void SyncFieldSites(const FFieldMatchSnapshot& Snapshot);
    TMap<FGuid, TWeakObjectPtr<AActor>> FieldSites;
    TArray<FGuid> MaterializedM2WireIds;
    TArray<FGuid> MaterializedM2MineIds;
    FDelegateHandle MatchChangedHandle;
    FDelegateHandle M2UnitChangedHandle;
    FDelegateHandle M2FixedStepCompletedHandle;
    FGuid MaterializedM2SkillSessionId;
    int32 MaterializedM2SkillRound = 0;
    int32 MaterializedM2SkillPreviewCount = 0;
    bool bMaterializedM2InDeployment = false;
    bool bSingleRoundMode = false;
    bool bM2ConditionsReady = false;
    bool bM2FullMapDebugEnabled = false;
    bool bM2RoundResolutionEnabled = true;
    int32 M2MaxConcurrentCoverUsers = 0;
    int32 M2MaxConcurrentPeekUsers = 0;
    int32 M2MaxDistinctCoverClaims = 0;
    int32 M2MaxDuplicateCoverClaims = 0;
    float M2MinimumObservedAllySpacing = TNumericLimits<float>::Max();
    int32 M2SpacingViolationSteps = 0;
    int32 M2MaxVisibleContactsPerStep = 0;
    float M2MinimumEnemyDistance = TNumericLimits<float>::Max();
    TSet<FGuid> M2UniqueCoverParticipants;
    TSet<FGuid> M2UniquePeekParticipants;
};
