#include "M2/M2CombatSimulation.h"

#include "M2/M2SceneService.h"
#include "Misc/SecureHash.h"
#include "M2/M2SceneTypes.h"

namespace
{
constexpr uint32 CombatFnvOffset = 2166136261u;
constexpr uint32 CombatFnvPrime = 16777619u;
constexpr float CombatEyeOffset = 60.f;

uint32 MixValue(uint32 Hash, uint32 Value)
{
    Hash ^= Value;
    Hash *= CombatFnvPrime;
    Hash ^= Hash >> 16;
    return Hash;
}

uint32 MixGuidValue(uint32 Hash, const FGuid& Guid)
{
    Hash = MixValue(Hash, Guid.A);
    Hash = MixValue(Hash, Guid.B);
    Hash = MixValue(Hash, Guid.C);
    Hash = MixValue(Hash, Guid.D);
    return Hash;
}

FVector ComputeScatterOffset(const uint32 StepSeed, const int32 StepIndex,
    const FGuid& ShooterId, const FGuid& TargetId, const float ScatterRadius)
{
    if (!FMath::IsFinite(ScatterRadius) || ScatterRadius <= 0.f) return FVector::ZeroVector;
    uint32 Hash = MixGuidValue(MixGuidValue(CombatFnvOffset, ShooterId), TargetId);
    Hash = MixValue(Hash, StepSeed);
    Hash = MixValue(Hash, static_cast<uint32>(StepIndex));
    FRandomStream ScatterRandom(static_cast<int32>(Hash));
    const float Angle = ScatterRandom.FRandRange(0.f, 2.f * PI);
    const float Radius = FMath::Sqrt(ScatterRandom.FRand()) * ScatterRadius;
    return FVector(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius, 0.f);
}

bool IsOpposingTeam(EUnitTeam Left, EUnitTeam Right)
{
    return (Left == EUnitTeam::Vanguard && Right == EUnitTeam::Opposition) ||
        (Left == EUnitTeam::Opposition && Right == EUnitTeam::Vanguard);
}

bool IsCombatTeam(EUnitTeam Team)
{
    return Team == EUnitTeam::Vanguard || Team == EUnitTeam::Opposition;
}

bool IsAtProtectedCoverFiringPosition(const FM2LocalUnitObservation& Observation)
{
    if (Observation.AtProtectedApproachCount > 0)
    {
        return true;
    }
    constexpr float FiringPositionArrivalTolerance = 140.f;
    return Observation.Candidates.ContainsByPredicate([&Observation](const FM2LocalCandidate& Candidate)
    {
        return Candidate.Kind == EM2LocalCandidateKind::PeekFromCover && Candidate.bFeasible &&
            Candidate.bNavigationProjected && Candidate.bCompletePath &&
            FVector::DistSquared2D(Observation.ObserverLocation, Candidate.Location) <=
                FMath::Square(FiringPositionArrivalTolerance);
    });
}

void AppendU32LittleEndian(TArray<uint8>& Bytes, uint32 Value)
{
    Bytes.Add(static_cast<uint8>(Value & 0xFFu));
    Bytes.Add(static_cast<uint8>((Value >> 8) & 0xFFu));
    Bytes.Add(static_cast<uint8>((Value >> 16) & 0xFFu));
    Bytes.Add(static_cast<uint8>((Value >> 24) & 0xFFu));
}

void AppendGuidLittleEndian(TArray<uint8>& Bytes, const FGuid& Guid)
{
    AppendU32LittleEndian(Bytes, Guid.A);
    AppendU32LittleEndian(Bytes, Guid.B);
    AppendU32LittleEndian(Bytes, Guid.C);
    AppendU32LittleEndian(Bytes, Guid.D);
}

uint32 ReadU32LittleEndian(const uint8* Bytes, int32 Offset)
{
    return static_cast<uint32>(Bytes[Offset]) |
        (static_cast<uint32>(Bytes[Offset + 1]) << 8) |
        (static_cast<uint32>(Bytes[Offset + 2]) << 16) |
        (static_cast<uint32>(Bytes[Offset + 3]) << 24);
}

FGuid ComputeDeterministicGuid(TArray<uint8>& Bytes)
{
    uint8 Digest[16];
    FMD5 Md5;
    Md5.Update(Bytes.GetData(), static_cast<uint64>(Bytes.Num()));
    Md5.Final(Digest);
    return FGuid(ReadU32LittleEndian(Digest, 0), ReadU32LittleEndian(Digest, 4),
        ReadU32LittleEndian(Digest, 8), ReadU32LittleEndian(Digest, 12));
}
}

bool UM2CombatSimulationSubsystem::Configure(AM2SceneService* InSceneService,
    const FM2CombatSimulationConfiguration& InConfiguration, FString* OutDiagnostic)
{
    if (!IsValid(InSceneService))
    {
        if (OutDiagnostic)
        {
            *OutDiagnostic = TEXT("combat requires a valid scene service");
        }
        return false;
    }
    if (InConfiguration.DirectFireCooldownSteps <= 0 ||
        InConfiguration.AreaEffectCooldownSteps <= 0 ||
        !FMath::IsFinite(InConfiguration.MinimumHitProbability) || InConfiguration.MinimumHitProbability < 0.f || InConfiguration.MinimumHitProbability > 1.f ||
        !FMath::IsFinite(InConfiguration.HitProbabilityAtMaximumRange) || InConfiguration.HitProbabilityAtMaximumRange < 0.f || InConfiguration.HitProbabilityAtMaximumRange > 1.f ||
        !FMath::IsFinite(InConfiguration.MovingShooterHitMultiplier) || InConfiguration.MovingShooterHitMultiplier < 0.f || InConfiguration.MovingShooterHitMultiplier > 1.f ||
        !FMath::IsFinite(InConfiguration.MovingTargetHitMultiplier) || InConfiguration.MovingTargetHitMultiplier < 0.f || InConfiguration.MovingTargetHitMultiplier > 1.f ||
        !FMath::IsFinite(InConfiguration.MinimumOrganizationHitMultiplier) || InConfiguration.MinimumOrganizationHitMultiplier < 0.f || InConfiguration.MinimumOrganizationHitMultiplier > 1.f ||
        !FMath::IsFinite(InConfiguration.DirectFireDispersionRangeMultiplier) ||
        InConfiguration.DirectFireDispersionRangeMultiplier < 0.f ||
        InConfiguration.DirectFireDispersionRangeMultiplier > 5.f ||
        !FMath::IsFinite(InConfiguration.MovementDetectionDistance) || InConfiguration.MovementDetectionDistance <= 0.f ||
        InConfiguration.ProjectileRingCapacity <= 0 ||
        InConfiguration.DamageRingCapacity <= 0 ||
        InConfiguration.DiagnosticRingCapacity <= 0)
    {
        if (OutDiagnostic)
        {
            *OutDiagnostic = TEXT("combat cooldowns and ring capacities must be positive integers");
        }
        return false;
    }

    SceneService = InSceneService;
    Configuration = InConfiguration;
    bConfigured = true;
    ResetRun();
    return true;
}

