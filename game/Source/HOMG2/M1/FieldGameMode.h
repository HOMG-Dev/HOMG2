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

class UFieldMatchSession;
struct FFieldMatchSnapshot;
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
    float MemberSpacing = 180.f;

    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "M2|Forces", meta = (ClampMin = "1.0"))
    float RankSpacing = 180.f;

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
    const FM2SuppressionConfiguration& GetM2SuppressionConfiguration() const { return M2SuppressionConfiguration; }
    const FM2DefaultForceConfiguration& GetM2DefaultForceConfiguration() const { return M2DefaultForces; }
    const TArray<TObjectPtr<AM2UnitMarker>>& GetM2UnitMarkers() const { return M2UnitMarkers; }
    const TArray<FGuid>& GetM2MemberIds() const { return M2MemberIds; }
    bool IsSingleRoundMode() const { return bSingleRoundMode; }
    void SetSelectedBattalionMarker(const FGuid& BattalionId);

    UFUNCTION(BlueprintCallable, Category = "M2|Presentation")
    void SetM2PresentationEnabled(bool bEnabled);

    UFUNCTION(BlueprintPure, Category = "M2|Presentation")
    bool IsM2PresentationEnabled() const;

    void SetM2FullMapDebugEnabled(bool bEnabled);
    bool IsM2FullMapDebugEnabled() const { return bSingleRoundMode && bM2FullMapDebugEnabled; }
    bool IsBattalionVisibleToObserver(const FGuid& BattalionId) const;
#if WITH_DEV_AUTOMATION_TESTS
    bool InitializeM2ForcesForTest();
    void ClearM2ForcesForTest();
#endif

private:
    bool InitializeM2Forces();
    bool ConfigureM2FixedStepSimulation();
    bool StartM2FixedStepSimulation();
    void ClearM2Forces();
    void HandleMatchChanged();
    void HandleM2UnitChanged(FGuid MemberId);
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

    UPROPERTY(Transient)
    TArray<TObjectPtr<AM2UnitMarker>> M2UnitMarkers;

    UPROPERTY(Transient)
    TObjectPtr<AM2UnitPresentation> M2UnitPresentation;

    TArray<FGuid> M2MemberIds;
    TArray<FGuid> MaterializedM2WireIds;
    TArray<FGuid> MaterializedM2MineIds;
    FDelegateHandle MatchChangedHandle;
    FDelegateHandle M2UnitChangedHandle;
    FGuid MaterializedM2SkillSessionId;
    int32 MaterializedM2SkillRound = 0;
    int32 MaterializedM2SkillPreviewCount = 0;
    bool bMaterializedM2InDeployment = false;
    bool bSingleRoundMode = false;
    bool bM2ConditionsReady = false;
    bool bM2FullMapDebugEnabled = false;
};
