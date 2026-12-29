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
    if(F.Ammo>0 && F.Mind.bVisible && State.Units.IsValidIndex(F.Target) &&
       State.Time>=F.NextShot && ClearShot(F,State.Units[F.Target]))
    {
        F.AimPoint=F.Seen.Last; F.BurstTarget=F.Seen; StartBurst(F,Action::Shoot);return true;
    }
    F.Assignment.Duty=EBattleDuty::Replenish;
    FVector Source=F.Foot;
    double Nearest=1.e8;
    int32* Available=nullptr;
    bool Share=false;
    auto Offer=[&](FVector P,int32& Supply)
    {
        const double Gap=FVector::Dist2D(P,F.Foot);
        if(Supply>0 && Gap<Nearest){Nearest=Gap;Source=P;Available=&Supply;}
    };
    for(auto& U:State.Units)if(U.Active() && U.Team==F.Team)Offer(U.Foot,U.Supply);
    for(auto& V:State.Vehicles)if(V.Active() && V.Spec.Team==F.Team && V.Spec.Role==ECombatVehicleRole::Supply)Offer(V.Foot,V.Stores);
    // A nearby teammate can spare a magazine. Preserve the donor's last one.
    // Fallen soldiers can be searched. All transfers debit the supplying unit.
    for(auto& U:State.Units)
    {
        if(U.Team!=F.Team || U.Id==F.Id || U.SpareMagazines<(U.Active()?2:1) || U.Kit.IsHeavy()!=F.Kit.IsHeavy())continue;
        const double Gap=FVector::Dist2D(F.Foot,U.Foot);
        if(Gap<Nearest && Gap<2600.){Nearest=Gap;Available=&U.SpareMagazines;Source=U.Foot;Share=true;}
    }
    // Use a physical depot when mobile stores are unavailable. Keep an
    // explicit player order intact, even if walking home would be faster.
    bool AtDepot=false;
    for(FVector Depot:State.Depots[F.Team])
    {
        const double Gap=FVector::Dist2D(F.Foot,Depot);
        if(Gap>=Nearest || (F.Order.Active() && Gap>1400.))continue;
        Source=Depot;Nearest=Gap;AtDepot=true;
    }
    if((AtDepot || Available) && Nearest<430. && RoutesRef().Sees(F.Eye(),Source+FVector(0,0,77)))
    {
        const int Given=AtDepot?FMath::Max(1,State.Rules.ForRole(F.Kit.Role).SpareMagazines):
            FMath::Min(Share?1:3,*Available);
        if(!AtDepot)*Available-=Given;
        else
        {
            F.Supply=State.Rules.ForRole(F.Kit.Role).SupplyMagazines;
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
        if(F.Position.Valid())LetGo(F);
        if((!F.HasRoute() && State.Time>=F.NextPlan) || FVector::Dist2D(F.FinalGoal,Source)>520.)
            AssignPath(F,Source,true);
        if(F.HasRoute()){SetAction(F,Action::Resupply);return true;}
    }
    if(!F.Position.Valid() && F.Pressure.bLocalDanger && State.Time>=F.NextCover &&
        TakeCover(F,F.Foot,ECoverMove::Withdraw))return true;
    if(F.AtCover() && !F.Pressure.bLocalDanger && !F.Order.Active())LetGo(F);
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
    if(!F.Active() || Now<.74f || F.Throwing() || F.Firing())return;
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
        const double Sweep=(F.Team?180.:0.)+FMath::Sin(Now*.78+F.Id*1.37)*69.;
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
        if(!F.Position.Valid())F.Path.Reset();
    }
    if(F.Position.Valid() && !F.AtCover())
    {
        const double Left=FVector::Dist2D(F.Foot,F.Position.Hide);
        if((Pinned && (Left>275. || !F.Pressure.CanReachWhilePinned(F.Position.Hide) || !SafeLeg(F,F.Foot,F.Position.Hide,true))) ||
           (F.Action==Action::Bound && Left>650. && (F.Suppression>42.f || (Incoming && F.bIncomingHit))))
        {LetGo(F); F.BoundUntil=0;}
    }
    if(Pinned && F.AtCover() && Visible && !F.bSheltered)LetGo(F);
    if(F.Ammo<F.Kit.MinBurst() && (F.AtCover() || !F.Position.Valid()) && HandleSupplies(F))return;
    const bool Withdrawing=F.Assignment.Phase==EBattlePhase::Disengage && !F.Assignment.bCovering;
    if(Recent && !Pinned && !F.bSheltered && (F.AtCover() || !F.Position.Valid()) &&
       Now>F.RetreatUntil+4.f && (Withdrawing || F.Health<26 || F.Suppression>State.Rules.Decisions.RetreatSuppression) &&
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
    if(TryCrawl(F,Goal))return;
    if(F.bDressing && (F.AtCover() || !Risk) && Now-F.LastHit>1.5f)
    {
        F.ActionEnd=Now+2.55f;SetAction(F,Action::Bandage);return;
    }
    if((F.AtCover() || !Risk) && (F.Suppression>58 || F.Stamina<12 || Now<F.StopUntil ||
       (F.Action==Action::Recover && (F.Stamina<29 || F.Suppression>36))))
    {SetAction(F,Action::Recover);return;}
    if(F.AtCover()){SetAction(F,Action::Hide);return;}
    if(!Visible && TrySupportBurst(F))return;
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
    if(!F.HasRoute() || FVector::Dist2D(Goal,F.FinalGoal)>210. || Now>=F.NextPlan || Now-F.LastTransit>2.1f)
    {
        if(!AssignPath(F,Goal,Recent || F.Order.Kind==ECombatOrder::Move))
        {
            F.Assignment.Result=ETaskResult::Blocked;
            SetAction(F,Here?Action::Hold:Action::Look);return;
        }
    }
    SetAction(F,Withdrawing?Action::Retreat:F.Assignment.Phase==EBattlePhase::Manoeuvre?Action::Flank:
        F.Assignment.Phase==EBattlePhase::Enter?Action::Engage:F.Order.Active()?Action::Move:Action::Search);
}
