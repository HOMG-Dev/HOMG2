#include "Combat/CombatBattle.h"
#include "AI/Intelligence.h"

void ACombatBattleSimulation::ReactToDanger()
{
    // A grenade can interrupt movement, a burst or treatment between think
    // ticks. Its fuse is authoritative. The observer must first identify it.
    using Action=ECombatAction;
    const float Now=State.Time;
    for(const auto& P:State.Projectiles)
    {
        if(P.Kind!=ECombatPayload::Frag || (!P.bResting && !P.Bounces))continue;
        const float TimeLeft=P.Release+P.Fuse-Now;
        if(TimeLeft<=0.f)continue;
        TArray<int32> Nearby;
        State.Tactics.NearbyActors(P.Position,1150.,Nearby);
        for(int Id:Nearby)
        {
            auto& F=State.Units[Id];
            auto& Mind=F.Mind;
            if(!F.Active() || F.Crossing.bRunning || F.Throwing() || Now<Mind.NextEvade || P.Owner==Id ||
               FVector::Dist(F.Foot,P.Position)>1070. || !CombatIntel::Facing(F,P.Position,225.f) ||
               !VisibleLine(F.Eye(),P.Position+FVector(0,0,8.)))continue;
            const FVector Point=P.bResting?P.Position:PreviewLanding(P);
            const double Distance=FVector::Dist2D(Point,F.Foot);
            if(Distance>810. || !RoutesRef().Sees(Point+FVector(0,0,17),F.Eye()))continue;
            State.Tactics.Hazard(F.Team,Point,Now+TimeLeft+.25f);
            if(State.Squads[F.Squad].Helper==F.Id)CancelRescue(F.Squad,TEXT("grenade"));
            if(F.Firing())
            {
                if(bTrace && F.Burst>0 && F.Burst<F.BurstSize)
                    UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d grenade"),Now,F.Id);
                Witnesses.BurstInterrupted(F.Id);
            }
            F.Crossing={};
            F.Burst=0; F.Body.Weapon=EWeaponPosture::Ready;
            LetGo(F); F.BoundUntil=0;
            Mind.NextEvade=Now+TimeLeft+.15f;
            Mind.EvadeUntil=Now+TimeLeft+.36f;
            Mind.NextThink=Now;
            FVector Escape=F.Foot;
            double Best=Distance;
            const FVector Away=(F.Foot-Point).GetSafeNormal2D();
            for(double Yaw:{0.,45.,-45.,83.,-83.})for(double Length:{790.,410.,210.})
            {
                const FVector Dest=RoutesRef().Ground(F.Foot+Away.RotateAngleAxis(Yaw,FVector::UpVector)*Length);
                if(!RoutesRef().CanPass(F.Foot,Dest) || RoutesRef().CrossesRoad(F.Foot,Dest))continue;
                const double Score=FVector::Dist2D(Dest,Point)+(RoutesRef().Sheltered(Dest,Point)?700.:0.)-
                    State.Tactics.Cost(F.Team,Dest,Now)*23.;
                if(Score>Best){Best=Score; Escape=Dest;}
            }
            if(Best>Distance+120. && TimeLeft>.44f)
            {
                F.Path={Escape}; F.Step=0; F.FinalGoal=Escape;
                SetAction(F,Action::Evade);
            }
            else
            {
                Mind.DiveUntil=Mind.EvadeUntil+.5f;
                SetAction(F,Action::Dive);
            }
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("avoid_frag %.2f %d dive=%d left=%.2f"),Now,Id,F.Action==Action::Dive,TimeLeft);
        }
    }
}

