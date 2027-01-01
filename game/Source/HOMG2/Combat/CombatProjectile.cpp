#include "Combat/CombatBattle.h"
#include "Engine/World.h"
#include "CollisionShape.h"

// Deterministic fixed-step bodies. The very same sweep and collision response
// are used with a rendered viewport and in accelerated AI tests.
void FCombatThrow::Launch(FVector Origin,float Seconds,double Gravity)
{
    Start=Previous=Position=Origin;
    Flight=Seconds;
    Bounces=0;
    bResting=false;
    ImpactNormal=FVector::UpVector;
    if(IsRocket())
    {
        // The tube, collision probe and rendered projectile share one ray.
        const FVector Ray=End-Origin;
        Flight=float(Ray.Length()/RocketSpeed);
        Velocity=Ray.GetSafeNormal()*RocketSpeed;
        Angular=Acceleration=FVector::ZeroVector;
        Rotation=PreviousRotation=FRotationMatrix::MakeFromZ(Velocity).ToQuat();
        Fuse=Flight+.75f; // discard a miss, never manufacture an impact
        return;
    }
    const FVector Drive=(End-Start).GetSafeNormal2D();
    const FVector Axis=FVector::UpVector.Cross(Drive);
    Acceleration=FVector(0.,0.,Gravity);
    // A thrown object can bounce past first contact. The initial velocity is
    // the only aiming input. After release the actual contacts decide its path.
    const double Skip=FMath::Min(220.,FVector::Dist2D(End,Start)*.105);
    const FVector Landing=End-Drive*Skip+FVector(0,0,Radius()-GroundOffset()-.5);
    Velocity=(Landing-Start)/Seconds-Acceleration*(.5*Seconds);
    Angular=Axis*13.+Drive*5.+FVector(0,0,3.5);
    Rotation=PreviousRotation=FQuat(Axis,.4);
    Fuse=Kind==ECombatPayload::Smoke?2.85f:3.15f;
}

bool ACombatBattleSimulation::IntegrateProjectile(FCombatThrow& P,float Dt,bool bForecast) const
{
    if(P.bResting)return false;
    const auto& Map=RoutesRef();
    const auto Shape=FCollisionShape::MakeSphere(float(P.Radius()));
    double Left=Dt;
    // Resolve the remainder after a bounce so thin walls and kerb corners
    // cannot be skipped even at very low rendering frame rates.
    for(int Iter=0;Iter<4 && Left>1.e-6;++Iter)
    {
        const FVector Start=P.Position;
        const FVector End=Start+(P.Velocity+P.Acceleration*(.5*Left))*Left;
        FHitResult Hit;
        bool Blocked=Map.World->SweepSingleByChannel(Hit,Start,End,FQuat::Identity,ECC_Visibility,Shape,Map.Geometry);
        double Part=Blocked?Hit.Time:1.;
        FVector Normal=Blocked?Hit.Normal:FVector::UpVector;
        double PushOut=Hit.bStartPenetrating?Hit.PenetrationDepth:0.;
        // Visual infantry meshes don't block map queries. Check body capsules
        // separately so a moving actor can intercept a real projectile.
        const bool ScreenForecast=bForecast && P.Purpose==ECombatRequest::Crossing &&
            P.Kind==ECombatPayload::Smoke && State.Units.IsValidIndex(P.Owner);
        if(!bForecast || ScreenForecast)
        {
            for(const auto& V:State.Vehicles)
            {
                // Crossing smoke can ricochet from a friendly hull. The
                // prediction must not reveal the position of a hidden enemy.
                if(bForecast && V.Spec.Team!=State.Units[P.Owner].Team)continue;
                if(bForecast && FVector::DistSquared2D(Start,V.Foot)>
                    FMath::Square(V.Radius+58.+P.Radius()+FVector::Dist(Start,End)))continue;
                const FVector Axis=V.HullAxis();
                FVector A,B;
                FMath::SegmentDistToSegmentSafe(Start,End,V.Centre()-Axis,V.Centre()+Axis,A,B);
                const double R=V.Radius+P.Radius(),Gap=FVector::DistSquared(A,B);
                if(Gap>=R*R)continue;
                const double T=FMath::Max(0.,(FVector::Dist(Start,A)-FMath::Sqrt(R*R-Gap))/FMath::Max(.001,FVector::Dist(Start,End)));
                if(T>=Part)continue;
                Part=T;Normal=(FMath::Lerp(Start,End,T)-B).GetSafeNormal();Blocked=true;PushOut=0.;
                if(Normal.IsNearlyZero())Normal=-P.Velocity.GetSafeNormal();
            }
            for(const auto& U:State.Units)
            {
                if(U.Id==P.Owner || !U.Active())continue;
                if(bForecast && U.Team!=State.Units[P.Owner].Team)continue;
                const double Radius=P.Radius()+FCombatFighter::BodyRadius;
                if(FVector::DistSquared2D(Start,U.Foot)>FMath::Square(Radius+FVector::Dist(Start,End)+U.Body.Prone*92.+35.))continue;
                FVector A,B;
                FMath::SegmentDistToSegmentSafe(Start,End,U.Foot+FVector(0,0,25)-U.Body.Forward()*(U.Body.Prone*83.),
                    U.Eye()-FVector(0,0,8.),A,B);
                const double Gap=FVector::DistSquared(A,B);
                if(Gap>=Radius*Radius)continue;
                const double T=FMath::Max(0.,(FVector::Distance(A,Start)-FMath::Sqrt(Radius*Radius-Gap))/
                    FMath::Max(.001,FVector::Dist(Start,End)));
                if(T>=Part)continue;
                Part=T;
                Normal=(FMath::Lerp(Start,End,T)-B).GetSafeNormal();
                if(Normal.IsNearlyZero())Normal=-P.Velocity.GetSafeNormal();
                Blocked=true;
                PushOut=0.;
            }
        }
        const double Step=Left*Part;
        P.Position=FMath::Lerp(Start,End,Part);
        P.Velocity+=P.Acceleration*Step;
        if(!P.Angular.IsNearlyZero())
            P.Rotation=(FQuat(P.Angular.GetSafeNormal(),P.Angular.Size()*Step)*P.Rotation).GetNormalized();
        if(!Blocked)break;
        P.ImpactNormal=Normal;
        if(P.IsRocket() || P.IsDepotScreen())return true;
        P.Position+=Normal*(.035+PushOut);
        const double Into=FMath::Max(0.,-P.Velocity.Dot(Normal));
        const FVector Tangent=P.Velocity+Normal*Into;
        if(Into>68.)
        {
            const bool Floor=Normal.Z>.62;
            const bool Hard=!Floor || Map.Road(P.Position) || Map.IsIndoor(P.Position);
            P.Velocity=Tangent*(Floor?(Hard?.41:.31):.64)+Normal*(Into*(Hard?.31:.21));
            P.Angular=P.Angular*.47+Normal.Cross(Tangent)*.035;
            ++P.Bounces;
            if(!bForecast)Witnesses.Bounced(P.Position,float(Into),Hard);
            if(!bForecast && bTrace)UE_LOG(LogCombat,Display,TEXT("bounce %.3f %d %d %.2f %.2f %.2f %.1f %.1f"),
                State.Time,P.Owner,P.Bounces,P.Position.X*.01,P.Position.Y*.01,P.Position.Z*.01,Into,P.Velocity.Size());
        }
        else
        {
            // Project gravity onto the contact tangent and dissipate spin.
            P.Velocity=Tangent*FMath::Max(0.,1.-Dt*5.2);
            P.Angular=Normal.Cross(P.Velocity)/P.Radius();
            if(Normal.Z>.72 && P.Velocity.SizeSquared()<FMath::Square(14.))
            {
                P.bResting=true;
                P.Angular=P.Velocity=FVector::ZeroVector;
                break;
            }
        }
        Left-=Step;
    }
    return false;
}

