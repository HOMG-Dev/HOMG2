#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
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
	for (int32 Index = 0; Index < 5; ++Index)
	{
		const FFieldCommandResult Result = Session->ArriveEnRouteMember(BattalionId, Initial.AvailableMembers[Index].Id);
		TestTrue(TEXT("Reinforcement arrival succeeds"), Result.Succeeded());
	}

	FFieldMatchSnapshot AtCapacity = Session->GetSnapshot();
	TestEqual(TEXT("Eight members are present"), AtCapacity.Battalions[0].Members.Num(), 8);
	TestEqual(TEXT("One member remains en route"), AtCapacity.Battalions[0].EnRouteMembers.Num(), 1);
	const FFieldCommandResult Overflow = Session->AddMemberToTransit(BattalionId, AtCapacity.AvailableMembers[0].Id);
	TestEqual(TEXT("Tenth member is rejected"), Overflow.Code, EFieldCommandCode::CapacityExceeded);
	TestEqual(TEXT("Rejected request does not change present count"), Session->GetSnapshot().Battalions[0].Members.Num(), 8);
	TestEqual(TEXT("Rejected request does not change en-route count"), Session->GetSnapshot().Battalions[0].EnRouteMembers.Num(), 1);

	const FFieldCommandResult Arrival = Session->ArriveEnRouteMember(BattalionId, OriginalEnRouteId);
	TestTrue(TEXT("Final reinforcement arrival succeeds"), Arrival.Succeeded());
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
	Session->StopClock();
	return true;
}

#endif
