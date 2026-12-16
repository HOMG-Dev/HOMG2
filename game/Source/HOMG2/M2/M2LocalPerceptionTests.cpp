#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "CoreMinimal.h"
#include <limits>
#include "CollisionQueryParams.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Simulation/UnitModel.h"
#include "GameFramework/WorldSettings.h"
#include "M1/FieldGameMode.h"
#include "M1/FieldMatchSession.h"
#include "M1/FieldPlayerController.h"
#include "M2/M2FixedStepSimulation.h"
#include "M2/M2LocalPerception.h"
#include "M2/M2TacticalDecision.h"
#include "M2/M2SceneActors.h"
#include "M2/M2SceneService.h"
#include "M2/M2UnitPresentation.h"
#include "NavigationSystem.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tests/AutomationCommon.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
constexpr float LocalObservationFixedStep = 0.05f;

UWorld* FindLocalObservationPIEWorld()
{
    if (!GEngine)
    {
        return nullptr;
    }
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (Context.WorldType == EWorldType::PIE && Context.World() && Context.World()->HasBegunPlay())
        {
            return Context.World();
        }
    }
    return nullptr;
}

AM2SceneCover* SpawnPerceptionCover(UWorld* World, const FVector& Location, const FGuid& StableId,
    const FRotator& Rotation = FRotator::ZeroRotator,
    const FVector& Scale = FVector(1.6f, 0.65f, 1.8f))
{
    const FTransform Transform(Rotation, Location, Scale);
    AM2SceneCover* Cover = World->SpawnActorDeferred<AM2SceneCover>(AM2SceneCover::StaticClass(), Transform);
    if (Cover)
    {
        Cover->SetStableId(StableId);
        Cover->SetSceneLabel(FString::Printf(TEXT("C1 cover %s"), *StableId.ToString(EGuidFormats::Short)));
        Cover->FinishSpawning(Transform);
    }
    return Cover;
}

AM2SceneBlocker* SpawnPerceptionBlocker(UWorld* World, const FVector& Location, const FVector& Scale)
{
    const FTransform Transform(FRotator::ZeroRotator, Location, Scale);
    AM2SceneBlocker* Blocker = World->SpawnActorDeferred<AM2SceneBlocker>(AM2SceneBlocker::StaticClass(), Transform);
    if (Blocker)
    {
        Blocker->SetStableId(FGuid::NewGuid());
        Blocker->SetSceneLabel(TEXT("C1 occlusion blocker"));
        Blocker->FinishSpawning(Transform);
    }
    return Blocker;
}

const FM2CoverApproachCandidateSnapshot* FindCandidateForCover(
    const TArray<FM2CoverApproachCandidateSnapshot>& Candidates, const FGuid& CoverId)
{
    return Candidates.FindByPredicate([&CoverId](const FM2CoverApproachCandidateSnapshot& Candidate)
    {
        return Candidate.CoverId == CoverId;
    });
}

FString MakeObservationTranscript(const FM2ParticipantDecisionInput& Input)
{
    if (!Input.Observation)
    {
        return FString::Printf(TEXT("S%d|observation=missing\n"), Input.StepIndex);
    }
    const FM2LocalUnitObservation& Observation = *Input.Observation;
    FString Transcript = FString::Printf(TEXT("S%d|observer=%s|team=%d|enemies=%d|visible=%d|allies=%d\n"),
        Input.StepIndex, *Observation.ObserverId.ToString(EGuidFormats::Short),
        static_cast<int32>(Observation.Team), Observation.EnemyObservations.Num(),
        Observation.VisibleEnemies.Num(), Observation.Allies.Num());
    for (const FM2LocalEnemyObservation& Enemy : Observation.EnemyObservations)
    {
        Transcript += FString::Printf(TEXT(" enemy=%s|visible=%d|blockScene=%s|blockActor=%s|reason=%s\n"),
            *Enemy.Member.MemberId.ToString(EGuidFormats::Short), Enemy.bVisible ? 1 : 0,
            *Enemy.BlockingSceneId.ToString(EGuidFormats::Short), *Enemy.BlockingActorName, *Enemy.Reason);
    }
    for (const FM2LocalCandidate& Candidate : Observation.Candidates)
    {
        Transcript += FString::Printf(TEXT(" candidate=%d|feasible=%d|related=%s|cover=%s|reason=%s|coverage=%s\n"),
            static_cast<int32>(Candidate.Kind), Candidate.bFeasible ? 1 : 0,
            *Candidate.RelatedMemberId.ToString(EGuidFormats::Short),
            *Candidate.CoverId.ToString(EGuidFormats::Short), *Candidate.Reason, *Candidate.CoverageDiagnostic);
    }
    for (const FM2LocalCoverDiagnostic& Cover : Observation.CoverDiagnostics)
    {
        Transcript += FString::Printf(TEXT(" cover=%s|status=%d|distance=%.3f|reason=%s\n"),
            *Cover.CoverId.ToString(EGuidFormats::Short), static_cast<int32>(Cover.Status),
            Cover.DistanceFromObserver, *Cover.Reason);
    }
    return Transcript;
}
bool HasCandidateForCover(const TArray<FM2CoverApproachCandidateSnapshot>& Candidates, const FGuid& CoverId)
{
    return Candidates.ContainsByPredicate([&CoverId](const FM2CoverApproachCandidateSnapshot& Candidate)
    {
        return Candidate.CoverId == CoverId;
    });
}

const FM2CoverCandidateDiagnosticSnapshot* FindCoverDiagnostic(
    const TArray<FM2CoverCandidateDiagnosticSnapshot>& Diagnostics, const FGuid& CoverId)
{
    return Diagnostics.FindByPredicate([&CoverId](const FM2CoverCandidateDiagnosticSnapshot& Diagnostic)
    {
        return Diagnostic.CoverId == CoverId;
    });
}

const FM2LocalCandidate* FindLocalCandidate(const FM2LocalUnitObservation& Observation, EM2LocalCandidateKind Kind)
{
    return Observation.Candidates.FindByPredicate([Kind](const FM2LocalCandidate& Candidate)
    {
        return Candidate.Kind == Kind;
    });
}

bool HasVisibleEnemy(const FM2LocalUnitObservation& Observation, const FGuid& MemberId)
{
    return Observation.VisibleEnemies.ContainsByPredicate([&MemberId](const FM2LocalObservedMember& Enemy)
    {
        return Enemy.MemberId == MemberId;
    });
}

bool HasSeekCoverForCover(const FM2LocalUnitObservation& Observation, const FGuid& CoverId)
{
    return Observation.Candidates.ContainsByPredicate([&CoverId](const FM2LocalCandidate& Candidate)
    {
        return Candidate.Kind == EM2LocalCandidateKind::SeekCover && Candidate.CoverId == CoverId &&
            Candidate.bFeasible;
    });
}

const FM2LocalCoverDiagnostic* FindLocalCoverDiagnostic(const FM2LocalUnitObservation& Observation,
    const FGuid& CoverId)
{
    return Observation.CoverDiagnostics.FindByPredicate([&CoverId](const FM2LocalCoverDiagnostic& Diagnostic)
    {
        return Diagnostic.CoverId == CoverId;
    });
}
FString MakeUnitStateTranscript(const TArray<FGuid>& MemberIds, UUnitModel* UnitModel)
{
    FString Transcript;
    for (const FGuid& MemberId : MemberIds)
    {
        FUnitSimulationSnapshot Unit;
        if (UnitModel->ReadSimulationUnit(MemberId, Unit))
        {
            Transcript += FString::Printf(TEXT("%s|%.5f,%.5f,%.5f|%.5f\n"),
                *MemberId.ToString(EGuidFormats::Short), Unit.Location.X, Unit.Location.Y, Unit.Location.Z,
                Unit.CurrentHealth);
        }
    }
    return Transcript;
}

FString MakeVisibleIntelTranscript(const FFieldMatchSnapshot& Snapshot)
{
    FString Transcript = FString::Printf(TEXT("count=%d\n"), Snapshot.VisibleIntel.Num());
    for (const FFieldIntelSnapshot& Intel : Snapshot.VisibleIntel)
    {
        Transcript += FString::Printf(TEXT("%.5f,%.5f,%.5f|%s\n"),
            Intel.Location.X, Intel.Location.Y, Intel.Location.Z, *Intel.Label.ToString());
    }
    return Transcript;
}
}

class FM2LocalObservationStartPIECommand final : public IAutomationLatentCommand
{
public:
    FM2LocalObservationStartPIECommand(FAutomationTestBase& InTest, const FString& MapPackage)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
        EditorPlaySettings = TStrongObjectPtr<ULevelEditorPlaySettings>(
            NewObject<ULevelEditorPlaySettings>(GetTransientPackage()));
        EditorPlaySettings->SetPlayNetMode(PIE_Standalone);
        EditorPlaySettings->SetRunUnderOneProcess(true);
        EditorPlaySettings->SetPlayNumberOfClients(1);

