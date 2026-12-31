#include "Combat/CombatBattle.h"
#include "Components/SkeletalMeshComponent.h"

using EA=ECombatAction;
namespace
{
constexpr double GripDistance=68.;

double Gap(FVector A,FVector B){return FVector::Dist2D(A,B);}
FVector UpAt(FVector P,double Height){P.Z+=Height;return P;}
}

void ACombatBattleSimulation::DownFighter(FCombatFighter& F,FVector Source)
{
    FCombatWeaponSystem{State,RoutesRef(),*this,Witnesses,bTrace}.DownFighter(F,Source);
}

void FCombatWeaponSystem::DownFighter(FCombatFighter& F,FVector Source)
{
    F.Order={};
    F.Assignment={};
    F.Crossing={};
    F.Mind.EvadeUntil=F.Mind.DiveUntil=F.Mind.ProneUntil=0;
    F.Body.Weapon=EWeaponPosture::Ready;
    if(Trace && F.Strike.Active())UE_LOG(LogCombat,Display,TEXT("strike_cancel %.3f %d"),State.Time,F.Id);
    F.Strike={};
    auto& Q=State.Squads[F.Squad];
    if(Q.Helper==F.Id) Host.CancelRescue(F.Squad,TEXT("helper_down"));
    Host.CancelThrow(F,TEXT("down"));
    F.WoundSource=Source;
    F.FailedHelper=F.FailedShelter=INDEX_NONE;
    F.Lift=0;
    F.FallVelocity=F.Move*.7+(F.Foot-Source).GetSafeNormal2D()*72.;
    ++F.WoundCount;
    F.Care=0; F.LastCare=-1000;
    F.Mind.Travel={};
    F.DownAt=State.Time;
    F.RetryRescueAt=State.Time+.85f;
    Host.LetGo(F);
    F.Move=FVector::ZeroVector;
    if(Trace && F.Burst>0 && F.Burst<F.BurstSize)
        UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d down"),State.Time,F.Id);
    if(F.Burst>0)Events.BurstInterrupted(F.Id);
    F.bDead=State.Time-F.LastHelped<State.Rules.RepeatWoundSeconds;
    F.Burst=0;
    F.bDirectRoomFire=false;
    F.bOverwatch=false;
    Host.SetAction(F,F.bDead?EA::Lost:EA::Wounded);
}

void ACombatBattleSimulation::CancelRescue(int SquadId,const TCHAR* Reason)
{
    FCombatRescueSystem{State,RoutesRef(),*this,Witnesses,bTrace}.CancelRescue(SquadId,Reason);
}

void FCombatRescueSystem::CancelRescue(int SquadId,const TCHAR* Reason)
{
    auto& Q=State.Squads[SquadId];
    if(Q.Helper<0)return;
    auto& H=State.Units[Q.Helper];
    auto& D=State.Units[Q.Casualty];
    Events.Add({ECombatWitnessKind::Abort,State.Time,H.Id,D.Id,H.Foot,D.Foot});
    if(Trace)UE_LOG(LogCombat,Display,TEXT("evac_cancel %.2f %d %d %s"),State.Time,H.Id,D.Id,Reason);
    if(D.Action==EA::Dragged)Host.SetAction(D,D.bDead?EA::Lost:EA::Wounded);
    D.Move=FVector::ZeroVector;
    D.Lift=0;
    D.RetryRescueAt=State.Time+.85f;
    D.FailedHelper=H.Id;
    D.FailedShelter=Q.Evac.Slot;
    D.RetryShelterAt=State.Time+5.f;
    H.AidTime=0;
    if(H.Crossing.bWaiting)H.Crossing={};
    H.Crossing.bPickup=false;
    H.NextPlan=0;
    H.Path.Reset();
    if(H.Active())Host.SetAction(H,EA::Look);
    Q.Helper=Q.Casualty=INDEX_NONE;
    Q.Evac={};
}

void ACombatBattleSimulation::AssignRescue(int SquadId)
{
    const auto& Q=State.Squads[SquadId];
    // Follow the fallen torso, not the point where the standing soldier was hit.
    // Once pulling starts, the walked path is the handle target, not a teleport.
    if(!State.bFastForward)
    {
        for(auto& D:State.Units)
        {
            if(D.Squad!=SquadId || D.Action!=EA::Wounded || !Figures[D.Id]->IsRagdoll() ||
               (Q.Casualty==D.Id && Q.Evac.Planned()))continue;
            const FVector Rest=RoutesRef().Ground(Figures[D.Id]->DragAnchor());
            if(Gap(Rest,D.Foot)>5. && RoutesRef().CanPass(D.Foot,Rest))D.Foot=Rest;
        }
    }
    FCombatRescueSystem{State,RoutesRef(),*this,Witnesses,bTrace}.AssignRescue(SquadId);
}

