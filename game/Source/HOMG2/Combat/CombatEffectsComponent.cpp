#include "Combat/CombatEffectsComponent.h"

#include "Combat/CombatBattle.h"
#include "Combat/CombatBlastVolume.h"
#include "Combat/CombatAcoustics.h"
#include "Components/AudioComponent.h"
#include "Components/PointLightComponent.h"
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

UCombatEffectsComponent::UCombatEffectsComponent()
{
    PrimaryComponentTick.bCanEverTick=false;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Plume(TEXT("/Game/Combat/Support/M_ProceduralBlast"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(TEXT("/Game/Combat/Support/M_FieldSmoke"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Flow(TEXT("/Game/Combat/Support/M_OrdnanceFlow"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Impact(TEXT("/Game/Combat/Support/M_ImpactSmoke"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Wave(TEXT("/Game/Combat/Support/M_BlastRefraction"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> FlashMask(TEXT("/Game/Combat/Support/M_ImpactFlash"));
    ImpactFlashMask=FlashMask.Object;
    RefractionMaterial=Wave.Object;
    ImpactMaterial=Impact.Object;
    ImpactBox=Cube.Object;
    FlowMaterial=Flow.Object;
    Shell=Sphere.Object;
    PlumeMaterial=Plume.Object;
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
    for(const auto& Volume:ImpactVolumes)if(Volume->IsVisible())++Count;
    return Count;
}

void UCombatEffectsComponent::RenderPressureFronts(TConstArrayView<FCombatBlast> Blasts,float Now)
{
    int32 Count=0;
#if WITH_EDITOR
    static const bool Disabled=FParse::Param(FCommandLine::Get(),TEXT("NoImpactRefraction"));
#else
    constexpr bool Disabled=false;
#endif
    if(RefractionMaterial && Shell && !Disabled)
    {
        for(const auto& Blast:Blasts)
        {
            const bool Heavy=Blast.Kind==ECombatPayload::RPG;
            const float Age=Now-Blast.Born;
            const float Life=Heavy?.168f:.133f;
            if(Age<0.f || Age>=Life || Count>=MaxVisibleBlasts)continue;
            const bool NewSlot=Count>=WaveShells.Num();
            auto* Sphere=Acquire(WaveShells,Count++);
            if(NewSlot)
            {
                Sphere->SetStaticMesh(Shell);
                Sphere->CreateDynamicMaterialInstance(0,RefractionMaterial);
            }
            const float T=Age/Life;
            const double Radius=(Heavy?1.:.65)*(184.+845.*T*(1.48-.48*T));
            Sphere->SetWorldLocation(Blast.Origin+Blast.Normal*(Heavy?48.:30.));
            Sphere->SetWorldScale3D(FVector(Radius/50.));
            if(auto* M=Cast<UMaterialInstanceDynamic>(Sphere->GetMaterial(0)))
            {
                M->SetScalarParameterValue(TEXT("Phase"),T);
                M->SetScalarParameterValue(TEXT("Strength"),Heavy?1.f:.76f);
                M->SetScalarParameterValue(TEXT("Seed"),FMath::Fmod(Blast.Born+float(Blast.Origin.X*.019),139.f));
            }
        }
    }
    for(int32 I=Count;I<WaveShells.Num();++I)WaveShells[I]->SetVisibility(false);
}

void UCombatEffectsComponent::Update(const ACombatBattleSimulation& Sim)
{
    const float Now=Sim.EffectsTime();
    RenderPressureFronts(Sim.Blasts,Now);
    RenderFlow(Sim,Now);
    RenderImpacts(Sim.Blasts,Now,Sim.Wind);
    RenderGunEffects(Sim,Now);
    int32 MeshCount=0,VolumeCount=0;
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
            Volume(VolumeCount++,P+Sim.Wind*(Age*.58),Radius,Age+.37f,Strength,true);
        }
    }
    for(const auto& P:Sim.Projectiles)
    {
        auto* Mesh=Acquire(Bodies,MeshCount++);
        Mesh->SetStaticMesh(Models[int32(P.Kind)]);
        const float Alpha=Sim.ProjectileAlpha();
        Mesh->SetWorldLocationAndRotation(P.DisplayPoint(Alpha),
            FQuat::Slerp(P.PreviousRotation,P.Rotation,double(Alpha)));
    }
    for(const auto& C:Sim.Smoke)
    {
        if(Now-C.Born>=C.Lifetime)continue;
        auto* Can=Acquire(Bodies,MeshCount++);
        Can->SetStaticMesh(Models[int32(ECombatPayload::Smoke)]);
        Can->SetWorldLocationAndRotation(C.Origin-FVector(0,0,6.),FRotator(2.,12.,86.));
        Volume(VolumeCount++,C.Center(Now),C.Extent(Now),Now-C.Born,C.Density(Now),false);
    }
    RenderImpactLights(Sim.Blasts,Now);
    for(int I=MeshCount;I<Bodies.Num();++I)Bodies[I]->SetVisibility(false);
    for(int I=VolumeCount;I<Volumes.Num();++I)Volumes[I]->SetVisibility(false);
}

void UCombatEffectsComponent::UpdateBlasts(TConstArrayView<FCombatBlast> Blasts,float Now,const FVector& Wind)
{
    CSV_SCOPED_TIMING_STAT_GLOBAL(ExplosionUpdate);
    RenderPressureFronts(Blasts,Now);
    RenderImpacts(Blasts,Now,Wind);
    RenderImpactLights(Blasts,Now);
}

void UCombatEffectsComponent::RenderImpactLights(TConstArrayView<FCombatBlast> Blasts,float Now)
{
    int32 LightCount=0;
    for(const auto& B:Blasts)
    {
        const float Age=Now-B.Born;
        const float FlameAge=Age/UCombatBlastVolume::HotPhaseDurationScale;
        constexpr float AmberLifetime=.20f;
        if(Age<0.f || FlameAge>=AmberLifetime || LightCount>=MaxVisibleBlasts)continue;
        if(!Flashes.IsValidIndex(LightCount))
        {
            auto* Light=NewObject<UPointLightComponent>(GetOwner());
            // A flash must never allocate six shadow views for the whole set of field instances.
            Light->SetCastShadows(false);
            Light->SetLightFunctionFadeDistance(100000.f);
            Light->SetLightFunctionDisabledBrightness(0.f);
            Light->SetLightColor(FLinearColor(1.f,.38f,.102f));
            Light->SetAttenuationRadius(850.f);
            Light->RegisterComponent();
            Flashes.Add(Light);
            FlashMasks.Add(nullptr);
        }
        const int32 Slot=LightCount++;
        auto* Flash=Flashes[Slot].Get();
        const bool Large=B.Kind==ECombatPayload::RPG;
        // Keep the front of the struck wall lit. Clip direct light behind the
        // contact plane, without masking open-air bursts or ground impacts.
        const bool Wall=B.Ground==EImpactGround::Dressing ||
            (B.Ground==EImpactGround::None && B.Normal.Z<.47 && !B.Normal.IsNearlyZero());
        UMaterialInstanceDynamic* Mask=nullptr;
        if(Wall && ImpactFlashMask)
        {
            if(!FlashMasks[Slot])FlashMasks[Slot]=UMaterialInstanceDynamic::Create(ImpactFlashMask,this);
            Mask=FlashMasks[Slot].Get();
            Mask->SetVectorParameterValue(TEXT("ContactPoint"),FLinearColor(B.Origin));
            Mask->SetVectorParameterValue(TEXT("ContactNormal"),FLinearColor(B.Normal.GetSafeNormal()));
        }
        Flash->SetLightFunctionMaterial(Mask);
        Flash->SetVisibility(true);
        Flash->SetSourceRadius(Large?38.f:23.f);
        // The initial flash illuminates the surroundings before cooling to
        // amber. Limit the light in space as well as in time.
        const float Hot=1.f-FMath::SmoothStep(.032f,.096f,Age);
        Flash->SetWorldLocation(B.Origin+B.Normal*(Large?97.:61.));
        Flash->SetLightColor(FMath::Lerp(FLinearColor(1.f,.31f,.059f),FLinearColor(1.f,.875f,.66f),Hot));
        Flash->SetAttenuationRadius((Large?1050.f:611.f)*(bUseHighCostBlast?1.f+.74f*Hot:.61f+.17f*Hot));
        Flash->SetIntensity((bUseHighCostBlast?1.f:.046f)*(Large?1.f:.37f)*(43500000.f*Hot*Hot+
            1630000.f*FMath::Exp(-FlameAge*22.f)*(1.f-FlameAge/AmberLifetime)));
    }
    for(int I=LightCount;I<Flashes.Num();++I)Flashes[I]->SetVisibility(false);
}

void UCombatEffectsComponent::Reset()
{
    ImpactSequence=0;
    ResetGunEffects();
    StructuralDust.Reset();
    for(auto& Sphere:WaveShells)Sphere->SetVisibility(false);
    for(auto& Voice:Voices)if(Voice.IsValid())Voice->Stop();
    Voices.Reset();
    for(auto& Mesh:Bodies)Mesh->SetVisibility(false);
    for(auto& Mesh:Volumes)Mesh->SetVisibility(false);
    for(auto& Mesh:Plumes)Mesh->SetVisibility(false);
    for(auto& Light:Flashes)Light->SetVisibility(false);
    for(auto& Slot:ImpactVolumes)Slot->ReleaseBlast();
}


void UCombatEffectsComponent::RenderFlow(const ACombatBattleSimulation& Sim,float Now)
{
    int32 Used=0;
    const FVector Wind=Sim.Wind;
    const auto Draw=[&](int32 Mode,const FVector& Origin,const FVector& Axis,const FVector& Extent,
                        float Age,float Density,float Seed=0.f,float HalfLength=0.f,float TrailLength=0.f,
                        float ImpactAge=0.f)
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
        M->SetScalarParameterValue(TEXT("ImpactAge"),ImpactAge);
    };

    for(const auto& P:Sim.Projectiles)
    {
        if(!P.IsRocket())continue;
        const FVector Dir=P.Velocity.GetSafeNormal();
        const float Age=Now-P.Release;
        const float Length=89.f+9.f*FMath::Sin(91.f*Age)+7.f*FMath::Cos(127.f*Age);
        Draw(3,P.DisplayPoint(Sim.ProjectileAlpha())-Dir*(24.+Length*.94),-Dir,
            FVector(Length,22.,22.),Age,2.25f);
    }
    for(const auto& W:Sim.RocketWake)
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
        for(const auto& P:Sim.Projectiles)
        {
            if(!P.IsRocket() || P.Start!=W.A || P.Release!=W.Born)continue;
            Tip=P.DisplayPoint(Sim.ProjectileAlpha());
            break;
        }
        const double Total=FVector::Distance(W.A,Tip);
        float ImpactAge=0.f;
        if(Now>W.Until && Sim.Blasts.ContainsByPredicate([&](const FCombatBlast& B)
            {return B.Born==W.Until && B.Origin.Equals(W.B,1.);}))
            ImpactAge=Now-W.Until;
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
            Draw(1,Mid,Dir,FVector((Half+16.)*1.39,Width,Width),T,Fade*1.38f,Along,Half,Total,ImpactAge);
        }
    }

    for(int I=Used;I<Plumes.Num();++I)Plumes[I]->SetVisibility(false);
}
