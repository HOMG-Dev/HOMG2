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
    // while the other group covers. SafeLeg still rejects exposed paths.
    if(!Cautious && F.Assignment.bCanMove && State.Time-F.LastIncoming>4.f &&
       Gap2D(F.Foot,F.Seen.Last)>6000.)return true;
    return F.Assignment.bCanMove && (HasLocalSupport(F) || F.Assignment.Phase==EBattlePhase::Manoeuvre);
}

bool ACombatBattleSimulation::SafeLeg(const FCombatFighter& F,FVector Start,FVector End,bool SeekingCover) const
{
    const bool Moving=F.Order.Kind==ECombatOrder::Move;
    const bool Supported=!SeekingCover && F.Assignment.bCanMove && HasLocalSupport(F);
    // Check actual observed positions, including the flanks. A target behind a
    // wall doesn't veto a protected leg on this side of it.
    for(const auto& C:State.Squads[F.Squad].Contacts)
    {
        if(!C.bVisual || State.Time-C.Stamp>(Moving?4.5f:3.f))continue;
        const FVector Nearest=FMath::ClosestPointOnSegment(C.Last,Start,End);
        const double Gap=Gap2D(Nearest,C.Last);
        const FVector Eye=C.Last+FVector(0,0,145);
        if(Gap<FCombatPressure::CloseRange && Gap+25.<Gap2D(Start,C.Last) &&
           VisibleLine(Nearest+FVector(0,0,135),Eye))return false;
        if(SeekingCover)
        {
            if(State.Time<F.Pressure.CrossfireUntil && Gap2D(End,C.Last)<5000. &&
               VisibleLine(End+FVector(0,0,105),Eye))return false;
            continue;
        }
        const FVector Mid=(Start+End)*.5;
        const bool Guarded=RoutesRef().Sheltered(End,C.Last);
        // A cover-to-cover move needs actual cover at its far end. Without
        // local fire support only genuinely screened legs are acceptable.
        const bool Distant=Gap>(Moving?9000.:4500.);
        if(!Moving && Distant && Supported)continue;
        const bool ExposedStep=Moving && Distant && Supported && !RoutesRef().Road(End);
        if(!Guarded && !ExposedStep &&
            VisibleLine(End+FVector(0,0,126),Eye))return false;
        if((!Supported || (Moving && (Gap<3000. || RoutesRef().Road(Mid)))) &&
           VisibleLine(Mid+FVector(0,0,130),Eye))return false;
    }
    return true;
}

bool ACombatBattleSimulation::TryCoveredAdvance(FCombatFighter& F,FVector Goal)
{
    if(!CanBound(F))return false;
    const bool Moving=F.Order.Kind==ECombatOrder::Move;
    // Always prefer the next piece of real cover. If no slot is available,
    // probe only a short, screened part of the route and reassess at its end.
    if(!AssignPath(F,Goal,true))return false;
    // Use the next bend of a reachable path. Straight-line progress can leave
    // a whole group selecting both ends of the same fence over and over.
    const double LookAhead=Moving?700.:Gap2D(F.Foot,F.Seen.Last)>6000.?3000.:1150.;
    FVector Aim=F.Foot;
    double RemainingPath=LookAhead;
    for(const FVector& P:F.Path)
    {
        const double D=Gap2D(Aim,P);
        if(D>RemainingPath){Aim+=(P-Aim).GetSafeNormal2D()*RemainingPath;break;}
        Aim=P;
        RemainingPath-=D;
    }
    TArray<FVector> Route=MoveTemp(F.Path);
    if(TakeCover(F,Aim,ECoverMove::Advance))return true;
    F.Path=MoveTemp(Route);
    F.Step=0;
    F.NextBound=State.Time+1.2f;
    const double Budget=Moving?450.:HasLocalSupport(F)?1310.:825.;
    double Left=Budget;
    FVector From=F.Foot;
    int32 Count=0;
    for(FVector& Waypoint:F.Path)
    {
        const double D=Gap2D(From,Waypoint);
        if(D>Left)Waypoint=RoutesRef().Ground(From+(Waypoint-From).GetSafeNormal2D()*Left);
        if(!SafeLeg(F,From,Waypoint,false))break;
        From=Waypoint;
        ++Count;
        Left-=D;
        if(Left<15.)break;
    }
    const auto ReturnsToCover=[&](FVector P)
    {
        return Gap2D(P,Goal)>300. && ((State.Time<F.AvoidUntil && Gap2D(P,F.BlockedAt)<330.) ||
            (State.Time-F.Pressure.LeftShelter<13.f && Gap2D(P,F.Pressure.LastShelter)<430.));
    };
    if(!Count || Gap2D(From,F.Foot)<45. || RoutesRef().Road(From) ||
       ReturnsToCover(From) || Gap2D(From,Aim)>Gap2D(F.Foot,Aim)+115.)
    {
        // A shortest route commonly cuts across the street. Prefer a short
        // sheltered detour that moves us forward without exposing the squad.
        F.Path.Reset();
        double Best=0.;
        const double Remaining=Gap2D(F.Foot,Aim);
        for(const auto& N:RoutesRef().Nodes)
        {
            if(N.Nearby.IsEmpty() || N.bRoad)continue;
            const double D=Gap2D(N.Foot,F.Foot);
            if(D<150. || D>Budget || ReturnsToCover(N.Foot))continue;
            const double Gain=Remaining-Gap2D(N.Foot,Aim);
            if(Gain<85. || Gain-D*.12<=Best)continue;
            if(State.Units.ContainsByPredicate([&](const auto& O)
            {
                return O.Active() && O.Id!=F.Id && O.Team==F.Team &&
                    (Gap2D(O.Foot,N.Foot)<310. || (O.HasRoute() && Gap2D(O.FinalGoal,N.Foot)<260.));
            }))continue;
            if(!RoutesRef().CanPass(F.Foot,N.Foot) || !SafeLeg(F,F.Foot,N.Foot,false))continue;
            From=N.Foot;
            Best=Gain-D*.12;
        }
        if(Best<=0.)return false;
        F.Path.Add(From);
        F.Step=0;
    }
    else F.Path.SetNum(Count,EAllowShrinking::No);
    if(F.AtCover())F.Pressure.LeaveShelter(F.Position.Hide,State.Time);
    F.Position={};
    F.FinalGoal=From;
    F.BoundUntil=State.Time+float(Budget/145.)+.6f;
    F.NextBound=State.Time+(Moving?5.4f:4.2f);
    F.NextCover=State.Time+1.8f;
    SetAction(F,ECombatAction::Bound);
    return true;
}