void FCombatRescueSystem::AssignRescue(int SquadId)
{
    auto& Q=State.Squads[SquadId];
    const float Now=State.Time;
    const auto& Spec=State.Rules.Decisions;
    if(Q.Helper>=0)
    {
        const auto& H=State.Units[Q.Helper];
        const auto& D=State.Units[Q.Casualty];
        // Selection thresholds apply once. The assigned helper owns this job
        // until a real interruption or a failure to make progress.
        if(!H.Active() || D.Active() || D.bDead)CancelRescue(SquadId,TEXT("unavailable"));
        else if(H.Action!=EA::Drag && H.Action!=EA::Aid && !Q.Evac.Planned() &&
                H.Pressure.Pinned(Now) && Now-Q.Evac.LastProgress>Spec.StallSeconds)
            CancelRescue(SquadId,TEXT("pinned"));
        else return;
    }
    int Able=0;
    for(const auto& U:State.Units)if(U.Squad==SquadId && U.Active())++Able;
    double Best=1.e12;
    for(auto& D:State.Units)
    {
        if(D.Squad!=SquadId || D.Active() || D.bDead || Now<D.RetryRescueAt)continue;
        if(Now-D.LastCare>Spec.CoverDwell)D.Care=0;
        const double Remaining=D.BleedSeconds(State.Rules)-(Now-D.DownAt);
        for(const auto& H:State.Units)
        {
            if(H.Squad!=SquadId || !H.Active() || H.Crossing.Busy() || H.Health<16 || H.Suppression>Spec.CalmSuppression ||
               H.Pressure.Pinned(Now) || Now-H.LastIncoming<1.4f || Now<H.Mind.EvadeUntil ||
               H.Stamina<14 || H.Action==EA::Reload || H.Action==EA::Bandage ||
               H.Exposing() || H.Throwing() || H.Action==EA::Retract || Now<H.StopUntil)continue;
            const double Dist=Gap(H.Foot,D.Foot);
            const double Adjusted=Dist*H.Mind.TreatmentScale;
            if(Adjusted>Spec.RescueRangeCm || (Able==1 && Dist>720.))continue;
            if(Remaining<(1.-D.Care)*State.Rules.TreatmentSeconds*H.Mind.TreatmentScale+
                FMath::Max(0.,Dist-112.)/Spec.RunSpeed)continue;
            const double Cost=Adjusted*(H.Order.Active()?1.7:1.)+H.Suppression*10.+
                (H.Kit.IsHeavy() && Able>2?Spec.RescueRangeCm:0.)+(D.FailedHelper==H.Id && Now<D.RetryShelterAt?720.:0.)-
                D.Care*500.;
            if(Cost<Best){Best=Cost;Q.Helper=H.Id;Q.Casualty=D.Id;}
        }
    }
    if(Q.Helper<0)return;
    auto& H=State.Units[Q.Helper];
    H.bOverwatch=false;
    H.Mind.Travel={}; H.Mind.NextThink=State.Time; H.BoundUntil=0;
    H.Trapped=0;
    H.AidTime=0;
    Host.LetGo(H);
    Q.Evac={};
    Q.Evac.LastProgress=State.Time;
    Q.Evac.Threat=State.Units[Q.Casualty].WoundSource;
    Host.SetAction(H,EA::Rescue);
    Events.Add({ECombatWitnessKind::Rescue,State.Time,Q.Helper,Q.Casualty,State.Units[Q.Helper].Foot,State.Units[Q.Casualty].Foot});
    if(Trace)UE_LOG(LogCombat,Display,TEXT("t=%.1f rescue %d -> %d"),State.Time,Q.Helper,Q.Casualty);
}

void ACombatBattleSimulation::RecheckEvacuation(FCombatFighter& H,const TCHAR* Reason)
{
    FCombatRescueSystem{State,RoutesRef(),*this,Witnesses,bTrace}.RecheckEvacuation(H,Reason);
}

