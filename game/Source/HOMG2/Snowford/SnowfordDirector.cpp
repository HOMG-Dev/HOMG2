#include "Snowford/SnowfordDirector.h"

#include "Snowford/SnowfordMode.h"
#include "Snowford/SnowfordCamera.h"
#include "Combat/CombatBattle.h"
#include "Combat/CombatTypes.h"
#include "Combat/CombatOrdnance.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#if WITH_EDITOR
#include "UnrealClient.h"
#endif

namespace
{
using EShot=ESnowfordDirectorShot;
using EAction=ECombatAction;

constexpr float PreparationCheckInterval=.075f;
constexpr float MinimumPreparationLead=.28f;
constexpr int32 MaximumQuickShots=3;
constexpr double QuickSequenceLimit=5.0;
constexpr double QuickSequenceCooldown=18.0;
constexpr double MacroMinimumInterval=30.0;
constexpr float CompositionGraceSeconds=.72f;
constexpr float MaximumLocalChapterHop=6800.f;

bool IsDetail(EShot Kind)
{
    return Kind==EShot::Tactical || Kind==EShot::Micro || Kind==EShot::OverShoulder;
}

uint64 MakeKey(EShot Kind,int32 A=INDEX_NONE,int32 B=INDEX_NONE,int32 Extra=0)
{
    const uint64 K=uint64(static_cast<uint8>(Kind)+1);
    const uint64 X=uint64(uint32(A+2))&0xffffu;
    const uint64 Y=uint64(uint32(B+2))&0xffffu;
    const uint64 Z=uint64(uint32(Extra))&0xffffu;
    return (K<<56)|(X<<32)|(Y<<16)|Z;
}

uint64 OrdnanceKey(int32 Owner,ECombatPayload Kind,float StoryStamp)
{
    return MakeKey(EShot::Ordnance,Owner,int32(Kind)+20,FMath::RoundToInt(StoryStamp*10.f));
}

int32 FindNearestEnemy(const ACombatBattleSimulation& Battle,int32 Id,FVector Point,double MaxRange=10000.)
{
    if(!Battle.Units.IsValidIndex(Id))return INDEX_NONE;
    const int32 Team=Battle.Units[Id].Team;
    int32 Best=INDEX_NONE;
    double Distance=FMath::Square(MaxRange);
    for(const auto& Other:Battle.Units)
    {
        if(!Other.Active() || Other.Team==Team)continue;
        const double D=FVector::DistSquared2D(Other.Foot,Point);
        if(D<Distance){Distance=D;Best=Other.Id;}
    }
    return Best;
}

FVector AverageUnits(const ACombatBattleSimulation& Battle,bool bIncludeInactive=false)
{
    FVector Sum=FVector::ZeroVector;
    int32 Count=0;
    for(const auto& F:Battle.Units)
    {
        if(!bIncludeInactive && !F.Active())continue;
        Sum+=F.Foot;
        ++Count;
    }
    return Count?Sum/double(Count):Battle.Zones[0].Center;
}

float SpreadUnits(const ACombatBattleSimulation& Battle,const FVector& Center)
{
    float Spread=0.f;
    for(const auto& F:Battle.Units)
        if(F.Active())Spread=FMath::Max(Spread,FVector::Dist2D(F.Foot,Center));
    return Spread;
}
}

void FSnowfordDirector::Reset(double Now)
{
    bActive=false;
    bHasShot=false;
    bTransitioning=false;
    LastPlayerActivity=Now;
    LastDecision=Now;
    LastCut=Now-100.;
    ShotStarted=Now;
    LastMacro=Now-100.;
    LastDetail=LastShoulder=LocalStarted=Now;
    LastPreparationCheck=LastPreparation=LastRelease=Now-100.;
    NextQuickSequence=QuickSequenceStarted=Now;
    QuickShotCount=0;
    bQuickShot=bSawRelease=false;
    MacroViewIndex=0;
    TransitionElapsed=0.f;
    TransitionDuration=.8f;
    OrbitSeconds=0.f;
    ShotMotionDuration=10.f;
    RhythmIntensity=0.f;
    RhythmBudget=0.f;
    RhythmTrend=0.f;
    LastPlayerFocus=FVector::ZeroVector;
    LocalAnchor=FVector::ZeroVector;
    bHasLocalAnchor=false;
    Current=FCandidate();
    StartPose=FSnowfordDirectorPose();
    TargetPose=FSnowfordDirectorPose();
    DesiredPose=FSnowfordDirectorPose();
    MotionAmount=1.f;
    FollowSpeedBudget=0.f;
    LostCompositionSeconds=0.f;
    LastCompositionRecovery=Now-100.;
    CompositionRecoveryCount=0;
    bCameraTraceInitialized=false;
    bCameraTraceCut=false;
    TraceShotIndex=0;
    ShoulderYawOffset=0.;
    RocketFlightSide=1.f;
    RocketFlightHeight=420.f;
    bOrbitWide=false;
    TacticalLockUntil=Now;
    Transition=ESnowfordDirectorTransition::Smooth;
    bProjectileHandoff=false;
    ProjectileHandoffElapsed=0.f;
    ProjectileHandoffDuration=.18f;
    ProjectileHandoffStart=FSnowfordDirectorPose();
    ProjectileHandoffTarget=FSnowfordDirectorPose();
    bProjectileReframe=false;
    ProjectileReframeElapsed=0.f;
    ProjectileReframeDuration=.28f;
    ProjectileReframeStart=FSnowfordDirectorPose();
    ProjectileReframeTarget=FSnowfordDirectorPose();
    bPresentedProjectile=false;
    PresentedProjectile=FVector::ZeroVector;
    ProjectileOcclusionSeconds=0.f;
    ProjectileReframeCount=0;
    History.Reset();
}

void FSnowfordDirector::MarkPlayerActivity(double Now)
{
    LastPlayerActivity=Now;
    bActive=false;
    bHasShot=false;
    bTransitioning=false;
    bCameraTraceInitialized=false;
    bProjectileHandoff=false;
    bProjectileReframe=false;
    bPresentedProjectile=false;
    ProjectileOcclusionSeconds=0.f;
    if(bQuickShot)EndQuickSequence(Now);
    OrbitSeconds=0.f;
}

FSnowfordDirectorDebug FSnowfordDirector::DescribeShot() const
{
    FSnowfordDirectorDebug D;
    if(!bActive || !bHasShot)return D;
    D.Primary=Current.Primary;
    D.Secondary=Current.Secondary;
    D.QuickIndex=bQuickShot?QuickShotCount:0;
    D.bTransitioning=bTransitioning;
    switch(Current.Kind)
    {
        case EShot::Establishing:
            D.Scene=TEXT("战场全景");D.Move=TEXT("高位环绕，交代双方分布");break;
        case EShot::Tactical:
            D.Scene=TEXT("战术中景");D.Move=TEXT("跟拍战术机动");break;
        case EShot::Micro:
            D.Scene=Current.bSingleSubject?TEXT("单兵特写"):TEXT("双人交火");
            D.Move=Current.bSingleSubject?TEXT("跟随人物，缓慢推近"):TEXT("弧线推近交火双方");break;
        case EShot::OverShoulder:
            D.Scene=TEXT("越肩交火");D.Move=TEXT("从射手肩后跟拍");break;
        case EShot::Rescue:
            D.Scene=TEXT("战地救援");D.Move=TEXT("推近救援现场");
            D.PrimaryRole=TEXT("救援");D.SecondaryRole=TEXT("伤员");break;
        case EShot::Result:
            D.Scene=TEXT("战斗结束");D.Move=TEXT("环绕战场，展示战果");break;
        case EShot::Ordnance:
            D.Scene=Current.bRocket?TEXT("RPG 发射"):TEXT("手雷投掷");
            D.PrimaryRole=Current.bRocket?TEXT("射手"):TEXT("投手");
            D.SecondaryRole=Current.Stage==3 && !Current.bFollowedLaunch?TEXT("附近"):TEXT("目标");
            if(Current.Stage==1)
                D.Move=bSawRelease?TEXT("已出手，保留动作收尾"):
                    Current.bRocket?TEXT("举筒瞄准，等待发射"):TEXT("扬臂准备，等待出手");
            else if(Current.Stage==2)
                D.Move=Current.bRocket?TEXT("近距跟拍火箭飞向落点"):TEXT("跟随手雷移向落点");
            else D.Move=Current.bImpactSubject?TEXT("跟进爆炸与受击者"):TEXT("展示爆炸与落点");
            break;
    }
    if(bTransitioning)
    {
        using EMove=ESnowfordDirectorTransition;
        switch(Transition)
        {
            case EMove::Smooth:D.Move=TEXT("平滑移入");break;
            case EMove::Pan:D.Move=TEXT("摇摄转向");break;
            case EMove::Truck:D.Move=TEXT("横向跟移");break;
            case EMove::Crane:D.Move=TargetPose.EyeHeight>StartPose.EyeHeight?
                TEXT("升高拉远"):TEXT("下降推近");break;
            case EMove::OrbitArc:D.Move=TEXT("弧线绕行");break;
            case EMove::ActionMatch:D.Move=TEXT("衔接动作");break;
            case EMove::HardCut:break;
        }
    }
    return D;
}

float FSnowfordDirector::Ease(float T)
{
    T=FMath::Clamp(T,0.f,1.f);
    return T*T*T*(T*(T*6.f-15.f)+10.f);
}

float FSnowfordDirector::AngleDistance(float A,float B)
{
    return FMath::Abs(FRotator::NormalizeAxis(A-B));
}

float FSnowfordDirector::ShotMinimumHold(ESnowfordDirectorShot Kind,float Intensity)
{
    switch(Kind)
    {
        case ESnowfordDirectorShot::Establishing:return FMath::Lerp(5.4f,3.8f,FMath::Clamp(Intensity,0.f,1.f));
        case ESnowfordDirectorShot::Tactical:return 6.0f;
        case ESnowfordDirectorShot::Micro:return 5.0f;
        case ESnowfordDirectorShot::Ordnance:return 2.0f;
        case ESnowfordDirectorShot::Rescue:return 4.0f;
        case ESnowfordDirectorShot::Result:return 12.0f;
        case ESnowfordDirectorShot::OverShoulder:return 4.0f;
        default:return 4.f;
    }
}

float FSnowfordDirector::ShotMaximumHold(ESnowfordDirectorShot Kind,float Intensity)
{
    switch(Kind)
    {
        case ESnowfordDirectorShot::Establishing:return FMath::Lerp(7.4f,5.4f,FMath::Clamp(Intensity,0.f,1.f));
        case ESnowfordDirectorShot::Tactical:return 12.0f;
        case ESnowfordDirectorShot::Micro:return 12.0f;
        case ESnowfordDirectorShot::Ordnance:return 2.8f;
        case ESnowfordDirectorShot::Rescue:return 6.0f;
        case ESnowfordDirectorShot::Result:return 30.f;
        case ESnowfordDirectorShot::OverShoulder:return 8.0f;
        default:return 7.f;
    }
}

float FSnowfordDirector::ShotTransitionSeconds(ESnowfordDirectorShot Kind,float Distance)
{
    // Ease() reaches 1.875 times the average speed. Keep visible transfers
    // below roughly 3.4 m/s at their peak.
    const float Speed=Kind==ESnowfordDirectorShot::Establishing?2300.f:1800.f;
    const float Base=Distance/Speed;
    const float Minimum=Kind==ESnowfordDirectorShot::Establishing?1.35f:1.15f;
    // Ease() peaks at 1.875 times the average speed. A wide transfer needs
    // enough time to keep that peak comfortable, otherwise the five second
    // cap turns a distant establishing move into a visible rush.
    const float Maximum=Kind==ESnowfordDirectorShot::Establishing?9.0f:4.2f;
    return FMath::Clamp(Base,Minimum,Maximum);
}

bool FSnowfordDirector::SameSubject(const FCandidate& A,const FCandidate& B)
{
    if(A.Kind==ESnowfordDirectorShot::Tactical && B.Kind==A.Kind)
        return A.Primary==B.Primary && A.Secondary==B.Secondary;
    return A.Key==B.Key;
}

bool FSnowfordDirector::IsMajorInterrupt(const FCandidate& Candidate)
{
    return Candidate.Kind==ESnowfordDirectorShot::Result ||
        (Candidate.Kind==ESnowfordDirectorShot::Rescue && Candidate.bUrgent &&
         Candidate.Score>=94.f) ||
        (Candidate.Kind==ESnowfordDirectorShot::Ordnance && Candidate.Stage==3 &&
         Candidate.Score>=108.f);
}

FVector FSnowfordDirector::CameraLocation(const FSnowfordDirectorPose& Pose)
{
    const double Horizontal=FMath::Sqrt(FMath::Max(0.,FMath::Square(Pose.Radius)-
        FMath::Square(Pose.EyeHeight)));
    return Pose.Pivot-FRotator(0.,Pose.Look.Yaw,0.).Vector()*Horizontal+
        FVector(0,0,Pose.EyeHeight);
}

FSnowfordDirectorPose FSnowfordDirector::PoseFromCameraAndFocus(const FVector& Camera,
    const FVector& Focus,float FOV)
{
    FSnowfordDirectorPose Pose;
    Pose.Pivot=Focus;
    Pose.EyeHeight=FMath::Clamp(Camera.Z-Focus.Z,SnowfordCamera::Minimum,SnowfordCamera::Maximum);
    const FVector ToFocus=Focus-Camera;
    const FVector Flat(ToFocus.X,ToFocus.Y,0.);
    const double Horizontal=FMath::Max(1.,Flat.Size());
    Pose.Radius=FMath::Sqrt(Horizontal*Horizontal+FMath::Square(Pose.EyeHeight));
    Pose.Look=FRotator(-FMath::RadiansToDegrees(FMath::Atan2(Pose.EyeHeight,Horizontal)),
        Flat.Rotation().Yaw,0.);
    Pose.FOV=FOV;
    return Pose;
}

FSnowfordDirectorPose FSnowfordDirector::MakePose(ASnowfordController& Controller,
    ESnowfordDirectorShot Kind,const FVector& InFocus,const FVector& Secondary,
    uint64 Key,int32 /*Storey*/) const
{
    FSnowfordDirectorPose Pose;
    const FVector Focus=InFocus;

    double Height=12000.;
    float FOV=60.f;
    FVector ViewFocus=Focus;
    switch(Kind)
    {
        case ESnowfordDirectorShot::Tactical:Height=3400.;FOV=55.f;break;
        case ESnowfordDirectorShot::Micro:Height=1250.;FOV=52.f;break;
        case ESnowfordDirectorShot::Ordnance:Height=3400.;FOV=57.f;break;
        case ESnowfordDirectorShot::Rescue:Height=3100.;FOV=56.f;break;
        case ESnowfordDirectorShot::Result:Height=12500.;FOV=60.f;break;
        case ESnowfordDirectorShot::OverShoulder:Height=SnowfordCamera::Minimum;FOV=70.f;break;
        default:Height=15500.;FOV=62.f;break;
    }

    const bool bHasSecondary=FVector::DistSquared2D(Focus,Secondary)>400. &&
        (!Secondary.IsZero() || Kind==ESnowfordDirectorShot::OverShoulder ||
         Kind==ESnowfordDirectorShot::Tactical || Kind==ESnowfordDirectorShot::Micro);
    FVector CameraXY=FVector::ZeroVector;
    double Horizontal=Height*1.7;
    if(bHasSecondary)
    {
        const FVector Axis=(Secondary-Focus).GetSafeNormal2D();
        const FVector Side=FVector(-Axis.Y,Axis.X,0.);
        const double Span=FMath::Clamp(FVector::Dist2D(Focus,Secondary),420.,5200.);
        if(Kind==ESnowfordDirectorShot::OverShoulder)
        {
            Horizontal=640.;
            CameraXY=Focus-Axis*520.+Side*180.;
            ViewFocus=Focus+Axis*FMath::Clamp(Span*.26,180.,650.);
        }
        else Horizontal=Kind==ESnowfordDirectorShot::Micro?FMath::Max(900.,Span*1.15):
            Kind==ESnowfordDirectorShot::Tactical?FMath::Max(2300.,Span*1.35):
            Kind==ESnowfordDirectorShot::Ordnance?FMath::Max(2400.,Span*1.42):
            FMath::Max(3600.,Span*1.72);
        if(Kind!=ESnowfordDirectorShot::OverShoulder)
        {
            const double Sign=(Key&1u)?1.:-1.;
            CameraXY=Focus+Side*(Horizontal*.82*Sign)-Axis*(Horizontal*.23);
        }
    }
    else
    {
        const FVector View=FRotator(0.,Controller.Look.Yaw,0.).Vector().GetSafeNormal2D();
        CameraXY=Focus-View*Horizontal;
    }

    const FVector ToFocus=ViewFocus-FVector(CameraXY.X,CameraXY.Y,Focus.Z+Height);
    const FVector ToFocus2D=FVector(ToFocus.X,ToFocus.Y,0.);
    Horizontal=FMath::Max(300.,ToFocus2D.Size());
    const FVector View=ToFocus2D.GetSafeNormal2D();
    Pose.Pivot=ViewFocus;
    Pose.EyeHeight=Height;
    Pose.Radius=FMath::Sqrt(Horizontal*Horizontal+Height*Height);
    Pose.Look=FRotator(-FMath::RadiansToDegrees(FMath::Atan2(Height,Horizontal)),
        View.Rotation().Yaw,0.);
    Pose.FOV=FOV;
    return Pose;
}

FSnowfordDirectorPose FSnowfordDirector::MakeShoulderPose(const FCombatFighter& Shooter,
    const FCombatFighter& Opponent,uint64 Key)
{
    FVector Axis=(Opponent.Foot-Shooter.Foot).GetSafeNormal2D();
    if(Axis.IsNearlyZero())Axis=FVector::ForwardVector;
    const FVector Side(-Axis.Y,Axis.X,0.);
    const double Sign=(((Key>>32)^(Key>>16))&1u?1.:-1.)*(Shooter.Id<Opponent.Id?1.:-1.);
    const FVector Camera=Shooter.Foot-Axis*310.+Side*(Sign*127.)+FVector(0,0,Shooter.HeadHeight()+52.);
    const FVector Shoulder=Shooter.Foot+FVector(0,0,Shooter.HeadHeight()*.78);
    const FVector Target=Opponent.Foot+FVector(0,0,Opponent.HeadHeight());
    const FRotator Look=((Target-Camera).GetSafeNormal()*.58+(Shoulder-Camera).GetSafeNormal()*.42).Rotation();
    constexpr double Height=SnowfordCamera::Minimum;
    constexpr double Horizontal=510.;
    return {Camera+FRotator(0.,Look.Yaw,0.).Vector()*Horizontal-FVector(0,0,Height),
        Look,Height,FMath::Sqrt(Horizontal*Horizontal+Height*Height),68.f};
}

