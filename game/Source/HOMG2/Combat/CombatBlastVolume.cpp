#include "Combat/CombatBlastVolume.h"

#include "Combat/CombatBattle.h"
#include "Combat/CombatEffectsComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "ImpactVolume.h"
#include "Materials/MaterialInstanceDynamic.h"

UCombatBlastVolume::UCombatBlastVolume()
{
    PrimaryComponentTick.bCanEverTick=false;
    SetMobility(EComponentMobility::Movable);
    SetCanEverAffectNavigation(false);
    SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetGenerateOverlapEvents(false);
    SetCastShadow(false);
    SetVisibleInRayTracing(false);
    SetVisibility(false);
}

bool UCombatBlastVolume::Matches(const FCombatBlast& B) const
{
    return ActiveSheet && Hit.Born==B.Born && Hit.Origin==B.Origin && Hit.Kind==B.Kind &&
        Hit.Owner==B.Owner && Hit.StoryStamp==B.StoryStamp;
}

const UCombatBlastVolume* UCombatEffectsComponent::FindActiveBlast(const FCombatBlast& Blast) const
{
    for(const auto& Slot:ImpactVolumes)
        if(Slot && Slot->Matches(Blast))return Slot.Get();
    return nullptr;
}

float UCombatBlastVolume::PlateOpacity(float Age,const FVector& From,const FVector& To) const
{
    if(!ActiveSheet || Age<0.f || Age>=Timing.Duration || ActiveSheet->DirectorOpacity.IsEmpty())return 0.f;
    // Centre the proposed sight line. Match the deck, aspect, foreground clipping
    // and tail of BlastSheet.ush without sampling rendered frames or advancing playback.
    const FVector Ray=To-From;
    const double Length=Ray.Size();
    if(Length<.08)return 0.f;
    const FVector Forward=Ray/Length;
    const FVector Focus(0.,0.,Timing.Span*(ActiveSheet->OriginUV.Y-.5));
    const double Plane=FVector::DotProduct(Focus-From,Forward);
    if(Plane<=.08 || Plane>=Length+.08)return 0.f;
    const FVector Offset=From+Forward*Plane-Focus;
    const FVector Right=FVector::CrossProduct(FVector::UpVector,Forward).GetSafeNormal(UE_SMALL_NUMBER,FVector::RightVector);
    const FVector Up=FVector::CrossProduct(Forward,Right);
    const float U=ActiveSheet->OriginUV.X+FVector::DotProduct(Offset,Right)/(Timing.Span*ActiveSheet->AspectRatio);
    const float V=.5-FVector::DotProduct(Offset,Up)/Timing.Span;
    const float Progress=Timing.Progress(Age);
    float Alpha=ActiveSheet->OpacityAt(Progress,U,V);
    if(Alpha<=0.f)return 0.f;
    const float Dissolve=FMath::SmoothStep(Timing.Tail,1.f,Progress);
    if(Dissolve>.001f)
    {
        const float Cut=2.35f*Dissolve-.375f;
        Alpha*=FMath::SmoothStep(Cut,Cut+.6f,Alpha);
    }
    const float Surface=bWall?FMath::SmoothStep(-.24f,.14f,float(Hit.Normal.GetSafeNormal().Dot(-Forward))):
        FMath::SmoothStep(-.22f,.48f,float(Focus.Z+Offset.Z));
    return Alpha*Surface*FMath::SmoothStep(.08f,.62f,float(Plane))*FMath::SmoothStep(-.08f,.65f,float(Length-Plane));
}

void UCombatBlastVolume::Prime(UMaterialInterface* Material,UStaticMesh* Box,UStaticMesh* Plane,
    UMaterialInterface* Clouds,UMaterialInterface* Stones,UMaterialInterface* Sparks)
{
    SetStaticMesh(Box);
    Display=CreateDynamicMaterialInstance(0,Material);
    const auto Group=[this](UStaticMesh* Model,UMaterialInterface* Surface,int32 Floats)
    {
        auto* Mesh=NewObject<UInstancedStaticMeshComponent>(GetOwner(),NAME_None,RF_Transient);
        Mesh->SetMobility(EComponentMobility::Movable);
        Mesh->SetCanEverAffectNavigation(false);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetGenerateOverlapEvents(false);
        Mesh->SetCastShadow(false);
        Mesh->SetVisibleInRayTracing(false);
        Mesh->SetStaticMesh(Model);
        Mesh->SetMaterial(0,Surface);
        Mesh->NumCustomDataFloats=Floats;
        Mesh->SetVisibility(false);
        Mesh->RegisterComponent();
        return Mesh;
    };
    Puffs=Group(Plane,Clouds,4);
    Chunks=Group(Box,Stones,0);
    Embers=Group(Box,Sparks,0);
    Puffs->SetTranslucentSortPriority(-3);
    Embers->SetTranslucentSortPriority(1);
    Glow=NewObject<UPointLightComponent>(GetOwner(),NAME_None,RF_Transient);
    Glow->SetCastShadows(false);
    Glow->SetVisibility(false);
    Glow->RegisterComponent();
}

