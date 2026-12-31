#include "Combat/CombatBattle.h"
#include "AI/Intelligence.h"

namespace CombinedArms
{
using Role=ECombatVehicleRole;

constexpr float BlockedSeconds=.46f;

void FindPost(FTacticalVehicle& V,const FCombatWorldState& World,const FCombatRouteProvider& Map)
{
    const auto RoleType=V.Spec.Role;
    const bool Supply=RoleType==Role::Supply;
    if(V.bReturning)
    {
        V.Assigned=INDEX_NONE;
        if(V.Path.IsValidIndex(V.Waypoint) && V.Stuck<BlockedSeconds)return;
        V.Goal=V.Home;
        V.Path=Map.TacticalPath(V.Foot,V.Home,{},TOptional<FVector>(),INDEX_NONE,true,
            {&World.Tactics,V.Spec.Team,World.Time,true});
        V.Waypoint=0;
        V.Stuck=0;
        return;
    }
    const FPartyPlan* Pick=nullptr;
    double Best=-1.e9;
    for(const auto& P:World.Parties)
    {
        if(World.Squads[P.Squad].Team!=V.Spec.Team)continue;
        double Score=-FVector::Dist2D(V.Foot,P.Centre)*.00017+(V.Assigned==P.Squad?1.7:0.);
        if(Supply)
        {
            for(int Id:P.Members)
            {
                const auto& F=World.Units[Id];
                if(F.SpareMagazines>=0 && F.SpareMagazines<2)Score+=4.-F.SpareMagazines;
            }
        }
        else Score+=(P.Focus.Enemy>=0?(RoleType==Role::Recon?-1.:3.):0.)+
            (P.Phase==EBattlePhase::Manoeuvre || P.Phase==EBattlePhase::Disengage?1.5:0.);
        for(const auto& Other:World.Vehicles)
            if(Other.Id!=V.Id && Other.Active() && Other.Assigned==P.Squad && Other.Spec.Role==RoleType)Score-=3.;
        if(Score>Best){Best=Score; Pick=&P;}
    }
    V.Assigned=Pick?Pick->Squad:INDEX_NONE;
    if(!Pick){V.Path.Reset();return;}
    const auto& P=*Pick;
    const FVector Axis=(P.Objective-P.Centre).GetSafeNormal2D();
    const FVector Right(-Axis.Y,Axis.X,0.);
    FVector Desired=P.Centre+Axis*(Supply?-620.:RoleType==Role::Recon?1280.:-840.)+
        Right*(RoleType==Role::FireSupport?920.:RoleType==Role::Recon?-850.:0.);
    if(Supply)for(int Id:P.Members)
    {
        const auto& F=World.Units[Id];
        if(F.SpareMagazines==0){Desired=F.Foot-Axis*220.;break;}
    }
    if(V.Health<30.f || World.Time-V.HitAt<5.f)Desired=P.Centre-Axis*2050.;
    if(V.Path.IsValidIndex(V.Waypoint) && FVector::Dist2D(V.Goal,Desired)<1250. && V.Stuck<BlockedSeconds)return;
    if(FVector::Dist2D(V.Foot,Desired)<350.){V.Path.Reset();return;}
    Best=1.e12;
    for(const auto& N:Map.Nodes)
    {
        if(N.Nearby.IsEmpty() || Map.IsIndoor(N.Foot))continue;
        const double D=FVector::Dist2D(Desired,N.Foot);
        if(D>2200.)continue;
        double Cost=D+World.Tactics.Cost(V.Spec.Team,N.Foot,World.Time)*(Supply?820.:250.)-(N.bRoad?270.:0.);
        if(Cost>=Best)continue;
        if(!Supply && P.Focus.Enemy>=0 && !Map.Sees(N.Foot+FVector(0,0,132),P.Focus.Last+FVector(0,0,115)))Cost+=800.;
        if(Cost<Best){V.Goal=N.Foot;Best=Cost;}
    }
    if(Best>1.e10){V.Path.Reset();return;}
    V.Path=Map.TacticalPath(V.Foot,V.Goal,{},P.Focus.Enemy>=0?TOptional<FVector>(P.Focus.Last):TOptional<FVector>(),
        INDEX_NONE,Supply,{&World.Tactics,V.Spec.Team,World.Time,true});
    V.Waypoint=0;
    V.Stuck=0;
}

void Travel(FTacticalVehicle& V,const FCombatWorldState& World,const FCombatRouteProvider& Map,float Dt)
{
    V.Previous=V.Foot;
    while(V.Path.IsValidIndex(V.Waypoint) && FVector::Dist2D(V.Foot,V.Path[V.Waypoint])<56.)++V.Waypoint;
    if(!V.Path.IsValidIndex(V.Waypoint) || V.Stuck>=BlockedSeconds)return;
    const auto Target=V.Path[V.Waypoint];
    FVector Axis=(Target-V.Foot).GetSafeNormal2D();
    V.Yaw=FMath::FixedTurn(V.Yaw,float(Axis.Rotation().Yaw),115.f*Dt);
    const auto Front=FRotator(0,V.Yaw,0).Vector();
    if(Axis.Dot(Front)<.7)return;
    V.Stuck+=Dt;
    for(double Angle:{0.,44.,-44.,76.,-76.})
    {
        const FVector Heading=Front.RotateAngleAxis(Angle,FVector::UpVector);
        const FVector Next=Map.Ground(V.Foot+Heading*(V.Spec.Speed*Dt*(Angle==0.?1.:.46)));
        if(!Map.CanDrive(V.Foot,Next+Heading*82.))continue;
        auto Closer=[&](FVector P,double Limit){return FVector::Dist2D(Next,P)<Limit && FVector::Dist2D(Next,P)<FVector::Dist2D(V.Foot,P);};
        if(World.Units.ContainsByPredicate([&](const auto& F){
            if(F.bDead)return false;
            if(Closer(F.Foot,158.))return true;
            if(!F.Crossing.bRunning)return false;
            const double Gap=FMath::PointDistToSegmentSquared(Next,F.Foot,F.Crossing.Exit);
            return Gap<FMath::Square(195.) && Gap<FMath::PointDistToSegmentSquared(V.Foot,F.Foot,F.Crossing.Exit);
        }) ||
            World.Vehicles.ContainsByPredicate([&](const auto& O){return O.Id!=V.Id && Closer(O.Foot,270.);}))continue;
        V.Travel+=float(FVector::Dist(V.Foot,Next));V.Foot=Next;
        if(Angle==0.)V.Stuck=0;
        return;
    }
}
}
void ACombatBattleSimulation::DeployVehicles()
{
    ClearVehicleDisplay();
    auto& Map=RoutesRef();
    const bool Restock=State.Rules.Scenario.bRearSupply;
    for(const auto& Spec:State.Rules.Scenario.Vehicles)
    {
        double Best=1.e12;
        FVector Position=FVector::ZeroVector;
        for(const auto& N:Map.Nodes)
        {
            const auto At=N.Foot;
            const double D=FVector::DistSquared2D(Spec.Spawn,At);
            if(D>=Best || N.Nearby.IsEmpty() || State.Units.ContainsByPredicate([&](const auto& U){
                return FVector::Dist2D(U.Foot,At)<245.;}) || State.Vehicles.ContainsByPredicate([&](const auto& V){
                return FVector::Dist2D(V.Foot,At)<310.;}))continue;
            if(!Map.CanDrive(At-FVector(93,0,0),At+FVector(93,0,0)))continue;
            Best=D;Position=At;
        }
        if(Best>=1.e12){UE_LOG(LogCombat,Warning,TEXT("No vehicle deployment near %s"),*Spec.Spawn.ToString());continue;}
        const int32 Id=State.Vehicles.Num();
        auto& V=State.Vehicles.AddDefaulted_GetRef();
        V.Spec=Spec; V.Id=Id; V.Foot=V.Previous=Position; V.Stores=Spec.Stores; V.Yaw=float(State.Layout.Forward(Spec.Team).Rotation().Yaw);
        V.Aim=V.Foot+FRotator(0,V.Yaw,0).Vector()*1000.;
        V.Home=V.Foot;
        if(Restock && V.Spec.Role==ECombatVehicleRole::Supply)State.Depots[Spec.Team].Add(V.Home);
    }
    if(Restock)for(int Team=0;Team<2;++Team)
    {
        // A depot survives loss of its truck. A foot-only force may have a
        // supply point too. Never use the player's dragged formation as one.
        if(State.Depots[Team].IsEmpty())
            if(const auto* First=State.Units.FindByPredicate([&](const auto& U){return U.Team==Team;}))
                State.Depots[Team].Add(First->Foot);
        if(State.Depots[Team].IsEmpty())continue;
        // Place the depot's handover points on actual, dispersed sheltered
        // positions. A truck may itself park on bare ground. A single
        // four-metre pickup circle around it would strand the whole squad.
        const FVector Base=State.Depots[Team][0];
        TArray<int32> Nearby;
        State.Tactics.NearbyCover(Base,1800.,Nearby);
        Nearby.Sort([&](int A,int B)
        {
            return FVector::DistSquared2D(Map.Cover[A].Foot,Base)<FVector::DistSquared2D(Map.Cover[B].Foot,Base);
        });
        for(int Id:Nearby)
        {
            const auto& Post=Map.Cover[Id];
            const auto P=Post.Foot;
            if(State.Depots[Team].Num()>=4)break;
            if(FVector::Dist2D(P,Base)>1800. || Map.Road(P) || Map.IsIndoor(P) ||
                State.Depots[Team].ContainsByPredicate([&](FVector D){return FVector::Dist2D(P,D)<605.;}) ||
                !Map.Sheltered(P,P-Post.Normal*6000.) || Map.Nearest(P)==INDEX_NONE)continue;
            State.Depots[Team].Add(P);
        }
    }
    for(auto& Q:State.Squads)Q.VehicleContacts.SetNum(State.Vehicles.Num());
}

