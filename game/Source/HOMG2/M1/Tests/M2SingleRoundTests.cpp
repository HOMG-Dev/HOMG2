#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "M1/FieldMatchSession.h"
#include "Tests/AutomationCommon.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2SingleRoundLifecycleTest, "HOMG2.M2.SingleRoundLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2SingleRoundLifecycleTest::RunTest(const FString&)
{
	FTestWorldWrapper FirstWorld;
	if (!TestTrue(TEXT("Create first match world"), FirstWorld.CreateTestWorld(EWorldType::Game))) return false;
	UWorld* World = FirstWorld.GetTestWorld();
	TStrongObjectPtr<UFieldMatchSession> Session(NewObject<UFieldMatchSession>(World));
	Session->InitializeFixture(true);
	if (!TestTrue(TEXT("Begin first match world"), FirstWorld.BeginPlayInTestWorld())) return false;
	if (!TestTrue(TEXT("Start one-round clock"), Session->ConfigureAndStartClock(World, 0.1f, 0.2f, 0.3f, true))) return false;

	const FFieldMatchSnapshot Initial = Session->GetSnapshot();
	TestTrue(TEXT("Fixture is configured as a single round"), Session->IsSingleRound());
	TestFalse(TEXT("Match is not complete at startup"), Session->IsMatchComplete());
	TestEqual(TEXT("First side starts with six members"), Initial.Battalions[0].Members.Num(), 6);
	TestEqual(TEXT("Opposing side starts with six members"), Initial.Battalions[1].Members.Num(), 6);
	TestEqual(TEXT("Round starts at one"), Initial.Round, 1);
	TestEqual(TEXT("Configured deployment duration"), Session->GetConfiguredDuration(EFieldMatchPhase::Deployment), 0.1f);
	TestEqual(TEXT("Configured spectating duration"), Session->GetConfiguredDuration(EFieldMatchPhase::Spectating), 0.2f);
	TestEqual(TEXT("Configured settlement duration"), Session->GetConfiguredDuration(EFieldMatchPhase::Settlement), 0.3f);

	int32 SettlementTransitions = 0;
	int32 CompletionNotifications = 0;
	EFieldMatchPhase PreviousPhase = Initial.Phase;
	const FDelegateHandle ChangedHandle = Session->OnChanged().AddLambda([&]
	{
		const FFieldMatchSnapshot Current = Session->GetSnapshot();
		if (Current.Phase != PreviousPhase)
		{
			PreviousPhase = Current.Phase;
			if (Current.Phase == EFieldMatchPhase::Settlement) ++SettlementTransitions;
		}
		if (Session->IsMatchComplete()) ++CompletionNotifications;
	});

	TestTrue(TEXT("Ready enters spectating"), Session->Ready());
	for (int32 Frame = 0; Frame < 30 && Session->GetSnapshot().Phase != EFieldMatchPhase::Settlement; ++Frame)
	{
		if (!FirstWorld.TickTestWorld(0.05f)) return false;
	}
	TestEqual(TEXT("Spectating transitions into settlement"), Session->GetSnapshot().Phase, EFieldMatchPhase::Settlement);
	TestFalse(TEXT("Settlement remains visible during its configured duration"), Session->IsMatchComplete());
	TestTrue(TEXT("Clock remains active during settlement"), Session->IsClockRunning());
	TestTrue(TEXT("Settlement can tick before completion"), FirstWorld.TickTestWorld(0.05f));
	TestFalse(TEXT("Match is not completed before settlement duration elapses"), Session->IsMatchComplete());
	for (int32 Frame = 0; Frame < 30 && !Session->IsMatchComplete(); ++Frame)
	{
		if (!FirstWorld.TickTestWorld(0.05f)) return false;
	}

	const FFieldMatchSnapshot Complete = Session->GetSnapshot();
	TestTrue(TEXT("Settlement marks match complete"), Session->IsMatchComplete());
	TestEqual(TEXT("Match remains in settlement"), Complete.Phase, EFieldMatchPhase::Settlement);
	TestEqual(TEXT("Single-round match does not advance to round two"), Complete.Round, 1);
	TestEqual(TEXT("Settlement is entered once"), SettlementTransitions, 1);
	TestEqual(TEXT("Completion is emitted once"), CompletionNotifications, 1);
	TestFalse(TEXT("Completed match stops its clock"), Session->IsClockRunning());
	TestFalse(TEXT("Completed match rejects Ready"), Session->Ready());

	for (int32 Frame = 0; Frame < 20; ++Frame)
	{
		if (!FirstWorld.TickTestWorld(0.1f)) return false;
	}
	TestEqual(TEXT("No second settlement transition occurs"), SettlementTransitions, 1);
	TestEqual(TEXT("No duplicate completion notification occurs"), CompletionNotifications, 1);
	TestEqual(TEXT("Result remains available after the timer stops"), Session->GetSnapshot().Battalions.Num(), 2);
	Session->OnChanged().Remove(ChangedHandle);
	Session->StopClock();

	const FGuid CompletedSessionId = Complete.SessionId;
	if (!TestTrue(TEXT("Tear down completed world"), FirstWorld.DestroyTestWorld(false))) return false;

	FTestWorldWrapper RestartedWorld;
	if (!TestTrue(TEXT("Create restarted match world"), RestartedWorld.CreateTestWorld(EWorldType::Game))) return false;
	UWorld* NewWorld = RestartedWorld.GetTestWorld();
	TStrongObjectPtr<UFieldMatchSession> RestartedSession(NewObject<UFieldMatchSession>(NewWorld));
	RestartedSession->InitializeFixture(true);
	if (!TestTrue(TEXT("Begin restarted match world"), RestartedWorld.BeginPlayInTestWorld())) return false;
	TestTrue(TEXT("Restart creates a new session"), RestartedSession->GetSnapshot().SessionId != CompletedSessionId);
	TestFalse(TEXT("Restart clears completed state"), RestartedSession->IsMatchComplete());
	TestEqual(TEXT("Restart restores round one"), RestartedSession->GetSnapshot().Round, 1);
	TestEqual(TEXT("Restart restores both sides"), RestartedSession->GetSnapshot().Battalions.Num(), 2);
	TestTrue(TEXT("Restart starts a fresh clock"), RestartedSession->ConfigureAndStartClock(NewWorld, 0.1f, 0.2f, 0.3f, true));
	TestTrue(TEXT("Fresh clock is active"), RestartedSession->IsClockRunning());
	RestartedSession->StopClock();
	return true;
}
#endif
