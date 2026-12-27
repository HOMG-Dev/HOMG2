#include "Snowford/SnowfordDirector.h"
#include "Snowford/SnowfordPhotography.h"

#include "Snowford/SnowfordMode.h"
#include "Snowford/SnowfordCamera.h"
#include "Combat/CombatBattle.h"
#include "Combat/CombatTypes.h"
#include "Combat/CombatOrdnance.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "CoreGlobals.h"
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

uint64 FSnowfordDirector::MakeKey(EShot Kind,int32 A,int32 B,int32 Extra)
{
    const uint64 K=uint64(static_cast<uint8>(Kind)+1);
    const uint64 X=uint64(uint32(A+2))&0xffffu;
    const uint64 Y=uint64(uint32(B+2))&0xffffu;
    const uint64 Z=uint64(uint32(Extra))&0xffffu;
    return (K<<56)|(X<<32)|(Y<<16)|Z;
}

uint64 FSnowfordDirector::OrdnanceKey(int32 Owner,ECombatPayload Kind,float StoryStamp)
{
    return MakeKey(EShot::Ordnance,Owner,int32(Kind)+20,FMath::RoundToInt(StoryStamp*10.f));
}

void FSnowfordDirector::Reset(double Now)
{
    Studio.Reset();
    Rehearsal.Reset();
    Diagnostics={};
    bActive=false;
    bHasShot=false;
    bTransitioning=false;
    FrameInterval=1.f/30.f;
    StopMotion();
    LastPlayerActivity=Now;
    InterruptedRescue=0;
    RescueEndAge=0.f;
    LastDecision=Now;
    PreviousCut=LastCut=Now-100.;
    ShotStarted=HoldUntil=Now;
    LastMacro=Now-100.;
    LastDetail=LastShoulder=LocalStarted=Now;
    LastReframe=Now-100.;
    NextEditorialThread=0;
    ClearEditorialState();
    LastPreparationCheck=LastPreparation=LastRelease=Now-100.;
    NextQuickSequence=QuickSequenceStarted=Now;
    QuickShotCount=0;
    bQuickShot=bSawRelease=false;
    MacroViewIndex=0;
    TransitionElapsed=0.f;
    TransitionDuration=.8f;
    OrbitSeconds=0.f;
    ShotMotionDuration=10.f;
    PassiveSeconds=0.f;
    RhythmIntensity=0.f;
    RhythmBudget=0.f;
    RhythmTrend=0.f;
    LastPlayerFocus=FVector::ZeroVector;
    LocalAnchor=FVector::ZeroVector;
    bHasLocalAnchor=false;
    RocketTrackAxis=FVector::ZeroVector;
    RocketTrackOffset=FVector::ZeroVector;
    RocketTrackStartProgress=0.f;
    RocketTrackProgress=0.f;
    bRocketLandingVisibleAtEntry=false;
    bRocketTrackFallback=false;
    Current=FCandidate();
    StartPose=FSnowfordDirectorPose();
    TargetPose=FSnowfordDirectorPose();
    DesiredPose=FSnowfordDirectorPose();
    MotionAmount=1.f;
    LostCompositionSeconds=0.f;
    bCameraTraceInitialized=false;
    bCameraTraceCut=false;
    TraceShotIndex=0;
    TacticalLockUntil=Now;
    History.Reset();
}

void FSnowfordDirector::MarkPlayerActivity(double Now)
{
    if(bActive && Studio)Studio->Release();
    if(bActive && Rehearsal)Rehearsal->Release();
    if(bActive)Diagnostics={};
    StopMotion();
    FrameInterval=1.f/30.f;
    LastPlayerActivity=Now;
    InterruptedRescue=0;
    bActive=false;
    bHasShot=false;
    bTransitioning=false;
    bCameraTraceInitialized=false;
    PreviousCut=LastCut=Now-100.;
    LastReframe=Now-100.;
    ClearEditorialState();
    Current=FCandidate();
    bHasLocalAnchor=false;
    LostCompositionSeconds=0.f;
    History.Reset();
    RocketTrackAxis=FVector::ZeroVector;
    RocketTrackOffset=FVector::ZeroVector;
    RocketTrackStartProgress=0.f;
    RocketTrackProgress=0.f;
    bRocketLandingVisibleAtEntry=false;
    bRocketTrackFallback=false;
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
    if(bDebug)
    {
        const FString Thread=EditorialThread>0?
            FString::Printf(TEXT("%s #%d"),Current.Kind==EShot::Establishing?TEXT("暂离"):TEXT("故事线"),EditorialThread):
            FString(TEXT("全局"));
        D.Story=FString::Printf(TEXT("%s   ·   镜头 #%d   ·   %s / %s"),*Thread,TraceShotIndex,
            IntentName(Current.Intent),LiveBeat());
    }
    switch(Current.Kind)
    {
        case EShot::Establishing:
            D.Scene=TEXT("战场全景");D.Move=TEXT("高位侧移，交代双方分布");break;
        case EShot::Tactical:
            D.Scene=Current.Intent==EIntent::Scale?TEXT("战线纵深"):
                Current.bSupport?TEXT("同队接应"):TEXT("战术中景");
            D.Move=Current.bContactFrame && Current.bSingleSubject?TEXT("保留近处士兵，观察反应"):
                Current.bContactFrame?TEXT("沿火线交代双方位置"):
                Current.bTrackRunner?TEXT("跟随跃进，保留队友方位"):
                Current.bReveal?TEXT("拉开视野，交代火线"):TEXT("跟拍战术机动");
            if(Current.bSupport)D.SecondaryRole=TEXT("队友");
            break;
        case EShot::Micro:
            D.Scene=Current.bSingleSubject?TEXT("单兵特写"):TEXT("双人交火");
            D.Move=Current.bReveal?TEXT("拉开视野，观察掩体"):
                Current.bFireLane?TEXT("从掩体上方看清火线"):
                Current.Intent==EIntent::React?TEXT("跟随人物，看清反应"):
                Current.bSingleSubject?TEXT("跟随射手，看清行动"):TEXT("沿交火方向交代双方");break;
        case EShot::OverShoulder:
            D.Scene=TEXT("越肩交火");D.Move=TEXT("从射手肩后跟拍");break;
        case EShot::Rescue:
            D.Scene=TEXT("战地救援");
            D.Move=RescueEndAge>.0f?TEXT("观察救援结果"):
                Current.bTreating?TEXT("接近治疗现场"):TEXT("跟随救援者和伤员");
            D.PrimaryRole=TEXT("救援");D.SecondaryRole=TEXT("伤员");break;
        case EShot::Result:
            D.Scene=TEXT("战斗结束");D.Move=TEXT("高位侧移，展示战果");break;
        case EShot::Ordnance:
            D.Scene=Current.Stage==3?(Current.bRocket?TEXT("RPG 落点"):TEXT("手雷爆点")):
                Current.Stage==2?(Current.bRocket?TEXT("RPG 飞行"):TEXT("手雷飞行")):
                Current.bRocket?TEXT("RPG 发射"):TEXT("手雷投掷");
            D.PrimaryRole=Current.bRocket?TEXT("射手"):TEXT("投手");
            D.SecondaryRole=Current.Stage==3?(Current.bImpactSubject?TEXT("受击"):TEXT("附近")):TEXT("目标");
            if(Current.Stage==1 && Current.Intent==EIntent::React)
            {
                D.Scene=Current.bRocket?TEXT("取消发射"):TEXT("取消投掷");
                D.Move=TEXT("保留人物反应");
            }
            else if(Current.Stage==1)
                D.Move=bSawRelease?TEXT("已出手，保留动作收尾"):
                    Current.bRocket?TEXT("举筒瞄准，等待发射"):TEXT("扬臂准备，等待出手");
            else if(Current.Stage==2)
                D.Move=Current.bIncoming?TEXT("守住落区，观察第二次来袭"):
                    Current.bRocket && !Current.bPassView?TEXT("沿发射方向跟随火箭"):
                    Current.bPassView?TEXT("守住落区，等候反应"):TEXT("从肩后看向落点");
            else D.Move=Current.bImpactSubject?TEXT("跟进爆炸与受击者"):TEXT("展示爆炸与落点");
            break;
    }
    if(Current.RunnerPan!=0.)D.Move=TEXT("沿跑动方向摇摄，给人物留出前路");
    if(Current.ApproachTilt<0.)D.Move=TEXT("迎面跟拍，给近处人物留空间");
    if(Current.bSalvo && Current.Stage==1 && Current.Intent==EIntent::Anticipate)
        D.Move=TEXT("同一目标，再次举筒");
    if(Current.bSmokeWait && Current.Stage==1)D.Move=TEXT("保留射手，等火箭穿出烟幕");
    if(Current.bReframe && !bTransitioning)D.Move=TEXT("同一交火，缓慢换构图");
    if(Current.FallenId!=INDEX_NONE)
    {
        D.Move=TEXT("保持机位，看清倒地结果");
        if(Current.FallenId==Current.Primary)D.PrimaryRole=TEXT("倒地");
        else D.SecondaryRole=TEXT("倒地");
    }
    if(BrakeReach>0. && Current.FallenId==INDEX_NONE)D.Move=Current.RunnerPan!=0.?TEXT("停下跟移，摇向跃进方向"):TEXT("障碍前收稳，等候出画");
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
    if(Studio && !Studio->IsShadow())Studio->Describe(D);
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
        case ESnowfordDirectorShot::Tactical:return FMath::Lerp(9.6f,6.8f,Intensity);
        case ESnowfordDirectorShot::Micro:return FMath::Lerp(8.4f,5.4f,Intensity);
        case ESnowfordDirectorShot::Ordnance:return 2.8f;
        case ESnowfordDirectorShot::Rescue:return 8.0f;
        case ESnowfordDirectorShot::Result:return 30.f;
        case ESnowfordDirectorShot::OverShoulder:return FMath::Lerp(6.6f,4.2f,Intensity);
        default:return 7.f;
    }
}

float FSnowfordDirector::ShotReframeAge(ESnowfordDirectorShot Kind,float Intensity)
{
    // Start checking while the original movement is settling. After
    // ActionFinished the next event may already own the camera.
    return FMath::Clamp(ShotMinimumHold(Kind,Intensity)*.62f,2.8f,3.65f);
}

float FSnowfordDirector::ShotTransitionSeconds(ESnowfordDirectorShot Kind,float Distance)
{
    // A quintic move peaks at 1.875 times the mean. All distances are
    // centimetres. Refuse an overlong move in BeginCandidate, never compress it.
    const bool bWide=Kind==EShot::Establishing;
    const float Peak=bWide?2400.f:Kind==EShot::Tactical?1100.f:340.f;
    return FMath::Max(bWide?1.8f:.85f,1.875f*Distance/Peak);
}

bool FSnowfordDirector::SameSubject(const FCandidate& A,const FCandidate& B)
{
    if(A.Kind==ESnowfordDirectorShot::Tactical && B.Kind==A.Kind)
        return A.Primary==B.Primary && A.Secondary==B.Secondary;
    return A.Key==B.Key;
}

const TCHAR* FSnowfordDirector::EditorialIntent(const FCandidate& C)
{
    switch(C.Intent)
    {
        case EIntent::Establish:return TEXT("situational_context");
        case EIntent::Explain:return TEXT("explain_relationship");
        case EIntent::Scale:return TEXT("show_scale");
        case EIntent::Act:return TEXT("embodied_action");
        case EIntent::React:return TEXT("show_reaction");
        case EIntent::Anticipate:return TEXT("anticipate_action");
        case EIntent::Follow:return TEXT("follow_action");
        case EIntent::Impact:return TEXT("show_consequence");
        case EIntent::Rescue:return TEXT("human_stakes");
        case EIntent::Resolve:return TEXT("aftermath");
    }
    return TEXT("unknown");
}

const TCHAR* FSnowfordDirector::EditorialBeat(const FCandidate& C,bool bChinese)
{
    const auto Name=[bChinese](const TCHAR* Code,const TCHAR* Label){return bChinese?Label:Code;};
    if(C.Kind==EShot::Result)return Name(TEXT("resolution"),TEXT("结算"));
    if(C.Kind==EShot::Establishing)return Name(TEXT("orientation"),TEXT("战局定向"));
    if(C.Kind==EShot::Rescue)return C.bTreating?Name(TEXT("care"),TEXT("治疗")):C.bReturn?Name(TEXT("resumption"),TEXT("续拍救援")):Name(TEXT("rescue"),TEXT("救援"));
    if(C.Kind==EShot::Ordnance && C.Stage==1 && C.Intent==EIntent::React)return Name(TEXT("cancelled"),TEXT("取消投射"));
    if(C.Kind==EShot::Ordnance)
        return C.Stage==3?Name(TEXT("impact_reaction"),TEXT("爆点与反应")):C.Stage==2?Name(TEXT("flight"),TEXT("弹体飞行")):C.bOnSubject?Name(TEXT("preparation_visible"),TEXT("原位准备")):Name(TEXT("preparation"),TEXT("出手准备"));
    if(C.FallenId!=INDEX_NONE)return Name(TEXT("fall"),TEXT("倒地"));
    if(C.bContactFrame)return C.bSingleSubject?Name(TEXT("lane_reaction"),TEXT("近端反应")):Name(TEXT("firing_lane"),TEXT("火线双方"));
    if(C.bReframe)return Name(TEXT("reframe"),TEXT("换构图"));
    if(C.bReveal)return Name(TEXT("reveal"),TEXT("拉开揭示"));
    if(C.Kind==EShot::OverShoulder)return Name(TEXT("engagement"),TEXT("越肩交火"));
    if(C.Kind==EShot::Tactical)return C.bTrackRunner?Name(TEXT("maneuver"),TEXT("机动")):Name(TEXT("exchange"),TEXT("对峙交火"));
    if(C.Kind==EShot::Micro)return C.Intent==EIntent::React?Name(TEXT("reaction"),TEXT("人物反应")):Name(TEXT("exchange"),TEXT("对峙交火"));
    return Name(TEXT("action"),TEXT("行动"));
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
        case ESnowfordDirectorShot::Rescue:Height=360.;FOV=55.f;break;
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
    const FVector Camera=Shooter.Foot-Axis*368.+Side*(Sign*140.)+FVector(0,0,Shooter.HeadHeight()+49.);
    const FVector Shoulder=Shooter.Foot+FVector(0,0,96.);
    const FVector Target=Opponent.Foot+FVector(0,0,Opponent.HeadHeight());
    const FRotator Look=((Target-Camera).GetSafeNormal()*.5+(Shoulder-Camera).GetSafeNormal()*.5).Rotation();
    constexpr double Height=SnowfordCamera::Minimum;
    constexpr double Horizontal=510.;
    return {Camera+FRotator(0.,Look.Yaw,0.).Vector()*Horizontal-FVector(0,0,Height),
        Look,Height,FMath::Sqrt(Horizontal*Horizontal+Height*Height),68.f};
}

FSnowfordDirectorPose FSnowfordDirector::MakeRocketLaunchPose(const FCombatFighter& Shooter,
    const FVector& Target,uint64 Key,double Lift)
{
    // Keep the launcher and the real landing sector in one over-shoulder
    // composition.  The projectile can then leave the muzzle without a
    // second camera cut.
    FVector Axis=(Target-Shooter.Foot).GetSafeNormal2D();
    if(Axis.IsNearlyZero())Axis=FVector::ForwardVector;
    const FVector Side(-Axis.Y,Axis.X,0.);
    const double Sign=(((Key>>32)^(Key>>16)^(uint64(Shooter.Id)))&1u)?1.:-1.;
    // Keep the lens outside the expanding backblast behind the tube.
    const FVector Camera=Shooter.Foot-Axis*(475.+Lift*1.42)+Side*(Sign*(310.+Lift*.48))+
        FVector(0,0,Shooter.HeadHeight()+138.+Lift);
    const FVector Shoulder=Shooter.Foot+FVector(0,0,Shooter.HeadHeight()*.76);
    const FVector Aim=Target+FVector(0,0,Shooter.HeadHeight()*.72);
    const FRotator Look=((Aim-Camera).GetSafeNormal()*.56+
        (Shoulder-Camera).GetSafeNormal()*.44).Rotation();
    constexpr double Height=SnowfordCamera::Minimum;
    constexpr double Horizontal=620.;
    return {Camera+FRotator(0.,Look.Yaw,0.).Vector()*Horizontal-FVector(0,0,Height),
        Look,Height,FMath::Sqrt(Horizontal*Horizontal+Height*Height),64.f};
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
    const FVector& Foot,const FVector& Aim,double HeadHeight,uint64 Key) const
{
    FVector Axis=(Aim-Foot).GetSafeNormal2D();
    if(Axis.IsNearlyZero())Axis=FRotator(0.,Controller.Look.Yaw,0.).Vector();
    const FVector Side(-Axis.Y,Axis.X,0.);
    double Sign=((Key>>32)&1u)?1.:-1.;
    if(IsDetail(Current.Kind))
    {
        const double ExistingSide=FVector::DotProduct(CameraLocation(DesiredPose)-Foot,Side);
        if(FMath::Abs(ExistingSide)>60.)Sign=ExistingSide>0.?1.:-1.;
    }
    const FVector Pivot=Foot+Axis*35.;
    const FVector Camera=Foot+Side*(Sign*385.)-Axis*180.+FVector(0,0,HeadHeight+58.);
    // The rig has a minimum boom height. Lower the virtual pivot to keep
    // the actual lens close to eye level instead of looking down on helmets.
    const FVector Base(Pivot.X,Pivot.Y,Camera.Z-SnowfordCamera::Minimum);
    FSnowfordDirectorPose Pose=PoseFromCameraAndFocus(Camera,Base,50.f);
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
    const FVector Camera=Subject.Foot-Axis*365.+Side*(Sign*167.)+
        FVector(0,0,Subject.HeadHeight()+48.);
    const FVector Shoulder=Subject.Foot+FVector(0,0,96.);
    const FVector OpponentChest=Opponent.Foot+FVector(0,0,Opponent.HeadHeight()*.78);
    const FRotator Look=((OpponentChest-Camera).GetSafeNormal()*.5+
        (Shoulder-Camera).GetSafeNormal()*.5).Rotation();
    constexpr double Height=SnowfordCamera::Minimum;
    constexpr double Horizontal=540.;
    return {Camera+FRotator(0.,Look.Yaw,0.).Vector()*Horizontal-FVector(0,0,Height),
        Look,Height,FMath::Sqrt(Horizontal*Horizontal+Height*Height),56.f};
}

