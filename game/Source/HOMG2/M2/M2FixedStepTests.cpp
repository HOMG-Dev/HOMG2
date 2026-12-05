#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Reverse.h"
#include "CoreMinimal.h"
#include "Engine/World.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2FixedStepSimulation.h"
#include "Tests/AutomationCommon.h"

namespace
{
struct FM2ReplayResult
{
    uint32 KeyEventChecksum = 0;
    uint64 TerminalStateChecksum = 0;
    int32 StepCount = 0;
    int32 RetainedDiagnostics = 0;
    double SimulationTime = 0.0;
    double UnconsumedRenderTime = 0.0;
    FString Transcript;
    FString DecisionTranscript;
    uint32 FirstStepSeed = 0;
    uint32 FirstParticipantSeed = 0;
    TArray<FVector> InitialLocations;
    TArray<FVector> FinalLocations;
};

TArray<FGuid> MakeFixtureMemberIds()
{
    TArray<FGuid> Ids;
    Ids.Reserve(12);
    for (uint32 Index = 0; Index < 12; ++Index)
    {
        Ids.Emplace(0x68000001u + Index, 0x69000001u + Index, 0x6A000001u + Index, 0x6B000001u + Index);
    }
    return Ids;
}

void BuildDeterministicIntent(const FM2ParticipantDecisionInput& Input, FM2UnitDecisionIntent& OutIntent)
{
    const bool bPositiveBranch = Input.Random.FRand() >= 0.5f;
    const float LateralOffset = Input.Random.FRandRange(540.f, 660.f);
    const float DirectionSign = Input.Current.Team == EUnitTeam::Vanguard ? 1.f : -1.f;
    const FVector Objective(DirectionSign * 1800.f,
        bPositiveBranch ? LateralOffset : -LateralOffset, Input.Current.Location.Z);
    const FVector ToObjective = Objective - Input.Current.Location;
    if (ToObjective.SizeSquared2D() <= FMath::Square(25.f))
    {
        OutIntent.Kind = EM2DecisionKind::Hold;
        OutIntent.TargetLocation = Input.Current.Location;
        OutIntent.Reason = TEXT("test_policy_hold_at_objective");
        return;
    }

    OutIntent.Kind = EM2DecisionKind::Advance;
    OutIntent.TargetLocation = Input.Current.Location +
        ToObjective / FMath::Sqrt(ToObjective.SizeSquared2D()) * 25.f;
    OutIntent.Reason = FString::Printf(TEXT("test_policy_advance_%s"),
        bPositiveBranch ? TEXT("positive_flank") : TEXT("negative_flank"));
}

FM2ParticipantDecisionPolicy MakeDeterministicTestPolicy()
{
    return FM2ParticipantDecisionPolicy([](const FM2ParticipantDecisionInput& Input,
        FM2UnitDecisionIntent& OutIntent)
    {
        BuildDeterministicIntent(Input, OutIntent);
    });
}

TArray<FUnitSpawnDefinition> MakeFixtureDefinitions(const TArray<FGuid>& MemberIds)
{
    TArray<FUnitSpawnDefinition> Definitions;
    Definitions.Reserve(MemberIds.Num());
    for (int32 Index = 0; Index < MemberIds.Num(); ++Index)
    {
        const int32 SideIndex = Index / 6;
        const int32 MemberIndex = Index % 6;
        FUnitSpawnDefinition Definition;
        Definition.MemberId = MemberIds[Index];
        Definition.BattalionId = FGuid(0x68010001u + SideIndex, 0x69010001u, 0x6A010001u, 0x6B010001u);
        Definition.Team = SideIndex == 0 ? EUnitTeam::Vanguard : EUnitTeam::Opposition;
        Definition.Location = FVector(SideIndex == 0 ? -2800.0f : 2800.0f,
            (MemberIndex - 2.5f) * 90.0f, 60.0f);
        Definition.MaximumHealth = 100.f;
        Definition.Equipment.Kind = SideIndex == 0
            ? EUnitEquipmentKind::DirectFire : EUnitEquipmentKind::AreaEffect;
        Definition.Equipment.Damage = SideIndex == 0 ? 32.f : 20.f;
        Definition.Equipment.Range = SideIndex == 0 ? 1400.f : 1800.f;
        Definition.Equipment.Radius = SideIndex == 0 ? 0.f : 350.f;
        Definitions.Add(Definition);
    }
    return Definitions;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2FixedStepDeterminismTest, "HOMG2.M2.FixedStepDeterminism",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2FixedStepDeterminismTest::RunTest(const FString&)
{
    auto RunScenario = [this](int32 FramesPerSecond, uint32 Seed, bool bReverseParticipants,
        const FM2FixedStepConfiguration& Configuration, FM2ReplayResult& OutResult) -> bool
    {
        FTestWorldWrapper Wrapper;
        if (!TestTrue(TEXT("Create fixed-step replay world"), Wrapper.CreateTestWorld(EWorldType::Game)))
        {
            return false;
        }

        UWorld* World = Wrapper.GetTestWorld();
        UUnitModel* UnitModel = World ? World->GetSubsystem<UUnitModel>() : nullptr;
        UM2FixedStepSimulation* Simulation = World ? World->GetSubsystem<UM2FixedStepSimulation>() : nullptr;
        if (!TestNotNull(TEXT("Replay unit model"), UnitModel) ||
            !TestNotNull(TEXT("Replay fixed-step subsystem"), Simulation))
        {
            return false;
        }

        TArray<FGuid> MemberIds = MakeFixtureMemberIds();
        const TArray<FUnitSpawnDefinition> Definitions = MakeFixtureDefinitions(MemberIds);
        if (!TestTrue(TEXT("Create deterministic fixture units"), UnitModel->CreateUnits(Definitions)) ||
            !TestTrue(TEXT("Configure fixed-step replay"), Simulation->Configure(Configuration)))
        {
            return false;
        }

        OutResult.InitialLocations.Reserve(MemberIds.Num());
        for (const FGuid& MemberId : MemberIds)
        {
            FUnitSimulationSnapshot Initial;
            if (!TestTrue(TEXT("Read initial deterministic state"), UnitModel->ReadSimulationUnit(MemberId, Initial)))
            {
                return false;
            }
            OutResult.InitialLocations.Add(Initial.Location);
        }

        TArray<FGuid> Participants = MemberIds;
        if (bReverseParticipants)
        {
            Algo::Reverse(Participants);
        }

        FString DecisionTranscript;
        Simulation->SetParticipantDecisionPolicy(FM2ParticipantDecisionPolicy(
            [&DecisionTranscript](const FM2ParticipantDecisionInput& Input, FM2UnitDecisionIntent& OutIntent)
            {
                BuildDeterministicIntent(Input, OutIntent);
                DecisionTranscript += FString::Printf(TEXT("P=%s|T=(%.3f,%.3f,%.3f)|R=%s\n"),
                    *Input.Current.MemberId.ToString(EGuidFormats::Short),
                    OutIntent.TargetLocation.X, OutIntent.TargetLocation.Y,
                    OutIntent.TargetLocation.Z, *OutIntent.Reason);
            }));
        if (!TestTrue(TEXT("Start deterministic replay"), Simulation->StartSimulation(Participants, Seed)) ||
            !TestEqual(TEXT("Participants are normalized to stable GUID order"),
                Simulation->GetParticipantIds(), MemberIds))
        {
            return false;
        }

        const int32 FrameCount = FMath::RoundToInt(FramesPerSecond * 2.0f);
        const double FrameDelta = 1.0 / static_cast<double>(FramesPerSecond);
        for (int32 Frame = 0; Frame < FrameCount; ++Frame)
        {
            Simulation->AdvanceRenderTime(FrameDelta);
        }
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);

        OutResult.KeyEventChecksum = Simulation->GetKeyEventChecksum();
        OutResult.TerminalStateChecksum = Simulation->GetTerminalStateChecksum();
        OutResult.StepCount = Simulation->GetStepIndex();
        OutResult.RetainedDiagnostics = Simulation->GetDiagnostics().Num();
        OutResult.SimulationTime = Simulation->GetSimulationTime();
        OutResult.UnconsumedRenderTime = Simulation->GetRenderAccumulator();
        OutResult.Transcript = Simulation->GetKeyEventTranscript();
        OutResult.DecisionTranscript = MoveTemp(DecisionTranscript);
        if (!TestTrue(TEXT("Replay retained step diagnostics"), Simulation->GetDiagnostics().Num() > 0))
        {
            return false;
        }
        const FM2FixedStepDiagnostic& SeedDiagnostic = Simulation->GetDiagnostics()[0];
        TestEqual(TEXT("Diagnostic records the reproducible step seed"),
            SeedDiagnostic.StepSeed, UM2FixedStepSimulation::ComputeStepSeed(Seed, SeedDiagnostic.StepIndex));
        if (!TestEqual(TEXT("Diagnostic records one intent per participant"),
            SeedDiagnostic.Intents.Num(), MemberIds.Num()))
        {
            return false;
        }
        for (const FM2UnitDecisionIntent& Intent : SeedDiagnostic.Intents)
        {
            TestEqual(TEXT("Intent records the participant-local seed derived from the step seed"),
                Intent.RandomSeed, UM2FixedStepSimulation::DeriveParticipantRandomSeed(
                    SeedDiagnostic.StepSeed, Intent.MemberId));
        }
        OutResult.FirstStepSeed = SeedDiagnostic.StepSeed;
        OutResult.FirstParticipantSeed = SeedDiagnostic.Intents[0].RandomSeed;
        OutResult.FinalLocations.Reserve(MemberIds.Num());
        for (const FGuid& MemberId : MemberIds)
        {
            FUnitSimulationSnapshot Snapshot;
            if (!TestTrue(TEXT("Read final deterministic state"), UnitModel->ReadSimulationUnit(MemberId, Snapshot)))
            {
                return false;
            }
            OutResult.FinalLocations.Add(Snapshot.Location);
        }

        return TestTrue(TEXT("Destroy fixed-step replay world"), Wrapper.DestroyTestWorld(false));
    };

    FM2FixedStepConfiguration Configuration;
    Configuration.FixedStepSeconds = 0.05f;
    Configuration.MaxCatchUpStepsPerTick = 8;
    Configuration.DiagnosticRingCapacity = 128;
    Configuration.Seed = 1337;

    FM2ReplayResult Runs[3];
    for (int32 RunIndex = 0; RunIndex < 3; ++RunIndex)
    {
        if (!RunScenario(60, 0xC0FFEEu, false, Configuration, Runs[RunIndex]))
        {
            return false;
        }
        TestEqual(TEXT("Two simulation seconds have forty fixed steps"), Runs[RunIndex].StepCount, 40);
        TestTrue(TEXT("Simulation time is derived from step count"),
            FMath::Abs(Runs[RunIndex].SimulationTime - 2.0) <= 1e-6);
    }

    TestEqual(TEXT("Repeated run keeps key event order/checksum"), Runs[0].KeyEventChecksum, Runs[1].KeyEventChecksum);
    TestEqual(TEXT("Third repeat keeps key event checksum"), Runs[0].KeyEventChecksum, Runs[2].KeyEventChecksum);
    TestEqual(TEXT("Repeated run keeps simulation terminal checksum"), Runs[0].TerminalStateChecksum, Runs[1].TerminalStateChecksum);
    TestEqual(TEXT("Third repeat keeps simulation terminal checksum"), Runs[0].TerminalStateChecksum, Runs[2].TerminalStateChecksum);
    TestEqual(TEXT("Repeated run keeps complete retained event transcript"), Runs[0].Transcript, Runs[1].Transcript);
    TestEqual(TEXT("Third repeat keeps complete retained event transcript"), Runs[0].Transcript, Runs[2].Transcript);
    TestEqual(TEXT("Repeated run keeps decision transcript without seed metadata"),
        Runs[0].DecisionTranscript, Runs[1].DecisionTranscript);
    TestEqual(TEXT("Third repeat keeps decision transcript without seed metadata"),
        Runs[0].DecisionTranscript, Runs[2].DecisionTranscript);
    TestEqual(TEXT("Repeated run keeps the first step seed"), Runs[0].FirstStepSeed, Runs[1].FirstStepSeed);
    TestEqual(TEXT("Repeated run keeps the first participant seed"),
        Runs[0].FirstParticipantSeed, Runs[1].FirstParticipantSeed);

    bool bAllUnitsEvolved = Runs[0].InitialLocations.Num() == Runs[0].FinalLocations.Num();
    for (int32 Index = 0; Index < Runs[0].InitialLocations.Num(); ++Index)
    {
        bAllUnitsEvolved = bAllUnitsEvolved &&
            !Runs[0].InitialLocations[Index].Equals(Runs[0].FinalLocations[Index], 1e-5);
    }
    TestTrue(TEXT("Replay changes every participant position"), bAllUnitsEvolved);

    FM2ReplayResult RenderRates[3];
    const int32 Rates[] = {30, 60, 120};
    for (int32 RateIndex = 0; RateIndex < UE_ARRAY_COUNT(Rates); ++RateIndex)
    {
        if (!RunScenario(Rates[RateIndex], 0xC0FFEEu, false, Configuration, RenderRates[RateIndex]))
        {
            return false;
        }
        TestEqual(TEXT("Render schedule keeps fixed step count"), RenderRates[RateIndex].StepCount, 40);
        TestTrue(TEXT("Render schedule leaves less than one fixed step"),
            RenderRates[RateIndex].UnconsumedRenderTime >= 0.0 &&
            RenderRates[RateIndex].UnconsumedRenderTime < Configuration.FixedStepSeconds + 1e-7);
        TestTrue(TEXT("Simulation time error stays bounded"),
            FMath::Abs(RenderRates[RateIndex].SimulationTime - 2.0) <= 1e-6);
    }
    TestEqual(TEXT("30 FPS keeps event order/checksum"), RenderRates[0].KeyEventChecksum,
        RenderRates[1].KeyEventChecksum);
    TestEqual(TEXT("120 FPS keeps event order/checksum"), RenderRates[2].KeyEventChecksum,
        RenderRates[1].KeyEventChecksum);
    TestEqual(TEXT("30 FPS keeps simulation terminal checksum"), RenderRates[0].TerminalStateChecksum,
        RenderRates[1].TerminalStateChecksum);
    TestEqual(TEXT("120 FPS keeps simulation terminal checksum"), RenderRates[2].TerminalStateChecksum,
        RenderRates[1].TerminalStateChecksum);
    TestEqual(TEXT("30 FPS retains identical replay transcript"), RenderRates[0].Transcript,
        RenderRates[1].Transcript);
    TestEqual(TEXT("120 FPS retains identical replay transcript"), RenderRates[2].Transcript,
        RenderRates[1].Transcript);
    TestEqual(TEXT("30 FPS retains identical decision transcript"), RenderRates[0].DecisionTranscript,
        RenderRates[1].DecisionTranscript);
    TestEqual(TEXT("120 FPS retains identical decision transcript"), RenderRates[2].DecisionTranscript,
        RenderRates[1].DecisionTranscript);
    TestEqual(TEXT("30 FPS retains the first step seed"), RenderRates[0].FirstStepSeed, RenderRates[1].FirstStepSeed);
    TestEqual(TEXT("120 FPS retains the first step seed"), RenderRates[2].FirstStepSeed, RenderRates[1].FirstStepSeed);
    TestEqual(TEXT("30 FPS retains the first participant seed"),
        RenderRates[0].FirstParticipantSeed, RenderRates[1].FirstParticipantSeed);
    TestEqual(TEXT("120 FPS retains the first participant seed"),
        RenderRates[2].FirstParticipantSeed, RenderRates[1].FirstParticipantSeed);

    FM2ReplayResult ReversedOrder;
    if (!RunScenario(60, 0xC0FFEEu, true, Configuration, ReversedOrder))
    {
        return false;
    }
    TestEqual(TEXT("Unordered participant input produces identical events"),
        ReversedOrder.KeyEventChecksum, Runs[0].KeyEventChecksum);
    TestEqual(TEXT("Unordered participant input produces identical settlement"),
        ReversedOrder.TerminalStateChecksum, Runs[0].TerminalStateChecksum);
    TestEqual(TEXT("Unordered participant input preserves the seed-free decision transcript"),
        ReversedOrder.DecisionTranscript, Runs[0].DecisionTranscript);
    TestEqual(TEXT("Unordered participant input preserves the first step seed"),
        ReversedOrder.FirstStepSeed, Runs[0].FirstStepSeed);
    TestEqual(TEXT("Unordered participant input preserves the first participant seed"),
        ReversedOrder.FirstParticipantSeed, Runs[0].FirstParticipantSeed);

    FM2ReplayResult OtherSeed;
    if (!RunScenario(60, 0xBADC0DEu, false, Configuration, OtherSeed))
    {
        return false;
    }
    TestNotEqual(TEXT("Different seed changes seeded tie-break events"),
        OtherSeed.KeyEventChecksum, Runs[0].KeyEventChecksum);
    TestNotEqual(TEXT("Different seed changes simulation terminal checksum"),
        OtherSeed.TerminalStateChecksum, Runs[0].TerminalStateChecksum);
    TestNotEqual(TEXT("Different seed changes the first step seed"),
        OtherSeed.FirstStepSeed, Runs[0].FirstStepSeed);
    TestNotEqual(TEXT("Different seed changes the first participant seed"),
        OtherSeed.FirstParticipantSeed, Runs[0].FirstParticipantSeed);
    TestNotEqual(TEXT("Different seed changes target/branch decisions without seed metadata"),
        OtherSeed.DecisionTranscript, Runs[0].DecisionTranscript);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2FixedStepBoundaryTest, "HOMG2.M2.FixedStepBoundary",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2FixedStepBoundaryTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create fixed-step boundary world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }
    UWorld* World = Wrapper.GetTestWorld();
    UUnitModel* UnitModel = World ? World->GetSubsystem<UUnitModel>() : nullptr;
    UM2FixedStepSimulation* Simulation = World ? World->GetSubsystem<UM2FixedStepSimulation>() : nullptr;
    if (!TestNotNull(TEXT("Boundary unit model"), UnitModel) ||
        !TestNotNull(TEXT("Boundary fixed-step subsystem"), Simulation))
    {
        return false;
    }

