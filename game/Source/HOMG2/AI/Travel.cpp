#include "Combat/CombatBattle.h"

bool FTravelMemory::ReturnsToStart(FVector Foot,FVector Bend,TConstArrayView<FVector> Path)
{
    const double Radius=FMath::Min(195.,FVector::Dist2D(Foot,Bend)*.62);
    double Left=FVector::Dist2D(Foot,Bend)+480.;
    for(const FVector& P:Path)
    {
        FVector Start=Bend, End=P;
        Start.Z=End.Z=Foot.Z;
        if(FMath::PointDistToSegmentSquared(Foot,Start,End)<Radius*Radius)return true;
        Left-=FVector::Dist2D(Bend,P);
        if(Left<=0.)break;
        Bend=P;
    }
    return false;
}

void FTravelMemory::RecordCourse(FVector Foot,float Now)
{
    if(Now-SampleAt>2.f){Sample=Foot;SampleAt=Now;return;}
    const FVector Delta=Foot-Sample;
    if(Delta.SizeSquared2D()<FMath::Square(165.))return;
    Course=Delta.GetSafeNormal2D(); CourseAt=Now;
    Sample=Foot; SampleAt=Now;
}

bool FTravelMemory::AwaitTurn(FVector Next,float Now,float Commit)
{
    // Only an actual reversal needs confirmation. Ordinary changes of
    // heading, corners and interrupted travel pass through immediately.
    if(Course.IsNearlyZero() || Now-CourseAt>Commit+1.5f || Course.Dot(Next)>-.72)
    {
        TurnSince=-1;
        return false;
    }
    if(TurnSince<0)TurnSince=Now;
    if(Now-TurnSince<Commit)return true;
    TurnSince=-1; Course=FVector::ZeroVector; SampleAt=-1000;
    return false;
}

void FTravelMemory::ResetLeg(FVector Foot,FVector Goal,double Walked,float Now)
{
    Anchor=Foot; LastGoal=Goal; Travel=Walked;
    MeasuredAt=LastGain=Now; Best=FVector::Dist2D(Foot,Goal);
}

bool FTravelMemory::Observe(FVector Foot,FVector Goal,double Walked,float Now,float Interval)
{
    if(MeasuredAt<0 || FVector::Dist2D(LastGoal,Goal)>360.)
    {
        ResetLeg(Foot,Goal,Walked,Now);
        return false;
    }
    // Measure against the same objective throughout the observation window.
    // A squad slot drifting a few centimetres cannot constitute progress.
    const double Left=FVector::Dist2D(Foot,LastGoal);
    if(Left<Best-95.)
    {
        Best=Left; LastGain=Now;
        if(Now>=AvoidUntil)Failures=0;
    }
    const double Distance=FVector::Dist2D(Anchor,Foot);
    const bool Returned=Walked-Travel>475. && Distance<155. && Now-MeasuredAt>1.6f;
    // Going around a long wall can be useful even when the straight line grows.
    const bool Stopped=Now-LastGain>=Interval && Distance<280.;
    if(Returned || Stopped || Now-MeasuredAt>=Interval)ResetLeg(Foot,Goal,Walked,Now);
    return Returned || Stopped;
}