void UCombatBlastVolume::ReleaseBlast()
{
    if(!ActiveSheet)return;
    ActiveSheet=nullptr;
    SetVisibility(false);
    Puffs->SetVisibility(false);
    Chunks->SetVisibility(false);
    Embers->SetVisibility(false);
    Glow->SetVisibility(false);
}

void UCombatBlastVolume::ActivateBlast(const FCombatBlast& B,UCombatBlastSheet* Take,
    const FCombatBurstTiming& InTiming,uint32 Seed,const FVector& Sun,const FVector& Wind)
{
    if(!Take || !Display)return;
    Hit=B;
    ActiveSheet=Take;
    Timing=InTiming;
    Take->Bind(*Display);
    bWall=Hit.Ground==EImpactGround::Dressing || (Hit.Ground==EImpactGround::None &&
        !Hit.Normal.IsNearlyZero() && Hit.Normal.Z<.47);
    const float Height=Timing.Span*.35f;
    SetWorldLocation(Hit.Origin+FVector(0.,0.,Height*100.));
    SetWorldScale3D(FVector(Timing.Span*1.85f));
    Display->SetVectorParameterValue(TEXT("Source"),FLinearColor(0,0,-Height));
    Display->SetVectorParameterValue(TEXT("Sun"),FLinearColor(Sun));
    Display->SetVectorParameterValue(TEXT("Contact"),FLinearColor(bWall?Hit.Normal.GetSafeNormal():FVector::UpVector));
    Display->SetScalarParameterValue(TEXT("Wall"),bWall?1.f:0.f);
    Display->SetScalarParameterValue(TEXT("Span"),Timing.Span);
    Display->SetScalarParameterValue(TEXT("Seed"),float(Seed%65521)*.0137f);
    Display->SetScalarParameterValue(TEXT("FlashReach"),Timing.Reach*1.1f);
    Display->SetScalarParameterValue(TEXT("DomeReach"),Timing.Dome);
    Display->SetScalarParameterValue(TEXT("Tail"),Timing.Tail);
    // The point light is the ground reflection. The brief additive core
    // and halo live on the sheet, and are occluded at the source.
    Glow->SetWorldLocation(Hit.Origin+(bWall?Hit.Normal:FVector::UpVector)*(Timing.Reach*20.));
    Glow->SetSourceRadius(Timing.Reach*6.f);
    Glow->SetAttenuationRadius(100.f*FMath::Min(26.f,Timing.Reach*2.5f));
    Glow->SetLightColor(FLinearColor(1.f,.638f,.214f));
    StartEmitters(Seed,Wind);
    UE_LOG(LogCombat,Verbose,TEXT("Impact sheet %s seed=%u span=%.2fm plate=%.3fs life=%.2fs at %s"),
        *Take->GetName(),Seed,Timing.Span,Timing.Duration,Timing.Life,*Hit.Origin.ToString());
}

void UCombatBlastVolume::Simulate(float Age,const FRotator& View)
{
    if(!ActiveSheet)return;
    const bool OnPlate=Age<Timing.Duration;
    SetVisibility(OnPlate);
    if(OnPlate)
    {
        const float Progress=Timing.Progress(Age);
        Display->SetScalarParameterValue(TEXT("Progress"),Progress);
        Display->SetScalarParameterValue(TEXT("FramePos"),ActiveSheet->FrameAt(Progress));
        Display->SetScalarParameterValue(TEXT("Age"),Age);
    }
    const bool Lit=Age<1.8f;
    Glow->SetVisibility(Lit);
    if(Lit)
    {
        const float Flash=FMath::Square(1.f-FMath::Min(1.f,Age/.26f));
        const float Afterglow=.36f*FMath::Square(1.f-Age/1.8f);
        // A large flash has greater reach without illuminating the whole
        // snowfield at the peak intensity of its central glow.
        const float Area=FMath::Square(FMath::Min(Timing.Reach,4.2f));
        Glow->SetIntensity(65000.f*Area*(1.75f*Flash+.46f*Afterglow));
    }
    DrawEmitters(Age,View);
}

