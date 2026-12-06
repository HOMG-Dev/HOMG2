#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Simulation/UnitModel.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M2/M2CombatSimulation.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2PresentationCue.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "M2/M2SuppressionSimulation.h"
#include "M2/M2UnitMarker.h"
#include "M2/M2UnitPresentation.h"
#include "M2/M2UnitStateResolver.h"
#include "NavigationSystem.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
const TCHAR* D3MapPackage = TEXT("/Game/Maps/M2/L_M2_Field");
constexpr float D3FixedStepSeconds = 0.05f;
constexpr int32 D3ReplayStepCount = 120;

UWorld* FindD3PIEWorld()
{
    if (!GEngine) return nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (Context.WorldType == EWorldType::PIE && Context.World() && Context.World()->HasBegunPlay())
        {
            return Context.World();
        }
    }
    return nullptr;
}

FUnitEquipmentProfile MakeD3Equipment(const EUnitEquipmentKind Kind, const float Damage,
    const float Range, const float Radius)
{
    FUnitEquipmentProfile Equipment;
    Equipment.Kind = Kind;
    Equipment.Damage = Damage;
    Equipment.Range = Range;
    Equipment.Radius = Radius;
    return Equipment;
}

struct FD3RunResult
{
    uint32 ProjectileChecksum = 0;
    uint32 DamageChecksum = 0;
    uint32 CombatChecksum = 0;
    uint32 StateChecksum = 0;
    uint32 KeyEventChecksum = 0;
    uint64 TerminalChecksum = 0;
    int64 AppliedDamageCount = 0;
    int32 Steps = 0;
    int32 MovedUnits = 0;
    int32 IncapacitatedUnits = 0;
    int32 DirectProjectiles = 0;
    int32 AreaProjectiles = 0;
    int32 HitDamageEvents = 0;
    int32 ConditionTransitions = 0;
    int64 SpawnedProjectileCues = 0;
    int64 SpawnedDamageCues = 0;
    int64 SpawnedAppliedCues = 0;
    int32 ActiveCues = 0;
    bool bCuesCollisionFree = false;
    FString CombatTranscript;
    FString StateTranscript;
    FString FinalStateTranscript;
    FString SessionConditionsTranscript;
    FString IntentSummary;
    FString SuppressionSummary;
};

bool FindMemberCondition(const FFieldMatchSnapshot& Snapshot, const FGuid& MemberId,
    EFieldUnitCondition& OutCondition)
{
    for (const FFieldBattalionSnapshot& Battalion : Snapshot.Battalions)
    {
        for (const FFieldMemberSnapshot& Member : Battalion.Members)
        {
            if (Member.Id == MemberId)
            {
                OutCondition = Member.Condition;
                return true;
            }
        }
    }
    return false;
}
}

class FD3StartPIECommand final : public IAutomationLatentCommand
{
public:
    explicit FD3StartPIECommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
        EditorPlaySettings = TStrongObjectPtr<ULevelEditorPlaySettings>(
            NewObject<ULevelEditorPlaySettings>(GetTransientPackage()));
        EditorPlaySettings->SetPlayNetMode(PIE_Standalone);
        EditorPlaySettings->SetRunUnderOneProcess(true);
        EditorPlaySettings->SetPlayNumberOfClients(1);

        Params.EditorPlaySettings = EditorPlaySettings.Get();
        Params.GlobalMapOverride = D3MapPackage;
        Params.bAllowOnlineSubsystem = false;
        const FName ServerOptionsProperty(TEXT("AdditionalServerGameOptions"));
        if (FStrProperty* ServerOptions = CastField<FStrProperty>(
            ULevelEditorPlaySettings::StaticClass()->FindPropertyByName(ServerOptionsProperty)))
        {
            ServerOptions->SetPropertyValue_InContainer(EditorPlaySettings.Get(), TEXT("?M2SingleRound"));
        }
    }

    virtual bool Update() override
    {
        if (FPlatformTime::Seconds() - StartTime > 60.0)
        {
            Test.AddError(TEXT("D3 presentation PIE start timed out"));
            return true;
        }
        if (!bRequested)
        {
            bRequested = true;
            GEditor->RequestPlaySession(Params);
            return false;
        }
        return FindD3PIEWorld() != nullptr;
    }