bool ACombatBattleSimulation::TakeDetour(FCombatFighter& F,FVector Goal)
{
    const auto& Map=RoutesRef();
    const auto& Rules=State.Rules.Decisions;
    auto& T=F.Mind.Travel;
    const float Now=State.Time;
    const bool Threat=Now-F.Seen.Stamp<Rules.MemorySeconds;
    const FVector Forward=(Goal-F.Foot).GetSafeNormal2D();
    const FVector Right(-Forward.Y,Forward.X,0.);
    const double Left=FVector::Dist2D(Goal,F.Foot);
    const double Reach=Rules.BoundMaxCm;
    const double StartRisk=State.Tactics.Cost(F.Team,F.Foot,Now);
    struct FOption {FVector Point; double Cost;};
    TArray<FOption> Options;
    TArray<int> Posts;
    State.Tactics.NearbyPosts(F.Foot,Reach,Posts);
    for(int I:Posts)
    {
        const auto& N=Map.Nodes[I];
        const FVector P=N.Foot;
        const double D=FVector::Dist2D(F.Foot,P);
        const double Gain=Left-FVector::Dist2D(Goal,P);
        if(D<210. || D>Reach || Gain< -220. ||
            (Now<T.AvoidUntil && FVector::Dist2D(P,T.Avoid)<230.) || Map.Road(P))continue;
        if(F.Order.bArrived && F.Order.Attacking() && !InAttackArea(F.Order,P))continue;
        const double Risk=State.Tactics.Cost(F.Team,P,Now);
        if(Risk>=10. || Risk>StartRisk+2.)continue;
        if(State.Units.ContainsByPredicate([&](const auto& U){
            return U.Id!=F.Id && !U.bDead && (FVector::Dist2D(U.Foot,P)<165. ||
                (U.Team==F.Team && U.HasRoute() && FVector::Dist2D(U.FinalGoal,P)<170.));}))continue;
        if(State.Vehicles.ContainsByPredicate([&](const auto& V){return FVector::Dist2D(V.Foot,P)<195.;}))continue;
        if(!Map.CanPass(F.Foot,P) || !SafeLeg(F,F.Foot,P,false) || Map.CrossesRoad(F.Foot,P))continue;
        const bool Protected=Map.Sheltered(P,Threat?F.Seen.Last:P+State.Layout.Forward(F.Team)*6000.);
        if(!Protected)continue;
        if(Threat && !Protected && Now-F.LastIncoming<2.5f &&
            FVector::Dist2D(P,F.Seen.Last)<FVector::Dist2D(F.Foot,F.Seen.Last)-90.)continue;
        const double Side=(P-F.Foot).Dot(Right);
        const double Cost=.47*D-Gain+Risk*145.+
            115.*State.Tactics.PathRisk(F.Team,F.Foot,P,Now)-(Protected?430.:N.CoverMask?100.:0.)+
            (Side*T.Side<0.?100.:0.);
        Options.Add({P,Cost});
    }
    Options.Sort([](const auto& A,const auto& B){return A.Cost<B.Cost;});
    for(int I=0;I<FMath::Min(Options.Num(),6);++I)
    {
        const FVector P=Options[I].Point;
        TArray<FVector> Continuation;
        if(FVector::Dist2D(P,Goal)>80.)
        {
            const TOptional<FVector> Known=Threat?TOptional<FVector>(F.Seen.Last):TOptional<FVector>();
            if(Map.CanPass(P,Goal) && FVector::Dist2D(P,Goal)<Rules.BoundMaxCm)Continuation.Add(Goal);
            else Continuation=Map.TacticalPath(P,Goal,{},Known,INDEX_NONE,true,{&State.Tactics,F.Team,Now});
            if(Continuation.IsEmpty() || FVector::Dist2D(Continuation.Last(),Goal)>80.)continue;
            // Reject a cul-de-sac even when the planner puts a short start
            // connector before the edge that doubles back into the blockage.
            if(FTravelMemory::ReturnsToStart(F.Foot,P,Continuation))continue;
        }
        if(F.AtCover())F.Pressure.LeaveShelter(F.Position.Hide,Now);
        LetGo(F);
        T.Escape=P;
        T.DetourUntil=Now+FMath::Max(Rules.CoverCommit,float(FVector::Dist2D(P,F.Foot)/170.)+.75f);
        T.Side=(P-F.Foot).Dot(Right)>=0.?1:-1;
        F.Path={P}; F.Step=0; F.FinalGoal=P; F.BoundUntil=0; F.NextPlan=T.DetourUntil;
        if(!Continuation.IsEmpty())
        {
            F.Path.Append(Continuation);
            F.FinalGoal=Goal;
        }
        SetAction(F,ECombatAction::Bound);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("relocate %.2f %d road=0 failures=%d to=%.1f,%.1f"),
            Now,F.Id,T.Failures,P.X*.01,P.Y*.01);
        return true;
    }
    return false;
}

