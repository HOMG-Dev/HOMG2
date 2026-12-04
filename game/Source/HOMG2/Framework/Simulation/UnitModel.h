#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "MassEntityManager.h"
#include "Framework/UnitSnapshot.h"
#include "Framework/Simulation/UnitFragments.h"
#include "UnitModel.generated.h"

class UMassEntitySubsystem;

USTRUCT(BlueprintType)
struct HOMG2_API FUnitEquipmentProfile
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unit|Equipment")
    EUnitEquipmentKind Kind = EUnitEquipmentKind::DirectFire;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unit|Equipment", meta = (ClampMin = "0.0"))
    float Damage = 0.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unit|Equipment", meta = (ClampMin = "0.0"))
    float Range = 0.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unit|Equipment", meta = (ClampMin = "0.0"))
    float Radius = 0.f;
};

USTRUCT(BlueprintType)
struct HOMG2_API FUnitSpawnDefinition
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unit")
    FGuid MemberId;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unit")
    FGuid BattalionId;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unit")
    EUnitTeam Team = EUnitTeam::Neutral;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unit")
    FVector Location = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unit", meta = (ClampMin = "0.0"))
    float MaximumHealth = 100.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Unit")
    FUnitEquipmentProfile Equipment;
};

USTRUCT(BlueprintType)
struct HOMG2_API FUnitSimulationSnapshot
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Unit")
    FGuid MemberId;

    UPROPERTY(BlueprintReadOnly, Category = "Unit")
    FGuid BattalionId;

    UPROPERTY(BlueprintReadOnly, Category = "Unit")
    EUnitTeam Team = EUnitTeam::Neutral;

    UPROPERTY(BlueprintReadOnly, Category = "Unit")
    FVector Location = FVector::ZeroVector;

    UPROPERTY(BlueprintReadOnly, Category = "Unit")
    float CurrentHealth = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "Unit")
    float MaximumHealth = 0.f;

    UPROPERTY(BlueprintReadOnly, Category = "Unit")
    FUnitEquipmentProfile Equipment;
};

UCLASS()
class HOMG2_API UUnitModel : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;

    // Authority only, game thread, outside Mass processing. Invalid GUID/false = rejected.
    FGuid CreateUnit(float Maximum);
    // Stable member GUID overload for session-driven M2 entities.
    FGuid CreateUnit(const FUnitSpawnDefinition& Definition);
    // Batch creation is all-or-nothing for validation; duplicate IDs are rejected.
    // CreatedIds records entities attempted by this call so callers can clean up after failure.
    bool CreateUnits(TConstArrayView<FUnitSpawnDefinition> Definitions, TArray<FGuid>* CreatedIds = nullptr);
    bool SetHealth(FGuid Id, float Current);
    bool SetUnitLocation(FGuid Id, const FVector& Location);
    bool SetUnitEquipment(FGuid Id, const FUnitEquipmentProfile& Equipment);
    bool DestroyUnit(FGuid Id);
    bool ReadUnit(FGuid Id, FUnitSnapshot& Out) const;
    bool ReadSimulationUnit(FGuid MemberId, FUnitSimulationSnapshot& Out) const;
    bool HasUnit(FGuid MemberId) const { return Units.Contains(MemberId); }
    int32 GetUnitCount() const { return Units.Num(); }

    DECLARE_EVENT_OneParam(UUnitModel, FChanged, FGuid);
    FChanged& OnChanged() { return Changed; }

private:
    bool CanWrite() const;
    bool IsValidDefinition(const FUnitSpawnDefinition& Definition) const;
    bool IsValidEquipment(const FUnitEquipmentProfile& Equipment) const;
    FGuid CreateEntity(const FUnitSpawnDefinition& Definition);

    FChanged Changed;
    UPROPERTY() TObjectPtr<UMassEntitySubsystem> Mass;
    FMassArchetypeHandle Archetype;
    TMap<FGuid, FMassEntityHandle> Units;
};
