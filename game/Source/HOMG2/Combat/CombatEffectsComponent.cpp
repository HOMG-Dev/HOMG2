#include "Combat/CombatEffectsComponent.h"

#include "Combat/CombatBattle.h"
#include "Combat/CombatGround.h"
#include "Combat/CombatBlastVolume.h"
#include "Combat/CombatAcoustics.h"
#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "UObject/ConstructorHelpers.h"

DEFINE_LOG_CATEGORY_STATIC(LogCombatPresentation,Log,All);

void FCombatPresentationEvents::Fired(const FCombatFighter& F,const FCombatShot& Shot,bool Hit,const FHitResult& Block) const
{
    if(IsRunningDedicatedServer() || IsRunningCommandlet() || Battle.View().bFastForward)return;
    auto* Fighter=Battle.Figures[F.Id].Get();
    const bool Recorded=FMath::IsNearlyEqual(F.Kit.Weapon.Seconds(ACombatBattleSimulation::ClockHz),.075f) &&
        (F.Kit.IsHeavy()?F.BurstSize>=6 && F.BurstSize<=9:F.BurstSize>=3 && F.BurstSize<=5);
    Fighter->Discharge(Shot.To,(F.Shots+F.Id)%3,Recorded?(F.Burst==F.BurstSize-1?F.BurstSize:0):1);
    Battle.Effects->Gunshot(Shot,Fighter->Muzzle(),F.Kit.IsHeavy(),Hit,Block,Battle.RoutesRef(),*Battle.ImpactGround);
    UE_LOG(LogCombatPresentation,Verbose,TEXT("fire %.3f id=%d"),Shot.At,F.Id);
}

void FCombatPresentationEvents::BurstInterrupted(int32 Id) const
{
    if(Battle.View().bFastForward)return;
    Battle.Figures[Id]->StopReport();
    UE_LOG(LogCombatPresentation,Verbose,TEXT("stop %.3f id=%d"),Battle.View().Time,Id);
}

void FCombatPresentationEvents::Released(const FCombatThrow& P) const
{
    if(Battle.View().bFastForward)return;
    Battle.Effects->Report(P.Kind,P.Position,false);
    UE_LOG(LogCombatPresentation,Verbose,TEXT("release %.3f kind=%d"),Battle.View().Time,int32(P.Kind));
}

void FCombatPresentationEvents::Impacted(const FCombatThrow& P) const
{
    if(Battle.View().bFastForward)return;
    Battle.Effects->Report(P.Kind,P.Position,true);
    UE_LOG(LogCombatPresentation,Verbose,TEXT("impact %.3f kind=%d"),Battle.View().Time,int32(P.Kind));
}

void FCombatPresentationEvents::Bounced(const FVector& Position,float Speed,bool Hard) const
{
    if(!Battle.View().bFastForward)Battle.Effects->Bounce(Position,Speed,Hard);
}

void FCombatPresentationEvents::Collapsed(TConstArrayView<FBox> Boxes,float Born) const
{
    for(const auto& Box:Boxes)Battle.Effects->CollapseDust(Box,Born);
    if(!Boxes.IsEmpty())UE_LOG(LogCombatPresentation,Verbose,TEXT("collapse %.3f count=%d"),Born,Boxes.Num());
}

void FCombatPresentationEvents::OrdnanceCleared() const
{
    Battle.Effects->Reset();
}

