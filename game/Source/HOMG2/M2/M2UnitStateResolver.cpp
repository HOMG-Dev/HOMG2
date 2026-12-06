#include "M2/M2UnitStateResolver.h"

#include "Engine/World.h"

namespace
{
constexpr uint32 StateFnvOffset = 2166136261u;

uint32 MixValue(uint32 Hash, uint32 Value)
{
    Hash ^= Value;
    Hash *= 16777619u;
    return Hash;
}

uint32 MixGuidValue(uint32 Hash, const FGuid& Guid)
{
    Hash = MixValue(Hash, Guid.A);
    Hash = MixValue(Hash, Guid.B);
    Hash = MixValue(Hash, Guid.C);
    Hash = MixValue(Hash, Guid.D);
    return Hash;
}
}

bool UM2UnitStateResolverSubsystem::Configure(const FM2UnitStateResolverConfiguration& InConfiguration,
    FString* OutDiagnostic)
{
    if (!FMath::IsFinite(InConfiguration.OrganizationLossPerHealthDamage) ||
        InConfiguration.OrganizationLossPerHealthDamage < 0.f ||
        InConfiguration.EventRingCapacity < 1 || InConfiguration.DiagnosticRingCapacity < 1)
    {
        if (OutDiagnostic)
        {
            *OutDiagnostic = TEXT("organization-loss-must-be-finite-and-nonnegative-with-positive-ring-capacity");
        }
        return false;
    }

    Configuration = InConfiguration;
    bConfigured = true;
    ResetRun();
    if (OutDiagnostic) OutDiagnostic->Reset();
    return true;
}

void UM2UnitStateResolverSubsystem::ResetRun()
{
    ++RunGeneration;
    AppliedEvents.Reset();
    Diagnostics.Reset();
    HandledDamageEventIds.Reset();
    StateChecksum = StateFnvOffset;
    TotalAppliedDamageEvents = 0;
    LastProcessedStepIndex = INDEX_NONE;
    DroppedEventCount = 0;
    DroppedDiagnosticCount = 0;
    if (UWorld* World = GetWorld())
    {
        if (UUnitModel* UnitModel = World->GetSubsystem<UUnitModel>())
        {
            UnitModel->ResetDamageApplicationLedger();
        }
    }
}

