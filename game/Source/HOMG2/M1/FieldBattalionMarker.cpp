#include "FieldBattalionMarker.h"

#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/CollisionProfile.h"
#include "UObject/ConstructorHelpers.h"

AFieldBattalionMarker::AFieldBattalionMarker()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = false;

	MarkerMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("MarkerMesh"));
	SetRootComponent(MarkerMesh);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (Cylinder.Succeeded())
	{
		MarkerMesh->SetStaticMesh(Cylinder.Object);
	}
	MarkerMesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	MarkerMesh->SetCollisionObjectType(ECC_WorldDynamic);
	MarkerMesh->SetCollisionResponseToAllChannels(ECR_Ignore);
	MarkerMesh->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);

	NameLabel = CreateDefaultSubobject<UTextRenderComponent>(TEXT("NameLabel"));
	NameLabel->SetupAttachment(MarkerMesh);
	NameLabel->SetRelativeLocation(FVector(0.0f, 0.0f, 85.0f));
	NameLabel->SetHorizontalAlignment(EHTA_Center);
	NameLabel->SetVerticalAlignment(EVRTA_TextCenter);
	NameLabel->SetWorldSize(40.0f);
	NameLabel->SetTextRenderColor(FColor(130, 210, 195));
	NameLabel->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	SetActorScale3D(FVector(0.8f, 0.8f, 0.6f));
}

void AFieldBattalionMarker::Initialize(const FGuid& InBattalionId, const FText& InName, const FVector& InLocation)
{
	BattalionId = InBattalionId;
	NameLabel->SetText(InName);
	SetActorLocation(InLocation + FVector(0.0f, 0.0f, 40.0f));
}

void AFieldBattalionMarker::SetSelected(const bool bInSelected)
{
	bSelected = bInSelected;
	SetActorScale3D(bInSelected ? FVector(1.0f, 1.0f, 0.8f) : FVector(0.8f, 0.8f, 0.6f));
	NameLabel->SetTextRenderColor(bInSelected ? FColor(115, 240, 210) : FColor(130, 210, 195));
}

void AFieldBattalionMarker::SetSelectable(const bool bInSelectable)
{
	bSelectable = bInSelectable;
	SetActorHiddenInGame(!bInSelectable);
	SetActorEnableCollision(bInSelectable);
}