bool ACombatBattleSimulation::ResolveStall(FCombatFighter& F,FVector Goal)
{
    auto& T=F.Mind.Travel;
    const auto& Rules=State.Rules.Decisions;
    const float Now=State.Time;
    const bool Engaged=F.Pressure.Pinned(Now) || Now-F.LastIncoming<2.5f || Now-F.LastShot<3.5f ||
        (F.Mind.bVisible && FVector::Dist2D(F.Seen.Last,F.Foot)<FCombatPressure::CloseRange);
    if(T.DetourUntil>0)
    {
        if(!Engaged && F.Action==ECombatAction::Bound && F.HasRoute() && F.Step==0 &&
            Now<T.DetourUntil && FVector::Dist2D(F.Path[0],T.Escape)<25.)return true;
        T.DetourUntil=0; F.NextPlan=0;
        T.ResetLeg(F.Foot,Goal,F.Travel,Now);
    }
    if(Engaged || !HasUnfinishedTask(F) || F.Position.Valid() || F.bDressing || F.Stamina<18.f ||
       F.Suppression>Rules.CalmSuppression || Now<F.Pressure.PauseUntil || Now<F.Pressure.HoldUntil ||
       Now<F.Pressure.RegroupUntil || Now<F.StopUntil || F.Action==ECombatAction::Crawl || F.BoundUntil>Now)
    {
        T.ResetLeg(F.Foot,Goal,F.Travel,Now);
        return false;
    }
    if(Now<T.NextRetry || !T.Observe(F.Foot,Goal,F.Travel,Now,Rules.StallSeconds))return false;
    T.Avoid=F.HasRoute()?F.Path[F.Step]:F.Foot;
    T.AvoidUntil=Now+Rules.CoverDwell;
    ++T.Failures;
    T.NextRetry=Now+Rules.CoverCommit;
    F.NextPlan=0;
    if(TakeDetour(F,Goal))return true;
    F.Assignment.Result=ETaskResult::Blocked;
    return false;
}

// Prefer a separate post before anyone starts moving. Include neighbouring
// squads, units already in cover and exits that will shortly be occupied.
int32 ACombatBattleSimulation::FormationPost(const FCombatFighter& F,FVector Desired) const
{
    const auto& Map=RoutesRef();
    const bool Inside=Map.IsIndoor(Desired);
    const double Spacing=Inside?260.:610.;
    const double Radius=Inside?720.:1580.;
    TArray<int32> Posts;
    State.Tactics.NearbyPosts(Desired,Radius,Posts);
    int32 Best=INDEX_NONE;
    double Value=MAX_dbl;
    for(int I:Posts)
    {
        const auto& N=Map.Nodes[I];
        const FVector P=N.Foot;
        const double D=FVector::Dist2D(P,Desired);
        if(D>Radius || D>Value || Map.IsIndoor(P)!=Inside ||
            (F.Order.Attacking() && F.Order.bArrived && !InAttackArea(F.Order,P)))continue;
        double Cost=D+State.Tactics.Cost(F.Team,P,State.Time)*125.+(N.CoverMask?0.:95.);
        for(const auto& U:State.Units)
        {
            if(U.Team!=F.Team || U.Id==F.Id || !U.Active())continue;
            const FVector Post=U.Position.Valid()?U.Position.Hide:U.Order.Active()?U.Order.Slot:
                U.Assignment.bGoal?U.Assignment.Goal:U.HasRoute()?U.FinalGoal:U.Foot;
            const double Gap=FMath::Min(FVector::Dist2D(P,Post),FVector::Dist2D(P,U.Crossing.Busy()?U.Crossing.Exit:U.Foot));
            Cost+=FMath::Max(0.,Spacing-Gap)*4.;
        }
        if(Cost>=Value || (D>180. && !Map.CanPass(Desired,P)))continue;
        Value=Cost; Best=I;
    }
    return Best!=INDEX_NONE?Best:State.Tactics.StandingNode(Map,Desired,false);
}

