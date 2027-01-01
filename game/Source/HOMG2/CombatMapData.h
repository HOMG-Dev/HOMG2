#pragma once
#include "CoreMinimal.h"
#include "CombatRules.h"
#include "Combat/CombatDestruction.h"
#include "CombatMapData.generated.h"

USTRUCT(BlueprintType)
struct FCombatPropRow
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> Mesh;
    UPROPERTY(EditAnywhere) FVector2D CenterMeters=FVector2D::ZeroVector;
    UPROPERTY(EditAnywhere) double Yaw=0.;
    UPROPERTY(EditAnywhere) double ScaleX=1.;
    UPROPERTY(EditAnywhere) int32 Sections=1;
    UPROPERTY(EditAnywhere) double SpacingMeters=2.45;
};

USTRUCT(BlueprintType)
struct FCombatMeshBinding
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere) TObjectPtr<UStaticMesh> Mesh;
    UPROPERTY(EditAnywhere) ECombatStructure Kind=ECombatStructure::Ignore;
    UPROPERTY(EditAnywhere) float Size=1.f;
    UPROPERTY(EditAnywhere) TArray<int32> WallSlots;
};

UCLASS(BlueprintType)
class HOMG2_API UCombatMapData : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere,Category="Battle") TObjectPtr<UCombatRules> CombatRules;
    UPROPERTY(EditAnywhere,Category="Terrain") TObjectPtr<UCombatGroundData> GroundAtlas;
    UPROPERTY(EditAnywhere,Category="Terrain") TObjectPtr<UTexture2D> GroundColour;
    UPROPERTY(EditAnywhere,Category="Terrain") float GroundSpanCm=50000.f;
    UPROPERTY(EditAnywhere,Category="Destruction") TObjectPtr<UCombatGroundData> FractureAtlas;
    UPROPERTY(EditAnywhere,Category="Destruction") TArray<TObjectPtr<UMaterialInterface>> Finishes;
    UPROPERTY(EditAnywhere,Category="Destruction") TArray<FCombatMeshBinding> Structures;
    UPROPERTY(EditAnywhere,Category="Layout") TArray<FCombatPropRow> Placements;
    FString CheckMap() const;
    FCombatStructureProfile Profile(const UStaticMesh& Mesh) const;
};
