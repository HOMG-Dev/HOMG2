#include "M1/UI/FieldHud.h"

#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M1/FieldPlayerController.h"
#include "M2/M2LocalPerception.h"
#include "M2/M2SuppressionSimulation.h"
#include "M2/M2TeamCoordination.h"
#include "M2/M2UnitMarker.h"

namespace
{
struct FWatchEvent
{
    int32 Step;
    FString Description;
};

const TCHAR* WatchState(const AM2UnitMarker& Marker, const FM2SuppressionUnitState* State,
    const FM2LocalUnitObservation* Observation)
{
    if (Marker.IsPresentationIncapacitated()) return TEXT("Down");
    if (State)
    {
        switch (State->State)
        {
        case EM2PressureState::Disengaging: return State->bAtValidCover ? TEXT("Taking shelter") : TEXT("Withdrawing");
        case EM2PressureState::Reorganizing: return TEXT("Regrouping");
        case EM2PressureState::ConservativeHold: return TEXT("Holding");
        case EM2PressureState::Suppressed: return TEXT("Suppressed");
        default: break;
        }
    }
    if (Observation && Observation->AtProtectedApproachCount > 0) return TEXT("In cover");
    return Marker.IsPresentationMoving() ? TEXT("Moving") : TEXT("Standing");
}
}