bool ACombatBattleSimulation::TryShelteredShot(FCombatFighter& F)
{
    auto& M=F.Mind;
    const auto& Spec=State.Rules.Decisions;
    const float Now=State.Time;
    const bool Continuing=Now<M.BlindUntil && M.BlindSlot==F.Position.Slot;
    if(!F.AtCover() || !F.Position.bReady || F.Crouch<.9f || F.Body.Prone>.12f ||
       Now<F.NextShot || (!Continuing && Now<M.NextBlind) || F.Suppression>78.f ||
       F.Ammo<F.Kit.MinBurst() || F.bDressing || F.Health<20.f || F.Kit.IsHeavy() ||
       F.Stamina<15.f || Spec.BlindFireChance<=0.f)return false;

    const auto& Map=RoutesRef();
    const bool Corner=Map.Cover.IsValidIndex(F.Position.Slot) &&
        Map.Cover[F.Position.Slot].Kind==FCombatCover::EKind::Corner;
    const bool UnderFire=F.Suppression>=Spec.BlindSuppression || F.Pressure.Pinned(Now) || Now-F.LastIncoming<1.6f;
    const FCombatWeaponSystem Gun{State,RoutesRef(),*this,Witnesses,bTrace};
    const FCombatContact* Report=nullptr;
    int Port=0;
    // Prefer the soldier's own focus. If its lane is blocked, try another
    // delivered visual report, never the live position of a hidden enemy.
    auto Probe=[&](const FCombatContact& C)
    {
        if(!C.bVisual || C.Enemy<0 || Now-C.Stamp>FMath::Min(4.8f,Spec.MemorySeconds) ||
            FVector::DistSquared2D(F.Foot,C.Last)<FMath::Square(210.) || !Map.Sheltered(F.Foot,C.Last))return false;
        // A mover need not spend a second burst on an unchanged report
        // that the base of fire is already covering.
        if(!UnderFire && !F.Assignment.bCovering && C.Stamp<=F.LastShot &&
           FVector::DistSquared2D(C.Last,F.BurstTarget.Last)<FMath::Square(350.))return false;
        const FVector Aim=C.Last+FVector(0,0,126.);
        const FVector Axis=(Aim-F.Foot).GetSafeNormal2D();
        if(Map.Sees(F.Eye(),Aim))return false;
        const int Preferred=(F.Position.Fire-F.Position.Hide).Dot(FVector(-Axis.Y,Axis.X,0))<0.?-1:1;
        for(int Side:{Corner?Preferred:0,Corner?-Preferred:Preferred,Corner?0:-Preferred})
        {
            if(!Gun.HandFireClear(F,F.Foot,Axis,Aim,Side))continue;
            Report=&C;
            Port=Side;
            return true;
        }
        return false;
    };
    if(!(Continuing && F.Position.bAdjusted && Probe(F.Position.Watch)) && !Probe(F.Seen))
    {
        for(const auto& Track:M.Tracks)
            if(Now>=Track.ReadyAt && Track.Report.Enemy!=F.Seen.Enemy && Probe(Track.Report))break;
    }
    if(!Report)return false;
    if(!Continuing)
    {
        // One choice per opportunity. Leave room for deliberate peeks and
        // movement between short runs of fire from behind protection.
        float Chance=Spec.BlindFireChance+(UnderFire?.20f:0.f)+(F.Assignment.bCovering?.06f:0.f)+(Port?.09f:0.f);
        if(M.AmmoBand>=EAmmoBand::Conserve && !UnderFire)Chance*=.6f;
        if(State.Rng().FRand()>=FMath::Min(1.f,Chance))
        {
            M.NextBlind=Now+State.Rng().FRandRange(.68f,1.35f);
            return false;
        }
        M.BlindSlot=F.Position.Slot;
        M.BlindUntil=Now+State.Rng().FRandRange(1.85f,3.35f);
        M.NextBlind=M.BlindUntil+State.Rng().FRandRange(.95f,2.15f);
    }
    F.Body.Weapon=Port?EWeaponPosture::AroundCorner:EWeaponPosture::Raised;
    F.Body.LeanSide=float(Port);
    F.Body.Intent=EFireIntent::Area;
    F.Position.Watch=F.BurstTarget=*Report;
    F.BurstTarget.Enemy=INDEX_NONE;
    F.AimPoint=Report->Last;
    StartBurst(F,ECombatAction::BlindFire);
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("sheltered_fire %.2f %d side=%d"),Now,F.Id,Port);
    return true;
}

bool ACombatBattleSimulation::TrySupportBurst(FCombatFighter& F)
{
    const auto& Focus=F.Assignment.Focus;
    if(!F.AtCover() || !F.Assignment.bCovering || !Focus.bVisual || State.Time-Focus.Stamp>3.7f ||
        (Focus.Stamp<=F.LastShot && FVector::DistSquared2D(Focus.Last,F.BurstTarget.Last)<FMath::Square(350.)) ||
        F.Moving() || F.bDressing || State.Time<F.NextShot || F.Ammo<F.Kit.MinBurst() ||
        F.Suppression>40.f || State.Time-F.LastIncoming<1.f || F.Stamina<18.f ||
        !F.Position.Protects(RoutesRef(),F.Foot,Focus.Last))return false;
    const FVector Aim=Focus.Last+FVector(0,0,123);
    if(!RoutesRef().Sees(F.Muzzle(),Aim) || !FriendlyClear(F,F.Muzzle(),Aim))return false;
    F.AimPoint=Focus.Last;
    // An area burst has no entity to follow, even if the original observer
    // can still see one. Ordinary geometric hits and suppression still apply.
    F.BurstTarget=Focus; F.BurstTarget.Enemy=INDEX_NONE;
    StartBurst(F,ECombatAction::CoverFire);
    return true;
}

