#include "M2/M2FixedStepSimulation.h"

#include "Engine/World.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2LocalPerception.h"
#include "M2/M2MineSimulation.h"
#include "M2/M2NavigationController.h"
#include "M2/M2TacticalDecision.h"
#include "M2/M2TeamCoordination.h"
#include "M2/M2SuppressionSimulation.h"
#include "M2/M2UnitStateResolver.h"
#include "Stats/Stats.h"

DECLARE_CYCLE_STAT(TEXT("M2 Fixed Step Tick"), STAT_M2FixedStepSimulation, STATGROUP_Tickables);

namespace
{
constexpr double StepEpsilon = 1e-7;
constexpr uint32 Fnv32Offset = 2166136261u;
constexpr uint32 Fnv32Prime = 16777619u;
constexpr uint64 Fnv64Offset = 1469598103934665603ull;
constexpr uint64 Fnv64Prime = 1099511628211ull;

uint32 Mix32(uint32 Hash, uint32 Value)
{
    Hash ^= Value;
    Hash *= Fnv32Prime;
    return Hash;
}

uint64 Mix64(uint64 Hash, uint64 Value)
{
    Hash ^= Value;
    Hash *= Fnv64Prime;
    return Hash;
}

uint64 MixGuid64(uint64 Hash, const FGuid& Guid)
{
    Hash = Mix64(Hash, static_cast<uint64>(Guid.A));
    Hash = Mix64(Hash, static_cast<uint64>(Guid.B));
    Hash = Mix64(Hash, static_cast<uint64>(Guid.C));
    Hash = Mix64(Hash, static_cast<uint64>(Guid.D));
    return Hash;
}

uint64 MixSnapshot64(uint64 Hash, const FUnitSimulationSnapshot& Snapshot)
{
    Hash = MixGuid64(Hash, Snapshot.MemberId);
    Hash = MixGuid64(Hash, Snapshot.BattalionId);
    Hash = Mix64(Hash, static_cast<uint64>(Snapshot.Team));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.Location.X * 1000.0)));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.Location.Y * 1000.0)));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.Location.Z * 1000.0)));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.CurrentHealth * 1000.0)));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.MaximumHealth * 1000.0)));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.CurrentOrganization * 1000.0)));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.MaximumOrganization * 1000.0)));
    Hash = Mix64(Hash, static_cast<uint64>(Snapshot.Equipment.Kind));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.Equipment.Damage * 1000.0)));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.Equipment.Range * 1000.0)));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.Equipment.Radius * 1000.0)));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.Equipment.HitProbability * 1000000.0)));
    Hash = Mix64(Hash, static_cast<uint64>(FMath::RoundToInt(Snapshot.Equipment.DispersionRadius * 1000.0)));
    TArray<FGameplayTag> SortedTags = Snapshot.TriggerTags.GetGameplayTagArray();
    SortedTags.Sort([](const FGameplayTag& Left, const FGameplayTag& Right)
    {
        return Left.ToString() < Right.ToString();
    });
    Hash = Mix64(Hash, static_cast<uint64>(SortedTags.Num()));
    for (const FGameplayTag& Tag : SortedTags)
    {
        Hash = Mix64(Hash, static_cast<uint64>(GetTypeHash(Tag)));
    }
    return Hash;
}

uint32 HashSnapshot32(const FUnitSimulationSnapshot& Snapshot)
{
    uint64 Hash = MixSnapshot64(Fnv64Offset, Snapshot);
    return static_cast<uint32>(Hash ^ (Hash >> 32));
}

FString CommitStateText(EM2IntentCommitState State)
{
    switch (State)
    {
    case EM2IntentCommitState::Applied:
        return TEXT("applied");
    case EM2IntentCommitState::Rejected:
        return TEXT("rejected");
    case EM2IntentCommitState::Skipped:
        return TEXT("skipped");
    default:
        return TEXT("not-attempted");
    }
}
}

void UM2FixedStepSimulation::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
}

void UM2FixedStepSimulation::Deinitialize()
{
    FreezeSimulation(EM2SimulationEndReason::WorldTeardown);
    RuntimeStates.Reset();
    SortedParticipantIds.Reset();
    DiagnosticRing.Reset();
    Super::Deinitialize();
}

TStatId UM2FixedStepSimulation::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(UM2FixedStepSimulation, STATGROUP_Tickables);
}

void UM2FixedStepSimulation::Tick(float DeltaTime)
{
#if WITH_DEV_AUTOMATION_TESTS
    if (!bTestAutomaticTickEnabled)
    {
        return;
    }
#endif
    AdvanceRenderTime(static_cast<double>(DeltaTime));
}

