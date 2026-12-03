#include "FieldGameMode.h"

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
#include "TimerManager.h"
#include "EngineUtils.h"

namespace
{
#if !UE_BUILD_SHIPPING
	int32 M1ReturnSmokeCycle = 0;
	uint32 M1ReturnSmokeSessionId[8] = {};

	void QuitM1ReturnSmokeWithFailure(UObject* WorldContext, APlayerController* PlayerController, const TCHAR* Reason)
	{
		UE_LOG(LogTemp, Error, TEXT("M1 return smoke: FAILED: %s"), Reason);
		UKismetSystemLibrary::QuitGame(WorldContext, PlayerController, EQuitPreference::Quit, false);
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