FSnowfordDirectorPose FSnowfordDirector::MakeRocketLaunchPose(const FCombatFighter& Shooter,
    const FVector& Target,uint64 Key)
{
    // Keep the launcher and the real landing sector in one over-shoulder
    // composition.  The projectile can then leave the muzzle without a
    // second camera cut.
    FVector Axis=(Target-Shooter.Foot).GetSafeNormal2D();
    if(Axis.IsNearlyZero())Axis=FVector::ForwardVector;
    const FVector Side(-Axis.Y,Axis.X,0.);
    const double Sign=(((Key>>32)^(Key>>16)^(uint64(Shooter.Id)))&1u)?1.:-1.;
    const FVector Camera=Shooter.Foot-Axis*420.+Side*(Sign*145.)+
        FVector(0,0,Shooter.HeadHeight()+84.);
    const FVector Shoulder=Shooter.Foot+FVector(0,0,Shooter.HeadHeight()*.76);
    const FVector Aim=Target+FVector(0,0,Shooter.HeadHeight()*.72);
    const FRotator Look=((Aim-Camera).GetSafeNormal()*.64+
        (Shoulder-Camera).GetSafeNormal()*.36).Rotation();
    constexpr double Height=SnowfordCamera::Minimum;
    constexpr double Horizontal=620.;
    return {Camera+FRotator(0.,Look.Yaw,0.).Vector()*Horizontal-FVector(0,0,Height),
        Look,Height,FMath::Sqrt(Horizontal*Horizontal+Height*Height),64.f};
}

FSnowfordDirectorPose FSnowfordDirector::MakeRocketFlightPose(const FVector& Start,
    const FVector& End,const FVector& Rocket,float SideSign,float HeightOffset)
{
    FVector Axis=(End-Start).GetSafeNormal2D();
    if(Axis.IsNearlyZero())Axis=FVector::ForwardVector;
    const FVector Side(-Axis.Y,Axis.X,0.);
    // The shoulder shot records the launch. A short, action-matched chase cut
    // then puts the real rocket large enough in frame to read its flight. The
    // lens stays beside and above it, so the street remains visible below.
    const FVector Camera=Rocket-Axis*780.+Side*(FMath::Sign(SideSign)*170.)+
        FVector(0,0,HeightOffset);
    const FVector LookAt=Rocket+Axis*180.+FVector(0,0,75.);
    return PoseFromCameraAndFocus(Camera,LookAt,55.f);
}

FSnowfordDirectorPose FSnowfordDirector::MakeGrenadeFlightPose(const FVector& Start,
    const FVector& End,const FVector& Grenade,float SideSign,float HeightOffset)
{
    FVector Axis=(End-Start).GetSafeNormal2D();
    if(Axis.IsNearlyZero())Axis=FVector::ForwardVector;
    const FVector Side(-Axis.Y,Axis.X,0.);
    // A grenade follows a short ballistic arc. Keep the lens beside its line
    // and aim slightly ahead so the flight and landing sector read together.
    const FVector Camera=Grenade-Axis*520.+Side*(FMath::Sign(SideSign)*230.)+
        FVector(0,0,HeightOffset);
    const FVector LookAt=Grenade+Axis*120.+FVector(0,0,55.);
    return PoseFromCameraAndFocus(Camera,LookAt,52.f);
}

FSnowfordDirectorPose FSnowfordDirector::MakeGrenadeThrowPose(const FCombatFighter& Thrower,
    const FVector& Target,uint64 Key)
{
    // A grenade needs a readable wind-up. Put the lens just behind the
    // thrower, keep the throwing arm in the foreground, and leave the target
    // sector inside the same frame so the audience can follow the intention.
    FVector Axis=(Target-Thrower.Foot).GetSafeNormal2D();
    if(Axis.IsNearlyZero())Axis=FVector::ForwardVector;
    const FVector Side(-Axis.Y,Axis.X,0.);
    const double Sign=((Key>>32)&1u)?1.:-1.;
    const FVector Camera=Thrower.Foot-Axis*330.+Side*(Sign*175.)+
        FVector(0,0,Thrower.HeadHeight()+42.);
    const FVector Shoulder=Thrower.Foot+FVector(0,0,Thrower.HeadHeight()*.72);
    const FVector TargetPoint=Target+FVector(0,0,105.);
    const FRotator Look=((TargetPoint-Camera).GetSafeNormal()*.70+
        (Shoulder-Camera).GetSafeNormal()*.30).Rotation();
    constexpr double Height=SnowfordCamera::Minimum;
    constexpr double Horizontal=560.;
    return {Camera+FRotator(0.,Look.Yaw,0.).Vector()*Horizontal-FVector(0,0,Height),
        Look,Height,FMath::Sqrt(Horizontal*Horizontal+Height*Height),54.f};
}

FSnowfordDirectorPose FSnowfordDirector::MakeSubjectPose(const ASnowfordController& Controller,
    const FVector& Foot,const FVector& Aim,double HeadHeight,uint64 Key,bool bPreparation) const
{
    FVector Axis=(Aim-Foot).GetSafeNormal2D();
    if(Axis.IsNearlyZero())Axis=FRotator(0.,Controller.Look.Yaw,0.).Vector();
    const FVector Side(-Axis.Y,Axis.X,0.);
    double Sign=((Key>>32)&1u)?1.:-1.;
    if(IsDetail(Current.Kind) && !bPreparation)
    {
        const double ExistingSide=FVector::DotProduct(CameraLocation(DesiredPose)-Foot,Side);
        if(FMath::Abs(ExistingSide)>60.)Sign=ExistingSide>0.?1.:-1.;
    }
    const FVector Pivot=Foot+Axis*(bPreparation?75.:35.);
    const FVector Camera=Foot+Side*Sign*(bPreparation?405.:335.)-
        Axis*(bPreparation?215.:145.)+FVector(0,0,HeadHeight+58.);
    // The rig has a minimum boom height. Lower the virtual pivot to keep
    // the actual lens close to eye level instead of looking down on helmets.
    const FVector Base(Pivot.X,Pivot.Y,Camera.Z-SnowfordCamera::Minimum);
    FSnowfordDirectorPose Pose=PoseFromCameraAndFocus(Camera,Base,bPreparation?47.f:43.f);
    Pose.Look.Pitch=(Pivot+FVector(0,0,HeadHeight*.70)-Camera).Rotation().Pitch;
    return Pose;
}

FSnowfordDirectorPose FSnowfordDirector::MakeSubjectRelationshipPose(
    const FCombatFighter& Subject,const FCombatFighter& Opponent,uint64 Key) const
{
    // This is a shoulder composition with enough of the opponent left in the
    // frame to explain the exchange. It also stays on the existing side of
    // the action line while the subject moves, which avoids the wall-facing
    // portrait that the old single-subject pose often produced.
    FVector Axis=(Opponent.Foot-Subject.Foot).GetSafeNormal2D();
    if(Axis.IsNearlyZero())Axis=FVector::ForwardVector;
    const FVector Side(-Axis.Y,Axis.X,0.);
    double Sign=((Key>>32)&1u)?1.:-1.;
    const double ExistingSide=FVector::DotProduct(CameraLocation(DesiredPose)-Subject.Foot,Side);
    if(FMath::Abs(ExistingSide)>60.)Sign=ExistingSide>0.?1.:-1.;
    const FVector Camera=Subject.Foot-Axis*275.+Side*(Sign*185.)+
        FVector(0,0,Subject.HeadHeight()+48.);
    const FVector Shoulder=Subject.Foot+FVector(0,0,Subject.HeadHeight()*.70);
    const FVector OpponentChest=Opponent.Foot+FVector(0,0,Opponent.HeadHeight()*.78);
    const FRotator Look=((OpponentChest-Camera).GetSafeNormal()*.72+
        (Shoulder-Camera).GetSafeNormal()*.28).Rotation();
    constexpr double Height=SnowfordCamera::Minimum;
    constexpr double Horizontal=540.;
    return {Camera+FRotator(0.,Look.Yaw,0.).Vector()*Horizontal-FVector(0,0,Height),
        Look,Height,FMath::Sqrt(Horizontal*Horizontal+Height*Height),56.f};
}

FSnowfordDirector::FCandidate FSnowfordDirector::MakeCandidate(
    ASnowfordController& Controller,ACombatBattleSimulation& Battle,
    ESnowfordDirectorShot Kind,float Score,uint64 Key,const FVector& Focus,
    const FVector& Secondary,int32 Primary,int32 SecondaryId,bool bUrgent,
    float PredictedSeconds,bool bSingleSubject,uint8 Stage) const
{
    FCandidate C;
    C.Kind=Kind;
    C.Stage=Stage;
    C.bSingleSubject=bSingleSubject;
    C.Key=Key;
    C.Score=Score;
    C.PredictedSeconds=PredictedSeconds;
    C.bUrgent=bUrgent;
    C.Primary=Primary;
    C.Secondary=SecondaryId;
    C.Focus=Focus;
    C.SecondaryFocus=Secondary;
    C.Storey=Battle.IsInside(0,Focus)?1:0;
    if(SecondaryId!=INDEX_NONE)C.Storey=Battle.IsInside(0,Secondary)?1:C.Storey;
    if(bSingleSubject && Battle.Units.IsValidIndex(Primary))
    {
        const bool bHasOpponent=Battle.Units.IsValidIndex(SecondaryId) &&
            Battle.Units[SecondaryId].Active() &&
            Battle.Units[SecondaryId].Team!=Battle.Units[Primary].Team;
        // Relationship shots are framed around the pair. Keep that same
        // midpoint as the tracking baseline, otherwise the first follow tick
        // incorrectly interprets the opponent's initial offset as movement.
        if(bHasOpponent)C.Focus=(Focus+Secondary)*.5;
        C.Pose=bHasOpponent?
            MakeSubjectRelationshipPose(Battle.Units[Primary],Battle.Units[SecondaryId],Key):
            MakeSubjectPose(Controller,Focus,Secondary,Battle.Units[Primary].HeadHeight(),Key,Stage==1);
    }
    else
        C.Pose=MakePose(Controller,Kind,Focus,Secondary,Key,C.Storey);

    if(Kind==EShot::Ordnance && Stage==1 && Battle.Units.IsValidIndex(Primary))
        C.Pose=MakeGrenadeThrowPose(Battle.Units[Primary],Secondary,Key);

    if(Kind==EShot::OverShoulder && Battle.Units.IsValidIndex(Primary) &&
        Battle.Units.IsValidIndex(SecondaryId))
        C.Pose=MakeShoulderPose(Battle.Units[Primary],Battle.Units[SecondaryId],Key);

    const bool bSubjectRelationship=bSingleSubject && Battle.Units.IsValidIndex(Primary) &&
        Battle.Units.IsValidIndex(SecondaryId) && Battle.Units[Primary].Active() &&
        Battle.Units[SecondaryId].Active() &&
        Battle.Units[Primary].Team!=Battle.Units[SecondaryId].Team;
    const int32 DesiredVisible=bSubjectRelationship?3:
        ((bSingleSubject || Kind==EShot::OverShoulder)?1:2);
    auto SelectVisiblePose=[&](auto&& CountVisible)
    {
        static constexpr float YawOffsets[]={0.f,22.f,-22.f,45.f,-45.f,68.f,-68.f,
            92.f,-92.f,130.f,-130.f,180.f};
        int32 BestCount=-1;
        float BestOffset=FLT_MAX;
        float BestFraming=-FLT_MAX;
        FSnowfordDirectorPose BestPose=C.Pose;
        int32 Width=0,Height=0;
        Controller.GetViewportSize(Width,Height);
        const double Aspect=Width>0 && Height>0?double(Width)/double(Height):16./9.;
        auto CenterScore=[&](const FSnowfordDirectorPose& Pose,const FVector& Point,double WantedX)
        {
            const FVector Camera=CameraLocation(Pose);
            const FVector Local=Pose.Look.UnrotateVector(Point-Camera);
            if(Local.X<=1.)return -100.f;
            const double HalfWidth=Local.X*FMath::Tan(FMath::DegreesToRadians(double(Pose.FOV)*.5));
            const double HalfHeight=HalfWidth/Aspect;
            const double X=Local.Y/FMath::Max(1.,HalfWidth);
            const double Y=Local.Z/FMath::Max(1.,HalfHeight);
            return -float(FMath::Square(X-WantedX)+.65*FMath::Square(Y+.04));
        };
        for(const float Offset:YawOffsets)
        {
            FSnowfordDirectorPose TestPose=C.Pose;
            // Rotating much farther puts an over-shoulder camera in front of its shooter.
            if(Kind==ESnowfordDirectorShot::OverShoulder && FMath::Abs(Offset)>45.f)break;
            TestPose.Look.Yaw=FRotator::NormalizeAxis(TestPose.Look.Yaw+Offset);
            if(!CameraHasGroundClearance(Controller,CameraLocation(TestPose)))continue;
            const int32 Visible=CountVisible(TestPose);
            float Framing=0.f;
            if(Battle.Units.IsValidIndex(Primary))
            {
                const auto& Main=Battle.Units[Primary];
                Framing+=CenterScore(TestPose,
                    Main.Foot+FVector(0,0,Main.HeadHeight()*.72),
                    Kind==EShot::OverShoulder || bSubjectRelationship?-.24:0.);
            }
            if(Battle.Units.IsValidIndex(SecondaryId))
            {
                const auto& Other=Battle.Units[SecondaryId];
                Framing+=.8f*CenterScore(TestPose,
                    Other.Foot+FVector(0,0,Other.Active()?Other.HeadHeight()*.72:55.),
                    Kind==EShot::OverShoulder || bSubjectRelationship?.24:0.);
            }
            else if(Kind==EShot::Ordnance && Stage==1 && !Secondary.IsNearlyZero())
                Framing+=.38f*CenterScore(TestPose,Secondary+FVector(0,0,85.),.30);
            if(Visible>BestCount || (Visible==BestCount &&
                (Framing>BestFraming+.001f ||
                 (FMath::Abs(Framing-BestFraming)<=.001f && FMath::Abs(Offset)<BestOffset))))
            {
                BestCount=Visible;
                BestOffset=FMath::Abs(Offset);
                BestFraming=Framing;
                BestPose=TestPose;
            }
        }
        C.Pose=BestPose;
        return BestCount;
    };

    // Close shots require actual visible people. A location or a stale event
    // marker alone is not a subject for the camera.
    if(bSingleSubject)
    {
        C.bValid=Battle.Units.IsValidIndex(Primary) && Battle.Units[Primary].Active() &&
            SelectVisiblePose([&](const FSnowfordDirectorPose& Pose)
            {
                const auto& Subject=Battle.Units[Primary];
                const FVector Chest=Subject.Foot+FVector(0,0,Subject.HeadHeight()*.69);
                int32 Visible=int32(SubjectVisible(Controller,Battle,Pose,Chest))*2;
                if(Battle.Units.IsValidIndex(SecondaryId) &&
                   Battle.Units[SecondaryId].Active() &&
                   Battle.Units[SecondaryId].Team!=Subject.Team)
                    Visible+=int32(SubjectVisible(Controller,Battle,Pose,
                        Battle.Units[SecondaryId].Foot+
                        FVector(0,0,Battle.Units[SecondaryId].HeadHeight()*.76)));
                return Visible;
            })>=2;
    }
    else if(Kind==ESnowfordDirectorShot::Micro || Kind==ESnowfordDirectorShot::Tactical ||
       Kind==ESnowfordDirectorShot::OverShoulder)
    {
        if(!Battle.Units.IsValidIndex(Primary) || !Battle.Units.IsValidIndex(SecondaryId) ||
           !Battle.Units[Primary].Active() || !Battle.Units[SecondaryId].Active() ||
           Battle.Units[Primary].Team==Battle.Units[SecondaryId].Team)
            C.bValid=false;
        else
        {
            const auto& A=Battle.Units[Primary];
            const auto& B=Battle.Units[SecondaryId];
            const int32 VisibleCount=SelectVisiblePose([&](const FSnowfordDirectorPose& Pose)
            {
                const bool bAVisible=SubjectVisible(Controller,Battle,Pose,
                    A.Foot+FVector(0,0,A.HeadHeight()));
                const bool bBVisible=SubjectVisible(Controller,Battle,Pose,
                    B.Foot+FVector(0,0,B.HeadHeight()));
                if(Kind==ESnowfordDirectorShot::Micro && bAVisible)
                {
                    const bool bImmediateAction=(A.Firing() && Battle.Time-A.LastShot<.85f) ||
                        Battle.Time-A.LastShot<.85f ||
                        Battle.Time-A.LastIncoming<.85f ||
                        Battle.Time-A.LastHit<1.0f ||
                        (A.Action==EAction::Aim && Battle.Time-A.AimFrom<.60f);
                    // Prefer a clean two-person frame over a portrait when both
                    // compositions are possible. A fresh action may carry a
                    // single visible participant briefly.
                    return bBVisible?2:int32(bImmediateAction);
                }
                return Kind==EShot::OverShoulder?
                    int32(bBVisible && (bAVisible || SubjectVisible(Controller,Battle,Pose,
                        A.Foot+FVector(0,0,A.HeadHeight()*.65)))):int32(bAVisible)+int32(bBVisible);
            });
            C.bValid=VisibleCount>=(Kind==ESnowfordDirectorShot::OverShoulder?1:2) ||
                (Kind==ESnowfordDirectorShot::Micro && VisibleCount==1);
        }
    }
    else if(Kind==ESnowfordDirectorShot::Rescue)
    {
        C.bValid=Battle.Units.IsValidIndex(Primary) && Battle.Units.IsValidIndex(SecondaryId) &&
            Battle.Units[Primary].Active() && !Battle.Units[SecondaryId].Active() &&
            !Battle.Units[SecondaryId].bDead &&
            (Battle.Units[Primary].Action==EAction::Rescue || Battle.Units[Primary].Action==EAction::Drag);
        if(C.bValid)
        {
            const int32 VisibleCount=SelectVisiblePose([&](const FSnowfordDirectorPose& Pose)
            {
                return int32(SubjectVisible(Controller,Battle,Pose,
                    Battle.Units[Primary].Foot+FVector(0,0,Battle.Units[Primary].HeadHeight())))+
                    int32(SubjectVisible(Controller,Battle,Pose,Battle.Units[SecondaryId].Foot+FVector(0,0,55.)));
            });
            C.bValid=VisibleCount>0;
            if(VisibleCount==1)C.Score-=8.f;
        }
    }
    else if(Kind==ESnowfordDirectorShot::Ordnance)
    {
        C.bImpactSubject=Stage==3 && SecondaryId!=INDEX_NONE;
        C.bValid=SelectVisiblePose([&](const FSnowfordDirectorPose& Pose)
        {
            return int32(ShotCompositionVisible(Controller,Battle,C,Pose))*2;
        })>0;
        if(C.bValid && C.Stage==3 && C.bImpactSubject &&
           Battle.Units.IsValidIndex(C.Secondary) && Battle.Units[C.Secondary].Active())
        {
            C.bValid=SubjectVisible(Controller,Battle,C.Pose,
                Battle.Units[C.Secondary].Foot+FVector(0,0,Battle.Units[C.Secondary].HeadHeight()*.72));
        }
    }
    return C;
}

int32 FSnowfordDirector::ExchangePartner(const TArray<FCombatFighter>& Units,
    const FCombatFighter& F,float Time)
{
    const auto Enemy=[&](int32 Id)
    {
        return Units.IsValidIndex(Id) && Units[Id].Active() && Units[Id].Team!=F.Team;
    };
    // Opening volleys routinely cross 200 m. Range constrains a two-shot,
    // not a portrait of the shooter or the recipient of a burst.
    if(F.Action==EAction::Aim && Enemy(F.Position.Watch.Enemy))return F.Position.Watch.Enemy;
    if((F.Firing() || Time-F.LastShot<.65f) && Enemy(F.BurstTarget.Enemy))return F.BurstTarget.Enemy;
    if(Time-F.LastIncoming<.65f && Enemy(F.LastIncomingFrom))return F.LastIncomingFrom;
    return Enemy(F.Target)?F.Target:INDEX_NONE;
}

