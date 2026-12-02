#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFieldEquipmentLoadoutTest, "HOMG2.M1.EquipmentLoadout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFieldEquipmentLoadoutTest::RunTest(const FString&)
{
	FTestWorldWrapper TestWorld;
	if (!TestTrue(TEXT("Create loadout test world"), TestWorld.CreateTestWorld(EWorldType::Game))) return false;
	UWorld* World = TestWorld.GetTestWorld();
	World->GetWorldSettings()->DefaultGameMode = AFieldGameMode::StaticClass();
	if (!TestWorld.BeginPlayInTestWorld()) return false;
	AFieldGameMode* GameMode = World->GetAuthGameMode<AFieldGameMode>();
	UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
	if (!TestNotNull(TEXT("GameMode owns the loadout session"), Session)) return false;

	FFieldMatchSnapshot State = Session->GetSnapshot();
	const FGuid BattalionId = State.Battalions[0].Id;
	const FGuid FirstMemberId = State.Battalions[0].Members[0].Id;
	const FGuid SecondMemberId = State.Battalions[0].Members[1].Id;
	TArray<FGuid> EquipmentIds;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FFieldEquipmentShopOfferSnapshot Offer = State.EquipmentShopOffers[Index];
		EquipmentIds.Add(Offer.Id);
		TestTrue(TEXT("Fixture offers can be purchased"), Session->PurchaseEquipmentShopOffer(Offer.Id).Succeeded());
		State = Session->GetSnapshot();
	}
	TestEqual(TEXT("Three purchased instances enter inventory"), State.Inventory.Num(), 4);

	auto CountOwners = [](const FFieldMatchSnapshot& Snapshot, const FGuid& EquipmentId)
	{
		int32 Count = 0;
		for (const FFieldEquipmentSnapshot& Item : Snapshot.Inventory)
		{
			Count += Item.Id == EquipmentId ? 1 : 0;
		}
		auto CountMemberItems = [&EquipmentId, &Count](const TArray<FFieldMemberSnapshot>& Members)
		{
			for (const FFieldMemberSnapshot& Member : Members)
			{
				Count += Member.bHasPrimarySpecialization && Member.PrimarySpecialization.Id == EquipmentId ? 1 : 0;
				Count += Member.bHasSecondarySpecialization && Member.SecondarySpecialization.Id == EquipmentId ? 1 : 0;
			}
		};
		for (const FFieldBattalionSnapshot& Battalion : Snapshot.Battalions)
		{
			CountMemberItems(Battalion.Members);
			CountMemberItems(Battalion.EnRouteMembers);
		}
		CountMemberItems(Snapshot.AvailableMembers);
		return Count;
	};

	TestTrue(TEXT("Equip first item in primary slot"), Session->EquipEquipmentToMember(BattalionId, FirstMemberId,
		EFieldEquipmentSlot::PrimarySpecialization, EquipmentIds[0]).Succeeded());
	TestTrue(TEXT("Equip second item in secondary slot"), Session->EquipEquipmentToMember(BattalionId, FirstMemberId,
		EFieldEquipmentSlot::SecondarySpecialization, EquipmentIds[1]).Succeeded());
	State = Session->GetSnapshot();
	const FFieldMemberSnapshot* FirstMember = State.Battalions[0].Members.FindByPredicate(
		[&FirstMemberId](const FFieldMemberSnapshot& Member) { return Member.Id == FirstMemberId; });
	TestNotNull(TEXT("First soldier remains in roster"), FirstMember);
	if (!FirstMember) return false;
	TestEqual(TEXT("Primary slot holds first equipment"), FirstMember->PrimarySpecialization.Id, EquipmentIds[0]);
	TestEqual(TEXT("Secondary slot holds second equipment"), FirstMember->SecondarySpecialization.Id, EquipmentIds[1]);
	TestEqual(TEXT("First equipped item has one owner"), CountOwners(State, EquipmentIds[0]), 1);
	TestEqual(TEXT("Second equipped item has one owner"), CountOwners(State, EquipmentIds[1]), 1);
	TestEqual(TEXT("Third purchased item remains in inventory"), CountOwners(State, EquipmentIds[2]), 1);

	TestTrue(TEXT("Replace primary slot with third item"), Session->EquipEquipmentToMember(BattalionId, FirstMemberId,
		EFieldEquipmentSlot::PrimarySpecialization, EquipmentIds[2]).Succeeded());
	State = Session->GetSnapshot();
	FirstMember = State.Battalions[0].Members.FindByPredicate(
		[&FirstMemberId](const FFieldMemberSnapshot& Member) { return Member.Id == FirstMemberId; });
	TestEqual(TEXT("Replacement occupies primary slot"), FirstMember->PrimarySpecialization.Id, EquipmentIds[2]);
	TestTrue(TEXT("Replaced item returns to inventory"), State.Inventory.ContainsByPredicate(
		[&EquipmentIds](const FFieldEquipmentSnapshot& Item) { return Item.Id == EquipmentIds[0]; }));
	for (const FGuid& EquipmentId : EquipmentIds)
	{
		TestEqual(TEXT("Replacement preserves single ownership"), CountOwners(State, EquipmentId), 1);
	}

	TestTrue(TEXT("Unequip secondary slot"), Session->UnequipEquipmentFromMember(BattalionId, FirstMemberId,
		EFieldEquipmentSlot::SecondarySpecialization).Succeeded());
	State = Session->GetSnapshot();
	FirstMember = State.Battalions[0].Members.FindByPredicate(
		[&FirstMemberId](const FFieldMemberSnapshot& Member) { return Member.Id == FirstMemberId; });
	TestFalse(TEXT("Secondary slot is empty after unequip"), FirstMember->bHasSecondarySpecialization);
	TestTrue(TEXT("Unequipped item returns to inventory"), State.Inventory.ContainsByPredicate(
		[&EquipmentIds](const FFieldEquipmentSnapshot& Item) { return Item.Id == EquipmentIds[1]; }));
	for (const FGuid& EquipmentId : EquipmentIds)
	{
		TestEqual(TEXT("Unequip preserves single ownership"), CountOwners(State, EquipmentId), 1);
	}

	const FFieldMemberSnapshot* SecondMember = State.Battalions[0].Members.FindByPredicate(
		[&SecondMemberId](const FFieldMemberSnapshot& Member) { return Member.Id == SecondMemberId; });
	TestNotNull(TEXT("Second soldier remains in roster"), SecondMember);
	if (!SecondMember) return false;
	TestFalse(TEXT("Second soldier primary slot starts empty"), SecondMember->bHasPrimarySpecialization);
	TestTrue(TEXT("Equip a different item to second soldier"), Session->EquipEquipmentToMember(BattalionId, SecondMemberId,
		EFieldEquipmentSlot::PrimarySpecialization, EquipmentIds[0]).Succeeded());
	State = Session->GetSnapshot();
	FirstMember = State.Battalions[0].Members.FindByPredicate(
		[&FirstMemberId](const FFieldMemberSnapshot& Member) { return Member.Id == FirstMemberId; });
	SecondMember = State.Battalions[0].Members.FindByPredicate(
		[&SecondMemberId](const FFieldMemberSnapshot& Member) { return Member.Id == SecondMemberId; });
	TestEqual(TEXT("Switching soldiers preserves first soldier loadout"), FirstMember->PrimarySpecialization.Id, EquipmentIds[2]);
	TestEqual(TEXT("Second soldier displays its own loadout"), SecondMember->PrimarySpecialization.Id, EquipmentIds[0]);
	for (const FGuid& EquipmentId : EquipmentIds)
	{
		TestEqual(TEXT("Independent loadouts preserve single ownership"), CountOwners(State, EquipmentId), 1);
	}

	TestTrue(TEXT("Removing equipped soldier succeeds"), Session->RemoveMemberFromBattalion(BattalionId, SecondMemberId).Succeeded());
	State = Session->GetSnapshot();
	TestTrue(TEXT("Removing a soldier returns its equipment to inventory"), State.Inventory.ContainsByPredicate(
		[&EquipmentIds](const FFieldEquipmentSnapshot& Item) { return Item.Id == EquipmentIds[0]; }));
	for (const FGuid& EquipmentId : EquipmentIds)
	{
		TestEqual(TEXT("Roster removal preserves single ownership"), CountOwners(State, EquipmentId), 1);
	}

	Session->StopClock();
	return true;
}

#endif