bool UM2CombatSimulationSubsystem::IsConfigured() const
{
    return bConfigured && IsValid(SceneService.Get()) &&
        Configuration.DirectFireCooldownSteps > 0 &&
        Configuration.AreaEffectCooldownSteps > 0 &&
        FMath::IsFinite(Configuration.MinimumHitProbability) &&
        Configuration.MinimumHitProbability >= 0.f && Configuration.MinimumHitProbability <= 1.f &&
        FMath::IsFinite(Configuration.HitProbabilityAtMaximumRange) &&
        Configuration.HitProbabilityAtMaximumRange >= 0.f && Configuration.HitProbabilityAtMaximumRange <= 1.f &&
        FMath::IsFinite(Configuration.MovingShooterHitMultiplier) &&
        Configuration.MovingShooterHitMultiplier >= 0.f && Configuration.MovingShooterHitMultiplier <= 1.f &&
        FMath::IsFinite(Configuration.MovingTargetHitMultiplier) &&
        Configuration.MovingTargetHitMultiplier >= 0.f && Configuration.MovingTargetHitMultiplier <= 1.f &&
        FMath::IsFinite(Configuration.MinimumOrganizationHitMultiplier) &&
        Configuration.MinimumOrganizationHitMultiplier >= 0.f && Configuration.MinimumOrganizationHitMultiplier <= 1.f &&
        FMath::IsFinite(Configuration.DirectFireDispersionRangeMultiplier) &&
        Configuration.DirectFireDispersionRangeMultiplier >= 0.f &&
        Configuration.DirectFireDispersionRangeMultiplier <= 5.f &&
        FMath::IsFinite(Configuration.MovementDetectionDistance) && Configuration.MovementDetectionDistance > 0.f &&
        Configuration.ProjectileRingCapacity > 0 &&
        Configuration.DamageRingCapacity > 0 &&
        Configuration.DiagnosticRingCapacity > 0;
}

void UM2CombatSimulationSubsystem::ResetRun()
{
    ++RunGeneration;
    ProjectileEvents.Reset();
    DamageEvents.Reset();
    Diagnostics.Reset();
    LastFireStepByShooter.Reset();
    PreviousFireLocations.Reset();
    MovingThisStep.Reset();
    ResolvedProjectileIds.Reset();
    DamageEventIds.Reset();
    NextDiagnosticOrdinal = 0;
    LastProcessedStepIndex = INDEX_NONE;
    DroppedProjectileCount = 0;
    TotalProjectileEventsAppended = 0;
    DroppedDamageCount = 0;
    TotalDamageEventsAppended = 0;
    DroppedDiagnosticCount = 0;
    ProjectileChecksum = MixValue(CombatFnvOffset, 0xD1000001u);
    DamageChecksum = MixValue(CombatFnvOffset, 0xD1000002u);
    DiagnosticChecksum = MixValue(CombatFnvOffset, 0xD1000003u);
    CombatChecksum = MixValue(MixValue(ProjectileChecksum, DamageChecksum), DiagnosticChecksum);
}

bool UM2CombatSimulationSubsystem::IsMovingThisStep(const FGuid& MemberId) const
{
    return MovingThisStep.Contains(MemberId);
}

float UM2CombatSimulationSubsystem::ComputeHitProbability(const float BaseProbability,
    const float Distance, const float Range, const float OrganizationRatio,
    const bool bShooterMoving, const bool bTargetMoving,
    const FM2CombatSimulationConfiguration& InConfiguration)
{
    if (!FMath::IsFinite(BaseProbability) || BaseProbability <= 0.f ||
        !FMath::IsFinite(Distance) || Distance < 0.f ||
        !FMath::IsFinite(Range) || Range <= 0.f || Distance > Range)
    {
        return 0.f;
    }
    // An authored 100% profile is reserved for deterministic fixtures and sandbox testing.
    if (BaseProbability >= 1.f) return 1.f;
    const float RangeFraction = FMath::Clamp(Distance / Range, 0.f, 1.f);
    const float RangeFactor = FMath::Lerp(1.f, InConfiguration.HitProbabilityAtMaximumRange, RangeFraction);
    const float OrganizationFactor = FMath::Lerp(InConfiguration.MinimumOrganizationHitMultiplier,
        1.f, FMath::Clamp(OrganizationRatio, 0.f, 1.f));
    const float ShooterMovementFactor = bShooterMoving ? InConfiguration.MovingShooterHitMultiplier : 1.f;
    const float TargetMovementFactor = bTargetMoving ? InConfiguration.MovingTargetHitMultiplier : 1.f;
    const float Modified = BaseProbability * RangeFactor * OrganizationFactor *
        ShooterMovementFactor * TargetMovementFactor;
    return FMath::Clamp(Modified, InConfiguration.MinimumHitProbability, 1.f);
}

float UM2CombatSimulationSubsystem::ComputeDeterministicHitRoll(const uint32 StepSeed,
    const int32 StepIndex, const FGuid& ShooterId, const FGuid& TargetId)
{
    uint32 Hash = MixGuidValue(CombatFnvOffset, ShooterId);
    Hash = MixGuidValue(Hash, TargetId);
    Hash = MixValue(Hash, StepSeed);
    Hash = MixValue(Hash, static_cast<uint32>(StepIndex));
    FRandomStream Random(static_cast<int32>(Hash));
    return Random.GetFraction();
}

uint32 UM2CombatSimulationSubsystem::ComputeStepSeed(uint32 BaseSeed, int32 StepIndex)
{
    uint32 Hash = MixValue(CombatFnvOffset, BaseSeed);
    Hash = MixValue(Hash, static_cast<uint32>(StepIndex));
    return MixValue(Hash, 0x9E3779B9u);
}

FGuid UM2CombatSimulationSubsystem::ComputeProjectileId(uint32 StepSeed, int32 StepIndex,
    const FGuid& ShooterId, EUnitEquipmentKind WeaponKind)
{
    TArray<uint8> CanonicalBytes;
    CanonicalBytes.Reserve(28);
    AppendU32LittleEndian(CanonicalBytes, 0xD100C1A5u); // Schema magic/version.
    AppendU32LittleEndian(CanonicalBytes, StepSeed);
    AppendU32LittleEndian(CanonicalBytes, static_cast<uint32>(StepIndex));
    AppendGuidLittleEndian(CanonicalBytes, ShooterId);
    AppendU32LittleEndian(CanonicalBytes, static_cast<uint32>(WeaponKind));
    return ComputeDeterministicGuid(CanonicalBytes);
}

FGuid UM2CombatSimulationSubsystem::ComputeDamageEventId(const FGuid& ProjectileId,
    const FGuid& TargetId, int32 DamageOrdinal)
{
    TArray<uint8> CanonicalBytes;
    CanonicalBytes.Reserve(40);
    AppendU32LittleEndian(CanonicalBytes, 0xD100DA7A); // Schema magic/version.
    AppendGuidLittleEndian(CanonicalBytes, ProjectileId);
    AppendGuidLittleEndian(CanonicalBytes, TargetId);
    AppendU32LittleEndian(CanonicalBytes, static_cast<uint32>(DamageOrdinal));
    return ComputeDeterministicGuid(CanonicalBytes);
}

const FUnitSimulationSnapshot* UM2CombatSimulationSubsystem::FindSample(
    TConstArrayView<FUnitSimulationSnapshot> Samples, const FGuid& MemberId) const
{
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        if (Sample.MemberId == MemberId)
        {
            return &Sample;
        }
    }
    return nullptr;
}

void UM2CombatSimulationSubsystem::BuildOrderedSamples(
    TConstArrayView<FUnitSimulationSnapshot> Samples,
    TArray<const FUnitSimulationSnapshot*>& OutSamples) const
{
    OutSamples.Reset();
    OutSamples.Reserve(Samples.Num());
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        OutSamples.Add(&Sample);
    }
    OutSamples.Sort([](const FUnitSimulationSnapshot& Left, const FUnitSimulationSnapshot& Right)
    {
        return Left.MemberId < Right.MemberId;
    });
}