void FSnowfordDirector::GatherCandidates(ASnowfordController& Controller,
    ACombatBattleSimulation& Battle,double Now,TArray<FCandidate>& Out) const
{
    const float T=Battle.Time;

    FVector MacroFocus=AverageUnits(Battle,Battle.bFinished);
    if(!Battle.bFinished)
    {
        const int32 Active=FMath::Max(1,Battle.CountActive(0)+Battle.CountActive(1));
        MacroFocus=(MacroFocus*Active+Battle.Zones[0].Center+Battle.Zones[1].Center)/(Active+2.);
    }
    const float Spread=SpreadUnits(Battle,MacroFocus);
    FCandidate Macro=MakeCandidate(Controller,Battle,ESnowfordDirectorShot::Establishing,
        64.f,MakeKey(ESnowfordDirectorShot::Establishing,MacroViewIndex),MacroFocus,FVector::ZeroVector,
        INDEX_NONE,INDEX_NONE,false,99.f);
    Macro.Score+=FMath::Clamp(float(Now-LastMacro)*.12f,0.f,2.f);
    static constexpr float HeightProfiles[]={1.00f,1.14f,.93f,1.22f,.88f,1.07f};
    Macro.Pose.EyeHeight=FMath::Clamp(FMath::Max(12500.f,Spread*.94f)*
        HeightProfiles[MacroViewIndex%UE_ARRAY_COUNT(HeightProfiles)],12500.f,28500.f);
    static constexpr float MacroHeadings[]={-132.f,-76.f,-18.f,43.f,103.f,163.f};
    Macro.Pose.Look.Yaw=MacroHeadings[MacroViewIndex%UE_ARRAY_COUNT(MacroHeadings)];
    const float Lateral=(MacroViewIndex%3)==1?1.f:(MacroViewIndex%3)==2?-1.f:0.f;
    Macro.Pose.Pivot+=FRotator(0.,Macro.Pose.Look.Yaw+90.f,0.).Vector()*
        (Lateral*FMath::Min(1800.f,Spread*.12f));
    Macro.Focus=MacroFocus;
    const double MacroHorizontal=Macro.Pose.EyeHeight*1.82;
    Macro.Pose.Radius=FMath::Sqrt(MacroHorizontal*MacroHorizontal+
        Macro.Pose.EyeHeight*Macro.Pose.EyeHeight);
    Macro.Pose.Look.Pitch=-FMath::RadiansToDegrees(FMath::Atan2(Macro.Pose.EyeHeight,MacroHorizontal));
    Out.Add(Macro);

    // A local battlefield read gives the audience useful geography without
    // lifting the camera all the way back to the map. It is based on real
    // opposing soldiers, so a quiet scene can still breathe on a street or
    // firing lane.
    int32 LocalA=INDEX_NONE,LocalB=INDEX_NONE;
    double LocalDistance=MAX_dbl;
    for(const auto& A:Battle.Units)
    {
        if(!A.Active())continue;
        for(const auto& B:Battle.Units)
        {
            if(!B.Active() || A.Team==B.Team)continue;
            const double Distance=FVector::DistSquared2D(A.Foot,B.Foot);
            if(Distance<LocalDistance)
            {
                LocalDistance=Distance;LocalA=A.Id;LocalB=B.Id;
            }
        }
    }
    if(Battle.Units.IsValidIndex(LocalA) && Battle.Units.IsValidIndex(LocalB) &&
       LocalDistance<=FMath::Square(5200.))
    {
        const auto& A=Battle.Units[LocalA];
        const auto& B=Battle.Units[LocalB];
        Out.Add(MakeCandidate(Controller,Battle,ESnowfordDirectorShot::Tactical,76.f,
            MakeKey(ESnowfordDirectorShot::Tactical,LocalA,LocalB),
            (A.Foot+B.Foot)*.5,B.Foot,LocalA,LocalB,false,0.f));
    }

    if(Battle.bFinished)
    {
        FCandidate Result=MakeCandidate(Controller,Battle,ESnowfordDirectorShot::Result,126.f,
            MakeKey(ESnowfordDirectorShot::Result,Battle.Winner),MacroFocus,FVector::ZeroVector,
            INDEX_NONE,INDEX_NONE,true,0.f);
        Out.Add(Result);
    }

    auto FindNearestActive=[&](const FVector& Point,double MaxRange)->int32
    {
        int32 Best=INDEX_NONE;
        double Distance=FMath::Square(MaxRange);
        for(const auto& Other:Battle.Units)
        {
            if(!Other.Active())continue;
            const double D=FVector::DistSquared2D(Other.Foot,Point);
            if(D<Distance){Distance=D;Best=Other.Id;}
        }
        return Best;
    };

    for(int32 I=0;I<Battle.Blasts.Num();++I)
    {
        const auto& Blast=Battle.Blasts[I];
        const float Age=T-Blast.Born;
        const float StoryWindow=Blast.Kind==ECombatPayload::RPG?1.25f:.88f;
        if(Age<0.f || Age>StoryWindow)continue;
        int32 Hits=0;
        for(const auto& F:Battle.Units)
            if(F.LastHit>=Blast.Born-.03f && F.LastHit<=Blast.Born+.35f &&
               FVector::Dist2D(F.Foot,Blast.Origin)<FCombatBlastProfile::For(Blast.Kind).Radius*1.5f)++Hits;
        // A blast without a real hit has no story value for the camera. This
        // filters harmless dirt effects, distant smoke and objective markers.
        // Only cover a standalone blast for a fresh group hit. Filmed
        // launches follow their own projectile without re-entering this list.
        if(Hits<2 || Age>.4f || (Current.Kind==EShot::Ordnance &&
            Current.Key==OrdnanceKey(Blast.Owner,Blast.Kind,Blast.StoryStamp)))continue;
        float Score=Blast.Kind==ECombatPayload::RPG?60.f:42.f;
        Score+=FMath::Max(0.f,StoryWindow-Age)*7.f+FMath::Min(44,Hits*22);
        const bool Urgent=Hits>=2 && Age<.65f;
        int32 Nearby=FindNearestActive(Blast.Origin,7000.);
        if(Nearby==Blast.Owner)
            Nearby=FindNearestEnemy(Battle,Blast.Owner,Blast.Origin,7000.);
        int32 Impacted=INDEX_NONE;
        // Use the blast's own damage report. LastHit also contains rifle fire
        // from the same simulation tick and can tell the wrong story.
        if(!Blast.Affected.IsEmpty())
            for(const int32 Id:Blast.Affected)
                if(Battle.Units.IsValidIndex(Id))
                {Impacted=Id;break;}
        if(Battle.Units.IsValidIndex(Impacted))Nearby=Impacted;
        const FVector Secondary=Battle.Units.IsValidIndex(Nearby)?Battle.Units[Nearby].Foot:FVector::ZeroVector;
        FCandidate C=MakeCandidate(Controller,Battle,ESnowfordDirectorShot::Ordnance,Score,
            OrdnanceKey(Blast.Owner,Blast.Kind,Blast.StoryStamp),
            Blast.Origin,Secondary,Blast.Owner,Nearby,Urgent,0.f,false,3);
        C.bRocket=Blast.Kind==ECombatPayload::RPG;
        C.bImpactSubject=Battle.Units.IsValidIndex(Impacted);
        Out.Add(C);
    }

    for(const auto& F:Battle.Units)
    {
        if(!F.Active())
        {
            const float DownAge=T-F.DownAt;
            if(!F.bDead && DownAge>=0.f && DownAge<2.6f)
            {
                int32 Helper=INDEX_NONE;
                for(int Side=0;Side<2;++Side)
                    if(Battle.Squads[Side].Casualty==F.Id)Helper=Battle.Squads[Side].Helper;
                FVector Focus=F.Foot;
                FVector Secondary=FVector::ZeroVector;
                if(Battle.Units.IsValidIndex(Helper) && Battle.Units[Helper].Active())
                {
                    Secondary=Battle.Units[Helper].Foot;
                    Focus=(Focus+Secondary)*.5;
                }
                const bool bRealRescue=Battle.Units.IsValidIndex(Helper) && Battle.Units[Helper].Active() &&
                    FVector::Dist2D(Battle.Units[Helper].Foot,F.Foot)<1200. &&
                    (Battle.Units[Helper].Action==EAction::Rescue || Battle.Units[Helper].Action==EAction::Drag);
                if(bRealRescue)
                {
                    const bool Urgent=DownAge<.48f && bRealRescue;
                    Out.Add(MakeCandidate(Controller,Battle,ESnowfordDirectorShot::Rescue,
                        89.f+FMath::Max(0.f,2.6f-DownAge)*3.f,
                        MakeKey(ESnowfordDirectorShot::Rescue,F.Id,Helper),Focus,Secondary,Helper,F.Id,
                        Urgent,0.f));
                }
            }
            continue;
        }

        // Keep the recipient's real dodge/return to cover readable after
        // the muzzle flash. This reaction is only eligible as a follow-up.
        const bool bReaction=bQuickShot && F.Id==Current.Secondary &&
            F.LastIncomingFrom==Current.Primary && T-F.LastIncoming<1.95f &&
            (F.Moving() || F.Pressure.Pinned(T) || F.bDressing || F.Crouch>.5f);
        const int32 Target=bReaction && Battle.Units.IsValidIndex(Current.Primary) &&
            Battle.Units[Current.Primary].Active()?Current.Primary:ExchangePartner(Battle.Units,F,T);
        const bool bAiming=F.Action==EAction::Aim && F.Position.Watch.Enemy==Target && T-F.AimFrom<.35f;
        const bool RecentShot=T-F.LastShot<.65f;
        const bool RecentIncoming=T-F.LastIncoming<.48f;
        if((bReaction || bAiming || F.Firing() || RecentShot || RecentIncoming || T-F.LastHit<.9f ||
            F.Pressure.Pinned(T)) && Target!=INDEX_NONE)
        {
            const auto& E=Battle.Units[Target];
            const double ExchangeDistance=FVector::Dist2D(F.Foot,E.Foot);
            const bool RecentHit=T-F.LastHit<.9f;
            const bool UnderCrossfire=F.Pressure.Pinned(T);
            const bool bFreshAction=bReaction || bAiming || F.Firing() || T-F.LastShot<.40f ||
                T-F.LastIncoming<.48f || T-F.LastHit<.75f;
            if(bFreshAction)
            {
                // A shot of the participant can still read when the other
                // participant is too distant or is hidden in another lane.
                float Score=bReaction?91.f:bAiming || F.Firing()?85.f:RecentShot || RecentHit?78.f:73.f;
                if(RecentIncoming)Score+=4.f;
                if(RecentHit)Score+=5.f;
                if(ExchangeDistance<4000.)Score+=4.f;
                auto C=MakeCandidate(Controller,Battle,EShot::Micro,Score,
                    MakeKey(EShot::Micro,F.Id,Target,2),F.Foot,E.Foot,F.Id,Target,false,0.f,true);
                C.bFreshAction=true;
                Out.Add(C);
            }
            if(ExchangeDistance<=7600.)
            {
                float Score=F.Firing()?76.f:RecentShot?69.f:RecentHit?67.f:RecentIncoming?64.f:59.f;
                if(ExchangeDistance<1800.)Score+=9.f;
                else if(ExchangeDistance<4000.)Score+=5.f;
                if(F.Action==EAction::BlindFire)Score+=2.f;
                if(F.Kit.IsHeavy())Score+=2.f;
                if(RecentIncoming)Score+=5.f;
                if(RecentHit)Score+=7.f;
                if(UnderCrossfire)Score+=4.f;
                auto Exchange=MakeCandidate(Controller,Battle,EShot::Micro,Score+5.f,
                    MakeKey(EShot::Micro,F.Id,Target),
                    (F.Foot+E.Foot)*.5,E.Foot,F.Id,Target,RecentIncoming && ExchangeDistance<1800.,0.f);
                Exchange.bFreshAction=bFreshAction;
                Out.Add(Exchange);
            }

            if(RhythmIntensity>=.30f && (bAiming || F.Firing() || T-F.LastShot<.32f))
            {
                const float Need=FMath::Clamp(float(Now-LastShoulder-6.),0.f,12.f);
                auto Shoulder=MakeCandidate(Controller,Battle,EShot::OverShoulder,
                    88.f+Need+(bAiming || F.Firing()?5.f:0.f),MakeKey(EShot::OverShoulder,F.Id,Target),
                    F.Foot,E.Foot,F.Id,Target,false,0.f);
                Shoulder.bFreshAction=true;
                Out.Add(Shoulder);
            }
        }

        const bool bTacticalMove=F.Moving() &&
            (F.Action==EAction::Flank || F.Action==EAction::Bound ||
             F.Action==EAction::Retreat || F.Action==EAction::GetCover ||
             F.Action==EAction::Move);
        const bool bRecentContact=F.Firing() || RecentShot || RecentIncoming ||
            (F.Seen.bVisual && T-F.Seen.Stamp<2.5f);
        if(bTacticalMove && bRecentContact && Target!=INDEX_NONE &&
            FVector::Dist2D(F.Foot,Battle.Units[Target].Foot)<8200.)
        {
            const int32 TargetId=Target;
            const FVector Secondary=Battle.Units[TargetId].Foot;
            float Score=68.f;
            if(F.Action==EAction::Flank)Score+=12.f;
            else if(F.Action==EAction::Bound)Score+=8.f;
            else if(F.Action==EAction::Retreat)Score+=6.f;
            else if(F.Action==EAction::GetCover)Score+=4.f;
            if(RecentIncoming)Score+=5.f;
            if(F.Pressure.Pinned(T))Score+=4.f;
            int32 NearbyMovers=0;
            for(const auto& Ally:Battle.Units)
                if(Ally.Active() && Ally.Team==F.Team && Ally.Group==F.Group && Ally.Id!=F.Id &&
                   Ally.Moving() && FVector::Dist2D(Ally.Foot,F.Foot)<2500.)++NearbyMovers;
            Score+=FMath::Min(8,NearbyMovers*2);
            Out.Add(MakeCandidate(Controller,Battle,ESnowfordDirectorShot::Tactical,Score,
                MakeKey(ESnowfordDirectorShot::Tactical,F.Id,0),
                (F.Foot+Secondary)*.5,Secondary,F.Id,TargetId,false,0.f));
        }
    }

    FCandidate* BestMove=nullptr;
    for(FCandidate& C:Out)
        if(C.Kind==ESnowfordDirectorShot::Tactical && (!BestMove || C.Score>BestMove->Score))BestMove=&C;
    if(BestMove)BestMove->Score+=5.f;
}

float FSnowfordDirector::ShotCost(const FCandidate& C)
{
    switch(C.Kind)
    {
        case EShot::Tactical:return 2.2f;
        case EShot::Micro:return 1.8f;
        case EShot::OverShoulder:return 2.6f;
        case EShot::Ordnance:return C.Stage==1?2.f:0.f;
        default:return 0.f;
    }
}

FSnowfordDirector::FCandidate FSnowfordDirector::SelectBest(ASnowfordController& /*Controller*/,
    ACombatBattleSimulation& /*Battle*/,double Now,const TArray<FCandidate>& Candidates) const
{
    FCandidate Best;
    Best.Score=-FLT_MAX;
    for(const FCandidate& Source:Candidates)
    {
        if(!Source.bValid)continue;
        FCandidate C=Source;
        const bool bSameSubject=bHasShot && SameSubject(C,Current);
        if(C.Kind==EShot::Establishing)
        {
            C.Score+=(1.f-RhythmIntensity)*8.f;
            if(Current.Kind!=EShot::Establishing && Now-LastMacro<MacroMinimumInterval)
                C.Score-=40.f;
        }
        else if(C.Kind!=EShot::Result)
            C.Score+=RhythmIntensity*25.f+FMath::Max(0.f,RhythmTrend)*4.f;
        if(IsDetail(C.Kind) && !bSameSubject)
            C.Score+=5.f+FMath::Clamp(float(Now-LastDetail-4.)*.8f,0.f,9.f);

        const float BudgetCost=ShotCost(C);
        if(IsDetail(C.Kind) && Current.Kind==C.Kind && !bSameSubject)C.Score-=6.f;
        if(RhythmBudget<BudgetCost && !bSameSubject)
            C.Score-=FMath::Min(14.f,(BudgetCost-RhythmBudget)*4.f);
        if(bSameSubject)C.Score+=8.f;
        if(bHasShot && Current.Kind==EShot::Tactical && C.Kind==EShot::Tactical)
        {
            // Tactical shots are about one readable exchange. Keep the same
            // pair preferred while a fresh movement candidate is still only a
            // small variation of the current frame.
            if(C.Primary==Current.Primary && C.Secondary==Current.Secondary)C.Score+=24.f;
            else if(C.Primary==Current.Primary)C.Score-=8.f;
            else C.Score-=3.f;
        }
        if(bHasShot && IsDetail(Current.Kind) && IsDetail(C.Kind) && !bSameSubject &&
           Current.Kind!=EShot::Ordnance && C.Kind!=EShot::Ordnance)
        {
            const float Distance=FVector::Dist2D(C.Focus,Current.Focus);
            if(Distance<2800.f)C.Score+=8.f;
            else if(Distance>4200.f)
                C.Score-=FMath::Clamp((Distance-4200.f)*.0025f,0.f,18.f);
            const bool bSameExchange=(C.Primary==Current.Primary && C.Secondary==Current.Secondary) ||
                (C.Primary==Current.Secondary && C.Secondary==Current.Primary);
            if(bSameExchange)C.Score+=14.f;
            else if(C.Primary==Current.Primary || C.Primary==Current.Secondary ||
                    C.Secondary==Current.Primary || C.Secondary==Current.Secondary)
                C.Score+=6.f;
        }
        if(bHasLocalAnchor && C.Kind!=EShot::Establishing && C.Kind!=EShot::Result &&
           C.Kind!=EShot::Ordnance && !bSameSubject)
        {
            const float AnchorDistance=FVector::Dist2D(C.Focus,LocalAnchor);
            if(AnchorDistance>MaximumLocalChapterHop)
            {
                float ContinuityPenalty=FMath::Clamp(
                    18.f+(AnchorDistance-MaximumLocalChapterHop)*.006f,18.f,84.f);
                C.Score-=ContinuityPenalty;
            }
        }
        if(bHasShot && Current.Kind!=EShot::Establishing &&
           Current.Kind!=EShot::Result && C.Kind!=EShot::Establishing &&
           C.Kind!=EShot::Result && C.Kind!=EShot::Ordnance && !bSameSubject)
        {
            const float ShotDistance=FVector::Dist2D(C.Focus,Current.Focus);
            if(ShotDistance>MaximumLocalChapterHop && !C.bUrgent)
                C.Score-=FMath::Clamp(16.f+(ShotDistance-MaximumLocalChapterHop)*.003f,16.f,48.f);
        }
        if(!C.Focus.ContainsNaN() && FVector::Dist2D(C.Focus,LastPlayerFocus)<4200.)C.Score+=7.f;
        if(C.Kind==ESnowfordDirectorShot::Result)C.Score+=30.f;
        float RepeatPenalty=0.f;
        for(const auto& Entry:History)
        {
            const double Age=Now-Entry.At;
            if(Age<0. || Age>22.)continue;
            if(Entry.Key==C.Key && !bSameSubject)
                RepeatPenalty=FMath::Max(RepeatPenalty,Age<8.?22.f:10.f);
            else if(!bSameSubject && C.Kind!=EShot::Establishing && Age<8. &&
                FVector::DistSquared2D(Entry.Focus,C.Focus)<FMath::Square(2100.))
                RepeatPenalty=FMath::Max(RepeatPenalty,5.f);
        }
        C.Score-=RepeatPenalty;
        if(C.Score>Best.Score)Best=C;
    }
    return Best;
}

