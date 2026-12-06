#include "M2/M2UnitPresentation.h"

#include "Engine/World.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2UnitMarker.h"
#include "M2/M2UnitStateResolver.h"

namespace
{
FLinearColor PresentationTeamColor(const EUnitTeam Team)
{
    switch (Team)
    {
    case EUnitTeam::Vanguard: return FLinearColor(0.18f, 0.57f, 0.96f, 1.f);
    case EUnitTeam::Opposition: return FLinearColor(0.93f, 0.29f, 0.21f, 1.f);
    default: return FLinearColor(0.62f, 0.62f, 0.62f, 1.f);
    }
}

FString TeamName(const EUnitTeam Team)
{
    switch (Team)
    {
    case EUnitTeam::Vanguard: return TEXT("VANGUARD");
    case EUnitTeam::Opposition: return TEXT("OPPOSITION");
    default: return TEXT("NEUTRAL");
    }
}

FString WeaponName(const EUnitEquipmentKind Kind)
{
    return Kind == EUnitEquipmentKind::AreaEffect ? TEXT("AREA") : TEXT("DIRECT");
}
}

AM2UnitPresentation::AM2UnitPresentation()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    bReplicates = false;
    SetActorHiddenInGame(true);
}

bool AM2UnitPresentation::Initialize(UUnitModel* InModel, UM2FixedStepSimulation* InSimulation,
    UM2CombatSimulationSubsystem* InCombat, UM2UnitStateResolverSubsystem* InResolver,
    const TArray<TObjectPtr<AM2UnitMarker>>& InMarkers)
{
    if (!IsValid(InModel) || !IsValid(InSimulation) || !IsValid(InCombat) || !IsValid(InResolver))
    {
        return false;
    }

    Model = InModel;
    Simulation = InSimulation;
    Combat = InCombat;
    Resolver = InResolver;
    MarkersByMember.Reset();
    for (const TObjectPtr<AM2UnitMarker>& Marker : InMarkers)
    {
        if (IsValid(Marker) && Marker->GetMemberId().IsValid())
        {
            MarkersByMember.Add(Marker->GetMemberId(), Marker);
        }
    }
    if (MarkersByMember.IsEmpty())
    {
        Shutdown();
        return false;
    }

    ClearActiveCues();
    ObservedCombatRunGeneration = InCombat->GetRunGeneration();
    ObservedResolverRunGeneration = InResolver->GetRunGeneration();
    NextProjectileTotal = InCombat->GetTotalProjectileEventsAppended();
    NextDamageTotal = InCombat->GetTotalDamageEventsAppended();
    NextAppliedTotal = InResolver->GetTotalAppliedDamageEvents();
    SpawnedProjectileCues = 0;
    SpawnedDamageCues = 0;
    SpawnedAppliedCues = 0;
    SkippedProjectileEvents = 0;
    SkippedDamageEvents = 0;
    SkippedAppliedEvents = 0;
    bInitialized = true;
    bRoundActive = false;
    RefreshMarkerPresentationMode();
    SetActorTickEnabled(true);
    return true;
}

void AM2UnitPresentation::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    AdvancePresentation(DeltaSeconds);
}

void AM2UnitPresentation::AdvancePresentation(const float DeltaSeconds)
{
    if (!bInitialized || !Model.IsValid() || !Simulation.IsValid() || !Combat.IsValid() || !Resolver.IsValid())
    {
        return;
    }

    PruneCues();
    DetectRunGenerationChange();
    if (!bPresentationEnabled)
    {
        // The disabled comparison must observe the same canonical totals without creating
        // any actor or marker feedback. Existing transient cues are removed immediately.
        ClearActiveCues();
        NextProjectileTotal = Combat->GetTotalProjectileEventsAppended();
        NextDamageTotal = Combat->GetTotalDamageEventsAppended();
        NextAppliedTotal = Resolver->GetTotalAppliedDamageEvents();
        return;
    }

    if (!bRoundActive)
    {
        return;
    }

    ConsumeProjectileEvents();
    ConsumeDamageEvents();
    ConsumeAppliedDamageEvents();
}

void AM2UnitPresentation::ActivateRound()
{
    if (!bInitialized)
    {
        return;
    }
    bRoundActive = true;
    ResetForNewRun();
    RefreshMarkerPresentationMode();
}

void AM2UnitPresentation::DeactivateRound()
{
    bRoundActive = false;
    ClearActiveCues();
    if (Combat.IsValid())
    {
        NextProjectileTotal = Combat->GetTotalProjectileEventsAppended();
        NextDamageTotal = Combat->GetTotalDamageEventsAppended();
    }
    if (Resolver.IsValid())
    {
        NextAppliedTotal = Resolver->GetTotalAppliedDamageEvents();
    }
}

