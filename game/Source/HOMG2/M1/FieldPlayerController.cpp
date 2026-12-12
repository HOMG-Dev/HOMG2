#include "FieldPlayerController.h"

#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Network/FrameworkPlayerController.h"
#include "GameFramework/Pawn.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "Kismet/GameplayStatics.h"
#include "M1/FieldCameraPawn.h"
#include "M1/FieldBattalionMarker.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M2/M2LocalPerception.h"
#include "M2/M2SceneService.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SViewport.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "HOMG2FieldPlayerController"

AFieldPlayerController::AFieldPlayerController()
{
	bShowMouseCursor = true;
	DefaultMouseCursor = EMouseCursor::Default;
}

void AFieldPlayerController::BeginPlay()
{
	Super::BeginPlay();
	if (AFieldGameMode* GameMode = GetWorld()->GetAuthGameMode<AFieldGameMode>(); GameMode && GetNetMode() == NM_Standalone)
	{
		MatchSession = GameMode->GetMatchSession();
		if (MatchSession.IsValid())
		{
			MatchChangedHandle = MatchSession->OnChanged().AddUObject(this, &ThisClass::HandleMatchChanged);
		}
	}
	if (!IsLocalController())
	{
		return;
	}

	if (auto* LocalPlayer = GetLocalPlayer())
	{
		SetFieldGameplayInputMode();

		EnhancedInputSubsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer);
		if (EnhancedInputSubsystem.IsValid() && FieldMappingContext)
		{
			EnhancedInputSubsystem->AddMappingContext(FieldMappingContext, 0);
		}
	}
}

void AFieldPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (bPauseMenuOpen)
	{
		SetPause(false);
	}
	RemovePauseMenuWidget();
	ClearPanInput();
	ClearHeightInput();
	if (MatchSession.IsValid())
	{
		MatchSession->OnChanged().Remove(MatchChangedHandle);
	}
	BattalionSelectionChanged.Clear();
	MatchSession.Reset();
	if (EnhancedInputSubsystem.IsValid() && FieldMappingContext)
	{
		EnhancedInputSubsystem->RemoveMappingContext(FieldMappingContext);
		if (!UE_BUILD_SHIPPING && FParse::Param(FCommandLine::Get(), TEXT("M1ReturnToMenuSmokeTest")))
		{
			if (EnhancedInputSubsystem->HasMappingContext(FieldMappingContext))
			{
				UE_LOG(LogTemp, Error, TEXT("M1 return smoke: previous field input context was not removed"));
			}
			else
			{
				UE_LOG(LogTemp, Display, TEXT("M1 return smoke: previous field input context removed"));
			}
		}
	}
	EnhancedInputSubsystem.Reset();
	Super::EndPlay(EndPlayReason);
}

void AFieldPlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();

	PanAction = NewObject<UInputAction>(this, TEXT("FieldPanAction"), RF_Transient);
	PanAction->ValueType = EInputActionValueType::Axis2D;
	PanAction->AccumulationBehavior = EInputActionAccumulationBehavior::Cumulative;
	HeightAction = NewObject<UInputAction>(this, TEXT("FieldHeightAction"), RF_Transient);
	HeightAction->ValueType = EInputActionValueType::Axis1D;
	HeightAction->AccumulationBehavior = EInputActionAccumulationBehavior::Cumulative;
	ZoomAction = NewObject<UInputAction>(this, TEXT("FieldZoomAction"), RF_Transient);
	ZoomAction->ValueType = EInputActionValueType::Axis1D;

	FieldMappingContext = NewObject<UInputMappingContext>(this, TEXT("FieldMappingContext"), RF_Transient);
	FieldMappingContext->MapKey(PanAction, EKeys::D);
	AddNegatedKey(EKeys::A, true, false);
	AddSwizzledKey(EKeys::W, false);
	AddSwizzledKey(EKeys::S, true);
	FieldMappingContext->MapKey(HeightAction, EKeys::E);
	{
		FEnhancedActionKeyMapping& Mapping = FieldMappingContext->MapKey(HeightAction, EKeys::Q);
		UInputModifierNegate* Negate = NewObject<UInputModifierNegate>(FieldMappingContext);
		Mapping.Modifiers.Add(Negate);
	}
	FieldMappingContext->MapKey(ZoomAction, EKeys::MouseWheelAxis);

	if (UEnhancedInputComponent* EnhancedInput = Cast<UEnhancedInputComponent>(InputComponent))
	{
		EnhancedInput->BindAction(PanAction, ETriggerEvent::Triggered, this, &ThisClass::UpdatePanInput);
		EnhancedInput->BindAction(PanAction, ETriggerEvent::Completed, this, &ThisClass::ClearPanInput);
		EnhancedInput->BindAction(PanAction, ETriggerEvent::Canceled, this, &ThisClass::ClearPanInput);
		EnhancedInput->BindAction(HeightAction, ETriggerEvent::Triggered, this, &ThisClass::UpdateHeightInput);
		EnhancedInput->BindAction(HeightAction, ETriggerEvent::Completed, this, &ThisClass::ClearHeightInput);
		EnhancedInput->BindAction(HeightAction, ETriggerEvent::Canceled, this, &ThisClass::ClearHeightInput);
		EnhancedInput->BindAction(ZoomAction, ETriggerEvent::Triggered, this, &ThisClass::ApplyZoomInput);
	}
}

void AFieldPlayerController::AddNegatedKey(const FKey Key, const bool bNegateX, const bool bNegateY)
{
	FEnhancedActionKeyMapping& Mapping = FieldMappingContext->MapKey(PanAction, Key);
	UInputModifierNegate* Negate = NewObject<UInputModifierNegate>(FieldMappingContext);
	Negate->bX = bNegateX;
	Negate->bY = bNegateY;
	Mapping.Modifiers.Add(Negate);
}

void AFieldPlayerController::AddSwizzledKey(const FKey Key, const bool bNegate)
{
	FEnhancedActionKeyMapping& Mapping = FieldMappingContext->MapKey(PanAction, Key);
	if (bNegate)
	{
		UInputModifierNegate* Negate = NewObject<UInputModifierNegate>(FieldMappingContext);
		Negate->bY = false;
		Negate->bZ = false;
		Mapping.Modifiers.Add(Negate);
	}
	UInputModifierSwizzleAxis* Swizzle = NewObject<UInputModifierSwizzleAxis>(FieldMappingContext);
	Mapping.Modifiers.Add(Swizzle);
}

void AFieldPlayerController::UpdatePanInput(const FInputActionValue& Value)
{
	if (AFieldCameraPawn* FieldPawn = Cast<AFieldCameraPawn>(GetPawn()))
	{
		FieldPawn->SetPanInput(Value.Get<FVector2D>());
	}
}

void AFieldPlayerController::ClearPanInput()
{
	if (AFieldCameraPawn* FieldPawn = Cast<AFieldCameraPawn>(GetPawn()))
	{
		FieldPawn->SetPanInput(FVector2D::ZeroVector);
	}
}

void AFieldPlayerController::UpdateHeightInput(const FInputActionValue& Value)
{
	if (AFieldCameraPawn* FieldPawn = Cast<AFieldCameraPawn>(GetPawn()))
	{
		FieldPawn->SetHeightInput(Value.Get<float>());
	}
}

void AFieldPlayerController::ClearHeightInput()
{
	if (AFieldCameraPawn* FieldPawn = Cast<AFieldCameraPawn>(GetPawn()))
	{
		FieldPawn->SetHeightInput(0.0f);
	}
}

void AFieldPlayerController::ApplyZoomInput(const FInputActionValue& Value)
{
	if (AFieldCameraPawn* FieldPawn = Cast<AFieldCameraPawn>(GetPawn()))
	{
		FieldPawn->ApplyZoomInput(Value.Get<float>());
	}
}

