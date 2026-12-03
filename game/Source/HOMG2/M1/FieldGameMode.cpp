#include "FieldGameMode.h"

#include "Engine/Engine.h"
#include "UnrealClient.h"
#include "EngineUtils.h"
#include "M1/FieldCameraPawn.h"
#include "M1/FieldBattalionMarker.h"
#include "M1/FieldPlayerController.h"
#include "M1/FieldMatchSession.h"
#include "M1/UI/FieldHud.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "TimerManager.h"

namespace
{
#if !UE_BUILD_SHIPPING
	int32 M1ReturnSmokeCycle = 0;
	uint32 M1ReturnSmokeSessionId[8] = {};
	int32 M1FinalAcceptanceCycle = 0;
	uint32 M1FinalAcceptanceSessionId[4] = {};

	void QuitM1ReturnSmokeWithFailure(UObject* WorldContext, APlayerController* PlayerController, const TCHAR* Reason)
	{
		UE_LOG(LogTemp, Error, TEXT("M1 return smoke: FAILED: %s"), Reason);
		UKismetSystemLibrary::QuitGame(WorldContext, PlayerController, EQuitPreference::Quit, false);
	}

	void FailM1FinalAcceptance(UObject* WorldContext, APlayerController* PlayerController, const TCHAR* Reason)
	{
		UE_LOG(LogTemp, Error, TEXT("M1 final acceptance: FAILED: %s"), Reason);
		UKismetSystemLibrary::QuitGame(WorldContext, PlayerController, EQuitPreference::Quit, false);
	}

	void WaitForM1FinalAcceptanceNextRound(TWeakObjectPtr<AFieldGameMode> WeakGameMode,
		TWeakObjectPtr<AFieldPlayerController> WeakPlayerController, int32 FramesWaited)
	{
		AFieldGameMode* GameMode = WeakGameMode.Get();
		AFieldPlayerController* PlayerController = WeakPlayerController.Get();
		UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
		UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
		if (!GameMode || !PlayerController || !Session || !World)
		{
			FailM1FinalAcceptance(GameMode, PlayerController, TEXT("lost match objects while waiting for the next round"));
			return;
		}

		const FFieldMatchSnapshot Snapshot = Session->GetSnapshot();
		if (Snapshot.Round == 2 && Snapshot.Phase == EFieldMatchPhase::Deployment)
		{
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: reached round two deployment"));
			PlayerController->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Escape, IE_Pressed, 1.0f));
			if (!PlayerController->IsPauseMenuOpen() || !PlayerController->ReturnToMainMenu())
			{
				FailM1FinalAcceptance(GameMode, PlayerController, TEXT("could not return from round two to the main menu"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: returned to menu after round two"));
			return;
		}

		if (FramesWaited >= 120)
		{
			FailM1FinalAcceptance(GameMode, PlayerController, TEXT("clock did not reach round two in time"));
			return;
		}
		World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda(
			[WeakGameMode, WeakPlayerController, FramesWaited]
			{
				WaitForM1FinalAcceptanceNextRound(WeakGameMode, WeakPlayerController, FramesWaited + 1);
			}));
	}
#endif
}

AFieldGameMode::AFieldGameMode()
{
	DefaultPawnClass = AFieldCameraPawn::StaticClass();
	HUDClass = AFieldHud::StaticClass();
	PlayerControllerClass = AFieldPlayerController::StaticClass();
}

void AFieldGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	// M1 is a local fixture, not a replicated multiplayer state source.
	if (GetNetMode() == NM_Standalone && !MatchSession)
	{
		MatchSession = NewObject<UFieldMatchSession>(this);
		MatchSession->InitializeFixture();
	}
}


