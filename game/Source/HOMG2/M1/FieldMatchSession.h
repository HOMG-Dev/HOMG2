#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "TimerManager.h"
#include "FieldMatchSession.generated.h"

UENUM(BlueprintType)
enum class EFieldMatchPhase : uint8
{
	Deployment,
	Spectating,
	Settlement
};

UENUM(BlueprintType)
enum class EFieldUnitCondition : uint8
{
	Healthy,
	Wounded,
	Critical,
	Incapacitated
};

HOMG2_API FText FieldUnitConditionDisplayName(EFieldUnitCondition Condition);

UENUM(BlueprintType)
enum class EFieldEquipmentSlot : uint8
{
	PrimarySpecialization,
	SecondarySpecialization
};

UENUM(BlueprintType)
enum class EFieldSkillType : uint8
{
	None,
	Trench,
	Wire,
	AntiPersonnelMine,
	AntiTankMine,
	AirSupport
};

UENUM(BlueprintType)
enum class EFieldCommandCode : uint8
{
	Success,
	NoActiveMatch,
	WrongPhase,
	InvalidAmount,
	InsufficientGold,
	InvalidTarget,
	NoSkillSelection,
	InvalidBattalion,
	InvalidMember,
	CapacityExceeded,
	NoTargetSelection,
	OfferUnavailable,
	EquipmentUnavailable,
	EmptyEquipmentSlot
};

UENUM(BlueprintType)
enum class EFieldBattalionOrderType : uint8
{
	Defend,
	Attack
};

UENUM(BlueprintType)
enum class EFieldBattalionTactic : uint8
{
	Conservative,
	Aggressive
};


UENUM(BlueprintType)
enum class EFieldRoundWinner : uint8
{
    None,
    Draw,
    Vanguard,
    Opposition
};

UENUM(BlueprintType)
enum class EFieldRoundEndReason : uint8
{
    None,
    HeadquartersCaptured,
    SimultaneousHeadquartersCapture,
    AllMembersIncapacitated,
    MutualIncapacitation,
    TimeLimit
};

USTRUCT(BlueprintType)
struct HOMG2_API FFieldRoundResultSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly) bool bIsSet = false;
    UPROPERTY(BlueprintReadOnly) bool bSummaryFinalized = false;
    UPROPERTY(BlueprintReadOnly) EFieldRoundWinner Winner = EFieldRoundWinner::None;
    UPROPERTY(BlueprintReadOnly) EFieldRoundEndReason EndReason = EFieldRoundEndReason::None;
    UPROPERTY(BlueprintReadOnly) int32 FixedSteps = 0;
    UPROPERTY(BlueprintReadOnly) int32 Projectiles = 0;
    UPROPERTY(BlueprintReadOnly) int32 DirectHits = 0;
    UPROPERTY(BlueprintReadOnly) int32 DirectMisses = 0;
    UPROPERTY(BlueprintReadOnly) int32 VanguardIncapacitated = 0;
    UPROPERTY(BlueprintReadOnly) int32 OppositionIncapacitated = 0;
    UPROPERTY(BlueprintReadOnly) int32 VanguardSurvivors = 0;
    UPROPERTY(BlueprintReadOnly) int32 OppositionSurvivors = 0;
    UPROPERTY(BlueprintReadOnly) float VanguardOrderProgressUU = 0.f;
    UPROPERTY(BlueprintReadOnly) float OppositionOrderProgressUU = 0.f;
};

USTRUCT(BlueprintType)
struct FFieldCommandResult
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) EFieldCommandCode Code = EFieldCommandCode::Success;
	UPROPERTY(BlueprintReadOnly) FText Reason;
	bool Succeeded() const { return Code == EFieldCommandCode::Success; }
};

USTRUCT(BlueprintType)
struct FFieldEquipmentSnapshot
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FGuid Id;
	UPROPERTY(BlueprintReadOnly) FName Kind;
	UPROPERTY(BlueprintReadOnly) FName Specialization;
	UPROPERTY(BlueprintReadOnly) int32 Price = 0;
	UPROPERTY(BlueprintReadOnly) int32 Level = 1;
	UPROPERTY(BlueprintReadOnly) int32 UpgradeCost = 0;
};

USTRUCT(BlueprintType)
struct FFieldMemberSnapshot
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FGuid Id;
	int32 TransitLane = 0;
	UPROPERTY(BlueprintReadOnly) EFieldUnitCondition Condition = EFieldUnitCondition::Healthy;
	UPROPERTY(BlueprintReadOnly) bool bHasPrimarySpecialization = false;
	UPROPERTY(BlueprintReadOnly) FFieldEquipmentSnapshot PrimarySpecialization;
	UPROPERTY(BlueprintReadOnly) bool bHasSecondarySpecialization = false;
	UPROPERTY(BlueprintReadOnly) FFieldEquipmentSnapshot SecondarySpecialization;
};

