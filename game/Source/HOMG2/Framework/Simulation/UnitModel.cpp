#include "Framework/Simulation/UnitModel.h"
#include "Framework/Simulation/UnitFragments.h"
#include "MassEntitySubsystem.h"
#include "Engine/World.h"

namespace
{
bool IsFiniteVector(const FVector& Value)
{
    return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
}
}

bool UUnitModel::ShouldCreateSubsystem(UObject* Outer) const
{
    const UWorld* World = Cast<UWorld>(Outer);
    return Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld() && World->GetNetMode() != NM_Client;
}

void UUnitModel::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Mass = Collection.InitializeDependency<UMassEntitySubsystem>();
    check(Mass);
    const UScriptStruct* Types[] = {
        FUnitIdentityFragment::StaticStruct(),
        FUnitTransformFragment::StaticStruct(),
        FUnitHealthFragment::StaticStruct(),
        FUnitOrganizationFragment::StaticStruct(),
        FUnitEquipmentFragment::StaticStruct()
    };
    Archetype = Mass->GetMutableEntityManager().CreateArchetype(Types);
}

void UUnitModel::Deinitialize()
{
    Changed.Clear();
    // World-scoped Mass manager owns any fallback teardown. GameMode still performs
    // explicit match cleanup so stale IDs cannot survive a normal restart.
    Units.Reset();
    UnitTriggerTags.Reset();
    ProcessedDamageEventIds.Reset();
    Archetype = FMassArchetypeHandle();
    Mass = nullptr;
    Super::Deinitialize();
}

bool UUnitModel::CanWrite() const
{
    const UWorld* World = GetWorld();
    return World && World->GetNetMode() != NM_Client && Mass && !Mass->GetEntityManager().IsProcessing();
}

bool UUnitModel::IsValidEquipment(const FUnitEquipmentProfile& Equipment) const
{
    if (Equipment.Kind != EUnitEquipmentKind::DirectFire && Equipment.Kind != EUnitEquipmentKind::AreaEffect)
    {
        return false;
    }
    return FMath::IsFinite(Equipment.Damage) && Equipment.Damage > 0.f &&
        FMath::IsFinite(Equipment.Range) && Equipment.Range > 0.f &&
        FMath::IsFinite(Equipment.Radius) && Equipment.Radius >= 0.f &&
        FMath::IsFinite(Equipment.HitProbability) && Equipment.HitProbability >= 0.f &&
        Equipment.HitProbability <= 1.f && FMath::IsFinite(Equipment.DispersionRadius) &&
        Equipment.DispersionRadius >= 0.f;
}

bool UUnitModel::IsValidDefinition(const FUnitSpawnDefinition& Definition) const
{
    return Definition.MemberId.IsValid() && Definition.BattalionId.IsValid() &&
        (Definition.Team == EUnitTeam::Vanguard || Definition.Team == EUnitTeam::Opposition) &&
        IsFiniteVector(Definition.Location) &&
        FMath::IsFinite(Definition.MaximumHealth) && Definition.MaximumHealth > 0.f &&
        FMath::IsFinite(Definition.MaximumOrganization) && Definition.MaximumOrganization > 0.f &&
        IsValidEquipment(Definition.Equipment);
}

FGuid UUnitModel::CreateEntity(const FUnitSpawnDefinition& Definition)
{
    if (!CanWrite() || !Definition.MemberId.IsValid() || Units.Contains(Definition.MemberId))
    {
        return {};
    }

    auto& Manager = Mass->GetMutableEntityManager();
    const FMassEntityHandle Entity = Manager.CreateEntity(Archetype);
    Manager.GetFragmentDataChecked<FUnitIdentityFragment>(Entity).MemberId = Definition.MemberId;
    auto& Identity = Manager.GetFragmentDataChecked<FUnitIdentityFragment>(Entity);
    Identity.BattalionId = Definition.BattalionId;
    Identity.Team = Definition.Team;
    Manager.GetFragmentDataChecked<FUnitTransformFragment>(Entity).Location = Definition.Location;
    auto& Health = Manager.GetFragmentDataChecked<FUnitHealthFragment>(Entity);
    Health.Current = Health.Maximum = Definition.MaximumHealth;
    auto& Organization = Manager.GetFragmentDataChecked<FUnitOrganizationFragment>(Entity);
    Organization.Current = Organization.Maximum = Definition.MaximumOrganization;
    auto& Equipment = Manager.GetFragmentDataChecked<FUnitEquipmentFragment>(Entity);
    Equipment.Kind = Definition.Equipment.Kind;
    Equipment.Damage = Definition.Equipment.Damage;
    Equipment.Range = Definition.Equipment.Range;
    Equipment.Radius = Definition.Equipment.Radius;
    Equipment.HitProbability = Definition.Equipment.HitProbability;
    Equipment.DispersionRadius = Definition.Equipment.DispersionRadius;
    UnitTriggerTags.Add(Definition.MemberId, Definition.TriggerTags);
    Units.Add(Definition.MemberId, Entity);
    Changed.Broadcast(Definition.MemberId);
    return Definition.MemberId;
}

