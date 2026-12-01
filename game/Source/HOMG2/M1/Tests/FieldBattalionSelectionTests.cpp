#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/WorldSettings.h"
#include "M1/FieldBattalionMarker.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M1/FieldPlayerController.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFieldBattalionSelectionTest, "HOMG2.M1.BattalionSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFieldBattalionSelectionTest::RunTest(const FString&)
{
	FTestWorldWrapper TestWorld;
	if (!TestTrue(TEXT("Create field world"), TestWorld.CreateTestWorld(EWorldType::Game)))
	{
		return false;
	}
	UWorld* World = TestWorld.GetTestWorld();
	World->GetWorldSettings()->DefaultGameMode = AFieldGameMode::StaticClass();
	AFieldPlayerController* Controller = World->SpawnActor<AFieldPlayerController>();
	if (!TestNotNull(TEXT("Spawn field controller"), Controller) || !TestWorld.BeginPlayInTestWorld())
	{
		return false;
	}

	AFieldGameMode* GameMode = World->GetAuthGameMode<AFieldGameMode>();
	UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
	AFieldBattalionMarker* Marker = GameMode ? GameMode->GetBattalionMarker() : nullptr;
	if (!TestNotNull(TEXT("GameMode owns a match session"), Session) ||
		!TestNotNull(TEXT("GameMode creates the fixture battalion marker"), Marker))
	{
		return false;
	}

	const FFieldMatchSnapshot Initial = Session->GetSnapshot();
	if (!TestEqual(TEXT("One fixture battalion is available"), Initial.Battalions.Num(), 1))
	{
		return false;
	}
	const FGuid BattalionId = Initial.Battalions[0].Id;
	const FVector BattalionLocation = Initial.Battalions[0].Location;
	const FVector MarkerWorldLocation = Marker->GetActorLocation();
	FHitResult MarkerHit;
	const FVector TraceStart = Marker->GetActorLocation() + FVector(0.0f, 0.0f, 1000.0f);
	const FVector TraceEnd = Marker->GetActorLocation() - FVector(0.0f, 0.0f, 200.0f);
	TestTrue(TEXT("Visibility trace hits the map-selectable marker"),
		World->LineTraceSingleByChannel(MarkerHit, TraceStart, TraceEnd, ECC_Visibility));
	TestTrue(TEXT("Map trace resolves the battalion marker"), MarkerHit.GetActor() == Marker);
	int32 SelectionNotifications = 0;
	const FDelegateHandle SelectionHandle = Controller->OnBattalionSelectionChanged().AddLambda(
		[&SelectionNotifications](const FGuid&) { ++SelectionNotifications; });

	TestTrue(TEXT("Map trace hit selects its battalion"),
		Controller->SelectBattalionFromMap(Cast<AFieldBattalionMarker>(MarkerHit.GetActor())));
	TestEqual(TEXT("Map selection is the shared selection"), Controller->GetSelectedBattalionId(), BattalionId);
	TestTrue(TEXT("Map marker reflects selection"), Marker->IsSelected());
	TestTrue(TEXT("Roster selecting the same battalion uses the same selection"), Controller->SelectBattalion(BattalionId));
	TestEqual(TEXT("Selecting from the second source does not duplicate the change"), SelectionNotifications, 1);
	TestEqual(TEXT("Selection does not move the battalion"), Session->GetSnapshot().Battalions[0].Location, BattalionLocation);
	TestEqual(TEXT("Roster selection does not move the map marker"), Marker->GetActorLocation(), MarkerWorldLocation);

	Controller->ClearBattalionSelection();
	TestFalse(TEXT("Clear removes the shared selection"), Controller->GetSelectedBattalionId().IsValid());
	TestFalse(TEXT("Clear removes marker highlight"), Marker->IsSelected());
	TestEqual(TEXT("Clear emits one selection change"), SelectionNotifications, 2);

	TestTrue(TEXT("Roster can select after clear"), Controller->SelectBattalion(BattalionId));
	TestTrue(TEXT("Details revoke succeeds"), Session->SetTestDetailsAuthorization(false));
	TestFalse(TEXT("Revoked battalion selection is cleared"), Controller->GetSelectedBattalionId().IsValid());
	TestFalse(TEXT("Revoked marker is no longer visible or selectable"), Marker->IsSelectable());
	TestFalse(TEXT("Hidden marker cannot select a battalion"), Controller->SelectBattalionFromMap(Marker));
	TestFalse(TEXT("List cannot select an unauthorized battalion"), Controller->SelectBattalion(BattalionId));

	Controller->OnBattalionSelectionChanged().Remove(SelectionHandle);
	Session->StopClock();
	return true;
}

#endif
