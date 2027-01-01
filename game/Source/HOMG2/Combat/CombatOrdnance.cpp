#include "Combat/CombatOrdnance.h"

#include "Combat/CombatBattle.h"
#include "Combat/CombatGround.h"
#include "Engine/World.h"

namespace
{
using EPayload=ECombatPayload;
using ERequest=ECombatRequest;
const TCHAR* PayloadName(EPayload Kind)
{
    switch(Kind)
    {
        case EPayload::Smoke: return TEXT("smoke");
        case EPayload::RPG: return TEXT("rpg");
        default: return TEXT("frag");
    }
}
const TCHAR* RequestName(ERequest Request)
{
    switch(Request)
    {
        case ERequest::Vehicle:return TEXT("vehicle");
        case ERequest::Crossing:return TEXT("crossing");
        case ERequest::PlayerStrike:return TEXT("player_strike");
        case ERequest::Evacuate:return TEXT("rescue");
        case ERequest::Advance:return TEXT("advance");
        case ERequest::Withdraw:return TEXT("withdraw");
        default:return TEXT("attack");
    }
}
float BlastRadius(EPayload Kind){return FCombatThrow::DamageRadiusFor(Kind);}

// Spread both ends of nearby bursts. This is a preference with a time
// limit, not a fire token: simultaneous shots remain possible, especially
// at close range. The cyclic rate and selected burst length never change.
float TriggerDelay(const FCombatWorldState& State,FCombatFighter& F)
{
    auto& Rhythm=F.Mind.Cadence;
    const bool Hand=F.Body.HandOnly();
    const bool Urgent=!Hand && F.BurstRangeCm<=FCombatPressure::CloseRange;
    if(Hand)F.Body.RaiseTime=Rhythm.FRandRange(.26f,.37f);
    const float Ready=Hand?F.Body.RaiseTime+.04f:Urgent?.01f:.12f*F.Mind.Reaction;
    const float First=Ready+Rhythm.FRandRange(0.f,Urgent?.095f:.23f)*F.Mind.Patience;
    const float Gap=State.Rules.Decisions.BurstSpacingSeconds;
    if(Gap<=0.f)return First;
    const float Duration=(F.BurstSize-1)*F.Kit.Weapon.Seconds(ACombatBattleSimulation::ClockHz);
    const float Budget=Urgent?.11f:Hand?.34f:.46f;
    const float Step=Budget*Rhythm.FRandRange(.23f,.32f);
    float Best=First,BestCost=MAX_flt;
    for(float Extra=0.f;Extra<=Budget;Extra+=Step)
    {
        const float Begin=State.Time+First+Extra;
        float Cost=.32f*Extra/Budget;
        for(const auto& Other:State.Units)
        {
            if(Other.Id==F.Id || Other.Squad!=F.Squad || !Other.Active() ||
               (!Other.Firing() && State.Time-Other.LastShot>Gap) ||
               FVector::DistSquared2D(Other.Foot,F.Foot)>FMath::Square(4800.))continue;
            const float End=Other.Firing()?Other.NextShot+(Other.Burst-1)*
                Other.Kit.Weapon.Seconds(ACombatBattleSimulation::ClockHz):Other.LastShot;
            auto Penalty=[Gap](float Delta){return FMath::Max(0.f,1.f-FMath::Abs(Delta)/Gap);};
            Cost+=Penalty(Begin-Other.BurstStart)+Penalty(Begin+Duration-End);
        }
        if(Cost<BestCost){Best=First+Extra;BestCost=Cost;}
        if(Cost<=.32f*Extra/Budget)break;
    }
    return Best;
}

// Both planning and release use the same criteria. IncomingFrom links a recent
// hit or near miss to a squad sighting. Never use the shooter's live position.
struct FAttackNeed
{
    int32 Targets=0;
    bool bPressured=false;
    bool bFiringPosition=false;
    bool bOrdered=false;
    bool bEngaged=false;
    bool bSmokeSuppression=false;
    bool bCoveredFrag=false;
    bool Opportunistic() const
    {
        return bCoveredFrag && !bPressured && Targets==1 && !bFiringPosition && !bOrdered && !bEngaged;
    }
    const TCHAR* Reason() const
    {
        if(bSmokeSuppression)return TEXT("smoke_suppression");
        if(bPressured)return TEXT("pressure");
        if(Targets>=2)return TEXT("cluster");
        if(Opportunistic())return TEXT("covered_target");
        return bOrdered?TEXT("ordered"):bFiringPosition?TEXT("firing_position"):TEXT("engaged_target");
    }
    bool WorthSpending(int32 Remaining) const
    {
        if(Remaining<=0 || Targets<=0)return false;
        if(bPressured || Targets>=2)return true;
        return Remaining>1 && (bFiringPosition || bOrdered || bEngaged || bCoveredFrag || bSmokeSuppression);
    }
};

struct FScreenNeed
{
    ERequest Purpose=ERequest::Advance;
    FVector Danger=FVector::ZeroVector;
    float Priority=0;
    bool bCritical=false;
};

struct FSupportReview
{
    const ACombatBattleSimulation& Battle;
    const FCombatRouteProvider& Map;
    const FCombatSquad& Squad;
    int32 Side;

    int32 SmokeReserve() const
    {
        int32 Count=0;
        for(const auto& U:Battle.View().Units)
            if(U.Squad==Squad.Id && U.Active())Count+=U.Kit.Smokes;
        return Count;
    }

    const FCombatContact* Sighting(int32 EnemyId,float MaxAge) const
    {
        if(!Battle.View().Units.IsValidIndex(EnemyId))return nullptr;
        const auto& Enemy=Battle.View().Units[EnemyId];
        if(Enemy.Team==Side || !Enemy.Active())return nullptr;
        const auto& C=Squad.Contacts[Enemy.Number];
        return C.Enemy==EnemyId && C.bVisual && Battle.View().Time-C.Stamp<=MaxAge ? &C : nullptr;
    }

    static constexpr float FragMemory=1.45f; // includes the .68 s windup at release
    const FCombatContact* AttackSighting(const FCombatFighter& F,EPayload Kind,int32 EnemyId) const
    {
        const auto* C=Sighting(EnemyId,Kind==EPayload::RPG?18.f:FragMemory);
        if(!C)return nullptr;
        const float Cloud=Battle.Obscuration(F.Foot+FVector(0,0,143),C->Last+FVector(0,0,100));
        // Smoke permits area suppression on the last visual report. The
        // snapshot expires and never follows a hidden soldier.
        if(Kind==EPayload::RPG && Cloud>.35f)return C;
        return Cloud<=.35f && Battle.View().Time-C->Stamp<=(Kind==EPayload::RPG?6.f:FragMemory)?C:nullptr;
    }

    bool AlreadyCovered(const FCombatFighter& F,EPayload Kind,FVector Point) const
    {
        const auto SameArea=[&](const FCombatThrow& Other)
        {
            return Other.Kind!=EPayload::Smoke &&
                FVector::DistSquared(Other.ReservedArea(),Point)<FMath::Square(FMath::Max(BlastRadius(Kind),BlastRadius(Other.Kind))*1.1f);
        };
        for(const auto& Ally:Battle.View().Units)
            if(Ally.Team==Side && Ally.Id!=F.Id && Ally.Active() &&
               Ally.Pending.Owner!=INDEX_NONE && SameArea(Ally.Pending))return true;
        for(const auto& P:Battle.View().Projectiles)
            if(Battle.View().Units.IsValidIndex(P.Owner) && Battle.View().Units[P.Owner].Team==Side && SameArea(P))return true;
        return false;
    }