FGuid UUnitModel::CreateUnit(float Maximum)
{
    if (!FMath::IsFinite(Maximum) || Maximum <= 0.f)
    {
        return {};
    }

    FUnitSpawnDefinition Definition;
    Definition.MemberId = FGuid::NewGuid();
    Definition.MaximumHealth = Maximum;
    const EUnitTeam OriginalTeam = Definition.Team;
    Definition.Team = EUnitTeam::Neutral;
    const FGuid Id = CreateEntity(Definition);
    // Neutral legacy units are intentionally outside the M2 validation path.
    Definition.Team = OriginalTeam;
    return Id;
}

FGuid UUnitModel::CreateUnit(const FUnitSpawnDefinition& Definition)
{
    if (!CanWrite() || !IsValidDefinition(Definition) || Units.Contains(Definition.MemberId))
    {
        return {};
    }
    return CreateEntity(Definition);
}

bool UUnitModel::CreateUnits(TConstArrayView<FUnitSpawnDefinition> Definitions, TArray<FGuid>* CreatedIds)
{
    if (CreatedIds)
    {
        CreatedIds->Reset();
    }
    if (Definitions.IsEmpty() || !CanWrite())
    {
        return false;
    }

    TSet<FGuid> RequestedIds;
    for (const FUnitSpawnDefinition& Definition : Definitions)
    {
        if (!IsValidDefinition(Definition) || Units.Contains(Definition.MemberId) || RequestedIds.Contains(Definition.MemberId))
        {
            return false;
        }
        RequestedIds.Add(Definition.MemberId);
    }

    TArray<FGuid> CreatedByThisCall;
    CreatedByThisCall.Reserve(Definitions.Num());
    for (const FUnitSpawnDefinition& Definition : Definitions)
    {
        const FGuid CreatedId = CreateEntity(Definition);
        if (CreatedId.IsValid() && CreatedIds)
        {
            CreatedIds->Add(CreatedId);
        }
        if (!CreatedId.IsValid())
        {
            for (const FGuid& Id : CreatedByThisCall)
            {
                DestroyUnit(Id);
            }
            return false;
        }
        CreatedByThisCall.Add(CreatedId);
    }
    return true;
}

bool UUnitModel::SetHealth(FGuid Id, float Current)
{
    auto* Entity = Units.Find(Id);
    if (!CanWrite() || !Entity || !FMath::IsFinite(Current)) return false;
    auto& H = Mass->GetMutableEntityManager().GetFragmentDataChecked<FUnitHealthFragment>(*Entity);
    H.Current = FMath::Clamp(Current, 0.f, H.Maximum);
    Changed.Broadcast(Id);
    return true;
}

bool UUnitModel::SetUnitLocation(FGuid Id, const FVector& Location)
{
    auto* Entity = Units.Find(Id);
    if (!CanWrite() || !Entity || !IsFiniteVector(Location)) return false;
    const auto& Health = Mass->GetMutableEntityManager().GetFragmentDataChecked<FUnitHealthFragment>(*Entity);
    if (!FMath::IsFinite(Health.Current) || Health.Current <= 0.f) return false;
    Mass->GetMutableEntityManager().GetFragmentDataChecked<FUnitTransformFragment>(*Entity).Location = Location;
    Changed.Broadcast(Id);
    return true;
}

bool UUnitModel::SetUnitEquipment(FGuid Id, const FUnitEquipmentProfile& Equipment)
{
    auto* Entity = Units.Find(Id);
    if (!CanWrite() || !Entity || !IsValidEquipment(Equipment)) return false;
    auto& Data = Mass->GetMutableEntityManager().GetFragmentDataChecked<FUnitEquipmentFragment>(*Entity);
    Data.Kind = Equipment.Kind;
    Data.Damage = Equipment.Damage;
    Data.Range = Equipment.Range;
    Data.Radius = Equipment.Radius;
    Data.HitProbability = Equipment.HitProbability;
    Data.DispersionRadius = Equipment.DispersionRadius;
    Changed.Broadcast(Id);
    return true;
}

