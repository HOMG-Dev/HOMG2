#include "Combat/CombatBattle.h"

namespace TacticalCommand
{
using Phase=EBattlePhase;
using Duty=EBattleDuty;

const TCHAR* Name(Phase P)
{
    switch(P)
    {
        case Phase::Search:return TEXT("search");
        case Phase::Approach:return TEXT("approach");
        case Phase::Establish:return TEXT("establish");
        case Phase::Screen:return TEXT("screen");
        case Phase::Manoeuvre:return TEXT("manoeuvre");
        case Phase::Enter:return TEXT("enter");
        case Phase::Secure:return TEXT("secure");
        case Phase::Disengage:return TEXT("withdraw");
        default:return TEXT("regroup");
    }
}

double Leadership(const FCombatFighter& F)
{
    return F.Mind.Discipline*35.+F.Organisation*.36+F.Health*.14-F.Suppression*.21-
        (F.Action==ECombatAction::Drag || F.Action==ECombatAction::Aid?45.:0.);
}

double Firepower(const FCombatFighter& F)
{
    return F.Mind.SupportWeight+F.Mind.Discipline*.75+(F.AtCover()?1.:0.)+
        (F.Mind.bVisible?.9:0.)-.016*F.Suppression-(F.Kit.Role==ECombatRole::Medic?2.:0.)-
        (F.Ammo==0 && F.SpareMagazines==0?10.:0.);
}

void Split(FPartyPlan& Party,const FCombatWorldState& World)
{
    TArray<int32> Eligible;
    for(int Id:Party.Members)if(Id!=World.Squads[Party.Squad].Helper)Eligible.Add(Id);
    Eligible.Sort([&](int A,int B){
        const double Diff=Firepower(World.Units[A])-Firepower(World.Units[B]);
        return Diff==0?A<B:Diff>0.;});
    Party.Base.Reset();
    const int Count=Party.bSupporting?FMath::Max(0,Eligible.Num()-1):Eligible.Num()/2;
    for(int I=0;I<Count;++I)Party.Base.Add(Eligible[I]);
    Party.NextSplit=World.Time+World.Rules.Decisions.CoverDwell;
}

// Compare reachable flank staging points, not directions of individual path
// corners. A team may prefer a longer approach screened from several reports.
void PlanRoute(FPartyPlan& Party,const FCombatWorldState& World,const FCombatRouteProvider& Map)
{
    const auto& Q=World.Squads[Party.Squad];
    const FVector To=Party.Focus.Last-Party.Centre;
    const double Range=To.Size2D();
    const FVector Axis=To.GetSafeNormal2D(),Right(-Axis.Y,Axis.X,0.);
    const double Advance=FMath::Clamp(Range*.43,530.,double(World.Rules.Decisions.BoundMaxCm));
    double Best=1.e20;
    Party.Wing=0; Party.Entry=INDEX_NONE; Party.bUseSmoke=false;
    Party.Stage=Party.Objective;
    const auto& Grid=World.Tactics;
    if(Map.IsIndoor(Party.Focus.Last) && !Map.IsIndoor(Party.Centre) && Range<5000.)
    {
        for(int I=0;I<Grid.Entrances.Num();++I)
        {
            const auto& E=Grid.Entrances[I];
            const double Cost=FVector::Dist2D(Party.Centre,E.Outside)+FVector::Dist2D(E.Inside,Party.Focus.Last)*.6+
                1200.*Grid.PathRisk(Q.Team,Party.Centre,E.Outside,World.Time);
            if(Cost<Best){Best=Cost;Party.Stage=E.Outside;Party.Entry=I;}
        }
        if(Party.Entry>=0)return;
    }
    for(int Sign:{-1,1,0})
    {
        const FVector Desired=Party.Centre+Axis*Advance+Right*(Sign*FMath::Clamp(Range*.28,630.,2180.));
        const int J=Grid.StandingNode(Map,Desired,false);
        if(!Map.Nodes.IsValidIndex(J))continue;
        const auto& N=Map.Nodes[J];
        if(N.Nearby.IsEmpty() || FVector::Dist2D(N.Foot,Desired)>1240.)continue;
        // A centroid can lie inside a solid wall. Start on an actual man.
        const auto Start=World.Units[Party.Leader].Foot;
        const auto Path=Map.TacticalPath(Start,N.Foot,{},Party.Focus.Last,INDEX_NONE,true,
            {&Grid,Q.Team,World.Time});
        if(Path.IsEmpty())continue;
        FVector Prev=Start;
        double Cost=0.,Exposure=0.;
        for(FVector P:Path)
        {
            const double Length=FVector::Dist2D(P,Prev);
            const auto Mid=Map.Ground((Prev+P)*.5);
            const bool InSight=Map.Sees(Mid+FVector(0,0,132.),Party.Focus.Last+FVector(0,0,147.));
            Exposure+=Length*(Grid.PathRisk(Q.Team,Prev,P,World.Time)+(InSight?1.:0.));
            Cost+=Length;
            Prev=P;
        }
        Cost+=Exposure*2.7+(N.bRoad?900.:0.)+(N.CoverMask?0.:390.)+(Sign==0?950.:0.);
        if(Party.Partner>=0 && Sign && Sign!=(Party.Squad<Party.Partner?1:-1))Cost+=1100.;
        if(World.Time<Party.AvoidWingUntil && Sign==Party.FailedWing)Cost+=3200.;
        if(Cost<Best)
        {
            Best=Cost; Party.Stage=N.Foot; Party.Wing=Sign;
            Party.bUseSmoke=Exposure>World.Rules.Decisions.ExposedRunCm && Range>2400.;
        }
    }
}

FVector SearchObjective(const FPartyPlan& Party,const FCombatWorldState& World,const FCombatRouteProvider& Map)
{
    const auto& Q=World.Squads[Party.Squad];
    const auto& Leader=World.Units[Party.Leader];
    if(Leader.Order.Active())return Leader.Order.Anchor;
    if(Q.Radio.Enemy>=0 && World.Time-Q.Radio.Stamp<Q.Memory(World.Rules.Decisions)*2.f &&
        FVector::Dist2D(Party.Centre,Q.Radio.Last)>850.)return Q.Radio.Last;
    const FVector Desired=World.Layout.PatrolPoint(Q.Team,Q.TeamIndex,Party.Serial);
    // Project to a connected, unpaved staging area. A named objective is
    // optional and the graph need not be centred on the world origin.
    double Best=1.e18;
    FVector Result=Party.Centre;
    for(const auto& N:Map.Nodes)
    {
        if(N.Nearby.IsEmpty())continue;
        const double Score=FVector::DistSquared2D(N.Foot,Desired)+(N.bRoad?FMath::Square(1280.):0.);
        if(Score<Best){Result=N.Foot;Best=Score;}
    }
    return Result;
}
}

