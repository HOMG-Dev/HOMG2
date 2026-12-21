#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Combat/CombatOrdnance.h"
#include "CombatDestruction.generated.h"

class UCombatGroundData;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UStaticMesh;
struct FCombatDestructionState;
struct FCombatFighter;

enum class ECombatStructure : uint8
{
    Ignore, Timber, Light, Metal, Vehicle, Pole, Fixture, Stone, Tree, Masonry, Building, Panel, Cable
};

struct FCombatStructureProfile
{
    ECombatStructure Type=ECombatStructure::Ignore;
    // Trunk radius in authored cm, or strength multiplier for a building.
    float Size=1.f;
};

struct FCombatGeometryChange
{
    FBox Bounds=FBox(ForceInit);
    TArray<FVector> Access;
    TArray<FBox> Collapsed;
    bool Changed() const {return Bounds.IsValid!=0;}
};

// Map-specific classification stops at Bind. No asset names or map coordinates
// are used by the fracture, support, collapse or collision simulation.
UCLASS()
class HOMG2_API UCombatDestructionComponent final : public UActorComponent
{
    GENERATED_BODY()
public:
    UCombatDestructionComponent();
    void Bind(UCombatGroundData* InAtlas,TFunctionRef<FCombatStructureProfile(const UStaticMesh&)> Classify,
              const TArray<TObjectPtr<UMaterialInterface>>& Materials);
    FCombatGeometryChange Strike(const FCombatBlast& Blast,int32 Seed,const TArray<FCombatFighter>& People);
    void Animate(float Now);
    bool Restore();
    void ShowStem(UInstancedStaticMeshComponent* Layer,int32 Index,bool Visible);
    bool IsFelled(const UInstancedStaticMeshComponent* Grove,int32 Instance) const;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    UPROPERTY() TObjectPtr<UStaticMesh> TrunkShape;
    UPROPERTY(Transient) TObjectPtr<UCombatGroundData> Atlas;
    UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> Palette;
    TSharedPtr<FCombatDestructionState> State;
};