bool UM2UnitStateResolverSubsystem::ResolveDamageEvents(int32 StepIndex,
    TConstArrayView<FM2CombatDamageEvent> DamageEvents, FString* OutDiagnostic)
{
    LastProcessedStepIndex = StepIndex;
    if (!IsConfigured())
    {
        if (OutDiagnostic) *OutDiagnostic = TEXT("unit-state-resolver-not-configured");
        return false;
    }
    if (StepIndex < 0)
    {
        AddDiagnostic(StepIndex, FGuid(), FGuid(), EM2UnitStateDiagnosticCode::InvalidDamageEvent,
            TEXT("negative-step-index"));
        if (OutDiagnostic) *OutDiagnostic = TEXT("negative-step-index");
        return false;
    }

    UWorld* World = GetWorld();
    UUnitModel* UnitModel = World ? World->GetSubsystem<UUnitModel>() : nullptr;
    if (!UnitModel)
    {
        AddDiagnostic(StepIndex, FGuid(), FGuid(), EM2UnitStateDiagnosticCode::ModelWriteRejected,
            TEXT("unit-model-missing"));
        if (OutDiagnostic) *OutDiagnostic = TEXT("unit-model-missing");
        return false;
    }

    TArray<const FM2CombatDamageEvent*> OrderedEvents;
    OrderedEvents.Reserve(DamageEvents.Num());
    for (const FM2CombatDamageEvent& Event : DamageEvents)
    {
        if (Event.StepIndex == StepIndex) OrderedEvents.Add(&Event);
    }
    OrderedEvents.Sort([](const FM2CombatDamageEvent& Left, const FM2CombatDamageEvent& Right)
    {
        if (Left.DamageEventId != Right.DamageEventId) return Left.DamageEventId < Right.DamageEventId;
        if (Left.ProjectileId != Right.ProjectileId) return Left.ProjectileId < Right.ProjectileId;
        return Left.TargetId < Right.TargetId;
    });

    int32 AppliedThisStep = 0;
    for (const FM2CombatDamageEvent* Event : OrderedEvents)
    {
        if (!Event->DamageEventId.IsValid() || !Event->TargetId.IsValid() ||
            !FMath::IsFinite(Event->Damage) || Event->Damage <= 0.f)
        {
            AddDiagnostic(StepIndex, Event->DamageEventId, Event->TargetId,
                EM2UnitStateDiagnosticCode::InvalidDamageEvent,
                TEXT("invalid-event-identity-target-or-damage"));
            continue;
        }
        if (HandledDamageEventIds.Contains(Event->DamageEventId))
        {
            AddDiagnostic(StepIndex, Event->DamageEventId, Event->TargetId,
                EM2UnitStateDiagnosticCode::DuplicateDamageEvent,
                FString::Printf(TEXT("event=%s"), *Event->DamageEventId.ToString(EGuidFormats::Short)));
            continue;
        }

        FUnitDamageApplication Application;
        Application.DamageEventId = Event->DamageEventId;
        Application.TargetId = Event->TargetId;
        Application.HealthDamage = Event->Damage;
        Application.OrganizationDamage = Event->Damage * Configuration.OrganizationLossPerHealthDamage;

        FUnitDamageApplicationResult Result;
        const bool bApplied = UnitModel->ApplyAuthoritativeDamage(Application, &Result);
        HandledDamageEventIds.Add(Event->DamageEventId);
        if (bApplied)
        {
            FM2UnitStateDamageEvent ResolvedEvent;
            ResolvedEvent.DamageEventId = Event->DamageEventId;
            ResolvedEvent.ProjectileId = Event->ProjectileId;
            ResolvedEvent.StepIndex = Event->StepIndex;
            ResolvedEvent.StepSeed = Event->StepSeed;
            ResolvedEvent.TargetId = Event->TargetId;
            ResolvedEvent.HealthDamage = Result.HealthBefore - Result.HealthAfter;
            ResolvedEvent.OrganizationDamage = Result.OrganizationBefore - Result.OrganizationAfter;
            ResolvedEvent.HealthBefore = Result.HealthBefore;
            ResolvedEvent.HealthAfter = Result.HealthAfter;
            ResolvedEvent.OrganizationBefore = Result.OrganizationBefore;
            ResolvedEvent.OrganizationAfter = Result.OrganizationAfter;
            ResolvedEvent.ConditionBefore = Result.ConditionBefore;
            ResolvedEvent.ConditionAfter = Result.ConditionAfter;
            AppendAppliedEvent(ResolvedEvent);
            ++AppliedThisStep;
            ++TotalAppliedDamageEvents;
            AddDiagnostic(StepIndex, Event->DamageEventId, Event->TargetId,
                EM2UnitStateDiagnosticCode::Applied,
                FString::Printf(TEXT("health=%.3f->%.3f organization=%.3f->%.3f condition=%d->%d"),
                    Result.HealthBefore, Result.HealthAfter, Result.OrganizationBefore,
                    Result.OrganizationAfter, static_cast<int32>(Result.ConditionBefore),
                    static_cast<int32>(Result.ConditionAfter)));
            continue;
        }

        EM2UnitStateDiagnosticCode Code = EM2UnitStateDiagnosticCode::ModelWriteRejected;
        switch (Result.Status)
        {
        case EUnitDamageApplicationStatus::DuplicateEvent:
            Code = EM2UnitStateDiagnosticCode::DuplicateDamageEvent; break;
        case EUnitDamageApplicationStatus::InvalidEvent:
            Code = EM2UnitStateDiagnosticCode::InvalidDamageEvent; break;
        case EUnitDamageApplicationStatus::InvalidTarget:
            Code = EM2UnitStateDiagnosticCode::InvalidTarget; break;
        case EUnitDamageApplicationStatus::InvalidDamage:
            Code = EM2UnitStateDiagnosticCode::InvalidDamage; break;
        case EUnitDamageApplicationStatus::TargetIncapacitated:
            Code = EM2UnitStateDiagnosticCode::TargetAlreadyIncapacitated; break;
        default:
            break;
        }
        AddDiagnostic(StepIndex, Event->DamageEventId, Event->TargetId, Code,
            FString::Printf(TEXT("mass-application-status=%d"), static_cast<int32>(Result.Status)));
    }

    if (OutDiagnostic)
    {
        *OutDiagnostic = FString::Printf(TEXT("step=%d candidate=%d applied=%d ledger=%d"),
            StepIndex, OrderedEvents.Num(), AppliedThisStep, HandledDamageEventIds.Num());
    }
    return AppliedThisStep > 0;
}

void UM2UnitStateResolverSubsystem::AddDiagnostic(int32 StepIndex, const FGuid& DamageEventId,
    const FGuid& TargetId, EM2UnitStateDiagnosticCode Code, const FString& Detail)
{
    FM2UnitStateDiagnostic Diagnostic;
    Diagnostic.StepIndex = StepIndex;
    Diagnostic.DamageEventId = DamageEventId;
    Diagnostic.TargetId = TargetId;
    Diagnostic.Code = Code;
    Diagnostic.Detail = Detail;
    AppendDiagnostic(Diagnostic);
}