FSnowfordDirector::FCandidate FSnowfordDirector::MakeCandidate(
    ASnowfordController& Controller,ACombatBattleSimulation& Battle,
    ESnowfordDirectorShot Kind,float Score,uint64 Key,const FVector& Focus,
    const FVector& Secondary,int32 Primary,int32 SecondaryId,bool bUrgent,
    float PredictedSeconds,bool bSingleSubject,uint8 Stage,EIntent Intent) const
{
    FCandidate C;
    C.Kind=Kind;
    C.Intent=Kind==EShot::Establishing?EIntent::Establish:Kind==EShot::Result?EIntent::Resolve:
        Kind==EShot::Rescue?EIntent::Rescue:Kind==EShot::Ordnance?EIntent::Impact:
        Kind==EShot::Tactical || (Kind==EShot::Micro && !bSingleSubject)?EIntent::Explain:Intent;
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
        C.Pose=bHasOpponent?
            MakeSubjectRelationshipPose(Battle.Units[Primary],Battle.Units[SecondaryId],Key):
            MakeSubjectPose(Controller,Focus,Secondary,Battle.Units[Primary].HeadHeight(),Key);
    }
    else
        C.Pose=MakePose(Controller,Kind,Focus,Secondary,Key,C.Storey);

    if(Kind==EShot::OverShoulder && Battle.Units.IsValidIndex(Primary) &&
        Battle.Units.IsValidIndex(SecondaryId))
        C.Pose=MakeShoulderPose(Battle.Units[Primary],Battle.Units[SecondaryId],Key);

    const bool bSubjectRelationship=bSingleSubject && Battle.Units.IsValidIndex(Primary) &&
        Battle.Units.IsValidIndex(SecondaryId) && Battle.Units[Primary].Active() &&
        Battle.Units[SecondaryId].Active() &&
        Battle.Units[Primary].Team!=Battle.Units[SecondaryId].Team;
    auto SelectVisiblePose=[&](auto&& CountVisible,bool bCenterPrimary=false)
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
        const bool bMatchPosition=bHasShot && Current.Kind==EShot::Tactical &&
            (Kind==EShot::Tactical || Kind==EShot::OverShoulder) &&
            Primary!=INDEX_NONE && Primary==Current.Primary && Battle.Units.IsValidIndex(Primary);
        const auto Previous=CurrentPose(Controller);
        for(const float Offset:YawOffsets)
        {
            FSnowfordDirectorPose TestPose=C.Pose;
            // Rotating much farther puts an over-shoulder camera in front of its shooter.
            if((Kind==EShot::OverShoulder || (bSubjectRelationship && !bCenterPrimary)) &&
                FMath::Abs(Offset)>45.f)break;
            TestPose.Look.Yaw=FRotator::NormalizeAxis(TestPose.Look.Yaw+Offset);
            const FVector Lens=CameraLocation(TestPose);
            if(!CameraHasGroundClearance(Controller,Lens))continue;
            if(IsDetail(Kind) && Battle.Units.IsValidIndex(Primary) &&
                BackblastBlocks(Battle,Lens,Battle.Units[Primary].Foot+FVector(0,0,108.)))continue;
            const int32 Visible=CountVisible(TestPose);
            // Preserve a side profile on reaction shots instead of always
            // rotating back to the same head-on view of the cover.
            float Framing=bCenterPrimary?-.0012f*FMath::Abs(Offset):0.f;
            if(bHasShot && IsDetail(Current.Kind) && IsDetail(Kind) && Primary>=0 && SecondaryId>=0 &&
                ((Primary==Current.Primary && SecondaryId==Current.Secondary) ||
                 (Primary==Current.Secondary && SecondaryId==Current.Primary)))
            {
                auto Option=C;
                Option.Pose=TestPose;
                if(CrossesAxis(Battle.Units,Current,Option,Previous))continue;
            }
            if(Battle.Units.IsValidIndex(Primary))
            {
                const auto& Main=Battle.Units[Primary];
                if(Kind==EShot::OverShoulder || bSingleSubject)
                {
                    // Reserve headroom for both a raised rifle and a return
                    // to cover. Do not swivel to match the animation later.
                    const FVector Eye=CameraLocation(TestPose);
                    const FVector Low=TestPose.Look.UnrotateVector(Main.Foot+FVector(0,0,76.)-Eye);
                    const double Half=Low.X*FMath::Tan(FMath::DegreesToRadians(double(TestPose.FOV)*.5));
                    if(FMath::Abs(Low.Y)>Half*.80 || FMath::Abs(Low.Z)>Half*.85/Aspect)continue;
                    // Prefer an angle that still shows the face when the
                    // shooter drops behind cover after the burst.
                    if(!Battle.SpectatorCanSee(Eye,Main.Foot+FVector(0,0,80.)))Framing-=.42f;
                    // A visible helmet can hide the entire action behind a ledge.
                    if(Kind==EShot::OverShoulder &&
                        !Battle.SpectatorCanSee(Eye,Main.Foot+FVector(0,0,Main.HeadHeight()*.72)))
                        Framing-=1.5f;
                }
                if(bMatchPosition)
                {
                    // If the opponent changes, the surviving soldier is the
                    // visual bridge. Avoid throwing them to the opposite corner.
                    const FVector Chest=Main.Foot+FVector(0,0,Main.HeadHeight()*.72);
                    const FVector Local=Previous.Look.UnrotateVector(Chest-CameraLocation(Previous));
                    const double Depth=Local.X*FMath::Tan(FMath::DegreesToRadians(double(Previous.FOV)*.5));
                    if(Depth>1. && FMath::Abs(Local.Y)<Depth && FMath::Abs(Local.Z)*Aspect<Depth)
                    {
                        const FVector Next=TestPose.Look.UnrotateVector(Chest-Lens);
                        const double Scale=FMath::Max(1.,Next.X*FMath::Tan(FMath::DegreesToRadians(double(TestPose.FOV)*.5)));
                        Framing-=float(.95*FMath::Square(Next.Y/Scale-Local.Y/Depth)+
                            .65*FMath::Square((Next.Z/Scale-Local.Z/Depth)*Aspect));
                    }
                }
                Framing+=CenterScore(TestPose,
                    Main.Foot+FVector(0,0,Main.HeadHeight()*.72),
                    !bCenterPrimary && (Kind==EShot::OverShoulder || bSubjectRelationship)?-.24:0.);
            }
            if(!bCenterPrimary && Battle.Units.IsValidIndex(SecondaryId))
            {
                const auto& Other=Battle.Units[SecondaryId];
                Framing+=.8f*CenterScore(TestPose,
                    Other.Foot+FVector(0,0,Other.Active()?Other.HeadHeight()*.72:55.),
                    Kind==EShot::OverShoulder || bSubjectRelationship?.24:0.);
            }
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
        C.bValid=false;
        if(Battle.Units.IsValidIndex(Primary) && Battle.Units[Primary].Active())
        {
            const auto& Subject=Battle.Units[Primary];
            const auto PrimaryVisible=[&](const FSnowfordDirectorPose& Pose)
            {
                const FVector Chest=Subject.Foot+FVector(0,0,Subject.HeadHeight()*.69);
                return SubjectVisible(Controller,Battle,Pose,Chest);
            };
            const int32 Visible=SelectVisiblePose([&](const FSnowfordDirectorPose& Pose)
            {
                if(!PrimaryVisible(Pose))return 0;
                if(!bSubjectRelationship)return 1;
                const auto& Opponent=Battle.Units[SecondaryId];
                return 1+int32(SubjectVisible(Controller,Battle,Pose,
                    Opponent.Foot+FVector(0,0,Opponent.HeadHeight()*.76)));
            });
            C.bValid=Visible>=1;
            // At a fence the standing pose can clear the rail by a few
            // centimetres. Test the low torso before committing the cut.
            // Raise the camera only if both actors keep their place in frame.
            if(bSubjectRelationship && Visible==2 && Kind==EShot::Micro && Subject.Move.Size2D()<=100.)
            {
                const FVector Low=Subject.Foot+FVector(0,0,68.);
                const auto& Other=Battle.Units[SecondaryId];
                const FVector Partner=Other.Foot+FVector(0,0,Other.HeadHeight()*.76);
                const FVector Eye=CameraLocation(C.Pose);
                if(!SubjectVisible(Controller,Battle,C.Pose,Low))
                {
                    const double Depth=FVector::DotProduct(Low-Eye,C.Pose.Look.Vector());
                    for(double Lift:{42.,78.,120.,166.})
                    {
                        // Split the pitch adjustment between the near and
                        // far subjects. No new tilt once the shot is live.
                        const FVector Raised=Eye+FVector(0,0,Lift);
                        const auto Look=(C.Pose.Look.Vector()*Depth-FVector(0,0,Lift*.68)).Rotation();
                        const auto Angle=PlaceLens(C.Pose,Raised,FVector(Look.Pitch,Look.Yaw,C.Pose.FOV));
                        if(!CameraHasGroundClearance(Controller,CameraLocation(Angle)) ||
                           BackblastBlocks(Battle,CameraLocation(Angle),Low) ||
                           !PrimaryVisible(Angle) || !SubjectVisible(Controller,Battle,Angle,Low) ||
                           !SubjectVisible(Controller,Battle,Angle,Subject.Foot+FVector(0,0,Subject.HeadHeight())) ||
                           !SubjectVisible(Controller,Battle,Angle,Partner))continue;
                        C.Pose=Angle;
                        break;
                    }
                }
            }
            if(bSubjectRelationship && Visible<2 && FrameFireLane(Controller,Battle,C))
                C.bValid=C.bFireLane=true;
            else if(bSubjectRelationship && Visible<2)
            {
                // Keep some space around the primary when the opposite lane
                // is blocked. The relationship angle can leave them on the edge.
                const FSnowfordDirectorPose RelationshipPose=C.Pose;
                C.Pose=MakeSubjectPose(Controller,Focus,Secondary,Subject.HeadHeight(),Key);
                if(SelectVisiblePose([&](const FSnowfordDirectorPose& Pose)
                    {return int32(PrimaryVisible(Pose));},true)==1)C.bValid=true;
                else C.Pose=RelationshipPose;
            }
            // A running subject outruns a stationary rig on entry.
            // Set lead room and focal length once, after the final choice
            // of angle. Preserve a visible opponent when widening the shot.
            if(C.bValid && Kind==EShot::Micro && !C.bFireLane &&
                (Subject.Move.Size2D()>200. || Subject.Action==EAction::GetCover))
            {
                const FVector Chest=Subject.Foot+FVector(0,0,Subject.HeadHeight()*.72);
                const FVector Eye=CameraLocation(C.Pose);
                const FVector Local=C.Pose.Look.UnrotateVector(Chest-Eye);
                const FVector Travel=C.Pose.Look.UnrotateVector(Subject.Move.GetClampedToMaxSize(425.));
                const double Half=FMath::Tan(FMath::DegreesToRadians(double(C.Pose.FOV)*.5));
                const bool bLaunchingRun=Subject.Action==EAction::GetCover &&
                    FMath::Abs(Local.Y)>Local.X*Half*.29;
                const double Direction=bLaunchingRun?FMath::Sign(Local.Y):FMath::Sign(Travel.Y);
                if(bLaunchingRun || (FMath::Abs(Travel.Y)>175. && Local.Y*Direction>Local.X*Half*.20))
                {
                    const double Lead=FMath::Atan2(Local.Y,Local.X)+Direction*FMath::Atan(Half*.12);
                    const double Pan=FMath::Clamp(FMath::RadiansToDegrees(Lead),-14.,14.);
                    const FVector Partner=bSubjectRelationship?Battle.Units[SecondaryId].Foot+
                        FVector(0,0,Battle.Units[SecondaryId].HeadHeight()*.76):FVector::ZeroVector;
                    const bool bKeepPartner=bSubjectRelationship && !bLaunchingRun &&
                        SubjectVisible(Controller,Battle,C.Pose,Partner);
                    const auto Angles=LensAngles(C.Pose);
                    for(double Portion:{1.,.75,.5,.25,0.})
                    {
                        auto Adjusted=PlaceLens(C.Pose,Eye,Angles+FVector(0,Pan*Portion,0));
                        if(bKeepPartner)
                        {
                            int32 Width=0,Height=0;
                            Controller.GetViewportSize(Width,Height);
                            const double Aspect=Width>0 && Height>0?double(Width)/Height:16./9.;
                            Adjusted.FOV=PairFOV(Adjusted,Aspect,Chest,Partner);
                            if(!SubjectVisible(Controller,Battle,Adjusted,Partner))continue;
                        }
                        if(!PrimaryVisible(Adjusted) || !SubjectVisible(Controller,Battle,Adjusted,
                            Subject.Foot+FVector(0,0,Subject.HeadHeight())))continue;
                        C.Pose=Adjusted;
                        break;
                    }
                }
            }
        }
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
                if(!PairReadable(Controller,Battle,C,Pose))return 0;
                return Kind==EShot::OverShoulder?
                    int32(bBVisible && (bAVisible || SubjectVisible(Controller,Battle,Pose,
                        A.Foot+FVector(0,0,A.HeadHeight()*.65)))):int32(bAVisible)+int32(bBVisible);
            });
            C.bValid=VisibleCount>=(Kind==ESnowfordDirectorShot::OverShoulder?1:2);
            if(C.bValid && Kind==EShot::Tactical)
            {
                int32 Width=0,Height=0;
                Controller.GetViewportSize(Width,Height);
                const double Aspect=Width>0 && Height>0?double(Width)/Height:16./9.;
                C.Pose.FOV=PairFOV(C.Pose,Aspect,A.Foot+FVector(0,0,A.HeadHeight()),
                    B.Foot+FVector(0,0,B.HeadHeight()));
            }
        }
    }
    else if(Kind==EShot::Rescue)
    {
        C.bValid=FrameRescue(Controller,Battle,C);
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

    const FVector ForceCentre=AverageUnits(Battle,Battle.bFinished);
    FVector MacroFocus=ForceCentre;
    if(!Battle.bFinished)
    {
        // Preserve the broad battlefield read while biasing the establishing
        // composition toward the active front. A quiet skirmish still uses
        // the whole-force centre. Recent contacts fade instead of snapping
        // the macro lens toward a stale muzzle flash.
        FVector FrontSum=FVector::ZeroVector;
        double FrontWeight=0.;
        for(const auto& F:Battle.Units)
        {
            if(!F.Active())continue;
            const float FireAge=T-FMath::Max(F.LastShot,F.LastIncoming);
            const float HitAge=T-F.LastHit;
            double Weight=0.;
            if(FireAge>=0.f && FireAge<5.f)
                Weight+=FMath::Exp(-FireAge/1.55f)*(F.Firing()?3.2:1.8);
            if(HitAge>=0.f && HitAge<4.f)Weight+=FMath::Exp(-HitAge/1.25f)*2.4;
            if(F.Pressure.Pinned(T))Weight+=1.25;
            if(F.Action==EAction::Aim && T-F.AimFrom<1.2f)Weight+=.9;
            if(Weight<=.08)continue;
            FrontSum+=F.Foot*Weight;
            FrontWeight+=Weight;
        }
        if(FrontWeight>2.5)
        {
            const FVector FrontFocus=FrontSum/FrontWeight;
            const float Confidence=FMath::Clamp(float(FrontWeight/12.),0.f,1.f);
            MacroFocus=FMath::Lerp(MacroFocus,FrontFocus,.34f*Confidence);
        }
    }
    const float Spread=SpreadUnits(Battle,MacroFocus);
    FCandidate Macro=MakeCandidate(Controller,Battle,ESnowfordDirectorShot::Establishing,
        64.f,MakeKey(ESnowfordDirectorShot::Establishing,MacroViewIndex),MacroFocus,FVector::ZeroVector,
        INDEX_NONE,INDEX_NONE,false,99.f);
    Macro.Score+=FMath::Clamp(float(Now-LastMacro)*.12f,0.f,2.f);
    Macro.SecondaryFocus=ForceCentre;
    // A long spell of isolated portraits can leave the audience without
    // geography. Only re-establish if there are distinct live engagements.
    bool bSeparateFronts=false;
    for(const auto& A:Contacts)
    {
        if(A.bCasualty || A.Confidence<.4f)continue;
        if(Contacts.ContainsByPredicate([&](const FContact& B)
        {
            return !B.bCasualty && B.Confidence>=.4f && A.Source!=B.Source &&
                A.Target!=B.Target && A.Source!=B.Target && A.Target!=B.Source &&
                FVector::DistSquared2D(A.Centre,B.Centre)>FMath::Square(2500.);
        })) {bSeparateFronts=true;break;}
    }
    Macro.bNewInformation=bSeparateFronts && T-Viewer.LastContext>14.f &&
        Now-LastMacro>=MacroMinimumInterval && IsDetail(Current.Kind);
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
        const int32 Hits=Blast.Affected.Num();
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
            // A rescue often starts several seconds after the casualty went
            // down. Follow the actual assignment, not the age of the wound.
            const auto& Squad=Battle.Squads[F.Team];
            if(!F.bDead && Squad.Casualty==F.Id && Battle.Units.IsValidIndex(Squad.Helper))
            {
                const auto& Helper=Battle.Units[Squad.Helper];
                const bool bDragging=Helper.Action==EAction::Drag && Squad.Evac.Dropped<0.f;
                const bool bPickup=Helper.Action==EAction::Rescue &&
                    FVector::DistSquared2D(Helper.Foot,F.Foot)<FMath::Square(330.);
                const uint64 Key=MakeKey(EShot::Rescue,Helper.Id,F.Id,FMath::RoundToInt(F.DownAt*10.f));
                const bool bSeen=History.ContainsByPredicate([&](const FHistory& H)
                    {return H.Key==Key && Now-H.At<18.;});
                const bool bResume=Key==InterruptedRescue && (Helper.Action==EAction::Drag ||
                    Helper.Action==EAction::Aid || bPickup);
                if(Helper.Active() && (((bDragging || bPickup) && !bSeen) || bResume))
                {
                    auto Rescue=MakeCandidate(Controller,Battle,EShot::Rescue,bDragging?104.f:96.f,
                        Key,(F.Foot+Helper.Foot)*.5,F.Foot,Helper.Id,F.Id,bDragging || bResume,0.f);
                    Rescue.bReturn=bResume;
                    Out.Add(Rescue);
                }
            }
            continue;
        }

        // Keep the recipient's real dodge/return to cover readable after
        // the muzzle flash. This reaction is only eligible as a follow-up.
        const bool bReaction=IsDetail(Current.Kind) && F.Id==Current.Secondary &&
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
                    MakeKey(EShot::Micro,F.Id,Target,2),F.Foot,E.Foot,F.Id,Target,false,0.f,true,0,
                    bReaction || (!F.Firing() && !bAiming && (RecentIncoming || RecentHit))?
                        EIntent::React:EIntent::Act);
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
                MakeKey(ESnowfordDirectorShot::Tactical,F.Id,TargetId),
                (F.Foot+Secondary)*.5,Secondary,F.Id,TargetId,false,0.f));
        }
    }

    PlanContact(Controller,Battle,Now,Out);
    for(auto& C:Out)AssessCandidate(Controller,Battle,C);
    FCandidate* BestMove=nullptr;
    for(FCandidate& C:Out)
        if(C.bValid && C.Kind==ESnowfordDirectorShot::Tactical && (!BestMove || C.Score>BestMove->Score))BestMove=&C;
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