        Params.EditorPlaySettings = EditorPlaySettings.Get();
        Params.GlobalMapOverride = MapPackage;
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
            Test.AddError(TEXT("Requesting M2 local observation PIE session timed out"));
            return true;
        }
        if (!bRequested)
        {
            bRequested = true;
            GEditor->RequestPlaySession(Params);
            return false;
        }
        return FindLocalObservationPIEWorld() != nullptr;
    }

private:
    FAutomationTestBase& Test;
    TStrongObjectPtr<ULevelEditorPlaySettings> EditorPlaySettings;
    FRequestPlaySessionParams Params;
    double StartTime = 0.0;
    bool bRequested = false;
};

class FM2LocalObservationScenarioCommand final : public IAutomationLatentCommand
{
public:
    explicit FM2LocalObservationScenarioCommand(FAutomationTestBase& InTest)
        : Test(InTest)
        , StartTime(FPlatformTime::Seconds())
    {
    }

    virtual bool Update() override
    {
        if (FPlatformTime::Seconds() - StartTime > 90.0)
        {
            Test.AddError(TEXT("M2 local observation PIE scenario timed out"));
            return true;
        }

        UWorld* World = FindLocalObservationPIEWorld();
        if (!World)
        {
            return false;
        }

        if (Stage == 0)
        {
            for (TActorIterator<AM2SceneService> It(World); It; ++It)
            {
                SceneService = *It;
                break;
            }
            GameMode = World->GetAuthGameMode<AFieldGameMode>();
            UnitModel = World->GetSubsystem<UUnitModel>();
            Simulation = World->GetSubsystem<UM2FixedStepSimulation>();
            Perception = World->GetSubsystem<UM2LocalPerceptionSubsystem>();
            NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
            for (TActorIterator<AFieldPlayerController> It(World); It; ++It)
            {
                PlayerController = *It;
                break;
            }

            if (!SceneService || !GameMode || !UnitModel || !Simulation || !Perception ||
                !NavigationSystem || !PlayerController)
            {
                if (FPlatformTime::Seconds() - StartTime > 15.0)
                {
                    Test.AddError(TEXT("M2 local observation PIE is missing required objects"));
                    return true;
                }
                return false;
            }

            if (!GameMode->IsSingleRoundMode() && !GameMode->InitializeM2ForcesForTest())
            {
                Test.AddError(TEXT("M2 local observation PIE failed to initialize forces"));
                return true;
            }

            Session = GameMode->GetMatchSession();
            MemberIds = GameMode->GetM2MemberIds();
            if (!Test.TestNotNull(TEXT("M2 local observation session"), Session) ||
                !Test.TestTrue(TEXT("M2 local observation has member IDs"), MemberIds.Num() >= 4))
            {
                return true;
            }

            TArray<FGuid> VanguardIds;
            TArray<FGuid> OppositionIds;
            for (const FGuid& MemberId : MemberIds)
            {
                FUnitSimulationSnapshot Unit;
                if (!UnitModel->ReadSimulationUnit(MemberId, Unit))
                {
                    Test.AddError(FString::Printf(TEXT("Cannot read M2 unit %s"), *MemberId.ToString()));
                    return true;
                }
                (Unit.Team == EUnitTeam::Vanguard ? VanguardIds : OppositionIds).Add(MemberId);
            }
            if (VanguardIds.Num() < 2 || OppositionIds.Num() < 2)
            {
                Test.AddError(TEXT("M2 local observation requires two members per team"));
                return true;
            }

            ObserverId = VanguardIds[0];
            AllyId = VanguardIds[1];
            ThreatId = OppositionIds[0];
            OtherOppositionId = OppositionIds[1];

            const FVector ObserverLocation(-2500.f, -1200.f, 100.f);
            const FVector AllyLocation(-2450.f, -900.f, 100.f);
            const FVector ThreatLocation(-1200.f, -1200.f, 100.f);
            for (const FGuid& MemberId : MemberIds)
            {
                FUnitSimulationSnapshot Unit;
                UnitModel->ReadSimulationUnit(MemberId, Unit);
                FVector Location(2600.f, Unit.Team == EUnitTeam::Vanguard ? 1500.f : 2000.f, 100.f);
                if (MemberId == ObserverId) Location = ObserverLocation;
                else if (MemberId == AllyId) Location = AllyLocation;
                else if (MemberId == ThreatId) Location = ThreatLocation;
                else if (MemberId == OtherOppositionId) Location = FVector(2600.f, -1200.f, 100.f);
                if (!UnitModel->SetUnitLocation(MemberId, Location))
                {
                    Test.AddError(FString::Printf(TEXT("Cannot position unit %s"), *MemberId.ToString()));
                    return true;
                }
            }

            CoverAId = FGuid::NewGuid();
            CoverBId = FGuid::NewGuid();
            CoverCId = FGuid::NewGuid();
            CoverA = SpawnPerceptionCover(World, FVector(-1850.f, -1000.f, 120.f), CoverAId,
                FRotator::ZeroRotator);
            CoverB = SpawnPerceptionCover(World, FVector(-1650.f, -850.f, 120.f), CoverBId,
                FRotator(0.f, 45.f, 0.f));
            CoverC = SpawnPerceptionCover(World, FVector(-1450.f, -600.f, 120.f), CoverCId,
                FRotator(0.f, 90.f, 0.f));
            if (!Test.TestNotNull(TEXT("Spawn C1 cover A"), CoverA) ||
                !Test.TestNotNull(TEXT("Spawn C1 cover B"), CoverB) ||
                !Test.TestNotNull(TEXT("Spawn C1 cover C"), CoverC))
            {
                return true;
            }

            SceneService->RefreshScene();
            NavigationSystem->Build();
            BuildStart = FPlatformTime::Seconds();
            Stage = 1;
            return false;
        }

        if (Stage == 1)
        {
            if (UNavigationSystemV1::IsNavigationBeingBuilt(World) ||
                FPlatformTime::Seconds() - BuildStart < 1.0)
            {
                return false;
            }

            TArray<FVector> NoOccupants;
            TArray<FM2CoverApproachCandidateSnapshot> Candidates;
            TArray<FM2CoverCandidateDiagnosticSnapshot> Diagnostics;
            Test.TestTrue(TEXT("Potential cover query executes"),
                SceneService->QueryPotentialCoverCandidates(
                    FVector(-2500.f, -1200.f, 100.f), FVector(-1200.f, -1200.f, 100.f),
                    NoOccupants, 3000.f, Candidates, Diagnostics));
            Test.TestTrue(TEXT("Cover A is a potential approach candidate"), HasCandidateForCover(Candidates, CoverAId));
            Test.TestTrue(TEXT("Cover B is a potential approach candidate"), HasCandidateForCover(Candidates, CoverBId));
            Test.TestTrue(TEXT("Cover C is a potential approach candidate"), HasCandidateForCover(Candidates, CoverCId));

            bool bSorted = true;
            for (int32 Index = 1; Index < Candidates.Num(); ++Index)
            {
                if (Candidates[Index - 1].DistanceFromObserver > Candidates[Index].DistanceFromObserver + 0.01f)
                {
                    bSorted = false;
                }
            }
            for (const TPair<FGuid, FString>& Rotated : {
                TPair<FGuid, FString>(CoverBId, TEXT("45-degree")),
                TPair<FGuid, FString>(CoverCId, TEXT("90-degree"))})
            {
                const FM2CoverApproachCandidateSnapshot* Candidate = FindCandidateForCover(Candidates, Rotated.Key);
                Test.TestNotNull(TEXT("Rotated cover has an approach candidate"), Candidate);
                if (Candidate)
                {
                    AM2SceneCover* RotatedCover = Rotated.Key == CoverBId ? CoverB : CoverC;
                    UStaticMeshComponent* RotatedMesh = RotatedCover ? RotatedCover->GetCoverMesh() : nullptr;
                    FVector RotatedMin;
                    FVector RotatedMax;
                    if (RotatedMesh)
                    {
                        RotatedMesh->GetLocalBounds(RotatedMin, RotatedMax);
                        const FTransform MeshTransform = RotatedMesh->GetComponentTransform();
                        const FVector LocalCenter = (RotatedMin + RotatedMax) * 0.5f;
                        const FVector LocalExtent = (RotatedMax - RotatedMin) * 0.5f;
                        const FVector ScaledExtent = LocalExtent * MeshTransform.GetScale3D().GetAbs();
                        const FVector WorldCenter = MeshTransform.TransformPosition(LocalCenter);
                        const FVector AwayDirection =
                            (WorldCenter - FVector(-1200.f, -1200.f, 100.f)).GetSafeNormal2D();
                        const FVector LocalAway = MeshTransform.GetRotation().Inverse().RotateVector(AwayDirection);
                        const float ScaledSupport = FMath::Abs(LocalAway.X) * ScaledExtent.X +
                            FMath::Abs(LocalAway.Y) * ScaledExtent.Y +
                            FMath::Abs(LocalAway.Z) * ScaledExtent.Z;
                        const float ApproachOffset = FVector::Dist2D(Candidate->ApproachLocation, WorldCenter);
                        Test.TestTrue(TEXT("Rotated/scaled mesh center matches candidate center"),
                            FVector::Dist(Candidate->CoverLocation, WorldCenter) <= 1.f);
                        Test.TestTrue(TEXT("Approach point lies outside actual scaled/rotated mesh support"),
                            ApproachOffset >= ScaledSupport + 50.f);
                    }
                    else
                    {
                        Test.AddError(TEXT("Rotated cover mesh is unavailable"));
                    }
                    const FVector ThreatDirection =
                        (FVector(-1200.f, -1200.f, 100.f) - Candidate->CoverLocation).GetSafeNormal2D();
                    const FVector ApproachDirection =
                        (Candidate->ApproachLocation - Candidate->CoverLocation).GetSafeNormal2D();
                    Test.TestTrue(FString::Printf(TEXT("%s approach is on the threat-opposite side"),
                        *Rotated.Value), FVector::DotProduct(ThreatDirection, ApproachDirection) < -0.25f);
                    FM2SceneLineOfSightResult RotatedLos;
                    Test.TestTrue(TEXT("Rotated cover LOS query executes"),
                        SceneService->QueryLineOfSight(Candidate->ApproachLocation + FVector(0.f, 0.f, 60.f),
                            FVector(-1200.f, -1200.f, 160.f), RotatedLos));
                    Test.TestTrue(TEXT("Rotated cover blocks threat LOS"), RotatedLos.bBlocked &&
                        RotatedLos.BlockingSceneId == Candidate->CoverId);
                }
                const FM2CoverCandidateDiagnosticSnapshot* RotatedDiagnostic =
                    FindCoverDiagnostic(Diagnostics, Rotated.Key);
                Test.TestNotNull(TEXT("Rotated cover retains a diagnostic"), RotatedDiagnostic);
                if (RotatedDiagnostic)
                {
                    Test.TestEqual(TEXT("Rotated cover diagnostic is candidate"), RotatedDiagnostic->Status,
                        EM2CoverCandidateStatus::Candidate);
                    Test.TestTrue(TEXT("Rotated candidate reason records blocking and path"),
                        RotatedDiagnostic->Reason.Contains(TEXT("cover-blocks-threat")) &&
                        RotatedDiagnostic->Reason.Contains(TEXT("path=")));
                }
            }
            Test.TestTrue(TEXT("Cover candidates use stable distance ordering"), bSorted);
            int32 FiringPeekCount = 0;
            for (const FM2CoverApproachCandidateSnapshot& Candidate : Candidates)
            {
                if (!Candidate.bHasFiringLocation) continue;
                ++FiringPeekCount;
                FM2SceneLineOfSightResult PeekLos;
                Test.TestTrue(TEXT("Firing peek has a clear line to the observed threat"),
                    SceneService->QueryLineOfSight(Candidate.FiringLocation + FVector(0.f, 0.f, 60.f),
                        FVector(-1200.f, -1200.f, 160.f), PeekLos) && !PeekLos.bBlocked);
                Test.TestTrue(TEXT("Firing peek is distinct from the protected approach"),
                    FVector::Dist2D(Candidate.FiringLocation, Candidate.ApproachLocation) > 100.f);
            }
            Test.TestTrue(TEXT("At least one cover offers a navigable firing peek"), FiringPeekCount > 0);

            Test.TestTrue(TEXT("Disable cover A"), SceneService->SetCoverAvailable(CoverAId, false));
            SceneService->RefreshScene();
            SceneService->QueryPotentialCoverCandidates(
                FVector(-2500.f, -1200.f, 100.f), FVector(-1200.f, -1200.f, 100.f),
                NoOccupants, 3000.f, Candidates, Diagnostics);
            Test.TestFalse(TEXT("Disabled cover is removed"), HasCandidateForCover(Candidates, CoverAId));
            const FM2CoverCandidateDiagnosticSnapshot* InactiveDiagnostic = FindCoverDiagnostic(Diagnostics, CoverAId);
            Test.TestNotNull(TEXT("Disabled cover keeps a diagnostic"), InactiveDiagnostic);
            if (InactiveDiagnostic)
            {
                Test.TestEqual(TEXT("Disabled cover diagnostic is inactive"),
                    InactiveDiagnostic->Status, EM2CoverCandidateStatus::Inactive);
                Test.TestTrue(TEXT("Disabled cover reason is explicit"), InactiveDiagnostic->Reason.Contains(TEXT("inactive")));
            }

            Test.TestTrue(TEXT("Restore cover A"), SceneService->SetCoverAvailable(CoverAId, true));
            SceneService->RefreshScene();
            SceneService->QueryPotentialCoverCandidates(
                FVector(-2500.f, -1200.f, 100.f), FVector(-1200.f, -1200.f, 100.f),
                NoOccupants, 3000.f, Candidates, Diagnostics);
            const FM2CoverApproachCandidateSnapshot* CandidateA =
                FindCandidateForCover(Candidates, CoverAId);
            if (Test.TestNotNull(TEXT("Cover A is available before occupancy test"), CandidateA))
            {
                CoverAApproach = CandidateA->ApproachLocation;
                OccupiedLocations.Add(CandidateA->ApproachLocation);
                SceneService->QueryPotentialCoverCandidates(
                    FVector(-2500.f, -1200.f, 100.f), FVector(-1200.f, -1200.f, 100.f),
                    OccupiedLocations, 3000.f, Candidates, Diagnostics);
                OccupiedLocations.Reset();
                Test.TestFalse(TEXT("Occupied cover is removed"), HasCandidateForCover(Candidates, CoverAId));
                const FM2CoverCandidateDiagnosticSnapshot* OccupiedDiagnostic =
                    FindCoverDiagnostic(Diagnostics, CoverAId);
                Test.TestNotNull(TEXT("Occupied cover keeps a diagnostic"), OccupiedDiagnostic);
                if (OccupiedDiagnostic)
                {
                    Test.TestEqual(TEXT("Occupied cover diagnostic is occupied"),
                        OccupiedDiagnostic->Status, EM2CoverCandidateStatus::Occupied);
                }
                Test.TestTrue(TEXT("Another cover remains as replacement"),
                    HasCandidateForCover(Candidates, CoverBId) ||
                    HasCandidateForCover(Candidates, CoverCId));
            }

            Perception->SetDebugDrawingEnabled(false);
            PlayerController->ToggleM2ObservationDebug();
            Test.TestTrue(TEXT("PlayerController Exec toggles observation debug on"), Perception->IsDebugDrawingEnabled());
            PlayerController->ToggleM2ObservationDebug();
            Test.TestFalse(TEXT("PlayerController Exec toggles observation debug off"), Perception->IsDebugDrawingEnabled());

            Simulation->ClearNavigationController();
            Simulation->SetTestAutomaticTickEnabled(false);
            // This C1 fixture runs during Deployment without a production session transition.
            // D2 damage would legitimately update M1 conditions and freeze the simulation through
            // FieldGameMode's phase guard, so keep this map test isolated to perception.
            Simulation->ClearUnitStateResolverSubsystem();
            Test.TestTrue(TEXT("M2 enters Spectating"), Session->Ready());
            Session->StopClock();
            VisibleIntelBefore = MakeVisibleIntelTranscript(Session->GetSnapshot());
            Simulation->AdvanceRenderTime(LocalObservationFixedStep);
            Stage = 2;
            return false;
        }

        if (Stage == 2)
        {
            const FM2LocalUnitObservation* Observer = Perception->GetObservation(ObserverId);
            const FM2LocalUnitObservation* Threat = Perception->GetObservation(ThreatId);
            if (!Test.TestNotNull(TEXT("Observer has a local observation"), Observer) ||
                !Test.TestNotNull(TEXT("Threat has a local observation"), Threat))
            {
                return true;
            }

            Test.TestEqual(TEXT("Observation map key matches ObserverId"), Observer->ObserverId, ObserverId);
            Test.TestEqual(TEXT("Observation map lookup remains stable"),
                Perception->GetObservations().Find(ObserverId), Observer);
            Test.TestEqual(TEXT("Threat observation map key matches ThreatId"), Threat->ObserverId, ThreatId);
            Test.TestTrue(TEXT("Observer and threat own distinct observations"), Observer != Threat);
            Test.TestTrue(TEXT("Observer allies are all from its own team"), Observer->Allies.ContainsByPredicate(
                [this](const FM2LocalObservedMember& Ally)
                {
                    return Ally.Team != EUnitTeam::Vanguard;
                }) == false);
            Test.TestTrue(TEXT("Observer enemies are all opposing team"), Observer->EnemyObservations.ContainsByPredicate(
                [this](const FM2LocalEnemyObservation& Enemy)
                {
                    return Enemy.Member.Team != EUnitTeam::Opposition;
                }) == false);
            Test.TestFalse(TEXT("Out-of-radius opposition member is absent"), Observer->EnemyObservations.ContainsByPredicate(
                [this](const FM2LocalEnemyObservation& Enemy)
                {
                    return Enemy.Member.MemberId == OtherOppositionId;
                }));
            Test.TestFalse(TEXT("Threat observation does not inherit observer allies"),
                Threat->Allies.ContainsByPredicate([this](const FM2LocalObservedMember& Ally)
                {
                    return Ally.MemberId == AllyId;
                }));
            Test.TestTrue(TEXT("Observer observation is scene-backed"), Observer->bSceneBacked);
            Test.TestTrue(TEXT("Observer sees the controlled enemy"), HasVisibleEnemy(*Observer, ThreatId));
            Test.TestTrue(TEXT("Observer enemy was checked with LOS"), Observer->EnemyObservations.ContainsByPredicate(
                [this](const FM2LocalEnemyObservation& Enemy)
                {
                    return Enemy.Member.MemberId == ThreatId && Enemy.bVisible;
                }));
            Test.TestTrue(TEXT("Allies remain local to the observer team"), Observer->Allies.ContainsByPredicate(
                [this](const FM2LocalObservedMember& Ally)
                {
                    return Ally.MemberId == AllyId && Ally.Team == EUnitTeam::Vanguard;
                }));
            Test.TestFalse(TEXT("Enemy observations never enter ally data"), Observer->Allies.ContainsByPredicate(
                [this](const FM2LocalObservedMember& Ally)
                {
                    return Ally.MemberId == ThreatId;
                }));

            for (EM2LocalCandidateKind Kind : {EM2LocalCandidateKind::Hold, EM2LocalCandidateKind::Advance,
                EM2LocalCandidateKind::ApproachVisibleThreat, EM2LocalCandidateKind::SeekCover,
                EM2LocalCandidateKind::Disengage})
            {
                const FM2LocalCandidate* Candidate = FindLocalCandidate(*Observer, Kind);
                Test.TestNotNull(TEXT("Every local candidate category is represented"), Candidate);
                if (Candidate)
                {
                    Test.TestTrue(TEXT("Local candidate includes coverage diagnostic"),
                        !Candidate->CoverageDiagnostic.IsEmpty());
                }
            }

            for (const FM2LocalCandidate& Candidate : Observer->Candidates)
            {
                if (Candidate.Kind != EM2LocalCandidateKind::Hold && Candidate.bFeasible)
                {
                    Test.TestEqual(TEXT("Feasible local candidate targets the locally visible threat"),
                        Candidate.RelatedMemberId, ThreatId);
                    Test.TestTrue(TEXT("Feasible candidate reason names its related threat"),
                        Candidate.Reason.Contains(ThreatId.ToString(EGuidFormats::Short)));
                }
            }
            const FM2LocalCandidate* SeekCover = FindLocalCandidate(*Observer, EM2LocalCandidateKind::SeekCover);
            Test.TestTrue(TEXT("SeekCover candidate is feasible on the real map"),
                SeekCover && SeekCover->bFeasible && SeekCover->bNavigationProjected && SeekCover->bCompletePath);
            Test.TestTrue(TEXT("SeekCover candidate has a valid stable cover"),
                SeekCover && (SeekCover->CoverId == CoverAId || SeekCover->CoverId == CoverBId ||
                SeekCover->CoverId == CoverCId));
            Test.TestTrue(TEXT("Observer retains cover diagnostics"), Observer->CoverDiagnostics.Num() >= 3);

            const FFieldMatchSnapshot ProjectedIntelSnapshot = Session->GetSnapshot();
            VisibleIntelAfter = MakeVisibleIntelTranscript(ProjectedIntelSnapshot);
            Test.TestTrue(TEXT("D4 replaces the M2 fixture contact with observed contacts"),
                ProjectedIntelSnapshot.VisibleIntel.Num() > 0 && VisibleIntelAfter != VisibleIntelBefore);
            for (const FFieldIntelSnapshot& Contact : ProjectedIntelSnapshot.VisibleIntel)
            {
                const bool bKnownOppositionMember = ProjectedIntelSnapshot.Battalions.Num() > 1 &&
                    ProjectedIntelSnapshot.Battalions[1].Members.ContainsByPredicate(
                        [&Contact](const FFieldMemberSnapshot& Member) { return Member.Id == Contact.SubjectId; });
                Test.TestTrue(TEXT("D4 intel only names an Opposition member in the M2 roster"),
                    bKnownOppositionMember);
                Test.TestTrue(TEXT("D4 intel no longer uses the fixed sample contact location"),
                    !Contact.Location.Equals(FVector(900.f, 450.f, 30.f), 0.1f));
            }

            Test.TestTrue(TEXT("Move relay source to a clear firing lane"),
                UnitModel->SetUnitLocation(ObserverId, FVector(-2200.f, -1800.f, 100.f)));
            Test.TestTrue(TEXT("Place same-battalion recipient beyond local relay range and behind the blocker"),
                UnitModel->SetUnitLocation(AllyId, FVector(-3500.f, -1200.f, 100.f)));
            RelayBlocker = SpawnPerceptionBlocker(World, FVector(-1850.f, -1200.f, 200.f),
                FVector(0.35f, 3.f, 2.5f));
            if (!Test.TestNotNull(TEXT("Spawn contact relay occlusion blocker"), RelayBlocker))
            {
                return true;
            }
            SceneService->RefreshScene();
            Simulation->AdvanceRenderTime(LocalObservationFixedStep);
            Observer = Perception->GetObservation(ObserverId);
            const FM2LocalUnitObservation* RelayRecipient = Perception->GetObservation(AllyId);
            Test.TestTrue(TEXT("Contact reporter retains its direct sighting"),
                Observer && Observer->LocallyVisibleEnemies.ContainsByPredicate([this](const FM2LocalObservedMember& Enemy)
                    { return Enemy.MemberId == ThreatId; }));
            Test.TestFalse(TEXT("Recipient's own LOS remains blocked"),
                RelayRecipient && RelayRecipient->LocallyVisibleEnemies.ContainsByPredicate(
                    [this](const FM2LocalObservedMember& Enemy) { return Enemy.MemberId == ThreatId; }));
            Test.TestTrue(TEXT("Same-battalion recipient receives the current shared sighting"),
                RelayRecipient && HasVisibleEnemy(*RelayRecipient, ThreatId));
            const FM2LocalObservedMember* SharedContact = RelayRecipient
                ? RelayRecipient->VisibleEnemies.FindByPredicate([this](const FM2LocalObservedMember& Enemy)
                    { return Enemy.MemberId == ThreatId; }) : nullptr;
            Test.TestTrue(TEXT("Shared sighting retains current position and recipient-relative distance"),
                SharedContact && SharedContact->Location.Equals(FVector(-1200.f, -1200.f, 100.f), 1.f) &&
                FMath::IsNearlyEqual(SharedContact->Distance,
                    FVector::Dist2D(RelayRecipient->ObserverLocation, SharedContact->Location), 1.f));
            const FM2LocalCandidate* RelayCover = RelayRecipient
                ? FindLocalCandidate(*RelayRecipient, EM2LocalCandidateKind::SeekCover) : nullptr;
            Test.TestTrue(TEXT("Shared sighting lets the ally seek cover relative to the threat"),
                RelayCover && RelayCover->bFeasible &&
                RelayCover->Reason.Contains(TEXT("blocks-visible-threat")));

            RelayBlocker->Destroy();
            RelayBlocker = nullptr;
            SceneService->RefreshScene();
            Test.TestTrue(TEXT("Restore relay fixture positions"), RestoreFixturePositions());
            Simulation->AdvanceRenderTime(LocalObservationFixedStep);

            WireId = FGuid::NewGuid();
            WireActor = SceneService->PlaceWire(FVector(-1800.f, -1150.f, 200.f),
                FVector(20.f, 300.f, 100.f), FRotator::ZeroRotator, WireId);
            Test.TestNotNull(TEXT("Spawn active wire across observer-threat LOS"), WireActor);
            SceneService->RefreshScene();

            FCollisionQueryParams DirectUiTraceParams(SCENE_QUERY_STAT(C1WireDirectUITrace), false);
            FHitResult DirectUiHit;
            const bool bDirectUiHit = World->LineTraceSingleByChannel(DirectUiHit,
                FVector(-2500.f, -1200.f, 160.f), FVector(-1200.f, -1200.f, 160.f),
                ECC_Visibility, DirectUiTraceParams);
            Test.TestTrue(TEXT("Direct UI ECC_Visibility trace still hits the wire"), bDirectUiHit);
            Test.TestEqual(TEXT("Direct UI trace selects the wire actor"), DirectUiHit.GetActor(),
                static_cast<AActor*>(WireActor));

            FM2SceneLineOfSightResult WireLos;
            Test.TestTrue(TEXT("Simulation wire LOS query executes"),
                SceneService->QueryLineOfSight(FVector(-2500.f, -1200.f, 160.f),
                    FVector(-1200.f, -1200.f, 160.f), WireLos));
            Test.TestFalse(TEXT("Simulation LOS ignores the active wire"), WireLos.bBlocked);

            Simulation->AdvanceRenderTime(LocalObservationFixedStep);
            Observer = Perception->GetObservation(ObserverId);
            Test.TestTrue(TEXT("Enemy stays visible through a wire crossing LOS"),
                HasVisibleEnemy(*Observer, ThreatId));
            Test.TestTrue(TEXT("Valid SeekCover is not rejected by the wire"),
                HasSeekCoverForCover(*Observer, CoverAId) ||
                HasSeekCoverForCover(*Observer, CoverBId) ||
                HasSeekCoverForCover(*Observer, CoverCId));
            Test.TestTrue(TEXT("Cover A is initially represented in observer candidates"),
                HasSeekCoverForCover(*Observer, CoverAId));
            Test.TestTrue(TEXT("Cover B is initially represented in observer candidates"),
                HasSeekCoverForCover(*Observer, CoverBId));

            Test.TestTrue(TEXT("Disable Cover A for observer re-evaluation"),
                SceneService->SetCoverAvailable(CoverAId, false));
            SceneService->RefreshScene();
            Simulation->AdvanceRenderTime(LocalObservationFixedStep);
            Observer = Perception->GetObservation(ObserverId);
            Test.TestFalse(TEXT("Fixed-step observer drops disabled Cover A"),
                HasSeekCoverForCover(*Observer, CoverAId));
            Test.TestTrue(TEXT("Fixed-step observer reselects Cover B"),
                HasSeekCoverForCover(*Observer, CoverBId));
            Test.TestTrue(TEXT("Disable and restore Cover A"),
                SceneService->SetCoverAvailable(CoverAId, true));
            SceneService->RefreshScene();

            Test.TestTrue(TEXT("Move ally to Cover A approach"),
                UnitModel->SetUnitLocation(AllyId, CoverAApproach));
            Simulation->AdvanceRenderTime(LocalObservationFixedStep);
            Observer = Perception->GetObservation(ObserverId);
            Test.TestFalse(TEXT("Fixed-step observer drops occupied Cover A"),
                HasSeekCoverForCover(*Observer, CoverAId));
            Test.TestTrue(TEXT("Fixed-step observer retains Cover B when A is occupied"),
                HasSeekCoverForCover(*Observer, CoverBId));
            const FM2LocalCoverDiagnostic* OccupiedLocal = FindLocalCoverDiagnostic(*Observer, CoverAId);
            Test.TestNotNull(TEXT("Observer exposes occupied Cover A diagnostic"), OccupiedLocal);
            if (OccupiedLocal)
            {
                Test.TestEqual(TEXT("Observer Cover A diagnostic is occupied"),
                    OccupiedLocal->Status, EM2CoverCandidateStatus::Occupied);
            }
            Test.TestTrue(TEXT("Mark Cover A occupant dead"), UnitModel->SetHealth(AllyId, 0.f));
            Simulation->AdvanceRenderTime(LocalObservationFixedStep);
            Observer = Perception->GetObservation(ObserverId);
            Test.TestTrue(TEXT("Dead unit does not occupy Cover A"),
                HasSeekCoverForCover(*Observer, CoverAId));
            const FM2LocalCoverDiagnostic* DeadOccupantDiagnostic =
                FindLocalCoverDiagnostic(*Observer, CoverAId);
            Test.TestNotNull(TEXT("Cover A exposes candidate diagnostic after dead occupant"),
                DeadOccupantDiagnostic);
            if (DeadOccupantDiagnostic)
            {
                Test.TestEqual(TEXT("Cover A returns to candidate after dead occupant"),
                    DeadOccupantDiagnostic->Status, EM2CoverCandidateStatus::Candidate);
            }
            Test.TestTrue(TEXT("Restore ally health"), UnitModel->SetHealth(AllyId, 100.f));
            Test.TestTrue(TEXT("Restore ally position"), UnitModel->SetUnitLocation(AllyId,
                FVector(-2450.f, -900.f, 100.f)));

            TArray<FGuid> CoversToRestore;
            for (const TObjectPtr<AM2SceneCover>& Cover : SceneService->GetCovers())
            {
                if (IsValid(Cover) && Cover->IsCoverAvailable())
                {
                    CoversToRestore.Add(Cover->GetStableId());
                    SceneService->SetCoverAvailable(Cover->GetStableId(), false);
                }
            }
            SceneService->RefreshScene();
            Simulation->AdvanceRenderTime(LocalObservationFixedStep);
            Observer = Perception->GetObservation(ObserverId);
            const FM2LocalCandidate* NoCover = FindLocalCandidate(*Observer, EM2LocalCandidateKind::SeekCover);
            Test.TestTrue(TEXT("SeekCover explains the no-valid-cover state"),
                NoCover && !NoCover->bFeasible && NoCover->Reason.Contains(TEXT("no-valid-cover")));
            for (const FGuid& CoverId : CoversToRestore)
            {
                Test.TestTrue(TEXT("Restore C1 cover after no-candidate case"),
                    SceneService->SetCoverAvailable(CoverId, true));
            }
            SceneService->RefreshScene();
            Simulation->AdvanceRenderTime(LocalObservationFixedStep);
            Blocker = SpawnPerceptionBlocker(World, FVector(-1850.f, -1200.f, 200.f),
                FVector(0.35f, 3.f, 2.5f));
            if (!Test.TestNotNull(TEXT("Spawn WorldStatic occlusion blocker"), Blocker))
            {
                return true;
            }
            BlockerId = Blocker->GetStableId();
            BlockerActorName = Blocker->GetName();
            SceneService->RefreshScene();
            Simulation->AdvanceRenderTime(LocalObservationFixedStep);
            Stage = 3;
            return false;
        }

        if (Stage == 3)
        {
            const FM2LocalUnitObservation* Observer = Perception->GetObservation(ObserverId);
            if (!Test.TestNotNull(TEXT("Observer observation exists after occlusion"), Observer))
            {
                return true;
            }
            Test.TestFalse(TEXT("Inserted WorldStatic blocker removes the observer's direct sight"),
                Observer->LocallyVisibleEnemies.ContainsByPredicate([this](const FM2LocalObservedMember& Enemy)
                    { return Enemy.MemberId == ThreatId; }));
            const FM2LocalEnemyObservation* Occluded = Observer->EnemyObservations.FindByPredicate(
                [this](const FM2LocalEnemyObservation& Enemy)
                {
                    return Enemy.Member.MemberId == ThreatId;
                });
            Test.TestNotNull(TEXT("Occluded enemy remains explicitly diagnosed"), Occluded);
            if (Occluded)
            {
                Test.TestFalse(TEXT("Occluded enemy is not marked visible"), Occluded->bVisible);
                Test.TestTrue(TEXT("Occluded enemy has a blocker reason"), !Occluded->Reason.IsEmpty());
                Test.TestEqual(TEXT("Occluded enemy records the inserted blocker stable ID"),
                    Occluded->BlockingSceneId, BlockerId);
                Test.TestEqual(TEXT("Occluded enemy records the inserted blocker actor name"),
                    Occluded->BlockingActorName, BlockerActorName);
            }

            const FVector LastVisibleThreatLocation(-1200.f, -1200.f, 100.f);
            Test.TestTrue(TEXT("Isolate the local last-known test from battalion live reports"),
                MoveNonFixtureMembersOutOfContact());
            Test.TestTrue(TEXT("Move the occluded threat behind the same blocker"),
                UnitModel->SetUnitLocation(ThreatId, FVector(-900.f, -1200.f, 100.f)));
            Simulation->AdvanceRenderTime(LocalObservationFixedStep);
            Observer = Perception->GetObservation(ObserverId);
            const FM2LocalEnemyObservation* LastKnown = Observer
                ? Observer->EnemyObservations.FindByPredicate([this](const FM2LocalEnemyObservation& Enemy)
                    { return Enemy.Member.MemberId == ThreatId; }) : nullptr;
            Test.TestTrue(TEXT("Occluded contact retains its last seen position instead of tracking through cover"),
                LastKnown && !LastKnown->bVisible &&
                LastKnown->Member.Location.Equals(LastVisibleThreatLocation, 1.f));
            Test.TestTrue(TEXT("Restore the occluded threat fixture location"),
                UnitModel->SetUnitLocation(ThreatId, LastVisibleThreatLocation));
            const FM2LocalCandidate* NoVisibleThreatSeekCover = Observer
                ? Observer->Candidates.FindByPredicate([](const FM2LocalCandidate& Candidate)
                    {
                        return Candidate.Kind == EM2LocalCandidateKind::SeekCover &&
                            Candidate.Reason.Contains(TEXT("no-visible-threat"));
                    })
                : nullptr;
            Test.TestTrue(TEXT("No-visible-threat SeekCover is explicitly infeasible"),
                NoVisibleThreatSeekCover && !NoVisibleThreatSeekCover->bFeasible);
            const FM2LocalCandidate* LastKnownThreatSeekCover = Observer
                ? Observer->Candidates.FindByPredicate([](const FM2LocalCandidate& Candidate)
                    {
                        return Candidate.Kind == EM2LocalCandidateKind::SeekCover &&
                            Candidate.Reason.Contains(TEXT("blocks-expected-threat"));
                    })
                : nullptr;
            Test.TestTrue(TEXT("Remembered occluded threat can still guide cover selection"),
                LastKnownThreatSeekCover && LastKnownThreatSeekCover->bFeasible);

            Blocker->Destroy();
            Blocker = nullptr;
            SceneService->RefreshScene();

            // When the selected cover fully occludes contact, C1 must still expose
            // a validated one-step firing peek from that protected approach.
            UM2TacticalDecisionSubsystem* Tactical =
                World->GetSubsystem<UM2TacticalDecisionSubsystem>();
            FUnitSimulationSnapshot ObserverSample;
            if (!Test.TestNotNull(TEXT("Occluded-peek tactical subsystem"), Tactical) ||
                !Test.TestTrue(TEXT("Read occluded-peek observer"),
                    UnitModel->ReadSimulationUnit(ObserverId, ObserverSample)))
            {
                return true;
            }
            Test.TestTrue(TEXT("Isolate the protected-peek test from other battalion contacts"),
                MoveNonFixtureMembersOutOfContact());
            FM2BattalionOrder OccludedOrder;
            OccludedOrder.BattalionId = ObserverSample.BattalionId;
            OccludedOrder.TargetLocation = FVector(-1200.f, -1200.f, 100.f);
            OccludedOrder.Type = EM2BattalionOrderType::Attack;
            OccludedOrder.Tactic = EM2TacticalPreference::Conservative;
            OccludedOrder.bUseFormationLanes = true;
            Tactical->SetBattalionOrders({OccludedOrder});

            TArray<FVector> OccludedOccupants;
            TArray<FM2CoverApproachCandidateSnapshot> OccludedCoverCandidates;
            TArray<FM2CoverCandidateDiagnosticSnapshot> OccludedDiagnostics;
            SceneService->QueryPotentialCoverCandidates(ObserverSample.Location,
                OccludedOrder.TargetLocation, OccludedOccupants, 3000.f,
                OccludedCoverCandidates, OccludedDiagnostics);
            const FM2CoverApproachCandidateSnapshot* FiringCover = OccludedCoverCandidates.FindByPredicate(
                [&ObserverSample, &OccludedOrder](const FM2CoverApproachCandidateSnapshot& Candidate)
                {
                    return Candidate.bHasFiringLocation &&
                        FVector::Dist2D(Candidate.FiringLocation, OccludedOrder.TargetLocation) <=
                            ObserverSample.Equipment.Range;
                });
            if (!Test.TestNotNull(TEXT("Occluded expected threat has a reachable firing cover"), FiringCover))
            {
                return true;
            }
            const FGuid FiringCoverId = FiringCover->CoverId;
            const FVector ProtectedApproach = FiringCover->ApproachLocation;
            Test.TestTrue(TEXT("Place observer at the selected protected approach"),
                UnitModel->SetUnitLocation(ObserverId, ProtectedApproach));
            Simulation->AdvanceRenderTime(LocalObservationFixedStep);
            Observer = Perception->GetObservation(ObserverId);
            if (!Test.TestNotNull(TEXT("Observer has a protected occluded-threat observation"), Observer))
            {
                return true;
            }
            Test.TestTrue(TEXT("Threat is known but occluded from protected approach"),
                Observer->bHasExpectedThreatDirection && Observer->bHasLocalOccludedThreat &&
                !Observer->LocallyVisibleEnemies.ContainsByPredicate([this](const FM2LocalObservedMember& Enemy)
                    { return Enemy.MemberId == ThreatId; }));
            const FM2LocalCandidate* ExpectedThreatPeek =
                FindLocalCandidate(*Observer, EM2LocalCandidateKind::PeekFromCover);
            FString CandidateSummary;
            for (const FM2LocalCandidate& Candidate : Observer->Candidates)
            {
                CandidateSummary += FString::Printf(TEXT("kind=%d cover=%s feasible=%d goal=(%.0f,%.0f);"),
                    static_cast<int32>(Candidate.Kind), *Candidate.CoverId.ToString(EGuidFormats::Short),
                    Candidate.bFeasible ? 1 : 0, Candidate.Location.X, Candidate.Location.Y);
            }
            const FM2LocalCoverDiagnostic* SelectedCoverDiagnostic =
                FindLocalCoverDiagnostic(*Observer, FiringCoverId);
            const FString SelectedCoverReason = SelectedCoverDiagnostic
                ? SelectedCoverDiagnostic->Reason : TEXT("missing-diagnostic");
            Test.TestTrue(FString::Printf(
                TEXT("Occluded contact creates a feasible firing peek: expected=%d occluded=%d at=(%.0f,%.0f) selectedApproach=(%.0f,%.0f) target=(%.0f,%.0f) cover=%s diagnostic=%s positions=%d/%d/%d candidates=%s"),
                Observer->bHasExpectedThreatDirection ? 1 : 0, Observer->bHasLocalOccludedThreat ? 1 : 0,
                Observer->ObserverLocation.X, Observer->ObserverLocation.Y, ProtectedApproach.X,
                ProtectedApproach.Y, Observer->ExpectedThreatLocation.X, Observer->ExpectedThreatLocation.Y,
                *FiringCoverId.ToString(EGuidFormats::Short), *SelectedCoverReason, Observer->PotentialCoverCount,
                Observer->FiringPositionCount, Observer->FiringPositionInRangeCount, *CandidateSummary),
                ExpectedThreatPeek && ExpectedThreatPeek->bFeasible &&
                ExpectedThreatPeek->CoverId == FiringCoverId);
            Test.TestTrue(FString::Printf(
                TEXT("Occluded firing-position telemetry is populated: positions=%d inRange=%d atApproach=%d"),
                Observer->FiringPositionCount, Observer->FiringPositionInRangeCount,
                Observer->AtProtectedApproachCount),
                Observer->FiringPositionCount > 0 && Observer->FiringPositionInRangeCount > 0 &&
                Observer->AtProtectedApproachCount > 0);

            NavigationSystem->Build();
            BuildStart = FPlatformTime::Seconds();
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
            Stage = 4;
            return false;
        }

        if (Stage == 4)
        {
            if (UNavigationSystemV1::IsNavigationBeingBuilt(World) ||
                FPlatformTime::Seconds() - BuildStart < 1.0)
            {
                return false;
            }

            if (!bReplayPolicyConfigured)
            {
                Simulation->SetLocalObservationSubsystem(Perception);
                ReplaySeed = Simulation->GetSummary().Seed;
                Simulation->SetParticipantDecisionPolicy(
                    FM2ParticipantDecisionPolicy([this](const FM2ParticipantDecisionInput& Input,
                        FM2UnitDecisionIntent& OutIntent)
                    {
                        ObservationTranscriptCurrent += MakeObservationTranscript(Input);
                        const FM2LocalUnitObservation* Observation = Input.Observation;
                        const int32 VisibleCount = Observation ? Observation->VisibleEnemies.Num() : 0;
                        int32 FeasibleCount = 0;
                        if (Observation)
                        {
                            for (const FM2LocalCandidate& Candidate : Observation->Candidates)
                            {
                                FeasibleCount += Candidate.bFeasible ? 1 : 0;
                            }
                        }

                        const FM2LocalCandidate* SelectedCandidate = nullptr;
                        if (Observation)
                        {
                            if (Input.Current.MemberId == ObserverId)
                            {
                                SelectedCandidate = Observation->Candidates.FindByPredicate(
                                    [](const FM2LocalCandidate& Candidate)
                                    {
                                        return Candidate.bFeasible &&
                                            Candidate.Kind == EM2LocalCandidateKind::SeekCover;
                                    });
                            }
                            if (!SelectedCandidate)
                            {
                                SelectedCandidate = Observation->Candidates.FindByPredicate(
                                    [](const FM2LocalCandidate& Candidate)
                                    {
                                        return Candidate.bFeasible && Candidate.Kind == EM2LocalCandidateKind::Hold;
                                    });
                            }
                        }

                        if (SelectedCandidate)
                        {
                            OutIntent.Kind = SelectedCandidate->Kind == EM2LocalCandidateKind::Hold
                                ? EM2DecisionKind::Hold : EM2DecisionKind::Advance;
                            OutIntent.TargetLocation = SelectedCandidate->Location;
                            OutIntent.Reason = FString::Printf(
                                TEXT("c1_policy|observer=%s|visible=%d|feasible=%d|kind=%d|related=%s|cover=%s"),
                                *Input.Current.MemberId.ToString(EGuidFormats::Short), VisibleCount, FeasibleCount,
                                static_cast<int32>(SelectedCandidate->Kind),
                                *SelectedCandidate->RelatedMemberId.ToString(EGuidFormats::Short),
                                *SelectedCandidate->CoverId.ToString(EGuidFormats::Short));
                        }
                        else
                        {
                            OutIntent.Kind = EM2DecisionKind::Hold;
                            OutIntent.TargetLocation = Input.Current.Location;
                            OutIntent.Reason = FString::Printf(
                                TEXT("c1_policy|observer=%s|visible=%d|feasible=%d|kind=no-candidate"),
                                *Input.Current.MemberId.ToString(EGuidFormats::Short), VisibleCount, FeasibleCount);
                        }
                    }));                bReplayPolicyConfigured = true;
            }

            AM2UnitPresentation* Presentation = GameMode->GetM2UnitPresentation();
            if (!Test.TestNotNull(TEXT("C1 replay has a D4 observer projection"), Presentation))
            {
                return true;
            }

            if (!bDebugOffReplayDone)
            {
                Test.TestTrue(TEXT("Restore fixture positions before debug-off replay"),
                    RestoreFixturePositions());
                Perception->SetDebugDrawingEnabled(false);
                ObservationTranscriptCurrent.Empty();
                if (!Test.TestTrue(TEXT("Debug-off replay starts"), Simulation->StartSimulation(MemberIds, ReplaySeed)))
                {
                    return true;
                }
                Simulation->AdvanceRenderTime(LocalObservationFixedStep * 4.f);
                Presentation->AdvancePresentation(0.f);
                DebugOffKeyChecksum = Simulation->GetKeyEventChecksum();
                DebugOffTerminalChecksum = Simulation->GetTerminalStateChecksum();
                DebugOffTranscript = Simulation->GetKeyEventTranscript();
                DebugOffObservationTranscript = ObservationTranscriptCurrent;
                DebugOffState = MakeUnitStateTranscript(MemberIds, UnitModel);
                VisibleIntelReplayOff = MakeVisibleIntelTranscript(Session->GetSnapshot());
                Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
                bDebugOffReplayDone = true;

                Perception->ResetDebugDrawTickCount();
                Perception->SetDebugDrawingEnabled(true);
                return false;
            }

            if (!bDebugTickVerified)
            {
                Test.TestTrue(TEXT("Observation debug Tick executes while enabled"),
                    Perception->GetDebugDrawTickCount() > 0);
                bDebugTickVerified = true;
            }

            Test.TestTrue(TEXT("Restore fixture positions before debug-on replay"),
                RestoreFixturePositions());
            ObservationTranscriptCurrent.Empty();
            if (!Test.TestTrue(TEXT("Debug-on replay starts"), Simulation->StartSimulation(MemberIds, ReplaySeed)))
            {
                return true;
            }
            Simulation->AdvanceRenderTime(LocalObservationFixedStep * 4.f);
            Presentation->AdvancePresentation(0.f);
            DebugOnKeyChecksum = Simulation->GetKeyEventChecksum();
            DebugOnTerminalChecksum = Simulation->GetTerminalStateChecksum();
            DebugOnTranscript = Simulation->GetKeyEventTranscript();
            DebugOnObservationTranscript = ObservationTranscriptCurrent;
            DebugOnState = MakeUnitStateTranscript(MemberIds, UnitModel);
            Simulation->FreezeSimulation(EM2SimulationEndReason::ManualStop);
            Perception->SetDebugDrawingEnabled(false);

            Test.TestEqual(TEXT("Debug toggle preserves key-event checksum"), DebugOnKeyChecksum, DebugOffKeyChecksum);
            Test.TestEqual(TEXT("Debug toggle preserves terminal-state checksum"),
                DebugOnTerminalChecksum, DebugOffTerminalChecksum);
            Test.TestEqual(TEXT("Debug toggle preserves fixed-step transcript"), DebugOnTranscript, DebugOffTranscript);
            Test.TestEqual(TEXT("Debug policy receives identical local observations"),
                DebugOnObservationTranscript, DebugOffObservationTranscript);
            Test.TestEqual(TEXT("Debug toggle preserves Mass state transcript"), DebugOnState, DebugOffState);
            Test.TestFalse(TEXT("Observation was present in every policy callback"),
                DebugOffObservationTranscript.Contains(TEXT("observation=missing")));
            Test.TestTrue(TEXT("Observation transcript records SeekCover rationale"),
                DebugOffObservationTranscript.Contains(TEXT("seek-cover:blocks-visible-threat")));
            Test.TestTrue(TEXT("Observation transcript records cover rejection detail"),
                DebugOffObservationTranscript.Contains(TEXT("cover-blocks-threat")));
            Test.TestTrue(TEXT("Observation transcript records coverage diagnostics"),
                DebugOffObservationTranscript.Contains(TEXT("coverage=coverage:projected+complete-path")));
            Test.TestTrue(TEXT("Intent reason is derived from local observation"),
                DebugOffTranscript.Contains(TEXT("c1_policy|observer=")) &&
                DebugOffTranscript.Contains(TEXT("|visible=")) &&
                DebugOffTranscript.Contains(TEXT("|feasible=")));
            Test.TestTrue(TEXT("Observer selected a feasible SeekCover candidate in replay"),
                DebugOffTranscript.Contains(FString::Printf(TEXT("observer=%s|visible="),
                    *ObserverId.ToString(EGuidFormats::Short))) &&
                DebugOffTranscript.Contains(TEXT("|kind=3|related=")));
            Test.TestEqual(TEXT("C1 debug drawing does not change D4 observer-projected intel"),
                MakeVisibleIntelTranscript(Session->GetSnapshot()), VisibleIntelReplayOff);
            Test.AddInfo(FString::Printf(
                TEXT("C1 PIE evidence: observer=%s threat=%s covers=%s,%s,%s wire=%s debugTicks=%d checksums=%08X/%016llX"),
                *ObserverId.ToString(EGuidFormats::Short), *ThreatId.ToString(EGuidFormats::Short),
                *CoverAId.ToString(EGuidFormats::Short), *CoverBId.ToString(EGuidFormats::Short),
                *CoverCId.ToString(EGuidFormats::Short), *WireId.ToString(EGuidFormats::Short),
                Perception->GetDebugDrawTickCount(), DebugOnKeyChecksum, DebugOnTerminalChecksum));
            return true;
        }
        return false;
    }

bool RestoreFixturePositions()
    {
        for (const FGuid& MemberId : MemberIds)
        {
            FUnitSimulationSnapshot Unit;
            if (!UnitModel || !UnitModel->ReadSimulationUnit(MemberId, Unit))
            {
                return false;
            }
            FVector Location(2600.f, Unit.Team == EUnitTeam::Vanguard ? 1500.f : 2000.f, 100.f);
            if (MemberId == ObserverId) Location = FVector(-2500.f, -1200.f, 100.f);
            else if (MemberId == AllyId) Location = FVector(-2450.f, -900.f, 100.f);
            else if (MemberId == ThreatId) Location = FVector(-1200.f, -1200.f, 100.f);
            else if (MemberId == OtherOppositionId) Location = FVector(2600.f, -1200.f, 100.f);
            if (!UnitModel->SetUnitLocation(MemberId, Location) || !UnitModel->SetHealth(MemberId, 100.f))
            {
                return false;
            }
        }
        return true;
    }

