#include "FieldGameMode.h"

#include "M1/FieldCameraPawn.h"
#include "M1/FieldBattalionMarker.h"
#include "M1/FieldPlayerController.h"
#include "M1/FieldMatchSession.h"
#include "M1/UI/FieldHud.h"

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