FSnowfordDirector::FCandidate FSnowfordDirector::SelectBest(double Now,const TArray<FCandidate>& Candidates,
    TArray<FRank>* Ranks) const
{
    FCandidate Best;
    Best.Score=-FLT_MAX;
    for(const FCandidate& Source:Candidates)
    {
        if(!Source.bValid)continue;
        FCandidate C=Source;
        const bool bSameSubject=bHasShot && SameSubject(C,Current);
        const bool bConnects=C.bVisualBridge || C.bReply || (C.bContactFrame && C.bShowsPair);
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
        const float AfterPace=C.Score;
        if(bHasShot && C.Kind!=EShot::Establishing && C.Kind!=EShot::Result &&
           C.Kind!=EShot::Ordnance && !C.bUrgent)
        {
            const bool bLinked=ContinuesEditorialThread(C,Now);
            if(C.bVisualBridge && !bSameSubject)C.Score+=12.f;
            if(C.bReply)C.Score+=21.f;
            if(C.bNewInformation && !bSameSubject)C.Score+=C.bShowsPair?19.f:15.f;
            if(bLinked && !bSameSubject)C.Score+=7.f;
            if(!bLinked && !C.bShowsPair && Now-EditorialThreadLast<8. && IsDetail(Current.Kind))
                C.Score-=12.f;
            if(C.Intent==EIntent::Explain && Viewer.bReadPair &&
                ((C.Primary==Current.Primary && C.Secondary==Current.Secondary) ||
                 (C.Primary==Current.Secondary && C.Secondary==Current.Primary)))C.Score-=16.f;
            if(C.bSingleSubject && !C.bShowsPair && !C.bNewInformation &&
                C.Primary==Current.Primary && Current.bSingleSubject)C.Score-=15.f;
            C.Score+=C.Importance*6.f*C.Confidence;
        }
        const float AfterStory=C.Score;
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
            else if(Distance>4200.f && !bConnects)
                C.Score-=FMath::Clamp((Distance-4200.f)*.0025f,0.f,18.f);
            const bool bSameExchange=(C.Primary==Current.Primary && C.Secondary==Current.Secondary) ||
                (C.Primary==Current.Secondary && C.Secondary==Current.Primary);
            if(bSameExchange)C.Score+=14.f;
            else if(C.Primary==Current.Primary || C.Primary==Current.Secondary ||
                    C.Secondary==Current.Primary || C.Secondary==Current.Secondary)
                C.Score+=6.f;
        }
        if(bHasLocalAnchor && !bConnects && C.Kind!=EShot::Establishing && C.Kind!=EShot::Result &&
           C.Kind!=EShot::Ordnance && !IsMajorInterrupt(C) && !bSameSubject)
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
            if(ShotDistance>MaximumLocalChapterHop && !C.bUrgent && !bConnects)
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
        if(Ranks)
        {
            auto& Rank=(*Ranks)[&Source-Candidates.GetData()];
            Rank.Score=C.Score;
            Rank.Pace=AfterPace-Source.Score;
            Rank.Story=AfterStory-AfterPace;
            Rank.Space=C.Score+RepeatPenalty-AfterStory;
            Rank.Repeat=RepeatPenalty;
        }
        if(C.Score>Best.Score)Best=C;
    }
    return Best;
}

bool FSnowfordDirector::CrossesAxis(const TArray<FCombatFighter>& Units,
    const FCandidate& Previous,const FCandidate& Next,const FSnowfordDirectorPose& From,
    float* OutFrom,float* OutTo)
{
    const int32 Low=FMath::Min(Previous.Primary,Previous.Secondary);
    const int32 High=FMath::Max(Previous.Primary,Previous.Secondary);
    if(Low==High || !Units.IsValidIndex(Low) || !Units.IsValidIndex(High) ||
       Low!=FMath::Min(Next.Primary,Next.Secondary) || High!=FMath::Max(Next.Primary,Next.Secondary))return false;
    const FVector Origin=Units[Low].Foot;
    const FVector Axis=(Units[High].Foot-Origin).GetSafeNormal2D();
    const FVector Side(-Axis.Y,Axis.X,0.);
    const float Before=FVector::DotProduct(CameraLocation(From)-Origin,Side);
    const float After=FVector::DotProduct(CameraLocation(Next.Pose)-Origin,Side);
    if(OutFrom)*OutFrom=Before;
    if(OutTo)*OutTo=After;
    return FMath::Abs(Before)>80.f && FMath::Abs(After)>80.f && Before*After<0.f;
}

void FSnowfordDirector::RecordCut(double Now)
{
    PreviousCut=LastCut;
    LastCut=Now;
    bCameraTraceCut=true;
    Viewer.VisibleA=Viewer.VisibleB=INDEX_NONE;
    Viewer.Primary=Viewer.Secondary=Viewer.Pair=Viewer.Outcome=0.f;
}

bool FSnowfordDirector::NeedsReadingTime(double Now) const
{
    // Count what reached the screen, including a change to the receiving
    // angle during flight. A pan or an in-place wind-up costs no new cut.
    const double Read=Now-PreviousCut<5.05 ? 3.0 : (RhythmIntensity>.60f?2.05:2.35);
    return Now-LastCut<Read;
}