void FCombatRescueSystem::RecheckEvacuation(FCombatFighter& H,const TCHAR* Reason)
{
    auto& Q=State.Squads[H.Squad];
    if(Q.Helper!=H.Id || Q.Casualty<0)return;
    auto& E=Q.Evac;
    auto& D=State.Units[Q.Casualty];
    const int Attempt=E.Attempts+1;
    if(Attempt>3 || !H.Active() || D.Active() || D.bDead)
    {
        CancelRescue(H.Squad,Reason);
        D.RetryRescueAt=State.Time+State.Rules.Decisions.StallSeconds;
        return;
    }
    if(Trace)UE_LOG(LogCombat,Display,TEXT("evac_retry %.2f %d %d %s attempt=%d pulled=%.2f care=%.3f"),
        State.Time,H.Id,D.Id,Reason,Attempt,E.Distance*.01,D.Care);
    if(D.Action==EA::Dragged)Host.SetAction(D,EA::Wounded);
    D.Move=FVector::ZeroVector; D.Lift=0;
    D.FailedShelter=E.Slot; D.RetryShelterAt=State.Time+State.Rules.Decisions.StallSeconds;
    const auto Threat=E.Threat;
    E={}; E.Attempts=Attempt; E.Threat=Threat;
    E.LastProgress=State.Time; E.NextRoute=State.Time+.45f;
    H.Path.Reset(); H.NextPlan=0; H.Trapped=0;
    H.Move=FVector::ZeroVector;
    Host.SetAction(H,EA::Rescue);
}

bool FCombatRescueSystem::ProtectedForAid(const FCombatFighter& H,const FCombatFighter& D,FVector P) const
{
    const auto& Q=State.Squads[H.Squad];
    const auto& Spec=State.Rules.Decisions;
    if(Routes.Road(P) || State.Tactics.Cost(H.Team,P,State.Time)>=10.f)return false;
    auto Protected=[&](FVector Threat)
    {
        const auto Eye=UpAt(Threat,145.);
        return Routes.Sheltered(P,Threat) || !Routes.Sees(UpAt(P,109.),Eye) ||
            Host.Obscuration(UpAt(P,109.),Eye)>=FCombatSmoke::BlockThreshold;
    };
    // In an open field the original shooter is not assumed present forever.
    // Every fresh firing direction must still be screened, including flanks.
    if((State.Time-D.DownAt<Spec.MemorySeconds || State.Time-H.LastIncoming<2.5f) &&
        !Protected(Q.Evac.Threat))return false;
    if(H.Seen.bVisual && State.Time-H.Seen.Stamp<Spec.FireWindow && !Protected(H.Seen.Last))return false;
    for(const auto& C:Q.ObservedFire)
        if(C.bVisual && State.Time-C.Stamp<Spec.FireWindow && !Protected(C.Last))return false;
    return true;
}

