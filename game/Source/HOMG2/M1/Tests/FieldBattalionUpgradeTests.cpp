#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M1/FieldPlayerController.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFieldBattalionUpgradeTest, "HOMG2.M1.BattalionUpgrade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFieldBattalionUpgradeTest::RunTest(const FString&)
{
	FTestWorldWrapper TestWorld;
	if (!TestTrue(TEXT("Create field world"), TestWorld.CreateTestWorld(EWorldType::Game))) return false;
	UWorld* World = TestWorld.GetTestWorld();
	World->GetWorldSettings()->DefaultGameMode = AFieldGameMode::StaticClass();
	AFieldPlayerController* Controller = World->SpawnActor<AFieldPlayerController>();
	if (!TestNotNull(TEXT("Spawn field controller"), Controller) || !TestWorld.BeginPlayInTestWorld()) return false;
	AFieldGameMode* GameMode = World->GetAuthGameMode<AFieldGameMode>();
	UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
	if (!TestNotNull(TEXT("GameMode owns a match session"), Session)) return false;

	const FFieldMatchSnapshot Initial = Session->GetSnapshot();
	if (!TestEqual(TEXT("Fixture has one battalion"), Initial.Battalions.Num(), 1)) return false;
	const FGuid BattalionId = Initial.Battalions[0].Id;
	TestEqual(TEXT("Fixture battalion starts at level one"), Initial.Battalions[0].Level, 1);
	TestTrue(TEXT("Select battalion for its details"), Controller->SelectBattalion(BattalionId));

	int32 Notifications = 0;
	const FDelegateHandle Handle = Session->OnChanged().AddLambda([&Notifications] { ++Notifications; });
	const FFieldCommandResult Upgrade = Session->UpgradeBattalionForTest(BattalionId);
	TestTrue(TEXT("Upgrade succeeds with sufficient gold"), Upgrade.Succeeded());
	FFieldMatchSnapshot Upgraded = Session->GetSnapshot();
	TestEqual(TEXT("Successful upgrade adds one level"), Upgraded.Battalions[0].Level, 2);
	TestEqual(TEXT("Successful upgrade charges exactly once"), Upgraded.Gold, Initial.Gold - UFieldMatchSession::TestBattalionUpgradeCost);
	TestEqual(TEXT("Successful upgrade broadcasts one change"), Notifications, 1);

	TestTrue(TEXT("Set balance below test upgrade cost"), Session->SetGold(UFieldMatchSession::TestBattalionUpgradeCost - 1));
	Notifications = 0;
	const FFieldMatchSnapshot BeforeRejectedUpgrade = Session->GetSnapshot();
	const FFieldCommandResult Rejected = Session->UpgradeBattalionForTest(BattalionId);
	TestEqual(TEXT("Insufficient balance rejects upgrade"), Rejected.Code, EFieldCommandCode::InsufficientGold);
	const FFieldMatchSnapshot AfterRejectedUpgrade = Session->GetSnapshot();
	TestEqual(TEXT("Rejected upgrade preserves level"), AfterRejectedUpgrade.Battalions[0].Level, BeforeRejectedUpgrade.Battalions[0].Level);
	TestEqual(TEXT("Rejected upgrade preserves balance"), AfterRejectedUpgrade.Gold, BeforeRejectedUpgrade.Gold);
	TestEqual(TEXT("Rejected upgrade emits no change notification"), Notifications, 0);

	Controller->ClearBattalionSelection();
	TestTrue(TEXT("Reselect battalion after reopening details"), Controller->SelectBattalion(BattalionId));
	const FFieldMatchSnapshot ReopenedDetails = Session->GetSnapshot();
	TestEqual(TEXT("Reopened details read the upgraded level"), ReopenedDetails.Battalions[0].Level, 2);
	Session->OnChanged().Remove(Handle);
	Session->StopClock();
	return true;
}

#endif