bool ACombatBattleSimulation::HoldUnderFire(FCombatFighter& F,FVector Goal)
{
    using Action=ECombatAction;
    const bool Pinned=F.Pressure.Pinned(State.Time);
    const bool Incoming=State.Time-F.LastIncoming<2.5f;
    const bool Visual=State.Units.IsValidIndex(F.Target) && F.Seen.bVisual && F.Target==F.Seen.Enemy &&
        State.Units[F.Target].Active() && State.Time-F.Seen.Stamp<.25f;
    const bool Close=Visual && Gap2D(F.Foot,F.Seen.Last)<=FCombatPressure::CloseRange;
    const bool Here=!HasUnfinishedTask(F);
    if(F.Position.Valid())return false;

    // No exposed dash is allowed to continue on the strength of an old path.
    if(F.BoundUntil>0)
    {
        const bool Dangerous=Incoming && (F.bIncomingHit || F.IncomingRounds>=3 || F.Order.Kind==ECombatOrder::Move);
        const bool Lateral=F.Action==Action::Bound && !F.Order.Active() && F.HasRoute() &&
            Gap2D(F.FinalGoal,F.Foot)<=430. && Gap2D(F.FinalGoal,F.Seen.Last)>=Gap2D(F.Foot,F.Seen.Last);
        if(F.Action==Action::Bound && F.HasRoute() && State.Time<F.BoundUntil &&
           (!Visual || Gap2D(F.Foot,F.Seen.Last)>(F.Order.Kind==ECombatOrder::Move?9000.:4500.) || Lateral) &&
           !Dangerous && !Pinned && F.Suppression<30.)return true;
        F.BoundUntil=0;
        F.Path.Reset();
        F.Pressure.HoldUntil=State.Time+(F.Order.Kind==ECombatOrder::Move?2.2f:1.35f);
        F.NextBound=FMath::Max(F.NextBound,F.Pressure.HoldUntil);
        if(!Pinned && !Incoming)F.NextCover=State.Time+.6f;
    }
    const bool Local=Visual || Pinned || Incoming || State.Time-F.Pressure.LastVisual<2.2f;
    if(State.Time>=F.NextCover && Local && (!F.bSheltered || Visual))
    {
        if(!Here && !Incoming && !Pinned && Gap2D(F.Foot,F.Seen.Last)>6000. &&
           TryCoveredAdvance(F,Goal))return true;
        if(State.Time-F.Seen.Stamp<9.f && TakeCover(F,Goal,ECoverMove::Scatter))return true;
    }

    F.Path.Reset();
    F.Move=FVector::ZeroVector;
    if(F.Ammo<F.Kit.MinBurst())return HandleSupplies(F);
    // If cut off from cover, stop and defend the current position. Only a
    // fresh, clear sighting can start a burst. Never advance on a sound here.
    // A clear shot still matters after the search for nearby hard cover
    // fails. Stop and crouch before defending an exposed position.
    // Low-health survivors cannot bound. On a quiet, repeated sighting
    // across low cover, keep the existing aim briefly instead of immediately
    // ducking below eye height again. A shot still needs a fresh visual.
    const bool Watch=!F.Order.Active() && !Pinned && F.Health<32.f &&
        State.Time-F.LastShot>12.f && State.Time-F.LastIncoming>5.f && F.Suppression<18.f &&
        State.Time-F.Pressure.LastVisual<2.5f && F.Seen.bVisual && !RoutesRef().Road(F.Foot);
    const bool Raising=F.Action==Action::Aim && State.Time-F.AimFrom<(Watch?2.5f:.75f);
    const bool Settled=State.Time-F.LastTransit>1.6f && State.Time-F.LastShot>3.5f && (F.Crouch>.67f || Raising);
    if(Visual && Settled && !Incoming && F.Suppression<18.f && State.Time>=F.NextShot &&
       State.Time-F.LastShot>6.f && !ClearShot(F,State.Units[F.Target]) && !RoutesRef().Road(F.Foot))
    {
        const FVector Start=F.Foot+FVector(0,0,145);
        const FVector End=F.Seen.Last+FVector(0,0,State.Units[F.Target].HeadHeight()-7.);
        if(VisibleLine(Start,End) && FriendlyClear(F,Start,End))
        {
            if(!Raising)F.AimFrom=State.Time;
            SetAction(F,Action::Aim);
            return true;
        }
    }
    const bool Emergency=Close || F.Assignment.bCovering || F.Body.Prone>.8f || State.Time<F.Pressure.CrossfireUntil ||
        (Visual && (Gap2D(F.Foot,F.Seen.Last)<2800. || Settled) && !RoutesRef().Road(F.Foot));
    if(Emergency && Visual && State.Time>=F.NextShot && F.Suppression<68 && State.Time>=F.StopUntil &&
       ClearShot(F,State.Units[F.Target]))
    {
        F.BurstTarget=F.Seen;
        F.AimPoint=F.Seen.Last;
        StartBurst(F,Action::Shoot);
        return true;
    }
    // A prolonged stalemate can leave two injured survivors able to
    // see each other's heads but unable to clear a low sill with the muzzle.
    // Allow one short, lateral step out of the road or off the blocked line.
    // Never move closer to the enemy, or override an order or incoming fire.
    if(!F.Order.Active() && Visual && !Pinned && !Incoming && !F.bDressing &&
       State.Time-F.LastTransit>9.f && State.Time-F.LastShot>16.f && State.Time-F.LastIncoming>12.f &&
       State.Time>=F.NextBound && F.Suppression<15.f && State.Time>=F.StopUntil)
    {
        const FVector Facing=(F.Seen.Last-F.Foot).GetSafeNormal2D();
        const FVector Side(-Facing.Y,Facing.X,0.);
        const FVector Aim=F.Seen.Last+FVector(0,0,State.Units[F.Target].HeadHeight()-7.);
        F.NextBound=State.Time+3.f;
        for(double D:{105.,165.,240.,330.,420.})for(double Sign:{1.,-1.})
        {
            const FVector P=RoutesRef().Ground(F.Foot+Side*(Sign*D)-Facing*24.);
            const FVector Eye=P+FVector(0,0,145.);
            if(RoutesRef().Road(P) || FMath::Abs(P.Z-F.Foot.Z)>42. ||
                (D>240. && !RoutesRef().Road(F.Foot)) ||
                !RoutesRef().CanPass(F.Foot,P) || !SafeLeg(F,F.Foot,P,true) ||
                !VisibleLine(Eye,Aim) || !FriendlyClear(F,Eye,Aim))continue;
            F.Path={P};F.Step=0;F.FinalGoal=P;
            F.BoundUntil=State.Time+1.9f;
            SetAction(F,Action::Bound);
            return true;
        }
    }
    if(Watch && (Visual || Raising) && (F.Action!=Action::Aim || Raising))
    {
        if(!Raising)F.AimFrom=State.Time;
        F.AimPoint=F.Seen.Last;
        SetAction(F,Action::Aim);
        return true;
    }
    if(F.bDressing && !Visual && !Incoming && State.Time-F.LastHit>1.5f)
    {
        F.ActionEnd=State.Time+2.55f;
        SetAction(F,Action::Bandage);
        return true;
    }
    if(!Here && TryCoveredAdvance(F,Goal))return true;
    SetAction(F,F.Suppression>45 || F.Stamina<12?Action::Recover:
        F.bSheltered?Action::Hide:Here && !Local?GuardAction(F):Action::Look);
    return true;
}
