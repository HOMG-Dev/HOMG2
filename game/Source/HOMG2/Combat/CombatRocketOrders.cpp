#include "Combat/CombatBattle.h"
#include "Combat/CombatDestruction.h"
#include "Components/PrimitiveComponent.h"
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

// Resolve a face by position, not by retaining a component pointer. A hit may
// replace the entire original component with a freshly cut procedural mesh.
bool StrikeWallAt(const FCombatRouteProvider& Map,FVector Point,FVector Normal,FHitResult& Hit)
{
    return Map.World->LineTraceSingleByChannel(Hit,Point+Normal*12.,Point-Normal*24.,
               ECC_Visibility,Map.Geometry) && Hit.GetComponent() &&
        Hit.GetComponent()->ComponentHasTag(UCombatDestructionComponent::WallTag()) &&
        Hit.ImpactNormal.Dot(Normal)>.88;
}
}

ERocketCheck ACombatBattleSimulation::CheckRocketLane(const FCombatFighter& F,FVector Point,FVector WallNormal) const
{
    const bool OnWall=!WallNormal.IsZero();
    FHitResult Face;
    if(OnWall && !StrikeWallAt(RoutesRef(),Point,WallNormal,Face))return ERocketCheck::WallGone;
    const double Range=FVector::Dist2D(F.Foot,Point);
    if(Range<FCombatRocketTask::MinRange)return ERocketCheck::TooClose;
    if(Range>FCombatRocketTask::MaxRange)return ERocketCheck::TooFar;
    const FVector Eye=F.Foot+FVector(0.,0.,147.);
    const float Arrival=State.Time+FCombatThrow::WindupFor(ECombatPayload::RPG)+float(Range/FCombatThrow::RocketSpeed);
    if(!FriendlyClear(F,Eye,OnWall?Point:Point+FVector(0.,0.,90.)) ||
       !BlastAreaSafe(F.Team,Point,FCombatThrow::DamageRadiusFor(ECombatPayload::RPG)+155.,Arrival))
        return ERocketCheck::Friendly;
    if(OnWall)
    {
        // End the sphere at the outside of the wall. Its intended first
        // contact is allowed, but not another room, the far face or a tree.
        const FVector End=Face.ImpactPoint+WallNormal*FCombatThrow::RocketRadius;
        if((Eye-End).Dot(WallNormal)<=0.)return ERocketCheck::Blocked;
        FHitResult First;
        const auto& Map=RoutesRef();
        if(Map.World->SweepSingleByChannel(First,Eye,End,FQuat::Identity,ECC_Visibility,
            FCollisionShape::MakeSphere(float(FCombatThrow::RocketRadius)),Map.Geometry) &&
           (First.GetComponent()!=Face.GetComponent() || FVector::Dist(First.Location,End)>12.))
            return ERocketCheck::Blocked;
    }
    else if(FMath::Abs(Point.Z-F.Foot.Z)>240. || RocketLaneLength(RoutesRef(),F.Foot,Point)+1.<Range)
        return ERocketCheck::Blocked;
    return ERocketCheck::Clear;
}

ERocketCheck ACombatBattleSimulation::RefreshStrikeLane(FCombatFighter& F)
{
    if(!F.Strike.Active())return ERocketCheck::Unavailable;
    F.Strike.Lane=CheckRocketLane(F,*F.Strike.Target,F.Strike.WallNormal);
    if(F.Strike.Lane==ERocketCheck::WallGone)
    {
        // The order has lost its actual surface. A temporary obstruction or
        // danger keeps the assignment alive, even when it stops a windup.
        F.Strike.LastWallLost=State.Time;
        ClearStrike(F);
    }
    return F.Strike.Lane;
}

// Invert a continuous radial CDF with P(R <= 5 m) = .5 and P(R <= 10 m) = .9.
// Units are cm. The automatic support profile lives in RocketScatter and is
// unaffected by a player's designation or by any of the local random draws.
double FCombatThrow::DesignatedRadius(double Sample)
{
    constexpr double Exponent=.5773602566704804; // ln(2) / ln(ln(10) / ln(2))
    const double Mass=-FMath::Loge(1.-FMath::Clamp(Sample,0.,1.-1.e-8));
    return RocketErrorScale*1000.*FMath::Pow(Mass/.6931471805599453,Exponent);
}