bool UM2FixedStepSimulation::Configure(const FM2FixedStepConfiguration& InConfiguration)
{
    if (bRunning || !FMath::IsFinite(InConfiguration.FixedStepSeconds) || InConfiguration.FixedStepSeconds < 0.001f ||
        InConfiguration.MaxCatchUpStepsPerTick < 1 || InConfiguration.DiagnosticRingCapacity < 1)
    {
        return false;
    }

    Configuration = InConfiguration;
    return true;
}

bool UM2FixedStepSimulation::StartSimulation(const TArray<FGuid>& ParticipantIds, uint32 InSeed)
{
    if (bRunning || ParticipantIds.IsEmpty() || Configuration.FixedStepSeconds < 0.001f)
    {
        return false;
    }

    UUnitModel* UnitModel = GetUnitModel();
    if (!UnitModel)
    {
        return false;
    }

    TSet<FGuid> UniqueIds;
    TArray<FGuid> SortedIds = ParticipantIds;
    for (const FGuid& ParticipantId : SortedIds)
    {
        if (!ParticipantId.IsValid() || UniqueIds.Contains(ParticipantId))
        {
            return false;
        }
        UniqueIds.Add(ParticipantId);
    }
    SortedIds.Sort([](const FGuid& Left, const FGuid& Right)
    {
        return Left < Right;
    });

    RuntimeStates.Reset();
    for (const FGuid& ParticipantId : SortedIds)
    {
        FUnitSimulationSnapshot Initial;
        if (!UnitModel->ReadSimulationUnit(ParticipantId, Initial))
        {
            RuntimeStates.Reset();
            return false;
        }
        FParticipantRuntimeState& State = RuntimeStates.Add(ParticipantId);
        State.Previous = Initial;
        State.Current = Initial;
    }

    SortedParticipantIds = MoveTemp(SortedIds);
    DiagnosticRing.Reset();
    DiagnosticRing.Reserve(Configuration.DiagnosticRingCapacity);
    RunSeed = InSeed;
    StepIndex = 0;
    SimulationTime = 0.0;
    RenderAccumulator = 0.0;
    Summary = FM2FixedStepRunSummary{};
    Summary.Seed = InSeed;
    Summary.KeyEventChecksum = Mix32(Fnv32Offset, InSeed);
    if (NavigationController)
    {
        NavigationController->ResetRun();
    }
    if (TacticalDecisionSubsystem)
    {
        TacticalDecisionSubsystem->ResetRun();
    }
    if (MineSimulationSubsystem)
    {
        MineSimulationSubsystem->ResetRun();
    }
    if (CombatSimulationSubsystem)
    {
        CombatSimulationSubsystem->ResetRun();
    }
    if (CoordinationSubsystem)
    {
        CoordinationSubsystem->ResetRun();
    }
    if (UnitStateResolverSubsystem)
    {
        UnitStateResolverSubsystem->ResetRun();
    }
    if (SuppressionSimulationSubsystem)
    {
        SuppressionSimulationSubsystem->ResetRun();
    }
    bRunning = true;
    RefreshSummary();

    UE_LOG(LogTemp, Display,
        TEXT("M2 fixed-step started: seed=%u steps=%0.3fs catchUp=%d ring=%d participants=%d"),
        InSeed, Configuration.FixedStepSeconds, Configuration.MaxCatchUpStepsPerTick,
        Configuration.DiagnosticRingCapacity, SortedParticipantIds.Num());
    return true;
}

void UM2FixedStepSimulation::FreezeSimulation(EM2SimulationEndReason Reason)
{
    if (!bRunning)
    {
        return;
    }

    bRunning = false;
    Summary.EndReason = Reason;
    RefreshSummary();
    UE_LOG(LogTemp, Display,
        TEXT("M2 fixed-step frozen: reason=%d seed=%u steps=%d simTime=%.4f terminal=%016llX keyEvents=%08X overloads=%u dropped=%d"),
        static_cast<int32>(Reason), RunSeed, Summary.TotalSteps, Summary.SimulationTime,
        Summary.TerminalStateChecksum, Summary.KeyEventChecksum, Summary.CatchUpOverloadCount,
        Summary.DroppedDiagnosticCount);
}

void UM2FixedStepSimulation::AdvanceRenderTime(double DeltaSeconds)
{
    if (!bRunning || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds < 0.0)
    {
        return;
    }

    const double FixedStep = static_cast<double>(Configuration.FixedStepSeconds);
    RenderAccumulator += DeltaSeconds;

    int32 ProcessedSteps = 0;
    while (bRunning && RenderAccumulator + StepEpsilon >= FixedStep && ProcessedSteps < Configuration.MaxCatchUpStepsPerTick)
    {
        RenderAccumulator -= FixedStep;
        if (FMath::Abs(RenderAccumulator) <= StepEpsilon)
        {
            RenderAccumulator = 0.0;
        }
        ExecuteFixedStep();
        ++ProcessedSteps;
    }

    if (bRunning && RenderAccumulator + StepEpsilon >= FixedStep)
    {
        ++Summary.CatchUpOverloadCount;
        Summary.UnconsumedRenderTime = RenderAccumulator;
        UE_LOG(LogTemp, Warning,
            TEXT("M2 fixed-step catch-up limit reached: backlog=%.4f overloads=%u; backlog retained"),
            RenderAccumulator, Summary.CatchUpOverloadCount);
    }
    RefreshSummary();
}

