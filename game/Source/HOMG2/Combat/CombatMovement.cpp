#include "Combat/CombatBattle.h"

namespace
{
double Gap2D(FVector A,FVector B){return FVector::Dist2D(A,B);}
}

bool ACombatBattleSimulation::HasLocalSupport(const FCombatFighter& F) const
{
    for(const auto& V:State.Vehicles)
        if(V.Active() && V.Spec.Team==F.Team && State.Time-V.LastShot<2.2f &&
            Gap2D(V.Aim,F.Seen.Last)<1850.)return true;
    // Only fire directed into the same sector counts. A burst on the other
    // side of town cannot authorise a crossing here.
    const FVector Toward=(F.Seen.Last-F.Foot).GetSafeNormal2D();
    for(const auto& Ally:State.Units)
    {
        if(!Ally.Active() || Ally.Team!=F.Team || Ally.Id==F.Id ||
           State.Time-Ally.LastShot>3.5f || Gap2D(Ally.Foot,F.Foot)>7200. ||
           Ally.Throwing() || Ally.Action==ECombatAction::Reload || Ally.Action==ECombatAction::Drag ||
           (Ally.Moving() && Ally.Action!=ECombatAction::Retract && Ally.Action!=ECombatAction::Peek) ||
           (!Ally.Position.Valid() && !Ally.Firing()))continue;
        if(Ally.BurstTarget.Enemy==F.Seen.Enemy ||
           (Ally.BurstTarget.Last-F.Foot).GetSafeNormal2D().Dot(Toward)>.88)return true;
    }
    return false;
}

bool ACombatBattleSimulation::CanBound(const FCombatFighter& F) const
{
    const auto& Q=State.Squads[F.Squad];
    const bool Cautious=F.Order.Kind==ECombatOrder::Move;
    if(F.Pressure.Pinned(State.Time) || State.Time<F.Pressure.PauseUntil || State.Time<F.Pressure.HoldUntil ||
       State.Time<F.Pressure.RegroupUntil || State.Time<F.NextBound ||
       State.Time-F.LastIncoming<(Cautious?3.4f:2.1f) || F.Suppression>(Cautious?18.f:25.f+10.f*F.Mind.Aggression) ||
       F.Health<(Cautious?43:32) || F.Organisation<(Cautious?55:40) || F.Stamina<25 ||
       F.bDressing || F.bOverwatch || Q.bWithdrawing || F.Ammo<F.Kit.MinBurst())return false;
    const bool Screened=Obscuration(F.Foot+FVector(0,0,120),F.Seen.Last+FVector(0,0,145))>=FCombatSmoke::BlockThreshold;
    if(F.Assignment.bCovering && F.bOverwatch)return false;
    if(Screened)return F.Assignment.bCanMove || (Q.ScreenGroup==F.Group && State.Time<Q.ScreenUntil);
    if(State.Time-F.Pressure.LastVisual>(Cautious?4.5f:3.f) && State.Time-F.LastThreat>2.4f)return true;
    // Units with no recent incoming fire may use a protected side route
    // while the other group covers. Departure still requires a safe lane.
    if(!Cautious && F.Assignment.bCanMove && State.Time-F.LastIncoming>4.f &&
       Gap2D(F.Foot,F.Seen.Last)>6000.)return true;
    return F.Assignment.bCanMove && (HasLocalSupport(F) || F.Assignment.Phase==EBattlePhase::Manoeuvre);
}

bool ACombatBattleSimulation::SafeLeg(const FCombatFighter& F,FVector Start,FVector End,bool SeekingCover) const
{
    // For short adjustments under local control (peeking, crawling and
    // sidestepping) there is no smoke reservation. A supporting burst
    // cannot turn an exposed destination into cover.
    const auto& Map=RoutesRef();
    const auto& Spec=State.Rules.Decisions;
    for(const auto& Track:F.Mind.Tracks)
    {
        const auto& C=Track.Report;
        if(State.Time<Track.ReadyAt || !C.bVisual || State.Time-C.Stamp>Spec.MemorySeconds)continue;
        const FVector Eye=C.Last+FVector(0,0,145);
        if(!Map.Sheltered(End,C.Last) && Map.Sees(End+FVector(0,0,105),Eye))return false;
        if(SeekingCover)continue;
        const int N=FMath::CeilToInt(Gap2D(Start,End)/85.);
        for(int I=1;I<N;++I)
            if(VisibleLine(Map.Ground(FMath::Lerp(Start,End,double(I)/N))+FVector(0,0,130),Eye))return false;
    }
    return true;
}

bool ACombatBattleSimulation::TryCoveredAdvance(FCombatFighter& F,FVector Goal)
{
    return CanBound(F) && MoveToCover(F,Goal,false);
}

bool ACombatBattleSimulation::HoldUnderFire(FCombatFighter& F,FVector Goal)
{
    if(F.Position.Valid() || F.Crossing.Busy())return false;
    // Visible room contacts were handled before movement. An exposed
    // fighter never gets a second, less restrictive route to the trigger.
    if(State.Time>=F.NextCover && MoveToCover(F,Goal,true))return true;
    F.Path.Reset();
    F.Move=FVector::ZeroVector;
    SetAction(F,ECombatAction::Hide);
    return true;
}
