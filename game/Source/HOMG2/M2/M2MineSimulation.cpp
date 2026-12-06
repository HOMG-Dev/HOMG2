#include "M2/M2MineSimulation.h"

#include "Engine/World.h"
#include "HOMG2GameplayTags.h"
#include "M2/M2SceneActors.h"
#include "Misc/SecureHash.h"
#include "M2/M2SceneService.h"

namespace
{
constexpr uint32 MineFnvOffset = 2166136261u;

uint32 MixMineValue(uint32 Hash, uint32 Value)
{
    Hash ^= Value;
    Hash *= 16777619u;
    return Hash;
}

uint32 MixMineGuidValue(uint32 Hash, const FGuid& Guid)
{
    Hash = MixMineValue(Hash, Guid.A);
    Hash = MixMineValue(Hash, Guid.B);
    Hash = MixMineValue(Hash, Guid.C);
    Hash = MixMineValue(Hash, Guid.D);
    return Hash;
}

void AppendMineU32LittleEndian(TArray<uint8>& Bytes, uint32 Value)
{
    Bytes.Add(static_cast<uint8>(Value & 0xFFu));
    Bytes.Add(static_cast<uint8>((Value >> 8) & 0xFFu));
    Bytes.Add(static_cast<uint8>((Value >> 16) & 0xFFu));
    Bytes.Add(static_cast<uint8>((Value >> 24) & 0xFFu));
}

void AppendMineGuidLittleEndian(TArray<uint8>& Bytes, const FGuid& Guid)
{
    AppendMineU32LittleEndian(Bytes, Guid.A);
    AppendMineU32LittleEndian(Bytes, Guid.B);
    AppendMineU32LittleEndian(Bytes, Guid.C);
    AppendMineU32LittleEndian(Bytes, Guid.D);
}

uint32 ReadMineU32LittleEndian(const uint8* Bytes, int32 Offset)
{
    return static_cast<uint32>(Bytes[Offset]) |
        (static_cast<uint32>(Bytes[Offset + 1]) << 8) |
        (static_cast<uint32>(Bytes[Offset + 2]) << 16) |
        (static_cast<uint32>(Bytes[Offset + 3]) << 24);
}

FGuid ComputeMineDeterministicGuid(TArray<uint8>& CanonicalBytes)
{
    uint8 Digest[16];
    FMD5 Md5;
    Md5.Update(CanonicalBytes.GetData(), static_cast<uint64>(CanonicalBytes.Num()));
    Md5.Final(Digest);
    return FGuid(ReadMineU32LittleEndian(Digest, 0), ReadMineU32LittleEndian(Digest, 4),
        ReadMineU32LittleEndian(Digest, 8), ReadMineU32LittleEndian(Digest, 12));
}

FGuid BuildMineStableGuid(const FGuid& MineId, int32 StepIndex, uint32 StepSeed,
    const FGuid& UnitId, uint32 Domain, uint32 Subtype, uint32 Ordinal = 0)
{
    // All identity fields participate in a schema-versioned canonical byte stream.
    TArray<uint8> CanonicalBytes;
    CanonicalBytes.Reserve(60);
    AppendMineU32LittleEndian(CanonicalBytes, 0xB4A00001u); // Mine identity schema/version.
    AppendMineU32LittleEndian(CanonicalBytes, Domain);
    AppendMineGuidLittleEndian(CanonicalBytes, MineId);
    AppendMineU32LittleEndian(CanonicalBytes, static_cast<uint32>(StepIndex));
    AppendMineU32LittleEndian(CanonicalBytes, StepSeed);
    AppendMineGuidLittleEndian(CanonicalBytes, UnitId);
    AppendMineU32LittleEndian(CanonicalBytes, Subtype);
    AppendMineU32LittleEndian(CanonicalBytes, Ordinal);
    return ComputeMineDeterministicGuid(CanonicalBytes);
}

bool IsOpposingMineTeam(const EUnitTeam A, const EUnitTeam B)
{
    return A != EUnitTeam::Neutral && B != EUnitTeam::Neutral && A != B;
}
}