bool UM2FixedStepSimulation::GetPreviousSimulationUnit(FGuid MemberId, FUnitSimulationSnapshot& Out) const
{
    Out = {};
    const FParticipantRuntimeState* State = RuntimeStates.Find(MemberId);
    if (!State)
    {
        return false;
    }
    Out = State->Previous;
    return true;
}

bool UM2FixedStepSimulation::GetCurrentSimulationUnit(FGuid MemberId, FUnitSimulationSnapshot& Out) const
{
    Out = {};
    const FParticipantRuntimeState* State = RuntimeStates.Find(MemberId);
    if (!State)
    {
        return false;
    }
    Out = State->Current;
    return true;
}

bool UM2FixedStepSimulation::GetInterpolatedSimulationUnit(FGuid MemberId,
    FM2InterpolatedUnitState& Out, float AlphaOverride) const
{
    Out = {};
    const FParticipantRuntimeState* State = RuntimeStates.Find(MemberId);
    if (!State)
    {
        return false;
    }

    Out.Previous = State->Previous;
    Out.Current = State->Current;
    Out.RenderAlpha = AlphaOverride >= 0.f ? FMath::Clamp(AlphaOverride, 0.f, 1.f) : GetRenderAlpha();
    Out.InterpolatedLocation = FMath::Lerp(State->Previous.Location, State->Current.Location,
        static_cast<double>(Out.RenderAlpha));
    return true;
}

float UM2FixedStepSimulation::GetRenderAlpha() const
{
    // Only an explicitly frozen run resolves to terminal state. An unstarted subsystem has no run.
    if (Summary.EndReason != EM2SimulationEndReason::None)
    {
        return 1.f;
    }
    if (!bRunning)
    {
        return 0.f;
    }
    if (Configuration.FixedStepSeconds <= 0.f)
    {
        return 0.f;
    }
    return FMath::Clamp(static_cast<float>(RenderAccumulator / Configuration.FixedStepSeconds), 0.f, 1.f);
}

FString UM2FixedStepSimulation::GetKeyEventTranscript() const
{
    FString Result;
    for (const FM2FixedStepDiagnostic& Diagnostic : DiagnosticRing)
    {
        Result += FString::Printf(TEXT("S%d|T=%.4f|SEED=%08X|SAMPLE=%08X|POST=%08X|DMG=%d|EVENTS=%08X\n"),
            Diagnostic.StepIndex, Diagnostic.StepStartTime, Diagnostic.StepSeed,
            Diagnostic.SampledStateChecksum, Diagnostic.PostDamageStateChecksum,
            Diagnostic.ResolvedDamageEventIds.Num(), Diagnostic.IntentChecksum);
        for (const FM2UnitDecisionIntent& Intent : Diagnostic.Intents)
        {
            Result += FString::Printf(TEXT("  %s|RS=%08X|K=%d|OC=%d|R=%s|T=(%.3f,%.3f,%.3f)|C=%s\n"),
                *Intent.MemberId.ToString(EGuidFormats::Short), Intent.RandomSeed, static_cast<int32>(Intent.Kind),
                Intent.bObjectiveContestEligible ? 1 : 0, *Intent.Reason,
                Intent.TargetLocation.X, Intent.TargetLocation.Y,
                Intent.TargetLocation.Z, *CommitStateText(Intent.CommitState));
        }
    }
    return Result;
}

void UM2FixedStepSimulation::SetParticipantDecisionPolicy(FM2ParticipantDecisionPolicy&& InPolicy)
{
    ParticipantDecision = MoveTemp(InPolicy);
}

void UM2FixedStepSimulation::ClearParticipantDecisionPolicy()
{
    ParticipantDecision = nullptr;
}

void UM2FixedStepSimulation::SetNavigationController(UM2NavigationController* InController)
{
    NavigationController = InController;
    if (NavigationController)
    {
        NavigationController->ResetRun();
    }
    if (TacticalDecisionSubsystem)
    {
        TacticalDecisionSubsystem->ResetRun();
    }
}

void UM2FixedStepSimulation::ClearNavigationController()
{
    NavigationController = nullptr;
}

void UM2FixedStepSimulation::SetLocalObservationSubsystem(UM2LocalPerceptionSubsystem* InSubsystem)
{
    if (LocalObservationSubsystem && LocalObservationSubsystem != InSubsystem)
    {
        LocalObservationSubsystem->ResetObservations();
    }
    LocalObservationSubsystem = InSubsystem;
    if (LocalObservationSubsystem)
    {
        LocalObservationSubsystem->ResetObservations();
    }
}

