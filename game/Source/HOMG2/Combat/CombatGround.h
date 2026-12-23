#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/DataAsset.h"
#include "Combat/CombatOrdnance.h"
#include "CombatGround.generated.h"

struct FProcMeshSection;
class UMaterialInterface;
class UStaticMesh;
struct FCombatGroundRuntime;

// One section of the original surface, split into small spatial cells at authoring time.
// Loaded from the cooked asset only when a nearby hit first disturbs this surface.
USTRUCT()
struct FCombatGroundCell
{
    GENERATED_BODY()
    UPROPERTY() FBox Bounds=FBox(ForceInit);
    UPROPERTY() int32 Material=0;
    UPROPERTY() int32 VertexCount=0;
    UPROPERTY() int32 IndexCount=0;
    UPROPERTY() TArray<uint8> Packed;
};

USTRUCT()
struct FCombatGroundSource
{
    GENERATED_BODY()
    UPROPERTY() uint8 Surface=0;
    UPROPERTY() TArray<FCombatGroundCell> Cells;
};

// A cooked, map-authored allow-list. No need to retain GPU vertex buffers
// on the CPU for every static mesh or read editor mesh descriptions in play.
UCLASS()
class HOMG2_API UCombatGroundData final : public UDataAsset
{
    GENERATED_BODY()
public:
    UPROPERTY() TMap<FName,FCombatGroundSource> Sources;
    static bool Decode(const FCombatGroundCell& Cell,FProcMeshSection& Out);
#if WITH_EDITOR
    bool Bake(UStaticMesh* Mesh,EImpactGround Surface);
#endif
};

struct FCombatCrater
{
    FVector Centre=FVector::ZeroVector;
    float Radius=0, Depth=0, Lip=0, Phase=0;
    EImpactGround Surface=EImpactGround::None;
    static FCombatCrater Make(FVector Centre,EImpactGround Type,FCombatBlastProfile Profile,int32 Seed);
    double Distance(FVector Point) const;
    double Height(double RadialDistance,FVector Point) const;
    bool Disturbs(FVector Point) const;
};

UCLASS()
class HOMG2_API UCombatGroundComponent final : public UActorComponent
{
    GENERATED_BODY()
public:
    UCombatGroundComponent();
    void Bind(UCombatGroundData* Source);
    bool Excavate(FCombatBlast& Blast,int32 RoundSeed);
    EImpactGround SurfaceAt(const FHitResult& Contact,bool& bExcavated) const;
    void ResetGround();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    static FName PavedTag();
    static FName SurfaceTag();
    int32 Count() const;
private:
    UPROPERTY() TObjectPtr<UMaterialInterface> BedMaterial;
    UPROPERTY() TObjectPtr<UMaterialInterface> ChipMaterial;
    UPROPERTY() TObjectPtr<UMaterialInterface> ClodMaterial;
    UPROPERTY() TObjectPtr<UStaticMesh> RubbleMesh;
    UPROPERTY(Transient) TObjectPtr<UCombatGroundData> Data;
    void ShutdownGround();
    TSharedPtr<FCombatGroundRuntime> Runtime;
};
