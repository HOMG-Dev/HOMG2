#include "M2/M2SceneActors.h"

#include "Components/SplineComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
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
    DebugLabel->SetText(FText::FromString(DebugText));
    DebugLabel->SetTextRenderColor(DebugColor.ToFColor(true));
}
