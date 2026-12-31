#include "Combat/CombatBattle.h"

// A task survives interruptions. Single owner for transitions between the
// immediate threat response, committed interactions, cover and movement.
bool ACombatBattleSimulation::HandleSupplies(FCombatFighter& F)
{
    using Action=ECombatAction;
    if(F.Ammo>=F.Kit.MinBurst())return false;
    if(F.SpareMagazines!=0)
    {
        F.ActionEnd=State.Time+F.Kit.Weapon.ReloadSeconds;
        SetAction(F,Action::Reload);
        return true;
    }
    const bool UseLastRounds=F.AtCover() && F.Position.Protects(RoutesRef(),F.Foot,F.Seen.Last);
    if(UseLastRounds && F.Ammo>0 && F.Mind.bVisible && State.Units.IsValidIndex(F.Target) &&
       State.Time>=F.NextShot && ClearShot(F,State.Units[F.Target]))
    {
        F.AimPoint=F.Seen.Last; F.BurstTarget=F.Seen; StartBurst(F,Action::Shoot);return true;
    }
    F.Assignment.Duty=EBattleDuty::Replenish;
    const auto& Map=RoutesRef();
    FVector Source=F.Foot;
    double Nearest=MAX_dbl;
    int32* Available=nullptr;
    bool Share=false,AtDepot=false;
    // Pick a sheltered handover, not a point on an arbitrary circle round
    // the donor. A blocked near offer cannot mask a reachable rear depot.
    auto Offer=[&](FVector P,int32* Supply,bool Magazine)
    {
        const double D=FVector::Dist2D(P,F.Foot);
        if((Supply && *Supply<=0) || (F.Order.Active() && D>1400.) || D>=Nearest)return;
        if(D<430. && Map.Sees(F.Eye(),P+FVector(0,0,77)))Nearest=D;
        else
        {
            if(Nearest<430. || (Magazine && D>2600.))return;
            if(Supply && !Map.Cover.IsEmpty())
            {
                TArray<int32> Meet;
                State.Tactics.NearbyCover(P,425.,Meet);
                if(!Meet.ContainsByPredicate([&](int I)
                {
                    const auto Post=Map.Cover[I].Foot;
                    const double Gap=FVector::Dist2D(Post,P);
                    return Gap>175. && Gap<425. && Map.Sees(Post+FVector(0,0,100),P+FVector(0,0,77));
                }))return;
            }
            Nearest=FMath::Max(D,430.);
        }
        Source=P;Available=Supply;Share=Magazine;AtDepot=!Supply;
    };
    for(FVector Depot:State.Depots[F.Team])Offer(Depot,nullptr,false);
    for(auto& U:State.Units)
    {
        if(U.Team!=F.Team)continue;
        if(U.Active() && U.Supply>0)Offer(U.Foot,&U.Supply,false);
        if(U.Id!=F.Id && U.SpareMagazines>=(U.Active()?2:1) && U.Kit.IsHeavy()==F.Kit.IsHeavy())
            Offer(U.Foot,&U.SpareMagazines,true);
    }
    for(auto& V:State.Vehicles)
        if(V.Active() && V.Spec.Team==F.Team && V.Spec.Role==ECombatVehicleRole::Supply)Offer(V.Foot,&V.Stores,false);
    if((AtDepot || Available) && Nearest<430. && RoutesRef().Sees(F.Eye(),Source+FVector(0,0,77)))
    {
        const int Given=AtDepot?FMath::Max(1,State.Rules.ForRole(F.Kit.Role).SpareMagazines):
            FMath::Min(Share?1:3,*Available);
        if(!AtDepot)*Available-=Given;
        else
        {
            const auto& Kit=State.Rules.ForRole(F.Kit.Role);
            F.Supply=Kit.SupplyMagazines;
            const int Smoke=FMath::Clamp(Kit.Smokes-F.Kit.Smokes,0,State.SmokeStock[F.Team]);
            State.SmokeStock[F.Team]-=Smoke;
            F.Kit.Smokes+=Smoke;
            if(bTrace && Smoke)UE_LOG(LogCombat,Display,TEXT("smoke_issue %.3f %d %d %d %d %d"),
                State.Time,F.Id,F.Team,Smoke,F.Kit.Smokes,State.SmokeStock[F.Team]);
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("depot_issue %.2f %d magazines=%d"),State.Time,F.Id,Given);
        }
        F.SpareMagazines=Given;
        F.ActionEnd=State.Time+F.Kit.Weapon.ReloadSeconds;
        SetAction(F,Action::Reload);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("rearmed %.2f %d magazines=%d"),State.Time,F.Id,Given);
        return true;
    }
    if((AtDepot || Available) && !F.Pressure.Pinned(State.Time) && State.Time-F.LastIncoming>2.f &&
       (!F.Order.Active() || Nearest<1400.))
    {
        if(State.Time>=F.NextPlan && State.Time>=F.Mind.Travel.NextCrossing)
        {
            SetAction(F,Action::Resupply);
            if(MoveToCover(F,Source,false))return true;
            F.NextPlan=State.Time+1.1f;
        }
        SetAction(F,Action::Hide);
        return true;
    }
    if(!F.Position.Valid() && F.Pressure.bLocalDanger && State.Time>=F.NextCover &&
        TakeCover(F,F.Foot,ECoverMove::Withdraw))return true;
    if(F.AtCover() && !F.Pressure.bLocalDanger && !F.Order.Active())return false;
    if(!F.Pressure.bLocalDanger && !F.AtCover())return false;
    // An empty weapon does not end a rescue, scouting or withdrawal mission.
    if(!F.Order.Active() && !F.Position.Valid() && !F.Pressure.Pinned(State.Time) &&
        State.Time-F.LastIncoming>2.5f && !Available)return false;
    SetAction(F,Action::Hide);
    return true;
}