FM2MineSimulationConfiguration::FM2MineSimulationConfiguration()
{
    AntiPersonnelUnitTag = HOMG2GameplayTags::Unit_Infantry;
    AntiTankUnitTag = HOMG2GameplayTags::Unit_VehicleProxy;
}

bool UM2MineSimulationSubsystem::Configure(AM2SceneService* InSceneService,
    UM2CombatSimulationSubsystem* InCombatSubsystem,
    const FM2MineSimulationConfiguration& InConfiguration, FString* OutDiagnostic)
{
    if (!InSceneService || !InCombatSubsystem)
    {
        if (OutDiagnostic) *OutDiagnostic = TEXT("mine-scene-or-combat-subsystem-missing");
        return false;
    }
    if (!FMath::IsFinite(InConfiguration.AntiPersonnelDamage) || InConfiguration.AntiPersonnelDamage <= 0.f ||
        !FMath::IsFinite(InConfiguration.AntiTankDamage) || InConfiguration.AntiTankDamage <= 0.f ||
        !FMath::IsFinite(InConfiguration.AntiPersonnelTriggerRadius) ||
        InConfiguration.AntiPersonnelTriggerRadius <= 0.f ||
        !FMath::IsFinite(InConfiguration.AntiTankTriggerRadius) || InConfiguration.AntiTankTriggerRadius <= 0.f ||
        !InConfiguration.AntiPersonnelUnitTag.IsValid() || !InConfiguration.AntiTankUnitTag.IsValid() ||
        InConfiguration.EventRingCapacity < 1 || InConfiguration.DiagnosticRingCapacity < 1)
    {
        if (OutDiagnostic) *OutDiagnostic = TEXT("mine-damage-radius-tag-or-ring-capacity-invalid");
        return false;
    }

    SceneService = InSceneService;
    CombatSubsystem = InCombatSubsystem;
    Configuration = InConfiguration;
    bConfigured = true;
    ResetRun();
    if (OutDiagnostic) OutDiagnostic->Reset();
    return true;
}

void UM2MineSimulationSubsystem::ResetRun()
{
    TriggerEvents.Reset();
    Diagnostics.Reset();
    ConsumedMineIds.Reset();
    MineChecksum = MineFnvOffset;
    EventChecksum = MineFnvOffset;
    DiagnosticChecksum = MineFnvOffset;
    NextDiagnosticOrdinal = 0;
    LastProcessedStepIndex = INDEX_NONE;
    TotalTriggerEvents = 0;
    DroppedEventCount = 0;
    DroppedDiagnosticCount = 0;

    if (SceneService)
    {
        for (const TObjectPtr<AM2SceneMine>& Mine : SceneService->GetMines())
        {
            if (IsValid(Mine))
            {
                SceneService->SetMineConsumed(Mine->GetStableId(), false);
            }
        }
    }
}

FGameplayTag UM2MineSimulationSubsystem::GetRequiredUnitTag(const EM2MineKind Kind) const
{
    return Kind == EM2MineKind::AntiPersonnel
        ? Configuration.AntiPersonnelUnitTag : Configuration.AntiTankUnitTag;
}

float UM2MineSimulationSubsystem::GetDamage(const EM2MineKind Kind) const
{
    return Kind == EM2MineKind::AntiPersonnel
        ? Configuration.AntiPersonnelDamage : Configuration.AntiTankDamage;
}

