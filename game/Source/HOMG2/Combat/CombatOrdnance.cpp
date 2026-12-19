#include "Combat/CombatOrdnance.h"

#include "Combat/CombatBattle.h"
#include "Combat/CombatEffectsComponent.h"

namespace
{
using EPayload=ECombatPayload;
using ERequest=ECombatRequest;
const TCHAR* PayloadName(EPayload Kind)
{
    switch(Kind)
    {
        case EPayload::Smoke: return TEXT("smoke");
        case EPayload::Launcher: return TEXT("launcher");
        default: return TEXT("frag");
    }
}
const TCHAR* RequestName(ERequest Request)
{
    switch(Request)
    {
        case ERequest::Evacuate:return TEXT("rescue");
        case ERequest::Advance:return TEXT("advance");
        case ERequest::Withdraw:return TEXT("withdraw");
        default:return TEXT("attack");
    }
}
float BlastRadius(EPayload Kind){return Kind==EPayload::Launcher?510.f:455.f;}

// Both planning and release use the same criteria. IncomingFrom links a recent
// hit or near miss to a squad sighting. Never use the shooter's live position.
struct FAttackNeed
{
    int32 Targets=0;
    bool bPressured=false;
    bool WorthSpending(int32 Remaining) const
    {
        if(Remaining<=0 || Targets<=0)return false;
        return bPressured || Targets>=(Remaining==1?3:2);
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
        for(const auto& U:Battle.Units)
            if(U.Team==Side && U.Active())Count+=U.Kit.Smokes;
        return Count;
    }

    const FCombatContact* Sighting(int32 EnemyId,float MaxAge) const
    {
        if(!Battle.Units.IsValidIndex(EnemyId))return nullptr;
        const auto& Enemy=Battle.Units[EnemyId];
        if(Enemy.Team==Side || !Enemy.Active())return nullptr;
        const auto& C=Squad.Contacts[Enemy.Number];
        return C.Enemy==EnemyId && C.bVisual && Battle.Time-C.Stamp<=MaxAge ? &C : nullptr;
    }

