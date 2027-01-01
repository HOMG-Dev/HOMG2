#include "Combat/CombatBattle.h"

bool ACombatBattleSimulation::CanCommand(int32 Id,int32 Side) const
{
    return OwnsFighter(Id,Side,0);
}

bool ACombatBattleSimulation::InAttackArea(const FCombatOrder& Order,FVector Point) const
{
    if(!Order.Attacking())return false;
    if(Order.Objective!=INDEX_NONE)return IsInside(Order.Objective,Point);
    return FVector::DistSquared2D(Point,Order.Anchor)<=FMath::Square(FCombatOrder::AreaRadius);
}

bool ACombatBattleSimulation::AtOrderedPosition(const FCombatFighter& F) const
{
    if(!F.Order.Active())return false;
    if(F.Order.Attacking() && !InAttackArea(F.Order,F.Foot))return false;
    const double Radius=F.Order.Attacking()?(RoutesRef().IsIndoor(F.Order.Slot)?180.:305.):
        F.AtCover() && RoutesRef().CanPass(F.Foot,F.Order.Slot)?255.:85.;
    return FVector::DistSquared2D(F.Foot,F.Order.Slot)<=Radius*Radius;
}

ECombatAction ACombatBattleSimulation::GuardAction(const FCombatFighter& F) const
{
    if(F.Order.Kind==ECombatOrder::Move)return ECombatAction::Hold;
    if(F.Order.bClearing)return ECombatAction::Look;
    return ECombatAction::Hold;
}

ECombatPlacement ACombatBattleSimulation::CheckOrderAnchor(ECombatOrder Kind,FVector Point,
    FVector& Anchor,bool& AroundObstacle) const
{
    const auto Ground=CheckGround(Point,Anchor);
    // The monument is a valid attack target. Preview and commit its exact
    // anchor while staging the soldiers on reachable ground around it.
    AroundObstacle=Kind==ECombatOrder::Attack && Ground==ECombatPlacement::Blocked &&
        !Point.ContainsNaN() && (FMath::Abs(Point.Z-Anchor.Z)<100. || RoutesRef().MayTargetObstacle(Point));
    return AroundObstacle?ECombatPlacement::Clear:Ground;
}

ECombatPlacement ACombatBattleSimulation::IssueOrder(int32 Side,const TArray<int32>& Ids,
    ECombatOrder Kind,FVector Point)
{
    const auto* Seat=State.Seats.FindByPredicate([Side](const auto& P){return P.Team==Side && P.Commander==0;});
    if(!Seat)return ECombatPlacement::InvalidCommand;
    TArray<int32> Recipients;
    for(int32 Id:Ids)if(CanCommand(Id,Side))Recipients.AddUnique(Id);
    return SubmitOrder(Side,0,State.Generation,Seat->Sequence+1,Recipients,Kind,Point);
}

