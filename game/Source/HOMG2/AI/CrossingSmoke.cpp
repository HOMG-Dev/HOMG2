#include "Combat/CombatBattle.h"
#include "Engine/World.h"

namespace
{
using EMove=ECombatAction;
double ScreenRange(FVector A,FVector B){return FVector::Dist2D(A,B);}
}

bool ACombatBattleSimulation::RequestCrossingSmoke(FCombatFighter& F)
{
    const auto& C=F.Crossing;
    if(!ValidScreenLanding(F,C.Screen))return false;
    const auto Near=[&](FVector P){return ScreenRange(P,C.Screen)<495.;};
    for(const auto& S:State.Smoke)if(State.Time-S.Born<2.6f && Near(S.Origin))return true;
    for(const auto& P:State.Projectiles)if(P.Kind==ECombatPayload::Smoke && Near(P.End))return true;
    // Graph-only simulations can supply an existing screen without a
    // physical world. They cannot launch a grenade into a missing scene.
    if(!RoutesRef().World)return false;
    TArray<int32,TInlineAllocator<8>> Volunteers;
    for(const auto& U:State.Units)
    {
        if(!U.Active() || U.Team!=F.Team)continue;
        if(U.Pending.Owner>=0 && U.Pending.Kind==ECombatPayload::Smoke && Near(U.Pending.End))return true;
        if(U.Kit.Smokes<=0 || U.Crossing.bRunning || U.Throwing() || U.Firing() || U.bDressing ||
            U.Health<32.f || U.Suppression>52.f || U.Pressure.Pinned(State.Time) || U.Body.Prone>.2f ||
            State.Time<U.NextThrow || State.Time<U.Mind.EvadeUntil || RoutesRef().Road(U.Foot) ||
            (U.Id!=F.Id && (!U.AtCover() && !U.Crossing.bWaiting)) ||
            (U.Id!=F.Id && State.Squads[U.Squad].Helper==U.Id) ||
            U.Action==EMove::Bandage || U.Action==EMove::Reload || U.Exposing() ||
            ScreenRange(C.Screen,U.Foot)>3300.)continue;
        Volunteers.Add(U.Id);
    }
    Volunteers.Sort([&](int A,int B){
        auto Cost=[&](int Id){
            const auto& U=State.Units[Id];
            return ScreenRange(U.Foot,C.Screen)-U.Kit.Smokes*215.+(Id==F.Id?0.:U.Squad==F.Squad?240.:880.);
        };
        return Cost(A)<Cost(B);
    });
    for(int Id:Volunteers)
    {
        auto& U=State.Units[Id];
        int Reservations=0;
        bool Pending=false;
        for(const auto& V:State.Units)if(V.Squad==U.Squad && V.Pending.Owner>=0)
        {
            ++Reservations; Pending|=V.Pending.Kind==ECombatPayload::Smoke;
        }
        if(Pending || Reservations>=2)continue;
        if(PrepareThrow(U,ECombatPayload::Smoke,C.Screen,ECombatRequest::Crossing,F.Id))return true;
    }
    const int Team=F.Team;
    if(State.SmokeStock[Team]<=0 || State.Depots[Team].IsEmpty())return false;
    if(State.Time-C.Since<1.2f || State.Time<State.NextScreen[Team])return true;
    return CallDepotScreen(F);
}

// A force with rear supply can spend one depot canister when nobody
// nearby can throw. A screened crossing still requires the actual impact.
// Depot launchers have separate identities from soldier inventory records.
bool ACombatBattleSimulation::CallDepotScreen(const FCombatFighter& F)
{
    const int Team=F.Team;
    if(!State.Rules.Scenario.bRearSupply || State.SmokeStock[Team]<=0 ||
        State.Time<State.NextScreen[Team] || !RoutesRef().World)return false;
    const FVector Target=RoutesRef().Ground(F.Crossing.Screen);
    // Depot handover points share one launcher and its original mount.
    const auto& Depot=State.Depots[Team][0];
    const FVector Origin=Depot+FVector(0,0,210);
    const double Range=ScreenRange(Target,Origin);
    if(Range>35000.)return false;
    FCombatThrow P;
    P.Kind=ECombatPayload::Smoke; P.Purpose=ECombatRequest::DepotScreen;
    P.Owner=-2-Team; P.Beneficiary=F.Id;
    P.StoryStamp=P.Release=State.Time;
    P.End=Target+FVector(0,0,P.Radius()-.5);
    for(float Time:{FMath::Clamp(float(Range/3500.),2.4f,6.4f),6.7f})
    {
        P.Launch(Origin,Time,GetWorld()->GetGravityZ());
        P.Velocity=(P.End-Origin)/Time-P.Acceleration*(.5*Time);
        P.Fuse=Time+.12f;
        // A moving figure or hull can intercept the descending canister.
        // Require a useful screen throughout the last two metres above
        // the ground. Use a higher arc if this one passes too close to
        // the path. This only tests geometry, never hidden enemy positions.
        bool SafeApproach=true;
        for(float Before=FixedStep;Before<Time*.5f;Before+=FixedStep)
        {
            const double T=Time-Before;
            const FVector At=Origin+(P.Velocity+P.Acceleration*(.5*T))*T;
            if(At.Z>P.End.Z+210.)break;
            if(!F.Crossing.Rays.ContainsByPredicate([&](const auto& Ray){return F.Crossing.ScreensLine(At,Ray);}))
            {SafeApproach=false;break;}
        }
        if(!SafeApproach)continue;
        // Use the same collision steps as the live projectile, including
        // the first contact with a roof, a tree or the intended ground.
        auto Probe=P;
        bool Clear=false;
        for(float Elapsed=0;Elapsed<P.Fuse;Elapsed+=FixedStep)
            if(IntegrateProjectile(Probe,FixedStep,true))
            {
                Clear=FVector::DistSquared(Probe.Position,P.End)<FMath::Square(100.) && ValidScreenLanding(F,Probe.Position);
                break;
            }
        if(!Clear)continue;
        --State.SmokeStock[Team]; State.NextScreen[Team]=State.Time+7.f;
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("smoke_call %.3f %d %d %d %d %.2f %.2f %.3f"),
            State.Time,P.Owner,F.Id,Team,State.SmokeStock[Team],P.End.X*.01,P.End.Y*.01,P.Fuse);
        ReleaseProjectile(P);
        return true;
    }
    return false;
}