    FAttackNeed Attack(const FCombatFighter& F,EPayload Kind,int32 EnemyId,FVector Point,float Windup) const
    {
        FAttackNeed Need;
        const double Radius=BlastRadius(Kind)*.84;
        const auto* Primary=Sighting(EnemyId,.95f);
        const FVector Center=Point+FVector(0,0,Kind==EPayload::Launcher?72.:32.);
        auto InReach=[&](const FCombatContact& C)
        {
            return FVector::Dist(Point,C.Last)<=Radius &&
                Map.Sees(Center,C.Last+FVector(0,0,65));
        };
        if(!Primary || !InReach(*Primary) ||
           Battle.Obscuration(F.Foot+FVector(0,0,143),Point+FVector(0,0,100))>.35f)return Need;
        for(const auto& C:Squad.Contacts)
        {
            if(!Sighting(C.Enemy,.95f) || !InReach(C))continue;
            ++Need.Targets;
            for(const auto& U:Battle.Units)
            {
                if(U.Team!=Side || !U.Active() || U.LastIncomingFrom!=C.Enemy)continue;
                const float Age=Battle.Time-U.LastIncoming;
                // One stray round or our own burst cannot trigger a counter-attack.
                if(Age+Windup<=2.f && (U.bIncomingHit || (U.IncomingRounds>=3 && U.Suppression>=25.f)))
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
        if(U.Team!=Side || U.bDead || Reserve<=0)return {};
        const bool Evac=Squad.Casualty==U.Id && !U.Active() && Squad.Evac.Dropped<0 &&
            Battle.Units.IsValidIndex(Squad.Helper) && Battle.Units[Squad.Helper].Active();
        const bool Withdraw=U.Action==ECombatAction::Retreat;
        const bool Advancing=!Squad.bWithdrawing && U.Group==Squad.MovingGroup &&
            (U.Action==ECombatAction::Bound || U.Action==ECombatAction::Move || U.Action==ECombatAction::Flank);
        const float Age=Battle.Time-U.LastIncoming;
        const bool Critical=Evac || (Age<1.55f && (U.Suppression>=34.f || U.bIncomingHit));
        if(!Evac && !U.bIncomingHit && U.IncomingRounds<2)return {};
        if(!Evac && (!U.Active() || !U.Moving() || (!Withdraw && !Advancing) ||
            Age+Windup>2.25f || (Reserve==1 && !Critical)))return {};
        const auto* Source=Sighting(U.LastIncomingFrom,2.f);
        // A fresh casualty gives a short-lived direction for the rescue.
        // A long-abandoned firing position does not justify another screen.
        if(!Source && !(Evac && Battle.Time-U.DownAt+Windup<4.f))return {};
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
        for(const auto& Cloud:Battle.Smoke)
            if(Battle.Time-Cloud.Born<15.f && FVector::Dist2D(End,Cloud.Origin)<1450.)return false;
        for(const auto& P:Battle.Projectiles)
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
    for(const FCombatSmoke& Cloud:Smoke)
        Transmission*=1.f-Cloud.Opacity(A,B,Time);
    return 1.f-Transmission;
}

bool ACombatBattleSimulation::VisibleLine(FVector A,FVector B) const
{
    return Obscuration(A,B)<FCombatSmoke::BlockThreshold && RoutesRef().Sees(A,B);
}

void ACombatBattleSimulation::StartBurst(FCombatFighter& F,ECombatAction Mode)
{
    const FVector From=F.Foot+FVector(0,0,145.);
    const FVector Aim=F.BurstTarget.Last+FVector(0,0,146.);
    if(Obscuration(From,Aim)>=FCombatSmoke::BlockThreshold)Mode=ECombatAction::BlindFire;
    F.BurstSize=F.Burst=Random.RandRange(F.Kit.MinBurst(),FMath::Min(F.Kit.MaxBurst(),F.Ammo));
    // Uncovered trigger pulls are reserved for a fleeting indoor contact.
    F.bDirectRoomFire=!F.Position.Valid() && Mode==ECombatAction::Shoot;
    F.NextShot=Time+FixedStep*((F.Id*7+F.Shots*3+F.Number)%17);
    SetAction(F,Mode);
}

bool ACombatBattleSimulation::ClearArc(const FCombatThrow& Throw) const
{
    // Geometry is static during an encounter. Both simulation and the visual use At().
    const int32 Steps=FMath::Clamp(FMath::CeilToInt(FVector::Distance(Throw.Start,Throw.End)/95.),12,160);
    FVector Last=Throw.Start;
    for(int32 I=1;I<=Steps;++I)
    {
        const FVector Next=Throw.At(float(I)/Steps);
        if(!RoutesRef().Sees(Last,Next))return false;
        Last=Next;
    }
    return true;
}

bool ACombatBattleSimulation::AlliesSafe(const FCombatThrow& Throw) const
{
    if(Throw.Kind==EPayload::Smoke)return true;
    const auto& OwnerUnit=Units[Throw.Owner];
    const double Limit=BlastRadius(Throw.Kind)+155.;
    const auto Near=[&](const FVector& P){return FVector::DistSquared2D(P,Throw.End)<Limit*Limit;};
    for(const auto& Ally:Units)
    {
        if(Ally.Team!=OwnerUnit.Team || Ally.bDead)continue;
        if(Near(Ally.Foot) || (Ally.Position.Valid()&&Near(Ally.Position.Hide)))return false;
        if(Ally.HasRoute() && (Near(Ally.Path[Ally.Step]) ||
            Near(Ally.Foot+Ally.Move*FMath::Clamp(Throw.Arrival()-Time,0.f,1.5f))))return false;
    }
    const auto& Evac=Squads[OwnerUnit.Team].Evac;
    return Evac.Slot<0 || (!Near(Evac.MedicSpot) && !Near(Evac.PatientSpot));
}

bool ACombatBattleSimulation::PrepareThrow(FCombatFighter& F,EPayload Kind,FVector Point,
    ERequest Request,int32 Beneficiary)
{
    const bool Launcher=Kind==EPayload::Launcher;
    const float Range=float(FVector::Dist2D(F.Foot,Point));
    if(F.Kit.Remaining(Kind)<=0 || Range>(Launcher?15200.f:Kind==EPayload::Smoke?4200.f:3350.f) ||
       Range<(Launcher?2450.f:Kind==EPayload::Smoke?900.f:735.f))return false;
    FCombatThrow Choice;
    Choice.Kind=Kind;
    Choice.Owner=F.Id;
    Choice.Beneficiary=Beneficiary;
    Choice.Purpose=Request;
    Choice.Release=Time+FCombatThrow::WindupFor(Kind);
    // All targets are snapshots. An in-flight projectile never follows an actor.
    Choice.Start=F.Foot+FVector(0,0,Launcher?146.:176.);
    Choice.HandOffset=FVector::ZeroVector;
    const FVector Target=RoutesRef().Ground(Point);
    Choice.End=Target+FVector(0,0,Launcher?50.:10.);
    if(FMath::Abs(Target.Z-F.Foot.Z)>240.f || !AlliesSafe(Choice))return false;
    const float Height=Launcher?Range*.070f:Range*.215f;
    bool Clear=false;
    // Reject blocked throws, including ceilings and lintels. A shorter arc
    // is useful under an awning, a higher one clears a low obstacle.
    for(float Factor:{1.f,1.48f,.52f,.23f})
    {
        Choice.Arch=FMath::Max(25.f,Height*Factor);
        Choice.Flight=Launcher?.45f+Range*.000112f:
            FMath::Clamp(FMath::Sqrt(Choice.Arch/121.f)+.13f,.65f,2.55f);
        if(AlliesSafe(Choice) && ClearArc(Choice)){Clear=true;break;}
    }
    // Never start a throw that cannot take effect before the encounter ends.
    if(!Clear || Choice.Arrival()+(Kind==EPayload::Smoke?1.65f:.04f)>=Duration)return false;
    F.Pending=Choice;
    F.AimPoint=Target;
    F.ActionEnd=Choice.Release+.42f;
    F.Path.Reset();
    F.Burst=0;
    SetAction(F,Launcher?ECombatAction::Launch:Kind==EPayload::Smoke?
        ECombatAction::ThrowSmoke:ECombatAction::ThrowFrag);
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("prepare %.3f %d %s %s %d %.2f %.2f"),
        Time,F.Id,PayloadName(Kind),RequestName(Request),Beneficiary,Target.X*.01,Target.Y*.01);
    return true;
}

void ACombatBattleSimulation::PlanSupport(int32 Side)
{
    auto& Q=Squads[Side];
    if(Time<Q.NextRequest || Time<5.f || CountActive(Side)<2)return;
    Q.NextRequest=Time+.40f;
    TArray<int32,TInlineAllocator<7>> Available;
    for(const auto& F:Units)
    {
        if(F.Team!=Side || !F.Active())continue;
        if(F.Throwing())return; // one reservation per squad until the weapon is stowed
        if(F.Id==Q.Helper || F.Health<32 || F.Suppression>52 || F.Stamina<19 ||
           F.bDressing || Time<F.NextThrow || Time<F.StopUntil || Time<F.TuckUntil ||
           !F.AtCover() || !F.Position.bReady || F.Action!=ECombatAction::Hide)continue;
        Available.Add(F.Id);
    }
    if(Available.IsEmpty())return;
    const FSupportReview Review{*this,RoutesRef(),Q,Side};
    const int32 Reserve=Review.SmokeReserve();
    if(Time>=Q.NextSmoke && Reserve>0)
    {
        struct FCandidate {int32 Unit;FScreenNeed Need;};
        TArray<FCandidate,TInlineAllocator<7>> Requests;
        for(const auto& U:Units)
        {
            const auto Need=Review.Screen(U,Reserve,FCombatThrow::WindupFor(EPayload::Smoke));
            if(Need.Priority>0)Requests.Add({U.Id,Need});
        }
        Requests.Sort([](const FCandidate& A,const FCandidate& B){return A.Need.Priority>B.Need.Priority;});
        for(const auto& Request:Requests)
        {
            const auto& U=Units[Request.Unit];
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
                    const auto& Ally=Units[Id];
                    return FVector::Dist2D(Desired,Ally.Foot)-Ally.Kit.Smokes*210.+
                           (Ally.Group==U.Group?235.:0.)+(Ally.bOverwatch?480.:0.);
                };
                return Cost(A)<Cost(B);
            });
            for(int32 Id:Available)
            {
                auto& Thrower=Units[Id];
                if(Id==U.Id || Thrower.Kit.Smokes<=0)continue;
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
    if(Time<Q.NextAttack)return;
    struct FOption {int32 Unit,Enemy;EPayload Kind;FVector Point;double Score;};
    TArray<FOption,TInlineAllocator<49>> Options;
    for(int32 Id:Available)
    {
        const auto& F=Units[Id];
        for(const auto& C:Q.Contacts)
        {
            if(!Review.Sighting(C.Enemy,.65f))continue;
            const double D=FVector::Dist2D(F.Foot,C.Last);
            const EPayload Kind=D>3190.?EPayload::Launcher:EPayload::Frag;
            const int32 Remaining=F.Kit.Remaining(Kind);
            if(D<820. || D>14900. || Remaining<=0)continue;
            FVector Sum=C.Last;
            int32 Count=1;
            for(const auto& Other:Q.Contacts)
            {
                if(Other.Enemy==C.Enemy || !Review.Sighting(Other.Enemy,.65f) ||
                   FVector::Dist(Other.Last,C.Last)>BlastRadius(Kind)*1.25 ||
                   !RoutesRef().Sees(C.Last+FVector(0,0,65),Other.Last+FVector(0,0,65)))continue;
                Sum+=Other.Last;
                ++Count;
            }
            const FVector Point=RoutesRef().Ground(Sum/Count);
            const auto Need=Review.Attack(F,Kind,C.Enemy,Point,FCombatThrow::WindupFor(Kind));
            if(!Need.WorthSpending(Remaining))continue;
            const double Value=Need.Targets*118.+(Need.bPressured?96.:0.)+
                (IsInside(F.Lane,Point)?18.:0.)-D*.0018-(Time-C.Stamp)*28.-F.Suppression*.42;
            Options.Add({Id,C.Enemy,Kind,Point,Value});
        }
    }
    Options.Sort([](const FOption& A,const FOption& B){return A.Score>B.Score;});
    for(const auto& Option:Options)
    {
        auto& F=Units[Option.Unit];
        const float Error=(Option.Kind==EPayload::Frag?75.f:125.f)+F.Suppression*1.4f;
        const FVector Offset(Random.FRandRange(-Error,Error),Random.FRandRange(-Error,Error),0.);
        const FVector Point=RoutesRef().Ground(Option.Point+Offset);
        if(!Review.Attack(F,Option.Kind,Option.Enemy,Point,FCombatThrow::WindupFor(Option.Kind))
            .WorthSpending(F.Kit.Remaining(Option.Kind)))continue;
        if(PrepareThrow(F,Option.Kind,Point,ERequest::Attack,Option.Enemy))return;
    }
}

void ACombatBattleSimulation::CancelThrow(FCombatFighter& F,const TCHAR* Reason)
{
    if(bTrace && F.Pending.Owner!=INDEX_NONE)
        UE_LOG(LogCombat,Display,TEXT("cancel_throw %.3f %d %s %s %d"),
            Time,F.Id,Reason,PayloadName(F.Pending.Kind),F.Kit.Remaining(F.Pending.Kind));
    F.Pending={};
}

void ACombatBattleSimulation::TickOrdnance()
{
    Smoke.RemoveAll([this](const FCombatSmoke& C){return Time-C.Born>=C.Lifetime;});
    Blasts.RemoveAll([this](const FCombatBlast& B){return Time-B.Born>=B.Lifetime;});
    for(int32 I=Projectiles.Num()-1;I>=0;--I)
    {
        if(Projectiles[I].Arrival()>Time)continue;
        const FCombatThrow Landed=Projectiles[I];
        Projectiles.RemoveAt(I,1,EAllowShrinking::No);
        Detonate(Landed);
    }
    for(auto& F:Units)
    {
        if(!F.Throwing())continue;
        auto& Pending=F.Pending;
        if(Pending.Owner!=INDEX_NONE && Time>=Pending.Release)
        {
            auto& Q=Squads[F.Team];
            const bool Screen=Pending.Kind==EPayload::Smoke;
            const FSupportReview Review{*this,RoutesRef(),Q,F.Team};
            const auto& Subject=Units[Pending.Beneficiary];
            FScreenNeed ScreenNeed;
            FAttackNeed AttackNeed;
            bool Needed=false;
            if(Screen)
            {
                ScreenNeed=Review.Screen(Subject,Review.SmokeReserve(),0.f);
                Needed=ScreenNeed.Priority>0 && ScreenNeed.Purpose==Pending.Purpose &&
                    Review.Covers(Subject,ScreenNeed.Danger,Pending.End);
            }
            else
            {
                const auto Point=Pending.End-FVector(0,0,Pending.Kind==EPayload::Launcher?50.:10.);
                AttackNeed=Review.Attack(F,Pending.Kind,Subject.Id,Point,0.f);
                Needed=AttackNeed.WorthSpending(F.Kit.Remaining(Pending.Kind));
            }
            const TCHAR* CancelReason=nullptr;
            if(!F.Active())CancelReason=TEXT("owner_inactive");
            else if(!Needed)CancelReason=TEXT("need_gone");
            else if(F.Suppression>70 || F.bDressing || F.Health<32)CancelReason=TEXT("suppressed");
            else if(!F.AtCover())CancelReason=TEXT("cover_lost");
            else if(F.Kit.Remaining(Pending.Kind)<=0)CancelReason=TEXT("empty");
            else if(!AlliesSafe(Pending))CancelReason=TEXT("ally_in_blast");
            else if(!ClearArc(Pending))CancelReason=TEXT("arc_blocked");
            if(CancelReason || !F.Kit.Spend(Pending.Kind))
            {
                CancelThrow(F,CancelReason?CancelReason:TEXT("inventory_changed"));
                F.NextThrow=Time+1.f;
                SetAction(F,ECombatAction::Hide);
                continue;
            }
            Pending.Release=Time;
            Pending.HandOffset=Figures[F.Id]->ReleasePoint(Pending.Kind)-Pending.Start;
            Projectiles.Add(Pending);
            if(!bFastForward)Effects->Report(Pending.Kind,Pending.Start+Pending.HandOffset,false);
            if(Screen)
            {
                Q.NextSmoke=Time+17.f;
                Q.ScreenGroup=Units[Pending.Beneficiary].Group;
                Q.ScreenFrom=Pending.Arrival()+1.f;
                Q.ScreenUntil=Q.ScreenFrom+7.f;
                if(bTrace)
                {
                    const auto& Protected=Units[Pending.Beneficiary];
                    const FVector Danger=ScreenNeed.Danger;
                    const FVector Axis=(Danger-Protected.Foot).GetSafeNormal2D();
                    const double Lead=(Pending.End-Protected.Foot).Dot(Axis);
                    UE_LOG(LogCombat,Display,TEXT("screen %.3f %d %d %.2f %.2f %.2f %.2f %.2f %.2f %.1f %.1f"),
                        Time,F.Id,Protected.Id,Pending.End.X*.01,Pending.End.Y*.01,
                        Protected.Foot.X*.01,Protected.Foot.Y*.01,Danger.X*.01,Danger.Y*.01,
                        FVector::Dist2D(Pending.Start,Pending.End)*.01,Lead*.01);
                }
            }
            else Q.NextAttack=Time+10.5f;
            F.NextThrow=Time+(Pending.Kind==EPayload::Launcher?14.f:9.f);
            F.Stamina=FMath::Max(0.f,F.Stamina-3.f);
            const TCHAR* Reason=Screen?(ScreenNeed.bCritical?TEXT("danger"):TEXT("incoming")):
                (AttackNeed.bPressured?TEXT("pressure"):TEXT("cluster"));
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("release %.3f %d %s %s %d %d %.2f %.2f %.2f %s %d"),
                Time,F.Id,PayloadName(Pending.Kind),RequestName(Pending.Purpose),Pending.Beneficiary,
                F.Kit.Remaining(Pending.Kind),Pending.End.X*.01,Pending.End.Y*.01,Pending.Flight,Reason,AttackNeed.Targets);
            Pending.Owner=INDEX_NONE;
        }
        if(Time>=F.ActionEnd)
        {
            F.Pending={};
            F.TuckUntil=Time+.34f;
            F.NextShot=FMath::Max(F.NextShot,Time+.44f);
            SetAction(F,ECombatAction::Hide);
        }
    }
}

void ACombatBattleSimulation::ApplyWound(FCombatFighter& F,float Damage,FVector Source,int32 Attacker)
{
    F.Health=FMath::Max(0.f,F.Health-Damage);
    F.bDressing=true;
    F.LastHit=Time;
    if(F.Health>0.f)return;
    DownFighter(F,Source);
    for(auto& Ally:Units)
        if(Ally.Team==F.Team && Ally.Active() && FVector::Dist2D(Ally.Foot,F.Foot)<2700.)
            Ally.Organisation=FMath::Max(0.f,Ally.Organisation-10);
    UE_LOG(LogCombat,Display,TEXT("t=%.1f down %d by %d at %.0fm"),Time,F.Id,Attacker,
        FVector::Dist2D(Units[Attacker].Foot,F.Foot)*.01);
}

void ACombatBattleSimulation::Detonate(const FCombatThrow& Throw)
{
    if(!bFastForward)Effects->Report(Throw.Kind,Throw.End,true);
    if(Throw.Kind==EPayload::Smoke)
    {
        Smoke.Add({Throw.End,Time});
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("cloud %.3f %d %.2f %.2f"),Time,Throw.Owner,Throw.End.X*.01,Throw.End.Y*.01);
        return;
    }
    Blasts.Add({Throw.End,Time,Throw.Kind});
    const int32 Side=Units[Throw.Owner].Team;
    const float Radius=BlastRadius(Throw.Kind);
    const FVector Center=Throw.End+FVector(0,0,22);
    int32 Hits=0,Blocked=0;
    for(auto& E:Units)
    {
        if(!E.Active() || E.Team==Side)continue;
        const double Distance=FVector::Dist(Throw.End,E.Foot);
        if(Distance>Radius*1.55)continue;
        if(!RoutesRef().Sees(Center,E.Foot+FVector(0,0,E.HeadHeight()*.62))){++Blocked;continue;}
        const float Stress=FMath::Clamp(float(1.-Distance/(1.55*Radius)),0.f,1.f);
        E.LastIncoming=Time;
        E.LastIncomingFrom=INDEX_NONE;
        E.IncomingRounds=0;
        E.bIncomingHit=false;
        E.Suppression=FMath::Min(100.f,E.Suppression+Stress*62.f);
        E.Organisation=FMath::Max(0.f,E.Organisation-Stress*25.f);
        if(Distance>=Radius)continue;
        const float Damage=(Throw.Kind==EPayload::Launcher?92.f:110.f)*float(1.-Distance/Radius);
        ApplyWound(E,Damage,Throw.End,Throw.Owner);
        ++Hits;
    }
    if(bTrace)UE_LOG(LogCombat,Display,TEXT("blast %.3f %d %s %.2f %.2f %d %d"),
        Time,Throw.Owner,PayloadName(Throw.Kind),Throw.End.X*.01,Throw.End.Y*.01,Hits,Blocked);
}

void ACombatBattleSimulation::ClearOrdnance()
{
    Effects->Reset();
    Smoke.Reset();
    Blasts.Reset();
    Projectiles.Reset();
    for(auto& F:Units)CancelThrow(F,bFinished?TEXT("end"):TEXT("reset"));
}
