#include "Snowford/SnowfordDirector.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"

namespace
{
// Quintic Hermite with position, velocity and acceleration at the join.
// At the far end, the shot can track at a steady velocity without stopping.
FVector ConnectLens(const FVector& A,const FVector& B,const FVector& V0,
    const FVector& A0,const FVector& V1,double Duration,double U)
{
    const double R=1.-U;
    const double U3=U*U*U;
    const double R3=R*R*R;
    return FMath::Lerp(A,B,U3*(10.-15.*U+6.*U*U))+
        (V0*(1.+3.*U)+A0*(.5*Duration*U))*(Duration*U*R3)-
        V1*(Duration*R*U3*(1.+3.*R));
}

// Damped tracking at a bounded internal step. Limit the acceleration of
// the whole move, including a change of direction at constant speed.
void TrackLens(FVector& Position,FVector& Velocity,FVector& Acceleration,const FVector& Goal,
    double Dt,double Frequency,double MaxSpeed,double MaxAcceleration)
{
    const FVector Demand=(Goal-Position)*(Frequency*Frequency)-Velocity*(2.*Frequency);
    const FVector NextAcceleration=Demand.GetClampedToMaxSize(MaxAcceleration);
    Acceleration=FMath::Lerp(Acceleration,NextAcceleration,1.-FMath::Exp(-Dt*42.));
    const FVector Next=(Velocity+Acceleration*Dt).GetClampedToMaxSize(MaxSpeed);
    Position+=(Velocity+Next)*(.5*Dt);
    Velocity=Next;
}

// Let the eye settle without stacking two long ease-ins on the lens damper.
float EditorialMoveEnvelope(float Progress,bool bQuick,bool bWide,bool bClose)
{
    const float Start=bQuick?.015f:bWide?.04f:bClose?.06f:.05f;
    const float End=1.f-Start;
    const float U=FMath::Clamp((Progress-Start)/(End-Start),0.f,1.f);
    return U*U*U*(10.f-15.f*U+6.f*U*U);
}
}

float FSnowfordDirector::MotionStep(float DeltaSeconds)
{
    if(DeltaSeconds<=0.f || !FMath::IsFinite(DeltaSeconds))return 0.f;
    // A single hitch should not jump the lens down the track. A sustained
    // 15 Hz section, however, must still cover one second of motion per
    // second of play. Estimate cadence independently of cuts and subjects.
    constexpr float LongestFrame=1.f/12.f;
    const float Limit=FMath::Clamp(FrameInterval*1.5f,.05f,LongestFrame);
    FrameInterval=FMath::Lerp(FrameInterval,FMath::Min(DeltaSeconds,LongestFrame),.18f);
    return FMath::Min(DeltaSeconds,Limit);
}

void FSnowfordDirector::StopMotion()
{
    Velocity={};
    Acceleration={};
    EntryVelocity={};
    EntryAcceleration={};
    ExitVelocity={};
    SubjectVelocity=TrackOffset=FVector::ZeroVector;
    BrakeReach=0.;
}

FVector FSnowfordDirector::LensAngles(const FSnowfordDirectorPose& Pose)
{
    return FVector(Pose.Look.Pitch,Pose.Look.Yaw,Pose.FOV);
}

FSnowfordDirectorPose FSnowfordDirector::PlaceLens(FSnowfordDirectorPose Pose,
    const FVector& Position,const FVector& Angles)
{
    Pose.Look=FRotator(Angles.X,FRotator::NormalizeAxis(Angles.Y),0.);
    Pose.FOV=float(Angles.Z);
    Pose.Pivot+=Position-CameraLocation(Pose);
    return Pose;
}

double FSnowfordDirector::SurfaceSpeed(const FSnowfordDirectorPose& Pose,
    const FVector& Travel,const FVector& Aim,double Depth)
{
    // Conservative screen widths/sec at the foreground plane. Include
    // change of magnification at the edge as well as motion at the centre.
    const double Half=FMath::Tan(FMath::DegreesToRadians(double(Pose.FOV)*.5));
    const FVector Local=Pose.Look.UnrotateVector(Travel);
    const double Slide=FMath::Sqrt(Local.Y*Local.Y+Local.Z*Local.Z)/(2.*Half*Depth);
    const double Turn=FMath::DegreesToRadians(Aim.Size2D())/(2.*Half);
    const double Zoom=FMath::DegreesToRadians(FMath::Abs(Aim.Z))*(1.+Half*Half)/(4.*Half);
    return Slide+Turn+Zoom+FMath::Abs(Local.X)*.5/Depth;
}

