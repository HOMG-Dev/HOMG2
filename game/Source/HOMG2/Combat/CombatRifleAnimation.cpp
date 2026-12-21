#include "Combat/CombatRifleAnimation.h"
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
        const bool Stance=Frame.SpeedAlpha>.85f && Frame.Crouch<.65f && Frame.Recovery<=0.f;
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
        const float Current=Frame.SpeedAlpha*FMath::SmoothStep(0.f,1.f,Frame.StrideBlend);
        if(Frame.PreviousStride && Current<.999f)
            Sample(Frame.PreviousStride,Frame.PreviousTime,(Frame.SpeedAlpha-Current)/(1.f-Current));
        Sample(Frame.Stride,Frame.StrideTime,Current);
        Sample(Frame.Action,Frame.ActionTime,Frame.ActionAlpha);
        Sample(Frame.Recoil,Frame.FireTime,1.f);
        Sample(Frame.Impact,Frame.HitTime,.75f);
        // The simulation owns displacement. Never add animation root translation twice.
        Output.Pose[FCompactPoseBoneIndex(0)].SetTranslation(FVector::ZeroVector);
        ApplyLegPose(Output.Pose,Frame,Feet);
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