bool FSnowfordDirector::ShouldSwitch(const FCandidate& Candidate,double Now) const
{
    if(!bHasShot)return true;
    if(Candidate.Kind!=ESnowfordDirectorShot::Result && Current.Kind==ESnowfordDirectorShot::Result)return false;
    if(SameSubject(Candidate,Current))return false;
    if(!IsMajorInterrupt(Candidate) && NeedsReadingTime(Now))return false;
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
        !Candidate.bVisualBridge && !Candidate.bReply &&
        !(Candidate.bContactFrame && Candidate.bShowsPair) &&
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

void FSnowfordDirector::TraceCamera(ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,float DeltaSeconds,const TCHAR* Phase,float Progress,
    bool bPathClear,bool bGroundClear)
{
    // This is the single post-apply path, including a cut into a wind-up.
    // Viewer memory must work identically with tracing disabled.
    ObserveFrame(Controller,Battle,DeltaSeconds);
    static const bool bTrace=FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorTrace"));
    if(!bTrace && !bDebug)return;
    const FSnowfordDirectorPose Pose=CurrentPose(Controller);
    const FVector Actual=Controller.Rig?Controller.Rig->GetActorLocation():CameraLocation(Pose);
    // Measure consecutive *applied* poses. Keep the raw displacement across
    // an edit, but never spread an edit or a rocket flight over later frames.
    const float Seconds=FMath::Max(.0001f,DeltaSeconds);
    const bool bContinuous=bCameraTraceInitialized && !bCameraTraceCut;
    const FVector Displacement=bCameraTraceInitialized?Actual-CameraTracePrevious:FVector::ZeroVector;
    const FRotator Turn=bCameraTraceInitialized?(Pose.Look-CameraTracePreviousLook).GetNormalized():
        FRotator::ZeroRotator;
    const FVector MeasuredVelocity=bContinuous?Displacement/double(Seconds):FVector::ZeroVector;
    const double YawRate=bContinuous?Turn.Yaw/Seconds:0.;
    const double PitchRate=bContinuous?Turn.Pitch/Seconds:0.;
    const FVector Target=CameraLocation(TargetPose);
    const bool bPrimary=Battle.Units.IsValidIndex(Current.Primary);
    const bool bSecondary=Battle.Units.IsValidIndex(Current.Secondary);
    int32 Width=0,Height=0;
    Controller.GetViewportSize(Width,Height);
    const double Aspect=Width>0 && Height>0?double(Width)/double(Height):16./9.;
    FVector FocusPoint=Current.Stage==2?Current.Focus:Current.Focus+FVector(0,0,85.);
    if(bPrimary && Current.Stage==0)
    {
        const auto& F=Battle.Units[Current.Primary];
        FocusPoint=F.Foot+FVector(0,0,F.HeadHeight()*.72);
        if(!Current.bSingleSubject && Current.Kind!=EShot::OverShoulder && bSecondary)
            FocusPoint=(FocusPoint+Battle.Units[Current.Secondary].Foot+FVector(0,0,75.))*.5;
    }
    const float FocusHaze=Battle.Obscuration(Actual,FocusPoint);
    const bool bFocusLineVisible=Battle.SpectatorCanSee(Actual,FocusPoint) &&
        !DebrisBlocks(Battle,Actual,FocusPoint,Current.Stage==3?Current.Key:0);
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
        bLineVisible=Battle.SpectatorCanSee(Actual,Subject) && !DebrisBlocks(Battle,Actual,Subject);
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
    const bool bImpact=Current.Kind==EShot::Ordnance && Current.Stage==3;
    const FVector Burst=Current.Focus+FVector(0,0,105.);
    const bool bBurstVisible=bImpact && BurstVisible(Controller,Battle,Current,Pose);
    const FVector OrdnancePoint=Current.Focus;
    const FVector OrdnanceLocal=Pose.Look.UnrotateVector(OrdnancePoint-Actual);
    const double OrdnanceHalfWidth=OrdnanceLocal.X*FMath::Tan(
        FMath::DegreesToRadians(double(Pose.FOV)*.5));
    const double OrdnanceHalfHeight=OrdnanceHalfWidth/Aspect;
    const double OrdnanceX=OrdnanceLocal.Y/FMath::Max(1.,OrdnanceHalfWidth);
    const double OrdnanceY=OrdnanceLocal.Z/FMath::Max(1.,OrdnanceHalfHeight);
    const bool bOrdnanceInFrame=OrdnanceLocal.X>1. &&
        FMath::Abs(OrdnanceLocal.Y)<OrdnanceHalfWidth*.96 &&
        FMath::Abs(OrdnanceLocal.Z)<OrdnanceHalfHeight*.96;
    const bool bOrdnanceLos=bFlight && Battle.SpectatorCanSee(Actual,OrdnancePoint) &&
        !DebrisBlocks(Battle,Actual,OrdnancePoint);
    const bool bOrdnanceVisible=bFlight && bOrdnanceInFrame && bOrdnanceLos;
    if(bDebug)
    {
        RecordDebugBeat(Battle.Time);
        auto& Frame=Diagnostics.Frame;
        Frame.Lines.Reset();
        Frame.Heading(FString::Printf(TEXT("本帧构图  ·  %s    连续失构 %.2f 秒"),
            bCompositionVisible?TEXT("通过"):TEXT("未通过"),LostCompositionSeconds));
        const auto Visibility=[](bool bInFrame,bool bLine)
        {
            return !bInFrame?TEXT("画外"):!bLine?TEXT("遮挡"):TEXT("可见");
        };
        Frame.Add(FString::Printf(TEXT("焦点 %s    烟幕 %.2f    爆炸烟尘 %s"),
            Visibility(bFocusInFrame,bFocusLineVisible),FocusHaze,
            DebrisBlocks(Battle,Actual,FocusPoint,bImpact?Current.Key:0)?TEXT("遮挡"):TEXT("通畅")));
        Frame.Add(FString::Printf(TEXT("焦点树冠风险 %.2f    画幅 %.2f : 1"),CanopyRisk(Controller,Pose,FocusPoint),Aspect));
        const auto Projected=[&](int32 Id,bool bInside,bool bLine,double Horizontal,double Vertical)
        {
            if(!Battle.Units.IsValidIndex(Id))return;
            Frame.Add(FString::Printf(TEXT("%s  %s  视线%s  坐标 (%+.2f, %+.2f)"),
                *SoldierName(Id),Visibility(bInside,bLine),bLine?TEXT("通"):TEXT("阻"),Horizontal,Vertical));
        };
        Projected(Current.Primary,bPrimaryInFrame,bPrimaryLineVisible,PrimaryX,PrimaryY);
        Projected(Current.Secondary,bSecondaryInFrame,bSecondaryLineVisible,SecondaryX,SecondaryY);
        if(bFlight)Frame.Add(FString::Printf(TEXT("弹体 %s    坐标 (%+.2f, %+.2f)    距离 %.1f m"),
            Visibility(bOrdnanceInFrame,bOrdnanceLos),OrdnanceX,OrdnanceY,FVector::Dist(Actual,OrdnancePoint)*.01));
        if(bRocketFlight && Current.bPassView)Frame.Add(FString::Printf(TEXT("火箭尾迹避让 %s"),
            ClearOfTrail(Actual,Current.LaunchOrigin,Current.SecondaryFocus)?TEXT("通过"):TEXT("未通过")));
        if(bImpact)Frame.Add(FString::Printf(TEXT("爆点 %s    树冠风险 %.2f    受击者 %s"),
            bBurstVisible?TEXT("可见"):TEXT("不可见"),CanopyRisk(Controller,Pose,Burst),*SoldierName(Current.Secondary)));
        auto& Lens=Diagnostics.Lens;
        Lens.Lines.Reset();
        Lens.Heading(FString::Printf(TEXT("实际机位  ·  %s    进度 %.0f%%    帧时 %.1f ms"),Phase,Progress*100.f,Seconds*1000.f));
        Lens.Add(FString::Printf(TEXT("位置 (%.1f, %.1f, %.1f) m    误差 %.2f m"),
            Actual.X*.01,Actual.Y*.01,Actual.Z*.01,FVector::Dist(Actual,Target)*.01));
        Lens.Add(FString::Printf(TEXT("目标 (%.1f, %.1f, %.1f) m    半径 %.1f m"),
            Target.X*.01,Target.Y*.01,Target.Z*.01,Pose.Radius*.01));
        Lens.Add(FString::Printf(TEXT("航向 %.1f°    俯仰 %.1f°    视场 %.1f°"),Pose.Look.Yaw,Pose.Look.Pitch,Pose.FOV));
        Lens.Add(bContinuous?FString::Printf(TEXT("%.2f m/s    水平 %+.1f°/s    垂直 %+.1f°/s"),
            MeasuredVelocity.Size()*.01,YawRate,PitchRate):FString(TEXT("切点或首帧，不计入速度")));
        Lens.Add(FString::Printf(TEXT("路径 %s    离地 %s    制动 %.2f m    运动量 %.0f%%"),
            bPathClear?TEXT("通"):TEXT("阻"),bGroundClear?TEXT("通过"):TEXT("不足"),BrakeReach*.01,MotionAmount*100.f));
    }
    const bool bCut=bCameraTraceCut;
    bCameraTraceInitialized=true;
    bCameraTraceCut=false;
    CameraTracePrevious=Actual;
    CameraTracePreviousLook=Pose.Look;
    if(!bTrace)return;
#if WITH_EDITOR
    const uint64 MotionSample=Controller.MotionCapture.Request(GFrameCounter,Battle.Time,TraceShotIndex);
#else
    constexpr uint64 MotionSample=0;
#endif
    UE_LOG(LogTemp,Display,
        TEXT("SnowfordDirector camera t=%.4f phase=%s shot=%d stage=%d key=%llu trans=%d p=%.2f actual=(%.2f,%.2f,%.2f) yaw=%.3f pitch=%.3f target=(%.0f,%.0f,%.0f) error=%.0f speed=%.2f yawrate=%.2f pitchrate=%.2f eye=%.0f radius=%.0f fov=%.1f motion=%.2f lost=%.2f comp=%d focusfr=%d focuslos=%d focusvis=%d haze=%.2f pvis=%d pfr=%d plos=%d px=%.2f py=%.2f svis=%d sfr=%d slos=%d sx=%.2f sy=%.2f path=%d ground=%d ordrocket=%d ordvis=%d ordfr=%d ordlos=%d ordx=%.2f ordy=%.2f orddist=%.0f seq=%d thread=%d intent=%s beat=%s pair_read=%d outcome_read=%d dt=%.6f cut=%d step=%.2f turn=%.2f vel=(%.2f,%.2f,%.2f) yawvel=%.2f pitchvel=%.2f primary=%d secondary=%d palive=%d salive=%d single=%d quick=%d action=%d crouch=%.2f intensity=%.2f budget=%.2f runner=%d brake=%.1f smoke_wait=%d fallen=%d approach=%.2f lead_pan=%.2f sample=%llu engineframe=%llu rocket_progress=%.3f rocket_offset=(%.1f,%.1f,%.1f) rocket_fallback=%d rocket_landing_entry=%d aspect=%.5f partner_fire=%d burstvis=%d crown=%.2f receiving=%d landingvis=%d trailclear=%d"),
        Battle.Time,Phase,int32(Current.Kind),int32(Current.Stage),Current.Key,int32(Transition),
        Progress,Actual.X,Actual.Y,Actual.Z,Pose.Look.Yaw,Pose.Look.Pitch,
        Target.X,Target.Y,Target.Z,FVector::Dist(Actual,Target),MeasuredVelocity.Size(),
        FMath::Abs(YawRate),FMath::Abs(PitchRate),
        Pose.EyeHeight,Pose.Radius,Pose.FOV,MotionAmount,LostCompositionSeconds,
        int32(bCompositionVisible),int32(bFocusInFrame),int32(bFocusLineVisible),
        int32(bFocusVisible),FocusHaze,
        int32(bPrimaryVisible),int32(bPrimaryInFrame),int32(bPrimaryLineVisible),PrimaryX,PrimaryY,
        int32(bSecondaryVisible),int32(bSecondaryInFrame),int32(bSecondaryLineVisible),
        SecondaryX,SecondaryY,int32(bPathClear),int32(bGroundClear),int32(bRocketFlight),
        int32(bOrdnanceVisible),int32(bOrdnanceInFrame),int32(bOrdnanceLos),
        OrdnanceX,OrdnanceY,FVector::Dist(Actual,OrdnancePoint),TraceShotIndex,
        EditorialThread,EditorialIntent(Current),EditorialBeat(Current),
        int32(Viewer.bReadPair),int32(Viewer.bReadOutcome),Seconds,
        int32(bCut),Displacement.Size(),FMath::Max(FMath::Abs(Turn.Yaw),FMath::Abs(Turn.Pitch)),
        MeasuredVelocity.X,MeasuredVelocity.Y,MeasuredVelocity.Z,YawRate,PitchRate,Current.Primary,Current.Secondary,
        int32(bPrimary && Battle.Units[Current.Primary].Active()),
        int32(bSecondary && Battle.Units[Current.Secondary].Active()),
        int32(Current.bSingleSubject),bQuickShot?QuickShotCount:0,
        bPrimary?int32(Battle.Units[Current.Primary].Action):-1,
        bPrimary?Battle.Units[Current.Primary].Crouch:0.f,RhythmIntensity,RhythmBudget,int32(Current.bTrackRunner),BrakeReach,
        int32(Current.bSmokeWait && Current.Stage==1),Current.FallenId,Current.ApproachTilt,Current.RunnerPan,
         static_cast<unsigned long long>(MotionSample),static_cast<unsigned long long>(GFrameCounter),
         RocketTrackProgress,RocketTrackOffset.X,RocketTrackOffset.Y,RocketTrackOffset.Z,
         int32(bRocketTrackFallback),int32(bRocketLandingVisibleAtEntry),Aspect,
        int32(bSecondaryVisible && (Battle.Units[Current.Secondary].Firing() ||
            Battle.Time-Battle.Units[Current.Secondary].LastShot<.20f)),int32(bBurstVisible),
        bImpact?CanopyRisk(Controller,Pose,Burst):0.,int32(Current.bPassView),
        int32(bFlight && SubjectVisible(Controller,Battle,Pose,Current.SecondaryFocus+FVector(0,0,22.))),
        bRocketFlight && Current.bPassView?int32(ClearOfTrail(Actual,Current.LaunchOrigin,Current.SecondaryFocus)):-1);
}

void FSnowfordDirector::BeginCandidate(ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,const FCandidate& Requested,double Now,bool bInitial,
    bool bForceCut,bool bQuick,bool bContinuityFallback)
{
    if(!Requested.bValid)return;
    const FSnowfordDirectorPose From=CurrentPose(Controller);
    FCandidate Candidate=Requested;
    // Recoil can end on a usable portrait of the shooter. Keep this lens
    // when the suggested replacement would jump just a few degrees. Anchor
    // tracking to the present feet, never to the distant impact position.
    bool bStayOnShooter=false;
    if(bHasShot && !bInitial && !bForceCut && !bQuick && Current.Kind==EShot::Ordnance &&
       Current.Stage==3 && Current.bTrackedProjectile && !Current.bPassView &&
       Candidate.Kind==EShot::Micro && Candidate.bSingleSubject && !Candidate.bUrgent &&
       Candidate.Primary==Current.Primary && Candidate.Storey==Current.Storey &&
       Battle.Units.IsValidIndex(Candidate.Primary) &&
       FVector::Dist(CameraLocation(From),CameraLocation(Candidate.Pose))<185. &&
       AngleDistance(From.Look.Yaw,Candidate.Pose.Look.Yaw)<12. &&
       AngleDistance(From.Look.Pitch,Candidate.Pose.Look.Pitch)<10. &&
       ShotCompositionVisible(Controller,Battle,Candidate,From))
    {
        const auto& Shooter=Battle.Units[Candidate.Primary];
        const FVector Head=Shooter.Foot+FVector(0,0,Shooter.HeadHeight());
        if(SubjectVisible(Controller,Battle,From,Head) && !BackblastBlocks(Battle,CameraLocation(From),Head))
        {
            bStayOnShooter=true;
            Candidate.Pose=From;
            Candidate.Focus=Shooter.Foot;
            Candidate.bFireLane=false;
        }
    }
    const FCandidate PreviousShot=Current;
    const int32 PreviousKind=bHasShot?int32(Current.Kind):-1;
    const uint64 PreviousKey=bHasShot?Current.Key:0;
    const float PreviousScore=bHasShot?Current.Score:0.f;
    const float PreviousLostComposition=LostCompositionSeconds;
    const bool bContinueThread=ContinuesEditorialThread(Candidate,Now);
    CommitThread(Candidate,Now);
    const float LastContext=Viewer.LastContext;
    Viewer={};
    Viewer.LastContext=LastContext;
    const float AnchorHop=bHasLocalAnchor?FVector::Dist2D(Candidate.Focus,LocalAnchor):0.f;
    const float Distance=FVector::Dist(From.Pivot,Candidate.Pose.Pivot);
    const float CameraTravel=FVector::Dist(CameraLocation(From),CameraLocation(Candidate.Pose));
    const float YawDelta=AngleDistance(From.Look.Yaw,Candidate.Pose.Look.Yaw);
    const bool bPreviousShot=bHasShot && !bInitial;
    const bool bExitCut=bForceCut && !bQuick && Battle.Units.IsValidIndex(Current.Primary) &&
        RanOffScreen(From,Battle.Units[Current.Primary],Now-ShotStarted);
    const bool bSamePrimary=bPreviousShot && Current.Primary!=INDEX_NONE &&
        Current.Primary==Candidate.Primary;
    const float HeightDelta=FMath::Abs(float(From.EyeHeight-Candidate.Pose.EyeHeight));
    const bool bLocalCandidate=Candidate.Kind!=EShot::Establishing &&
        Candidate.Kind!=EShot::Result;
    // A macro shot closes the local chapter.  The previous implementation
    // only looked at Current, so the first local shot after a global return
    // inherited the anchor from the chapter before it.  That made the trace
    // report a cross-map hop and also allowed a quick sequence to bypass the
    // continuity guard.
    if(!bPreviousShot || Current.Kind==EShot::Establishing || Current.Kind==EShot::Result ||
       Candidate.Kind==EShot::Establishing || Candidate.Kind==EShot::Result ||
       ((IsMajorInterrupt(Candidate) || Candidate.Kind==EShot::Ordnance || Candidate.bVisualBridge ||
           Candidate.bReply || Candidate.bContactFrame) &&
            AnchorHop>MaximumLocalChapterHop))
    {
        LocalStarted=Now;
        bHasLocalAnchor=bLocalCandidate;
        if(bLocalCandidate)LocalAnchor=Candidate.Focus;
    }
    StartPose=From;
    TargetPose=Candidate.Pose;
    DesiredPose=Candidate.Pose;
    InterruptedRescue=Candidate.Kind==EShot::Ordnance && Candidate.Stage==1 &&
        Current.Kind==EShot::Rescue && !Current.bReturn?Current.Key:0;
    Current=Candidate;
    if(Candidate.bReframe)LastReframe=Now;
    RocketTrackAxis=FVector::ZeroVector;
    RocketTrackOffset=FVector::ZeroVector;
    RocketTrackStartProgress=0.f;
    RocketTrackProgress=0.f;
    bRocketLandingVisibleAtEntry=false;
    bRocketTrackFallback=false;
    RescueEndAge=0.f;
    BrakeReach=0.;
    if(Candidate.Kind==EShot::Ordnance && Candidate.Stage==1)
        Current.LaunchOrigin=Candidate.Focus;
    if(Candidate.Kind==EShot::Tactical)
        TacticalLockUntil=Now+5.0;
    bHasShot=true;
    TransitionElapsed=0.f;
    OrbitSeconds=0.f;
    MotionAmount=1.f;
    LostCompositionSeconds=0.f;
    EntryVelocity=Velocity;
    EntryAcceleration=Acceleration;
    ExitVelocity={};
    SubjectVelocity=TrackOffset=FVector::ZeroVector;
    const float PitchDelta=AngleDistance(From.Look.Pitch,Candidate.Pose.Look.Pitch);
    const float LensDelta=FMath::Abs(From.FOV-Candidate.Pose.FOV);
    const bool bWide=Candidate.Kind==EShot::Establishing;
    const bool bActionTimingCut=Candidate.Stage!=0 || Candidate.bUrgent || bQuick;
    const float MaxTime=bWide?4.5f:Candidate.bReveal || Candidate.Kind==EShot::Tactical?2.45f:
        (Candidate.bFreshAction && !bSamePrimary?1.05f:1.75f);
    TransitionDuration=FMath::Max(ShotTransitionSeconds(Candidate.Kind,CameraTravel),
        FMath::Max3(YawDelta/13.f,PitchDelta/10.f,LensDelta/4.f));
    if(Candidate.bReveal || Candidate.bReframe)TransitionDuration=Candidate.RevealDuration;
    const float PlannedDuration=TransitionDuration;
    const bool bFar=TransitionDuration>MaxTime || LensDelta>6.f;
    const bool bStale=PreviousLostComposition>.24f && !bSamePrimary;
    const bool bHardResult=Candidate.Kind==EShot::Result;
    const bool bHardNoPrevious=!bPreviousShot;
    const bool bHardStorey=bPreviousShot && PreviousShot.Storey!=Candidate.Storey;
    const bool bHardOrdnance=bPreviousShot && PreviousShot.Kind==EShot::Ordnance && !Candidate.bReveal;
    const bool bHardSingleSubject=PreviousShot.bSingleSubject && !bSamePrimary &&
        CameraTravel<65.f && YawDelta<4.f;
    bool bHard=bInitial || bForceCut || bActionTimingCut || bFar || bStale ||
        bHardResult || bHardNoPrevious || bHardStorey || bHardOrdnance || bHardSingleSubject;
    Transition=HeightDelta>2400.f?ESnowfordDirectorTransition::Crane:
        YawDelta>12.f?ESnowfordDirectorTransition::Pan:
        bSamePrimary?ESnowfordDirectorTransition::Truck:ESnowfordDirectorTransition::Smooth;
    bool bSubjectVelocityCut=false;
    if(!bHard && !Candidate.bReveal && !Candidate.bReframe &&
       Battle.Units.IsValidIndex(Candidate.Primary) && bSamePrimary &&
       (Candidate.bSingleSubject || Candidate.Kind==EShot::OverShoulder))
    {
        // Only a largely stationary exchange can survive the time spent
        // changing angle. Arrive on the subject's line of travel.
        SubjectVelocity=Battle.Units[Candidate.Primary].Move.GetClampedToMaxSize(350.);
        if(SubjectVelocity.Size()*TransitionDuration>120.)
        {
            bSubjectVelocityCut=true;
            bHard=true;
        }
        else
        {
            ExitVelocity.Travel=SubjectVelocity;
            DesiredPose.Pivot+=SubjectVelocity*TransitionDuration;
        }
    }
    // FindReframe already sampled this very curve with the applied velocity
    // and acceleration. A failed probe leaves the old shot untouched.
    const bool bPathRejected=!bHard && !Candidate.bReframe && !TransitionReadable(Controller,Battle,PreviousShot);
    bHard|=bPathRejected;
    if(bHard && !Candidate.bIncoming && !Candidate.bOnSubject && !bStayOnShooter)
    {
        StopMotion();
        DesiredPose=TargetPose=Candidate.Pose;
        Transition=ESnowfordDirectorTransition::HardCut;
        TransitionDuration=0.f;
    }
    // A wind-up or a second incoming grenade can start in a shot already
    // on screen. Only a later change of angle counts as a cut.
    if(Candidate.bIncoming || Candidate.bOnSubject || bStayOnShooter)
    {
        bHard=false;
        Transition=ESnowfordDirectorTransition::ActionMatch;
        TransitionDuration=0.f;
    }
    bTransitioning=!bHard && TransitionDuration>0.f;
    ++TraceShotIndex;
    ShotStarted=Now+TransitionDuration;
    PassiveSeconds=0.f;
    bQuickShot=bQuick;
    bSawRelease=false;
    ShotMotionDuration=bQuick?(Candidate.Kind==EShot::OverShoulder?2.05f:1.75f):
        Candidate.bContactFrame?FMath::Lerp(5.6f,3.8f,RhythmIntensity):
        Candidate.bReframe?2.35f:
        Candidate.bReveal?(Candidate.bSingleSubject?2.75f:4.6f):
        Candidate.Stage==1?Candidate.PredictedSeconds+.45f:
        Candidate.Stage==2?FMath::Clamp(Candidate.PredictedSeconds+.25f,.70f,3.35f):
        Candidate.Stage==3?(Candidate.bTrackedProjectile?(Candidate.bRocket?1.85f:1.45f):1.35f):
            ShotMaximumHold(Candidate.Kind,RhythmIntensity);
    if(IsDetail(Candidate.Kind))LastDetail=Now;
    if(Candidate.Kind==EShot::OverShoulder)LastShoulder=Now;
    if(!Candidate.bReframe)
        RhythmBudget=FMath::Max(0.f,RhythmBudget-ShotCost(Candidate)*(bQuick?.55f:1.f));
    if(Candidate.Kind==ESnowfordDirectorShot::Establishing || Candidate.Kind==ESnowfordDirectorShot::Result)
    {
        LastMacro=Now;
        if(Candidate.Kind==ESnowfordDirectorShot::Establishing)
        {
            MacroViewIndex=(MacroViewIndex+1)%6;
        }
    }

    if(!Candidate.bReframe)
        History.Add({Candidate.Key,Now,Candidate.Focus,Candidate.bFireLane?Candidate.Primary:INDEX_NONE,
            EditorialThread});
    History.RemoveAll([Now](const FHistory& H){return Now-H.At>30.;});

    if(Controller.Storey!=Candidate.Storey)
    {
        Controller.ShowStorey(Candidate.Storey);
        Controller.bHallOpen=false;
    }
    if(bHard)
    {
        HoldUntil=Now;
        Controller.ApplyDirectorPose(TargetPose,true);
        RecordCut(Now);
    }
    const TCHAR* Move=Transition==ESnowfordDirectorTransition::HardCut?TEXT("cut"):
        Transition==ESnowfordDirectorTransition::Pan?TEXT("pan"):
        Transition==ESnowfordDirectorTransition::Truck?TEXT("truck"):
        Transition==ESnowfordDirectorTransition::Crane?TEXT("crane-dive"):
        Transition==ESnowfordDirectorTransition::ActionMatch?TEXT("action-match"):
        Transition==ESnowfordDirectorTransition::OrbitArc?TEXT("orbit-arc"):TEXT("smooth");
    const TCHAR* HoldMove=Candidate.bContactFrame?(Candidate.ContactTravel!=0.?TEXT("lane-slide"):TEXT("lane-hold")):
        Candidate.Kind==ESnowfordDirectorShot::Establishing?TEXT("aerial-parallax"):
        Candidate.Kind==ESnowfordDirectorShot::Tactical?TEXT("tactical-track"):
        Candidate.bFireLane?TEXT("fire-lane"):
        Candidate.Kind==ESnowfordDirectorShot::Micro?TEXT("contact-track"):
        Candidate.Kind==ESnowfordDirectorShot::OverShoulder?TEXT("shoulder-follow"):
        Candidate.Kind==ESnowfordDirectorShot::Rescue?TEXT("evacuation-track"):
        Candidate.Kind==ESnowfordDirectorShot::Result?TEXT("result-slide"):TEXT("launch-coverage");
    struct FReason {const TCHAR* Code;const TCHAR* Label;};
    const FReason Reason=bInitial?FReason{TEXT("opening"),TEXT("接管开场")}:
        Candidate.bRecovery?FReason{TEXT("rescue_recovery"),TEXT("救援路线受阻，重新取景")}:
        Candidate.bReframe?FReason{TEXT("editorial_reframe"),TEXT("同一交火调整构图")}:
        Candidate.bIncoming?FReason{TEXT("incoming_same_sector"),TEXT("同一落区再次来袭")}:
        Candidate.bSalvo?FReason{TEXT("rpg_second_shot"),TEXT("同一目标连续发射")}:
        bStayOnShooter?FReason{TEXT("follow_shooter"),TEXT("沿用机位跟随射手")}:
        Candidate.bOnSubject?FReason{TEXT("windup_in_place"),TEXT("原机位看见准备动作")}:
        Candidate.bTreating?FReason{TEXT("treatment"),TEXT("跟进治疗")}:
        Candidate.bReturn?FReason{TEXT("resume_rescue"),TEXT("恢复救援")}:
        Candidate.Kind==EShot::Ordnance && Candidate.Stage==1?FReason{TEXT("throw_preparation"),TEXT("提前拍摄投射准备")}:
        Candidate.bContactFrame?FReason{TEXT("establish_fire_lane"),TEXT("交代交火双方")}:
        Candidate.bReply?FReason{TEXT("exchange_reply"),TEXT("反打来袭另一端")}:
        Candidate.Intent==EIntent::React && Candidate.bNewInformation?FReason{TEXT("follow_response"),TEXT("跟进人物反应")}:
        bQuick?FReason{TEXT("quick_sequence"),TEXT("激战快切")}:
        bExitCut?FReason{TEXT("exit_on_action"),TEXT("人物出画")}:
        bContinuityFallback?FReason{TEXT("local_continuity_reset"),TEXT("重建战区关系")}:
        Candidate.bReveal && !bHard?(Candidate.bSingleSubject?FReason{TEXT("cover_reaction"),TEXT("拉开交代掩体")}:FReason{TEXT("reveal_partner"),TEXT("拉开交代关联者")}):
        bStale?FReason{TEXT("subject_lost_cut"),TEXT("主体丢失")}:
        bPathRejected?FReason{TEXT("unreadable_path_cut"),TEXT("沿途构图不可读")}:
        bSubjectVelocityCut?FReason{TEXT("moving_subject_cut"),TEXT("主体移动过快")}:
        bFar?FReason{TEXT("long_transfer_cut"),TEXT("转移过远或变焦过大")}:
        bActionTimingCut?FReason{TEXT("action_timing_cut"),TEXT("赶上动作时机")}:
        Candidate.Kind==EShot::Establishing?FReason{TEXT("global_return"),TEXT("返回全景")}:
        Candidate.bUrgent?FReason{TEXT("urgent_event"),TEXT("紧急事件")}:
        bForceCut?FReason{TEXT("forced_cut"),TEXT("强制直切")}:FReason{TEXT("score_switch"),TEXT("候选评分切换")};
    const FVector FromCamera=CameraLocation(From);
    const FVector GoalCamera=CameraLocation(Candidate.Pose);
    float AxisFrom=0.f,AxisTo=0.f;
    const bool bAxisFlip=bPreviousShot && CrossesAxis(Battle.Units,PreviousShot,Candidate,From,&AxisFrom,&AxisTo);
    if(bDebug)
    {
        Diagnostics.EntryAt=Now;
        Diagnostics.Reason=Reason.Label;
        Diagnostics.Decision=FString::Printf(TEXT("选镜 · %s"),Reason.Label);
        Diagnostics.DecisionTime=Battle.Time;
        auto& Entry=Diagnostics.Entry;
        Entry.Lines.Reset();
        Entry.Heading(FString::Printf(TEXT("入镜 #%d  ·  %s  /  %s"),TraceShotIndex,Move,HoldMove));
        Entry.Add(FString::Printf(TEXT("%s  ·  %s"),Reason.Label,Reason.Code));
        Entry.Add(FString::Printf(TEXT("本镜 %.1f 分    前镜 %.1f 分    前镜失构 %.2f 秒"),
            Candidate.Score,PreviousScore,PreviousLostComposition));
        Entry.Add(FString::Printf(TEXT("机位移动 %.1f m    高差 %.1f m    锚点跨度 %.1f m"),
            CameraTravel*.01,HeightDelta*.01,AnchorHop*.01));
        Entry.Add(FString::Printf(TEXT("转向 %.1f°    俯仰 %.1f°    视场差 %.1f°"),YawDelta,PitchDelta,LensDelta));
        Entry.Add(FString::Printf(TEXT("规划 %.2f 秒    上限 %.2f 秒    执行 %.2f 秒"),PlannedDuration,MaxTime,TransitionDuration));
        Entry.Add(FString::Printf(TEXT("轴侧 %.1f → %.1f m    %s"),AxisFrom*.01,AxisTo*.01,
            bAxisFlip?TEXT("越轴"):AxisFrom==0.f && AxisTo==0.f?TEXT("无可比轴线"):TEXT("未越轴")));
        if(bHard)
        {
            TArray<FString> Causes;
            if(bHardNoPrevious)Causes.Add(TEXT("开场"));
            if(bForceCut)Causes.Add(TEXT("强制"));
            if(bActionTimingCut)Causes.Add(TEXT("动作时机"));
            if(bFar)Causes.Add(TEXT("超限"));
            if(bStale)Causes.Add(TEXT("失构"));
            if(bHardResult)Causes.Add(TEXT("结算"));
            if(bHardStorey)Causes.Add(TEXT("换层"));
            if(bHardOrdnance)Causes.Add(TEXT("投射结束"));
            if(bHardSingleSubject)Causes.Add(TEXT("近位换人"));
            if(bSubjectVelocityCut)Causes.Add(TEXT("主体过快"));
            if(bPathRejected)Causes.Add(TEXT("路径被拒"));
            Entry.Add(TEXT("直切条件  ")+FString::Join(Causes,TEXT(" / ")));
        }
        if(Candidate.Kind==EShot::Ordnance)
        {
            Diagnostics.Payload.Lines.Reset();
            RecordPayload(Battle);
        }
    }
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector shot=%d prev=%d score=%.1f prevscore=%.1f primary=%d secondary=%d transition=%s reason=%s holdmove=%s intent=%s beat=%s thread=%d thread_continue=%d visual_bridge=%d new_info=%d contacts=%d importance=%.2f confidence=%.2f distance=%.0f travel=%.0f yawdelta=%.1f heightdelta=%.0f seconds=%.2f from=(%.0f,%.0f,%.0f) goal=(%.0f,%.0f,%.0f) fromyaw=%.1f goalyaw=%.1f focus=(%.0f,%.0f) height=%.0f yaw=%.1f hold=%.2f t=%.2f stage=%d single=%d quick=%d reframe=%d axis_from=%.1f axis_to=%.1f axisflip=%d release_in=%.2f anchorhop=%.0f urgent=%d major=%d prevlost=%.2f prevkey=%llu key=%llu seq=%d hard_initial=%d hard_force=%d hard_action=%d hard_far=%d hard_stale=%d hard_result=%d hard_no_previous=%d hard_storey=%d hard_ordnance=%d hard_single_subject=%d subject_velocity_cut=%d path_rejected=%d planned=%.2f max_time=%.2f lens_delta=%.2f"),
        int32(Candidate.Kind),PreviousKind,Candidate.Score,PreviousScore,Candidate.Primary,Candidate.Secondary,Move,Reason.Code,HoldMove,
        EditorialIntent(Candidate),EditorialBeat(Candidate),EditorialThread,int32(bContinueThread),
        int32(Candidate.bVisualBridge),int32(Candidate.bNewInformation),Contacts.Num(),
        Candidate.Importance,Candidate.Confidence,
        Distance,CameraTravel,YawDelta,HeightDelta,TransitionDuration,
        FromCamera.X,FromCamera.Y,FromCamera.Z,
        GoalCamera.X,GoalCamera.Y,GoalCamera.Z,From.Look.Yaw,Candidate.Pose.Look.Yaw,
        Candidate.Focus.X,Candidate.Focus.Y,Candidate.Pose.EyeHeight,Candidate.Pose.Look.Yaw,
        ShotMotionDuration,Battle.Time,int32(Candidate.Stage),
        int32(Candidate.bSingleSubject),bQuick?QuickShotCount:0,int32(Candidate.bReframe),
        AxisFrom,AxisTo,int32(bAxisFlip),
        Candidate.Stage==1?Candidate.PredictedSeconds:-1.f,AnchorHop,int32(Candidate.bUrgent),
        int32(IsMajorInterrupt(Candidate)),PreviousLostComposition,PreviousKey,Candidate.Key,TraceShotIndex,
        int32(bInitial),int32(bForceCut),int32(bActionTimingCut),int32(bFar),int32(bStale),
        int32(bHardResult),int32(bHardNoPrevious),int32(bHardStorey),int32(bHardOrdnance),
        int32(bHardSingleSubject),int32(bSubjectVelocityCut),int32(bPathRejected),PlannedDuration,MaxTime,LensDelta);
}