bool UM2CombatSimulationSubsystem::ProcessFire(int32 StepIndex, uint32 StepSeed,
    TConstArrayView<FUnitSimulationSnapshot> Samples,
    const TMap<FGuid, FM2LocalUnitObservation>& Observations,
    const TMap<FGuid, bool>* FireEligibility,
    const TMap<FGuid, FGuid>* PreferredFireTargets,
    const TMap<FGuid, float>* FireAccuracyMultipliers)
{
    LastProcessedStepIndex = StepIndex;
    if (!IsConfigured())
    {
        return false;
    }

    TArray<const FUnitSimulationSnapshot*> OrderedSamples;
    BuildOrderedSamples(Samples, OrderedSamples);
    MovingThisStep.Reset();
    const float MovementThresholdSquared = FMath::Square(Configuration.MovementDetectionDistance);
    for (const FUnitSimulationSnapshot* Sample : OrderedSamples)
    {
        if (!Sample->MemberId.IsValid()) continue;
        if (const FVector* PreviousLocation = PreviousFireLocations.Find(Sample->MemberId))
        {
            if (FVector::DistSquared2D(*PreviousLocation, Sample->Location) > MovementThresholdSquared)
            {
                MovingThisStep.Add(Sample->MemberId);
            }
        }
    }
    const int64 AppendedProjectileCountBefore = TotalProjectileEventsAppended;

    struct FTargetCandidate
    {
        const FUnitSimulationSnapshot* Sample = nullptr;
        float Distance = 0.f;
        bool bSuppressiveOnly = false;
    };

    for (const FUnitSimulationSnapshot* Shooter : OrderedSamples)
    {
        if (!Shooter->MemberId.IsValid() || !IsCombatTeam(Shooter->Team))
        {
            continue;
        }
        if (!FMath::IsFinite(Shooter->CurrentHealth) || Shooter->CurrentHealth <= 0.f)
        {
            AddDiagnostic(StepIndex, StepSeed, Shooter->MemberId, EM2CombatDiagnosticCode::ShooterDead,
                FGuid(), TEXT("dead-shooter-not-eligible"));
            continue;
        }

        if (FireEligibility)
        {
            const bool* Eligible = FireEligibility->Find(Shooter->MemberId);
            if (!Eligible || !*Eligible)
            {
                AddDiagnostic(StepIndex, StepSeed, Shooter->MemberId,
                    EM2CombatDiagnosticCode::CoordinationRestricted, FGuid(),
                    TEXT("coordination-role-not-fire-support"));
                continue;
            }
        }

        const FM2LocalUnitObservation* Observation = Observations.Find(Shooter->MemberId);
        if (!Observation || Observation->ObserverId != Shooter->MemberId)
        {
            AddDiagnostic(StepIndex, StepSeed, Shooter->MemberId, EM2CombatDiagnosticCode::NoObservation,
                FGuid(), TEXT("missing-or-mismatched-local-observation"));
            continue;
        }

        const int32 CooldownSteps = Shooter->Equipment.Kind == EUnitEquipmentKind::AreaEffect
            ? Configuration.AreaEffectCooldownSteps : Configuration.DirectFireCooldownSteps;
        if (const int32* LastFireStep = LastFireStepByShooter.Find(Shooter->MemberId))
        {
            const int32 Delta = StepIndex - *LastFireStep;
            if (Delta >= 0 && Delta < CooldownSteps)
            {
                AddDiagnostic(StepIndex, StepSeed, Shooter->MemberId, EM2CombatDiagnosticCode::Cooldown,
                    FGuid(), FString::Printf(TEXT("cooldown-step=%d remaining=%d"), *LastFireStep,
                        CooldownSteps - Delta));
                continue;
            }
        }

        const FUnitEquipmentProfile& Equipment = Shooter->Equipment;
        if (!FMath::IsFinite(Equipment.HitProbability) || Equipment.HitProbability < 0.f ||
            Equipment.HitProbability > 1.f || !FMath::IsFinite(Equipment.DispersionRadius) ||
            Equipment.DispersionRadius < 0.f ||
            !FMath::IsFinite(Equipment.Damage) || Equipment.Damage <= 0.f ||
            !FMath::IsFinite(Equipment.Range) || Equipment.Range <= 0.f ||
            (Equipment.Kind == EUnitEquipmentKind::AreaEffect &&
                (!FMath::IsFinite(Equipment.Radius) || Equipment.Radius <= 0.f)) ||
            (Equipment.Kind != EUnitEquipmentKind::DirectFire && Equipment.Kind != EUnitEquipmentKind::AreaEffect))
        {
            AddDiagnostic(StepIndex, StepSeed, Shooter->MemberId, EM2CombatDiagnosticCode::InvalidEquipment,
                FGuid(), FString::Printf(TEXT("damage=%.3f range=%.3f radius=%.3f kind=%d"),
                    Equipment.Damage, Equipment.Range, Equipment.Radius, static_cast<int32>(Equipment.Kind)));
            continue;
        }

        TArray<FTargetCandidate> Candidates;
        TSet<FGuid> SeenVisibleIds;
        const FGuid* PreferredTargetId = PreferredFireTargets
            ? PreferredFireTargets->Find(Shooter->MemberId) : nullptr;
        const float RangeSquared = FMath::Square(Equipment.Range);
        // Local LOS authorizes direct fire. Shared current contacts may instead
        // receive suppressive fire, but only from a protected cover approach.
        for (const FM2LocalObservedMember& Visible : Observation->LocallyVisibleEnemies)
        {
            if (!Visible.MemberId.IsValid() || SeenVisibleIds.Contains(Visible.MemberId) ||
                (PreferredTargetId && Visible.MemberId != *PreferredTargetId))
            {
                continue;
            }
            SeenVisibleIds.Add(Visible.MemberId);

            const FUnitSimulationSnapshot* Candidate = FindSample(Samples, Visible.MemberId);
            if (!Candidate || !Candidate->MemberId.IsValid() || Candidate->MemberId == Shooter->MemberId ||
                !IsOpposingTeam(Shooter->Team, Candidate->Team) ||
                !FMath::IsFinite(Candidate->CurrentHealth) || Candidate->CurrentHealth <= 0.f)
            {
                continue;
            }

            const float DistanceSquared = FVector::DistSquared(Shooter->Location, Candidate->Location);
            if (DistanceSquared > RangeSquared)
            {
                continue;
            }

            FTargetCandidate Target;
            Target.Sample = Candidate;
            Target.Distance = FMath::Sqrt(DistanceSquared);
            Candidates.Add(Target);
        }

        const bool bHasLocalCover = Observation->PotentialCoverCount > 0;
        const bool bAtProtectedCover = IsAtProtectedCoverFiringPosition(*Observation);
        if (bHasLocalCover && !bAtProtectedCover)
        {
            AddDiagnostic(StepIndex, StepSeed, Shooter->MemberId, EM2CombatDiagnosticCode::CoordinationRestricted,
                PreferredTargetId ? *PreferredTargetId : FGuid(), TEXT("move-to-cover-before-firing"));
            continue;
        }

        if (bAtProtectedCover)
        {
            for (const FM2LocalObservedMember& Shared : Observation->VisibleEnemies)
            {
                if (!Shared.MemberId.IsValid() || SeenVisibleIds.Contains(Shared.MemberId) ||
                    (PreferredTargetId && Shared.MemberId != *PreferredTargetId))
                {
                    continue;
                }
                const FUnitSimulationSnapshot* Candidate = FindSample(Samples, Shared.MemberId);
                if (Candidate && Candidate->CurrentHealth > 0.f &&
                    IsOpposingTeam(Shooter->Team, Candidate->Team))
                {
                    const float Distance = FVector::Dist2D(Shooter->Location, Shared.Location);
                    if (Distance <= Equipment.Range)
                    {
                        FTargetCandidate Target;
                        Target.Sample = Candidate;
                        Target.Distance = Distance;
                        Target.bSuppressiveOnly = true;
                        Candidates.Add(Target);
                    }
                }
            }
        }

        if (Candidates.IsEmpty())
        {
            const EM2CombatDiagnosticCode Code = SeenVisibleIds.IsEmpty()
                ? EM2CombatDiagnosticCode::NoTarget : EM2CombatDiagnosticCode::OutOfRange;
            AddDiagnostic(StepIndex, StepSeed, Shooter->MemberId, Code, FGuid(),
                SeenVisibleIds.IsEmpty() ? TEXT("no-eligible-visible-opponent") : TEXT("visible-opponents-outside-range"));
            continue;
        }

        Candidates.Sort([](const FTargetCandidate& Left, const FTargetCandidate& Right)
        {
            if (Left.Distance != Right.Distance)
            {
                return Left.Distance < Right.Distance;
            }
            return Left.Sample->MemberId < Right.Sample->MemberId;
        });

        const FTargetCandidate& SelectedTarget = Candidates[0];
        const FUnitSimulationSnapshot* PrimaryTarget = SelectedTarget.Sample;
        FM2CombatProjectileEvent Projectile;
        Projectile.ProjectileId = ComputeProjectileId(
            StepSeed, StepIndex, Shooter->MemberId, Shooter->Equipment.Kind);
        Projectile.StepIndex = StepIndex;
        Projectile.StepSeed = static_cast<int64>(StepSeed);
        Projectile.ShooterId = Shooter->MemberId;
        Projectile.WeaponKind = Shooter->Equipment.Kind;
        Projectile.ShooterTeam = Shooter->Team;
        Projectile.PrimaryTargetId = PrimaryTarget->MemberId;
        Projectile.bSuppressiveFire = SelectedTarget.bSuppressiveOnly;
        Projectile.ShooterLocation = Shooter->Location;
        Projectile.AimLocation = PrimaryTarget->Location;
        Projectile.ImpactLocation = Projectile.AimLocation;
        Projectile.Damage = Equipment.Damage;
        Projectile.Range = Equipment.Range;
        Projectile.Radius = Shooter->Equipment.Kind == EUnitEquipmentKind::AreaEffect
            ? Equipment.Radius : 0.f;
        Projectile.DispersionRadius = Equipment.DispersionRadius;
        Projectile.ShotDistanceUU = FVector::Distance(Shooter->Location, PrimaryTarget->Location);
        Projectile.ShooterOrganizationRatio = Shooter->MaximumOrganization > 0.f
            ? FMath::Clamp(Shooter->CurrentOrganization / Shooter->MaximumOrganization, 0.f, 1.f) : 0.f;
        if (const float* AccuracyMultiplier = FireAccuracyMultipliers
            ? FireAccuracyMultipliers->Find(Shooter->MemberId) : nullptr)
        {
            Projectile.ShooterAccuracyMultiplier = FMath::Clamp(*AccuracyMultiplier, 0.f, 1.f);
        }
        Projectile.Outcome = EM2CombatOutcome::NoDamage;

        if (ResolvedProjectileIds.Contains(Projectile.ProjectileId))
        {
            AddDiagnostic(StepIndex, StepSeed, Shooter->MemberId,
                EM2CombatDiagnosticCode::DuplicateProjectile, PrimaryTarget->MemberId,
                FString::Printf(TEXT("projectile=%s"), *Projectile.ProjectileId.ToString(EGuidFormats::Short)));
            continue;
        }

        LastFireStepByShooter.Add(Shooter->MemberId, StepIndex);
        ResolveProjectile(Projectile, Samples);
    }

    for (const FUnitSimulationSnapshot* Sample : OrderedSamples)
    {
        if (Sample->MemberId.IsValid()) PreviousFireLocations.Add(Sample->MemberId, Sample->Location);
    }
    return TotalProjectileEventsAppended > AppendedProjectileCountBefore;
}

