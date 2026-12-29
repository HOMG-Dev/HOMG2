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
    F.Position={};
    F.Path.Reset();
    F.NextPlan=0;
    F.NextCover=State.Time;
}

bool ACombatBattleSimulation::TakeCover(FCombatFighter& F,FVector Goal,ECoverMove Order)
{
    const bool Advance=Order==ECoverMove::Advance;
    const bool Back=Order==ECoverMove::Withdraw;
    const FVector Threat=F.Seen.Last;
    const double Left=CoverRange(F.Foot,Goal);
    const bool Interior=RoutesRef().IsIndoor(F.Foot);
    const bool OnPoint=!HasUnfinishedTask(F);
    const bool MoveOrder=F.Order.Kind==ECombatOrder::Move;
    const bool Pinned=F.Pressure.Pinned(State.Time);
    const bool Distant=CoverRange(F.Foot,Threat)>6000.;
    const bool InRoad=RoutesRef().Road(F.Foot);
    const double Reach=Pinned?275.:Advance?(MoveOrder?695.:Interior?740.:Distant?3020.:1350.):
        Back?1160.:Interior?680.:MoveOrder?1200.:Distant?2060.:1560.;
    struct FChoice
    {
        int32 Slot;
        double Cost;
        bool bDirect;
        FVector Peek;
        bool bCanFire;
    };
    TArray<FChoice> Choices;
    TArray<int32> Nearby;
    State.Tactics.NearbyCover(F.Foot,Reach,Nearby);
    for(int J:Nearby)
    {
        const auto& N=RoutesRef().Cover[J];
        if(N.Surface.IsNone())continue;
        const FVector P=N.Foot;
        const double D=CoverRange(P,F.Foot);
        if(!Pinned && !Back && State.Time<F.AvoidUntil && CoverRange(P,F.BlockedAt)<(Interior?210.:340.))continue;
        const bool Returning=State.Time-F.Pressure.LeftShelter<13.f &&
            CoverRange(P,F.Pressure.LastShelter)<(Interior?210.:450.);
        if(Returning && !Back && !Pinned && (Advance || (!F.bIncomingHit && State.Time-F.LastIncoming>1.f)))continue;
        if(D>Reach || (J==F.Position.Slot) || (D<230. && (Advance||Back)))continue;
        const double Progress=Left-CoverRange(P,Goal);
        const double Gain=CoverRange(P,Threat)-CoverRange(F.Foot,Threat);
        const bool AtGoal=F.Order.Active()?CoverRange(P,Goal)<(Interior?190.:355.) &&
            (!F.Order.Attacking() || InAttackArea(F.Order,P)):CoverRange(P,Goal)<340.;
        // A defensive relocation must actually break contact, not advance
        // through a threat on the way to a flank or a different doorway.
        if(Pinned && (Advance || !F.Pressure.CanReachWhilePinned(P) || Gain< -20. ||
           (State.Time<F.Pressure.CrossfireUntil && D>175.)))continue;
        if(!Advance && !Back && !Pinned && Gain< -(MoveOrder?185.:445.) && CoverRange(P,Threat)<4250.)continue;
        if(!Advance && !Back && Distant && !Pinned && !OnPoint && State.Time-F.LastIncoming>2.f &&
           Progress< -165.)continue;
        if(!Advance && !Back && Distant && F.AtCover() && D>640. && State.Time-F.LastIncoming>1.f)continue;
        if (Advance && Progress<(AtGoal?40.:MoveOrder?115.:Interior?110.:Distant?565.:255.))continue;
        if(Advance && !AtGoal && D>650. && !RoutesRef().IsIndoor(P) &&
           Progress<D*.45)continue;
        if (!Back && !Advance && !AtGoal && !Pinned && Progress< -565. && State.Time-F.LastIncoming>1.f)continue;
        if (Back && Gain<230.)continue;
        if (!Back && OnPoint && !AtGoal && D>640.)continue;
        if (!Back && F.Order.bArrived && CoverRange(P,F.Order.Slot)>710.)continue;
        if (!Back && F.Order.Attacking() && OnPoint && !InAttackArea(F.Order,P) && State.Time-F.LastIncoming>1.5f)continue;
        if(!Interior && !AtGoal && CoverRange(P,Threat)<1800. && Gain<0.) continue;
        if (CoverRange(P,Threat)<(RoutesRef().IsIndoor(P)?535.:960.) && Gain<85.)continue;
        if (N.Normal.Dot((P-Threat).GetSafeNormal2D())<.06)continue;
        double Spacing=0.;
        bool Taken=false;
        for(const auto& O:State.Units)
        {
            if(O.Id==F.Id || !O.Active() || O.Team!=F.Team)continue;
            const double Limit=RoutesRef().IsIndoor(P)?221.:AtGoal?376.:594.;
            const double Gap=O.Position.Valid()?FMath::Min(CoverRange(P,O.Position.Hide),CoverRange(P,O.Position.Fire)):
                O.HasRoute()?CoverRange(P,O.FinalGoal):CoverRange(P,O.Foot);
            if(Gap<Limit || CoverRange(P,O.Foot)<Limit*.62){Taken=true;break;}
            Spacing+=FMath::Max(0.,Limit*1.58-Gap)*.9;
        }
        if(State.Squads.ContainsByPredicate([&](const auto& Q){
            return Q.Team==F.Team && Q.Evac.Slot>=0 && (CoverRange(P,Q.Evac.PatientSpot)<170. || CoverRange(P,Q.Evac.MedicSpot)<170.);
        }))continue;
        if(Taken || !RoutesRef().Sheltered(P,Threat))continue;
        const bool Direct=RoutesRef().CanPass(F.Foot,P);
        if(Pinned && !Direct)continue;
        // Never scatter across a road to change walls. A planned crossing
        // belongs to a supported advance or an evacuation.
        if(!Advance && !Back && !InRoad && D>390. &&
           (RoutesRef().Road((P+F.Foot)*.5) || RoutesRef().Road(FMath::Lerp(F.Foot,P,.33))))continue;
        double Cost=D*(Advance?(Distant?.52:.78):1.)+(Direct?0.:600.)+Spacing;
        if (Back)Cost-=Gain*.86;
        else if (Advance)Cost-=Progress*(Distant?1.13:.92);
        else Cost-=Progress*(Distant && !MoveOrder?.57:.17);
        if(!Advance && !Back && D>560.)Cost+=(D-560.)*.5;
        if(Advance && AtGoal)Cost-=545.;
        if(Advance && F.Assignment.bGoal)
            Cost+=FVector::Dist2D(P,FMath::ClosestPointOnSegment(P,F.Foot,F.Assignment.Goal))*.4;
        Cost+=190.*State.Tactics.PathRisk(F.Team,F.Foot,P,State.Time);
        if(N.Kind==FCombatCover::EKind::Window || N.Kind==FCombatCover::EKind::Low)
            Cost-=F.Assignment.bCovering?230.:63.;
        Choices.Add({J,Cost,Direct,P,false});
    }
    Choices.Sort([](const FChoice& A,const FChoice& B){return A.Cost<B.Cost;});
    if (Choices.Num()>32)Choices.SetNum(32,EAllowShrinking::No);
    // Prefer a nearby firing solution. A blind wall is still useful under fire.
    for(auto& C:Choices)
    {
        if (Back)break;
        C.bCanFire=RoutesRef().FireStep(C.Slot,Threat,C.Peek);
        if (C.bCanFire)
        {
            C.Cost-=Advance?485.:Pinned?45.:650.;
            for (const auto& Ally:State.Units)
                if (Ally.Team==F.Team && Ally.Id!=F.Id && Ally.Active() && Ally.Position.Valid() &&
                    CoverRange(C.Peek,Ally.Position.Fire)<(Interior?171.:334.)) C.Cost+=1800.;
        }
    }
    Choices.Sort([](const FChoice& A,const FChoice& B){return A.Cost<B.Cost;});
    for(const auto& C:Choices)
    {
        // A soldier already securing an area changes cover to gain a firing
        // lane, never just to approach the last known enemy location.
        if(OnPoint && F.Order.bClearing && !Back && !C.bCanFire && !Pinned &&
           State.Time-F.LastIncoming>1.5f)continue;
        const auto& N=RoutesRef().Cover[C.Slot];
        const double D=CoverRange(F.Foot,N.Foot);
        if(!C.bDirect)
        {
            if(!AssignPath(F,N.Foot,true))continue;
            double Detour=0.;
            FVector Prev=F.Foot;
            for(const FVector& P:F.Path){Detour+=CoverRange(Prev,P);Prev=P;}
            if (Detour>FMath::Min(Reach+60.,D*1.42+155.) || CoverRange(Prev,N.Foot)>10.){F.Path.Reset();continue;}
        }
        else
        {
            F.Path={N.Foot};F.Step=0;
            F.FinalGoal=N.Foot;
        }
        bool Safe=true;
        FVector From=F.Foot;
        for(const FVector& To:F.Path)
        {
            if(!SafeLeg(F,From,To,!Advance)){Safe=false;break;}
            From=To;
        }
        if(!Safe){F.Path.Reset();continue;}
        if(!Back && F.AtCover())F.Pressure.LeaveShelter(F.Position.Hide,State.Time);
        if(!Advance && State.Time-F.Pressure.LeftShelter<8.f && CoverRange(N.Foot,F.Pressure.LastShelter)<530.)
            F.Pressure.RegroupUntil=State.Time+12.f;
        F.Position={C.Slot,N.Foot,C.Peek,F.Seen,false};
        F.NextPlan=State.Time+FMath::Max(2.2f,float(D/(Advance?160.:240.))+1.55f);
        F.BoundUntil=0;
        F.NextCover=State.Time+1.4f;
        if(Back) F.RetreatUntil=State.Time+5.6f;
        SetAction(F,Back?EA::Retreat:Advance?EA::Bound:EA::GetCover);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("reserve %.2f %d %d %.2f %.2f %.1f %d %s %s"),
            State.Time,F.Id,C.Slot,N.Foot.X*.01,N.Foot.Y*.01,D*.01,C.bCanFire,*N.Surface.ToString(),F.Label());
        return true;
    }
    F.NextCover=State.Time+State.Rng().FRandRange(.62f,1.12f);
    return false;
}