// A low move is a short escape from an exposed position. Evaluate the
// head and the legs at crawling height, keep the current order intact.
bool ACombatBattleSimulation::TryCrawl(FCombatFighter& F,FVector Goal)
{
    using Action=ECombatAction;
    const float Now=State.Time;
    auto& M=F.Mind;
    const bool Crawling=F.Action==Action::Crawl;
    const bool Interrupt=F.Pressure.Pinned(Now) || F.Suppression>83.f || F.Stamina<12.f ||
        (M.bVisible && FVector::Dist2D(F.Seen.Last,F.Foot)<FCombatPressure::CloseRange);
    if(Crawling)
    {
        if(!Interrupt && F.HasRoute() && Now<M.ProneUntil)return true;
        F.Path.Reset(); F.NextPlan=0;
        SetAction(F,Action::Look);
    }
    if(Interrupt || F.Body.Prone<.78f || M.ProneUntil<Now || M.NextCrawl>Now ||
        F.Position.Valid() || F.HasRoute() || F.bDressing || F.Stamina<20.f ||
        (M.bVisible && F.Suppression<48.f && F.Ammo && Now>=F.NextShot) ||
        Now-F.Seen.Stamp>State.Rules.Decisions.MemorySeconds)return false;
    M.NextCrawl=Now+.65f;
    const auto& Map=RoutesRef();
    const FVector Threat=F.Seen.Last+FVector(0,0,136.);
    const FVector Front=F.Body.Forward();
    const FVector Axis=(Threat-F.Foot).GetSafeNormal2D();
    const FVector Right(-Axis.Y,Axis.X,0.);
    const bool UnderFire=Now-F.LastIncoming<2.5f || F.Suppression>27.f;
    const double Remaining=FVector::Dist2D(F.Foot,Goal);
    const bool Advance=HasUnfinishedTask(F) && Remaining>115.;
    if(!UnderFire && !Advance)return false;
    const auto& Field=State.Tactics;
    const double Danger=Field.Cost(F.Team,F.Foot,Now);
    const bool SeenHere=VisibleLine(Threat,F.Eye());
    const int Sign=F.Id%2?-1:1;
    FVector Best=F.Foot;
    double Value=0.;
    const FVector Toward=(Goal-F.Foot).GetSafeNormal2D();
    for(const FVector& Direction:{Toward,Right*Sign,Right*(-Sign),-Axis,
        (Right*Sign-Axis).GetSafeNormal2D(),(-Right*Sign-Axis).GetSafeNormal2D()})
    {
        if(Direction.IsNearlyZero() || (UnderFire && Direction.Dot(Axis)>.25))continue;
        for(double Length:{198.,118.})
        {
            const auto Step=Map.Ground(F.Foot+Direction*Length);
            if(FMath::Abs(Step.Z-F.Foot.Z)>23. || Map.IsIndoor(Step) ||
               Map.CrossesRoad(F.Foot,Step) ||
               (F.Order.Active() && F.Order.bArrived && (F.Order.Attacking()?
                    !InAttackArea(F.Order,Step):FVector::Dist2D(Step,F.Order.Slot)>150.)) ||
               !Map.CanPass(F.Foot,Step) || !Map.CanPass(Step-Front*115.,Step+Front*64.) ||
               !Map.CanPass(F.Foot-Front*103.,Step-Front*103.) || !SafeLeg(F,F.Foot,Step,true))continue;
            if(State.Units.ContainsByPredicate([&](const auto& U){return U.Id!=F.Id && !U.bDead &&
                    FVector::Dist2D(U.Foot,Step)<168.;}) ||
               State.Vehicles.ContainsByPredicate([&](const auto& V){return FVector::Dist2D(Step,V.Foot)<188.;}))continue;
            const double Risk=Field.Cost(F.Team,Step,Now);
            if(Risk>Danger+.3 || Risk>=10.)continue;
            const bool Visible=VisibleLine(Threat,Step+Front*43.+FVector(0,0,39));
            if(!SeenHere && Visible)continue;
            const double Gain=Remaining-FVector::Dist2D(Step,Goal);
            const double Score=(Visible?0.:330.)+(Danger-Risk)*85.+(Advance?.54*Gain:0.)+
                (UnderFire && SeenHere?FMath::Abs(Direction.Dot(Right))*Length*.55:0.);
            if(Score>Value+18.){Value=Score;Best=Step;}
        }
    }
    if(Value<=0.)return false;
    F.Path={Best};F.Step=0;F.FinalGoal=Best;
    F.BoundUntil=0;
    M.ProneUntil=Now+float(FVector::Dist2D(F.Foot,Best)/92.)+.42f;
    M.NextCrawl=M.ProneUntil+1.4f;
    SetAction(F,Action::Crawl);
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("crawl %.2f %d from=%.1f,%.1f to=%.1f,%.1f"),
        Now,F.Id,F.Foot.X*.01,F.Foot.Y*.01,Best.X*.01,Best.Y*.01);
    return true;
}