    FAttackNeed Attack(const FCombatFighter& F,EPayload Kind,int32 EnemyId,FVector Point,float Windup,bool Ordered) const
    {
        FAttackNeed Need;
        if(AlreadyCovered(F,Kind,Point))return Need;
        const double Radius=BlastRadius(Kind)*.84;
        const auto* Primary=AttackSighting(F,Kind,EnemyId);
        const FVector Center=Point+FVector(0,0,Kind==EPayload::RPG?72.:32.);
        auto InReach=[&](const FCombatContact& C)
        {
            return FVector::Dist(Point,C.Last)<=Radius &&
                Map.Sees(Center,C.Last+FVector(0,0,65));
        };
        if(!Primary)return Need;
        Need.bSmokeSuppression=Kind==EPayload::RPG &&
            Battle.Obscuration(F.Foot+FVector(0,0,143),Primary->Last+FVector(0,0,100))>.35f;
        if(Need.bSmokeSuppression)
        {
            // The remembered sector may have drifted since the report.
            // Dispersion is applied separately, after this decision.
            if(FVector::Dist2D(Point,Primary->Last)>1600.)return {};
            Need.Targets=1;
            return Need;
        }
        if(!InReach(*Primary))return Need;
        const auto& Fire=Squad.ObservedFire[Battle.View().Units[EnemyId].Number];
        const bool WellSupplied=Kind==EPayload::RPG && F.Kit.Rounds>1;
        Need.bFiringPosition=Fire.Enemy==EnemyId && Fire.bVisual &&
            Battle.View().Time-Fire.Stamp+Windup<=(Kind==EPayload::RPG?(WellSupplied?9.f:5.f):5.f) &&
            FVector::DistSquared(Fire.Last,Primary->Last)<FMath::Square(265.);
        Need.bOrdered=Ordered;
        const bool Acquired=F.Action==ECombatAction::Aim ||
            (F.Throwing() && F.Pending.Owner==F.Id && F.Pending.bFromPeek && F.Pending.Beneficiary==EnemyId);
        const bool CoveredLauncher=Kind==EPayload::RPG && F.AtCover() &&
            (F.Action==ECombatAction::Hide || F.Action==ECombatAction::Hold || F.Action==ECombatAction::Look ||
                (F.Throwing() && F.Pending.Owner==F.Id));
        Need.bEngaged=Kind==EPayload::RPG?
            F.Kit.Rounds>1 && (CoveredLauncher ||
                (Acquired && (F.Position.Watch.Enemy==EnemyId || F.Target==EnemyId))):
            Acquired && (F.Position.Watch.Enemy==EnemyId || F.Target==EnemyId) && F.Kit.Frags>2;
        // A tucked soldier can throw at the same fresh visual fix used
        // to suppress from cover. Never acquire a new enemy during windup.
        Need.bCoveredFrag=Kind==EPayload::Frag && F.AtCover() && F.Position.bReady &&
            (F.Throwing()?F.Pending.bCoveredFrag && F.Pending.Beneficiary==EnemyId:
                F.Seen.bVisual && F.Seen.Enemy==EnemyId && Battle.View().Time-F.Seen.Stamp<=FragMemory);
        for(const auto& C:Squad.Contacts)
        {
            if(!AttackSighting(F,Kind,C.Enemy) || !InReach(C))continue;
            ++Need.Targets;
            for(const auto& U:Battle.View().Units)
            {
                if(U.Team!=Side || !U.Active() || U.LastIncomingFrom!=C.Enemy)continue;
                const float Age=Battle.View().Time-U.LastIncoming;
                // One stray round or our own burst cannot trigger a counter-attack.
                if(Age+Windup<=2.8f && (U.bIncomingHit || (U.IncomingRounds>=2 && U.Suppression>=18.f)))
                {
                    Need.bPressured=true;
                    break;
                }
            }
        }
        return Need;
    }

    FScreenNeed Screen(const FCombatFighter& U,int32 Reserve,float Windup) const
    {
        if(U.Squad!=Squad.Id || U.bDead || Reserve<=0)return {};
        const bool Evac=Squad.Casualty==U.Id && !U.Active() && Squad.Evac.Dropped<0 &&
            Battle.View().Units.IsValidIndex(Squad.Helper) && Battle.View().Units[Squad.Helper].Active();
        // A committed leg has a complete multi-bearing screen request.
        // Do not issue a second throw based on the runner's current feet.
        if(U.Crossing.Busy() || (Evac && Battle.View().Units[Squad.Helper].Crossing.Busy()))return {};
        const bool Withdraw=U.Action==ECombatAction::Retreat;
        const bool Advancing=!Squad.bWithdrawing && (U.Assignment.bCanMove || U.Assignment.Phase==EBattlePhase::Search) &&
            (U.Action==ECombatAction::Bound || U.Action==ECombatAction::Move || U.Action==ECombatAction::Flank);
        const float Age=Battle.View().Time-U.LastIncoming;
        const bool Critical=Evac || (Age<1.55f && (U.Suppression>=34.f || U.bIncomingHit));
        if(!Evac && !U.bIncomingHit && U.IncomingRounds<2)return {};
        // A burst often stops a crossing before the throw animation finishes.
        // Keep screening the exposed soldier until they actually reach safety.
        const bool Stalled=!U.AtCover() && !U.bSheltered && !U.Firing() &&
            (U.Action==ECombatAction::Recover || U.Action==ECombatAction::Look ||
             U.Action==ECombatAction::GetCover || U.Action==ECombatAction::Scatter) &&
            (Critical || U.Suppression>=20.f);
        if(!Evac && (!U.Active() || (!Stalled && (!U.Moving() || (!Withdraw && !Advancing))) ||
            Age+Windup>3.f || (Reserve==1 && !Critical)))return {};
        const auto* Source=Sighting(U.LastIncomingFrom,2.5f);
        // A fresh casualty gives a short-lived direction for the rescue.
        // A long-abandoned firing position does not justify another screen.
        if(!Source && !(Evac && Battle.View().Time-U.DownAt+Windup<4.f))return {};
        const FVector Danger=Source?Source->Last:U.WoundSource;
        const FVector From=U.Foot+FVector(0,0,100),To=Danger+FVector(0,0,140);
        if(FVector::Dist2D(Danger,U.Foot)<1250. || Map.IsIndoor(U.Foot) ||
           !Map.Sees(From,To) || Battle.Obscuration(From,To)>.25f)return {};
        const float Priority=(Evac?500.f:Withdraw?260.f:100.f)+U.Suppression+
            (Critical?30.f:0.f)+(Map.Road(U.Foot)?18.f:0.f);
        return {Evac?ERequest::Evacuate:Withdraw?ERequest::Withdraw:ERequest::Advance,Danger,Priority,Critical};
    }

    bool Covers(const FCombatFighter& U,FVector Danger,FVector End) const
    {
        const FVector Axis=(Danger-U.Foot).GetSafeNormal2D();
        const double Lead=(End-U.Foot).Dot(Axis);
        if(Lead<900. || Lead>3050. || Lead>FVector::Dist2D(Danger,U.Foot)*.9 || Map.IsIndoor(End))return false;
        // Include forming screens and smoke still in flight, even if the
        // current frame's optical density is zero.
        for(const auto& Cloud:Battle.View().Smoke)
            if(Battle.View().Time-Cloud.Born<15.f && FVector::Dist2D(End,Cloud.Origin)<1450.)return false;
        for(const auto& P:Battle.View().Projectiles)
            if(P.Kind==EPayload::Smoke && FVector::Dist2D(End,P.End)<1450.)return false;
        const FCombatSmoke Planned{End,0.f};
        return Planned.Opacity(U.Foot+FVector(0,0,100),Danger+FVector(0,0,140),2.f)>=FCombatSmoke::BlockThreshold;
    }
};
}

float FCombatSmoke::Opacity(FVector A,FVector B,float Time) const
{
    const float Alpha=Density(Time);
    if(Alpha<=0.f)return 0.f;
    const FVector Size=Extent(Time);
    const FVector Start=(A-Center(Time))/Size;
    const FVector Delta=(B-A)/Size;
    const double Length=Delta.Length();
    if(Length<UE_SMALL_NUMBER)return 0.f;
    const double Mid=-Start.Dot(Delta)/Length;
    const double Radicand=1.-(Start.SizeSquared()-Mid*Mid);
    if(Radicand<=0.)return 0.f;
    const double Half=FMath::Sqrt(Radicand);
    const double Through=FMath::Min(Length,Mid+Half)-FMath::Max(0.,Mid-Half);
    // Scale by the length inside the cloud as it blooms. Very close silhouettes remain visible.
    const float Depth=float(Through/Length*(B-A).Length());
    return Alpha*FMath::SmoothStep(25.f,365.f,Depth);
}