void UM2FixedStepSimulation::SetTacticalDecisionSubsystem(UM2TacticalDecisionSubsystem* InSubsystem)
{
    if (TacticalDecisionSubsystem && TacticalDecisionSubsystem != InSubsystem)
    {
        TacticalDecisionSubsystem->SetCoordinationSubsystem(nullptr);
        TacticalDecisionSubsystem->ResetRun();
    }
    TacticalDecisionSubsystem = InSubsystem;
    if (TacticalDecisionSubsystem)
    {
        TacticalDecisionSubsystem->SetCoordinationSubsystem(CoordinationSubsystem);
        TacticalDecisionSubsystem->ResetRun();
    }
}

void UM2FixedStepSimulation::SetCoordinationSubsystem(UM2TeamCoordinationSubsystem* InSubsystem)
{
    if (CoordinationSubsystem && CoordinationSubsystem != InSubsystem)
    {
        CoordinationSubsystem->ResetRun();
    }
    CoordinationSubsystem = InSubsystem;
    if (CoordinationSubsystem)
    {
        CoordinationSubsystem->ResetRun();
    }
    if (TacticalDecisionSubsystem)
    {
        TacticalDecisionSubsystem->SetCoordinationSubsystem(CoordinationSubsystem);
    }
}

void UM2FixedStepSimulation::ClearCoordinationSubsystem()
{
    if (CoordinationSubsystem)
    {
        CoordinationSubsystem->ResetRun();
    }
    CoordinationSubsystem = nullptr;
    if (TacticalDecisionSubsystem)
    {
        TacticalDecisionSubsystem->SetCoordinationSubsystem(nullptr);
    }
}

void UM2FixedStepSimulation::SetCombatSimulationSubsystem(UM2CombatSimulationSubsystem* InSubsystem)
{
    if (CombatSimulationSubsystem && CombatSimulationSubsystem != InSubsystem)
    {
        CombatSimulationSubsystem->ResetRun();
    }
    CombatSimulationSubsystem = InSubsystem;
    if (CombatSimulationSubsystem)
    {
        CombatSimulationSubsystem->ResetRun();
    }
}

void UM2FixedStepSimulation::ClearCombatSimulationSubsystem()
{
    if (CombatSimulationSubsystem)
    {
        CombatSimulationSubsystem->ResetRun();
    }
    CombatSimulationSubsystem = nullptr;
}
void UM2FixedStepSimulation::SetMineSimulationSubsystem(UM2MineSimulationSubsystem* InSubsystem)
{
    if (MineSimulationSubsystem && MineSimulationSubsystem != InSubsystem)
    {
        MineSimulationSubsystem->ResetRun();
    }
    MineSimulationSubsystem = InSubsystem;
    if (MineSimulationSubsystem)
    {
        MineSimulationSubsystem->ResetRun();
    }
}

void UM2FixedStepSimulation::ClearMineSimulationSubsystem()
{
    if (MineSimulationSubsystem)
    {
        MineSimulationSubsystem->ResetRun();
    }
    MineSimulationSubsystem = nullptr;
}

void UM2FixedStepSimulation::SetUnitStateResolverSubsystem(UM2UnitStateResolverSubsystem* InSubsystem)
{
    if (UnitStateResolverSubsystem && UnitStateResolverSubsystem != InSubsystem)
    {
        UnitStateResolverSubsystem->ResetRun();
    }
    UnitStateResolverSubsystem = InSubsystem;
    if (UnitStateResolverSubsystem)
    {
        UnitStateResolverSubsystem->ResetRun();
    }
}

void UM2FixedStepSimulation::ClearUnitStateResolverSubsystem()
{
    if (UnitStateResolverSubsystem)
    {
        UnitStateResolverSubsystem->ResetRun();
    }
    UnitStateResolverSubsystem = nullptr;
}

void UM2FixedStepSimulation::SetSuppressionSimulationSubsystem(UM2SuppressionSimulationSubsystem* InSubsystem)
{
    if (SuppressionSimulationSubsystem && SuppressionSimulationSubsystem != InSubsystem)
    {
        SuppressionSimulationSubsystem->ResetRun();
    }
    SuppressionSimulationSubsystem = InSubsystem;
    if (SuppressionSimulationSubsystem)
    {
        SuppressionSimulationSubsystem->ResetRun();
    }
}

void UM2FixedStepSimulation::ClearSuppressionSimulationSubsystem()
{
    if (SuppressionSimulationSubsystem)
    {
        SuppressionSimulationSubsystem->ResetRun();
    }
    SuppressionSimulationSubsystem = nullptr;
}