bool ACombatBattleSimulation::StartPeek(FCombatFighter& F)
{
    auto& P=F.Position;
    const auto& Q=State.Squads[F.Squad];
    double Best=1.e20;
    bool Found=false;
    for (const auto& C:Q.Contacts)
    {
        const float Age=State.Time-C.Stamp;
        if(C.Enemy<0 || !C.bVisual || Age>8.f)continue;
        const auto& Track=F.Mind.Tracks[State.Units[C.Enemy].Number];
        if(State.Time<Track.ReadyAt || Track.Report.Enemy!=C.Enemy)continue;
        const bool Screened=Obscuration(CoverHeight(P.Hide,145.),CoverHeight(C.Last,146.))>=FCombatSmoke::BlockThreshold;
        if(Age>4.3f && !Screened)continue;
        // Do not use an invisible enemy's current location as a target.
        const double D=CoverRange(P.Hide,C.Last);
        const bool Close=D<=FCombatPressure::CloseRange && Age<1.f;
        const double Value=D*.17+Age*720.-(F.Target==C.Enemy?640.:0.)
            -(Close?10000.:InAttackArea(F.Order,C.Last)?2050.:0.);
        if (Value>=Best || D<130. || !RoutesRef().Sheltered(P.Hide,C.Last))continue;
        FVector Step;
        if (!RoutesRef().FireStep(P.Slot,C.Last,Step))continue;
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
    if(!Found)return false;
    F.AimPoint=P.Watch.Last;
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
    F.bDirectRoomFire=F.bDefensiveFire=false;
    F.NextShot=State.Time+State.Rng().FRandRange(F.Kit.Weapon.PauseMin,F.Kit.Weapon.PauseMax)+F.Suppression*.014f;
    if(!F.Position.Valid())
    {
        F.Path.Reset();
        SetAction(F,EA::Look);
        return;
    }
    if(RaisedShot && F.AtCover())
    {
        F.TuckUntil=State.Time+.82f;
        F.Path.Reset(); SetAction(F,EA::Hide); return;
    }
    F.Path={F.Position.Hide}; F.Step=0; F.FinalGoal=F.Position.Hide;
    F.TuckUntil=State.Time+.38f;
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
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("tucked %.2f %d %d %d %.2f"),
            State.Time,F.Id,P.Slot,Protected,F.Crouch);
        SetAction(F,EA::Hide);
    }
    if(F.Exposing())
    {
        F.AimPoint=P.Watch.Last;
        if (State.Time>=F.ExposeUntil || F.Suppression>69 || State.Time-P.Watch.Stamp>8.6f)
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
        F.Arrival=State.Time;
        F.Path.Reset();
        F.TuckUntil=State.Time+State.Rng().FRandRange(.44f,1.08f);
        F.NextBound=State.Time+F.Mind.Patience*(F.Order.Kind==ECombatOrder::Move?
            State.Rng().FRandRange(5.2f,8.4f):State.Rng().FRandRange(3.1f,5.4f));
        if (F.Action==EA::Retreat)F.NextBound=State.Time+6.f;
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("arrived %.2f %d %d %d"),State.Time,F.Id,P.Slot,RoutesRef().Sheltered(F.Foot,P.Watch.Last));
    }
    if (State.Time<F.TuckUntil){SetAction(F,EA::Hide);return true;}
    if(TryShelteredShot(F))return true;
    if(F.Ammo<F.Kit.MinBurst() || (F.bDressing && State.Time-F.LastHit>1.5f) || F.Suppression>58 || F.Stamina<12)
        return false;
    const bool Here=!HasUnfinishedTask(F);
    const bool Disengaged=!F.Pressure.bLocalDanger && State.Time-F.LastShot>3.3f && State.Time-F.LastIncoming>3.f;
    const bool Unsafe=State.Time-F.Seen.Stamp<1.8f && !F.bSheltered &&
        (State.Time-F.LastIncoming<1.f || (F.Target>=0 && State.Time-F.Arrival>2.4f));
    if(Unsafe && State.Time>=F.NextCover && TakeCover(F,Goal,ECoverMove::Scatter))return true;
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
            F.Pressure.LeaveShelter(F.Position.Hide,State.Time);
            LetGo(F);
            return false;
        }
        if(!Disengaged && TryCoveredAdvance(F,Goal))return true;
    }
    if(State.Time>=F.NextShot && State.Time-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds && F.Suppression<50)
    {
        if(StartPeek(F))return true;
        // A nearby low wall can block the barrel even when the eyes clear
        // it. A failed peek must not lock the last pair in this slot forever.
        if(F.Target>=0 && F.Seen.bVisual && State.Time-F.LastShot>9.f &&
           State.Time-F.LastIncoming>4.f && State.Time-F.Arrival>6.f && F.Suppression<18.f &&
           VisibleLine(CoverHeight(F.Foot,145.),CoverHeight(F.Seen.Last,State.Units[F.Target].HeadHeight()-7.)))
        {
            LetGo(F);
            F.NextCover=State.Time+1.4f;
            return false;
        }
        if(Here && F.Order.bClearing && InAttackArea(F.Order,F.Seen.Last) &&
           F.Seen.bVisual && State.Time>=F.NextCover && CanBound(F) &&
           TakeCover(F,Goal,ECoverMove::Scatter))return true;
        F.NextShot=State.Time+State.Rng().FRandRange(.33f,.73f);
    }
    SetAction(F,Here && Disengaged?GuardAction(F):EA::Hide);
    return true;
}