float ACombatBattleSimulation::Obscuration(FVector A,FVector B) const
{
    float Transmission=1.f;
    for(const FCombatSmoke& Cloud:State.Smoke)
        Transmission*=1.f-Cloud.Opacity(A,B,State.Time);
    return 1.f-Transmission;
}

bool ACombatBattleSimulation::VisibleLine(FVector A,FVector B) const
{
    return Obscuration(A,B)<FCombatSmoke::BlockThreshold && RoutesRef().Sees(A,B);
}

bool ACombatBattleSimulation::TryPlayerStrike(FCombatFighter& F)
{
    if(!F.Strike.Active() || F.Throwing())return false;
    const auto& Q=State.Squads[F.Squad];
    if(RefreshStrikeLane(F)!=ERocketCheck::Clear || State.Time<F.NextThrow || State.Time<Q.NextAttack || !RocketPositionSafe(F))return false;
    const FVector Target=*F.Strike.Target;
    const FSupportReview Review{*this,RoutesRef(),Q,F.Team};
    if(Review.AlreadyCovered(F,EPayload::RPG,Target))return false;
    return PrepareThrow(F,EPayload::RPG,Target,ERequest::PlayerStrike,INDEX_NONE);
}

// A covered heavy chooses its launcher at the actual firing decision. The squad's
// slower planning tick can miss an aim window shorter than its own interval.
// Failing any launcher check leaves the normal machine-gun burst available.
bool ACombatBattleSimulation::TryRocketAttack(FCombatFighter& F)
{
    if(!F.Kit.IsHeavy() || F.Kit.Rounds<=0 || !F.Active() || State.Time<3.f ||
        F.Action!=ECombatAction::Aim || !F.Position.bReady || !F.Position.Valid() ||
        FVector::Dist2D(F.Foot,F.Position.Fire)>10. || State.Time>=F.ExposeUntil ||
        F.Health<22.f || F.Suppression>52.f || F.Stamina<19.f || F.bDressing ||
        F.Pressure.Pinned(State.Time) || State.Time<F.NextThrow || State.Time<F.StopUntil ||
        State.Time<F.TuckUntil)return false;
    const auto& Q=State.Squads[F.Squad];
    if(Q.Helper==F.Id || State.Time<Q.NextAttack)return false;
    int32 Reservations=0;
    for(const auto& U:State.Units)if(U.Squad==F.Squad && U.Active() && U.Throwing())++Reservations;
    if(Reservations>=2)return false;
    if(F.Strike.Active())return TryPlayerStrike(F);
    const FSupportReview Review{*this,RoutesRef(),Q,F.Team};
    const int32 Enemy=F.BurstTarget.Enemy;
    const auto* Contact=Review.AttackSighting(F,EPayload::RPG,Enemy);
    if(!Contact)return false;
    const FVector Point=RoutesRef().Ground(Contact->Last);
    const auto Need=Review.Attack(F,EPayload::RPG,Enemy,Point,
        FCombatThrow::WindupFor(EPayload::RPG),InAttackArea(F.Order,Point));
    return Need.WorthSpending(F.Kit.Rounds) &&
        PrepareThrow(F,EPayload::RPG,Point,ERequest::Attack,Enemy);
}

void ACombatBattleSimulation::StartBurst(FCombatFighter& F,ECombatAction Mode)
{
    FCombatWeaponSystem{State,RoutesRef(),*this,Witnesses,bTrace}.StartBurst(F,Mode);
}

void FCombatWeaponSystem::StartBurst(FCombatFighter& F,ECombatAction Mode)
{
    if(!CanFireFrom(F,F.BurstTarget.Last))return;
    if(!F.Body.HandOnly() && Host.TryRocketAttack(F))return;
    if(F.Ammo<=0)return;
    if(!F.Body.HandOnly())
    {
        F.Body.Intent=F.BurstTarget.Enemy==INDEX_NONE?EFireIntent::Area:
            (F.Mind.bVisible && F.Target==F.BurstTarget.Enemy?EFireIntent::Direct:EFireIntent::LastKnown);
    }
    const FVector From=F.Foot+FVector(0,0,145.);
    const FVector Aim=F.BurstTarget.Last+FVector(0,0,146.);
    if(Host.Obscuration(From,Aim)>=FCombatSmoke::BlockThreshold)Mode=ECombatAction::BlindFire;
    F.BurstRangeCm=FVector::Dist2D(F.Foot,F.BurstTarget.Last);
    F.bBurstCovering=F.Assignment.bCovering;
    const int Request=F.Mind.Cadence.RandRange(F.Kit.MinBurst(),F.Kit.MaxBurst());
    const int Spares=State.Rules.ForRole(F.Kit.Role).SpareMagazines;
    const int Full=F.SpareMagazines<0?0:F.Kit.Capacity()*(1+Spares);
    const int Remaining=F.Ammo+FMath::Max(0,F.SpareMagazines)*F.Kit.Capacity();
    F.BurstSize=F.Burst=FMath::Min(F.Ammo,F.Mind.AffordableBurst(Request,Remaining,Full));
    F.bDirectRoomFire=!F.Position.Valid();
    F.BurstStart=F.NextShot=State.Time+TriggerDelay(State,F);
    Host.SetAction(F,Mode);
}

FVector FCombatThrow::RocketScatter(FRandomStream& Stream,float Range,float Pressure,float Age,float Cloud)
{
    // Sample the original range-conditioned distribution first. Scaling
    // only ScaleCm would fail to halve short-range and obscured errors.
    constexpr float ScaleCm=3110.f;
    constexpr float ShapeExponent=.65f;
    const float Visibility=1.f+.51f*Cloud;
    const float Scale=ScaleCm*(.86f+.000016f*Range+.002f*Pressure+.016f*FMath::Min(Age,8.f))*Visibility;
    const float Angle=Stream.FRandRange(0.f,2.f*PI);
    // Limit close contacts to the forward sector. Sample the conditional
    // distribution directly so no ring of shots piles up at the limit.
    const float Limit=FMath::Min(11000.f,.82f*Range);
    const float Mass=1.f-FMath::Exp(-FMath::Pow(Limit/Scale,1.f/ShapeExponent));
    const float Radius=RocketErrorScale*Scale*FMath::Pow(-FMath::Loge(1.f-Stream.FRand()*Mass),ShapeExponent);
    return FVector(FMath::Cos(Angle)*Radius,FMath::Sin(Angle)*Radius,0.);
}

bool ACombatBattleSimulation::BlastAreaSafe(int32 Side,FVector Center,double Limit,float Arrival) const
{
    const auto Near=[&](FVector P){return FVector::DistSquared2D(P,Center)<Limit*Limit;};
    for(const auto& Ally:State.Units)
    {
        if(Ally.Team!=Side || Ally.bDead)continue;
        if(Near(Ally.Foot) || (Ally.Position.Valid() && Near(Ally.Position.Hide)))return false;
        if(Ally.HasRoute() && (Near(Ally.Path[Ally.Step]) ||
            Near(Ally.Foot+Ally.Move*FMath::Clamp(Arrival-State.Time,0.f,1.5f))))return false;
    }
    for(const auto& Q:State.Squads)
        if(Q.Team==Side && Q.Evac.Planned() && (Near(Q.Evac.MedicSpot) || Near(Q.Evac.PatientSpot)))return false;
    for(const auto& V:State.Vehicles)if(V.Spec.Team==Side && V.Active() && Near(V.Foot))return false;
    return true;
}