bool UM2CombatSimulationSubsystem::ResolveProjectile(const FM2CombatProjectileEvent& InProjectile,
    TConstArrayView<FUnitSimulationSnapshot> Samples)
{
    if (!IsConfigured() || InProjectile.StepIndex < 0 || InProjectile.StepSeed < 0 ||
        InProjectile.StepSeed > MAX_uint32 || !InProjectile.ProjectileId.IsValid() ||
        !InProjectile.ShooterId.IsValid() || !InProjectile.PrimaryTargetId.IsValid())
    {
        AddDiagnostic(InProjectile.StepIndex, InProjectile.StepSeed, InProjectile.ShooterId,
            EM2CombatDiagnosticCode::TargetInvalid, InProjectile.PrimaryTargetId,
            TEXT("invalid-projectile-identity"));
        return false;
    }
    if (ResolvedProjectileIds.Contains(InProjectile.ProjectileId))
    {
        AddDiagnostic(InProjectile.StepIndex, InProjectile.StepSeed, InProjectile.ShooterId,
            EM2CombatDiagnosticCode::DuplicateProjectile, InProjectile.PrimaryTargetId,
            FString::Printf(TEXT("projectile=%s"), *InProjectile.ProjectileId.ToString(EGuidFormats::Short)));
        return false;
    }

    auto Reject = [this, &InProjectile](EM2CombatDiagnosticCode Code, const FString& Detail)
    {
        AddDiagnostic(InProjectile.StepIndex, InProjectile.StepSeed, InProjectile.ShooterId,
            Code, InProjectile.PrimaryTargetId, Detail);
        return false;
    };

    const FUnitSimulationSnapshot* Shooter = FindSample(Samples, InProjectile.ShooterId);
    if (!Shooter || !Shooter->MemberId.IsValid() || !FMath::IsFinite(Shooter->CurrentHealth) ||
        Shooter->CurrentHealth <= 0.f || !IsCombatTeam(Shooter->Team) || Shooter->Team != InProjectile.ShooterTeam)
    {
        return Reject(EM2CombatDiagnosticCode::TargetInvalid, TEXT("resolve-shooter-missing-dead-or-team-mismatch"));
    }
    if (Shooter->Equipment.Kind != InProjectile.WeaponKind)
    {
        return Reject(EM2CombatDiagnosticCode::InvalidEquipment, TEXT("resolve-equipment-kind-mismatch"));
    }

    const FUnitEquipmentProfile& Equipment = Shooter->Equipment;
    const float ExpectedRadius = Equipment.Kind == EUnitEquipmentKind::AreaEffect ? Equipment.Radius : 0.f;
    if (!FMath::IsFinite(Equipment.HitProbability) || Equipment.HitProbability < 0.f ||
        Equipment.HitProbability > 1.f || !FMath::IsFinite(Equipment.DispersionRadius) ||
        Equipment.DispersionRadius < 0.f ||
        !FMath::IsFinite(Equipment.Damage) || Equipment.Damage <= 0.f ||
        !FMath::IsFinite(Equipment.Range) || Equipment.Range <= 0.f ||
        !FMath::IsFinite(Equipment.Radius) || Equipment.Radius < 0.f ||
        (Equipment.Kind == EUnitEquipmentKind::AreaEffect && Equipment.Radius <= 0.f) ||
        !FMath::IsFinite(InProjectile.Damage) || InProjectile.Damage <= 0.f ||
        !FMath::IsFinite(InProjectile.Range) || InProjectile.Range <= 0.f ||
        !FMath::IsFinite(InProjectile.Radius) || InProjectile.Radius < 0.f ||
        !FMath::IsFinite(InProjectile.DispersionRadius) || InProjectile.DispersionRadius < 0.f ||
        !FMath::IsNearlyEqual(InProjectile.DispersionRadius, Equipment.DispersionRadius, 0.01f) ||
        !FMath::IsNearlyEqual(InProjectile.Damage, Equipment.Damage, 0.01f) ||
        !FMath::IsNearlyEqual(InProjectile.Range, Equipment.Range, 0.01f) ||
        !FMath::IsNearlyEqual(InProjectile.Radius, ExpectedRadius, 0.01f))
    {
        return Reject(EM2CombatDiagnosticCode::InvalidEquipment, TEXT("resolve-equipment-values-mismatch-or-invalid"));
    }
    if (InProjectile.ProjectileId != ComputeProjectileId(static_cast<uint32>(InProjectile.StepSeed),
        InProjectile.StepIndex, InProjectile.ShooterId, InProjectile.WeaponKind))
    {
        return Reject(EM2CombatDiagnosticCode::TargetInvalid, TEXT("projectile-id-does-not-match-stable-fields"));
    }
    if (!InProjectile.ShooterLocation.Equals(Shooter->Location, 0.01f))
    {
        return Reject(EM2CombatDiagnosticCode::TargetInvalid, TEXT("projectile-shooter-location-mismatch"));
    }

    const FUnitSimulationSnapshot* PrimaryTarget = FindSample(Samples, InProjectile.PrimaryTargetId);
    if (!PrimaryTarget || !FMath::IsFinite(PrimaryTarget->CurrentHealth) || PrimaryTarget->CurrentHealth <= 0.f ||
        !IsOpposingTeam(Shooter->Team, PrimaryTarget->Team))
    {
        return Reject(EM2CombatDiagnosticCode::TargetInvalid,
            TEXT("primary-target-missing-dead-or-not-opposing"));
    }
    if (!InProjectile.AimLocation.Equals(PrimaryTarget->Location, 0.01f) ||
        !InProjectile.ImpactLocation.Equals(InProjectile.AimLocation, 0.01f))
    {
        return Reject(EM2CombatDiagnosticCode::TargetInvalid, TEXT("aim-or-initial-impact-location-mismatch"));
    }
    if (FVector::DistSquared(Shooter->Location, PrimaryTarget->Location) > FMath::Square(InProjectile.Range))
    {
        return Reject(EM2CombatDiagnosticCode::OutOfRange, TEXT("primary-target-outside-projectile-range"));
    }

    ResolvedProjectileIds.Add(InProjectile.ProjectileId);
    FM2CombatProjectileEvent Projectile = InProjectile;
    // Resolution is canonical: caller-supplied result fields are never trusted or retained.
    Projectile.Outcome = EM2CombatOutcome::NoDamage;
    Projectile.AffectedTargetIds.Reset();
    Projectile.BlockingSceneId.Invalidate();
    Projectile.BlockingActorName.Reset();
    Projectile.Diagnostic.Reset();

    if (Projectile.WeaponKind == EUnitEquipmentKind::DirectFire)
    {
        if (Projectile.bSuppressiveFire)
        {
            Projectile.bShooterMoving = IsMovingThisStep(Projectile.ShooterId);
            Projectile.bTargetMoving = IsMovingThisStep(PrimaryTarget->MemberId);
            Projectile.HitProbability = 0.f;
            Projectile.HitRoll = 1.f;
            Projectile.DispersionRadius = FMath::Max(Equipment.DispersionRadius,
                Projectile.ShotDistanceUU * Configuration.DirectFireDispersionRangeMultiplier);
            Projectile.DispersionRadius = FMath::Max(50.f, Projectile.DispersionRadius);
            Projectile.ImpactLocation = Projectile.AimLocation + ComputeScatterOffset(
                static_cast<uint32>(Projectile.StepSeed), Projectile.StepIndex,
                Projectile.ShooterId, PrimaryTarget->MemberId, Projectile.DispersionRadius);
            Projectile.Outcome = EM2CombatOutcome::Missed;
            Projectile.Diagnostic = TEXT("shared-contact-suppressive-fire-no-direct-damage");
            AddDiagnostic(Projectile.StepIndex, Projectile.StepSeed, Projectile.ShooterId,
                EM2CombatDiagnosticCode::Resolved, Projectile.PrimaryTargetId, Projectile.Diagnostic);
            AppendProjectileEvent(Projectile);
            return false;
        }
        FM2SceneLineOfSightResult Los;
        if (!SceneService->QueryLineOfSight(
            Projectile.ShooterLocation + FVector(0.f, 0.f, CombatEyeOffset),
            PrimaryTarget->Location + FVector(0.f, 0.f, CombatEyeOffset), Los))
        {
            Projectile.Outcome = EM2CombatOutcome::Blocked;
            Projectile.Diagnostic = TEXT("los-query-failed");
            AddDiagnostic(Projectile.StepIndex, Projectile.StepSeed, Projectile.ShooterId,
                EM2CombatDiagnosticCode::LosQueryFailed, Projectile.PrimaryTargetId, Projectile.Diagnostic);
            AppendProjectileEvent(Projectile);
            return false;
        }
        if (Los.bBlocked)
        {
            Projectile.Outcome = EM2CombatOutcome::Blocked;
            Projectile.ImpactLocation = Los.ImpactPoint;
            Projectile.BlockingSceneId = Los.BlockingSceneId;
            Projectile.BlockingActorName = Los.BlockingActorName;
            Projectile.Diagnostic = Los.BlockingSceneId.IsValid()
                ? FString::Printf(TEXT("blocked-by-scene:%s"), *Los.BlockingSceneId.ToString(EGuidFormats::Short))
                : FString::Printf(TEXT("blocked-by-world:%s"), *Los.BlockingActorName);
            AddDiagnostic(Projectile.StepIndex, Projectile.StepSeed, Projectile.ShooterId,
                EM2CombatDiagnosticCode::Blocked, Projectile.PrimaryTargetId, Projectile.Diagnostic,
                Projectile.BlockingSceneId);
            AppendProjectileEvent(Projectile);
            return false;
        }

        Projectile.bShooterMoving = IsMovingThisStep(Projectile.ShooterId);
        Projectile.bTargetMoving = IsMovingThisStep(PrimaryTarget->MemberId);
        Projectile.ShotDistanceUU = FVector::Distance(Shooter->Location, PrimaryTarget->Location);
        Projectile.ShooterOrganizationRatio = Shooter->MaximumOrganization > 0.f
            ? FMath::Clamp(Shooter->CurrentOrganization / Shooter->MaximumOrganization, 0.f, 1.f) : 0.f;
        const float BaseHitProbability = Equipment.HitProbability * Projectile.ShooterAccuracyMultiplier;
        Projectile.HitProbability = ComputeHitProbability(BaseHitProbability,
            Projectile.ShotDistanceUU, Equipment.Range, Projectile.ShooterOrganizationRatio,
            Projectile.bShooterMoving, Projectile.bTargetMoving, Configuration);
        Projectile.HitRoll = ComputeDeterministicHitRoll(static_cast<uint32>(Projectile.StepSeed),
            Projectile.StepIndex, Projectile.ShooterId, PrimaryTarget->MemberId);
        if (Projectile.HitRoll >= Projectile.HitProbability)
        {
            Projectile.DispersionRadius = FMath::Max(Equipment.DispersionRadius,
                Projectile.ShotDistanceUU * Configuration.DirectFireDispersionRangeMultiplier);
            Projectile.DispersionRadius = FMath::Max(50.f, Projectile.DispersionRadius);
            Projectile.ImpactLocation = Projectile.AimLocation + ComputeScatterOffset(
                static_cast<uint32>(Projectile.StepSeed), Projectile.StepIndex,
                Projectile.ShooterId, PrimaryTarget->MemberId, Projectile.DispersionRadius);
            Projectile.Outcome = EM2CombatOutcome::Missed;
            Projectile.Diagnostic = FString::Printf(TEXT("direct-miss:p=%.4f:roll=%.4f"),
                Projectile.HitProbability, Projectile.HitRoll);
            AddDiagnostic(Projectile.StepIndex, Projectile.StepSeed, Projectile.ShooterId,
                EM2CombatDiagnosticCode::Resolved, Projectile.PrimaryTargetId, Projectile.Diagnostic);
            AppendProjectileEvent(Projectile);
            return false;
        }

        Projectile.ImpactLocation = PrimaryTarget->Location;
        Projectile.Outcome = EM2CombatOutcome::Hit;
        Projectile.Diagnostic = FString::Printf(TEXT("resolved-direct-hit:p=%.4f:roll=%.4f"),
            Projectile.HitProbability, Projectile.HitRoll);
        Projectile.AffectedTargetIds.Add(PrimaryTarget->MemberId);
        AddDiagnostic(Projectile.StepIndex, Projectile.StepSeed, Projectile.ShooterId,
            EM2CombatDiagnosticCode::Resolved, Projectile.PrimaryTargetId, Projectile.Diagnostic);
        AppendProjectileEvent(Projectile);

        FM2CombatDamageEvent Damage;
        Damage.DamageEventId = ComputeDamageEventId(Projectile.ProjectileId, PrimaryTarget->MemberId, 0);
        Damage.ProjectileId = Projectile.ProjectileId;
        Damage.StepIndex = Projectile.StepIndex;
        Damage.StepSeed = Projectile.StepSeed;
        Damage.ShooterId = Projectile.ShooterId;
        Damage.TargetId = PrimaryTarget->MemberId;
        Damage.TargetTeam = PrimaryTarget->Team;
        Damage.WeaponKind = EUnitEquipmentKind::DirectFire;
        Damage.ImpactLocation = PrimaryTarget->Location;
        Damage.Damage = Projectile.Damage;
        AppendDamageEvent(Damage);
        return true;
    }

    if (Projectile.WeaponKind == EUnitEquipmentKind::AreaEffect)
    {
        // Use the same range, movement and organization factors to choose whether the
        // shell lands inside its configured dispersion footprint. A failed accuracy roll
        // scatters it beyond the aimed blast radius; actual area damage still resolves at
        // the resulting world impact, so it may strike another unit or harmless ground.
        Projectile.bShooterMoving = IsMovingThisStep(Projectile.ShooterId);
        Projectile.bTargetMoving = IsMovingThisStep(PrimaryTarget->MemberId);
        Projectile.ShotDistanceUU = FVector::Distance(Shooter->Location, PrimaryTarget->Location);
        Projectile.ShooterOrganizationRatio = Shooter->MaximumOrganization > 0.f
            ? FMath::Clamp(Shooter->CurrentOrganization / Shooter->MaximumOrganization, 0.f, 1.f) : 0.f;
        Projectile.HitProbability = ComputeHitProbability(
            Equipment.HitProbability * Projectile.ShooterAccuracyMultiplier,
            Projectile.ShotDistanceUU, Equipment.Range, Projectile.ShooterOrganizationRatio,
            Projectile.bShooterMoving, Projectile.bTargetMoving, Configuration);
        Projectile.HitRoll = ComputeDeterministicHitRoll(static_cast<uint32>(Projectile.StepSeed),
            Projectile.StepIndex, Projectile.ShooterId, PrimaryTarget->MemberId);
        const bool bAccurateAim = Projectile.HitRoll < Projectile.HitProbability;
        const float MissRadius = Projectile.Radius + FMath::Max(Projectile.DispersionRadius, 50.f);
        const float ScatterRadius = bAccurateAim ? Projectile.DispersionRadius : MissRadius;
        if (!bAccurateAim) Projectile.DispersionRadius = ScatterRadius;
        Projectile.ImpactLocation = Projectile.AimLocation + ComputeScatterOffset(
            static_cast<uint32>(Projectile.StepSeed), Projectile.StepIndex, Projectile.ShooterId,
            PrimaryTarget->MemberId, ScatterRadius);
        TArray<const FUnitSimulationSnapshot*> OrderedSamples;
        BuildOrderedSamples(Samples, OrderedSamples);
        struct FAreaTarget
        {
            const FUnitSimulationSnapshot* Sample = nullptr;
            float DistanceSquared = 0.f;
        };
        TArray<FAreaTarget> AreaTargets;
        const float RadiusSquared = FMath::Square(Projectile.Radius);
        for (const FUnitSimulationSnapshot* Candidate : OrderedSamples)
        {
            if (!Candidate->MemberId.IsValid() || Candidate->MemberId == Projectile.ShooterId ||
                !IsOpposingTeam(Projectile.ShooterTeam, Candidate->Team) ||
                !FMath::IsFinite(Candidate->CurrentHealth) || Candidate->CurrentHealth <= 0.f)
            {
                continue;
            }
            const float DistanceSquared = FVector::DistSquared2D(Candidate->Location, Projectile.ImpactLocation);
            if (DistanceSquared > RadiusSquared)
            {
                continue;
            }
            FAreaTarget Target;
            Target.Sample = Candidate;
            Target.DistanceSquared = DistanceSquared;
            AreaTargets.Add(Target);
        }
        AreaTargets.Sort([](const FAreaTarget& Left, const FAreaTarget& Right)
        {
            if (Left.DistanceSquared != Right.DistanceSquared)
            {
                return Left.DistanceSquared < Right.DistanceSquared;
            }
            return Left.Sample->MemberId < Right.Sample->MemberId;
        });

        if (AreaTargets.IsEmpty())
        {
            Projectile.Outcome = EM2CombatOutcome::NoDamage;
            Projectile.Diagnostic = TEXT("area-effect-has-no-eligible-target");
            AddDiagnostic(Projectile.StepIndex, Projectile.StepSeed, Projectile.ShooterId,
                EM2CombatDiagnosticCode::NoTarget, Projectile.PrimaryTargetId, Projectile.Diagnostic);
            AppendProjectileEvent(Projectile);
            return false;
        }

        Projectile.Outcome = EM2CombatOutcome::Hit;
        Projectile.Diagnostic = FString::Printf(TEXT("resolved-area-impact:targets=%d:p=%.4f:roll=%.4f:accurate=%d"),
            AreaTargets.Num(), Projectile.HitProbability, Projectile.HitRoll, bAccurateAim ? 1 : 0);
        for (const FAreaTarget& Target : AreaTargets)
        {
            Projectile.AffectedTargetIds.Add(Target.Sample->MemberId);
        }
        AddDiagnostic(Projectile.StepIndex, Projectile.StepSeed, Projectile.ShooterId,
            EM2CombatDiagnosticCode::Resolved, Projectile.PrimaryTargetId, Projectile.Diagnostic);
        AppendProjectileEvent(Projectile);

        for (int32 Ordinal = 0; Ordinal < AreaTargets.Num(); ++Ordinal)
        {
            const FUnitSimulationSnapshot* Target = AreaTargets[Ordinal].Sample;
            FM2CombatDamageEvent Damage;
            Damage.DamageEventId = ComputeDamageEventId(Projectile.ProjectileId, Target->MemberId, Ordinal);
            Damage.ProjectileId = Projectile.ProjectileId;
            Damage.StepIndex = Projectile.StepIndex;
            Damage.StepSeed = Projectile.StepSeed;
            Damage.ShooterId = Projectile.ShooterId;
            Damage.TargetId = Target->MemberId;
            Damage.TargetTeam = Target->Team;
            Damage.WeaponKind = EUnitEquipmentKind::AreaEffect;
            Damage.ImpactLocation = Projectile.ImpactLocation;
            Damage.Damage = Projectile.Damage;
            AppendDamageEvent(Damage);
        }
        return true;
    }

    Projectile.Outcome = EM2CombatOutcome::NoDamage;
    Projectile.Diagnostic = TEXT("unsupported-weapon-kind");
    AddDiagnostic(Projectile.StepIndex, Projectile.StepSeed, Projectile.ShooterId,
        EM2CombatDiagnosticCode::InvalidEquipment, Projectile.PrimaryTargetId, Projectile.Diagnostic);
    AppendProjectileEvent(Projectile);
    return false;
}

