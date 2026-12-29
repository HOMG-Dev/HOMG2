#include "Combat/CombatBattle.h"
#include "AI/Intelligence.h"

namespace CombatFire
{
// The animated mesh isn't available in a headless simulation. Use the same
// pose as perception. Prone soldiers occupy a longer, lower volume.
FVector Chest(const FCombatFighter& F)
{
    return F.Eye()-FVector(0,0,27.-14.*F.Body.Prone)-F.Body.Forward()*(F.Body.Prone*18.);
}

bool TraceBody(const FCombatFighter& F,FVector Start,FVector Dir,double& Length)
{
    bool Hit=false;
    auto Sphere=[&](FVector Center,double Radius)
    {
        const FVector Rel=Center-Start;
        const double T=Rel.Dot(Dir);
        if(T<0. || T>Length+Radius)return;
        const double D=Radius*Radius-(Rel-Dir*T).SizeSquared();
        if(D<0.)return;
        const double Entry=FMath::Max(0.,T-FMath::Sqrt(D));
        if(Entry<Length){Length=Entry;Hit=true;}
    };
    Sphere(F.Eye()-FVector(0,0,3),12.);
    const auto C=Chest(F);
    const FVector Hip=F.Foot+FVector(0,0,FMath::Lerp(90.-52.*F.Crouch,17.,double(F.Body.Prone)))-
        F.Body.Forward()*(21.*F.Body.Prone);
    Sphere(C,20.); Sphere((C+Hip)*.5,18.); Sphere(Hip,16.);
    Sphere(FMath::Lerp(Hip,F.Foot-F.Body.Forward()*(103.*F.Body.Prone),.5),14.);
    return Hit;
}
}

void FCombatWeaponSystem::Suppress(int32 Team,int32 Shooter,FVector From,FVector To,int32 HitId,float Radius,float Force)
{
    // The segment has already been clipped to the first obstacle or victim.
    // A second line test protects bystanders behind a thin parallel wall.
    const float Now=State.Time;
    const FVector Dir=(To-From).GetSafeNormal();
    bool Stamped=false;
    for(auto& E:State.Units)
    {
        if(E.Team==Team || !E.Active())continue;
        const bool Hit=E.Id==HitId;
        const FVector Target=CombatFire::Chest(E);
        const FVector Near=FMath::ClosestPointOnSegment(Target,From,To);
        const double Gap=FVector::Dist(Near,Target);
        if(!Hit && (Radius<=0 || Gap>=Radius || (Target-To).Dot(Dir)>18. ||
            (Target-From).Dot(Dir)<0. || !Routes.Sees(Near-Dir*4.,Target)))continue;
        const float Strength=Hit?1.f:FMath::Clamp(1.f-float(Gap)/Radius,0.f,1.f);
        if(Strength<=.04f)continue;
        if(!Stamped)
        {
            const int Steps=FMath::Clamp(FMath::CeilToInt(FVector::Dist2D(From,To)/FTacticalMap::Size),1,90);
            // Log danger only near the observed end of the trajectory. Never
            // reveal the shooter's position through a reverse heat trail.
            for(int I=0;I<=FMath::Min(5,Steps-1);++I)
                State.Tactics.Stamp(E.Team,FMath::Lerp(To,From,double(I)/Steps),Now,.22f*Force);
            Stamped=true;
        }
        const float Pressure=(Hit?17.f:9.2f*Strength)*Force/(E.Mind.Nerve*(E.bSheltered?1.45f:1.f));
        E.Suppression=FMath::Min(100.f,E.Suppression+Pressure);
        E.Organisation=FMath::Max(0.f,E.Organisation-(Hit?11.f:1.85f*Strength));
        E.Body.Flinch=FMath::Max(E.Body.Flinch,Strength*(1.1f-.38f*E.Mind.Discipline));
        if(Hit || Strength>.23f)
        {
            E.RecordIncoming(Shooter,Now,Hit);
            E.Mind.NextThink=FMath::Min(E.Mind.NextThink,Now+.07f);
            CombatIntel::Hear(State,E,Shooter,From,true);
            if(Trace && !Hit)UE_LOG(LogCombat,Display,TEXT("near %.3f by=%d unit=%d gap=%.0f suppression=%.1f"),Now,Shooter,E.Id,Gap,E.Suppression);
        }
    }
}