bool UUnitModel::ApplyAuthoritativeDamage(const FUnitDamageApplication& Application,
    FUnitDamageApplicationResult* OutResult)
{
    FUnitDamageApplicationResult LocalResult;
    LocalResult.DamageEventId = Application.DamageEventId;
    LocalResult.TargetId = Application.TargetId;

    auto Finish = [&LocalResult, OutResult](EUnitDamageApplicationStatus Status, bool bApplied)
    {
        LocalResult.Status = Status;
        LocalResult.bApplied = bApplied;
        if (OutResult) *OutResult = LocalResult;
        return bApplied;
    };

    if (!Application.DamageEventId.IsValid() || !Application.TargetId.IsValid())
    {
        return Finish(EUnitDamageApplicationStatus::InvalidEvent, false);
    }
    if (ProcessedDamageEventIds.Contains(Application.DamageEventId))
    {
        return Finish(EUnitDamageApplicationStatus::DuplicateEvent, false);
    }

    const bool bCanWrite = CanWrite();
    auto* Entity = bCanWrite ? Units.Find(Application.TargetId) : nullptr;
    if (!bCanWrite || !Entity)
    {
        return Finish(bCanWrite ? EUnitDamageApplicationStatus::InvalidTarget
            : EUnitDamageApplicationStatus::WriteRejected, false);
    }
    if (!FMath::IsFinite(Application.HealthDamage) || Application.HealthDamage <= 0.f ||
        !FMath::IsFinite(Application.OrganizationDamage) || Application.OrganizationDamage < 0.f)
    {
        return Finish(EUnitDamageApplicationStatus::InvalidDamage, false);
    }

    auto& Manager = Mass->GetMutableEntityManager();
    auto& Health = Manager.GetFragmentDataChecked<FUnitHealthFragment>(*Entity);
    auto& Organization = Manager.GetFragmentDataChecked<FUnitOrganizationFragment>(*Entity);
    LocalResult.HealthBefore = Health.Current;
    LocalResult.OrganizationBefore = Organization.Current;
    LocalResult.ConditionBefore = DeriveCondition(Health.Current, Health.Maximum,
        Organization.Current, Organization.Maximum);

    if (!FMath::IsFinite(Health.Current) || Health.Current <= 0.f)
    {
        // Consume the event even when an earlier deterministic event already incapacitated it.
        ProcessedDamageEventIds.Add(Application.DamageEventId);
        LocalResult.HealthAfter = Health.Current;
        LocalResult.OrganizationAfter = Organization.Current;
        LocalResult.ConditionAfter = LocalResult.ConditionBefore;
        return Finish(EUnitDamageApplicationStatus::TargetIncapacitated, false);
    }

    Health.Current = FMath::Clamp(Health.Current - Application.HealthDamage, 0.f, Health.Maximum);
    Organization.Current = FMath::Clamp(
        Organization.Current - Application.OrganizationDamage, 0.f, Organization.Maximum);
    LocalResult.HealthAfter = Health.Current;
    LocalResult.OrganizationAfter = Organization.Current;
    LocalResult.ConditionAfter = DeriveCondition(Health.Current, Health.Maximum,
        Organization.Current, Organization.Maximum);
    ProcessedDamageEventIds.Add(Application.DamageEventId);
    Changed.Broadcast(Application.TargetId);
    return Finish(EUnitDamageApplicationStatus::Applied, true);
}

void UUnitModel::ResetDamageApplicationLedger()
{
    ProcessedDamageEventIds.Reset();
}

bool UUnitModel::DestroyUnit(FGuid Id)
{
    if (!CanWrite()) return false;
    FMassEntityHandle Entity;
    if (!Units.RemoveAndCopyValue(Id, Entity)) return false;
    UnitTriggerTags.Remove(Id);
    Mass->GetMutableEntityManager().DestroyEntity(Entity);
    Changed.Broadcast(Id);
    return true;
}

bool UUnitModel::ReadUnit(FGuid Id, FUnitSnapshot& Out) const
{
    Out = {};
    const auto* Entity = Units.Find(Id);
    if (!Entity || GetWorld()->GetNetMode() == NM_Client || !Mass) return false;
    const auto& H = Mass->GetEntityManager().GetFragmentDataChecked<FUnitHealthFragment>(*Entity);
    const auto& O = Mass->GetEntityManager().GetFragmentDataChecked<FUnitOrganizationFragment>(*Entity);
    Out.Id = Id;
    Out.Condition = DeriveCondition(H.Current, H.Maximum, O.Current, O.Maximum);
    return true;
}

