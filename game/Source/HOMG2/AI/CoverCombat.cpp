#include "Combat/CombatBattle.h"

namespace
{
using EA=ECombatAction;
FVector CoverHeight(FVector P,float Z){P.Z+=Z;return P;}
double CoverRange(FVector A,FVector B){return FVector::Dist2D(A,B);}
}

FVector ACombatBattleSimulation::Destination(FCombatFighter& F) const
{
    if(F.Assignment.bGoal)return F.Assignment.Goal;
    if(F.Order.Active())return F.Order.Slot;
    return F.SearchUntil>0?F.SearchPoint:F.Foot;
}

bool ACombatBattleSimulation::HasUnfinishedTask(const FCombatFighter& F) const
{
    if(F.Assignment.bGoal)return CoverRange(F.Foot,F.Assignment.Goal)>165.;
    return F.Order.Active()?!(F.Order.bArrived || AtOrderedPosition(F)):
        F.SearchUntil>0 && CoverRange(F.SearchPoint,F.Foot)>155.;
}

void ACombatBattleSimulation::LetGo(FCombatFighter& F)
{
    if(F.AtCover())F.LastCover=F.Position;
    F.Position={};
    F.Path.Reset();
    F.NextPlan=0;
    F.NextCover=State.Time;
}

bool ACombatBattleSimulation::TakeCover(FCombatFighter& F,FVector Goal,ECoverMove Order)
{
    if(!MoveToCover(F,Goal,Order!=ECoverMove::Advance))return false;
    if(Order==ECoverMove::Withdraw)
    {
        F.RetreatUntil=State.Time+4.5f;
        SetAction(F,EA::Retreat);
    }
    return true;
}

// A surveyed standing step can be well beyond arm's reach. Once per
// reservation, find a tucked stance between the hide point and that step.
// Walk there under cover and keep it as the return point for later bursts.
bool ACombatBattleSimulation::ApproachCorner(FCombatFighter& F)
{
    auto& P=F.Position;
    auto& M=F.Mind;
    const auto& Spec=State.Rules.Decisions;
    const float Now=State.Time;
    const double Distance=CoverRange(P.Hide,P.Fire);
    if(P.bAdjusted || Distance<50. || !F.AtCover() || F.Crouch<.9f || F.Kit.IsHeavy() ||
       F.bDressing || F.Health<20.f || F.Stamina<15.f || F.Pressure.Pinned(Now) ||
       Now<M.NextBlind || Spec.BlindFireChance<=0.f || Now-P.Watch.Stamp>3.5f)return false;
    const auto& Map=RoutesRef();
    const FCombatWeaponSystem Gun{State,RoutesRef(),*this,Witnesses,bTrace};
    const FVector Aim=CoverHeight(P.Watch.Last,126.);
    const FVector Along=(P.Fire-P.Hide).GetSafeNormal2D();
    const FVector Forward=(Aim-P.Hide).GetSafeNormal2D();
    const double Lateral=Along.Dot(FVector(-Forward.Y,Forward.X,0));
    if(FMath::Abs(Lateral)<.36)return false;
    const int Side=Lateral>0.?1:-1;
    for(double Offset=10.;Offset<Distance && Offset<=155.;Offset+=10.)
    {
        const FVector To=Map.Ground(P.Hide+Along*Offset);
        if(FMath::Abs(To.Z-P.Hide.Z)>18. || Map.Road(To) || !Map.Sheltered(To,P.Watch.Last) ||
           !Map.CanPass(P.Hide,To))break;
        const FVector Axis=(Aim-To).GetSafeNormal2D();
        if(!Gun.HandFireClear(F,To,Axis,Aim,Side))continue;
        const FVector Head=CoverHeight(To,101.)+FVector(-Axis.Y,Axis.X,0.)*(Side*16.);
        if(Map.Sees(Head,Aim) || !Map.CanPass(To,P.Fire) || !SafeLeg(F,P.Hide,To,true))break;
        if(F.Order.Attacking() && InAttackArea(F.Order,P.Hide) && !InAttackArea(F.Order,To))break;
        if(State.Units.ContainsByPredicate([&](const auto& U){
            return U.Id!=F.Id && !U.bDead && (CoverRange(U.Foot,To)<145. ||
                (U.Team==F.Team && U.Position.Valid() && CoverRange(U.Position.Hide,To)<210.));
        }))break;
        if(M.Cadence.FRand()>=FMath::Min(1.f,Spec.BlindFireChance+.13f))
        {
            M.NextBlind=Now+1.f;
            break;
        }
        P.Hide=To;
        P.bAdjusted=true;
        P.bReady=false;
        F.Path={To}; F.Step=0; F.FinalGoal=To;
        F.TuckUntil=Now+.12f;
        F.ExposeUntil=Now+1.8f;
        M.BlindSlot=P.Slot;
        M.BlindUntil=Now+M.Cadence.FRandRange(2.25f,3.65f);
        M.NextBlind=M.BlindUntil+M.Cadence.FRandRange(.95f,2.15f);
        SetAction(F,EA::Retract);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("corner_step %.2f %d %d side=%d cm=%.0f"),Now,F.Id,P.Slot,Side,Offset);
        return true;
    }
    return false;
}