void ACombatBattleSimulation::UpdateVehicles(float Dt)
{
    using namespace CombinedArms;
    const float Now=State.Time;
    auto& Map=RoutesRef();
    for(auto& V:State.Vehicles)
    {
        if(!V.Active())continue;
        if(State.Rules.Scenario.bRearSupply && V.Spec.Role==Role::Supply && !V.Stores && V.Spec.Stores>0)
        {
            if(!V.bReturning)
            {
                V.bReturning=true; V.Assigned=INDEX_NONE; V.Path.Reset(); V.NextOrder=0;
                if(bTrace)UE_LOG(LogCombat,Display,TEXT("vehicle_return %.2f vehicle=%d"),Now,V.Id);
            }
            // Refill only on site. The truck stops and cannot serve infantry until loaded.
            if(FVector::Dist2D(V.Foot,V.Home)<550. && Map.Sees(V.Centre(),V.Home+FVector(0,0,72)))
            {
                V.Path.Reset();V.Previous=V.Foot;
                if(!V.LoadingUntil)V.LoadingUntil=Now+5.f;
                if(Now<V.LoadingUntil)continue;
                V.Stores=V.Spec.Stores; V.LoadingUntil=0; V.bReturning=false; V.NextOrder=0;
                if(bTrace)UE_LOG(LogCombat,Display,TEXT("vehicle_restock %.2f vehicle=%d magazines=%d"),Now,V.Id,V.Stores);
            }
            else V.LoadingUntil=0;
        }
        if(Now>=V.NextOrder)
        {
            FindPost(V,State,Map);
            V.NextOrder=Now+2.4f+.17f*(V.Id%4);
        }
        Travel(V,State,Map,Dt);
        if(V.Assigned<0 || Now<V.NextScan)continue;
        const int Side=V.Spec.Team;
        V.NextScan=Now+(V.Spec.Role==Role::Recon?.2f:.38f);
        if(V.Spec.Role==Role::Supply)
        {
            if(V.Stores<=0 || Now-V.LastSupply<1.f)continue;
            for(auto& F:State.Units)
            {
                if(F.Team!=Side || !F.Active() || F.SpareMagazines<0 || F.SpareMagazines>=2 ||
                   FVector::Dist2D(F.Foot,V.Foot)>720. || !Map.Sees(V.Foot+FVector(0,0,65),F.Eye()))continue;
                const int Count=FMath::Min(V.Stores,3-F.SpareMagazines);
                V.Stores-=Count; F.SpareMagazines+=Count; V.LastSupply=Now;
                if(bTrace)UE_LOG(LogCombat,Display,TEXT("vehicle_supply %.2f %d -> %d magazines=%d"),Now,V.Id,F.Id,Count);
                break;
            }
            continue;
        }
        const FVector Eye=V.Foot+FVector(0,0,V.Spec.Role==Role::Recon?175.:123.);
        const auto& Squad=State.Squads[V.Assigned];
        double Best=1.e9;
        int Target=INDEX_NONE;
        for(const auto& F:State.Units)
        {
            if(!F.Active() || F.Team==Side)continue;
            const double D=FVector::Dist2D(Eye,F.Foot);
            if(D>V.Spec.Sight || !VisibleLine(Eye,F.Eye()))continue;
            const double Score=D-(F.Id==Squad.Radio.Enemy?1800.:0.)-(Now-F.LastShot<1.4f?2500.:0.);
            if(Score<Best){Best=Score;Target=F.Id;}
        }
        if(Target<0)continue;
        auto& E=State.Units[Target];
        V.Aim=E.Eye();
        const FCombatContact Observation{E.Foot,Now,E.Id,true};
        CombatIntel::Report(State,V.Assigned,Observation,Now-E.LastShot<.45f?E.LastShot:-1000.f);
        V.LastReport=Now;
        if(V.Spec.Role!=Role::FireSupport || Now<V.NextFire || !V.Stores || V.Health<20.f ||
           !State.Units.IsValidIndex(Squad.Leader))continue;
        FVector To=V.Aim+FVector(State.Rng().FRandRange(-120.f,120.f),State.Rng().FRandRange(-120.f,120.f),State.Rng().FRandRange(-46.f,35.f));
        if(State.Units.ContainsByPredicate([&](const auto& Ally){return Ally.Team==Side && !Ally.bDead &&
            FMath::PointDistToSegmentSquared(Ally.Foot+FVector(0,0,106),Eye,To)<FMath::Square(104.);}))continue;
        FHitResult Hit;
        if(!Map.Sees(Eye,To,&Hit))To=Hit.ImpactPoint;
        V.LastShot=Now; V.NextFire=Now+.64f; --V.Stores; V.LastImpact=To;
        FCombatWeaponSystem Weapon{State,Map,*this,Witnesses,bTrace};
        Weapon.Suppress(Side,INDEX_NONE,Eye,To,INDEX_NONE,540.f,2.1f);
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("vehicle_support %.2f vehicle=%d squad=%d sector=%d left=%d"),
            Now,V.Id,V.Assigned,Target,V.Stores);
    }
}
