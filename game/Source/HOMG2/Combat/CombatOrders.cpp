#include "Combat/CombatBattle.h"

bool ACombatBattleSimulation::CanCommand(int32 Id,int32 Side) const
{
    return !State.bDeploying && !State.bFinished && State.Units.IsValidIndex(Id) &&
        State.Units[Id].Team==Side && State.Units[Id].Active();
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
    const double Radius=F.Order.Attacking()?(RoutesRef().IsIndoor(F.Order.Slot)?180.:305.):85.;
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
        !Point.ContainsNaN() && (FMath::Abs(Point.Z-Anchor.Z)<100. || IsInside(1,Point));
    return AroundObstacle?ECombatPlacement::Clear:Ground;
}

ECombatPlacement ACombatBattleSimulation::IssueOrder(int32 Side,const TArray<int32>& Ids,
    ECombatOrder Kind,FVector Point)
{
    return FCombatOrderSystem{State,RoutesRef(),*this,bTrace}.IssueOrder(Side,Ids,Kind,Point);
}

ECombatPlacement FCombatOrderSystem::IssueOrder(int32 Side,const TArray<int32>& Ids,
    ECombatOrder Kind,FVector Point)
{
    TArray<int32> Members;
    for(int32 Id:Ids)
        if(Host.CanCommand(Id,Side))Members.AddUnique(Id);
    if(Members.IsEmpty() || Members.Num()>FCombatRoster::SquadSize)return ECombatPlacement::NoGround;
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
            for(int32 I=0;I<UE_ARRAY_COUNT(State.Zones);++I)
                if(Host.IsInside(I,Anchor)){Objective=I;break;}
        const bool Indoor=Map.IsIndoor(Anchor);
        const double Spacing=Indoor?193.:455.;
        auto Reserve=[&](FVector Candidate)
        {
            FVector Foot;
            if(Host.CheckGround(Candidate,Foot)!=ECombatPlacement::Clear || Map.IsIndoor(Foot)!=Indoor)return;
            if(Kind==ECombatOrder::Attack)
            {
                if(Objective!=INDEX_NONE && !Host.IsInside(Objective,Foot))return;
                if(Objective==INDEX_NONE && FVector::DistSquared2D(Foot,Anchor)>FMath::Square(FCombatOrder::AreaRadius))return;
            }
            for(const FVector& Existing:Slots)
                if(FVector::DistSquared2D(Foot,Existing)<FMath::Square(Spacing*.83))return;
            for(const auto& Other:State.Units)
            {
                if(!Other.Active() || Other.Team!=Side || Members.Contains(Other.Id))continue;
                const FVector OtherGoal=Other.Order.Active()?Other.Order.Slot:Other.Foot;
                if(FVector::DistSquared2D(Foot,OtherGoal)<FMath::Square(Spacing*.65))return;
            }
            Slots.Add(Foot);
        };
        if(!AroundObstacle)Reserve(Anchor);
        // Disperse around the clicked location, testing actual reachable ground.
        // Prefer the side facing the group's centre. No random draws affect combat.
        FVector Centre=FVector::ZeroVector;
        for(int32 Id:Members)Centre+=State.Units[Id].Foot;
        const double Bearing=(Centre/Members.Num()-Anchor).Rotation().Yaw;
        for(int32 Ring=1; Ring<=4 && Slots.Num()<Members.Num();++Ring)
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

    // Find the minimum total 2D travel assignment for this seven-person squad.
    // Assign all recipients together, so a rejected group order changes nobody.
    Members.Sort();
    TArray<int32> Allocation;
    if(!Slots.IsEmpty())
    {
        const int32 Count=1<<Members.Num();
        TArray<double> Cost;
        TArray<int32> Choice;
        Cost.Init(TNumericLimits<double>::Max(),Count);
        Choice.Init(INDEX_NONE,Count);
        Cost[0]=0.;
        for(int32 Mask=1;Mask<Count;++Mask)
        {
            const int32 Member=FMath::CountBits64(uint64(Mask))-1;
            for(int32 J=0;J<Slots.Num();++J)
            {
                if(!(Mask&(1<<J)))continue;
                const double D=Cost[Mask^(1<<J)]+FVector::Dist2D(State.Units[Members[Member]].Foot,Slots[J]);
                if(D<Cost[Mask]){Cost[Mask]=D;Choice[Mask]=J;}
            }
        }
        Allocation.SetNum(Members.Num());
        int32 Mask=Count-1;
        for(int32 J=Members.Num()-1;J>=0;--J)
        {
            Allocation[J]=Choice[Mask];
            Mask^=1<<Allocation[J];
        }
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
    for(int32 I=0;I<Members.Num();++I)
    {
        auto& F=State.Units[Members[I]];
        if(Kind==ECombatOrder::Auto)
        {
            Host.CancelRocketStrike(Side,F.Id);
            if(!F.Order.Active())continue;
        }
        F.Order={Kind,Anchor,Slots.IsEmpty()?FVector::ZeroVector:Slots[Allocation[I]],Objective};
        F.bOverwatch=false;
        F.SearchUntil=0;
        // Do not tear down the path or pose of an in-flight throw, burst or evacuation.
        if(State.Squads[F.Team].Helper!=F.Id && !F.Throwing() && !F.Exposing()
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
