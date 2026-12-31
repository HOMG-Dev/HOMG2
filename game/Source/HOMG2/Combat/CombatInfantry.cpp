#include "Combat/CombatInfantry.h"
#include "Combat/CombatRifleAnimation.h"
#include "Combat/CombatAcoustics.h"

#include "Animation/AnimSequence.h"
#include "Components/PointLightComponent.h"
#include "Components/AudioComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PhysicsEngine/PhysicsHandleComponent.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundAttenuation.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
enum EClip {RifleIdle,FireClip,ReloadClip,BodyHit,EquipClip,FirstGait};
struct FGait
{
    const TCHAR* Clip;
    float GroundSpeed;  // cm per second of clip time, measured at the planted ball of the foot
    int32 Cycles;
    float RightPlant;  // fraction of a single gait cycle
};

// Clockwise sectors in actor space, starting forward. The template clips
// contain different numbers of steps and don't all start on the same foot.
constexpr FGait Gaits[]={
    {TEXT("Rifle/Jog/MF_Rifle_Jog_Fwd"),606,3,0.f},
    {TEXT("Rifle/Jog/MF_Rifle_Jog_Fwd_Right"),606,3,0.f},
    {TEXT("Rifle/Jog/MF_Rifle_Jog_Right"),584,2,.43f},
    {TEXT("Rifle/Jog/MF_Rifle_Jog_Bwd_Right"),565,4,0.f},
    {TEXT("Rifle/Jog/MF_Rifle_Jog_Bwd"),568,4,0.f},
    {TEXT("Rifle/Jog/MF_Rifle_Jog_Bwd_Left"),565,4,0.f},
    {TEXT("Rifle/Jog/MF_Rifle_Jog_Left"),574,1,.07f},
    {TEXT("Rifle/Jog/MF_Rifle_Jog_Fwd_Left"),606,3,0.f},
    {TEXT("Rifle/Walk/MF_Rifle_Walk_Fwd"),295,2,.58f},
    {TEXT("Rifle/Walk/MF_Rifle_Walk_Fwd_Right"),295,2,.58f},
    {TEXT("Rifle/Walk/MF_Rifle_Walk_Right"),292,2,.12f},
    {TEXT("Rifle/Walk/MF_Rifle_Walk_Bwd_Right"),290,2,.40f},
    {TEXT("Rifle/Walk/MF_Rifle_Walk_Bwd"),290,2,.40f},
    {TEXT("Rifle/Walk/MF_Rifle_Walk_Bwd_Left"),290,2,.40f},
    {TEXT("Rifle/Walk/MF_Rifle_Walk_Left"),291,2,.60f},
    {TEXT("Rifle/Walk/MF_Rifle_Walk_Fwd_Left"),295,2,.58f},
};
const FName DragBone(TEXT("spine_03"));
float Cycle(float T,const UAnimSequence* Clip)
{
    return Clip ? FMath::Fmod(T,FMath::Max(.01f,Clip->GetPlayLength())):0.f;
}
}

void ACombatInfantry::AddClip(const TCHAR* Relative)
{
    const FString Asset=FString(TEXT("/Game/Characters/Mannequins/Anims/"))+Relative;
    ConstructorHelpers::FObjectFinder<UAnimSequence> Clip(*Asset);
    Clips.Add(Clip.Object);
}