FVector ACombatBattleSimulation::PreviewLanding(const FCombatThrow& Live,TArray<FVector>* Path) const
{
    auto Probe=Live;
    if(Path)Path->Reset();
    const float Left=FMath::Clamp(Probe.Release+Probe.Fuse-State.Time,0.f,Probe.Fuse);
    if(Probe.IsRocket())
    {
        // The rocket can hit a wall before its aim point or carry on past it.
        // On a miss keep the original direction, without inventing a blast.
        const FVector End=Left>0.f && IntegrateProjectile(Probe,Left,true)?Probe.Position:Live.End;
        if(Path)
            for(int32 I=1;I<=10;++I)Path->Add(FMath::Lerp(Live.Position,End,I*.1));
        return End;
    }
    // A resting grenade still occupies that part of its fuse. Sample time
    // uniformly, including the rest, so a kerb can hide a poor camera shot.
    const int32 Steps=FMath::CeilToInt(Left/FixedStep);
    for(int32 I=1;I<=Steps;++I)
    {
        if(!Probe.bResting)IntegrateProjectile(Probe,FixedStep,true);
        if(Path && (I*10)/Steps!=((I-1)*10)/Steps)Path->Add(Probe.Position);
        if(!Path && Probe.bResting)break;
    }
    return Probe.Position;
}

