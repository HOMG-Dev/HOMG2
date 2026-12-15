#include "M2/M2SceneActors.h"

#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Components/SplineComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "M2/M2WireNavArea.h"
#include "NavModifierComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
FLinearColor TeamColor(const EM2SceneTeam Team)
{
    switch (Team)
    {
    case EM2SceneTeam::Vanguard:
        return FLinearColor(0.05f, 0.38f, 1.f, 1.f);
    case EM2SceneTeam::Opposition:
        return FLinearColor(1.f, 0.12f, 0.06f, 1.f);
    default:
        return FLinearColor(0.65f, 0.65f, 0.65f, 1.f);
    }
}

UStaticMesh* FindBasicShapeMesh(const TCHAR* Path)
{
    return LoadObject<UStaticMesh>(nullptr, Path);
}

UMaterialInterface* FindBasicShapeMaterial()
{
    return LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
}

void ConfigureWireVisual(UStaticMeshComponent* Mesh, USceneComponent* Parent, const TCHAR* MeshPath,
    const EComponentMobility::Type Mobility = EComponentMobility::Static)
{
    if (!Mesh)
    {
        return;
    }
    Mesh->SetupAttachment(Parent);
    Mesh->SetMobility(Mobility);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCanEverAffectNavigation(false);
    Mesh->SetCastShadow(true);
    if (UStaticMesh* Shape = FindBasicShapeMesh(MeshPath))
    {
        Mesh->SetStaticMesh(Shape);
    }
    if (UMaterialInterface* Material = FindBasicShapeMaterial())
    {
        Mesh->SetMaterial(0, Material);
    }
}
}

AM2SceneMarkerActor::AM2SceneMarkerActor()
{
    PrimaryActorTick.bCanEverTick = false;

    MarkerMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MarkerMesh"));
    SetRootComponent(MarkerMesh);
    MarkerMesh->SetMobility(EComponentMobility::Movable);
    MarkerMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    if (UStaticMesh* Cylinder = FindBasicShapeMesh(TEXT("/Engine/BasicShapes/Cylinder.Cylinder")))
    {
        MarkerMesh->SetStaticMesh(Cylinder);
    }
    if (UMaterialInterface* Material = FindBasicShapeMaterial())
    {
        MarkerMesh->SetMaterial(0, Material);
    }
    MarkerMesh->SetRelativeScale3D(FVector(0.8f, 0.8f, 1.4f));

    MarkerLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("MarkerLabel"));
    MarkerLabel->SetupAttachment(MarkerMesh);
    MarkerLabel->SetRelativeLocation(FVector(0.f, 0.f, 110.f));
    MarkerLabel->SetHorizontalAlignment(EHTA_Center);
    MarkerLabel->SetVerticalAlignment(EVRTA_TextCenter);
    MarkerLabel->SetWorldSize(30.f);
    MarkerLabel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AM2SceneMarkerActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    RefreshVisual();
}

void AM2SceneMarkerActor::BeginPlay()
{
    Super::BeginPlay();
    RefreshVisual();
}

void AM2SceneMarkerActor::SetTeam(const EM2SceneTeam InTeam)
{
    Team = InTeam;
    RefreshVisual();
}

void AM2SceneMarkerActor::SetMarkerLabel(const FString& InLabel)
{
    SceneLabel = InLabel;
    RefreshVisual();
}

void AM2SceneMarkerActor::RefreshVisual()
{
    if (!MarkerMesh || !MarkerLabel || IsRunningDedicatedServer()) return;
    const FLinearColor Color = TeamColor(Team);
    MarkerMaterial = MarkerMesh->CreateAndSetMaterialInstanceDynamic(0);
    if (MarkerMaterial)
    {
        MarkerMaterial->SetVectorParameterValue(TEXT("Color"), Color);
    }
    MarkerLabel->SetText(FText::FromString(SceneLabel));
    MarkerLabel->SetTextRenderColor(Color.ToFColor(true));
}