ACombatInfantry::ACombatInfantry()
{
    PrimaryActorTick.bCanEverTick=false;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Feet")));
    Body=CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Infantry"));
    Body->SetupAttachment(RootComponent);
    static ConstructorHelpers::FObjectFinder<USkeletalMesh> Manny(TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple"));
    Body->SetSkeletalMesh(Manny.Object);
    Body->SetRelativeRotation(FRotator(0.,-90.,0.));
    Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Body->SetAnimationMode(EAnimationMode::AnimationBlueprint);
    Body->SetAnimInstanceClass(UCombatRifleAnimation::StaticClass());
    Body->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    Body->SetCanEverAffectNavigation(false);
    DragHandle=CreateDefaultSubobject<UPhysicsHandleComponent>(TEXT("ShoulderGrip"));
    DragHandle->SetLinearStiffness(12500.f);
    DragHandle->SetLinearDamping(1050.f);
    DragHandle->SetInterpolationSpeed(18.f);
    Gun=CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Rifle"));
    Gun->SetupAttachment(Body,TEXT("HandGrip_R"));
    static ConstructorHelpers::FObjectFinder<USkeletalMesh> Rifle(TEXT("/Game/Weapons/Rifle/Meshes/SKM_Rifle"));
    Gun->SetSkeletalMesh(Rifle.Object);
    Gun->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Gun->SetCanEverAffectNavigation(false);
    // The template hand socket points down local +Y. All support meshes are
    // authored along +X and use this same grip for the rifle animations.
    auto Prop=[this](const TCHAR* Name,USceneComponent* Parent,FName Socket=NAME_None)
    {
        auto* Mesh=CreateDefaultSubobject<UStaticMeshComponent>(Name);
        Mesh->SetupAttachment(Parent,Socket);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetVisibleInRayTracing(false);
        Mesh->SetVisibility(false);
        return Mesh;
    };
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Support(TEXT("/Game/Combat/Support/SM_SupportLMG"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Tube(TEXT("/Game/Combat/Support/SM_RPGTube"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Rocket(TEXT("/Game/Combat/Support/SM_RPGProjectile"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> PackMesh(TEXT("/Game/Combat/Support/SM_SupportPack"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Frag(TEXT("/Game/Combat/Support/SM_Frag"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Canister(TEXT("/Game/Combat/Support/SM_ScreenCanister"));
    LMG=Prop(TEXT("LightMachineGun"),Body,TEXT("HandGrip_R"));
    Launcher=Prop(TEXT("RPGTube"),Body,TEXT("HandGrip_R"));
    LoadedRocket=Prop(TEXT("RPGWarhead"),Launcher,NAME_None);
    LoadedRocket->SetStaticMesh(Rocket.Object);
    LoadedRocket->SetRelativeLocationAndRotation(FVector(53.,0,12.),FRotationMatrix::MakeFromZ(FVector::ForwardVector).Rotator());
    HandItem=Prop(TEXT("Grenade"),Body,TEXT("HandGrip_R"));
    Pack=Prop(TEXT("SupportPack"),Body,DragBone);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> WrapMesh(TEXT("/Game/Combat/Support/SM_FieldDressing"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> RollMesh(TEXT("/Game/Combat/Support/SM_GauzeRoll"));
    Dressing=Prop(TEXT("FieldDressing"),Body,TEXT("lowerarm_l"));
    Dressing->SetStaticMesh(WrapMesh.Object);
    GauzeRoll=Prop(TEXT("GauzeRoll"),Body,TEXT("hand_r"));
    GauzeRoll->SetStaticMesh(RollMesh.Object);
    GauzeRoll->SetRelativeLocation(FVector(-8.,3.,1.));
    LMG->SetRelativeRotation(FRotator(0,90,0));
    LMG->SetStaticMesh(Support.Object);
    Launcher->SetAbsolute(false,true,false);
    Launcher->SetStaticMesh(Tube.Object);
    Pack->SetStaticMesh(PackMesh.Object);
    HandFrag=Frag.Object;
    HandSmoke=Canister.Object;
    HandItem->SetStaticMesh(HandFrag);
    if(Manny.Object)
    {
        const FReferenceSkeleton& Ref=Manny.Object->GetRefSkeleton();
        FTransform Back=FTransform::Identity;
        for(int32 I=Ref.FindBoneIndex(DragBone);I!=INDEX_NONE;I=Ref.GetParentIndex(I))
            Back=Back*Ref.GetRefBonePose()[I];
        const FTransform AtRest(FRotator(0,90,0),FVector(0,-19.,130.));
        Pack->SetRelativeTransform(AtRest.GetRelativeTransform(Back));
    }
    for(int32 Count=6;Count<=9;++Count)
    {
        const FString SoundPath=FString::Printf(TEXT("/Game/Combat/Support/SW_LMG800_%d"),Count);
        ConstructorHelpers::FObjectFinder<USoundBase> Voice(*SoundPath);
        SupportReports.Add(Voice.Object);
    }
    AddClip(TEXT("Rifle/MF_Rifle_Idle_ADS"));
    AddClip(TEXT("Rifle/MM_Rifle_Fire"));
    AddClip(TEXT("Rifle/MM_Rifle_Reload"));
    AddClip(TEXT("Rifle/HitReact/MM_HitReact_Front_Med_01"));
    AddClip(TEXT("Rifle/MM_Rifle_Equip"));
    for(const auto& G:Gaits)AddClip(G.Clip);
    RifleSpatial=CreateDefaultSubobject<USoundAttenuation>(TEXT("ObserverSpatialization"));
    CombatAcoustics::Configure(*RifleSpatial,CombatAcoustics::EReport::Gun);
    Flash=CreateDefaultSubobject<UPointLightComponent>(TEXT("Muzzle light"));
    Flash->SetupAttachment(RootComponent);
    Flash->SetLightColor(FLinearColor(1,.40f,.107f));
    Flash->SetCastShadows(false);
    Flash->SetIntensity(0.f);
    Flash->SetAttenuationRadius(225.f);
    Flash->SetVisibility(false);
}

void ACombatInfantry::ConfigureReports(const TArray<USoundBase*>& InReports)
{
    Reports.Reset(InReports.Num());
    for(USoundBase* Report:InReports)Reports.Add(Report);
}

void ACombatInfantry::SetEquipment(bool bHelping,bool bToss,bool bLaunch,bool bReleased,bool bSmoke)
{
    const bool Primary=!bToss && !bHelping && !bLaunch;
    Gun->SetVisibility(Primary && !bHeavyWeapon);
    LMG->SetVisibility(Primary && bHeavyWeapon);
    Launcher->SetVisibility(bLaunch);
    LoadedRocket->SetVisibility(bLaunch && !bReleased);
    Pack->SetVisibility(bHeavyWeapon);
    if(bToss && !bReleased)HandItem->SetStaticMesh(bSmoke?HandSmoke:HandFrag);
    HandItem->SetVisibility(bToss && !bReleased);
}

// Free both hands while keeping the soldier's own weapon at the right hip.
// Interruption, ragdoll and reset restore the normal hand socket immediately.
void ACombatInfantry::UpdateDressing(float Progress,bool bWrapped)
{
    const float Wrap=FMath::SmoothStep(.26f,.74f,Progress);
    Dressing->SetVisibility(bWrapped || Wrap>.01f);
    if(bWrapped || Wrap>.01f)
    {
        const float Length=bWrapped?1.f:.22f+.78f*Wrap;
        Dressing->SetRelativeScale3D(FVector(Length,1,1));
        Dressing->SetRelativeLocation(FVector(9.5+5.9*Length,0,0));
    }
    const float Roll=FMath::SmoothStep(.16f,.25f,Progress)*(1.f-FMath::SmoothStep(.70f,.78f,Progress));
    GauzeRoll->SetVisibility(Roll>.01f);
    if(Roll>.01f)GauzeRoll->SetRelativeScale3D(FVector(Roll*(1.f-.34f*Wrap)));

    const float Sling=FMath::SmoothStep(0.f,.16f,Progress)*(1.f-FMath::SmoothStep(.84f,1.f,Progress));
    USceneComponent* Weapon=bHeavyWeapon?static_cast<USceneComponent*>(LMG.Get()):Gun.Get();
    const FTransform Grip(bHeavyWeapon?FRotator(0,90,0):FRotator::ZeroRotator);
    if(Sling>.001f)
    {
        if(!Weapon->GetAttachSocketName().IsNone())
            Weapon->AttachToComponent(Body,FAttachmentTransformRules::SnapToTargetNotIncludingScale);
        const FVector Chest=Body->GetSocketTransform(DragBone,RTS_Component).GetLocation();
        const FTransform Slung(FQuat(FVector::ForwardVector,FMath::DegreesToRadians(-44.)),
                               Chest+FVector(-26.,1.,15.));
        FTransform Held;
        Held.Blend(Body->GetSocketTransform(TEXT("HandGrip_R"),RTS_Component),Slung,Sling);
        Weapon->SetRelativeTransform(Grip*Held);
    }
    else if(Weapon->GetAttachSocketName().IsNone())
    {
        Weapon->AttachToComponent(Body,FAttachmentTransformRules::SnapToTargetNotIncludingScale,TEXT("HandGrip_R"));
        Weapon->SetRelativeTransform(Grip);
    }
}

void ACombatInfantry::InitVisuals(int32 Team,bool bHeavy)
{
    StopRagdoll();
    if(auto* Instance=Cast<UCombatRifleAnimation>(Body->GetAnimInstance()))Instance->Frame={};
    const FLinearColor Dye=Team==0 ? FLinearColor(.057f,.26f,.68f):FLinearColor(.74f,.102f,.06f);
    for (int I=0;I<Body->GetNumMaterials();++I)
    {
        if (auto* Coat=Body->CreateDynamicMaterialInstance(I))
        {
            Coat->SetVectorParameterValue(TEXT("Paint Tint"),Dye);
            Coat->SetVectorParameterValue(TEXT("LogoTint"),Dye*1.36f);
        }
    }
    Facing=Team==0 ? 0.f:180.f;
    Gait=INDEX_NONE;
    PreviousPace=0.f;
    SetActorRotation(FRotator(0,Facing,0));
    Body->SetVisibility(true);
    bHeavyWeapon=bHeavy;
    UpdateDressing(0,false);
    SetEquipment(false,false,false,false,false);
    bNewFlash=false;
    Flash->SetVisibility(false);
    LightTime=0;
    StopReport();
}

FVector ACombatInfantry::DragAnchor() const
{
    return Body->GetSocketLocation(DragBone);
}

bool ACombatInfantry::IsHeld() const
{
    return DragHandle->GetGrabbedComponent()!=nullptr;
}

void ACombatInfantry::StartRagdoll(const FCombatFighter& Unit)
{
    HandItem->SetVisibility(false);
    UpdateDressing(0,Unit.bBandaged);
    // Hand over the last evaluated pose (including crouch and recoil) to PA_Mannequin.
    StopReport();
    Flash->SetVisibility(false);
    bNewFlash=false;
    LightTime=0.f;
    Body->SetCollisionProfileName(TEXT("Ragdoll"));
    Body->SetCollisionResponseToChannel(ECC_Visibility,ECR_Ignore);
    Body->SetCollisionResponseToChannel(ECC_Camera,ECR_Ignore);
    Body->SetCollisionResponseToChannel(ECC_Pawn,ECR_Ignore);
    Body->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Body->SetAllBodiesSimulatePhysics(true);
    Body->SetSimulatePhysics(true);
    Body->SetAllBodiesPhysicsBlendWeight(1.f);
    Body->SetAllPhysicsLinearVelocity(Unit.FallVelocity);
    Body->WakeAllRigidBodies();
    Body->bPauseAnims=true;
    bRagdoll=true;
    if(!Body->IsSimulatingPhysics(DragBone))
        UE_LOG(LogCombat,Error,TEXT("No simulated torso on mannequin %d"),Unit.Id);
}

void ACombatInfantry::UpdateDrag(const FCombatFighter& Unit)
{
    if(Unit.Action==ECombatAction::Dragged && !Unit.bDead)
    {
        if(!IsHeld())
        {
            Body->WakeAllRigidBodies();
            DragHandle->GrabComponentAtLocation(Body,DragBone,DragAnchor());
        }
        // Only the upper torso is supported. Limbs and pelvis can swing and contact the floor.
        DragHandle->SetTargetLocation(Unit.Foot+FVector(0,0,19.+34.*Unit.Lift));
    }
    else if(IsHeld())DragHandle->ReleaseComponent();
}

void ACombatInfantry::StopRagdoll()
{
    if(!bRagdoll)return;
    if(IsHeld())DragHandle->ReleaseComponent();
    Body->SetSimulatePhysics(false);
    Body->SetAllBodiesSimulatePhysics(false);
    Body->SetAllBodiesPhysicsBlendWeight(0.f);
    Body->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Body->bPauseAnims=false;
    if(Body->GetAttachParent()!=RootComponent)
        Body->AttachToComponent(RootComponent,FAttachmentTransformRules::SnapToTargetNotIncludingScale);
    Body->SetRelativeLocationAndRotation(FVector::ZeroVector,FRotator(0,-90,0),false,nullptr,ETeleportType::TeleportPhysics);
    bRagdoll=false;
}

FVector ACombatInfantry::Muzzle() const
{
    if(Launcher->IsVisible())return ReleasePoint(ECombatPayload::RPG);
    if(bHeavyWeapon)return LMG->GetComponentTransform().TransformPosition(FVector(73.,0,9.9));
    return Gun->GetSocketLocation(TEXT("Muzzle"));
}

bool ACombatInfantry::VisibleWeapon(ECombatAction Action) const
{
    if(bRagdoll || IsHidden())return false;
    if(Action==ECombatAction::Launch)return Launcher->IsVisible() && LoadedRocket->IsVisible();
    if(Action==ECombatAction::ThrowFrag)return HandItem->IsVisible();
    return bHeavyWeapon?LMG->IsVisible():Gun->IsVisible();
}

FVector ACombatInfantry::ReleasePoint(ECombatPayload Kind) const
{
    return Kind==ECombatPayload::RPG ? LoadedRocket->GetComponentLocation()
                                          : HandItem->GetComponentLocation();
}

void ACombatInfantry::StopReport()
{
    if(auto* Voice=ReportVoice.Get())Voice->Stop();
    ReportVoice.Reset();
}

void ACombatInfantry::Discharge(FVector End,int32 Variant,int32 BurstLength)
{
    const FVector Start=Muzzle().IsNearlyZero()?GetActorLocation()+FVector(0,0,145):Muzzle();
    const FVector Axis=(End-Start).GetSafeNormal();
    Flash->SetVisibility(true);
    Flash->SetWorldLocation(Start+Axis*6.);
    Flash->SetIntensity(bHeavyWeapon?13500.f:9300.f);
    LightTime=.039f;
    bNewFlash=true;
    // The original recordings contain 3 to 5 rifle or 6 to 9 LMG shots at
    // 75 ms intervals. For other timings start just before the last transient
    // of a short recording and trigger it from each actual discharge.
    if (BurstLength==0 || !GetWorld()->GetFirstPlayerController())return;
    const auto& Samples=bHeavyWeapon?SupportReports:Reports;
    const bool Single=BurstLength==1;
    const int32 Index=Single?(bHeavyWeapon?0:Variant):bHeavyWeapon?BurstLength-6:(BurstLength-3)*3+Variant;
    const float StartTime=Single?(bHeavyWeapon?5.f:2.f)*.075f-.005f:0.f;
    if(!Samples.IsValidIndex(Index) || !Samples[Index])return;
    FVector Eye; FRotator View;
    GetWorld()->GetFirstPlayerController()->GetPlayerViewPoint(Eye,View);
    const float Metres=FVector::Dist(Eye,Start)*.01;
    const float Volume=bHeavyWeapon?.50f:.54f;
    ReportVoice=UGameplayStatics::SpawnSoundAtLocation(this,Samples[Index],Start,FRotator::ZeroRotator,
        Volume,1.f,StartTime,RifleSpatial);
    static const bool Trace=FParse::Param(FCommandLine::Get(),TEXT("CombatAudio"));
    if(Trace)UE_LOG(LogTemp,Display,TEXT("RifleAudio %s %.3f %.1f oneshot=%d playing=%d"),
        *Samples[Index]->GetName(),Volume,Metres,Samples[Index]->IsOneShot(),ReportVoice.IsValid());
}

void ACombatInfantry::UpdateStride(FRiflePose& Frame,FVector Delta,float Dt)
{
    const float Distance=Delta.Size2D();
    const float Speed=Dt>UE_SMALL_NUMBER ? Distance/Dt : 0.f;
    const bool Moving=Speed>4.f && Speed<850.f;
    if(Moving)
    {
        const FVector Local=GetActorRotation().UnrotateVector(Delta);
        const float Yaw=FMath::RadiansToDegrees(FMath::Atan2(Local.Y,Local.X));
        int32 Sector=(FMath::RoundToInt(Yaw/45.f)+8)%8;
        // A little hysteresis keeps small steering corrections off the sector boundary.
        if(Gait!=INDEX_NONE && FMath::Abs(FMath::FindDeltaAngleDegrees(float(Gait%8)*45.f,Yaw))<28.f)
            Sector=Gait%8;
        const bool Walk=Speed<(Gait>=8?340.f:315.f);
        const int32 Next=Sector+(Walk?8:0);
        // Complete the weight transfer before taking a new directional
        // sample. An instantaneous second switch can snap through a full stride.
        if((Next!=Gait && !Frame.PreviousStride) || !Frame.Stride)
        {
            auto* NewClip=Clips[FirstGait+Next].Get();
            if(!NewClip)return;
            float Phase=InitialPhase;
            if(Gait!=INDEX_NONE && Frame.Stride && Frame.SpeedAlpha>.01f)
            {
                const float Period=Frame.Stride->GetPlayLength()/Gaits[Gait].Cycles;
                Phase=Frame.StrideTime/Period-Gaits[Gait].RightPlant;
                Frame.PreviousStride=Frame.Stride;
                Frame.PreviousTime=Frame.StrideTime;
                PreviousPace=Gaits[Gait].GroundSpeed;
                Frame.StrideBlend=0;
            }
            Gait=Next;
            Frame.Stride=NewClip;
            const float NewPeriod=NewClip->GetPlayLength()/Gaits[Next].Cycles;
            Frame.StrideTime=FMath::Frac(Phase+Gaits[Next].RightPlant+1.f)*NewPeriod;
        }
        Frame.StrideTime=Cycle(Frame.StrideTime+Distance/Gaits[Gait].GroundSpeed,Frame.Stride);
    }
    if(Frame.PreviousStride)
    {
        if(Moving)Frame.PreviousTime=Cycle(Frame.PreviousTime+Distance/PreviousPace,Frame.PreviousStride);
        Frame.StrideBlend=FMath::Min(1.f,Frame.StrideBlend+Dt/.115f);
        if(Frame.StrideBlend>=1.f)Frame.PreviousStride=nullptr;
    }
    Frame.SpeedAlpha=FMath::FInterpConstantTo(Frame.SpeedAlpha,Moving?1.f:0.f,Dt,Moving?9.f:7.5f);
    Frame.MeshToWorld=Body->GetComponentTransform();
    Frame.DeltaSeconds=Dt;
}

void ACombatInfantry::Present(const FCombatFighter& F,float T,float Dt,float MotionAlpha)
{
#if WITH_EDITOR
    // Read the previous evaluated pose before moving the component to the next
    // sample. This keeps feet, world transform and hand props on the same frame.
    static const bool TracePose=FParse::Param(FCommandLine::Get(),TEXT("CombatPoseTrace"));
    if(TracePose && !bRagdoll && T<11.f)
    {
        if(const auto* Anim=Cast<UCombatRifleAnimation>(Body->GetAnimInstance()))
        {
            const auto& P=Anim->Frame;
            const auto Root=GetActorLocation();
            const auto Left=Body->GetSocketLocation(TEXT("ball_l"));
            const auto Right=Body->GetSocketLocation(TEXT("ball_r"));
            const auto Hand=Body->GetSocketLocation(TEXT("hand_r"));
            const auto Elbow=Body->GetSocketLocation(TEXT("lowerarm_l"));
            const auto Wrist=Body->GetSocketLocation(TEXT("hand_l"));
            const auto Roll=GauzeRoll->GetComponentLocation();
            const bool Gripped=(bHeavyWeapon?LMG->GetAttachSocketName():Gun->GetAttachSocketName())==TEXT("HandGrip_R");
            UE_LOG(LogCombat,Display,TEXT("pose %.5f %d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %d %d %d %.3f %.3f %.3f"),
                T-Dt,F.Id,Root.X,Root.Y,P.SpeedAlpha,P.Crouch,Body->GetSocketLocation(TEXT("pelvis")).Z-Root.Z,
                Left.X,Left.Y,Left.Z-Root.Z,Right.X,Right.Y,Right.Z-Root.Z,Facing,P.Dressing,
                Gripped,GauzeRoll->IsVisible(),Dressing->IsVisible(),FMath::PointDistToSegment(Roll,Elbow,Wrist),
                FVector::Dist(Hand,Wrist),Dressing->GetRelativeScale3D().X);
            if(P.Lift>.01f)
            {
                const auto Local=[this](FVector World){return GetActorTransform().InverseTransformPosition(World);};
                const FVector Head=Local(Body->GetSocketLocation(TEXT("head")));
                const FVector Tip=Local(Muzzle());
                const FVector Grip=Local(Hand);
                const FVector Palm=Local(Wrist);
                UE_LOG(LogCombat,Display,TEXT("hand_pose %.3f %d lift=%.2f side=%.0f head=%.1f,%.1f,%.1f muzzle=%.1f,%.1f,%.1f grip=%.1f,%.1f,%.1f palm=%.1f,%.1f,%.1f"),
                    T-Dt,F.Id,P.Lift,P.Side,Head.X,Head.Y,Head.Z,Tip.X,Tip.Y,Tip.Z,Grip.X,Grip.Y,Grip.Z,Palm.X,Palm.Y,Palm.Z);
            }
        }
    }
#endif
    // A render frame can span several weapon ticks. Never retire the
    // muzzle light on the very frame that delivered the shot.
    if(bNewFlash)bNewFlash=false;
    else if (LightTime>0)
    {
        LightTime-=Dt;
        if (LightTime<=0)
        {
            Flash->SetVisibility(false);
        }
        else Flash->SetIntensity((bHeavyWeapon?13500.f:9300.f)*FMath::Square(LightTime/.039f));
    }
    if(!F.Active())
    {
        if(!bRagdoll)
        {
            SetActorLocation(F.Foot);
            StartRagdoll(F);
        }
        UpdateDrag(F);
        return;
    }
    // Keep the last simulated bone positions for the transition back to the crouch.
    TArray<FTransform> Fallen;
    if(bRagdoll)
    {
        Fallen=Body->GetBoneSpaceTransforms();
        if(!Fallen.IsEmpty())Fallen[0]=Fallen[0]*Body->GetComponentTransform();
        StopRagdoll();
        if((F.AimPoint-F.Foot).SizeSquared2D()>1.)Facing=(F.AimPoint-F.Foot).Rotation().Yaw;
    }
    const FVector DisplayFoot=FMath::Lerp(F.PreviousFoot,F.Foot,double(MotionAlpha));
    const FVector Delta=DisplayFoot-GetActorLocation();
    SetActorLocation(DisplayFoot);
    const bool Helping=F.Action==ECombatAction::Drag || F.Action==ECombatAction::Aid;
    const bool Treating=F.Action==ECombatAction::Bandage;
    const float Progress=Treating?FMath::Clamp((T-F.LastAction)/FMath::Max(.01f,F.ActionEnd-F.LastAction),0.f,1.f):0.f;
    UpdateDressing(Progress,F.bBandaged);
    const bool Toss=F.Action==ECombatAction::ThrowSmoke || F.Action==ECombatAction::ThrowFrag;
    const bool Launch=F.Action==ECombatAction::Launch;
    SetEquipment(Helping,Toss,Launch,F.Pending.Owner==INDEX_NONE,F.Action==ECombatAction::ThrowSmoke);
    if(Launch)
    {
        // Attach position to the hand but preserve the aim through wrist animation.
        // The bore is 12 cm above its grip in the tube mesh.
        const FVector Target=F.Pending.End-Launcher->GetComponentLocation();
        FRotator Bore=Target.Rotation();
        Bore.Pitch-=FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(12./FMath::Max(12.,Target.Length()),0.,1.)));
        Launcher->SetWorldRotation(Bore);
    }
    if(Launch && T>=F.Pending.Release && T<F.Pending.Release+.075f)
    {
        Flash->SetWorldLocation(Muzzle());
        Flash->SetVisibility(true);
        Flash->SetIntensity(23000);
        LightTime=.04f;
    }
    if (!Treating && (T-F.LastHelped>.85f || !Fallen.IsEmpty()))
    {
        Facing=F.Body.PreviousYaw+FMath::FindDeltaAngleDegrees(F.Body.PreviousYaw,F.Body.Yaw)*MotionAlpha;
        SetActorRotation(FRotator(0,Facing,0));
    }
    auto* Instance=Cast<UCombatRifleAnimation>(Body->GetAnimInstance());
    if (!Instance)return;
    auto& Frame=Instance->Frame;
    if(!Fallen.IsEmpty())
    {
        Fallen[0]=Fallen[0].GetRelativeTransform(Body->GetComponentTransform());
        Frame.FallenPose=MoveTemp(Fallen);
    }
    Frame.Recovery=1.f-FMath::SmoothStep(0.f,.85f,T-F.LastHelped);
    if(Frame.Recovery<=0.f)Frame.FallenPose.Reset();
    Frame.Toss=Toss?FMath::Clamp((T-F.LastAction)/(F.ActionEnd-F.LastAction),0.f,1.f):0.f;
    Frame.LaunchPitch=Launch?FMath::SmoothStep(.0f,.34f,T-F.LastAction)*
        (1.f-FMath::SmoothStep(.0f,.34f,T-F.Pending.Release)):0.f;
    Frame.Reach=FMath::FInterpConstantTo(Frame.Reach,Helping?1.f:0.f,Dt,6.f);
    if(Helping) Frame.HelpTarget=Body->GetComponentTransform().InverseTransformPosition(F.AimPoint);
    Frame.Treatment=F.Action==ECombatAction::Aid ? .74f+.26f*FMath::Sin(T*9.f) : 0.f;
    Frame.Idle=Clips[RifleIdle];
    Frame.IdleTime=Cycle(T+.17f*F.Id,Frame.Idle);
    Frame.Crouch=F.Crouch;
    Frame.Prone=F.Body.Prone;
    Frame.Fold=F.Body.Fold;
    Frame.Lean=F.Body.Lean;
    Frame.Brace=F.Body.Brace;
    Frame.Flinch=F.Body.Flinch;
    Frame.Lift=F.Body.Lift;
    if(F.Body.HandOnly())
    {
        Frame.Side=F.Body.LeanSide;
        // Copy the attachment on the game thread. The animation worker
        // can then solve both grips from the current sampled right wrist.
        Frame.RifleInHand=Body->GetSocketTransform(TEXT("HandGrip_R"),RTS_Component)
            .GetRelativeTransform(Body->GetSocketTransform(TEXT("hand_r"),RTS_Component));
    }
    Frame.Crawl=FMath::FInterpConstantTo(Frame.Crawl,F.Action==ECombatAction::Crawl && F.Moving()?1.f:0.f,Dt,5.f);
    Frame.CrawlCycle=F.Body.CrawlCycle;
    if(F.Action==ECombatAction::Crawl && F.Moving())
    {
        // Local Y is the barrel axis. The head and gun can stay on a threat
        // while the body pulls sideways or slides back behind protection.
        const auto Direction=Body->GetComponentTransform().InverseTransformVectorNoScale(F.Move).GetSafeNormal2D();
        Frame.CrawlDirection=Frame.Crawl<.18f?Direction:FMath::VInterpTo(Frame.CrawlDirection,Direction,Dt,12.f);
    }
    Frame.Slope=F.Body.Slope;
    Frame.Roll=F.Body.Roll;
    Frame.Pitch=FMath::FInterpTo(Frame.Pitch,F.Exposing()?FMath::Clamp(float((F.AimPoint+FVector(0,0,124)-F.Muzzle()).Rotation().Pitch),-18.f,18.f):0.f,Dt,12.f);
    Frame.bDiving=F.Action==ECombatAction::Dive;
    Frame.Dressing=Progress;
    if(Gait==INDEX_NONE)InitialPhase=FMath::Frac(F.Id*.381966f);
    UpdateStride(Frame,Delta,Dt);
    Frame.Action=nullptr;Frame.ActionAlpha=0;
    if (F.Action==ECombatAction::Reload)
    {
        Frame.Action=Clips[ReloadClip];
        float Alpha=(T-F.LastAction)/FMath::Max(.1f,F.ActionEnd-F.LastAction);
        Frame.ActionTime=Frame.Action?Alpha*Frame.Action->GetPlayLength():0;
        Frame.ActionAlpha=FMath::Clamp(9.f*FMath::Min(Alpha,1.f-Alpha),0.f,1.f);
    }
    else if(F.Action==ECombatAction::Deploy)
    {
        Frame.Action=Clips[EquipClip]; Frame.ActionTime=T;
        Frame.ActionAlpha=FMath::Clamp((1.2f-T)*4.f,0.f,1.f);
    }
    const float Recoil=Launch && T>=F.Pending.Release ? T-F.Pending.Release : T-F.LastShot;
    const float Hit=T-F.LastHit;
    Frame.Recoil=F.Active() && Clips[FireClip] && Recoil<Clips[FireClip]->GetPlayLength()?Clips[FireClip].Get():nullptr;
    Frame.FireTime=Recoil;
    Frame.Impact=F.Active() && Clips[BodyHit] && Hit<Clips[BodyHit]->GetPlayLength()?Clips[BodyHit].Get():nullptr;
    Frame.HitTime=Hit;
}