void ACombatBattleSimulation::RefreshStance(FCombatFighter& F)
{
    using Action=ECombatAction;
    auto& B=F.Body;
    auto& M=F.Mind;
    if(F.Crossing.bRunning)
    {
        B.Weapon=EWeaponPosture::Ready;
        B.Stance=EBodyStance::LowRun;
        return;
    }
    const bool Occupied=F.Throwing() || F.Action==Action::Drag || F.Action==Action::Aid ||
        F.Action==Action::Rescue || F.Action==Action::Bandage || F.Action==Action::Reload;
    const bool AtRest=!F.Moving() && State.Time-F.LastTransit>.14f;
    const bool Aware=State.Time-F.LastThreat<4.5f || State.Time-F.LastIncoming<2.8f;
    const bool Exposed=!F.Position.Valid() && !F.bSheltered;
    const bool LowThreat=F.Seen.Enemy>=0 && FVector::Dist2D(F.Foot,F.Seen.Last)>1750.;
    if(!Occupied && !F.Firing() && Exposed && AtRest && Aware && LowThreat &&
        !RoutesRef().IsIndoor(F.Foot) && F.Action!=Action::Evade && State.Time>=M.ProneUntil && State.Time>=M.NextProne &&
        !RoutesRef().Road(F.Foot) &&
        (F.Suppression>33.f+M.Discipline*13.f || (F.Assignment.bCovering && F.Kit.IsHeavy() &&
        State.Time-F.LastIncoming<1.5f && F.Suppression>12.f)))
    {
        const FVector Back=F.Foot-B.Forward()*119.;
        if(RoutesRef().CanPass(F.Foot,Back) && FMath::Abs(RoutesRef().Ground(Back).Z-F.Foot.Z)<23.)
        {
            M.ProneUntil=State.Time+State.Rng().FRandRange(3.4f,7.f);
            M.NextProne=M.ProneUntil+2.4f;
        }
    }
    const bool Crawl=F.Action==Action::Crawl;
    const bool Dive=F.Action==Action::Dive || State.Time<M.DiveUntil;
    const bool Down=!Occupied && (Dive || Crawl || (Exposed && AtRest && State.Time<M.ProneUntil));
    if(!F.Firing() && F.Action!=Action::Aim && F.Action!=Action::Peek)B.Weapon=EWeaponPosture::Ready;
    if(!B.HandOnly() && F.Exposing())
    {
        B.Weapon=EWeaponPosture::Shoulder;
        if(F.Position.Valid())
        {
            const FVector Out=F.Position.Fire-F.Position.Hide;
            const FVector Axis=(F.AimPoint-F.Foot).GetSafeNormal2D();
            if(Out.Size2D()>40.)
            {
                B.LeanSide=Out.Dot(FVector(-Axis.Y,Axis.X,0.))>=0.?1.f:-1.f;
                B.Weapon=EWeaponPosture::Lean;
            }
            else if(F.Kit.IsHeavy())B.Weapon=EWeaponPosture::Braced;
        }
        else if(Down && F.Kit.IsHeavy())B.Weapon=EWeaponPosture::Braced;
    }
    if(Down)B.Stance=EBodyStance::Prone;
    else if((F.Crossing.bWaiting && !F.Throwing()) || B.HandOnly() || (F.AtCover() && !F.Exposing() && !F.Throwing()) || F.Action==Action::Aid ||
        F.Action==Action::Bandage || F.Action==Action::Recover || F.Action==Action::Retract ||
        (AtRest && Aware && !F.Exposing() && !Occupied))B.Stance=EBodyStance::Crouched;
    else if(!Occupied && !F.Exposing() && (F.Action==Action::Bound || F.Action==Action::Evade ||
        (F.Moving() && (Aware || F.Suppression>8.f))))B.Stance=EBodyStance::LowRun;
    else B.Stance=EBodyStance::Upright;
}

