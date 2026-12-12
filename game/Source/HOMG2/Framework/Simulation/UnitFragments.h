#pragma once

#include "CoreMinimal.h"
#include "MassEntityTypes.h"
#include "UnitFragments.generated.h"

UENUM(BlueprintType)
enum class EUnitTeam : uint8
{
    Neutral,
    Vanguard,
    Opposition
};

UENUM(BlueprintType)
enum class EUnitEquipmentKind : uint8
{
    DirectFire,
    AreaEffect
};

USTRUCT()
struct FUnitIdentityFragment : public FMassFragment
{
    GENERATED_BODY()

    UPROPERTY()
    FGuid MemberId;

    UPROPERTY()
    FGuid BattalionId;

    UPROPERTY()
    EUnitTeam Team = EUnitTeam::Neutral;
};

USTRUCT()
struct FUnitTransformFragment : public FMassFragment
{
    GENERATED_BODY()

    UPROPERTY()
    FVector Location = FVector::ZeroVector;
};

USTRUCT()
struct FUnitHealthFragment : public FMassFragment
{
    GENERATED_BODY()

    UPROPERTY()
    float Current = 1.f;

    UPROPERTY()
    float Maximum = 1.f;
};

USTRUCT()
struct FUnitOrganizationFragment : public FMassFragment
{
    GENERATED_BODY()

    UPROPERTY()
    float Current = 1.f;

    UPROPERTY()
    float Maximum = 1.f;
};

USTRUCT()
struct FUnitEquipmentFragment : public FMassFragment
{
    GENERATED_BODY()

    UPROPERTY()
    EUnitEquipmentKind Kind = EUnitEquipmentKind::DirectFire;

    UPROPERTY()
    float Damage = 0.f;

    UPROPERTY()
    float Range = 0.f;

    UPROPERTY()
    float Radius = 0.f;

    UPROPERTY()
    float HitProbability = 0.10f;

    UPROPERTY()
    float DispersionRadius = 0.f;
};
