#include "Director/BattleDirector.h"

namespace BattleCinema
{
namespace
{
// Exact critically damped response over one time step. Limiting the error
// bounds the cruise rate without discontinuities at the start or brake point.
template<typename T>
T Step(T Error,T& Velocity,double Rate,double Dt)
{
    const double Decay=FMath::Exp(-Dt*Rate);
    const T Delta=Velocity+Error*Rate;
    Velocity=(Velocity-Delta*(Rate*Dt))*Decay;
    return (Error+Delta*Dt)*Decay-Error;
}

double Follow(double From,double To,double& Velocity,double Rate,double Limit,double Dt)
{
    const double Reach=2.*Limit/Rate;
    return From+Step(FMath::Clamp(From-To,-Reach,Reach),Velocity,Rate,Dt);
}

double Inclination(const FBattleDirectorPose& Pose)
{
    return FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Pose.EyeHeight/Pose.Radius,0.,1.)));
}
}

void FRig::Glide(const IDirectorObservation& Scene,const FBattleDirectorPose& Goal,double Dt)
{
    const FVector From=Pose.Eye();
    const double HeightAngle=Inclination(Pose);
    auto Next=Pose;
    // Keep the current subject in view as the crane rises and lead the
    // descent with the pivot. Translation is limited in screen widths/sec.
    const double Speed=.225*Pose.Radius+335.;
    const FVector Gap=Pose.Pivot-Goal.Pivot;
    Next.Pivot+=Step(Gap.GetClampedToMaxSize(2.*Speed/3.),Pan,3.,Dt);
    const double Remaining=(Next.Pivot-Goal.Pivot).Size();
    const double Need=FMath::Sqrt(FMath::Square(Goal.Radius)+FMath::Square(Remaining*1.72));
    const double LogDistance=Follow(FMath::Loge(Pose.Radius),FMath::Loge(Need),Dolly,
        2.35,Need>Pose.Radius?.48:.405,Dt);
    Next.Radius=FMath::Clamp(FMath::Exp(LogDistance),365.,170000.);
    // Preserve an arbitrary player pitch exactly on the first frame. Then
    // settle onto the orbit while following the shortest angle through north.
    const double Offset=FRotator::NormalizeAxis(Pose.Look.Pitch+HeightAngle);
    const double Optical=Follow(Offset,0.,Tilt,2.7,37.,Dt);
    const double Heading=FRotator::NormalizeAxis(Goal.Look.Yaw-Pose.Look.Yaw);
    Next.Look.Yaw=FRotator::NormalizeAxis(Pose.Look.Yaw+Follow(0.,Heading,Swing,2.05,16.,Dt));
    const double Angle=Follow(HeightAngle,Inclination(Goal),Crane,Lift>3.?3.6:2.25,Lift>3.?18.:11.,Dt);
    Next.EyeHeight=FMath::Clamp(Next.Radius*FMath::Sin(FMath::DegreesToRadians(Angle)),285.,Next.Radius);
    Next.Look.Pitch=-Inclination(Next)+Optical;
    Next.FOV=float(Follow(Pose.FOV,Goal.FOV,Zoom,2.5,5.,Dt));

    // Every displacement, including recovery, is swept. When the boom
    // encounters a roof, slide up its face and keep looking at the same ground.
    // Never teleport to an unrelated safe camera.
    bBlocked=!Scene.ClearTravel(From,Next.Eye());
    if(bBlocked)
    {
        Pan=FVector::ZeroVector;
        Swing=Dolly=Crane=Tilt=Zoom=0.;
        const double Climb=FMath::Clamp(Pose.Radius*.23,270.,1150.)*Dt;
        // At the steepest overview angle, dolly back instead of going vertical.
        const auto Above=HeightAngle>=MaxDepression-1.?
            From+(From-Pose.Pivot).GetSafeNormal()*Climb:From+FVector(0,0,Climb);
        if(Scene.ClearTravel(From,Above))
        {
            Pose.EyeHeight=Above.Z-Pose.Pivot.Z;
            Pose.Radius=(Pose.Pivot-Above).Size();
            Pose.Look.Pitch=-Inclination(Pose)+Offset;
        }
        Lift=FMath::Min(36.,Lift+Dt*40.);
        return;
    }
    Pose=Next;
}
}