bool ACombatBattleSimulation::AlliesSafe(const FCombatThrow& Throw) const
{
    if(Throw.Kind==EPayload::Smoke)return true;
    const auto& OwnerUnit=State.Units[Throw.Owner];
    FVector Impact=Throw.End;
    if(Throw.IsRocket())
    {
        // Check the original sector as well as the actual launch ray, both
        // on reservation and release. A miss cannot bypass a crossing ally.
        if(!FriendlyClear(OwnerUnit,Throw.Start,Throw.End))return false;
        if(Throw.RocketAim.IsSet() &&
            !FriendlyClear(OwnerUnit,Throw.Start,Throw.DesignatedSight()))return false;
        auto Probe=Throw;
        const bool Blocked=IntegrateProjectile(Probe,Throw.Fuse,true);
        if(Blocked)Impact=Probe.Position;
        // The rendered grip may differ from the forecast muzzle. A ray
        // that now sails well beyond the chosen sector is no longer valid.
        if(Throw.IsPlayerStrike())
        {
            // Use the same first-contact tolerance when planning and when
            // releasing from the animated socket, including the vertical axis.
            if(!Blocked || FVector::DistSquared(Impact,Throw.End)>FMath::Square(95.))return false;
        }
        else if(Throw.RocketAim.IsSet() && (!Blocked ||
            FVector::DistSquared2D(Impact,Throw.End)>FMath::Square(BlastRadius(Throw.Kind)*1.5)))return false;
        // Low shots and misses can travel behind the aim point. Check feet,
        // torsos and heads along the full predicted path, including that tail.
        for(const auto& Ally:State.Units)
        {
            if(Ally.Id==Throw.Owner || Ally.Team!=OwnerUnit.Team || Ally.bDead)continue;
            FVector A,B;
            FMath::SegmentDistToSegmentSafe(Throw.Start,Probe.Position,Ally.Foot+FVector(0.,0.,16.),
                Ally.Foot+FVector(0.,0.,Ally.Active()?Ally.HeadHeight():48.),A,B);
            if(FVector::DistSquared(A,B)<FMath::Square(46.))return false;
            if(Ally.Moving() && Ally.Active())
            {
                // Relative motion over the actual flight to the first wall or
                // terrain hit. A runner can cross a clear lane after release.
                const double Travel=FVector::Dist(Throw.Start,Probe.Position)/FCombatThrow::RocketSpeed;
                const FVector RelativeEnd=Probe.Position-Ally.Move*Travel;
                FMath::SegmentDistToSegmentSafe(Throw.Start,RelativeEnd,Ally.Foot+FVector(0.,0.,16.),
                    Ally.Foot+FVector(0.,0.,Ally.HeadHeight()),A,B);
                if(FVector::DistSquared(A,B)<FMath::Square(54.))return false;
            }
        }
    }
    const double Limit=BlastRadius(Throw.Kind)+155.;
    return BlastAreaSafe(OwnerUnit.Team,Throw.End,Limit,Throw.Arrival()) &&
        (!Throw.RocketAim.IsSet() || BlastAreaSafe(OwnerUnit.Team,Throw.ReservedArea(),Limit,Throw.Arrival())) &&
        (Impact==Throw.End || BlastAreaSafe(OwnerUnit.Team,Impact,Limit,Throw.Arrival()));
}

// Autonomous support is based on a contact report and may use terrain
// around it. A player designation must never pass through this ground snap.
bool ACombatBattleSimulation::PlanAutomaticThrow(const FCombatFighter& F,FCombatThrow& Choice,
    FVector Point,float Range) const
{
    const auto Kind=Choice.Kind;
    const bool Launcher=Choice.IsRocket();
    const int32 Beneficiary=Choice.Beneficiary;
    const FVector Report=Point;
    const FVector Eye=F.Foot+FVector(0.,0.,147.);
    bool Clear=false;
    if(Launcher)
    {
        const float Cloud=Obscuration(F.Foot+FVector(0,0,143),Point+FVector(0,0,100));
        const auto& Q=State.Squads[F.Squad];
        const float Stamp=Choice.VehicleTarget>=0?Q.VehicleContacts[Choice.VehicleTarget].Stamp:
            Q.Contacts[State.Units[Beneficiary].Number].Stamp;
        const float Age=FMath::Max(0.f,State.Time-Stamp);
        // Keep a finite, reproducible aiming error even in full visibility.
        // Rechecking an obstructed target in the same planning window cannot
        // roll a new scatter point until something changes.
        FRandomStream Spread(int32(HashCombineFast(HashCombineFast(State.Seed,F.Id*113+Beneficiary),
            HashCombineFast(F.Kit.Rounds,FMath::FloorToInt(State.Time*.83f)))));
        Choice.RocketAim=Report;
        Choice.bAimThroughSmoke=Cloud>.35f;
#if WITH_EDITOR
        // The fixed-camera material tests need the same patch of road in
        // every take. A live round, including PIE, still uses full scatter.
        if(ProjectileView==INDEX_NONE)
#endif
        {
            Point+=FCombatThrow::RocketScatter(Spread,Range,F.Suppression,Age,Cloud);
        }
        if(bTrace && Choice.bAimThroughSmoke)UE_LOG(LogCombat,Display,TEXT("rpg_memory %.3f %d %.3f %.3f %.2f"),
            State.Time,F.Id,Age,Cloud,FVector::Dist2D(Point,Report)*.01);
    }
    const FVector Forward=(Point-F.Foot).GetSafeNormal2D();
    const FVector Origin=Launcher?Eye+Forward*91.:F.Foot+Forward*27.+FVector(0,0,171.);
    const FVector Target=RoutesRef().Ground(Point);
    if(Launcher)
    {
        // Fail before the larger set of trial sweeps for an occupied sector.
        const FVector Straight=Eye+(Report-F.Foot).GetSafeNormal2D()*91.;
        if(!FriendlyClear(F,Straight,Report+FVector(0.,0.,90.)))return false;
        const double ActualRange=FVector::Dist2D(F.Foot,Target);
        if(ActualRange<FCombatRocketTask::MinRange || ActualRange>FCombatRocketTask::MaxRange)return false;
    }
    Choice.End=Target+FVector(0,0,Choice.GroundOffset());
    if(FMath::Abs(Target.Z-F.Foot.Z)>240.f)return false;
    // The planner tests several release velocities against the same
    // collision model as the moving body. A rocket cannot arc over a wall.
    const float TossSeconds=.58f+Range*.00042f;
    if(Launcher)
    {
        // Prefer a nearby physical intercept. On a crest, a higher lane may
        // reach the responder or cover behind them. Never fabricate a hit.
        double Best=MAX_dbl;
        const FVector Side(-Forward.Y,Forward.X,0.);
        const FVector Initial=Target;
        // A cluster centre or remembered position can be behind a thin
        // obstruction. Try a few nearby exposed surfaces within the same
        // sector, always rechecking ally exclusion and the physical sweep.
        for(double Shift:{0.,165.,-165.,325.,-325.})
        {
            if(Best<200.)break;
            FVector Aim=Initial;
            if(Shift!=0.)
            {
                Aim=RoutesRef().Ground(Initial+Side*Shift);
                const double Actual=FVector::Dist2D(Aim,F.Foot);
                if(Actual<FCombatRocketTask::MinRange || Actual>FCombatRocketTask::MaxRange || FMath::Abs(Aim.Z-F.Foot.Z)>240.)continue;
            }
            const FVector Muzzle=Eye+(Aim-F.Foot).GetSafeNormal2D()*91.;
            for(float Height:{float(Choice.Radius())-.12f,18.f,44.f,90.f})
            {
                auto Trial=Choice;
                Trial.AimHeight=Height;
                Trial.End=Aim+FVector(0.,0.,Height);
                Trial.Launch(Muzzle,0.f,GetWorld()->GetGravityZ());
                auto Forecast=Trial;
                if(!IntegrateProjectile(Forecast,Trial.Fuse,true))continue;
                const double Miss=FVector::Dist2D(Forecast.Position,Aim);
                if(Miss>BlastRadius(Kind)*1.5)continue;
                const double Cost=FMath::Abs(Shift)*.65+Miss;
                if(Cost>=Best || !AlliesSafe(Trial) || !ClearArc(Trial))continue;
                Best=Cost;
                Choice=Trial;
                Clear=true;
                if(Cost<95.)break;
            }
        }
    }
    else for(float Factor:{1.f,1.2f,.82f,.68f})
    {
        Choice.Launch(Origin,TossSeconds*Factor,GetWorld()->GetGravityZ());
        if(AlliesSafe(Choice) && ClearArc(Choice)){Clear=true;break;}
    }
    if(!Clear)
    {
#if WITH_EDITOR
        if(bTrace && FParse::Param(FCommandLine::Get(),TEXT("CombatSupportTest")))
            UE_LOG(LogCombat,Display,TEXT("support_reject %d %s %.1f %.1f %.2f %.2f ally=%d arc=%d"),
                F.Id,PayloadName(Kind),Point.X*.01,Point.Y*.01,Origin.Z*.01,Choice.End.Z*.01,
                AlliesSafe(Choice),ClearArc(Choice));
#endif
        return false;
    }
    return true;
}