void UCombatEffectsComponent::BeginPlay()
{
    Super::BeginPlay();
    const bool Battle=GetOwner()->IsA<ACombatBattleSimulation>();
#if WITH_EDITOR
    for(auto* M:{FlowMaterial.Get(),CloudMaterial.Get(),PowderMaterial.Get(),GlintMaterial.Get(),FleckMaterial.Get(),StrikeMaterial.Get()})
        if(M && !M->IsComplete())M->CacheShaders(EMaterialShaderPrecompileMode::Background);
#endif
    if(!FApp::CanEverRender() || GUsingNullRHI)return;
    if(ImpactVolume::Available())
    {
        // This immutable field belongs to small arms and tactical screens.
        // Explosion playback has no compute, volume-grid or history dependency.
        static TWeakObjectPtr<UTextureRenderTargetVolume> SharedDetail;
        ImpactEddies=SharedDetail.Get();
        if(!ImpactEddies)
        {
            ImpactEddies=NewObject<UTextureRenderTargetVolume>(GetTransientPackage());
            ImpactEddies->ClearColor=FLinearColor::Transparent;
            ImpactEddies->bSupportsUAV=true;
            ImpactEddies->bForceLinearGamma=true;
            ImpactEddies->Filter=TF_Bilinear;
            ImpactEddies->Init(96,96,96,PF_FloatRGBA);
            ImpactEddies->UpdateResourceImmediate(false);
            ImpactVolume::BuildEddies(ImpactEddies);
            SharedDetail=ImpactEddies;
        }
        if(Battle)PrimeGunEffects();
    }
    for(TActorIterator<ADirectionalLight> It(GetWorld());It;++It)
        if(!It->IsHidden()){ScreenSun=-It->GetActorForwardVector();break;}
    PrepareBlastSheets();
    if(UsesBlastSheets() && ImpactBox)CreateImpactVolume();
}

UCombatBlastVolume* UCombatEffectsComponent::CreateImpactVolume()
{
    auto* Slot=NewObject<UCombatBlastVolume>(GetOwner(),NAME_None,RF_Transient);
    Slot->Prime(SheetMaterial,ImpactBox,PuffPlane,PuffMaterial,ChunkMaterial,EmberMaterial);
    Slot->RegisterComponent();
    ImpactVolumes.Add(Slot);
    return Slot;
}

void UCombatEffectsComponent::RenderImpacts(TConstArrayView<FCombatBlast> Blasts,float Now,const FVector& Wind)
{
    if(ImpactVolumes.IsEmpty())return;
    FVector Eye=FVector::ZeroVector;
    FRotator View=FRotator::ZeroRotator;
    if(auto* PC=GetWorld()->GetFirstPlayerController())PC->GetPlayerViewPoint(Eye,View);
    struct FVisibleTake
    {
        const FCombatBlast* Event;
        UCombatBlastSheet* Take;
        FCombatBurstTiming Timing;
        float Age;
    };
    TArray<FVisibleTake,TInlineAllocator<MaxVisibleBlasts>> Visible;
    for(const auto& B:Blasts)
    {
        const float Age=Now-B.Born;
        if(Age<0.f)continue;
        auto* Take=SelectBlastSheet(B);
        if(!Take)continue;
        const auto Timing=FCombatBurstTiming::For(*Take,ExplosionStyle,B.Kind==ECombatPayload::RPG);
        if(Age<Timing.Life)Visible.Add({&B,Take,Timing,Age});
    }
    if(Visible.Num()>MaxVisibleBlasts)
    {
        // A long-lived wisp must never suppress an incoming flash.
        Visible.Sort([&](const FVisibleTake& A,const FVisibleTake& B)
        {
            const int32 TierA=A.Age<.5f?0:A.Age<A.Timing.Duration?1:2;
            const int32 TierB=B.Age<.5f?0:B.Age<B.Timing.Duration?1:2;
            if(TierA!=TierB)return TierA<TierB;
            return FVector::DistSquared(Eye,A.Event->Origin)<FVector::DistSquared(Eye,B.Event->Origin);
        });
        Visible.SetNum(MaxVisibleBlasts,EAllowShrinking::No);
    }
    for(auto& Slot:ImpactVolumes)
        if(!Slot->IsFree() && !Visible.ContainsByPredicate([&](const auto& Entry){return Slot->Matches(*Entry.Event);}))
            Slot->ReleaseBlast();
    for(const auto& Entry:Visible)
    {
        const auto& B=*Entry.Event;
        const auto* Existing=ImpactVolumes.FindByPredicate([&](const auto& Slot){return Slot->Matches(B);});
        auto* Volume=Existing?Existing->Get():nullptr;
        if(!Volume)
        {
            const auto* Free=ImpactVolumes.FindByPredicate([](const auto& Slot){return Slot->IsFree();});
            Volume=Free?Free->Get():CreateImpactVolume();
            Volume->ActivateBlast(B,Entry.Take,Entry.Timing,BurstSeed(B),ScreenSun,Wind);
        }
        Volume->Simulate(Entry.Age,View);
    }
}
