#pragma once

#include "CoreMinimal.h"
#include "Framework/Simulation/UnitModel.h"

namespace M2SquadSafety
{
struct FBattalionBounds
{
    TArray<FGuid> LivingMemberIds;
    FVector Center = FVector::ZeroVector;
    FVector Forward = FVector::ForwardVector;
    FVector Lateral = FVector::RightVector;
    float MaximumMemberRadius = 0.f;
    float MaximumMemberForwardProjection = 0.f;
    float EnemyFrontlineLimit = TNumericLimits<float>::Max();
    int32 MemberSlot = INDEX_NONE;
    bool bHasLivingOpposition = false;
};

inline FBattalionBounds CalculateBounds(
    const TConstArrayView<FUnitSimulationSnapshot> Samples,
    const FGuid& BattalionId,
    const EUnitTeam Team,
    const FGuid& MemberId,
    const float FrontlineStandoffUU)
{
    FBattalionBounds Bounds;
    TArray<const FUnitSimulationSnapshot*> Members;
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        if (Sample.CurrentHealth > 0.f && Sample.BattalionId == BattalionId && Sample.Team == Team)
        {
            Members.Add(&Sample);
            Bounds.Center += Sample.Location;
            Bounds.LivingMemberIds.Add(Sample.MemberId);
        }
    }

    Bounds.LivingMemberIds.Sort();
    if (!Members.IsEmpty())
    {
        Bounds.Center /= static_cast<double>(Members.Num());
        Bounds.MemberSlot = Bounds.LivingMemberIds.IndexOfByKey(MemberId);
    }

    // FieldGameMode deploys the two forces facing along opposite X directions.
    // An off-axis order, retreat or lost sighting cannot rotate the boundary.
    Bounds.Forward = Team == EUnitTeam::Opposition ? -FVector::ForwardVector : FVector::ForwardVector;
    Bounds.Lateral = FVector(-Bounds.Forward.Y, Bounds.Forward.X, 0.f);

    for (const FUnitSimulationSnapshot* Member : Members)
    {
        const FVector Offset = Member->Location - Bounds.Center;
        Bounds.MaximumMemberRadius = FMath::Max(Bounds.MaximumMemberRadius, Offset.Size2D());
        Bounds.MaximumMemberForwardProjection = FMath::Max(Bounds.MaximumMemberForwardProjection,
            FVector::DotProduct(Offset, Bounds.Forward));
    }

    float NearestEnemyProjection = TNumericLimits<float>::Max();
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        if (Sample.CurrentHealth <= 0.f || Sample.Team == Team || Sample.Team == EUnitTeam::Neutral)
        {
            continue;
        }

        Bounds.bHasLivingOpposition = true;
        NearestEnemyProjection = FMath::Min(NearestEnemyProjection,
            FVector::DotProduct(Sample.Location - Bounds.Center, Bounds.Forward));
    }

    if (Bounds.bHasLivingOpposition)
    {
        Bounds.EnemyFrontlineLimit = NearestEnemyProjection - FMath::Max(0.f, FrontlineStandoffUU);
    }
    return Bounds;
}

inline bool IsBeyondEnemyFrontline(const FBattalionBounds& Bounds, const FVector& Location,
    const float ToleranceUU = 0.f)
{
    return Bounds.bHasLivingOpposition &&
        FVector::DotProduct(Location - Bounds.Center, Bounds.Forward) > Bounds.EnemyFrontlineLimit + ToleranceUU;
}

// Each member may use half the remaining slack from the common snapshot.
// The two simultaneous steps therefore cannot cross the front or split a pair.
inline bool AllowsStep(const FUnitSimulationSnapshot& Unit, const FVector& Candidate,
    TConstArrayView<FUnitSimulationSnapshot> Samples, const float Radius, const float Standoff)
{
    const FVector TwiceStep = (Candidate - Unit.Location) * 2.0;
    const double Sign = Unit.Team == EUnitTeam::Opposition ? -1.0 : 1.0;
    for (const FUnitSimulationSnapshot& Other : Samples)
    {
        if (Other.CurrentHealth <= 0.f || Other.MemberId == Unit.MemberId || Other.Team == EUnitTeam::Neutral) continue;
        const FVector Delta = Other.Location - Unit.Location;
        if (Other.Team != Unit.Team)
        {
            if (Sign * TwiceStep.X > FMath::Max(0.0, Sign * Delta.X - Standoff)) return false;
        }
        else if (Other.BattalionId == Unit.BattalionId &&
            (Delta - TwiceStep).SizeSquared2D() > FMath::Max(Delta.SizeSquared2D(), FMath::Square(2.0 * Radius)))
        {
            return false;
        }
    }
    return true;
}

inline FVector GetFormationSlotOffset(const FBattalionBounds& Bounds, const float SpacingUU)
{
    if (!Bounds.LivingMemberIds.IsValidIndex(Bounds.MemberSlot) || Bounds.LivingMemberIds.Num() <= 1)
    {
        return FVector::ZeroVector;
    }

    const int32 RankCount = (Bounds.LivingMemberIds.Num() + 1) / 2;
    const int32 Rank = Bounds.MemberSlot / 2;
    const float CenteredRank = static_cast<float>(Rank) - (static_cast<float>(RankCount) - 1.f) * 0.5f;
    const bool bSingleMemberLastRank = Bounds.LivingMemberIds.Num() % 2 != 0 &&
        Bounds.MemberSlot == Bounds.LivingMemberIds.Num() - 1;
    const float Column = bSingleMemberLastRank ? 0.f : (Bounds.MemberSlot % 2 == 0 ? -0.5f : 0.5f);
    return -Bounds.Forward * CenteredRank * SpacingUU + Bounds.Lateral * Column * SpacingUU;
}

inline float GetMaximumFormationForwardOffset(const FBattalionBounds& Bounds, const float SpacingUU)
{
    if (Bounds.LivingMemberIds.Num() <= 2)
    {
        return 0.f;
    }
    return (static_cast<float>((Bounds.LivingMemberIds.Num() + 1) / 2) - 1.f) * 0.5f * SpacingUU;
}

inline FVector GetRegroupCenter(const FBattalionBounds& Bounds, const float SpacingUU)
{
    if (!Bounds.bHasLivingOpposition)
    {
        return Bounds.Center;
    }

    const float SafeCenterProjection = Bounds.EnemyFrontlineLimit -
        GetMaximumFormationForwardOffset(Bounds, SpacingUU);
    return Bounds.Center + Bounds.Forward * FMath::Min(0.f, SafeCenterProjection);
}
}