bool ACombatBattleSimulation::StartPeek(FCombatFighter& F)
{
    auto& P=F.Position;
    double Best=1.e20;
    bool Found=false;
    for (const auto& Track:F.Mind.Tracks)
    {
        const auto& C=Track.Report;
        const float Age=State.Time-C.Stamp;
        if(C.Enemy<0 || !C.bVisual || Age>8.f)continue;
        if(State.Time<Track.ReadyAt)continue;
        const bool Screened=Obscuration(CoverHeight(P.Hide,145.),CoverHeight(C.Last,146.))>=FCombatSmoke::BlockThreshold;
        if(Age>4.3f && !Screened)continue;
        // Do not use an invisible enemy's current location as a target.
        const double D=CoverRange(P.Hide,C.Last);
        const bool Close=D<=FCombatPressure::CloseRange && Age<1.f;
        const double Value=D*.17+Age*720.-(F.Target==C.Enemy?640.:0.)
            -(Close?10000.:InAttackArea(F.Order,C.Last)?2050.:0.);
        if (Value>=Best || D<130. || !RoutesRef().Sheltered(P.Hide,C.Last))continue;
        FVector Step;
        if(P.Slot==FCombatPosition::LocalSlot)
        {
            Step=P.Hide;
            if(!RoutesRef().Sees(CoverHeight(Step,145.),CoverHeight(C.Last,146.)))continue;
        }
        else if(!RoutesRef().FireStep(P.Slot,C.Last,Step))continue;
        if(RoutesRef().CrossesRoad(P.Hide,Step) || !RoutesRef().CanPass(P.Hide,Step))continue;
        bool Occupied=false;
        for (const auto& O:State.Units)
        {
            if(O.Id==F.Id || !O.Active())continue;
            if (CoverRange(O.Foot,Step)<(RoutesRef().IsIndoor(Step)?112.:210.) ||
                (O.Team==F.Team && O.Position.Valid() && CoverRange(O.Position.Fire,Step)<(RoutesRef().IsIndoor(Step)?172.:306.)))
            { Occupied=true;break; }
        }
        if(Occupied||!FriendlyClear(F,CoverHeight(Step,145),CoverHeight(C.Last,146)))continue;
        P.Fire=Step;P.Watch=C;Best=Value;Found=true;
    }
    if(!Found)
    {
        // A smoke-covered approach can outlast the initial report. Observe
        // the old lane from the new wall, without refreshing its timestamp
        // or firing at a stale position. Wait for our screen to clear first.
        const auto& Map=RoutesRef();
        FVector Step;
        if(!P.Watch.bVisual || P.Watch.Enemy<0 || State.Time-P.Watch.Stamp>30.f ||
            State.Time<F.NextShot || State.Time<F.TuckUntil || F.Suppression>32.f ||
            !Map.Sheltered(P.Hide,P.Watch.Last) || !Map.FireStep(P.Slot,P.Watch.Last,Step) ||
            CoverRange(P.Hide,Step)>FCombatPosition::MaxPeek || Map.CrossesRoad(P.Hide,Step) ||
            !Map.CanPass(P.Hide,Step) || !FriendlyClear(F,CoverHeight(Step,145.),CoverHeight(P.Watch.Last,145.)))return false;
        if(Obscuration(CoverHeight(Step,145.),CoverHeight(P.Watch.Last,145.))>=FCombatSmoke::BlockThreshold)
        {
            F.NextBound=FMath::Max(F.NextBound,State.Time+.85f);
            F.NextShot=State.Time+.46f;
            SetAction(F,EA::Hide);return true;
        }
        P.Fire=Step;
    }
    F.AimPoint=P.Watch.Last;
    if(Found && ApproachCorner(F))return true;
    if(CoverRange(P.Hide,P.Fire)>FCombatPosition::MaxPeek)return false;
    F.Path={P.Fire}; F.Step=0; F.FinalGoal=P.Fire;
    F.ExposeUntil=State.Time+1.85f;
    SetAction(F,EA::Peek);
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("peek %.2f %d %d %.2f %.2f %.2f"),State.Time,F.Id,P.Slot,
        CoverRange(P.Hide,P.Fire)*.01,P.Watch.Last.X*.01,P.Watch.Last.Y*.01);
    return true;
}

