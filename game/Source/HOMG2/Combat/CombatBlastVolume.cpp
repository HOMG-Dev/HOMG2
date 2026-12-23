#include "Combat/CombatBlastVolume.h"

#include "Combat/CombatBattle.h"
#include "Combat/CombatEffectsComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/DecalComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "ImpactVolume.h"
#include "Materials/MaterialInstanceDynamic.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
FImpactDomain Domain(FIntVector Cells,const FImpactEnvironment& Env,float Age)
{
    const float Scale=Env.Scale;
    // Preserve cell size during the launch, then open headroom and leave
    // room for the slower ground dust. Backtracing stays in metres.
    const float LaunchWidth=9.2f+7.35f*(1.f-FMath::Exp(-10.5f*Age));
    const float Width=Scale*(LaunchWidth+4.4f*FMath::SmoothStep(.32f,2.8f,Age))+Age*.88f;
    const float Cell=Width/Cells.X;
    const FVector3f Center=Env.Wind*(Age*(.46f+.24f*FMath::SmoothStep(0.f,15.f,Age)));
    return {FVector3f(Center.X-Width*.5f,Center.Y-Width*.5f,-1.1f-Cell*2.f),Cell};
}

FLinearColor VectorColor(FVector3f V){return FLinearColor(V.X,V.Y,V.Z,1.f);}

struct FImpactGridBudget
{
    FIntVector Cells;
    const TCHAR* Tier;
};

FImpactGridBudget GridForViewDistance(bool Large,float DistanceCm)
{
    // At these distances the smoke occupies fewer screen pixels, so reducing
    // the voxel count preserves its silhouette while lowering both the GPU
    // solver workload and the three persistent 3D textures per impact.
    if(DistanceCm>=60000.f)
        return {Large?FIntVector(56,56,48):FIntVector(40,40,36),TEXT("Far")};
    if(DistanceCm>=30000.f)
        return {Large?FIntVector(72,72,60):FIntVector(48,48,42),TEXT("Mid")};
    return {Large?FIntVector(96,96,80):FIntVector(64,64,56),TEXT("Near")};
}

FImpactGridBudget GridForCurrentViewDistance(bool Large,float DistanceCm,FIntVector Current)
{
    const FIntVector Near=Large?FIntVector(96,96,80):FIntVector(64,64,56);
    const FIntVector Mid=Large?FIntVector(72,72,60):FIntVector(48,48,42);
    const FIntVector Far=Large?FIntVector(56,56,48):FIntVector(40,40,36);
    if(Current==Near)
        return DistanceCm>=63000.f?FImpactGridBudget{Far,TEXT("Far")}:
            DistanceCm>=31000.f?FImpactGridBudget{Mid,TEXT("Mid")}:
                FImpactGridBudget{Near,TEXT("Near")};
    if(Current==Mid)
        return DistanceCm<27000.f?FImpactGridBudget{Near,TEXT("Near")}:
            DistanceCm>=63000.f?FImpactGridBudget{Far,TEXT("Far")}:
                FImpactGridBudget{Mid,TEXT("Mid")};
    if(Current==Far)
        return DistanceCm<27000.f?FImpactGridBudget{Near,TEXT("Near")}:
            DistanceCm<57000.f?FImpactGridBudget{Mid,TEXT("Mid")}:
                FImpactGridBudget{Far,TEXT("Far")};
    return GridForViewDistance(Large,DistanceCm);
}

bool IsGridPromotion(FIntVector Current,FIntVector Desired)
{
    return Desired.X>=Current.X && Desired.Y>=Current.Y && Desired.Z>=Current.Z && Desired!=Current;
}

