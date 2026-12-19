#include "Combat/CombatInfantry.h"
#include "Combat/CombatRifleAnimation.h"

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
enum EClip {RifleIdle,Jog,Walk,FireClip,ReloadClip,BodyHit,EquipClip,JogLeft,JogRight,JogBack};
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
    AddClip(TEXT("Rifle/MF_Rifle_Idle_ADS"));
    AddClip(TEXT("Rifle/Jog/MF_Rifle_Jog_Fwd"));
    AddClip(TEXT("Rifle/Walk/MF_Rifle_Walk_Fwd"));
    AddClip(TEXT("Rifle/MM_Rifle_Fire"));
    AddClip(TEXT("Rifle/MM_Rifle_Reload"));
    AddClip(TEXT("Rifle/HitReact/MM_HitReact_Front_Med_01"));
    AddClip(TEXT("Rifle/MM_Rifle_Equip"));
    AddClip(TEXT("Rifle/Jog/MF_Rifle_Jog_Left"));
    AddClip(TEXT("Rifle/Jog/MF_Rifle_Jog_Right"));
    AddClip(TEXT("Rifle/Jog/MF_Rifle_Jog_Bwd"));
    RifleSpatial=CreateDefaultSubobject<USoundAttenuation>(TEXT("ObserverSpatialization"));
    auto& Mix=RifleSpatial->Attenuation;
    Mix.bSpatialize=true;
    Mix.bAttenuate=false; // Volume is scaled below using the spectator's view.
    Mix.bAttenuateWithLPF=true;
    Mix.LPFRadiusMin=1900.f;Mix.LPFRadiusMax=34200.f;
    Mix.LPFFrequencyAtMin=19000.f;Mix.LPFFrequencyAtMax=6800.f;
    Flash=CreateDefaultSubobject<UPointLightComponent>(TEXT("Muzzle light"));
    Flash->SetupAttachment(Gun,TEXT("Muzzle"));
    Flash->SetLightColor(FLinearColor(1,.49f,.16f));
    Flash->SetCastShadows(false);
    Flash->SetIntensity(0.f);
    Flash->SetAttenuationRadius(225.f);
    Flash->SetVisibility(false);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder"));
    Streak=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Tracer"));
    Spark=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Flash"));
    Streak->SetStaticMesh(Cylinder.Object);
    Spark->SetStaticMesh(Sphere.Object);
    for (auto* Mesh : { Streak.Get(),Spark.Get() })
    {
        Mesh->SetupAttachment(RootComponent);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetCastShadow(false);
        Mesh->SetVisibility(false);
        Mesh->SetVisibleInRayTracing(false);
    }
}

void ACombatInfantry::ConfigurePresentation(const TArray<USoundBase*>& InReports,
    UMaterialInterface* FlashMaterial,UMaterialInterface* TracerMaterial)
{
    Reports.Reset(InReports.Num());
    for(USoundBase* Report:InReports)Reports.Add(Report);
    Spark->SetMaterial(0,FlashMaterial);
    Streak->SetMaterial(0,TracerMaterial);
}

void ACombatInfantry::InitVisuals(int32 Team)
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
    SetActorRotation(FRotator(0,Facing,0));
    Body->SetVisibility(true);
    Gun->SetVisibility(true);
    Streak->SetVisibility(false);
    Spark->SetVisibility(false);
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
    // Hand over the last evaluated pose (including crouch and recoil) to PA_Mannequin.
    StopReport();
    Flash->SetVisibility(false);
    Spark->SetVisibility(false);
    Streak->SetVisibility(false);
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
    return Gun->GetSocketLocation(TEXT("Muzzle"));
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
    const double Len=FMath::Min(745.,FVector::Distance(Start,End));
    Spark->SetWorldLocationAndRotation(Start+Axis*9.,Axis.Rotation());
    Spark->SetWorldScale3D(FVector(.295,.142,.142));
    Streak->SetWorldLocationAndRotation(Start+Axis*(Len*.5),FQuat::FindBetweenNormals(FVector::UpVector,Axis));
    Streak->SetWorldScale3D(FVector(.019,.019,Len*.01));
    Spark->SetVisibility(true);
    Streak->SetVisibility(true);
    Flash->SetVisibility(true);
    Flash->SetIntensity(12500);
    LightTime=.048f;
    // Each finite sound contains one transient per round, exactly 3600 samples
    // apart. One audio voice per shooter avoids per-buffer timing jitter.
    if (BurstLength==0 || !GetWorld()->GetFirstPlayerController())return;
    const int32 Index=(BurstLength-3)*3+Variant;
    if(!Reports.IsValidIndex(Index) || !Reports[Index])return;
    FVector Eye; FRotator View;
    GetWorld()->GetFirstPlayerController()->GetPlayerViewPoint(Eye,View);
    const float Metres=FVector::Dist(Eye,Start)*.01;
    const float Volume=.84f/(1.f+Metres*.0064f);
    ReportVoice=UGameplayStatics::SpawnSoundAtLocation(this,Reports[Index],Start,FRotator::ZeroRotator,
        Volume,1.f,0.f,RifleSpatial);
    static const bool Trace=FParse::Param(FCommandLine::Get(),TEXT("CombatAudio"));
    if(Trace)UE_LOG(LogTemp,Display,TEXT("RifleAudio %s %.3f %.1f oneshot=%d playing=%d"),
        *Reports[Index]->GetName(),Volume,Metres,Reports[Index]->IsOneShot(),ReportVoice.IsValid());
}