bool FCombatRescueSystem::SelectEvacuationRoute(FCombatFighter& H,FCombatFighter& D)
{
    auto& E=State.Squads[H.Squad].Evac;
    const auto& Spec=State.Rules.Decisions;
    const float CareTime=State.Rules.TreatmentSeconds*H.Mind.TreatmentScale*(1.f-D.Care);
    const double Budget=FMath::Min(double(Spec.CoverSearchCm),
        (D.BleedSeconds(State.Rules)-(State.Time-D.DownAt)-CareTime-1.6)*State.Rules.DragSpeed);
    struct FSpot {int32 Slot; FVector Patient, Medic; double Cost;};
    TArray<FSpot> Choices;
    auto Occupied=[this,&H,&D](FVector P)
    {
        for(const auto& U:State.Units)
        {
            if(U.Id==H.Id || U.Id==D.Id || U.bDead)continue;
            if(Gap(P,U.Foot)<112. || (U.Position.Valid() && Gap(P,U.Position.Hide)<133.))return true;
        }
        for(const auto& V:State.Vehicles)if(Gap(P,V.Foot)<190.)return true;
        for(const auto& Other:State.Squads)
            if(Other.Id!=H.Squad && Other.Evac.Planned() &&
               (Gap(P,Other.Evac.PatientSpot)<150. || Gap(P,Other.Evac.MedicSpot)<150.))return true;
        return false;
    };
    // A patient already in a protected position needs no ceremonial drag.
    if(Gap(H.Foot,D.Foot)<=112. && ProtectedForAid(H,D,D.Foot) && ProtectedForAid(H,D,H.Foot) &&
       Host.CheckReleasedBody(H,D))
    {
        H.Path.Reset(); H.Move=FVector::ZeroVector;
        E.bInPlace=true; E.PatientSpot=D.Foot; E.MedicSpot=H.Foot;
        E.LastProgress=E.Dropped=State.Time;
        if(Trace)UE_LOG(LogCombat,Display,TEXT("aid_site %.2f %d %d in_place"),State.Time,H.Id,D.Id);
        return true;
    }
    if(Budget<=0.)return false;
    // A road pickup has an open, screened path back to the bank. Take
    // the grip on arrival and pull along that same line, without turning
    // in place, crossing another lane or treating the patient on the road.
    if(H.Crossing.bPickup)
    {
        const FVector Back=(H.Crossing.Start-D.Foot).GetSafeNormal2D();
        const double ToEdge=Gap(D.Foot,H.Crossing.Entry);
        for(double Dist=ToEdge+170.;Dist+GripDistance<Budget && Dist<ToEdge+720.;Dist+=55.)
        {
            const FVector Patient=Routes.Ground(D.Foot+Back*Dist);
            const FVector Medic=Routes.Ground(Patient+Back*GripDistance);
            const FVector Feet=Routes.Ground(Patient-Back*125.);
            if(Routes.Road(Feet) || Occupied(Medic) || Occupied(Patient) ||
               !Routes.CanPass(H.Foot,Medic) || !Routes.CanPass(Patient,Feet) ||
               !ProtectedForAid(H,D,Patient) || !ProtectedForAid(H,D,Medic))continue;
            E.bFallback=true; E.Pickup=H.Foot; E.PatientSpot=Patient; E.MedicSpot=Medic;
            E.LastProgress=State.Time;
            Host.SetAction(H,EA::Rescue);
            return true;
        }
        return false;
    }
    auto Offer=[&](int Slot,FVector P,FVector Along)
    {
        const double Dist=Gap(D.Foot,P);
        if(Dist<95. || Dist+GripDistance>Budget || Occupied(P) || !ProtectedForAid(H,D,P))return;
        if(State.Time<D.RetryShelterAt && Routes.Cover.IsValidIndex(D.FailedShelter) &&
           Gap(P,Routes.Cover[D.FailedShelter].Foot)<120.)return;
        // Both ends of the grip and the full body must fit on walkable ground.
        for(double Side:{1.,-1.})
        {
            const FVector Medic=Routes.Ground(P+Along*(Side*GripDistance));
            const FVector Feet=Routes.Ground(P-Along*(Side*125.));
            if(Occupied(Medic) || Routes.Road(Feet) || !ProtectedForAid(H,D,Medic) ||
               !Routes.CanPass(P,Medic) || !Routes.CanPass(P,Feet) ||
               FMath::Abs(P.Z-Medic.Z)>35. || FMath::Abs(P.Z-Feet.Z)>40.)continue;
            const double Turn=1.-(P-D.Foot).GetSafeNormal2D().Dot(Along*Side);
            double Crowd=0.;
            for(const auto& Ally:State.Units)
            {
                if(!Ally.Active() || Ally.Id==H.Id || Ally.Team!=H.Team)continue;
                const FVector Post=Ally.Position.Valid()?Ally.Position.Hide:Ally.Foot;
                Crowd+=FMath::Max(0.,510.-FMath::Min(Gap(P,Post),Gap(Medic,Post)))*1.8;
            }
            const double Cost=Dist+Turn*86.+Crowd+(Routes.CanPass(H.Foot,P)?0.:430.)+
                (Slot<0?190.:0.)+(Routes.Sheltered(P,E.Threat)?0.:550.)+
                115.*State.Tactics.PathRisk(H.Team,D.Foot,P,State.Time);
            Choices.Add({Slot,P,Medic,Cost});
        }
    };
    TArray<int32> Nearby;
    State.Tactics.NearbyCover(D.Foot,Budget,Nearby);
    for(int I:Nearby)
    {
        const auto& C=Routes.Cover[I];
        if(!C.Surface.IsNone())Offer(I,C.Foot,FVector(-C.Normal.Y,C.Normal.X,0.));
    }
    State.Tactics.NearbyPosts(D.Foot,Budget,Nearby);
    for(int I:Nearby)
    {
        const FVector P=Routes.Nodes[I].Foot;
        const FVector Axis=(P-D.Foot).GetSafeNormal2D();
        Offer(INDEX_NONE,P,Axis);
        Offer(INDEX_NONE,P,FVector(-Axis.Y,Axis.X,0.));
    }
    Choices.Sort([](const FSpot& A,const FSpot& B){return A.Cost<B.Cost;});
    for(const auto& C:Choices)
    {
        const FVector P=C.Patient;
        if(!Host.AssignPath(H,P,true) || Gap(H.Path.Last(),P)>4.)continue;
        double Len=GripDistance;
        FVector Prev=H.Foot;
        for(FVector Next:H.Path)
        {
            if(Routes.CrossesRoad(Prev,Next)){Len=Budget+1.;break;}
            Len+=Gap(Prev,Next); Prev=Next;
        }
        if(Len>Budget || Len>Gap(P,D.Foot)*1.8+390.)continue;
        const FVector Toward=(Routes.CanPass(D.Foot,P)?P:H.Path[0])-D.Foot;
        const FVector Pickup=Routes.Ground(D.Foot+Toward.GetSafeNormal2D()*GripDistance);
        if(!Routes.CanPass(D.Foot,Pickup) || Routes.Road(Pickup))continue;
        H.Path.Reset();
        if(Gap(H.Foot,Pickup)>18. && (!Host.AssignPath(H,Pickup,true) || Gap(H.Path.Last(),Pickup)>4.))continue;
        E.Slot=C.Slot;
        E.bFallback=C.Slot==INDEX_NONE;
        E.Pickup=Pickup;
        E.PatientSpot=P;
        E.MedicSpot=C.Medic;
        E.LastProgress=State.Time;
        Host.SetAction(H,EA::Rescue);
        return true;
    }
    return false;
}