    TArray<FGuid> MemberIds = MakeFixtureMemberIds();
    const TArray<FUnitSpawnDefinition> Definitions = MakeFixtureDefinitions(MemberIds);
    if (!TestTrue(TEXT("Create boundary fixture units"), UnitModel->CreateUnits(Definitions)))
    {
        return false;
    }

    FM2FixedStepConfiguration Configuration;
    Configuration.FixedStepSeconds = 0.05f;
    Configuration.MaxCatchUpStepsPerTick = 4;
    Configuration.DiagnosticRingCapacity = 4;

    TArray<FGuid> ObservedDecisionOrder;
    bool bAllDecisionSamplesUnchanged = true;
    Simulation->SetParticipantDecisionPolicy(FM2ParticipantDecisionPolicy(
        [UnitModel, &ObservedDecisionOrder, &bAllDecisionSamplesUnchanged](
            const FM2ParticipantDecisionInput& Input, FM2UnitDecisionIntent& OutIntent)
        {
            ObservedDecisionOrder.Add(Input.Current.MemberId);
            for (const FUnitSimulationSnapshot& Sample : Input.SampledParticipants)
            {
                FUnitSimulationSnapshot Authoritative;
                bAllDecisionSamplesUnchanged = bAllDecisionSamplesUnchanged &&
                    UnitModel->ReadSimulationUnit(Sample.MemberId, Authoritative) &&
                    Authoritative.Location.Equals(Sample.Location, 1e-5);
            }
            OutIntent.MemberId = FGuid::NewGuid();
            OutIntent.RandomSeed = 0xDEADBEEFu;
            BuildDeterministicIntent(Input, OutIntent);
        }));
    if (!TestTrue(TEXT("Configure boundary accumulator"), Simulation->Configure(Configuration)) ||
        !TestTrue(TEXT("Start boundary simulation"), Simulation->StartSimulation(MemberIds, 0x12345678u)))
    {
        return false;
    }