bool FSnowfordDirector::ShouldSwitch(const FCandidate& Candidate,double Now) const
{
    if(!bHasShot)return true;
    if(Candidate.Kind!=ESnowfordDirectorShot::Result && Current.Kind==ESnowfordDirectorShot::Result)return false;
    if(SameSubject(Candidate,Current))return false;
    if(Current.Kind==EShot::Tactical && Candidate.Kind==EShot::Tactical &&
       Now<TacticalLockUntil)
        return false;
    if(Candidate.Kind==EShot::Establishing && Current.Kind!=EShot::Result &&
       Now-LastMacro<MacroMinimumInterval)return false;
    const double Age=Now-ShotStarted;
    float CurrentScore=Current.Score;
    if(Current.Kind==ESnowfordDirectorShot::Establishing)
    {
        CurrentScore=64.f+(1.f-RhythmIntensity)*8.f+
            FMath::Clamp(float(Now-LastMacro)*.12f,0.f,2.f);
        if(FVector::Dist2D(Current.Focus,LastPlayerFocus)<4200.)CurrentScore+=7.f;
    }
    const float Advantage=Candidate.Score-CurrentScore;
    if(Candidate.Kind==ESnowfordDirectorShot::Result)return true;
    const float MinimumHold=ShotMinimumHold(Current.Kind,RhythmIntensity);
    const float MaximumHold=ShotMaximumHold(Current.Kind,RhythmIntensity);
    if(Age<MinimumHold)return false;
    if(Candidate.bUrgent && IsMajorInterrupt(Candidate) && Advantage>=-2.f)return true;
    if(Current.Kind!=ESnowfordDirectorShot::Establishing && Age>=MaximumHold)return true;
    if(Current.Kind==ESnowfordDirectorShot::Establishing && Age>=MaximumHold &&
        Candidate.Kind!=ESnowfordDirectorShot::Establishing)return true;
    const float AdvantageNeeded=Current.Kind==ESnowfordDirectorShot::Establishing?
        ((RhythmIntensity>=.45f)?4.f:6.f):16.f;
    return Advantage>=AdvantageNeeded;
}

bool FSnowfordDirector::ShouldBlockLocalHop(const FCandidate& Candidate,double Now) const
{
    return bHasLocalAnchor && Candidate.bValid &&
        Candidate.Kind!=EShot::Establishing && Candidate.Kind!=EShot::Result &&
        Candidate.Kind!=EShot::Ordnance && !IsMajorInterrupt(Candidate) &&
        FVector::Dist2D(Candidate.Focus,LocalAnchor)>MaximumLocalChapterHop &&
        (Now-LocalStarted<24. || Now-LastMacro<MacroMinimumInterval);
}

FSnowfordDirectorPose FSnowfordDirector::CurrentPose(const ASnowfordController& Controller) const
{
    FSnowfordDirectorPose Pose;
    Pose.Pivot=Controller.Pivot;
    Pose.Look=Controller.Look;
    Pose.EyeHeight=Controller.EyeHeight;
    Pose.Radius=Controller.Radius;
    Pose.FOV=Controller.Rig?Controller.Rig->GetCameraComponent()->FieldOfView:62.f;
    return Pose;
}

void FSnowfordDirector::TraceCamera(const ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,float DeltaSeconds,const TCHAR* Phase,float Progress,
    bool bPathClear,bool bGroundClear)
{
    static const bool bTrace=FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorTrace"));
    if(!bTrace)return;
    const FSnowfordDirectorPose Pose=CurrentPose(Controller);
    const FVector Actual=Controller.Rig?Controller.Rig->GetActorLocation():CameraLocation(Pose);
    // Measure consecutive *applied* poses. Keep the raw displacement across
    // an edit, but never spread an edit or a rocket flight over later frames.
    const float Seconds=FMath::Max(.0001f,DeltaSeconds);
    const bool bContinuous=bCameraTraceInitialized && !bCameraTraceCut;
    const FVector Displacement=bCameraTraceInitialized?Actual-CameraTracePrevious:FVector::ZeroVector;
    const FRotator Turn=bCameraTraceInitialized?(Pose.Look-CameraTracePreviousLook).GetNormalized():
        FRotator::ZeroRotator;
    const FVector Velocity=bContinuous?Displacement/double(Seconds):FVector::ZeroVector;
    const double YawRate=bContinuous?Turn.Yaw/Seconds:0.;
    const double PitchRate=bContinuous?Turn.Pitch/Seconds:0.;
    const FVector Target=CameraLocation(TargetPose);
    const bool bPrimary=Battle.Units.IsValidIndex(Current.Primary);
    const bool bSecondary=Battle.Units.IsValidIndex(Current.Secondary);
    int32 Width=0,Height=0;
    Controller.GetViewportSize(Width,Height);
    const double Aspect=Width>0 && Height>0?double(Width)/double(Height):16./9.;
    const FVector FocusPoint=Current.Stage==2?Current.Focus:Current.Focus+FVector(0,0,85.);
    const float FocusHaze=Battle.Obscuration(Actual,FocusPoint);
    const bool bFocusLineVisible=Battle.SpectatorCanSee(Actual,FocusPoint);
    const FVector FocusLocal=Pose.Look.UnrotateVector(FocusPoint-Actual);
    const double FocusHalfWidth=FocusLocal.X*FMath::Tan(FMath::DegreesToRadians(double(Pose.FOV)*.5));
    const double FocusHalfHeight=FocusHalfWidth/Aspect;
    const bool bFocusInFrame=FocusLocal.X>1. && FMath::Abs(FocusLocal.Y)<FocusHalfWidth*.96 &&
        FMath::Abs(FocusLocal.Z)<FocusHalfHeight*.96;
    const bool bFocusVisible=bFocusInFrame && bFocusLineVisible;
    const bool bCompositionVisible=ShotCompositionVisible(Controller,Battle,Current,Pose);
    auto ScreenPosition=[&](int32 Id,double& X,double& Y,bool& bInFrame,bool& bLineVisible)
    {
        X=Y=9.;
        bInFrame=bLineVisible=false;
        if(!Controller.Rig || !Battle.Units.IsValidIndex(Id))return false;
        const auto& Fighter=Battle.Units[Id];
        const FVector Subject=Fighter.Foot+FVector(0,0,
            Fighter.Active()?Fighter.HeadHeight()*.72:55.);
        const FVector Local=Pose.Look.UnrotateVector(Subject-Actual);
        const double HalfWidth=Local.X*FMath::Tan(FMath::DegreesToRadians(double(Pose.FOV)*.5));
        const double HalfHeight=HalfWidth/Aspect;
        X=Local.Y/FMath::Max(1.,HalfWidth);
        Y=Local.Z/FMath::Max(1.,HalfHeight);
        bInFrame=Local.X>1. && FMath::Abs(Local.Y)<HalfWidth*.96 &&
            FMath::Abs(Local.Z)<HalfHeight*.96;
        bLineVisible=Battle.SpectatorCanSee(Actual,Subject);
        return bInFrame && bLineVisible;
    };
    double PrimaryX=9.,PrimaryY=9.,SecondaryX=9.,SecondaryY=9.;
    bool bPrimaryInFrame=false,bPrimaryLineVisible=false;
    bool bSecondaryInFrame=false,bSecondaryLineVisible=false;
    const bool bPrimaryVisible=ScreenPosition(Current.Primary,PrimaryX,PrimaryY,
        bPrimaryInFrame,bPrimaryLineVisible);
    const bool bSecondaryVisible=ScreenPosition(Current.Secondary,SecondaryX,SecondaryY,
        bSecondaryInFrame,bSecondaryLineVisible);
    const bool bFlight=Current.Kind==EShot::Ordnance && Current.Stage==2;
    const bool bRocketFlight=bFlight && Current.bRocket;
    FVector OrdnancePoint=Current.Focus;
    if(bFlight)
    {
        // Use the same presentation sample that drives the chase pose. A
        // fixed-step simulation can advance two render samples between trace
        // calls. Reading DisplayPoint again here used to make the diagnostic
        // report a different projectile position than the camera actually
        // followed, hiding one-frame catch-up errors.
        if(bPresentedProjectile)
            OrdnancePoint=PresentedProjectile;
        else
        {
            const auto Matches=[&](const auto& Item)
            {
                return OrdnanceKey(Item.Owner,Item.Kind,Item.StoryStamp)==Current.Key;
            };
            if(const auto* Projectile=Battle.Projectiles.FindByPredicate(Matches))
                OrdnancePoint=Projectile->DisplayPoint(Battle.ProjectileAlpha());
        }
    }
    const FVector OrdnanceLocal=Pose.Look.UnrotateVector(OrdnancePoint-Actual);
    const double OrdnanceHalfWidth=OrdnanceLocal.X*FMath::Tan(
        FMath::DegreesToRadians(double(Pose.FOV)*.5));
    const double OrdnanceHalfHeight=OrdnanceHalfWidth/Aspect;
    const double OrdnanceX=OrdnanceLocal.Y/FMath::Max(1.,OrdnanceHalfWidth);
    const double OrdnanceY=OrdnanceLocal.Z/FMath::Max(1.,OrdnanceHalfHeight);
    const bool bOrdnanceInFrame=OrdnanceLocal.X>1. &&
        FMath::Abs(OrdnanceLocal.Y)<OrdnanceHalfWidth*.96 &&
        FMath::Abs(OrdnanceLocal.Z)<OrdnanceHalfHeight*.96;
    const bool bOrdnanceLos=bFlight && Battle.SpectatorCanSee(Actual,OrdnancePoint);
    const bool bOrdnanceVisible=bFlight && bOrdnanceInFrame && bOrdnanceLos;
    UE_LOG(LogTemp,Display,
        TEXT("SnowfordDirector camera t=%.4f phase=%s shot=%d stage=%d key=%llu trans=%d p=%.2f actual=(%.2f,%.2f,%.2f) yaw=%.3f pitch=%.3f target=(%.0f,%.0f,%.0f) error=%.0f speed=%.2f yawrate=%.2f pitchrate=%.2f eye=%.0f radius=%.0f fov=%.1f motion=%.2f lost=%.2f comp=%d focusfr=%d focuslos=%d focusvis=%d haze=%.2f pvis=%d pfr=%d plos=%d px=%.2f py=%.2f svis=%d sfr=%d slos=%d sx=%.2f sy=%.2f path=%d ground=%d ordrocket=%d ordvis=%d ordfr=%d ordlos=%d ordx=%.2f ordy=%.2f orddist=%.0f seq=%d dt=%.6f cut=%d step=%.2f turn=%.2f vel=(%.2f,%.2f,%.2f) yawvel=%.2f pitchvel=%.2f primary=%d secondary=%d palive=%d salive=%d single=%d quick=%d action=%d crouch=%.2f intensity=%.2f budget=%.2f"),
        Battle.Time,Phase,int32(Current.Kind),int32(Current.Stage),Current.Key,int32(Transition),
        Progress,Actual.X,Actual.Y,Actual.Z,Pose.Look.Yaw,Pose.Look.Pitch,
        Target.X,Target.Y,Target.Z,FVector::Dist(Actual,Target),Velocity.Size(),
        FMath::Abs(YawRate),FMath::Abs(PitchRate),
        Pose.EyeHeight,Pose.Radius,Pose.FOV,MotionAmount,LostCompositionSeconds,
        int32(bCompositionVisible),int32(bFocusInFrame),int32(bFocusLineVisible),
        int32(bFocusVisible),FocusHaze,
        int32(bPrimaryVisible),int32(bPrimaryInFrame),int32(bPrimaryLineVisible),PrimaryX,PrimaryY,
        int32(bSecondaryVisible),int32(bSecondaryInFrame),int32(bSecondaryLineVisible),
        SecondaryX,SecondaryY,int32(bPathClear),int32(bGroundClear),int32(bRocketFlight),
        int32(bOrdnanceVisible),int32(bOrdnanceInFrame),int32(bOrdnanceLos),
        OrdnanceX,OrdnanceY,FVector::Dist(Actual,OrdnancePoint),TraceShotIndex,Seconds,
        int32(bCameraTraceCut),Displacement.Size(),FMath::Max(FMath::Abs(Turn.Yaw),FMath::Abs(Turn.Pitch)),
        Velocity.X,Velocity.Y,Velocity.Z,YawRate,PitchRate,Current.Primary,Current.Secondary,
        int32(bPrimary && Battle.Units[Current.Primary].Active()),
        int32(bSecondary && Battle.Units[Current.Secondary].Active()),
        int32(Current.bSingleSubject),bQuickShot?QuickShotCount:0,
        bPrimary?int32(Battle.Units[Current.Primary].Action):-1,
        bPrimary?Battle.Units[Current.Primary].Crouch:0.f,RhythmIntensity,RhythmBudget);
    bCameraTraceInitialized=true;
    bCameraTraceCut=false;
    CameraTracePrevious=Actual;
    CameraTracePreviousLook=Pose.Look;
}

void FSnowfordDirector::BeginCandidate(ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,const FCandidate& Candidate,double Now,bool bInitial,
    bool bForceCut,bool bQuick,bool bContinuityFallback)
{
    if(!Candidate.bValid)return;
    const FSnowfordDirectorPose From=CurrentPose(Controller);
    const int32 PreviousKind=bHasShot?int32(Current.Kind):-1;
    const uint64 PreviousKey=bHasShot?Current.Key:0;
    const float PreviousScore=bHasShot?Current.Score:0.f;
    const float PreviousLostComposition=LostCompositionSeconds;
    const float AnchorHop=bHasLocalAnchor?FVector::Dist2D(Candidate.Focus,LocalAnchor):0.f;
    const float Distance=FVector::Dist(From.Pivot,Candidate.Pose.Pivot);
    const float CameraTravel=FVector::Dist(CameraLocation(From),CameraLocation(Candidate.Pose));
    const float YawDelta=AngleDistance(From.Look.Yaw,Candidate.Pose.Look.Yaw);
    const bool bPreviousShot=bHasShot && !bInitial;
    const bool bSamePrimary=bPreviousShot && Current.Primary!=INDEX_NONE &&
        Current.Primary==Candidate.Primary;
    bOrbitWide=bPreviousShot && Current.Kind==ESnowfordDirectorShot::Establishing &&
        Candidate.Kind==ESnowfordDirectorShot::Establishing && YawDelta<105.f;
    const float HeightDelta=FMath::Abs(float(From.EyeHeight-Candidate.Pose.EyeHeight));
    const bool bLocalCandidate=Candidate.Kind!=EShot::Establishing &&
        Candidate.Kind!=EShot::Result;
    // A macro shot closes the local chapter.  The previous implementation
    // only looked at Current, so the first local shot after a global return
    // inherited the anchor from the chapter before it.  That made the trace
    // report a cross-map hop and also allowed a quick sequence to bypass the
    // continuity guard.
    if(!bPreviousShot || Current.Kind==EShot::Establishing || Current.Kind==EShot::Result ||
       Candidate.Kind==EShot::Establishing || Candidate.Kind==EShot::Result)
    {
        LocalStarted=Now;
        bHasLocalAnchor=bLocalCandidate;
        if(bLocalCandidate)LocalAnchor=Candidate.Focus;
    }
    StartPose=From;
    TargetPose=Candidate.Pose;
    DesiredPose=Candidate.Pose;
    Current=Candidate;
    bProjectileHandoff=false;
    bProjectileReframe=false;
    ProjectileHandoffElapsed=0.f;
    ProjectileReframeElapsed=0.f;
    bPresentedProjectile=false;
    PresentedProjectile=FVector::ZeroVector;
    ProjectileOcclusionSeconds=0.f;
    ProjectileReframeCount=0;
    if(Candidate.Kind==EShot::Ordnance && Candidate.Stage==1)
        Current.LaunchOrigin=Candidate.Focus;
    if(Candidate.Kind==EShot::Tactical)
        TacticalLockUntil=Now+12.0;
    bHasShot=true;
    TransitionElapsed=0.f;
    OrbitSeconds=0.f;
    MotionAmount=1.f;
    FollowSpeedBudget=0.f;
    LostCompositionSeconds=0.f;
    LastCompositionRecovery=Now-100.;
    CompositionRecoveryCount=0;
    ShoulderYawOffset=0.;
    if(Candidate.Kind==EShot::OverShoulder && Battle.Units.IsValidIndex(Candidate.Primary) &&
        Battle.Units.IsValidIndex(Candidate.Secondary))
        ShoulderYawOffset=FRotator::NormalizeAxis(Candidate.Pose.Look.Yaw-
            MakeShoulderPose(Battle.Units[Candidate.Primary],Battle.Units[Candidate.Secondary],Candidate.Key).Look.Yaw);

    const bool bActionMatch=Candidate.Kind==ESnowfordDirectorShot::Ordnance && Candidate.Stage>=2;
    // Keep launch, flight and impact in one planned action match. A long
    // flight must not be treated as a reason to cut to a second camera.
    const bool bFarMacro=Candidate.Kind==EShot::Establishing && !bOrbitWide &&
        (CameraTravel>15000.f || YawDelta>145.f);
    const bool bFarLocal=Candidate.Kind!=EShot::Establishing && Candidate.Kind!=EShot::Result &&
        !bActionMatch && (bOrbitWide?Distance>8500.f:CameraTravel>9000.f || YawDelta>110.f);
    const bool bFar=bFarMacro || bFarLocal;
    bool bHard=bForceCut || Candidate.Kind==EShot::Result ||
        bFar;
    if(bActionMatch && CameraTravel>7200.f && Now-LastCut>=4.8 && bForceCut)bHard=true;
    Transition=bActionMatch?ESnowfordDirectorTransition::ActionMatch:
        bOrbitWide?ESnowfordDirectorTransition::OrbitArc:
        HeightDelta>5200.f?ESnowfordDirectorTransition::Crane:
        CameraTravel<3300.f && YawDelta>34.f?ESnowfordDirectorTransition::Pan:
        bSamePrimary && CameraTravel<8000.f?ESnowfordDirectorTransition::Truck:
            ESnowfordDirectorTransition::Smooth;
    TransitionDuration=FMath::Max(ShotTransitionSeconds(Candidate.Kind,CameraTravel),
        FMath::Max(YawDelta/24.f,AngleDistance(From.Look.Pitch,Candidate.Pose.Look.Pitch)/24.f));
    if(Transition==ESnowfordDirectorTransition::Crane)
        TransitionDuration=FMath::Max(TransitionDuration,HeightDelta/2800.f);
    if(bOrbitWide)
        TransitionDuration=FMath::Max(TransitionDuration,3.5f);
    // A burst can finish while a long crane move is still in transit.
    const bool bActionTimingCut=Candidate.bUrgent && IsMajorInterrupt(Candidate) &&
        TransitionDuration>1.0f;
    if(bActionTimingCut)bHard=true;
    bool bPathRejected=false;
    if(!bHard)
    {
        // Check the actual path before committing to a continuous move.
        FVector Previous=CameraLocation(StartPose);
        constexpr int32 Samples=12;
        for(int32 I=1;I<=Samples;++I)
        {
            const FVector Next=CameraLocation(TransitionPose(float(I)/Samples));
            if(!CameraHasGroundClearance(Controller,Next) ||
                !Battle.SpectatorCanSee(Previous,Next))
            {
                bHard=true;
                bPathRejected=true;
                break;
            }
            Previous=Next;
        }
    }
    if(bHard)
    {
        Transition=ESnowfordDirectorTransition::HardCut;
        TransitionDuration=0.f;
    }
    bTransitioning=!bHard;
    ++TraceShotIndex;
    ShotStarted=Now+TransitionDuration;
    bQuickShot=bQuick;
    bSawRelease=false;
    ShotMotionDuration=bQuick?(Candidate.Kind==EShot::OverShoulder?2.05f:1.75f):
        Candidate.Stage==1?Candidate.PredictedSeconds+.45f:
        Candidate.Stage==2?FMath::Clamp(Candidate.PredictedSeconds+.25f,.70f,3.35f):
        Candidate.Stage==3?(Candidate.bFollowedLaunch?(Candidate.bRocket?1.85f:1.45f):1.35f):
            ShotMaximumHold(Candidate.Kind,RhythmIntensity);
    if(IsDetail(Candidate.Kind))LastDetail=Now;
    if(Candidate.Kind==EShot::OverShoulder)LastShoulder=Now;
    RhythmBudget=FMath::Max(0.f,RhythmBudget-ShotCost(Candidate)*(bQuick?.55f:1.f));
    if(Candidate.Kind==ESnowfordDirectorShot::Establishing || Candidate.Kind==ESnowfordDirectorShot::Result)
    {
        LastMacro=Now;
        if(Candidate.Kind==ESnowfordDirectorShot::Establishing)
        {
            MacroViewIndex=(MacroViewIndex+1)%6;
        }
    }

    History.Add({Candidate.Key,Now,Candidate.Focus});
    History.RemoveAll([Now](const FHistory& H){return Now-H.At>30.;});

    if(Controller.Storey!=Candidate.Storey)
    {
        Controller.ShowStorey(Candidate.Storey);
        Controller.bHallOpen=false;
    }
    if(bHard)
    {
        LastCut=Now;
        Controller.ApplyDirectorPose(TargetPose,true);
        bCameraTraceCut=true;
    }
    const TCHAR* Move=Transition==ESnowfordDirectorTransition::HardCut?TEXT("cut"):
        Transition==ESnowfordDirectorTransition::Pan?TEXT("pan"):
        Transition==ESnowfordDirectorTransition::Truck?TEXT("truck"):
        Transition==ESnowfordDirectorTransition::Crane?TEXT("crane-dive"):
        Transition==ESnowfordDirectorTransition::ActionMatch?TEXT("action-match"):
        Transition==ESnowfordDirectorTransition::OrbitArc?TEXT("orbit-arc"):TEXT("smooth");
    const TCHAR* HoldMove=Candidate.Kind==ESnowfordDirectorShot::Establishing?TEXT("aerial-parallax"):
        Candidate.Kind==ESnowfordDirectorShot::Tactical?TEXT("tactical-track"):
        Candidate.Kind==ESnowfordDirectorShot::Micro?TEXT("push-arc"):
        Candidate.Kind==ESnowfordDirectorShot::OverShoulder?TEXT("shoulder-follow"):
        Candidate.Kind==ESnowfordDirectorShot::Rescue?TEXT("rescue-push"):
        Candidate.Kind==ESnowfordDirectorShot::Result?TEXT("result-orbit"):TEXT("impact-drift");
    const TCHAR* Reason=bInitial?TEXT("opening"):
        bQuick?TEXT("quick_sequence"):
        bContinuityFallback?TEXT("local_continuity_reset"):
        bPathRejected?TEXT("path_blocked_cut"):
        bFar?TEXT("long_transfer_cut"):
        bActionTimingCut?TEXT("action_timing_cut"):
        Candidate.Kind==EShot::Ordnance && Candidate.Stage==1?TEXT("throw_preparation"):
        Candidate.Kind==EShot::Establishing?TEXT("global_return"):
        Candidate.bUrgent?TEXT("urgent_event"):
        bForceCut?TEXT("forced_cut"):TEXT("score_switch");
    const FVector FromCamera=CameraLocation(From);
    const FVector GoalCamera=CameraLocation(Candidate.Pose);
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector shot=%d prev=%d score=%.1f prevscore=%.1f primary=%d secondary=%d transition=%s reason=%s holdmove=%s distance=%.0f travel=%.0f yawdelta=%.1f heightdelta=%.0f seconds=%.2f from=(%.0f,%.0f,%.0f) goal=(%.0f,%.0f,%.0f) fromyaw=%.1f goalyaw=%.1f focus=(%.0f,%.0f) height=%.0f yaw=%.1f hold=%.2f t=%.2f stage=%d single=%d quick=%d release_in=%.2f anchorhop=%.0f urgent=%d major=%d prevlost=%.2f prevkey=%llu key=%llu seq=%d"),
        int32(Candidate.Kind),PreviousKind,Candidate.Score,PreviousScore,Candidate.Primary,Candidate.Secondary,Move,Reason,HoldMove,Distance,
        CameraTravel,YawDelta,HeightDelta,TransitionDuration,
        FromCamera.X,FromCamera.Y,FromCamera.Z,
        GoalCamera.X,GoalCamera.Y,GoalCamera.Z,From.Look.Yaw,Candidate.Pose.Look.Yaw,
        Candidate.Focus.X,Candidate.Focus.Y,Candidate.Pose.EyeHeight,Candidate.Pose.Look.Yaw,
        ShotMotionDuration,Battle.Time,int32(Candidate.Stage),
        int32(Candidate.bSingleSubject),bQuick?QuickShotCount:0,
        Candidate.Stage==1?Candidate.PredictedSeconds:-1.f,AnchorHop,int32(Candidate.bUrgent),
        int32(IsMajorInterrupt(Candidate)),PreviousLostComposition,PreviousKey,Candidate.Key,TraceShotIndex);
}

