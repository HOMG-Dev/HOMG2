#include "Combat/CombatRifleAnimation.h"
#include "AI/TacticalState.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AnimSequence.h"
#include "AnimationRuntime.h"

namespace
{
// Anchor the ball of the supporting foot in world space, leaving the heel
// free to roll. Only a small correction is allowed. Turns, teleports and
// changes of stance release the anchor rather than stretching a leg.
struct FFootPlant
{
    FVector Anchor=FVector::ZeroVector;
    FVector LiftOff=FVector::ZeroVector;
    FVector LastRoot=FVector::ZeroVector;
    float StepTime=0;
    bool bLocked=false;

    FVector Adjustment(const FRiflePose& Frame,FVector Toe,FVector Ankle)
    {
        const FVector Pos=Frame.MeshToWorld.TransformPosition(Toe);
        const bool Stance=Frame.SpeedAlpha>.85f && Frame.Crouch<.65f && Frame.Prone<.05f && Frame.Recovery<=0.f;
        const FVector Root=Frame.MeshToWorld.GetLocation();
        const bool Teleport=FVector::DistSquared(Root,LastRoot)>72.*72.;
        LastRoot=Root;
        if(!Stance || Teleport || (Toe.Z>5. && StepTime<=0.f))
        {
            bLocked=false;
            StepTime=0;
        }
        // On a hard reversal the two clips may put the same foot on opposite
        // sides of the body. Pick it up and step through the transition.
        if(bLocked && FVector::DistSquared2D(Pos,Anchor)>19.*19.)
        {
            bLocked=false;
            StepTime=.12f;
            LiftOff=Anchor;
        }
        FVector Offset=FVector::ZeroVector;
        StepTime=FMath::Max(0.f,StepTime-Frame.DeltaSeconds);
        if(StepTime>0.f)
        {
            const float T=1.f-StepTime/.12f;
            const auto Trail=Frame.MeshToWorld.InverseTransformVector(LiftOff-Pos);
            const double Arc=10.*FMath::Sin(PI*T);
            const double Weight=1.-FMath::SmoothStep(.01f,.93f,T);
            Offset=Trail.GetClampedToMaxSize(48.)*Weight;
            Offset.Z=FMath::Max(0.,Arc-Toe.Z);
            // Touchdown may lie between rendered frames. Bind it immediately
            // so we never advance the planted foot on the next sample.
            if(T>.8f && Arc<2.f)StepTime=0.f;
        }
        if(StepTime<=0.f)
        {
            if(!bLocked && Stance && Toe.Z<2.f)
            {
                bLocked=true;
                Anchor=Pos;
            }
            if(bLocked)
            {
                const double Pin=1.-FMath::SmoothStep(2.,5.,Toe.Z);
                Offset=Frame.MeshToWorld.InverseTransformVector(Anchor-Pos)*Pin;
                Offset.Z=0.;
            }
        }
        // Blending bent legs across directions can place a toe below ground.
        Offset.Z=FMath::Max3(Offset.Z,-.55-Toe.Z,6.3-Ankle.Z);
        return Offset;
    }
};

void ApplyLegPose(FCompactPose& Local,const FRiflePose& Frame,FFootPlant (&Feet)[2])
{
    const float Alpha=Frame.Crouch;
    if(Alpha<.001f && Frame.SpeedAlpha<.001f)
    {
        Feet[0]=Feet[1]=FFootPlant{};
        return;
    }
    const auto& Bones=Local.GetBoneContainer();
    auto Index=[&Bones](FName Name)
    {
        const int32 Mesh=Bones.GetPoseBoneIndexForBoneName(Name);
        return Mesh<0 ? FCompactPoseBoneIndex(INDEX_NONE) : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Mesh));
    };
    const auto Hip=Index(TEXT("pelvis")), Spine=Index(TEXT("spine_01"));
    const FCompactPoseBoneIndex Upper[]={Index(TEXT("thigh_l")),Index(TEXT("thigh_r"))};
    const FCompactPoseBoneIndex Lower[]={Index(TEXT("calf_l")),Index(TEXT("calf_r"))};
    const FCompactPoseBoneIndex Ankle[]={Index(TEXT("foot_l")),Index(TEXT("foot_r"))};
    const FCompactPoseBoneIndex Ball[]={Index(TEXT("ball_l")),Index(TEXT("ball_r"))};
    for(auto I:{Hip,Spine,Upper[0],Upper[1],Lower[0],Lower[1],Ankle[0],Ankle[1]})
        if(I.GetInt()==INDEX_NONE)return;
    FCSPose<FCompactPose> Pose;
    Pose.InitPose(Local);
    auto Pelvis=Pose.GetComponentSpaceTransform(Hip);
    auto Chest=Pose.GetComponentSpaceTransform(Spine);
    const FVector Offset=FVector(0.,-21.,-55.)*Alpha;
    for(int I=0;I<2;++I)
    {
        auto Thigh=Pose.GetComponentSpaceTransform(Upper[I]);
        auto Shin=Pose.GetComponentSpaceTransform(Lower[I]);
        auto Foot=Pose.GetComponentSpaceTransform(Ankle[I]);
        const FVector OldUpper=Shin.GetLocation()-Thigh.GetLocation();
        const FVector OldLower=Foot.GetLocation()-Shin.GetLocation();
        FVector Fix=FVector::ZeroVector;
        if(Ball[I].GetInt()!=INDEX_NONE)
        {
            const FVector Toe=Foot.TransformPosition(Local[Ball[I]].GetLocation());
            Fix=Feet[I].Adjustment(Frame,Toe,Foot.GetLocation());
        }
        if(Fix.IsNearlyZero() && Alpha<.001f)continue;
        const FVector Base=Thigh.GetLocation()+Offset;
        const FVector Reach=Foot.GetLocation()+Fix-Base;
        const FVector Axis=Reach.GetSafeNormal();
        const double A=OldUpper.Size(),B=OldLower.Size();
        const double D=FMath::Clamp(Reach.Length(),FMath::Abs(A-B)+.01,A+B-.01);
        const double Along=(D*D+A*A-B*B)/(2.*D);
        const double Away=FMath::Sqrt(FMath::Max(0.,A*A-Along*Along));
        // Preserve the authored knee plane even when the leg is almost straight.
        const FVector OldAxis=(OldUpper+OldLower).GetSafeNormal();
        const FVector OldPole=FVector::VectorPlaneProject(OldUpper,OldAxis).GetSafeNormal();
        const FVector Bend=FMath::Lerp(OldPole,FVector(I==0?.27:-.27,1.,0.),double(Alpha));
        const FVector Pole=FVector::VectorPlaneProject(Bend,Axis).GetSafeNormal();
        if(Pole.IsNearlyZero())continue;
        const FVector Knee=Base+Along*Axis+Away*Pole;
        Foot.SetLocation(Base+Axis*D);
        Thigh.SetRotation(FQuat::FindBetweenVectors(OldUpper,Knee-Base)*Thigh.GetRotation());
        Shin.SetRotation(FQuat::FindBetweenVectors(OldLower,Foot.GetLocation()-Knee)*Shin.GetRotation());
        Thigh.SetTranslation(Base);
        Shin.SetTranslation(Knee);
        Pose.SetComponentSpaceTransform(Upper[I],Thigh);
        Pose.SetComponentSpaceTransform(Lower[I],Shin);
        Pose.SetComponentSpaceTransform(Ankle[I],Foot);
    }
    Pelvis.AddToTranslation(Offset);
    Chest.AddToTranslation(Offset);
    Chest.SetRotation(FQuat(FVector(1.,0.,0.),FMath::DegreesToRadians(-15.*Alpha))*Chest.GetRotation());
    Pose.SetComponentSpaceTransform(Hip,Pelvis);
    Pose.SetComponentSpaceTransform(Spine,Chest);
    FCSPose<FCompactPose>::ConvertComponentPosesToLocalPoses(MoveTemp(Pose),Local);
}