    Simulation->AdvanceRenderTime(0.0499);
    TestEqual(TEXT("Sub-step render time does not execute simulation"), Simulation->GetStepIndex(), 0);
    TestTrue(TEXT("Sub-step render time remains accumulated"),
        FMath::Abs(Simulation->GetRenderAccumulator() - 0.0499) <= 1e-8);

    Simulation->AdvanceRenderTime(0.0002);
    TestEqual(TEXT("Crossing fixed-step boundary executes exactly one step"), Simulation->GetStepIndex(), 1);
    TestEqual(TEXT("Decision phase visits participants in stable GUID order"), ObservedDecisionOrder, MemberIds);
    TestTrue(TEXT("Every decision is generated before the first Mass mutation"), bAllDecisionSamplesUnchanged);
    const FM2FixedStepDiagnostic& FirstDiagnostic = Simulation->GetDiagnostics().Last();
    for (int32 IntentIndex = 0; IntentIndex < FirstDiagnostic.Intents.Num(); ++IntentIndex)
    {
        const FM2UnitDecisionIntent& Intent = FirstDiagnostic.Intents[IntentIndex];
        TestEqual(TEXT("Scheduler restores the policy-overwritten member identity"),
            Intent.MemberId, ObservedDecisionOrder[IntentIndex]);
        TestEqual(TEXT("Diagnostic records the scheduler-owned participant seed"),
            Intent.RandomSeed, UM2FixedStepSimulation::DeriveParticipantRandomSeed(
                FirstDiagnostic.StepSeed, Intent.MemberId));
    }
    for (const FGuid& MemberId : MemberIds)
    {
        FUnitSimulationSnapshot Authoritative;
        FUnitSimulationSnapshot SimulationCurrent;
        TestTrue(TEXT("Read committed fixed-step state"), Simulation->GetCurrentSimulationUnit(MemberId, SimulationCurrent));
        TestTrue(TEXT("Read committed Mass state"), UnitModel->ReadSimulationUnit(MemberId, Authoritative));
        TestTrue(TEXT("Unified commit writes each intent to Mass"), Authoritative.Location.Equals(SimulationCurrent.Location, 1e-5));
        TestTrue(TEXT("Unified commit advances each participant"), !Authoritative.Location.Equals(
            Definitions[MemberIds.IndexOfByKey(MemberId)].Location, 1e-5));
    }

