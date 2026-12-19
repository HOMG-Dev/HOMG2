#include "Combat/CombatRifleAnimation.h"
#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AnimSequence.h"
#include "AnimationRuntime.h"

namespace
{
// The starter mannequin has ADS and directional rifle clips but no low cover
// pose. Bend the legs over the sampled foot positions, preserving ankle
// orientation, actual bone lengths and the authored hand/rifle relationship.
void ApplyCoverPose(FCompactPose& Local,float Alpha)
{
    if(Alpha<.001f)return;
    const auto& Bones=Local.GetBoneContainer();
    auto Index=[&Bones](FName Name)
    {
        const int32 Mesh= Bones.GetPoseBoneIndexForBoneName(Name);
        return Mesh<0 ? FCompactPoseBoneIndex(INDEX_NONE) : Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Mesh));
    };
    const auto Hip=Index(TEXT("pelvis")), Spine=Index(TEXT("spine_01"));
    const FCompactPoseBoneIndex Upper[]={Index(TEXT("thigh_l")),Index(TEXT("thigh_r"))};
    const FCompactPoseBoneIndex Lower[]={Index(TEXT("calf_l")),Index(TEXT("calf_r"))};
    const FCompactPoseBoneIndex Ankle[]={Index(TEXT("foot_l")),Index(TEXT("foot_r"))};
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
        const auto Foot=Pose.GetComponentSpaceTransform(Ankle[I]);
        const FVector OldUpper=Shin.GetLocation()-Thigh.GetLocation();
        const FVector OldLower=Foot.GetLocation()-Shin.GetLocation();
        const FVector Base=Thigh.GetLocation()+Offset;
        const FVector Axis=(Foot.GetLocation()-Base).GetSafeNormal();
        const double A=OldUpper.Size(),B=OldLower.Size();
        const double D=FMath::Clamp(FVector::Dist(Foot.GetLocation(),Base),FMath::Abs(A-B)+.01,A+B-.01);
        const double Along=(D*D+A*A-B*B)/(2.*D);
        const double Away=FMath::Sqrt(FMath::Max(0.,A*A-Along*Along));
        const FVector Bend=FMath::Lerp(OldUpper.GetSafeNormal(),FVector(I==0?.27:-.27,1.,0.),double(Alpha));
        const FVector Knee=Base+Along*Axis+Away*FVector::VectorPlaneProject(Bend,Axis).GetSafeNormal();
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

struct FRifleProxy final : public FAnimInstanceProxy
{
    FRiflePose Frame;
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
        Sample(Frame.Stride,Frame.StrideTime,Frame.SpeedAlpha);
        Sample(Frame.Action,Frame.ActionTime,Frame.ActionAlpha);
        Sample(Frame.Recoil,Frame.FireTime,1.f);
        Sample(Frame.Impact,Frame.HitTime,.75f);
        // The simulation owns displacement. Never add animation root translation twice.
        Output.Pose[FCompactPoseBoneIndex(0)].SetTranslation(FVector::ZeroVector);
        ApplyCoverPose(Output.Pose,Frame.Crouch);
        ApplyRescuePose(Output.Pose,Frame);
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
