#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Framework/Simulation/UnitFragments.h"
#include "M2UnitMarker.generated.h"

class UMaterialInstanceDynamic;
class UStaticMeshComponent;
class UTextRenderComponent;
class UUnitModel;
class UM2FixedStepSimulation;

// Local presentation for an M2 member. It reads the Mass-backed model by stable member GUID.
UCLASS()
class HOMG2_API AM2UnitMarker : public AActor
{
    GENERATED_BODY()

public:
    AM2UnitMarker();

    bool Initialize(UUnitModel* InModel, const FGuid& InMemberId, const FGuid& InBattalionId,
        EUnitTeam InTeam, const FText& InLabel);
    void BindFixedStepSimulation(UM2FixedStepSimulation* InSimulation);
    FGuid GetMemberId() const { return MemberId; }
    FGuid GetBattalionId() const { return BattalionId; }
    EUnitTeam GetTeam() const { return Team; }

protected:
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    void HandleModelChanged(FGuid ChangedMemberId);
    void Refresh();

    UPROPERTY(VisibleAnywhere, Category = "M2|Unit")
    TObjectPtr<UStaticMeshComponent> MarkerMesh;

    UPROPERTY(VisibleAnywhere, Category = "M2|Unit")
    TObjectPtr<UTextRenderComponent> UnitLabel;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> TeamMaterial;

    TWeakObjectPtr<UUnitModel> Model;
    TWeakObjectPtr<UM2FixedStepSimulation> FixedStepSimulation;
    bool bSimulationWasRunning = false;
    FGuid MemberId;
    FGuid BattalionId;
    EUnitTeam Team = EUnitTeam::Neutral;
    FText Label;
};
