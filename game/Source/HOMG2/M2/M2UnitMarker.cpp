#include "M2/M2UnitMarker.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Framework/Simulation/UnitModel.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2SuppressionSimulation.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
constexpr float MarkerThickness = 0.7f;
constexpr float MarkerHeight = 1.2f;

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

FLinearColor ConditionColor(const EUnitCondition Condition)
{
    switch (Condition)
    {
    case EUnitCondition::Incapacitated: return FLinearColor(0.95f, 0.08f, 0.04f, 1.f);
    case EUnitCondition::Critical: return FLinearColor(1.f, 0.22f, 0.04f, 1.f);
    case EUnitCondition::Wounded: return FLinearColor(1.f, 0.65f, 0.08f, 1.f);
    default: return FLinearColor(0.25f, 0.95f, 0.35f, 1.f);
    }
}
}

AM2UnitMarker::AM2UnitMarker()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    bReplicates = false;

    SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
    SetRootComponent(SceneRoot);

    MarkerMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MarkerMesh"));
    MarkerMesh->SetupAttachment(SceneRoot);
    MarkerMesh->SetMobility(EComponentMobility::Movable);
    MarkerMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    MarkerMesh->SetGenerateOverlapEvents(false);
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
    MarkerMesh->SetRelativeScale3D(FVector(MarkerThickness, MarkerThickness, MarkerHeight));

    ConditionRing = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ConditionRing"));
    ConditionRing->SetupAttachment(SceneRoot);
    ConditionRing->SetMobility(EComponentMobility::Movable);
    ConditionRing->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ConditionRing->SetGenerateOverlapEvents(false);
    ConditionRing->SetCastShadow(false);
    if (Cylinder.Succeeded())
    {
        ConditionRing->SetStaticMesh(Cylinder.Object);
    }
    if (BasicShapeMaterial.Succeeded())
    {
        ConditionRing->SetMaterial(0, BasicShapeMaterial.Object);
    }
    ConditionRing->SetRelativeLocation(FVector(0.f, 0.f, 12.f));
    ConditionRing->SetRelativeScale3D(FVector(1.05f, 1.05f, 0.06f));
    ConditionRing->SetVisibility(false);

    UnitLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("UnitLabel"));
    UnitLabel->SetupAttachment(SceneRoot);
    UnitLabel->SetRelativeLocation(FVector(0.f, 0.f, 112.f));
    UnitLabel->SetHorizontalAlignment(EHTA_Center);
    UnitLabel->SetVerticalAlignment(EVRTA_TextCenter);
    UnitLabel->SetWorldSize(22.f);
    UnitLabel->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    StatusLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("StatusLabel"));
    StatusLabel->SetupAttachment(SceneRoot);
    StatusLabel->SetRelativeLocation(FVector(0.f, 0.f, 150.f));
    StatusLabel->SetHorizontalAlignment(EHTA_Center);
    StatusLabel->SetVerticalAlignment(EVRTA_TextCenter);
    StatusLabel->SetWorldSize(24.f);
    StatusLabel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    StatusLabel->SetVisibility(false);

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
    bObserverAuthorizedVisible = true;
    PresentationStatusText.Reset();
    bLastMoving = false;
    FiringPulseRemaining = 0.f;

    if (Model.IsValid())
    {
        Model->OnChanged().AddUObject(this, &ThisClass::HandleModelChanged);
    }

    TeamMaterial = MarkerMesh->CreateAndSetMaterialInstanceDynamic(0);
    if (TeamMaterial)
    {
        TeamMaterial->SetVectorParameterValue(TEXT("Color"), FLinearColor(TeamColor(Team)));
    }
    ConditionMaterial = ConditionRing->CreateAndSetMaterialInstanceDynamic(0);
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

    const bool bPulseWasActive = FiringPulseRemaining > 0.f;
    UpdateLabelsFacingCamera();
    if (bPulseWasActive)
    {
        FiringPulseRemaining = FMath::Max(0.f, FiringPulseRemaining - DeltaSeconds);
    }

    const bool bIsRunning = FixedStepSimulation->IsRunning();
    if (bIsRunning || bSimulationWasRunning || bPulseWasActive)
    {
        Refresh();
    }
    bSimulationWasRunning = bIsRunning;
}