    const FGuid FirstMemberId = MemberIds[0];
    FM2InterpolatedUnitState Interpolated;
    if (!TestTrue(TEXT("Interpolation state is available"), Simulation->GetInterpolatedSimulationUnit(FirstMemberId, Interpolated)))
    {
        return false;
    }
    TestTrue(TEXT("Fixed step produced a real previous/current transition"),
        Interpolated.Previous.Location != Interpolated.Current.Location);

    Simulation->AdvanceRenderTime(0.025);
    TestTrue(TEXT("Render alpha is read from partial accumulated time"),
        FMath::Abs(Simulation->GetRenderAlpha() - 0.502f) <= 0.002f);
    if (!TestTrue(TEXT("Read interpolation at render alpha"), Simulation->GetInterpolatedSimulationUnit(FirstMemberId, Interpolated)))
    {
        return false;
    }
    const FVector ExpectedInterpolated = FMath::Lerp(Interpolated.Previous.Location, Interpolated.Current.Location,
        static_cast<double>(Interpolated.RenderAlpha));
    TestTrue(TEXT("Renderer interpolation stays between previous and current"),
        Interpolated.InterpolatedLocation.Equals(ExpectedInterpolated, 1e-5));

    FUnitSimulationSnapshot MassSnapshot;
    TestTrue(TEXT("Authoritative Mass state remains at current"), UnitModel->ReadSimulationUnit(FirstMemberId, MassSnapshot));
    TestTrue(TEXT("Interpolation never writes back to Mass"),
        MassSnapshot.Location.Equals(Interpolated.Current.Location, 1e-5));

