#include "FieldGameMode.h"

#include "M1/FieldCameraPawn.h"
#include "M1/FieldBattalionMarker.h"
#include "M1/FieldPlayerController.h"
#include "M1/FieldMatchSession.h"
#include "M1/UI/FieldHud.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "TimerManager.h"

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
