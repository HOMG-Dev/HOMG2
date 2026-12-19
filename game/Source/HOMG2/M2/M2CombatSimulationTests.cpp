#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "Framework/Simulation/UnitModel.h"
#include "M2/M2BehaviorEvidence.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "Tests/AutomationCommon.h"

namespace
{
FGuid CombatGuid(uint32 Index)
{
    return FGuid(0xD100A001u + Index, 0xD100B001u + Index, 0xD100C001u + Index, 0xD100D001u + Index);
}

FUnitSpawnDefinition MakeCombatDefinition(const FGuid& MemberId, const FGuid& BattalionId,
    EUnitTeam Team, const FVector& Location, EUnitEquipmentKind Kind,
    float Damage, float Range, float Radius)
{
    FUnitSpawnDefinition Definition;
    Definition.MemberId = MemberId;
    Definition.BattalionId = BattalionId;
    Definition.Team = Team;
    Definition.Location = Location;
    Definition.MaximumHealth = 100.f;
    Definition.Equipment.Kind = Kind;
    Definition.Equipment.Damage = Damage;
    Definition.Equipment.Range = Range;
    Definition.Equipment.Radius = Radius;
    Definition.Equipment.HitProbability = 1.f;
    return Definition;
}

TArray<FUnitSimulationSnapshot> ReadCombatSamples(UUnitModel* UnitModel, const TArray<FGuid>& MemberIds)
{
    TArray<FUnitSimulationSnapshot> Samples;
    Samples.Reserve(MemberIds.Num());
    for (const FGuid& MemberId : MemberIds)
    {
        FUnitSimulationSnapshot Unit;
        if (UnitModel->ReadSimulationUnit(MemberId, Unit))
        {
            Samples.Add(Unit);
        }
    }
    return Samples;
}

void AddVisibleSnapshot(FM2LocalUnitObservation& Observation, const FUnitSimulationSnapshot& Unit)
{
    FM2LocalObservedMember Visible;
    Visible.MemberId = Unit.MemberId;
    Visible.BattalionId = Unit.BattalionId;
    Visible.Team = Unit.Team;
    Visible.Location = Unit.Location;
    Visible.Distance = FVector::Dist(Observation.ObserverLocation, Unit.Location);
    Observation.VisibleEnemies.Add(Visible);
    Observation.LocallyVisibleEnemies.Add(Visible);
}

void AddVisibleUnit(FM2LocalUnitObservation& Observation, UUnitModel* UnitModel, const FGuid& MemberId)
{
    FUnitSimulationSnapshot Unit;
    if (UnitModel->ReadSimulationUnit(MemberId, Unit))
    {
        AddVisibleSnapshot(Observation, Unit);
    }
}

FUnitSimulationSnapshot MakeSyntheticNeutral(const FGuid& MemberId, const FVector& Location)
{
    FUnitSimulationSnapshot Unit;
    Unit.MemberId = MemberId;
    Unit.BattalionId = FGuid(0xD100F001u, 0xD100F002u, 0xD100F003u, 0xD100F004u);
    Unit.Team = EUnitTeam::Neutral;
    Unit.Location = Location;
    Unit.CurrentHealth = 100.f;
    Unit.MaximumHealth = 100.f;
    Unit.Equipment.Kind = EUnitEquipmentKind::DirectFire;
    Unit.Equipment.Damage = 10.f;
    Unit.Equipment.Range = 1200.f;
    Unit.Equipment.Radius = 0.f;
    Unit.Equipment.HitProbability = 1.f;
    return Unit;
}

FM2LocalUnitObservation MakeCombatObservation(UUnitModel* UnitModel, const FGuid& ObserverId,
    const TArray<FGuid>& VisibleIds)
{
    FUnitSimulationSnapshot Observer;
    UnitModel->ReadSimulationUnit(ObserverId, Observer);
    FM2LocalUnitObservation Observation;
    Observation.StepIndex = 0;
    Observation.ObserverId = Observer.MemberId;
    Observation.BattalionId = Observer.BattalionId;
    Observation.Team = Observer.Team;
    Observation.ObserverLocation = Observer.Location;
    Observation.ObservationRadius = 5000.f;
    Observation.bSceneBacked = true;
    for (const FGuid& VisibleId : VisibleIds)
    {
        AddVisibleUnit(Observation, UnitModel, VisibleId);
    }
    Observation.VisibleEnemies.Sort([](const FM2LocalObservedMember& Left, const FM2LocalObservedMember& Right)
    {
        if (!FMath::IsNearlyEqual(Left.Distance, Right.Distance, 0.01f)) return Left.Distance < Right.Distance;
        return Left.MemberId < Right.MemberId;
    });
    return Observation;
}

FString ValidateCombatFixture(const TArray<FUnitSpawnDefinition>& Definitions)
{
    TSet<FGuid> SeenIds;
    for (int32 Index = 0; Index < Definitions.Num(); ++Index)
    {
        const FUnitSpawnDefinition& Definition = Definitions[Index];
        if (!Definition.MemberId.IsValid() || SeenIds.Contains(Definition.MemberId))
        {
            return FString::Printf(TEXT("definition[%d] has invalid-or-duplicate MemberId"), Index);
        }
        SeenIds.Add(Definition.MemberId);
        if (!Definition.BattalionId.IsValid() ||
            (Definition.Team != EUnitTeam::Vanguard && Definition.Team != EUnitTeam::Opposition))
        {
            return FString::Printf(TEXT("definition[%d] has invalid battalion or non-combat team"), Index);
        }
        if (!FMath::IsFinite(Definition.Location.X) || !FMath::IsFinite(Definition.Location.Y) ||
            !FMath::IsFinite(Definition.Location.Z) || !FMath::IsFinite(Definition.MaximumHealth) ||
            Definition.MaximumHealth <= 0.f)
        {
            return FString::Printf(TEXT("definition[%d] has non-finite transform or non-positive health"), Index);
        }
        const FUnitEquipmentProfile& Equipment = Definition.Equipment;
        if ((Equipment.Kind != EUnitEquipmentKind::DirectFire && Equipment.Kind != EUnitEquipmentKind::AreaEffect) ||
            !FMath::IsFinite(Equipment.Damage) || Equipment.Damage <= 0.f ||
            !FMath::IsFinite(Equipment.Range) || Equipment.Range <= 0.f ||
            !FMath::IsFinite(Equipment.Radius) || Equipment.Radius < 0.f ||
            !FMath::IsFinite(Equipment.HitProbability) || Equipment.HitProbability < 0.f ||
            Equipment.HitProbability > 1.f)
        {
            return FString::Printf(TEXT("definition[%d] has invalid equipment"), Index);
        }
    }
    return FString();
}

AM2SceneBlocker* SpawnCombatBlocker(UWorld* World, const FVector& Location, const FVector& Scale)
{
    // BlockerMesh is Static for authored scene actors. Runtime test obstacles must
    // receive their final transform before component registration; moving a Static
    // component after SpawnActor leaves it at the default transform.
    const FTransform Transform(FRotator::ZeroRotator, Location, Scale);
    AM2SceneBlocker* Blocker = World->SpawnActorDeferred<AM2SceneBlocker>(
        AM2SceneBlocker::StaticClass(), Transform, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (Blocker)
    {
        Blocker->SetStableId(CombatGuid(900));
        Blocker->SetSceneLabel(TEXT("D1 direct-fire blocker"));
        Blocker->FinishSpawning(Transform);
    }
    return Blocker;
}

AM2SceneCover* SpawnCombatCover(UWorld* World, const FVector& Location, const FVector& Scale)
{
    const FTransform Transform(FRotator::ZeroRotator, Location, Scale);
    AM2SceneCover* Cover = World->SpawnActorDeferred<AM2SceneCover>(
        AM2SceneCover::StaticClass(), Transform, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (Cover)
    {
        Cover->SetStableId(CombatGuid(901));
        Cover->SetSceneLabel(TEXT("D1 direct-fire cover"));
        Cover->FinishSpawning(Transform);
    }
    return Cover;
}

bool HasCombatDiagnostic(const UM2CombatSimulationSubsystem* Combat, EM2CombatDiagnosticCode Code,
    const FGuid& ShooterId = FGuid())
{
    return Combat->GetDiagnostics().ContainsByPredicate([Code, &ShooterId](const FM2CombatDiagnostic& Diagnostic)
    {
        return Diagnostic.Code == Code && (!ShooterId.IsValid() || Diagnostic.ShooterId == ShooterId);
    });
}

const FM2CombatDamageEvent* FindDamageForTarget(const UM2CombatSimulationSubsystem* Combat, const FGuid& TargetId,
    int32 StartIndex = 0)
{
    for (int32 Index = StartIndex; Index < Combat->GetDamageEvents().Num(); ++Index)
    {
        if (Combat->GetDamageEvents()[Index].TargetId == TargetId)
        {
            return &Combat->GetDamageEvents()[Index];
        }
    }
    return nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2CombatConfigurationAndEligibilityTest,
    "HOMG2.M2.CombatSimulation.ConfigurationAndEligibility",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2CombatConfigurationAndEligibilityTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create combat eligibility world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }
    UWorld* World = Wrapper.GetTestWorld();
    UUnitModel* UnitModel = World ? World->GetSubsystem<UUnitModel>() : nullptr;
    UM2CombatSimulationSubsystem* Combat = World
        ? World->GetSubsystem<UM2CombatSimulationSubsystem>() : nullptr;
    AM2SceneService* SceneService = World ? World->SpawnActor<AM2SceneService>() : nullptr;
    if (!TestNotNull(TEXT("Eligibility unit model"), UnitModel) ||
        !TestNotNull(TEXT("Eligibility combat subsystem"), Combat) ||
        !TestNotNull(TEXT("Eligibility scene service"), SceneService) ||
        !TestTrue(TEXT("Begin eligibility world"), Wrapper.BeginPlayInTestWorld()))
    {
        return false;
    }
    SceneService->RefreshScene();

    FM2CombatSimulationConfiguration Invalid = FM2CombatSimulationConfiguration();
    Invalid.DirectFireCooldownSteps = 0;
    FString Diagnostic;
    TestFalse(TEXT("Combat rejects zero direct-fire cooldown"), Combat->Configure(SceneService, Invalid, &Diagnostic));
    TestTrue(TEXT("Invalid config reports a diagnostic"), !Diagnostic.IsEmpty());

    FM2CombatSimulationConfiguration Configuration;
    Configuration.DirectFireCooldownSteps = 2;
    Configuration.AreaEffectCooldownSteps = 2;
    if (!TestTrue(TEXT("Configure valid combat"), Combat->Configure(SceneService, Configuration)))
    {
        return false;
    }

    const FGuid VanguardBattalion(1, 2, 3, 4);
    const FGuid OppositionBattalion(5, 6, 7, 8);
    const FGuid DirectShooter = CombatGuid(1);
    const FGuid Friendly = CombatGuid(2);
    const FGuid OutOfRangeTarget = CombatGuid(3);
    const FGuid DeadTarget = CombatGuid(4);
    const FGuid NoTargetShooter = CombatGuid(5);
    const FGuid DeadShooter = CombatGuid(6);
    const FGuid Neutral = CombatGuid(7);
    TArray<FGuid> MemberIds = {DirectShooter, Friendly, OutOfRangeTarget, DeadTarget,
        NoTargetShooter, DeadShooter};
    TArray<FUnitSpawnDefinition> Definitions = {
        MakeCombatDefinition(DirectShooter, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(0.f, 0.f, 100.f), EUnitEquipmentKind::DirectFire, 25.f, 600.f, 0.f),
        MakeCombatDefinition(Friendly, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(-200.f, 200.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 600.f, 0.f),
        MakeCombatDefinition(OutOfRangeTarget, OppositionBattalion, EUnitTeam::Opposition,
            FVector(2000.f, 0.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 600.f, 0.f),
        MakeCombatDefinition(DeadTarget, OppositionBattalion, EUnitTeam::Opposition,
            FVector(500.f, 0.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 600.f, 0.f),
        MakeCombatDefinition(NoTargetShooter, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(0.f, 500.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 600.f, 0.f),
        MakeCombatDefinition(DeadShooter, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(0.f, 1000.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 600.f, 0.f)
    };
    const FString FixtureDiagnostic = ValidateCombatFixture(Definitions);
    if (!TestEqual(TEXT("Combat eligibility fixture definitions are valid"), FixtureDiagnostic, FString()) ||
        !TestTrue(TEXT("Create combat eligibility units"), UnitModel->CreateUnits(Definitions)) ||
        !TestTrue(TEXT("Mark opposition target dead"), UnitModel->SetHealth(DeadTarget, 0.f)) ||
        !TestTrue(TEXT("Mark vanguard shooter dead"), UnitModel->SetHealth(DeadShooter, 0.f)))
    {
        return false;
    }

    TArray<FUnitSimulationSnapshot> Samples = ReadCombatSamples(UnitModel, MemberIds);
    const FUnitSimulationSnapshot NeutralSample = MakeSyntheticNeutral(Neutral, FVector(500.f, 500.f, 100.f));
    Samples.Add(NeutralSample);
    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(DirectShooter, MakeCombatObservation(UnitModel, DirectShooter,
        {OutOfRangeTarget, DeadTarget}));
    AddVisibleSnapshot(Observations.FindChecked(DirectShooter), NeutralSample);
    Observations.Add(NoTargetShooter, MakeCombatObservation(UnitModel, NoTargetShooter, {}));
    Observations.Add(DeadShooter, MakeCombatObservation(UnitModel, DeadShooter, {DirectShooter}));

    const uint32 StepSeed = UM2CombatSimulationSubsystem::ComputeStepSeed(0xD100E001u, 0);
    TestFalse(TEXT("Eligibility-only step fires no projectile"), Combat->ProcessFire(0, StepSeed, Samples, Observations));
    TestEqual(TEXT("Eligibility-only step has no damage events"), Combat->GetDamageEvents().Num(), 0);
    TestTrue(TEXT("Out-of-range visible enemy is diagnosed"),
        HasCombatDiagnostic(Combat, EM2CombatDiagnosticCode::OutOfRange, DirectShooter));
    TestTrue(TEXT("Empty observation is diagnosed as no target"),
        HasCombatDiagnostic(Combat, EM2CombatDiagnosticCode::NoTarget, NoTargetShooter));
    TestTrue(TEXT("Dead shooter is diagnosed and does not fire"),
        HasCombatDiagnostic(Combat, EM2CombatDiagnosticCode::ShooterDead, DeadShooter));

    const FGuid ProjectileA = UM2CombatSimulationSubsystem::ComputeProjectileId(
        StepSeed, 0, DirectShooter, EUnitEquipmentKind::DirectFire);
    const FGuid ProjectileB = UM2CombatSimulationSubsystem::ComputeProjectileId(
        StepSeed, 0, Friendly, EUnitEquipmentKind::DirectFire);
    const FGuid ProjectileStep1 = UM2CombatSimulationSubsystem::ComputeProjectileId(
        StepSeed, 1, DirectShooter, EUnitEquipmentKind::DirectFire);
    const FGuid ProjectileSeedB = UM2CombatSimulationSubsystem::ComputeProjectileId(
        StepSeed + 1u, 0, DirectShooter, EUnitEquipmentKind::DirectFire);
    TestTrue(TEXT("Projectile IDs differ by shooter"), ProjectileA != ProjectileB);
    TestTrue(TEXT("Projectile IDs differ by step"), ProjectileA != ProjectileStep1);
    TestTrue(TEXT("Projectile IDs differ by seed"), ProjectileA != ProjectileSeedB);
    TestTrue(TEXT("Same stable projectile fields reproduce the same ID"),
        ProjectileA == UM2CombatSimulationSubsystem::ComputeProjectileId(
            StepSeed, 0, DirectShooter, EUnitEquipmentKind::DirectFire));
    const FGuid DamageA = UM2CombatSimulationSubsystem::ComputeDamageEventId(ProjectileA, DeadTarget, 0);
    const FGuid DamageB = UM2CombatSimulationSubsystem::ComputeDamageEventId(ProjectileA, Neutral, 0);
    TestTrue(TEXT("Damage event IDs differ by target"), DamageA != DamageB);

    const int32 ExpectedProjectileTuples = 32 * 16 * 32 * 2;
    TSet<FGuid> ProjectileCollisionCheck;
    ProjectileCollisionCheck.Reserve(ExpectedProjectileTuples);
    bool bAllProjectileIdsValid = true;
    for (uint32 SeedIndex = 1; SeedIndex <= 32; ++SeedIndex)
    {
        for (int32 StepIndex = 0; StepIndex < 16; ++StepIndex)
        {
            for (uint32 MemberIndex = 1; MemberIndex <= 32; ++MemberIndex)
            {
                const FGuid CollisionShooter(0xD1C00000u + MemberIndex, 0xD1C10000u + MemberIndex,
                    0xD1C20000u + MemberIndex, 0xD1C30000u + MemberIndex);
                for (int32 WeaponIndex = 0; WeaponIndex < 2; ++WeaponIndex)
                {
                    const EUnitEquipmentKind CollisionKind = WeaponIndex == 0
                        ? EUnitEquipmentKind::DirectFire : EUnitEquipmentKind::AreaEffect;
                    const FGuid CollisionProjectile = UM2CombatSimulationSubsystem::ComputeProjectileId(
                        SeedIndex * 0x9E3779B9u, StepIndex, CollisionShooter, CollisionKind);
                    bAllProjectileIdsValid = bAllProjectileIdsValid && CollisionProjectile.IsValid();
                    ProjectileCollisionCheck.Add(CollisionProjectile);
                }
            }
        }
    }
    TestTrue(TEXT("All deterministic projectile GUIDs are valid"), bAllProjectileIdsValid);
    TestEqual(TEXT("128-bit projectile GUID regression has no collisions"),
        ProjectileCollisionCheck.Num(), ExpectedProjectileTuples);
    const int32 ExpectedDamageTuples = 128 * 16 * 4;
    TSet<FGuid> DamageCollisionCheck;
    DamageCollisionCheck.Reserve(ExpectedDamageTuples);
    for (uint32 SeedIndex = 1; SeedIndex <= 128; ++SeedIndex)
    {
        const FGuid CollisionShooter(0xD1D00000u + SeedIndex, 0xD1D10000u + SeedIndex,
            0xD1D20000u + SeedIndex, 0xD1D30000u + SeedIndex);
        const FGuid CollisionProjectile = UM2CombatSimulationSubsystem::ComputeProjectileId(
            SeedIndex * 0x85EBCA6Bu, static_cast<int32>(SeedIndex % 31u), CollisionShooter,
            EUnitEquipmentKind::DirectFire);
        for (uint32 TargetIndex = 1; TargetIndex <= 16; ++TargetIndex)
        {
            const FGuid CollisionTarget(0xD1E00000u + TargetIndex, 0xD1E10000u + TargetIndex,
                0xD1E20000u + TargetIndex, 0xD1E30000u + TargetIndex);
            for (int32 Ordinal = 0; Ordinal < 4; ++Ordinal)
            {
                DamageCollisionCheck.Add(UM2CombatSimulationSubsystem::ComputeDamageEventId(
                    CollisionProjectile, CollisionTarget, Ordinal));
            }
        }
    }
    TestEqual(TEXT("128-bit damage GUID regression has no collisions"),
        DamageCollisionCheck.Num(), ExpectedDamageTuples);

    FUnitSimulationSnapshot HealthBefore;
    FUnitSimulationSnapshot HealthAfter;
    UnitModel->ReadSimulationUnit(OutOfRangeTarget, HealthBefore);
    UnitModel->ReadSimulationUnit(OutOfRangeTarget, HealthAfter);
    TestEqual(TEXT("No-eligible-target processing leaves health unchanged"),
        HealthAfter.CurrentHealth, HealthBefore.CurrentHealth);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2CombatDirectFireTest,
    "HOMG2.M2.CombatSimulation.DirectFireCooldownLosAndDedupe",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2CombatDirectFireTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create direct-fire world"), Wrapper.CreateTestWorld(EWorldType::Game)) ||
        !TestNotNull(TEXT("Direct-fire world exists"), Wrapper.GetTestWorld()))
    {
        return false;
    }
    UWorld* World = Wrapper.GetTestWorld();
    UUnitModel* UnitModel = World->GetSubsystem<UUnitModel>();
    UM2CombatSimulationSubsystem* Combat = World->GetSubsystem<UM2CombatSimulationSubsystem>();
    AM2SceneService* SceneService = World->SpawnActor<AM2SceneService>();
    if (!TestNotNull(TEXT("Direct-fire unit model"), UnitModel) ||
        !TestNotNull(TEXT("Direct-fire combat subsystem"), Combat) ||
        !TestNotNull(TEXT("Direct-fire scene service"), SceneService) ||
        !TestTrue(TEXT("Begin direct-fire world"), Wrapper.BeginPlayInTestWorld()))
    {
        return false;
    }

    const FGuid VanguardBattalion(11, 12, 13, 14);
    const FGuid OppositionBattalion(15, 16, 17, 18);
    const FGuid Shooter = CombatGuid(21);
    const FGuid Friendly = CombatGuid(22);
    const FGuid PrimaryTarget = CombatGuid(23);
    const FGuid SecondaryTarget = CombatGuid(24);
    const FGuid DeadTarget = CombatGuid(25);
    const FGuid Neutral = CombatGuid(26);
    const FGuid FarTarget = CombatGuid(27);
    const FGuid OtherFriendly = CombatGuid(28);
    TArray<FGuid> MemberIds = {Shooter, Friendly, PrimaryTarget, SecondaryTarget,
        DeadTarget, FarTarget, OtherFriendly};
    TArray<FUnitSpawnDefinition> Definitions = {
        MakeCombatDefinition(Shooter, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(0.f, 0.f, 100.f), EUnitEquipmentKind::DirectFire, 25.f, 1200.f, 0.f),
        MakeCombatDefinition(Friendly, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(-200.f, 200.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1200.f, 0.f),
        MakeCombatDefinition(PrimaryTarget, OppositionBattalion, EUnitTeam::Opposition,
            FVector(600.f, 0.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1200.f, 0.f),
        MakeCombatDefinition(SecondaryTarget, OppositionBattalion, EUnitTeam::Opposition,
            FVector(700.f, 200.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1200.f, 0.f),
        MakeCombatDefinition(DeadTarget, OppositionBattalion, EUnitTeam::Opposition,
            FVector(550.f, 50.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1200.f, 0.f),
        MakeCombatDefinition(FarTarget, OppositionBattalion, EUnitTeam::Opposition,
            FVector(2500.f, 0.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1200.f, 0.f),
        MakeCombatDefinition(OtherFriendly, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(-600.f, 100.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1200.f, 0.f)
    };
    const FString FixtureDiagnostic = ValidateCombatFixture(Definitions);
    if (!TestEqual(TEXT("Direct-fire fixture definitions are valid"), FixtureDiagnostic, FString()) ||
        !TestTrue(TEXT("Create direct-fire units"), UnitModel->CreateUnits(Definitions)) ||
        !TestTrue(TEXT("Mark direct-fire decoy dead"), UnitModel->SetHealth(DeadTarget, 0.f)))
    {
        return false;
    }

    FM2CombatSimulationConfiguration Configuration;
    Configuration.DirectFireCooldownSteps = 3;
    Configuration.AreaEffectCooldownSteps = 3;
    Configuration.ProjectileRingCapacity = 16;
    Configuration.DamageRingCapacity = 16;
    Configuration.DiagnosticRingCapacity = 128;
    if (!TestTrue(TEXT("Configure direct-fire combat"), Combat->Configure(SceneService, Configuration)))
    {
        return false;
    }
    SceneService->RefreshScene();

    TArray<FUnitSimulationSnapshot> Samples = ReadCombatSamples(UnitModel, MemberIds);
    const FUnitSimulationSnapshot NeutralSample = MakeSyntheticNeutral(Neutral, FVector(500.f, -50.f, 100.f));
    Samples.Add(NeutralSample);
    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(Shooter, MakeCombatObservation(UnitModel, Shooter,
        {PrimaryTarget, SecondaryTarget, DeadTarget, FarTarget}));
    FM2LocalUnitObservation& SharedOnlyObservation = Observations.FindChecked(Shooter);
    SharedOnlyObservation.LocallyVisibleEnemies.Reset();
    SharedOnlyObservation.PotentialCoverCount = 1;
    TMap<FGuid, bool> SharedFireEligibility;
    SharedFireEligibility.Add(Shooter, true);
    TMap<FGuid, FGuid> SharedFireTarget;
    SharedFireTarget.Add(Shooter, PrimaryTarget);
    const uint32 SharedFireSeed = UM2CombatSimulationSubsystem::ComputeStepSeed(0xD100E101u, 0);
    TestFalse(TEXT("Shared contact cannot trigger fire while the shooter is in the open"),
        Combat->ProcessFire(0, SharedFireSeed, Samples, Observations, &SharedFireEligibility, &SharedFireTarget));
    TestTrue(TEXT("Open-field fire is withheld while a cover approach is available"),
        HasCombatDiagnostic(Combat, EM2CombatDiagnosticCode::CoordinationRestricted, Shooter));
    SharedOnlyObservation.AtProtectedApproachCount = 1;
    TestTrue(TEXT("Shared contact triggers suppressive fire after reaching protected cover"),
        Combat->ProcessFire(1, UM2CombatSimulationSubsystem::ComputeStepSeed(0xD100E101u, 1),
            Samples, Observations, &SharedFireEligibility, &SharedFireTarget));
    TestEqual(TEXT("Shared-contact fire never creates direct damage"), Combat->GetDamageEvents().Num(), 0);
    if (TestEqual(TEXT("One suppressive projectile is emitted from cover"),
        Combat->GetProjectileEvents().Num(), 1))
    {
        TestTrue(TEXT("Projectile is marked suppressive"), Combat->GetProjectileEvents()[0].bSuppressiveFire);
        TestEqual(TEXT("Suppressive projectile cannot resolve as a hit"),
            Combat->GetProjectileEvents()[0].Outcome, EM2CombatOutcome::Missed);
        TestEqual(TEXT("Suppressive shot keeps the commander-selected shared target"),
            Combat->GetProjectileEvents()[0].PrimaryTargetId, PrimaryTarget);
    }
    TestTrue(TEXT("A protected soldier can suppress from shared battalion contacts without a coordinated shooter assignment"),
        Combat->ProcessFire(4, UM2CombatSimulationSubsystem::ComputeStepSeed(0xD100E101u, 4),
            Samples, Observations, &SharedFireEligibility));
    TestEqual(TEXT("Fallback shared-contact suppression still causes no direct damage"),
        Combat->GetDamageEvents().Num(), 0);
    TestTrue(TEXT("Fallback shot is marked suppressive"),
        Combat->GetProjectileEvents().Num() == 2 && Combat->GetProjectileEvents()[1].bSuppressiveFire);
    Combat->ResetRun();
    SharedOnlyObservation = MakeCombatObservation(UnitModel, Shooter,
        {PrimaryTarget, SecondaryTarget, DeadTarget, FarTarget});
    Observations.Add(Shooter, SharedOnlyObservation);
    AddVisibleSnapshot(Observations.FindChecked(Shooter), NeutralSample);
    const uint32 BaseSeed = 0xD100E101u;
    const uint32 Step0Seed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed, 0);

    TestTrue(TEXT("Clear-line direct fire resolves"), Combat->ProcessFire(0, Step0Seed, Samples, Observations));
    if (!TestEqual(TEXT("Clear line emits one projectile"), Combat->GetProjectileEvents().Num(), 1) ||
        !TestEqual(TEXT("Direct fire damages exactly one target"), Combat->GetDamageEvents().Num(), 1))
    {
        return false;
    }
    const FM2CombatProjectileEvent& FirstProjectile = Combat->GetProjectileEvents()[0];
    TestEqual(TEXT("Direct projectile resolves as hit"), FirstProjectile.Outcome, EM2CombatOutcome::Hit);
    TestEqual(TEXT("Direct projectile selects nearest enemy"), FirstProjectile.PrimaryTargetId, PrimaryTarget);
    TestEqual(TEXT("Direct projectile has one affected target"), FirstProjectile.AffectedTargetIds.Num(), 1);
    const FM2CombatDamageEvent* PrimaryDamage = FindDamageForTarget(Combat, PrimaryTarget);
    if (!TestNotNull(TEXT("Primary target damage event exists"), PrimaryDamage))
    {
        return false;
    }
    TestEqual(TEXT("Damage equals equipment value"), PrimaryDamage->Damage, 25.f);
    TestFalse(TEXT("Secondary enemy is not hit by direct fire"),
        Combat->GetDamageEvents().ContainsByPredicate([&SecondaryTarget](const FM2CombatDamageEvent& Event)
        {
            return Event.TargetId == SecondaryTarget;
        }));

    const int32 ProjectileCount = Combat->GetProjectileEvents().Num();
    const int32 DamageCount = Combat->GetDamageEvents().Num();
    TestFalse(TEXT("Explicit duplicate resolution is rejected"),
        Combat->ResolveProjectileForTest(FirstProjectile, Samples));
    TestEqual(TEXT("Duplicate resolution does not duplicate projectile events"),
        Combat->GetProjectileEvents().Num(), ProjectileCount);
    TestEqual(TEXT("Duplicate resolution does not duplicate damage events"),
        Combat->GetDamageEvents().Num(), DamageCount);
    TestTrue(TEXT("Duplicate resolution is diagnosed"),
        HasCombatDiagnostic(Combat, EM2CombatDiagnosticCode::DuplicateProjectile, Shooter));

    Combat->ProcessFire(0, Step0Seed, Samples, Observations);
    TestEqual(TEXT("Same-step reentry remains cooldown-gated"), Combat->GetProjectileEvents().Num(), 1);
    const uint32 Step1Seed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed, 1);
    Combat->ProcessFire(1, Step1Seed, Samples, Observations);
    TestEqual(TEXT("Cooldown suppresses the next fixed step"), Combat->GetProjectileEvents().Num(), 1);
    const uint32 Step2Seed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed, 2);
    Combat->ProcessFire(2, Step2Seed, Samples, Observations);
    TestEqual(TEXT("Cooldown remains active before the configured boundary"), Combat->GetProjectileEvents().Num(), 1);

    AM2SceneBlocker* Blocker = SpawnCombatBlocker(World, FVector(300.f, 0.f, 150.f),
        FVector(0.35f, 3.f, 2.5f));
    if (!TestNotNull(TEXT("Spawn direct-fire blocker"), Blocker))
    {
        return false;
    }
    const FGuid BlockerId = Blocker->GetStableId();
    SceneService->RefreshScene();
    FM2SceneLineOfSightResult BlockerPreflight;
    TestTrue(TEXT("Blocker preflight LOS query succeeds"),
        SceneService->QueryLineOfSight(FVector(0.f, 0.f, 160.f), FVector(600.f, 0.f, 160.f),
            BlockerPreflight));
    TestTrue(TEXT("Blocker preflight LOS is blocked"), BlockerPreflight.bBlocked);
    TestEqual(TEXT("Blocker preflight preserves the scene GUID"), BlockerPreflight.BlockingSceneId, BlockerId);
    const uint32 Step3Seed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed, 3);
    const bool bBlockedAppend = Combat->ProcessFire(3, Step3Seed, Samples, Observations);
    TestTrue(TEXT("Blocked projectile append reports success"), bBlockedAppend);
    TestEqual(TEXT("Cooldown boundary permits another shot"), Combat->GetProjectileEvents().Num(), 2);
    TestEqual(TEXT("Blocker produces no additional damage event"), Combat->GetDamageEvents().Num(), 1);
    TestEqual(TEXT("Blocker causes blocked outcome"), Combat->GetProjectileEvents()[1].Outcome,
        EM2CombatOutcome::Blocked);
    TestEqual(TEXT("Blocker identity is preserved"), Combat->GetProjectileEvents()[1].BlockingSceneId, BlockerId);

    const uint32 Step4Seed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed, 4);
    TestFalse(TEXT("Cooldown-only call reports no projectile append"),
        Combat->ProcessFire(4, Step4Seed, Samples, Observations));
    TestEqual(TEXT("Blocked shot still consumes cooldown"), Combat->GetProjectileEvents().Num(), 2);
    TestTrue(TEXT("Blocked shot cooldown is diagnosed"),
        HasCombatDiagnostic(Combat, EM2CombatDiagnosticCode::Cooldown, Shooter));

    Blocker->Destroy();
    SceneService->RefreshScene();
    AM2SceneWire* Wire = SceneService->PlaceWire(FVector(300.f, 0.f, 150.f),
        FVector(20.f, 300.f, 100.f), FRotator::ZeroRotator, CombatGuid(902));
    if (!TestNotNull(TEXT("Spawn active wire across direct-fire LOS"), Wire))
    {
        return false;
    }
    SceneService->RefreshScene();
    const uint32 Step6Seed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed, 6);
    TestTrue(TEXT("Wire-crossing shot reports projectile append"),
        Combat->ProcessFire(6, Step6Seed, Samples, Observations));
    TestEqual(TEXT("A clear shot after cooldown is emitted"), Combat->GetProjectileEvents().Num(), 3);
    TestEqual(TEXT("Active wire does not block combat LOS"), Combat->GetProjectileEvents()[2].Outcome,
        EM2CombatOutcome::Hit);
    TestEqual(TEXT("Wire-ignored shot emits damage"), Combat->GetDamageEvents().Num(), 2);
    TestEqual(TEXT("Active wire is not reported as a blocker"),
        Combat->GetProjectileEvents()[2].BlockingSceneId, FGuid());

    SceneService->RemoveWire(Wire->GetStableId(), true);
    SceneService->RefreshScene();
    AM2SceneCover* Cover = SpawnCombatCover(World, FVector(300.f, 0.f, 150.f),
        FVector(0.45f, 4.f, 2.5f));
    if (!TestNotNull(TEXT("Spawn blocking cover"), Cover))
    {
        return false;
    }
    const FGuid CoverId = Cover->GetStableId();
    SceneService->RefreshScene();
    FM2SceneLineOfSightResult CoverPreflight;
    TestTrue(TEXT("Cover preflight LOS query succeeds"),
        SceneService->QueryLineOfSight(FVector(0.f, 0.f, 160.f), FVector(600.f, 0.f, 160.f),
            CoverPreflight));
    TestTrue(TEXT("Cover preflight LOS is blocked"), CoverPreflight.bBlocked);
    TestEqual(TEXT("Cover preflight preserves the scene GUID"), CoverPreflight.BlockingSceneId, CoverId);
    const uint32 Step9Seed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed, 9);
    TestTrue(TEXT("Cover-blocked projectile append reports success"),
        Combat->ProcessFire(9, Step9Seed, Samples, Observations));
    TestEqual(TEXT("Cover-obstructed shot is emitted"), Combat->GetProjectileEvents().Num(), 4);
    TestEqual(TEXT("Cover blocks direct damage"), Combat->GetDamageEvents().Num(), 2);
    TestEqual(TEXT("Cover causes blocked outcome"), Combat->GetProjectileEvents()[3].Outcome,
        EM2CombatOutcome::Blocked);
    TestEqual(TEXT("Cover identity is preserved"), Combat->GetProjectileEvents()[3].BlockingSceneId, CoverId);

    Cover->Destroy();
    SceneService->RefreshScene();

    const int32 DamageBeforeForgedReplay = Combat->GetDamageEvents().Num();
    const int32 ProjectileBeforeForgedReplay = Combat->GetProjectileEvents().Num();
    const uint32 ForgedStepSeed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed, 12);
    FUnitSimulationSnapshot ForgedShooterSample;
    TestTrue(TEXT("Read forged replay shooter"), UnitModel->ReadSimulationUnit(Shooter, ForgedShooterSample));
    FM2CombatProjectileEvent ForgedProjectile;
    ForgedProjectile.StepIndex = 12;
    ForgedProjectile.StepSeed = static_cast<int64>(ForgedStepSeed);
    ForgedProjectile.ShooterId = Shooter;
    ForgedProjectile.WeaponKind = EUnitEquipmentKind::DirectFire;
    ForgedProjectile.ShooterTeam = EUnitTeam::Vanguard;
    ForgedProjectile.PrimaryTargetId = PrimaryTarget;
    ForgedProjectile.ShooterLocation = ForgedShooterSample.Location;
    FUnitSimulationSnapshot ForgedTargetSample;
    TestTrue(TEXT("Read forged replay target"), UnitModel->ReadSimulationUnit(PrimaryTarget, ForgedTargetSample));
    ForgedProjectile.AimLocation = ForgedTargetSample.Location;
    ForgedProjectile.ImpactLocation = ForgedTargetSample.Location;
    ForgedProjectile.Damage = 25.f;
    ForgedProjectile.Range = 1200.f;
    ForgedProjectile.Radius = 0.f;
    ForgedProjectile.ProjectileId = UM2CombatSimulationSubsystem::ComputeProjectileId(
        ForgedStepSeed, 12, Shooter, EUnitEquipmentKind::DirectFire);

    FM2CombatProjectileEvent ForgedEvent = ForgedProjectile;
    ForgedEvent.ShooterTeam = EUnitTeam::Opposition;
    TestFalse(TEXT("Resolve rejects forged shooter team"), Combat->ResolveProjectileForTest(ForgedEvent, Samples));
    TestEqual(TEXT("Forged team rejection emits no projectile"), Combat->GetProjectileEvents().Num(),
        ProjectileBeforeForgedReplay);
    TestEqual(TEXT("Forged team rejection emits no damage"), Combat->GetDamageEvents().Num(),
        DamageBeforeForgedReplay);

    ForgedEvent = ForgedProjectile;
    ForgedEvent.Damage = 999.f;
    TestFalse(TEXT("Resolve rejects forged damage"), Combat->ResolveProjectileForTest(ForgedEvent, Samples));
    TestEqual(TEXT("Forged damage rejection emits no projectile"), Combat->GetProjectileEvents().Num(),
        ProjectileBeforeForgedReplay);
    TestEqual(TEXT("Forged damage rejection emits no damage"), Combat->GetDamageEvents().Num(),
        DamageBeforeForgedReplay);

    ForgedEvent = ForgedProjectile;
    ForgedEvent.ShooterLocation += FVector(500.f, 0.f, 0.f);
    TestFalse(TEXT("Resolve rejects forged shooter location"), Combat->ResolveProjectileForTest(ForgedEvent, Samples));
    TestEqual(TEXT("Forged shooter rejection emits no damage"), Combat->GetDamageEvents().Num(),
        DamageBeforeForgedReplay);

    ForgedEvent = ForgedProjectile;
    ForgedEvent.ImpactLocation += FVector(0.f, 500.f, 0.f);
    TestFalse(TEXT("Resolve rejects forged impact location"), Combat->ResolveProjectileForTest(ForgedEvent, Samples));
    TestEqual(TEXT("Forged impact rejection emits no damage"), Combat->GetDamageEvents().Num(),
        DamageBeforeForgedReplay);

    ForgedEvent = ForgedProjectile;
    ForgedEvent.ProjectileId = FGuid(0xBAD00001u, 0xBAD00002u, 0xBAD00003u, 0xBAD00004u);
    TestFalse(TEXT("Resolve rejects a projectile ID not derived from stable fields"),
        Combat->ResolveProjectileForTest(ForgedEvent, Samples));
    TestEqual(TEXT("Forged ID rejection emits no damage"), Combat->GetDamageEvents().Num(),
        DamageBeforeForgedReplay);

    const FUnitEquipmentProfile OriginalShooterEquipment = ForgedShooterSample.Equipment;
    FUnitEquipmentProfile ChangedEquipment;
    ChangedEquipment.Kind = EUnitEquipmentKind::AreaEffect;
    ChangedEquipment.Damage = 20.f;
    ChangedEquipment.Range = 1800.f;
    ChangedEquipment.Radius = 300.f;
    TestTrue(TEXT("Temporarily change forged replay shooter equipment"),
        UnitModel->SetUnitEquipment(Shooter, ChangedEquipment));
    const TArray<FUnitSimulationSnapshot> ChangedEquipmentSamples = ReadCombatSamples(UnitModel, MemberIds);
    TestFalse(TEXT("Resolve revalidates current equipment kind"),
        Combat->ResolveProjectileForTest(ForgedProjectile, ChangedEquipmentSamples));
    TestEqual(TEXT("Equipment-mismatch rejection emits no damage"), Combat->GetDamageEvents().Num(),
        DamageBeforeForgedReplay);
    TestTrue(TEXT("Restore forged replay shooter equipment"),
        UnitModel->SetUnitEquipment(Shooter, OriginalShooterEquipment));

    const FVector OriginalTargetLocation = ForgedTargetSample.Location;
    TestTrue(TEXT("Temporarily move forged target outside projectile range"),
        UnitModel->SetUnitLocation(PrimaryTarget, FVector(2000.f, 0.f, 100.f)));
    const TArray<FUnitSimulationSnapshot> OutOfRangeSamples = ReadCombatSamples(UnitModel, MemberIds);
    FUnitSimulationSnapshot MovedTargetSample;
    TestTrue(TEXT("Read moved forged target"), UnitModel->ReadSimulationUnit(PrimaryTarget, MovedTargetSample));
    FM2CombatProjectileEvent OutOfRangeForgedEvent = ForgedProjectile;
    OutOfRangeForgedEvent.AimLocation = MovedTargetSample.Location;
    OutOfRangeForgedEvent.ImpactLocation = MovedTargetSample.Location;
    TestFalse(TEXT("Resolve revalidates current target range"),
        Combat->ResolveProjectileForTest(OutOfRangeForgedEvent, OutOfRangeSamples));
    TestEqual(TEXT("Out-of-range rejection emits no damage"), Combat->GetDamageEvents().Num(),
        DamageBeforeForgedReplay);
    TestTrue(TEXT("Restore forged target location"),
        UnitModel->SetUnitLocation(PrimaryTarget, OriginalTargetLocation));

    FM2CombatProjectileEvent InvalidSeedProjectile = ForgedProjectile;
    InvalidSeedProjectile.StepSeed = -1;
    TestFalse(TEXT("Resolve rejects a negative 64-bit step seed"),
        Combat->ResolveProjectileForTest(InvalidSeedProjectile, Samples));
    TestEqual(TEXT("Negative-seed rejection emits no damage"), Combat->GetDamageEvents().Num(),
        DamageBeforeForgedReplay);

    InvalidSeedProjectile.StepSeed = static_cast<int64>(MAX_uint32) + 1;
    TestFalse(TEXT("Resolve rejects a step seed larger than uint32"),
        Combat->ResolveProjectileForTest(InvalidSeedProjectile, Samples));
    TestEqual(TEXT("Overflow-seed rejection emits no damage"), Combat->GetDamageEvents().Num(),
        DamageBeforeForgedReplay);

    TestTrue(TEXT("Mark shooter dead for forged replay"), UnitModel->SetHealth(Shooter, 0.f));
    const TArray<FUnitSimulationSnapshot> DeadShooterSamples = ReadCombatSamples(UnitModel, MemberIds);
    TestFalse(TEXT("Resolve revalidates shooter death"), Combat->ResolveProjectileForTest(ForgedProjectile, DeadShooterSamples));
    TestEqual(TEXT("Dead-shooter replay emits no damage"), Combat->GetDamageEvents().Num(),
        DamageBeforeForgedReplay);
    TestTrue(TEXT("Restore shooter health after forged replay"), UnitModel->SetHealth(Shooter, 100.f));
    const TArray<FUnitSimulationSnapshot> RestoredSamples = ReadCombatSamples(UnitModel, MemberIds);

    FM2CombatProjectileEvent SanitizedForgedProjectile = ForgedProjectile;
    SanitizedForgedProjectile.Outcome = EM2CombatOutcome::Blocked;
    SanitizedForgedProjectile.AffectedTargetIds = {Neutral, Friendly};
    SanitizedForgedProjectile.BlockingSceneId = FGuid(0xBAD10001u, 0xBAD10002u, 0xBAD10003u, 0xBAD10004u);
    SanitizedForgedProjectile.BlockingActorName = TEXT("forged-blocker");
    SanitizedForgedProjectile.Diagnostic = TEXT("forged-result-text");
    TestTrue(TEXT("Fully validated replay projectile resolves"),
        Combat->ResolveProjectileForTest(SanitizedForgedProjectile, RestoredSamples));
    TestEqual(TEXT("Validated replay emits one projectile"), Combat->GetProjectileEvents().Num(),
        ProjectileBeforeForgedReplay + 1);
    TestEqual(TEXT("Validated replay emits one damage event"), Combat->GetDamageEvents().Num(),
        DamageBeforeForgedReplay + 1);
    const FM2CombatProjectileEvent& ReplayedProjectile = Combat->GetProjectileEvents().Last();
    TestEqual(TEXT("Resolution recomputes hit outcome instead of trusting caller input"),
        ReplayedProjectile.Outcome, EM2CombatOutcome::Hit);
    TestEqual(TEXT("Resolution rebuilds affected targets from canonical samples"),
        ReplayedProjectile.AffectedTargetIds.Num(), 1);
    TestEqual(TEXT("Resolution ignores forged affected targets"),
        ReplayedProjectile.AffectedTargetIds[0], PrimaryTarget);
    TestEqual(TEXT("Resolution clears forged blocking scene state"),
        ReplayedProjectile.BlockingSceneId, FGuid());
    TestEqual(TEXT("Resolution clears forged blocking actor text"),
        ReplayedProjectile.BlockingActorName, FString());
    TestTrue(TEXT("Resolution records recomputed hit probability and roll"),
        ReplayedProjectile.Diagnostic.StartsWith(TEXT("resolved-direct-hit:p=")));
    TestTrue(TEXT("Resolved shot retains its chance metadata"),
        ReplayedProjectile.HitProbability > 0.f && ReplayedProjectile.HitRoll >= 0.f && ReplayedProjectile.HitRoll < 1.f);

    Combat->ResetRun();
    const uint32 ReplaySeed = UM2CombatSimulationSubsystem::ComputeStepSeed(0xD100E102u, 0);
    Combat->ProcessFire(0, ReplaySeed, Samples, Observations);
    const uint32 FirstChecksum = Combat->GetCombatChecksum();
    const FString FirstTranscript = Combat->GetCombatTranscript();
    Combat->ResetRun();
    Combat->ProcessFire(0, ReplaySeed, Samples, Observations);
    TestEqual(TEXT("Same-seed direct replay checksum is deterministic"), Combat->GetCombatChecksum(), FirstChecksum);
    TestEqual(TEXT("Same-seed direct replay transcript is deterministic"),
        Combat->GetCombatTranscript(), FirstTranscript);

    FUnitEquipmentProfile LowAccuracyProfile = Definitions[0].Equipment;
    LowAccuracyProfile.HitProbability = 0.01f;
    TestTrue(TEXT("Apply low-probability profile for integration volley"),
        UnitModel->SetUnitEquipment(Shooter, LowAccuracyProfile));
    Configuration.ProjectileRingCapacity = 256;
    Configuration.DamageRingCapacity = 256;
    TestTrue(TEXT("Reconfigure larger direct-fire telemetry rings"), Combat->Configure(SceneService, Configuration));
    Samples = ReadCombatSamples(UnitModel, MemberIds);
    Observations.FindChecked(Shooter) = MakeCombatObservation(UnitModel, Shooter,
        {PrimaryTarget, SecondaryTarget, DeadTarget, FarTarget});
    int32 LowAccuracyMisses = 0;
    int32 LowAccuracyHits = 0;
    for (int32 Shot = 0; Shot < 100; ++Shot)
    {
        const int32 ShotStep = Shot * Configuration.DirectFireCooldownSteps;
        const uint32 ShotSeed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed + 7u, ShotStep);
        if (!Combat->ProcessFire(ShotStep, ShotSeed, Samples, Observations))
        {
            AddError(FString::Printf(TEXT("Low-accuracy shot %d did not append a projectile"), Shot));
            return false;
        }
        const FM2CombatProjectileEvent& Event = Combat->GetProjectileEvents().Last();
        LowAccuracyMisses += Event.Outcome == EM2CombatOutcome::Missed ? 1 : 0;
        LowAccuracyHits += Event.Outcome == EM2CombatOutcome::Hit ? 1 : 0;
        const FUnitSimulationSnapshot* TargetSample = Samples.FindByPredicate(
            [&Event](const FUnitSimulationSnapshot& Sample) { return Sample.MemberId == Event.PrimaryTargetId; });
        if (Event.Outcome == EM2CombatOutcome::Missed && TargetSample &&
            FVector::DistSquared(Event.ImpactLocation, TargetSample->Location) < 1.f)
        {
            AddError(TEXT("A direct-fire miss must scatter away from the target point"));
            return false;
        }
    }
    TestEqual(TEXT("The integration volley resolves 100 shots"),
        Combat->GetTotalProjectileEventsAppended(), static_cast<int64>(100));
    TestTrue(TEXT("One-percent rifle profile misses most shots at combat distance"), LowAccuracyMisses >= 90);
    TestTrue(TEXT("Combat log retains the actual hit probability and hit roll"),
        Combat->GetCombatTranscript().Contains(TEXT("|P=0.0060|ROLL=")));
    TestTrue(TEXT("Combat log reports observed shot range and organization"),
        Combat->GetCombatTranscript().Contains(TEXT("|DIST=600.0UU|ORG=1.0000|")));
    const FString IntegrationEvidence = FString::Printf(
        TEXT("scenario=low_probability_direct_fire\nseed=%u\nshots=100\nrange_uu=600\nshooter_organization=1.0\nshooter_moving=0\ntarget_moving=0\naccuracy=0.006\nhits=%d\nmisses=%d\n"),
        BaseSeed + 7u, LowAccuracyHits, LowAccuracyMisses) + Combat->GetCombatTranscript();
    TestTrue(TEXT("Save integrated D1 shot-by-shot hit/miss telemetry"),
        M2BehaviorEvidence::SaveRun(FString::Printf(TEXT("E0_direct_fire_100_seed_%08X"), BaseSeed + 7u),
            IntegrationEvidence));
    AddInfo(FString::Printf(TEXT("100-shot integration volley seed=%u distanceUU=600 organization=1.0 moving=0 accuracy=0.006 hits=%d misses=%d"),
        BaseSeed + 7u, LowAccuracyHits, LowAccuracyMisses));

    FUnitSimulationSnapshot HealthAfter;
    TestTrue(TEXT("Read post-combat health"), UnitModel->ReadSimulationUnit(PrimaryTarget, HealthAfter));
    TestEqual(TEXT("Combat events do not write Mass health"), HealthAfter.CurrentHealth, 100.f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2CombatAreaEffectTest,
    "HOMG2.M2.CombatSimulation.AreaEffectDeterminismAndRings",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2CombatAreaEffectTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create area-effect world"), Wrapper.CreateTestWorld(EWorldType::Game)))
    {
        return false;
    }
    UWorld* World = Wrapper.GetTestWorld();
    UUnitModel* UnitModel = World ? World->GetSubsystem<UUnitModel>() : nullptr;
    UM2CombatSimulationSubsystem* Combat = World
        ? World->GetSubsystem<UM2CombatSimulationSubsystem>() : nullptr;
    AM2SceneService* SceneService = World ? World->SpawnActor<AM2SceneService>() : nullptr;
    if (!TestNotNull(TEXT("Area-effect unit model"), UnitModel) ||
        !TestNotNull(TEXT("Area-effect combat subsystem"), Combat) ||
        !TestNotNull(TEXT("Area-effect scene service"), SceneService) ||
        !TestTrue(TEXT("Begin area-effect world"), Wrapper.BeginPlayInTestWorld()))
    {
        return false;
    }
    SceneService->RefreshScene();

    const FGuid VanguardBattalion(21, 22, 23, 24);
    const FGuid OppositionBattalion(25, 26, 27, 28);
    const FGuid Shooter = CombatGuid(31);
    const FGuid OppFriendly = CombatGuid(32);
    const FGuid CenterTarget = CombatGuid(33);
    const FGuid NearTarget = CombatGuid(34);
    const FGuid OutsideTarget = CombatGuid(35);
    const FGuid DeadTarget = CombatGuid(36);
    const FGuid Neutral = CombatGuid(37);
    const FGuid FarTarget = CombatGuid(38);
    const FGuid OtherOpposition = CombatGuid(39);
    TArray<FGuid> MemberIds = {Shooter, OppFriendly, CenterTarget, NearTarget,
        OutsideTarget, DeadTarget, FarTarget, OtherOpposition};
    TArray<FUnitSpawnDefinition> Definitions = {
        MakeCombatDefinition(Shooter, OppositionBattalion, EUnitTeam::Opposition,
            FVector(1000.f, 0.f, 100.f), EUnitEquipmentKind::AreaEffect, 20.f, 1800.f, 300.f),
        MakeCombatDefinition(OppFriendly, OppositionBattalion, EUnitTeam::Opposition,
            FVector(280.f, -80.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1800.f, 0.f),
        MakeCombatDefinition(CenterTarget, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(340.f, 0.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1800.f, 0.f),
        MakeCombatDefinition(NearTarget, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(300.f, 100.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1800.f, 0.f),
        MakeCombatDefinition(OutsideTarget, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(300.f, -700.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1800.f, 0.f),
        MakeCombatDefinition(DeadTarget, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(320.f, -50.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1800.f, 0.f),
        MakeCombatDefinition(FarTarget, VanguardBattalion, EUnitTeam::Vanguard,
            FVector(300.f, 900.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1800.f, 0.f),
        MakeCombatDefinition(OtherOpposition, OppositionBattalion, EUnitTeam::Opposition,
            FVector(1200.f, 500.f, 100.f), EUnitEquipmentKind::DirectFire, 10.f, 1800.f, 0.f)
    };
    const FString FixtureDiagnostic = ValidateCombatFixture(Definitions);
    if (!TestEqual(TEXT("Area-effect fixture definitions are valid"), FixtureDiagnostic, FString()) ||
        !TestTrue(TEXT("Create area-effect units"), UnitModel->CreateUnits(Definitions)) ||
        !TestTrue(TEXT("Mark area-effect decoy dead"), UnitModel->SetHealth(DeadTarget, 0.f)))
    {
        return false;
    }

    FM2CombatSimulationConfiguration Configuration;
    Configuration.DirectFireCooldownSteps = 2;
    Configuration.AreaEffectCooldownSteps = 2;
    Configuration.ProjectileRingCapacity = 16;
    Configuration.DamageRingCapacity = 16;
    Configuration.DiagnosticRingCapacity = 32;
    if (!TestTrue(TEXT("Configure area-effect combat"), Combat->Configure(SceneService, Configuration)))
    {
        return false;
    }

    TArray<FUnitSimulationSnapshot> Samples = ReadCombatSamples(UnitModel, MemberIds);
    const FUnitSimulationSnapshot NeutralSample = MakeSyntheticNeutral(Neutral, FVector(300.f, 150.f, 100.f));
    Samples.Add(NeutralSample);
    TMap<FGuid, FM2LocalUnitObservation> Observations;
    Observations.Add(Shooter, MakeCombatObservation(UnitModel, Shooter,
        {CenterTarget, NearTarget, OutsideTarget, DeadTarget}));
    AddVisibleSnapshot(Observations.FindChecked(Shooter), NeutralSample);
    const uint32 BaseSeed = 0xD100E201u;
    const uint32 Step0Seed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed, 0);
    TestTrue(TEXT("Area-effect center resolves"), Combat->ProcessFire(0, Step0Seed, Samples, Observations));
    TestEqual(TEXT("Area-effect emits one projectile"), Combat->GetProjectileEvents().Num(), 1);
    TestEqual(TEXT("Area-effect selects nearest visible enemy as impact center"),
        Combat->GetProjectileEvents()[0].PrimaryTargetId, CenterTarget);
    TestEqual(TEXT("Area-effect resolves as hit"), Combat->GetProjectileEvents()[0].Outcome,
        EM2CombatOutcome::Hit);
    TestEqual(TEXT("Area-effect emits one damage event for every eligible target"),
        Combat->GetDamageEvents().Num(), 2);
    TestTrue(TEXT("Area-effect records both eligible affected targets"),
        Combat->GetProjectileEvents()[0].AffectedTargetIds.Contains(CenterTarget) &&
        Combat->GetProjectileEvents()[0].AffectedTargetIds.Contains(NearTarget));
    TestFalse(TEXT("Area-effect excludes friendly unit"),
        Combat->GetProjectileEvents()[0].AffectedTargetIds.Contains(OppFriendly));
    TestFalse(TEXT("Area-effect excludes Neutral unit"),
        Combat->GetProjectileEvents()[0].AffectedTargetIds.Contains(Neutral));
    TestFalse(TEXT("Area-effect excludes dead unit"),
        Combat->GetProjectileEvents()[0].AffectedTargetIds.Contains(DeadTarget));
    TestFalse(TEXT("Area-effect excludes radius-outside target"),
        Combat->GetProjectileEvents()[0].AffectedTargetIds.Contains(OutsideTarget));
    TestEqual(TEXT("Area-effect damage uses equipment damage"), Combat->GetProjectileEvents()[0].Damage, 20.f);

    const uint32 Step1Seed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed, 1);
    Combat->ProcessFire(1, Step1Seed, Samples, Observations);
    TestEqual(TEXT("Area-effect cooldown suppresses next step"), Combat->GetProjectileEvents().Num(), 1);
    TestTrue(TEXT("Area-effect cooldown is diagnosed"),
        HasCombatDiagnostic(Combat, EM2CombatDiagnosticCode::Cooldown, Shooter));
    const uint32 Step2Seed = UM2CombatSimulationSubsystem::ComputeStepSeed(BaseSeed, 2);
    Combat->ProcessFire(2, Step2Seed, Samples, Observations);
    TestEqual(TEXT("Area-effect cooldown boundary permits firing again"), Combat->GetProjectileEvents().Num(), 2);
    TestEqual(TEXT("Second area shot emits two more damage events"), Combat->GetDamageEvents().Num(), 4);

    FM2CombatSimulationConfiguration BoundedConfiguration = Configuration;
    BoundedConfiguration.ProjectileRingCapacity = 1;
    BoundedConfiguration.DamageRingCapacity = 1;
    BoundedConfiguration.DiagnosticRingCapacity = 2;
    TestTrue(TEXT("Reconfigure combat with one-entry rings"),
        Combat->Configure(SceneService, BoundedConfiguration));
    TestTrue(TEXT("First area shot reports a successful projectile append"),
        Combat->ProcessFire(0, Step0Seed, Samples, Observations));
    TestEqual(TEXT("Projectile ring remains bounded"), Combat->GetProjectileEvents().Num(), 1);
    TestEqual(TEXT("Damage ring remains bounded"), Combat->GetDamageEvents().Num(), 1);
    TestEqual(TEXT("One projectile fits in the bounded ring"),
        Combat->GetDroppedProjectileCount(), 0);
    TestEqual(TEXT("Bounded damage ring drops one generated event"),
        Combat->GetDroppedDamageCount(), 1);
    Combat->ProcessFire(1, Step1Seed, Samples, Observations);
    TestFalse(TEXT("Cooldown does not report a projectile append"),
        Combat->ProcessFire(1, Step1Seed, Samples, Observations));
    const bool bSaturatedAppend = Combat->ProcessFire(2, Step2Seed, Samples, Observations);
    TestTrue(TEXT("A new projectile still reports success when the ring is saturated"),
        bSaturatedAppend);
    TestEqual(TEXT("Saturated ring retains one projectile"), Combat->GetProjectileEvents().Num(), 1);
    TestEqual(TEXT("Saturated ring records the replaced projectile"), Combat->GetDroppedProjectileCount(), 1);
    TestEqual(TEXT("Append counter is independent of retained ring occupancy"),
        Combat->GetTotalProjectileEventsAppended(), static_cast<int64>(2));

    Combat->ResetRun();
    Combat->ProcessFire(0, Step0Seed, Samples, Observations);
    const uint32 FirstChecksum = Combat->GetCombatChecksum();
    const FString FirstTranscript = Combat->GetCombatTranscript();
    Combat->ResetRun();
    Combat->ProcessFire(0, Step0Seed, Samples, Observations);
    TestEqual(TEXT("Same-seed area replay checksum is deterministic"), Combat->GetCombatChecksum(), FirstChecksum);
    TestEqual(TEXT("Same-seed area replay transcript is deterministic"),
        Combat->GetCombatTranscript(), FirstTranscript);

    for (const FGuid& MemberId : {CenterTarget, NearTarget})
    {
        FUnitSimulationSnapshot Health;
        TestTrue(TEXT("Read area target health"), UnitModel->ReadSimulationUnit(MemberId, Health));
        TestEqual(TEXT("Area events do not write Mass health"), Health.CurrentHealth, 100.f);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2CombatBallisticsProbabilityTest,
    "HOMG2.M2.Combat.BallisticsProbabilityAndDispersion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2CombatBallisticsProbabilityTest::RunTest(const FString&)
{
    const FM2CombatSimulationConfiguration Config;
    const float PointBlank = UM2CombatSimulationSubsystem::ComputeHitProbability(
        0.10f, 0.f, 1400.f, 1.f, false, false, Config);
    const float MaximumRange = UM2CombatSimulationSubsystem::ComputeHitProbability(
        0.10f, 1400.f, 1400.f, 1.f, false, false, Config);
    const float MovingShooter = UM2CombatSimulationSubsystem::ComputeHitProbability(
        0.10f, 1400.f, 1400.f, 1.f, true, false, Config);
    const float MovingTarget = UM2CombatSimulationSubsystem::ComputeHitProbability(
        0.10f, 1400.f, 1400.f, 1.f, false, true, Config);
    const float Suppressed = UM2CombatSimulationSubsystem::ComputeHitProbability(
        0.10f, 1400.f, 1400.f, 0.f, false, false, Config);
    TestTrue(TEXT("Point blank preserves authored base probability"), FMath::IsNearlyEqual(PointBlank, 0.10f));
    TestTrue(TEXT("Maximum range lowers hit probability"), FMath::IsNearlyEqual(MaximumRange, 0.02f));
    TestTrue(TEXT("Firing while moving lowers hit probability"), MovingShooter < MaximumRange);
    TestTrue(TEXT("A moving target is harder to hit"), MovingTarget < MaximumRange);
    TestTrue(TEXT("Low organization reduces hit probability"), Suppressed < MaximumRange);
    TestEqual(TEXT("Out-of-range target has zero hit probability"),
        UM2CombatSimulationSubsystem::ComputeHitProbability(0.1f, 1401.f, 1400.f, 1.f, false, false, Config), 0.f);
    TestEqual(TEXT("Same shot identity has the same deterministic roll"),
        UM2CombatSimulationSubsystem::ComputeDeterministicHitRoll(1337, 12, CombatGuid(1), CombatGuid(2)),
        UM2CombatSimulationSubsystem::ComputeDeterministicHitRoll(1337, 12, CombatGuid(1), CombatGuid(2)));
    TestNotEqual(TEXT("Different shot seeds produce different deterministic rolls"),
        UM2CombatSimulationSubsystem::ComputeDeterministicHitRoll(1337, 12, CombatGuid(1), CombatGuid(2)),
        UM2CombatSimulationSubsystem::ComputeDeterministicHitRoll(1338, 12, CombatGuid(1), CombatGuid(2)));

    const float LowProbability = UM2CombatSimulationSubsystem::ComputeHitProbability(
        0.01f, 1400.f, 1400.f, 1.f, false, false, Config);
    auto CountConditionHits = [](const uint32 ConditionSalt, const float Probability)
    {
        int32 Hits = 0;
        for (uint32 Shot = 0; Shot < 20000; ++Shot)
        {
            const float Roll = UM2CombatSimulationSubsystem::ComputeDeterministicHitRoll(
                0xE081u + ConditionSalt, static_cast<int32>(Shot), CombatGuid(50 + ConditionSalt), CombatGuid(60));
            Hits += Roll < Probability ? 1 : 0;
        }
        return Hits;
    };
    const int32 MovingShooterHits = CountConditionHits(1, MovingShooter);
    const int32 MovingTargetHits = CountConditionHits(2, MovingTarget);
    const int32 LowOrganizationHits = CountConditionHits(3, Suppressed);
    TestTrue(TEXT("20,000 moving-shooter shots match the configured reduced chance"),
        MovingShooterHits >= 70 && MovingShooterHits <= 130);
    TestTrue(TEXT("20,000 moving-target shots match the configured reduced chance"),
        MovingTargetHits >= 210 && MovingTargetHits <= 320);
    TestTrue(TEXT("20,000 low-organization shots match the configured reduced chance"),
        LowOrganizationHits >= 55 && LowOrganizationHits <= 110);
    int32 TotalHits = 0;
    int32 ZeroHitHundredShotBatches = 0;
    int32 RangeProfileHits = 0;
    for (uint32 Shot = 0; Shot < 20000; ++Shot)
    {
        const float Roll = UM2CombatSimulationSubsystem::ComputeDeterministicHitRoll(
            0xE081u, static_cast<int32>(Shot), CombatGuid(30), CombatGuid(40));
        RangeProfileHits += Roll < MaximumRange ? 1 : 0;
    }
    TestTrue(TEXT("20,000-shot range profile tracks its configured 2% probability"),
        RangeProfileHits >= 300 && RangeProfileHits <= 500);
    for (uint32 Batch = 0; Batch < 200; ++Batch)
    {
        int32 BatchHits = 0;
        for (uint32 Shot = 0; Shot < 100; ++Shot)
        {
            const uint32 StepSeed = 0x81D40000u + Batch;
            const float Roll = UM2CombatSimulationSubsystem::ComputeDeterministicHitRoll(
                StepSeed, static_cast<int32>(Shot), CombatGuid(10), CombatGuid(20));
            BatchHits += Roll < LowProbability ? 1 : 0;
        }
        TotalHits += BatchHits;
        ZeroHitHundredShotBatches += BatchHits == 0 ? 1 : 0;
    }
    TestTrue(TEXT("100-shot low-probability stress batches can have zero hits"), ZeroHitHundredShotBatches > 0);
    TestTrue(TEXT("20,000 deterministic low-probability shots stay near their configured rate"),
        TotalHits >= 20 && TotalHits <= 65);
    auto Wilson95 = [](const int32 Successes, const int32 Trials, float& OutLower, float& OutUpper)
    {
        if (Trials <= 0) return;
        constexpr float Z = 1.95996398454f;
        const float N = static_cast<float>(Trials);
        const float P = static_cast<float>(Successes) / N;
        const float Z2 = Z * Z;
        const float Denominator = 1.f + Z2 / N;
        const float Center = (P + Z2 / (2.f * N)) / Denominator;
        const float HalfWidth = Z * FMath::Sqrt((P * (1.f - P) / N) + Z2 / (4.f * N * N)) / Denominator;
        OutLower = FMath::Max(0.f, Center - HalfWidth);
        OutUpper = FMath::Min(1.f, Center + HalfWidth);
    };
    float RangeLower = 0.f, RangeUpper = 0.f, StressLower = 0.f, StressUpper = 0.f;
    Wilson95(RangeProfileHits, 20000, RangeLower, RangeUpper);
    Wilson95(TotalHits, 20000, StressLower, StressUpper);
    TestTrue(TEXT("Range probability Wilson interval contains configured 2 percent"),
        RangeLower <= MaximumRange && MaximumRange <= RangeUpper);
    TestTrue(TEXT("Stress probability Wilson interval contains configured floor"),
        StressLower <= Config.MinimumHitProbability && Config.MinimumHitProbability <= StressUpper);
    AddInfo(FString::Printf(TEXT("ballistics evidence: pointBlank=%.3f maxRange=%.3f rangeHits=%d/20000 wilson95=[%.5f,%.5f] movingShooter=%.3f hits=%d/20000 movingTarget=%.3f hits=%d/20000 lowOrganization=%.3f hits=%d/20000 lowProfile=%.3f hits=%d/20000 wilson95=[%.5f,%.5f] zeroHit100ShotBatches=%d/200"),
        PointBlank, MaximumRange, RangeProfileHits, RangeLower, RangeUpper,
        MovingShooter, MovingShooterHits, MovingTarget, MovingTargetHits,
        Suppressed, LowOrganizationHits, LowProbability, TotalHits, StressLower, StressUpper,
        ZeroHitHundredShotBatches));
    return true;
}

#endif