void AFieldPlayerController::OnUnPossess()
{
	ClearPanInput();
	ClearHeightInput();
	Super::OnUnPossess();
}

bool AFieldPlayerController::SelectBattalion(const FGuid& BattalionId)
{
	if (!MatchSession.IsValid() || !BattalionId.IsValid())
	{
		return false;
	}
	const FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
	if (!Snapshot.bDetailsAuthorized || !Snapshot.Battalions.ContainsByPredicate(
		[&BattalionId](const FFieldBattalionSnapshot& Battalion) { return Battalion.Id == BattalionId; }))
	{
		return false;
	}
	if (SelectedBattalionId == BattalionId)
	{
		return true;
	}
	SelectedBattalionId = BattalionId;
	if (AFieldGameMode* GameMode = GetWorld()->GetAuthGameMode<AFieldGameMode>())
	{
		GameMode->SetSelectedBattalionMarker(BattalionId);
	}
	BattalionSelectionChanged.Broadcast(SelectedBattalionId);
	return true;
}

bool AFieldPlayerController::SelectBattalionFromMap(const AFieldBattalionMarker* Marker)
{
	return IsValid(Marker) && Marker->IsSelectable() && SelectBattalion(Marker->GetBattalionId());
}

bool AFieldPlayerController::GetBattalionTargetPreview(FVector& OutLocation, EFieldBattalionOrderType& OutType) const
{
	if (!MatchSession.IsValid() || !MatchSession->IsBattalionTargetSelectionActive())
	{
		return false;
	}
	FHitResult Hit;
	if (!GetHitResultUnderCursor(ECC_Visibility, false, Hit) || !Hit.bBlockingHit)
	{
		return false;
	}
	const FVector Candidate = Hit.ImpactPoint;
	if (!FMath::IsFinite(Candidate.X) || !FMath::IsFinite(Candidate.Y) || !FMath::IsFinite(Candidate.Z) ||
		Candidate.X < -5000.0f || Candidate.X > 5000.0f || Candidate.Y < -3000.0f || Candidate.Y > 3000.0f)
	{
		return false;
	}
	OutLocation = Candidate;
	OutType = MatchSession->ClassifyBattalionOrderTarget(Candidate);
	return true;
}

bool AFieldPlayerController::SubmitBattalionTargetAtLocation(const FVector& Location)
{
	return MatchSession.IsValid() && MatchSession->IsBattalionTargetSelectionActive() &&
		MatchSession->SetBattalionOrderDraftTarget(Location).Succeeded();
}

bool AFieldPlayerController::RefreshEquipmentShop()
{
	return MatchSession.IsValid() && MatchSession->RefreshEquipmentShop().Succeeded();
}

bool AFieldPlayerController::PurchaseEquipmentShopOffer(const FGuid& OfferId)
{
	return MatchSession.IsValid() && MatchSession->PurchaseEquipmentShopOffer(OfferId).Succeeded();
}