void AFieldGameMode::BeginPlay()
{
	Super::BeginPlay();
	if (MatchSession)
	{
		MatchChangedHandle = MatchSession->OnChanged().AddUObject(this, &ThisClass::HandleMatchChanged);
		const FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
		if (!Snapshot.Battalions.IsEmpty())
		{
			const FFieldBattalionSnapshot& Battalion = Snapshot.Battalions[0];
			BattalionMarker = GetWorld()->SpawnActor<AFieldBattalionMarker>();
			if (BattalionMarker)
			{
				BattalionMarker->Initialize(Battalion.Id, Battalion.Name, Battalion.Location);
				BattalionMarker->SetSelectable(Snapshot.bDetailsAuthorized);
			}
		}
		MatchSession->ConfigureAndStartClock(GetWorld());
	}
	if (!UE_BUILD_SHIPPING && FParse::Param(FCommandLine::Get(), TEXT("M1PackageSmokeTest")))
	{
		UE_LOG(LogTemp, Display, TEXT("M1 package smoke: battlefield loaded: %s"), *GetWorld()->GetMapName());
		GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]
		{
			UKismetSystemLibrary::QuitGame(this, nullptr, EQuitPreference::Quit, false);
		}));
	}
	else if (!UE_BUILD_SHIPPING && FParse::Param(FCommandLine::Get(), TEXT("M1ReturnToMenuSmokeTest")))
	{
		const int32 Cycle = ++M1ReturnSmokeCycle;
		GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, Cycle]
		{
			AFieldPlayerController* PlayerController = Cast<AFieldPlayerController>(UGameplayStatics::GetPlayerController(this, 0));
			if (!MatchSession || !PlayerController)
			{
				QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("missing match session or local controller"));
				return;
			}

			if (Cycle == 1)
			{
				FFieldMatchSnapshot BeforeContinue = MatchSession->GetSnapshot();
				if (BeforeContinue.Battalions.IsEmpty() ||
					!MatchSession->BeginSkillSelection(EFieldSkillType::Trench).Succeeded() ||
					!PlayerController->SelectBattalion(BeforeContinue.Battalions[0].Id) ||
					!MatchSession->ToggleFrontlineSample())
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("could not prepare state before continuing"));
					return;
				}
				M1ReturnSmokeSessionId[0] = BeforeContinue.SessionId.A;
				M1ReturnSmokeSessionId[1] = BeforeContinue.SessionId.B;
				M1ReturnSmokeSessionId[2] = BeforeContinue.SessionId.C;
				M1ReturnSmokeSessionId[3] = BeforeContinue.SessionId.D;

				const FInputKeyEventArgs Escape = FInputKeyEventArgs::CreateSimulated(EKeys::Escape, IE_Pressed, 1.0f);
				PlayerController->InputKey(Escape);
				if (MatchSession->IsSkillSelectionActive() || PlayerController->IsPauseMenuOpen())
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("first Escape did not cancel skill selection before opening pause"));
					return;
				}

				PlayerController->InputKey(Escape);
				if (!PlayerController->IsPauseMenuOpen() || !UGameplayStatics::IsGamePaused(this))
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("second Escape did not open the paused menu"));
					return;
				}

				PlayerController->ResumeFromPauseMenu();
				const FFieldMatchSnapshot AfterContinue = MatchSession->GetSnapshot();
				if (PlayerController->IsPauseMenuOpen() || UGameplayStatics::IsGamePaused(this) ||
					AfterContinue.SessionId != BeforeContinue.SessionId || AfterContinue.Gold != BeforeContinue.Gold ||
					AfterContinue.FrontlineSample != 1 || PlayerController->GetSelectedBattalionId() != BeforeContinue.Battalions[0].Id)
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("Continue reset current match state"));
					return;
				}
				UE_LOG(LogTemp, Display, TEXT("M1 return smoke: continue preserved this session"));

				PlayerController->InputKey(Escape);
				if (!PlayerController->IsPauseMenuOpen() || !PlayerController->ReturnToMainMenu())
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("return-to-menu action failed"));
					return;
				}
				UE_LOG(LogTemp, Display, TEXT("M1 return smoke: returned to menu"));
				return;
			}

			if (Cycle != 2 && Cycle != 3)
			{
				QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("unexpected battlefield launch count"));
				return;
			}

			const FFieldMatchSnapshot Fresh = MatchSession->GetSnapshot();
			const int32 PreviousSessionOffset = Cycle == 2 ? 0 : 4;
			const bool bNewSession = Fresh.SessionId.A != M1ReturnSmokeSessionId[0] ||
				Fresh.SessionId.B != M1ReturnSmokeSessionId[1] || Fresh.SessionId.C != M1ReturnSmokeSessionId[2] ||
				Fresh.SessionId.D != M1ReturnSmokeSessionId[3];
			const bool bDifferentFromPreviousSession = Fresh.SessionId.A != M1ReturnSmokeSessionId[PreviousSessionOffset] ||
				Fresh.SessionId.B != M1ReturnSmokeSessionId[PreviousSessionOffset + 1] ||
				Fresh.SessionId.C != M1ReturnSmokeSessionId[PreviousSessionOffset + 2] ||
				Fresh.SessionId.D != M1ReturnSmokeSessionId[PreviousSessionOffset + 3];
			int32 HudCount = 0;
			for (TActorIterator<AFieldHud> It(GetWorld()); It; ++It)
			{
				++HudCount;
			}
			int32 ControllerCount = 0;
			for (TActorIterator<AFieldPlayerController> It(GetWorld()); It; ++It)
			{
				++ControllerCount;
			}
			UE_LOG(LogTemp, Display,
				TEXT("M1 return smoke: fresh=%d gold=%d round=%d phase=%d frontline=%d selected=%d fieldContext=%d HUDs=%d controllers=%d"),
				bNewSession && bDifferentFromPreviousSession, Fresh.Gold, Fresh.Round, static_cast<int32>(Fresh.Phase), Fresh.FrontlineSample,
				PlayerController->GetSelectedBattalionId().IsValid(), PlayerController->HasFieldInputContext(),
				HudCount, ControllerCount);
			if (!bNewSession || !bDifferentFromPreviousSession || Fresh.Gold != 100 || Fresh.Round != 1 || Fresh.Phase != EFieldMatchPhase::Deployment ||
				Fresh.FrontlineSample != 0 || PlayerController->GetSelectedBattalionId().IsValid() ||
				!PlayerController->HasFieldInputContext() || HudCount != 1 || ControllerCount != 1)
			{
				QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("reopened match did not have fresh state, one HUD, and one input context"));
				return;
			}

			UE_LOG(LogTemp, Display, TEXT("M1 return smoke: reopened cleanly with one HUD and input context"));
			if (Cycle == 2)
			{
				M1ReturnSmokeSessionId[4] = Fresh.SessionId.A;
				M1ReturnSmokeSessionId[5] = Fresh.SessionId.B;
				M1ReturnSmokeSessionId[6] = Fresh.SessionId.C;
				M1ReturnSmokeSessionId[7] = Fresh.SessionId.D;
				PlayerController->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Escape, IE_Pressed, 1.0f));
				if (!PlayerController->IsPauseMenuOpen() || !PlayerController->ReturnToMainMenu())
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("second return-to-menu action failed"));
					return;
				}
				UE_LOG(LogTemp, Display, TEXT("M1 return smoke: returned for second restart"));
				return;
			}

			UE_LOG(LogTemp, Display, TEXT("M1 return smoke: complete"));
			UKismetSystemLibrary::QuitGame(this, PlayerController, EQuitPreference::Quit, false);
		}));
	}
	else if (!UE_BUILD_SHIPPING && FParse::Param(FCommandLine::Get(), TEXT("M1FinalAcceptanceSmokeTest")))
	{
		const int32 Cycle = ++M1FinalAcceptanceCycle;
		GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, Cycle]
		{
			AFieldPlayerController* PlayerController = Cast<AFieldPlayerController>(UGameplayStatics::GetPlayerController(this, 0));
			if (!MatchSession || !PlayerController)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("missing match session or local controller"));
				return;
			}

			if (Cycle == 2)
			{
				const FFieldMatchSnapshot Reopened = MatchSession->GetSnapshot();
				const bool bDifferentSession = Reopened.SessionId.A != M1FinalAcceptanceSessionId[0] ||
					Reopened.SessionId.B != M1FinalAcceptanceSessionId[1] || Reopened.SessionId.C != M1FinalAcceptanceSessionId[2] ||
					Reopened.SessionId.D != M1FinalAcceptanceSessionId[3];
				int32 HudCount = 0;
				for (TActorIterator<AFieldHud> It(GetWorld()); It; ++It) ++HudCount;
			int32 ControllerCount = 0;
			for (TActorIterator<AFieldPlayerController> It(GetWorld()); It; ++It) ++ControllerCount;
			if (!bDifferentSession || Reopened.Round != 1 || Reopened.Phase != EFieldMatchPhase::Deployment ||
				Reopened.Gold != 100 || !PlayerController->HasFieldInputContext() || HudCount != 1 || ControllerCount != 1)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("reopened session was not clean"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: reopened cleanly with one HUD and input context"));
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: complete; exiting"));
			UKismetSystemLibrary::QuitGame(this, PlayerController, EQuitPreference::Quit, false);
			return;
		}
			if (Cycle != 1)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("unexpected battlefield launch count"));
				return;
			}

			FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
			if (Snapshot.Battalions.IsEmpty() || Snapshot.Battalions[0].Members.Num() < 2 || Snapshot.Inventory.Num() != 1)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("initial fixture does not match acceptance assumptions"));
				return;
			}
			M1FinalAcceptanceSessionId[0] = Snapshot.SessionId.A;
			M1FinalAcceptanceSessionId[1] = Snapshot.SessionId.B;
			M1FinalAcceptanceSessionId[2] = Snapshot.SessionId.C;
			M1FinalAcceptanceSessionId[3] = Snapshot.SessionId.D;
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: started from the main menu"));
			const FGuid BattalionId = Snapshot.Battalions[0].Id;
			const FGuid FirstMemberId = Snapshot.Battalions[0].Members[0].Id;
			const FGuid SecondMemberId = Snapshot.Battalions[0].Members[1].Id;
			const FGuid InitialEquipmentId = Snapshot.Inventory[0].Id;

			const int32 InitialGold = Snapshot.Gold;
			PlayerController->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::R, IE_Pressed, 1.0f));
			Snapshot = MatchSession->GetSnapshot();
			if (Snapshot.Gold != InitialGold - UFieldMatchSession::EquipmentShopRefreshCost || Snapshot.EquipmentShopOffers.Num() != 3)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("shop refresh key did not refresh and charge exactly once"));
				return;
			}
			TArray<FGuid> PurchasedEquipmentIds;
			for (const FFieldEquipmentShopOfferSnapshot& Offer : Snapshot.EquipmentShopOffers)
			{
				if (!PlayerController->PurchaseEquipmentShopOffer(Offer.Id))
				{
					FailM1FinalAcceptance(this, PlayerController, TEXT("could not purchase all three equipment offers"));
					return;
				}
				PurchasedEquipmentIds.Add(Offer.Id);
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: shop refresh and purchases passed"));

			if (PurchasedEquipmentIds.Num() != 3 ||
				!MatchSession->EquipEquipmentToMember(BattalionId, FirstMemberId, EFieldEquipmentSlot::PrimarySpecialization, InitialEquipmentId).Succeeded() ||
				!MatchSession->EquipEquipmentToMember(BattalionId, FirstMemberId, EFieldEquipmentSlot::SecondarySpecialization, PurchasedEquipmentIds[0]).Succeeded() ||
				!MatchSession->EquipEquipmentToMember(BattalionId, SecondMemberId, EFieldEquipmentSlot::PrimarySpecialization, PurchasedEquipmentIds[1]).Succeeded() ||
				!MatchSession->EquipEquipmentToMember(BattalionId, SecondMemberId, EFieldEquipmentSlot::SecondarySpecialization, PurchasedEquipmentIds[2]).Succeeded())
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("could not equip both specialization slots"));
				return;
			}
			Snapshot = MatchSession->GetSnapshot();
			if (!Snapshot.Inventory.IsEmpty())
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("equipment inventory was expected to be empty"));
				return;
			}
			const FFieldCommandResult EmptyInventoryReject = MatchSession->EquipEquipmentToMember(BattalionId, FirstMemberId,
				EFieldEquipmentSlot::PrimarySpecialization, FGuid::NewGuid());
			if (EmptyInventoryReject.Code != EFieldCommandCode::EquipmentUnavailable)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("empty-inventory equip was not rejected"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: dual-slot equipment and empty-inventory rejection passed"));

			for (int32 Index = 0; Index < 5; ++Index)
			{
				Snapshot = MatchSession->GetSnapshot();
				if (Snapshot.AvailableMembers.IsEmpty())
				{
					FailM1FinalAcceptance(this, PlayerController, TEXT("fixture ran out of available members during roster fill"));
					return;
				}
				const FGuid MemberId = Snapshot.AvailableMembers[0].Id;
				if (!MatchSession->AddMemberToTransit(BattalionId, MemberId).Succeeded() ||
					!MatchSession->ArriveEnRouteMember(BattalionId, MemberId).Succeeded())
				{
					FailM1FinalAcceptance(this, PlayerController, TEXT("could not add a reinforcement to the roster"));
					return;
				}
			}
			Snapshot = MatchSession->GetSnapshot();
			if (Snapshot.Battalions[0].Members.Num() != 8 || Snapshot.AvailableMembers.Num() != 1 || Snapshot.Battalions[0].EnRouteMembers.Num() != 1 ||
				MatchSession->AddMemberToTransit(BattalionId, Snapshot.AvailableMembers[0].Id).Code != EFieldCommandCode::CapacityExceeded)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("full-capacity reinforcement was not rejected"));
				return;
			}
			const FGuid CourierId = Snapshot.Battalions[0].EnRouteMembers[0].Id;
			if (!MatchSession->ArriveEnRouteMember(BattalionId, CourierId).Succeeded())
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("final en-route member could not arrive"));
				return;
			}
			const FGuid RemovedMemberId = MatchSession->GetSnapshot().Battalions[0].Members[2].Id;
			if (!MatchSession->RemoveMemberFromBattalion(BattalionId, RemovedMemberId).Succeeded())
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("could not remove a member for the roster replacement"));
				return;
			}
			Snapshot = MatchSession->GetSnapshot();
			const FGuid ReplacementMemberId = Snapshot.AvailableMembers[0].Id;
			if (!MatchSession->AddMemberToTransit(BattalionId, ReplacementMemberId).Succeeded() ||
				!MatchSession->ArriveEnRouteMember(BattalionId, ReplacementMemberId).Succeeded() ||
				MatchSession->GetSnapshot().Battalions[0].Members.Num() != 9)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("roster replacement did not preserve full capacity"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: roster modification and full-capacity rejection passed"));

			PlayerController->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::R, IE_Pressed, 1.0f));
			Snapshot = MatchSession->GetSnapshot();
			if (Snapshot.Gold != 20 || Snapshot.EquipmentShopOffers.Num() != 3 ||
				!PlayerController->PurchaseEquipmentShopOffer(Snapshot.EquipmentShopOffers[0].Id))
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("could not spend the remaining balance on an affordable offer"));
				return;
			}
			const FFieldCommandResult InsufficientGoldReject = MatchSession->PurchaseEquipmentShopOffer(Snapshot.EquipmentShopOffers[1].Id);
			if (InsufficientGoldReject.Code != EFieldCommandCode::InsufficientGold || MatchSession->GetSnapshot().Gold != 0)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("insufficient-gold purchase was not rejected without charging"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: insufficient-gold rejection passed"));

			if (!PlayerController->SelectBattalion(BattalionId) || !MatchSession->BeginBattalionTargetSelection(BattalionId).Succeeded() ||
				!PlayerController->SubmitBattalionTargetAtLocation(FVector(1600.0f, -250.0f, 0.0f)) ||
				!MatchSession->SetBattalionOrderDraftTactic(BattalionId, EFieldBattalionTactic::Aggressive).Succeeded() ||
				!MatchSession->CommitBattalionOrderDraft(BattalionId).Succeeded())
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("could not commit the battalion order"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: battalion order committed"));

			const FString EvidenceDirectory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("M1I2/AcceptanceEvidence"));
			IFileManager::Get().MakeDirectory(*EvidenceDirectory, true);
			FScreenshotRequest::RequestScreenshot(FPaths::Combine(EvidenceDirectory, TEXT("Deployment.png")), true, false);
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: deployment screenshot requested"));
			GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this,
				[this, WeakPlayerController = TWeakObjectPtr<AFieldPlayerController>(PlayerController), EvidenceDirectory]
				{
					if (!MatchSession || !WeakPlayerController.IsValid())
					{
						FailM1FinalAcceptance(this, WeakPlayerController.Get(), TEXT("lost match objects before entering spectating"));
						return;
					}
					MatchSession->StopClock();
					if (!MatchSession->ConfigureAndStartClock(GetWorld(), 0.3f, 0.3f, 0.1f) || !MatchSession->Ready() ||
						MatchSession->GetSnapshot().Phase != EFieldMatchPhase::Spectating)
					{
						FailM1FinalAcceptance(this, WeakPlayerController.Get(), TEXT("could not enter the spectating phase"));
						return;
					}
					FScreenshotRequest::RequestScreenshot(FPaths::Combine(EvidenceDirectory, TEXT("Spectating.png")), true, false);
					UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: spectating phase reached and screenshot requested"));
					WaitForM1FinalAcceptanceNextRound(this, WeakPlayerController, 0);
				}));
		}));
	}
}

void AFieldGameMode::SetSelectedBattalionMarker(const FGuid& BattalionId)
{
	if (BattalionMarker)
	{
		BattalionMarker->SetSelected(BattalionId.IsValid() && BattalionMarker->GetBattalionId() == BattalionId);
	}
}

void AFieldGameMode::HandleMatchChanged()
{
	if (!MatchSession || !BattalionMarker)
	{
		return;
	}
	const FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
	const bool bVisible = Snapshot.bDetailsAuthorized && Snapshot.Battalions.ContainsByPredicate(
		[this](const FFieldBattalionSnapshot& Battalion) { return Battalion.Id == BattalionMarker->GetBattalionId(); });
	BattalionMarker->SetSelectable(bVisible);
}

void AFieldGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (MatchSession)
	{
		MatchSession->OnChanged().Remove(MatchChangedHandle);
		MatchSession->StopClock();
	}
	BattalionMarker = nullptr;
	Super::EndPlay(EndPlayReason);
}