void ACombatBattleSimulation::PullBack(FCombatFighter& F)
{
    F.Burst=0;
    const bool RaisedShot=F.Body.HandOnly();
    F.Body.Weapon=EWeaponPosture::Ready;
    F.Body.Intent=EFireIntent::Direct;
    F.bDirectRoomFire=false;
    auto& Rhythm=F.Mind.Cadence;
    float Pause=Rhythm.FRandRange(F.Kit.Weapon.PauseMin,F.Kit.Weapon.PauseMax)*(1.5f-F.Mind.Discipline);
    if(RaisedShot)Pause=Rhythm.FRandRange(.52f,1.38f)*F.Mind.Patience;
    else if(F.Ammo<F.Kit.Capacity()/3 && F.SpareMagazines==0)Pause=FMath::Max(Pause,Rhythm.FRandRange(.9f,1.5f));
    else if(F.Assignment.bCovering)Pause=FMath::Max(Pause,Rhythm.FRandRange(.4f,1.05f));
    if(F.Firing() && F.BurstRangeCm>FCombatPressure::CloseRange && Rhythm.FRand()<.24f)
        Pause+=Rhythm.FRandRange(.25f,.76f)*F.Mind.Patience;
    F.NextShot=State.Time+Pause;
    if(!F.Position.Valid())
    {
        F.Path.Reset();
        SetAction(F,EA::Look);
        return;
    }
    if(RaisedShot && F.AtCover())
    {
        F.TuckUntil=State.Time+Rhythm.FRandRange(.52f,.91f);
        F.Path.Reset(); SetAction(F,EA::Hide); return;
    }
    F.Path={F.Position.Hide}; F.Step=0; F.FinalGoal=F.Position.Hide;
    F.TuckUntil=State.Time+Rhythm.FRandRange(.38f,.78f);
    F.ExposeUntil=State.Time+1.8f;
    SetAction(F,EA::Retract);
}