UCombatEffectsComponent::UCombatEffectsComponent()
{
    PrimaryComponentTick.bCanEverTick=false;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(TEXT("/Game/Combat/Support/M_FieldSmoke"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Flow(TEXT("/Game/Combat/Support/M_OrdnanceFlow"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Plane(TEXT("/Engine/BasicShapes/Plane"));
    PuffPlane=Plane.Object;
    ImpactBox=Cube.Object;
    FlowMaterial=Flow.Object;
    Shell=Sphere.Object;
    CloudMaterial=Material.Object;
    LoadGunEffects();
    for(const TCHAR* Key:{TEXT("SM_Frag"),TEXT("SM_ScreenCanister"),TEXT("SM_RPGProjectile")})
    {
        ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(*(FString(TEXT("/Game/Combat/Support/"))+Key));
        Models.Add(Mesh.Object);
    }
    for(const TCHAR* Key:{TEXT("SW_Toss"),TEXT("SW_Launch"),TEXT("SW_Screen"),TEXT("SW_Blast"),TEXT("SW_Bounce"),
        TEXT("SW_Frag_0"),TEXT("SW_Frag_1"),TEXT("SW_Frag_2"),TEXT("SW_Blast_1"),TEXT("SW_Blast_2")})
    {
        ConstructorHelpers::FObjectFinder<USoundBase> Sound(*(FString(TEXT("/Game/Combat/Support/"))+Key));
        Reports.Add(Sound.Object);
    }
    Spatial=CreateDefaultSubobject<USoundAttenuation>(TEXT("SupportAttenuation"));
    CombatAcoustics::Configure(*Spatial,CombatAcoustics::EReport::Gun);
    BlastSpatial=CreateDefaultSubobject<USoundAttenuation>(TEXT("BlastAttenuation"));
    CombatAcoustics::Configure(*BlastSpatial,CombatAcoustics::EReport::Blast);
    ContactSpatial=CreateDefaultSubobject<USoundAttenuation>(TEXT("ContactAttenuation"));
    CombatAcoustics::Configure(*ContactSpatial,CombatAcoustics::EReport::Contact);
}

void UCombatEffectsComponent::Report(ECombatPayload Kind,FVector Position,bool bImpact)
{
    if(bImpact && Kind!=ECombatPayload::Smoke)
    {
        // Independent presentation sequence, never consumes the AI's random stream.
        const int32 Variant=int32(ImpactSequence++%3);
        static constexpr int32 RPG[]={3,8,9};
        const int32 Index=Kind==ECombatPayload::RPG?RPG[Variant]:5+Variant;
        PlayReport(Index,Position,Kind==ECombatPayload::RPG?.72f:.60f);
        return;
    }
    const int32 Index=bImpact?2:(Kind==ECombatPayload::RPG?1:0);
    const float BaseGain[]={.32f,.53f,.54f};
    PlayReport(Index,Position,BaseGain[Index]);
}

void UCombatEffectsComponent::Bounce(FVector Position,float Speed,bool Hard)
{
    PlayReport(4,Position,(Hard?.64f:.20f)*FMath::Clamp(Speed/720.f,0.f,1.f),Hard?1.f:.68f);
}

void UCombatEffectsComponent::PlayReport(int32 Index,FVector Position,float Level,float Pitch)
{
    if(!GetWorld()->GetFirstPlayerController() || !Reports.IsValidIndex(Index) || !Reports[Index])return;
    Voices.RemoveAll([](const auto& V){return !V.IsValid() || !V->IsPlaying();});
    const bool Blast=Index==3 || Index>=5;
    if(auto* Sound=UGameplayStatics::SpawnSoundAtLocation(this,Reports[Index],Position,FRotator::ZeroRotator,
       Level,Pitch,0.f,Index==4?ContactSpatial:(Blast?BlastSpatial:Spatial)))Voices.Add(Sound);
}

UStaticMeshComponent* UCombatEffectsComponent::Acquire(TArray<TObjectPtr<UStaticMeshComponent>>& Pool,int32 Index)
{
    if(!Pool.IsValidIndex(Index))
    {
        auto* NewMesh=NewObject<UStaticMeshComponent>(GetOwner());
        NewMesh->SetMobility(EComponentMobility::Movable);
        NewMesh->SetCanEverAffectNavigation(false);
        NewMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        NewMesh->SetCastShadow(false);
        NewMesh->SetVisibleInRayTracing(false);
        NewMesh->RegisterComponent();
        Pool.Add(NewMesh);
    }
    Pool[Index]->SetVisibility(true);
    return Pool[Index].Get();
}

void UCombatEffectsComponent::Volume(int32 Index,FVector Center,FVector Size,float Age,float Density,bool bDust)
{
    const bool bNew=Index>=Volumes.Num();
    auto* Mesh=Acquire(Volumes,Index);
    if(bNew)
    {
        Mesh->SetStaticMesh(Shell);
        Mesh->CreateDynamicMaterialInstance(0,CloudMaterial);
    }
    Mesh->SetWorldLocation(Center);
    Mesh->SetWorldScale3D(Size*(1.04/50.));
    auto* M=Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
    if(!M)return;
    M->SetVectorParameterValue(TEXT("Extent"),FLinearColor(Size.X,Size.Y,Size.Z,1.f));
    M->SetScalarParameterValue(TEXT("Age"),Age);
    M->SetScalarParameterValue(TEXT("Strength"),Density);
    M->SetScalarParameterValue(TEXT("Dust"),bDust?1.f:0.f);
}

int32 UCombatEffectsComponent::GetVisiblePlumeCount() const
{
    int32 Count=0;
    for(const auto& Volume:ImpactVolumes)if(!Volume->IsFree())++Count;
    return Count;
}

void UCombatEffectsComponent::Update(const ACombatBattleSimulation& Sim)
{
    const float Now=Sim.EffectsTime();
    RenderFlow(Sim,Now);
    RenderImpacts(Sim.View().Blasts,Now,Sim.View().Wind);
    RenderGunEffects(Sim,Now);
    int32 MeshCount=0,VolumeCount=0,ScreenCount=0;
    StructuralDust.RemoveAll([Now](const auto& Cloud){return Now-Cloud.Value>6.4f;});
    for(const auto& Cloud:StructuralDust)
    {
        const auto Centre=Cloud.Key.GetCenter();
        const auto Ext=Cloud.Key.GetExtent();
        const int Count=FMath::Clamp(FMath::RoundToInt(Ext.X/313.),2,6);
        for(int I=0;I<Count;++I)
        {
            const float Age=Now-Cloud.Value-.45f-.16f*((I*5)%3);
            if(Age<=0.f || Age>=5.5f)continue;
            const float Rise=FMath::SmoothStep(0.f,1.45f,Age);
            const float Strength=.44f*FMath::SmoothStep(0.f,.46f,Age)*(1.f-FMath::SmoothStep(1.f,5.5f,Age));
            const FVector P(Centre.X+Ext.X*((I+.5)*2./Count-1.),Centre.Y+Ext.Y*(I%2?.21:-.21),
                Cloud.Key.Min.Z+95.+Rise*92.+Age*30.);
            const FVector Radius(Ext.X/Count*1.72+Age*68.,Ext.Y*(.7+.51*Rise)+Age*44.,185.+Rise*195.);
            Volume(VolumeCount++,P+Sim.View().Wind*(Age*.58),Radius,Age+.37f,Strength,true);
        }
    }
    for(const auto& P:Sim.View().Projectiles)
    {
        auto* Mesh=Acquire(Bodies,MeshCount++);
        Mesh->SetStaticMesh(Models[int32(P.Kind)]);
        const float Alpha=Sim.ProjectileAlpha();
        Mesh->SetWorldLocationAndRotation(P.DisplayPoint(Alpha),
            FQuat::Slerp(P.PreviousRotation,P.Rotation,double(Alpha)));
    }
    for(const auto& C:Sim.View().Smoke)
    {
        if(Now<C.Born || Now-C.Born>=C.Lifetime)continue;
        auto* Can=Acquire(Bodies,MeshCount++);
        Can->SetStaticMesh(Models[int32(ECombatPayload::Smoke)]);
        Can->SetWorldLocationAndRotation(C.Origin-FVector(0,0,6.),FRotator(2.,12.,86.));
        if(ScreenMaterial && ImpactEddies)RenderScreen(ScreenCount++,C,Now,Sim.View().Wind,ScreenSheets.IsEmpty());
        else Volume(VolumeCount++,C.Center(Now),C.Extent(Now),Now-C.Born,C.Density(Now),false);
    }
    for(int I=MeshCount;I<Bodies.Num();++I)Bodies[I]->SetVisibility(false);
    for(int I=VolumeCount;I<Volumes.Num();++I)Volumes[I]->SetVisibility(false);
    for(int I=ScreenCount;I<Screens.Num();++I)Screens[I]->SetVisibility(false);
}

void UCombatEffectsComponent::UpdateBlasts(TConstArrayView<FCombatBlast> Blasts,float Now,const FVector& Wind)
{
    CSV_SCOPED_TIMING_STAT_GLOBAL(ExplosionUpdate);
    RenderImpacts(Blasts,Now,Wind);
}

void UCombatEffectsComponent::Reset()
{
    ImpactSequence=0;
    LoggedScreens.Reset();
    ResetGunEffects();
    StructuralDust.Reset();
    for(auto& Voice:Voices)if(Voice.IsValid())Voice->Stop();
    Voices.Reset();
    for(auto& Mesh:Bodies)Mesh->SetVisibility(false);
    for(auto& Mesh:Volumes)Mesh->SetVisibility(false);
    for(auto& Mesh:Screens)Mesh->SetVisibility(false);
    for(auto& Mesh:Plumes)Mesh->SetVisibility(false);
    for(auto& Slot:ImpactVolumes)Slot->ReleaseBlast();
}


void UCombatEffectsComponent::RenderFlow(const ACombatBattleSimulation& Sim,float Now)
{
    int32 Used=0;
    const FVector Wind=Sim.View().Wind;
    const auto Draw=[&](int32 Mode,const FVector& Origin,const FVector& Axis,const FVector& Extent,
                        float Age,float Density,float Seed=0.f,float HalfLength=0.f,float TrailLength=0.f)
    {
        if(Density<.002f || !FlowMaterial || Axis.IsNearlyZero())return;
        const bool NewSlot=!Plumes.IsValidIndex(Used);
        auto* Mesh=Acquire(Plumes,Used++);
        if(NewSlot)
        {
            Mesh->SetStaticMesh(Shell);
            Mesh->CreateDynamicMaterialInstance(0,FlowMaterial);
        }
        const FVector Unit=Axis.GetSafeNormal();
        const FVector Ref=FMath::Abs(Unit.Z)<.93?FVector::UpVector:FVector::RightVector;
        const auto Orient=FRotationMatrix::MakeFromXY(Unit,Ref.Cross(Unit));
        Mesh->SetWorldTransform(FTransform(Orient.ToQuat(),Origin,Extent*(1.05/50.)));
        auto* M=Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0));
        if(!M)return;
        M->SetVectorParameterValue(TEXT("Extent"),FLinearColor(Extent.X,Extent.Y,Extent.Z));
        M->SetVectorParameterValue(TEXT("Axis"),FLinearColor(Unit.X,Unit.Y,Unit.Z));
        M->SetVectorParameterValue(TEXT("Wind"),FLinearColor(Wind.X,Wind.Y,Wind.Z));
        M->SetScalarParameterValue(TEXT("Age"),Age);
        M->SetScalarParameterValue(TEXT("Power"),Density);
        M->SetScalarParameterValue(TEXT("Mode"),float(Mode));
        M->SetScalarParameterValue(TEXT("Speed"),float(FCombatThrow::RocketSpeed));
        M->SetScalarParameterValue(TEXT("Seed"),Seed);
        M->SetScalarParameterValue(TEXT("HalfLength"),HalfLength);
        M->SetScalarParameterValue(TEXT("TrailLength"),TrailLength);
    };

    for(const auto& P:Sim.View().Projectiles)
    {
        if(!P.IsRocket())continue;
        const FVector Dir=P.Velocity.GetSafeNormal();
        const float Age=Now-P.Release;
        const float Length=89.f+9.f*FMath::Sin(91.f*Age)+7.f*FMath::Cos(127.f*Age);
        Draw(3,P.DisplayPoint(Sim.ProjectileAlpha())-Dir*(24.+Length*.94),-Dir,
            FVector(Length,22.,22.),Age,2.25f);
    }
    for(const auto& W:Sim.View().RocketWake)
    {
        const FVector Dir=(W.B-W.A).GetSafeNormal();
        const float Age=FMath::Max(0.f,Now-(W.Born+W.Until)*.5f);
        if(Age>=FCombatWake::Lifetime)continue;
        if(W.bExhaust)
        {
            const float D=1.f-FMath::SmoothStep(.14f,2.8f,Age);
            const float Growth=1.f-FMath::Exp(-8.f*Age);
            const FVector C=W.A+Dir*(42.+Growth*165.)+Wind*(Age*.31)+FVector(0,0,Age*48.);
            Draw(2,C,Dir,FVector(68.+Growth*195.+Age*45.,34.+Growth*107.+Age*48.,44.+Growth*86.+Age*55.),
                Age,D*1.65f,5.2f);
            continue;
        }
        FVector Tip=W.B;
        for(const auto& P:Sim.View().Projectiles)
        {
            if(!P.IsRocket() || P.Start!=W.A || P.Release!=W.Born)continue;
            Tip=P.DisplayPoint(Sim.ProjectileAlpha());
            break;
        }
        const double Total=FVector::Distance(W.A,Tip);
        // Small, overlapping volumes avoid depth precision problems on long
        // shots. Every point keeps its own age measured from actual launch.
        constexpr double Length=1000.;
        for(double Start=0.;Start<Total-.1;Start+=Length)
        {
            const double Half=FMath::Min(Length,Total-Start)*.5;
            const double Along=Start+Half;
            const float T=FMath::Max(0.f,Now-W.Born-float(Along/FCombatThrow::RocketSpeed));
            const float Fade=1.f-FMath::SmoothStep(.25f,FCombatWake::Lifetime,T);
            const float Width=72.+T*91.;
            const FVector Mid=W.A+Dir*Along+Wind*(T*.43)+FVector(0,0,T*28.);
            Draw(1,Mid,Dir,FVector((Half+16.)*1.39,Width,Width),T,Fade*1.38f,Along,Half,Total);
        }
    }

    for(int I=Used;I<Plumes.Num();++I)Plumes[I]->SetVisibility(false);
}
