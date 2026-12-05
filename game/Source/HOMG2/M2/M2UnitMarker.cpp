#include "M2/M2UnitMarker.h"

#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2FixedStepSimulation.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
FColor TeamColor(const EUnitTeam Team)
{
    switch (Team)
    {
    case EUnitTeam::Vanguard:
        return FColor(45, 145, 245);
    case EUnitTeam::Opposition:
        return FColor(235, 75, 55);
    default:
        return FColor(155, 155, 155);
    }
}
}

AM2UnitMarker::AM2UnitMarker()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    bReplicates = false;

    MarkerMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MarkerMesh"));
    SetRootComponent(MarkerMesh);
    MarkerMesh->SetMobility(EComponentMobility::Movable);
    MarkerMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    if (Cylinder.Succeeded())
    {
        MarkerMesh->SetStaticMesh(Cylinder.Object);
    }
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> BasicShapeMaterial(
        TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
    if (BasicShapeMaterial.Succeeded())
    {
        MarkerMesh->SetMaterial(0, BasicShapeMaterial.Object);
    }
    MarkerMesh->SetRelativeScale3D(FVector(0.7f, 0.7f, 1.2f));

    UnitLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("UnitLabel"));
    UnitLabel->SetupAttachment(MarkerMesh);
    UnitLabel->SetRelativeLocation(FVector(0.f, 0.f, 85.f));
    UnitLabel->SetHorizontalAlignment(EHTA_Center);
    UnitLabel->SetVerticalAlignment(EVRTA_TextCenter);
    UnitLabel->SetWorldSize(24.f);
    UnitLabel->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    SetActorHiddenInGame(true);
}

bool AM2UnitMarker::Initialize(UUnitModel* InModel, const FGuid& InMemberId, const FGuid& InBattalionId,
    const EUnitTeam InTeam, const FText& InLabel)
{
    if (Model.IsValid())
    {
        Model->OnChanged().RemoveAll(this);
    }
    Model = InModel;
    MemberId = InMemberId;
    BattalionId = InBattalionId;
    Team = InTeam;
    Label = InLabel;

    if (Model.IsValid())
    {
        Model->OnChanged().AddUObject(this, &ThisClass::HandleModelChanged);
    }

    TeamMaterial = MarkerMesh->CreateAndSetMaterialInstanceDynamic(0);
    if (TeamMaterial)
    {
        TeamMaterial->SetVectorParameterValue(TEXT("Color"), FLinearColor(TeamColor(Team)));
    }
    UnitLabel->SetText(Label);
    UnitLabel->SetTextRenderColor(TeamColor(Team));
    Refresh();
    return !IsHidden();
}

void AM2UnitMarker::BindFixedStepSimulation(UM2FixedStepSimulation* InSimulation)
{
    FixedStepSimulation = InSimulation;
    bSimulationWasRunning = InSimulation != nullptr && InSimulation->IsRunning();
    SetActorTickEnabled(InSimulation != nullptr);
    Refresh();
}

void AM2UnitMarker::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!FixedStepSimulation.IsValid())
    {
        bSimulationWasRunning = false;
        return;
    }

    const bool bIsRunning = FixedStepSimulation->IsRunning();
    if (bIsRunning || bSimulationWasRunning)
    {
        // Refresh continuously while running, then once more on the freeze transition so the
        // presentation lands on the authoritative terminal state rather than a stale interpolation.
        Refresh();
    }
    bSimulationWasRunning = bIsRunning;
}

void AM2UnitMarker::HandleModelChanged(const FGuid ChangedMemberId)
{
    if (ChangedMemberId == MemberId)
    {
        Refresh();
    }
}

void AM2UnitMarker::Refresh()
{
    FUnitSimulationSnapshot Snapshot;
    FM2InterpolatedUnitState Interpolated;
    bool bHasSnapshot = false;
    bool bUseInterpolatedLocation = false;
    if (FixedStepSimulation.IsValid() && FixedStepSimulation->IsRunning() &&
        FixedStepSimulation->GetInterpolatedSimulationUnit(MemberId, Interpolated))
    {
        Snapshot = Interpolated.Current;
        bUseInterpolatedLocation = true;
        bHasSnapshot = true;
    }
    else if (Model.IsValid())
    {
        bHasSnapshot = Model->ReadSimulationUnit(MemberId, Snapshot);
    }
    if (!bHasSnapshot)
    {
        SetActorHiddenInGame(true);
        return;
    }

    SetActorHiddenInGame(false);
    SetActorLocation(bUseInterpolatedLocation ? Interpolated.InterpolatedLocation : Snapshot.Location);
    if (Snapshot.Team != Team)
    {
        Team = Snapshot.Team;
        const FColor Color = TeamColor(Team);
        if (TeamMaterial)
        {
            TeamMaterial->SetVectorParameterValue(TEXT("Color"), FLinearColor(Color));
        }
        UnitLabel->SetTextRenderColor(Color);
    }
}

void AM2UnitMarker::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (Model.IsValid())
    {
        Model->OnChanged().RemoveAll(this);
    }
    Model.Reset();
    FixedStepSimulation.Reset();
    bSimulationWasRunning = false;
    SetActorTickEnabled(false);
    Super::EndPlay(EndPlayReason);
}