ECombatPlacement FCombatOrderSystem::IssueOrder(int32 Side,const TArray<int32>& Ids,
    ECombatOrder Kind,FVector Point)
{
    TArray<int32> Members;
    for(int32 Id:Ids)
        if(State.Units.IsValidIndex(Id) && State.Units[Id].Active() && State.Units[Id].Team==Side)Members.AddUnique(Id);
    if(Members.IsEmpty())return ECombatPlacement::NoGround;
    int32 Objective=INDEX_NONE;
    TArray<FVector> Slots;
    FVector Anchor=FVector::ZeroVector;
    const auto& Map=Routes;
    if(Kind!=ECombatOrder::Auto)
    {
        bool AroundObstacle=false;
        const auto Ground=Host.CheckOrderAnchor(Kind,Point,Anchor,AroundObstacle);
        if(Ground!=ECombatPlacement::Clear)return Ground;
        if(Kind==ECombatOrder::Attack)
            for(int32 I=0;I<State.Zones.Num();++I)
                if(Host.IsInside(I,Anchor)){Objective=I;break;}
        const bool Indoor=Map.IsIndoor(Anchor);
        const double Spacing=FCombatOrder::Spacing(Indoor);
        auto Reserve=[&](FVector Candidate)
        {
            FVector Foot;
            if(Host.CheckGround(Candidate,Foot)!=ECombatPlacement::Clear || Map.IsIndoor(Foot)!=Indoor || Map.Road(Foot))return;
            if(Kind==ECombatOrder::Attack)
            {
                if(Objective!=INDEX_NONE && !Host.IsInside(Objective,Foot))return;
                if(Objective==INDEX_NONE && FVector::DistSquared2D(Foot,Anchor)>FMath::Square(FCombatOrder::AreaRadius))return;
            }
            for(const FVector& Existing:Slots)
                if(FVector::DistSquared2D(Foot,Existing)<FMath::Square(FCombatOrder::SlotClearance(Indoor)))return;
            for(const auto& Other:State.Units)
            {
                if(!Other.Active() || Other.Team!=Side || Members.Contains(Other.Id))continue;
                const FVector OtherGoal=Other.Order.Active()?Other.Order.Slot:Other.Foot;
                if(FVector::DistSquared2D(Foot,OtherGoal)<FMath::Square(Spacing*.65))return;
            }
            Slots.Add(Foot);
        };
        // Commands keep their exact anchor. Match soldiers to nearby real
        // shelters first, spreading them across different collision surfaces.
        TArray<int32> Shelters;
        State.Tactics.NearbyCover(Anchor,2400.,Shelters);
        const auto Score=[&](int I)
        {
            const auto& Post=Map.Cover[I];
            return FVector::Dist2D(Post.Foot,Anchor)+
                FMath::Max(0.,Post.Normal.Dot(State.Layout.Forward(Side))+.2)*350.;
        };
        Shelters.Sort([&](int A,int B){return Score(A)<Score(B);});
        for(int I:Shelters)
        {
            const auto& Post=Map.Cover[I];
            if(FVector::DistSquared2D(Post.Foot,Anchor)>FMath::Square(2200.) ||
               !Map.Sheltered(Post.Foot,Post.Foot-Post.Normal*6000.))continue;
            Reserve(Post.Foot);
            if(Slots.Num()==Members.Num())break;
        }
        if(!AroundObstacle && Slots.Num()<Members.Num())Reserve(Anchor);
        // Disperse around the clicked location, testing actual reachable ground.
        // Prefer the side facing the group's centre. No random draws affect combat.
        FVector Centre=FVector::ZeroVector;
        for(int32 Id:Members)Centre+=State.Units[Id].Foot;
        const double Bearing=(Centre/Members.Num()-Anchor).Rotation().Yaw;
        for(int32 Ring=1; Ring<=FMath::Max(4,Members.Num()/4) && Slots.Num()<Members.Num();++Ring)
        {
            const int32 Count=6*Ring;
            for(int32 I=0;I<Count && Slots.Num()<Members.Num();++I)
            {
                const int32 Index=(I%2==0)?I/2:Count-1-I/2;
                const FVector Delta=FRotator(0,Bearing+360.*Index/Count,0).Vector()*Spacing*Ring;
                const FVector Candidate=Map.Ground(Anchor+Delta);
                if(AroundObstacle || Map.CanPass(Anchor,Candidate))Reserve(Candidate);
            }
        }
        // Along a narrow hall the rays can all meet a partition. For an attack,
        // connected walkable samples reached via a doorway are also valid.
        if(Kind==ECombatOrder::Attack && Slots.Num()<Members.Num())
        {
            TArray<int32> Nearby;
            for(int32 J=0;J<Map.Nodes.Num();++J)
                if(!Map.Nodes[J].Nearby.IsEmpty() && FVector::DistSquared2D(Map.Nodes[J].Foot,Anchor)<FMath::Square(Objective!=INDEX_NONE?3600.:FCombatOrder::AreaRadius))
                    Nearby.Add(J);
            Nearby.Sort([&](int32 A,int32 Z)
            {
                return FVector::DistSquared2D(Map.Nodes[A].Foot,Anchor)<FVector::DistSquared2D(Map.Nodes[Z].Foot,Anchor);
            });
            for(int32 Index:Nearby)
            {
                Reserve(Map.Nodes[Index].Foot);
                if(Slots.Num()==Members.Num())break;
            }
        }
        if(Slots.Num()!=Members.Num())return ECombatPlacement::Occupied;
    }

    // Minimum cost matching with augmenting paths, O(n^3). Assign and validate
    // every slot before applying the command, including cross-squad selections.
    Members.Sort();
    TArray<int32> Allocation;
    if(!Slots.IsEmpty())
    {
        const int32 N=Members.Num();
        TArray<double> U,V;
        TArray<int32> Matching,Prev;
        U.Init(0.,N+1); V.Init(0.,N+1);
        Matching.Init(0,N+1); Prev.Init(0,N+1);
        for(int32 M=1;M<=N;++M)
        {
            Matching[0]=M;
            int32 J=0;
            TArray<double> MinCost;
            MinCost.Init(TNumericLimits<double>::Max(),N+1);
            TBitArray<> Used(false,N+1);
            do
            {
                Used[J]=true;
                const int32 I=Matching[J];
                const auto At=State.Units[Members[I-1]].Foot;
                int32 Next=0;
                double Step=TNumericLimits<double>::Max();
                for(int K=1;K<=N;++K)if(!Used[K])
                {
                    const double Cost=FVector::Dist2D(At,Slots[K-1])-U[I]-V[K];
                    if(Cost<MinCost[K]){MinCost[K]=Cost;Prev[K]=J;}
                    if(MinCost[K]<Step){Step=MinCost[K];Next=K;}
                }
                if(!Next)return ECombatPlacement::OffRoute;
                for(int K=0;K<=N;++K)
                    if(Used[K]){U[Matching[K]]+=Step;V[K]-=Step;}
                    else MinCost[K]-=Step;
                J=Next;
            }while(Matching[J]!=0);
            while(J){Matching[J]=Matching[Prev[J]];J=Prev[J];}
        }
        Allocation.SetNum(N);
        for(int J=1;J<=N;++J)Allocation[Matching[J]-1]=J-1;
        for(int32 I=0;I<Members.Num();++I)
        {
            const auto& F=State.Units[Members[I]];
            const FVector Goal=Slots[Allocation[I]];
            if(Map.CanPass(F.Foot,Goal))continue;
            const auto Path=Map.Plan(F.Foot,Goal,{},TOptional<FVector>(),Objective,true);
            if(Path.IsEmpty() || FVector::DistSquared2D(Path.Last(),Goal)>FMath::Square(45.))
                return ECombatPlacement::OffRoute;
        }
    }
    const uint64 TaskId=Kind==ECombatOrder::Auto?0:++State.NextTask;
    for(int32 I=0;I<Members.Num();++I)
    {
        auto& F=State.Units[Members[I]];
        if(Kind==ECombatOrder::Auto)
        {
            Host.ClearStrike(F);
            if(!F.Order.Active())continue;
        }
        F.Order={Kind,Anchor,Slots.IsEmpty()?FVector::ZeroVector:Slots[Allocation[I]],Objective};
        F.Order.Task=TaskId;
        if(!F.Crossing.bRunning)F.Crossing={};
        F.Mind.Travel={};
        F.Assignment={};
        F.Mind.NextThink=0;
        F.bOverwatch=false;
        F.SearchUntil=0;
        // Do not tear down the path or pose of an in-flight throw, burst or evacuation.
        if(!F.Crossing.bRunning && State.Squads[F.Squad].Helper!=F.Id && !F.Throwing() && !F.Exposing()
            && F.Action!=ECombatAction::Retract && F.Action!=ECombatAction::Bandage && F.Action!=ECombatAction::Reload)
        {
            // Reissuing an order must not evict someone from a firing position
            // or cancel a short dash to safety while under fire.
            const bool InDanger=State.Time-F.Seen.Stamp<9.f || State.Time-F.LastIncoming<3.f;
            if(InDanger && F.Position.Valid())
            {
                F.NextBound=FMath::Max(F.NextBound,State.Time+1.f);
            }
            else Host.LetGo(F);
            F.Move=FVector::ZeroVector;
            F.BoundUntil=0;
        }
        if(Trace)UE_LOG(LogCombat,Display,TEXT("order %.2f %d %d %d %.1f %.1f"),State.Time,F.Id,
            int32(Kind),Objective,F.Order.Slot.X*.01,F.Order.Slot.Y*.01);
    }
    return ECombatPlacement::Clear;
}
