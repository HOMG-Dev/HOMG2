#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "M1/FieldTransport.h"
#include "Components/BoxComponent.h"
#include "GameFramework/WorldSettings.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFieldRosterCapacityTest, "HOMG2.M1.RosterCapacity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFieldRosterCapacityTest::RunTest(const FString&)
{
	FTestWorldWrapper TestWorld;
	if (!TestTrue(TEXT("Create field world"), TestWorld.CreateTestWorld(EWorldType::Game)))
	{
		return false;
	}
	UWorld* World = TestWorld.GetTestWorld();
	World->GetWorldSettings()->DefaultGameMode = AFieldGameMode::StaticClass();
	if (!TestWorld.BeginPlayInTestWorld())
	{
		return false;
	}
	AFieldGameMode* GameMode = World->GetAuthGameMode<AFieldGameMode>();
	UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
	if (!TestNotNull(TEXT("GameMode owns a session"), Session))
	{
		return false;
	}

	const FFieldMatchSnapshot Initial = Session->GetSnapshot();
	if (!TestEqual(TEXT("One fixture battalion"), Initial.Battalions.Num(), 1) ||
		!TestEqual(TEXT("Six available fixture members"), Initial.AvailableMembers.Num(), 6))
	{
		return false;
	}
	const FGuid BattalionId = Initial.Battalions[0].Id;
	const FVector BattalionLocation = Initial.Battalions[0].Location;
	const FGuid OriginalEnRouteId = Initial.Battalions[0].EnRouteMembers[0].Id;

	for (int32 Index = 0; Index < 5; ++Index)
	{
		const FFieldCommandResult Result = Session->AddMemberToTransit(BattalionId, Initial.AvailableMembers[Index].Id);
		TestTrue(TEXT("Available member enters transit"), Result.Succeeded());
	}
    auto Tick = [&](int32 Count)
    {
        for (int32 I = 0; I < Count; ++I) if (!TestWorld.TickTestWorld(.1f)) return false;
        return true;
    };
    AActor* Wall = World->SpawnActor<AActor>();
    UBoxComponent* Box = NewObject<UBoxComponent>(Wall);
    Wall->SetRootComponent(Box);
    Box->InitBoxExtent(FVector(60, 4000, 300));
    Box->SetCollisionProfileName(TEXT("BlockAll"));
    Box->RegisterComponent();
    Wall->SetActorLocation(FVector(-3250, 0, 0));
    if (!Tick(55)) return false;
    const AFieldTransport* Carrier = Session->FindTransport(OriginalEnRouteId);
    if (!TestNotNull(TEXT("Physical courier still in transit"), Carrier)) return false;
    TestTrue(TEXT("Obstructed route cannot skip the wall"), Carrier->IsBlocked() &&
        Carrier->GetActorLocation().X > -3700 && Carrier->GetActorLocation().X < -3250);
    FUnitSimulationSnapshot Moving;
    TestTrue(TEXT("Mass location follows the blocked courier"), GameMode->GetUnitModel()->ReadSimulationUnit(OriginalEnRouteId, Moving)
        && Moving.Location.Equals(Carrier->GetActorLocation()));
    const auto AtCapacity = Session->GetSnapshot();
    TestEqual(TEXT("Three members present"), AtCapacity.Battalions[0].Members.Num(), 3);
    TestEqual(TEXT("Six members remain en route"), AtCapacity.Battalions[0].EnRouteMembers.Num(), 6);
    TestEqual(TEXT("Blocked couriers reserve slots"), Session->AddMemberToTransit(BattalionId,
        AtCapacity.AvailableMembers[0].Id).Code, EFieldCommandCode::CapacityExceeded);
    Wall->Destroy();
    if (!Tick(45)) return false;
    TestNull(TEXT("Arrival releases physical transport"), Session->FindTransport(OriginalEnRouteId));
	FFieldMatchSnapshot Full = Session->GetSnapshot();
	TestEqual(TEXT("Arrival yields nine present members"), Full.Battalions[0].Members.Num(), 9);
	TestEqual(TEXT("Arrival leaves no members en route"), Full.Battalions[0].EnRouteMembers.Num(), 0);

	const FGuid RemovedMemberId = Full.Battalions[0].Members[0].Id;
	const FFieldCommandResult Removal = Session->RemoveMemberFromBattalion(BattalionId, RemovedMemberId);
	TestTrue(TEXT("Removing a member succeeds"), Removal.Succeeded());
	const FFieldMatchSnapshot AfterRemoval = Session->GetSnapshot();
	TestEqual(TEXT("Removal updates present count"), AfterRemoval.Battalions[0].Members.Num(), 8);
	TestTrue(TEXT("Removed member returns to available pool"), AfterRemoval.AvailableMembers.ContainsByPredicate(
		[&RemovedMemberId](const FFieldMemberSnapshot& Member) { return Member.Id == RemovedMemberId; }));
	TestEqual(TEXT("Battalion ID remains stable"), AfterRemoval.Battalions[0].Id, BattalionId);
	TestEqual(TEXT("Battalion location remains stable"), AfterRemoval.Battalions[0].Location, BattalionLocation);
    const FGuid Patient = AfterRemoval.Battalions[0].Members[0].Id;
    const FGuid Primary = Initial.Inventory[0].Id;
    const FGuid Secondary = Initial.EquipmentShopOffers[0].Id;
    if (!Session->PurchaseEquipmentShopOffer(Secondary).Succeeded() ||
        !Session->EquipEquipmentToMember(BattalionId, Patient, EFieldEquipmentSlot::PrimarySpecialization, Primary).Succeeded() ||
        !Session->EquipEquipmentToMember(BattalionId, Patient, EFieldEquipmentSlot::SecondarySpecialization, Secondary).Succeeded())
        return false;
    TestTrue(TEXT("Accept authoritative casualty"), GameMode->GetUnitModel()->SetHealth(Patient, 0.f));
    TestFalse(TEXT("Cannot bypass hospital via manual removal"), Session->RemoveMemberFromBattalion(BattalionId, Patient).Succeeded());
    if (!Tick(5)) return false;
    TestEqual(TEXT("Patient carried separately"), Session->GetSnapshot().EvacuatingMembers.Num(), 1);
    TestFalse(TEXT("Patient cannot deploy before recovery"), Session->AddMemberToTransit(BattalionId, Patient).Succeeded());
    if (!Tick(55)) return false;
    TestEqual(TEXT("Hospital releases patient"), Session->GetSnapshot().EvacuatingMembers.Num(), 0);
    TestTrue(TEXT("Former patient can redeploy"), Session->AddMemberToTransit(BattalionId, Patient).Succeeded());
    if (!Tick(5)) return false;
    TestNotNull(TEXT("Return trip is physical"), Session->FindTransport(Patient));
    if (!Tick(40)) return false;
    const auto Final = Session->GetSnapshot();
    const auto& Returned = Final.Battalions[0].Members.Last();
    TestEqual(TEXT("Same identity"), Returned.Id, Patient);
    TestEqual(TEXT("No injury penalty"), Returned.Condition, EFieldUnitCondition::Healthy);
    TestEqual(TEXT("Primary preserved"), Returned.PrimarySpecialization.Id, Primary);
    TestEqual(TEXT("Secondary preserved"), Returned.SecondarySpecialization.Id, Secondary);
    TestEqual(TEXT("No duplicated equipment"), Final.Inventory.Num(), 0);
    TestTrue(TEXT("Fresh Mass state after hospital"), GameMode->GetUnitModel()->ReadSimulationUnit(Patient, Moving)
        && Moving.CurrentHealth == Moving.MaximumHealth && Moving.CurrentOrganization == Moving.MaximumOrganization);
    const auto Reserve = Final.AvailableMembers[0].Id;
    TestTrue(TEXT("Dispatch reserve"), Session->AddMemberToTransit(BattalionId, Reserve).Succeeded());
    if (!Tick(10)) return false;
    const auto* Inbound = Session->FindTransport(Reserve);
    if (!TestNotNull(TEXT("Reserve moving"), Inbound)) return false;
    const FVector Pickup = Inbound->GetActorLocation();
    TestTrue(TEXT("In-transit casualty"), GameMode->GetUnitModel()->SetHealth(Reserve, 0.f));
    for (int32 I=0; I<12 && Session->GetSnapshot().EvacuatingMembers.IsEmpty(); ++I)
        if (!TestWorld.TickTestWorld(.02f)) return false;
    const auto* Outbound = Session->FindTransport(Reserve);
    if (!TestNotNull(TEXT("Stretcher departing from actual location"), Outbound)) return false;
    AddInfo(FString::Printf(TEXT("Pickup %s -> %s"), *Pickup.ToString(), *Outbound->GetActorLocation().ToString()));
    TestTrue(TEXT("No jump to battalion or hospital"), Outbound->GetActorLocation().X < Pickup.X &&
        FVector::Dist(Pickup, Outbound->GetActorLocation()) <= 36.1);
    if (!Tick(30)) return false;
    TestTrue(TEXT("Recovered once after interruption"), Session->GetSnapshot().AvailableMembers.Num() == Final.AvailableMembers.Num() &&
        Session->GetSnapshot().AvailableMembers.FilterByPredicate([Reserve](const auto& M) { return M.Id == Reserve; }).Num() == 1 && !GameMode->GetUnitModel()->HasUnit(Reserve));
	Session->StopClock();
	return true;
}

#endif