void AM2UnitPresentation::SetPresentationEnabled(const bool bEnabled)
{
    if (bPresentationEnabled == bEnabled)
    {
        return;
    }
    bPresentationEnabled = bEnabled;
    ClearActiveCues();
    RefreshMarkerPresentationMode();
    if (bEnabled)
    {
        // Re-enabling starts at the current canonical frontier; events hidden by the
        // toggle are not replayed, and the next new event is consumed exactly once.
        ResetCursorsToCurrent();
    }
}

void AM2UnitPresentation::ResetCursorsToCurrent()
{
    NextProjectileTotal = Combat.IsValid() ? Combat->GetTotalProjectileEventsAppended() : 0;
    NextDamageTotal = Combat.IsValid() ? Combat->GetTotalDamageEventsAppended() : 0;
    NextAppliedTotal = Resolver.IsValid() ? Resolver->GetTotalAppliedDamageEvents() : 0;
}

void AM2UnitPresentation::ResetForNewRun()
{
    if (!Combat.IsValid() || !Resolver.IsValid())
    {
        return;
    }
    ClearActiveCues();
    ObservedCombatRunGeneration = Combat->GetRunGeneration();
    ObservedResolverRunGeneration = Resolver->GetRunGeneration();
    const int64 ProjectileTotal = Combat->GetTotalProjectileEventsAppended();
    const int64 DamageTotal = Combat->GetTotalDamageEventsAppended();
    const int64 AppliedTotal = Resolver->GetTotalAppliedDamageEvents();
    NextProjectileTotal = FMath::Max<int64>(0, ProjectileTotal - Combat->GetProjectileEvents().Num());
    NextDamageTotal = FMath::Max<int64>(0, DamageTotal - Combat->GetDamageEvents().Num());
    NextAppliedTotal = FMath::Max<int64>(0, AppliedTotal - Resolver->GetAppliedEvents().Num());
    SpawnedProjectileCues = 0;
    SpawnedDamageCues = 0;
    SpawnedAppliedCues = 0;
    SkippedProjectileEvents = 0;
    SkippedDamageEvents = 0;
    SkippedAppliedEvents = 0;
}

bool AM2UnitPresentation::DetectRunGenerationChange()
{
    if (!Combat.IsValid() || !Resolver.IsValid())
    {
        return false;
    }
    const int32 CombatGeneration = Combat->GetRunGeneration();
    const int32 ResolverGeneration = Resolver->GetRunGeneration();
    if (CombatGeneration == ObservedCombatRunGeneration && ResolverGeneration == ObservedResolverRunGeneration)
    {
        return false;
    }

    // A presentation actor can survive a test/replay reset even though production
    // normally recreates it with the next round. Starting at the retained ring head
    // consumes every still-readable event exactly once and safely skips dropped events.
    ResetForNewRun();
    return true;
}

void AM2UnitPresentation::ConsumeProjectileEvents()
{
    if (!Combat.IsValid())
    {
        return;
    }
    const TArray<FM2CombatProjectileEvent>& Events = Combat->GetProjectileEvents();
    const int64 Total = Combat->GetTotalProjectileEventsAppended();
    const int64 RingStart = FMath::Max<int64>(0, Total - Events.Num());
    if (NextProjectileTotal < RingStart)
    {
        SkippedProjectileEvents += RingStart - NextProjectileTotal;
        NextProjectileTotal = RingStart;
    }

    for (int64 Ordinal = NextProjectileTotal; Ordinal < Total; ++Ordinal)
    {
        const int32 EventIndex = static_cast<int32>(Ordinal - RingStart);
        if (Events.IsValidIndex(EventIndex))
        {
            HandleProjectileEvent(Events[EventIndex]);
        }
    }
    NextProjectileTotal = Total;
}

void AM2UnitPresentation::ConsumeDamageEvents()
{
    if (!Combat.IsValid())
    {
        return;
    }
    const TArray<FM2CombatDamageEvent>& Events = Combat->GetDamageEvents();
    const int64 Total = Combat->GetTotalDamageEventsAppended();
    const int64 RingStart = FMath::Max<int64>(0, Total - Events.Num());
    if (NextDamageTotal < RingStart)
    {
        SkippedDamageEvents += RingStart - NextDamageTotal;
        NextDamageTotal = RingStart;
    }

    for (int64 Ordinal = NextDamageTotal; Ordinal < Total; ++Ordinal)
    {
        const int32 EventIndex = static_cast<int32>(Ordinal - RingStart);
        if (Events.IsValidIndex(EventIndex))
        {
            HandleDamageEvent(Events[EventIndex]);
        }
    }
    NextDamageTotal = Total;
}