void UM2FixedStepSimulation::ClearTacticalDecisionSubsystem()
{
    if (TacticalDecisionSubsystem)
    {
        TacticalDecisionSubsystem->SetCoordinationSubsystem(nullptr);
        TacticalDecisionSubsystem->ResetRun();
    }
    TacticalDecisionSubsystem = nullptr;
}

UUnitModel* UM2FixedStepSimulation::GetUnitModel() const
{
    UWorld* World = GetWorld();
    return World ? World->GetSubsystem<UUnitModel>() : nullptr;
}

bool UM2FixedStepSimulation::SampleSortedParticipants(TArray<FUnitSimulationSnapshot>& OutSamples) const
{
    OutSamples.Reset();
    OutSamples.Reserve(SortedParticipantIds.Num());
    UUnitModel* UnitModel = GetUnitModel();
    if (!UnitModel)
    {
        return false;
    }

    for (const FGuid& ParticipantId : SortedParticipantIds)
    {
        FUnitSimulationSnapshot Sample;
        if (!UnitModel->ReadSimulationUnit(ParticipantId, Sample) || Sample.MemberId != ParticipantId)
        {
            return false;
        }
        OutSamples.Add(Sample);
    }
    return OutSamples.Num() == SortedParticipantIds.Num();
}

void UM2FixedStepSimulation::ExecuteFixedStep()
{
    if (!bRunning)
    {
        return;
    }

    UUnitModel* UnitModel = GetUnitModel();
    TArray<FUnitSimulationSnapshot> Samples;
    if (!SampleSortedParticipants(Samples))
    {
        UE_LOG(LogTemp, Error, TEXT("M2 fixed-step sample phase failed at step %d"), StepIndex);
        FreezeSimulation(EM2SimulationEndReason::ParticipantUnavailable);
        return;
    }

    const int32 InStepIndex = StepIndex;
    const double StepStartTime = SimulationTime;
    const uint32 SampleChecksum = ComputeSampledStateChecksum(Samples);
    const uint32 StepSeed = ComputeStepSeed(RunSeed, InStepIndex);

    // This phase only snapshots existing authoritative state. No Mass mutation is allowed here.
    for (int32 Index = 0; Index < SortedParticipantIds.Num(); ++Index)
    {
        FParticipantRuntimeState& State = RuntimeStates.FindChecked(SortedParticipantIds[Index]);
        State.Previous = State.Current;
        State.Current = Samples[Index];
    }

    // Perception consumes the exact pre-decision sample and never mutates authoritative state.
    if (LocalObservationSubsystem)
    {
        LocalObservationSubsystem->UpdateObservations(InStepIndex, Samples);
    }
    if (CoordinationSubsystem && LocalObservationSubsystem)
    {
        CoordinationSubsystem->UpdateCoordination(
            InStepIndex, StepSeed, Samples, LocalObservationSubsystem->GetObservations(),
            TacticalDecisionSubsystem, CombatSimulationSubsystem);
    }
    if (CombatSimulationSubsystem && LocalObservationSubsystem)
    {
        TMap<FGuid, bool> EffectiveFireEligibility;
        TMap<FGuid, float> FireAccuracyMultipliers;
        const TMap<FGuid, bool>* FireEligibility = nullptr;
        const TMap<FGuid, FGuid>* PreferredFireTargets = nullptr;
        const bool bHasCoordinationEligibility = CoordinationSubsystem &&
            CoordinationSubsystem->AreSharedSignalsEnabled();
        if (bHasCoordinationEligibility || SuppressionSimulationSubsystem)
        {
            for (const FUnitSimulationSnapshot& Sample : Samples)
            {
                bool bEligible = !bHasCoordinationEligibility;
                if (bHasCoordinationEligibility)
                {
                    if (const bool* Coordinated = CoordinationSubsystem->GetFireEligibility().Find(Sample.MemberId))
                    {
                        bEligible = *Coordinated;
                    }
                }
                if (SuppressionSimulationSubsystem)
                {
                    if (const bool* Suppression = SuppressionSimulationSubsystem->GetFireEligibility().Find(Sample.MemberId))
                    {
                        bEligible = bEligible && *Suppression;
                    }
                    if (const FM2PressureDirective* Directive = SuppressionSimulationSubsystem->GetDirective(Sample.MemberId);
                        Directive && Directive->HitProbabilityMultiplier < 1.f)
                    {
                        FireAccuracyMultipliers.Add(Sample.MemberId, Directive->HitProbabilityMultiplier);
                    }
                }
                EffectiveFireEligibility.Add(Sample.MemberId, bEligible);
            }
            FireEligibility = &EffectiveFireEligibility;
        }
        if (bHasCoordinationEligibility)
        {
            PreferredFireTargets = &CoordinationSubsystem->GetPreferredFireTargets();
        }
        CombatSimulationSubsystem->ProcessFire(
            InStepIndex, StepSeed, Samples, LocalObservationSubsystem->GetObservations(), FireEligibility,
            PreferredFireTargets, FireAccuracyMultipliers.IsEmpty() ? nullptr : &FireAccuracyMultipliers);
    }

    // Mines run in the same fixed step after the D1 volley and before the sole D2
    // application boundary. Mine damage is admitted through Combat's canonical queue.
    if (MineSimulationSubsystem)
    {
        FString MineDiagnostic;
        MineSimulationSubsystem->ProcessMines(InStepIndex, StepSeed, Samples, &MineDiagnostic);
    }

    const int64 AppliedDamageBefore = UnitStateResolverSubsystem
        ? UnitStateResolverSubsystem->GetTotalAppliedDamageEvents() : 0;
    if (UnitStateResolverSubsystem && CombatSimulationSubsystem)
    {
        FString StateDiagnostic;
        UnitStateResolverSubsystem->ResolveDamageEvents(
            InStepIndex, CombatSimulationSubsystem->GetDamageEvents(), &StateDiagnostic);
    }
    const bool bDamageApplied = UnitStateResolverSubsystem &&
        UnitStateResolverSubsystem->GetTotalAppliedDamageEvents() > AppliedDamageBefore;
    if (bDamageApplied)
    {
        TArray<FUnitSimulationSnapshot> PostDamageSamples;
        if (!SampleSortedParticipants(PostDamageSamples))
        {
            UE_LOG(LogTemp, Error, TEXT("M2 fixed-step post-damage sample phase failed at step %d"), InStepIndex);
            FreezeSimulation(EM2SimulationEndReason::ParticipantUnavailable);
            return;
        }
        Samples = MoveTemp(PostDamageSamples);
        for (int32 Index = 0; Index < SortedParticipantIds.Num(); ++Index)
        {
            FParticipantRuntimeState& State = RuntimeStates.FindChecked(SortedParticipantIds[Index]);
            State.Current = Samples[Index];
        }
        if (CoordinationSubsystem)
        {
            CoordinationSubsystem->ApplyAuthoritativeAvailability(Samples);
        }
    }

    // C4 consumes post-D2 health/organization, the same C1 observations and actual D1 evidence.
    // It never writes organization and only emits behavior directives for this step.
    if (SuppressionSimulationSubsystem && LocalObservationSubsystem)
    {
        SuppressionSimulationSubsystem->UpdateState(
            InStepIndex, StepSeed, Samples, LocalObservationSubsystem->GetObservations(),
            CombatSimulationSubsystem, TacticalDecisionSubsystem);
    }

    // C2 evaluates post-damage health/organization. A unit incapacitated by this
    // step's D1 volley is removed before any movement intent is generated.
    if (TacticalDecisionSubsystem && LocalObservationSubsystem)
    {
        TacticalDecisionSubsystem->UpdateDecisions(
            InStepIndex, StepSeed, Samples, LocalObservationSubsystem->GetObservations());
    }

    TArray<FM2UnitDecisionIntent> Intents;
    Intents.Reserve(Samples.Num());
    for (int32 Index = 0; Index < Samples.Num(); ++Index)
    {
        const uint32 ParticipantSeed = DeriveParticipantRandomSeed(StepSeed, Samples[Index].MemberId);
        FRandomStream Random(static_cast<int32>(ParticipantSeed));
        const FM2LocalUnitObservation* Observation = LocalObservationSubsystem
            ? LocalObservationSubsystem->GetObservation(Samples[Index].MemberId) : nullptr;
        const FM2TacticalActionDecision* TacticalDecision = TacticalDecisionSubsystem
            ? TacticalDecisionSubsystem->GetDecision(Samples[Index].MemberId) : nullptr;
        const FM2PressureDirective* PressureDirective = SuppressionSimulationSubsystem
            ? SuppressionSimulationSubsystem->GetDirective(Samples[Index].MemberId) : nullptr;
        const FM2ParticipantDecisionInput Input{
            InStepIndex, StepStartTime, StepSeed, Samples, Samples[Index], Observation, Random,
            TacticalDecision, PressureDirective
        };

        FM2UnitDecisionIntent Intent;
        Intent.MemberId = Samples[Index].MemberId;
        Intent.RandomSeed = ParticipantSeed;
        Intent.TargetLocation = Samples[Index].Location;
        Intent.bObjectiveContestEligible = UnitModel
            ? UnitModel->CanParticipateInObjectiveContest(Samples[Index].MemberId) : false;
        if (!FMath::IsFinite(Samples[Index].CurrentHealth) || Samples[Index].CurrentHealth <= 0.f)
        {
            Intent.Kind = EM2DecisionKind::Hold;
            Intent.Reason = TEXT("m2_incapacitated_no_action");
            Intent.CommitState = EM2IntentCommitState::Skipped;
            Intent.CommitDetail = TEXT("incapacitated-before-decision");
            Intents.Add(MoveTemp(Intent));
            continue;
        }
        if (NavigationController)
        {
            NavigationController->BuildDecisionIntent(Input, Intent);
        }
        else if (ParticipantDecision)
        {
            ParticipantDecision(Input, Intent);
        }
        else
        {
            BuildNoPolicyIntent(Input, Intent);
        }
        // Reassert scheduler-owned identity/seed metadata after the policy callback.
        Intent.MemberId = Samples[Index].MemberId;
        Intent.RandomSeed = ParticipantSeed;
        Intent.bObjectiveContestEligible = UnitModel
            ? UnitModel->CanParticipateInObjectiveContest(Samples[Index].MemberId) : false;
        Intents.Add(MoveTemp(Intent));
    }

    // All decisions are complete before the first mutation, and submission remains GUID ordered.
    for (FM2UnitDecisionIntent& Intent : Intents)
    {
        SubmitIntent(Intent);
        UpdateKeyEventHash(Intent);
    }

    FM2FixedStepDiagnostic Diagnostic;
    Diagnostic.StepIndex = InStepIndex;
    Diagnostic.StepStartTime = StepStartTime;
    Diagnostic.StepSeed = StepSeed;
    Diagnostic.SampledStateChecksum = SampleChecksum;
    Diagnostic.PostDamageStateChecksum = bDamageApplied ? ComputeSampledStateChecksum(Samples) : SampleChecksum;
    Diagnostic.IntentChecksum = ComputeIntentChecksum(Intents);
    Diagnostic.ParticipantIds = SortedParticipantIds;
    if (UnitStateResolverSubsystem)
    {
        for (const FM2UnitStateDamageEvent& Event : UnitStateResolverSubsystem->GetAppliedEvents())
        {
            if (Event.StepIndex == InStepIndex) Diagnostic.ResolvedDamageEventIds.Add(Event.DamageEventId);
        }
    }
    Diagnostic.Intents = Intents;
    AppendDiagnostic(MoveTemp(Diagnostic));

    ++StepIndex;
    SimulationTime = static_cast<double>(StepIndex) * Configuration.FixedStepSeconds;
    FixedStepCompleted.Broadcast();
#if WITH_DEV_AUTOMATION_TESTS
    if (TestFixedStepObserver)
    {
        TArray<FUnitSimulationSnapshot> CurrentSamples;
        CurrentSamples.Reserve(SortedParticipantIds.Num());
        for (const FGuid& ParticipantId : SortedParticipantIds)
        {
            if (const FParticipantRuntimeState* State = RuntimeStates.Find(ParticipantId))
            {
                CurrentSamples.Add(State->Current);
            }
        }
        TestFixedStepObserver(StepIndex, CurrentSamples);
    }
#endif
    RefreshSummary();
}