    Simulation->AdvanceRenderTime(0.5);
    TestEqual(TEXT("Catch-up cap bounds a single overloaded render frame"), Simulation->GetStepIndex(), 5);
    TestTrue(TEXT("Overload is diagnosed"), Simulation->GetCatchUpOverloadCount() >= 1);
    TestTrue(TEXT("Overload retains backlog instead of dropping simulation steps"),
        Simulation->GetRenderAccumulator() >= Configuration.FixedStepSeconds);

    int32 DrainIterations = 0;
    while (Simulation->GetRenderAccumulator() + 1e-7 >= Configuration.FixedStepSeconds && DrainIterations < 8)
    {
        Simulation->AdvanceRenderTime(0.0);
        ++DrainIterations;
    }
    TestEqual(TEXT("Backlog drains until fewer than one step remains"), Simulation->GetStepIndex(), 11);
    TestTrue(TEXT("Draining leaves a sub-step remainder"),
        Simulation->GetRenderAccumulator() < Configuration.FixedStepSeconds + 1e-7);
    TestEqual(TEXT("Diagnostic ring honors configured capacity"), Simulation->GetDiagnostics().Num(), 4);
    TestEqual(TEXT("Diagnostic ring reports dropped events"), Simulation->GetDroppedDiagnosticCount(), 7);
    Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
    TestEqual(TEXT("Freeze records the explicit end reason"), Simulation->GetEndReason(), EM2SimulationEndReason::ManualStop);
    TestFalse(TEXT("Freeze disables fixed-step ticking"), Simulation->IsRunning());

