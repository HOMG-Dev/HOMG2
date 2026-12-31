#include "Combat/CombatBattle.h"

namespace CoverTransit
{
using EMove=ECombatAction;
double Gap(FVector A,FVector B){return FVector::Dist2D(A,B);}

bool Protected(const FCombatRouteProvider& Map,const FCombatPosition& Post,FVector P)
{
    return Post.Valid() && Gap(Post.Hide,P)<5. && !Map.Road(P) && Map.Sheltered(P,Post.Watch.Last);
}

bool GroundStep(const FCombatRouteProvider& Map,FVector Foot,FVector Target,double Budget,FVector& Next)
{
    Next=Gap(Foot,Target)<=Budget?Target:Map.Ground(Foot+(Target-Foot).GetSafeNormal2D()*Budget);
    return Map.CanPass(Foot,Next) && Map.CanPass(Next,Target);
}
}

// Build the leg once, at the departure shelter. Every ordinary path goes
// through this controller, including supply, search and manual orders.
bool ACombatBattleSimulation::PlanCrossing(FCombatFighter& F)
{
    using namespace CoverTransit;
    const auto& Map=RoutesRef();
    const auto& Q=State.Squads[F.Squad];
    auto& C=F.Crossing;
    if(!F.HasRoute())return false;
    if(F.AtCover())F.LastCover=F.Position;
    const bool Helping=Q.Helper==F.Id && State.Units.IsValidIndex(Q.Casualty);
    const bool Pickup=Helping && !Q.Evac.Planned() && Map.CanPass(F.Foot,State.Units[Q.Casualty].Foot) &&
        Gap(F.Foot,State.Units[Q.Casualty].Foot)<=1700.;
    if(Pickup)
    {
        const FVector Patient=State.Units[Q.Casualty].Foot;
        const FVector Grip=Map.Ground(Patient+(F.Foot-Patient).GetSafeNormal2D()*68.);
        if(!Map.CanPass(F.Foot,Grip))return false;
        F.Path={Grip}; F.Step=0; F.Position={};
    }
    else if(!Helping || !Q.Evac.Planned())
    {
        // A retained command slot or an arbitrary bend never authorises a stop.
        const bool Reserved=Protected(Map,F.Position,F.Path.Last());
        if(!Reserved && !SelectCoverLeg(F,F.FinalGoal,ECoverLeg::Advance))return false;
    }
    C={};
    C.Start=C.Entry=F.Foot; C.Exit=F.Path.Last();
    C.bPickup=Pickup || (Helping && Q.Evac.Planned() && Gap(C.Exit,Q.Evac.Pickup)<22.);
    C.Resume=F.Action;
    if(Protected(Map,F.LastCover,C.Start))C.Departure=F.LastCover;
    else
    {
        const FVector Sector=State.Time-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds?
            F.Seen.Last:C.Start+State.Layout.Forward(F.Team)*6000.;
        if(!Map.Road(C.Start) && Map.Sheltered(C.Start,Sector))
        {
            C.Departure={FCombatPosition::LocalSlot,C.Start,C.Start,{Sector},true};
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("reserve %.2f %d %d %.2f %.2f 0.0 0 Local %s"),
                State.Time,F.Id,C.Departure.Slot,C.Start.X*.01,C.Start.Y*.01,F.Label());
        }
    }
    auto Survey=[&]()
    {
        FVector Prev=C.Start;
        for(int I=F.Step;I<F.Path.Num();++I)
        {
            const FVector P=F.Path[I];
            if(Gap(P,Prev)<.5)continue;
            if(!Map.CanPass(Prev,P)){C={};return false;}
            C.Route.Add(P); C.Length+=float(Gap(P,Prev)); Prev=P;
        }
        if(C.Route.IsEmpty()){C={};return false;}
        C.bWaiting=true; C.Since=State.Time;
        SurveyExposure(F);
        return true;
    };
    if(!Survey())return false;
    // A designated heavy may need a distant firing post. When the final
    // exposed stretch outlasts the full-strength smoke window, first seek
    // real cover along the way. This is planning only: both legs still
    // require an actual screen and the final shot retains its task.
    constexpr float FullScreen=FCombatSmoke::FadeAt-FCombatSmoke::FullRadiusAt;
    const double ScreenReach=FullScreen*F.BoundSpeed(State.Rules,0.);
    if(F.Strike.Active() && C.Departure.Valid() && !Helping && C.Resume!=EMove::Resupply &&
        F.Position.Watch.Last==F.Strike.Target.GetValue() &&
        C.Rays.ContainsByPredicate([&](const auto& R){return R.Distance>ScreenReach;}) &&
        SelectCoverLeg(F,C.Exit,ECoverLeg::StageStrike))
    {
        const auto Departure=C.Departure;
        C={};
        C.Start=C.Entry=F.Foot; C.Exit=F.Path.Last();
        C.Departure=Departure; C.Resume=F.Action;
        if(!Survey())return false;
    }
    SetAction(F,EMove::Look);
    F.Move=FVector::ZeroVector;
    return true;
}