void UM2UnitStateResolverSubsystem::AppendAppliedEvent(const FM2UnitStateDamageEvent& Event)
{
    if (AppliedEvents.Num() >= Configuration.EventRingCapacity)
    {
        AppliedEvents.RemoveAt(0, 1, EAllowShrinking::No);
        ++DroppedEventCount;
    }
    HashAppliedEvent(Event);
    AppliedEvents.Add(Event);
}

void UM2UnitStateResolverSubsystem::AppendDiagnostic(const FM2UnitStateDiagnostic& Diagnostic)
{
    if (Diagnostics.Num() >= Configuration.DiagnosticRingCapacity)
    {
        Diagnostics.RemoveAt(0, 1, EAllowShrinking::No);
        ++DroppedDiagnosticCount;
    }
    Diagnostics.Add(Diagnostic);
}

void UM2UnitStateResolverSubsystem::HashAppliedEvent(const FM2UnitStateDamageEvent& Event)
{
    StateChecksum = MixGuid(StateChecksum, Event.DamageEventId);
    StateChecksum = MixGuid(StateChecksum, Event.ProjectileId);
    StateChecksum = Mix(StateChecksum, static_cast<uint32>(Event.StepIndex));
    StateChecksum = MixGuid(StateChecksum, Event.TargetId);
    StateChecksum = Mix(StateChecksum, static_cast<uint32>(FMath::RoundToInt(Event.HealthDamage * 1000.f)));
    StateChecksum = Mix(StateChecksum, static_cast<uint32>(FMath::RoundToInt(Event.OrganizationDamage * 1000.f)));
    StateChecksum = Mix(StateChecksum, static_cast<uint32>(Event.ConditionBefore));
    StateChecksum = Mix(StateChecksum, static_cast<uint32>(Event.ConditionAfter));
}

uint32 UM2UnitStateResolverSubsystem::Mix(uint32 Hash, uint32 Value) const
{
    return MixValue(Hash, Value);
}

uint32 UM2UnitStateResolverSubsystem::MixGuid(uint32 Hash, const FGuid& Guid) const
{
    return MixGuidValue(Hash, Guid);
}

FString UM2UnitStateResolverSubsystem::GetStateTranscript() const
{
    FString Transcript = FString::Printf(
        TEXT("STATE|applied=%d|total=%lld|diagnostics=%d|checksum=%08X|lastStep=%d|dropped=%d/%d\n"),
        AppliedEvents.Num(), TotalAppliedDamageEvents, Diagnostics.Num(), StateChecksum,
        LastProcessedStepIndex, DroppedEventCount, DroppedDiagnosticCount);
    for (const FM2UnitStateDamageEvent& Event : AppliedEvents)
    {
        Transcript += FString::Printf(
            TEXT("E|%s|P=%s|S%d|SEED=%08X|TARGET=%s|H=%.3f->%.3f|O=%.3f->%.3f|C=%d->%d\n"),
            *Event.DamageEventId.ToString(EGuidFormats::Short),
            *Event.ProjectileId.ToString(EGuidFormats::Short), Event.StepIndex,
            static_cast<uint32>(Event.StepSeed), *Event.TargetId.ToString(EGuidFormats::Short),
            Event.HealthBefore, Event.HealthAfter, Event.OrganizationBefore,
            Event.OrganizationAfter, static_cast<int32>(Event.ConditionBefore),
            static_cast<int32>(Event.ConditionAfter));
    }
    for (const FM2UnitStateDiagnostic& Diagnostic : Diagnostics)
    {
        Transcript += FString::Printf(TEXT("X|S%d|EVENT=%s|TARGET=%s|CODE=%s|%s\n"),
            Diagnostic.StepIndex, *Diagnostic.DamageEventId.ToString(EGuidFormats::Short),
            *Diagnostic.TargetId.ToString(EGuidFormats::Short),
            *DiagnosticCodeText(Diagnostic.Code), *Diagnostic.Detail);
    }
    return Transcript;
}

FString UM2UnitStateResolverSubsystem::DiagnosticCodeText(EM2UnitStateDiagnosticCode Code)
{
    switch (Code)
    {
    case EM2UnitStateDiagnosticCode::Applied: return TEXT("Applied");
    case EM2UnitStateDiagnosticCode::DuplicateDamageEvent: return TEXT("DuplicateDamageEvent");
    case EM2UnitStateDiagnosticCode::InvalidDamageEvent: return TEXT("InvalidDamageEvent");
    case EM2UnitStateDiagnosticCode::InvalidTarget: return TEXT("InvalidTarget");
    case EM2UnitStateDiagnosticCode::InvalidDamage: return TEXT("InvalidDamage");
    case EM2UnitStateDiagnosticCode::TargetAlreadyIncapacitated: return TEXT("TargetAlreadyIncapacitated");
    case EM2UnitStateDiagnosticCode::ModelWriteRejected: return TEXT("ModelWriteRejected");
    default: return TEXT("Unknown");
    }
}
