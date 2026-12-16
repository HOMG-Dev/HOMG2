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
    TestTrue(TEXT("Clock expiry records a time-limit result"), Session->GetSnapshot().RoundResult.bIsSet);
    TestEqual(TEXT("Clock expiry uses a draw unless a terminal combat event was recorded"),
        Session->GetSnapshot().RoundResult.Winner, EFieldRoundWinner::Draw);
    TestEqual(TEXT("Clock expiry records its stop reason"), Session->GetSnapshot().RoundResult.EndReason,
        EFieldRoundEndReason::TimeLimit);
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
    TestTrue(TEXT("Completed match retains a finalized round summary"),
        Complete.RoundResult.bIsSet && Complete.RoundResult.bSummaryFinalized);
    TestFalse(TEXT("A second terminal result cannot replace the completed reason"),
        Session->SetRoundResult(EFieldRoundWinner::Vanguard, EFieldRoundEndReason::HeadquartersCaptured,
            FFieldRoundResultSnapshot{}));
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
    FFieldRoundResultSnapshot ObjectiveSummary;
    ObjectiveSummary.FixedSteps = 17;
    ObjectiveSummary.Projectiles = 11;
    ObjectiveSummary.DirectHits = 2;
    ObjectiveSummary.DirectMisses = 5;
    ObjectiveSummary.VanguardSurvivors = 4;
    ObjectiveSummary.OppositionSurvivors = 3;
    TestTrue(TEXT("Headquarters capture begins settlement"), RestartedSession->Ready());
    TestTrue(TEXT("Objective terminal cause commits once"), RestartedSession->SetRoundResult(
        EFieldRoundWinner::Vanguard, EFieldRoundEndReason::HeadquartersCaptured, ObjectiveSummary));
    const FFieldMatchSnapshot ObjectiveResult = RestartedSession->GetSnapshot();
    TestEqual(TEXT("Objective capture ends active simulation phase"), ObjectiveResult.Phase,
        EFieldMatchPhase::Settlement);
    TestEqual(TEXT("Objective result names the winner"), ObjectiveResult.RoundResult.Winner,
        EFieldRoundWinner::Vanguard);
    TestEqual(TEXT("Objective summary preserves recorded fixed steps"),
        ObjectiveResult.RoundResult.FixedSteps, 17);
    TestEqual(TEXT("Objective summary preserves direct hit/miss counts"),
        ObjectiveResult.RoundResult.DirectHits + ObjectiveResult.RoundResult.DirectMisses, 7);
    TestFalse(TEXT("Settlement remains restart-gated until its clock completes"),
        RestartedSession->IsMatchComplete());
	RestartedSession->StopClock();

    FTestWorldWrapper AttritionWorld;
    if (!TestTrue(TEXT("Create isolated attrition result world"), AttritionWorld.CreateTestWorld(EWorldType::Game))) return false;
    UWorld* AttritionWorldPtr = AttritionWorld.GetTestWorld();
    TStrongObjectPtr<UFieldMatchSession> AttritionSession(NewObject<UFieldMatchSession>(AttritionWorldPtr));
    AttritionSession->InitializeFixture(true);
    if (!TestTrue(TEXT("Begin isolated attrition result world"), AttritionWorld.BeginPlayInTestWorld()) ||
        !TestTrue(TEXT("Start isolated attrition result clock"),
            AttritionSession->ConfigureAndStartClock(AttritionWorldPtr, 0.1f, 0.2f, 0.3f, true))) return false;
    TestTrue(TEXT("Attrition fixture enters combat"), AttritionSession->Ready());
    FFieldRoundResultSnapshot AttritionSummary;
    AttritionSummary.FixedSteps = 42;
    AttritionSummary.VanguardIncapacitated = 6;
    AttritionSummary.OppositionSurvivors = 6;
    TestTrue(TEXT("Surviving force attrition loss can be recorded"), AttritionSession->SetRoundResult(
        EFieldRoundWinner::Opposition, EFieldRoundEndReason::AllMembersIncapacitated, AttritionSummary));
    const FFieldMatchSnapshot AttritionSnapshot = AttritionSession->GetSnapshot();
    TestEqual(TEXT("Attrition result preserves surviving winner"), AttritionSnapshot.RoundResult.Winner,
        EFieldRoundWinner::Opposition);
    TestEqual(TEXT("Attrition result preserves incapacitation cause"), AttritionSnapshot.RoundResult.EndReason,
        EFieldRoundEndReason::AllMembersIncapacitated);
    TestEqual(TEXT("Attrition result preserves casualty summary"),
        AttritionSnapshot.RoundResult.VanguardIncapacitated, 6);
    AttritionSession->StopClock();
    if (!TestTrue(TEXT("Tear down isolated attrition result world"), AttritionWorld.DestroyTestWorld(false))) return false;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2SimulationTimedSpectatingClockTest,
    "HOMG2.M2.SimulationTimedSpectatingClock",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2SimulationTimedSpectatingClockTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create simulation-timed match world"), Wrapper.CreateTestWorld(EWorldType::Game))) return false;
    UWorld* World = Wrapper.GetTestWorld();
    TStrongObjectPtr<UFieldMatchSession> Session(NewObject<UFieldMatchSession>(World));
    Session->InitializeFixture(true);
    if (!TestTrue(TEXT("Begin simulation-timed world"), Wrapper.BeginPlayInTestWorld()) ||
        !TestTrue(TEXT("Configure fixed-step-owned spectating clock"),
            Session->ConfigureAndStartClock(World, 0.1f, 0.1f, 0.1f, true, true)) ||
        !TestTrue(TEXT("Enter simulation-timed spectating"), Session->Ready())) return false;

    int32 GeneralChangeCount = 0;
    int32 ClockChangeCount = 0;
    Session->OnChanged().AddLambda([&GeneralChangeCount]() { ++GeneralChangeCount; });
    Session->OnClockChanged().AddLambda([&ClockChangeCount]() { ++ClockChangeCount; });

    for (int32 Frame = 0; Frame < 12; ++Frame)
    {
        if (!Wrapper.TickTestWorld(0.05f)) return false;
    }
    TestEqual(TEXT("Wall-clock expiry cannot terminate fixed-step spectating"),
        Session->GetSnapshot().Phase, EFieldMatchPhase::Spectating);
    TestEqual(TEXT("Fixed-step clock reports one second remaining"), Session->GetSnapshot().SecondsRemaining, 1);
    const int32 GeneralChangesBeforeClockUpdate = GeneralChangeCount;
    const int32 ClockChangesBeforeClockUpdate = ClockChangeCount;
    Session->UpdateSimulationTimedSpectatingClock(0, 0.05f);
    TestEqual(TEXT("Fixed-step clock reaches zero without changing phase before summary commit"),
        Session->GetSnapshot().Phase, EFieldMatchPhase::Spectating);
    TestEqual(TEXT("Fixed-step clock exposes zero remaining seconds"), Session->GetSnapshot().SecondsRemaining, 0);
    TestEqual(TEXT("Clock updates do not rebuild general match UI"), GeneralChangeCount,
        GeneralChangesBeforeClockUpdate);
    TestEqual(TEXT("Clock updates use the dedicated clock notification"), ClockChangeCount,
        ClockChangesBeforeClockUpdate + 1);

    FFieldRoundResultSnapshot Summary;
    Summary.FixedSteps = 2;
    TestTrue(TEXT("Simulation-owned timeout commits at the fixed-step boundary"),
        Session->SetRoundResult(EFieldRoundWinner::Draw, EFieldRoundEndReason::TimeLimit, Summary));
    TestEqual(TEXT("Simulation-owned timeout enters settlement"),
        Session->GetSnapshot().Phase, EFieldMatchPhase::Settlement);
    Session->StopClock();
    return Wrapper.DestroyTestWorld(false);
}

#endif