bool ACombatBattleSimulation::ClearCrossing(const FCombatFighter& F) const
{
    using namespace CoverTransit;
    const auto& C=F.Crossing;
    const auto& Map=RoutesRef();
    if(!C.bPickup && !Protected(Map,F.Position,C.Exit))return false;
    FVector Prev=F.Foot;
    for(FVector Next:C.Route)
    {
        if(!Map.CanPass(Prev,Next))return false;
        for(const auto& U:State.Units)
        {
            if(F.Id==U.Id || !U.Active())continue;
            const auto Near=FMath::ClosestPointOnSegment(U.Foot,Prev,Next);
            const bool Ally=U.Team==F.Team;
            if((Gap(Near,U.Foot)<(Ally?139.:105.) && Gap(Near,U.Foot)+1.<Gap(F.Foot,U.Foot)) ||
               Gap(U.Foot,C.Exit)<(Ally && C.Resume!=EMove::Resupply && !Map.IsIndoor(C.Exit)?345.:120.))return false;
            if(!U.Crossing.bRunning)continue;
            FVector Start=U.Foot;
            for(int I=U.Crossing.Index;I<U.Crossing.Route.Num();++I)
            {
                FVector A,B;
                const auto To=U.Crossing.Route[I];
                FMath::SegmentDistToSegmentSafe(Prev,Next,Start,To,A,B);
                if(Gap(A,B)<(Ally?285.:140.) && Gap(F.Foot,U.Foot)>Gap(A,B)+1.)return false;
                Start=To;
            }
        }
        for(const auto& V:State.Vehicles)if(V.BlocksBound(F.Foot,Prev,Next))return false;
        Prev=Next;
    }
    return true;
}

// If a wall disappears or a soldier is placed in the open there is no
// safe place to wait. Escape to the nearest available shelter immediately.
bool ACombatBattleSimulation::LeaveRoad(FCombatFighter& F,FVector Goal)
{
    using namespace CoverTransit;
    if(F.Firing())Witnesses.BurstInterrupted(F.Id);
    if(F.Throwing() && F.Pending.Owner>=0)CancelThrow(F,TEXT("exposed"));
    F.Pending={}; F.Burst=0;
    LetGo(F);
    F.Crossing={};
    if(!SelectCoverLeg(F,Goal,ECoverLeg::Recover))return false;
    if(!PlanCrossing(F))return false;
    auto& C=F.Crossing;
    C.bWaiting=false; C.bRecovery=C.bRunning=true; C.Since=State.Time;
    SetAction(F,EMove::Bound);
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("cover_recover %.3f %d at=%.2f,%.2f to=%.2f,%.2f"),
        State.Time,F.Id,F.Foot.X*.01,F.Foot.Y*.01,C.Exit.X*.01,C.Exit.Y*.01);
    return true;
}

