#include "Combat/CombatBlastVolume.h"

#include "Combat/CombatBattle.h"
#include "Combat/CombatEffectsComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/DecalComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/DirectionalLight.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "ImpactVolume.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
FImpactDomain Domain(FIntVector Cells,const FImpactEnvironment& Env,float Age)
{
    const float Scale=Env.Scale;
    const float Width=Scale*(9.2f+5.5f*(1.f-FMath::Exp(-2.2f*Age)))+Age*.75f;
    const float Cell=Width/Cells.X;
    const FVector3f Center=Env.Wind*(Age*(.46f+.24f*FMath::SmoothStep(0.f,15.f,Age)));
    return {FVector3f(Center.X-Width*.5f,Center.Y-Width*.5f,-1.1f-Cell*2.f),Cell};
}

FLinearColor VectorColor(FVector3f V){return FLinearColor(V.X,V.Y,V.Z,1.f);}

UTextureRenderTargetVolume* CreateGrid(UObject* Outer,FIntVector Size)
{
    auto* Grid=NewObject<UTextureRenderTargetVolume>(Outer);
    Grid->ClearColor=FLinearColor::Transparent;
    Grid->bSupportsUAV=true;
    Grid->bForceLinearGamma=true;
    Grid->Filter=TF_Bilinear;
    Grid->Init(Size.X,Size.Y,Size.Z,PF_FloatRGBA);
    Grid->UpdateResourceImmediate(false);
    return Grid;
}

void SampleTerrain(UWorld* World,FImpactEnvironment& Scene,const FVector& Origin)
{
    // The grid is local to a blast. Cache the neighbourhood once so smoke
    // rolls around nearby parked cars, walls, and the facade across the street.
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ImpactSurfaces),true);
    constexpr int32 N=FImpactEnvironment::Samples;
    Scene.Terrain.SetNumUninitialized(N*N);
    FHitResult Roof;
    const FVector Up(0,0,1);
    const bool Interior=World->LineTraceSingleByChannel(Roof,Origin+Up*15.,Origin+Up*760.,ECC_Visibility,Query);
    const double Top=Interior?FMath::Clamp(Roof.ImpactPoint.Z-Origin.Z-12.,100.,430.):1350.;
    for(int32 Y=0;Y<N;++Y)for(int32 X=0;X<N;++X)
    {
        const FVector Pt=Origin+FVector((X+.5-N*.5)*65.,(Y+.5-N*.5)*65.,0.);
        FHitResult Hit;
        const bool Solid=World->LineTraceSingleByChannel(Hit,Pt+Up*Top,Pt-Up*625.,ECC_Visibility,Query);
        Scene.Terrain[X+Y*N]=Solid?float((Hit.ImpactPoint.Z-Origin.Z)*.01):-.12f;
    }
}
}