void FSnowfordDirector::UpdateShotTracking(ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,float DeltaSeconds)
{
    FSnowfordDirectorPose Follow=DesiredPose;
    float Rate=1.8f;
    // The blast is already framed by the arrival match cut. Rebuilding a new
    // wide pose around a damaged soldier here would throw away that deliberate
    // composition and whip the lens hundreds of metres on the next frame.
    if(Current.Kind==ESnowfordDirectorShot::Ordnance && Current.Stage==3 &&
       Current.bFollowedLaunch)return;
    auto DeadZoneShift=[](const FVector& Delta,double Radius)
    {
        FVector Shift=Delta;
        const FVector Flat(Delta.X,Delta.Y,0.);
        const double Distance=Flat.Size();
        if(Distance<=Radius)Shift.X=Shift.Y=0.;
        else
        {
            const FVector Kept=Flat*((Distance-Radius)/Distance);
            Shift.X=Kept.X;
            Shift.Y=Kept.Y;
        }
        Shift.Z=FMath::Clamp(Shift.Z,-110.,110.);
        return Shift;
    };
    if(Current.Kind==ESnowfordDirectorShot::Establishing)
    {
        FVector Focus=AverageUnits(Battle,Battle.bFinished);
        if(!Battle.bFinished)
        {
            const int32 Active=FMath::Max(1,Battle.CountActive(0)+Battle.CountActive(1));
            Focus=(Focus*Active+Battle.Zones[0].Center+Battle.Zones[1].Center)/(Active+2.);
        }
        Follow.Pivot+=DeadZoneShift(Focus-Current.Focus,1900.);
        Rate=.20f;
    }
    else if(Current.Kind==ESnowfordDirectorShot::Result)return;
    else if(Current.bSingleSubject)
    {
        if(!Battle.Units.IsValidIndex(Current.Primary) || !Battle.Units[Current.Primary].Active())return;
        const auto& F=Battle.Units[Current.Primary];
        if(Current.Kind==EShot::Ordnance && Current.Stage==1)
        {
            Follow=Current.bRocket?MakeRocketLaunchPose(F,Current.SecondaryFocus,Current.Key):
                MakeGrenadeThrowPose(F,Current.SecondaryFocus,Current.Key);
            Rate=1.25f;
        }
        else if(Battle.Units.IsValidIndex(Current.Secondary) &&
           Battle.Units[Current.Secondary].Active() &&
           Battle.Units[Current.Secondary].Team!=F.Team)
        {
            // Keep the selected shoulder side and aim fixed. Rebuilding a
            // relationship pose from two moving feet made the lens orbit
            // whenever either soldier crouched or stepped around cover.
            const FVector FrameCenter=(F.Foot+Battle.Units[Current.Secondary].Foot)*.5;
            Follow=DesiredPose;
            Follow.Pivot+=DeadZoneShift(FrameCenter-Current.Focus,160.);
            Rate=3.0f;
        }
        else
        {
            Follow.Pivot+=DeadZoneShift(F.Foot-Current.Focus,220.);
            Rate=2.2f;
            const FVector Chest=F.Foot+FVector(0,0,F.HeadHeight()*.70);
            Follow.Look.Pitch=(Chest-CameraLocation(Follow)).Rotation().Pitch;
        }
    }
    else if(Current.Kind==EShot::Ordnance && Current.Stage==2)
    {
        // Follow the actual projectile instead of jumping from the launcher
        // to a precomputed crater. The whole rocket beat remains one camera
        // story, with the landing sector still used as the visual anchor.
        const auto Matches=[&](const auto& Item)
        {
            return OrdnanceKey(Item.Owner,Item.Kind,Item.StoryStamp)==Current.Key;
        };
        if(const auto* P=Battle.Projectiles.FindByPredicate(Matches))
        {
            const FVector RawProjectile=P->DisplayPoint(Battle.ProjectileAlpha());
            FVector Projectile=RawProjectile;
            if(Current.bRocket && bPresentedProjectile)
            {
                // Projectile simulation advances at a fixed step while the
                // camera may be sampled at a different cadence. Keep a single
                // late render sample from making the camera chase a two-step
                // displacement. The next samples catch up naturally.
                const float MaximumStep=float(FCombatThrow::RocketSpeed)*
                    FMath::Max(DeltaSeconds,.001f)*1.18f+45.f;
                const FVector Delta=RawProjectile-PresentedProjectile;
                if(Delta.Size()>MaximumStep)
                {
                    Projectile=PresentedProjectile+Delta.GetSafeNormal()*MaximumStep;
                    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector projectile_sample_clamp t=%.4f key=%llu raw=(%.0f,%.0f,%.0f) presented=(%.0f,%.0f,%.0f) maxstep=%.1f"),
                        Battle.Time,Current.Key,RawProjectile.X,RawProjectile.Y,RawProjectile.Z,
                        Projectile.X,Projectile.Y,Projectile.Z,MaximumStep);
                }
            }
            bPresentedProjectile=true;
            PresentedProjectile=Projectile;
            Current.Focus=Projectile;
            if(Current.bProjectileFollow)
            {
                FSnowfordDirectorPose Flight=Current.bRocket?
                    MakeRocketFlightPose(Current.LaunchOrigin,Current.SecondaryFocus,
                        Projectile,RocketFlightSide,RocketFlightHeight):
                    MakeGrenadeFlightPose(Current.LaunchOrigin,Current.SecondaryFocus,
                        Projectile,RocketFlightSide,RocketFlightHeight);
                auto CanTrack=[&](const FSnowfordDirectorPose& Pose)
                {
                    return CameraHasGroundClearance(Controller,CameraLocation(Pose)) &&
                        SubjectVisible(Controller,Battle,Pose,Projectile);
                };
                const bool bCurrentTrackable=CanTrack(Flight);
                if(!bCurrentTrackable)
                {
                    // Hold the established side through a brief occlusion.
                    // Reversing the action line on the first failed trace made
                    // the grenade camera jump to the opposite side for one
                    // frame. An opposite-side solution must survive a grace
                    // period and is blended as a reframe below.
                    ProjectileOcclusionSeconds+=FMath::Max(DeltaSeconds,0.f);
                    const bool bTryOpposite=ProjectileOcclusionSeconds>=.24f &&
                        ProjectileReframeCount<2;
                    const float SideOptions[]={RocketFlightSide,-RocketFlightSide};
                    const int32 SideCount=bTryOpposite?2:1;
                    bool bFound=false;
                    float ChosenSide=RocketFlightSide;
                    float ChosenHeight=RocketFlightHeight;
                    FSnowfordDirectorPose Alternative=Flight;
                    for(int32 SideIndex=0;SideIndex<SideCount && !bFound;++SideIndex)
                    {
                        const float SideSign=SideOptions[SideIndex];
                        const float HeightOptions[]={RocketFlightHeight,
                            Current.bRocket?680.f:420.f,
                            Current.bRocket?980.f:560.f};
                        for(const float Height:HeightOptions)
                        {
                            const auto Option=Current.bRocket?
                                MakeRocketFlightPose(Current.LaunchOrigin,Current.SecondaryFocus,
                                    Projectile,SideSign,Height):
                                MakeGrenadeFlightPose(Current.LaunchOrigin,Current.SecondaryFocus,
                                    Projectile,SideSign,Height);
                            if(CanTrack(Option))
                            {
                                Alternative=Option;
                                ChosenSide=SideSign;
                                ChosenHeight=Height;
                                bFound=true;
                                break;
                            }
                        }
                    }
                    if(bFound && (ChosenSide!=RocketFlightSide ||
                        !FMath::IsNearlyEqual(ChosenHeight,RocketFlightHeight)))
                    {
                        const FSnowfordDirectorPose From=CurrentPose(Controller);
                        bProjectileReframe=true;
                        ProjectileReframeElapsed=0.f;
                        ProjectileReframeStart=From;
                        ProjectileReframeTarget=Alternative;
                        // Ease() has a peak derivative of 1.875. Size the
                        // duration from the peak angular rates, rather than
                        // the average rate. This keeps a side change calm
                        // even when the obstacle is discovered late in flight.
                        const float ReframeDistance=float(FVector::Dist(
                            CameraLocation(From),CameraLocation(Alternative)));
                        const float ReframeYaw=AngleDistance(From.Look.Yaw,
                            Alternative.Look.Yaw);
                        const float ReframePitch=AngleDistance(From.Look.Pitch,
                            Alternative.Look.Pitch);
                        ProjectileReframeDuration=FMath::Clamp(
                            FMath::Max3<float>(.34f,ReframeDistance/2400.f,
                                FMath::Max(ReframeYaw/43.f,ReframePitch/34.f)),
                            .34f,1.25f);
                        RocketFlightSide=ChosenSide;
                        RocketFlightHeight=ChosenHeight;
                        DesiredPose=TargetPose=Current.Pose=Alternative;
                        ++ProjectileReframeCount;
                        ProjectileOcclusionSeconds=0.f;
                        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector projectile_reframe t=%.4f key=%llu fromside=%.0f toside=%.0f lift=%.0f duration=%.2f occlusion=%.2f count=%d"),
                            Battle.Time,Current.Key,SideOptions[0],ChosenSide,ChosenHeight,
                            ProjectileReframeDuration,.24f,int32(ProjectileReframeCount));
                        return;
                    }
                }
                else
                    ProjectileOcclusionSeconds=0.f;
                // Either the established composition is readable or the
                // failed trace is being held on that same side. The reframe
                // path returned above, so this assignment remains continuous
                // in both cases.
                Follow=Flight;
                DesiredPose=TargetPose=Current.Pose=Flight;
                return;
            }
            else if(Current.bRocket)
            {
                Follow.Pivot=DesiredPose.Pivot+(Projectile-Current.LaunchOrigin);
                const FVector Aim=FMath::Lerp(Projectile,Current.SecondaryFocus,.34);
                Follow.Look=(Aim-CameraLocation(Follow)).Rotation();
                Rate=8.f;
            }
            else
            {
                // If no safe chase composition was found, keep the launch
                // frame and let the landing cut carry the story. Following a
                // grenade through a wall creates an empty, shaking lens.
                Follow=DesiredPose;
                Rate=.35f;
            }
        }
        else if(!Current.bRocket)
        {
            Follow.Pivot=FMath::Lerp(Current.Focus,Current.SecondaryFocus+FVector(0,0,135.),.56);
            Rate=5.f;
        }
    }
    else if(Current.Kind==EShot::Ordnance && Current.Stage==3 && Current.bImpactSubject &&
        Battle.Units.IsValidIndex(Current.Secondary))
    {
        const auto& Victim=Battle.Units[Current.Secondary];
        const FVector Focus=(Current.Focus+Victim.Foot)*.5+FVector(0,0,55.);
        Follow=MakePose(Controller,Current.Kind,Focus,Victim.Foot,Current.Key,Current.Storey);
        Rate=3.2f;
    }
    else if(Current.Kind!=ESnowfordDirectorShot::Ordnance)
    {
        if(!Battle.Units.IsValidIndex(Current.Primary) || !Battle.Units[Current.Primary].Active())return;
        const FCombatFighter& Primary=Battle.Units[Current.Primary];
        const FVector Secondary=Battle.Units.IsValidIndex(Current.Secondary)?
            Battle.Units[Current.Secondary].Foot:Current.SecondaryFocus;
        if(Current.Kind==EShot::OverShoulder && Battle.Units.IsValidIndex(Current.Secondary))
        {
            // A shoulder composition is selected once. Follow the pair
            // through a dead zone instead of rotating with weapon animation.
            Follow=DesiredPose;
            Follow.Pivot+=DeadZoneShift(Primary.Foot-Current.Focus,180.);
            Rate=1.6f;
        }
        else
        {
            if(Current.Kind==EShot::Tactical || Current.Kind==EShot::Micro)
            {
                // Preserve the exact two-person composition chosen on entry.
                // Recomputing a wider span from moving feet causes the zoom
                // and yaw to pulse as soldiers step around cover.
                const FVector Shift=DeadZoneShift(((Primary.Foot+Secondary)*.5)-Current.Focus,
                    Current.Kind==EShot::Tactical?520.:360.);
                Follow=DesiredPose;
                Follow.Pivot+=Shift;
                Follow.Look.Yaw=DesiredPose.Look.Yaw;
                Follow.Look.Pitch=DesiredPose.Look.Pitch;
                Rate=Current.Kind==EShot::Tactical?.62f:.88f;
            }
            else
            {
                FVector Focus=(Primary.Foot+Secondary)*.5;
                Follow=MakePose(Controller,Current.Kind,Focus,Secondary,Current.Key,Current.Storey);
                Follow.Look.Yaw=DesiredPose.Look.Yaw;
                Rate=Current.Kind==EShot::Micro?2.2f:1.8f;
            }
        }
    }

    // Occlusion is a camera problem, not automatically a new story beat.
    // After a short grace period, make one small same-side reframe around the
    // existing pivot. This keeps a soldier readable through a doorway or
    // around a tree without orbiting every time the target crouches.
    if(LostCompositionSeconds>.20f && Battle.Time-LastCompositionRecovery>.55 &&
       CompositionRecoveryCount<2 &&
       Current.Kind!=EShot::Establishing && Current.Kind!=EShot::Result &&
       Current.Kind!=EShot::Ordnance)
    {
        const float Offsets[]={0.f,16.f,-16.f,30.f,-30.f};
        int32 BestCount=-1;
        float BestFraming=-FLT_MAX;
        FSnowfordDirectorPose BestPose=Follow;
        for(const float Offset:Offsets)
        {
            FSnowfordDirectorPose Test=DesiredPose;
            Test.Look.Yaw=FRotator::NormalizeAxis(DesiredPose.Look.Yaw+Offset);
            if(!CameraHasGroundClearance(Controller,CameraLocation(Test)))continue;
            int32 Count=0;
            if(Battle.Units.IsValidIndex(Current.Primary))
            {
                const auto& A=Battle.Units[Current.Primary];
                if(A.Active() && SubjectVisible(Controller,Battle,Test,
                    A.Foot+FVector(0,0,A.HeadHeight()*.72)))++Count;
            }
            if(Battle.Units.IsValidIndex(Current.Secondary))
            {
                const auto& B=Battle.Units[Current.Secondary];
                if(B.Active() && SubjectVisible(Controller,Battle,Test,
                    B.Foot+FVector(0,0,B.HeadHeight()*.72)))++Count;
            }
            const float Framing=-FMath::Abs(Offset)*.02f;
            const int32 Needed=Current.bSingleSubject||Current.Kind==EShot::OverShoulder?1:2;
            if(Count>=Needed && (Count>BestCount ||
                (Count==BestCount && Framing>BestFraming)))
            {
                BestCount=Count;
                BestFraming=Framing;
                BestPose=Test;
            }
        }
        if(BestCount>=0)
        {
            DesiredPose=BestPose;
            Follow=BestPose;
            Rate=1.05f;
            LastCompositionRecovery=Battle.Time;
            ++CompositionRecoveryCount;
        }
    }

    const double Alpha=1.-FMath::Exp(-Rate*double(DeltaSeconds));
    // A moving fighter can briefly report a large displacement when a shot
    // begins, leaves cover, or changes animation state. Feeding that raw
    // displacement into the target pose makes the camera accelerate for one
    // frame, then stop when the path trace rejects it. Limit the requested
    // target change to a comfortable screen movement before interpolation.
    const float FollowSpeed=Current.Kind==ESnowfordDirectorShot::Establishing?1800.f:
        Current.Kind==ESnowfordDirectorShot::Tactical?1350.f:
        Current.Kind==ESnowfordDirectorShot::OverShoulder?850.f:
        Current.Kind==ESnowfordDirectorShot::Micro?1200.f:
        Current.Kind==ESnowfordDirectorShot::Ordnance?1450.f:1100.f;
    const FVector RequestedPivotDelta=Follow.Pivot-DesiredPose.Pivot;
    const FVector RequestedFlat(RequestedPivotDelta.X,RequestedPivotDelta.Y,0.);
    const bool bNeedsFollowMotion=RequestedFlat.Size()>12.f ||
        FMath::Abs(RequestedPivotDelta.Z)>12.f ||
        FMath::Abs(float(Follow.EyeHeight-DesiredPose.EyeHeight))>12.f ||
        FMath::Abs(float(Follow.Radius-DesiredPose.Radius))>12.f;
    const float RequestedFollowSpeed=bNeedsFollowMotion?FollowSpeed:0.f;
    const float BudgetAcceleration=RequestedFollowSpeed>FollowSpeedBudget?2200.f:3200.f;
    FollowSpeedBudget=FMath::Clamp(FMath::FInterpConstantTo(FollowSpeedBudget,
        RequestedFollowSpeed,DeltaSeconds,BudgetAcceleration),0.f,FollowSpeed);
    const float MaxTargetStep=FollowSpeedBudget*FMath::Max(DeltaSeconds,.001f)/
        FMath::Max(float(Alpha),.015f);
    FVector LimitedPivotDelta=RequestedPivotDelta;
    if(RequestedFlat.Size()>MaxTargetStep)
    {
        const FVector LimitedFlat=RequestedFlat.GetSafeNormal()*MaxTargetStep;
        LimitedPivotDelta.X=LimitedFlat.X;
        LimitedPivotDelta.Y=LimitedFlat.Y;
        UE_LOG(LogTemp,Verbose,TEXT("SnowfordDirector follow_clamp t=%.4f shot=%d stage=%d requested=%.0f allowed=%.0f speed=%.0f primary=%d secondary=%d"),
            Battle.Time,int32(Current.Kind),int32(Current.Stage),RequestedFlat.Size(),
            MaxTargetStep,FollowSpeed,Current.Primary,Current.Secondary);
    }
    LimitedPivotDelta.Z=FMath::Clamp(LimitedPivotDelta.Z,-MaxTargetStep,MaxTargetStep);
    Follow.Pivot=DesiredPose.Pivot+LimitedPivotDelta;
    const float MaxLensStep=MaxTargetStep;
    Follow.EyeHeight=FMath::Clamp(Follow.EyeHeight,DesiredPose.EyeHeight-MaxLensStep,
        DesiredPose.EyeHeight+MaxLensStep);
    Follow.Radius=FMath::Clamp(Follow.Radius,DesiredPose.Radius-MaxLensStep,
        DesiredPose.Radius+MaxLensStep);
    TargetPose.Pivot=FMath::Lerp(TargetPose.Pivot,Follow.Pivot,Alpha);
    TargetPose.EyeHeight=FMath::Lerp(TargetPose.EyeHeight,Follow.EyeHeight,Alpha);
    TargetPose.Radius=FMath::Lerp(TargetPose.Radius,Follow.Radius,Alpha);
    const float MaxYawRate=Current.Kind==EShot::Ordnance && Current.Stage>=2?90.f:
        Current.Kind==EShot::Establishing?7.f:
        Current.Kind==EShot::OverShoulder?8.f:
        Current.bSingleSubject?10.f:14.f;
    const float MaxPitchRate=Current.Kind==EShot::Ordnance && Current.Stage>=2?35.f:
        Current.Kind==EShot::Establishing?4.f:9.f;
    TargetPose.Look.Pitch+=FMath::Clamp(
        FRotator::NormalizeAxis(Follow.Look.Pitch-TargetPose.Look.Pitch)*Alpha,
        -MaxPitchRate*DeltaSeconds,MaxPitchRate*DeltaSeconds);
    TargetPose.Look.Yaw=FRotator::NormalizeAxis(TargetPose.Look.Yaw+FMath::Clamp(
        FRotator::NormalizeAxis(Follow.Look.Yaw-TargetPose.Look.Yaw)*Alpha,
        -MaxYawRate*DeltaSeconds,MaxYawRate*DeltaSeconds));
}

