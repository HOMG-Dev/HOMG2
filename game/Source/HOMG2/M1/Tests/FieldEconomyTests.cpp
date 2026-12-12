#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/AutomationCommon.h"
#include "M1/FieldMatchSession.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFieldEconomyTest, "HOMG2.M1.Economy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFieldEconomyTest::RunTest(const FString&)
{
	FTestWorldWrapper World;
	if (!World.CreateTestWorld(EWorldType::Game) || !World.BeginPlayInTestWorld()) return false;
	TStrongObjectPtr<UFieldMatchSession> A(NewObject<UFieldMatchSession>(World.GetTestWorld()));
	TStrongObjectPtr<UFieldMatchSession> B(NewObject<UFieldMatchSession>(World.GetTestWorld()));
	TStrongObjectPtr<UFieldMatchSession> Single(NewObject<UFieldMatchSession>(World.GetTestWorld()));
	A->InitializeFixture();
	B->InitializeFixture();
	Single->InitializeFixture(true);
	if (!A->ConfigureAndStartClock(World.GetTestWorld(), 5, .4f, .5f) ||
		!B->ConfigureAndStartClock(World.GetTestWorld(), 60, 20, 5) ||
		!Single->ConfigureAndStartClock(World.GetTestWorld(), 60, 20, 5, true)) return false;
	using Outcome = EFieldEconomyOutcome;
	TestTrue(TEXT("No M1 shelf for single round"), Single->GetSnapshot().EquipmentShopOffers.IsEmpty());
	TestFalse(TEXT("Single round rejects refresh"), Single->RefreshEquipmentShop().Succeeded());
	const auto Initial = A->GetSnapshot();
	const auto Other = B->GetSnapshot();
	if (Initial.EquipmentShopOffers.IsEmpty() || Other.EquipmentShopOffers.IsEmpty()) return false;
	const auto Offer = Initial.EquipmentShopOffers[0];
	const auto Battalion = Initial.Battalions[0];
	TestFalse(TEXT("Foreign offer rejected"), B->PurchaseEquipmentShopOffer(Offer.Id).Succeeded());
	TestTrue(TEXT("Owner purchases"), A->PurchaseEquipmentShopOffer(Offer.Id).Succeeded());
	TestTrue(TEXT("Item upgrade"), A->UpgradeEquipment(Offer.Id, 1).Succeeded());
	TestFalse(TEXT("Reject stale upgrade"), A->UpgradeEquipment(Offer.Id, 1).Succeeded());
	TestTrue(TEXT("Battalion upgrade"), A->UpgradeBattalion(Battalion.Id).Succeeded());
	TestEqual(TEXT("Exactly one of each charge"), A->GetSnapshot().Gold, Initial.Gold - Offer.Price - 15 - Battalion.UpgradeCost);
	TestTrue(TEXT("Equip upgraded item"), A->EquipEquipmentToMember(Battalion.Id, Battalion.Members[0].Id,
		EFieldEquipmentSlot::PrimarySpecialization, Offer.Id).Succeeded());
	TestFalse(TEXT("Cannot submit before settlement"), A->SubmitEconomyOutcome(1, Outcome::Advantage));
	auto Until = [&](EFieldMatchPhase Phase)
	{
		for (int32 I = 0; I < 20 && A->GetSnapshot().Phase != Phase; ++I)
			if (!World.TickTestWorld(.1f)) return false;
		return A->GetSnapshot().Phase == Phase;
	};
	const int32 Incomes[] = {25,30,35,40,45,45,40,25,30,25};
	for (int32 Round = 1; Round <= UE_ARRAY_COUNT(Incomes); ++Round)
	{
		const auto Before = A->GetSnapshot();
		if (!A->Ready() || !Until(EFieldMatchPhase::Settlement)) return false;
		TestFalse(TEXT("Wrong round rejected"), A->SubmitEconomyOutcome(Round+1, Outcome::Advantage));
		TestFalse(TEXT("Invalid outcome rejected"), A->SubmitEconomyOutcome(Round, static_cast<Outcome>(99)));
		if (Round != 9)
		{
			TestTrue(TEXT("Submit once"), A->SubmitEconomyOutcome(Round, Round == 7 ? Outcome::Advantage : Outcome::Disadvantage));
			TestFalse(TEXT("Duplicate rejected"), A->SubmitEconomyOutcome(Round, Outcome::Neutral));
		}
		TestEqual(TEXT("No early payout"), A->GetSnapshot().Gold, Before.Gold);
		if (!Until(EFieldMatchPhase::Deployment)) return false;
		const auto Now = A->GetSnapshot();
		TestEqual(TEXT("Capped streak, reset on advantage or no input"), Now.Gold, Before.Gold + Incomes[Round-1]);
		TestEqual(TEXT("Growth retained"), Now.Battalions[0].Level, 2);
		const auto Item = Now.Battalions[0].Members[0].PrimarySpecialization;
		TestEqual(TEXT("Same instance"), Item.Id, Offer.Id);
		TestEqual(TEXT("Same item level"), Item.Level, 2);
		TestNotEqual(TEXT("New shelf"), Now.EquipmentShopOffers[0].Id, Before.EquipmentShopOffers[0].Id);
	}
	TestTrue(TEXT("Return to inventory"), A->UnequipEquipmentFromMember(Battalion.Id, Battalion.Members[0].Id,
		EFieldEquipmentSlot::PrimarySpecialization).Succeeded());
	TestTrue(TEXT("Last recipe"), A->UpgradeEquipment(Offer.Id, 2).Succeeded());
	const int32 Balance = A->GetSnapshot().Gold;
	TestFalse(TEXT("Level cap"), A->UpgradeEquipment(Offer.Id, 3).Succeeded());
	TestEqual(TEXT("No charge at cap"), A->GetSnapshot().Gold, Balance);
	TestEqual(TEXT("Private shelf"), B->GetSnapshot().EquipmentShopOffers[0].Id, Other.EquipmentShopOffers[0].Id);
	TestEqual(TEXT("Private inventory"), B->GetSnapshot().Inventory.Num(), Other.Inventory.Num());
	TestEqual(TEXT("Private balance"), B->GetSnapshot().Gold, Other.Gold);
	A->StopClock(); B->StopClock(); Single->StopClock();
	return true;
}
#endif