bool ACombatBattleSimulation::PlanDesignatedRocket(const FCombatFighter& F,FCombatThrow& Choice) const
{
    const FVector Mark=Choice.ReservedArea();
    const FVector Eye=F.Foot+FVector(0.,0.,147.);
    FRandomStream Spread(F.Strike.SpreadSeed);
    const double Radius=FCombatThrow::DesignatedRadius(Spread.FRand());
    const auto TryRay=[&](FVector End)
    {
        const double Range=FVector::Dist2D(F.Foot,End);
        if(Range<FCombatRocketTask::MinRange || Range>FCombatRocketTask::MaxRange)return false;
        const FVector Direction=(End-Eye).GetSafeNormal();
        auto Trial=Choice;
        Trial.End=End;
        Trial.Launch(Eye+Direction*91.,0.f,GetWorld()->GetGravityZ());
        // AlliesSafe sweeps the entire flight for the first real contact.
        if(!AlliesSafe(Trial))return false;
        Choice=Trial;
        return true;
    };

    // A facade miss primarily moves across the wall, with slight vertical
    // jitter around the actual floor selected. Never sample terrain at the
    // clicked wall coordinate. Keep the same radial error across retries.
    if(Choice.bWallStrike)
    {
        const FVector Normal=F.Strike.WallNormal;
        const FVector Across=FVector::UpVector.Cross(Normal).GetSafeNormal();
        const double Side=Spread.FRand()<.5f?-1.:1.;
        const double Rise=Spread.FRandRange(-1.f,1.f)*FMath::Min(Radius*.12,65.*FCombatThrow::RocketErrorScale);
        for(double Sign:{Side,-Side})
        {
            const FVector Offset=Mark+Across*(Sign*Radius);
            for(double Z:{Rise,0.})
            {
                FHitResult Face;
                if(!StrikeWallAt(RoutesRef(),Offset+FVector(0.,0.,Z),Normal,Face))continue;
                const FVector End=Face.ImpactPoint+Face.ImpactNormal*FCombatThrow::RocketRadius;
                if((Eye-End).Dot(Face.ImpactNormal)>0. && TryRay(End))return true;
            }
        }
    }

    // Narrow houses and window openings can be missed. Only admit an actual
    // nearby intercept at the sampled radius, never force a hit at the foot
    // of the selected facade. In clutter try other bearings at that radius.
    const double Start=Spread.FRand()*360.;
    auto TryGround=[&](double Angle)
    {
        const FVector P=Mark+FRotator(0.,Angle,0.).Vector()*Radius;
        const FVector Ground=RoutesRef().Ground(P);
        return FMath::Abs(Ground.Z-F.Foot.Z)<=240. &&
            TryRay(Ground+FVector(0.,0.,FCombatThrow::RocketRadius));
    };
    for(int32 I=0;I<12;++I)if(TryGround(Start+137.508*I))return true;
    // The first bearings may all leave a narrow gap between obstacles.
    // Sample either side of the clear centre line at the SAME miss radius.
    const double Heading=(Mark-Eye).Rotation().Yaw;
    for(double Offset:{0.,4.,-4.,9.,-9.,15.,-15.})
        if(TryGround(Heading+Offset) || TryGround(Heading+180.+Offset))return true;
    return false;
}