bool UUnitModel::ReadSimulationUnit(FGuid MemberId, FUnitSimulationSnapshot& Out) const
{
    Out = {};
    const auto* Entity = Units.Find(MemberId);
    if (!Entity || !Mass || GetWorld()->GetNetMode() == NM_Client) return false;

    const auto& Manager = Mass->GetEntityManager();
    const auto& Identity = Manager.GetFragmentDataChecked<FUnitIdentityFragment>(*Entity);
    const auto& Transform = Manager.GetFragmentDataChecked<FUnitTransformFragment>(*Entity);
    const auto& Health = Manager.GetFragmentDataChecked<FUnitHealthFragment>(*Entity);
    const auto& Organization = Manager.GetFragmentDataChecked<FUnitOrganizationFragment>(*Entity);
    const auto& Equipment = Manager.GetFragmentDataChecked<FUnitEquipmentFragment>(*Entity);
    Out.MemberId = Identity.MemberId;
    Out.BattalionId = Identity.BattalionId;
    Out.Team = Identity.Team;
    Out.Location = Transform.Location;
    Out.CurrentHealth = Health.Current;
    Out.MaximumHealth = Health.Maximum;
    Out.CurrentOrganization = Organization.Current;
    Out.MaximumOrganization = Organization.Maximum;
    Out.Equipment.Kind = Equipment.Kind;
    Out.Equipment.Damage = Equipment.Damage;
    Out.Equipment.Range = Equipment.Range;
    Out.Equipment.Radius = Equipment.Radius;
    Out.Equipment.HitProbability = Equipment.HitProbability;
    Out.Equipment.DispersionRadius = Equipment.DispersionRadius;
    if (const FGameplayTagContainer* Tags = UnitTriggerTags.Find(MemberId))
    {
        Out.TriggerTags = *Tags;
    }
    return Out.MemberId == MemberId;
}

bool UUnitModel::CanParticipateInObjectiveContest(FGuid Id) const
{
    const auto* Entity = Units.Find(Id);
    const UWorld* World = GetWorld();
    if (!Entity || !Mass || !World || World->GetNetMode() == NM_Client) return false;
    const auto& Health = Mass->GetEntityManager().GetFragmentDataChecked<FUnitHealthFragment>(*Entity);
    return FMath::IsFinite(Health.Current) && Health.Current > 0.f;
}

EUnitCondition UUnitModel::DeriveCondition(float CurrentHealth, float MaximumHealth,
    float CurrentOrganization, float MaximumOrganization)
{
    if (!FMath::IsFinite(CurrentHealth) || CurrentHealth <= 0.f)
    {
        return EUnitCondition::Incapacitated;
    }
    const float HealthRatio = MaximumHealth > 0.f && FMath::IsFinite(MaximumHealth)
        ? CurrentHealth / MaximumHealth : 0.f;
    const float OrganizationRatio = MaximumOrganization > 0.f && FMath::IsFinite(MaximumOrganization)
        ? CurrentOrganization / MaximumOrganization : 0.f;
    if (HealthRatio <= .25f || OrganizationRatio <= .25f)
    {
        return EUnitCondition::Critical;
    }
    if (HealthRatio < 1.f || OrganizationRatio < 1.f)
    {
        return EUnitCondition::Wounded;
    }
    return EUnitCondition::Healthy;
}

#if WITH_DEV_AUTOMATION_TESTS
bool UUnitModel::SetUnitStateForTest(FGuid Id, float CurrentHealth, float CurrentOrganization)
{
    auto* Entity = Units.Find(Id);
    if (!CanWrite() || !Entity || !FMath::IsFinite(CurrentHealth) ||
        !FMath::IsFinite(CurrentOrganization))
    {
        return false;
    }
    auto& Manager = Mass->GetMutableEntityManager();
    auto& Health = Manager.GetFragmentDataChecked<FUnitHealthFragment>(*Entity);
    auto& Organization = Manager.GetFragmentDataChecked<FUnitOrganizationFragment>(*Entity);
    Health.Current = FMath::Clamp(CurrentHealth, 0.f, Health.Maximum);
    Organization.Current = FMath::Clamp(CurrentOrganization, 0.f, Organization.Maximum);
    Changed.Broadcast(Id);
    return true;
}
bool UUnitModel::SetUnitTriggerTagsForTest(FGuid Id, const FGameplayTagContainer& Tags)
{
    if (!CanWrite() || !Units.Contains(Id))
    {
        return false;
    }
    UnitTriggerTags.Add(Id, Tags);
    Changed.Broadcast(Id);
    return true;
}
#endif