void AM2UnitPresentation::ConsumeAppliedDamageEvents()
{
    if (!Resolver.IsValid())
    {
        return;
    }
    const TArray<FM2UnitStateDamageEvent>& Events = Resolver->GetAppliedEvents();
    const int64 Total = Resolver->GetTotalAppliedDamageEvents();
    const int64 RingStart = FMath::Max<int64>(0, Total - Events.Num());
    if (NextAppliedTotal < RingStart)
    {
        SkippedAppliedEvents += RingStart - NextAppliedTotal;
        NextAppliedTotal = RingStart;
    }

    for (int64 Ordinal = NextAppliedTotal; Ordinal < Total; ++Ordinal)
    {
        const int32 EventIndex = static_cast<int32>(Ordinal - RingStart);
        if (Events.IsValidIndex(EventIndex))
        {
            HandleAppliedDamageEvent(Events[EventIndex]);
        }
    }
    NextAppliedTotal = Total;
}

void AM2UnitPresentation::HandleProjectileEvent(const FM2CombatProjectileEvent& Event)
{
    const FLinearColor ShooterColor = PresentationTeamColor(Event.ShooterTeam);
    const FString ShooterName = TeamName(Event.ShooterTeam);
    const FString Weapon = WeaponName(Event.WeaponKind);
    const FVector Start = Event.ShooterLocation;
    const FVector End = Event.ImpactLocation;

    SpawnCue(EM2PresentationCueKind::MuzzleFlash, Event.ProjectileId, Start, Start,
        FLinearColor(1.f, 0.88f, 0.18f, 1.f),
        FString::Printf(TEXT("%s FIRE %s"), *ShooterName, *Weapon), 0.28f, 1.1f);
    if (AM2UnitMarker* Marker = FindMarker(Event.ShooterId))
    {
        Marker->ShowFiringPulse(0.32f);
    }

    if (Event.WeaponKind == EUnitEquipmentKind::DirectFire)
    {
        SpawnCue(EM2PresentationCueKind::DirectTrace, Event.ProjectileId, Start, End,
            FLinearColor(1.f, 0.94f, 0.42f, 1.f), TEXT("DIRECT TRACE"), 0.38f);
    }
    else
    {
        SpawnCue(EM2PresentationCueKind::AreaProjectile, Event.ProjectileId, Start, End,
            ShooterColor, FString::Printf(TEXT("%s AREA PROJECTILE"), *ShooterName), 0.68f, 1.35f);
    }

    FString ImpactText = TEXT("NO DAMAGE");
    FLinearColor ImpactColor(1.f, 0.78f, 0.12f, 1.f);
    if (Event.Outcome == EM2CombatOutcome::Hit)
    {
        ImpactText = FString::Printf(TEXT("%s HIT"), *Weapon);
        ImpactColor = FLinearColor(1.f, 0.32f, 0.05f, 1.f);
    }
    else if (Event.Outcome == EM2CombatOutcome::Blocked)
    {
        ImpactText = TEXT("BLOCKED");
        ImpactColor = FLinearColor(0.65f, 0.65f, 0.65f, 1.f);
    }
    SpawnCue(EM2PresentationCueKind::Impact, Event.ProjectileId, Start, End,
        ImpactColor, ImpactText, 0.48f, 1.2f);
    ++SpawnedProjectileCues;
}

void AM2UnitPresentation::HandleDamageEvent(const FM2CombatDamageEvent& Event)
{
    AM2UnitMarker* Marker = FindMarker(Event.TargetId);
    const FVector TargetLocation = Marker ? Marker->GetActorLocation() : Event.ImpactLocation;
    const FLinearColor Color = PresentationTeamColor(Event.TargetTeam);
    const FString TargetName = TeamName(Event.TargetTeam);
    SpawnCue(EM2PresentationCueKind::DamageHit, Event.DamageEventId, TargetLocation, TargetLocation,
        Color, FString::Printf(TEXT("%s HIT %.0f"), *TargetName, Event.Damage), 0.42f, 1.f);
    ++SpawnedDamageCues;
}