void UM2FixedStepSimulation::BuildNoPolicyIntent(const FM2ParticipantDecisionInput& Input,
    FM2UnitDecisionIntent& OutIntent) const
{
    OutIntent.Kind = EM2DecisionKind::Hold;
    OutIntent.TargetLocation = Input.Current.Location;
    OutIntent.Reason = TEXT("m2_no_policy_hold");
}

uint32 UM2FixedStepSimulation::ComputeStepSeed(uint32 BaseSeed, int32 InStepIndex)
{
    uint32 Hash = Mix32(Fnv32Offset, BaseSeed);
    Hash = Mix32(Hash, static_cast<uint32>(InStepIndex));
    return Mix32(Hash, 0x9E3779B9u);
}

uint32 UM2FixedStepSimulation::DeriveParticipantRandomSeed(uint32 StepSeed, const FGuid& MemberId)
{
    uint32 Hash = Mix32(Fnv32Offset, StepSeed);
    Hash = Mix32(Hash, MemberId.A);
    Hash = Mix32(Hash, MemberId.B);
    Hash = Mix32(Hash, MemberId.C);
    Hash = Mix32(Hash, MemberId.D);
    return Mix32(Hash, 0xA511E9B3u);
}

uint32 UM2FixedStepSimulation::ComputeSampledStateChecksum(
    const TArray<FUnitSimulationSnapshot>& Samples) const
{
    uint32 Hash = Fnv32Offset;
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        Hash = Mix32(Hash, HashSnapshot32(Sample));
    }
    return Hash;
}