bool AFieldPlayerController::OpenPauseMenu()
{
	if (!IsLocalController() || bPauseMenuOpen || !GetLocalPlayer())
	{
		return false;
	}

	UGameViewportClient* Viewport = Cast<UGameViewportClient>(GetLocalPlayer()->GetViewportClient());
	if (!Viewport)
	{
		return false;
	}

	PauseMenuWidget = SNew(SOverlay)
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.72f))
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
				.BorderBackgroundColor(FLinearColor(0.055f, 0.075f, 0.095f, 0.98f))
				.Padding(FMargin(32.0f))
				[
					SNew(SBox)
					.WidthOverride(320.0f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 20.0f)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("PauseTitle", "暂停"))
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 22))
							.Justification(ETextJustify::Center)
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 10.0f)
						[
							SAssignNew(PauseContinueButton, SButton)
							.OnClicked(FOnClicked::CreateUObject(this, &ThisClass::HandleContinueClicked))
							[
								SNew(STextBlock)
								.Text(LOCTEXT("Continue", "继续游戏"))
								.Justification(ETextJustify::Center)
							]
						]
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(SButton)
							.OnClicked(FOnClicked::CreateUObject(this, &ThisClass::HandleReturnToMenuClicked))
							[
								SNew(STextBlock)
								.Text(LOCTEXT("ReturnToMenu", "返回主菜单"))
								.Justification(ETextJustify::Center)
							]
						]
					]
				]
			]
		];

	Viewport->AddViewportWidgetForPlayer(GetLocalPlayer(), PauseMenuWidget.ToSharedRef(), 100);
	FInputModeGameAndUI InputMode;
	InputMode.SetWidgetToFocus(PauseContinueButton);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	InputMode.SetHideCursorDuringCapture(false);
	SetInputMode(InputMode);
	SetShowMouseCursor(true);
	FlushPressedKeys();

	if (!SetPause(true))
	{
		RemovePauseMenuWidget();
		SetFieldGameplayInputMode();
		return false;
	}

	bPauseMenuOpen = true;
	return true;
}

void AFieldPlayerController::ResumeFromPauseMenu()
{
	if (!bPauseMenuOpen)
	{
		return;
	}

	SetPause(false);
	RemovePauseMenuWidget();
	SetFieldGameplayInputMode();
}

bool AFieldPlayerController::ReturnToMainMenu()
{
	FString MenuMap = TEXT("/Game/Maps/M1/L_M1_Menu");
	if (!GEngine || !GEngine->MakeSureMapNameIsValid(MenuMap))
	{
		return false;
	}

	if (bPauseMenuOpen)
	{
		SetPause(false);
	}
	RemovePauseMenuWidget();
	UGameplayStatics::OpenLevel(this, FName(*MenuMap));
	return true;
}

bool AFieldPlayerController::RestartSingleRound()
{
	AFieldGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AFieldGameMode>() : nullptr;
	UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
	if (!GameMode || !GameMode->IsSingleRoundMode() || !Session || !Session->IsMatchComplete() || bPauseMenuOpen)
	{
		return false;
	}

	FString FieldMap = GetWorld()->GetMapName().Contains(TEXT("_Basin"))
		? TEXT("/Game/Maps/M2/L_M2_Field_Basin") : TEXT("/Game/Maps/M2/L_M2_Field");
	if (!GEngine || !GEngine->MakeSureMapNameIsValid(FieldMap))
	{
		return false;
	}
	UGameplayStatics::OpenLevel(this, FName(*FieldMap), false, GameMode->RestartOptions);
	return true;
}

bool AFieldPlayerController::HasFieldInputContext() const
{
	return EnhancedInputSubsystem.IsValid() && FieldMappingContext &&
		EnhancedInputSubsystem->HasMappingContext(FieldMappingContext);
}

FReply AFieldPlayerController::HandleContinueClicked()
{
	ResumeFromPauseMenu();
	return FReply::Handled();
}

FReply AFieldPlayerController::HandleReturnToMenuClicked()
{
	ReturnToMainMenu();
	return FReply::Handled();
}

void AFieldPlayerController::RemovePauseMenuWidget()
{
	if (PauseMenuWidget.IsValid())
	{
		if (ULocalPlayer* LocalPlayer = GetLocalPlayer())
		{
			if (UGameViewportClient* Viewport = Cast<UGameViewportClient>(LocalPlayer->GetViewportClient()))
			{
				Viewport->RemoveViewportWidgetForPlayer(LocalPlayer, PauseMenuWidget.ToSharedRef());
			}
		}
		PauseMenuWidget.Reset();
	}
	PauseContinueButton.Reset();
	bPauseMenuOpen = false;
}

