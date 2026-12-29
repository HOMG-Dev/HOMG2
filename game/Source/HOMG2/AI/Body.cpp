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
            if(!F.Active() || F.Throwing() || Now<Mind.NextEvade || P.Owner==Id ||
               FVector::Dist(F.Foot,P.Position)>1070. || !CombatIntel::Facing(F,P.Position,225.f) ||
               !VisibleLine(F.Eye(),P.Position+FVector(0,0,8.)))continue;
            const FVector Point=P.bResting?P.Position:PreviewLanding(P);
            const double Distance=FVector::Dist2D(Point,F.Foot);
            if(Distance>810. || !RoutesRef().Sees(Point+FVector(0,0,17),F.Eye()))continue;
            State.Tactics.Hazard(F.Team,Point,Now+TimeLeft+.25f);
            if(State.Squads[F.Squad].Helper==F.Id)CancelRescue(F.Squad,TEXT("grenade"));
            if(F.Firing())Witnesses.BurstInterrupted(F.Id);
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
                if(!RoutesRef().CanPass(F.Foot,Dest))continue;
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
    // Verify a separate weapon aperture. The head stays at its tucked height.
    const auto& M=F.Mind;
    if(!F.AtCover() || !F.Position.bReady || F.Crouch<.8f || F.Body.Prone>.12f ||
       State.Time<F.NextShot || State.Time<M.NextBlind || F.Suppression>78.f ||
       F.Ammo<F.Kit.MinBurst() || F.bDressing || !F.Seen.bVisual || State.Time-F.Seen.Stamp>5.f ||
       F.Health<20.f || F.Kit.IsHeavy() || F.Stamina<15.f)return false;
    const bool Pressure=F.Suppression>=17.f || State.Time-F.LastIncoming<1.8f || F.Pressure.Pinned(State.Time);
    if(!Pressure && !(F.Assignment.bCovering && State.Time-F.Arrival>1.f && State.Time-F.LastShot>4.f))return false;
    if(!RoutesRef().Sheltered(F.Foot,F.Seen.Last))return false;
    const FVector Target=F.Seen.Last+FVector(0,0,128);
    const FVector Axis=(Target-F.Foot).GetSafeNormal2D();
    const FVector Across(-Axis.Y,Axis.X,0.);
    const FVector Shoulder=F.Foot+FVector(0,0,89);
    if(RoutesRef().Sees(F.Foot+FVector(0,0,101),Target))return false;
    for(int Side:{0,-1,1})
    {
        const FVector Barrel=F.Foot+FVector(0,0,Side?107.:143.)+Across*(Side*51.);
        if(!RoutesRef().Sees(Shoulder,Barrel) || !RoutesRef().Sees(Barrel,Target) ||
           !FriendlyClear(F,Barrel,Target))continue;
        F.Body.Weapon=Side?EWeaponPosture::AroundCorner:EWeaponPosture::Raised;
        F.Body.LeanSide=float(Side);
        F.Body.Intent=EFireIntent::Area;
        F.Position.Watch=F.BurstTarget=F.Seen;
        F.AimPoint=F.Seen.Last;
        F.Mind.NextBlind=State.Time+4.2f*M.Patience;
        StartBurst(F,ECombatAction::BlindFire);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("sheltered_fire %.2f %d side=%d"),State.Time,F.Id,Side);
        return true;
    }
    return false;
}

bool ACombatBattleSimulation::TrySupportBurst(FCombatFighter& F)
{
    const auto& Focus=F.Assignment.Focus;
    if(!F.Assignment.bCovering || !Focus.bVisual || State.Time-Focus.Stamp>3.7f || F.Position.Valid() ||
        F.Moving() || F.bDressing || State.Time<F.NextShot || F.Ammo<F.Kit.MinBurst() ||
        F.Suppression>40.f || State.Time-F.LastIncoming<1.f || F.Stamina<18.f)return false;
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
                (UnderFire && SeenHere?FMath::Abs(Direction.Dot(Right))*Length*.55:0.)-
                (Map.Road(Step) && !Map.Road(F.Foot)?190.:0.);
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
    const bool Occupied=F.Throwing() || F.Action==Action::Drag || F.Action==Action::Aid ||
        F.Action==Action::Rescue || F.Action==Action::Bandage || F.Action==Action::Reload;
    const bool AtRest=!F.Moving() && State.Time-F.LastTransit>.14f;
    const bool Aware=State.Time-F.LastThreat<4.5f || State.Time-F.LastIncoming<2.8f;
    const bool Exposed=!F.Position.Valid() && !F.bSheltered;
    const bool LowThreat=F.Seen.Enemy>=0 && FVector::Dist2D(F.Foot,F.Seen.Last)>1750.;
    if(!Occupied && !F.Firing() && Exposed && AtRest && Aware && LowThreat &&
        !RoutesRef().IsIndoor(F.Foot) && F.Action!=Action::Evade && State.Time>=M.ProneUntil &&
        (F.Suppression>33.f+M.Discipline*13.f || (F.Assignment.bCovering && F.Kit.IsHeavy() &&
        State.Time-F.LastIncoming<1.5f && F.Suppression>12.f)))
    {
        const FVector Back=F.Foot-B.Forward()*119.;
        if(RoutesRef().CanPass(F.Foot,Back) && FMath::Abs(RoutesRef().Ground(Back).Z-F.Foot.Z)<23.)
            M.ProneUntil=State.Time+1.6f+M.Patience;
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
    else if(B.HandOnly() || (F.AtCover() && !F.Exposing() && !F.Throwing()) || F.Action==Action::Aid ||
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
        F.Action==ECombatAction::Retreat || F.Action==ECombatAction::Crawl)Desired=F.AimPoint-F.Foot;
    B.PreviousYaw=B.Yaw;
    if(Desired.SizeSquared2D()>1.)B.Yaw=FMath::FixedTurn(B.Yaw,float(Desired.Rotation().Yaw),Dt*(B.Prone>.55f?119.f:362.f));
    const float Turn=FMath::Abs(FMath::FindDeltaAngleDegrees(B.PreviousYaw,B.Yaw));
    B.Settled=FMath::Clamp(B.Settled+Dt*((F.Moving() || Turn>3.f)?-3.6f:1.25f),0.f,1.f);
    const auto Blend=[Dt](float Value,float Target,float Speed){return FMath::FInterpConstantTo(Value,Target,Dt,Speed);};
    const bool Prone=B.Stance==EBodyStance::Prone;
    const bool Low=B.Stance==EBodyStance::LowRun;
    const float Crouch=F.Action==ECombatAction::Drag?.78f:B.Stance==EBodyStance::Crouched?1.f:Low?.19f:0.f;
    if(!(F.Firing() && F.bDefensiveFire))F.Crouch=Blend(F.Crouch,Crouch,4.4f);
    B.Prone=Blend(B.Prone,Prone?1.f:0.f,Prone?(F.Action==ECombatAction::Dive?3.75f:1.95f):1.65f);
    B.Fold=Blend(B.Fold,Low?1.f:0.f,4.f);
    B.Lean=Blend(B.Lean,B.Weapon==EWeaponPosture::Lean?B.LeanSide:0.f,5.f);
    B.Lift=Blend(B.Lift,B.HandOnly()?1.f:0.f,3.8f);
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