void UM2CombatSimulationSubsystem::AddDiagnostic(int32 StepIndex, int64 StepSeed,
    const FGuid& ShooterId, EM2CombatDiagnosticCode Code, const FGuid& TargetId,
    const FString& Detail, const FGuid& BlockingSceneId)
{
    FM2CombatDiagnostic Diagnostic;
    Diagnostic.StepIndex = StepIndex;
    Diagnostic.StepSeed = static_cast<int64>(StepSeed);
    Diagnostic.ShooterId = ShooterId;
    Diagnostic.TargetId = TargetId;
    Diagnostic.Code = Code;
    Diagnostic.BlockingSceneId = BlockingSceneId;
    Diagnostic.Detail = Detail;

    uint32 Hash = MixValue(CombatFnvOffset, static_cast<uint32>(StepSeed));
    Hash = MixValue(Hash, static_cast<uint32>(StepIndex));
    Hash = MixGuidValue(Hash, ShooterId);
    Hash = MixValue(Hash, static_cast<uint32>(Code));
    Hash = MixValue(Hash, static_cast<uint32>(NextDiagnosticOrdinal++));
    Diagnostic.DiagnosticId = FGuid(Hash, MixValue(Hash, 0xD1000031u),
        MixValue(Hash, 0xD1000032u), MixValue(Hash, 0xD1000033u));
    AppendDiagnostic(Diagnostic);
}