struct HOMG2_API FFieldMemberConditionUpdate
{
	FGuid MemberId;
	EFieldUnitCondition Condition = EFieldUnitCondition::Healthy;
};

USTRUCT(BlueprintType)
struct FFieldBattalionSnapshot
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FGuid Id;
	UPROPERTY(BlueprintReadOnly) int32 Level = 1;
	UPROPERTY(BlueprintReadOnly) int32 UpgradeCost = 0;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldMemberSnapshot> Members;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldMemberSnapshot> EnRouteMembers;
	UPROPERTY(BlueprintReadOnly) FText Name;
	UPROPERTY(BlueprintReadOnly) EFieldUnitCondition Condition = EFieldUnitCondition::Healthy;
	UPROPERTY(BlueprintReadOnly) FVector Location = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly) int32 Capacity = 9;
};

USTRUCT(BlueprintType)
struct FFieldEquipmentShopOfferSnapshot
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FGuid Id;
	UPROPERTY(BlueprintReadOnly) FName Kind;
	UPROPERTY(BlueprintReadOnly) FName Specialization;
	UPROPERTY(BlueprintReadOnly) int32 Price = 0;
	UPROPERTY(BlueprintReadOnly) bool bSold = false;
};

enum class EFieldEconomyOutcome : uint8 { Neutral, Advantage, Disadvantage };

struct FFieldEconomy
{
	TArray<FFieldEquipmentShopOfferSnapshot> Pool;
	TArray<int32> BattalionCosts, EquipmentCosts;
	int32 Slots = 0, Cursor = 0, StartingGold = 0, RefreshCost = 0;
	int32 Neutral = 0, Advantage = 0, Disadvantage = 0, Step = 0, Cap = 0;
	TOptional<EFieldEconomyOutcome> Pending;
	bool Load(uint32 Seed);
	void Deal(struct FFieldMatchSnapshot& Snapshot);
	void Pay(struct FFieldMatchSnapshot& Snapshot);
};

USTRUCT(BlueprintType)
struct FFieldIntelSnapshot
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FVector Location = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly) FText Label;
	UPROPERTY(BlueprintReadOnly) FGuid SubjectId;
	UPROPERTY(BlueprintReadOnly) bool bLastKnown = false;
};

USTRUCT(BlueprintType)
struct FFieldSkillPreview
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) EFieldSkillType Type = EFieldSkillType::None;
	UPROPERTY(BlueprintReadOnly) FVector Location = FVector::ZeroVector;
	// Stable identity shared by materialized scene actors and HUD consumed state.
	UPROPERTY(BlueprintReadOnly) FGuid StableId;
	UPROPERTY(BlueprintReadOnly) bool bRemoved = false;
};

USTRUCT(BlueprintType)
struct FFieldBattalionOrderSnapshot
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FGuid BattalionId;
	UPROPERTY(BlueprintReadOnly) FVector TargetLocation = FVector::ZeroVector;
	UPROPERTY(BlueprintReadOnly) EFieldBattalionOrderType Type = EFieldBattalionOrderType::Defend;
	UPROPERTY(BlueprintReadOnly) EFieldBattalionTactic Tactic = EFieldBattalionTactic::Conservative;
};

// Authority-only grid. Each side accumulates presence independently.
struct FFieldControlGrid
{
    static constexpr int32 Columns = 20, Rows = 12, CellSize = 500;
    static constexpr int32 Threshold = 2, Maximum = 6;
    FIntPoint Scores[Rows * Columns];
    FFieldControlGrid() { for (auto& Score : Scores) Score = FIntPoint::ZeroValue; }
    static int32 Cell(const FVector& Location);
    void Sample(TConstArrayView<FVector> Allies, TConstArrayView<FVector> Rivals);
    bool Owns(int32 Index, bool bEast) const;
    TArray<FVector> ProjectEdges(bool bEast) const;
};