bool ACombatBattleSimulation::PrepareThrow(FCombatFighter& F,EPayload Kind,FVector Point,
    ERequest Request,int32 Beneficiary)
{
    const bool Launcher=Kind==EPayload::RPG;
    const float Range=float(FVector::Dist2D(F.Foot,Point));
    const bool Crossing=Request==ERequest::Crossing && Kind==EPayload::Smoke;
    if(F.Crossing.bRunning || RoutesRef().Road(F.Foot) || (F.Crossing.bWaiting && !Crossing))return false;
    if(Kind!=EPayload::Smoke && !F.Position.Protects(RoutesRef(),F.Foot,Point))return false;
    if(F.Kit.Remaining(Kind)<=0 || Range>(Launcher?FCombatRocketTask::MaxRange:Kind==EPayload::Smoke?4200.f:3350.f) ||
       Range<(Launcher?FCombatRocketTask::MinRange:Crossing?85.f:Kind==EPayload::Smoke?900.f:735.f))return false;
    FCombatThrow Choice;
    Choice.Kind=Kind;
    // Keep the shell on a straight collision ray. Prefer a surface impact
    // in the reported area, with a higher line when intervening ground blocks it.
    if(Launcher)Choice.AimHeight=float(Choice.Radius())-.12f;
    Choice.Owner=F.Id;
    Choice.bFromPeek=F.Action==ECombatAction::Aim && Kind!=EPayload::Smoke;
    if(Request==ERequest::Vehicle)
    {
        if(!State.Squads[F.Squad].VehicleContacts.IsValidIndex(Beneficiary))return false;
        Choice.VehicleTarget=Beneficiary;
    }
    else Choice.Beneficiary=Beneficiary;
    Choice.Purpose=Request;
    // Preserve the preparation time when the projectile records its actual release.
    Choice.StoryStamp=State.Time;
    Choice.Release=State.Time+FCombatThrow::WindupFor(Kind);
    // All targets are snapshots. An in-flight projectile never follows an actor.
    if(Choice.IsPlayerStrike())
    {
        Choice.RocketAim=Point;
        Choice.bWallStrike=F.Strike.OnWall();
        Choice.bAimThroughSmoke=Obscuration(F.Foot+FVector(0.,0.,147.),Choice.DesignatedSight())>.35f;
        if(!PlanDesignatedRocket(F,Choice))
        {
            // A nominally clear aim point can have no safe first contact
            // on the frozen dispersion circle. Keep the task, not the post.
            F.Strike.Lane=ERocketCheck::Blocked;
            return false;
        }
    }
    else if(Crossing)
    {
        // Correct for the resting position after real bounces and the fuse.
        // Both the planned arc and the animated release must stay off-route.
        FVector Target=Point;
        for(int Pass=0;Pass<3;++Pass)
        {
            if(!PlanAutomaticThrow(F,Choice,Target,float(FVector::Dist2D(F.Foot,Target))))return false;
            const FVector Error=Point-PreviewLanding(Choice);
            if(Error.Size2D()<65.)break;
            if(Pass==2 && Error.Size2D()>225.)return false;
            Target+=Error*.87;
        }
        if(!State.Units.IsValidIndex(Beneficiary) ||
           !ValidScreenLanding(State.Units[Beneficiary],PreviewLanding(Choice)))return false;
    }
    else if(!PlanAutomaticThrow(F,Choice,Point,Range))return false;
    if(bTrace && Launcher)UE_LOG(LogCombat,Display,TEXT("rpg_plan %.3f %d %s %.1f %.4f %.4f %d"),
        State.Time,F.Id,Choice.bFromPeek?TEXT("peek"):F.AtCover()?TEXT("cover"):TEXT("pause"),Range*.01f,
        Point.X*.01,Point.Y*.01,Choice.bAimThroughSmoke);
    if(Choice.bFromPeek)F.ExposeUntil=FMath::Max(F.ExposeUntil,Choice.Release+.18f);
    F.Pending=Choice;
    Witnesses.Payload(ECombatWitnessKind::Prepare,State.Time,Choice);
    F.AimPoint=Choice.End;
    F.ActionEnd=Choice.Release+.42f;
    if(!Crossing && (!Choice.IsPlayerStrike() || F.Position.Valid()))F.Path.Reset();
    F.Burst=0;
    SetAction(F,Launcher?ECombatAction::Launch:Kind==EPayload::Smoke?
        ECombatAction::ThrowSmoke:ECombatAction::ThrowFrag);
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("prepare %.3f %d %s %s %d %.2f %.2f"),
        State.Time,F.Id,PayloadName(Kind),RequestName(Request),Beneficiary,Choice.End.X*.01,Choice.End.Y*.01);
    return true;
}

