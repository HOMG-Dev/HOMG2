#include "Combat/CombatBattle.h"

namespace CoverRoute
{
double Distance(FVector A,FVector B){return FVector::Dist2D(A,B);}

struct FOption
{
    FVector Foot;
    int32 Slot;
    double Score;
    int32 Bend;
    double Along;
};

// Measure useful progress on the navigable route, including a bend around
// a wall. Pure distance to the order would reject that necessary turn.
FOption Project(FVector Start,TConstArrayView<FVector> Path,FVector P,int32 Slot,double Limit)
{
    FOption Choice{P,Slot,MAX_dbl,0,0.};
    double Travel=0.;
    for(int I=0;I<Path.Num() && Travel<Limit;++I)
    {
        const FVector End=Path[I];
        const FVector Near=FMath::ClosestPointOnSegment(P,Start,End);
        const double Offset=Distance(P,Near);
        if(Offset<Choice.Score)
        {
            Choice.Score=Offset;
            Choice.Bend=I;
            Choice.Along=Travel+Distance(Start,Near);
        }
        Travel+=Distance(Start,End);
        Start=End;
    }
    return Choice;
}
}

// The squad supplies an objective, never a permission to rest on a nav
// vertex. Reserve one piece of physical cover and keep only the connectors
// needed to reach it. This also handles maps with no authored cover slots.
bool ACombatBattleSimulation::SelectCoverLeg(FCombatFighter& F,FVector Goal,ECoverLeg Purpose)
{
    using namespace CoverRoute;
    const bool Recover=Purpose==ECoverLeg::Recover;
    const bool StageStrike=Purpose==ECoverLeg::StageStrike;
    const auto& Map=RoutesRef();
    const auto& Rules=State.Rules.Decisions;
    const auto& T=F.Mind.Travel;
    const FVector Origin=F.Foot;
    const double Remaining=Distance(Origin,Goal);
    const bool Indoor=Map.IsIndoor(Origin);
    const bool GoalIndoor=Map.IsIndoor(Goal);
    const bool Supply=F.Action==ECombatAction::Resupply;
    const bool Rescue=F.Action==ECombatAction::Rescue;
    const bool Designated=F.Strike.Active() && F.Kit.IsHeavy() && !Rescue && !Supply && !StageStrike;
    const bool Contact=F.Seen.Enemy>=0 && State.Time-F.Seen.Stamp<Rules.MemorySeconds;
    const bool Assigned=F.Assignment.Focus.Enemy>=0 && State.Time-F.Assignment.Focus.Stamp<Rules.MemorySeconds;
    FCombatContact Watch=Contact?F.Seen:Assigned?F.Assignment.Focus:FCombatContact{};
    if(Designated)Watch={F.Strike.Target.GetValue()};
    else if(!Contact && !Assigned)Watch.Last=Origin+State.Layout.Forward(F.Team)*6000.;
    const bool Known=Contact || Assigned || Designated;
    const bool CloseObserver=Known && !Designated && Distance(Origin,Watch.Last)<850.;
    const bool FiringPost=!Supply && !Rescue && !Designated && Watch.bVisual &&
        (F.Assignment.bCovering || F.Order.bClearing || F.Mind.bVisible) && State.Time-F.LastShot>3.f;
    const double Preferred=Indoor?740.:Rules.BoundMaxCm;
    const double Reach=FMath::Max(Preferred*(Designated?3.2:2.5),double(Rules.CoverSearchCm));
    const double MinGain=Indoor?65.:135.;
    const bool InCover=F.AtCover() || (F.LastCover.Valid() && Distance(F.LastCover.Hide,Origin)<5.);
    const bool Escape=Recover && !InCover;
    // On a voluntary approach, avoid reinforcing an already crowded room.
    // Count actual posts and committed arrivals, not squad-level objectives.
    const bool Spread=!Recover && !Supply && !Rescue && !F.Strike.Active() && !F.Order.Active() &&
        !F.Pressure.bLocalDanger && !F.Mind.bVisible && State.Squads[F.Squad].Helper!=F.Id &&
        State.Squads[F.Squad].Strength<State.TeamSize[F.Team];
    const bool Commanded=F.Order.Active() && !Supply && !Rescue &&
        Distance(Goal,F.Order.Slot)<100.;
    const bool EnRoute=Commanded && !Contact && !Assigned && !Recover;
    const bool CloseSupply=Supply && Remaining<1500.;
    const bool Staying=F.Order.Active() && F.Order.bArrived;
    const bool Flanked=Recover && !Designated && !Supply && !Rescue && Contact && Watch.bVisual &&
        F.Mind.bVisible && Distance(Origin,Watch.Last)<FCombatPressure::CloseRange &&
        !Map.Sheltered(Origin,Watch.Last) && State.Time-F.LastTransit>Rules.CoverCommit &&
        State.Time-F.LastShot>Rules.CoverCommit;
    const bool StalledAtPost=Flanked && F.AtCover() &&
        State.Time-FMath::Max(F.LastTransit,F.Arrival)>Rules.CoverSettle;
    TArray<FOption> Options;
    auto Offer=[&](FVector P,int32 Slot)
    {
        const double D=Distance(P,Origin);
        if(D>Reach || D<(Escape || Commanded || CloseSupply?3.:Indoor || FiringPost?75.:190.))return;
        const bool Surveyed=Map.Cover.IsValidIndex(Slot);
        const double Gap=Distance(P,Goal);
        const bool Handover=Supply && Gap<420. && Map.Sees(P+FVector(0,0,100),Goal+FVector(0,0,77));
        const bool Final=Supply?Handover:Gap<(Indoor?175.:F.Order.Active()?245.:365.);
        if(State.Time<F.AvoidUntil && Distance(P,F.BlockedAt)<(Escape?130.:335.))return;
        if(!Escape && !Final && State.Time<T.AvoidUntil && Distance(P,T.Avoid)<325.)return;
        if(!Escape && !Handover && !EnRoute && State.Time-F.Pressure.LeftShelter<13.f &&
           Distance(P,F.Pressure.LastShelter)<(Indoor?155.:365.))return;
        if(!Escape && Staying && !FiringPost && (F.Order.Attacking()?!InAttackArea(F.Order,P):Distance(P,F.Order.Slot)>720.))return;
        const double Gain=Remaining-Gap;
        // The selected firing position is a waypoint goal, not the wall.
        // Staging must really shorten the next approach, never pick the
        // same post again or take a long detour away from the order.
        if(StageStrike && (Gain<MinGain || D>Preferred*1.65 || Final))return;
        FOption O=Project(Origin,F.Path,P,Slot,Reach);
        const double Offset=O.Score;
        if(!Escape && !Final && !Recover && Gain<MinGain && (O.Along<MinGain+Offset || Offset>525.))return;
        if(!Escape && !Recover && !Final && Remaining<MinGain)return;
        if(!Recover && !Final && D>Preferred && Gain<.19*D && O.Along<.65*D)return;
        if(F.Order.Attacking() && Final && !InAttackArea(F.Order,P) && InAttackArea(F.Order,Goal))return;
        if(Surveyed && Map.Cover[Slot].Surface.IsNone())return;
        double Cost=Escape?D*1.31-FMath::Clamp(Gain,-300.,300.)*.24:
            Recover?D*.93-Gain*.25:Offset*.93+FMath::Abs(Preferred-D)*.46-Gain*.70+FMath::Max(0.,D-Preferred)*1.02;
        if(!Recover && Final)Cost-=1350.-Gap;
        if(EnRoute && Gap<10.)Cost-=3650.;
        if(Handover)Cost-=3600.;
        if(!Recover && Commanded && Distance(F.Order.Slot,P)>Remaining+165.)Cost+=1800.;
        if(!Recover && Remaining<Preferred*1.5)Cost+=Gap*.77;
        if(Surveyed)
        {
            const auto& N=Map.Cover[Slot];
            const double Facing=N.Normal.Dot((P-Watch.Last).GetSafeNormal2D());
            if(Facing<.04)Cost+=Known?840.:235.;
            if(N.Kind==FCombatCover::EKind::Window || N.Kind==FCombatCover::EKind::Low)Cost-=Known?215.:65.;
        }
        // The party may need a firing position outside the objective
        // before it can safely occupy it. A blind wall remains a fallback.
        if(FiringPost && !Surveyed && Map.Sees(P+FVector(0,0,145),Watch.Last+FVector(0,0,146)))Cost-=2850.;
        if(FiringPost && Surveyed && !Escape && Map.Sheltered(P,Watch.Last))
        {
            FVector Step;
            if(Map.FireStep(Slot,Watch.Last,Step) && Distance(Step,P)<=FCombatPosition::MaxPeek &&
                !Map.CrossesRoad(P,Step))Cost-=2700.;
        }
        const bool Inside=Map.IsIndoor(P);
        if(Inside!=GoalIndoor && !Recover)Cost+=520.;
        const double Danger=State.Tactics.Cost(F.Team,P,State.Time);
        if(Danger>=10.)return;
        Cost+=Danger*140.;
        int Neighbours=0;
        bool Mixed=false;
        for(const auto& U:State.Units)
        {
            if(U.Id==F.Id || !U.Active())continue;
            const bool Ally=U.Team==F.Team;
            // The order has already separated these final slots. A stricter
            // formation radius would let the first arrival lock out the rest.
            const bool SameFormation=Ally && Commanded && F.Order.Task && U.Order.Task==F.Order.Task &&
                Gap<3. && Distance(U.Foot,U.Order.Slot)<3.;
            const double Spacing=SameFormation?FCombatOrder::SlotClearance(Inside):
                Handover || Inside?185.:Ally?(Escape?398.:520.):(FiringPost?125.:185.);
            const FVector Post=U.Crossing.Busy()?U.Crossing.Exit:U.Position.Valid()?U.Position.Hide:U.Foot;
            const double Apart=FMath::Min(Distance(U.Foot,P),Distance(Post,P));
            if(Apart<Spacing)return;
            if(Ally)Cost+=FMath::Max(0.,Spacing*1.43-Apart)*1.75;
            if(Spread && Inside && Ally && Apart<500.)
            {
                const FVector At=U.Crossing.Busy()?U.Crossing.Exit:U.Foot;
                if(Distance(At,P)<500. && Map.IsIndoor(At))
                {
                    ++Neighbours;
                    Mixed|=U.Squad!=F.Squad;
                }
            }
        }
        // The only reachable shelter is still legal. A comparable post
        // farther along the wall is preferable to a third body at the door.
        if(Mixed && Neighbours>=2)Cost+=FMath::Min(Neighbours-1,3)*2100.;
        if(Escape && !Designated && D>Rules.OpenGroundCm)Cost+=1750.;
        if(Designated && Map.Sheltered(P,Watch.Last))
        {
            auto Trial=F;
            Trial.Foot=P;
            if(CheckRocketLane(Trial,Watch.Last,F.Strike.WallNormal)==ERocketCheck::Clear)Cost-=15000.;
        }
        if(State.Squads.ContainsByPredicate([&](const auto& Q){
            return Q.Helper!=F.Id && Q.Evac.Planned() &&
                (Distance(Q.Evac.PatientSpot,P)<185. || Distance(Q.Evac.MedicSpot,P)<185.);
        }))return;
        if(State.Vehicles.ContainsByPredicate([&](const auto& V){return Distance(P,V.Foot)<188.;}))return;
        O.Score=Cost;
        Options.Add(O);
    };
    TArray<int32> Nearby;
    State.Tactics.NearbyCover(Origin,Reach,Nearby);
    for(int32 I:Nearby)Offer(Map.Cover[I].Foot,I);
    if(Remaining<Reach && !Map.Road(Goal) && Map.Sheltered(Goal,Watch.Last))Offer(Goal,FCombatPosition::LocalSlot);
    if(Recover && Known && Distance(Origin,Watch.Last)<1550. && !Designated)
    {
        const auto Axis=(Watch.Last-Origin).GetSafeNormal2D();
        for(double D:{112.,215.,295.})for(double Turn:{90.,-90.,135.,-135.,180.,55.,-55.})
        {
            const auto P=Map.Ground(Origin+Axis.RotateAngleAxis(Turn,FVector::UpVector)*D);
            if(!Map.Sheltered(P,Watch.Last) || Map.Road(P) || !Map.CanPass(Origin,P))continue;
            Offer(P,FCombatPosition::LocalSlot);
        }
    }
    TArray<FVector> Best;
    FCombatPosition Reservation;
    double Score=MAX_dbl;
    auto Choose=[&](bool LocalOnly=false)
    {
        Options.Sort([](const auto& A,const auto& B){return A.Score<B.Score;});
        int Paths=0,Probes=0;
        for(const FOption& O:Options)
        {
            if(O.Score>=Score || ++Probes>(Designated?75:Escape?42:28))break;
            const FVector P=O.Foot;
            if(Map.Road(P))continue;
            auto Sector=Watch;
            if(!Map.Sheltered(P,Sector.Last))
            {
                // A wall fully occluding a side route also permits a post
                // facing its corner. Never treat smoke as permanent cover.
                if(Known && !Supply && Map.Sees(P+FVector(0,0,109),Watch.Last+FVector(0,0,145)))continue;
                if(!Map.Cover.IsValidIndex(O.Slot))continue;
                Sector={P-Map.Cover[O.Slot].Normal*6000.};
                if(!Map.Sheltered(P,Sector.Last))continue;
            }
            if(!Escape && !FiringPost && Known && Distance(P,Watch.Last)<(Map.IsIndoor(P)?235.:510.) &&
                Distance(P,Watch.Last)<Distance(Origin,Watch.Last))continue;
            double Lane=0.;
            if(Designated)
            {
                FCombatFighter Probe=F;
                Probe.Foot=P;
                const auto Test=CheckRocketLane(Probe,Watch.Last,F.Strike.WallNormal);
                if(Sector.Last!=Watch.Last || Test!=ERocketCheck::Clear)
                {
                    if(!Escape)continue;
                    Lane=10200.;
                }
                else if(!Escape && F.Strike.Lane==ERocketCheck::Blocked)
                {
                    FCombatThrow Trial;
                    Trial.Owner=F.Id;
                    Trial.Kind=ECombatPayload::RPG;
                    Trial.Purpose=ECombatRequest::PlayerStrike;
                    Trial.RocketAim=F.Strike.Target;
                    Trial.bWallStrike=F.Strike.OnWall();
                    Trial.Release=State.Time+FCombatThrow::WindupFor(Trial.Kind);
                    if(!PlanDesignatedRocket(Probe,Trial))continue;
                }
            }
            else if(Known && Map.Cover.IsValidIndex(O.Slot))
            {
                FVector Peek;
                if(!Map.FireStep(O.Slot,Watch.Last,Peek) ||
                   Distance(P,Peek)>FCombatPosition::MaxPeek || Map.CrossesRoad(P,Peek))
                    Lane=Recover?685.:295.;
            }
            TArray<FVector> Path;
            FVector Prev=Origin;
            if(StalledAtPost && O.Slot==FCombatPosition::LocalSlot && Distance(Origin,P)<310. && !Map.CanPass(Prev,P))
            {
                const FVector Axis=(P-Origin).GetSafeNormal2D();
                const FVector Across(-Axis.Y,Axis.X,0.);
                for(double Offset:{62.,-62.,82.,-82.,104.,-104.,128.,-128.})
                {
                    const auto Bend=Map.Ground((Origin+P)*.5+Across*Offset);
                    if(Distance(Origin,Bend)+Distance(Bend,P)+30.>=Rules.ExposedRunCm)continue;
                    if(!Map.CanPass(Origin,Bend) || !Map.CanPass(Bend,P))continue;
                    Path.Add(Bend);
                    Prev=Bend;
                    break;
                }
            }
            if(!Map.CanPass(Prev,P))
            {
                for(int I=0;I<F.Path.Num() && I<=O.Bend;++I)
                {
                    if(Distance(Prev,F.Path[I])<1.)continue;
                    if(!Map.CanPass(Prev,F.Path[I]))break;
                    Prev=F.Path[I]; Path.Add(Prev);
                    if(Map.CanPass(Prev,P))break;
                }
                if(!Map.CanPass(Prev,P))
                {
                    // A local escape has already tried a short bend around
                    // its obstacle. A world path around an entire enclosure
                    // cannot be used for a step of less than three metres.
                    if(LocalOnly)continue;
                    if(++Paths>2 && !EnRoute && !Designated && (!FiringPost || Paths>5))continue;
                    TOptional<FVector> Enemy;
                    if(Known)Enemy=Watch.Last;
                    Path=Map.TacticalPath(Origin,P,{},Enemy,INDEX_NONE,true,{&State.Tactics,F.Team,State.Time});
                    if(Path.IsEmpty() || Distance(Path.Last(),P)>4.)continue;
                    Path.Pop(EAllowShrinking::No);
                }
            }
            if(Path.IsEmpty())
            {
                // A recovered pair can start closer than normal spacing.
                // Validate a passing bend before committing, so neither
                // has to halt or step out of the planned smoke shadow.
                for(const auto& U:State.Units)
                {
                    if(!U.Active() || U.Id==F.Id || U.Team!=F.Team || Distance(Origin,U.Foot)>360. ||
                        (P-Origin).Dot(U.Foot-Origin)<=0. ||
                        FMath::PointDistToSegmentSquared(U.Foot,Origin,P)>FMath::Square(155.))continue;
                    const FVector Axis=(P-Origin).GetSafeNormal2D();
                    for(double Side:{1.,-1.})
                    {
                        const auto Bend=Map.Ground(Origin+FVector(-Axis.Y,Axis.X,0.)*(235.*Side));
                        if(!Map.CanPass(Origin,Bend) || !Map.CanPass(Bend,P) ||
                           FMath::PointDistToSegmentSquared(U.Foot,Origin,Bend)<FMath::Square(93.) ||
                           FMath::PointDistToSegmentSquared(U.Foot,Bend,P)<FMath::Square(145.))continue;
                        Path.Add(Bend);break;
                    }
                    break;
                }
            }
            Path.Add(P);
            if(Designated && Path.Num()>1)
            {
                // The graph keeps short edges across roads, even when the
                // whole lane is clear. Drop redundant bends before estimating
                // the smoke lifetime needed for a heavy's long approach.
                // The swept path, occupants and exposure are checked below.
                FVector Start=Origin;
                for(int From=0;From<Path.Num();++From)
                {
                    int To=Path.Num()-1;
                    while(To>From && !Map.CanPass(Start,Path[To]))--To;
                    if(To>From)Path.RemoveAt(From,To-From,EAllowShrinking::No);
                    Start=Path[From];
                }
            }
            if(Commanded)
            {
                // A squad mate can already be holding an intervening slot.
                // Try a passing bend on either side of the occupied segment.
                // All bends are checked again for terrain, spacing and smoke.
                FVector From=Origin;
                for(int Edge=0;Edge<Path.Num();++Edge)
                {
                    const auto End=Path[Edge];
                    const auto Axis=(End-From).GetSafeNormal2D();
                    const FVector Side(-Axis.Y,Axis.X,0.);
                    for(const auto& U:State.Units)
                    {
                        if(!U.Active() || F.Id==U.Id || U.Team!=F.Team || U.Crossing.bRunning ||
                            Distance(U.Foot,From)<155. || Distance(U.Foot,End)<155. ||
                            FMath::PointDistToSegmentSquared(U.Foot,From,End)>=FMath::Square(145.))continue;
                        const double Sign=(U.Foot-From).Dot(Side)>0.?-1.:1.;
                        for(double Offset:{185.,-185.,260.,-260.,345.,-345.})
                        {
                            const auto Bend=Map.Ground(U.Foot+Side*(Sign*Offset));
                            if(!Map.CanPass(From,Bend) || !Map.CanPass(Bend,End) ||
                                FMath::PointDistToSegmentSquared(U.Foot,From,Bend)<FMath::Square(145.) ||
                                FMath::PointDistToSegmentSquared(U.Foot,Bend,End)<FMath::Square(145.))continue;
                            Path.Insert(Bend,Edge++);
                            break;
                        }
                        break;
                    }
                    From=End;
                }
            }
            double Length=0.,Visible=0.;
            bool NeedsThrow=CloseObserver && State.Smoke.IsEmpty();
            Prev=Origin;
            bool Blocked=false;
            for(FVector End:Path)
            {
                if(!Map.CanPass(Prev,End)){Blocked=true;break;}
                // A passing vehicle may clear the first reservation. On a
                // retry, do not merely trade exits behind the same hull.
                if(State.Time<F.AvoidUntil && State.Vehicles.ContainsByPredicate(
                    [&](const auto& V){return V.BlocksBound(Origin,Prev,End);}))
                    {Blocked=true;break;}
                const double Len=Distance(Prev,End);
                // Ground snapping can drop a capsule off a step even though
                // the elevated end-to-end chord was free. Verify transitions.
                const int Steps=FMath::CeilToInt(Len/44.);
                FVector Last=Prev;
                for(int I=1;I<=Steps;++I)
                {
                    const FVector Next=I==Steps?End:Map.Ground(FMath::Lerp(Prev,End,double(I)/Steps));
                    if(FMath::Abs(Next.Z-Last.Z)>12. &&
                       (!Map.CanPass(Last,Next) || !Map.CanPass(Next,End)))
                        {Blocked=true;break;}
                    Last=Next;
                }
                if(Blocked)break;
                Length+=Len;
                for(const auto& U:State.Units)
                {
                    if(!U.Active() || U.Id==F.Id || U.Crossing.bRunning)continue;
                    const auto Nearest=FMath::ClosestPointOnSegment(U.Foot,Prev,End);
                    if(Distance(Nearest,U.Foot)<(Escape?95.:140.) && Distance(Nearest,U.Foot)+1.<Distance(Origin,U.Foot))
                        {Blocked=true;break;}
                }
                if(Blocked)break;
                const int N=FMath::Max(1,FMath::CeilToInt(Len/245.));
                for(int I=0;I<N;++I)
                {
                    const auto Mid=Map.Ground(FMath::Lerp(Prev,End,(I+.5)/N));
                    const FCombatExposure Ray{Mid+FVector(0,0,132),Watch.Last+FVector(0,0,147)};
                    if(!Map.Sees(Ray.Point,Ray.Source))continue;
                    Visible+=Len/N;
                    if(CloseObserver && !NeedsThrow &&
                        Ray.ScreenWidthPct(State,State.Time,nullptr)<FCombatExposure::RequiredWidthPct)NeedsThrow=true;
                }
                Prev=End;
            }
            if(Blocked || Length>Reach*(Designated?1.8:1.28) || Length>Distance(Origin,P)*2.1+550.)continue;
            if(StageStrike && Length>Preferred*1.8)continue;
            // Too close to plan a new throw is not too close to use a
            // screen already here. Departure still checks every observer,
            // the complete route and the smoke's remaining lifetime.
            if(NeedsThrow && Visible>=Rules.ExposedRunCm)continue;
            const double Cost=O.Score+Lane+(Length-Distance(Origin,P))*1.38+Visible*(Known?.83:.38)+
                (Visible>(Known?Rules.ExposedRunCm:Rules.OpenGroundCm)?(Known?470.:210.):0.);
            if(Cost>=Score)continue;
            Score=Cost;
            Reservation={O.Slot,P,P,Sector,false};
            Best=MoveTemp(Path);
        }
    };
    Choose();
    if(Best.IsEmpty())
    {
        // A connected terrain point can serve as cover only after the
        // same three local occlusion traces as a surveyed post.
        Options.Reset();
        Nearby.Reset();
        State.Tactics.NearbyPosts(Origin,Reach,Nearby);
        for(int32 I:Nearby)
        {
            const auto& N=Map.Nodes[I];
            if(!N.CoverMask && !Map.Cover.IsEmpty())continue;
            Offer(N.Foot,FCombatPosition::LocalSlot);
        }
        Choose();
    }
    if(Best.IsEmpty() && StalledAtPost)
    {
        // Trunks and short fence ends can only shield a very small arc.
        // Probe finer angles after a failed bound, then let the normal
        // spacing, path, fire lane and exposure checks choose the approach.
        const auto Away=(Origin-Watch.Last).GetSafeNormal2D();
        Options.Reset();
        for(int I=0;I<36;++I)
        {
            const auto Axis=Away.RotateAngleAxis(I*10.,FVector::UpVector);
            for(double D:{85.,125.,165.,205.,245.,280.})
            {
                const auto P=Map.Ground(Origin+Axis*D);
                if(!Map.Sheltered(P,Watch.Last) || Map.Road(P) || !Map.CanPass(P,P+Axis*.1))continue;
                Offer(P,FCombatPosition::LocalSlot);
            }
        }
        Choose(true);
    }
    auto CanStepBack=[&](FVector P)
    {
        if(Distance(Origin,P)+30.>=Rules.ExposedRunCm || !Map.CanPass(Origin,P) ||
            Map.CrossesRoad(Origin,P,35.) || State.Tactics.Cost(F.Team,P,State.Time)>=10. ||
            (State.Time<F.AvoidUntil && Distance(P,F.BlockedAt)<100.))return false;
        for(const auto& U:State.Units)
        {
            if(!U.Active() || F.Id==U.Id)continue;
            const FVector Post=U.Crossing.Busy()?U.Crossing.Exit:U.Position.Valid()?U.Position.Hide:U.Foot;
            const double Space=U.Team==F.Team?345.:155.;
            if(Distance(P,Post)<Space || Distance(P,U.Foot)<Space)return false;
        }
        for(const auto& Q:State.Squads)
            if(Q.Helper!=F.Id && Q.Evac.Planned() &&
                (Distance(Q.Evac.PatientSpot,P)<185. || Distance(Q.Evac.MedicSpot,P)<185.))return false;
        return !State.Vehicles.ContainsByPredicate([&](const auto& V){return Distance(P,V.Foot)<188.;});
    };
    if(Best.IsEmpty() && Flanked)
    {
        // Two opponents may be on the same side of a wall, too close to
        // put smoke between them. Back away along that wall by one short
        // step. The wall is a refuge from the side, never a firing permit
        // against the flanker. The complete leg still undergoes exposure checks.
        const auto Away=(Origin-Watch.Last).GetSafeNormal2D();
        TArray<int32> Walls;
        State.Tactics.NearbyCover(Origin,420.,Walls);
        double BestGain=80.;
        for(int Index:Walls)
        {
            const auto& Wall=Map.Cover[Index];
            if(Wall.Surface.IsNone() || Distance(Origin,Wall.Foot)>420.)continue;
            FVector Along(-Wall.Normal.Y,Wall.Normal.X,0.);
            if(Along.Dot(Away)<0.)Along=-Along;
            if(Along.Dot(Away)<.5 && !StalledAtPost)continue;
            const FVector Sector=Origin-Wall.Normal*6000.;
            if(!StalledAtPost && !Map.Sheltered(Origin,Sector))continue;
            for(double Len:{275.,210.,145.,95.})
            {
                const FVector P=Map.Ground(Origin+Along*Len);
                const double Gain=Distance(P,Watch.Last)-Distance(Origin,Watch.Last);
                if(Gain<=BestGain || !CanStepBack(P) || !Map.Sheltered(P,Sector))continue;
                bool Protected=true;
                for(double D=40.;!StalledAtPost && D<Len;D+=40.)
                    if(!Map.Sheltered(Map.Ground(Origin+Along*D),Sector)){Protected=false;break;}
                if(!Protected)continue;
                BestGain=Gain;
                Reservation={FCombatPosition::LocalSlot,P,P,{Sector},false};
                Best={P};
                break;
            }
        }
    }
    if(Best.IsEmpty() && StalledAtPost)
    {
        // At the end of a fence the next protected stance may be on a
        // different surface. A short step may bridge the gap between
        // surfaces, but cannot end on the road or an unprotected vertex.
        const FVector Away=(Origin-Watch.Last).GetSafeNormal2D();
        for(double Angle:{0.,30.,-30.,60.,-60.,90.,-90.})
        {
            const auto Axis=Away.RotateAngleAxis(Angle,FVector::UpVector);
            for(double D:{275.,225.,165.,105.})
            {
                const auto P=Map.Ground(Origin+Axis*D);
                if(Distance(P,Watch.Last)<Distance(Origin,Watch.Last)+65. || !CanStepBack(P))continue;
                for(double Yaw:{0.,30.,-30.,60.,-60.,90.,-90.,120.,-120.,150.,-150.,180.})
                {
                    const FVector Sector=P-Away.RotateAngleAxis(Yaw,FVector::UpVector)*6000.;
                    if(!Map.Sheltered(P,Sector))continue;
                    Reservation={FCombatPosition::LocalSlot,P,P,{Sector},false};
                    Best={P};
                    break;
                }
                if(!Best.IsEmpty())break;
            }
            if(!Best.IsEmpty())break;
        }
    }
    if(Best.IsEmpty())return false;
    if(F.AtCover())F.LastCover=F.Position;
    F.Position=Reservation;
    F.FinalGoal=Reservation.Hide;
    F.Path=MoveTemp(Best);
    F.Step=0; F.BoundUntil=0;
    F.NextPlan=State.Time+Rules.CoverCommit+float(Distance(Origin,F.FinalGoal)/165.);
    if(!Rescue && !Supply)SetAction(F,Recover?ECombatAction::GetCover:ECombatAction::Bound);
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("reserve %.2f %d %d %.2f %.2f %.1f %d %s %s"),
        State.Time,F.Id,Reservation.Slot,F.FinalGoal.X*.01,F.FinalGoal.Y*.01,Distance(Origin,F.FinalGoal)*.01,
        0,Map.Cover.IsValidIndex(Reservation.Slot)?*Map.Cover[Reservation.Slot].Surface.ToString():TEXT("Terrain"),F.Label());
    return true;
}

bool ACombatBattleSimulation::MoveToCover(FCombatFighter& F,FVector Goal,bool Recover)
{
    if(F.Crossing.Busy())return true;
    if(State.Time<F.Mind.Travel.NextCrossing && F.AtCover())return false;
    const auto Post=F.Position;
    if(State.Time<F.NextBound && !Recover && F.Action!=ECombatAction::Resupply)return false;
    if(!Recover)AssignPath(F,Goal,true);
    else F.Path.Reset();
    F.Step=0;
    if(SelectCoverLeg(F,Goal,Recover?ECoverLeg::Recover:ECoverLeg::Advance))return true;
    F.Position=Post;
    F.Path.Reset(); F.Move=FVector::ZeroVector;
    F.NextCover=State.Time+.68f;
    F.NextBound=State.Time+1.f;
    F.Assignment.Result=ETaskResult::Blocked;
    return false;
}