    bool MoveNonFixtureMembersOutOfContact()
    {
        for (const FGuid& MemberId : MemberIds)
        {
            if (MemberId == ObserverId || MemberId == ThreatId)
            {
                continue;
            }
            FUnitSimulationSnapshot Unit;
            if (!UnitModel || !UnitModel->ReadSimulationUnit(MemberId, Unit))
            {
                return false;
            }
            const FVector SafeLocation = Unit.Team == EUnitTeam::Vanguard
                ? FVector(-5000.f, -5000.f, 100.f) : FVector(5000.f, 5000.f, 100.f);
            if (!UnitModel->SetUnitLocation(MemberId, SafeLocation))
            {
                return false;
            }
        }
        return true;
    }
    private:
    FAutomationTestBase& Test;
    AM2SceneCover* CoverC = nullptr;
    AM2SceneBlocker* RelayBlocker = nullptr;
    AM2SceneWire* WireActor = nullptr;
    FGuid BlockerId;
    FString BlockerActorName;
    FGuid WireId;
    FGuid CoverCId;
    FString DebugOffObservationTranscript;
    FString DebugOnObservationTranscript;
    FString ObservationTranscriptCurrent;
    uint32 ReplaySeed = 0;
    bool bReplayPolicyConfigured = false;
    bool bDebugOffReplayDone = false;
    bool bDebugTickVerified = false;
    double StartTime = 0.0;
    double BuildStart = 0.0;
    int32 Stage = 0;
    AFieldGameMode* GameMode = nullptr;
    AFieldPlayerController* PlayerController = nullptr;
    UFieldMatchSession* Session = nullptr;
    UUnitModel* UnitModel = nullptr;
    UM2FixedStepSimulation* Simulation = nullptr;
    UM2LocalPerceptionSubsystem* Perception = nullptr;
    AM2SceneService* SceneService = nullptr;
    AM2SceneBlocker* Blocker = nullptr;
    AM2SceneCover* CoverA = nullptr;
    AM2SceneCover* CoverB = nullptr;
    UNavigationSystemV1* NavigationSystem = nullptr;
    TArray<FGuid> MemberIds;
    TArray<FVector> OccupiedLocations;
    FGuid ObserverId;
    FGuid AllyId;
    FGuid ThreatId;
    FGuid OtherOppositionId;
    FGuid CoverAId;
    FGuid CoverBId;
    FVector CoverAApproach = FVector::ZeroVector;
    FString VisibleIntelBefore;
    FString VisibleIntelAfter;
    FString VisibleIntelReplayOff;
    FString DebugOffTranscript;
    FString DebugOnTranscript;
    FString DebugOffState;
    FString DebugOnState;
    uint32 DebugOffKeyChecksum = 0;
    uint32 DebugOnKeyChecksum = 0;
    uint64 DebugOffTerminalChecksum = 0;
    uint64 DebugOnTerminalChecksum = 0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2LocalObservationMapTest, "HOMG2.M2.LocalPerceptionMapPIE",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2LocalObservationMapTest::RunTest(const FString&)
{
    if (!GEditor || GEditor->PlayWorld)
    {
        AddError(TEXT("Start M2 local observation PIE test outside PIE"));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/M2/L_M2_Field")));
    ADD_LATENT_AUTOMATION_COMMAND(FM2LocalObservationStartPIECommand(
        *this, TEXT("/Game/Maps/M2/L_M2_Field")));
    ADD_LATENT_AUTOMATION_COMMAND(FM2LocalObservationScenarioCommand(*this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FM2LocalPerceptionIsolationTest, "HOMG2.M2.LocalPerceptionIsolation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FM2LocalPerceptionIsolationTest::RunTest(const FString&)
{
    FTestWorldWrapper Wrapper;
    if (!TestTrue(TEXT("Create M1 isolation world"), Wrapper.CreateTestWorld(EWorldType::Game))
        || !TestNotNull(TEXT("M1 isolation world"), Wrapper.GetTestWorld()))
    {
        return false;
    }
    UWorld* World = Wrapper.GetTestWorld();
    World->GetWorldSettings()->DefaultGameMode = AFieldGameMode::StaticClass();
    if (!TestTrue(TEXT("Begin M1 isolation world"), Wrapper.BeginPlayInTestWorld()))
    {
        return false;
    }

    AFieldGameMode* GameMode = World->GetAuthGameMode<AFieldGameMode>();
    UUnitModel* UnitModel = World->GetSubsystem<UUnitModel>();
    UM2FixedStepSimulation* Simulation = World->GetSubsystem<UM2FixedStepSimulation>();
    if (!TestNotNull(TEXT("M1 isolation game mode"), GameMode) ||
        !TestNotNull(TEXT("M1 isolation unit model"), UnitModel) ||
        !TestNotNull(TEXT("M1 isolation fixed-step simulation"), Simulation))
    {
        return false;
    }
    TestTrue(TEXT("M1 fixed-step has no local perception binding"),
        Simulation->GetLocalObservationSubsystem() == nullptr);

    UFieldMatchSession* Session = GameMode->GetMatchSession();
    if (!TestNotNull(TEXT("M1 isolation session exists"), Session))
    {
        return false;
    }
    const FString VisibleIntelBefore = MakeVisibleIntelTranscript(Session->GetSnapshot());

    FUnitSpawnDefinition A;
    A.MemberId = FGuid::NewGuid();
    A.BattalionId = FGuid::NewGuid();
    A.Team = EUnitTeam::Vanguard;
    A.Location = FVector(-500.f, 0.f, 100.f);
    A.MaximumHealth = 100.f;
    A.Equipment.Kind = EUnitEquipmentKind::DirectFire;
    A.Equipment.Damage = 10.f;
    A.Equipment.Range = 1000.f;
    FUnitSpawnDefinition B = A;
    B.MemberId = FGuid::NewGuid();
    B.Team = EUnitTeam::Opposition;
    B.Location = FVector(500.f, 0.f, 100.f);
    const TArray<FUnitSpawnDefinition> Definitions{A, B};
    if (!TestTrue(TEXT("Create M1 isolation units"), UnitModel->CreateUnits(Definitions)) ||
        !TestTrue(TEXT("Configure M1 fixed-step"), Simulation->Configure(FM2FixedStepConfiguration())))
    {
        return false;
    }
    const TArray<FGuid> MemberIds{A.MemberId, B.MemberId};
    if (!TestTrue(TEXT("Start scene-less fixed-step"), Simulation->StartSimulation(MemberIds, 77)))
    {
        return false;
    }
    Simulation->AdvanceRenderTime(LocalObservationFixedStep);
    TestEqual(TEXT("Scene-less fixed-step still progresses"), Simulation->GetStepIndex(), 1);
    TestNull(TEXT("M1 fixed-step exposes no local observation owner"),
        Simulation->GetLocalObservationSubsystem());
    TestEqual(TEXT("M1 VisibleIntel transcript remains unchanged"),
        MakeVisibleIntelTranscript(Session->GetSnapshot()), VisibleIntelBefore);

    UM2LocalPerceptionSubsystem* Perception = World->GetSubsystem<UM2LocalPerceptionSubsystem>();
    AM2SceneService* IsolatedScene = World->SpawnActor<AM2SceneService>();
    TestNotNull(TEXT("M1 isolation perception subsystem"), Perception);
    TestNotNull(TEXT("M1 isolation scene service"), IsolatedScene);
    if (Perception && IsolatedScene)
    {
        TArray<FUnitSimulationSnapshot> Samples;
        for (const FGuid& MemberId : MemberIds)
        {
            FUnitSimulationSnapshot Sample;
            if (UnitModel->ReadSimulationUnit(MemberId, Sample))
            {
                Samples.Add(Sample);
            }
        }

        TestFalse(TEXT("Perception rejects NaN observation radius"),
            Perception->Configure(IsolatedScene, std::numeric_limits<float>::quiet_NaN()));
        Perception->UpdateObservations(1, Samples);
        TestEqual(TEXT("Invalid observation radius produces no observations"), Perception->Num(), 0);

        TestFalse(TEXT("Perception rejects infinite observation radius"),
            Perception->Configure(IsolatedScene, std::numeric_limits<float>::infinity()));
        Perception->UpdateObservations(1, Samples);
        TestEqual(TEXT("Infinite observation radius produces no observations"), Perception->Num(), 0);

        TestFalse(TEXT("Perception rejects infinite cover search distance"),
            Perception->Configure(IsolatedScene, 3500.f, std::numeric_limits<float>::infinity()));
        Perception->UpdateObservations(1, Samples);
        TestEqual(TEXT("Invalid cover search distance produces no observations"), Perception->Num(), 0);

        TestTrue(TEXT("Perception accepts finite positive configuration"),
            Perception->Configure(IsolatedScene, 3500.f, 3000.f, 500.f, 600.f));
        Perception->UpdateObservations(1, Samples);
        TestEqual(TEXT("Scene-backed perception creates one observation per live observer"),
            Perception->Num(), MemberIds.Num());
        Simulation->SetLocalObservationSubsystem(Perception);
        TestTrue(TEXT("Test seam can bind perception for clearing verification"),
            Simulation->GetLocalObservationSubsystem() == Perception);
        Perception->UpdateObservations(2, Samples);
        TestTrue(TEXT("Perception cache is populated before unbind"), Perception->Num() > 0);
        Simulation->SetLocalObservationSubsystem(nullptr);
        TestNull(TEXT("Unbinding clears the perception owner"),
            Simulation->GetLocalObservationSubsystem());
        TestEqual(TEXT("Unbinding clears the old perception observations"), Perception->Num(), 0);
    }

    TestEqual(TEXT("M1 VisibleIntel transcript remains unchanged after perception seam checks"),
        MakeVisibleIntelTranscript(Session->GetSnapshot()), VisibleIntelBefore);
    return true;
}

#endif