private:
    FAutomationTestBase& Test;
    TStrongObjectPtr<ULevelEditorPlaySettings> EditorPlaySettings;
    FRequestPlaySessionParams Params;
    double StartTime = 0.0;
    bool bRequested = false;
};

class FD3PresentationPIEScenarioCommand final : public IAutomationLatentCommand
{
public:
    explicit FD3PresentationPIEScenarioCommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
    }

    virtual bool Update() override
    {
        if (FPlatformTime::Seconds() - StartTime > 360.0)
        {
            Test.AddError(TEXT("D3 presentation PIE scenario timed out"));
            return true;
        }

        UWorld* World = FindD3PIEWorld();
        if (!World)
        {
            return false;
        }
        if (Stage == 0)
        {
            if (!Initialize(World))
            {
                if (FPlatformTime::Seconds() - StartTime > 30.0)
                {
                    const AFieldGameMode* FieldMode = World->GetAuthGameMode<AFieldGameMode>();
                    Test.AddError(FString::Printf(
                        TEXT("D3 production presentation stack did not initialize in time: gameMode=%d singleRound=%d session=%d members=%d presentation=%d"),
                        FieldMode != nullptr, FieldMode && FieldMode->IsSingleRoundMode(),
                        FieldMode && FieldMode->GetMatchSession() != nullptr,
                        FieldMode ? FieldMode->GetM2MemberIds().Num() : -1,
                        FieldMode && FieldMode->GetM2UnitPresentation() != nullptr));
                    return true;
                }
                return false;
            }
            BuildStart = FPlatformTime::Seconds();
            Stage = 1;
            return false;
        }
        if (Stage == 1)
        {
            if (!UNavigationSystemV1::IsNavigationBeingBuilt(World) &&
                FPlatformTime::Seconds() - BuildStart >= 1.0)
            {
                if (!SetupScenario()) return true;
                Stage = 2;
                CoverBuildStart = FPlatformTime::Seconds();
            }
            return false;
        }
        if (Stage == 2)
        {
            if (!UNavigationSystemV1::IsNavigationBeingBuilt(World) &&
                FPlatformTime::Seconds() - CoverBuildStart >= 1.0)
            {
                if (!RunReplay(true, EnabledRun)) return true;
                Stage = 3;
            }
            return false;
        }
        if (Stage == 3)
        {
            if (!RunReplay(false, DisabledRun)) return true;
            Stage = 4;
            return false;
        }
        if (Stage == 4)
        {
            if (!CompareReplays()) return true;
            if (!VerifyCleanup()) return true;
            Stage = 5;
            return true;
        }
        return false;
    }