void AM2UnitPresentation::HandleAppliedDamageEvent(const FM2UnitStateDamageEvent& Event)
{
    if (Event.ConditionAfter == Event.ConditionBefore &&
        Event.ConditionAfter != EUnitCondition::Incapacitated)
    {
        return;
    }

    AM2UnitMarker* Marker = FindMarker(Event.TargetId);
    if (!Marker)
    {
        return;
    }
    const EUnitCondition Condition = Event.ConditionAfter;
    FLinearColor Color(1.f, 0.65f, 0.08f, 1.f);
    if (Condition == EUnitCondition::Incapacitated) Color = FLinearColor(0.95f, 0.08f, 0.04f, 1.f);
    if (Condition == EUnitCondition::Critical) Color = FLinearColor(1.f, 0.2f, 0.04f, 1.f);
    SpawnCue(EM2PresentationCueKind::Condition, Event.DamageEventId,
        Marker->GetActorLocation(), Marker->GetActorLocation(),
        Color, GetConditionText(Condition), 0.9f, 1.f);
    ++SpawnedAppliedCues;
}

void AM2UnitPresentation::SpawnCue(const EM2PresentationCueKind Kind, const FGuid& EventId,
    const FVector& Start, const FVector& End, const FLinearColor& Color, const FString& Label,
    const float DurationSeconds, const float VisualScale)
{
    if (!bPresentationEnabled || !GetWorld())
    {
        return;
    }
    PruneCues();
    const int32 Limit = FMath::Max(1, MaxActiveCues);
    if (ActiveCues.Num() >= Limit)
    {
        if (AM2PresentationCue* Oldest = ActiveCues.IsEmpty() ? nullptr : ActiveCues[0].Get())
        {
            Oldest->Destroy();
        }
        ActiveCues.RemoveAt(0, 1, EAllowShrinking::No);
    }

    AM2PresentationCue* Cue = GetWorld()->SpawnActor<AM2PresentationCue>();
    if (!Cue)
    {
        return;
    }
    Cue->InitializeCue(EventId, Kind, Start, End, Color, Label, DurationSeconds, VisualScale);
    ActiveCues.Add(Cue);
}

void AM2UnitPresentation::PruneCues()
{
    ActiveCues.RemoveAll([](const TObjectPtr<AM2PresentationCue>& Cue)
    {
        return !IsValid(Cue) || Cue->IsExpired();
    });
}

void AM2UnitPresentation::ClearActiveCues()
{
    for (const TObjectPtr<AM2PresentationCue>& Cue : ActiveCues)
    {
        if (IsValid(Cue))
        {
            Cue->Destroy();
        }
    }
    ActiveCues.Reset();
}

void AM2UnitPresentation::RefreshMarkerPresentationMode()
{
    for (const TPair<FGuid, TWeakObjectPtr<AM2UnitMarker>>& Pair : MarkersByMember)
    {
        if (AM2UnitMarker* Marker = Pair.Value.Get())
        {
            Marker->SetPresentationEnabled(bPresentationEnabled);
        }
    }
}

AM2UnitMarker* AM2UnitPresentation::FindMarker(const FGuid& MemberId) const
{
    if (const TWeakObjectPtr<AM2UnitMarker>* Found = MarkersByMember.Find(MemberId))
    {
        return Found->Get();
    }
    return nullptr;
}

bool AM2UnitPresentation::HasOnlyCollisionFreeCues() const
{
    for (const TObjectPtr<AM2PresentationCue>& Cue : ActiveCues)
    {
        if (!IsValid(Cue) || !Cue->HasInteractionVolumesDisabled())
        {
            return false;
        }
    }
    return true;
}

FString AM2UnitPresentation::GetConditionText(const EUnitCondition Condition) const
{
    switch (Condition)
    {
    case EUnitCondition::Incapacitated: return TEXT("INCAPACITATED");
    case EUnitCondition::Critical: return TEXT("CRITICAL");
    case EUnitCondition::Wounded: return TEXT("WOUNDED");
    default: return TEXT("HEALTHY");
    }
}

void AM2UnitPresentation::Shutdown()
{
    ClearActiveCues();
    for (const TPair<FGuid, TWeakObjectPtr<AM2UnitMarker>>& Pair : MarkersByMember)
    {
        if (AM2UnitMarker* Marker = Pair.Value.Get())
        {
            Marker->SetPresentationEnabled(false);
        }
    }
    MarkersByMember.Reset();
    Model.Reset();
    Simulation.Reset();
    Combat.Reset();
    Resolver.Reset();
    NextProjectileTotal = 0;
    NextDamageTotal = 0;
    NextAppliedTotal = 0;
    bRoundActive = false;
    bInitialized = false;
    SetActorTickEnabled(false);
}

void AM2UnitPresentation::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    Shutdown();
    Super::EndPlay(EndPlayReason);
}