AM2SceneBlocker::AM2SceneBlocker()
{
    PrimaryActorTick.bCanEverTick = false;

    BlockerMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BlockerMesh"));
    SetRootComponent(BlockerMesh);
    BlockerMesh->SetMobility(EComponentMobility::Static);
    BlockerMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    BlockerMesh->SetCollisionObjectType(ECC_WorldStatic);
    BlockerMesh->SetCollisionResponseToAllChannels(ECR_Block);
    BlockerMesh->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
    BlockerMesh->SetGenerateOverlapEvents(false);
    BlockerMesh->SetCanEverAffectNavigation(true);
    if (UStaticMesh* Cube = FindBasicShapeMesh(TEXT("/Engine/BasicShapes/Cube.Cube")))
    {
        BlockerMesh->SetStaticMesh(Cube);
    }
    if (UMaterialInterface* Material = FindBasicShapeMaterial())
    {
        BlockerMesh->SetMaterial(0, Material);
    }
}

FVector AM2SceneBlocker::GetBlockingExtent() const
{
    return BlockerMesh ? BlockerMesh->Bounds.BoxExtent : FVector::ZeroVector;
}

AM2SceneCover::AM2SceneCover()
{
    PrimaryActorTick.bCanEverTick = false;

    CoverMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("CoverMesh"));
    SetRootComponent(CoverMesh);
    CoverMesh->SetMobility(EComponentMobility::Static);
    CoverMesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    CoverMesh->SetCollisionObjectType(ECC_WorldStatic);
    CoverMesh->SetCollisionResponseToAllChannels(ECR_Block);
    CoverMesh->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
    CoverMesh->SetGenerateOverlapEvents(false);
    CoverMesh->SetCanEverAffectNavigation(true);
    if (UStaticMesh* Cube = FindBasicShapeMesh(TEXT("/Engine/BasicShapes/Cube.Cube")))
    {
        CoverMesh->SetStaticMesh(Cube);
    }
    if (UMaterialInterface* Material = FindBasicShapeMaterial())
    {
        CoverMesh->SetMaterial(0, Material);
    }
    CoverMesh->SetRelativeScale3D(FVector(1.6f, 0.65f, 1.8f));
}

FVector AM2SceneCover::GetCoverLocation() const
{
    return GetActorLocation() + GetActorQuat().RotateVector(CoverLocationOffset);
}

void AM2SceneCover::SetCoverAvailable(const bool bInAvailable)
{
    bCoverAvailable = bInAvailable;
    SetActorHiddenInGame(!bCoverAvailable);
    CoverMesh->SetCollisionEnabled(bCoverAvailable ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
    CoverMesh->SetCanEverAffectNavigation(bCoverAvailable);
    CoverMesh->MarkRenderStateDirty();
}

AM2SceneWire::AM2SceneWire()
{
    PrimaryActorTick.bCanEverTick = false;

    WireFootprint = CreateDefaultSubobject<UBoxComponent>(TEXT("WireFootprint"));
    SetRootComponent(WireFootprint);
    // Wire visuals are repositioned and resized after spawning as the tactical
    // scene service materializes a wire from its snapshot.
    WireFootprint->SetMobility(EComponentMobility::Movable);
    WireFootprint->SetBoxExtent(WireFootprintExtent, false);
    WireFootprint->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    WireFootprint->SetCollisionObjectType(ECC_WorldDynamic);
    WireFootprint->SetCollisionResponseToAllChannels(ECR_Ignore);
    WireFootprint->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
    WireFootprint->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    WireFootprint->SetGenerateOverlapEvents(true);
    // The box is the query footprint only. NavModifier supplies the cost area
    // through its failsafe bounds, so collision never becomes a hidden wall.
    WireFootprint->SetCanEverAffectNavigation(false);

    WireNavModifier = CreateDefaultSubobject<UNavModifierComponent>(TEXT("WireNavModifier"));
    WireNavModifier->FailsafeExtent = WireFootprintExtent;
    WireNavModifier->bIncludeAgentHeight = true;
    WireNavModifier->AreaClass = UM2NavArea_WireCost::StaticClass();
    WireNavModifier->SetNavigationRelevancy(true);

    WirePostLeft = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WirePostLeft"));
    WirePostRight = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WirePostRight"));
    WireBandLow = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WireBandLow"));
    WireBandMiddle = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WireBandMiddle"));
    WireBandHigh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("WireBandHigh"));

    ConfigureWireVisual(WirePostLeft.Get(), WireFootprint.Get(), TEXT("/Engine/BasicShapes/Cylinder.Cylinder"),
        EComponentMobility::Movable);
    ConfigureWireVisual(WirePostRight.Get(), WireFootprint.Get(), TEXT("/Engine/BasicShapes/Cylinder.Cylinder"),
        EComponentMobility::Movable);
    ConfigureWireVisual(WireBandLow.Get(), WireFootprint.Get(), TEXT("/Engine/BasicShapes/Cube.Cube"),
        EComponentMobility::Movable);
    ConfigureWireVisual(WireBandMiddle.Get(), WireFootprint.Get(), TEXT("/Engine/BasicShapes/Cube.Cube"),
        EComponentMobility::Movable);
    ConfigureWireVisual(WireBandHigh.Get(), WireFootprint.Get(), TEXT("/Engine/BasicShapes/Cube.Cube"),
        EComponentMobility::Movable);

    RefreshVisualTransforms();
    SetWireAvailable(true);
}