// A value copy: changing it never changes the session.
USTRUCT(BlueprintType)
struct FFieldMatchSnapshot
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly) FGuid SessionId;
	UPROPERTY(BlueprintReadOnly) int32 Round = 1;
	UPROPERTY(BlueprintReadOnly) EFieldMatchPhase Phase = EFieldMatchPhase::Deployment;
	UPROPERTY(BlueprintReadOnly) int32 Gold = 0;
	UPROPERTY(BlueprintReadOnly) int32 RefreshCost = 0;
	UPROPERTY(BlueprintReadOnly) int32 LastIncome = 0;
	UPROPERTY(BlueprintReadOnly) int32 LossBonus = 0;
	UPROPERTY(BlueprintReadOnly) int32 SecondsRemaining = 45;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldBattalionSnapshot> Battalions;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldMemberSnapshot> AvailableMembers;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldMemberSnapshot> EvacuatingMembers;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldEquipmentSnapshot> Inventory;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldEquipmentShopOfferSnapshot> EquipmentShopOffers;
	UPROPERTY(BlueprintReadOnly) FText EquipmentShopMessage;
	UPROPERTY(BlueprintReadOnly) bool bEquipmentShopMessageIsError = false;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldIntelSnapshot> VisibleIntel;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldIntelSnapshot> HistoricalIntel;
	UPROPERTY(BlueprintReadOnly) TArray<FVector> Frontline;
	// Disconnected pairs, not a polyline: never bridge unknown rows.
    UPROPERTY(BlueprintReadOnly) TArray<FVector> OwnFrontEdges;
    UPROPERTY(BlueprintReadOnly) bool bSampleMap = false;
    UPROPERTY(BlueprintReadOnly) int32 FrontlineSample = 0;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldSkillPreview> SkillPreviews;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldBattalionOrderSnapshot> CommittedBattalionOrders;
	UPROPERTY(BlueprintReadOnly) TArray<FFieldBattalionOrderSnapshot> DraftBattalionOrders;
	UPROPERTY(BlueprintReadOnly) FGuid TargetSelectionBattalionId;
	UPROPERTY(BlueprintReadOnly) bool bDetailsAuthorized = true;
    UPROPERTY(BlueprintReadOnly) FFieldRoundResultSnapshot RoundResult;
};

DECLARE_MULTICAST_DELEGATE(FFieldMatchChanged);
DECLARE_MULTICAST_DELEGATE(FFieldMatchClockChanged);

// Owned by the field GameMode; never persisted across battlefield loads.
UCLASS()
class HOMG2_API UFieldMatchSession : public UObject
{
	GENERATED_BODY()
public:
	bool SubmitEconomyOutcome(int32 Round, EFieldEconomyOutcome Outcome);
	FFieldCommandResult UpgradeEquipment(const FGuid& ItemId, int32 ExpectedLevel);

	void InitializeFixture(bool bIncludeOpposingBattalion = false);

	UFUNCTION(BlueprintPure, Category="M1|Match")
	FFieldMatchSnapshot GetSnapshot() const { return State; }
	// Replaces M2's current observer-projected contacts with validated known enemy information.
	bool SetM2VisibleIntel(const TArray<FFieldIntelSnapshot>& InIntel);

	FFieldMatchChanged& OnChanged() { return Changed; }
	FFieldMatchClockChanged& OnClockChanged() { return ClockChanged; }
	// Phase durations must be positive and total at most 120 seconds.
	bool ConfigureAndStartClock(UWorld* World, float DeploymentSeconds = 45.0f,
		float SpectatingSeconds = 45.0f, float SettlementSeconds = 5.0f, bool bSingleRound = false,
        bool bSimulationTimedSpectating = false);
    void UpdateSimulationTimedSpectatingClock(int32 RemainingFixedSteps, float FixedStepSeconds);
    bool IsSimulationTimedSpectating() const { return bSimulationTimedSpectating; }
	void StopClock();
	bool IsSingleRound() const { return bSingleRoundMode; }
	bool IsMatchComplete() const { return bMatchComplete; }
    bool HasRoundResult() const { return State.RoundResult.bIsSet; }
    bool SetRoundResult(EFieldRoundWinner Winner, EFieldRoundEndReason Reason,
        const FFieldRoundResultSnapshot& Summary);
	bool IsClockRunning() const;
	float GetConfiguredDuration(EFieldMatchPhase Phase) const;
	UFUNCTION(BlueprintCallable, Category="M1|Match")
	bool Ready();

	// Fixture-only mutations for the D1 isolation test, unavailable to runtime commands.
#if WITH_DEV_AUTOMATION_TESTS
	bool SetGold(int32 Gold);
	bool RemoveEquipment(const FGuid& EquipmentId);
	bool SetTestCommittedBattalionOrder(const FGuid& BattalionId, const FVector& Location);
	bool SetTestMatchPhase(EFieldMatchPhase Phase);
	void ResetFixtureForTest(bool bIncludeOpposingBattalion, TOptional<uint32> ReplayGeneration = {});
#endif