void AM2UnitMarker::UpdateLabelsFacingCamera()
{
    UWorld* World = GetWorld();
    const APlayerController* PlayerController = World ? World->GetFirstPlayerController() : nullptr;
    const APlayerCameraManager* CameraManager = PlayerController ? PlayerController->PlayerCameraManager : nullptr;
    if (!CameraManager)
    {
        return;
    }
    const FVector ToCamera = CameraManager->GetCameraLocation() - UnitLabel->GetComponentLocation();
    const FRotator FacingRotation(0.f, ToCamera.Rotation().Yaw, 0.f);
    UnitLabel->SetWorldRotation(FacingRotation);
    StatusLabel->SetWorldRotation(FacingRotation);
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
    bool bIsMoving = false;
    if (FixedStepSimulation.IsValid() && FixedStepSimulation->IsRunning() &&
        FixedStepSimulation->GetInterpolatedSimulationUnit(MemberId, Interpolated))
    {
        Snapshot = Interpolated.Current;
        bUseInterpolatedLocation = true;
        bHasSnapshot = true;
        bIsMoving = FVector::DistSquared2D(Interpolated.Previous.Location, Interpolated.Current.Location) > 1.f;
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

    FString BehaviorStatus;
    if (FixedStepSimulation.IsValid())
    {
        if (const UM2SuppressionSimulationSubsystem* Suppression =
            FixedStepSimulation->GetSuppressionSimulationSubsystem())
        {
            if (const FM2PressureDirective* Directive = Suppression->GetDirective(MemberId))
            {
                switch (Directive->State)
                {
                case EM2PressureState::Disengaging:
                    BehaviorStatus = TEXT("WITHDRAWING");
                    break;
                case EM2PressureState::Reorganizing:
                    BehaviorStatus = TEXT("REGROUPING");
                    break;
                case EM2PressureState::ConservativeHold:
                    BehaviorStatus = TEXT("HOLDING");
                    break;
                default:
                    break;
                }
            }
        }
    }

    SetActorHiddenInGame(!bObserverAuthorizedVisible);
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

    PresentationCondition = UUnitModel::DeriveCondition(
        Snapshot.CurrentHealth, Snapshot.MaximumHealth,
        Snapshot.CurrentOrganization, Snapshot.MaximumOrganization);
    bPresentationIncapacitated = PresentationCondition == EUnitCondition::Incapacitated;
    RefreshPresentation(bIsMoving, BehaviorStatus);
}

void AM2UnitMarker::RefreshPresentation(const bool bIsMoving, const FString& BehaviorStatus)
{
    bLastMoving = bIsMoving;
    if (!bPresentationEnabled)
    {
        MarkerMesh->SetRelativeRotation(FRotator::ZeroRotator);
        MarkerMesh->SetRelativeScale3D(FVector(MarkerThickness, MarkerThickness, MarkerHeight));
        ConditionRing->SetVisibility(false);
        PresentationStatusText.Reset();
        StatusLabel->SetVisibility(false);
        return;
    }

    if (bPresentationIncapacitated)
    {
        // A fallen cylinder plus a persistent red status label makes terminal state
        // readable without replacing the existing team color.
        MarkerMesh->SetRelativeRotation(FRotator(0.f, 90.f, 0.f));
        MarkerMesh->SetRelativeScale3D(FVector(MarkerThickness, MarkerThickness, 0.45f));
    }
    else
    {
        MarkerMesh->SetRelativeRotation(FRotator::ZeroRotator);
        MarkerMesh->SetRelativeScale3D(FVector(MarkerThickness, MarkerThickness, MarkerHeight));
    }

    FString Status;
    FLinearColor StatusColor(TeamColor(Team));
    FLinearColor RingColor = ConditionColor(PresentationCondition);
    bool bShowRing = PresentationCondition != EUnitCondition::Healthy;
    if (bPresentationIncapacitated)
    {
        Status = TEXT("INCAPACITATED");
        StatusColor = ConditionColor(EUnitCondition::Incapacitated);
        bShowRing = true;
    }
    else if (!BehaviorStatus.IsEmpty())
    {
        Status = BehaviorStatus;
        StatusColor = FLinearColor(0.82f, 0.55f, 1.f, 1.f);
        RingColor = StatusColor;
        bShowRing = true;
    }
    else if (FiringPulseRemaining > 0.f)
    {
        Status = TEXT("FIRING");
        StatusColor = FLinearColor(1.f, 0.9f, 0.18f, 1.f);
        RingColor = StatusColor;
        bShowRing = true;
    }
    else if (PresentationCondition == EUnitCondition::Critical)
    {
        Status = TEXT("CRITICAL");
        StatusColor = ConditionColor(PresentationCondition);
    }
    else if (PresentationCondition == EUnitCondition::Wounded)
    {
        Status = TEXT("WOUNDED");
        StatusColor = ConditionColor(PresentationCondition);
    }
    else if (bLastMoving)
    {
        Status = TEXT("MOVING");
        StatusColor = FLinearColor(TeamColor(Team));
        bShowRing = false;
    }

    PresentationStatusText = Status;
    if (ConditionMaterial)
    {
        ConditionMaterial->SetVectorParameterValue(TEXT("Color"), RingColor);
    }
    ConditionRing->SetVisibility(bShowRing);
    RefreshStatusLabel();
}

void AM2UnitMarker::RefreshStatusLabel()
{
    const bool bVisible = bPresentationEnabled && !PresentationStatusText.IsEmpty();
    StatusLabel->SetVisibility(bVisible);
    if (!bVisible)
    {
        return;
    }

    StatusLabel->SetText(FText::FromString(PresentationStatusText));
    if (bPresentationIncapacitated)
    {
        StatusLabel->SetTextRenderColor(ConditionColor(EUnitCondition::Incapacitated).ToFColor(true));
    }
    else if (FiringPulseRemaining > 0.f)
    {
        StatusLabel->SetTextRenderColor(FColor(255, 235, 30));
    }
    else if (PresentationCondition != EUnitCondition::Healthy)
    {
        StatusLabel->SetTextRenderColor(ConditionColor(PresentationCondition).ToFColor(true));
    }
    else
    {
        StatusLabel->SetTextRenderColor(TeamColor(Team));
    }
}

void AM2UnitMarker::SetPresentationEnabled(const bool bEnabled)
{
    bPresentationEnabled = bEnabled;
    if (Model.IsValid())
    {
        Refresh();
    }
    else
    {
        RefreshPresentation(bLastMoving, FString());
    }
}

void AM2UnitMarker::SetObserverAuthorizedVisible(const bool bVisible)
{
    if (bObserverAuthorizedVisible == bVisible)
    {
        return;
    }
    bObserverAuthorizedVisible = bVisible;
    if (Model.IsValid())
    {
        Refresh();
    }
    else if (!bObserverAuthorizedVisible)
    {
        SetActorHiddenInGame(true);
    }
}

void AM2UnitMarker::ShowFiringPulse(const float DurationSeconds)
{
    if (!bPresentationEnabled || !FMath::IsFinite(DurationSeconds) || DurationSeconds <= 0.f)
    {
        return;
    }
    FiringPulseRemaining = FMath::Max(FiringPulseRemaining, DurationSeconds);
    if (Model.IsValid())
    {
        Refresh();
    }
    else
    {
        RefreshPresentation(bLastMoving, FString());
    }
}

bool AM2UnitMarker::IsPresentationIncapacitated() const
{
    return bPresentationEnabled && bPresentationIncapacitated;
}

FRotator AM2UnitMarker::GetPresentationMarkerRotation() const
{
    return MarkerMesh ? MarkerMesh->GetRelativeRotation() : FRotator::ZeroRotator;
}

bool AM2UnitMarker::IsPresentationIndicatorVisible() const
{
    return bPresentationEnabled && ((ConditionRing && ConditionRing->IsVisible()) ||
        (StatusLabel && StatusLabel->IsVisible()));
}

void AM2UnitMarker::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (Model.IsValid())
    {
        Model->OnChanged().RemoveAll(this);
    }
    Model = nullptr;
    FixedStepSimulation.Reset();
    bSimulationWasRunning = false;
    FiringPulseRemaining = 0.f;
    SetActorTickEnabled(false);
    Super::EndPlay(EndPlayReason);
}