bool UM2MineSimulationSubsystem::ProcessMines(const int32 StepIndex, const uint32 StepSeed,
    TConstArrayView<FUnitSimulationSnapshot> Samples, FString* OutDiagnostic)
{
    if (!IsConfigured() || !SceneService || !CombatSubsystem)
    {
        if (OutDiagnostic) *OutDiagnostic = TEXT("mine-subsystem-not-configured");
        return false;
    }
    if (StepIndex < 0)
    {
        AddDiagnostic(StepIndex, StepSeed, FGuid(), FGuid(),
            EM2MineDiagnosticCode::InvalidConfiguration, TEXT("negative-step-index"));
        if (OutDiagnostic) *OutDiagnostic = TEXT("negative-step-index");
        return false;
    }
    if (LastProcessedStepIndex == StepIndex)
    {
        AddDiagnostic(StepIndex, StepSeed, FGuid(), FGuid(),
            EM2MineDiagnosticCode::DuplicateStep, TEXT("mine-step-already-processed"));
        if (OutDiagnostic) *OutDiagnostic = TEXT("mine-step-already-processed");
        return false;
    }
    LastProcessedStepIndex = StepIndex;

    TArray<const FUnitSimulationSnapshot*> OrderedSamples;
    OrderedSamples.Reserve(Samples.Num());
    for (const FUnitSimulationSnapshot& Sample : Samples)
    {
        OrderedSamples.Add(&Sample);
    }
    OrderedSamples.Sort([](const FUnitSimulationSnapshot& Left, const FUnitSimulationSnapshot& Right)
    {
        return Left.MemberId < Right.MemberId;
    });

    TArray<AM2SceneMine*> OrderedMines;
    for (const TObjectPtr<AM2SceneMine>& Mine : SceneService->GetMines())
    {
        if (IsValid(Mine)) OrderedMines.Add(Mine);
    }
    OrderedMines.Sort([](const AM2SceneMine& Left, const AM2SceneMine& Right)
    {
        return Left.GetStableId() < Right.GetStableId();
    });

    int32 ResolvedThisStep = 0;
    for (AM2SceneMine* Mine : OrderedMines)
    {
        const FGuid MineId = Mine->GetStableId();
        if (!MineId.IsValid() || Mine->IsConsumed() || ConsumedMineIds.Contains(MineId))
        {
            continue;
        }
        const FGameplayTag RequiredTag = GetRequiredUnitTag(Mine->GetMineKind());
        if (!RequiredTag.IsValid() || !FMath::IsFinite(Mine->GetTriggerRadius()) || Mine->GetTriggerRadius() <= 0.f)
        {
            AddDiagnostic(StepIndex, StepSeed, MineId, FGuid(),
                EM2MineDiagnosticCode::InvalidMine, TEXT("invalid-tag-or-trigger-radius"));
            continue;
        }

        const FUnitSimulationSnapshot* BestTarget = nullptr;
        float BestDistanceSquared = TNumericLimits<float>::Max();
        bool bSawDeadMatching = false;
        bool bSawTagMismatch = false;
        for (const FUnitSimulationSnapshot* Candidate : OrderedSamples)
        {
            if (!Candidate || !Candidate->MemberId.IsValid() || !IsOpposingMineTeam(Mine->GetOwnerTeam(), Candidate->Team) ||
                !Mine->ContainsUnitLocation2D(Candidate->Location))
            {
                continue;
            }
            const bool bTagMatch = Candidate->TriggerTags.HasTag(RequiredTag);
            const bool bLive = FMath::IsFinite(Candidate->CurrentHealth) && Candidate->CurrentHealth > 0.f;
            if (!bTagMatch)
            {
                bSawTagMismatch = true;
                continue;
            }
            if (!bLive)
            {
                bSawDeadMatching = true;
                continue;
            }
            const float DistanceSquared = FVector::DistSquared2D(Candidate->Location, Mine->GetActorLocation());
            if (!BestTarget || DistanceSquared < BestDistanceSquared ||
                (FMath::IsNearlyEqual(DistanceSquared, BestDistanceSquared) && Candidate->MemberId < BestTarget->MemberId))
            {
                BestTarget = Candidate;
                BestDistanceSquared = DistanceSquared;
            }
        }

        if (!BestTarget)
        {
            const EM2MineDiagnosticCode Code = bSawDeadMatching
                ? EM2MineDiagnosticCode::DeadTrigger : EM2MineDiagnosticCode::TagMismatch;
            AddDiagnostic(StepIndex, StepSeed, MineId, FGuid(), Code,
                bSawDeadMatching ? TEXT("all-matching-occupants-incapacitated") : TEXT("no-matching-live-occupant"));
            continue;
        }

        FM2CombatDamageEvent Damage;
        Damage.DamageEventId = ComputeMineDamageEventId(MineId, StepIndex, StepSeed, BestTarget->MemberId);
        Damage.ProjectileId = MineId;
        Damage.StepIndex = StepIndex;
        Damage.StepSeed = static_cast<int64>(StepSeed);
        Damage.ShooterId = MineId;
        Damage.TargetId = BestTarget->MemberId;
        Damage.TargetTeam = BestTarget->Team;
        Damage.WeaponKind = EUnitEquipmentKind::DirectFire;
        Damage.ImpactLocation = Mine->GetActorLocation();
        Damage.Damage = GetDamage(Mine->GetMineKind());
        if (!Damage.DamageEventId.IsValid() || !FMath::IsFinite(Damage.Damage) || Damage.Damage <= 0.f)
        {
            AddDiagnostic(StepIndex, StepSeed, MineId, BestTarget->MemberId,
                EM2MineDiagnosticCode::InvalidDamageEvent, TEXT("constructed-mine-damage-event-invalid"));
            continue;
        }

        FString CombatDiagnostic;
        if (!CombatSubsystem->AppendExternalDamageEvent(Damage, &CombatDiagnostic))
        {
            AddDiagnostic(StepIndex, StepSeed, MineId, BestTarget->MemberId,
                EM2MineDiagnosticCode::DamageAppendFailed, CombatDiagnostic);
            continue;
        }

        SceneService->SetMineConsumed(MineId, true);
        ConsumedMineIds.Add(MineId);

        FM2MineTriggerEvent Event;
        Event.EventId = ComputeTriggerEventId(MineId, StepIndex, StepSeed, BestTarget->MemberId);
        Event.MineId = MineId;
        Event.DamageEventId = Damage.DamageEventId;
        Event.StepIndex = StepIndex;
        Event.StepSeed = static_cast<int64>(StepSeed);
        Event.MineKind = Mine->GetMineKind();
        Event.OwnerTeam = Mine->GetOwnerTeam();
        Event.TriggeringUnitId = BestTarget->MemberId;
        Event.TriggeringUnitTeam = BestTarget->Team;
        Event.ImpactLocation = Mine->GetActorLocation();
        Event.Damage = Damage.Damage;
        Event.RequiredUnitTag = RequiredTag;
        AppendTriggerEvent(Event);
        AddDiagnostic(StepIndex, StepSeed, MineId, BestTarget->MemberId,
            EM2MineDiagnosticCode::Resolved, TEXT("mine-triggered-and-consumed-once"));
        ++ResolvedThisStep;
    }

    if (OutDiagnostic)
    {
        *OutDiagnostic = FString::Printf(TEXT("step=%d mines=%d resolved=%d consumed=%d"),
            StepIndex, OrderedMines.Num(), ResolvedThisStep, ConsumedMineIds.Num());
    }
    return ResolvedThisStep > 0;
}