void ACombatInfantry::Present(FCombatFighter& F,float T,float Dt)
{
    if (LightTime>0)
    {
        LightTime-=Dt;
        if (LightTime<=0)
        {
            Flash->SetVisibility(false);
            Streak->SetVisibility(false);
            Spark->SetVisibility(false);
        }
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
    SetActorLocation(F.Foot);
    const bool Helping=F.Action==ECombatAction::Drag || F.Action==ECombatAction::Aid;
    Gun->SetVisibility(!Helping);
    const float Speed=F.Move.Size2D();
    if (T-F.LastHelped>.85f || !Fallen.IsEmpty())
    {
        FVector Want=F.Move;
        if (!F.Moving() || F.Exposing() || Helping || F.Action==ECombatAction::Retract || F.Action==ECombatAction::Retreat)
            Want=F.AimPoint-F.Foot;
        if(Want.SizeSquared2D()>1.)
            Facing=FMath::FixedTurn(Facing,float(Want.Rotation().Yaw),Dt*525.f);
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
    Frame.Reach=FMath::FInterpConstantTo(Frame.Reach,Helping?1.f:0.f,Dt,6.f);
    if(Helping) Frame.HelpTarget=Body->GetComponentTransform().InverseTransformPosition(F.AimPoint);
    Frame.Treatment=F.Action==ECombatAction::Aid ? .74f+.26f*FMath::Sin(T*9.f) : 0.f;
    Frame.Idle=Clips[RifleIdle];
    Frame.IdleTime=Cycle(T+.17f*F.Id,Frame.Idle);
    const bool bWalk=Speed<230.f;
    if (Speed>5.f || !Frame.Stride)
    {
        const FVector Local=GetActorRotation().UnrotateVector(F.Move);
        if (Speed>5.f && FMath::Abs(Local.Y)>FMath::Abs(Local.X))
            Frame.Stride=Clips[Local.Y>0.?JogRight:JogLeft];
        else Frame.Stride=Clips[Local.X<0.?JogBack:bWalk?Walk:Jog];
    }
    Frame.Crouch=F.Crouch;
    F.StrideTime+=Dt*FMath::Clamp(Speed/(bWalk?154.f:405.f),.38f,1.59f);
    Frame.StrideTime=Cycle(F.StrideTime+.132f*F.Id,Frame.Stride);
    F.MoveAlpha=FMath::FInterpConstantTo(F.MoveAlpha,Speed>5.f?1.f:0.f,Dt,7.f);
    Frame.SpeedAlpha=F.MoveAlpha*(Helping?.6f:1.f);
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
    const float Recoil=T-F.LastShot, Hit=T-F.LastHit;
    Frame.Recoil=F.Active() && Clips[FireClip] && Recoil<Clips[FireClip]->GetPlayLength()?Clips[FireClip].Get():nullptr;
    Frame.FireTime=Recoil;
    Frame.Impact=F.Active() && Clips[BodyHit] && Hit<Clips[BodyHit]->GetPlayLength()?Clips[BodyHit].Get():nullptr;
    Frame.HitTime=Hit;
}