float AM2SceneWire::GetTraversalCostMultiplier() const
{
    const UM2NavArea_WireCost* WireArea = GetDefault<UM2NavArea_WireCost>();
    return WireArea ? WireArea->DefaultCost : 1.f;
}

void AM2SceneWire::SetWireExtent(const FVector& InExtent)
{
    WireFootprintExtent.X = FMath::Max(1.f, FMath::Abs(InExtent.X));
    WireFootprintExtent.Y = FMath::Max(1.f, FMath::Abs(InExtent.Y));
    WireFootprintExtent.Z = FMath::Max(1.f, FMath::Abs(InExtent.Z));

    if (WireFootprint)
    {
        WireFootprint->SetBoxExtent(WireFootprintExtent, false);
    }
    if (WireNavModifier)
    {
        WireNavModifier->FailsafeExtent = WireFootprintExtent;
        WireNavModifier->RefreshNavigationModifiers();
    }
    RefreshVisualTransforms();
}

void AM2SceneWire::SetWireAvailable(const bool bInAvailable)
{
    bWireAvailable = bInAvailable;
    SetActorHiddenInGame(!bWireAvailable);
    SetActorEnableCollision(bWireAvailable);

    if (WireFootprint)
    {
        WireFootprint->SetCollisionEnabled(bWireAvailable ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
        WireFootprint->SetGenerateOverlapEvents(bWireAvailable);
        WireFootprint->MarkRenderStateDirty();
    }

    if (WireNavModifier)
    {
        // Never overwrite a neighbouring wire area with UNavArea_Default. Removing
        // nav relevancy drops this actor's modifier entirely so the underlying
        // NavMesh area (including another wire) is restored untouched.
        WireNavModifier->SetAreaClass(UM2NavArea_WireCost::StaticClass());
        // Toggle through the opposite state after registration so the nav octree
        // always receives a dirty/rebuild notification for dynamic enable/remove.
        WireNavModifier->SetNavigationRelevancy(!bWireAvailable);
        WireNavModifier->SetNavigationRelevancy(bWireAvailable);
    }
}

void AM2SceneWire::RefreshVisualTransforms()
{
    const float HalfLength = FMath::Max(1.f, WireFootprintExtent.Y * 0.95f);
    const float PostScaleXY = FMath::Clamp(WireFootprintExtent.X / 100.f, 0.08f, 0.30f);
    const float PostScaleZ = FMath::Max(0.10f, WireFootprintExtent.Z * 2.f / 100.f);
    const float BandScaleX = FMath::Max(0.03f, WireFootprintExtent.X * 0.2f / 100.f);
    const float BandScaleY = HalfLength * 2.f / 100.f;
    const float BandScaleZ = BandScaleX;
    const float PostOffsetY = HalfLength;
    const float BandOffsetZ = WireFootprintExtent.Z * 0.55f;

    if (WirePostLeft)
    {
        WirePostLeft->SetRelativeLocation(FVector(0.f, -PostOffsetY, 0.f));
        WirePostLeft->SetRelativeScale3D(FVector(PostScaleXY, PostScaleXY, PostScaleZ));
    }
    if (WirePostRight)
    {
        WirePostRight->SetRelativeLocation(FVector(0.f, PostOffsetY, 0.f));
        WirePostRight->SetRelativeScale3D(FVector(PostScaleXY, PostScaleXY, PostScaleZ));
    }
    if (WireBandLow)
    {
        WireBandLow->SetRelativeLocation(FVector(0.f, 0.f, -BandOffsetZ));
        WireBandLow->SetRelativeScale3D(FVector(BandScaleX, BandScaleY, BandScaleZ));
    }
    if (WireBandMiddle)
    {
        WireBandMiddle->SetRelativeLocation(FVector(0.f, 0.f, 0.f));
        WireBandMiddle->SetRelativeScale3D(FVector(BandScaleX, BandScaleY, BandScaleZ));
    }
    if (WireBandHigh)
    {
        WireBandHigh->SetRelativeLocation(FVector(0.f, 0.f, BandOffsetZ));
        WireBandHigh->SetRelativeScale3D(FVector(BandScaleX, BandScaleY, BandScaleZ));
    }
}

AM2SceneMine::AM2SceneMine()
{
    PrimaryActorTick.bCanEverTick = false;

    TriggerVolume = CreateDefaultSubobject<USphereComponent>(TEXT("MineTriggerVolume"));
    SetRootComponent(TriggerVolume);
    TriggerVolume->SetMobility(EComponentMobility::Static);
    TriggerVolume->SetSphereRadius(TriggerRadius, false);
    TriggerVolume->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    TriggerVolume->SetCollisionObjectType(ECC_WorldDynamic);
    TriggerVolume->SetCollisionResponseToAllChannels(ECR_Ignore);
    TriggerVolume->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
    TriggerVolume->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
    TriggerVolume->SetGenerateOverlapEvents(true);
    TriggerVolume->SetCanEverAffectNavigation(false);

    MineMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MineMesh"));
    ConfigureWireVisual(MineMesh.Get(), TriggerVolume.Get(), TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    MineMesh->SetRelativeScale3D(FVector(0.42f, 0.42f, 0.08f));
    MineMesh->SetCastShadow(false);

    TriggerRingMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MineTriggerRing"));
    ConfigureWireVisual(TriggerRingMesh.Get(), TriggerVolume.Get(), TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    TriggerRingMesh->SetRelativeScale3D(FVector(1.1f, 1.1f, 0.025f));
    TriggerRingMesh->SetVisibility(false);
    TriggerRingMesh->SetCastShadow(false);

    MineLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("MineLabel"));
    MineLabel->SetupAttachment(TriggerVolume);
    MineLabel->SetRelativeLocation(FVector(0.f, 0.f, 28.f));
    MineLabel->SetHorizontalAlignment(EHTA_Center);
    MineLabel->SetVerticalAlignment(EVRTA_TextCenter);
    MineLabel->SetWorldSize(22.f);
    MineLabel->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    RefreshVisual();
}

void AM2SceneMine::SetMineKind(const EM2MineKind InKind)
{
    MineKind = InKind;
    RefreshVisual();
}

void AM2SceneMine::SetOwnerTeam(const EUnitTeam InTeam)
{
    OwnerTeam = InTeam;
    RefreshVisual();
}

void AM2SceneMine::SetTriggerRadius(const float InRadius)
{
    TriggerRadius = FMath::Max(1.f, FMath::IsFinite(InRadius) ? InRadius : 100.f);
    if (TriggerVolume)
    {
        TriggerVolume->SetSphereRadius(TriggerRadius, false);
    }
    RefreshVisual();
}

void AM2SceneMine::SetConsumed(const bool bInConsumed)
{
    bConsumed = bInConsumed;
    if (TriggerVolume)
    {
        TriggerVolume->SetCollisionEnabled(bConsumed ? ECollisionEnabled::NoCollision : ECollisionEnabled::QueryOnly);
        TriggerVolume->SetGenerateOverlapEvents(!bConsumed);
        TriggerVolume->MarkRenderStateDirty();
    }
    if (TriggerRingMesh)
    {
        TriggerRingMesh->SetVisibility(bConsumed);
    }
    RefreshVisual();
}

bool AM2SceneMine::IsTriggerEffectVisible() const
{
    return TriggerRingMesh && TriggerRingMesh->IsVisible();
}

bool AM2SceneMine::ContainsUnitLocation2D(const FVector& UnitLocation) const
{
    return !bConsumed && FMath::IsFinite(UnitLocation.X) && FMath::IsFinite(UnitLocation.Y) &&
        FVector::DistSquared2D(UnitLocation, GetActorLocation()) <= FMath::Square(TriggerRadius);
}

void AM2SceneMine::RefreshVisual()
{
    const FLinearColor ArmedColor = MineKind == EM2MineKind::AntiPersonnel
        ? FLinearColor(1.f, 0.78f, 0.10f, 1.f) : FLinearColor(1.f, 0.22f, 0.08f, 1.f);
    const FLinearColor DisplayColor = bConsumed
        ? FLinearColor(0.34f, 0.25f, 0.18f, 1.f) : ArmedColor;

    if (MineMesh)
    {
        MineMaterial = MineMesh->CreateAndSetMaterialInstanceDynamic(0);
        if (MineMaterial)
        {
            MineMaterial->SetVectorParameterValue(TEXT("Color"), DisplayColor);
        }
    }
    if (TriggerRingMesh)
    {
        if (UMaterialInstanceDynamic* RingMaterial = TriggerRingMesh->CreateAndSetMaterialInstanceDynamic(0))
        {
            RingMaterial->SetVectorParameterValue(TEXT("Color"), FLinearColor(1.f, 0.35f, 0.05f, 0.75f));
        }
    }
    if (MineLabel)
    {
        const FString KindText = MineKind == EM2MineKind::AntiPersonnel ? TEXT("AP") : TEXT("AT");
        MineLabel->SetText(FText::FromString(FString::Printf(TEXT("%s MINE %s"),
            *KindText, bConsumed ? TEXT("TRIGGERED") : TEXT("ARMED"))));
        MineLabel->SetTextRenderColor(DisplayColor.ToFColor(true));
    }
}

AM2SceneRoute::AM2SceneRoute()
{
    PrimaryActorTick.bCanEverTick = false;

    RouteSpline = CreateDefaultSubobject<USplineComponent>(TEXT("RouteSpline"));
    SetRootComponent(RouteSpline);
    RouteSpline->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AM2SceneRoute::SetAlternateRoute(const bool bInAlternate)
{
    bAlternateRoute = bInAlternate;
}

TArray<FVector> AM2SceneRoute::GetRoutePoints() const
{
    TArray<FVector> Points;
    if (!RouteSpline || RouteSpline->GetNumberOfSplinePoints() <= 0)
    {
        return Points;
    }

    Points.Reserve(RouteSpline->GetNumberOfSplinePoints());
    for (int32 PointIndex = 0; PointIndex < RouteSpline->GetNumberOfSplinePoints(); ++PointIndex)
    {
        Points.Add(RouteSpline->GetLocationAtSplinePoint(PointIndex, ESplineCoordinateSpace::World));
    }
    return Points;
}

void AM2SceneRoute::SetRoutePointsForSetup(const TArray<FVector>& WorldPoints)
{
    RouteSpline->ClearSplinePoints(false);
    for (const FVector& Point : WorldPoints)
    {
        RouteSpline->AddSplinePoint(Point, ESplineCoordinateSpace::World, false);
    }
    RouteSpline->UpdateSpline();
}

AM2SceneDebugMarker::AM2SceneDebugMarker()
{
    PrimaryActorTick.bCanEverTick = false;

    DebugLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("DebugLabel"));
    SetRootComponent(DebugLabel);
    DebugLabel->SetHorizontalAlignment(EHTA_Center);
    DebugLabel->SetVerticalAlignment(EVRTA_TextCenter);
    DebugLabel->SetWorldSize(28.f);
    DebugLabel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    DebugLabel->SetRelativeRotation(FRotator(0.f, 180.f, 0.f));
}

void AM2SceneDebugMarker::BeginPlay()
{
    Super::BeginPlay();
    if (!DebugLabel || IsRunningDedicatedServer()) return;
    DebugLabel->SetText(FText::FromString(DebugText));
    DebugLabel->SetTextRenderColor(DebugColor.ToFColor(true));
}