void UM2CombatSimulationSubsystem::AppendProjectileEvent(const FM2CombatProjectileEvent& Event)
{
    ++TotalProjectileEventsAppended;
    ProjectileEvents.Add(Event);
    if (ProjectileEvents.Num() > Configuration.ProjectileRingCapacity)
    {
        ProjectileEvents.RemoveAt(0, 1, EAllowShrinking::No);
        ++DroppedProjectileCount;
    }
    HashProjectileEvent(Event);
}

bool UM2CombatSimulationSubsystem::AppendExternalDamageEvent(const FM2CombatDamageEvent& Event,
    FString* OutDiagnostic)
{
    if (!Event.DamageEventId.IsValid() || !Event.ProjectileId.IsValid() || !Event.TargetId.IsValid() ||
        Event.StepIndex < 0 || !FMath::IsFinite(Event.Damage) || Event.Damage <= 0.f)
    {
        if (OutDiagnostic) *OutDiagnostic = TEXT("invalid-external-damage-event");
        return false;
    }
    if (DamageEventIds.Contains(Event.DamageEventId))
    {
        if (OutDiagnostic)
        {
            *OutDiagnostic = FString::Printf(TEXT("duplicate-external-damage-event:%s"),
                *Event.DamageEventId.ToString(EGuidFormats::Short));
        }
        return false;
    }
    AppendDamageEvent(Event);
    if (OutDiagnostic) OutDiagnostic->Reset();
    return true;
}