FSnowfordDirectorPose FSnowfordDirector::TransitionPose(float Progress) const
{
    if(Progress<=0.f)return StartPose;
    if(Progress>=1.f)return DesiredPose;
    const double Alpha=Ease(Progress);
    FSnowfordDirectorPose Pose;
    Pose.EyeHeight=FMath::Lerp(StartPose.EyeHeight,DesiredPose.EyeHeight,Alpha);
    Pose.Radius=FMath::Lerp(StartPose.Radius,DesiredPose.Radius,Alpha);
    const FVector Camera=ConnectLens(CameraLocation(StartPose),CameraLocation(DesiredPose),
        EntryVelocity.Travel,EntryAcceleration.Travel,ExitVelocity.Travel,TransitionDuration,Progress);
    FVector End=LensAngles(DesiredPose);
    End.Y=StartPose.Look.Yaw+FRotator::NormalizeAxis(End.Y-StartPose.Look.Yaw);
    const FVector Aim=ConnectLens(LensAngles(StartPose),End,
        EntryVelocity.Aim,EntryAcceleration.Aim,ExitVelocity.Aim,TransitionDuration,Progress);
    return PlaceLens(Pose,Camera,Aim);
}

bool FSnowfordDirector::TransitionReadable(const ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,const FCandidate& Previous) const
{
    constexpr int32 Samples=12;
    const double Dt=double(TransitionDuration)/Samples;
    auto Last=StartPose;
    const double NearDepth=FMath::Clamp(.7*FMath::Min(Last.Radius,DesiredPose.Radius),220.,12000.);
    int32 Empty=0;
    for(int32 I=1;I<=Samples;++I)
    {
        const auto Next=TransitionPose(float(I)/Samples);
        const FVector A=CameraLocation(Last),B=CameraLocation(Next);
        FVector Turn=LensAngles(Next)-LensAngles(Last);
        Turn.Y=FRotator::NormalizeAxis(Turn.Y);
        if(SurfaceSpeed(Next,(B-A)/Dt,Turn/Dt,NearDepth)>.60 ||
           !CameraHasGroundClearance(Controller,B) ||
           (!A.Equals(B,.1) && !Battle.SpectatorCanSee(A,B)))return false;
        const bool bDestination=ShotCompositionVisible(Controller,Battle,Current,Next);
        const bool bBridge=Current.bReveal && !Current.bTreating &&
            Battle.Units.IsValidIndex(Current.Primary) &&
            SubjectVisible(Controller,Battle,Next,Battle.Units[Current.Primary].Foot+
                FVector(0,0,Battle.Units[Current.Primary].HeadHeight()*.72));
        if(I==Samples && !bDestination)return false;
        if(!bDestination && !bBridge && !ShotCompositionVisible(Controller,Battle,Previous,Next))
        {
            if(++Empty*Dt>.18)return false;
        }
        else Empty=0;
        Last=Next;
    }
    return true;
}

FSnowfordDirectorPose FSnowfordDirector::DampMotion(const FSnowfordDirectorPose& Applied,
    const FSnowfordDirectorPose& Goal,float Step)
{
    if(Step<=0.f)return Applied;
    const bool bWide=Current.Kind==ESnowfordDirectorShot::Establishing ||
        Current.Kind==ESnowfordDirectorShot::Result;
    const bool bClose=Current.bSingleSubject || Current.Kind==ESnowfordDirectorShot::OverShoulder;
    const double Speed=bWide?1650.:bClose?395.:680.;
    const double Frequency=bWide?4.:bClose?12.:8.;
    FVector Location=CameraLocation(Applied);
    FVector Angles=LensAngles(Applied);
    const FVector Destination=CameraLocation(Goal);
    FVector End=LensAngles(Goal);
    End.Y=Angles.Y+FRotator::NormalizeAxis(End.Y-Angles.Y);
    const int32 Count=FMath::Max(1,FMath::CeilToInt(Step*120.f));
    const double Dt=double(Step)/Count;
    for(int32 I=0;I<Count;++I)
    {
        TrackLens(Location,Velocity.Travel,Acceleration.Travel,Destination,Dt,
            Frequency,Speed,bWide?1200.:bClose?920.:800.);
        TrackLens(Angles,Velocity.Aim,Acceleration.Aim,End,Dt,8.,bWide?6.:12.,68.);
    }
    return PlaceLens(Goal,Location,Angles);
}

