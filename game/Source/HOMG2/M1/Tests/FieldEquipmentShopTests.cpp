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
		TestTrue(TEXT("Each offer has a unique purchase ID"), Offer.Id.IsValid());
		TestTrue(TEXT("Each offer has a specialization"), !Offer.Specialization.IsNone());
		TestTrue(TEXT("Each offer has a positive test price"), Offer.Price > 0);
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

	const FFieldMatchSnapshot BeforeUnrelatedKeys = SessionA->GetSnapshot();
	const FInputKeyEventArgs ShiftPress = FInputKeyEventArgs::CreateSimulated(EKeys::LeftShift, IE_Pressed, 1.0f);
	ControllerA->InputKey(ShiftPress);
	const FInputKeyEventArgs PanDPress = FInputKeyEventArgs::CreateSimulated(EKeys::D, IE_Pressed, 1.0f);
	ControllerA->InputKey(PanDPress);
	const FFieldMatchSnapshot AfterUnrelatedKeys = SessionA->GetSnapshot();
	TestEqual(TEXT("Shift does not refresh the equipment shop"), AfterUnrelatedKeys.Gold, BeforeUnrelatedKeys.Gold);
	TestEqual(TEXT("D camera pan does not refresh the equipment shop"),
		AfterUnrelatedKeys.EquipmentShopOffers[0].Kind, BeforeUnrelatedKeys.EquipmentShopOffers[0].Kind);
	TestEqual(TEXT("Unrelated keys emit no shop notification"), ChangesA, 1);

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

	const FFieldEquipmentShopOfferSnapshot PurchasedOffer = AfterButtonRefresh.EquipmentShopOffers[0];
	TestTrue(TEXT("Purchase offer succeeds"), SessionA->PurchaseEquipmentShopOffer(PurchasedOffer.Id).Succeeded());
	FFieldMatchSnapshot AfterPurchase = SessionA->GetSnapshot();
	TestEqual(TEXT("Purchase charges exactly the listed price"), AfterPurchase.Gold,
		AfterButtonRefresh.Gold - PurchasedOffer.Price);
	TestEqual(TEXT("Purchase adds one inventory instance"), AfterPurchase.Inventory.Num(), AfterButtonRefresh.Inventory.Num() + 1);
	TestTrue(TEXT("Purchased instance retains the offer ID"), AfterPurchase.Inventory.Last().Id == PurchasedOffer.Id);
	TestEqual(TEXT("Purchased instance retains equipment kind"), AfterPurchase.Inventory.Last().Kind, PurchasedOffer.Kind);
	TestEqual(TEXT("Purchased instance retains specialization"), AfterPurchase.Inventory.Last().Specialization,
		PurchasedOffer.Specialization);
	TestEqual(TEXT("Purchased instance retains price"), AfterPurchase.Inventory.Last().Price, PurchasedOffer.Price);
	TestTrue(TEXT("Purchase marks the offer sold"), AfterPurchase.EquipmentShopOffers[0].bSold);

	const FFieldCommandResult DuplicatePurchase = SessionA->PurchaseEquipmentShopOffer(PurchasedOffer.Id);
	TestEqual(TEXT("Duplicate purchase is rejected"), DuplicatePurchase.Code, EFieldCommandCode::OfferUnavailable);
	FFieldMatchSnapshot AfterDuplicate = SessionA->GetSnapshot();
	TestEqual(TEXT("Duplicate purchase does not charge again"), AfterDuplicate.Gold, AfterPurchase.Gold);
	TestEqual(TEXT("Duplicate purchase does not duplicate inventory"), AfterDuplicate.Inventory.Num(), AfterPurchase.Inventory.Num());
	TestTrue(TEXT("Duplicate purchase shows a reason"), AfterDuplicate.bEquipmentShopMessageIsError &&
		!AfterDuplicate.EquipmentShopMessage.IsEmpty());

	const FFieldEquipmentShopOfferSnapshot UnaffordableOffer = AfterDuplicate.EquipmentShopOffers[1];
	TestTrue(TEXT("Set balance below the next item's price"), SessionA->SetGold(UnaffordableOffer.Price - 1));
	const FFieldMatchSnapshot BeforeUnaffordable = SessionA->GetSnapshot();
	const FFieldCommandResult UnaffordablePurchase = SessionA->PurchaseEquipmentShopOffer(UnaffordableOffer.Id);
	TestEqual(TEXT("Insufficient balance prevents purchase"), UnaffordablePurchase.Code, EFieldCommandCode::InsufficientGold);
	const FFieldMatchSnapshot AfterUnaffordable = SessionA->GetSnapshot();
	TestEqual(TEXT("Failed purchase preserves balance"), AfterUnaffordable.Gold, BeforeUnaffordable.Gold);
	TestEqual(TEXT("Failed purchase preserves inventory"), AfterUnaffordable.Inventory.Num(), BeforeUnaffordable.Inventory.Num());
	TestFalse(TEXT("Failed purchase leaves offer available"), AfterUnaffordable.EquipmentShopOffers[1].bSold);
	TestTrue(TEXT("Insufficient balance shows a reason"), AfterUnaffordable.bEquipmentShopMessageIsError &&
		!AfterUnaffordable.EquipmentShopMessage.IsEmpty());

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
	TestEqual(TEXT("Shop refresh does not change existing inventory"), AfterRejectedRefresh.Inventory.Num(),
		AfterButtonRefresh.Inventory.Num() + 1);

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