void AFieldPlayerController::SetFieldGameplayInputMode()
{
	bShowMouseCursor = true;
	if (ULocalPlayer* LocalPlayer = GetLocalPlayer())
	{
		if (UGameViewportClient* Viewport = Cast<UGameViewportClient>(LocalPlayer->GetViewportClient()))
		{
			FInputModeGameAndUI InputMode;
			InputMode.SetWidgetToFocus(Viewport->GetGameViewportWidget());
			InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
			InputMode.SetHideCursorDuringCapture(false);
			SetInputMode(InputMode);
			FlushPressedKeys();
		}
	}
}

bool AFieldPlayerController::ConsumeEscapeForSelection()
{
	if (!MatchSession.IsValid())
	{
		return false;
	}
	if (MatchSession->IsSkillSelectionActive())
	{
		MatchSession->CancelSkillSelection();
		return true;
	}
	if (MatchSession->IsBattalionTargetSelectionActive())
	{
		MatchSession->CancelBattalionTargetSelection();
		return true;
	}
	return false;
}

void AFieldPlayerController::ClearBattalionSelection()
{
	if (!SelectedBattalionId.IsValid())
	{
		return;
	}
	SelectedBattalionId.Invalidate();
	if (AFieldGameMode* GameMode = GetWorld()->GetAuthGameMode<AFieldGameMode>())
	{
		GameMode->SetSelectedBattalionMarker(FGuid());
	}
	BattalionSelectionChanged.Broadcast(SelectedBattalionId);
}

void AFieldPlayerController::HandleMatchChanged()
{
	if (!SelectedBattalionId.IsValid() || !MatchSession.IsValid())
	{
		return;
	}
	const FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
	if (!Snapshot.bDetailsAuthorized || !Snapshot.Battalions.ContainsByPredicate(
		[this](const FFieldBattalionSnapshot& Battalion) { return Battalion.Id == SelectedBattalionId; }))
	{
		ClearBattalionSelection();
	}
}

bool AFieldPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
	if (GetNetMode() != NM_Standalone)
	{
		if (Params.Event == IE_Pressed)
		{
			if (Params.Key == EKeys::One) { FieldSpeed(1); return true; }
			if (Params.Key == EKeys::Two) { FieldSpeed(2); return true; }
			if (Params.Key == EKeys::Zero) { FieldSpeed(0); return true; }
		}
		return Super::InputKey(Params);
	}
	AFieldGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AFieldGameMode>() : nullptr;
	UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
	if (Params.Key == EKeys::Escape && Params.Event == IE_Pressed)
	{
		if (bPauseMenuOpen)
		{
			ResumeFromPauseMenu();
			return true;
		}
		if (Session && ConsumeEscapeForSelection())
		{
			return true;
		}
		if (OpenPauseMenu())
		{
			return true;
		}
	}
	if (Session && Params.Key == EKeys::R && Params.Event == IE_Pressed)
	{
		RefreshEquipmentShop();
		return true;
	}
	if (Session && Params.Key == EKeys::RightMouseButton && Params.Event == IE_Pressed && IsInputKeyDown(EKeys::LeftShift))
	{
		FHitResult Hit;
		if (GetHitResultUnderCursor(ECC_Visibility, false, Hit))
		{
			for (const auto& Site : Session->GetSnapshot().SkillPreviews)
			{
				if (!Site.bRemoved && FVector::DistSquared2D(Hit.ImpactPoint, Site.Location) < 150. * 150. &&
					Session->DismantleSite(Site.StableId, false)) break;
			}
		}
		return true;
	}
	if (Session && Params.Key == EKeys::LeftMouseButton && Params.Event == IE_Pressed && Session->IsSkillSelectionActive())
	{
		FHitResult Hit;
		if (GetHitResultUnderCursor(ECC_Visibility, false, Hit) && Hit.bBlockingHit)
		{
			Session->CommitSkillSelection(Hit.ImpactPoint);
		}
		return true;
	}
	if (Session && Params.Key == EKeys::LeftMouseButton && Params.Event == IE_Pressed &&
		Session->IsBattalionTargetSelectionActive())
	{
		FHitResult Hit;
		if (GetHitResultUnderCursor(ECC_Visibility, false, Hit) && Hit.bBlockingHit)
		{
			SubmitBattalionTargetAtLocation(Hit.ImpactPoint);
		}
		return true;
	}
	if (Session && Params.Key == EKeys::LeftMouseButton && Params.Event == IE_Pressed)
	{
		FHitResult Hit;
		if (GetHitResultUnderCursor(ECC_Visibility, false, Hit))
		{
			if (const AFieldBattalionMarker* Marker = Cast<AFieldBattalionMarker>(Hit.GetActor()))
			{
				SelectBattalionFromMap(Marker);
			}
			else
			{
				ClearBattalionSelection();
			}
		}
		else
		{
			ClearBattalionSelection();
		}
		return true;
	}
	return Super::InputKey(Params);
}

