#include "FieldPlayerController.h"

#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Network/FrameworkPlayerController.h"
#include "GameFramework/Pawn.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "M1/FieldCameraPawn.h"
#include "M1/FieldBattalionMarker.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "Widgets/SViewport.h"

AFieldPlayerController::AFieldPlayerController()
{
	bShowMouseCursor = true;
	DefaultMouseCursor = EMouseCursor::Default;
}

void AFieldPlayerController::BeginPlay()
{
	Super::BeginPlay();
	if (AFieldGameMode* GameMode = GetWorld()->GetAuthGameMode<AFieldGameMode>())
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
		if (UGameViewportClient* Viewport = LocalPlayer->ViewportClient)
		{
			FInputModeGameAndUI InputMode;
			InputMode.SetWidgetToFocus(Viewport->GetGameViewportWidget());
			InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
			InputMode.SetHideCursorDuringCapture(false);
			SetInputMode(InputMode);
			FlushPressedKeys();
		}

		EnhancedInputSubsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(LocalPlayer);
		if (EnhancedInputSubsystem.IsValid() && FieldMappingContext)
		{
			EnhancedInputSubsystem->AddMappingContext(FieldMappingContext, 0);
		}
	}
}

void AFieldPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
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
	OutType = UFieldMatchSession::ClassifyBattalionOrderTarget(Candidate);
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
	AFieldGameMode* GameMode = GetWorld() ? GetWorld()->GetAuthGameMode<AFieldGameMode>() : nullptr;
	UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
	if (Session && Params.Key == EKeys::Escape && Params.Event == IE_Pressed && ConsumeEscapeForSelection())
	{
		return true;
	}
	if (Session && Params.Key == EKeys::R && Params.Event == IE_Pressed)
	{
		RefreshEquipmentShop();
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
