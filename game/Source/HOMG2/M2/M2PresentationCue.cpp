#include "M2/M2PresentationCue.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
constexpr float CylinderUnitHeight = 100.f;
}

AM2PresentationCue::AM2PresentationCue()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = true;
    bReplicates = false;

    SceneRoot = CreateDefaultSubobject<USceneComponent>(TEXT("SceneRoot"));
    SetRootComponent(SceneRoot);

    EffectMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("EffectMesh"));
    EffectMesh->SetupAttachment(SceneRoot);
    EffectMesh->SetMobility(EComponentMobility::Movable);
    EffectMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    EffectMesh->SetGenerateOverlapEvents(false);
    EffectMesh->SetCastShadow(false);

    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(
        TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(
        TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(
        TEXT("/Engine/BasicShapes/Cube.Cube"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> BasicShapeMaterial(
        TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
    if (Sphere.Succeeded()) SphereMesh = Sphere.Object;
    if (Cylinder.Succeeded()) CylinderMesh = Cylinder.Object;
    if (Cube.Succeeded()) CubeMesh = Cube.Object;
    if (SphereMesh) EffectMesh->SetStaticMesh(SphereMesh);
    if (BasicShapeMaterial.Succeeded()) EffectMesh->SetMaterial(0, BasicShapeMaterial.Object);

    CueLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("CueLabel"));
    CueLabel->SetupAttachment(SceneRoot);
    CueLabel->SetRelativeLocation(FVector(0.f, 0.f, 75.f));
    CueLabel->SetHorizontalAlignment(EHTA_Center);
    CueLabel->SetVerticalAlignment(EVRTA_TextCenter);
    CueLabel->SetWorldSize(22.f);
    CueLabel->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    CueLabel->SetGenerateOverlapEvents(false);
}

UStaticMeshComponent* AM2PresentationCue::SetEffectMesh(UStaticMesh* Mesh)
{
    if (Mesh)
    {
        EffectMesh->SetStaticMesh(Mesh);
    }
    return EffectMesh;
}

void AM2PresentationCue::InitializeCue(const FGuid& InEventId, const EM2PresentationCueKind InKind,
    const FVector& InStart, const FVector& InEnd, const FLinearColor& InColor,
    const FString& InLabel, const float InDurationSeconds, const float InVisualScale)
{
    EventId = InEventId;
    CueKind = InKind;
    StartLocation = InStart;
    EndLocation = InEnd;
    LabelText = InLabel;
    DurationSeconds = FMath::Max(0.05f, FMath::IsFinite(InDurationSeconds) ? InDurationSeconds : 0.25f);
    VisualScale = FMath::Max(0.05f, FMath::IsFinite(InVisualScale) ? InVisualScale : 1.f);
    AgeSeconds = 0.f;

    CueLabel->SetText(FText::FromString(LabelText));
    CueLabel->SetTextRenderColor(InColor.ToFColor(true));
    CueLabel->SetVisibility(!LabelText.IsEmpty());

    if (CueKind == EM2PresentationCueKind::DirectTrace)
    {
        SetEffectMesh(CylinderMesh);
        const FVector Direction = EndLocation - StartLocation;
        const float Length = FMath::Max(1.f, Direction.Size());
        SetActorLocation((StartLocation + EndLocation) * 0.5f);
        EffectMesh->SetRelativeLocation(FVector::ZeroVector);
        EffectMesh->SetRelativeRotation(FRotationMatrix::MakeFromZ(Direction).Rotator());
        EffectMesh->SetRelativeScale3D(FVector(0.055f, 0.055f, Length / CylinderUnitHeight));
    }
    else if (CueKind == EM2PresentationCueKind::AreaProjectile)
    {
        SetEffectMesh(SphereMesh);
        SetActorLocation(StartLocation + FVector(0.f, 0.f, 55.f));
        EffectMesh->SetRelativeLocation(FVector::ZeroVector);
        EffectMesh->SetRelativeScale3D(FVector(0.22f, 0.22f, 0.22f) * VisualScale);
    }
    else if (CueKind == EM2PresentationCueKind::Impact)
    {
        SetEffectMesh(SphereMesh);
        SetActorLocation(EndLocation + FVector(0.f, 0.f, 35.f));
        EffectMesh->SetRelativeLocation(FVector::ZeroVector);
        EffectMesh->SetRelativeScale3D(FVector(0.3f, 0.3f, 0.3f) * VisualScale);
    }
    else if (CueKind == EM2PresentationCueKind::DamageHit)
    {
        SetEffectMesh(SphereMesh);
        SetActorLocation(EndLocation + FVector(0.f, 0.f, 85.f));
        EffectMesh->SetRelativeLocation(FVector::ZeroVector);
        EffectMesh->SetRelativeScale3D(FVector(0.22f, 0.22f, 0.22f) * VisualScale);
    }
    else if (CueKind == EM2PresentationCueKind::Condition)
    {
        SetEffectMesh(CubeMesh);
        SetActorLocation(EndLocation + FVector(0.f, 0.f, 155.f));
        EffectMesh->SetRelativeLocation(FVector::ZeroVector);
        EffectMesh->SetRelativeScale3D(FVector(0.09f, 0.09f, 0.09f) * VisualScale);
    }
    else
    {
        SetEffectMesh(SphereMesh);
        SetActorLocation(StartLocation + FVector(0.f, 0.f, 55.f));
        EffectMesh->SetRelativeLocation(FVector::ZeroVector);
        EffectMesh->SetRelativeScale3D(FVector(0.38f, 0.38f, 0.38f) * VisualScale);
    }

    EffectMaterial = EffectMesh->CreateAndSetMaterialInstanceDynamic(0);
    if (EffectMaterial)
    {
        EffectMaterial->SetVectorParameterValue(TEXT("Color"), InColor);
    }
    UpdateLabelFacing();
}

void AM2PresentationCue::Tick(const float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (DeltaSeconds <= 0.f || !FMath::IsFinite(DeltaSeconds))
    {
        return;
    }

    AgeSeconds += DeltaSeconds;
    if (IsExpired())
    {
        Destroy();
        return;
    }

    const float Alpha = FMath::Clamp(AgeSeconds / DurationSeconds, 0.f, 1.f);
    if (CueKind == EM2PresentationCueKind::AreaProjectile)
    {
        const FVector Location = FMath::Lerp(StartLocation, EndLocation, Alpha) +
            FVector(0.f, 0.f, 55.f + FMath::Sin(Alpha * PI) * 170.f);
        SetActorLocation(Location);
        EffectMesh->SetRelativeScale3D(FVector(0.24f, 0.24f, 0.24f) * VisualScale);
    }
    else if (CueKind == EM2PresentationCueKind::MuzzleFlash)
    {
        const float Pulse = 1.f - Alpha;
        EffectMesh->SetRelativeScale3D(FVector(0.5f + Pulse, 0.5f + Pulse, 0.5f + Pulse) * VisualScale);
        CueLabel->SetRelativeLocation(FVector(0.f, 0.f, 62.f));
    }
    else if (CueKind == EM2PresentationCueKind::Impact || CueKind == EM2PresentationCueKind::DamageHit)
    {
        const float Pulse = 0.35f + FMath::Sin(Alpha * PI) * 0.85f;
        EffectMesh->SetRelativeScale3D(FVector(Pulse, Pulse, Pulse) * VisualScale);
    }
    else if (CueKind == EM2PresentationCueKind::Condition)
    {
        SetActorLocation(EndLocation + FVector(0.f, 0.f, 155.f + Alpha * 90.f));
    }

    UpdateLabelFacing();
}

void AM2PresentationCue::UpdateLabelFacing()
{
    UWorld* World = GetWorld();
    const APlayerController* PlayerController = World ? World->GetFirstPlayerController() : nullptr;
    const APlayerCameraManager* CameraManager = PlayerController ? PlayerController->PlayerCameraManager : nullptr;
    if (!CameraManager)
    {
        return;
    }
    const FVector LabelLocation = CueLabel->GetComponentLocation();
    const FVector ToCamera = CameraManager->GetCameraLocation() - LabelLocation;
    CueLabel->SetWorldRotation(FRotator(0.f, ToCamera.Rotation().Yaw + 180.f, 0.f));
}

bool AM2PresentationCue::HasInteractionVolumesDisabled() const
{
    return EffectMesh && CueLabel &&
        EffectMesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision &&
        CueLabel->GetCollisionEnabled() == ECollisionEnabled::NoCollision &&
        !EffectMesh->GetGenerateOverlapEvents() && !CueLabel->GetGenerateOverlapEvents();
}

FString AM2PresentationCue::GetLabelText() const
{
    return CueLabel ? CueLabel->Text.ToString() : FString();
}
