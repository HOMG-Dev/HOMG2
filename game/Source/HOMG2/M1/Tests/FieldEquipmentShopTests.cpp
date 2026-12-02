#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "InputCoreTypes.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M1/FieldPlayerController.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFieldEquipmentShopTest, "HOMG2.M1.EquipmentShop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFieldEquipmentShopTest::RunTest(const FString&)
{
	FTestWorldWrapper WorldA;
	FTestWorldWrapper WorldB;
	AFieldPlayerController* ControllerA = nullptr;
	AFieldPlayerController* ControllerB = nullptr;
	auto StartPlayer = [this](FTestWorldWrapper& TestWorld, AFieldPlayerController*& OutController)
		-> UFieldMatchSession*
	{
		if (!TestTrue(TEXT("Create test player world"), TestWorld.CreateTestWorld(EWorldType::Game))) return nullptr;
		UWorld* World = TestWorld.GetTestWorld();
		World->GetWorldSettings()->DefaultGameMode = AFieldGameMode::StaticClass();
		OutController = World->SpawnActor<AFieldPlayerController>();
		if (!TestNotNull(TEXT("Spawn test player controller"), OutController) || !TestWorld.BeginPlayInTestWorld())
		{
			return nullptr;
		}
		AFieldGameMode* GameMode = World->GetAuthGameMode<AFieldGameMode>();
		return GameMode ? GameMode->GetMatchSession() : nullptr;
	};
	UFieldMatchSession* SessionA = StartPlayer(WorldA, ControllerA);
	UFieldMatchSession* SessionB = StartPlayer(WorldB, ControllerB);
	if (!TestNotNull(TEXT("First player has a session"), SessionA) ||
		!TestNotNull(TEXT("Second player has a session"), SessionB))
	{
		return false;
	}

	FFieldMatchSnapshot InitialA = SessionA->GetSnapshot();
	const FFieldMatchSnapshot InitialB = SessionB->GetSnapshot();
	if (!TestEqual(TEXT("Shop has three equipment offers"), InitialA.EquipmentShopOffers.Num(), 3) ||
		!TestEqual(TEXT("Second shop has three equipment offers"), InitialB.EquipmentShopOffers.Num(), 3))
	{
		return false;
	}
	const TArray<FName> EquipmentKinds = {
		TEXT("TestOptic"), TEXT("TestRadio"), TEXT("TestMedkit"), TEXT("TestSmokeGrenade"), TEXT("TestArmor")
	};
	for (const FFieldEquipmentShopOfferSnapshot& Offer : InitialA.EquipmentShopOffers)
	{
		TestTrue(TEXT("Shop contains equipment, not a soldier"), EquipmentKinds.Contains(Offer.Kind));
	}

	int32 ChangesA = 0;
	const FDelegateHandle HandleA = SessionA->OnChanged().AddLambda([&ChangesA] { ++ChangesA; });
	const FInputKeyEventArgs RefreshPress = FInputKeyEventArgs::CreateSimulated(EKeys::R, IE_Pressed, 1.0f);
	TestTrue(TEXT("R press is handled"), ControllerA->InputKey(RefreshPress));
	FFieldMatchSnapshot AfterKeyRefresh = SessionA->GetSnapshot();
	TestEqual(TEXT("R press charges once"), AfterKeyRefresh.Gold, InitialA.Gold - UFieldMatchSession::EquipmentShopRefreshCost);
	TestEqual(TEXT("R press emits one notification"), ChangesA, 1);
	TestEqual(TEXT("One input refresh changes only the shelf sequence"),
		AfterKeyRefresh.EquipmentShopOffers[0].Kind, InitialA.EquipmentShopOffers[1].Kind);
	TestEqual(TEXT("Refresh does not create inventory"), AfterKeyRefresh.Inventory.Num(), InitialA.Inventory.Num());
	const FInputKeyEventArgs RefreshRepeat = FInputKeyEventArgs::CreateSimulated(EKeys::R, IE_Repeat, 1.0f);
	ControllerA->InputKey(RefreshRepeat);
	TestEqual(TEXT("Key repeat does not charge again"), SessionA->GetSnapshot().Gold, AfterKeyRefresh.Gold);
	TestEqual(TEXT("Key repeat does not refresh again"), SessionA->GetSnapshot().EquipmentShopOffers[0].Kind,
		AfterKeyRefresh.EquipmentShopOffers[0].Kind);
	TestEqual(TEXT("Key repeat emits no notification"), ChangesA, 1);

	TestTrue(TEXT("Second player refreshes through the shared controller operation"), ControllerB->RefreshEquipmentShop());
	TestEqual(TEXT("Second player pays independently"), SessionB->GetSnapshot().Gold,
		InitialB.Gold - UFieldMatchSession::EquipmentShopRefreshCost);
	TestEqual(TEXT("First player shelf is unchanged by second player"),
		SessionA->GetSnapshot().EquipmentShopOffers[0].Kind, AfterKeyRefresh.EquipmentShopOffers[0].Kind);

	TestTrue(TEXT("Button operation refreshes through the same controller path"), ControllerA->RefreshEquipmentShop());
	const FFieldMatchSnapshot AfterButtonRefresh = SessionA->GetSnapshot();
	TestEqual(TEXT("Button refresh charges once"), AfterButtonRefresh.Gold,
		AfterKeyRefresh.Gold - UFieldMatchSession::EquipmentShopRefreshCost);
	TestEqual(TEXT("Button refresh advances this player's shelf"),
		AfterButtonRefresh.EquipmentShopOffers[0].Kind, InitialA.EquipmentShopOffers[2].Kind);
	TestEqual(TEXT("Second player's shelf remains independent"),
		SessionB->GetSnapshot().EquipmentShopOffers[0].Kind, InitialB.EquipmentShopOffers[1].Kind);

	TestTrue(TEXT("Set insufficient balance"), SessionA->SetGold(UFieldMatchSession::EquipmentShopRefreshCost - 1));
	const FFieldMatchSnapshot BeforeRejectedRefresh = SessionA->GetSnapshot();
	const int32 BeforeRejectedNotifications = ChangesA;
	const FFieldCommandResult Rejected = SessionA->RefreshEquipmentShop();
	TestEqual(TEXT("Insufficient balance is rejected"), Rejected.Code, EFieldCommandCode::InsufficientGold);
	const FFieldMatchSnapshot AfterRejectedRefresh = SessionA->GetSnapshot();
	TestEqual(TEXT("Rejected refresh preserves gold"), AfterRejectedRefresh.Gold, BeforeRejectedRefresh.Gold);
	TestEqual(TEXT("Rejected refresh preserves shelf count"), AfterRejectedRefresh.EquipmentShopOffers.Num(),
		BeforeRejectedRefresh.EquipmentShopOffers.Num());
	for (int32 Index = 0; Index < BeforeRejectedRefresh.EquipmentShopOffers.Num(); ++Index)
	{
		TestEqual(TEXT("Rejected refresh preserves each offer"), AfterRejectedRefresh.EquipmentShopOffers[Index].Kind,
			BeforeRejectedRefresh.EquipmentShopOffers[Index].Kind);
	}
	TestEqual(TEXT("Rejected refresh emits no notification"), ChangesA, BeforeRejectedNotifications);
	TestEqual(TEXT("Shop refresh never creates inventory items"), AfterRejectedRefresh.Inventory.Num(), InitialA.Inventory.Num());

	TestTrue(TEXT("Restore balance for phase-gate check"), SessionA->SetGold(100));
	TestTrue(TEXT("Advance to spectating"), SessionA->Ready());
	const FFieldMatchSnapshot BeforeSpectatingRefresh = SessionA->GetSnapshot();
	const FFieldCommandResult SpectatingRefresh = SessionA->RefreshEquipmentShop();
	TestEqual(TEXT("Refresh is rejected outside deployment"), SpectatingRefresh.Code, EFieldCommandCode::WrongPhase);
	const FFieldMatchSnapshot AfterSpectatingRefresh = SessionA->GetSnapshot();
	TestEqual(TEXT("Phase rejection preserves gold"), AfterSpectatingRefresh.Gold, BeforeSpectatingRefresh.Gold);
	TestEqual(TEXT("Phase rejection preserves offers"), AfterSpectatingRefresh.EquipmentShopOffers[0].Kind,
		BeforeSpectatingRefresh.EquipmentShopOffers[0].Kind);

	SessionA->OnChanged().Remove(HandleA);
	SessionA->StopClock();
	SessionB->StopClock();
	return true;
}

#endif
