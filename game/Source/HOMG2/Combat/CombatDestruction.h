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

UENUM(BlueprintType)
enum class ECombatStructure : uint8
{
    Ignore, Timber, Light, Metal, Vehicle, Pole, Fixture, Stone, Tree, Masonry, Building, Panel, Cable
};

struct FCombatStructureProfile
{
    ECombatStructure Type=ECombatStructure::Ignore;
    // Trunk radius in authored cm, or strength multiplier for a building.
    float Size=1.f;
    // Wall finishes are supplied by the map. Window trim, furniture and
    // fixtures travel with their floor rather than turning into bricks.
    uint64 WallMaterials=0;
};

struct FCombatOpening
{
    FVector BuildingOrigin;
    FVector Position;
    FVector Normal;
    int32 RemovedCells;
};

struct FCombatGeometryChange
{
    FBox Bounds=FBox(ForceInit);
    TArray<FVector> Access;
    TArray<FCombatOpening> Openings;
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
    // Presentation can track permanent changes without polling collision or inferring holes from debris.
    DECLARE_MULTICAST_DELEGATE_OneParam(FStructureChanged, const FCombatGeometryChange&);
    FStructureChanged OnStructureChanged;
    FSimpleMulticastDelegate OnStructuresRestored;
    // Only registered building and masonry components (including their cut
    // replacements) can be designated. Other vertical obstacles still block.
    static FName WallTag() {return TEXT("Combat.Wall");}
    void Bind(UCombatGroundData* InAtlas,TFunctionRef<FCombatStructureProfile(const UStaticMesh&)> Classify,
              const TArray<TObjectPtr<UMaterialInterface>>& Materials);
    FCombatGeometryChange Strike(const FCombatBlast& Blast,int32 Seed,const TArray<FCombatFighter>& People);
#if WITH_EDITOR
    int32 LastBrickCount=0;
    double LargestBrickCm=0.;
#endif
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