private:
    bool Initialize(UWorld* World)
    {
        for (TActorIterator<AM2SceneService> It(World); It; ++It)
        {
            SceneService = *It;
            break;
        }
        GameMode = World->GetAuthGameMode<AFieldGameMode>();
        Session = GameMode ? GameMode->GetMatchSession() : nullptr;
        UnitModel = World->GetSubsystem<UUnitModel>();
        Simulation = World->GetSubsystem<UM2FixedStepSimulation>();
        Combat = World->GetSubsystem<UM2CombatSimulationSubsystem>();
        Resolver = World->GetSubsystem<UM2UnitStateResolverSubsystem>();
        Suppression = GameMode ? GameMode->GetM2SuppressionSimulationSubsystem() : nullptr;
        if (!SceneService || !GameMode || !Session || !UnitModel || !Simulation || !Combat || !Resolver ||
            !Suppression)
        {
            return false;
        }

        // UE 5.8 editor PIE does not consistently propagate AdditionalServerGameOptions
        // to an in-process standalone session. This helper enters the exact production
        // M2 initialization path; it does not install a simulation or presentation substitute.
        if (GameMode->GetM2MemberIds().IsEmpty() && !GameMode->InitializeM2ForcesForTest())
        {
            Test.AddError(TEXT("D3 could not enter the production M2 single-round fixture"));
            return false;
        }
        Presentation = GameMode->GetM2UnitPresentation();
        if (!Presentation)
        {
            return false;
        }

        MemberIds = GameMode->GetM2MemberIds();
        if (!Test.TestEqual(TEXT("D3 production entry creates twelve M2 members"), MemberIds.Num(), 12)) return false;
        if (!Test.TestEqual(TEXT("D3 production entry creates twelve unit markers"),
            GameMode->GetM2UnitMarkers().Num(), 12)) return false;
        if (!Test.TestTrue(TEXT("D3 presentation is enabled by default on production entry"),
            GameMode->IsM2PresentationEnabled())) return false;
        if (!Test.TestTrue(TEXT("D3 presentation binds every production marker"),
            Presentation->GetBoundMarkerCount() == MemberIds.Num())) return false;
        if (!Test.TestFalse(TEXT("D3 presentation is activated only when the round starts"),
            Presentation->IsRoundActive())) return false;

        VanguardIds.Reset();
        OppositionIds.Reset();
        for (const FGuid& MemberId : MemberIds)
        {
            FUnitSimulationSnapshot Unit;
            if (!Test.TestTrue(TEXT("D3 reads a production member"), UnitModel->ReadSimulationUnit(MemberId, Unit)))
            {
                return false;
            }
            (Unit.Team == EUnitTeam::Vanguard ? VanguardIds : OppositionIds).Add(MemberId);
        }
        VanguardIds.Sort([](const FGuid& A, const FGuid& B) { return A.ToString() < B.ToString(); });
        OppositionIds.Sort([](const FGuid& A, const FGuid& B) { return A.ToString() < B.ToString(); });
        if (!Test.TestTrue(TEXT("D3 production fixture has two six-member teams"),
            VanguardIds.Num() == 6 && OppositionIds.Num() == 6)) return false;

        Simulation->SetTestAutomaticTickEnabled(false);
        return true;
    }

    bool SetupScenario()
    {
        const FVector VanguardCenter(-2500.f, -1200.f, 100.f);
        const FVector OppositionCenter(-800.f, -1200.f, 100.f);
        auto SetSide = [this](const TArray<FGuid>& Ids, const FVector& Center,
            const EUnitEquipmentKind Kind, const float Damage, const float Range,
            const float Radius) -> bool
        {
            for (int32 Index = 0; Index < Ids.Num(); ++Index)
            {
                const FVector Location = Center + FVector((Index % 2) * 70.f, (Index / 2 - 1) * 130.f, 0.f);
                if (!Test.TestTrue(TEXT("D3 restores pre-run health and organization"),
                        UnitModel->SetUnitStateForTest(Ids[Index], 100.f, 100.f)) ||
                    !Test.TestTrue(TEXT("D3 assigns scenario equipment"),
                        UnitModel->SetUnitEquipment(Ids[Index], MakeD3Equipment(Kind, Damage, Range, Radius))) ||
                    !Test.TestTrue(TEXT("D3 places the scenario unit"),
                        UnitModel->SetUnitLocation(Ids[Index], Location)))
                {
                    return false;
                }
                InitialLocations.Add(Ids[Index], Location);
            }
            return true;
        };
        if (!SetSide(VanguardIds, VanguardCenter, EUnitEquipmentKind::DirectFire, 8.f, 1400.f, 0.f) ||
            !SetSide(OppositionIds, OppositionCenter, EUnitEquipmentKind::AreaEffect, 6.f, 1800.f, 350.f))
        {
            return false;
        }
        for (int32 Index = 0; Index < 3; ++Index)
        {
            if (!Test.TestTrue(TEXT("D3 seeds real C4 pressure without faking movement"),
                    UnitModel->SetUnitStateForTest(VanguardIds[Index], 100.f, 0.f)))
            {
                return false;
            }
        }
        for (const FGuid& MemberId : OppositionIds)
        {
            if (!Test.TestTrue(TEXT("D3 seeds one canonical lethal damage threshold"),
                    UnitModel->SetUnitStateForTest(MemberId, 8.f, 100.f)))
            {
                return false;
            }
        }

        const FFieldMatchSnapshot Snapshot = Session->GetSnapshot();
        if (!Test.TestTrue(TEXT("D3 scenario has two battalions for production orders"),
            Snapshot.Battalions.Num() == 2)) return false;
        auto CommitAggressiveOrder = [this](const FGuid& BattalionId, const FVector& Target,
            const TCHAR* Label) -> bool
        {
            const FFieldCommandResult Begin = Session->BeginBattalionTargetSelection(BattalionId);
            if (!Test.TestTrue(*FString::Printf(TEXT("D3 begins %s target selection"), Label),
                    Begin.Succeeded())) return false;
            const FFieldCommandResult Draft = Session->SetBattalionOrderDraftTarget(Target);
            if (!Test.TestTrue(*FString::Printf(TEXT("D3 drafts %s attack target"), Label),
                    Draft.Succeeded())) return false;
            const FFieldCommandResult Tactic = Session->SetBattalionOrderDraftTactic(
                BattalionId, EFieldBattalionTactic::Aggressive);
            if (!Test.TestTrue(*FString::Printf(TEXT("D3 sets %s aggressive tactic"), Label),
                    Tactic.Succeeded())) return false;
            return Test.TestTrue(*FString::Printf(TEXT("D3 commits %s production order"), Label),
                Session->CommitBattalionOrderDraft(BattalionId).Succeeded());
        };
        if (!CommitAggressiveOrder(Snapshot.Battalions[0].Id, OppositionCenter, TEXT("Vanguard")) ||
            !CommitAggressiveOrder(Snapshot.Battalions[1].Id, VanguardCenter, TEXT("Opposition")))
        {
            return false;
        }
        if (TestCovers.IsEmpty())
        {
            UWorld* World = SceneService->GetWorld();
            auto SpawnCover = [World](const FGuid& StableId, const FVector& Location,
                const FRotator& Rotation) -> AM2SceneCover*
            {
                const FTransform Transform(Rotation, Location, FVector(1.6f, 0.65f, 1.8f));
                AM2SceneCover* Cover = World
                    ? World->SpawnActorDeferred<AM2SceneCover>(AM2SceneCover::StaticClass(), Transform) : nullptr;
                if (Cover)
                {
                    Cover->SetStableId(StableId);
                    Cover->SetSceneLabel(FString::Printf(TEXT("D3 cover %s"),
                        *StableId.ToString(EGuidFormats::Short)));
                    Cover->FinishSpawning(Transform);
                }
                return Cover;
            };
            TestCovers.Add(SpawnCover(FGuid(0xD300C001u, 0xD300C002u, 0xD300C003u, 0xD300C004u),
                FVector(-1850.f, -1000.f, 120.f), FRotator::ZeroRotator));
            TestCovers.Add(SpawnCover(FGuid(0xD300C011u, 0xD300C012u, 0xD300C013u, 0xD300C014u),
                FVector(-1650.f, -850.f, 120.f), FRotator(0.f, 45.f, 0.f)));
            if (!Test.TestTrue(TEXT("D3 spawns deterministic reachable cover"),
                    !TestCovers.Contains(nullptr))) return false;
            if (UNavigationSystemV1* NavSystem = UNavigationSystemV1::GetCurrent(World))
            {
                NavSystem->Build();
            }
        }
        SceneService->RefreshScene();
        return true;
    }

    bool RunReplay(const bool bPresentationEnabled, FD3RunResult& Out)
    {
        if (!Presentation || !Simulation || !Session || !GameMode) return false;
        if (Simulation->IsRunning())
        {
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
        }
        Presentation->DeactivateRound();
        if (!Test.TestTrue(TEXT("D3 replay returns to Deployment"),
            Session->SetTestMatchPhase(EFieldMatchPhase::Deployment))) return false;
        GameMode->SetM2PresentationEnabled(bPresentationEnabled);
        if (!SetupScenario())
        {
            return false;
        }
        if (!Test.TestTrue(TEXT("D3 production session enters Spectating"), Session->Ready()))
        {
            return false;
        }
        if (!Test.TestTrue(TEXT("D3 production fixed-step starts"), Simulation->IsRunning())) return false;
        if (!Test.TestTrue(TEXT("D3 presentation follows the production round activation"),
            Presentation->IsRoundActive())) return false;
        if (!Test.TestEqual(TEXT("D3 explicit render toggle is reflected"),
            Presentation->IsPresentationEnabled(), bPresentationEnabled)) return false;

        for (int32 Step = 0; Step < D3ReplayStepCount; ++Step)
        {
            Simulation->AdvanceRenderTime(D3FixedStepSeconds);
            Presentation->AdvancePresentation(D3FixedStepSeconds);
        }
        Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);

        const int64 ProjectileCuesBeforeIdle = Presentation->GetSpawnedProjectileCueCount();
        const int64 DamageCuesBeforeIdle = Presentation->GetSpawnedDamageCueCount();
        const int64 AppliedCuesBeforeIdle = Presentation->GetSpawnedAppliedCueCount();
        Presentation->AdvancePresentation(D3FixedStepSeconds);
        Presentation->AdvancePresentation(D3FixedStepSeconds);
        if (!Test.TestEqual(TEXT("D3 idle presentation does not repeat projectile cues"),
            Presentation->GetSpawnedProjectileCueCount(), ProjectileCuesBeforeIdle) ||
            !Test.TestEqual(TEXT("D3 idle presentation does not repeat damage cues"),
                Presentation->GetSpawnedDamageCueCount(), DamageCuesBeforeIdle) ||
            !Test.TestEqual(TEXT("D3 idle presentation does not repeat condition cues"),
                Presentation->GetSpawnedAppliedCueCount(), AppliedCuesBeforeIdle))
        {
            return false;
        }

        Out.ProjectileChecksum = Combat->GetProjectileChecksum();
        Out.DamageChecksum = Combat->GetDamageChecksum();
        Out.CombatChecksum = Combat->GetCombatChecksum();
        Out.StateChecksum = Resolver->GetStateChecksum();
        Out.KeyEventChecksum = Simulation->GetKeyEventChecksum();
        Out.TerminalChecksum = Simulation->GetTerminalStateChecksum();
        Out.AppliedDamageCount = Resolver->GetTotalAppliedDamageEvents();
        Out.Steps = Simulation->GetStepIndex();
        Out.CombatTranscript = Combat->GetCombatTranscript();
        Out.StateTranscript = Resolver->GetStateTranscript();
        Out.SpawnedProjectileCues = Presentation->GetSpawnedProjectileCueCount();
        Out.SpawnedDamageCues = Presentation->GetSpawnedDamageCueCount();
        Out.SpawnedAppliedCues = Presentation->GetSpawnedAppliedCueCount();
        Out.ActiveCues = Presentation->GetActiveCueCount();
        Out.bCuesCollisionFree = Presentation->HasOnlyCollisionFreeCues();

        int32 AdvanceIntents = 0;
        int32 HoldIntents = 0;
        int32 AppliedNonHoldIntents = 0;
        int32 RejectedNonHoldIntents = 0;
        for (const FM2FixedStepDiagnostic& Diagnostic : Simulation->GetDiagnostics())
        {
            for (const FM2UnitDecisionIntent& Intent : Diagnostic.Intents)
            {
                if (Intent.Kind == EM2DecisionKind::Hold) ++HoldIntents;
                else ++AdvanceIntents;
                if (Intent.Kind != EM2DecisionKind::Hold)
                {
                    if (Intent.CommitState == EM2IntentCommitState::Applied) ++AppliedNonHoldIntents;
                    else if (Intent.CommitState == EM2IntentCommitState::Rejected) ++RejectedNonHoldIntents;
                }
            }
        }
        Out.IntentSummary = FString::Printf(TEXT("hold=%d nonhold=%d appliedNonHold=%d rejectedNonHold=%d"),
            HoldIntents, AdvanceIntents, AppliedNonHoldIntents, RejectedNonHoldIntents);

        int32 SteadyStates = 0;
        int32 SuppressedStates = 0;
        int32 DisengagingStates = 0;
        int32 ReorganizingStates = 0;
        int32 IncapacitatedStates = 0;
        int32 SuppressedTransitions = 0;
        int32 DisengagingTransitions = 0;
        float MaxPressure = 0.f;
        for (const TPair<FGuid, FM2SuppressionUnitState>& Pair : Suppression->GetUnitStates())
        {
            switch (Pair.Value.State)
            {
            case EM2PressureState::Suppressed: ++SuppressedStates; break;
            case EM2PressureState::Disengaging: ++DisengagingStates; break;
            case EM2PressureState::Reorganizing:
            case EM2PressureState::ConservativeHold: ++ReorganizingStates; break;
            case EM2PressureState::Incapacitated: ++IncapacitatedStates; break;
            default: ++SteadyStates; break;
            }
        }
        for (const FM2SuppressionEvent& Event : Suppression->GetEvents())
        {
            if (Event.State == EM2PressureState::Suppressed &&
                Event.PreviousState != EM2PressureState::Suppressed) ++SuppressedTransitions;
            if (Event.State == EM2PressureState::Disengaging) ++DisengagingTransitions;
            MaxPressure = FMath::Max(MaxPressure, Event.Evidence.PressureScore);
        }
        Out.SuppressionSummary = FString::Printf(TEXT("steady=%d suppressed=%d disengaging=%d reorganizing=%d incap=%d events=%d transitions=%d/%d maxPressure=%.3f"),
            SteadyStates, SuppressedStates, DisengagingStates, ReorganizingStates,
            IncapacitatedStates, Suppression->GetEvents().Num(), SuppressedTransitions,
            DisengagingTransitions, MaxPressure);

        for (const FM2CombatProjectileEvent& Projectile : Combat->GetProjectileEvents())
        {
            Out.DirectProjectiles += Projectile.WeaponKind == EUnitEquipmentKind::DirectFire ? 1 : 0;
            Out.AreaProjectiles += Projectile.WeaponKind == EUnitEquipmentKind::AreaEffect ? 1 : 0;
        }
        for (const FM2CombatDamageEvent& Damage : Combat->GetDamageEvents())
        {
            Out.HitDamageEvents += Damage.Damage > 0.f ? 1 : 0;
        }
        for (const FM2UnitStateDamageEvent& Applied : Resolver->GetAppliedEvents())
        {
            Out.ConditionTransitions += Applied.ConditionAfter != Applied.ConditionBefore ? 1 : 0;
        }

        TArray<FGuid> OrderedIds = MemberIds;
        OrderedIds.Sort([](const FGuid& A, const FGuid& B) { return A.ToString() < B.ToString(); });
        const FFieldMatchSnapshot SessionSnapshot = Session->GetSnapshot();
        for (const FGuid& MemberId : OrderedIds)
        {
            FUnitSimulationSnapshot Unit;
            FUnitSnapshot Safe;
            EFieldUnitCondition FieldCondition = EFieldUnitCondition::Healthy;
            if (!Test.TestTrue(TEXT("D3 reads final simulation state"),
                    UnitModel->ReadSimulationUnit(MemberId, Unit)) ||
                !Test.TestTrue(TEXT("D3 reads final safe condition"), UnitModel->ReadUnit(MemberId, Safe)) ||
                !Test.TestTrue(TEXT("D3 reads final session condition"),
                    FindMemberCondition(SessionSnapshot, MemberId, FieldCondition)))
            {
                return false;
            }
            Out.FinalStateTranscript += FString::Printf(TEXT("%s|L=%.4f,%.4f,%.4f|H=%.4f/%.4f|O=%.4f/%.4f|C=%d;"),
                *MemberId.ToString(EGuidFormats::Short), Unit.Location.X, Unit.Location.Y, Unit.Location.Z,
                Unit.CurrentHealth, Unit.MaximumHealth, Unit.CurrentOrganization, Unit.MaximumOrganization,
                static_cast<int32>(Safe.Condition));
            Out.SessionConditionsTranscript += FString::Printf(TEXT("%s:%d:%d;"),
                *MemberId.ToString(EGuidFormats::Short), static_cast<int32>(FieldCondition),
                UnitModel->CanParticipateInObjectiveContest(MemberId) ? 1 : 0);
            if (const FVector* InitialLocation = InitialLocations.Find(MemberId))
            {
                if (FVector::DistSquared2D(*InitialLocation, Unit.Location) > 1.f) ++Out.MovedUnits;
            }
            if (Safe.Condition == EUnitCondition::Incapacitated) ++Out.IncapacitatedUnits;
        }

        for (const TObjectPtr<AM2UnitMarker>& Marker : GameMode->GetM2UnitMarkers())
        {
            if (IsValid(Marker))
            {
                Marker->BindFixedStepSimulation(Simulation);
            }
        }

        Test.AddInfo(FString::Printf(
            TEXT("D3 replay enabled=%d steps=%d projectiles=%d/%d damage=%d applied=%lld transitions=%d moved=%d incap=%d cues=%lld/%lld/%lld active=%d intents[%s] suppression[%s] checksums combat=%08X state=%08X key=%08X terminal=%016llX"),
            bPresentationEnabled ? 1 : 0, Out.Steps, Out.DirectProjectiles, Out.AreaProjectiles,
            Out.HitDamageEvents, Out.AppliedDamageCount, Out.ConditionTransitions, Out.MovedUnits,
            Out.IncapacitatedUnits, Out.SpawnedProjectileCues, Out.SpawnedDamageCues,
            Out.SpawnedAppliedCues, Out.ActiveCues, *Out.IntentSummary, *Out.SuppressionSummary,
            Out.CombatChecksum, Out.StateChecksum,
            Out.KeyEventChecksum, Out.TerminalChecksum));

        if (bPresentationEnabled)
        {
            if (!Test.TestTrue(TEXT("D3 enabled replay produced projectile presentation"),
                    Out.SpawnedProjectileCues > 0) ||
                !Test.TestTrue(TEXT("D3 enabled replay produced damage presentation"),
                    Out.SpawnedDamageCues > 0) ||
                !Test.TestTrue(TEXT("D3 enabled replay produced condition presentation"),
                    Out.SpawnedAppliedCues > 0) ||
                !Test.TestTrue(TEXT("D3 enabled replay keeps transient cues bounded"),
                    Out.ActiveCues <= Presentation->GetMaxActiveCues()) ||
                !Test.TestTrue(TEXT("D3 all live cues disable collision and overlap"), Out.bCuesCollisionFree))
            {
                return false;
            }
        }
        else
        {
            if (!Test.TestEqual(TEXT("D3 disabled presentation creates no projectile cues"),
                    Out.SpawnedProjectileCues, static_cast<int64>(0)) ||
                !Test.TestEqual(TEXT("D3 disabled presentation creates no damage cues"),
                    Out.SpawnedDamageCues, static_cast<int64>(0)) ||
                !Test.TestEqual(TEXT("D3 disabled presentation creates no condition cues"),
                    Out.SpawnedAppliedCues, static_cast<int64>(0)) ||
                !Test.TestEqual(TEXT("D3 disabled presentation leaves no live cues"), Out.ActiveCues, 0))
            {
                return false;
            }
        }

        return true;
    }

    bool CompareReplays()
    {
        const bool bChecksumsEqual =
            EnabledRun.ProjectileChecksum == DisabledRun.ProjectileChecksum &&
            EnabledRun.DamageChecksum == DisabledRun.DamageChecksum &&
            EnabledRun.CombatChecksum == DisabledRun.CombatChecksum &&
            EnabledRun.StateChecksum == DisabledRun.StateChecksum &&
            EnabledRun.KeyEventChecksum == DisabledRun.KeyEventChecksum &&
            EnabledRun.TerminalChecksum == DisabledRun.TerminalChecksum &&
            EnabledRun.AppliedDamageCount == DisabledRun.AppliedDamageCount &&
            EnabledRun.Steps == DisabledRun.Steps;
        if (!Test.TestTrue(TEXT("D3 presentation on/off preserves all canonical checksums and counts"), bChecksumsEqual))
        {
            return false;
        }
        if (!Test.TestTrue(TEXT("D3 presentation on/off preserves D1 combat transcript"),
                EnabledRun.CombatTranscript == DisabledRun.CombatTranscript) ||
            !Test.TestTrue(TEXT("D3 presentation on/off preserves D2 state transcript"),
                EnabledRun.StateTranscript == DisabledRun.StateTranscript) ||
            !Test.TestTrue(TEXT("D3 presentation on/off preserves final Mass and condition state"),
                EnabledRun.FinalStateTranscript == DisabledRun.FinalStateTranscript) ||
            !Test.TestTrue(TEXT("D3 presentation on/off preserves production session result conditions"),
                EnabledRun.SessionConditionsTranscript == DisabledRun.SessionConditionsTranscript))
        {
            return false;
        }
        if (!Test.TestTrue(TEXT("D3 replay produced both direct and area projectiles"),
                EnabledRun.DirectProjectiles > 0 && EnabledRun.AreaProjectiles > 0) ||
            !Test.TestTrue(TEXT("D3 replay produced canonical hits"), EnabledRun.HitDamageEvents > 0) ||
            !Test.TestTrue(TEXT("D3 replay produced condition transitions"), EnabledRun.ConditionTransitions > 0) ||
            !Test.TestTrue(TEXT("D3 replay visibly exercises moving units"), EnabledRun.MovedUnits > 0) ||
            !Test.TestTrue(TEXT("D3 replay visibly exercises incapacitation"), EnabledRun.IncapacitatedUnits > 0))
        {
            return false;
        }
        return true;
    }

    bool VerifyCleanup()
    {
        const TArray<FGuid> OwnedIds = GameMode->GetM2MemberIds();
        GameMode->ClearM2ForcesForTest();
        if (!Test.TestTrue(TEXT("D3 cleanup clears presentation ownership"),
            GameMode->GetM2UnitPresentation() == nullptr) ||
            !Test.TestTrue(TEXT("D3 cleanup clearing removes marker ownership"), GameMode->GetM2UnitMarkers().IsEmpty()))
        {
            return false;
        }
        for (const FGuid& MemberId : OwnedIds)
        {
            if (!Test.TestFalse(TEXT("D3 cleanup removes each owned Mass unit"), UnitModel->HasUnit(MemberId)))
            {
                return false;
            }
        }
        for (AM2SceneCover* Cover : TestCovers)
        {
            if (IsValid(Cover)) Cover->Destroy();
        }
        TestCovers.Reset();
        SceneService->RefreshScene();
        int32 PresentationActors = 0;
        int32 CueActors = 0;
        for (TActorIterator<AM2UnitPresentation> It(FindD3PIEWorld()); It; ++It) ++PresentationActors;
        for (TActorIterator<AM2PresentationCue> It(FindD3PIEWorld()); It; ++It) ++CueActors;
        return Test.TestEqual(TEXT("D3 cleanup destroys presentation actors"), PresentationActors, 0) &&
            Test.TestEqual(TEXT("D3 cleanup destroys transient cue actors"), CueActors, 0);
    }

    FAutomationTestBase& Test;
    double StartTime = 0.0;
    double BuildStart = 0.0;
    double CoverBuildStart = 0.0;
    int32 Stage = 0;
    AM2SceneService* SceneService = nullptr;
    AFieldGameMode* GameMode = nullptr;
    UFieldMatchSession* Session = nullptr;
    UUnitModel* UnitModel = nullptr;
    UM2FixedStepSimulation* Simulation = nullptr;
    UM2CombatSimulationSubsystem* Combat = nullptr;
    UM2UnitStateResolverSubsystem* Resolver = nullptr;
    UM2SuppressionSimulationSubsystem* Suppression = nullptr;
    AM2UnitPresentation* Presentation = nullptr;
    TArray<FGuid> MemberIds;
    TArray<FGuid> VanguardIds;
    TArray<FGuid> OppositionIds;
    TMap<FGuid, FVector> InitialLocations;
    TArray<AM2SceneCover*> TestCovers;
    FD3RunResult EnabledRun;
    FD3RunResult DisabledRun;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2UnitPresentationMapTest,
    "HOMG2.M2.Presentation.MapPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2UnitPresentationMapTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->PlayWorld)
    {
        AddError(TEXT("Start D3 presentation PIE test outside PIE"));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(D3MapPackage));
    ADD_LATENT_AUTOMATION_COMMAND(FD3StartPIECommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FD3PresentationPIEScenarioCommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

#endif