// The grip is sampled on the game thread. Solve in component space using the
// current upper/lower arm lengths, so the elbows stay bent on a moving patient.
void ApplyRescuePose(FCompactPose& Local,const FRiflePose& Frame)
{
    if(Frame.Reach<.001f)return;
    const auto& Bones=Local.GetBoneContainer();
    auto Index=[&Bones](FName Name)
    {
        const int32 Mesh=Bones.GetPoseBoneIndexForBoneName(Name);
        return Mesh<0?FCompactPoseBoneIndex(INDEX_NONE):Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Mesh));
    };
    const auto Spine=Index(TEXT("spine_01"));
    if(Spine.GetInt()<0)return;
    FCSPose<FCompactPose> Pose;
    Pose.InitPose(Local);
    auto Back=Pose.GetComponentSpaceTransform(Spine);
    const double Lean=FMath::Clamp(56.-Frame.HelpTarget.Z*.45,17.,48.)*Frame.Reach;
    Back.SetRotation(FQuat(FVector::ForwardVector,FMath::DegreesToRadians(-Lean))*Back.GetRotation());
    Pose.SetComponentSpaceTransform(Spine,Back);
    for(int Arm=0;Arm<2;++Arm)
    {
        const auto Shoulder=Index(Arm?TEXT("upperarm_r"):TEXT("upperarm_l"));
        const auto Elbow=Index(Arm?TEXT("lowerarm_r"):TEXT("lowerarm_l"));
        const auto Wrist=Index(Arm?TEXT("hand_r"):TEXT("hand_l"));
        if(Shoulder.GetInt()<0 || Elbow.GetInt()<0 || Wrist.GetInt()<0)continue;
        auto Upper=Pose.GetComponentSpaceTransform(Shoulder);
        auto Lower=Pose.GetComponentSpaceTransform(Elbow);
        auto Hand=Pose.GetComponentSpaceTransform(Wrist);
        const FVector Origin=Upper.GetLocation();
        const FVector U=Lower.GetLocation()-Origin, V=Hand.GetLocation()-Lower.GetLocation();
        const double Side=Arm?-1.:1.;
        const FVector Grip=Frame.HelpTarget+FVector(Side*(14.-Frame.Treatment*8.),-6.,5.+Frame.Treatment*6.);
        const FVector Delta=FMath::Lerp(Hand.GetLocation(),Grip,double(Frame.Reach))-Origin;
        const FVector Aim=Delta.GetSafeNormal();
        if(Aim.IsNearlyZero())continue;
        const double A=U.Length(), B=V.Length();
        const double D=FMath::Clamp(Delta.Length(),FMath::Abs(A-B)+.5,A+B-.5);
        const double Along=(A*A-B*B+D*D)/(2.*D);
        const FVector Pole=FVector::VectorPlaneProject(FVector(Side,-.55,-.85),Aim).GetSafeNormal();
        const FVector NewU=Aim*Along+Pole*FMath::Sqrt(FMath::Max(0.,A*A-Along*Along));
        const FVector NewV=Aim*D-NewU;
        const FQuat ForearmTurn=FQuat::FindBetweenVectors(V,NewV);
        Upper.SetRotation(FQuat::FindBetweenVectors(U,NewU)*Upper.GetRotation());
        Lower.SetLocation(Origin+NewU);
        Lower.SetRotation(ForearmTurn*Lower.GetRotation());
        Hand.SetLocation(Origin+NewU+NewV);
        Hand.SetRotation(ForearmTurn*Hand.GetRotation());
        Pose.SetComponentSpaceTransform(Shoulder,Upper);
        Pose.SetComponentSpaceTransform(Elbow,Lower);
        Pose.SetComponentSpaceTransform(Wrist,Hand);
    }
    FCSPose<FCompactPose>::ConvertComponentPosesToLocalPoses(MoveTemp(Pose),Local);
}