bool FCombatRescueSystem::SafeForAid(const FCombatFighter& H,const FCombatFighter& D) const
{
    const auto& E=State.Squads[H.Squad].Evac;
    if(!E.Planned() || E.Dropped<0.f || D.Active() || D.bDead || !H.Active() ||
       Gap(H.Foot,E.MedicSpot)>16. || Gap(D.Foot,E.PatientSpot)>16. || Gap(H.Foot,D.Foot)>115. ||
       !Routes.CanPass(H.Foot,D.Foot) || !Routes.Sees(UpAt(H.Foot,86.),UpAt(D.Foot,38.)) ||
       !ProtectedForAid(H,D,H.Foot) || !ProtectedForAid(H,D,D.Foot))return false;
    return Host.CheckReleasedBody(H,D);
}

bool ACombatBattleSimulation::Rescue(FCombatFighter& H)
{
    return FCombatRescueSystem{State,RoutesRef(),*this,Witnesses,bTrace}.Rescue(H);
}

bool FCombatRescueSystem::Rescue(FCombatFighter& H)
{
    auto& Q=State.Squads[H.Squad];
    if(Q.Casualty<0)return false;
    auto& D=State.Units[Q.Casualty];
    auto& E=Q.Evac;
    H.AimPoint=D.Foot;
    const auto& Spec=State.Rules.Decisions;
    const float Now=State.Time;
    if(!H.Active() || D.Active() || D.bDead){CancelRescue(H.Squad,TEXT("unavailable"));return false;}
    if(Now<E.NextRoute)return true;
    // Do not wait on a road with a patient forever when the direct grip is blocked.
    auto Blocked=[&](const TCHAR* Reason,float Grace)
    {
        if(E.BlockedSince<0)E.BlockedSince=Now;
        if(Now-E.BlockedSince>=Grace)RecheckEvacuation(H,Reason);
        return true;
    };
    if(!E.Planned())
    {
        const double Left=Gap(H.Foot,D.Foot);
        if(Left<=112. && Routes.CanPass(H.Foot,D.Foot) &&
           Routes.Sees(UpAt(H.Foot,89.),UpAt(D.Foot,42.)))
        {
            H.Path.Reset();
            if(!H.Crossing.bPickup)H.Move=FVector::ZeroVector;
            if(!SelectEvacuationRoute(H,D))
            {
                H.Path.Reset();
                E.NextRoute=Now+.58f;
                return Blocked(TEXT("no_shelter"),Spec.DragPathGrace);
            }
            E.BlockedSince=-1;
            return true;
        }
        if(Left+32.<E.BestApproach)
        {
            E.LastProgress=Now; E.BestApproach=Left;
        }
        if(Now-E.LastProgress>Spec.StallSeconds)
        {
            RecheckEvacuation(H,TEXT("approach_stalled"));return true;
        }
        if(H.Action!=EA::Rescue || !H.HasRoute() || Gap(H.FinalGoal,D.Foot)>95.)
        {
            if(!Host.AssignPath(H,D.Foot,true))
            {
                E.NextRoute=Now+.32f;
                return Blocked(TEXT("unreachable"),Spec.DragPathGrace);
            }
            E.BlockedSince=-1;
        }
        Host.SetAction(H,EA::Rescue);
        return true;
    }
    if(E.Dropped<0 && H.Action==EA::Rescue)
    {
        if(Gap(H.Foot,E.Pickup)>21.)
        {
            if(Now-E.LastProgress>Spec.StallSeconds)
            {
                RecheckEvacuation(H,TEXT("pickup_stalled"));return true;
            }
            if(!H.HasRoute() && !Host.AssignPath(H,E.Pickup,true))return Blocked(TEXT("pickup_blocked"),Spec.DragPathGrace);
            return true;
        }
        if(!Routes.CanPass(H.Foot,D.Foot) || Gap(H.Foot,D.Foot)>96. || !Host.WithinGrip(H,D))
            return Blocked(TEXT("lost_grip"),Spec.DragBlockGrace);
        if(H.Crossing.bPickup && Routes.CanPass(H.Foot,E.PatientSpot))
        {
            H.Path={E.PatientSpot}; H.Step=0;
        }
        else if(!Host.AssignPath(H,E.PatientSpot,true) || Gap(H.Path.Last(),E.PatientSpot)>4.)
        {
            H.Path.Reset();
            return Blocked(TEXT("pickup_blocked"),Spec.DragPathGrace);
        }
        H.Path.Add(E.MedicSpot);
        // A replan from the pickup point need not use the same edges as
        // the original search. Only a pre-screened pickup can tow on a road.
        if(!H.Crossing.bPickup)
        {
            FVector Prev=H.Foot;
            for(const FVector& Next:H.Path)
            {
                if(Routes.CrossesRoad(Prev,Next,35.))
                {
                    H.Path.Reset();
                    return Blocked(TEXT("drag_road"),Spec.DragPathGrace);
                }
                Prev=Next;
            }
        }
        E.BlockedSince=-1;
        H.FinalGoal=E.MedicSpot;
        E.Trail={H.Foot};
        E.Started=E.LastProgress=Now;
        D.Lift=0;
        Host.SetAction(H,EA::Drag);
        Host.SetAction(D,EA::Dragged);
        Events.Add({ECombatWitnessKind::Drag,Now,H.Id,D.Id,H.Foot,D.Foot});
        if(Trace)UE_LOG(LogCombat,Display,TEXT("drag %.2f %d %d %d %d %.2f %.2f %.2f %.2f %s"),
            Now,H.Id,D.Id,E.Slot,Routes.Road(D.Foot),D.Foot.X*.01,D.Foot.Y*.01,E.PatientSpot.X*.01,E.PatientSpot.Y*.01,
            E.bFallback?TEXT("Terrain"):*Routes.Cover[E.Slot].Surface.ToString());
    }
    if(E.Dropped<0 || Now-E.Dropped<(E.bInPlace?0.f:.5f))return true;
    if(!SafeForAid(H,D))
    {
        // A blocked frame never earns treatment time. Retain previous work
        // through brief obstructions, then look for another physical site.
        E.LastAid=-1;
        if(E.UnsafeSince<0)E.UnsafeSince=Now;
        if(Now-E.UnsafeSince>=Spec.DragBlockGrace)RecheckEvacuation(H,TEXT("unsafe"));
        return true;
    }
    E.UnsafeSince=-1;
    const float Duration=State.Rules.TreatmentSeconds*H.Mind.TreatmentScale;
    if(H.Action!=EA::Aid)
    {
        Host.SetAction(H,EA::Aid);
        Events.Add({ECombatWitnessKind::Aid,Now,H.Id,D.Id,H.Foot,D.Foot});
        if(Trace)UE_LOG(LogCombat,Display,TEXT("aid %.2f %d %d %d %.2f %d %d %d %d %.2f %.2f required=%.3f prior=%.4f"),
            Now,H.Id,D.Id,E.Slot,E.Distance*.01,Routes.Road(H.Foot),Routes.Road(D.Foot),
            ProtectedForAid(H,D,H.Foot),ProtectedForAid(H,D,D.Foot),D.Foot.X*.01,D.Foot.Y*.01,Duration,D.Care);
    }
    if(E.LastAid>=0)D.Care=FMath::Min(1.f,D.Care+FMath::Max(0.f,Now-E.LastAid)/Duration);
    D.LastCare=E.LastAid=E.LastProgress=Now;
    H.AidTime=D.Care*Duration;
    if(H.AidTime+.001f>=Duration)
    {
        D.Health=State.Rules.ReviveHealth*FMath::Pow(State.Rules.WoundHealthFactor,float(FMath::Max(0,D.WoundCount-1)));
        D.Suppression=24;D.Organisation=55;D.Stamina=48;D.Care=0;
        D.NextPlan=0;D.LastHelped=State.Time;D.bDressing=false;
        D.StopUntil=State.Time+1.05f;D.NextShot=State.Time+1.05f;
        D.Move=FVector::ZeroVector;
        D.Crouch=1.f;
        D.Body=FCombatBody{}; D.Body.PreviousYaw=D.Body.Yaw=State.Layout.Forward(D.Team).Rotation().Yaw;
        D.Mind.Travel={}; H.Mind.Travel={};
        // Give the recovering casualty room before both choose another task.
        H.Mind.Travel.NextSplit=State.Time;
        D.Mind.Travel.NextSplit=D.StopUntil;
        D.Mind.bVisible=false;D.Mind.NextThink=State.Time;
        D.Target=INDEX_NONE; D.Seen={}; D.CloseContact={};
        D.AimPoint=E.Threat;
        Host.SetAction(D,EA::Recover);
        H.NextPlan=0;H.AidTime=0;++H.Rescues;
        Host.SetAction(H,EA::Look);
        Q.Helper=Q.Casualty=INDEX_NONE;
        Q.Evac={};
        Events.Add({ECombatWitnessKind::Revive,State.Time,H.Id,D.Id,H.Foot,D.Foot});
        if(Trace)UE_LOG(LogCombat,Display,TEXT("t=%.3f treatment %d revived %d"),State.Time,H.Id,D.Id);
    }
    return true;
}