	// Shared phase gate for deployment operations; check before any mutation.
	FFieldCommandResult ValidateDeploymentCommand() const;
#if WITH_DEV_AUTOMATION_TESTS
	FFieldCommandResult SpendTestGold(int32 Amount);
#endif
	UFUNCTION(BlueprintCallable, Category="M1|Upgrade")
	FFieldCommandResult UpgradeBattalion(const FGuid& BattalionId);
	UFUNCTION(BlueprintCallable, Category="M1|Shop")
	FFieldCommandResult RefreshEquipmentShop();
	UFUNCTION(BlueprintCallable, Category="M1|Shop")
	FFieldCommandResult PurchaseEquipmentShopOffer(const FGuid& OfferId);
	UFUNCTION(BlueprintCallable, Category="M1|Equipment")
	FFieldCommandResult EquipEquipmentToMember(const FGuid& BattalionId, const FGuid& MemberId,
		EFieldEquipmentSlot Slot, const FGuid& EquipmentId);
	UFUNCTION(BlueprintCallable, Category="M1|Equipment")
	FFieldCommandResult UnequipEquipmentFromMember(const FGuid& BattalionId, const FGuid& MemberId,
		EFieldEquipmentSlot Slot);
	UFUNCTION(BlueprintCallable, Category="M1|Match")
	bool SetTestWound();
	// M1 boundary for Mass-owned state: condition-only, batched, and never copies numeric health/org.
	bool ApplyAuthoritativeMemberConditions(TConstArrayView<FFieldMemberConditionUpdate> Updates);
	UFUNCTION(BlueprintCallable, Category="M1|Match")
	bool SetTestDetailsAuthorization(bool bAuthorized);
	UFUNCTION(BlueprintCallable, Category="M1|Match")
	FFieldCommandResult BeginSkillSelection(EFieldSkillType Type);
	UFUNCTION(BlueprintCallable, Category="M1|Match")
	FFieldCommandResult CancelSkillSelection();
	UFUNCTION(BlueprintCallable, Category="M1|Match")
	FFieldCommandResult CommitSkillSelection(FVector Location);
	bool CanManageSite(const FVector& Location, bool bEast) const;
	bool DismantleSite(FGuid Id, bool bEast);
	bool IsSkillSelectionActive() const { return PendingSkill != EFieldSkillType::None; }
	UFUNCTION(BlueprintCallable, Category="M1|Orders")
	FFieldCommandResult BeginBattalionTargetSelection(const FGuid& BattalionId);
	UFUNCTION(BlueprintCallable, Category="M1|Orders")
	FFieldCommandResult CancelBattalionTargetSelection();
	UFUNCTION(BlueprintCallable, Category="M1|Orders")
	FFieldCommandResult SetBattalionOrderDraftTarget(const FVector& Location);
	UFUNCTION(BlueprintCallable, Category="M1|Orders")
	FFieldCommandResult SetBattalionOrderDraftTactic(const FGuid& BattalionId, EFieldBattalionTactic Tactic);
	UFUNCTION(BlueprintCallable, Category="M1|Orders")
	FFieldCommandResult CommitBattalionOrderDraft(const FGuid& BattalionId);
	bool IsBattalionTargetSelectionActive() const { return State.TargetSelectionBattalionId.IsValid(); }
	EFieldBattalionOrderType ClassifyBattalionOrderTarget(const FVector& Location) const;
    void SampleControl(TConstArrayView<FVector> Allies, TConstArrayView<FVector> Rivals);
	UFUNCTION(BlueprintCallable, Category="M1|Roster")
	FFieldCommandResult AddMemberToTransit(const FGuid& BattalionId, const FGuid& MemberId);
	const class AFieldTransport* FindTransport(FGuid MemberId) const;
	UFUNCTION(BlueprintCallable, Category="M1|Roster")
	FFieldCommandResult RemoveMemberFromBattalion(const FGuid& BattalionId, const FGuid& MemberId);
	UFUNCTION(BlueprintCallable, Category="M1|Match")
	bool ToggleFrontlineSample();

private:
	FFieldControlGrid Control;
    void UpdateClock();
    void AdvanceTransports();
    void ClearTransports();
    TMap<FGuid, TWeakObjectPtr<class AFieldTransport>> Transports;
	void AdvancePhase();
	float DurationForPhase() const;
	TWeakObjectPtr<UWorld> ClockWorld;
	FTimerHandle ClockTimer;
	double PhaseDeadline = 0.0;
	float DeploymentDuration = 45.0f;
	float SpectatingDuration = 45.0f;
	float SettlementDuration = 5.0f;
	bool bSingleRoundMode = false;
    bool bSimulationTimedSpectating = false;
	bool bMatchComplete = false;
	EFieldSkillType PendingSkill = EFieldSkillType::None;
	FFieldEconomy Economy;
	FFieldMatchSnapshot State;
	FFieldMatchChanged Changed;
	FFieldMatchClockChanged ClockChanged;
};
