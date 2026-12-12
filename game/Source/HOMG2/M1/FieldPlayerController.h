#pragma once

#include "CoreMinimal.h"
#include "Framework/Network/FrameworkPlayerController.h"
#include "Input/Reply.h"
#include "M1/FieldMatchSession.h"
#include "FieldPlayerController.generated.h"

// Deliberately not a session snapshot: no enemy identities, orders, loadouts or economy.
USTRUCT()
struct FFieldSeatView
{
	GENERATED_BODY()
	UPROPERTY() FGuid Match;
	UPROPERTY() int32 Side = INDEX_NONE;
	UPROPERTY() bool bStarted = false;
	UPROPERTY() EFieldMatchPhase Phase = EFieldMatchPhase::Deployment;
	UPROPERTY() int32 Seconds = 0;
	UPROPERTY() uint8 Speed = 1;
	UPROPERTY() uint8 Proposal = 0;
	UPROPERTY() int32 Proposer = INDEX_NONE;
	UPROPERTY() TArray<FGuid> OwnIds;
	UPROPERTY() TArray<FVector_NetQuantize> OwnPositions;
	UPROPERTY() TArray<FVector_NetQuantize> Contacts;
	UPROPERTY() FFieldRoundResultSnapshot Result;
};

class UEnhancedInputLocalPlayerSubsystem;
class UInputAction;
class UInputMappingContext;
class AFieldBattalionMarker;
class UFieldMatchSession;
class SButton;
class SWidget;
enum class EFieldBattalionOrderType : uint8;

DECLARE_MULTICAST_DELEGATE_OneParam(FFieldBattalionSelectionChanged, FGuid);

UCLASS()
class HOMG2_API AFieldPlayerController : public AFrameworkPlayerController
{
	GENERATED_BODY()

public:
	AFieldPlayerController();
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	const FFieldSeatView& GetSeatView() const { return SeatView; }
	void PublishSeat(FFieldSeatView&& View);
	UFUNCTION(Exec) void FieldSpeed(int32 Speed);
	UFUNCTION(Server, Reliable) void ServerFieldSpeed(uint8 Speed);
	bool SelectBattalion(const FGuid& BattalionId);
	bool SelectBattalionFromMap(const AFieldBattalionMarker* Marker);
	bool GetBattalionTargetPreview(FVector& OutLocation, EFieldBattalionOrderType& OutType) const;
	bool SubmitBattalionTargetAtLocation(const FVector& Location);
	bool RefreshEquipmentShop();
	bool PurchaseEquipmentShopOffer(const FGuid& OfferId);
	bool OpenPauseMenu();
	void ResumeFromPauseMenu();
	bool ReturnToMainMenu();
	bool RestartSingleRound();
	bool IsPauseMenuOpen() const { return bPauseMenuOpen; }
	bool HasFieldInputContext() const;
	virtual bool InputKey(const FInputKeyEventArgs& Params) override;
	bool ConsumeEscapeForSelection();
	void ClearBattalionSelection();
	FGuid GetSelectedBattalionId() const { return SelectedBattalionId; }
	FFieldBattalionSelectionChanged& OnBattalionSelectionChanged() { return BattalionSelectionChanged; }
	UFUNCTION(Exec)
	void DemoWound();
	UFUNCTION(Exec)
	void DemoRevokeDetails();
	UFUNCTION(Exec)
	void DemoFrontlineSample();
	UFUNCTION(Exec)
	void ToggleM2SceneDebug();
	UFUNCTION(Exec)
	void ToggleM2ObservationDebug();
	UFUNCTION(Exec)
	void ToggleM2IntelFullMapDebug();
protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void SetupInputComponent() override;
	virtual void OnUnPossess() override;

private:
	UPROPERTY(ReplicatedUsing=OnRep_SeatView) FFieldSeatView SeatView;
	UFUNCTION() void OnRep_SeatView();
	bool bSmokeVoted = false;
	bool bSmokeFinished = false;
	void AddNegatedKey(FKey Key, bool bNegateX, bool bNegateY);
	void AddSwizzledKey(FKey Key, bool bNegate);
	void UpdatePanInput(const struct FInputActionValue& Value);
	void ClearPanInput();
	void UpdateHeightInput(const struct FInputActionValue& Value);
	void ClearHeightInput();
	void ApplyZoomInput(const struct FInputActionValue& Value);
	void HandleMatchChanged();
	FReply HandleContinueClicked();
	FReply HandleReturnToMenuClicked();
	void RemovePauseMenuWidget();
	void SetFieldGameplayInputMode();

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> PanAction;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> HeightAction;

	UPROPERTY(Transient)
	TObjectPtr<UInputAction> ZoomAction;

	UPROPERTY(Transient)
	TObjectPtr<UInputMappingContext> FieldMappingContext;

	TWeakObjectPtr<UEnhancedInputLocalPlayerSubsystem> EnhancedInputSubsystem;
	TWeakObjectPtr<UFieldMatchSession> MatchSession;
	TSharedPtr<SButton> PauseContinueButton;
	TSharedPtr<SWidget> PauseMenuWidget;
	FGuid SelectedBattalionId;
	bool bPauseMenuOpen = false;
	FDelegateHandle MatchChangedHandle;
	FFieldBattalionSelectionChanged BattalionSelectionChanged;
};