UCombatBlastVolume::UCombatBlastVolume()
{
    PrimaryComponentTick.bCanEverTick=false;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Chip(TEXT("/Game/Combat/Support/SM_ImpactChip"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Surface(TEXT("/Game/Combat/Support/M_ImpactChip"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Mark(TEXT("/Game/Combat/Support/M_ImpactResidue"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Hot(TEXT("/Game/Combat/Support/M_ImpactSpark"));
    SparkModel=Sphere.Object;
    SparkSurface=Hot.Object;
    ChipModel=Chip.Object;
    ChipSurface=Surface.Object;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Paving(TEXT("/Game/Combat/Support/M_PavingChip"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Soil(TEXT("/Game/Combat/Support/M_DirtClod"));
    PavingSurface=Paving.Object;
    DirtSurface=Soil.Object;
    ResidueMaterial=Mark.Object;
    SetMobility(EComponentMobility::Movable);
    SetCanEverAffectNavigation(false);
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetGenerateOverlapEvents(false);
    SetCastShadow(false);
    SetVisibleInRayTracing(false);
}

bool UCombatBlastVolume::Matches(const FCombatBlast& B) const
{
    return Born==B.Born && Origin==B.Origin;
}

void UCombatBlastVolume::ReleaseBlast()
{
    Born=-1.f;
    SetVisibility(false);
    if(Grit)Grit->SetVisibility(false);
    if(Sparks)Sparks->SetVisibility(false);
    Embers.Reset();
    if(Residue)Residue->SetVisibility(false);
    Chips.Reset();
}

void UCombatBlastVolume::Prime(UMaterialInterface* Material,UStaticMesh* Shell,UTextureRenderTargetVolume* Eddies)
{
    if(Display)return;
    PrimeSparks();
    SetStaticMesh(Shell);
    Display=CreateDynamicMaterialInstance(0,Material);
    if(Display)
    {
        Display->SetScalarParameterValue(TEXT("Fade"),0.f);
        Display->SetScalarParameterValue(TEXT("HotPhaseDurationScale"),HotPhaseDurationScale);
        Display->SetTextureParameterValue(TEXT("Eddies"),Eddies);
        Display->SetScalarParameterValue(TEXT("EddyTexel"),1.f/Eddies->SizeX);
    }
    // Warm the decal shader while hidden. A late-created decal can otherwise
    // show the default opaque rectangle during async pipeline compilation.
    if(ResidueMaterial)
    {
        Residue=NewObject<UDecalComponent>(GetOwner());
        Residue->SetDecalMaterial(ResidueMaterial);
        Residue->SetFadeScreenSize(0.f);
        Residue->SetSortOrder(-1);
        Residue->SetVisibility(false);
        Residue->RegisterComponent();
        Stain=Residue->CreateDynamicMaterialInstance();
        if(Stain)Stain->SetScalarParameterValue(TEXT("Strength"),0.f);
    }
    SetVisibility(false);
}

void UCombatBlastVolume::ActivateBlast(const FCombatBlast& B,FVector Wind)
{
    const bool Large=B.Kind==ECombatPayload::RPG;
    const FIntVector Desired=Large?FIntVector(96,96,80):FIntVector(64,64,56);
#if WITH_EDITOR
    ProbeStep=0;
#endif
    if(!Display)return;
    if(Grid!=Desired)
    {
        Grid=Desired;
        Air=CreateGrid(this,Grid);
        Medium=CreateGrid(this,Grid);
        FlowLight=CreateGrid(this,Grid);
        Display->SetTextureParameterValue(TEXT("FlowLight"),FlowLight);
        Display->SetTextureParameterValue(TEXT("Velocity"),Air);
        Display->SetTextureParameterValue(TEXT("Gas"),Medium);
    }
    Scene=MakeShared<FImpactEnvironment>();
    Origin=B.Origin;
    Born=B.Born;
    Integrated=0.f;
    Lifetime=B.Lifetime();
    Scene->Seed=FMath::Fmod(float(Origin.X*.021+Origin.Y*.0073+Born*2.9),157.f);
    Scene->Scale=Large?1.f:.58f;
    Scene->Wind=FVector3f(Wind*.01);
    Scene->Normal=FVector3f(B.Normal.GetSafeNormal());
    Scene->Dust=Large?1.f:1.25f;
    Scene->ToSun=FVector3f(.85f,.21f,.48f);
    for(TActorIterator<ADirectionalLight> It(GetWorld());It;++It)
    {
        if(It->IsHidden())continue;
        Scene->ToSun=FVector3f(-It->GetActorForwardVector());
        break;
    }
    const double SamplingStart=FPlatformTime::Seconds();
    SampleTerrain(GetWorld(),*Scene,Origin);
    UE_LOG(LogCombat,Verbose,TEXT("Impact surfaces %.3f ms"),(FPlatformTime::Seconds()-SamplingStart)*1000.);
    Scatter(B);
    Ignite(B);
    Display->SetVectorParameterValue(TEXT("Sun"),VectorColor(Scene->ToSun));
    Display->SetVectorParameterValue(TEXT("Drift"),VectorColor(Scene->Wind));
    Display->SetScalarParameterValue(TEXT("Seed"),Scene->Seed);
    Display->SetScalarParameterValue(TEXT("SizeFactor"),Scene->Scale);
    SetVisibility(true);
    UE_LOG(LogCombat,Verbose,TEXT("SmokeGrid %dx%dx%d life=%.1f origin=%s"),Grid.X,Grid.Y,Grid.Z,Lifetime,*Origin.ToString());
}

void UCombatBlastVolume::Simulate(float Age)
{
    if(!Scene || IsFree())return;
    UpdateChips(Age);
    UpdateSparks(Age);
    // Resolve early jets at 60 Hz. Cooler, slow gas can take longer steps.
    // Update in simulation time only, including after a round-ending impact.
    const bool Reset=Integrated==0.f;
    TArray<FImpactStep> Steps;
    // A subframe contact must still be visible on the first displayed frame.
    const float Target=FMath::Max(Age,1.f/30.f);
    while(Steps.Num()<6)
    {
        const float Dt=Integrated<.48f?1.f/60.f:Integrated<4.f?1.f/30.f:Integrated<12.f?1.f/18.f:1.f/12.f;
        if(Integrated+Dt>Target+.0001f)break;
        const FImpactDomain Old=Domain(Grid,*Scene,Integrated);
        Integrated+=Dt;
        Steps.Add({Old,Domain(Grid,*Scene,Integrated),Integrated,Dt});
    }
    if(!Steps.IsEmpty())ImpactVolume::Advance(Air,Medium,FlowLight,*Scene,MoveTemp(Steps),Reset);
    const auto Box=Domain(Grid,*Scene,Integrated);
    const FVector3f Extent=FVector3f(Grid)*(.5f*Box.Cell);
    const FVector3f Center=Box.Low+Extent;
    SetWorldLocation(Origin+FVector(Center)*100.);
    SetWorldScale3D(FVector(Extent)*2.);
    Display->SetVectorParameterValue(TEXT("Extent"),VectorColor(Extent));
    Display->SetVectorParameterValue(TEXT("Source"),VectorColor(-Center));
    Display->SetScalarParameterValue(TEXT("Age"),Age);
    Display->SetScalarParameterValue(TEXT("SinceStep"),FMath::Clamp(Age-Integrated,0.f,1.f/12.f));
    Display->SetScalarParameterValue(TEXT("Cell"),Box.Cell);
    const float Fade=1.f-FMath::SmoothStep(Lifetime*.5f,Lifetime,Age);
    Display->SetScalarParameterValue(TEXT("Fade"),Fade);
#if WITH_EDITOR
    static const bool Inspect=FParse::Param(FCommandLine::Get(),TEXT("BlastInspect"));
    constexpr float Samples[]={.05f,.18f,.5f,1.f,2.f,4.f,6.f,10.f,14.f,18.f,22.f,26.f,30.f,35.f,40.f,41.8f};
    if(Inspect && ProbeStep<UE_ARRAY_COUNT(Samples) && Age>=Samples[ProbeStep])
    {
        ImpactVolume::Probe(Medium,Box,Age,Fade);
        ++ProbeStep;
    }
#endif
}

void UCombatEffectsComponent::BeginPlay()
{
    Super::BeginPlay();
    if(!ImpactVolume::Available() || !ImpactMaterial || !ImpactBox)return;
    ImpactEddies=CreateGrid(this,FIntVector(96,96,96));
    ImpactVolume::BuildEddies(ImpactEddies);
#if WITH_EDITOR
    if(FParse::Param(FCommandLine::Get(),TEXT("BlastInspect")))ImpactVolume::ProbeEddies(ImpactEddies);
#endif
    auto* Volume=NewObject<UCombatBlastVolume>(GetOwner());
    Volume->Prime(ImpactMaterial,ImpactBox,ImpactEddies);
    Volume->RegisterComponent();
    ImpactVolumes.Add(Volume);
}

void UCombatEffectsComponent::RenderImpacts(const ACombatBattleSimulation& Sim,float Now)
{
    if(!ImpactEddies)return;
    for(auto& Slot:ImpactVolumes)
    {
        if(Slot->IsFree())continue;
        if(!Sim.Blasts.ContainsByPredicate([&](const auto& B){return Slot->Matches(B) && Now-B.Born<B.Lifetime();}))
            Slot->ReleaseBlast();
    }
    for(const auto& B:Sim.Blasts)
    {
        const float Age=Now-B.Born;
        if(Age>=B.Lifetime())continue;
        auto* Current=ImpactVolumes.FindByPredicate([&](const auto& V){return V->Matches(B);});
        if(!Current)
        {
            Current=ImpactVolumes.FindByPredicate([](const auto& V){return V->IsFree();});
            if(!Current)
            {
                auto* Volume=NewObject<UCombatBlastVolume>(GetOwner());
                Volume->Prime(ImpactMaterial,ImpactBox,ImpactEddies);
                Volume->RegisterComponent();
                Current=&ImpactVolumes.Add_GetRef(Volume);
            }
            (*Current)->ActivateBlast(B,Sim.Wind);
        }
        (*Current)->Simulate(Age);
    }
}