void FSnowfordDirector::UpdateShotTracking(ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,float DeltaSeconds)
{
    FSnowfordDirectorPose Follow=DesiredPose;
    // The blast is already framed by the arrival match cut. Rebuilding a new
    // wide pose around a damaged soldier here would throw away that deliberate
    // composition and whip the lens hundreds of metres on the next frame.
    if(Current.Kind==ESnowfordDirectorShot::Ordnance && Current.Stage==3 &&
       Current.bTrackedProjectile)return;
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
    const auto TrackFighter=[&](const FCombatFighter& F,const FVector& Origin)
    {
        Follow=Current.Pose;
        SubjectVelocity=FMath::Lerp(SubjectVelocity,F.Move.GetClampedToMaxSize(425.),
            1.-FMath::Exp(-double(DeltaSeconds)*9.));
        // Hysteresis follows sustained displacement. A stationary subject
        // leaning out and back must not also drag the lens in both directions.
        const FVector Delta=F.Foot-Origin+SubjectVelocity*.16-TrackOffset;
        const double Slack=SubjectVelocity.SizeSquared2D()>FMath::Square(180.)?30.:46.;
        FVector Shift=DeadZoneShift(Delta,Slack);
        if(FMath::Abs(Shift.Z)<5.)Shift.Z=0.;
        TrackOffset+=Shift;
        Follow.Pivot+=TrackOffset;
    };
    if(Current.Kind==ESnowfordDirectorShot::Establishing)
    {
        // Track the displacement of the forces from the original base.
        // Comparing the unbiased centre to the staged one undid the bias.
        Follow.Pivot+=DeadZoneShift(AverageUnits(Battle,Battle.bFinished)-Current.SecondaryFocus,1900.);
    }
    else if(Current.Kind==ESnowfordDirectorShot::Result)return;
    else if(Current.bSingleSubject && !Current.bContactFrame)
    {
        if(!Battle.Units.IsValidIndex(Current.Primary) || !Battle.Units[Current.Primary].Active())return;
        const auto& F=Battle.Units[Current.Primary];
        if(Current.Kind==EShot::Ordnance && Current.Stage==1)
        {
            // Hold through the wind-up and recoil. A cancelled launch
            // can send the shooter back into cover. Ease toward the low
            // torso on this lens without following the weapon animation.
            Follow=Current.Pose;
            if(!bSawRelease && !F.Throwing() && FMath::Abs(F.Crouch)>.05f)
            {
                const FVector Eye=CameraLocation(Follow);
                const FVector Chest=F.Foot+FVector(0,0,F.HeadHeight()*.69);
                const FVector Local=Follow.Look.UnrotateVector(Chest-Eye);
                const double Half=FMath::Tan(FMath::DegreesToRadians(double(Follow.FOV)*.5));
                const double Width=FMath::Max(1.,Local.X*Half);
                if(Local.X>0. && (Local.Z<-.30*Width || FMath::Abs(Local.Y)>.55*Width))
                {
                    const auto ToBody=(Chest-Eye).Rotation();
                    FVector Angles=LensAngles(Follow);
                    Angles.X+=FMath::Clamp((ToBody.Pitch-Angles.X)*.63,-10.,0.);
                    Angles.Y+=FMath::Clamp(FRotator::NormalizeAxis(ToBody.Yaw-Angles.Y)*.44,-11.,11.);
                    const auto Option=PlaceLens(Follow,Eye,Angles);
                    if(SubjectVisible(Controller,Battle,Option,Chest))Follow=Option;
                }
            }
        }
        else
        {
            // The opponent may move or go down without moving the anchor of
            // this close-up. Preserve the selected angle and follow the primary.
            TrackFighter(F,Current.Focus);
        }
    }
    else if(Current.Kind==EShot::Ordnance && Current.Stage==2)
    {
        // The lens is on its own track. Keep telemetry tied to the live
        // projectile even after it starts bouncing. RPGs also carry the
        // selected lens slowly down the launch line so the shot feels like a
        // continuous follow instead of a static view with a moving reticle.
        if(const auto* P=Battle.Projectiles.FindByPredicate([&](const FCombatThrow& Item)
            {return OrdnanceKey(Item.Owner,Item.Kind,Item.StoryStamp)==Current.Key;}))
        {
            const float Alpha=Battle.ProjectileAlpha();
            Current.Focus=P->DisplayPoint(Alpha);
            if(!Current.bRocket)
            {
                TargetPose=Follow;
                return;
            }

            const FVector End=Current.SecondaryFocus;
            const float PathLength=FVector::Dist(End,P->Start);
            RocketTrackProgress=FMath::Max(RocketTrackProgress,
                RocketFlightProgress(*P,End,Alpha));

            const FVector BaseCamera=CameraLocation(Current.Pose);
            if(OrbitSeconds>DeltaSeconds)
                RocketDollyProgress=AdvanceDolly(RocketDollyProgress,RocketTrackProgress,DeltaSeconds,PathLength);
            const FVector DesiredOffset=RocketTrackOffsetForProgress(
                RocketDollyProgress,RocketTrackStartProgress,RocketTrackAxis,PathLength);
            const FVector CandidateCamera=BaseCamera+DesiredOffset;
            const auto CandidatePose=PlaceLens(Current.Pose,CandidateCamera,
                LensAngles(Current.Pose));
            const FVector Landing=End+FVector(0,0,75.);
            const FVector Actual=Controller.Rig?Controller.Rig->GetActorLocation():
                CameraLocation(CurrentPose(Controller));
            const bool bRouteClear=Actual.Equals(CandidateCamera,.01) ||
                Battle.SpectatorCanSee(Actual,CandidateCamera);
            const bool bGroundClear=CameraHasGroundClearance(Controller,CandidateCamera);
            const bool bProjectileVisible=SubjectVisible(Controller,Battle,CandidatePose,
                Current.Focus+FVector(0,0,5.8));
            const bool bLandingVisible=SubjectVisible(Controller,Battle,CandidatePose,Landing);
            if(!bRocketTrackFallback &&
               (!bRocketLandingVisibleAtEntry || !bRouteClear || !bGroundClear ||
                !bProjectileVisible || !bLandingVisible))
            {
                bRocketTrackFallback=true;
                UE_LOG(LogTemp,Display,
                    TEXT("SnowfordDirector rocket_track_fallback t=%.3f key=%llu progress=%.3f route=%d ground=%d projectile=%d landing=%d entry_landing=%d"),
                    Battle.Time,Current.Key,RocketTrackProgress,int32(bRouteClear),
                    int32(bGroundClear),int32(bProjectileVisible),int32(bLandingVisible),
                    int32(bRocketLandingVisibleAtEntry));
            }
            // If smoke or geometry closes the route, hold the last safe
            // position. Running backwards to the launcher reads as recoil.
            if(!bRocketTrackFallback)
                RocketTrackOffset=FMath::VInterpConstantTo(RocketTrackOffset,DesiredOffset,
                    FMath::Max(0.f,DeltaSeconds),400.f);
            Follow=PlaceLens(Current.Pose,BaseCamera+RocketTrackOffset,
                LensAngles(Current.Pose));
        }
        else
        {
            bRocketTrackFallback=true;
            Follow=CurrentPose(Controller);
        }
        TargetPose=Follow;
        return;
    }
    else if(Current.Kind==EShot::Ordnance && Current.Stage==3 && Current.bImpactSubject &&
        Battle.Units.IsValidIndex(Current.Secondary))
    {
        const auto& Victim=Battle.Units[Current.Secondary];
        const FVector Focus=(Current.Focus+Victim.Foot)*.5+FVector(0,0,55.);
        Follow=MakePose(Controller,Current.Kind,Focus,Victim.Foot,Current.Key,Current.Storey);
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
            TrackFighter(Primary,Current.Focus);
        }
        else if(Current.bContactFrame)
        {
            Follow=DesiredPose;
            const FVector Origin=Current.Focus*2.-Current.SecondaryFocus;
            Follow.Pivot+=DeadZoneShift(Primary.Foot-Origin,Current.Pose.Radius*.12);
        }
        else if(FollowDeparture(Current,Primary))
        {
            // The partner may be thirty metres behind the near runner. A
            // midpoint filter leaves the faster foreground body off screen.
            // Retain the same axis and the same two-person visibility test.
            Current.bTrackRunner=true;
            TrackFighter(Primary,Current.Focus*2.-Current.SecondaryFocus);
        }
        else
        {
            if(Current.Kind==EShot::Tactical || Current.Kind==EShot::Micro)
            {
                // Preserve the exact two-person composition chosen on entry.
                // Recomputing a wider span from moving feet causes the zoom
                // and yaw to pulse as soldiers step around cover.
                const FVector Shift=DeadZoneShift(((Primary.Foot+Secondary)*.5)-Current.Focus,
                    Current.bReveal?115.:Current.Kind==EShot::Tactical?520.:360.);
                Follow=DesiredPose;
                Follow.Pivot+=Shift;
                Follow.Look.Yaw=DesiredPose.Look.Yaw;
                Follow.Look.Pitch=DesiredPose.Look.Pitch;
            }
            else
            {
                Follow=Current.Pose;
                SubjectVelocity=FMath::Lerp(SubjectVelocity,Primary.Move.GetClampedToMaxSize(160.),
                    1.-FMath::Exp(-double(DeltaSeconds)*6.));
                Follow.Pivot+=DeadZoneShift((Primary.Foot+Secondary)*.5-Current.Focus+SubjectVelocity*.24,24.);
            }
        }
    }

    // Do not orbit the subject when a trace is momentarily blocked. The
    // motion integrator below damps both tracking and the editorial offset.
    TargetPose=Follow;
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
    const ACombatBattleSimulation& Battle,const FSnowfordDirectorPose& Pose,const FVector& Subject,
    uint64 FilmedBlast)
{
    const FVector Camera=CameraLocation(Pose);
    const FVector Local=Pose.Look.UnrotateVector(Subject-Camera);
    if(Local.X<=0.)return false;
    int32 Width=0,Height=0;
    Controller.GetViewportSize(Width,Height);
    const double Aspect=Width>0 && Height>0?double(Width)/double(Height):16./9.;
    const double HalfWidth=Local.X*FMath::Tan(FMath::DegreesToRadians(double(Pose.FOV)*.5));
    return FMath::Abs(Local.Y)<HalfWidth*.96 && FMath::Abs(Local.Z)<HalfWidth*.96/Aspect &&
        Battle.SpectatorCanSee(Camera,Subject) && !DebrisBlocks(Battle,Camera,Subject,FilmedBlast);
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
    if(Shot.FallenId!=INDEX_NONE)
    {
        if(!IsVisible(Shot.FallenId,true))return false;
        if(Shot.bSingleSubject)return true;
        return IsVisible(Shot.FallenId==Shot.Primary?Shot.Secondary:Shot.Primary);
    }
    if(Shot.bSingleSubject)
    {
        if(!Battle.Units.IsValidIndex(Shot.Primary))return false;
        const auto& F=Battle.Units[Shot.Primary];
        const FVector Body=F.Foot+FVector(0,0,F.HeadHeight()*.69);
        if(Shot.Stage==1 && Shot.Intent==EIntent::Anticipate && !DetailInRange(Pose,Body,WindupHalfWidth))
            return false;
        return F.Active() && SubjectVisible(Controller,Battle,Pose,Body);
    }
    if(Shot.Kind==ESnowfordDirectorShot::Ordnance)
    {
        if(Shot.Stage==2)
        {
            if(SubjectVisible(Controller,Battle,Pose,Shot.Focus))return true;
            if(!Shot.bRocket)
            {
                const bool bThrower=IsVisible(Shot.Primary);
                const bool bReceiver=IsVisible(Shot.Secondary);
                const bool bLanding=SubjectVisible(Controller,Battle,Pose,
                    Shot.SecondaryFocus+FVector(0,0,85.));
                if((!Shot.bPassView && bThrower && (bReceiver || bLanding)) || (bReceiver && bLanding))
                    return true;
            }
            // A rolling grenade is only 4 cm above the ground. If it slips
            // behind a curb, keep a visible blast area, never an empty wall.
            return !Shot.bRocket && FVector::DistSquared2D(Shot.Focus,Shot.SecondaryFocus)<FMath::Square(360.) &&
                SubjectVisible(Controller,Battle,Pose,Shot.Focus+FVector(0,0,105.));
        }
        if(Shot.Stage==3 && Shot.bImpactSubject && Battle.Units.IsValidIndex(Shot.Secondary))
        {
            const auto& Victim=Battle.Units[Shot.Secondary];
            const FVector Body=Victim.Foot+FVector(0,0,Victim.Active()?Victim.HeadHeight()*.72:55.);
            return ReactionReadable(Controller,Battle,Pose,Body) ||
                BurstVisible(Controller,Battle,Shot,Pose);
        }
        if(Shot.bTrackedProjectile)return BurstVisible(Controller,Battle,Shot,Pose);
        if(!SubjectVisible(Controller,Battle,Pose,Shot.Focus+FVector(0,0,65.),Shot.Key))return false;
        for(const auto& Fighter:Battle.Units)
            if(Fighter.Active() && FVector::DistSquared2D(Fighter.Foot,Shot.Focus)<FMath::Square(7000.) &&
               IsVisible(Fighter.Id))return true;
        return false;
    }
    if(Shot.bContactFrame)return PairReadable(Controller,Battle,Shot,Pose);
    if(Shot.Kind==ESnowfordDirectorShot::OverShoulder)
    {
        if(!Battle.Units.IsValidIndex(Shot.Primary))return false;
        const auto& F=Battle.Units[Shot.Primary];
        const bool bShooterVisible=IsVisible(Shot.Primary) ||
            SubjectVisible(Controller,Battle,Pose,F.Foot+FVector(0,0,F.HeadHeight()*.65));
        return ShoulderActionVisible(F,Battle.Time,bShooterVisible,IsVisible(Shot.Secondary));
    }
    if(Shot.Kind==ESnowfordDirectorShot::Rescue)
        return IsVisible(Shot.Primary) && IsVisible(Shot.Secondary,true);
    return IsVisible(Shot.Primary) && IsVisible(Shot.Secondary);
}