bool ACombatBattleSimulation::SplitCrowd(FCombatFighter& F,FVector Goal)
{
    auto& T=F.Mind.Travel;
    const auto& Map=RoutesRef();
    const float Now=State.Time;
    if(F.Position.Valid() || F.bDressing || F.Pressure.Pinned(Now) ||
       Now-F.LastIncoming<2.f || Now<T.NextSplit || Now<T.DetourUntil || F.Moving() ||
       Now-F.LastTransit<.6f || Map.IsIndoor(F.Foot) || F.Action==ECombatAction::Crawl ||
       (F.Order.Active() && F.Order.bArrived))return false;
    T.NextSplit=Now+.75f;
    int Count=0;
    bool Yield=false;
    double Nearest=MAX_dbl;
    FVector Away=FVector::ZeroVector;
    for(const auto& U:State.Units)
    {
        if(U.Team!=F.Team || U.Id==F.Id || !U.Active())continue;
        const double Gap=FVector::Dist2D(F.Foot,U.Foot);
        if(Gap>=555. || !Map.Sees(F.Eye(),U.Eye()))continue;
        ++Count;
        Yield|=U.Id<F.Id || U.AtCover() || U.Crossing.Busy() || U.Order.Active();
        Nearest=FMath::Min(Nearest,Gap);
        Away+=(F.Foot-U.Foot).GetSafeNormal2D()*(650.-Gap);
    }
    if(!Yield || (Count<2 && Nearest>420.))return false;
    const bool AfterAid=Now-F.LastHelped<12.f;
    if(AfterAid && Now<F.StopUntil)return false;

    // Move out of a queue even where no nav vertex lies exactly at the
    // desired interval. A nearby vacant patch on this side of the street
    // is preferable to a long move or a detour through another group.
    const FVector Forward=(Goal-F.Foot).GetSafeNormal2D();
    const FVector Axis=Away.IsNearlyZero()?State.Layout.Right(F.Team):Away.GetSafeNormal2D();
    double Best=MAX_dbl;
    FVector BestPoint=F.Foot;
    for(double D:{415.,625.,820.})for(int I=0;I<12;++I)
    {
        const FVector Dir=Axis.RotateAngleAxis(I*30.,FVector::UpVector);
        const FVector P=Map.Ground(F.Foot+Dir*D);
        const double Gain=FVector::Dist2D(Goal,F.Foot)-FVector::Dist2D(Goal,P);
        double Cost=D*.37-Gain*.68-155.*Dir.Dot(Axis);
        if(Forward.Dot(Dir)<-.65)Cost+=330.;
        if(Cost>Best || Map.IsIndoor(P) || Map.Road(P) || State.Tactics.Cost(F.Team,P,Now)>=10.f)continue;
        bool Occupied=false;
        for(const auto& U:State.Units)
        {
            if(F.Id==U.Id || !U.Active())continue;
            const auto Post=U.Crossing.Busy()?U.Crossing.Exit:U.HasRoute()?U.Path[U.Step]:U.Foot;
            // A newly released patient starts inside the ordinary separation
            // radius. A segment moving away must be allowed to leave it.
            const bool Closing=(P-F.Foot).Dot(U.Foot-F.Foot)>0.;
            if(FVector::Dist2D(P,U.Foot)<545. || FVector::Dist2D(P,Post)<510. ||
                (Closing && FMath::PointDistToSegmentSquared(U.Foot,F.Foot,P)<FMath::Square(170.)))
                {Occupied=true;break;}
        }
        const bool Known=F.Seen.Enemy>=0 && Now-F.Seen.Stamp<State.Rules.Decisions.MemorySeconds;
        if(Occupied || !Map.Sheltered(P,Known?F.Seen.Last:P+State.Layout.Forward(F.Team)*6000.) ||
            !Map.CanPass(F.Foot,P) || !SafeLeg(F,F.Foot,P,false))continue;
        Cost+=State.Tactics.PathRisk(F.Team,F.Foot,P,Now)*210.;
        if(Cost>=Best)continue;
        // A lateral move can end between graph vertices, behind a wall.
        // Require a dry, connected return edge from the actual landing area.
        TArray<int32> Exits;
        State.Tactics.NearbyPosts(P,900.,Exits);
        if(!Exits.ContainsByPredicate([&](int Index){
            const FVector Exit=Map.Nodes[Index].Foot;
            return FVector::DistSquared2D(Exit,P)<FMath::Square(900.) &&
                Map.CanPass(P,Exit) && !Map.CrossesRoad(P,Exit);
        }))continue;
        Best=Cost;BestPoint=P;
    }
    if(Best==MAX_dbl)return false;
    T.Escape=BestPoint; T.DetourUntil=Now+3.5f; T.NextSplit=Now+9.f;
    F.Path={BestPoint}; F.Step=0; F.FinalGoal=BestPoint; F.BoundUntil=0;
    if(!F.Order.Active() && FVector::Dist2D(F.Foot,Goal)<320.)
    {
        F.Assignment.Goal=F.SearchPoint=BestPoint;
        F.SearchUntil=Now+8.f;
    }
    SetAction(F,ECombatAction::Bound);
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("disperse %.2f %d friends=%d"),Now,F.Id,Count);
    return true;
}