// Self treatment is a separate action from dragging or treating a casualty.
// The roll follows the right palm. Its target is derived from the posed left
// forearm so either body size and the transition into a crouch remain coherent.
void ApplyDressingPose(FCompactPose& Local,float T)
{
    const double Weight=FMath::SmoothStep(.02f,.23f,T)*(1.f-FMath::SmoothStep(.78f,.99f,T));
    if(Weight<.001)return;
    const auto& Bones=Local.GetBoneContainer();
    auto Index=[&Bones](FName Name)
    {
        const int32 Mesh=Bones.GetPoseBoneIndexForBoneName(Name);
        return Mesh<0?FCompactPoseBoneIndex(INDEX_NONE):Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Mesh));
    };
    const auto Spine=Index(TEXT("spine_02")),Neck=Index(TEXT("neck_01"));
    const auto L=Index(TEXT("upperarm_l")),LE=Index(TEXT("lowerarm_l")),LH=Index(TEXT("hand_l"));
    const auto R=Index(TEXT("upperarm_r")),RE=Index(TEXT("lowerarm_r")),RH=Index(TEXT("hand_r"));
    for(auto I:{Spine,Neck,L,LE,LH,R,RE,RH})if(I.GetInt()==INDEX_NONE)return;
    FCSPose<FCompactPose> Pose;
    Pose.InitPose(Local);
    auto Turn=[&](FCompactPoseBoneIndex Bone,double Yaw,double Pitch)
    {
        auto X=Pose.GetComponentSpaceTransform(Bone);
        const FQuat Twist(FVector::UpVector,FMath::DegreesToRadians(Yaw*Weight));
        const FQuat Bend(FVector::ForwardVector,FMath::DegreesToRadians(Pitch*Weight));
        X.SetRotation(Bend*Twist*X.GetRotation());
        Pose.SetComponentSpaceTransform(Bone,X);
    };
    const double Wrap=FMath::SmoothStep(.23f,.735f,T);
    const double Stroke=4.*PI*Wrap;
    const double Press=FMath::SmoothStep(.68f,.77f,T)*(1.f-FMath::SmoothStep(.77f,.86f,T));
    Turn(Spine,-32.,-10.-2.5*Press);
    Turn(Neck,27.,-17.-2.*FMath::Sin(Stroke));
    auto Reach=[&](FCompactPoseBoneIndex Shoulder,FCompactPoseBoneIndex Elbow,FCompactPoseBoneIndex Hand,
                   FVector Target,FVector Bend,FQuat Orientation)
    {
        auto A=Pose.GetComponentSpaceTransform(Shoulder);
        auto B=Pose.GetComponentSpaceTransform(Elbow);
        auto C=Pose.GetComponentSpaceTransform(Hand);
        const FVector Root=A.GetLocation(),U=B.GetLocation()-Root,V=C.GetLocation()-B.GetLocation();
        const FVector Delta=FMath::Lerp(C.GetLocation(),Target,Weight)-Root;
        const FVector Aim=Delta.GetSafeNormal();
        if(Aim.IsNearlyZero())return;
        const double D=FMath::Clamp(Delta.Length(),FMath::Abs(U.Length()-V.Length())+.5,U.Length()+V.Length()-.5);
        const double Along=(U.SizeSquared()-V.SizeSquared()+D*D)/(2.*D);
        const FVector Pole=FVector::VectorPlaneProject(FMath::Lerp(U.GetSafeNormal(),Bend,Weight),Aim).GetSafeNormal();
        const FVector NewU=Along*Aim+Pole*FMath::Sqrt(FMath::Max(0.,U.SizeSquared()-Along*Along));
        A.SetRotation(FQuat::FindBetweenVectors(U,NewU)*A.GetRotation());
        B.SetLocation(Root+NewU);
        B.SetRotation(FQuat::FindBetweenVectors(V,Aim*D-NewU)*B.GetRotation());
        C.SetLocation(Root+Aim*D);
        C.SetRotation(FQuat::Slerp(C.GetRotation(),Orientation,Weight));
        Pose.SetComponentSpaceTransform(Shoulder,A);
        Pose.SetComponentSpaceTransform(Elbow,B);
        Pose.SetComponentSpaceTransform(Hand,C);
    };
    const double Level=Pose.GetComponentSpaceTransform(Spine).GetLocation().Z;
    const FVector Wrist(-6.,17.+1.5*FMath::Cos(Stroke),Level+22.+2.*FMath::Sin(Stroke)-2.*Press);
    const auto Support=FRotationMatrix::MakeFromXY(FVector(-1.,.28,.08),FVector(0.,-.3,.94)).ToQuat();
    Reach(L,LE,LH,Wrist,FVector(1.,.46,-1.2),Support);
    const FVector Elbow=Pose.GetComponentSpaceTransform(LE).GetLocation();
    const FVector Axis=(Pose.GetComponentSpaceTransform(LH).GetLocation()-Elbow).GetSafeNormal();
    const FVector Up=FVector::VectorPlaneProject(FVector::UpVector,Axis).GetSafeNormal();
    const FVector Outside=FVector::CrossProduct(Axis,Up);
    const double Angle=.64+.99*FMath::Sin(Stroke)-.65*Press;
    const FVector Normal=Up*FMath::Cos(Angle)+Outside*FMath::Sin(Angle);
    const FVector Contact=Elbow+Axis*(10.+9.*Wrap)+Normal*(8.3-1.8*Press);
    const auto Palm=FRotationMatrix::MakeFromXY(Axis,-Normal).ToQuat();
    Reach(R,RE,RH,Contact-Palm.RotateVector(FVector(-8.,3.,1.)),FVector(-1.,.35,-1.05),Palm);
    FCSPose<FCompactPose>::ConvertComponentPosesToLocalPoses(MoveTemp(Pose),Local);
}