float DistanceToView(UWorld* World,const FVector& Origin)
{
    if(!World)return 0.f;
    APlayerController* Controller=World->GetFirstPlayerController();
    if(!Controller)return 0.f; // Keep full detail when no player view is available.
    FVector ViewLocation;
    FRotator ViewRotation;
    Controller->GetPlayerViewPoint(ViewLocation,ViewRotation);
    return FVector::Distance(ViewLocation,Origin);
}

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

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatImpactSmokeLODTest,"HOMG2.FX.ImpactSmokeLOD",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FCombatImpactSmokeLODTest::RunTest(const FString& Parameters)
{
    const auto Check=[this](bool Large,float Distance,FIntVector Expected,const TCHAR* Label)
    {
        const FIntVector Actual=GridForViewDistance(Large,Distance).Cells;
        TestTrue(Label,Actual==Expected);
    };
    Check(true,29999.f,FIntVector(96,96,80),TEXT("RPG close retains full grid"));
    Check(true,30000.f,FIntVector(72,72,60),TEXT("RPG mid selects medium grid"));
    Check(true,60000.f,FIntVector(56,56,48),TEXT("RPG far selects low grid"));
    TestTrue(TEXT("RPG near grid leaves a gap before the mid-tier transition"),
        GridForCurrentViewDistance(true,30500.f,FIntVector(96,96,80)).Cells==FIntVector(96,96,80));
    TestTrue(TEXT("RPG near grid moves to mid beyond the first threshold"),
        GridForCurrentViewDistance(true,31000.f,FIntVector(96,96,80)).Cells==FIntVector(72,72,60));
    TestTrue(TEXT("RPG mid grid needs to return below its hysteresis band to promote"),
        GridForCurrentViewDistance(true,27500.f,FIntVector(72,72,60)).Cells==FIntVector(72,72,60));
    TestTrue(TEXT("RPG mid grid promotes near below the lower threshold"),
        GridForCurrentViewDistance(true,26900.f,FIntVector(72,72,60)).Cells==FIntVector(96,96,80));
    TestTrue(TEXT("RPG mid grid waits before demoting to far"),
        GridForCurrentViewDistance(true,62000.f,FIntVector(72,72,60)).Cells==FIntVector(72,72,60));
    TestTrue(TEXT("RPG mid grid demotes to far above the upper threshold"),
        GridForCurrentViewDistance(true,63000.f,FIntVector(72,72,60)).Cells==FIntVector(56,56,48));
    TestTrue(TEXT("RPG far grid waits before promoting to mid"),
        GridForCurrentViewDistance(true,57500.f,FIntVector(56,56,48)).Cells==FIntVector(56,56,48));
    TestTrue(TEXT("RPG far grid promotes to mid below the upper threshold"),
        GridForCurrentViewDistance(true,56900.f,FIntVector(56,56,48)).Cells==FIntVector(72,72,60));
    TestTrue(TEXT("RPG promotes the live grid after a far camera approaches"),
        IsGridPromotion(FIntVector(56,56,48),FIntVector(72,72,60)));
    TestTrue(TEXT("RPG can promote directly from far to close"),
        IsGridPromotion(FIntVector(56,56,48),FIntVector(96,96,80)));
    TestTrue(TEXT("RPG near grid can demote when the camera pulls past the far threshold"),
        GridForCurrentViewDistance(true,63000.f,FIntVector(96,96,80)).Cells==FIntVector(56,56,48));
    Check(false,29999.f,FIntVector(64,64,56),TEXT("Fragment close retains full grid"));
    Check(false,30000.f,FIntVector(48,48,42),TEXT("Fragment mid selects medium grid"));
    Check(false,60000.f,FIntVector(40,40,36),TEXT("Fragment far selects low grid"));
    TestTrue(TEXT("Fragment promotes the live grid after a far camera approaches"),
        IsGridPromotion(FIntVector(40,40,36),FIntVector(48,48,42)));
    return true;
}
#endif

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
    Sprays.Reset();
}

void UCombatBlastVolume::ReleaseResampleSources()
{
    if(!bGridResamplePending || !GridResampleFence.IsFenceComplete())return;
    RetiredAir=nullptr;
    RetiredMedium=nullptr;
    RetiredFlowLight=nullptr;
    bGridResamplePending=false;
}

