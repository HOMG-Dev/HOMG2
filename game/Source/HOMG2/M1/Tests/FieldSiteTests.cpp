#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/AutomationCommon.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldFactions.h"
#include "M1/FieldMatchSession.h"
#include "M2/M2SceneService.h"
#include "M2/M2SceneActors.h"
#include "GameFramework/WorldSettings.h"
#include "Engine/World.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFieldSiteTest, "HOMG2.M1.FieldSites", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FFieldSiteTest::RunTest(const FString&)
{
	TestEqual(TEXT("Six complete equipment catalogs"), FFieldFaction::Load().Num(), 6);
	FTestWorldWrapper Wrapper;
	if (!Wrapper.CreateTestWorld(EWorldType::Game)) return false;
	auto* World = Wrapper.GetTestWorld();
	World->GetWorldSettings()->DefaultGameMode = AFieldGameMode::StaticClass();
	if (!Wrapper.BeginPlayInTestWorld()) return false;
	auto* Mode = World->GetAuthGameMode<AFieldGameMode>();
	if (!Mode || !Mode->GetMatchSession() || !Mode->GetM2SceneService()) return false;
	auto* Session = Mode->GetMatchSession();
	auto* Scene = Mode->GetM2SceneService();
	Session->StopClock();
	if (!Session->ConfigureAndStartClock(World, 5, .4f, .4f)) return false;
	using Skill = EFieldSkillType;
	auto Place = [&](Skill Type, FVector Location)
	{
		return Session->BeginSkillSelection(Type).Succeeded() && Session->CommitSkillSelection(Location).Succeeded();
	};
	const FVector A(-1100,50,0), B(-2000,1000,0);
	TestFalse(TEXT("Foreign cell denied"), Place(Skill::Trench, -A));
	TestTrue(TEXT("Friendly cell accepted"), Place(Skill::Trench, A));
	TestFalse(TEXT("No stacking"), Place(Skill::Trench, A));
	Session->CancelSkillSelection();
	if (Session->GetSnapshot().SkillPreviews.Num() != 1) return false;
	const auto Id = Session->GetSnapshot().SkillPreviews[0].StableId;
	auto FindSite = [&]() -> AM2SceneCover*
	{
		for (AM2SceneCover* Candidate : Scene->GetCovers()) if (Candidate->GetStableId() == Id) return Candidate;
		return nullptr;
	};
	auto* Cover = FindSite();
	if (!TestNotNull(TEXT("Site linked to scene"), Cover)) return false;
	TestTrue(TEXT("Wire"), Place(Skill::Wire, B));
	TestTrue(TEXT("First marker"), Place(Skill::AntiPersonnelMine, B + FVector(120,0,0)));
	TestTrue(TEXT("Second marker"), Place(Skill::AntiTankMine, B + FVector(-120,0,0)));
	TestEqual(TEXT("Two scene markers"), Scene->GetMines().Num(), 2);
	TestEqual(TEXT("One wire"), Scene->GetWires().Num(), 1);
	TestTrue(TEXT("Ready"), Session->Ready());
	TestFalse(TEXT("Cannot remove during live phase"), Session->DismantleSite(Id,false));
	for (int I=0; I<20 && Session->GetSnapshot().Round == 1; ++I) if (!Wrapper.TickTestWorld(.1f)) return false;
	TestEqual(TEXT("Next deployment"), Session->GetSnapshot().Round, 2);
	TestTrue(TEXT("Same scene instance"), FindSite() == Cover);
	TestTrue(TEXT("Air action"), Place(Skill::AirSupport, B));
	TestFalse(TEXT("Single use"), Place(Skill::AirSupport, A));
	TestEqual(TEXT("Wire removed"), Scene->GetWires().Num(), 0);
	TestEqual(TEXT("Markers removed"), Scene->GetMines().Num(), 0);
	TestFalse(TEXT("Foreign owner denied"), Session->DismantleSite(Id,true));
	Session->SampleControl({A},{A});
	TestFalse(TEXT("Disputed west denied"), Session->DismantleSite(Id,false));
	TestFalse(TEXT("Disputed east denied"), Session->DismantleSite(Id,true));
	for (int I=0; I<4; ++I) Session->SampleControl({}, {A});
	TestFalse(TEXT("Builder lost control"), Session->DismantleSite(Id,false));
	TestTrue(TEXT("New owner can remove"), Session->DismantleSite(Id,true));
	TestNull(TEXT("Removed cover"), FindSite());
	TestFalse(TEXT("No duplicate removal"), Session->DismantleSite(Id,true));
	Session->StopClock();
	return true;
}
#endif