void ACombatBattleSimulation::SampleRocketReach(int32 Id,int32 Samples,TArray<FVector>& Out) const
{
    Out.Reset();
    if(Samples<3 || !State.Units.IsValidIndex(Id) || !CanCommand(Id,State.Units[Id].Team) || State.Units[Id].AvailableRockets()<=0)return;
    const auto& F=State.Units[Id];
    // The perimeter is only a terrain preview. Cursor checks and release use
    // the exact point, current bodies, predicted crossing paths and blast area.
    Out.Reserve(Samples);
    for(int32 I=0;I<Samples;++I)
    {
        const FVector Dir=FRotator(0.,360.*I/Samples,0.).Vector();
        const FVector Far=F.Foot+Dir*FCombatRocketTask::MaxRange;
        double D=RocketLaneLength(RoutesRef(),F.Foot,Far);
        for(const auto& Ally:State.Units)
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

FCombatRocketChoice ACombatBattleSimulation::CheckRocketStrike(int32 Side,const TArray<int32>& Ids,
    FVector Point,FVector WallNormal) const
{
    return ChooseRocketeer(Side,0,Ids,Point,WallNormal);
}

FCombatRocketChoice ACombatBattleSimulation::ChooseRocketeer(int32 Side,int32 Commander,const TArray<int32>& Ids,
    FVector Point,FVector WallNormal) const
{
    FCombatRocketChoice Best;
    if(!RouteProvider || Point.ContainsNaN() || WallNormal.ContainsNaN())return {ERocketCheck::NoGround};
    WallNormal=WallNormal.GetSafeNormal();
    if(FMath::Abs(WallNormal.Z)>.3 || (WallNormal.IsZero() && FMath::Abs(RoutesRef().Ground(Point).Z-Point.Z)>25.))
        return {ERocketCheck::NoGround};
    double BestCost=MAX_dbl;
    for(int32 Id:Ids)
    {
        if(!OwnsFighter(Id,Side,Commander))continue;
        const auto& F=State.Units[Id];
        if(!F.Kit.IsHeavy())continue;
        // The toolbar treats a group with a pending assignment as cancel-only.
        // A repeated click must not spill over onto the next heavy in the group.
        if(F.Strike.Active())return {ERocketCheck::Assigned,Id};
        const auto Result=F.AvailableRockets()<=0?ERocketCheck::Empty:CheckRocketLane(F,Point,WallNormal);
        const double D=FVector::Dist2D(F.Foot,Point);
        // Prefer someone able to take the shot now, then the least exposed
        // gunner. Order in the selection array must never decide who fires.
        const double Cost=(RocketPositionSafe(F) && State.Time>=F.NextThrow?0.:100000.)+
            F.Suppression*300.+FMath::Max(0.f,F.NextThrow-State.Time)*2000.+D;
        if(Result>Best.Check || (Result==Best.Check && (Cost<BestCost || (Cost==BestCost && Id<Best.Shooter))))
        {
            Best={Result,Id,D,WallNormal};
            BestCost=Cost;
        }
    }
    return Best;
}

FCombatRocketChoice ACombatBattleSimulation::IssueRocketStrike(int32 Side,const TArray<int32>& Ids,
    FVector Point,FVector WallNormal)
{
    return AssignRocket(CheckRocketStrike(Side,Ids,Point,WallNormal),Point);
}

FCombatRocketChoice ACombatBattleSimulation::AssignRocket(const FCombatRocketChoice& Choice,FVector Point)
{
    if(Choice.Valid())
    {
        auto& F=State.Units[Choice.Shooter];
        F.Strike.Target=Point;
        F.Strike.WallNormal=Choice.WallNormal;
        F.Strike.Lane=ERocketCheck::Clear;
        // Freeze dispersion per task. A blocked firing lane may postpone a
        // shot but must never reroll it until an unusually accurate one wins.
        F.Strike.SpreadSeed=int32(HashCombineFast(HashCombineFast(State.Seed,State.SimFrame),
            HashCombineFast(F.Id,F.AvailableRockets())));
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("strike_order %.3f %d %.3f %.3f %.3f %s"),State.Time,F.Id,
            Point.X*.01,Point.Y*.01,Point.Z*.01,F.Strike.OnWall()?TEXT("wall"):TEXT("ground"));
    }
    return Choice;
}

void ACombatBattleSimulation::CancelRocketStrike(int32 Side,int32 Id)
{
    if(CanCommand(Id,Side))ClearStrike(State.Units[Id]);
}

void ACombatBattleSimulation::ClearStrike(FCombatFighter& F)
{
    const int32 Id=F.Id;
    if(!F.Strike.Active())return;
    F.Strike.Target.Reset();
    if(F.Pending.Owner==Id && F.Pending.IsPlayerStrike())AbortPreparation(F,TEXT("player_cancel"));
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("strike_cancel %.3f %d"),State.Time,Id);
}

bool ACombatBattleSimulation::RocketPositionSafe(const FCombatFighter& F) const
{
    using EA=ECombatAction;
    const auto& Q=State.Squads[F.Squad];
    if(!F.Active() || F.Crossing.Busy() || RoutesRef().Road(F.Foot) || F.bDressing || F.Health<22.f || F.Suppression>38.f || F.Stamina<19.f ||
       F.Organisation<25.f || F.Pressure.Pinned(State.Time) || State.Time-F.LastIncoming<.65f ||
       F.bCQBSearch || Q.Helper==F.Id || Q.bWithdrawing || State.Time<F.RetreatUntil ||
       State.Time<F.StopUntil || State.Time<F.TuckUntil)return false;
    const bool Preparing=F.Pending.Owner==F.Id && F.Pending.IsPlayerStrike();
    if(F.Position.Valid())
    {
        if(F.Strike.Active() && !F.Position.Protects(RoutesRef(),F.Foot,F.Strike.Target.GetValue()))return false;
        if(!F.Position.bReady || F.Moving())return false;
        if(F.Action==EA::Aim || (Preparing && F.Pending.bFromPeek))
            return State.Time<F.ExposeUntil && FVector::Dist2D(F.Foot,F.Position.Fire)<=10.;
        return F.AtCover() && (Preparing || F.Action==EA::Hide || F.Action==EA::Hold || F.Action==EA::Look);
    }
    return false;
}