// Rotate from the sampled shoulder and elbow pivots. The item follows
// HandGrip_R up to the same release frame used by the simulation.
void ApplyThrowPose(FCompactPose& Local,const FRiflePose& Frame)
{
    if(Frame.Toss<=0 && Frame.LaunchPitch<=0)return;
    FCSPose<FCompactPose> Pose;
    Pose.InitPose(Local);
    const auto& Bones=Local.GetBoneContainer();
    auto Turn=[&](FName Name,FVector Axis,double Degrees)
    {
        const int32 Mesh=Bones.GetPoseBoneIndexForBoneName(Name);
        if(Mesh<0)return;
        const auto I=Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Mesh));
        if(I.GetInt()==INDEX_NONE)return;
        auto Bone=Pose.GetComponentSpaceTransform(I);
        Bone.SetRotation(FQuat(Axis,FMath::DegreesToRadians(Degrees))*Bone.GetRotation());
        Pose.SetComponentSpaceTransform(I,Bone);
    };
    if(Frame.Toss>0)
    {
        const float T=Frame.Toss;
        const float Wind=FMath::SmoothStep(.0f,.4f,T);
        const float Sweep=FMath::SmoothStep(.40f,.74f,T);
        const float Return=1.f-FMath::SmoothStep(.74f,1.f,T);
        const float Alpha=Wind*Return;
        Turn(TEXT("spine_02"),FVector::UpVector,Alpha*(24.-38.*Sweep));
        Turn(TEXT("upperarm_l"),FVector::ForwardVector,-42.*Alpha);
        Turn(TEXT("upperarm_r"),FVector::ForwardVector,Alpha*(117.-138.*Sweep));
        Turn(TEXT("lowerarm_r"),FVector::ForwardVector,Alpha*(-32.+20.*Sweep));
    }
    else
    {
        Turn(TEXT("spine_03"),FVector::ForwardVector,Frame.LaunchPitch*2.);
        Turn(TEXT("upperarm_r"),FVector::ForwardVector,Frame.LaunchPitch*5.);
        Turn(TEXT("upperarm_l"),FVector::ForwardVector,Frame.LaunchPitch*4.);
    }
    FCSPose<FCompactPose>::ConvertComponentPosesToLocalPoses(MoveTemp(Pose),Local);
}