// Read the presented markers and completed simulation events only. This overlay
// is local to the standalone spectator and cannot authorize a shot or issue orders.
void AFieldHud::DrawM2Spectator(const AFieldGameMode& GameMode, const FFieldMatchSnapshot& Snapshot)
{
    AFieldPlayerController* PC = FieldController.Get();
    const auto* Simulation = GameMode.GetM2FixedStepSimulation();
    const auto* Suppression = GameMode.GetM2SuppressionSimulationSubsystem();
    const auto* Perception = GameMode.GetM2LocalPerceptionSubsystem();
    const auto* Coordination = GameMode.GetM2TeamCoordinationSubsystem();
    const auto* Combat = GameMode.GetM2CombatSimulationSubsystem();
    if (!PC || !Simulation || !Suppression || !Perception || !Coordination || !Combat || !GEngine) return;

    const float Scale = FMath::Clamp(FMath::Min(Canvas->SizeX / 1440.f, Canvas->SizeY / 880.f), .65f, 1.65f);
    const float Width = 304.f * Scale;
    const float X = Canvas->SizeX - Width - 14.f * Scale;
    const float Top = 78.f * Scale;
    const bool bShowRoster = !PC->GetSelectedBattalionId().IsValid();
    const FLinearColor Navy(.014f, .025f, .043f, .96f);
    const FLinearColor White(.93f, .96f, 1.f);
    const FLinearColor Soft(.47f, .60f, .71f);
    const FLinearColor Highlight(.32f, .95f, .75f);
    const float StepSeconds = Simulation->GetConfiguration().FixedStepSeconds;
    const float Now = Simulation->GetStepIndex() * StepSeconds;
    auto Label = [this, Scale](const FString& Value, const FLinearColor& Color, float Left, float Y, float Size = 1.f)
    {
        DrawText(Value, Color, Left, Y, GEngine->GetMediumFont(), Scale * Size);
    };
    if (bShowRoster)
    {
        DrawRect(Navy, X, Top, Width, 673.f * Scale);
        Label(TEXT("LIVE   /   UNIT STATUS"), Highlight, X + 16.f * Scale, Top + 13.f * Scale);
        Label(FString::Printf(TEXT("%.1fs"), Now), White, X + 220.f * Scale, Top + 13.f * Scale);
    }

    TMap<FGuid, const AM2UnitMarker*> Visible;
    for (const AM2UnitMarker* Marker : GameMode.GetM2UnitMarkers())
    {
        if (IsValid(Marker) && Marker->IsPresentationEnabled() && Marker->IsObserverAuthorizedVisible())
        {
            Visible.Add(Marker->GetMemberId(), Marker);
        }
    }
    TMap<FGuid, FString> Codes;
    TArray<const AM2UnitMarker*> Units;
    for (const auto& Battalion : Snapshot.Battalions)
    {
        for (int32 Index = 0; Index < Battalion.Members.Num(); ++Index)
        {
            const FGuid Id = Battalion.Members[Index].Id;
            if (const AM2UnitMarker* Marker = Visible.FindRef(Id))
            {
                Codes.Add(Id, FString::Printf(TEXT("%s%d"),
                    Marker->GetTeam() == EUnitTeam::Vanguard ? TEXT("V") : TEXT("O"), Index + 1));
                Units.Add(Marker);
            }
        }
    }

    // Keep each unit's last real shot on screen long enough to follow the target.
    TMap<FGuid, const FM2CombatProjectileEvent*> LastShots;
    const auto& Shots = Combat->GetProjectileEvents();
    for (int32 I = Shots.Num() - 1; I >= 0 && Now - Shots[I].StepIndex * StepSeconds <= 1.f; --I)
    {
        if (!LastShots.Contains(Shots[I].ShooterId)) LastShots.Add(Shots[I].ShooterId, &Shots[I]);
    }
    // Avoid obscuring an adjacent unit, including one from the other team.
    TMap<FGuid, FVector2D> Points;
    TArray<FVector2D, TInlineAllocator<12>> Labels;
    for (const AM2UnitMarker* Marker : Units)
    {
        FVector2D Screen;
        if (PC->ProjectWorldLocationToScreen(Marker->GetActorLocation(), Screen))
        {
            Points.Add(Marker->GetMemberId(), Screen);
        }
    }
    auto IsFree = [&Points, &Labels, Scale](const FVector2D& Center)
    {
        for (const auto& Entry : Points)
        {
            if (FMath::Abs(Entry.Value.X - Center.X) < 21.f * Scale &&
                FMath::Abs(Entry.Value.Y - Center.Y) < 17.f * Scale) return false;
        }
        return !Labels.ContainsByPredicate([&Center, Scale](const FVector2D& Other)
        {
            return FMath::Abs(Other.X - Center.X) < 28.f * Scale &&
                FMath::Abs(Other.Y - Center.Y) < 21.f * Scale;
        });
    };
    float Y = Top + 43.f * Scale;
    EUnitTeam LastTeam = EUnitTeam::Neutral;
    for (const AM2UnitMarker* Marker : Units)
    {
        const FGuid Id = Marker->GetMemberId();
        const FString& Code = Codes.FindChecked(Id);
        const bool bVanguard = Marker->GetTeam() == EUnitTeam::Vanguard;
        const FLinearColor TeamColor = bVanguard ? FLinearColor(.22f, .71f, 1.f) : FLinearColor(1.f, .39f, .17f);
        const auto* State = Suppression->GetUnitState(Id);
        const bool bActive = State && (State->State == EM2PressureState::Disengaging ||
            State->State == EM2PressureState::Reorganizing);
        const auto* Shot = LastShots.FindRef(Id);
        if (const FVector2D* Screen = Points.Find(Id))
        {
            const float Offset = bVanguard ? 19.f : -25.f;
            FVector2D Center = *Screen + FVector2D(0, Offset) * Scale;
            for (const FVector2D& Delta : {FVector2D(0, Offset), FVector2D(26, 0), FVector2D(-26, 0),
                FVector2D(26, Offset), FVector2D(-26, Offset), FVector2D(0, -Offset), FVector2D(0, 2 * Offset)})
            {
                const FVector2D Candidate = *Screen + Delta * Scale;
                if (IsFree(Candidate))
                {
                    Center = Candidate;
                    break;
                }
            }
            Labels.Add(Center);
            if (Center.X != Screen->X || FMath::Abs(Center.Y - Screen->Y) > 26.f * Scale)
                DrawLine(Screen->X, Screen->Y, Center.X, Center.Y, TeamColor, Scale);
            const float Left = Center.X - 13.f * Scale;
            const float Base = Center.Y - 9.f * Scale;
            DrawRect(Navy, Left, Base, 26.f * Scale, 19.f * Scale);
            DrawRect(bActive ? Highlight : TeamColor, Left, Base, 26.f * Scale, 2.f * Scale);
            Label(Code, TeamColor, Left + 5.f * Scale, Base + 2.f * Scale, .88f);
        }
        if (!bShowRoster) continue;
        if (Marker->GetTeam() != LastTeam)
        {
            DrawRect(FLinearColor(.038f, .058f, .077f), X, Y, Width, 28.f * Scale);
            Label(bVanguard ? TEXT("VANGUARD") : TEXT("OPPOSITION"), TeamColor, X + 16.f * Scale, Y + 5.f * Scale);
            Y += 34.f * Scale;
            LastTeam = Marker->GetTeam();
        }
        Label(Code, TeamColor, X + 16.f * Scale, Y);
        Label(WatchState(*Marker, State, Perception->GetObservation(Id)), bActive ? Highlight : White, X + 54.f * Scale, Y);
        if (Shot && Codes.Contains(Shot->PrimaryTargetId))
        {
            Label(FString::Printf(TEXT("%s > %s"), Shot->bSuppressiveFire ? TEXT("SUP") : TEXT("FIRE"),
                *Codes.FindChecked(Shot->PrimaryTargetId)), TeamColor, X + 198.f * Scale, Y, .89f);
        }
        Y += 28.f * Scale;
    }
    if (!bShowRoster) return;

    TArray<FWatchEvent> Events;
    const auto& Signals = Coordination->GetSignalRing();
    for (int32 I = Signals.Num() - 1; I >= 0 && Now - Signals[I].StepIndex * StepSeconds <= 12.f; --I)
    {
        const auto& Signal = Signals[I];
        // Each completed pair emits two directed signals. Only the shooter's
        // carries actual fire, and the roles may already have swapped this step.
        if (Signal.bPairCompletePreviousStep && Signal.bActualFireSupportPreviousStep &&
            Signal.D1ProjectileId.IsValid() && Codes.Contains(Signal.SourceMemberId) && Codes.Contains(Signal.ObserverId))
        {
            Events.Add({Signal.StepIndex - 1, FString::Printf(TEXT("%s covers %s moving"),
                *Codes.FindChecked(Signal.SourceMemberId), *Codes.FindChecked(Signal.ObserverId))});
        }
    }
    const auto& Pressure = Suppression->GetEvents();
    for (int32 I = Pressure.Num() - 1; I >= 0 && Now - Pressure[I].StepIndex * StepSeconds <= 12.f; --I)
    {
        const auto& Event = Pressure[I];
        if (Event.State == Event.PreviousState || !Codes.Contains(Event.MemberId)) continue;
        const TCHAR* Action = nullptr;
        switch (Event.State)
        {
        case EM2PressureState::Disengaging: Action = TEXT("starts withdrawal"); break;
        case EM2PressureState::Reorganizing: Action = TEXT("regroups in cover"); break;
        case EM2PressureState::Incapacitated: Action = TEXT("is down"); break;
        default: break;
        }
        if (Action) Events.Add({Event.StepIndex, Codes.FindChecked(Event.MemberId) + TEXT(" ") + Action});
    }
    Events.StableSort([](const FWatchEvent& A, const FWatchEvent& B) { return A.Step > B.Step; });
    Y += 7.f * Scale;
    Label(TEXT("RECENT EVENTS"), Highlight, X + 16.f * Scale, Y);
    Y += 28.f * Scale;
    if (Events.IsEmpty()) Label(TEXT("No recent events"), Soft, X + 16.f * Scale, Y, .92f);
    for (int32 Index = 0; Index < FMath::Min(Events.Num(), 4); ++Index)
    {
        Label(FString::Printf(TEXT("%.1fs"), Events[Index].Step * StepSeconds), Soft, X + 16.f * Scale, Y, .92f);
        Label(Events[Index].Description, White, X + 84.f * Scale, Y, .92f);
        Y += 26.f * Scale;
    }
    Label(TEXT("SUP = suppressive fire"), Soft, X + 16.f * Scale, Top + 638.f * Scale, .9f);
}