void ACombatBattleSimulation::CoordinateForces()
{
    const float Cycle=State.Rules.Scenario.SmokeDeliverySeconds;
    if(Cycle>0 && State.Rules.Scenario.bRearSupply)for(int Team=0;Team<2;++Team)
    {
        if(State.Depots[Team].IsEmpty() || State.Time<State.SmokeDelivery[Team])continue;
        State.SmokeDelivery[Team]=State.Time+Cycle;
        const int Capacity=State.SmokeCapacity(Team);
        const int Arrived=FMath::Clamp(Capacity-State.SmokeStock[Team],0,(Capacity+1)/2);
        State.SmokeStock[Team]+=Arrived;
        if(bTrace && Arrived>0)UE_LOG(LogCombat,Display,TEXT("smoke_delivery %.3f %d %d %d"),
            State.Time,Team,Arrived,State.SmokeStock[Team]);
    }
    using namespace TacticalCommand;
    for(auto& Q:State.Squads)
    {
        int32 Count=0,Busy=0;
        float Morale=0.f;
        double Best=-1.e9;
        int Leader=INDEX_NONE;
        for(auto& F:State.Units)
        {
            if(F.Squad!=Q.Id || !F.Active())continue;
            ++Count; Morale+=F.Organisation;
            if(F.Stamina<20 || F.Suppression>56)++Busy;
            const double Score=Leadership(F)+(F.Id==Q.Leader?13.:0.);
            if(Score>Best){Best=Score; Leader=F.Id;}
        }
        Q.Leader=Leader;
        if(!Count)continue;
        // Experience and current morale are separate. Only time with
        // another surviving member counts toward group experience.
        if(Count>1)Q.Bond+=float(State.Rules.Decisions.MovementSteps)/30.f;
        Q.Cohesion=FMath::Clamp(Morale/Count-22.f*(1.f-float(Count)/Q.Strength),0.f,100.f);
        if(Q.bWithdrawing && State.Time>=Q.RallyUntil)Q.bWithdrawing=false;
        if(!Q.bWithdrawing && State.Time>=Q.NextWithdrawal && Count>1 &&
            (Q.Cohesion<40 || Busy*2>Count) && State.Time-Q.Radio.Stamp<5.f)
        {
            Q.bWithdrawing=true; Q.RallyUntil=State.Time+6.f; Q.NextWithdrawal=State.Time+27.f;
        }
        AssignRescue(Q.Id);
    }
    for(auto& P:State.Parties)P.Members.Reset();
    for(auto& F:State.Units)
    {
        if(!F.Active())continue;
        FPartyPlan* P=State.Parties.FindByPredicate([&](const auto& Candidate){
            return Candidate.Squad==F.Squad && Candidate.OrderId==F.Order.Task;});
        if(!P)
        {
            P=&State.Parties.AddDefaulted_GetRef();
            P->Squad=F.Squad; P->OrderId=F.Order.Task; P->Since=State.Time;
        }
        P->Members.Add(F.Id);
    }
    State.Parties.RemoveAll([](const FPartyPlan& P){return P.Members.IsEmpty();});
    for(auto& P:State.Parties)
    {
        const auto& Q=State.Squads[P.Squad];
        P.Centre=FVector::ZeroVector;
        int Participating=0;
        double Best=-1.e9;
        for(int Id:P.Members)
        {
            auto& F=State.Units[Id];
            const bool Detached=Id==Q.Helper || F.Action==ECombatAction::Resupply;
            if(!Detached){P.Centre+=F.Foot;++Participating;}
            const double Score=Leadership(F)+(Id==Q.Leader?15.:0.)-(Detached?200.:0.);
            if(Score>Best){Best=Score;P.Leader=Id;}
        }
        P.Centre=Participating?P.Centre/Participating:State.Units[P.Leader].Foot;
        const auto& Lead=State.Units[P.Leader];
        Best=-1.e9;
        FCombatContact Focus;
        for(const auto& C:Q.Contacts)
        {
            if(C.Enemy<0 || !C.bVisual || State.Time-C.Stamp>Q.Memory(State.Rules.Decisions))continue;
            const double D=FVector::Dist2D(P.Centre,C.Last);
            const bool Area=InAttackArea(Lead.Order,C.Last);
            if(Lead.Order.Attacking() && !Area && D>2800.)continue;
            const bool Retain=P.Focus.Enemy==C.Enemy && State.Time-P.FocusSince<State.Rules.Decisions.CoverSettle && State.Time-C.Stamp<State.Rules.Decisions.FireWindow;
            const double Value=(Retain?7.:0.)+(Area?5.:0.)+(P.Focus.Enemy==C.Enemy?1.8:0.)-D/5600.-(State.Time-C.Stamp)*.63;
            if(Value>Best){Best=Value;Focus=C;}
        }
        if(Focus.Enemy!=P.Focus.Enemy)P.FocusSince=State.Time;
        if(Focus.Enemy!=P.Focus.Enemy && FVector::Dist2D(P.Focus.Last,Focus.Last)>1800.)
        {
            // A different sighting can change who we engage without redirecting
            // an entire element already on its way to a crossing.
            if(P.Phase!=Phase::Manoeuvre)P.NextPlan=0;
            P.LastSupport=-1000.f;
        }
        P.Focus=Focus;
        P.Partner=INDEX_NONE; P.bSupporting=false;
    }
    // Pair parties covering the same sector. Never borrow another commander's
    // people or divert a move-only assignment. Every party has one partner.
    for(auto& A:State.Parties)
    {
        if(A.Partner>=0 || A.Focus.Enemy<0 || State.Units[A.Leader].Order.Kind==ECombatOrder::Move)continue;
        FPartyPlan* Closest=nullptr;
        double Gap=10200.;
        for(auto& B:State.Parties)
        {
            if(A.Squad==B.Squad || State.Squads[B.Squad].Team!=State.Squads[A.Squad].Team || B.Partner>=0 ||
               B.Focus.Enemy<0 || FVector::Dist2D(B.Focus.Last,A.Focus.Last)>2400. ||
               State.Units[B.Leader].Order.Kind==ECombatOrder::Move)continue;
            const double D=FVector::Dist2D(A.Centre,B.Centre);
            if(D<Gap){Gap=D;Closest=&B;}
        }
        if(!Closest)continue;
        auto& B=*Closest;
        A.Partner=B.Squad; B.Partner=A.Squad;
        auto Rating=[&](const FPartyPlan& P){
            double Sum=FVector::Dist2D(P.Centre,P.Focus.Last)*.0001;
            for(int Id:P.Members)Sum+=State.Units[Id].Mind.SupportWeight;
            return Sum;
        };
        A.bSupporting=Rating(A)>Rating(B);
        B.bSupporting=!A.bSupporting;
    }
    for(auto& P:State.Parties)RefreshParty(P);
    if(!State.bCQBProbe)for(const auto& Q:State.Squads)if(Q.Leader>=0)PlanSupport(Q.Id);
}