void AFieldPlayerController::ToggleM2SceneDebug()
{
	AFieldGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AFieldGameMode>() : nullptr;
	AM2SceneService* SceneService = GameMode ? GameMode->GetM2SceneService() : nullptr;
	if (!SceneService)
	{
		UE_LOG(LogTemp, Warning, TEXT("ToggleM2SceneDebug requires an M2 field scene"));
		return;
	}
	SceneService->ToggleDebugDrawing();
	UE_LOG(LogTemp, Display, TEXT("M2 scene debug drawing: %s"),
		SceneService->IsDebugDrawingEnabled() ? TEXT("on") : TEXT("off"));
}

void AFieldPlayerController::ToggleM2IntelFullMapDebug()
{
    AFieldGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AFieldGameMode>() : nullptr;
    if (!GameMode || !GameMode->IsSingleRoundMode() || !GameMode->GetM2UnitPresentation())
    {
        UE_LOG(LogTemp, Warning, TEXT("ToggleM2IntelFullMapDebug requires an initialized M2 single-round field"));
        return;
    }
    GameMode->SetM2FullMapDebugEnabled(!GameMode->IsM2FullMapDebugEnabled());
}

void AFieldPlayerController::ToggleM2ObservationDebug()
{
	AFieldGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AFieldGameMode>() : nullptr;
	UM2LocalPerceptionSubsystem* Perception = GameMode ? GameMode->GetM2LocalPerceptionSubsystem() : nullptr;
	if (!Perception)
	{
		UE_LOG(LogTemp, Warning, TEXT("ToggleM2ObservationDebug requires an M2 perception world"));
		return;
	}
	Perception->ToggleDebugDrawing();
	UE_LOG(LogTemp, Display, TEXT("M2 local observation debug: %s"),
		Perception->IsDebugDrawingEnabled() ? TEXT("on") : TEXT("off"));
}
void AFieldPlayerController::DemoWound()
{
	if (AFieldGameMode* GameMode = GetWorld()->GetAuthGameMode<AFieldGameMode>())
	{
		if (UFieldMatchSession* Session = GameMode->GetMatchSession())
		{
			Session->SetTestWound();
		}
	}
}

void AFieldPlayerController::DemoFrontlineSample()
{
	if (AFieldGameMode* GameMode = GetWorld()->GetAuthGameMode<AFieldGameMode>())
	{
		if (UFieldMatchSession* Session = GameMode->GetMatchSession()) Session->ToggleFrontlineSample();
	}
}

void AFieldPlayerController::DemoRevokeDetails()
{
	if (AFieldGameMode* GameMode = GetWorld()->GetAuthGameMode<AFieldGameMode>())
	{
		if (UFieldMatchSession* Session = GameMode->GetMatchSession()) Session->SetTestDetailsAuthorization(false);
	}
}

#undef LOCTEXT_NAMESPACE