uint32 UM2FixedStepSimulation::ComputeIntentChecksum(
    const TArray<FM2UnitDecisionIntent>& Intents) const
{
    uint32 Hash = Fnv32Offset;
    for (const FM2UnitDecisionIntent& Intent : Intents)
    {
        Hash = Mix32(Hash, Intent.MemberId.A);
        Hash = Mix32(Hash, Intent.MemberId.B);
        Hash = Mix32(Hash, Intent.MemberId.C);
        Hash = Mix32(Hash, Intent.MemberId.D);
        Hash = Mix32(Hash, Intent.RandomSeed);
        Hash = Mix32(Hash, static_cast<uint32>(Intent.Kind));
        Hash = Mix32(Hash, Intent.bObjectiveContestEligible ? 1u : 0u);
        Hash = Mix32(Hash, static_cast<uint32>(Intent.CommitState));
        Hash = Mix32(Hash, static_cast<uint32>(FMath::RoundToInt(Intent.TargetLocation.X * 1000.0)));
        Hash = Mix32(Hash, static_cast<uint32>(FMath::RoundToInt(Intent.TargetLocation.Y * 1000.0)));
        Hash = Mix32(Hash, static_cast<uint32>(FMath::RoundToInt(Intent.TargetLocation.Z * 1000.0)));
        for (const TCHAR Character : Intent.Reason)
        {
            Hash = Mix32(Hash, static_cast<uint32>(Character));
        }
    }
    return Hash;
}