void ACombatBattleSimulation::RefreshParty(FPartyPlan& P)
{
    using namespace TacticalCommand;
    const auto& Map=RoutesRef();
    const auto& Q=State.Squads[P.Squad];
    const auto& Lead=State.Units[P.Leader];
    const float Now=State.Time;
    const int Count=P.Members.Num();
    const bool Contact=P.Focus.Enemy>=0;
    const bool MoveOnly=Lead.Order.Kind==ECombatOrder::Move;
    const bool Ordered=Lead.Order.Active();
    const double Range=Contact?FVector::Dist2D(P.Centre,P.Focus.Last):1.e8;
    const float Age=Now-P.Since;
    const bool Replan=Now>=P.NextPlan;
    const bool Broken=P.Base.ContainsByPredicate([&](int Id){return !P.Members.Contains(Id) || Id==Q.Helper;});
    // Do not swap the moving element on a timer while it is crossing.
    if(Broken || !P.InitialStrength || (Now>=P.NextSplit && P.Phase!=Phase::Manoeuvre &&
        P.Phase!=Phase::Enter && P.Phase!=Phase::Screen))Split(P,State);
    if(!P.InitialStrength)P.InitialStrength=Count;
    int Ready=0,Pinned=0,Arrived=0,Movers=0,Blocked=0;
    for(int Id:P.Members)
    {
        const auto& F=State.Units[Id];
        if(F.Assignment.Result==ETaskResult::Blocked)++Blocked;
        if(F.Pressure.Pinned(Now) || F.Suppression>48.f)++Pinned;
        if(F.Order.bArrived || AtOrderedPosition(F))++Arrived;
        if(P.Base.Contains(Id))
        {
            if(F.Assignment.Result==ETaskResult::Ready && F.Suppression<55.f &&
                (F.Mind.bVisible || Now-F.LastShot<3.f))++Ready;
        }
        else if(Id!=Q.Helper)++Movers;
    }
    if(Contact)
    {
        for(const auto& F:State.Units)
            if((F.Squad==P.Partner || (F.Squad==P.Squad && F.Order.Task==P.OrderId)) && F.Active() &&
               FVector::Dist2D(F.BurstTarget.Last,P.Focus.Last)<2150. && F.LastShot>P.LastSupport)
                P.LastSupport=F.LastShot;
        for(const auto& V:State.Vehicles)
            if(V.Active() && V.Assigned==P.Squad && V.LastShot>P.LastSupport && FVector::Dist2D(V.Aim,P.Focus.Last)<2300.)
                P.LastSupport=V.LastShot;
    }
    const bool Fire=Now-P.LastSupport<State.Rules.Decisions.FireWindow;
    // Estimate the response in OUR sector from observed gunfire and near
    // misses. Never read an opponent's hidden suppression or current target.
    int Retaliating=0,Known=0;
    for(const auto& R:Q.Contacts)
    {
        if(!Contact || !R.bVisual || Now-R.Stamp>5.f || FVector::Dist2D(R.Last,P.Focus.Last)>2300.)continue;
        ++Known;
        const auto& Gun=Q.ObservedFire[State.Units[R.Enemy].Number];
        if(Now-Gun.Stamp<1.8f)++Retaliating;
    }
    const bool Advantage=Known>0 && Retaliating*2<Known && Pinned*3<Count;
    const float Wait=Advantage?3.f:4.f;
    P.bEstablished=Fire || Ready>0;
    const bool Screen=Contact && Obscuration(P.Centre+FVector(0,0,124),P.Focus.Last+FVector(0,0,135))>=FCombatSmoke::BlockThreshold;
    auto Change=[&](Phase Desired)
    {
        if(P.Phase==Desired)return;
        P.Heading=FVector::ZeroVector;
        if(Desired==Phase::Search || Desired==Phase::Approach){P.Entry=INDEX_NONE;P.Wing=0;}
        P.Phase=Desired; P.Since=Now; P.LastProgress=Now; P.BestDistance=1.e9; P.NextPlan=0;
        if(Desired==Phase::Establish){Split(P,State); P.InitialStrength=Count;}
        if(Desired==Phase::Manoeuvre)
        {
            P.Objective=P.Focus.Last;
            PlanRoute(P,State,Map);
            P.NextPlan=Now+State.Rules.Decisions.CoverSettle;
        }
        if(Desired==Phase::Disengage)
        {
            const auto Away=Contact?(P.Centre-P.Focus.Last).GetSafeNormal2D():-State.Layout.Forward(Q.Team);
            P.Stage=P.Centre+Away*1140.;
        }
        if(Desired==Phase::Regroup)P.Stage=P.Centre;
        if(Desired==Phase::Enter)P.Cleared=0;
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("plan %.2f squad=%d task=%llu leader=%d members=%d phase=%s support=%d partner=%d"),
            Now,P.Squad,P.OrderId,P.Leader,Count,Name(P.Phase),P.bEstablished,P.Partner);
    };
    const bool Losses=P.InitialStrength>=3 && Count*2<=P.InitialStrength && Contact && Pinned>0;
    if(P.Phase==Phase::Disengage)
    {
        if(Age>6.f || (!Q.bWithdrawing && Age>2.f && Pinned==0))Change(Phase::Regroup);
    }
    else if(P.Phase==Phase::Regroup)
    {
        if(Age>3.8f){P.InitialStrength=Count;Change(Contact?Phase::Establish:Phase::Search);}
    }
    else if(Q.bWithdrawing || Losses)Change(Phase::Disengage);
    else if(Ordered && Arrived==Count && (!Contact || MoveOnly))Change(Phase::Secure);
    else if(MoveOnly || !Contact)Change(Ordered?Phase::Approach:Phase::Search);
    else if(P.Phase==Phase::Search || P.Phase==Phase::Approach || P.Phase==Phase::Secure)Change(Phase::Establish);
    else if(P.Phase==Phase::Establish)
    {
        if(Replan){PlanRoute(P,State,Map); P.NextPlan=Now+4.5f;}
        if(!P.bSupporting && Pinned*2<=Count && (Movers || Count==1) &&
           ((Age>Wait && (Fire || Screen)) || Age>8.f))
            Change(P.bUseSmoke && !Screen?Phase::Screen:Phase::Manoeuvre);
        else if(P.bSupporting && Age>12.f && !Fire)Change(Phase::Manoeuvre);
    }
    else if(P.Phase==Phase::Screen)
    {
        if(Screen || Age>4.4f)Change(Phase::Manoeuvre);
    }
    else if(P.Phase==Phase::Manoeuvre)
    {
        if(P.NextPlan<=0){PlanRoute(P,State,Map);P.NextPlan=Now+6.f;}
        double Progress=0.;
        int MovingCount=0,AtStage=0;
        for(int Id:P.Members)if(!P.Base.Contains(Id) && Id!=Q.Helper)
        {
            const auto& U=State.Units[Id];
            const double D=FVector::Dist2D(U.Foot,P.Stage);
            Progress+=D;++MovingCount;
            if(D<480. || (U.Assignment.bGoal && U.Assignment.Phase==Phase::Manoeuvre &&
               FVector::Dist2D(U.Foot,U.Assignment.Goal)<235. && D<1250.))++AtStage;
        }
        Progress=MovingCount?Progress/MovingCount:1.e9;
        const bool ArrivedTogether=MovingCount && AtStage*2>=MovingCount && Age>=State.Rules.Decisions.CoverCommit;
        if(Progress<P.BestDistance-125.){P.LastProgress=Now;P.BestDistance=Progress;}
        if(Range<1650. || (ArrivedTogether && State.Tactics.Entrances.IsValidIndex(P.Entry)))Change(Phase::Enter);
        else if(ArrivedTogether)
        {
            // Leapfrog after an actual bound. The newly arrived element holds
            // while the previous base advances to the next protected point.
            TArray<int32> Relieved;
            for(int Id:P.Members)if(Id!=Q.Helper && !P.Base.Contains(Id))Relieved.Add(Id);
            ++P.Bounds;
            Change(Phase::Establish);
            if(!Relieved.IsEmpty() && Relieved.Num()<Count)
            {
                P.Base=MoveTemp(Relieved);P.NextSplit=Now+7.5f;
            }
        }
        else if((!P.bEstablished && !Screen && Pinned>0 && Age>2.f) ||
            Now-P.LastProgress>State.Rules.Decisions.StallSeconds || Age>14.f || Blocked==Count)
        {
            P.FailedWing=P.Wing;P.AvoidWingUntil=Now+14.f;
            Change(Phase::Establish);
        }
    }
    else if(P.Phase==Phase::Enter && Age>9.f)Change(Phase::Establish);
    if(P.Phase==Phase::Search)
    {
        int ReadyToSweep=0,Searching=0;
        for(int Id:P.Members)
        {
            const auto& U=State.Units[Id];
            if(Id==Q.Helper || U.Action==ECombatAction::Resupply)continue;
            ++Searching;
            if(U.Assignment.bGoal && FVector::Dist2D(U.Assignment.Goal,U.Foot)<=175.)++ReadyToSweep;
        }
        if(Now>=P.NextPlan || (Age>2.5f && FVector::Dist2D(P.Centre,P.Objective)<730.) ||
           (Age>State.Rules.Decisions.StallSeconds && Searching && ReadyToSweep*2>=Searching))
        {
            P.Objective=SearchObjective(P,State,Map);
            P.Heading=(P.Objective-P.Centre).GetSafeNormal2D();
            P.NextPlan=Now+FMath::Clamp(float(FVector::Dist2D(P.Centre,P.Objective)/225.)+9.f,12.f,62.f);
            P.Since=Now; ++P.Serial;
        }
    }
    else if(P.Phase==Phase::Approach || P.Phase==Phase::Secure)P.Objective=Lead.Order.Anchor;
    else if(Contact && (P.Heading.IsNearlyZero() || Replan || P.Phase==Phase::Enter))
    {
        if(P.Heading.IsNearlyZero() || FVector::Dist2D(P.Objective,P.Focus.Last)>State.Rules.Decisions.PositionMarginCm)
            P.Objective=P.Focus.Last;
    }
    const bool Flank=P.Phase==Phase::Manoeuvre;
    const bool Assault=P.Phase==Phase::Enter;
    if(P.Heading.IsNearlyZero())P.Heading=(P.Objective-P.Centre).GetSafeNormal2D();
    const FVector Axis=P.Heading.IsNearlyZero()?State.Layout.Forward(Q.Team):P.Heading;
    const FVector Across(-Axis.Y,Axis.X,0.);
    const bool Tight=Map.IsIndoor(P.Centre) ||
        (!Map.CanPass(P.Centre,P.Centre+Across*500.) && !Map.CanPass(P.Centre,P.Centre-Across*500.));
    const bool AtDoor=State.Tactics.Entrances.IsValidIndex(P.Entry);
    if(Assault && AtDoor && P.Cleared<State.Tactics.Sectors.Num())
    {
        const FVector Sector=State.Tactics.Sectors[P.Cleared];
        if(P.Members.ContainsByPredicate([&](int Id){
            const auto& F=State.Units[Id];
            return FVector::Dist2D(F.Foot,Sector)<400. && VisibleLine(F.Eye(),Sector+FVector(0,0,110));}))++P.Cleared;
    }
    int Index=0;
    for(int Id:P.Members)
    {
        auto& F=State.Units[Id];
        const auto Before=F.Assignment;
        auto& A=F.Assignment;
        A={}; A.Phase=P.Phase; A.Focus=P.Focus; A.SupportingSquad=P.Partner;
        const bool Rear=P.Base.Contains(Id);
        const bool Held=Rear && (Flank || (Assault && Age<3.5f));
        A.bCovering=Contact && !MoveOnly && (Held || P.Phase==Phase::Establish || P.Phase==Phase::Screen ||
            (P.bSupporting && Rear) || (P.Phase==Phase::Disengage && Rear && Age<2.1f));
        A.bCanMove=!A.bCovering && (Fire || Screen || !F.Pressure.bLocalDanger || (Flank && P.Wing!=0));
        A.Duty=A.bCovering?Duty::Support:Assault?Duty::Point:Contact?Duty::Move:Duty::Scout;
        if(P.Phase==Phase::Secure)A.Duty=Duty::Guard;
        if(Id==Q.Helper){A.Duty=Duty::Rescue; A.bCovering=false;}
        F.Group=Rear?0:1;
        F.bOverwatch=A.bCovering && F.AtCover() && !Map.Road(F.Foot) && (F.Mind.bVisible || Now-F.LastShot<3.5f);
        if((P.Phase==Phase::Disengage || P.Phase==Phase::Regroup) && !A.bCovering)
        {
            const int J=FormationPost(F,P.Stage+Across*((Index%2?-1.:1.)*((Index+1)/2)*(Tight?270.:620.)));
            if(Map.Nodes.IsValidIndex(J)){A.Goal=Map.Nodes[J].Foot; A.bGoal=true;}
        }
        else if(!MoveOnly && P.Phase!=Phase::Secure && P.Phase!=Phase::Regroup)
        {
            FVector Destination=Flank && !A.bCovering?P.Stage:P.Objective;
            const bool HoldingBase=A.bCovering && F.AtCover() && !Map.Road(F.Foot) &&
                (F.bOverwatch || (F.AtCover() && Now-F.Arrival<State.Rules.Decisions.CoverSettle) ||
                 (Flank && Now-P.Since<State.Rules.Decisions.CoverCommit && !F.HasRoute()));
            if(Assault && AtDoor)
            {
                const auto& Portal=State.Tactics.Entrances[P.Entry];
                Destination=!Map.IsIndoor(F.Foot)?Portal.Inside:
                    State.Tactics.Sectors.IsValidIndex(P.Cleared)?State.Tactics.Sectors[P.Cleared]:P.Focus.Last;
            }
            if(HoldingBase)Destination=F.Position.Valid()?F.Position.Hide:F.Foot;
            else if(!Ordered || Flank || Assault)
            {
                const int Rank=(Index+1)/2;
                const double Offset=Tight?((Index%2)?90.:-90.):(Index%2?1.:-1.)*Rank*(Flank?560.:685.);
                const double Depth=Tight?Index*285.:Rank*295.+(F.Kit.Role==ECombatRole::Scout?-390.:0.);
                if(!Assault || !AtDoor)Destination+=Across*Offset-Axis*Depth;
                if(Contact && !Flank && !Assault && Range>2600.)Destination-=Axis*FMath::Min(2200.,Range*.38);
            }
            else Destination=F.Order.Slot;
            if(Ordered && !Flank && (!Assault || !InAttackArea(F.Order,Destination)))Destination=F.Order.Slot;
            if(Ordered && F.Order.bArrived && !InAttackArea(F.Order,Destination))Destination=F.Order.Slot;
            if(HoldingBase){A.bGoal=true; A.Goal=Destination;}
            else if(!Ordered || Flank || Assault)
            {
                // Keep a formation slot long enough to walk to it. Reassign
                // when the objective changes, or that route has actually failed.
                const double Delta=FVector::Dist2D(Before.Goal,Destination);
                const bool Travelling=F.Crossing.Busy() || (F.HasRoute() && !F.Position.Valid() &&
                    (F.Action==ECombatAction::Search || F.Action==ECombatAction::Flank) &&
                    FVector::Dist2D(F.Foot,Before.Goal)>165. && Before.CommitUntil>Now &&
                    FVector::Dist2D(F.FinalGoal,Before.Goal)<State.Rules.Decisions.PositionMarginCm);
                const bool Keep=Before.bGoal && Before.Result!=ETaskResult::Blocked &&
                    ((Travelling && !Ordered && !Assault) || (Before.Phase==A.Phase &&
                    (Delta<State.Rules.Decisions.PositionMarginCm || (Delta<820. && F.SearchUntil>Now))));
                if(Keep){A.bGoal=true;A.Goal=Before.Goal; A.CommitUntil=Before.CommitUntil;}
                else
                {
                    const int Node=FormationPost(F,Destination);
                    if(Map.Nodes.IsValidIndex(Node))
                    {
                        A.Goal=Map.Nodes[Node].Foot;A.bGoal=true;
                        F.SearchPoint=A.Goal;F.SearchUntil=Now+8.f;
                        // A route around a wall can take much longer than the
                        // straight line to the slot. Protect the current leg,
                        // while local danger, orders and blocked paths preempt it.
                        const auto& Rules=State.Rules.Decisions;
                        const double Pace=Rules.WalkSpeed*F.Kit.PaceScale;
                        A.CommitUntil=Now+FMath::Clamp(float(Rules.BoundMaxCm/Pace)+Rules.CoverCommit,
                            Rules.CoverCommit,14.f);
                    }
                }
            }
        }
        if(!A.bGoal)F.SearchUntil=0;
        if(A.Phase!=Before.Phase || A.Duty!=Before.Duty)F.Mind.NextThink=0;
        if(F.Mind.Travel.Failures>=2 && F.Mind.Travel.AvoidUntil>Now && !F.Firing() && Id!=Q.Helper)
        {
            A.Result=ETaskResult::Blocked; ++Index; continue;
        }
        A.Result=F.Ammo==0 && !F.SpareMagazines?ETaskResult::Dry:F.Pressure.Pinned(Now)?ETaskResult::Pinned:
            F.Throwing() || F.Id==Q.Helper?ETaskResult::Busy:F.Firing() ||
            (F.AtCover() && F.Mind.bVisible)?ETaskResult::Ready:
            A.bGoal && !F.HasRoute() && Now-F.LastTransit>3.f && FVector::Dist2D(F.Foot,A.Goal)>550.?
            ETaskResult::Blocked:ETaskResult::Moving;
        ++Index;
    }
}
