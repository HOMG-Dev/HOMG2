#pragma once

#include "GameFramework/HUD.h"
#include "FieldHud.generated.h"

class SWidget;
class STextBlock;
class UGameViewportClient;
class ULocalPlayer;
class UFieldMatchSession;
class AFieldPlayerController;
class AFieldGameMode;
struct FFieldMatchSnapshot;

UCLASS()
class HOMG2_API AFieldHud : public AHUD
{
	GENERATED_BODY()

public:
	AFieldHud();
	void RefreshM2ObserverView();

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void DrawHUD() override;

private:
    void DrawM2Spectator(const AFieldGameMode& GameMode, const FFieldMatchSnapshot& Snapshot);
	void HandleMatchChanged();
	void HandleClockChanged();
	void HandleBattalionSelectionChanged(FGuid BattalionId);
	void RemoveLayout();
	FReply HandleReadyClicked();
	FReply HandleRestartSingleRoundClicked();
	FReply HandleTrenchClicked();
	FReply HandleWireClicked();
	FReply HandleAntiPersonnelMineClicked();
	FReply HandleAntiTankMineClicked();
	FReply HandleAirSupportClicked();
	FReply HandleEquipmentShopRefreshClicked();
	FReply HandleBattalionUpgradeClicked();

	TSharedPtr<SWidget> Layout;
	TSharedPtr<STextBlock> ClockText;
	TWeakObjectPtr<UGameViewportClient> ViewportClient;
	TWeakObjectPtr<ULocalPlayer> LocalPlayer;
	TWeakObjectPtr<AFieldPlayerController> FieldController;
	TWeakObjectPtr<UFieldMatchSession> MatchSession;
	FDelegateHandle MatchChangedHandle;
	FDelegateHandle ClockChangedHandle;
	FDelegateHandle BattalionSelectionChangedHandle;
};