void UCombatBlastVolume::UpdateGridForView(float DistanceCm)
{
    if(!Scene || IsFree())return;
    ReleaseResampleSources();
    const bool Large=Scene->Scale>.8f;
    const FImpactGridBudget Desired=GridForCurrentViewDistance(Large,DistanceCm,Grid);
    if(Grid==Desired.Cells || bGridResamplePending)return;

    const FIntVector PreviousSize=Grid;
    const FImpactDomain PreviousDomain=Domain(PreviousSize,*Scene,Integrated);
    const FImpactDomain NextDomain=Domain(Desired.Cells,*Scene,Integrated);
    auto* NextAir=CreateGrid(this,Desired.Cells);
    auto* NextMedium=CreateGrid(this,Desired.Cells);
    auto* NextFlow=CreateGrid(this,Desired.Cells);
    if(!ImpactVolume::Resample(Air,Medium,FlowLight,NextAir,NextMedium,NextFlow,PreviousDomain,NextDomain))
    {
        NextAir->MarkAsGarbage();
        NextMedium->MarkAsGarbage();
        NextFlow->MarkAsGarbage();
        return;
    }
    RetiredAir=Air;
    RetiredMedium=Medium;
    RetiredFlowLight=FlowLight;
    Air=NextAir;
    Medium=NextMedium;
    FlowLight=NextFlow;
    Grid=Desired.Cells;
    Display->SetTextureParameterValue(TEXT("FlowLight"),FlowLight);
    Display->SetTextureParameterValue(TEXT("Velocity"),Air);
    Display->SetTextureParameterValue(TEXT("Gas"),Medium);
    GridResampleFence.BeginFence();
    bGridResamplePending=true;
    const double PersistentMiB=double(Grid.X)*Grid.Y*Grid.Z*3.*8./(1024.*1024.);
    UE_LOG(LogCombat,Display,TEXT("SmokeGrid adjusted from=%dx%dx%d to=%s view=%.0fm cells=%dx%dx%d persistent~%.2fMiB"),
        PreviousSize.X,PreviousSize.Y,PreviousSize.Z,Desired.Tier,DistanceCm*.01,Grid.X,Grid.Y,Grid.Z,PersistentMiB);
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

void UCombatBlastVolume::ActivateBlast(const FCombatBlast& B,FVector Wind,UTexture2D* GroundColour,float GroundSpan,
    FVector2f SmokeShape,float SootDensity)
{
    const bool Large=B.Kind==ECombatPayload::RPG;
    const float ViewDistance=DistanceToView(GetWorld(),B.Origin);
    const FImpactGridBudget Budget=GridForViewDistance(Large,ViewDistance);
    const FIntVector Desired=Budget.Cells;
    if(bGridResamplePending && Grid!=Desired)GridResampleFence.Wait();
    ReleaseResampleSources();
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
    Scene->SmokeShape=SmokeShape;
    Scene->Wind=FVector3f(Wind*.01);
    Scene->Normal=FVector3f(B.Normal.GetSafeNormal());
    const bool Soil=B.Ground==EImpactGround::Soil;
    const bool Paved=B.Ground==EImpactGround::Pavement;
    Scene->Dust=(Large?1.f:1.21f)*(Soil?1.27f:Paved?.95f:.84f);
    const bool SampleMap=Soil && GroundColour && GroundSpan>0 &&
        FMath::Max(FMath::Abs(Origin.X),FMath::Abs(Origin.Y))<.5*GroundSpan;
    if(SampleMap)Display->SetTextureParameterValue(TEXT("Terrain"),GroundColour);
    Display->SetVectorParameterValue(TEXT("GroundSample"),SampleMap?
        FLinearColor(.5+Origin.X/GroundSpan,.5+Origin.Y/GroundSpan,1.f):FLinearColor(.5f,.5f,0.f));
    Display->SetScalarParameterValue(TEXT("SurfaceKind"),float(B.Ground));
    Display->SetScalarParameterValue(TEXT("SootDensityScale"),SootDensity);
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
    LaunchSprays(B);
    Scatter(B);
    Ignite(B);
    Display->SetVectorParameterValue(TEXT("Sun"),VectorColor(Scene->ToSun));
    Display->SetVectorParameterValue(TEXT("Drift"),VectorColor(Scene->Wind));
    Display->SetScalarParameterValue(TEXT("Seed"),Scene->Seed);
    Display->SetScalarParameterValue(TEXT("SizeFactor"),Scene->Scale);
    SetVisibility(true);
    const double PersistentMiB=double(Grid.X)*Grid.Y*Grid.Z*3.*8./(1024.*1024.);
    UE_LOG(LogCombat,Display,TEXT("SmokeGrid tier=%s view=%.0fm cells=%dx%dx%d persistent~%.2fMiB life=%.1f origin=%s"),
        Budget.Tier,ViewDistance*.01,Grid.X,Grid.Y,Grid.Z,PersistentMiB,Lifetime,*Origin.ToString());
}

void UCombatBlastVolume::Simulate(float Age)
{
    if(!Scene || IsFree())return;
    UpdateGridForView(DistanceToView(GetWorld(),Origin));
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
        auto& Step=Steps.Add_GetRef({Old,Domain(Grid,*Scene,Integrated),Integrated,Dt,{}});
        if(Integrated<2.1f)SampleSprays(Step);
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
    constexpr float Samples[]={.05f,.11f,.18f,.30f,.5f,.75f,1.f,1.25f,1.5f,1.75f,2.f,4.f,6.f,10.f,14.f,18.f,22.f,26.f,30.f,35.f,40.f,41.8f};
    if(Inspect && ProbeStep<UE_ARRAY_COUNT(Samples) && Age>=Samples[ProbeStep])
    {
        ImpactVolume::Probe(Medium,Air,Box,Age,Fade,Born,Scene->Scale);
        if(Age<=2.1f)
        {
            int32 Thrown=0,Descending=0,Contacts=0;
            double LandingRadius=0.;
            for(const auto& Chip:Chips)
            {
                if(Chip.Kick.IsNearlyZero())continue;
                ++Thrown;
                if(Chip.FirstContact>=0.f)
                {
                    ++Contacts;
                    LandingRadius=FMath::Max(LandingRadius,FVector::Dist2D(Chip.Contact,Origin)*.01);
                }
                else if(Chip.V.Z+Chip.Kick.Z*Chip.Resistance*FMath::Exp(-Chip.Resistance*(GritTime-Chip.Delay))<0.)
                    ++Descending;
            }
            UE_LOG(LogCombat,Display,TEXT("ImpactDebris t=%.2f born=%.4f launched=%d descending=%d contacts=%d radius=%.2f"),
                Age,Born,Thrown,Descending,Contacts,LandingRadius);
        }
        ++ProbeStep;
    }
#endif
}

void UCombatEffectsComponent::BeginPlay()
{
    Super::BeginPlay();
    if(!ImpactVolume::Available() || !ImpactMaterial || !ImpactBox)return;
#if WITH_EDITOR
    // The preview and PIE start with all effect meshes hidden. Request the
    // shaders during deployment so a cold first hit still shows its launch.
    for(auto* Material:{ImpactMaterial.Get(),FlowMaterial.Get(),RefractionMaterial.Get(),CloudMaterial.Get(),
        PowderMaterial.Get(),GlintMaterial.Get(),FleckMaterial.Get(),StrikeMaterial.Get()})
        if(Material && !Material->IsComplete())Material->CacheShaders(EMaterialShaderPrecompileMode::Background);
#endif
    ImpactEddies=CreateGrid(this,FIntVector(96,96,96));
    ImpactVolume::BuildEddies(ImpactEddies);
    PrimeGunEffects();
#if WITH_EDITOR
    if(FParse::Param(FCommandLine::Get(),TEXT("BlastInspect")))ImpactVolume::ProbeEddies(ImpactEddies);
#endif
    auto* Volume=NewObject<UCombatBlastVolume>(GetOwner());
    Volume->Prime(ImpactMaterial,ImpactBox,ImpactEddies);
    Volume->RegisterComponent();
    ImpactVolumes.Add(Volume);
}

void UCombatEffectsComponent::RenderImpacts(TConstArrayView<FCombatBlast> Blasts,float Now,const FVector& Wind)
{
    if(!ImpactEddies)return;
    for(auto& Slot:ImpactVolumes)
    {
        if(Slot->IsFree())continue;
        if(!Blasts.ContainsByPredicate([&](const auto& B){return Slot->Matches(B) && Now-B.Born<B.Lifetime();}))
            Slot->ReleaseBlast();
    }
    for(const auto& B:Blasts)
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
            (*Current)->ActivateBlast(B,Wind,GroundColour,GroundSpan,BlastSmokeShape,BlastSootDensity);
        }
        (*Current)->Simulate(Age);
    }
}