FGuid UM2MineSimulationSubsystem::ComputeTriggerEventId(const FGuid& MineId, const int32 StepIndex,
    const uint32 StepSeed, const FGuid& TriggeringUnitId)
{
    return BuildMineStableGuid(MineId, StepIndex, StepSeed, TriggeringUnitId, 0xE4E10001u, 0u);
}

FGuid UM2MineSimulationSubsystem::ComputeMineDamageEventId(const FGuid& MineId, const int32 StepIndex,
    const uint32 StepSeed, const FGuid& TriggeringUnitId)
{
    return BuildMineStableGuid(MineId, StepIndex, StepSeed, TriggeringUnitId, 0xDA4A0001u, 0u);
}

void UM2MineSimulationSubsystem::AddDiagnostic(const int32 StepIndex, const uint32 StepSeed,
    const FGuid& MineId, const FGuid& TriggeringUnitId, const EM2MineDiagnosticCode Code,
    const FString& Detail)
{
    FM2MineDiagnostic Diagnostic;
    Diagnostic.DiagnosticId = BuildDiagnosticId(StepIndex, StepSeed, MineId, TriggeringUnitId, Code);
    Diagnostic.StepIndex = StepIndex;
    Diagnostic.StepSeed = static_cast<int64>(StepSeed);
    Diagnostic.MineId = MineId;
    Diagnostic.TriggeringUnitId = TriggeringUnitId;
    Diagnostic.Code = Code;
    Diagnostic.Detail = Detail;
    AppendDiagnostic(Diagnostic);
}