void ACombatBattleSimulation::PlanSupport(int32 SquadId)
{
    auto& Q=State.Squads[SquadId];
    const int32 Side=Q.Team;
    // Command already runs at 5 Hz. Evaluate every decision, including
    // single-tick opportunities while an existing peek is lined up.
    if(State.Time<1.17f)return;
    int32 Reservations=0;
    bool SmokeReserved=false;
    TArray<int32,TInlineAllocator<FCombatRoster::SquadSize>> Available,Requested;
    for(const auto& F:State.Units)
    {
        if(F.Squad!=SquadId || !F.Active() || F.Mind.EvadeUntil>State.Time || F.Body.Prone>.15f)continue;
        if(F.Throwing())
        {
            ++Reservations;
            SmokeReserved|=F.Pending.Owner!=INDEX_NONE && F.Pending.Kind==EPayload::Smoke;
            continue;
        }
        if(F.Crossing.Busy() || RoutesRef().Road(F.Foot))continue;
        if(F.Strike.Active())Requested.Add(F.Id);
        if(F.Id==Q.Helper || F.Health<(F.Kit.Rounds>0?22:32) || F.Suppression>52 || F.Stamina<19 ||
           F.bDressing || State.Time<F.NextThrow || State.Time<F.StopUntil || State.Time<F.TuckUntil ||
           !F.Position.bReady || F.Pressure.Pinned(State.Time))continue;
        const bool Hidden=F.AtCover() && (F.Action==ECombatAction::Hide ||
            ((F.Kit.Rounds>0 || F.Kit.Frags>0) && (F.Action==ECombatAction::Hold || F.Action==ECombatAction::Look)));
        const bool ReadyToThrow=F.Action==ECombatAction::Aim && (F.Kit.Rounds>0 || F.Kit.Frags>0) && !F.Moving() &&
            F.Position.Valid() && FVector::Dist2D(F.Foot,F.Position.Fire)<=10. &&
            State.Time<F.ExposeUntil;
        if(!Hidden && !ReadyToThrow)continue;
        Available.Add(F.Id);
    }
    if(Reservations>=2)return;
    for(int32 Id:Requested)
        if(TryPlayerStrike(State.Units[Id]))return;
    if(State.Time<3.f || Available.IsEmpty())return;
    const FSupportReview Review{*this,RoutesRef(),Q,Side};
    const int32 Reserve=Review.SmokeReserve();
    if(State.Time>=Q.NextSmoke && Reserve>0 && !SmokeReserved)
    {
        struct FCandidate {int32 Unit;FScreenNeed Need;};
        TArray<FCandidate,TInlineAllocator<FCombatRoster::SquadSize>> Requests;
        for(const auto& U:State.Units)
        {
            const auto Need=Review.Screen(U,Reserve,FCombatThrow::WindupFor(EPayload::Smoke));
            if(Need.Priority>0)Requests.Add({U.Id,Need});
        }
        Requests.Sort([](const FCandidate& A,const FCandidate& B){return A.Need.Priority>B.Need.Priority;});
        for(const auto& Request:Requests)
        {
            const auto& U=State.Units[Request.Unit];
            const auto& Need=Request.Need;
            const FVector Axis=(Need.Danger-U.Foot).GetSafeNormal2D();
            const FVector Lateral(-Axis.Y,Axis.X,0.);
            const double Distance=FVector::Dist2D(Need.Danger,U.Foot);
            const double Lead=Need.Purpose==ERequest::Advance?U.Move.GetSafeNormal2D().Dot(Axis)*240.:0.;
            const double Ahead=FMath::Clamp(FMath::Clamp(Distance*.46,1050.,2700.)+Lead,900.,Distance*.9);
            const FVector Desired=U.Foot+Axis*Ahead;
            Available.Sort([&](int32 A,int32 B)
            {
                auto Cost=[&](int32 Id)
                {
                    const auto& Ally=State.Units[Id];
                    return FVector::Dist2D(Desired,Ally.Foot)-Ally.Kit.Smokes*210.+
                           (Ally.Group==U.Group?235.:0.)+(Ally.bOverwatch?480.:0.)+
                           (Ally.Kit.Rounds>0?520.:0.);
                };
                return Cost(A)<Cost(B);
            });
            for(int32 Id:Available)
            {
                auto& Thrower=State.Units[Id];
                if(Id==U.Id || Thrower.Health<32 || Thrower.Kit.Smokes<=0 || Thrower.Action!=ECombatAction::Hide)continue;
                // Candidates are world points in the thrower's reach in any direction.
                // A shorter screen can work when the ideal one is over a roof or out of range.
                for(double Depth:{Ahead,Ahead*.75,Ahead*.5})for(double Shift:{0.,-300.,300.})
                {
                    const FVector P=U.Foot+Axis*Depth+Lateral*Shift;
                    const double Range=FVector::Dist2D(Thrower.Foot,P);
                    if(Range<900. || Range>4200. || Depth<900.)continue;
                    const FVector Ground=RoutesRef().Ground(P);
                    if(!Review.Covers(U,Need.Danger,Ground+FVector(0,0,10)))continue;
                    if(PrepareThrow(Thrower,EPayload::Smoke,Ground,Need.Purpose,U.Id))return;
                }
            }
        }
    }
    if(State.Time<Q.NextAttack)return;
    if(State.Time>=Q.NextVehicleAttack)
    {
        for(int Id:Available)
        {
            auto& F=State.Units[Id];
            if(!F.Kit.IsHeavy() || F.Kit.Rounds<2 || F.Strike.Active() || F.Pressure.Pinned(State.Time))continue;
            for(int J=0;J<Q.VehicleContacts.Num();++J)
            {
                const auto& C=Q.VehicleContacts[J];
                if(!C.bVisual || State.Time-C.Stamp>1.2f || Review.AlreadyCovered(F,EPayload::RPG,C.Last) ||
                   (F.Order.Attacking() && !InAttackArea(F.Order,C.Last)) ||
                   !RoutesRef().Sees(F.Foot+FVector(0,0,143),C.Last+FVector(0,0,79)))continue;
                if(PrepareThrow(F,EPayload::RPG,C.Last,ERequest::Vehicle,J))
                {
                    Q.NextVehicleAttack=State.Time+6.f;
                    return;
                }
            }
        }
    }
    struct FOption {int32 Unit,Enemy;EPayload Kind;FVector Point;double Score;bool bCoveredFrag;};
    TArray<FOption,TInlineAllocator<FCombatRoster::SquadSize*FCombatRoster::SquadSize*2>> Options;
    for(int32 Id:Available)
    {
        const auto& F=State.Units[Id];
        for(const auto& C:Q.Contacts)
        {
            if(!Review.Sighting(C.Enemy,18.f))continue;
            const double D=FVector::Dist2D(F.Foot,C.Last);
            for(EPayload Kind:{EPayload::Frag,EPayload::RPG})
            {
                if(F.Strike.Active())continue;
                const int32 Remaining=F.Kit.Remaining(Kind);
                if((Kind!=EPayload::RPG && F.Health<32) || !Review.AttackSighting(F,Kind,C.Enemy))continue;
                if(D<(Kind==EPayload::RPG?FCombatRocketTask::MinRange:820.) ||
                   D>(Kind==EPayload::RPG?FCombatRocketTask::MaxRange:3350.) || Remaining<=0)continue;
                if(F.Action==ECombatAction::Aim &&
                   F.Position.Watch.Enemy!=C.Enemy && F.Target!=C.Enemy)continue;
                FVector Sum=C.Last;
                int32 Count=1;
                for(const auto& Other:Q.Contacts)
                {
                    if(Other.Enemy==C.Enemy || !Review.AttackSighting(F,Kind,Other.Enemy) ||
                       FVector::Dist(Other.Last,C.Last)>BlastRadius(Kind)*1.25 ||
                       !RoutesRef().Sees(C.Last+FVector(0,0,65),Other.Last+FVector(0,0,65)))continue;
                    Sum+=Other.Last;
                    ++Count;
                }
                const FVector Point=RoutesRef().Ground(Sum/Count);
                const auto Need=Review.Attack(F,Kind,C.Enemy,Point,FCombatThrow::WindupFor(Kind),InAttackArea(F.Order,Point));
                if(!Need.WorthSpending(Remaining))continue;
                if(Need.Opportunistic())
                {
                    // One decision per soldier, contact and opportunity. A
                    // squad tick or a release recheck cannot re-roll it.
                    const uint32 Key=HashCombineFast(HashCombineFast(State.Seed,F.Id),
                        HashCombineFast(C.Enemy,FMath::FloorToInt(State.Time/1.6f)));
                    if(FRandomStream(int32(Key)).FRand()>=State.Rules.Decisions.CoveredFragChance)continue;
                }
                const double Value=Need.Targets*118.+(Need.bPressured?96.:0.)+
                    (Kind==EPayload::RPG?92.:0.)+(Need.bFiringPosition?36.:0.)+
                    (InAttackArea(F.Order,Point)?70.:0.)-D*.0018-(State.Time-C.Stamp)*28.-F.Suppression*.42;
                Options.Add({Id,C.Enemy,Kind,Point,Value,Need.Opportunistic()});
            }
        }
    }
    Options.Sort([](const FOption& A,const FOption& B){return A.Score>B.Score;});
    for(const auto& Option:Options)
    {
        auto& F=State.Units[Option.Unit];
        FVector Point=Option.Point;
        if(Option.Kind==EPayload::Frag)
        {
            const float Error=FCombatThrow::FragErrorCm(F.Suppression);
            const FVector Offset(State.Rng().FRandRange(-Error,Error),State.Rng().FRandRange(-Error,Error),0.);
            Point=RoutesRef().Ground(Point+Offset);
        }
        const auto Need=Review.Attack(F,Option.Kind,Option.Enemy,Point,FCombatThrow::WindupFor(Option.Kind),InAttackArea(F.Order,Point));
        if(!Need.WorthSpending(F.Kit.Remaining(Option.Kind)) || (Need.Opportunistic() && !Option.bCoveredFrag))continue;
        if(PrepareThrow(F,Option.Kind,Point,ERequest::Attack,Option.Enemy))
        {
            F.Pending.bCoveredFrag=Option.bCoveredFrag;
            return;
        }
    }
}

void ACombatBattleSimulation::CancelThrow(FCombatFighter& F,const TCHAR* Reason)
{
    Witnesses.Payload(ECombatWitnessKind::Cancel,State.Time,F.Pending);
    if(bTrace && F.Pending.Owner!=INDEX_NONE)
        UE_LOG(LogCombat,Display,TEXT("cancel_throw %.3f %d %s %s %d"),
            State.Time,F.Id,Reason,PayloadName(F.Pending.Kind),F.Kit.Remaining(F.Pending.Kind));
    F.Pending={};
}