void FSnowfordDirector::UpdatePose(ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,float DeltaSeconds)
{
    const float Step=MotionStep(DeltaSeconds);
    if(bTransitioning)
    {
        TransitionElapsed+=Step;
        const float Progress=TransitionElapsed/FMath::Max(.001f,TransitionDuration);
        Controller.ApplyDirectorPose(TransitionPose(Progress),false);
        if(Progress>=1.f)
        {
            TargetPose=DesiredPose;
            Velocity=ExitVelocity;
            Acceleration={};
        }
        TraceCamera(Controller,Battle,DeltaSeconds,TEXT("transition"),FMath::Clamp(Progress,0.f,1.f));
        bTransitioning=Progress<1.f;
        return;
    }

    OrbitSeconds+=Step*MotionAmount;
    const bool bFollowing=Current.bSingleSubject || Current.bTrackRunner ||
        Current.Kind==EShot::OverShoulder ||
        Current.Kind==EShot::Rescue || Current.Stage==2 ||
        (Current.Stage==3 && Current.bImpactSubject);
    UpdateShotTracking(Controller,Battle,bFollowing?Step:Step*Ease(OrbitSeconds/.65f));
    const float Progress=FMath::Clamp(OrbitSeconds/FMath::Max(1.f,ShotMotionDuration),0.f,1.f);
    const auto Applied=CurrentPose(Controller);
    const bool bImpact=Current.Kind==EShot::Ordnance && Current.Stage==3 && Current.bTrackedProjectile;
    if(!bImpact)
    {
        // Fade the rate of the move when a fighter begins running. Never
        // rewind distance already travelled when the subject leaves frame.
        const bool bMoving=SubjectVelocity.SizeSquared2D()>FMath::Square(95.);
        MotionAmount=FMath::FInterpTo(MotionAmount,Current.FallenId!=INDEX_NONE?0.f:bMoving?.25f:1.f,Step,2.f);
    }
    auto Goal=ShotMotionPose(Progress,1.f);
    const bool bWide=Current.Kind==ESnowfordDirectorShot::Establishing || Current.Kind==ESnowfordDirectorShot::Result;
    const FVector Actual=Controller.Rig->GetActorLocation();
    if(!bWide && Current.Stage==0)
    {
        // Brake before the rig touches a wall. Resetting the tracking offset
        // at each blocked frame otherwise makes it creep into the wall again.
        const FVector Delta=CameraLocation(Goal)-Actual;
        if(Delta.SizeSquared()>FMath::Square(8.))
        {
            // Latch the stopping distance, otherwise slowing down shortens
            // the probe and repeatedly re-opens the route into the wall.
            const double Reach=FMath::Max(BrakeReach,30.+Velocity.Travel.Size()*.32);
            const FVector Ahead=Actual+Delta.GetSafeNormal()*Reach;
            if(!Battle.SpectatorCanSee(Actual,Ahead) || !CameraHasGroundClearance(Controller,Ahead))
            {
                if(Current.bTrackRunner && Current.RunnerPan==0. && BrakeReach==0. &&
                    Battle.Units.IsValidIndex(Current.Primary) && Battle.Units.IsValidIndex(Current.Secondary))
                    Current.RunnerPan=RunoutPan(Applied,Battle.Units[Current.Primary],
                        Battle.Units[Current.Secondary].Foot);
                BrakeReach=Reach;
                Goal=Applied;
            }
            else BrakeReach=0.;
        }
        else BrakeReach=0.;
    }
    if(Current.RunnerPan==0. && Current.Kind==EShot::Micro && Current.bSingleSubject &&
       !Current.bFireLane && !bQuickShot && Current.FallenId==INDEX_NONE &&
       Battle.Units.IsValidIndex(Current.Primary))
    {
        const double Pan=LeadPan(Applied,Battle.Units[Current.Primary],SubjectVelocity,Velocity.Travel);
        Current.EdgeSeconds=Pan!=0.?Current.EdgeSeconds+Step:0.f;
        const double Across=Applied.Look.UnrotateVector(Velocity.Travel).Y;
        const bool bCounterMotion=Across*FMath::Sign(Pan)<-90.;
        if(Current.EdgeSeconds>=(bCounterMotion?.05f:.18f))
            Current.RunnerPan=FRotator::NormalizeAxis(Applied.Look.Yaw-Current.Pose.Look.Yaw+Pan);
    }
    if(Current.RunnerPan!=0.)
    {
        // Leave space in front of a crossing subject or a blocked dolly.
        // The pan is picked once and cannot unwind if the runner stops.
        auto Angles=LensAngles(Current.Pose);
        Angles.Y+=Current.RunnerPan;
        Goal=PlaceLens(Goal,CameraLocation(Goal),Angles);
    }
    if(Current.Kind==EShot::Micro && Current.bSingleSubject && !Current.bFireLane &&
       Current.FallenId==INDEX_NONE && Battle.Units.IsValidIndex(Current.Primary) &&
       FVector::DotProduct(SubjectVelocity,Current.Pose.Look.Vector())<-160.)
    {
        int32 Width=0,Height=0;
        Controller.GetViewportSize(Width,Height);
        const double Aspect=Width>0 && Height>0?double(Width)/Height:16./9.;
        Current.ApproachTilt=FMath::Min(Current.ApproachTilt,
            ApproachTilt(Current.Pose,Actual,Battle.Units[Current.Primary],SubjectVelocity,Aspect));
    }
    if(Current.ApproachTilt<0.)
    {
        auto Angles=LensAngles(Goal);
        Angles.X=Current.Pose.Look.Pitch+Current.ApproachTilt;
        Goal=PlaceLens(Goal,CameraLocation(Goal),Angles);
    }
    // The flight curve already starts and ends at rest. A second filter
    // accumulates tracking error and would brake instantly on detonation.
    const bool bRocketFlight=Current.Kind==EShot::Ordnance && Current.Stage==2 && Current.bRocket;
    const auto Pose=(bImpact || bRocketFlight)?Goal:DampMotion(Applied,Goal,Step);
    const FVector Camera=CameraLocation(Pose);
    const bool bPathClear=bWide || Camera.Equals(Actual,.01) || Battle.SpectatorCanSee(Actual,Camera);
    const bool bVisible=bPathClear && ShotCompositionVisible(Controller,Battle,Current,Pose);
    LostCompositionSeconds=bVisible?0.f:LostCompositionSeconds+Step;
    // Do not move into a wall or down through the ground while retiring a shot.
    const bool bGroundClear=CameraHasGroundClearance(Controller,Camera);
    const bool bApplied=bPathClear && bGroundClear;
    if(bApplied)
        Controller.ApplyDirectorPose(Pose,false);
    else
    {
        Velocity={};
        Acceleration={};
    }
    const TCHAR* CameraPhase=!bApplied?TEXT("blocked"):
        Current.Kind==EShot::Ordnance && Current.Stage==2?
        (Current.bPassView?TEXT("flight_sector"):TEXT("flight_shoulder")):
        TEXT("hold");
    TraceCamera(Controller,Battle,DeltaSeconds,CameraPhase,Progress,bPathClear,bGroundClear);
    CaptureFrame(Battle,Step);
}