FSnowfordDirectorPose FSnowfordDirector::ShotMotionPose(float Progress,float Amount) const
{
    Progress=FMath::Clamp(Progress,0.f,1.f);
    Amount=FMath::Clamp(Amount,0.f,1.f);
    // The impact composition is the editorial payoff of the launch. Once it
    // has been selected, the blast and its consequence should breathe in a
    // locked frame. Applying the ordinary push/orbit offsets here used to
    // create a second movement immediately after an impact cut, especially
    // when the arrival pose was rejected by occlusion.
    if(Current.Kind==ESnowfordDirectorShot::Ordnance && Current.Stage==3 &&
       Current.bFollowedLaunch)return TargetPose;
    if(Current.Kind==ESnowfordDirectorShot::Ordnance && Current.Stage==2 &&
       Current.bProjectileFollow)return TargetPose;
    float YawSweep=0.f;
    float Push=0.f;
    float SideTravel=0.f;
    float Lift=0.f;
    switch(Current.Kind)
    {
        case ESnowfordDirectorShot::Establishing:
            YawSweep=6.f;Push=.035f;SideTravel=1500.f;Lift=260.f;break;
        case ESnowfordDirectorShot::Tactical:
            YawSweep=1.f;Push=.012f;SideTravel=160.f;Lift=0.f;break;
        case ESnowfordDirectorShot::Micro:
            YawSweep=3.f;Push=.025f;SideTravel=160.f;Lift=8.f;break;
        case ESnowfordDirectorShot::Ordnance:
            YawSweep=7.f;Push=.055f;SideTravel=320.f;Lift=70.f;break;
        case ESnowfordDirectorShot::Rescue:
            YawSweep=5.f;Push=.055f;SideTravel=230.f;Lift=45.f;break;
        case ESnowfordDirectorShot::Result:
            YawSweep=3.5f;Push=.025f;SideTravel=750.f;Lift=180.f;break;
        case ESnowfordDirectorShot::OverShoulder:
            YawSweep=1.3f;Push=.012f;SideTravel=35.f;Lift=5.f;break;
        default:break;
    }

    if(Current.Stage>=2)
    {
        YawSweep=2.f;Push=.035f;SideTravel=25.f;Lift=10.f;
    }
    if(bQuickShot)
    {
        YawSweep=2.f;
        Push=.045f;
        SideTravel=Current.Stage==1?23.f:46.f;
        Lift=12.f;
    }
    else if(Current.bSingleSubject && Current.Kind==EShot::Micro)
    {
        YawSweep=.8f;
        Push=.012f;
        SideTravel=Current.Stage==1?24.f:48.f;
        Lift=3.f;
    }
    else if(Current.bSingleSubject)
    {
        YawSweep=1.2f;
        Push=.018f;
        SideTravel=Current.Stage==1?28.f:45.f;
        Lift=5.f;
    }
    const float Sign=(Current.Key&1u)?1.f:-1.f;
    const float PushAlpha=Ease(Progress)*Amount;
    const float Parallax=FMath::Square(FMath::Sin(PI*Progress))*Amount;
    if(Progress<=0.f || Amount<=0.f)return TargetPose;
    const FVector Pivot=TargetPose.Pivot;
    FVector Camera=CameraLocation(TargetPose);
    Camera=Pivot+FRotator(0.,Sign*YawSweep*PushAlpha,0.).RotateVector(Camera-Pivot);
    Camera=Pivot+(Camera-Pivot)*(1.f-Push*PushAlpha);
    Camera+=FRotator(0.,TargetPose.Look.Yaw+90.f,0.).Vector()*
        (Sign*SideTravel*Parallax);
    Camera.Z+=Lift*Parallax;
    // An elevated look or shoulder framing keeps its pitch offset through the move.
    FSnowfordDirectorPose Pose=PoseFromCameraAndFocus(Camera,Pivot,TargetPose.FOV);
    Pose.Look.Pitch+=FRotator::NormalizeAxis(TargetPose.Look.Pitch-
        (Pivot-CameraLocation(TargetPose)).Rotation().Pitch);
    return Pose;
}

bool FSnowfordDirector::CameraHasGroundClearance(const ASnowfordController& Controller,
    const FVector& Camera)
{
    if(!Controller.GetWorld())return false;
    FHitResult Hit;
    return !Controller.GetWorld()->LineTraceSingleByChannel(Hit,Camera+FVector(0,0,16000.),
        Camera-FVector(0,0,16000.),ECC_Visibility,Controller.GroundQuery) ||
        Camera.Z-Hit.ImpactPoint.Z>=75.;
}

bool FSnowfordDirector::SubjectVisible(const ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,const FSnowfordDirectorPose& Pose,const FVector& Subject)
{
    const FVector Camera=CameraLocation(Pose);
    const FVector Local=Pose.Look.UnrotateVector(Subject-Camera);
    if(Local.X<=0.)return false;
    int32 Width=0,Height=0;
    Controller.GetViewportSize(Width,Height);
    const double Aspect=Width>0 && Height>0?double(Width)/double(Height):16./9.;
    const double HalfWidth=Local.X*FMath::Tan(FMath::DegreesToRadians(double(Pose.FOV)*.5));
    return FMath::Abs(Local.Y)<HalfWidth*.96 && FMath::Abs(Local.Z)<HalfWidth*.96/Aspect &&
        Battle.SpectatorCanSee(Camera,Subject);
}

bool FSnowfordDirector::ShoulderActionVisible(const FCombatFighter& Shooter,float Time,
    bool bShooterVisible,bool bOpponentVisible)
{
    // Acquisition still requires both people in MakeCandidate. A target
    // ducking behind cover shouldn't cut off a visible burst or its recoil.
    return Shooter.Active() && bShooterVisible &&
        (bOpponentVisible || Shooter.Firing() || Time-Shooter.LastShot<.85f ||
         Time-Shooter.LastIncoming<.9f || Shooter.Action==EAction::Aim);
}

bool FSnowfordDirector::ShotCompositionVisible(const ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,const FCandidate& Shot,const FSnowfordDirectorPose& Pose) const
{
    if(Shot.Kind==ESnowfordDirectorShot::Establishing || Shot.Kind==ESnowfordDirectorShot::Result)return true;
    if(!CameraHasGroundClearance(Controller,CameraLocation(Pose)))return false;
    auto IsVisible=[&](int32 Id,bool bAllowDown=false)
    {
        if(!Battle.Units.IsValidIndex(Id))return false;
        const FCombatFighter& Fighter=Battle.Units[Id];
        return (Fighter.Active() || (bAllowDown && !Fighter.bDead)) &&
            SubjectVisible(Controller,Battle,Pose,
                Fighter.Foot+FVector(0,0,Fighter.Active()?Fighter.HeadHeight():55.));
    };
    if(Shot.bSingleSubject)
    {
        if(!Battle.Units.IsValidIndex(Shot.Primary))return false;
        const auto& F=Battle.Units[Shot.Primary];
        if(!F.Active() || !SubjectVisible(Controller,Battle,Pose,
            F.Foot+FVector(0,0,F.HeadHeight()*.69)))return false;
        // The launcher's hands and posture are the story beat. A blocked
        // distant target may still be reached by the real projectile.
        if(Shot.Kind==ESnowfordDirectorShot::Ordnance && Shot.Stage==1)return true;
        if(Shot.Kind==EShot::Micro && Battle.Units.IsValidIndex(Shot.Secondary) &&
           Battle.Units[Shot.Secondary].Active() && Battle.Units[Shot.Secondary].Team!=F.Team)
        {
            // A close shot remains committed to its primary while the
            // opponent is behind cover. The next editorial decision can move
            // to a new angle when a genuinely stronger event appears.
            return true;
        }
        return true;
    }
    if(Shot.Kind==ESnowfordDirectorShot::Ordnance)
    {
        if(Shot.Stage==2)
        {
            if(SubjectVisible(Controller,Battle,Pose,Shot.Focus))return true;
            // A rolling grenade is only 4 cm above the ground. If it slips
            // behind a curb, keep a visible blast area, never an empty wall.
            return !Shot.bRocket && FVector::DistSquared2D(Shot.Focus,Shot.SecondaryFocus)<FMath::Square(360.) &&
                SubjectVisible(Controller,Battle,Pose,Shot.Focus+FVector(0,0,105.));
        }
        if(Shot.Stage==3 && Shot.bImpactSubject && Battle.Units.IsValidIndex(Shot.Secondary))
        {
            const auto& Victim=Battle.Units[Shot.Secondary];
            return SubjectVisible(Controller,Battle,Pose,
                Victim.Foot+FVector(0,0,Victim.Active()?Victim.HeadHeight():55.)) ||
                SubjectVisible(Controller,Battle,Pose,Shot.Focus+FVector(0,0,105.));
        }
        if(Shot.bFollowedLaunch)
            return SubjectVisible(Controller,Battle,Pose,Shot.Focus+FVector(0,0,85.)) ||
                SubjectVisible(Controller,Battle,Pose,Shot.Focus+FVector(0,0,135.));
        if(!SubjectVisible(Controller,Battle,Pose,Shot.Focus+FVector(0,0,65.)))return false;
        for(const auto& Fighter:Battle.Units)
            if(Fighter.Active() && FVector::DistSquared2D(Fighter.Foot,Shot.Focus)<FMath::Square(7000.) &&
               IsVisible(Fighter.Id))return true;
        return false;
    }
    if(Shot.Kind==ESnowfordDirectorShot::OverShoulder)
    {
        if(!Battle.Units.IsValidIndex(Shot.Primary))return false;
        const auto& F=Battle.Units[Shot.Primary];
        const bool bShooterVisible=IsVisible(Shot.Primary) ||
            SubjectVisible(Controller,Battle,Pose,F.Foot+FVector(0,0,F.HeadHeight()*.65));
        return ShoulderActionVisible(F,Battle.Time,bShooterVisible,IsVisible(Shot.Secondary));
    }
    if(Shot.Kind==ESnowfordDirectorShot::Rescue)
        return IsVisible(Shot.Primary) || IsVisible(Shot.Secondary,true);
    return IsVisible(Shot.Primary) && IsVisible(Shot.Secondary);
}

FSnowfordDirectorPose FSnowfordDirector::TransitionPose(float Progress) const
{
    if(Progress<=0.f)return StartPose;
    if(Progress>=1.f)return DesiredPose;
    const double Alpha=Ease(Progress);
    const double ArcWeight=FMath::Sin(PI*Alpha);
    FSnowfordDirectorPose Pose;
    Pose.Pivot=FMath::Lerp(StartPose.Pivot,DesiredPose.Pivot,Alpha);
    Pose.EyeHeight=FMath::Lerp(StartPose.EyeHeight,DesiredPose.EyeHeight,Alpha);
    Pose.Radius=FMath::Lerp(StartPose.Radius,DesiredPose.Radius,Alpha);
    Pose.Look=FRotator(FMath::Lerp(StartPose.Look.Pitch,DesiredPose.Look.Pitch,Alpha),
        StartPose.Look.Yaw+FRotator::NormalizeAxis(DesiredPose.Look.Yaw-StartPose.Look.Yaw)*Alpha,0.);
    Pose.FOV=FMath::Lerp(StartPose.FOV,DesiredPose.FOV,float(Alpha));

    const FVector From=CameraLocation(StartPose);
    const FVector To=CameraLocation(DesiredPose);
    FVector Camera=bOrbitWide?CameraLocation(Pose):FMath::Lerp(From,To,Alpha);
    const double Sign=(Current.Key&1u)?1.:-1.;
    const FVector Travel=(To-From).GetSafeNormal2D();
    const FVector Side(-Travel.Y,Travel.X,0.);
    if(Transition==ESnowfordDirectorTransition::Crane && Current.Kind==EShot::Establishing && !bOrbitWide)
    {
        // The endpoints already perform the large rise into the establishing
        // altitude. Add only a shallow cinematic arc for roof clearance, then
        // land exactly on the target height instead of overshooting it.
        const double Lift=FMath::Min(1800.,FMath::Abs(DesiredPose.EyeHeight-StartPose.EyeHeight)*.12);
        Camera+=FVector(0,0,Lift*ArcWeight)+Side*(Sign*ArcWeight*420.);
    }
    // Keep the path and viewing direction independent, as in the player rig.
    // Re-encode the pivot so UpdateRig reconstructs exactly this camera location.
    Pose.Pivot=Camera-(CameraLocation(Pose)-Pose.Pivot);
    return Pose;
}

FSnowfordDirectorPose FSnowfordDirector::BlendCameraPose(
    const FSnowfordDirectorPose& From,const FSnowfordDirectorPose& To,float Progress)
{
    const double Alpha=Ease(Progress);
    FSnowfordDirectorPose Pose;
    Pose.Pivot=FMath::Lerp(From.Pivot,To.Pivot,Alpha);
    Pose.EyeHeight=FMath::Lerp(From.EyeHeight,To.EyeHeight,Alpha);
    Pose.Radius=FMath::Lerp(From.Radius,To.Radius,Alpha);
    Pose.Look=FRotator(
        FMath::Lerp(From.Look.Pitch,To.Look.Pitch,Alpha),
        From.Look.Yaw+FRotator::NormalizeAxis(To.Look.Yaw-From.Look.Yaw)*Alpha,0.);
    Pose.FOV=FMath::Lerp(From.FOV,To.FOV,float(Alpha));

    // The controller reconstructs the physical camera from Pivot, EyeHeight,
    // Radius and yaw. Interpolating those values alone does not guarantee a
    // straight camera path, especially when the lens changes scale. Re-encode
    // the interpolated world position so the handoff and reframe begin and end
    // exactly on the poses that the audience has already seen.
    const FVector Camera=FMath::Lerp(CameraLocation(From),CameraLocation(To),Alpha);
    Pose.Pivot=Camera-(CameraLocation(Pose)-Pose.Pivot);
    return Pose;
}