    if (!TestTrue(TEXT("Read terminal interpolation state"), Simulation->GetInterpolatedSimulationUnit(FirstMemberId, Interpolated)))
    {
        return false;
    }
    TestEqual(TEXT("Frozen rendering ignores the retained partial accumulator"), Simulation->GetRenderAlpha(), 1.f);
    TestEqual(TEXT("Frozen rendering uses the terminal state"), Interpolated.RenderAlpha, 1.f);
    TestTrue(TEXT("Frozen interpolation resolves exactly to current"), Interpolated.InterpolatedLocation.Equals(
        Interpolated.Current.Location, 1e-5));

    const int32 FrozenStepCount = Simulation->GetStepIndex();
    const FVector FrozenCurrentLocation = Interpolated.Current.Location;
    const FVector FrozenPresentationLocation = Interpolated.InterpolatedLocation;
    Simulation->AdvanceRenderTime(0.5);
    TestEqual(TEXT("Frozen simulation ignores later render time"), Simulation->GetStepIndex(), FrozenStepCount);
    if (!TestTrue(TEXT("Read interpolation after post-freeze render time"),
        Simulation->GetInterpolatedSimulationUnit(FirstMemberId, Interpolated)))
    {
        return false;
    }
    TestEqual(TEXT("Post-freeze render time cannot change alpha"), Interpolated.RenderAlpha, 1.f);
    TestTrue(TEXT("Post-freeze current stays fixed"), Interpolated.Current.Location.Equals(FrozenCurrentLocation, 1e-5));
    TestTrue(TEXT("Post-freeze presentation stays fixed"), Interpolated.InterpolatedLocation.Equals(
        FrozenPresentationLocation, 1e-5));
    return TestTrue(TEXT("Destroy fixed-step boundary world"), Wrapper.DestroyTestWorld(false));
}

#endif
