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

double Dispersion(const FCombatFighter& F,const FCombatDecisionSpec& Settings,float Smoke)
{
    const auto& Body=F.Body;
    const auto& Weapon=F.Kit.Weapon;
    const double Speed=F.Move.Size2D()*.01;
    const double Base=Settings.BaseSpread/Weapon.SpreadScale+
        Settings.SuppressedSpread*F.Suppression*.01+Settings.MovingSpread*Speed;
    const double Braced=F.Kit.IsHeavy()?FMath::Max(Body.Prone,Body.Brace):0.;
    const double Rested=FMath::Lerp(double(Weapon.SettleGain),FMath::Min(.46,double(Weapon.SettleGain)),Braced);
    const double Steadiness=FMath::Lerp(double(Settings.UnsettledScale),Rested,Body.Settled);
    const double Posture=FMath::Lerp(FMath::Lerp(1.f,Settings.CrouchSpreadScale,F.Crouch),Settings.ProneSpreadScale,Body.Prone);
    const double Support=FMath::Lerp(1.,.8,F.Kit.IsHeavy()?Body.Prone:0.f)*FMath::Lerp(1.f,Settings.BracedSpreadScale,Body.Brace);
    const double Cone=Base*Steadiness*Posture*Support*(1.+3.2*Body.Flinch)*(1.+Smoke);
    if(Body.HandOnly())return FMath::Min(.1,Cone*4.2);
    return Body.Intent==EFireIntent::Area?Cone*1.25:Cone;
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

bool FCombatWeaponSystem::HandFireClear(const FCombatFighter& F,FVector Foot,FVector Axis,FVector Target,int Side) const
{
    // A clear muzzle alone can be on the wrong side of a wall. Test the
    // reach, receiver and barrel up to the frozen report, including allies.
    const FVector Port=FCombatBody::HandPort(Foot,Axis,Side);
    const FVector Margin=Side?FVector(Axis.Y,-Axis.X,0.)*(Side*4.):FVector(0,0,-4.);
    const FVector Inner=Port+Margin;
    return Routes.Sees(Foot+FVector(0,0,89.),Port) && Routes.Sees(Port,Target) &&
        Routes.Sees(Inner,Inner+(Target-Inner).GetSafeNormal()*FMath::Min(180.,FVector::Dist(Target,Inner))) &&
        Host.FriendlyClear(F,Port,Target);
}

// A reservation is never evidence of protection on its own. Probe the
// actual firing sector and the short step back to the crouching position.
bool FCombatPosition::Protects(const FCombatRouteProvider& Map,FVector Foot,FVector Threat) const
{
    if(!Valid() || !bReady || FVector::DistSquared2D(Foot,Hide)>MaxPeek*MaxPeek ||
        Map.Road(Foot) || !Map.Sheltered(Hide,Threat))return false;
    if(FVector::DistSquared2D(Foot,Hide)<=9.)return true;
    return FVector::DistSquared2D(Foot,Fire)<=FMath::Square(10.) &&
        Map.CanPass(Foot,Hide) && !Map.CrossesRoad(Foot,Hide,35.);
}

bool FCombatWeaponSystem::CanFireFrom(const FCombatFighter& F,FVector Target) const
{
    if(F.Crossing.Busy() || F.Moving())return false;
    if(F.Position.Valid())return F.Position.Protects(Routes,F.Foot,Target);
    // Contact within a room is the sole exception. No area fire through
    // a doorway or from an outdoor position, even at point-blank range.
    return !F.Body.HandOnly() && State.Units.IsValidIndex(F.BurstTarget.Enemy) &&
        F.Target==F.BurstTarget.Enemy && F.Mind.bVisible && !Routes.Road(F.Foot) &&
        FVector::DistSquared2D(F.Foot,Target)<=FMath::Square(FCombatPressure::CloseRange) &&
        Routes.IsIndoor(F.Foot) && Routes.IsIndoor(Target);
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
    const bool Hand=F.Body.HandOnly();
    const auto* Intended=State.Units.IsValidIndex(F.BurstTarget.Enemy)?&State.Units[F.BurstTarget.Enemy]:nullptr;
    if(!CanFireFrom(F,F.BurstTarget.Last)){Stop(TEXT("uncovered"));return;}
    const FVector From=F.Muzzle();
    FVector Aim=F.BurstTarget.Last+FVector(0,0,126);
    if(Hand)
    {
        if(F.Body.Lift<.99f || F.Body.Forward().Dot((Aim-F.Foot).GetSafeNormal2D())<.999)
        {
            if(State.Time-F.LastAction>1.15f)Stop(TEXT("posture"));
            return;
        }
        if(!F.AtCover() || F.Crouch<.98f || Routes.Sees(F.Eye(),Aim) ||
           !HandFireClear(F,F.Foot,F.Body.Forward(),Aim,int(F.Body.LeanSide)))
            {Stop(TEXT("hand_blocked"));return;}
    }
    const float Haze=Host.Obscuration(From,Aim);
    const bool Blind=Hand || Haze>=FCombatSmoke::BlockThreshold;
    const bool Visible=!Blind && Intended && Intended->Active() && F.Mind.bVisible && F.Target==Intended->Id &&
        FVector::Dist2D(F.BurstTarget.Last,Intended->Foot)<310. && Host.VisibleLine(F.Eye(),Intended->Eye()) &&
        Host.ClearShot(F,*Intended);
    if(Blind && F.Action!=Action::BlindFire)Host.SetAction(F,Action::BlindFire);
    if(Visible)
    {
        if(!CanFireFrom(F,Intended->Foot)){Stop(TEXT("flanked"));return;}
        F.BurstTarget.Last=Intended->Foot;
        F.AimPoint=Intended->Foot;
        const auto Torso=CombatFire::Chest(*Intended);
        Aim=Routes.Sees(From,Torso)?Torso:Intended->Eye()-FVector(0,0,5.);
    }
    if((F.bDirectRoomFire && !Visible) || !Host.FriendlyClear(F,From,Aim))
        {Stop(TEXT("crossing"));return;}
    if(F.Body.Forward().Dot((Aim-From).GetSafeNormal2D())<.86)
    {
        if(State.Time-F.LastAction>1.15f)Stop(TEXT("posture"));
        return;
    }
    if(!Routes.Sees(From,From+(Aim-From).GetSafeNormal()*FMath::Min(110.,FVector::Dist(Aim,From))))
        {Stop(TEXT("muzzle"));return;}
    const double Distance=FVector::Dist(From,Aim);
    const double Spread=CombatFire::Dispersion(F,State.Rules.Decisions,Haze);
    const FVector Forward=(Aim-From).GetSafeNormal();
    FVector AxisA=FVector::UpVector.Cross(Forward).GetSafeNormal();
    if(AxisA.IsNearlyZero())AxisA=FVector::RightVector;
    const FVector AxisB=Forward.Cross(AxisA);
    const double Angle=State.Rng().FRandRange(0.f,2.f*PI);
    const double Radius=FMath::Sqrt(-2.*FMath::Loge(FMath::Max(.0001,double(State.Rng().FRand()))))*Spread;
    const FVector Dir=(Forward+Radius*(AxisA*FMath::Cos(Angle)+AxisB*(.75*FMath::Sin(Angle)))).GetSafeNormal();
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
    const float Interval=F.Kit.Weapon.Seconds(ACombatBattleSimulation::ClockHz);
    const int Fired=F.BurstSize-F.Burst;
    if(Fired==1 || State.Time>F.NextShot+ACombatBattleSimulation::FixedStep)
        F.BurstStart=State.Time-(Fired-1)*Interval;
    F.NextShot=F.BurstStart+Fired*Interval;
    State.Shots.Add({F.Id,From,To,State.Time});
    if(F.Burst==F.BurstSize-1)State.Sounds.Add({From,State.Time,F.Kit.IsHeavy()?9500.f:7100.f,F.Id});
    Events.Fired(F,State.Shots.Last(),Hit,Block);
    Suppress(F.Team,F.Id,From,To,HitId,float(F.Kit.Weapon.NearMissCm),F.Kit.Weapon.SuppressionScale);
    if(Hit)ApplyWound(State.Units[HitId],F.Kit.Weapon.Damage,F.Foot,F.Id);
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
        UE_LOG(LogCombat,Display,TEXT("shot %.3f %d %d %.1f %d %.1f %d %d %d %d %d %d %d %.1f %.1f %.1f %.1f %d %d %.2f %.2f %d %d %d %d %.2f interval=%.4f left=%d intended=%d area=%d hand=%d covering=%d spread=%.5f protected_origin=%d prone=%d band=%d initial_range=%.2f side=%d offset_cm=%.1f"),
            State.Time,F.Id,Evidence.Target,Distance*.01,Hit,Report?Report->Health:0.f,F.Group,F.BurstSize-F.Burst,F.BurstSize,F.Position.Slot,
            Routes.Road(F.Foot),F.bSheltered,Visible,F.Foot.X*.01,F.Foot.Y*.01,Where.X*.01,Where.Y*.01,
            Routes.IsIndoor(F.Foot)&&Routes.IsIndoor(Where),Wall,To.X*.01,To.Y*.01,F.bDirectRoomFire,0,
            F.Moving(),F.Pressure.Pinned(State.Time),State.Time-F.LastTransit,Interval,F.Ammo,
            F.BurstTarget.Enemy,F.Body.Intent==EFireIntent::Area,Hand,F.bBurstCovering,Spread,
            F.Position.Protects(Routes,F.Foot,F.BurstTarget.Last),F.Body.Prone>.8f,int(F.Mind.AmmoBand),
            F.BurstRangeCm*.01f,Hand?int(F.Body.LeanSide):0,F.Position.Valid()?FVector::Dist2D(F.Foot,F.Position.Hide):0.);
    }
    if(!F.Burst)Host.PullBack(F);
}