FSnowfordDirectorPose FSnowfordDirector::ShotMotionPose(float Progress,float Amount) const
{
    using EKind=ESnowfordDirectorShot;
    if(Current.bReframe || Current.bReveal || (Current.Stage==1 && Current.bOnSubject) ||
        Progress<=0.f || Amount<=0.f)return TargetPose;
    if(Current.Stage==2 && !Current.bRocket && Current.bPassView)
    {
        // Settle before detonation. The path is fixed in world space even
        // as the grenade skips, rolls or comes to rest behind the kerb.
        const double Travel=FMath::Min(75.,TargetPose.Radius*.055)*Ease(Progress/.62f);
        return PlaceLens(TargetPose,CameraLocation(TargetPose)+TargetPose.Look.Vector()*Travel,
            LensAngles(TargetPose));
    }
    if(Current.Stage>=2)return TargetPose;
    // One dolly OR a lateral reveal. The subject's optical depth, rather
    // than the virtual ground pivot, controls parallax and the compensating pan.
    const bool bPortrait=(Current.bSingleSubject || Current.Kind==EKind::OverShoulder) &&
        Current.Kind!=EKind::Ordnance && !bQuickShot;
    const bool bClose=Current.bSingleSubject || Current.Kind==EKind::OverShoulder;
    const bool bWide=Current.Kind==EKind::Establishing || Current.Kind==EKind::Result;
    const double U=EditorialMoveEnvelope(float(Progress),bQuickShot,bWide,bClose)*
        FMath::Clamp(Amount,0.f,1.f);
    const double Depth=bClose?340.:TargetPose.Radius;
    const double Sign=((Current.Key>>32)&1u)?1.:-1.;
    const FVector Eye=CameraLocation(TargetPose);
    const FVector Forward=TargetPose.Look.Vector();
    if(Current.bContactFrame)
    {
        // The near soldier is the pivot. Using the midpoint or the radius
        // of a map camera here would sweep him off screen on a long lane.
        const FVector Right=FRotator(0.,TargetPose.Look.Yaw+90.,0.).Vector();
        const FVector Camera=Eye+Right*(Current.ContactTravel*U);
        const FRotator Pan=(Eye+Forward*TargetPose.Radius-Camera).Rotation();
        return PlaceLens(TargetPose,Camera,FVector(Pan.Pitch,Pan.Yaw,TargetPose.FOV));
    }
    if(Current.bFireLane)
    {
        // Reveal a little more of the street above cover. Tilt about a point
        // downrange rather than following the shooter's vertical animation.
        const FVector Move=Current.LaneMove*U;
        const FRotator Look=(Forward*840.-Move).Rotation();
        return PlaceLens(TargetPose,Eye+Move,FVector(Look.Pitch,Look.Yaw,TargetPose.FOV));
    }
    const bool bPush=Current.Intent==EIntent::Anticipate || Current.Intent==EIntent::Act ||
        Current.Kind==EKind::OverShoulder || bQuickShot;
    if(bPush)
    {
        const double Travel=Current.Kind==EKind::Ordnance?6.:bQuickShot?11.:Depth*(bPortrait?.141:.088);
        return PlaceLens(TargetPose,Eye+Forward*(Travel*U),LensAngles(TargetPose));
    }
    const double Span=bWide?.125:bClose?.205:.118;
    const FVector Right=FRotator(0.,TargetPose.Look.Yaw+90.,0.).Vector();
    const FVector Camera=Eye+Right*(Sign*Depth*Span*U);
    const FRotator Pan=(Eye+Forward*Depth-Camera).Rotation();
    return PlaceLens(TargetPose,Camera,FVector(Pan.Pitch,Pan.Yaw,TargetPose.FOV));
}