void ACombatBattleSimulation::MoveEvacuation(FCombatFighter& H,float Dt)
{
    auto& Q=State.Squads[H.Squad];
    auto& E=Q.Evac;
    H.Move=FVector::ZeroVector;
    if(Q.Helper!=H.Id || Q.Casualty<0 || !E.Planned()){SetAction(H,EA::Look);return;}
    auto& D=State.Units[Q.Casualty];
    D.Move=FVector::ZeroVector;
    if(E.Dropped>=0)return;
    D.Lift=FMath::Clamp((State.Time-E.Started)/.42f,0.f,1.f);
    const bool InRoad=RoutesRef().Road(H.Foot);
    if(D.Lift<1.f && !InRoad)return;
    if(E.Lowering>=0)
    {
        D.Lift=1.f-FMath::Clamp((State.Time-E.Lowering)/.45f,0.f,1.f);
        if(D.Lift>0.f)return;
        E.Dropped=State.Time;
        Witnesses.Add({ECombatWitnessKind::Drop,State.Time,H.Id,D.Id,H.Foot,D.Foot});
        SetAction(D,EA::Wounded);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("drop %.2f %d %d %d %.2f %.2f %.2f"),
            State.Time,H.Id,D.Id,E.Slot,E.Distance*.01,D.Foot.X*.01,D.Foot.Y*.01);
        return;
    }
    const auto& Spec=State.Rules.Decisions;
    auto Blocked=[&](const TCHAR* Reason,float Grace)
    {
        if(E.BlockedSince<0)E.BlockedSince=State.Time;
        if(State.Time-E.BlockedSince>=Grace)RecheckEvacuation(H,Reason);
    };
    // Stop pulling when a limb snags or the physical body is lagging behind a corner.
    if(D.Lift>=1.f && !State.bFastForward && Figures[D.Id]->IsRagdoll() &&
       (!Figures[D.Id]->IsHeld() || Gap(Figures[D.Id]->DragAnchor(),D.Foot)>80.))
    {Blocked(TEXT("snagged"),Spec.DragBlockGrace);return;}
    const double Step=Dt*State.Rules.DragSpeed*(.75+.0025*H.Stamina);
    if(H.HasRoute())
    {
        const FVector Toward=H.Path[H.Step]-H.Foot;
        const FVector Next=Toward.Size2D()<=Step ? H.Path[H.Step] :
            RoutesRef().Ground(H.Foot+Toward.GetSafeNormal2D()*Step);
        // A new crater or obstruction can change the surface after planning.
        // Never drag a patient back into the carriageway from dry ground.
        if(!InRoad && RoutesRef().Road(Next)){Blocked(TEXT("drag_road"),Spec.DragPathGrace);return;}
        if(!RoutesRef().CanPass(H.Foot,Next)){Blocked(TEXT("drag_path"),Spec.DragPathGrace);return;}
        for(const auto& U:State.Units)
        {
            if(U.Id==H.Id || !U.Active() || Gap(Next,U.Foot)>=97.)continue;
            if(Gap(Next,U.Foot)<Gap(H.Foot,U.Foot) && RoutesRef().Sees(UpAt(Next,110.),UpAt(U.Foot,110.)))
            {Blocked(TEXT("drag_occupied"),Spec.DragBlockGrace);return;}
        }
        if(!E.Trail.IsEmpty() && !RoutesRef().CanPass(D.Foot,E.Trail[0]))
        {Blocked(TEXT("body_path"),Spec.DragPathGrace);return;}
        H.Move=(Next-H.Foot)/Dt;
        H.Move.Z=0;
        H.Travel+=Gap(Next,H.Foot);
        H.Foot=Next;
        H.LastTransit=E.LastProgress=State.Time;
        H.Stamina=FMath::Max(0.f,H.Stamina-Dt*1.65f);
        E.Trail.Add(Next);
        if(Toward.Size2D()<=Step)++H.Step;
    }
    // Consume only the walked section beyond the grip length. Never cut diagonally through a door jamb.
    double Slack=GripDistance;
    for(int I=1;I<E.Trail.Num();++I)Slack-=Gap(E.Trail[I-1],E.Trail[I]);
    double Advance=FMath::Min(Step*1.45,Gap(D.Foot,E.Trail[0])-Slack);
    while(Advance>.001 && !E.Trail.IsEmpty())
    {
        const FVector To=E.Trail[0]-D.Foot;
        const bool Reached=To.Size2D()<=Advance+.001;
        const FVector Next=Reached?E.Trail[0]:RoutesRef().Ground(D.Foot+To.GetSafeNormal2D()*Advance);
        if(!RoutesRef().CanPass(D.Foot,Next)){Blocked(TEXT("body_path"),Spec.DragPathGrace);return;}
        const double Moved=Gap(D.Foot,Next);
        D.Move+=(Next-D.Foot)/Dt;
        D.Foot=Next;
        Advance-=Moved;
        E.Distance+=Moved;
        if(!Reached)break;
        E.Trail.RemoveAt(0,1,EAllowShrinking::No);
    }
    H.AimPoint=D.Foot;
    E.BlockedSince=-1;
    if(!H.HasRoute() && Gap(D.Foot,E.PatientSpot)<5.)E.Lowering=State.Time;
    else if(State.Time-E.LastProgress>Spec.DragPathGrace)RecheckEvacuation(H,TEXT("drag_stalled"));
}

