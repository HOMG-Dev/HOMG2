#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FieldBattalionMarker.generated.h"

class UStaticMeshComponent;
class UTextRenderComponent;

UCLASS()
class HOMG2_API AFieldBattalionMarker : public AActor
{
	GENERATED_BODY()

public:
	AFieldBattalionMarker();

	void Initialize(const FGuid& InBattalionId, const FText& InName, const FVector& InLocation);
	void SetSelected(bool bSelected);
	void SetSelectable(bool bSelectable);
	bool IsSelected() const { return bSelected; }
	bool IsSelectable() const { return bSelectable; }
	FGuid GetBattalionId() const { return BattalionId; }

private:
	UPROPERTY(VisibleAnywhere, Category = "Battalion")
	TObjectPtr<UStaticMeshComponent> MarkerMesh;

	UPROPERTY(VisibleAnywhere, Category = "Battalion")
	TObjectPtr<UTextRenderComponent> NameLabel;

	FGuid BattalionId;
	bool bSelected = false;
	bool bSelectable = true;
};