// Layered on the in-place rifle animation. Manny's component +Y is forward,
// -X is the soldier's right. Bone lengths always come from the sampled pose.
void ApplyCombatPose(FCompactPose& Local,const FRiflePose& Frame)
{
    const double Flat=FMath::SmoothStep(0.,1.,double(Frame.Prone));
    const double Raise=FMath::SmoothStep(0.,1.,double(Frame.Lift));
    const bool Corner=FMath::Abs(Frame.Side)>.5;
    const double Twist=Corner?Frame.Side*Raise:0.;
    const double Duck=Frame.Fold*(1.-Flat);
    const double Side=Frame.Lean*(1.-Flat);
    const double Startle=Frame.Flinch*(1.-Flat);
    if(Flat+Raise+Duck+FMath::Abs(Side)+Startle+Frame.Brace+FMath::Abs(Frame.Pitch)<.001)return;
    if(Frame.Reach>.01f || Frame.Toss>.0f || Frame.Dressing>0 || Frame.LaunchPitch>0)return;
    const auto& Bones=Local.GetBoneContainer();
    auto Index=[&](FName Name)
    {
        const int32 Mesh=Bones.GetPoseBoneIndexForBoneName(Name);
        return Mesh<0?FCompactPoseBoneIndex(INDEX_NONE):Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Mesh));
    };
    const auto Hip=Index(TEXT("pelvis")),Chest=Index(TEXT("spine_01")),Mid=Index(TEXT("spine_03"));
    const auto Neck=Index(TEXT("neck_01")),Head=Index(TEXT("head"));
    const FCompactPoseBoneIndex Limbs[][3]={
        {Index(TEXT("upperarm_l")),Index(TEXT("lowerarm_l")),Index(TEXT("hand_l"))},
        {Index(TEXT("upperarm_r")),Index(TEXT("lowerarm_r")),Index(TEXT("hand_r"))},
        {Index(TEXT("thigh_l")),Index(TEXT("calf_l")),Index(TEXT("foot_l"))},
        {Index(TEXT("thigh_r")),Index(TEXT("calf_r")),Index(TEXT("foot_r"))}};
    for(auto I:{Hip,Chest,Mid,Neck,Head})if(I.GetInt()<0)return;
    for(const auto& Limb:Limbs)for(auto I:Limb)if(I.GetInt()<0)return;
    FCSPose<FCompactPose> Original,Pose;
    Original.InitPose(Local);
    Pose.InitPose(Local);
    auto Rot=[](FVector Axis,double Angle){return FQuat(Axis,FMath::DegreesToRadians(Angle));};
    const auto X=FVector::ForwardVector,Y=FVector::RightVector,Z=FVector::UpVector;
    auto Turn=[&](FCompactPoseBoneIndex Bone,FQuat Q)
    {
        auto Part=Pose.GetComponentSpaceTransform(Bone);
        Part.SetRotation((Q*Part.GetRotation()).GetNormalized());
        Pose.SetComponentSpaceTransform(Bone,Part);
    };
    const double Cycle=2.*PI*Frame.CrawlCycle;
    const double Crawl=Flat*Frame.Crawl;
    const double Pull=FMath::Sin(Cycle)*Crawl;
    const FVector Travel=Frame.CrawlDirection.GetSafeNormal2D();
    const double Strafe=Travel.X*Crawl;
    const double Halfway=4.*Flat*(1.-Flat);
    const FQuat Terrain=FQuat(X,Frame.Slope*Flat)*FQuat(Y,Frame.Roll*Flat);
    const double Pitch=Frame.Pitch;
    if(Flat>.0001)
    {
        auto Pelvis=Pose.GetComponentSpaceTransform(Hip);
        const FVector OnGround=Terrain.RotateVector(FVector(3.*Pull-4.*Strafe,-24.+3.*FMath::Abs(Pull),
            17.5+1.8*FMath::Abs(Pull)));
        FVector Base=FMath::Lerp(Pelvis.GetLocation(),OnGround,Flat);
        Base.Y-=Halfway*(Frame.bDiving?3.:16.); Base.Z-=Halfway*6.;
        Pelvis.SetTranslation(Base);
        Pelvis.SetRotation((Terrain*Rot(Z,6.*Pull-9.*Strafe)*Rot(X,-84.*Flat)*Pelvis.GetRotation()).GetNormalized());
        Pose.SetComponentSpaceTransform(Hip,Pelvis);
    }
    // Turn the far shoulder forward without following the rifle around
    // the corner with the head. No hip translation or exposed lean.
    // The rifle idle already favours the right shoulder. Counterbalance
    // that bias as the support arm crosses in front of the chest.
    const double Counter=FMath::Max(0.,Twist);
    Turn(Chest,Rot(Z,13.*Twist)*Rot(Y,-Side*13.-4.*Twist+9.*Counter)*Rot(X,5.*Flat-20.*Duck-8.*Startle-6.*Raise-22.*Halfway));
    Turn(Mid,Rot(Z,3.*Side+2.*Startle+7.*Strafe+20.*Twist)*Rot(Y,-Side*9.-Pull*4.-3.*Twist)*
        Rot(X,8.*Flat-6.*Duck+Pitch*.62*(1.-Raise)-Frame.Brace*3.));
    Turn(Neck,Rot(Z,-19.*Twist)*Rot(Y,Side*8.+14.*Twist-6.*Counter)*Rot(X,Flat*32.+11.*Duck+7.*Halfway-6.*Raise));
    Turn(Head,Rot(Z,-10.*Twist)*Rot(X,Flat*19.+7.*Duck-8.*Startle+3.*Raise));
    // Overhead reach starts at the collarbones. Lift the shoulders so
    // settling the support palm on the handguard does not pull the barrel
    // back below the top of the wall.
    if(!Corner && Raise>.001)
    {
        const auto Left=Index(TEXT("clavicle_l")),Right=Index(TEXT("clavicle_r"));
        if(Left.GetInt()>=0 && Right.GetInt()>=0)
        {
            Turn(Left,Rot(Y,-30.*Raise));
            Turn(Right,Rot(Y,22.*Raise));
        }
    }
    auto Solve=[&](int Limb,FVector Target,FVector Pole,FQuat Orientation,double Alpha)
    {
        const auto& Id=Limbs[Limb];
        auto Upper=Pose.GetComponentSpaceTransform(Id[0]);
        auto Lower=Pose.GetComponentSpaceTransform(Id[1]);
        auto End=Pose.GetComponentSpaceTransform(Id[2]);
        const FVector A=Upper.GetLocation(),B=Lower.GetLocation(),C=End.GetLocation();
        const FVector U=B-A,V=C-B;
        const double L=U.Size(),R=V.Size();
        if(L<1. || R<1.)return;
        const FVector Reach=FMath::Lerp(C,Target,Alpha)-A;
        const FVector Axis=Reach.GetSafeNormal();
        if(Axis.IsNearlyZero())return;
        const double D=FMath::Clamp(Reach.Size(),FMath::Abs(L-R)+.3,L+R-.35);
        const double T=(L*L-R*R+D*D)/(2.*D);
        const auto OldPole=FVector::VectorPlaneProject(U,(C-A).GetSafeNormal()).GetSafeNormal();
        FVector Bend=FVector::VectorPlaneProject(FMath::Lerp(OldPole,Pole,Alpha),Axis).GetSafeNormal();
        if(Bend.IsNearlyZero())Bend=FVector::CrossProduct(Axis,Y).GetSafeNormal();
        if(Bend.IsNearlyZero())return;
        const FVector Joint=A+T*Axis+FMath::Sqrt(FMath::Max(0.,L*L-T*T))*Bend;
        const FVector Tip=A+D*Axis;
        Upper.SetRotation((FQuat::FindBetweenVectors(U,Joint-A)*Upper.GetRotation()).GetNormalized());
        Lower.SetTranslation(Joint);
        Lower.SetRotation((FQuat::FindBetweenVectors(V,Tip-Joint)*Lower.GetRotation()).GetNormalized());
        End.SetLocation(Tip);
        End.SetRotation(FQuat::Slerp(End.GetRotation(),Orientation,Alpha).GetNormalized());
        Pose.SetComponentSpaceTransform(Id[0],Upper);
        Pose.SetComponentSpaceTransform(Id[1],Lower);
        Pose.SetComponentSpaceTransform(Id[2],End);
    };
    const auto OldGrip=Original.GetComponentSpaceTransform(Limbs[1][2]).GetTranslation();
    const double AimWeight=FMath::Max3(Flat,Raise,FMath::Max(Duck,FMath::Abs(Side)));
    const double Arm=FMath::Max(AimWeight,FMath::Max(Halfway,Frame.Brace*.64));
    if(Arm>.001)
    {
        // A free, unshouldered rifle tips and kicks at the wrists. Lift
        // the butt clear of the helmet before swinging to the side.
        const double Kick=Raise*FMath::Max(0.,1.-FMath::Abs(Frame.FireTime-.033)/.073);
        const double Arc=4.*Raise*(1.-Raise);
        const double Lateral=-Frame.Side;
        const FQuat Bore=Rot(X,Pitch+2.*Duck+2.4*Kick)*Rot(Y,5.*Side-Twist*(46.+4.*Kick));
        const FVector Shoulder=Pose.GetComponentSpaceTransform(Limbs[1][0]).GetLocation();
        FVector GripUp=Corner?
            FVector(Lateral*(FCombatBody::SideReach-5.)+2.5,8.,FCombatBody::SideHeight-5.4+2.6*Frame.Side):
            FVector(3.,8.,FCombatBody::OverHeight-3.);
        GripUp.Y+=19.*Arc-2.8*Kick;
        GripUp.Z+=Corner?Arc*9.:0.;
        const FTransform Rifle=Frame.RifleInHand*Original.GetComponentSpaceTransform(Limbs[1][2]);
        auto WristOffset=[&](int I)
        {
            FVector Offset=Original.GetComponentSpaceTransform(Limbs[I][2]).GetLocation()-OldGrip;
            // The idle support palm is authored for a shouldered weapon.
            // Place it under the actual handguard in rifle space, drawing
            // it back toward the magazine for the cross-body reach.
            if(I==0 && Raise>.001)
            {
                const double Along=Corner?(Frame.Side>0?12.:19.):14.5;
                const FVector Support=Rifle.TransformPosition(FVector(5.,Along,7.8));
                Offset=FMath::Lerp(Offset,Support-OldGrip,Raise);
            }
            return Bore.RotateVector(Offset);
        };
        const FVector GripProne=Terrain.RotateVector(FVector(-11.+3.*Pull,51.+3.*Pull,28.+2.*FMath::Abs(Pull)));
        FVector Grip=Shoulder+FVector(7.,22.,-7.);
        Grip=FMath::Lerp(Grip,GripUp,Raise);
        Grip=FMath::Lerp(Grip,GripProne,Flat);
        Grip.Y+=Halfway*10.;
        Grip.Z-=Halfway*6.;
        // Project one common rigid grip into the intersection of both arm
        // reaches. Independent clamping pulls the support hand off the stock.
        for(int Pass=0;Pass<3;++Pass)for(int I=0;I<2;++I)
        {
            if(!I && Crawl>.4)continue;
            const FVector Base=Pose.GetComponentSpaceTransform(Limbs[I][0]).GetLocation();
            const double Reach=Local[Limbs[I][1]].GetLocation().Size()+Local[Limbs[I][2]].GetLocation().Size()-1.;
            const FVector Delta=Grip+WristOffset(I)-Base;
            Grip+=Delta.GetClampedToMaxSize(Reach)-Delta;
        }
        for(int I=0;I<2;++I)
        {
            const auto Wrist=Original.GetComponentSpaceTransform(Limbs[I][2]);
            const double Sign=I?-1.:1.;
            FVector Goal=Grip+WristOffset(I);
            if(I==0 && Crawl>0.)
            {
                // Plant the palm for the pull and lift it only on recovery.
                const FVector Plant=FVector(23.,64.,8.+7.*FMath::Max(0.,FMath::Cos(Cycle)))+
                    Travel*(15.*FMath::Sin(Cycle));
                Goal=FMath::Lerp(Goal,Terrain.RotateVector(Plant),Crawl);
            }
            FVector Pole(Sign*(.62+Flat*.55),-.5+.4*Flat,-.96);
            if(Raise>.001)
            {
                const FVector Extend=Corner?FVector(Sign*.6,.42,-1.35):FVector(Sign*1.16,.56,-.5);
                Pole=FMath::Lerp(Pole,Extend,Raise);
            }
            Solve(I,Goal,Pole,Bore*Wrist.GetRotation(),Arm);
        }
    }
    if(Flat>.001)
    {
        for(int I=0;I<2;++I)
        {
            const int Limb=I+2;
            const double Sign=I?-1.:1.;
            const double Step=FMath::Max(0.,Sign*Pull);
            const auto Foot=Original.GetComponentSpaceTransform(Limbs[Limb][2]);
            const double Swing=-Sign*Pull;
            const FVector Rest=Terrain.RotateVector(FVector(Sign*(20.+Step*11.),-109.+Step*14.+Crawl*6.,
                (I?8.:16.)+Step*4.)+Travel*(Swing*14.));
            const FVector Goal=FMath::Lerp(Foot.GetLocation(),Rest,Flat)+FVector(0.,-25.*Halfway,Halfway*3.);
            const FQuat Shoe=Terrain*Rot(Z,Sign*24.)*Rot(X,-77.)*Foot.GetRotation();
            // Pin toes during descent, then open the knees and alternate the
            // supporting leg with the opposite elbow during a crawl.
            const FVector Pole=FMath::Lerp(FVector(Sign*.35,1.,0.),FVector(Sign*(.95+Step),.05,-.31),Flat);
            Solve(Limb,Goal,Pole,FQuat::Slerp(Foot.GetRotation(),Shoe,Flat),1.);
        }
    }
    FCSPose<FCompactPose>::ConvertComponentPosesToLocalPoses(MoveTemp(Pose),Local);
}