void ACombatBattleSimulation::UpdatePosture(FCombatFighter& F,float Dt)
{
    if(!F.Active())return;
    auto& B=F.Body;
    RefreshStance(F);
    FVector Desired=F.Moving()?F.Move:F.AimPoint-F.Foot;
    if(F.Exposing() || F.Throwing() || F.Action==ECombatAction::Drag || F.Action==ECombatAction::Aid ||
        F.Action==ECombatAction::Retreat || F.Action==ECombatAction::Retract || F.Action==ECombatAction::Crawl)Desired=F.AimPoint-F.Foot;
    B.PreviousYaw=B.Yaw;
    if(Desired.SizeSquared2D()>1.)B.Yaw=FMath::FixedTurn(B.Yaw,float(Desired.Rotation().Yaw),Dt*(B.Prone>.55f?119.f:362.f));
    const float Turn=FMath::Abs(FMath::FindDeltaAngleDegrees(B.PreviousYaw,B.Yaw));
    const float SettleTime=F.Kit.Weapon.SettleSeconds*FMath::Lerp(1.f,State.Rules.Decisions.ProneSettleScale,B.Prone);
    B.Settled=FMath::Clamp(B.Settled+Dt*((F.Moving() || Turn>3.f)?-3.6f:1.f/SettleTime),0.f,1.f);
    const auto Blend=[Dt](float Value,float Target,float Speed){return FMath::FInterpConstantTo(Value,Target,Dt,Speed);};
    const bool Prone=B.Stance==EBodyStance::Prone;
    const bool Low=B.Stance==EBodyStance::LowRun;
    const float Crouch=F.Action==ECombatAction::Drag?.68f:B.Stance==EBodyStance::Crouched?1.f:Low?.19f:0.f;
    F.Crouch=Blend(F.Crouch,Crouch,4.2f);
    B.Prone=Blend(B.Prone,Prone?1.f:0.f,Prone?(F.Action==ECombatAction::Dive?3.75f:1.95f):1.65f);
    B.Fold=Blend(B.Fold,Low?1.f:0.f,4.f);
    B.Lean=Blend(B.Lean,B.Weapon==EWeaponPosture::Lean?B.LeanSide:0.f,5.f);
    // Let the last shot kick before withdrawing the rifle. Interruptions
    // such as a grenade or a new movement order still take priority.
    const bool Finish=B.Lift>.98f && F.Action==ECombatAction::Hide && State.Time-F.LastShot<.09f;
    B.Lift=Blend(B.Lift,B.HandOnly() || Finish?1.f:0.f,1.f/B.RaiseTime);
    B.Brace=Blend(B.Brace,B.Weapon==EWeaponPosture::Braced?1.f:0.f,4.f);
    B.Flinch=Blend(B.Flinch,0.f,3.7f);
    if(B.Prone>.01f)
    {
        const FVector Front=B.Forward(),Right(-Front.Y,Front.X,0.);
        auto Height=[&](FVector Dir){return RoutesRef().Ground(F.Foot+Dir).Z;};
        const float Slope=float(FMath::Atan2(Height(Front*61.)-Height(-Front*80.),141.));
        const float Roll=float(FMath::Atan2(Height(Right*37.)-Height(-Right*37.),74.));
        B.Slope=Blend(B.Slope,FMath::Clamp(Slope,-.26f,.26f),.85f);
        B.Roll=Blend(B.Roll,FMath::Clamp(Roll,-.24f,.24f),.85f);
    }
    B.CrawlCycle=FMath::Frac(B.CrawlCycle+float(F.Move.Size2D())*Dt/95.f);
}
