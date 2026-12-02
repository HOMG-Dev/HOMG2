#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M1/FieldPlayerController.h"
#include "Tests/AutomationCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFieldTargetSelectionTest, "HOMG2.M1.TargetSelection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFieldTargetSelectionTest::RunTest(const FString&)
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
	if (!TestNotNull(TEXT("GameMode owns a session"), Session))
	{
		return false;
	}
	const FFieldMatchSnapshot Initial = Session->GetSnapshot();
	if (!TestEqual(TEXT("Fixture has one battalion"), Initial.Battalions.Num(), 1))
	{
		return false;
	}
	const FGuid BattalionId = Initial.Battalions[0].Id;
	const FVector LastCommittedTarget(2200.0f, 400.0f, 0.0f);
	TestTrue(TEXT("Seed an earlier committed order"), Session->SetTestCommittedBattalionOrder(BattalionId, LastCommittedTarget));
	const FFieldBattalionOrderSnapshot CommittedBefore = Session->GetSnapshot().CommittedBattalionOrders[0];
	TestEqual(TEXT("Friendly-side ground previews as defense"),
		UFieldMatchSession::ClassifyBattalionOrderTarget(FVector(-1200.0f, 300.0f, 0.0f)), EFieldBattalionOrderType::Defend);
	TestEqual(TEXT("Enemy-side ground previews as attack"),
		UFieldMatchSession::ClassifyBattalionOrderTarget(FVector(1200.0f, 300.0f, 0.0f)), EFieldBattalionOrderType::Attack);

	TestTrue(TEXT("Select battalion"), Controller->SelectBattalion(BattalionId));
	TestTrue(TEXT("Enter target selection"), Session->BeginBattalionTargetSelection(BattalionId).Succeeded());
	TestTrue(TEXT("Target selection is active"), Session->IsBattalionTargetSelectionActive());
	TestTrue(TEXT("Escape is consumed by the active selection"), Controller->ConsumeEscapeForSelection());
	TestFalse(TEXT("Escape ends target selection"), Session->IsBattalionTargetSelectionActive());
	FFieldMatchSnapshot AfterCancel = Session->GetSnapshot();
	TestEqual(TEXT("Cancel leaves committed order count"), AfterCancel.CommittedBattalionOrders.Num(), 1);
	TestEqual(TEXT("Cancel preserves the committed target"), AfterCancel.CommittedBattalionOrders[0].TargetLocation, CommittedBefore.TargetLocation);
	TestEqual(TEXT("Cancel preserves the committed order type"), AfterCancel.CommittedBattalionOrders[0].Type, CommittedBefore.Type);
	TestTrue(TEXT("Cancel does not create a draft"), AfterCancel.DraftBattalionOrders.IsEmpty());

	TestTrue(TEXT("Re-enter target selection"), Session->BeginBattalionTargetSelection(BattalionId).Succeeded());
	const FVector FriendlyTarget(-1600.0f, 200.0f, 0.0f);
	TestTrue(TEXT("Click writes a friendly-side target draft"), Controller->SubmitBattalionTargetAtLocation(FriendlyTarget));
	FFieldMatchSnapshot FriendlyDraft = Session->GetSnapshot();
	TestEqual(TEXT("Friendly draft is classified as defense"), FriendlyDraft.DraftBattalionOrders[0].Type, EFieldBattalionOrderType::Defend);
	TestEqual(TEXT("Friendly draft stores its target"), FriendlyDraft.DraftBattalionOrders[0].TargetLocation, FriendlyTarget);

	TestTrue(TEXT("Begin retargeting"), Session->BeginBattalionTargetSelection(BattalionId).Succeeded());
	const FVector EnemyTarget(1600.0f, -250.0f, 0.0f);
	TestFalse(TEXT("Out-of-bounds map click is rejected"), Controller->SubmitBattalionTargetAtLocation(FVector(9000.0f, 0.0f, 0.0f)));
	TestTrue(TEXT("Rejected target keeps selection active"), Session->IsBattalionTargetSelectionActive());
	TestTrue(TEXT("Click writes an enemy-side target draft"), Controller->SubmitBattalionTargetAtLocation(EnemyTarget));
	const FFieldMatchSnapshot AfterDraft = Session->GetSnapshot();
	TestFalse(TEXT("Click exits target selection"), Session->IsBattalionTargetSelectionActive());
	TestEqual(TEXT("Retargeting replaces the existing draft"), AfterDraft.DraftBattalionOrders.Num(), 1);
	TestEqual(TEXT("Draft stores the target location"), AfterDraft.DraftBattalionOrders[0].TargetLocation, EnemyTarget);
	TestEqual(TEXT("Draft is classified as attack"), AfterDraft.DraftBattalionOrders[0].Type, EFieldBattalionOrderType::Attack);
	TestEqual(TEXT("Drafting does not overwrite the committed target"),
		AfterDraft.CommittedBattalionOrders[0].TargetLocation, CommittedBefore.TargetLocation);
	TestEqual(TEXT("Drafting does not overwrite the committed order type"),
		AfterDraft.CommittedBattalionOrders[0].Type, CommittedBefore.Type);

	TestTrue(TEXT("Start a new target selection"), Session->BeginBattalionTargetSelection(BattalionId).Succeeded());
	TestTrue(TEXT("Explicit cancellation succeeds"), Session->CancelBattalionTargetSelection().Succeeded());
	const FFieldMatchSnapshot AfterSecondCancel = Session->GetSnapshot();
	TestEqual(TEXT("Cancel preserves the previous draft"), AfterSecondCancel.DraftBattalionOrders[0].TargetLocation, EnemyTarget);
	TestEqual(TEXT("Cancel still preserves the committed target"),
		AfterSecondCancel.CommittedBattalionOrders[0].TargetLocation, CommittedBefore.TargetLocation);
	Session->StopClock();
	return true;
}

#endif
