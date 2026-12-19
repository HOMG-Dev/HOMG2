#include "Combat/CombatEffectsComponent.h"

#include "Combat/CombatBattle.h"
#include "Components/AudioComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "UObject/ConstructorHelpers.h"

UCombatEffectsComponent::UCombatEffectsComponent()
{
    PrimaryComponentTick.bCanEverTick=false;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(TEXT("/Game/Combat/Support/M_FieldSmoke"));
    Shell=Sphere.Object;
    CloudMaterial=Material.Object;
    for(const TCHAR* Key:{TEXT("SM_Frag"),TEXT("SM_ScreenCanister"),TEXT("SM_LauncherRound")})
    {
        ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(*(FString(TEXT("/Game/Combat/Support/"))+Key));
        Models.Add(Mesh.Object);
    }
    for(const TCHAR* Key:{TEXT("SW_Toss"),TEXT("SW_Launch"),TEXT("SW_Screen"),TEXT("SW_Blast")})
    {
        ConstructorHelpers::FObjectFinder<USoundBase> Sound(*(FString(TEXT("/Game/Combat/Support/"))+Key));
        Reports.Add(Sound.Object);
    }
    Spatial=CreateDefaultSubobject<USoundAttenuation>(TEXT("SupportAttenuation"));
    Spatial->Attenuation.bSpatialize=true;
    Spatial->Attenuation.bAttenuate=false;
}

void UCombatEffectsComponent::Report(ECombatPayload Kind,FVector Position,bool bImpact)
{
    auto* PC=GetWorld()->GetFirstPlayerController();
    if(!PC)return;
    const int32 Index=bImpact?(Kind==ECombatPayload::Smoke?2:3):(Kind==ECombatPayload::Launcher?1:0);
    FVector Eye;FRotator View;
    PC->GetPlayerViewPoint(Eye,View);
    const float BaseGain[]={.46f,1.05f,.81f,1.56f};
    const float Gain=BaseGain[Index]/(1.f+FVector::Distance(Eye,Position)*.000064);
    Voices.RemoveAll([](const auto& V){return !V.IsValid() || !V->IsPlaying();});
    if(auto* Sound=UGameplayStatics::SpawnSoundAtLocation(this,Reports[Index],Position,FRotator::ZeroRotator,
       Gain,1.f,0.f,Spatial))Voices.Add(Sound);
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

void UCombatEffectsComponent::Update(const ACombatBattleSimulation& Sim)
{
    const float Now=Sim.Time;
    int32 MeshCount=0,VolumeCount=0,LightCount=0;
    for(const auto& P:Sim.Projectiles)
    {
        auto* Mesh=Acquire(Bodies,MeshCount++);
        Mesh->SetStaticMesh(Models[int32(P.Kind)]);
        const float T=FMath::Clamp((Now-P.Release)/P.Flight,0.f,1.f);
        const FRotator Spin(840.f*T,300.f*T,45.f);
        const FRotator Aim=FRotationMatrix::MakeFromZ(P.At(T+.01f)-P.At(T-.01f)).Rotator();
        Mesh->SetWorldLocationAndRotation(P.VisualAt(T),P.Kind==ECombatPayload::Launcher?Aim:Spin);
    }
    for(const auto& C:Sim.Smoke)
    {
        auto* Can=Acquire(Bodies,MeshCount++);
        Can->SetStaticMesh(Models[int32(ECombatPayload::Smoke)]);
        Can->SetWorldLocationAndRotation(C.Origin-FVector(0,0,6.),FRotator(2.,12.,86.));
        Volume(VolumeCount++,C.Center(Now),C.Extent(Now),Now-C.Born,C.Density(Now),false);
    }
    for(const auto& B:Sim.Blasts)
    {
        const float Age=Now-B.Born;
        const float Radius=62.f+192.f*(1.f-FMath::Exp(-Age*5.3f))+Age*38.f;
        Volume(VolumeCount++,B.Origin+FVector(0,0,30.+Age*123.),
            FVector(1.,1.,.93+Age*.18)*Radius,Age,1.f-FMath::SmoothStep(.17f,B.Lifetime,Age),true);
        if(Age>=.26f)continue;
        if(!Flashes.IsValidIndex(LightCount))
        {
            auto* Light=NewObject<UPointLightComponent>(GetOwner());
            Light->SetCastShadows(false);
            Light->SetLightColor(FLinearColor(1.f,.38f,.102f));
            Light->SetAttenuationRadius(850.f);
            Light->RegisterComponent();
            Flashes.Add(Light);
        }
        auto* Flash=Flashes[LightCount++].Get();
        Flash->SetVisibility(true);
        Flash->SetWorldLocation(B.Origin+FVector(0,0,100.));
        Flash->SetIntensity(1280000.f*FMath::Square(1.f-Age/.26f));
    }
    for(int I=MeshCount;I<Bodies.Num();++I)Bodies[I]->SetVisibility(false);
    for(int I=VolumeCount;I<Volumes.Num();++I)Volumes[I]->SetVisibility(false);
    for(int I=LightCount;I<Flashes.Num();++I)Flashes[I]->SetVisibility(false);
}

void UCombatEffectsComponent::Reset()
{
    for(auto& Voice:Voices)if(Voice.IsValid())Voice->Stop();
    Voices.Reset();
    for(auto& Mesh:Bodies)Mesh->SetVisibility(false);
    for(auto& Mesh:Volumes)Mesh->SetVisibility(false);
    for(auto& Light:Flashes)Light->SetVisibility(false);
}