void ACombatBattleSimulation::Decide(FCombatFighter& F)
{
    using Action=ECombatAction;
    const auto& Q=State.Squads[F.Squad];
    const float Now=State.Time;
    auto& M=F.Mind;
    if(!F.Active() || F.Crossing.Busy())return;
    if(F.Action!=Action::Drag && RoutesRef().Road(F.Foot))
    {
        LeaveRoad(F,Destination(F));
        return;
    }
    if(Now<.74f || F.Throwing() || F.Firing())return;
    if(F.Action==Action::Recover && Now<F.StopUntil)return;
    if(Now<M.EvadeUntil)
    {
        if(F.Action==Action::Evade && !F.HasRoute())
        {
            M.DiveUntil=M.EvadeUntil+.48f; SetAction(F,Action::Dive);
        }
        return;
    }
    if(F.Action==Action::Evade || F.Action==Action::Dive)
    {
        F.Path.Reset(); F.NextPlan=0; SetAction(F,Action::Look);
    }
    if(Q.Helper==F.Id && Rescue(F))return;
    if(F.Action==Action::Reload || F.Action==Action::Bandage)
    {
        if(Now<F.ActionEnd)return;
        if(F.Action==Action::Reload && F.SpareMagazines!=0)
        {
            if(F.SpareMagazines>0)--F.SpareMagazines;
            F.Ammo=F.Kit.Capacity();
        }
        if(F.Action==Action::Bandage)
        {
            F.Health=FMath::Min(96.f,F.Health+10); F.bDressing=false; F.bBandaged=true;
        }
        SetAction(F,Action::Look);
    }
    if(F.Order.Active())
    {
        if(AtOrderedPosition(F))F.Order.bArrived=true;
        else if(FVector::Dist2D(F.Foot,F.Order.Slot)>710. || (F.Order.Attacking() && !InAttackArea(F.Order,F.Foot)) ||
             (!F.Order.Attacking() && !F.Pressure.bLocalDanger && Now-F.LastShot>4.f))F.Order.bArrived=false;
    }
    const bool Pinned=F.Pressure.Pinned(Now);
    const bool Recent=Now-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds;
    const bool Incoming=Now-F.LastIncoming<2.5f;
    const bool FirstContact=Recent && F.RespondedAt<Q.ContactSince;
    const bool Risk=F.Pressure.bLocalDanger || Pinned || Incoming || Now<F.Pressure.PauseUntil;
    const bool Visible=M.bVisible && State.Units.IsValidIndex(F.Target) && F.Seen.Enemy==F.Target;
    const bool Here=!HasUnfinishedTask(F);
    FVector Goal=Destination(F);
    F.AimPoint=Recent?F.Seen.Last:Goal;
    if(!Recent && (Here || FVector::Dist2D(Goal,F.Foot)<12.))
    {
        const double Sweep=State.Layout.Forward(F.Team).Rotation().Yaw+FMath::Sin(Now*.78+F.Id*1.37)*69.;
        F.AimPoint=F.Foot+FRotator(0,Sweep,0).Vector()*1600.;
    }
    if(F.Position.Valid() && (F.Action==Action::Retract || F.Exposing()) && HandleCover(F,Goal))return;
    if(F.Action==Action::Resupply && F.SpareMagazines!=0)
    {
        F.Path.Reset();
        F.NextPlan=0;
        SetAction(F,Action::Look);
    }
    if(FirstContact)
    {
        F.RespondedAt=Q.ContactSince; F.NextCover=0; F.BoundUntil=0;
        if(!F.Position.Valid() && Risk && M.Travel.DetourUntil<=Now)F.Path.Reset();
    }
    if(F.Position.Valid() && !F.AtCover())
    {
        const double Left=FVector::Dist2D(F.Foot,F.Position.Hide);
        if((Pinned && (Left>275. || !F.Pressure.CanReachWhilePinned(F.Position.Hide) || !SafeLeg(F,F.Foot,F.Position.Hide,true))) ||
           (F.Action==Action::Bound && Left>650. && (F.Suppression>42.f || (Incoming && F.bIncomingHit))))
        {LetGo(F); F.BoundUntil=0;}
    }
    if(Pinned && F.AtCover() && Visible && !F.bSheltered && State.Time>=F.NextCover &&
        MoveToCover(F,Goal,true))return;
    if(!Pinned && !Incoming && Now<M.Travel.DetourUntil && F.Action==Action::Bound &&
        F.HasRoute() && F.Step==0 && FVector::Dist2D(F.Path[0],M.Travel.Escape)<25.)return;
    // A deployment in the open or loss of a wall has priority over
    // reloading, bandaging, waiting for a new command or giving support.
    if(!F.Position.Valid() && F.LastCover.Valid() &&
       FVector::Dist2D(F.Foot,F.LastCover.Hide)<3. && RoutesRef().Sheltered(F.Foot,F.LastCover.Watch.Last))
    {
        F.Position=F.LastCover;
        if(bTrace && !F.Position.bReady)UE_LOG(LogCombat,Display,TEXT("reserve %.2f %d %d %.2f %.2f 0.0 0 Local %s"),
            Now,F.Id,F.Position.Slot,F.Foot.X*.01,F.Foot.Y*.01,F.Label());
    }
    if(!F.Position.Valid() && !RoutesRef().IsIndoor(F.Foot))
    {
        if(Now>=F.NextCover && (MoveToCover(F,Goal,true) || TryCrawl(F,Goal)))return;
        F.Path.Reset(); F.Move=FVector::ZeroVector;
        SetAction(F,Action::Hide);
        return;
    }
    if(Visible && F.Ammo>0 && !F.Moving() && Now>=F.NextShot && Now>=F.StopUntil &&
       RoutesRef().IsIndoor(F.Foot) && RoutesRef().IsIndoor(F.Seen.Last) &&
       FVector::Dist2D(F.Foot,F.Seen.Last)<FCombatPressure::CloseRange && ClearShot(F,State.Units[F.Target]))
    {
        if(!F.Position.Protects(RoutesRef(),F.Foot,F.Seen.Last))LetGo(F);
        F.BurstTarget=F.Seen; F.AimPoint=F.Seen.Last;
        StartBurst(F,Action::Shoot);
        if(F.Firing())return;
    }
    if(SplitCrowd(F,F.Action==Action::Resupply?F.FinalGoal:Goal))return;
    if(F.Ammo<F.Kit.MinBurst() && (F.AtCover() || !F.Position.Valid()) && HandleSupplies(F))return;
    const bool Withdrawing=F.Assignment.Phase==EBattlePhase::Disengage && !F.Assignment.bCovering;
    // An old wound and a distant radio update cannot trigger another retreat.
    const bool HurtHere=F.Health<26 && (Incoming || (Visible && Now-F.LastHit<6.f));
    if(Recent && !Pinned && !F.bSheltered && (F.AtCover() || !F.Position.Valid()) &&
       Now>F.RetreatUntil+9.f && (Withdrawing || HurtHere || F.Suppression>State.Rules.Decisions.RetreatSuppression*(.6f+.7f*M.Discipline)) &&
       (Withdrawing || !Here || F.Suppression>65) && TakeCover(F,Goal,ECoverMove::Withdraw))return;
    // A nearby sound justifies a search via a visible opening. It never
    // supplies a firing solution, or changes a player move destination.
    const bool SearchRoom=F.bCQBSearch && !Pinned && !Incoming && F.Order.Kind!=ECombatOrder::Move &&
        F.Suppression<58.f && !F.bDressing && (RoutesRef().IsCloseQuartersArea(F.Foot) || RoutesRef().IsIndoor(F.Seen.Last)) &&
        (!F.Order.Attacking() || InAttackArea(F.Order,F.Seen.Last));
    if(SearchRoom)
    {
        if(F.Position.Valid())LetGo(F);
        if(F.CQBGoalTarget!=F.Target || FVector::Dist2D(F.Foot,F.CQBGoal)<85.)
        {
            FVector Opening;
            if(FindCQBApproach(F,F.Seen.Last,Opening))
            {
                F.CQBGoal=Opening; F.CQBGoalTarget=F.Target;
            }
            else F.CQBGoalTarget=INDEX_NONE;
        }
        if(F.CQBGoalTarget>=0)
        {
            if(!F.HasRoute() || Now>=F.NextPlan)AssignPath(F,F.CQBGoal,true);
            SetAction(F,Action::Engage);
            return;
        }
    }
    if(HandleCover(F,Goal))return;
    if(ResolveStall(F,Goal))return;
    if(TryCrawl(F,Goal))return;
    if(F.bDressing && (F.AtCover() || !Risk) && Now-F.LastHit>1.5f)
    {
        F.ActionEnd=Now+2.55f;SetAction(F,Action::Bandage);return;
    }
    if((F.AtCover() || !Risk) && (F.Suppression>58 || F.Stamina<12 || Now<F.StopUntil ||
       (F.Action==Action::Recover && (F.Stamina<29 || F.Suppression>36))))
    {SetAction(F,Action::Recover);return;}
    if(F.AtCover()){SetAction(F,Action::Hide);return;}
    if((Risk || Now<F.Pressure.HoldUntil) && HoldUnderFire(F,Goal))return;
    if(F.BoundUntil>0)
    {
        if(F.Action==Action::Bound && F.HasRoute() && Now<F.BoundUntil)return;
        F.Path.Reset(); F.BoundUntil=0; F.Pressure.HoldUntil=Now+.92f*M.Patience;
        if(!Here){SetAction(F,Action::Look);return;}
    }
    if(Here && !Visible)
    {
        F.Path.Reset(); SetAction(F,F.Order.Active()?GuardAction(F):Action::Look);return;
    }
    const auto& Spec=State.Rules.Decisions;
    const bool Changed=FVector::Dist2D(Goal,F.FinalGoal)>Spec.PositionMarginCm;
    if(Changed && F.HasRoute() && !F.Order.Active() && !Withdrawing && !Visible &&
       (F.Action==Action::Search || F.Action==Action::Flank) && Now-F.LastTransit<.45f &&
       Now<F.NextPlan && FVector::Dist2D(F.Foot,F.Path[F.Step])>65.)
    {
        // Finish the current short leg before reacting to a new formation
        // slot behind us. Threats and explicit commands have already won.
        const auto Next=(F.Path[F.Step]-F.Foot).GetSafeNormal2D();
        if(Next.Dot((Goal-F.Foot).GetSafeNormal2D())<-.45)return;
    }
    if(!F.HasRoute() || Changed || (Now>=F.NextPlan && Now-F.LastTransit>.8f))
    {
        if(!AssignPath(F,Goal,Recent || F.Order.Kind==ECombatOrder::Move))
        {
            F.Assignment.Result=ETaskResult::Blocked;
            SetAction(F,Here?Action::Hold:Action::Look);return;
        }
    }
    // Judge the first edge of a new route, not the direction of the
    // destination behind a wall. Retain the path during a brief observation.
    if(F.Step==0 && F.HasRoute() && !F.Order.Active() && !Withdrawing && !Risk && !Visible &&
       F.Assignment.Phase!=EBattlePhase::Enter && !RoutesRef().Road(F.Foot) &&
       M.Travel.AwaitTurn((F.Path[0]-F.Foot).GetSafeNormal2D(),Now,Spec.CoverCommit))
    {
        SetAction(F,Action::Look);
        return;
    }
    SetAction(F,Withdrawing?Action::Retreat:F.Assignment.Phase==EBattlePhase::Manoeuvre?Action::Flank:
        F.Assignment.Phase==EBattlePhase::Enter?Action::Engage:F.Order.Active()?Action::Move:Action::Search);
}