bool ACombatBattleSimulation::ClearArc(const FCombatThrow& P) const
{
    if(P.Purpose==ECombatRequest::Crossing && State.Units.IsValidIndex(P.Owner))
    {
        // A carrier can drive under the arc after release. Keep the descent
        // and bounce area clear of the route it can travel before ignition.
        const double T=FMath::Max(0.,P.Flight-.24);
        FVector Approach=P.Start+(P.Velocity+P.Acceleration*(.5*T))*T;
        Approach.Z=P.End.Z;
        for(const auto& V:State.Vehicles)
        {
            if(V.Spec.Team!=State.Units[P.Owner].Team || !V.Active())continue;
            const double Radius=V.Radius+V.HullAxis().Size2D()+P.Radius()+25.;
            double Budget=V.Spec.Speed*(P.Fuse+FMath::Max(0.f,P.Release-State.Time));
            FVector Start=V.Foot;
            Start.Z=P.End.Z;
            for(int I=V.Waypoint;V.Path.IsValidIndex(I) && Budget>0.;++I)
            {
                FVector Target=V.Path[I];
                Target.Z=Start.Z;
                const FVector Next=Start+(Target-Start).GetClampedToMaxSize(Budget);
                FVector A,B;
                FMath::SegmentDistToSegmentSafe(Start,Next,Approach,P.End,A,B);
                if(FVector::DistSquared2D(A,B)<Radius*Radius)return false;
                Budget-=FVector::Dist2D(Start,Next);
                Start=Next;
            }
        }
    }
    FCombatThrow Probe=P;
    if(P.IsRocket())
    {
        // One continuous straight sweep is sufficient at any firing distance.
        return !IntegrateProjectile(Probe,P.Flight,true) || FVector::Dist(Probe.Position,P.End)<FCombatThrow::DamageRadiusFor(P.Kind)*.8f;
    }
    const int32 Steps=FMath::CeilToInt(P.Flight*30.f);
    for(int32 I=0;I<Steps;++I)
    {
        const bool Impact=IntegrateProjectile(Probe,1.f/30.f,true);
        if(Impact || Probe.Bounces || Probe.bResting)
            return FVector::Dist2D(Probe.Position,P.End)<510.;
    }
    return true;
}

void ACombatBattleSimulation::ReleaseProjectile(const FCombatThrow& P)
{
    auto& Flight=State.Projectiles.Add_GetRef(P);
    if(bTrace && (P.Purpose==ECombatRequest::Crossing || P.IsDepotScreen()) &&
        State.Units.IsValidIndex(P.Beneficiary))
        Flight.ScreenTrace=MakeShared<FCombatCrossing>(State.Units[P.Beneficiary].Crossing);
    Witnesses.Payload(ECombatWitnessKind::Release,State.Time,P);
    if(bTrace && P.IsRocket())UE_LOG(LogCombat,Display,
        TEXT("rocket %.3f %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.5f"),
        State.Time,P.Owner,P.Start.X*.01,P.Start.Y*.01,P.Start.Z*.01,
        P.End.X*.01,P.End.Y*.01,P.End.Z*.01,P.Velocity.Size()*.01,P.Flight);
    Witnesses.Released(P);
    if(P.IsRocket() && !State.bFastForward)
    {
        const FVector Direction=P.Velocity.GetSafeNormal();
        const FVector Breech=P.Position-Direction*127.;
        State.RocketWake.Add({Breech,Breech-Direction*260.,State.Time,State.Time,true});
    }
}

void ACombatBattleSimulation::TickProjectiles()
{
    for(int32 I=State.Projectiles.Num()-1;I>=0;--I)
    {
        auto& P=State.Projectiles[I];
        P.Previous=P.Position;
        P.PreviousRotation=P.Rotation;
        const bool Impact=IntegrateProjectile(P,FixedStep,false);
        if(P.IsRocket() && !State.bFastForward)
        {
            // A straight shot leaves one continuous wake, even with two
            // rockets in flight in the same frame. Split it only for drawing.
            auto* Trail=State.RocketWake.FindByPredicate([&](const FCombatWake& W)
            {
                return !W.bExhaust && W.Born==P.Release && W.A==P.Start;
            });
            if(Trail)
            {
                Trail->B=P.Position;
                Trail->Until=State.Time;
            }
            else State.RocketWake.Add({P.Start,P.Position,P.Release,State.Time,false});
        }
        if(!Impact && State.Time-P.Release+UE_KINDA_SMALL_NUMBER<P.Fuse)continue;
        const FCombatThrow Landed=P;
        State.Projectiles.RemoveAt(I,1,EAllowShrinking::No);
        if((Landed.IsRocket() || Landed.IsDepotScreen()) && !Impact)
        {
            Witnesses.Payload(ECombatWitnessKind::Expired,State.Time,Landed);
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("expired %.3f %d"),State.Time,Landed.Owner);
            continue;
        }
        if(bTrace)UE_LOG(LogCombat,Display,TEXT("impact %.3f %d %.2f %.2f %.2f %d %.2f"),
            State.Time,Landed.Owner,Landed.Position.X*.01,Landed.Position.Y*.01,Landed.Position.Z*.01,
            Landed.Bounces,FVector::Dist2D(Landed.Position,Landed.End)*.01);
        if(bTrace && Landed.RocketAim.IsSet())
        {
            const auto& Aim=Landed.RocketAim.GetValue();
            UE_LOG(LogCombat,Display,TEXT("rpg_accuracy %.3f %d %.4f %.4f %.4f %.4f %.4f %d"),
                State.Time,Landed.Owner,Aim.X*.01,Aim.Y*.01,Landed.Position.X*.01,Landed.Position.Y*.01,
                FVector::Dist2D(Aim,Landed.Position)*.01,Landed.bAimThroughSmoke);
        }
        Detonate(Landed);
    }
    State.RocketWake.RemoveAll([this](const auto& W){return State.Time-W.Until>FCombatWake::Lifetime;});
}