void UM2MineSimulationSubsystem::AppendTriggerEvent(const FM2MineTriggerEvent& Event)
{
    ++TotalTriggerEvents;
    TriggerEvents.Add(Event);
    if (TriggerEvents.Num() > Configuration.EventRingCapacity)
    {
        TriggerEvents.RemoveAt(0, 1, EAllowShrinking::No);
        ++DroppedEventCount;
    }
    HashTriggerEvent(Event);
}

void UM2MineSimulationSubsystem::AppendDiagnostic(const FM2MineDiagnostic& Diagnostic)
{
    Diagnostics.Add(Diagnostic);
    if (Diagnostics.Num() > Configuration.DiagnosticRingCapacity)
    {
        Diagnostics.RemoveAt(0, 1, EAllowShrinking::No);
        ++DroppedDiagnosticCount;
    }
    HashDiagnostic(Diagnostic);
}

void UM2MineSimulationSubsystem::HashTriggerEvent(const FM2MineTriggerEvent& Event)
{
    EventChecksum = MixGuid(EventChecksum, Event.EventId);
    EventChecksum = MixGuid(EventChecksum, Event.MineId);
    EventChecksum = MixGuid(EventChecksum, Event.DamageEventId);
    EventChecksum = Mix(EventChecksum, static_cast<uint32>(Event.StepIndex));
    EventChecksum = Mix(EventChecksum, static_cast<uint32>(Event.StepSeed));
    EventChecksum = MixGuid(EventChecksum, Event.TriggeringUnitId);
    EventChecksum = Mix(EventChecksum, static_cast<uint32>(Event.MineKind));
    EventChecksum = Mix(EventChecksum, static_cast<uint32>(FMath::RoundToInt(Event.Damage * 1000.f)));
    EventChecksum = Mix(EventChecksum, static_cast<uint32>(GetTypeHash(Event.RequiredUnitTag)));
    MineChecksum = Mix(MineChecksum, EventChecksum);
}

void UM2MineSimulationSubsystem::HashDiagnostic(const FM2MineDiagnostic& Diagnostic)
{
    DiagnosticChecksum = MixGuid(DiagnosticChecksum, Diagnostic.DiagnosticId);
    DiagnosticChecksum = Mix(DiagnosticChecksum, static_cast<uint32>(Diagnostic.StepIndex));
    DiagnosticChecksum = MixGuid(DiagnosticChecksum, Diagnostic.MineId);
    DiagnosticChecksum = MixGuid(DiagnosticChecksum, Diagnostic.TriggeringUnitId);
    DiagnosticChecksum = Mix(DiagnosticChecksum, static_cast<uint32>(Diagnostic.Code));
    MineChecksum = Mix(MineChecksum, DiagnosticChecksum);
}

uint32 UM2MineSimulationSubsystem::Mix(const uint32 Hash, const uint32 Value) const
{
    return MixMineValue(Hash, Value);
}

