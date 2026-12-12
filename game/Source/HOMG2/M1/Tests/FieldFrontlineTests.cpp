#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/AutomationCommon.h"
#include "M1/FieldMatchSession.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFieldFrontlineTest, "HOMG2.M1.FrontlineSnapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFieldFrontlineTest::RunTest(const FString&)
{
	FTestWorldWrapper TestWorld;
	if (!TestTrue(TEXT("Create world"), TestWorld.CreateTestWorld(EWorldType::Game))) return false;
	UWorld* World = TestWorld.GetTestWorld();
	UFieldMatchSession* Session = NewObject<UFieldMatchSession>(World);
	Session->InitializeFixture();
	const FFieldMatchSnapshot Snapshot = Session->GetSnapshot();
	TestTrue(TEXT("Frontline has multiple points"), Snapshot.Frontline.Num() >= 2);
	TestFalse(TEXT("Enemy frontline is not exposed"), Snapshot.Frontline.IsEmpty());
	const FVector Original = Snapshot.Frontline[0];
	TestTrue(TEXT("Switch sample frontline"), Session->ToggleFrontlineSample());
	TestNotEqual(TEXT("Sample changes line data"), Session->GetSnapshot().Frontline[0], Original);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFieldControlProjectionTest, "HOMG2.M1.ControlProjection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FFieldControlProjectionTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!Wrapper.CreateTestWorld(EWorldType::Game) || !Wrapper.BeginPlayInTestWorld()) return false;
    auto* World = Wrapper.GetTestWorld();
    TStrongObjectPtr<UFieldMatchSession> Session(NewObject<UFieldMatchSession>(World));
    Session->InitializeFixture(true);
    if (!Session->ConfigureAndStartClock(World, 15, 95, 10, true)) return false;
    TestFalse(TEXT("M2 refuses sample toggles"), Session->ToggleFrontlineSample());
    TestTrue(TEXT("No fixture polyline"), Session->GetSnapshot().Frontline.IsEmpty());
    const FVector East(1200, 100, 0), West(-1200, 100, 0), North(1200, 1400, 0);
    const FGuid Id = Session->GetSnapshot().Battalions[0].Id;
    Session->SampleControl({East, North}, {West});
    const auto Edges = Session->GetSnapshot().OwnFrontEdges;
    if (!TestEqual(TEXT("Two disconnected segments"), Edges.Num(), 4)) return false;
    for (const auto& P : Edges) TestEqual(TEXT("Only friendly edge"), P.X, 1500.0);
    TestTrue(TEXT("Select"), Session->BeginBattalionTargetSelection(Id).Succeeded());
    TestTrue(TEXT("Draft"), Session->SetBattalionOrderDraftTarget(East).Succeeded());
    TestTrue(TEXT("Commit"), Session->CommitBattalionOrderDraft(Id).Succeeded());
    if (!Session->GetSnapshot().CommittedBattalionOrders.Num()) return false;
    TestEqual(TEXT("Friendly east"), Session->GetSnapshot().CommittedBattalionOrders[0].Type, EFieldBattalionOrderType::Defend);
    TestEqual(TEXT("Rival west"), Session->ClassifyBattalionOrderTarget(West), EFieldBattalionOrderType::Attack);
    Session->SampleControl({East}, {East});
    TestEqual(TEXT("Contested reclassifies saved target"), Session->GetSnapshot().CommittedBattalionOrders[0].Type, EFieldBattalionOrderType::Attack);
    TestTrue(TEXT("Tie and threshold equality excluded"), Session->GetSnapshot().OwnFrontEdges.IsEmpty());
    Session->SetTestDetailsAuthorization(false);
    Session->SampleControl({East}, {});
    TestTrue(TEXT("Revoked view remains empty"), Session->GetSnapshot().OwnFrontEdges.IsEmpty());
    Session->SetTestDetailsAuthorization(true);
    TestEqual(TEXT("Regrant projects latest data"), Session->GetSnapshot().OwnFrontEdges.Num(), 2);
    TestEqual(TEXT("Max corner"), FFieldControlGrid::Cell(FVector(5000,3000,0)), 239);
    TestEqual(TEXT("Out of bounds"), FFieldControlGrid::Cell(FVector(5001,3000,0)), INDEX_NONE);
    FFieldControlGrid Grid;
    Grid.Sample({East, North}, {West});
    TestTrue(TEXT("Opposite side projects its own west-facing edge only"),
        Grid.ProjectEdges(true) == TArray<FVector>{ FVector(-1500,0,35), FVector(-1500,500,35) });
    Session->StopClock();
    return true;
}
#endif