void UM2CombatSimulationSubsystem::AppendDamageEvent(const FM2CombatDamageEvent& Event)
{
    ++TotalDamageEventsAppended;
    DamageEventIds.Add(Event.DamageEventId);
    DamageEvents.Add(Event);
    if (DamageEvents.Num() > Configuration.DamageRingCapacity)
    {
        DamageEvents.RemoveAt(0, 1, EAllowShrinking::No);
        ++DroppedDamageCount;
    }
    HashDamageEvent(Event);
}

void UM2CombatSimulationSubsystem::AppendDiagnostic(const FM2CombatDiagnostic& Diagnostic)
{
    Diagnostics.Add(Diagnostic);
    if (Diagnostics.Num() > Configuration.DiagnosticRingCapacity)
    {
        Diagnostics.RemoveAt(0, 1, EAllowShrinking::No);
        ++DroppedDiagnosticCount;
    }
    HashDiagnostic(Diagnostic);
}

void UM2CombatSimulationSubsystem::HashProjectileEvent(const FM2CombatProjectileEvent& Event)
{
    ProjectileChecksum = MixGuidValue(ProjectileChecksum, Event.ProjectileId);
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(Event.StepIndex));
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(Event.StepSeed));
    ProjectileChecksum = MixGuidValue(ProjectileChecksum, Event.ShooterId);
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(Event.WeaponKind));
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(Event.ShooterTeam));
    ProjectileChecksum = MixGuidValue(ProjectileChecksum, Event.PrimaryTargetId);
    for (const FGuid& TargetId : Event.AffectedTargetIds)
    {
        ProjectileChecksum = MixGuidValue(ProjectileChecksum, TargetId);
    }
    ProjectileChecksum = MixVector(ProjectileChecksum, Event.ShooterLocation);
    ProjectileChecksum = MixVector(ProjectileChecksum, Event.AimLocation);
    ProjectileChecksum = MixVector(ProjectileChecksum, Event.ImpactLocation);
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(FMath::RoundToInt(Event.Damage * 1000.f)));
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(FMath::RoundToInt(Event.Range * 1000.f)));
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(FMath::RoundToInt(Event.Radius * 1000.f)));
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(FMath::RoundToInt(Event.HitProbability * 1000000.f)));
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(FMath::RoundToInt(Event.HitRoll * 1000000.f)));
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(FMath::RoundToInt(Event.DispersionRadius * 1000.f)));
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(FMath::RoundToInt(Event.ShotDistanceUU * 1000.f)));
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(FMath::RoundToInt(Event.ShooterOrganizationRatio * 1000000.f)));
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(FMath::RoundToInt(Event.ShooterAccuracyMultiplier * 1000000.f)));
    ProjectileChecksum = MixValue(ProjectileChecksum, Event.bShooterMoving ? 1u : 0u);
    ProjectileChecksum = MixValue(ProjectileChecksum, Event.bTargetMoving ? 1u : 0u);
    ProjectileChecksum = MixValue(ProjectileChecksum, Event.bSuppressiveFire ? 1u : 0u);
    ProjectileChecksum = MixValue(ProjectileChecksum, static_cast<uint32>(Event.Outcome));
    ProjectileChecksum = MixGuidValue(ProjectileChecksum, Event.BlockingSceneId);
    ProjectileChecksum = MixValue(ProjectileChecksum, GetTypeHash(Event.BlockingActorName));
    ProjectileChecksum = MixValue(ProjectileChecksum, GetTypeHash(Event.Diagnostic));
    CombatChecksum = MixValue(MixValue(ProjectileChecksum, DamageChecksum), DiagnosticChecksum);
}

void UM2CombatSimulationSubsystem::HashDamageEvent(const FM2CombatDamageEvent& Event)
{
    DamageChecksum = MixGuidValue(DamageChecksum, Event.DamageEventId);
    DamageChecksum = MixGuidValue(DamageChecksum, Event.ProjectileId);
    DamageChecksum = MixValue(DamageChecksum, static_cast<uint32>(Event.StepIndex));
    DamageChecksum = MixValue(DamageChecksum, static_cast<uint32>(Event.StepSeed));
    DamageChecksum = MixGuidValue(DamageChecksum, Event.ShooterId);
    DamageChecksum = MixGuidValue(DamageChecksum, Event.TargetId);
    DamageChecksum = MixValue(DamageChecksum, static_cast<uint32>(Event.TargetTeam));
    DamageChecksum = MixValue(DamageChecksum, static_cast<uint32>(Event.WeaponKind));
    DamageChecksum = MixVector(DamageChecksum, Event.ImpactLocation);
    DamageChecksum = MixValue(DamageChecksum, static_cast<uint32>(FMath::RoundToInt(Event.Damage * 1000.f)));
    CombatChecksum = MixValue(MixValue(ProjectileChecksum, DamageChecksum), DiagnosticChecksum);
}