void ACombatBattleSimulation::AbortPreparation(FCombatFighter& F,const TCHAR* Reason)
{
    const bool Retract=F.Pending.bFromPeek;
    CancelThrow(F,Reason);
    F.NextThrow=State.Time+1.f;
    if(Retract)PullBack(F);
    else SetAction(F,F.AtCover()?ECombatAction::Hide:ECombatAction::Look);
}

void ACombatBattleSimulation::TickOrdnance()
{
    State.Smoke.RemoveAll([this](const FCombatSmoke& C){return State.Time-C.Born>=C.Lifetime;});
    State.Blasts.RemoveAll([this](const FCombatBlast& B){return State.Time-B.Born>=FCombatBlast::MaximumLifetime;});
    for(auto& F:State.Units)
    {
        if(!F.Throwing())continue;
        auto& Pending=F.Pending;
        const bool Strike=Pending.IsPlayerStrike();
        if(Strike && Pending.Owner!=INDEX_NONE && (!F.Strike.Active() || !RocketPositionSafe(F)))
        {
            AbortPreparation(F,TEXT("strike_interrupted"));
            continue;
        }
        if(Pending.Owner!=INDEX_NONE && State.Time>=Pending.Release)
        {
            auto& Q=State.Squads[F.Squad];
            const bool Screen=Pending.Kind==EPayload::Smoke;
            const bool Crossing=Screen && Pending.Purpose==ERequest::Crossing;
            const FSupportReview Review{*this,RoutesRef(),Q,F.Team};
            FScreenNeed ScreenNeed;
            FAttackNeed AttackNeed;
            bool Needed=false;
            if(Strike)
            {
                if(RefreshStrikeLane(F)==ERocketCheck::WallGone)continue;
                Needed=F.Strike.Target==Pending.RocketAim && F.Strike.Lane==ERocketCheck::Clear;
                AttackNeed.bSmokeSuppression=Pending.bAimThroughSmoke;
            }
            else if(Pending.VehicleTarget>=0)
            {
                const auto& C=Q.VehicleContacts[Pending.VehicleTarget];
                Needed=C.bVisual && State.Time-C.Stamp<2.4f && FVector::Dist2D(C.Last,Pending.ReservedArea())<540.;
                AttackNeed.Targets=Needed?1:0;
            }
            else if(Crossing)
            {
                const auto& Subject=State.Units[Pending.Beneficiary];
                FVector Gap;
                Needed=Subject.Active() && Subject.Crossing.bWaiting &&
                    !CrossingProtected(Subject,Gap) && ValidScreenLanding(Subject,PreviewLanding(Pending));
            }
            else if(Screen)
            {
                const auto& Subject=State.Units[Pending.Beneficiary];
                ScreenNeed=Review.Screen(Subject,Review.SmokeReserve(),0.f);
                Needed=ScreenNeed.Priority>0 && ScreenNeed.Purpose==Pending.Purpose &&
                    Review.Covers(Subject,ScreenNeed.Danger,Pending.End);
            }
            else
            {
                // Recheck whether the reported area still warrants a shot.
                // AlliesSafe and ClearArc independently validate the dispersed ray.
                const FVector Point=Pending.RocketAim.IsSet()?Pending.ReservedArea():
                    Pending.End-FVector(0,0,Pending.GroundOffset());
                AttackNeed=Review.Attack(F,Pending.Kind,Pending.Beneficiary,Point,0.f,InAttackArea(F.Order,Point));
                Needed=AttackNeed.WorthSpending(F.Kit.Remaining(Pending.Kind));
            }
            // For a live throw, use the animated grip on the release frame.
            // Offscreen simulations use the same planned release pose.
            if(!State.bFastForward && Figures.IsValidIndex(F.Id))
            {
                const FVector Grip=Figures[F.Id]->ReleasePoint(Pending.Kind);
                if(!Grip.ContainsNaN() && FVector::Dist(Grip,Pending.Start)<160.)
                    Pending.Launch(Grip,Pending.Flight,GetWorld()->GetGravityZ());
            }
            const TCHAR* CancelReason=nullptr;
            if(!F.Active())CancelReason=TEXT("owner_inactive");
            else if(!Needed)CancelReason=TEXT("need_gone");
            else if(F.Suppression>70 || F.bDressing || F.Health<(Pending.IsRocket()?22:32))CancelReason=TEXT("suppressed");
            else if(Pending.bFromPeek && (!F.Position.Valid() || FVector::Dist2D(F.Foot,F.Position.Fire)>10. ||
                State.Time>F.ExposeUntil || F.Pressure.Pinned(State.Time)))CancelReason=TEXT("peek_lost");
            else if(F.Crossing.bRunning || RoutesRef().Road(F.Foot))CancelReason=TEXT("road");
            else if(Crossing && !ValidScreenLanding(State.Units[Pending.Beneficiary],PreviewLanding(Pending)))
                CancelReason=TEXT("screen_miss");
            else if(!Screen && !F.Position.Protects(RoutesRef(),F.Foot,Pending.ReservedArea()))
                CancelReason=TEXT("cover_lost");
            else if(!Crossing && !Strike && !Pending.bFromPeek && !F.AtCover())CancelReason=TEXT("cover_lost");
            else if(F.Kit.Remaining(Pending.Kind)<=0)CancelReason=TEXT("empty");
            else if(!AlliesSafe(Pending))CancelReason=TEXT("ally_in_blast");
            else if(!ClearArc(Pending))CancelReason=TEXT("arc_blocked");
            if(CancelReason || !F.Kit.Spend(Pending.Kind))
            {
                AbortPreparation(F,CancelReason?CancelReason:TEXT("inventory_changed"));
                continue;
            }
            Pending.Release=State.Time;
            ReleaseProjectile(Pending);
            if(Strike)
            {
                F.Strike.Target.Reset();
                F.Strike.LastLaunch=State.Time;
            }
            if(Crossing)
            {
                Q.NextSmoke=FMath::Max(Q.NextSmoke,State.Time+5.f);
            }
            else if(Screen)
            {
                Q.NextSmoke=State.Time+11.f;
                Q.ScreenGroup=State.Units[Pending.Beneficiary].Group;
                Q.ScreenFrom=Pending.Arrival()+1.f;
                Q.ScreenUntil=Q.ScreenFrom+7.f;
                if(bTrace)
                {
                    const auto& Protected=State.Units[Pending.Beneficiary];
                    const FVector Danger=ScreenNeed.Danger;
                    const FVector Axis=(Danger-Protected.Foot).GetSafeNormal2D();
                    const double Lead=(Pending.End-Protected.Foot).Dot(Axis);
                    UE_LOG(LogCombat,Display,TEXT("screen %.3f %d %d %.2f %.2f %.2f %.2f %.2f %.2f %.1f %.1f"),
                        State.Time,F.Id,Protected.Id,Pending.End.X*.01,Pending.End.Y*.01,
                        Protected.Foot.X*.01,Protected.Foot.Y*.01,Danger.X*.01,Danger.Y*.01,
                        FVector::Dist2D(F.Foot,Pending.End)*.01,Lead*.01);
                }
            }
            else Q.NextAttack=State.Time+(Pending.IsRocket()?.55f:.95f);
            F.NextThrow=State.Time+(Pending.IsRocket()?(AttackNeed.bSmokeSuppression?2.55f:2.15f):Screen?6.f:2.65f);
            F.Stamina=FMath::Max(0.f,F.Stamina-3.f);
            const TCHAR* Reason=Strike?TEXT("designation"):Pending.VehicleTarget>=0?TEXT("vehicle"):Crossing?TEXT("crossing"):Screen?(ScreenNeed.bCritical?TEXT("danger"):TEXT("incoming")):
                AttackNeed.Reason();
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("release %.3f %d %s %s %d %d %.2f %.2f %.2f %s %d"),
                State.Time,F.Id,PayloadName(Pending.Kind),RequestName(Pending.Purpose),Pending.Beneficiary,
                F.Kit.Remaining(Pending.Kind),Pending.End.X*.01,Pending.End.Y*.01,Pending.Arrival()-Pending.Release,Reason,AttackNeed.Targets);
            Pending.Owner=INDEX_NONE;
        }
        if(State.Time>=F.ActionEnd)
        {
            const bool Retract=Pending.bFromPeek;
            F.Pending={};
            if(Retract){PullBack(F);continue;}
            F.TuckUntil=State.Time+.34f;
            F.NextShot=FMath::Max(F.NextShot,State.Time+.44f);
            SetAction(F,F.AtCover()?ECombatAction::Hide:ECombatAction::Look);
        }
    }
}