void FCombatWeaponSystem::Fire(FCombatFighter& F)
{
    using Action=ECombatAction;
    if(!F.Active() || !F.Firing() || State.Time+.001f<F.NextShot)return;
    auto Stop=[&](const TCHAR* Reason)
    {
        if(F.Burst<F.BurstSize)
        {
            if(Trace)UE_LOG(LogCombat,Display,TEXT("interrupt %.3f %d %s"),State.Time,F.Id,Reason);
            Events.BurstInterrupted(F.Id);
        }
        Host.PullBack(F);
    };
    if(F.Burst<=0 || F.Ammo<=0){Stop(TEXT("dry"));return;}
    if(F.Position.Valid())F.bDirectRoomFire=F.bDefensiveFire=false;
    const bool Hand=F.Body.HandOnly();
    const auto* Intended=State.Units.IsValidIndex(F.BurstTarget.Enemy)?&State.Units[F.BurstTarget.Enemy]:nullptr;
    if((F.Position.Valid() && !Routes.Sheltered(F.Position.Hide,F.Position.Watch.Last)) ||
        (F.bDirectRoomFire && (!Intended || FVector::Dist2D(F.Foot,Intended->Foot)>FCombatPressure::CloseRange ||
        !Routes.IsIndoor(F.Foot) || !Routes.IsIndoor(Intended->Foot))))
        {Stop(TEXT("uncovered"));return;}
    const FVector From=F.Muzzle();
    if(Hand && !Routes.Sees(F.Foot+FVector(0,0,89),From)){Stop(TEXT("hand_blocked"));return;}
    FVector Aim=F.BurstTarget.Last+FVector(0,0,126);
    const float Haze=Host.Obscuration(From,Aim);
    const bool Blind=Hand || Haze>=FCombatSmoke::BlockThreshold;
    const bool Visible=!Blind && Intended && Intended->Active() && F.Mind.bVisible && F.Target==Intended->Id &&
        FVector::Dist2D(F.BurstTarget.Last,Intended->Foot)<310. && Host.VisibleLine(F.Eye(),Intended->Eye()) &&
        Host.ClearShot(F,*Intended);
    if(Blind && F.Action!=Action::BlindFire)Host.SetAction(F,Action::BlindFire);
    if(Visible)
    {
        F.BurstTarget.Last=Intended->Foot;
        F.AimPoint=Intended->Foot;
        const auto Torso=CombatFire::Chest(*Intended);
        Aim=Routes.Sees(From,Torso)?Torso:Intended->Eye()-FVector(0,0,5.);
    }
    if((F.bDefensiveFire && (!Visible || F.Moving())) || !Host.FriendlyClear(F,From,Aim))
        {Stop(TEXT("crossing"));return;}
    if(F.Body.Forward().Dot((Aim-From).GetSafeNormal2D())<.86 || (Hand && F.Body.Lift<.92f))
    {
        if(State.Time-F.LastAction>1.15f)Stop(TEXT("posture"));
        return;
    }
    if(!Routes.Sees(From,From+(Aim-From).GetSafeNormal()*FMath::Min(110.,FVector::Dist(Aim,From))))
        {Stop(TEXT("muzzle"));return;}
    const double Distance=FVector::Dist(From,Aim);
    const double Steady=1.-.24*F.Body.Settled-.13*F.Body.Prone-.18*F.Body.Brace;
    const double Spread=(.012+F.Suppression*.00022+.006*(1.-F.Mind.Discipline)+.018*Haze+
        (Hand?.041:F.Body.Intent==EFireIntent::Area?.012:0.))*Steady/FMath::Max(.3f,F.Kit.Weapon.SpreadScale);
    const FVector Forward=(Aim-From).GetSafeNormal();
    FVector AxisA,AxisB;
    Forward.FindBestAxisVectors(AxisA,AxisB);
    const double Angle=State.Rng().FRandRange(0.f,2.f*PI);
    const double Radius=FMath::Sqrt(-2.*FMath::Loge(FMath::Max(.0001,double(State.Rng().FRand()))))*Spread;
    const FVector Dir=(Forward+Radius*(AxisA*FMath::Cos(Angle)+AxisB*FMath::Sin(Angle))).GetSafeNormal();
    double Reach=FMath::Min(38000.,Distance+5200.);
    FHitResult Block;
    bool Wall=!Routes.Sees(From,From+Dir*Reach,&Block);
    if(Wall)Reach=FVector::Dist(From,Block.ImpactPoint);
    int32 VehicleHit=INDEX_NONE;
    for(const auto& V:State.Vehicles)
    {
        FVector Along,Hull;
        FMath::SegmentDistToSegmentSafe(From,From+Dir*Reach,V.Centre()-V.HullAxis(),V.Centre()+V.HullAxis(),Along,Hull);
        const double GapSquared=FVector::DistSquared(Along,Hull);
        if(GapSquared>FMath::Square(V.Radius))continue;
        const double Entry=FVector::Dist(Along,From)-FMath::Sqrt(FMath::Square(V.Radius)-GapSquared);
        if(Entry<Reach){VehicleHit=V.Id; Reach=FMath::Max(0.,Entry);}
    }
    int32 HitId=INDEX_NONE;
    for(const auto& U:State.Units)
    {
        if(U.Id==F.Id || !U.Active())continue;
        if(CombatFire::TraceBody(U,From,Dir,Reach))HitId=U.Id;
    }
    if(HitId>=0 && State.Units[HitId].Team==F.Team){Stop(TEXT("crossing"));return;}
    const bool Hit=HitId>=0;
    if(Hit){Wall=false;Block=FHitResult{};}
    else if(VehicleHit>=0)
    {
        auto& V=State.Vehicles[VehicleHit];
        if(V.Spec.Team==F.Team){Stop(TEXT("friendly_vehicle"));return;}
        if(V.Active())
        {
            V.Health=FMath::Max(0.f,V.Health-(F.Kit.IsHeavy()?4.f:1.4f));
            V.HitAt=State.Time;
            if(!V.Active()){V.Assigned=INDEX_NONE;V.Previous=V.Foot;}
        }
        Wall=true;
        Block=FHitResult{};
        Block.bBlockingHit=true;Block.ImpactPoint=Block.Location=From+Dir*Reach;Block.ImpactNormal=-Dir;
    }
    const FVector To=From+Dir*Reach;
    --F.Burst; --F.Ammo; ++F.Shots;
    F.Stamina=FMath::Max(0.f,F.Stamina-.31f);
    F.LastShot=State.Time;
    F.NextShot=float(State.SimFrame+F.Kit.Weapon.ShotTicks)*ACombatBattleSimulation::FixedStep;
    State.Shots.Add({F.Id,From,To,State.Time});
    if(F.Burst==F.BurstSize-1)State.Sounds.Add({From,State.Time,F.Kit.IsHeavy()?9500.f:7100.f,F.Id});
    Events.Fired(F,State.Shots.Last(),Hit,Block);
    Suppress(F.Team,F.Id,From,To,HitId,float(F.Kit.Weapon.NearMissCm),F.Kit.Weapon.SuppressionScale);
    if(Hit)ApplyWound(State.Units[HitId],State.Rng().FRandRange(22.f,41.f),F.Foot,F.Id);
    FCombatWitness Evidence{ECombatWitnessKind::Shot,State.Time,F.Id,Hit?HitId:F.BurstTarget.Enemy,From,To};
    if(Hit)
    {
        Evidence.Affected.Add(HitId);
        if(!State.Units[HitId].Active())Evidence.Fallen.Add(HitId);
    }
    Evidence.Sight=Visible?ECombatSight::Visual:Blind?ECombatSight::Blind:ECombatSight::LastPosition;
    Evidence.bWallStopped=Wall;
    Events.Add(Evidence);
    if(Trace)
    {
        if(Haze>.001f)UE_LOG(LogCombat,Display,TEXT("smoke_fire %.3f %d %d %.9f %.3f %d %d %.2f %.2f %.2f %.2f %d"),
            State.Time,F.Id,F.BurstTarget.Enemy,Haze,1./(1.+Haze),Visible,Hit,Aim.X*.01,Aim.Y*.01,
            F.BurstTarget.Last.X*.01,F.BurstTarget.Last.Y*.01,Blind);
        const auto* Report=Hit?&State.Units[HitId]:Intended;
        const FVector Where=Report?Report->Foot:F.BurstTarget.Last;
        UE_LOG(LogCombat,Display,TEXT("shot %.3f %d %d %.1f %d %.1f %d %d %d %d %d %d %d %.1f %.1f %.1f %.1f %d %d %.2f %.2f %d %d %d %d %.2f"),
            State.Time,F.Id,Evidence.Target,Distance*.01,Hit,Report?Report->Health:0.f,F.Group,F.BurstSize-F.Burst,F.BurstSize,F.Position.Slot,
            Routes.Road(F.Foot),F.bSheltered,Visible,F.Foot.X*.01,F.Foot.Y*.01,Where.X*.01,Where.Y*.01,
            Routes.IsIndoor(F.Foot)&&Routes.IsIndoor(Where),Wall,To.X*.01,To.Y*.01,F.bDirectRoomFire,F.bDefensiveFire,
            F.Moving(),F.Pressure.Pinned(State.Time),State.Time-F.LastTransit);
    }
    if(!F.Burst)Host.PullBack(F);
}