void UM2CombatSimulationSubsystem::HashDiagnostic(const FM2CombatDiagnostic& Diagnostic)
{
    DiagnosticChecksum = MixGuidValue(DiagnosticChecksum, Diagnostic.DiagnosticId);
    DiagnosticChecksum = MixValue(DiagnosticChecksum, static_cast<uint32>(Diagnostic.StepIndex));
    DiagnosticChecksum = MixValue(DiagnosticChecksum, static_cast<uint32>(Diagnostic.StepSeed));
    DiagnosticChecksum = MixGuidValue(DiagnosticChecksum, Diagnostic.ShooterId);
    DiagnosticChecksum = MixGuidValue(DiagnosticChecksum, Diagnostic.TargetId);
    DiagnosticChecksum = MixValue(DiagnosticChecksum, static_cast<uint32>(Diagnostic.Code));
    DiagnosticChecksum = MixGuidValue(DiagnosticChecksum, Diagnostic.BlockingSceneId);
    DiagnosticChecksum = MixValue(DiagnosticChecksum, GetTypeHash(Diagnostic.Detail));
    CombatChecksum = MixValue(MixValue(ProjectileChecksum, DamageChecksum), DiagnosticChecksum);
}

uint32 UM2CombatSimulationSubsystem::Mix(uint32 Hash, uint32 Value) const
{
    return MixValue(Hash, Value);
}

uint32 UM2CombatSimulationSubsystem::MixGuid(uint32 Hash, const FGuid& Guid) const
{
    return MixGuidValue(Hash, Guid);
}

uint32 UM2CombatSimulationSubsystem::MixVector(uint32 Hash, const FVector& Vector) const
{
    Hash = MixValue(Hash, static_cast<uint32>(FMath::RoundToInt(Vector.X * 100.f)));
    Hash = MixValue(Hash, static_cast<uint32>(FMath::RoundToInt(Vector.Y * 100.f)));
    Hash = MixValue(Hash, static_cast<uint32>(FMath::RoundToInt(Vector.Z * 100.f)));
    return Hash;
}

FString UM2CombatSimulationSubsystem::GetCombatTranscript() const
{
    FString Transcript = FString::Printf(
        TEXT("COMBAT|proj=%d|appended=%lld|dmg=%d|diag=%d|checksum=%08X|projSum=%08X|dmgSum=%08X|diagSum=%08X|dropped=%d/%d/%d|lastStep=%d\n"),
        ProjectileEvents.Num(), TotalProjectileEventsAppended, DamageEvents.Num(), Diagnostics.Num(), CombatChecksum,
        ProjectileChecksum, DamageChecksum, DiagnosticChecksum,
        DroppedProjectileCount, DroppedDamageCount, DroppedDiagnosticCount, LastProcessedStepIndex);

    for (const FM2CombatProjectileEvent& Event : ProjectileEvents)
    {
        Transcript += FString::Printf(
            TEXT("P|%s|S%d|SEED=%08X|SHOOTER=%s|K=%s|TARGET=%s|AIM=(%.3f,%.3f,%.3f)|IMPACT=(%.3f,%.3f,%.3f)|D=%.3f|R=%.3f|AR=%.3f|P=%.4f|ROLL=%.4f|DISP=%.1f|DIST=%.1fUU|ORG=%.4f|ACC=%.4f|MOVE=%d/%d|SUP=%d|OUT=%s|BLOCK=%s:%s|AFFECTED=%d|DETAIL=%s\n"),
            *Event.ProjectileId.ToString(EGuidFormats::Short), Event.StepIndex, static_cast<uint32>(Event.StepSeed),
            *Event.ShooterId.ToString(EGuidFormats::Short), *WeaponKindText(Event.WeaponKind),
            *Event.PrimaryTargetId.ToString(EGuidFormats::Short),
            Event.AimLocation.X, Event.AimLocation.Y, Event.AimLocation.Z,
            Event.ImpactLocation.X, Event.ImpactLocation.Y, Event.ImpactLocation.Z,
            Event.Damage, Event.Range, Event.Radius,
            Event.HitProbability, Event.HitRoll, Event.DispersionRadius,
            Event.ShotDistanceUU, Event.ShooterOrganizationRatio, Event.ShooterAccuracyMultiplier,
            Event.bShooterMoving ? 1 : 0,
            Event.bTargetMoving ? 1 : 0, Event.bSuppressiveFire ? 1 : 0,
            *OutcomeText(Event.Outcome), *Event.BlockingSceneId.ToString(EGuidFormats::Short),
            *Event.BlockingActorName, Event.AffectedTargetIds.Num(), *Event.Diagnostic);
    }
    for (const FM2CombatDamageEvent& Event : DamageEvents)
    {
        Transcript += FString::Printf(
            TEXT("D|%s|P=%s|S%d|SEED=%08X|SHOOTER=%s|TARGET=%s|TEAM=%d|K=%s|IMPACT=(%.3f,%.3f,%.3f)|D=%.3f\n"),
            *Event.DamageEventId.ToString(EGuidFormats::Short),
            *Event.ProjectileId.ToString(EGuidFormats::Short), Event.StepIndex, static_cast<uint32>(Event.StepSeed),
            *Event.ShooterId.ToString(EGuidFormats::Short), *Event.TargetId.ToString(EGuidFormats::Short),
            static_cast<int32>(Event.TargetTeam), *WeaponKindText(Event.WeaponKind),
            Event.ImpactLocation.X, Event.ImpactLocation.Y, Event.ImpactLocation.Z, Event.Damage);
    }
    for (const FM2CombatDiagnostic& Diagnostic : Diagnostics)
    {
        Transcript += FString::Printf(
            TEXT("X|%s|S%d|SEED=%08X|SHOOTER=%s|TARGET=%s|CODE=%s|BLOCK=%s|DETAIL=%s\n"),
            *Diagnostic.DiagnosticId.ToString(EGuidFormats::Short), Diagnostic.StepIndex, static_cast<uint32>(Diagnostic.StepSeed),
            *Diagnostic.ShooterId.ToString(EGuidFormats::Short), *Diagnostic.TargetId.ToString(EGuidFormats::Short),
            *DiagnosticCodeText(Diagnostic.Code), *Diagnostic.BlockingSceneId.ToString(EGuidFormats::Short),
            *Diagnostic.Detail);
    }
    return Transcript;
}

FString UM2CombatSimulationSubsystem::WeaponKindText(EUnitEquipmentKind Kind)
{
    return Kind == EUnitEquipmentKind::AreaEffect ? TEXT("AreaEffect") : TEXT("DirectFire");
}

FString UM2CombatSimulationSubsystem::OutcomeText(EM2CombatOutcome Outcome)
{
    switch (Outcome)
    {
    case EM2CombatOutcome::Hit: return TEXT("Hit");
    case EM2CombatOutcome::Missed: return TEXT("Missed");
    case EM2CombatOutcome::Blocked: return TEXT("Blocked");
    case EM2CombatOutcome::NoDamage: return TEXT("NoDamage");
    default: return TEXT("Unknown");
    }
}

FString UM2CombatSimulationSubsystem::DiagnosticCodeText(EM2CombatDiagnosticCode Code)
{
    switch (Code)
    {
    case EM2CombatDiagnosticCode::Cooldown: return TEXT("Cooldown");
    case EM2CombatDiagnosticCode::NoObservation: return TEXT("NoObservation");
    case EM2CombatDiagnosticCode::NoTarget: return TEXT("NoTarget");
    case EM2CombatDiagnosticCode::OutOfRange: return TEXT("OutOfRange");
    case EM2CombatDiagnosticCode::InvalidEquipment: return TEXT("InvalidEquipment");
    case EM2CombatDiagnosticCode::DuplicateProjectile: return TEXT("DuplicateProjectile");
    case EM2CombatDiagnosticCode::Blocked: return TEXT("Blocked");
    case EM2CombatDiagnosticCode::Resolved: return TEXT("Resolved");
    case EM2CombatDiagnosticCode::TargetInvalid: return TEXT("TargetInvalid");
    case EM2CombatDiagnosticCode::LosQueryFailed: return TEXT("LosQueryFailed");
    case EM2CombatDiagnosticCode::ShooterDead: return TEXT("ShooterDead");
    case EM2CombatDiagnosticCode::CoordinationRestricted: return TEXT("CoordinationRestricted");
    default: return TEXT("Unknown");
    }
}