uint64 UM2FixedStepSimulation::ComputeTerminalStateChecksum() const
{
    uint64 Hash = Fnv64Offset;
    for (const FGuid& ParticipantId : SortedParticipantIds)
    {
        const FParticipantRuntimeState* State = RuntimeStates.Find(ParticipantId);
        if (State)
        {
            Hash = MixSnapshot64(Hash, State->Current);
        }
    }
    return Hash;
}

void UM2FixedStepSimulation::SubmitIntent(FM2UnitDecisionIntent& Intent)
{
    if (Intent.CommitState == EM2IntentCommitState::Skipped)
    {
        return;
    }
    UUnitModel* UnitModel = GetUnitModel();
    if (!UnitModel)
    {
        Intent.CommitState = EM2IntentCommitState::Rejected;
        Intent.CommitDetail = TEXT("unit-model-missing");
        return;
    }

    FUnitSimulationSnapshot Authoritative;
    if (!UnitModel->ReadSimulationUnit(Intent.MemberId, Authoritative) ||
        !FMath::IsFinite(Authoritative.CurrentHealth) || Authoritative.CurrentHealth <= 0.f)
    {
        Intent.CommitState = EM2IntentCommitState::Skipped;
        Intent.CommitDetail = TEXT("incapacitated-at-commit");
        return;
    }

    if (!UnitModel->SetUnitLocation(Intent.MemberId, Intent.TargetLocation))
    {
        Intent.CommitState = EM2IntentCommitState::Rejected;
        Intent.CommitDetail = TEXT("set-location-rejected");
        return;
    }

    FUnitSimulationSnapshot Committed;
    if (!UnitModel->ReadSimulationUnit(Intent.MemberId, Committed))
    {
        Intent.CommitState = EM2IntentCommitState::Rejected;
        Intent.CommitDetail = TEXT("post-commit-read-failed");
        return;
    }

    FParticipantRuntimeState& State = RuntimeStates.FindChecked(Intent.MemberId);
    State.Current = Committed;
    Intent.CommitState = EM2IntentCommitState::Applied;
    Intent.CommitDetail = TEXT("applied");
}

void UM2FixedStepSimulation::AppendDiagnostic(FM2FixedStepDiagnostic&& Diagnostic)
{
    if (DiagnosticRing.Num() >= Configuration.DiagnosticRingCapacity)
    {
        DiagnosticRing.RemoveAt(0, 1, EAllowShrinking::No);
        ++Summary.DroppedDiagnosticCount;
    }
    DiagnosticRing.Add(MoveTemp(Diagnostic));
}

void UM2FixedStepSimulation::UpdateKeyEventHash(const FM2UnitDecisionIntent& Intent)
{
    Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum, static_cast<uint32>(StepIndex));
    Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum, Intent.MemberId.A);
    Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum, Intent.MemberId.B);
    Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum, Intent.MemberId.C);
    Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum, Intent.MemberId.D);
    Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum, Intent.RandomSeed);
    Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum, static_cast<uint32>(Intent.Kind));
    Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum, Intent.bObjectiveContestEligible ? 1u : 0u);
    Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum, static_cast<uint32>(Intent.CommitState));
    Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum,
        static_cast<uint32>(FMath::RoundToInt(Intent.TargetLocation.X * 1000.0)));
    Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum,
        static_cast<uint32>(FMath::RoundToInt(Intent.TargetLocation.Y * 1000.0)));
    for (const TCHAR Character : Intent.Reason)
    {
        Summary.KeyEventChecksum = Mix32(Summary.KeyEventChecksum, static_cast<uint32>(Character));
    }
}

void UM2FixedStepSimulation::RefreshSummary()
{
    Summary.TotalSteps = StepIndex;
    Summary.SimulationTime = SimulationTime;
    Summary.UnconsumedRenderTime = RenderAccumulator;
    Summary.RetainedDiagnosticCount = DiagnosticRing.Num();
    Summary.TerminalStateChecksum = ComputeTerminalStateChecksum();
}