void FSnowfordDirector::UpdatePose(ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,float DeltaSeconds)
{
    // A render hitch must not advance the camera by an entire missed interval.
    const float Step=FMath::Clamp(DeltaSeconds,0.f,.05f);
    if(bTransitioning)
    {
        TransitionElapsed+=Step;
        const float Progress=TransitionElapsed/FMath::Max(.001f,TransitionDuration);
        Controller.ApplyDirectorPose(TransitionPose(Progress),false);
        TraceCamera(Controller,Battle,DeltaSeconds,TEXT("transition"),FMath::Clamp(Progress,0.f,1.f));
        bTransitioning=Progress<1.f;
        return;
    }

    auto ApplyProjectileBlend=[&](const TCHAR* Phase)->bool
    {
        if(!bProjectileHandoff && !bProjectileReframe)return false;

        if(bProjectileHandoff || bProjectileReframe)
        {
            // Keep every projectile blend attached to the live projectile.
            // A fixed target lets a grenade move during the handoff and then
            // forces the follow camera to catch up on its first frame.
            const auto Matches=[&](const auto& Item)
            {
                return OrdnanceKey(Item.Owner,Item.Kind,Item.StoryStamp)==Current.Key;
            };
            if(const auto* P=Battle.Projectiles.FindByPredicate(Matches))
            {
                const FVector Raw=P->DisplayPoint(Battle.ProjectileAlpha());
                FVector Projectile=Raw;
                if(Current.bRocket && bPresentedProjectile)
                {
                    const float MaximumStep=float(FCombatThrow::RocketSpeed)*
                        FMath::Max(Step,.001f)*1.18f+45.f;
                    const FVector Delta=Raw-PresentedProjectile;
                    if(Delta.Size()>MaximumStep)Projectile=PresentedProjectile+
                        Delta.GetSafeNormal()*MaximumStep;
                }
                bPresentedProjectile=true;
                PresentedProjectile=Projectile;
                Current.Focus=Projectile;
                const FSnowfordDirectorPose LiveTarget=Current.bRocket?
                    MakeRocketFlightPose(Current.LaunchOrigin,Current.SecondaryFocus,
                        Projectile,RocketFlightSide,RocketFlightHeight):
                    MakeGrenadeFlightPose(Current.LaunchOrigin,Current.SecondaryFocus,
                        Projectile,RocketFlightSide,RocketFlightHeight);
                if(bProjectileHandoff)ProjectileHandoffTarget=LiveTarget;
                else ProjectileReframeTarget=LiveTarget;
                DesiredPose=TargetPose=Current.Pose=LiveTarget;
            }
        }

        const bool bHandoff=bProjectileHandoff;
        if(bHandoff)ProjectileHandoffElapsed+=Step;
        else ProjectileReframeElapsed+=Step;
        const float Elapsed=bHandoff?ProjectileHandoffElapsed:ProjectileReframeElapsed;
        const float Duration=bHandoff?ProjectileHandoffDuration:ProjectileReframeDuration;
        const float Progress=FMath::Clamp(Elapsed/FMath::Max(.001f,Duration),0.f,1.f);
        const FSnowfordDirectorPose& From=bHandoff?ProjectileHandoffStart:ProjectileReframeStart;
        const FSnowfordDirectorPose& To=bHandoff?ProjectileHandoffTarget:ProjectileReframeTarget;
        const FSnowfordDirectorPose Pose=BlendCameraPose(From,To,Progress);
        const FVector Camera=CameraLocation(Pose);
        const FVector Actual=Controller.Rig->GetActorLocation();
        const bool bPathClear=Camera.Equals(Actual,.01) || Battle.SpectatorCanSee(Actual,Camera);
        const bool bGroundClear=CameraHasGroundClearance(Controller,Camera);
        const bool bVisible=bPathClear && ShotCompositionVisible(Controller,Battle,Current,Pose);
        LostCompositionSeconds=bVisible?0.f:LostCompositionSeconds+Step;
        if(bPathClear && bGroundClear)Controller.ApplyDirectorPose(Pose,false);
        TraceCamera(Controller,Battle,DeltaSeconds,Phase,Progress,bPathClear,bGroundClear);
        if(Progress>=1.f)
        {
            if(bHandoff)
            {
                bProjectileHandoff=false;
                TargetPose=DesiredPose=ProjectileHandoffTarget;
                Current.Pose=ProjectileHandoffTarget;
            }
            else
            {
                bProjectileReframe=false;
                TargetPose=DesiredPose=ProjectileReframeTarget;
                Current.Pose=ProjectileReframeTarget;
                ProjectileOcclusionSeconds=0.f;
            }
        }
        return true;
    };

    if(ApplyProjectileBlend(bProjectileHandoff?TEXT("projectile_handoff"):
        TEXT("projectile_reframe")))return;

    OrbitSeconds+=Step;
    const bool bFollowing=Current.bSingleSubject || Current.Kind==EShot::OverShoulder || Current.Stage==2 ||
        (Current.Stage==3 && Current.bImpactSubject);
    UpdateShotTracking(Controller,Battle,bFollowing?Step:Step*Ease(OrbitSeconds/.65f));
    if(ApplyProjectileBlend(TEXT("projectile_reframe")))return;
    const float Progress=FMath::Clamp(OrbitSeconds/FMath::Max(1.f,ShotMotionDuration),0.f,1.f);
    float RequestedAmount=0.f;
    for(const float Amount:{1.f,.65f,.30f})
        if(ShotCompositionVisible(Controller,Battle,Current,ShotMotionPose(Progress,Amount)))
        {
            RequestedAmount=Amount;
            break;
        }
    MotionAmount=FMath::FInterpTo(MotionAmount,RequestedAmount,Step,3.f);
    const FSnowfordDirectorPose Pose=ShotMotionPose(Progress,MotionAmount);
    const bool bWide=Current.Kind==ESnowfordDirectorShot::Establishing || Current.Kind==ESnowfordDirectorShot::Result;
    const FVector Camera=CameraLocation(Pose);
    const FVector Actual=Controller.Rig->GetActorLocation();
    const bool bPathClear=bWide || Camera.Equals(Actual,.01) || Battle.SpectatorCanSee(Actual,Camera);
    const bool bVisible=bPathClear && ShotCompositionVisible(Controller,Battle,Current,Pose);
    LostCompositionSeconds=bVisible?0.f:LostCompositionSeconds+Step;
    // Do not move into a wall or down through the ground while retiring a shot.
    const bool bGroundClear=CameraHasGroundClearance(Controller,Camera);
    const bool bApplied=bPathClear && bGroundClear;
    if(bApplied)
        Controller.ApplyDirectorPose(Pose,false);
    const TCHAR* CameraPhase=!bApplied?TEXT("blocked"):
        Current.Kind==ESnowfordDirectorShot::Ordnance && Current.Stage==2 &&
        Current.bProjectileFollow?(Current.bRocket?TEXT("rocket_follow"):TEXT("grenade_follow")):
        TEXT("hold");
    TraceCamera(Controller,Battle,DeltaSeconds,CameraPhase,Progress,bPathClear,bGroundClear);
#if WITH_EDITOR
    // Optional real viewport samples for checking composition and occlusion.
    static const bool bCapture=FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorCapture"));
    if(bCapture && !FScreenshotRequest::IsScreenshotRequested())
    {
        static const FString CaptureSession=FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"));
        float At=.26f;
        int32 Sample=0;
        bool bCaptureThisFrame=false;
        if(LostCompositionSeconds>=.24f && LostCompositionSeconds-Step<.24f)
        {
            Sample=9;
            bCaptureThisFrame=true;
        }
        else if(Current.Stage==1 && bSawRelease)
        {
            At=Current.PredictedSeconds+.065f;
            bCaptureThisFrame=OrbitSeconds>=At && OrbitSeconds-Step<At;
        }
        else if(Current.Stage==2)
        {
            static constexpr float FlightSamples[]={.035f,.16f,.30f};
            for(int32 I=0;I<UE_ARRAY_COUNT(FlightSamples);++I)
                if(OrbitSeconds>=FlightSamples[I] && OrbitSeconds-Step<FlightSamples[I])
                {
                    Sample=I+1;
                    bCaptureThisFrame=true;
                    break;
                }
        }
        else if(Current.Stage==3)
        {
            static constexpr float ImpactSamples[]={.12f,.50f};
            for(int32 I=0;I<UE_ARRAY_COUNT(ImpactSamples);++I)
                if(OrbitSeconds>=ImpactSamples[I] && OrbitSeconds-Step<ImpactSamples[I])
                {
                    Sample=I+1;
                    bCaptureThisFrame=true;
                    break;
                }
        }
        else bCaptureThisFrame=OrbitSeconds>=At && OrbitSeconds-Step<At;
        if(bCaptureThisFrame)
        {
            const FString File=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Snowford/Director")/
                FString::Printf(TEXT("%s_%07d_shot%d_stage%d_quick%d_sample%d%s.png"),*CaptureSession,
                    FMath::RoundToInt(Battle.Time*1000.f),
                    int32(Current.Kind),int32(Current.Stage),QuickShotCount,
                    Sample,
                    Current.Stage==1 && bSawRelease?TEXT("_release"):TEXT("")));
            IFileManager::Get().MakeDirectory(*FPaths::GetPath(File),true);
            UE_LOG(LogTemp,Display,TEXT("SnowfordDirector capture t=%.3f shot=%d stage=%d seq=%d key=%llu sample=%d lost=%.2f file=%s"),
                Battle.Time,int32(Current.Kind),int32(Current.Stage),TraceShotIndex,Current.Key,Sample,LostCompositionSeconds,*File);
            FScreenshotRequest::RequestScreenshot(File,false,false);
        }
    }
#endif
}

void FSnowfordDirector::UpdateRhythm(const ACombatBattleSimulation& Battle,float DeltaSeconds)
{
    float Pressure=0.f;
    const float T=Battle.Time;
    for(const auto& F:Battle.Units)
    {
        if(F.Active())
        {
            if(F.Firing())Pressure+=.14f;
            if(T-F.LastShot<1.35f)Pressure+=.08f;
            if(T-F.LastIncoming<1.25f)Pressure+=.12f;
        }
        else if(!F.bDead && T-F.DownAt<1.2f)
            Pressure+=.10f;
    }
    Pressure=FMath::Clamp(Pressure,0.f,1.f);
    const float Previous=RhythmIntensity;
    const float Speed=Pressure>RhythmIntensity?1.55f:.26f;
    RhythmIntensity=FMath::FInterpTo(RhythmIntensity,Pressure,DeltaSeconds,Speed);
    RhythmTrend=FMath::Clamp((RhythmIntensity-Previous)/FMath::Max(DeltaSeconds,.001f),-1.f,1.f);

    if(RhythmIntensity>.18f)
    {
        const float Forecast=FMath::Clamp(FMath::Max(0.f,RhythmTrend)*.35f,0.f,.22f);
        RhythmBudget=FMath::Min(12.f,RhythmBudget+
            DeltaSeconds*(.25f+RhythmIntensity*.55f+Forecast));
    }
    else RhythmBudget=FMath::Max(0.f,RhythmBudget-DeltaSeconds*.20f);
}

bool FSnowfordDirector::CanFilmPreparation(double Now) const
{
    if(!bHasShot || bTransitioning || Current.Kind==EShot::Ordnance || Current.Kind==EShot::Result)
        return false;
    // A withdrawn attack should not consume the cooldown for a real launch.
    if(Now-LastPreparation<2.35 || Now-LastRelease<3.25)return false;
    const double Age=Now-ShotStarted;
    // A long establishing move already showed the field. Do not lock out
    // the next wind-up for a second full establishing hold after it settles.
    if(Current.Kind==EShot::Establishing)
        return Age>=FMath::Clamp(2.15-double(TransitionDuration),.95,1.65);
    if(bQuickShot)return Age>=FMath::Min(1.15,double(ShotMotionDuration));
    return Age>=1.15;
}

FSnowfordDirector::FCandidate FSnowfordDirector::FindPreparation(ASnowfordController& Controller,
    ACombatBattleSimulation& Battle,double Now) const
{
    FCandidate Best;
    Best.bValid=false;
    for(const auto& F:Battle.Units)
    {
        const auto& P=F.Pending;
        if(!F.Active() || !F.Throwing() || P.Owner!=F.Id || P.Kind==ECombatPayload::Smoke)continue;
        if(F.bDressing || F.Suppression>70 || F.Health<(P.IsRocket()?22:32))continue;
        const float Until=P.Release-Battle.Time;
        if(Until<MinimumPreparationLead || Until>FCombatThrow::WindupFor(P.Kind)+.04f)continue;
        const uint64 Key=OrdnanceKey(F.Id,P.Kind,P.StoryStamp);
        if(History.ContainsByPredicate([&](const FHistory& H){return H.Key==Key && Now-H.At<8.;}))continue;
        const float Score=(P.IsRocket()?111.f:106.f)+Until*5.f;
        if(Best.bValid && Score<=Best.Score)continue;
        FCandidate Source=MakeCandidate(Controller,Battle,EShot::Ordnance,Score,Key,
            F.Foot,P.ReservedArea(),F.Id,INDEX_NONE,true,Until,true,1);
        // Preserve the reported target through flight. Its position must not
        // influence the launch composition or imply a confirmed hit.
        Source.Secondary=P.Beneficiary;
        Source.bRocket=P.IsRocket();
        if(P.IsRocket() && Battle.Units.IsValidIndex(P.Beneficiary) &&
           Battle.Units[P.Beneficiary].Active())
        {
            Source.Pose=MakeRocketLaunchPose(F,Battle.Units[P.Beneficiary].Foot,Key);
            const bool bShooterVisible=SubjectVisible(Controller,Battle,Source.Pose,
                F.Foot+FVector(0,0,F.HeadHeight()*.70));
            const bool bTargetVisible=SubjectVisible(Controller,Battle,Source.Pose,
                Battle.Units[P.Beneficiary].Foot+
                    FVector(0,0,Battle.Units[P.Beneficiary].HeadHeight()*.72));
            Source.bValid=Source.bValid && bShooterVisible;
            if(Source.bValid && !bTargetVisible)Source.Score-=9.f;
        }
        else if(!P.IsRocket())
        {
            const FVector ThrowTarget=Battle.Units.IsValidIndex(P.Beneficiary) &&
                Battle.Units[P.Beneficiary].Active()?Battle.Units[P.Beneficiary].Foot:
                P.ReservedArea();
            Source.SecondaryFocus=ThrowTarget;
            Source.Pose=MakeGrenadeThrowPose(F,ThrowTarget,Key);
            // The thrower is the required subject. The target sector is a
            // framing aid and may be behind cover, so it does not invalidate
            // the shot when the handoff still has a readable silhouette.
            Source.bValid=Source.bValid &&
                SubjectVisible(Controller,Battle,Source.Pose,
                    F.Foot+FVector(0,0,F.HeadHeight()*.70));
        }
        if(Source.bValid)Best=Source;
    }
    return Best;
}

bool FSnowfordDirector::CanBeginQuickSequence(double Now) const
{
    const double Age=Now-ShotStarted;
    return Now>=NextQuickSequence && RhythmIntensity>=.74f && RhythmBudget>=1.15f &&
        ((Current.Kind==EShot::Establishing && Age>=3.) ||
         (Current.Kind==EShot::Tactical && Age>=2.9));
}

bool FSnowfordDirector::CanContinueQuickSequence(double Now) const
{
    return QuickShotCount<MaximumQuickShots && Now-QuickSequenceStarted+1.70<=QuickSequenceLimit &&
        RhythmIntensity>=.56f;
}

void FSnowfordDirector::EndQuickSequence(double Now)
{
    bQuickShot=false;
    QuickShotCount=0;
    NextQuickSequence=Now+QuickSequenceCooldown;
}

FSnowfordDirector::FCandidate FSnowfordDirector::FindQuickCut(const TArray<FCandidate>& Candidates,double Now) const
{
    FCandidate Best;
    Best.bValid=false;
    for(const FCandidate& C:Candidates)
    {
        if(!C.bValid || !IsDetail(C.Kind) || !C.bFreshAction || C.Score<(bQuickShot?80.f:84.f))continue;
        if(bHasLocalAnchor && C.Kind!=EShot::Establishing && C.Kind!=EShot::Result &&
           C.Kind!=EShot::Ordnance && !IsMajorInterrupt(C) &&
           FVector::Dist2D(C.Focus,LocalAnchor)>MaximumLocalChapterHop)
            continue;
        if(History.ContainsByPredicate([&](const FHistory& H)
        {
            return H.Key==C.Key && (Now-H.At<5. || (bQuickShot && H.At>=QuickSequenceStarted));
        }))continue;
        FCandidate Option=C;
        if(bQuickShot || IsDetail(Current.Kind))
        {
            const bool bSameActor=C.Primary==Current.Primary;
            const bool bSameExchange=Current.Primary==C.Secondary && Current.Secondary==C.Primary;
            const bool bNewFraming=C.Kind!=Current.Kind || C.bSingleSubject!=Current.bSingleSubject;
            const float ShotDistance=FVector::Dist2D(C.Focus,Current.Focus);
            const bool bNear=ShotDistance<=5500.f;
            // A reverse angle can preserve the same exchange only while it
            // remains in the same local battlefield. Do not use the shared
            // pair as an excuse to jump across the whole map.
            if(!bNear && (!bSameActor && !bSameExchange || ShotDistance>8500.f))continue;
            if(bSameActor && (!bNewFraming ||
                FVector::DistSquared(CameraLocation(C.Pose),CameraLocation(DesiredPose))<FMath::Square(225.)))
                continue;
            if(bSameActor || bSameExchange)
            {
                // A reverse shot or a change of scale preserves screen direction.
                const FVector Axis=(Current.SecondaryFocus-Current.Focus).GetSafeNormal2D();
                const FVector Side(-Axis.Y,Axis.X,0.);
                const double Before=FVector::DotProduct(CameraLocation(DesiredPose)-Current.Focus,Side);
                const double After=FVector::DotProduct(CameraLocation(C.Pose)-Current.Focus,Side);
                if(FMath::Abs(Before)>60. && FMath::Abs(After)>60. && Before*After<0.)continue;
            }
            if(bSameExchange)Option.Score+=12.f;
            if(C.Kind==Current.Kind && C.bSingleSubject==Current.bSingleSubject)Option.Score-=12.f;
            if(bSameActor)Option.Score-=5.f;
            if(bNewFraming)Option.Score+=6.f;
        }
    else if(Current.Kind==EShot::Ordnance)
        {
            const bool bNearby=FVector::DistSquared2D(C.Focus,Current.Focus)<FMath::Square(5500.);
            if(!bNearby && C.Secondary!=Current.Primary)continue;
        // The impact follows the launcher's event even when the blast moves
        // slightly outside the original frame.
        if(Current.Stage>=2 && C.Kind==EShot::Ordnance && C.Key!=Current.Key)
            continue;
        }
        else if(C.Kind==EShot::OverShoulder)Option.Score+=3.f;
        if(!Best.bValid || Option.Score>Best.Score)Best=Option;
    }
    return Best;
}

FSnowfordDirectorPose FSnowfordDirector::MakeArrivalPose(const FVector& Start,const FVector& End,
    const FVector& SourceCamera,bool bRocket)
{
    const FVector Axis=(End-Start).GetSafeNormal2D();
    const FVector Side(-Axis.Y,Axis.X,0.);
    const double Sign=FVector::DotProduct(SourceCamera-Start,Side)<0.?-1.:1.;
    // Stay on the launch side of the line. Look back along the incoming
    // rocket, or across a grenade's shorter arc, leaving space for the blast.
    const FVector Camera=End+Axis*(bRocket?1580.:480.)+
        Side*Sign*(bRocket?685.:1340.)+FVector(0,0,bRocket?590.:1150.);
    return PoseFromCameraAndFocus(Camera,End+FVector(0,0,135.),bRocket?60.f:55.f);
}