bool ACombatBattleSimulation::HandleCover(FCombatFighter& F,FVector Goal)
{
    auto& P=F.Position;
    auto& Q=State.Squads[F.Squad];
    if(!P.Valid())return false;
    if(F.Firing()) return true;
    if(F.Action==EA::Retract)
    {
        if(!F.AtCover() || State.Time<F.TuckUntil)
        {
            if(State.Time<F.ExposeUntil) return true;
            LetGo(F);return false;
        }
        F.Foot=P.Hide;
        const bool Protected=RoutesRef().Sheltered(F.Foot,P.Watch.Last);
        if(!Protected)
        {
            // A newly raised crater rim can expose a previously safe stance.
            // Give up this slot and seek another before the next peek.
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("cover_lost %.2f %d %d"),State.Time,F.Id,P.Slot);
            F.bSheltered=false;
            F.BlockedAt=P.Hide;
            F.AvoidUntil=State.Time+3.f;
            LetGo(F);
            SetAction(F,EA::Look);
            return false;
        }
        if(bTrace && P.bReady)UE_LOG(LogCombat,Display,TEXT("tucked %.2f %d %d %d %.2f"),
            State.Time,F.Id,P.Slot,Protected,F.Crouch);
        P.bReady=true;
        SetAction(F,EA::Hide);
    }
    if(F.Exposing())
    {
        F.AimPoint=P.Watch.Last;
        if (State.Time>=F.ExposeUntil || F.Suppression>State.Rules.Decisions.PeekDown)
        {
            PullBack(F);return true;
        }
        if(F.Action==EA::Peek)
        {
            if(CoverRange(F.Foot,P.Fire)>10. || F.Crouch>.04f)return true;
            SetAction(F,EA::Aim);
            F.AimFrom=State.Time;
            return true;
        }
        if(State.Time-F.AimFrom<.17f+.0015f*F.Suppression)return true;
        // A new visual can replace the last observation only while the original
        // hide point still protects against the new direction.
        if(F.Target>=0 && F.Seen.bVisual && ClearShot(F,State.Units[F.Target]) && RoutesRef().Sheltered(P.Hide,F.Seen.Last))
        {
            P.Watch=F.Seen;
            F.AimPoint=P.Watch.Last;
        }
        if(State.Time-P.Watch.Stamp>State.Rules.Decisions.MemorySeconds)
        {
            if(State.Time-F.AimFrom>.68f)PullBack(F);
            return true;
        }
        const FVector Start=CoverHeight(F.Foot,145.), End=CoverHeight(P.Watch.Last,146.);
        if(F.Ammo<F.Kit.MinBurst() || !RoutesRef().Sees(Start,End) || !FriendlyClear(F,Start,End) ||
            !RoutesRef().Sheltered(P.Hide,P.Watch.Last))
        {
            PullBack(F);return true;
        }
        F.BurstTarget=P.Watch;
        StartBurst(F,!F.Kit.IsHeavy() && F.Target==P.Watch.Enemy && !F.Assignment.bCovering?EA::Shoot:EA::CoverFire);
        return true;
    }
    if(!F.AtCover())
    {
        if(!F.HasRoute() || State.Time>=F.NextPlan)
        {
            F.BlockedAt=P.Hide;
            F.AvoidUntil=State.Time+6.5f;
            LetGo(F);
            F.NextCover=State.Time+.45f;
            return false;
        }
        return true;
    }
    if(!P.bReady)
    {
        F.Foot=P.Hide;
        P.bReady=true;
        F.LastCover=P;
        F.Arrival=State.Time;
        F.Path.Reset();
        F.TuckUntil=State.Time+State.Rng().FRandRange(.45f,1.08f);
        const auto& Spec=State.Rules.Decisions;
        const float Dwell=!F.Pressure.bLocalDanger && !F.bOverwatch?Spec.CoverCommit:
            F.Order.Active()?State.Rng().FRandRange(2.4f,4.2f):
            Spec.CoverDwell*F.Mind.Patience*(F.Assignment.bCovering?1.9f:1.f);
        F.NextBound=State.Time+FMath::Max(Spec.CoverCommit,Dwell);
        if(F.Action==EA::Retreat)F.NextBound=State.Time+Spec.CoverSettle;
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("arrived %.2f %d %d %d"),State.Time,F.Id,P.Slot,RoutesRef().Sheltered(F.Foot,P.Watch.Last));
    }
    if (State.Time<F.TuckUntil){SetAction(F,EA::Hide);return true;}
    const bool Here=!HasUnfinishedTask(F);
    if(!RoutesRef().Sheltered(P.Hide,P.Watch.Last))
    {
        F.BlockedAt=P.Hide; F.AvoidUntil=State.Time+5.f;
        LetGo(F); F.LastCover={};
        return MoveToCover(F,Goal,true);
    }
    if(F.Strike.Active() && !F.bDressing && !F.Pressure.Pinned(State.Time))
    {
        if(TryPlayerStrike(F))return true;
        if(F.Strike.Active() && State.Time>=F.NextCover && State.Time-F.Arrival>1.f &&
            (F.Strike.Lane==ERocketCheck::Blocked || !P.Protects(RoutesRef(),F.Foot,*F.Strike.Target)) &&
            MoveToCover(F,Goal,true))return true;
        if(F.Strike.Active() && F.Strike.Lane==ERocketCheck::Clear && !F.Pressure.bLocalDanger)
        {SetAction(F,EA::Hide);return true;}
    }
    // A safe bound under a teammate's fire takes precedence over starting
    // another burst. Keep the usual checks for danger, orders and path risk.
    const bool Manoeuvre=!Here && F.Assignment.bCanMove && !F.Assignment.bCovering &&
        F.Assignment.Phase==EBattlePhase::Manoeuvre && CanBound(F) && HasLocalSupport(F);
    if(Manoeuvre && TryCoveredAdvance(F,Goal))return true;
    if(TryShelteredShot(F) || (!F.Mind.bVisible && TrySupportBurst(F)))return true;
    if(F.Ammo<F.Kit.MinBurst() || (F.bDressing && State.Time-F.LastHit>1.5f) || F.Suppression>58 || F.Stamina<12)
        return false;
    const bool Disengaged=!F.Pressure.bLocalDanger && State.Time-F.LastShot>3.3f && State.Time-F.LastIncoming>3.f;
    const bool Unsafe=State.Time-F.Seen.Stamp<1.8f && !F.bSheltered &&
        (State.Time-F.LastIncoming<1.f || (F.Target>=0 && State.Time-F.Arrival>2.4f));
    if(P.Watch.bVisual && (F.Order.Attacking()?InAttackArea(F.Order,P.Watch.Last):
        F.Assignment.bCovering || CoverRange(F.Foot,P.Watch.Last)<2200.) &&
        State.Time-P.Watch.Stamp<27.f && State.Time-F.Arrival<18.f && State.Time>=F.NextShot &&
        StartPeek(F))return true;
    if(Unsafe && State.Time>=F.NextCover && TakeCover(F,Goal,ECoverMove::Scatter))return true;
    if(F.Order.bClearing && F.Seen.bVisual && State.Time>=F.NextCover &&
       State.Time-F.Arrival>1.7f && State.Time-F.LastShot>3.5f && State.Time>=F.NextShot)
    {
        if(StartPeek(F))return true;
        if(MoveToCover(F,Goal,true))return true;
    }
    // A ready heavy covering a teammate can use a squad sighting without
    // crossing the street for a personal view. Use the existing protected
    // firing step and retain all normal exposure and withdrawal checks.
    if(F.Kit.Rounds>1 && !F.bDressing && !F.Pressure.Pinned(State.Time) &&
       State.Time>=F.NextShot && State.Time>=F.NextThrow && F.Suppression<38 && F.Health>=22 &&
       F.Stamina>=19.f && Q.Helper!=F.Id && !Q.bWithdrawing &&
       State.Time-Q.Radio.Stamp<4.2f && StartPeek(F))return true;
    if(!Here && !F.bOverwatch && !Q.bWithdrawing)
    {
        if(Disengaged && State.Time>=F.Pressure.PauseUntil && State.Time>=F.Pressure.RegroupUntil && State.Time>=F.NextBound)
        {
            if(MoveToCover(F,Goal,false))return true;
        }
        if(!Disengaged && !Manoeuvre && TryCoveredAdvance(F,Goal))return true;
    }
    if(State.Time>=F.NextShot && State.Time-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds && F.Suppression<State.Rules.Decisions.PeekUp)
    {
        if(StartPeek(F))return true;
        // A nearby low wall can block the barrel even when the eyes clear
        // it. A failed peek must not lock the last pair in this slot forever.
        if(F.Target>=0 && F.Seen.bVisual && State.Time-F.LastShot>9.f &&
           State.Time-F.LastIncoming>4.f && State.Time-F.Arrival>State.Rules.Decisions.CoverSettle && F.Suppression<18.f &&
           VisibleLine(CoverHeight(F.Foot,145.),CoverHeight(F.Seen.Last,State.Units[F.Target].HeadHeight()-7.)))
        {
            if(State.Time>=F.NextCover && MoveToCover(F,Goal,true))return true;
        }
        if(Here && F.Order.bClearing && InAttackArea(F.Order,F.Seen.Last) &&
           F.Seen.bVisual && State.Time>=F.NextCover && CanBound(F) &&
           TakeCover(F,Goal,ECoverMove::Scatter))return true;
        F.NextShot=State.Time+State.Rng().FRandRange(.33f,.73f);
    }
    SetAction(F,Here && Disengaged?GuardAction(F):EA::Hide);
    return true;
}