bool ACombatBattleSimulation::WithinGrip(const FCombatFighter& H,const FCombatFighter& D) const
{
    return State.bFastForward || Gap(H.Foot,Figures[D.Id]->DragAnchor())<=112.;
}

bool ACombatBattleSimulation::CheckReleasedBody(const FCombatFighter& H,const FCombatFighter& D) const
{
    // The fixed-clock audit has no physics frames. In play also check the actual released body.
    if(!State.bFastForward)
    {
        const auto* Pawn=Figures[D.Id].Get();
        const FVector Torso=Pawn->DragAnchor();
        if(!Pawn->IsRagdoll() || Pawn->IsHeld() || Gap(Torso,D.Foot)>70. ||
           Torso.Z-D.Foot.Z>72. || Torso.Z<D.Foot.Z-12.)return false;
        const FVector Point=RoutesRef().Ground(Torso);
        if(RoutesRef().Road(Point) || Gap(Torso,H.Foot)>145. ||
           (!RoutesRef().Sheltered(Point,D.WoundSource) && State.Time-D.DownAt<State.Rules.Decisions.MemorySeconds &&
            RoutesRef().Sees(UpAt(Point,109.),UpAt(D.WoundSource,145.)) &&
            Obscuration(UpAt(Point,109.),UpAt(D.WoundSource,145.))<FCombatSmoke::BlockThreshold) ||
           !RoutesRef().Sees(UpAt(H.Foot,86.),Torso))return false;
        static const FName BodyPoints[]={TEXT("head"),TEXT("pelvis"),TEXT("foot_l"),TEXT("foot_r")};
        for(FName Bone:BodyPoints)
            if(RoutesRef().Road(RoutesRef().Ground(Pawn->Body->GetSocketLocation(Bone))))return false;
    }
    return true;
}