bool FSnowfordDirector::AdvanceOrdnance(ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,double Now)
{
    if(Current.Stage==3)
    {
        // A very short flight can land before the render thread completes its
        // handoff. The impact composition owns the camera from this point.
        bProjectileHandoff=false;
        bProjectileReframe=false;
        const float Age=float(Now-ShotStarted);
        const float MandatoryImpactHold=Current.bImpactSubject?.55f:.32f;
        return Age<ShotMotionDuration &&
            (Age<MandatoryImpactHold || LostCompositionSeconds<CompositionGraceSeconds);
    }
    const auto Matches=[&](const auto& Item)
    {
        return OrdnanceKey(Item.Owner,Item.Kind,Item.StoryStamp)==Current.Key;
    };
    const auto* P=Battle.Projectiles.FindByPredicate(Matches);
    const auto* B=P?nullptr:Battle.Blasts.FindByPredicate(Matches);
    if(!P && !B)
    {
        // A soldier can cancel during wind-up. Never substitute another
        // projectile, including a second attack by the same soldier.
        return Now-ShotStarted<ShotMotionDuration && LostCompositionSeconds<.55f;
    }
    const float Release=P?P->Release:B->Release;
    const bool bRocket=P?P->IsRocket():B->Kind==ECombatPayload::RPG;
    const auto Lens=CurrentPose(Controller);
    if(Current.Stage==1 && !bSawRelease)
    {
        bSawRelease=true;
        LastRelease=Now;
        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector release_in_frame t=%.2f primary=%d payload=%s visible=%d key=%llu"),
            Release,Current.Primary,bRocket?TEXT("rpg"):TEXT("frag"),
            int32(ShotCompositionVisible(Controller,Battle,Current,Lens)),Current.Key);
    }
    if(P && Current.Stage==2)
    {
        // Stay on this event until the projectile really lands. Occlusion for
        // a few frames must not hand the film to a different event.
        return Battle.Time<=P->Arrival()+.08f;
    }
    if(Current.Stage==1)
    {
        // Leave a few frames for recoil. Decide on simulation time, even
        // when a low render rate steps straight from wind-up to a live blast.
        if(Battle.Time-Release<(bRocket?.105f:.32f) ||
           Now-ShotStarted<(bRocket?.20:.42))return true;
        if(P)
        {
            // Keep the same event identity from the launcher's shoulder into
            // a close action-match flight frame. The real impact then becomes
            // the next beat with its own landing composition.
            Current.Stage=2;
            Current.bSingleSubject=false;
            Current.bFollowedLaunch=true;
            Current.bProjectileFollow=false;
            Current.Focus=P->DisplayPoint(Battle.ProjectileAlpha());
            Current.SecondaryFocus=P->End;
            Current.Pose=Lens;
            bPresentedProjectile=true;
            PresentedProjectile=Current.Focus;
            bProjectileHandoff=false;
            bProjectileReframe=false;
            ProjectileHandoffElapsed=0.f;
            ProjectileReframeElapsed=0.f;
            ProjectileOcclusionSeconds=0.f;
            ProjectileReframeCount=0;
            ShotStarted=Now;
            ShotMotionDuration=FMath::Clamp(P->Arrival()-Battle.Time+.35f,.70f,3.35f);
            TargetPose=DesiredPose=Lens;
            OrbitSeconds=0.f;
            LostCompositionSeconds=0.f;

            bool bFlightCut=false;
            bool bProjectileVisible=false;
            float ChosenSide=1.f;
            float ChosenHeight=420.f;
            // Both RPGs and grenades get a deliberate flight composition.
            // Keep one side of the action line and change side only when the
            // selected line of sight is genuinely blocked.
            {
                const FVector Axis=(P->End-P->Start).GetSafeNormal2D();
                const FVector Side(-Axis.Y,Axis.X,0.);
                const float PreferredSide=FVector::DotProduct(
                    CameraLocation(Current.Pose)-Current.LaunchOrigin,Side)>=0.?1.f:-1.f;
                const float SideOptions[]={PreferredSide,-PreferredSide};
                FSnowfordDirectorPose FlightPose=Lens;
                for(const float SideSign:SideOptions)
                {
                    bool bFound=false;
                    const float HeightOptions[]={bRocket?420.f:320.f,
                        bRocket?680.f:420.f,bRocket?980.f:560.f};
                    for(const float Height:HeightOptions)
                    {
                        const auto Option=bRocket?
                            MakeRocketFlightPose(Current.LaunchOrigin,P->End,Current.Focus,
                                SideSign,Height):
                            MakeGrenadeFlightPose(Current.LaunchOrigin,P->End,Current.Focus,
                                SideSign,Height);
                        const bool bVisible=CameraHasGroundClearance(Controller,CameraLocation(Option)) &&
                            SubjectVisible(Controller,Battle,Option,Current.Focus);
                        if(!bVisible)continue;
                        FlightPose=Option;
                        ChosenSide=SideSign;
                        ChosenHeight=Height;
                        bProjectileVisible=true;
                        bFound=true;
                        break;
                    }
                    if(bFound)break;
                }
                if(bProjectileVisible)
                {
                    RocketFlightSide=ChosenSide;
                    RocketFlightHeight=ChosenHeight;
                    Current.bProjectileFollow=true;
                    Current.Pose=FlightPose;
                    TargetPose=FlightPose;
                    // Hide a long relocation behind the action. If launch and
                    // chase are adjacent, preserve the same lens without an
                    // extra edit.
                    const float CameraTravel=FVector::Dist(CameraLocation(Lens),
                        CameraLocation(FlightPose));
                    const bool bNeedFlightCut=CameraTravel>900.f ||
                        AngleDistance(Lens.Look.Yaw,FlightPose.Look.Yaw)>24.f;
                    if(bNeedFlightCut)
                    {
                        DesiredPose=FlightPose;
                        bProjectileHandoff=false;
                        Controller.ApplyDirectorPose(FlightPose,true);
                        bCameraTraceCut=true;
                        LastCut=Now;
                        bFlightCut=true;
                    }
                    else
                    {
                        // A nearby flight composition earns a short action
                        // match. It must never be installed wholesale on the
                        // next frame, because that makes a hand grenade look
                        // like a camera teleport even when the lens only needs
                        // a few hundred centimetres of repositioning.
                        ProjectileHandoffStart=Lens;
                        ProjectileHandoffTarget=FlightPose;
                        ProjectileHandoffElapsed=0.f;
                        // Use peak rates for the eased path. The old short
                        // handoff could rotate at 140 deg/s and leave a
                        // grenade behind while the blend was ending.
                        const float HandoffYaw=AngleDistance(Lens.Look.Yaw,
                            FlightPose.Look.Yaw);
                        const float HandoffPitch=AngleDistance(Lens.Look.Pitch,
                            FlightPose.Look.Pitch);
                        ProjectileHandoffDuration=FMath::Clamp(
                            FMath::Max3(.34f,CameraTravel/2400.f,
                                FMath::Max(HandoffYaw/43.f,HandoffPitch/34.f)),
                            .34f,.95f);
                        bProjectileHandoff=true;
                        DesiredPose=FlightPose;
                    }
                }
            }
            UE_LOG(LogTemp,Display,TEXT("SnowfordDirector flight t=%.2f primary=%d payload=%s arrival=%.2f visible=%d rocketfr=%d cut=%d side=%.0f lift=%.0f camera=(%.0f,%.0f,%.0f) key=%llu"),
                Battle.Time,Current.Primary,bRocket?TEXT("rpg"):TEXT("frag"),P->Arrival(),
                int32(ShotCompositionVisible(Controller,Battle,Current,Current.Pose)),
                int32(bProjectileVisible),int32(bFlightCut),ChosenSide,ChosenHeight,
                CameraLocation(Current.Pose).X,CameraLocation(Current.Pose).Y,
                CameraLocation(Current.Pose).Z,Current.Key);
            return true;
        }
    }

    // The blast is the continuation of this launch, including short grenades
    // whose projectile completed before the next rendered frame.
    Current.Stage=3;
    Current.bSingleSubject=false;
    Current.Focus=B->Origin;
    Current.bFollowedLaunch=true;
    Current.bImpactSubject=false;
    // Follow the exact damage recipients recorded by the combat simulation.
    // Same-frame rifle fire must not be mistaken for blast damage.
    if(!B->Affected.IsEmpty())
        for(const int32 Id:B->Affected)
            if(Battle.Units.IsValidIndex(Id))
            {
                Current.Secondary=Id;
                Current.bImpactSubject=true;
                break;
            }
    Current.Storey=Battle.IsInside(0,B->Origin)?1:0;
    ShotStarted=Now;
    ShotMotionDuration=Current.bImpactSubject?(bRocket?2.15f:1.8f):1.15f;
    const FSnowfordDirectorPose Arrival=MakeArrivalPose(Current.LaunchOrigin,B->Origin,
        CameraLocation(Lens),bRocket);
    const bool bArrivalVisible=CameraHasGroundClearance(Controller,CameraLocation(Arrival)) &&
        ShotCompositionVisible(Controller,Battle,Current,Arrival);
    const FVector FromCamera=CameraLocation(Lens);
    const FVector ArrivalCamera=CameraLocation(Arrival);
    const bool bArrivalCut=bArrivalVisible &&
        (FVector::Dist(FromCamera,ArrivalCamera)>250. ||
         AngleDistance(Lens.Look.Yaw,Arrival.Look.Yaw)>15.f);
    TargetPose=DesiredPose=bArrivalVisible?Arrival:Lens;
    Current.Pose=DesiredPose;
    if(bArrivalCut)
    {
        // Match the impact with a safe landing angle. A cut at the blast
        // masks the reposition and avoids a fast cross-map camera sweep.
        Controller.ApplyDirectorPose(Arrival,true);
        bCameraTraceCut=true;
    }
    OrbitSeconds=0.f;
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector impact t=%.2f primary=%d victim=%d followed=%d lensvis=%d arrivalvis=%d cut=%d distance=%.0f yawdelta=%.1f key=%llu"),
        B->Born,Current.Primary,Current.Secondary,int32(Current.bFollowedLaunch),
        int32(ShotCompositionVisible(Controller,Battle,Current,Lens)),int32(bArrivalVisible),
        int32(bArrivalCut),FVector::Dist(FromCamera,ArrivalCamera),
        AngleDistance(Lens.Look.Yaw,Arrival.Look.Yaw),Current.Key);
    return true;
}

bool FSnowfordDirector::Tick(ASnowfordController& Controller,ACombatBattleSimulation* Battle,
    float DeltaSeconds,double Now,bool bAllowed)
{
    if(!bAllowed || !Battle || Battle->IsDeploying())
    {
        if(bActive)MarkPlayerActivity(Now);
        return false;
    }

    if(!bActive)
    {
        LastPlayerFocus=Controller.Pivot;
        if(Now-LastPlayerActivity<3.)return false;
        bActive=true;
        bHasShot=false;
        LastDecision=Now-.5;
    }

    UpdateRhythm(*Battle,DeltaSeconds);
    const double Age=Now-ShotStarted;
    const bool bQuickReady=bQuickShot && (Age>=ShotMotionDuration ||
        (Age>=.95 && LostCompositionSeconds>=CompositionGraceSeconds));
    const bool bOrdnance=bHasShot && Current.Kind==EShot::Ordnance;
    const auto HoldCurrentShot=[&]()
    {
        const float PreviousProgress=FMath::Clamp(OrbitSeconds/
            FMath::Max(1.f,ShotMotionDuration),0.f,1.f);
        ShotStarted=Now;
        ShotMotionDuration=ShotMaximumHold(Current.Kind,RhythmIntensity);
        // Extending a hold must not rewind the editorial move. Preserve the
        // normalized phase when the duration changes, otherwise a nearly
        // finished push can jump back to its opening arc in one frame.
        OrbitSeconds=PreviousProgress*ShotMotionDuration;
    };
    // Once committed, poll only the actual launch, not the full candidate
    // list. A rocket may have already landed by the next ordinary decision.
    if(!bTransitioning && bOrdnance && !Battle->bFinished && AdvanceOrdnance(Controller,*Battle,Now))
    {
        UpdatePose(Controller,*Battle,DeltaSeconds);
        return true;
    }

    if(!Battle->bFinished && CanFilmPreparation(Now) && Now-LastPreparationCheck>=PreparationCheckInterval)
    {
        LastPreparationCheck=Now;
        const FCandidate Preparation=FindPreparation(Controller,*Battle,Now);
        if(Preparation.bValid)
        {
            if(bQuickShot)EndQuickSequence(Now);
            BeginCandidate(Controller,*Battle,Preparation,Now,false,true);
            LastPreparation=LastDecision=Now;
            TraceCamera(Controller,*Battle,DeltaSeconds,TEXT("hold"),0.f);
            return true;
        }
    }

    const double Interval=RhythmIntensity>.45f?.16:.34;
    if(!bTransitioning && (!bHasShot || bOrdnance || bQuickReady ||
        (Battle->bFinished && Current.Kind!=EShot::Result) || (!bQuickShot && Current.Kind!=EShot::Result && Now-LastDecision>=Interval)))
    {
        TArray<FCandidate> Candidates;
        GatherCandidates(Controller,*Battle,Now,Candidates);
        const FCandidate& Wide=Candidates[0];
        const bool bMajorAction=Candidates.ContainsByPredicate([](const FCandidate& Candidate)
        {
            return Candidate.bValid && Candidate.bUrgent && IsMajorInterrupt(Candidate);
        });
        const auto PreserveLocalChapter=[&](const FCandidate& Best)
        {
            if(!ShouldBlockLocalHop(Best,Now))return false;
            if(LostCompositionSeconds>=CompositionGraceSeconds)
            {
                if(bQuickShot)EndQuickSequence(Now);
                BeginCandidate(Controller,*Battle,Wide,Now,false,false,false,true);
            }
            else HoldCurrentShot();
            return true;
        };
        const bool bLocalChapterComplete=bHasLocalAnchor && !bMajorAction &&
            Now-LocalStarted>=24. && Now-LastMacro>=MacroMinimumInterval;
        const bool bHoldExpired=OrbitSeconds>=ShotMotionDuration || Age>=ShotMaximumHold(Current.Kind,RhythmIntensity);
        if(Battle->bFinished)
        {
            if(bQuickShot)EndQuickSequence(Now);
            const auto* Result=Candidates.FindByPredicate([](const FCandidate& C){return C.Kind==EShot::Result;});
            if(Result && (!bHasShot || !SameSubject(*Result,Current)))BeginCandidate(Controller,*Battle,*Result,Now,!bHasShot);
        }
        else if(!bHasShot)BeginCandidate(Controller,*Battle,Wide,Now,true);
        else if(bLocalChapterComplete)
        {
            if(bQuickShot)EndQuickSequence(Now);
            BeginCandidate(Controller,*Battle,Wide,Now);
        }
        else if(!bOrdnance && ShouldBlockLocalHop(SelectBest(Controller,*Battle,Now,Candidates),Now))
        {
            if(LostCompositionSeconds>=CompositionGraceSeconds)
            {
                if(bQuickShot)EndQuickSequence(Now);
                BeginCandidate(Controller,*Battle,Wide,Now,false,false,false,true);
            }
            else if(bHoldExpired)HoldCurrentShot();
        }
        else if(bQuickShot)
        {
            const FCandidate Next=FindQuickCut(Candidates,Now);
            if(CanContinueQuickSequence(Now) && Next.bValid)
            {
                ++QuickShotCount;
                BeginCandidate(Controller,*Battle,Next,Now,false,true,true);
            }
            else
            {
                EndQuickSequence(Now);
                const FCandidate Best=SelectBest(Controller,*Battle,Now,Candidates);
                const bool bMacroTooSoon=Best.bValid && Best.Kind==EShot::Establishing &&
                    Current.Kind!=EShot::Establishing && Now-LastMacro<MacroMinimumInterval &&
                    LostCompositionSeconds<CompositionGraceSeconds;
                if(bMacroTooSoon || (Best.bValid && SameSubject(Best,Current) &&
                    LostCompositionSeconds<CompositionGraceSeconds))HoldCurrentShot();
                else if(!PreserveLocalChapter(Best) &&
                    (Best.bValid || bHoldExpired))
                    BeginCandidate(Controller,*Battle,Best.bValid?Best:Wide,Now,false,true);
            }
        }
        else if(CanBeginQuickSequence(Now))
        {
            const FCandidate Quick=FindQuickCut(Candidates,Now);
            if(Quick.bValid)
            {
                QuickSequenceStarted=Now;
                QuickShotCount=1;
                BeginCandidate(Controller,*Battle,Quick,Now,false,true,true);
            }
            else
            {
                const FCandidate Best=SelectBest(Controller,*Battle,Now,Candidates);
                if(!PreserveLocalChapter(Best) &&
                    ((Best.bValid && ShouldSwitch(Best,Now)) || bHoldExpired))
                    BeginCandidate(Controller,*Battle,Best.bValid?Best:Wide,Now);
            }
        }
        else if(bOrdnance || (Current.Kind!=EShot::Establishing &&
            (bHoldExpired || LostCompositionSeconds>=CompositionGraceSeconds)))
        {
            // Give a live exchange room for one more angle before returning
            // to geography. Cap the time away from the overall situation.
            const FCandidate Follow=FindQuickCut(Candidates,Now);
            const float Remaining=float(18.-(Now-LocalStarted));
            if(Remaining>=1.45f && RhythmIntensity>=.40f && Follow.bValid)
            {
                BeginCandidate(Controller,*Battle,Follow,Now);
                ShotMotionDuration=FMath::Min(ShotMotionDuration,Remaining);
            }
            else
            {
                const FCandidate Best=SelectBest(Controller,*Battle,Now,Candidates);
                const bool bMacroTooSoon=Best.bValid && Best.Kind==EShot::Establishing &&
                    Current.Kind!=EShot::Establishing && Current.Kind!=EShot::Ordnance &&
                    Now-LastMacro<MacroMinimumInterval && LostCompositionSeconds<CompositionGraceSeconds;
                if(bMacroTooSoon || (Best.bValid && SameSubject(Best,Current) &&
                    LostCompositionSeconds<CompositionGraceSeconds))HoldCurrentShot();
                else if(!PreserveLocalChapter(Best) &&
                    (Best.bValid || bHoldExpired))
                    BeginCandidate(Controller,*Battle,Best.bValid?Best:Wide,Now,false,false);
            }
        }
        else
        {
            const FCandidate Best=SelectBest(Controller,*Battle,Now,Candidates);
            if((Current.Kind==EShot::Establishing || !IsDetail(Best.Kind)) && ShouldSwitch(Best,Now))
                BeginCandidate(Controller,*Battle,Best,Now);
            else if(Current.Kind==EShot::Establishing && bHoldExpired &&
                Now-LastMacro>=MacroMinimumInterval)
                BeginCandidate(Controller,*Battle,Wide,Now);
        }
        LastDecision=Now;
    }

    const bool bWasTransitioning=bTransitioning;
    UpdatePose(Controller,*Battle,DeltaSeconds);
    if(bWasTransitioning && !bTransitioning)ShotStarted=Now;
    return true;
}