void ACombatBattleSimulation::RunCrossing(FCombatFighter& F,float Dt)
{
    using namespace CoverTransit;
    auto& C=F.Crossing;
    const auto& Map=RoutesRef();
    SetAction(F,EMove::Bound);
    F.Mind.DiveUntil=F.Mind.ProneUntil=F.Mind.EvadeUntil=0;
    double Budget=F.BoundSpeed(State.Rules,F.Health)*Dt;
    const auto Before=F.Foot;
    while(Budget>.001 && C.Route.IsValidIndex(C.Index))
    {
        const FVector Target=C.Route[C.Index];
        const double D=Gap(Target,F.Foot);
        const double Step=FMath::Min(Budget,D);
        FVector Next;
        if(!GroundStep(Map,F.Foot,Target,Budget,Next))
        {
            // Retrace the walked bends to the sheltered origin if new
            // debris cuts off the far side. Never stop at a bend to fight.
            TArray<FVector> Back;
            for(int I=C.Index-1;I>=0;--I)Back.Add(C.Route[I]);
            Back.Add(C.Start);
            if(!C.bRecovery && C.Departure.Valid() && Map.CanPass(F.Foot,Back[0]))
            {
                F.BlockedAt=C.Exit; F.AvoidUntil=State.Time+8.f;
                F.Position=C.Departure; F.Position.bReady=false;
                C.Exit=C.Start; C.Start=F.Foot; C.Route=MoveTemp(Back); C.Index=0;
                C.bPickup=false; C.bRecovery=true; C.Rays.Reset();
                F.Path=C.Route; F.Step=0; F.FinalGoal=C.Exit;
                continue;
            }
            F.BlockedAt=C.Exit; F.AvoidUntil=State.Time+7.f;
            if(C.bRecovery || !LeaveRoad(F,F.FinalGoal))
            {
                C={};LetGo(F); F.Move=FVector::ZeroVector;
                SetAction(F,EMove::Hide);
                F.Mind.NextThink=State.Time;return;
            }
            continue;
        }
        F.AimPoint=Target;
        F.Foot=Next;
        F.Travel+=Step; C.Travelled+=float(Step);
        Budget-=Step;
        if(D<=Step){++C.Index;F.Step=C.Index;}
    }
    F.Move=(F.Foot-Before)/Dt; F.Move.Z=0; F.LastTransit=State.Time; F.Trapped=0;
    if(C.Route.IsValidIndex(C.Index))return;
    const bool Pickup=C.bPickup;
    const auto Resume=C.Resume;
    C.bRunning=false;
    F.Path.Reset(); F.Step=0; F.NextPlan=F.BoundUntil=0;
    F.Mind.NextThink=0;
    F.Mind.Travel.ResetLeg(F.Foot,F.FinalGoal,F.Travel,State.Time);
    if(F.AtCover())
    {
        // A short sidestep can reach behind a corner from which no graph
        // vertex is directly visible. Keep the bend actually traversed.
        if(F.Position.Slot==FCombatPosition::LocalSlot && C.Route.Num()==2 &&
           C.Departure.Valid() && !C.bRecovery && C.Length<State.Rules.Decisions.ExposedRunCm)
            F.Position.EntryBend=C.Route[0];
        F.LastCover=F.Position;
    }
    if(State.Squads[F.Squad].Helper==F.Id)
    {
        auto& Evac=State.Squads[F.Squad].Evac;
        Evac.LastProgress=State.Time;
        SetAction(F,EMove::Rescue);
        if(Pickup)
        {
            Rescue(F);
            if(Evac.Planned() && F.Action==EMove::Rescue)Rescue(F);
            if(F.Action!=EMove::Drag && !Evac.bInPlace)
            {
                const FVector Bank=C.Start;
                const auto Shelter=C.Departure;
                RecheckEvacuation(F,TEXT("pickup"));
                C={}; C.bRunning=true; C.bRecovery=true; C.Start=F.Foot; C.Exit=Bank;
                C.Route={Bank}; F.Path=C.Route; F.Step=0; F.Position=Shelter;
                SetAction(F,EMove::Bound);
                return;
            }
        }
    }
    else SetAction(F,Resume==EMove::Retreat?EMove::Retreat:EMove::Hide);
    C={};
}