void FSnowfordDirector::CaptureFrame(const ACombatBattleSimulation& Battle,float Step) const
{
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

bool FSnowfordDirector::CanFilmPreparation(double Now,bool bInPlace) const
{
    if(!bHasShot || bTransitioning || Current.Kind==EShot::Result)return false;
    if(Current.Kind==EShot::Ordnance)
    {
        // Allow one reply from the same tube at the same confirmed victim.
        // Leave time for the first impact and never interrupt a rescue return.
        return !bInPlace && Current.Stage==3 && Current.bRocket && !Current.bSalvo &&
            Current.bImpactSubject && Viewer.bReadOutcome && !InterruptedRescue && Now-ShotStarted>=1.45 &&
            Now-LastRelease>=2.65;
    }
    // A withdrawn attack should not consume the cooldown for a real launch.
    if(Now-LastPreparation<2.35 || Now-LastRelease<3.25)return false;
    const double Age=Now-ShotStarted;
    // A long establishing move already showed the field. Do not lock out
    // the next wind-up for a second full establishing hold after it settles.
    if(Current.Kind==EShot::Establishing)
        return Age>=FMath::Clamp(2.15-double(TransitionDuration),.95,1.25);
    if(Current.Kind==EShot::Rescue)return Age>=(Current.bReturn?4.5:1.90);
    // A soldier in the current shot can shoulder a launcher while the
    // post-move hold is protected. Attach to him without editing the image.
    if(bInPlace && IsDetail(Current.Kind))
        return Age>=.35 && Now-LastCut>=1.25;
    if(bQuickShot)return Age>=FMath::Min(1.25,double(ShotMotionDuration));
    if(Current.bReframe || Current.bReveal)
        return Age>=.30 && Now-LastCut>=2.45;
    if(!bInPlace && IsDetail(Current.Kind) && Viewer.Saw(Current.Primary) &&
       Now-LastRelease>=12. && Now-PreviousCut>=5.05 && Age>=1.05)return true;
    // The audience has already watched the same subject throughout a
    // reveal. Count that time, while leaving a beat after coming to rest.
    return Age>=FMath::Clamp(2.15-double(TransitionDuration),.9,1.25);
}

FSnowfordDirector::FCandidate FSnowfordDirector::FindPreparation(const ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,double Now) const
{
    FCandidate Best;
    Best.bValid=false;
    for(const auto& F:Battle.Units)
    {
        const auto& P=F.Pending;
        if(!F.Active() || !F.Throwing() || P.Owner!=F.Id || P.Kind==ECombatPayload::Smoke)continue;
        const bool bSalvo=Current.Kind==EShot::Ordnance;
        if(bSalvo && (!P.IsRocket() || F.Id!=Current.Primary || P.Beneficiary!=Current.Secondary))continue;
        if(F.bDressing || F.Suppression>70 || F.Health<(P.IsRocket()?22:32))continue;
        const float Until=P.Release-Battle.Time;
        if(Until<MinimumPreparationLead || Until>FCombatThrow::WindupFor(P.Kind)+.04f)continue;
        const uint64 Key=OrdnanceKey(F.Id,P.Kind,P.StoryStamp);
        if(History.ContainsByPredicate([&](const FHistory& H){return H.Key==Key && Now-H.At<8.;}))continue;
        // A two-person shot can already contain the next thrower. Keep
        // the lens only when the release is large enough to read in frame.
        const bool bSameActor=IsDetail(Current.Kind) && CanFilmPreparation(Now,true) &&
            (F.Id==Current.Primary || (!Current.bSingleSubject && F.Id==Current.Secondary));
        const bool bCanEdit=CanFilmPreparation(Now);
        if(!bSameActor && !bCanEdit)continue;
        const bool bThreat=Current.Kind==EShot::Rescue && Battle.Units.IsValidIndex(Current.Primary) &&
            (P.Beneficiary==Current.Primary || P.Beneficiary==Current.Secondary ||
             FVector::DistSquared2D(P.ReservedArea(),Battle.Units[Current.Primary].Foot)<FMath::Square(850.));
        if(Current.Kind==EShot::Rescue && RescueEndAge<.9f &&
            (!bThreat || Current.bReturn) && (P.IsRocket() || RescueEndAge<.3f))continue;
        const bool bConnected=F.Id==Current.Primary || F.Id==Current.Secondary ||
            (P.Beneficiary!=INDEX_NONE && (P.Beneficiary==Current.Primary || P.Beneficiary==Current.Secondary));
        const bool bSeen=Viewer.Saw(F.Id) || Viewer.Saw(P.Beneficiary);
        const float Score=(P.IsRocket()?111.f:117.f)+Until*5.f+(bThreat?22.f:0.f)+
            (bConnected?12.f:0.f)+(bSeen?14.f:0.f);
        FCandidate Source;
        Source.Kind=EShot::Ordnance;
        Source.Stage=1;
        Source.Intent=EIntent::Anticipate;
        Source.bSingleSubject=true;
        Source.bUrgent=true;
        Source.Score=Score;
        Source.PredictedSeconds=Until;
        Source.Primary=F.Id;
        Source.Focus=F.Foot;
        Source.Storey=Battle.IsInside(0,F.Foot)?1:0;
        Source.Key=Key;
        // Preserve the reported target through flight. Its position must not
        // influence the launch composition or imply a confirmed hit.
        Source.Secondary=P.Beneficiary;
        Source.bRocket=P.IsRocket();
        Source.bSalvo=bSalvo;
        Source.bVisualBridge=Viewer.Saw(F.Id);
        const FVector Aim=P.IsRocket()?Battle.PreviewLanding(P):P.ReservedArea();
        Source.SecondaryFocus=Aim;
        Source.bValid=false;
        if(bSameActor && Velocity.Travel.Size()<105. && Velocity.Aim.Size()<4.)
        {
            const auto Lens=CurrentPose(Controller);
            // Seeing the muzzle is insufficient. A portrait across a fence
            // can lose the rocket as soon as it leaves the first metre.
            const bool bDeparture=!P.IsRocket() ||
                (SubjectVisible(Controller,Battle,Lens,FMath::Lerp(P.Start,Aim,.12)) &&
                 SubjectVisible(Controller,Battle,Lens,FMath::Lerp(P.Start,Aim,.34)));
            if(bDeparture && ShotCompositionVisible(Controller,Battle,Source,Lens) &&
                SubjectVisible(Controller,Battle,Lens,F.Foot+FVector(0,0,F.HeadHeight())) &&
                SubjectVisible(Controller,Battle,Lens,P.Start))
            {
                Source.Pose=Lens;
                Source.bOnSubject=Source.bValid=true;
                Source.Storey=Current.Storey;
                Source.Score+=24.f;
                return Source;
            }
        }
        // Keep a visible thrower on the same lens. Only a threat to a rescue
        // or a confirmed reply may break recovery for another camera angle.
        // A short fuse leaves little time to show the hand and the arc.
        // Spend the exception only after the previous subject was readable.
        // Recovery can cover the entire wind-up of an otherwise rare shot.
        // Use the last readable opportunity only after the previous face
        // registered, and only if a third cut cannot form a rapid cluster.
        const bool bLastChance=P.IsRocket() && Until<=.55f && Now-LastRelease>=12. &&
            Now-PreviousCut>=5.05 && Now-LastCut>=1.05 && !bQuickShot &&
            (Viewer.Saw(Current.Primary) || Current.Kind==EShot::Establishing) &&
            (!Current.bContactFrame || Viewer.bReadPair);
        const bool bMatchedAction=P.IsRocket()?
            (bLastChance || (bConnected && Now-LastCut>=2.25 && Now-PreviousCut>=4.85)):
            ((bSameActor && Viewer.Saw(F.Id) && Viewer.bReadPair) ||
                (Now-LastCut>=1.95 && Now-PreviousCut>=4.5) ||
                // A final chance to show the throw after an overview.
                // Preserve the minimum map read and the two-cut spacing.
                (Current.Kind==EShot::Establishing && Until<=.75f &&
                    Now-LastCut>=1.25 && Now-PreviousCut>=4.0));
        // An unrelated launch edited immediately after a short shot usually
        // requires a third cut to the receiving angle. Leave room for it.
        if(!bThreat && !bSalvo && !bSeen && !bLastChance && P.IsRocket() && Current.Kind!=EShot::Establishing &&
            (Now-LastCut<2.7 || Now-PreviousCut<4.8 ||
             (Current.bContactFrame && !Viewer.bReadPair && Now-ShotStarted<3.)))continue;
        if(!bCanEdit || (!bSalvo && !bThreat && !bMatchedAction && NeedsReadingTime(Now)))continue;
        // Choose the launch angle while there is still time to keep both
        // actions on the same lens. Only raise the shoulder for a clearer lane.
        for(int32 Index=0;Index<(P.IsRocket()?6:2);++Index)
        {
            const uint64 ShoulderKey=Index%2?Key^uint64(1ull<<32):Key;
            const double Lift=Index/2*125.;
            const auto Angle=P.IsRocket()?MakeRocketLaunchPose(F,Aim,ShoulderKey,Lift):
                MakeGrenadeThrowPose(F,Aim,ShoulderKey);
            auto Option=Source;
            Option.Pose=Angle;
            if(CrossesAxis(Battle.Units,Current,Option,CurrentPose(Controller)))continue;
            if(!ShotCompositionVisible(Controller,Battle,Source,Angle))continue;
            if(bLastChance && NeedsReadingTime(Now) &&
               (!SubjectVisible(Controller,Battle,Angle,FMath::Lerp(P.Start,Aim,.20)) ||
                !SubjectVisible(Controller,Battle,Angle,FMath::Lerp(P.Start,Aim,.65))))continue;
            const FVector Eye=CameraLocation(Angle);
            const FVector Chest=F.Foot+FVector(0,0,F.HeadHeight()*.7);
            float Quality=Score-Battle.Obscuration(Eye,Chest)*24.f;
            if(SubjectVisible(Controller,Battle,Angle,Aim+FVector(0,0,85.)))Quality+=5.f;
            if(P.IsRocket())
            {
                const FVector Axis=(Aim-F.Foot).GetSafeNormal2D();
                Quality-=float(Lift*.018);
                for(double Along:{.10,.22,.40,.55,.72,.88,.97})
                    if(SubjectVisible(Controller,Battle,Angle,FMath::Lerp(P.Start,Aim,Along)))Quality+=2.5f;
                if(SubjectVisible(Controller,Battle,Angle,Aim+FVector(0,0,75.)-Axis*52.))Quality+=6.f;
                const FVector Side(-Axis.Y,Axis.X,0.);
                // Prefer the upwind shoulder. The VFX exhaust is independent
                // of the smoke clouds used for tactical visibility tests.
                if(FVector::DotProduct(Eye-F.Foot,Side)*FVector::DotProduct(Battle.Wind,Side)<0.)Quality+=2.f;
            }
            if(Source.bValid && Source.Score>=Quality)continue;
            Source.Pose=Angle;
            Source.Score=Quality;
            Source.bValid=true;
        }
        if(Source.bValid && (!Best.bValid || Source.Score>Best.Score))Best=Source;
    }
    return Best;
}

bool FSnowfordDirector::CanBeginQuickSequence(double Now) const
{
    const double Age=Now-ShotStarted;
    return Now>=NextQuickSequence && RhythmIntensity>=.74f && RhythmBudget>=1.15f &&
        !NeedsReadingTime(Now) &&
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

FSnowfordDirector::FCandidate FSnowfordDirector::FindQuickCut(const TArray<FCandidate>& Candidates,double Now,
    TArray<FRank>* Ranks) const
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
        if(C.bNewInformation)Option.Score+=10.f;
        if(C.bVisualBridge)Option.Score+=9.f;
        if(bQuickShot || IsDetail(Current.Kind))
        {
            const bool bSameActor=C.Primary==Current.Primary;
            const bool bSameExchange=Current.Primary==C.Secondary && Current.Secondary==C.Primary;
            if(!bSameActor && !bSameExchange && !C.bVisualBridge)continue;
            if(bQuickShot && !bSameExchange && !C.bNewInformation)continue;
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
        }
        else if(C.Kind==EShot::OverShoulder)Option.Score+=3.f;
        if(Ranks)(*Ranks)[&C-Candidates.GetData()].Quick=Option.Score;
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
    // Keep the outgoing screen direction when the shoulder cannot see impact.
    const FVector Camera=End-Axis*(bRocket?1350.:870.)+
        Side*Sign*(bRocket?770.:1030.)+FVector(0,0,bRocket?590.:720.);
    return PoseFromCameraAndFocus(Camera,End+FVector(0,0,135.),bRocket?60.f:55.f);
}

float FSnowfordDirector::BurstHoldDuration() const
{
    return ShotStarted-PreviousCut<5.05?
        FMath::Clamp(float(2.8-(ShotStarted-LastCut)),1.15f,1.65f):1.15f;
}

bool FSnowfordDirector::ShouldHoldImpact(double Now) const
{
    const double Age=Now-ShotStarted;
    const double Minimum=Current.bImpactSubject?.55:.32;
    if(Age>=Minimum && (LostCompositionSeconds>=CompositionGraceSeconds ||
        Viewer.ReactionGap>=.15f))return false;
    if(Current.bImpactSubject && !Viewer.bReadOutcome && Viewer.Outcome<=0.f &&
        Age>=BurstHoldDuration())return false;
    if(Age<ShotMotionDuration)return true;
    return Current.bImpactSubject && Viewer.Outcome>0.f && LostCompositionSeconds<.1f &&
        Age<2.85 && (!Viewer.bReadOutcome || Now-LastCut<2.85);
}

bool FSnowfordDirector::AdvanceOrdnance(ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,double Now)
{
    if(Current.Stage==3)
    {
        // A very short flight can land before the render thread completes its
        // handoff. The impact composition owns the camera from this point.
        const float Age=float(Now-ShotStarted);
        if(!Current.bRocket && !Current.bIncoming && Current.bImpactSubject && Viewer.bReadOutcome &&
           Age>=1.15f && LostCompositionSeconds<.2f && Viewer.ReactionGap<.15f)
        {
            for(const auto& Flight:Battle.Projectiles)
            {
                if(Flight.Kind!=ECombatPayload::Frag || Flight.Owner!=Current.Primary ||
                   Flight.Release<Battle.Time-Age || Flight.Arrival()-Battle.Time<1.1f ||
                   FVector::DistSquared2D(Flight.End,Current.Focus)>FMath::Square(720.))continue;
                const uint64 Key=OrdnanceKey(Flight.Owner,Flight.Kind,Flight.StoryStamp);
                if(History.ContainsByPredicate([Key](const FHistory& H){return H.Key==Key;}))continue;
                if(Battle.Time-Flight.Release<FMath::Clamp(Flight.Flight*.48f,.32f,.78f))return true;
                FCandidate Incoming;
                Incoming.Key=Key;
                Incoming.Stage=2;
                Incoming.Intent=EIntent::Follow;
                Incoming.Kind=EShot::Ordnance;
                Incoming.bIncoming=true;
                Incoming.Primary=Flight.Owner;
                Incoming.Secondary=Flight.Beneficiary;
                Incoming.Focus=Flight.DisplayPoint(Battle.ProjectileAlpha());
                Incoming.SecondaryFocus=Flight.End;
                Incoming.LaunchOrigin=Flight.Start;
                Incoming.Pose=CurrentPose(Controller);
                Incoming.Storey=Current.Storey;
                Incoming.PredictedSeconds=Flight.Arrival()-Battle.Time;
                BeginCandidate(Controller,Battle,Incoming,Now);
                BeginFlight(Controller,Battle,Flight,Now);
                return true;
            }
        }
        if(CanFilmPreparation(Now) && Now-LastPreparationCheck>=PreparationCheckInterval)
        {
            LastPreparationCheck=Now;
            const auto Next=FindPreparation(Controller,Battle,Now);
            if(Next.bValid)
            {
                BeginCandidate(Controller,Battle,Next,Now,false,true);
                LastPreparation=LastDecision=Now;
                return true;
            }
        }
        // An impact cut already redirected the eye. Give a visible victim
        // time to react before an unrelated transfer. Keep an empty blast short.
        return ShouldHoldImpact(Now);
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
        if(Current.Stage!=1 || !Battle.Units.IsValidIndex(Current.Primary))return false;
        const auto& Shooter=Battle.Units[Current.Primary];
        const bool bPreparing=Shooter.Active() && Shooter.Throwing() && Matches(Shooter.Pending);
        if(!bPreparing && !bSawRelease && Current.Intent==EIntent::Anticipate)
        {
            Current.Intent=EIntent::React;
            Current.Secondary=INDEX_NONE;
            Viewer.VisibleB=INDEX_NONE;
            Viewer.Secondary=Viewer.Outcome=0.f;
            Viewer.bReadOutcome=false;
            CommitThread(Current,Now);
            if(bDebug)Diagnostics.Payload.Add(FString::Printf(TEXT("%.2f 秒  已取消，不再等待出手"),Battle.Time));
        }
        // Keep a brief reaction when the shooter aborts; never renew this
        // hold as if it were a completed launch.
        const bool bFinishingHold=Current.bOnSubject && Shooter.Active() && Now<HoldUntil;
        return LostCompositionSeconds<.55f && (bFinishingHold || Now-ShotStarted<
            (bPreparing?ShotMotionDuration:1.05f));
    }
    const float Release=P?P->Release:B->Release;
    const bool bRocket=P?P->IsRocket():B->Kind==ECombatPayload::RPG;
    const auto Lens=CurrentPose(Controller);
    if(Current.Stage==1 && !bSawRelease)
    {
        bSawRelease=true;
        LastRelease=Now;
        const bool bReleaseVisible=ShotCompositionVisible(Controller,Battle,Current,Lens);
        if(bDebug)Diagnostics.Payload.Add(FString::Printf(TEXT("%.2f 秒  已出手    出手构图 %s"),
            Release,bReleaseVisible?TEXT("通过"):TEXT("未通过")));
        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector release_in_frame t=%.2f primary=%d payload=%s visible=%d key=%llu"),
            Release,Current.Primary,bRocket?TEXT("rpg"):TEXT("frag"),
            int32(bReleaseVisible),Current.Key);
    }
    if(P && Current.Stage==2)
    {
        // Look for a clear receiving angle after passing a roof or
        // a smoke screen. Keep the event key through the handoff.
        if(Current.bAwaitingApproach)
        {
            const FVector Point=P->DisplayPoint(Battle.ProjectileAlpha());
            const double Remaining=FVector::Dist(Point,Current.SecondaryFocus)/FCombatThrow::RocketSpeed;
            if(Remaining<=.36 || !SubjectVisible(Controller,Battle,Lens,Point))
                BeginFlight(Controller,Battle,*P,Now);
        }
        return true;
    }
    if(Current.Stage==1)
    {
        // Leave a few frames for recoil. Decide on simulation time, even
        // when a low render rate steps straight from wind-up to a live blast.
        const float Recoil=bRocket?(Current.bOnSubject?.065f:.105f):P?FMath::Clamp(P->Flight*.42f,.32f,.64f):.32f;
        if(Battle.Time-Release<Recoil ||
           Now-ShotStarted<(bRocket?.20:.42))return true;
        if(P)
        {
            BeginFlight(Controller,Battle,*P,Now);
            return true;
        }
    }

    // The blast is the continuation of this launch, including short grenades
    // whose projectile completed before the next rendered frame.
    const float ForecastError=Current.Stage==2?FVector::Dist(Current.SecondaryFocus,B->Origin):-1.f;
    Current.Stage=3;
    Current.Intent=EIntent::Impact;
    Viewer.VisibleB=INDEX_NONE;
    Viewer.Secondary=Viewer.Outcome=0.f;
    Viewer.bReadOutcome=false;
    Current.bSingleSubject=false;
    Current.Focus=B->Origin+B->Normal*ImpactSurfaceOffset;
    Current.bTrackedProjectile=true;
    Current.bImpactSubject=false;
    Current.Secondary=INDEX_NONE;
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
    CommitThread(Current,Now);
    Current.Storey=Battle.IsInside(0,B->Origin)?1:0;
    ShotStarted=Now;
    ShotMotionDuration=Current.bImpactSubject?(bRocket?2.15f:1.8f):BurstHoldDuration();
    auto Arrival=MakeArrivalPose(Current.LaunchOrigin,B->Origin,CameraLocation(Lens),bRocket);
    // Geometry can change during flight. If the planned angle is blocked,
    // try a higher angle on the same side of the line, never a reverse shot.
    for(double Lift:{350.,740.,1150.})
    {
        if(ShotCompositionVisible(Controller,Battle,Current,Arrival))break;
        const auto Base=MakeArrivalPose(Current.LaunchOrigin,B->Origin,CameraLocation(Lens),bRocket);
        Arrival=PoseFromCameraAndFocus(CameraLocation(Base)+FVector(0,0,Lift),
            Current.Focus+FVector(0,0,100.),Base.FOV);
    }
    if(Current.bImpactSubject && (!Current.bPassView || Now-LastCut>(bRocket?.73:1.2)))
    {
        // A wall can hide the street from every elevation at a single
        // azimuth. Stay on this side and try looking along the wall.
        const auto& Victim=Battle.Units[Current.Secondary];
        const FVector Body=Victim.Foot+FVector(0,0,Victim.Active()?Victim.HeadHeight():55.);
        const FVector Burst=Current.Focus+FVector(0,0,105.);
        const FVector Axis=(B->Origin-Current.LaunchOrigin).GetSafeNormal2D();
        const FVector Side(-Axis.Y,Axis.X,0.);
        const double Sign=FVector::DotProduct(CameraLocation(Lens)-B->Origin,Side)<0.?-1.:1.;
        const FVector Torso=Victim.Foot+FVector(0,0,Victim.Active()?Victim.HeadHeight()*.72:55.);
        const FVector Centre=FMath::Lerp(Burst,Body,.45);
        double BestScore=-DBL_MAX;
        const auto Consider=[&](const FVector& Eye)
        {
            // A fighter may intercept the rocket well before the wall in
            // the map preview. Search around the *actual* hit and preserve
            // both body and burst in frame, even from above a tall roof.
            const double HalfWidth=FMath::Max(915.,FVector::Dist(Burst,Body)*.9);
            const float FOV=FMath::Clamp(float(FMath::RadiansToDegrees(2.*FMath::Atan2(
                HalfWidth,FVector::Dist(Eye,Centre)))),16.f,65.f);
            const auto Option=PoseFromCameraAndFocus(Eye,Centre,FOV);
            const FVector ActualEye=CameraLocation(Option);
            if(Option.Look.Pitch<-61. || !CameraHasGroundClearance(Controller,ActualEye) ||
                (bRocket && !ClearOfTrail(ActualEye,Current.LaunchOrigin,B->Origin)) ||
                !ShotCompositionVisible(Controller,Battle,Current,Option))return;
            const bool bPerson=SubjectVisible(Controller,Battle,Option,Body);
            const bool bBurst=BurstVisible(Controller,Battle,Current,Option);
            const double Separation=FMath::Abs(Option.Look.UnrotateVector(Body-Burst).Y)/HalfWidth;
            const bool bTorso=ReactionReadable(Controller,Battle,Option,Torso);
            const double Trees=FMath::Max(CanopyRisk(Controller,Option,Burst),CanopyRisk(Controller,Option,Torso));
            const double Haze=Battle.Obscuration(ActualEye,Torso)+Battle.Obscuration(ActualEye,Burst);
            const double Score=4.*int32(bPerson)+6.*int32(bBurst)+35.*int32(bTorso)
                +FMath::Min(1.,Separation)*2.-Trees*9.-Haze*2.
                -FMath::Abs(Option.Look.Pitch)*.04-AngleDistance(Option.Look.Yaw,Lens.Look.Yaw)*.014
                -FMath::Max(0.,Option.EyeHeight-2800.)*.0012;
            if(Score>BestScore)
            {
                BestScore=Score;
                Arrival=Option;
            }
        };
        Consider(CameraLocation(Arrival));
        for(double Distance:{950.,1550.,2450.,3800.,5700.})
        for(double Angle:{12.,30.,55.,85.,115.,145.,165.})
        for(double Lift:{.26,.40,.52,.7,.9,1.12,1.45,1.7})
        {
            const double Radians=FMath::DegreesToRadians(Angle);
            const FVector Arm=Side*(Sign*FMath::Sin(Radians))-Axis*FMath::Cos(Radians);
            Consider(B->Origin+Arm*Distance+FVector(0,0,Lift*Distance));
        }
    }
    const bool bArrivalVisible=ShotCompositionVisible(Controller,Battle,Current,Arrival);
    const FVector FromCamera=CameraLocation(Lens);
    const FVector ArrivalCamera=CameraLocation(Arrival);
    const bool bLensVisible=ShotCompositionVisible(Controller,Battle,Current,Lens);
    // Protect the receiving shot through a short flight. Only spend
    // another edit if the image actually gains the missing reaction.
    bool bGainReaction=false;
    if(Current.bImpactSubject)
    {
        const auto& Victim=Battle.Units[Current.Secondary];
        const FVector Body=Victim.Foot+FVector(0,0,Victim.Active()?Victim.HeadHeight()*.72:55.);
        bGainReaction=!ReactionReadable(Controller,Battle,Lens,Body) &&
            ReactionReadable(Controller,Battle,Arrival,Body);
    }
    const bool bArrivalCut=bArrivalVisible && (!bLensVisible || bGainReaction) &&
        (!Current.bPassView || Now-LastCut>(bRocket?.73:1.2));
    TargetPose=DesiredPose=bArrivalCut?Arrival:Lens;
    if(!bLensVisible && !bArrivalCut)ShotMotionDuration=.34f;
    if(bLensVisible || bArrivalCut)LostCompositionSeconds=0.f;
    StopMotion();
    Current.Pose=DesiredPose;
    if(bArrivalCut)
    {
        // Match the impact with a safe landing angle. A cut at the blast
        // masks the reposition and avoids a fast cross-map camera sweep.
        Controller.ApplyDirectorPose(Arrival,true);
        RecordCut(Now);
    }
    OrbitSeconds=0.f;
    if(bDebug)
    {
        Diagnostics.Payload.Add(ForecastError<0.f?TEXT("未取得飞行预测"):FString::Printf(TEXT("落点预测误差 %.2f m"),ForecastError*.01));
        Diagnostics.Payload.Add(FString::Printf(TEXT("原机位 %s    落点机位 %s    %s"),
            bLensVisible?TEXT("可读"):TEXT("失构"),bArrivalVisible?TEXT("可读"):TEXT("失构"),
            bArrivalCut?TEXT("直切落点"):TEXT("保留机位")));
        RecordPayload(Battle);
    }
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector impact t=%.2f primary=%d victim=%d followed=%d lensvis=%d arrivalvis=%d cut=%d distance=%.0f yawdelta=%.1f forecast_error=%.0f key=%llu"),
        B->Born,Current.Primary,Current.Secondary,int32(bSawRelease),
        int32(bLensVisible),int32(bArrivalVisible),
        int32(bArrivalCut),FVector::Dist(FromCamera,ArrivalCamera),
        AngleDistance(Lens.Look.Yaw,Arrival.Look.Yaw),ForecastError,Current.Key);
    return true;
}