void ACombatBattleSimulation::ApplyWound(FCombatFighter& F,float Damage,FVector Source,int32 Attacker)
{
    FCombatWeaponSystem{State,RoutesRef(),*this,Witnesses,bTrace}.ApplyWound(F,Damage,Source,Attacker);
}

void FCombatWeaponSystem::ApplyWound(FCombatFighter& F,float Damage,FVector Source,int32 Attacker)
{
    F.Health=FMath::Max(0.f,F.Health-Damage);
    F.bDressing=true;
    F.LastHit=State.Time;
    if(F.Health>0.f)return;
    DownFighter(F,Source);
    for(auto& Ally:State.Units)
        if(Ally.Team==F.Team && Ally.Active() && FVector::Dist2D(Ally.Foot,F.Foot)<2700.)
            Ally.Organisation=FMath::Max(0.f,Ally.Organisation-10);
    UE_LOG(LogCombat,Display,TEXT("t=%.1f down %d by %d at %.0fm"),State.Time,F.Id,Attacker,
        FVector::Dist2D(Source,F.Foot)*.01);
}

void ACombatBattleSimulation::Detonate(const FCombatThrow& Throw)
{
    Witnesses.Impacted(Throw);
    if(Throw.Kind==EPayload::Smoke)
    {
        State.Smoke.Add({Throw.Position,State.Time});
        State.Smoke.Last().Owner=Throw.Owner;
        State.Smoke.Last().StoryStamp=Throw.StoryStamp;
        if(bTrace && (Throw.Purpose==ERequest::Crossing || Throw.IsDepotScreen()) &&
            State.Units.IsValidIndex(Throw.Beneficiary))
        {
            const auto& F=State.Units[Throw.Beneficiary];
            const auto& C=Throw.ScreenTrace?*Throw.ScreenTrace:F.Crossing;
            const auto* Ray=C.Rays.FindByPredicate([&](const auto& R){return C.ScreensLine(Throw.Position,R);});
            const FVector Lane=Ray?Ray->Point:F.Foot;
            const FVector Source=Ray?Ray->Source:F.Foot;
            UE_LOG(LogCombat,Display,TEXT("screen_impact %.3f %d owner=%d waiting=%d clear_m=%.3f between=%d cloud=%.2f,%.2f lane=%.2f,%.2f enemy=%.2f,%.2f"),
                State.Time,F.Id,Throw.Owner,F.Crossing.bWaiting,C.Clearance(Throw.Position)*.01,Ray!=nullptr,
                Throw.Position.X*.01,Throw.Position.Y*.01,Lane.X*.01,Lane.Y*.01,Source.X*.01,Source.Y*.01);
        }
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("cloud %.3f %d %.2f %.2f"),State.Time,Throw.Owner,Throw.Position.X*.01,Throw.Position.Y*.01);
        return;
    }
    State.Blasts.Add({Throw.Position,State.Time,Throw.Kind,Throw.ImpactNormal});
    State.Blasts.Last().Owner=Throw.Owner;
    State.Blasts.Last().Release=Throw.Release;
    State.Blasts.Last().StoryStamp=Throw.StoryStamp;
    const int32 Side=State.Units[Throw.Owner].Team;
    const float Radius=BlastRadius(Throw.Kind);
    const FVector Center=Throw.Position+FVector(0,0,22);
    for(auto& V:State.Vehicles)if(V.Active())
    {
        const double Range=FVector::Dist2D(V.Foot,Center);
        if(Range<Radius && RoutesRef().Sees(Center,V.Centre()))
        {
            V.Health=FMath::Max(0.f,V.Health-float((Throw.IsRocket()?156.:56.)*(1.-Range/Radius)));
            V.HitAt=State.Time; V.NextOrder=0; V.Path.Reset();
            if(!V.Active()){V.Assigned=INDEX_NONE; V.Previous=V.Foot;}
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("vehicle_hit %.2f id=%d hp=%.1f"),State.Time,V.Id,V.Health);
        }
    }
    int32 Hits=0,Blocked=0;
    TArray<int32> Fallen;
    for(auto& E:State.Units)
    {
        if(!E.Active() || E.Team==Side)continue;
        const double Distance=FVector::Dist(Throw.Position,E.Foot);
        if(Distance>Radius*1.55)continue;
        if(!RoutesRef().Sees(Center,E.Foot+FVector(0,0,E.HeadHeight()*.62))){++Blocked;continue;}
        const float Stress=FMath::Clamp(float(1.-Distance/(1.55*Radius)),0.f,1.f);
        State.Tactics.Stamp(E.Team,Throw.Position,State.Time,2.5f);
        E.LastIncoming=State.Time;
        E.LastIncomingFrom=INDEX_NONE;
        E.IncomingRounds=0;
        E.bIncomingHit=false;
        E.Suppression=FMath::Min(100.f,E.Suppression+Stress*62.f);
        E.Organisation=FMath::Max(0.f,E.Organisation-Stress*25.f);
        if(Distance>=Radius)continue;
        const float Damage=FCombatBlastProfile::For(Throw.Kind).PeakDamage*float(1.-Distance/Radius)*
            (Distance>150. && !Throw.IsRocket()?1.f-.32f*E.Body.Prone:1.f);
        State.Blasts.Last().Affected.Add(E.Id);
        ApplyWound(E,Damage,Throw.Position,Throw.Owner);
        if(!E.Active())Fallen.Add(E.Id);
        ++Hits;
    }
    Witnesses.Payload(ECombatWitnessKind::Impact,State.Time,Throw,&State.Blasts.Last(),MoveTemp(Fallen));
    // Damage is evaluated on the pre-impact scene. From the next simulation
    // step onwards the new ground is authoritative, including in fast-forward.
    if(ImpactGround->Excavate(State.Blasts.Last(),State.Seed-1))
    {
        const auto& B=State.Blasts.Last();
        auto Reseat=[&](FVector& P)
        {
            if(FVector::DistSquared2D(P,B.Origin)>FMath::Square(B.CraterRadius*2.1f) ||
                FMath::Abs(P.Z-B.Origin.Z)>130.)return;
            P.Z=RoutesRef().Ground(P).Z;
        };
        for(int32 Index=0;Index<RoutesRef().Cover.Num();++Index)
        {
            auto& Foot=RoutesRef().Cover[Index].Foot;
            const double Previous=Foot.Z;
            Reseat(Foot);
            if(Foot.Z!=Previous)State.OriginalCoverHeights.FindOrAdd(Index,Previous);
        }
        for(auto& U:State.Units)
        {
            Reseat(U.Foot);
            Reseat(U.PreviousFoot);
            if(U.Position.Valid()){Reseat(U.Position.Hide);Reseat(U.Position.Fire);}
            for(auto& P:U.Path)Reseat(P);
        }
    }
    DamageSurroundings(State.Blasts.Last());
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("blast %.3f %d %s %.2f %.2f %d %d"),
        State.Time,Throw.Owner,PayloadName(Throw.Kind),Throw.Position.X*.01,Throw.Position.Y*.01,Hits,Blocked);
}

void ACombatBattleSimulation::ClearOrdnance()
{
    // Let the final impact dissipate after victory. Reset clears everything.
    if(!State.bFinished)
    {
        Witnesses.OrdnanceCleared();
        State.Smoke.Reset();
        State.Blasts.Reset();
        State.RocketWake.Reset();
    }
    State.Projectiles.Reset();
    for(auto& F:State.Units)
    {
        if(bTrace && F.Strike.Active())UE_LOG(LogCombat,Display,TEXT("strike_cancel %.3f %d"),State.Time,F.Id);
        F.Strike={};
        CancelThrow(F,State.bFinished?TEXT("end"):TEXT("reset"));
    }
}