struct FRifleProxy final : public FAnimInstanceProxy
{
    FRiflePose Frame;
    FFootPlant Feet[2];
    explicit FRifleProxy(UAnimInstance* Owner) : FAnimInstanceProxy(Owner) {}
    virtual void PreUpdate(UAnimInstance* Instance,float Dt) override
    {
        FAnimInstanceProxy::PreUpdate(Instance,Dt);
        Frame = CastChecked<UCombatRifleAnimation>(Instance)->Frame;
    }
    virtual bool Evaluate(FPoseContext& Output) override
    {
        Output.ResetToRefPose();
        if (!Frame.Idle) return true;
        FAnimationPoseData Result(Output);
        auto Sample = [&Result,&Output](UAnimSequence* Sequence, float Time, float Weight)
        {
            if (!Sequence || Weight<.001f) return;
            FAnimExtractContext Ctx(static_cast<double>(FMath::Clamp(Time,0.f,Sequence->GetPlayLength())));
            if (Weight > .999f && !Sequence->IsValidAdditive())
            {
                Sequence->GetAnimationPose(Result,Ctx);
                return;
            }
            FPoseContext Layer(Output);
            Layer.ResetToRefPose();
            FAnimationPoseData Source(Layer);
            Sequence->GetAnimationPose(Source,Ctx);
            if (Sequence->IsValidAdditive())
                FAnimationRuntime::AccumulateAdditivePose(Result,Source,Weight,Sequence->AdditiveAnimType);
            else
                FAnimationRuntime::BlendTwoPosesTogetherInPlace(Result,Source,1.f-Weight);
        };
        Sample(Frame.Idle, Frame.IdleTime,1.f);
        const float StrideAlpha=Frame.SpeedAlpha*(1.f-Frame.Prone);
        const float Current=StrideAlpha*FMath::SmoothStep(0.f,1.f,Frame.StrideBlend);
        if(Frame.PreviousStride && Current<.999f)
            Sample(Frame.PreviousStride,Frame.PreviousTime,(StrideAlpha-Current)/(1.f-Current));
        Sample(Frame.Stride,Frame.StrideTime,Current);
        Sample(Frame.Action,Frame.ActionTime,Frame.ActionAlpha);
        Sample(Frame.Recoil,Frame.FireTime,1.f);
        Sample(Frame.Impact,Frame.HitTime,.75f);
        // The simulation owns displacement. Never add animation root translation twice.
        Output.Pose[FCompactPoseBoneIndex(0)].SetTranslation(FVector::ZeroVector);
        ApplyLegPose(Output.Pose,Frame,Feet);
        ApplyCombatPose(Output.Pose,Frame);
        ApplyRescuePose(Output.Pose,Frame);
        ApplyDressingPose(Output.Pose,Frame.Dressing);
        ApplyThrowPose(Output.Pose,Frame);
        if(Frame.Recovery>0.f && !Frame.FallenPose.IsEmpty())
        {
            for(const FCompactPoseBoneIndex I:Output.Pose.ForEachBoneIndex())
            {
                const int32 J=Output.Pose.GetBoneContainer().MakeMeshPoseIndex(I).GetInt();
                if(Frame.FallenPose.IsValidIndex(J))Output.Pose[I].BlendWith(Frame.FallenPose[J],Frame.Recovery);
            }
        }
        Output.Pose.NormalizeRotations();
        return true;
    }
};
}
FAnimInstanceProxy* UCombatRifleAnimation::CreateAnimInstanceProxy() { return new FRifleProxy(this); }
void UCombatRifleAnimation::DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy) { delete static_cast<FRifleProxy*>(Proxy); }