bool FSnowfordDirector::Tick(ASnowfordController& Controller,ACombatBattleSimulation* Battle,
    float DeltaSeconds,double Now,bool bAllowed)
{
    bDebug=Controller.bDirectorDebug;
    static const bool bLegacy=FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorLegacy"));
    static const bool bShadow=FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorShadow"));
    static const bool bPreview=!bShadow && FParse::Param(FCommandLine::Get(),TEXT("SnowfordStageShadow"));
    if(!bLegacy && Controller.bDirectorEnabled && Battle && !Battle->IsDeploying())
    {
        if(!Studio)Studio=MakeShared<SnowfordLens::FStudio>();
        Studio->Collect(*Battle);
        if(bPreview)
        {
            if(!Rehearsal)Rehearsal=MakeShared<SnowfordLens::FStudio>();
            Rehearsal->Collect(*Battle,true);
        }
    }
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

    if(Studio)
    {
        if(Rehearsal)Rehearsal->Tick(*this,Controller,*Battle,DeltaSeconds,Now,true);
        Studio->Tick(*this,Controller,*Battle,DeltaSeconds,Now,bShadow);
        if(!bShadow)return bHasShot;
    }
    UpdateContacts(Battle->Units,Battle->Time);
    UpdateRhythm(*Battle,DeltaSeconds);
    const double Age=Now-ShotStarted;
    const bool bQuickReady=bQuickShot && (Age>=ShotMotionDuration ||
        (Age>=.95 && LostCompositionSeconds>=CompositionGraceSeconds));
    const bool bOrdnance=bHasShot && Current.Kind==EShot::Ordnance;
    if(!bTransitioning && IsDetail(Current.Kind) && Battle->Units.IsValidIndex(Current.Primary))
    {
        const auto& Subject=Battle->Units[Current.Primary];
        const bool bResting=Subject.Active() && !Subject.Moving() &&
            (Subject.Action==EAction::Hide || Subject.Action==EAction::Hold) &&
            Subject.Move.Size2D()<75. && Velocity.Travel.Size()<45. && Velocity.Aim.Size()<1.;
        PassiveSeconds=bResting?PassiveSeconds+DeltaSeconds:0.f;
    }
    else PassiveSeconds=0.f;
    if(Current.Kind==EShot::Rescue && Battle->Units.IsValidIndex(Current.Primary))
    {
        const auto& Helper=Battle->Units[Current.Primary];
        const auto& Squad=Battle->Squads[Helper.Team];
        const bool bRescuing=Helper.Active() && Squad.Helper==Helper.Id && Squad.Casualty==Current.Secondary;
        RescueEndAge=bRescuing?0.f:RescueEndAge+DeltaSeconds;
    }
    // The fall of a subject already in the frame is the result of the
    // action. Preserve that angle briefly if the fallen body is visible.
    // An unseen casualty elsewhere is never a reason to interrupt the shot.
    if(bHasShot && !bTransitioning && !bQuickShot && !Battle->bFinished &&
        (Current.Kind==EShot::Tactical || Current.Kind==EShot::Micro ||
         Current.Kind==EShot::OverShoulder))
    {
        if(Current.FallenId==INDEX_NONE)
        {
            for(int32 Id:{Current.Primary,Current.Secondary})
            {
                if(!Battle->Units.IsValidIndex(Id))continue;
                const auto& Fighter=Battle->Units[Id];
                if(!RecentFall(Current,Fighter,Battle->Time))continue;
                FCandidate Outcome=Current;
                Outcome.FallenId=Id;
                if(!ShotCompositionVisible(Controller,*Battle,Outcome,CurrentPose(Controller)))continue;
                Current.FallenId=Id;
                Current.Intent=EIntent::Impact;
                Viewer.Outcome=0.f;
                Viewer.bReadOutcome=false;
                // Let both the fall and the survivor register on this angle.
                // A fresh cut immediately after the first one loses the link.
                Current.FallUntil=FMath::Max3(Now+1.05,ShotStarted+TransitionDuration+.12,LastCut+2.65);
                break;
            }
        }
        if(Current.FallenId!=INDEX_NONE && Now<Current.FallUntil && LostCompositionSeconds<.2f)
        {
            UpdatePose(Controller,*Battle,DeltaSeconds);
            return true;
        }
    }
    // Once committed, poll only the actual launch, not the full candidate
    // list. A rocket may have already landed by the next ordinary decision.
    if(!bTransitioning && bOrdnance && !Battle->bFinished && AdvanceOrdnance(Controller,*Battle,Now))
    {
        UpdatePose(Controller,*Battle,DeltaSeconds);
        return true;
    }

    if(!Battle->bFinished && (CanFilmPreparation(Now) || CanFilmPreparation(Now,true)) &&
        Now-LastPreparationCheck>=PreparationCheckInterval)
    {
        LastPreparationCheck=Now;
        const FCandidate Preparation=FindPreparation(Controller,*Battle,Now);
        if(Preparation.bValid)
        {
            if(bQuickShot)EndQuickSequence(Now);
            BeginCandidate(Controller,*Battle,Preparation,Now,false,!Preparation.bOnSubject);
            LastPreparation=LastDecision=Now;
            if(Preparation.bOnSubject)UpdatePose(Controller,*Battle,DeltaSeconds);
            else TraceCamera(Controller,*Battle,DeltaSeconds,TEXT("hold"),0.f);
            return true;
        }
    }

    if(!bTransitioning && !bQuickShot && Current.bContactFrame && !Current.bSingleSubject &&
        Viewer.Saw(Current.Primary) && LostCompositionSeconds>=.13f &&
        Battle->Units.IsValidIndex(Current.Primary) && !Battle->bFinished)
    {
        // A visible blast may obscure the far end before the pair has been
        // read. Stay with the foreground action without crediting the pair.
        const auto& Near=Battle->Units[Current.Primary];
        const auto Lens=CurrentPose(Controller);
        const bool bBlast=Battle->Blasts.ContainsByPredicate([&](const FCombatBlast& B)
        {
            return B.Kind!=ECombatPayload::Smoke && Battle->Time>=B.Born && Battle->Time-B.Born<.8f &&
                FVector::DistSquared2D(Near.Foot,B.Origin)<FMath::Square(1650.) &&
                SubjectVisible(Controller,*Battle,Lens,B.Origin+FVector(0,0,105.),
                    OrdnanceKey(B.Owner,B.Kind,B.StoryStamp));
        });
        const bool bUnderFire=Battle->Time-FMath::Max(Near.LastIncoming,Near.LastHit)<1.f;
        if(Near.Active() && (bBlast || bUnderFire ||
            (Viewer.bReadPair && (Near.Firing() || Near.Move.Size2D()>120.))))
        {
            Current.bSingleSubject=true;
            Current.Intent=EIntent::React;
            Current.ReactionUntil=FMath::Max(Now+.75,LastCut+2.55);
            Viewer.Outcome=0.f;
            Viewer.bReadOutcome=false;
        }
    }
    // Let a genuine departure carry a shoulder shot while the foreground
    // fighter remains visible, even if the far target has just ducked.
    if(!bTransitioning && !bQuickShot && Current.Kind==EShot::OverShoulder &&
        !Current.bSingleSubject && LostCompositionSeconds>=.2f && (Age<1.5 || Current.bReframe) &&
        Battle->Units.IsValidIndex(Current.Primary) && !Battle->bFinished)
    {
        const auto& Actor=Battle->Units[Current.Primary];
        const auto Lens=CurrentPose(Controller);
        if(Actor.Active() && Actor.Move.Size2D()>150. &&
           SubjectVisible(Controller,*Battle,Lens,Actor.Foot+FVector(0,0,Actor.HeadHeight()*.69)) &&
           SubjectVisible(Controller,*Battle,Lens,Actor.Foot+FVector(0,0,Actor.HeadHeight())))
        {
            Current.bSingleSubject=true;
            Current.Intent=EIntent::Act;
            UE_LOG(LogTemp,Display,TEXT("SnowfordDirector shoulder_departure t=%.3f seq=%d primary=%d"),
                Battle->Time,TraceShotIndex,Current.Primary);
        }
    }
    // A stationary subject can unexpectedly sprint out during a reveal.
    // Count genuine departures during the move too. A post crossing or a
    // crouch in frame must never truncate the easing curve.
    if(bTransitioning && (Current.bReveal || Current.bReframe) &&
        (Current.bSingleSubject || Current.Kind==EShot::Tactical) &&
        Battle->Units.IsValidIndex(Current.Primary))
    {
        const auto& Actor=Battle->Units[Current.Primary];
        const auto Lens=CurrentPose(Controller);
        const FVector Torso=Actor.Foot+FVector(0,0,Actor.HeadHeight()*.72);
        const FVector Local=Lens.Look.UnrotateVector(Torso-CameraLocation(Lens));
        const bool bOutside=Local.X<=0. || FMath::Abs(Local.Y)>=
            Local.X*FMath::Tan(FMath::DegreesToRadians(double(Lens.FOV)*.5));
        LostCompositionSeconds=bOutside?LostCompositionSeconds+DeltaSeconds:0.f;
        if(bOutside && RanOffScreen(Lens,Actor,Age))bTransitioning=false;
    }
    const bool bExit=bHasShot && !bQuickShot && !bTransitioning && LostCompositionSeconds>0.f &&
        Battle->Units.IsValidIndex(Current.Primary) &&
        RanOffScreen(CurrentPose(Controller),Battle->Units[Current.Primary],Age);
    // A brief post crossing can recover. Once a close shot has played,
    // leave sooner if the central subject has actually disappeared.
    bool bLostPrimary=false;
    if(bHasShot && !bTransitioning && !bQuickShot && IsDetail(Current.Kind) &&
       LostCompositionSeconds>=.25f && Now-LastCut>=1.85 && Current.FallenId==INDEX_NONE &&
       Battle->Units.IsValidIndex(Current.Primary))
    {
        const auto& Subject=Battle->Units[Current.Primary];
        const auto View=CurrentPose(Controller);
        bLostPrimary=!SubjectVisible(Controller,*Battle,View,
            Subject.Foot+FVector(0,0,Subject.HeadHeight()*.72)) &&
            !SubjectVisible(Controller,*Battle,View,Subject.Foot+FVector(0,0,Subject.HeadHeight()));
    }
    const double Interval=RhythmIntensity>.45f?.16:.34;
    if(!bTransitioning && (!bHasShot || bOrdnance || bQuickReady || bExit || bLostPrimary ||
        (Battle->bFinished && Current.Kind!=EShot::Result) || (!bQuickShot && Current.Kind!=EShot::Result && Now-LastDecision>=Interval)))
    {
        TArray<FCandidate> Candidates;
        GatherCandidates(Controller,*Battle,Now,Candidates);
        const FCandidate& Wide=Candidates[0];
        const bool bLost=bExit || bLostPrimary || LostCompositionSeconds>=CompositionGraceSeconds;
        const bool bDucking=Current.Kind==EShot::OverShoulder && LostCompositionSeconds>.22f &&
            Age>=1.35 && Battle->Units.IsValidIndex(Current.Primary) &&
            Battle->Units[Current.Primary].Active();
        // When a reaction shot has almost shown the full reload, let
        // the magazine seat and the rifle come back up before a routine
        // return to the map. A real launch or casualty still has priority.
        if(Current.Kind==EShot::Micro && Current.bReveal && Current.bSingleSubject &&
            Age<ShotMotionDuration+.2 && LostCompositionSeconds==0.f &&
            Battle->Units.IsValidIndex(Current.Primary))
        {
            const auto& Soldier=Battle->Units[Current.Primary];
            const double Left=Soldier.ActionEnd-Battle->Time;
            if(Soldier.Action==EAction::Reload && Left>0. && Left<=.75)
                Current.ReactionUntil=Now+Left+.4;
        }
        const bool bAfterFall=Current.FallenId!=INDEX_NONE && Now>=Current.FallUntil;
        const bool bFinished=bAfterFall || (Now>=Current.ReactionUntil && ActionFinished(*Battle,Age));
        const bool bExpired=bAfterFall || (Now>=Current.ReactionUntil && Age>=ShotMotionDuration);
        const bool bEvacuating=Current.Kind==EShot::Rescue && (RescueEndAge<.9f ||
            (Current.bTreating && Age<TransitionDuration+.12));
        const FCandidate* Rescue=nullptr;
        for(const auto& C:Candidates)
            if(C.bValid && C.Kind==EShot::Rescue && C.bUrgent && (!Rescue || C.bReturn))
                Rescue=&C;
        if(Battle->bFinished)
        {
            if(bQuickShot)EndQuickSequence(Now);
            const auto* Result=Candidates.FindByPredicate([](const FCandidate& C){return C.Kind==EShot::Result;});
            if(Result && (!bHasShot || !SameSubject(*Result,Current)))
                BeginCandidate(Controller,*Battle,*Result,Now,!bHasShot);
        }
        else if(!bHasShot)BeginCandidate(Controller,*Battle,Wide,Now,true);
        else if(Rescue && !bEvacuating && (bLost || bOrdnance || bQuickReady || bFinished || Age>=2.65) &&
            (Rescue->bReturn || bLost || !NeedsReadingTime(Now) || Rescue->bVisualBridge))
        {
            if(bQuickShot)EndQuickSequence(Now);
            BeginCandidate(Controller,*Battle,*Rescue,Now);
        }
        else if(bEvacuating && !Current.bTreating && LostCompositionSeconds>=.22f &&
            Age>=2.4 && Now-LastCut>=2.4 && Battle->Units.IsValidIndex(Current.Primary) &&
            Battle->Units.IsValidIndex(Current.Secondary) &&
            Battle->Units[Current.Primary].Action==EAction::Drag)
        {
            // A drag route can be assigned or changed after the opening
            // frame. Keep both people in the story when a corner hides them.
            FCandidate Recovery=Current;
            const auto& Medic=Battle->Units[Current.Primary];
            const auto& Patient=Battle->Units[Current.Secondary];
            Recovery.bRecovery=true;
            Recovery.Pose=CurrentPose(Controller);
            Recovery.Focus=(Medic.Foot+Patient.Foot)*.5;
            Recovery.SecondaryFocus=Patient.Foot;
            Recovery.bValid=FrameRescue(Controller,*Battle,Recovery);
            if(Recovery.bValid)BeginCandidate(Controller,*Battle,Recovery,Now,false,true);
            else if(bLost)BeginCandidate(Controller,*Battle,Wide,Now);
        }
        else if(bEvacuating && !Current.bTreating && Age>=3. &&
            Battle->Units.IsValidIndex(Current.Primary) &&
            Battle->Units[Current.Primary].Action==EAction::Aid)
        {
            Current.bTreating=true;
            const auto Care=FindTreatment(Controller,*Battle);
            if(Care.bValid)BeginCandidate(Controller,*Battle,Care,Now);
        }
        else if(!bEvacuating || bLost || (Age>=14.5 && RescueEndAge==0.f && !Current.bTreating))
        {
            // Score only viable continuations. A high score across the map
            // must not suppress a good angle in the current street, or renew
            // a cancelled launch for another full shot.
            static const bool bTraceChoices=FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorTrace"));
            TArray<FRank> Ranks;
            if(bDebug)Ranks.SetNum(Candidates.Num());
            for(auto& C:Candidates)
            {
                const bool bDistant=ShouldBlockLocalHop(C,Now);
                const bool bAxisFlip=C.bValid && IsDetail(Current.Kind) && IsDetail(C.Kind) &&
                    CrossesAxis(Battle->Units,Current,C,CurrentPose(Controller));
                const bool bSpent=(bLost || bOrdnance || bAfterFall || bFinished || bExpired) && SameSubject(C,Current);
                if(bDebug)Ranks[&C-Candidates.GetData()].Rejection=!C.bValid?TEXT("构图不可读"):
                    bAxisFlip?TEXT("越轴"):bDistant?TEXT("跨战区"):bSpent?TEXT("已拍完"):nullptr;
                if(bTraceChoices)
                {
                    const auto* Lane=FindContact(C.Primary,C.Secondary);
                    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector candidate t=%.3f seq=%d key=%llu intent=%s primary=%d secondary=%d eligibility=%s base=%.1f urgent=%d bridge=%d reply=%d pair=%d gain=%d heat=%.2f confidence=%.2f trend=%.2f closing=%.1f pinned=%d withdrawal=%d"),
                        Battle->Time,TraceShotIndex,C.Key,EditorialIntent(C),C.Primary,C.Secondary,
                        !C.bValid?TEXT("unreadable"):bAxisFlip?TEXT("axis"):bDistant?TEXT("district"):bSpent?TEXT("spent"):TEXT("eligible"),
                        C.Score,int32(C.bUrgent),int32(C.bVisualBridge),int32(C.bReply),int32(C.bShowsPair),
                        int32(C.bNewInformation),C.Importance,C.Confidence,Lane?Lane->Trend:0.f,
                        Lane?Lane->Closing:0.f,int32(Lane && Lane->bPinned),int32(Lane && Lane->bWithdrawal));
                }
                if(bAxisFlip || bDistant || bSpent)C.bValid=false;
            }
            const bool bCanQuick=bQuickShot?CanContinueQuickSequence(Now):CanBeginQuickSequence(Now);
            const FCandidate Quick=bCanQuick?FindQuickCut(Candidates,Now,bDebug?&Ranks:nullptr):FCandidate();
            if(bCanQuick && Quick.bValid)
            {
                if(bDebug)RecordChoices(Candidates,Ranks,Battle->Time);
                if(!bQuickShot)QuickSequenceStarted=Now;
                ++QuickShotCount;
                BeginCandidate(Controller,*Battle,Quick,Now,false,true,true);
            }
            else
            {
                if(bQuickShot)EndQuickSequence(Now);
                const FCandidate Best=SelectBest(Now,Candidates,bDebug?&Ranks:nullptr);
                if(bDebug)RecordChoices(Candidates,Ranks,Battle->Time);
                // A missing relationship outranks a cosmetic reframe. Allow
                // the reverse action once the viewer has read both ends.
                const bool bExplain=Best.bReply || (Best.bNewInformation &&
                    (Best.bVisualBridge || (Best.bShowsPair && Battle->Time-Viewer.LastContext>8.f)));
                const bool bHandoff=bExplain && IsDetail(Current.Kind) && !NeedsReadingTime(Now) &&
                    Age>=(Current.bContactFrame?3.2:2.85) && Now>=Current.ReactionUntil &&
                    (Best.bReply || Best.bVisualBridge || bFinished || bExpired) &&
                    (!Battle->Units.IsValidIndex(Current.Primary) ||
                        !Battle->Units[Current.Primary].Throwing());
                FCandidate Reveal;
                Reveal.bValid=false;
                if(!bAfterFall && (bLost || bDucking || bFinished || bExpired || (bOrdnance && !bSawRelease)) &&
                   !IsMajorInterrupt(Best) && !bQuickReady && !bExplain)
                    Reveal=FindReveal(Controller,*Battle,Now);
                const bool bWide=Best.Kind==EShot::Establishing;
                const bool bSame=SameSubject(Best,Current);
                const bool bCanReset=Now-LastMacro>=MacroMinimumInterval && Now-LocalStarted>=24.;
                const bool bStreetOver=(bExpired || bFinished) &&
                    ((bCanReset && !Best.bFreshAction) ||
                     (Wide.bNewInformation && !Best.bVisualBridge && !Best.bReply)) &&
                    !bExplain && !IsMajorInterrupt(Best);
                const bool bReading=NeedsReadingTime(Now);
                // After two close edits the first unconnected routine angle
                // needs enough space for the previous action to resolve.
                const bool bResetAttention=Now-PreviousCut<5.05 && Now-LastCut<3.6 &&
                    !IsMajorInterrupt(Best) && !Best.bVisualBridge && !Best.bReply;
                // No extra hard cut for a withdrawn launch. Give the shooter a
                // reaction on the existing lens, unless a motivated reveal,
                // loss of visibility or a real rescue has taken precedence.
                const bool bAborted=bOrdnance && Current.Stage==1 && !bSawRelease;
                if(bAborted && !Reveal.bValid && !bLost && !bAfterFall && !IsMajorInterrupt(Best) &&
                    LostCompositionSeconds<.2f && Age<3.1 && Now-LastCut<(Now-PreviousCut<5.05?3.:2.55))
                {
                    if(bDebug)Diagnostics.Decision=TEXT("留镜 · 投射已取消，保留人物反应");
                    UpdatePose(Controller,*Battle,DeltaSeconds);
                    return true;
                }
                const bool bCanRefresh=!bAfterFall && !bOrdnance && !bLost && !bQuickReady &&
                    !bReading && !Reveal.bValid && !bStreetOver && !IsMajorInterrupt(Best) && !bExplain &&
                    (bSame || !Best.bFreshAction || (!bFinished && !bExpired && !Best.bUrgent));
                FCandidate Reframe;
                Reframe.bValid=false;
                if(bCanRefresh)Reframe=FindReframe(Controller,*Battle,Now);
                // A validated continuous reveal keeps the same protagonist
                // on screen. It can rescue a ducking shoulder without a cut.
                if(Reveal.bValid && (!bStreetOver || !Reveal.bSingleSubject))
                {
                    BeginCandidate(Controller,*Battle,Reveal,Now);
                }
                else if(Reframe.bValid)
                {
                    BeginCandidate(Controller,*Battle,Reframe,Now);
                }
                else if(bOrdnance || bLost || bAfterFall)
                {
                    BeginCandidate(Controller,*Battle,Best,Now,false,bExit,false,false);
                }
                else if(!bResetAttention && bStreetOver && !bReading && Current.Kind!=EShot::Establishing)
                {
                    BeginCandidate(Controller,*Battle,Wide,Now);
                }
                else if(!bResetAttention && !bSame && !bWide && (bFinished || bExpired || bHandoff ||
                    ((Current.Kind==EShot::Establishing || IsMajorInterrupt(Best)) && ShouldSwitch(Best,Now))) &&
                    (!bReading || IsMajorInterrupt(Best)))
                {
                    BeginCandidate(Controller,*Battle,Best,Now);
                }
                else if(!bResetAttention && bWide && !bReading && bExpired && (bCanReset || bFinished))
                {
                    BeginCandidate(Controller,*Battle,Wide,Now);
                }
                else if(bDebug)
                {
                    Diagnostics.Decision=bResetAttention?TEXT("留镜 · 连切后恢复注意力"):
                        bReading?TEXT("留镜 · 保护读图时间"):bSame?TEXT("留镜 · 最优候选仍是当前主体"):
                        Now<Current.ReactionUntil?TEXT("留镜 · 等待人物反应"):
                        bWide?TEXT("留镜 · 尚未满足回全景条件"):
                        !bFinished && !bExpired?TEXT("留镜 · 动作未结束，未触发交接"):
                        TEXT("留镜 · 未满足切换条件");
                }
            }
        }
        LastDecision=Now;
    }

    const bool bWasTransitioning=bTransitioning;
    UpdatePose(Controller,*Battle,DeltaSeconds);
    if(bWasTransitioning && !bTransitioning)
    {
        ShotStarted=Now;
        HoldUntil=Now+TransitionDuration+.06;
    }
    return true;
}
