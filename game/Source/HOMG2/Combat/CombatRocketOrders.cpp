#include "Combat/CombatBattle.h"
#include "CollisionShape.h"
#include "Engine/World.h"

namespace
{
// Use the standing launch pose. Start at the shoulder, so even a wall between
// the gunner and the end of the tube blocks the requested direction.
double RocketLaneLength(const FCombatRouteProvider& Map,FVector Foot,FVector Point)
{
    const FVector Start=Foot+FVector(0.,0.,147.);
    const FVector End=Point+FVector(0.,0.,90.);
    FHitResult Hit;
    if(Map.World->SweepSingleByChannel(Hit,Start,End,FQuat::Identity,ECC_Visibility,
        FCollisionShape::MakeSphere(float(FCombatThrow::RocketRadius)),Map.Geometry))
        return FVector::Dist2D(Foot,Hit.Location);
    return FVector::Dist2D(Foot,Point);
}
}

ERocketCheck ACombatBattleSimulation::CheckRocketLane(const FCombatFighter& F,FVector Point) const
{
    const double Range=FVector::Dist2D(F.Foot,Point);
    if(Range<FCombatRocketTask::MinRange)return ERocketCheck::TooClose;
    if(Range>FCombatRocketTask::MaxRange)return ERocketCheck::TooFar;
    const FVector Eye=F.Foot+FVector(0.,0.,147.);
    const float Arrival=Time+FCombatThrow::WindupFor(ECombatPayload::RPG)+float(Range/FCombatThrow::RocketSpeed);
    if(!FriendlyClear(F,Eye,Point+FVector(0.,0.,90.)) ||
       !BlastAreaSafe(F.Team,Point,FCombatThrow::DamageRadiusFor(ECombatPayload::RPG)+155.,Arrival))
        return ERocketCheck::Friendly;
    if(FMath::Abs(Point.Z-F.Foot.Z)>240. || RocketLaneLength(RoutesRef(),F.Foot,Point)+1.<Range)
        return ERocketCheck::Blocked;
    return ERocketCheck::Clear;
}

void ACombatBattleSimulation::SampleRocketReach(int32 Id,int32 Samples,TArray<FVector>& Out) const
{
    Out.Reset();
    if(Samples<3 || !Units.IsValidIndex(Id) || !CanCommand(Id,Units[Id].Team) || Units[Id].AvailableRockets()<=0)return;
    const auto& F=Units[Id];
    // The perimeter is only a terrain preview. Cursor checks and release use
    // the exact point, current bodies, predicted crossing paths and blast area.
    Out.Reserve(Samples);
    for(int32 I=0;I<Samples;++I)
    {
        const FVector Dir=FRotator(0.,360.*I/Samples,0.).Vector();
        const FVector Far=F.Foot+Dir*FCombatRocketTask::MaxRange;
        double D=RocketLaneLength(RoutesRef(),F.Foot,Far);
        for(const auto& Ally:Units)
        {
            if(Ally.Id==Id || Ally.Team!=F.Team || !Ally.Active())continue;
            const FVector Delta=Ally.Foot-F.Foot;
            const double Along=Delta.Dot(Dir);
            if(Along>0. && Along<D && FMath::Abs(Delta.Z)<45. &&
                Delta.SizeSquared2D()-Along*Along<FMath::Square(48.))D=Along;
        }
        Out.Add(RoutesRef().Ground(F.Foot+Dir*FMath::Max(D,FCombatRocketTask::MinRange)));
    }
}