uint32 UM2MineSimulationSubsystem::MixGuid(const uint32 Hash, const FGuid& Guid) const
{
    return MixMineGuidValue(Hash, Guid);
}

FGuid UM2MineSimulationSubsystem::BuildDiagnosticId(const int32 StepIndex, const uint32 StepSeed,
    const FGuid& MineId, const FGuid& TriggeringUnitId, const EM2MineDiagnosticCode Code)
{
    return BuildMineStableGuid(MineId, StepIndex, StepSeed, TriggeringUnitId, 0xD1A60001u,
        static_cast<uint32>(Code), static_cast<uint32>(NextDiagnosticOrdinal++));
}

FString UM2MineSimulationSubsystem::GetMineTranscript() const
{
    FString Transcript = FString::Printf(
        TEXT("MINE|events=%d|total=%lld|diagnostics=%d|consumed=%d|checksum=%08X|event=%08X|diag=%08X|lastStep=%d|dropped=%d/%d\n"),
        TriggerEvents.Num(), TotalTriggerEvents, Diagnostics.Num(), ConsumedMineIds.Num(), MineChecksum,
        EventChecksum, DiagnosticChecksum, LastProcessedStepIndex, DroppedEventCount, DroppedDiagnosticCount);
    for (const FM2MineTriggerEvent& Event : TriggerEvents)
    {
        Transcript += FString::Printf(
            TEXT("E|%s|MINE=%s|DAMAGE=%s|S%d|SEED=%08X|%s|OWNER=%d|TARGET=%s|TEAM=%d|D=%.3f|TAG=%s\n"),
            *Event.EventId.ToString(EGuidFormats::Short), *Event.MineId.ToString(EGuidFormats::Short),
            *Event.DamageEventId.ToString(EGuidFormats::Short), Event.StepIndex,
            static_cast<uint32>(Event.StepSeed), *MineKindText(Event.MineKind),
            static_cast<int32>(Event.OwnerTeam), *Event.TriggeringUnitId.ToString(EGuidFormats::Short),
            static_cast<int32>(Event.TriggeringUnitTeam), Event.Damage, *Event.RequiredUnitTag.ToString());
    }
    for (const FM2MineDiagnostic& Diagnostic : Diagnostics)
    {
        Transcript += FString::Printf(TEXT("X|S%d|MINE=%s|TARGET=%s|CODE=%s|%s\n"),
            Diagnostic.StepIndex, *Diagnostic.MineId.ToString(EGuidFormats::Short),
            *Diagnostic.TriggeringUnitId.ToString(EGuidFormats::Short),
            *DiagnosticCodeText(Diagnostic.Code), *Diagnostic.Detail);
    }
    return Transcript;
}

FString UM2MineSimulationSubsystem::MineKindText(const EM2MineKind Kind)
{
    return Kind == EM2MineKind::AntiPersonnel ? TEXT("AntiPersonnel") : TEXT("AntiTank");
}

FString UM2MineSimulationSubsystem::DiagnosticCodeText(const EM2MineDiagnosticCode Code)
{
    switch (Code)
    {
    case EM2MineDiagnosticCode::Resolved: return TEXT("Resolved");
    case EM2MineDiagnosticCode::TagMismatch: return TEXT("TagMismatch");
    case EM2MineDiagnosticCode::DeadTrigger: return TEXT("DeadTrigger");
    case EM2MineDiagnosticCode::InvalidMine: return TEXT("InvalidMine");
    case EM2MineDiagnosticCode::DuplicateStep: return TEXT("DuplicateStep");
    case EM2MineDiagnosticCode::InvalidConfiguration: return TEXT("InvalidConfiguration");
    case EM2MineDiagnosticCode::DamageAppendFailed: return TEXT("DamageAppendFailed");
    case EM2MineDiagnosticCode::InvalidDamageEvent: return TEXT("InvalidDamageEvent");
    default: return TEXT("Unknown");
    }
}