bool ACombatBattleSimulation::CheckCrossing(FCombatFighter& F,float Dt)
{
    using namespace CoverTransit;
    const auto& Map=RoutesRef();
    auto& C=F.Crossing;
    auto& T=F.Mind.Travel;
    const float Now=State.Time;
    if(!C.bRunning && Map.Road(F.Foot))LeaveRoad(F,F.FinalGoal);
    if(C.bRunning){RunCrossing(F,Dt);return true;}
    if(F.Throwing())return C.bWaiting;
    if(!C.bWaiting)
    {
        if(!F.HasRoute())return false;
        // Tiny adjustments use the local collision and posture controller.
        if(F.Action==EMove::Peek || F.Action==EMove::Retract || F.Action==EMove::Evade ||
           F.Action==EMove::Crawl || (F.Action==EMove::Rescue &&
           State.Squads[F.Squad].Evac.Planned() && Gap(F.Foot,F.Path.Last())<160.))return false;
        if((Now<T.NextCrossing && Protected(Map,F.LastCover,F.Foot)) || !PlanCrossing(F))
        {
            F.Path.Reset(); F.Move=FVector::ZeroVector; F.Step=0;
            if(Protected(Map,F.LastCover,F.Foot))F.Position=F.LastCover;
            else F.Position={};
            F.Mind.NextThink=Now+.25f; F.NextBound=Now+1.f;
            F.Assignment.Result=ETaskResult::Blocked;
            if(State.Squads[F.Squad].Helper!=F.Id)SetAction(F,EMove::Hide);
            return true;
        }
    }
    F.Move=FVector::ZeroVector;
    if(Now<C.NextCheck)return true;
    C.NextCheck=Now+.17f;
    if(Now>=C.ReviewAt || C.Revision!=State.Tactics.Revision)SurveyExposure(F);
    const bool Exposed=!Protected(Map,C.Departure,F.Foot);
    const bool Emergency=Exposed && !C.bPickup && C.Resume==EMove::GetCover;
    const bool Pinned=F.Pressure.Pinned(Now) || Now-F.LastIncoming<.65f || F.Suppression>55.f;
    // The full edge can be clear above a doorstep although snapping the
    // very first footfall to ground puts it behind the lip. Reject it here
    // instead of logging a departure and an instant return every movement tick.
    FVector First;
    const bool Blocked=C.Route.IsEmpty() || !GroundStep(Map,F.Foot,C.Route[0],F.BoundSpeed(State.Rules,F.Health)*Dt,First)
        || !ClearCrossing(F);
    const bool InFlight=State.Projectiles.ContainsByPredicate([&](const auto& P){
        return P.Kind==ECombatPayload::Smoke && (P.Beneficiary==F.Id || Gap(P.End,C.Screen)<500.);});
    // The last canister may land at the end of the planning window. Keep
    // the reservation through its bloom, without granting early clearance.
    const bool Blooming=State.Smoke.ContainsByPredicate([&](const FCombatSmoke& S){
        return S.StoryStamp>=C.Since && Now-S.Born<FCombatSmoke::FullRadiusAt &&
            C.Rays.ContainsByPredicate([&](const auto& Ray){return C.ScreensLine(S.Origin,Ray);});
    });
    const bool Fresh=Now-C.Since<16.f || InFlight || Blooming;
    if((!Pinned || Emergency || C.Resume==EMove::GetCover) && Fresh && !Blocked)
    {
        FVector Point;
        int WidthPct=0;
        const bool Clear=CrossingProtected(F,Point,&WidthPct);
        if(Clear)
        {
            C.bRunning=true; C.bWaiting=false; C.bRecovery=Emergency;
            F.Path=C.Route; F.Step=0;
            if(C.Departure.Valid())F.Pressure.LeaveShelter(C.Start,Now);
            ++RoadAudit.Legs;
            if(!C.Rays.IsEmpty())++RoadAudit.Screened;
            if(WidthPct>0 && WidthPct<100)++RoadAudit.EdgeLegs;
            if(!F.Position.Valid() && !C.bPickup)++RoadAudit.Unsafe;
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("cover_leg %.3f %d from=%.2f,%.2f to=%.2f,%.2f length=%.2f bends=%d wait=%.2f shelter=%d rays=%d sources=%d forecast=%d screened=%d recovery=%d pickup=%d width_pct=%d"),
                Now,F.Id,F.Foot.X*.01,F.Foot.Y*.01,C.Exit.X*.01,C.Exit.Y*.01,C.Length*.01,
                C.Route.Num()-1,Now-C.Since,F.Position.Valid(),C.Rays.Num(),C.Threats.Num(),C.bForecast,
                !C.Rays.IsEmpty(),Emergency,C.bPickup,WidthPct);
            RunCrossing(F,Dt);
            return true;
        }
        if(InFlight || (Blooming && Now-C.Since>=16.f))return true;
        C.Screen=Point;
        if(Point!=C.Start && RequestCrossingSmoke(F))return true;
        ++C.Attempt;
        C.NextCheck=Now+.55f;
    }
    if(Fresh && (InFlight || Blooming || Now-C.Since<(Blocked?1.05f:2.6f)))return true;
    // No timeout or empty inventory grants permission. Keep the old wall,
    // mark the failed destination and plan a different covered approach.
    const FVector Failed=C.Exit;
    const auto Departure=C.Departure;
    C={};
    F.Path.Reset(); F.Step=0; F.Position=Departure;
    T.NextCrossing=Now+(Pinned?1.2f:1.65f);
    F.BlockedAt=Failed; F.AvoidUntil=Now+7.f;
    F.Mind.NextThink=Now+.18f; F.NextPlan=0;
    F.NextBound=F.NextCover=T.NextCrossing;
    if(State.Squads[F.Squad].Helper==F.Id)RecheckEvacuation(F,TEXT("crossing"));
    else
    {
        F.Assignment.Result=ETaskResult::Blocked;
        SetAction(F,EMove::Hide);
    }
    return true;
}