FCombatRocketChoice ACombatBattleSimulation::CheckRocketStrike(int32 Side,const TArray<int32>& Ids,FVector Point) const
{
    FCombatRocketChoice Best;
    if(!RouteProvider || Point.ContainsNaN() || FMath::Abs(RoutesRef().Ground(Point).Z-Point.Z)>25.)
        return {ERocketCheck::NoGround};
    double BestCost=MAX_dbl;
    for(int32 Id:Ids)
    {
        if(!CanCommand(Id,Side))continue;
        const auto& F=Units[Id];
        if(!F.Kit.IsHeavy())continue;
        // The toolbar treats a group with a pending assignment as cancel-only.
        // A repeated click must not spill over onto the next heavy in the group.
        if(F.Strike.Active())return {ERocketCheck::Assigned,Id};
        const auto Result=F.AvailableRockets()<=0?ERocketCheck::Empty:CheckRocketLane(F,Point);
        const double D=FVector::Dist2D(F.Foot,Point);
        // Prefer someone able to take the shot now, then the least exposed
        // gunner. Order in the selection array must never decide who fires.
        const double Cost=(RocketPositionSafe(F) && Time>=F.NextThrow?0.:100000.)+
            F.Suppression*300.+FMath::Max(0.f,F.NextThrow-Time)*2000.+D;
        if(Result>Best.Check || (Result==Best.Check && (Cost<BestCost || (Cost==BestCost && Id<Best.Shooter))))
        {
            Best={Result,Id,D};
            BestCost=Cost;
        }
    }
    return Best;
}

FCombatRocketChoice ACombatBattleSimulation::IssueRocketStrike(int32 Side,const TArray<int32>& Ids,FVector Point)
{
    const auto Choice=CheckRocketStrike(Side,Ids,Point);
    if(Choice.Valid())
    {
        auto& F=Units[Choice.Shooter];
        F.Strike.Target=Point;
        F.Strike.Lane=ERocketCheck::Clear;
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("strike_order %.3f %d %.3f %.3f"),Time,F.Id,Point.X*.01,Point.Y*.01);
    }
    return Choice;
}

void ACombatBattleSimulation::CancelRocketStrike(int32 Side,int32 Id)
{
    if(!CanCommand(Id,Side))return;
    auto& F=Units[Id];
    if(!F.Strike.Active())return;
    F.Strike.Target.Reset();
    if(F.Pending.Owner==Id && F.Pending.IsPlayerStrike())AbortPreparation(F,TEXT("player_cancel"));
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("strike_cancel %.3f %d"),Time,Id);
}

bool ACombatBattleSimulation::RocketPositionSafe(const FCombatFighter& F) const
{
    using EA=ECombatAction;
    const auto& Q=Squads[F.Team];
    if(!F.Active() || F.bDressing || F.Health<22.f || F.Suppression>38.f || F.Stamina<19.f ||
       F.Organisation<25.f || F.Pressure.Pinned(Time) || Time-F.LastIncoming<.65f ||
       F.bCQBSearch || Q.Helper==F.Id || Q.bWithdrawing || Time<F.RetreatUntil ||
       Time<F.StopUntil || Time<F.TuckUntil)return false;
    const bool Preparing=F.Pending.Owner==F.Id && F.Pending.IsPlayerStrike();
    if(F.Position.Valid())
    {
        if(!F.Position.bReady || F.Moving())return false;
        if(F.Action==EA::Aim || (Preparing && F.Pending.bFromPeek))
            return Time<F.ExposeUntil && FVector::Dist2D(F.Foot,F.Position.Fire)<=10.;
        return F.AtCover() && (Preparing || F.Action==EA::Hide || F.Action==EA::Hold || F.Action==EA::Look);
    }
    // In quiet terrain a soldier can pause in place. In contact he must wait
    // for his normal cover/peek cycle. Never route to the designated target.
    // A remote radio report can refresh Seen while this position stays quiet.
    if(F.Pressure.bLocalDanger || Time-F.Pressure.LastVisual<3.f || Time-F.LastIncoming<3.f ||
       F.Target!=INDEX_NONE)return false;
    return (Preparing && !F.Pending.bFromPeek) || F.Action==EA::Hold || F.Action==EA::Look ||
        F.Action==EA::Search || F.Action==EA::Move || F.Action==EA::Flank || F.Action==EA::Deploy;
}
