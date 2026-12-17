#include "FieldGameMode.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "FrameGrabber.h"
#include "Widgets/SViewport.h"
#include "ImageWriteQueue.h"
#include "ImageWriteTask.h"
#include "UnrealClient.h"
#include "EngineUtils.h"
#include "M1/FieldCameraPawn.h"
#include "M1/FieldBattalionMarker.h"
#include "M1/FieldTransport.h"
#include "M1/FieldPlayerController.h"
#include "M1/FieldMatchSession.h"
#include "M1/UI/FieldHud.h"
#include "HOMG2GameplayTags.h"
#include "M2/M2SceneActors.h"
#include "FieldFactions.h"
#include "NavigationSystem.h"
#include "M2/M2SceneService.h"
#include "M2/M2NavigationController.h"
#include "M2/M2TacticalDecision.h"
#include "M2/M2TeamCoordination.h"
#include "M2/M2UnitMarker.h"
#include "M2/M2UnitPresentation.h"
#include "Framework/Simulation/UnitModel.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "TimerManager.h"

namespace
{
EFieldUnitCondition ToFieldCondition(const EUnitCondition Condition)
{
	switch (Condition)
	{
	case EUnitCondition::Incapacitated: return EFieldUnitCondition::Incapacitated;
	case EUnitCondition::Critical: return EFieldUnitCondition::Critical;
	case EUnitCondition::Wounded: return EFieldUnitCondition::Wounded;
	default: return EFieldUnitCondition::Healthy;
	}
}

#if !UE_BUILD_SHIPPING
	int32 M1ReturnSmokeCycle = 0;
	uint32 M1ReturnSmokeSessionId[8] = {};
	int32 M1FinalAcceptanceCycle = 0;
	uint32 M1FinalAcceptanceSessionId[4] = {};
	int32 M2SingleRoundSmokeCycle = 0;
	int32 M2SingleRoundCompletionCount = 0;
	FGuid M2SingleRoundPreviousSessionId;
	FGuid M2SingleRoundPreviousMemberId;

	void QuitM1ReturnSmokeWithFailure(UObject* WorldContext, APlayerController* PlayerController, const TCHAR* Reason)
	{
		UE_LOG(LogTemp, Error, TEXT("M1 return smoke: FAILED: %s"), Reason);
		UKismetSystemLibrary::QuitGame(WorldContext, PlayerController, EQuitPreference::Quit, false);
	}

	void FailM1FinalAcceptance(UObject* WorldContext, APlayerController* PlayerController, const TCHAR* Reason)
	{
		UE_LOG(LogTemp, Error, TEXT("M1 final acceptance: FAILED: %s"), Reason);
		UKismetSystemLibrary::QuitGame(WorldContext, PlayerController, EQuitPreference::Quit, false);
	}

	void FailM2SingleRoundSmoke(UObject* WorldContext, APlayerController* PlayerController, const TCHAR* Reason)
	{
		UE_LOG(LogTemp, Error, TEXT("M2 single-round smoke: FAILED: %s"), Reason);
		UKismetSystemLibrary::QuitGame(WorldContext, PlayerController, EQuitPreference::Quit, false);
	}

	void WaitForM2SingleRoundSmoke(TWeakObjectPtr<AFieldGameMode> WeakGameMode,
		TWeakObjectPtr<AFieldPlayerController> WeakPlayerController, const int32 Cycle, const double Deadline)
	{
		AFieldGameMode* GameMode = WeakGameMode.Get();
		AFieldPlayerController* PlayerController = WeakPlayerController.Get();
		UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
		UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
		if (!GameMode || !PlayerController || !Session || !World)
		{
			FailM2SingleRoundSmoke(GameMode, PlayerController, TEXT("lost match objects during single-round simulation"));
			return;
		}

		const FFieldMatchSnapshot Snapshot = Session->GetSnapshot();
		if (Session->IsMatchComplete())
		{
			UM2FixedStepSimulation* Simulation = GameMode->GetM2FixedStepSimulation();
            if (Snapshot.Round != 1 || Snapshot.Phase != EFieldMatchPhase::Settlement || !Session->IsSingleRound() ||
                !Snapshot.RoundResult.bIsSet || !Snapshot.RoundResult.bSummaryFinalized ||
                Session->IsClockRunning() || M2SingleRoundCompletionCount != Cycle || !Simulation ||
                Simulation->IsRunning() || Simulation->GetEndReason() != EM2SimulationEndReason::MatchSettlementPhase ||
                Simulation->GetStepIndex() <= 0 || Simulation->GetTerminalStateChecksum() == 0)
			{
				FailM2SingleRoundSmoke(GameMode, PlayerController,
					TEXT("match did not settle once, freeze simulation, and retain diagnostics in round one"));
				return;
			}

            const auto& Final = Snapshot.RoundResult;
            const bool bBasin = World->GetMapName().Contains(TEXT("L_M2_Field_Basin"));
            const bool bTimeout = Final.EndReason == EFieldRoundEndReason::TimeLimit &&
                Final.Winner == EFieldRoundWinner::Draw && Final.FixedSteps == 1900;
            const bool bBasinElimination = bBasin && Final.EndReason == EFieldRoundEndReason::AllMembersIncapacitated &&
                Final.FixedSteps > 0 && Final.FixedSteps < 1900 && Final.Projectiles > 0 &&
                ((Final.Winner == EFieldRoundWinner::Opposition && Final.VanguardSurvivors == 0 &&
                    Final.VanguardIncapacitated == 6 && Final.OppositionSurvivors > 0) ||
                (Final.Winner == EFieldRoundWinner::Vanguard && Final.OppositionSurvivors == 0 &&
                    Final.OppositionIncapacitated == 6 && Final.VanguardSurvivors > 0));
            const bool bNaturalResultValid = Cycle != 2 || bTimeout || bBasinElimination;
            if (Cycle == 2 && !bNaturalResultValid)
            {
                UE_LOG(LogTemp, Error,
                    TEXT("Untouched round result: winner=%d reason=%d steps=%d shots=%d hits=%d misses=%d incapacitated=%d/%d alive=%d/%d progress=%.1f/%.1f"),
                    static_cast<int32>(Snapshot.RoundResult.Winner), static_cast<int32>(Snapshot.RoundResult.EndReason),
                    Snapshot.RoundResult.FixedSteps, Snapshot.RoundResult.Projectiles, Snapshot.RoundResult.DirectHits,
                    Snapshot.RoundResult.DirectMisses, Snapshot.RoundResult.VanguardIncapacitated,
                    Snapshot.RoundResult.OppositionIncapacitated, Snapshot.RoundResult.VanguardSurvivors,
                    Snapshot.RoundResult.OppositionSurvivors, Snapshot.RoundResult.VanguardOrderProgressUU,
                    Snapshot.RoundResult.OppositionOrderProgressUU);
            }
			UE_LOG(LogTemp, Display,
				TEXT("M2 fixed-step smoke: frozen at Settlement steps=%d terminal=%016llX keyEvents=%08X diagnostics=%d"),
				Simulation->GetStepIndex(), Simulation->GetTerminalStateChecksum(),
				Simulation->GetKeyEventChecksum(), Simulation->GetDiagnostics().Num());
            int32 CurrentCoverUsers = 0;
            int32 CurrentAdvanceUsers = 0;
            int32 PriorCoverSelections = 0;
            int32 PriorPeekSelections = 0;
            int32 PriorAdvanceSelections = 0;
            int32 PriorDisengagements = 0;
            int32 AliveUnits = 0;
            int32 VisibleEnemyContacts = 0;
            int32 FeasibleCoverCandidates = 0;
            int32 FeasiblePeekCandidates = 0;
            int32 PotentialCoverCount = 0;
            int32 FiringPositionCount = 0;
            int32 FiringPositionInRangeCount = 0;
            int32 AtProtectedApproachCount = 0;
            float MinimumAllySpacing = TNumericLimits<float>::Max();
            TArray<FUnitSimulationSnapshot> FinalUnits;
            if (const UUnitModel* UnitModel = GameMode->GetUnitModel())
            {
                for (const FGuid& MemberId : GameMode->GetM2MemberIds())
                {
                    FUnitSimulationSnapshot Unit;
                    if (UnitModel->ReadSimulationUnit(MemberId, Unit))
                    {
                        AliveUnits += Unit.CurrentHealth > 0.f ? 1 : 0;
                        FinalUnits.Add(Unit);
                    }
                }
            }
            for (int32 Left = 0; Left < FinalUnits.Num(); ++Left)
            {
                for (int32 Right = Left + 1; Right < FinalUnits.Num(); ++Right)
                {
                    if (FinalUnits[Left].Team == FinalUnits[Right].Team &&
                        FinalUnits[Left].CurrentHealth > 0.f && FinalUnits[Right].CurrentHealth > 0.f)
                    {
                        MinimumAllySpacing = FMath::Min(MinimumAllySpacing,
                            FVector::Dist2D(FinalUnits[Left].Location, FinalUnits[Right].Location));
                    }
                }
            }
            if (const UM2LocalPerceptionSubsystem* Perception = GameMode->GetM2LocalPerceptionSubsystem())
            {
                for (const FGuid& MemberId : GameMode->GetM2MemberIds())
                {
                    const FM2LocalUnitObservation* Observation = Perception->GetObservation(MemberId);
                    if (!Observation) continue;
                    VisibleEnemyContacts += Observation->VisibleEnemies.Num();
                    PotentialCoverCount += Observation->PotentialCoverCount;
                    FiringPositionCount += Observation->FiringPositionCount;
                    FiringPositionInRangeCount += Observation->FiringPositionInRangeCount;
                    AtProtectedApproachCount += Observation->AtProtectedApproachCount;
                    for (const FM2LocalCandidate& Candidate : Observation->Candidates)
                    {
                        FeasibleCoverCandidates += Candidate.Kind == EM2LocalCandidateKind::SeekCover &&
                            Candidate.bFeasible ? 1 : 0;
                        FeasiblePeekCandidates += Candidate.Kind == EM2LocalCandidateKind::PeekFromCover &&
                            Candidate.bFeasible ? 1 : 0;
                    }
                }
            }
            if (const UM2TacticalDecisionSubsystem* Tactical = GameMode->GetM2TacticalDecisionSubsystem())
            {
                for (const FGuid& MemberId : GameMode->GetM2MemberIds())
                {
                    if (const FM2TacticalActionDecision* Decision = Tactical->GetDecision(MemberId))
                    {
                        CurrentCoverUsers += Decision->Action == EM2LocalCandidateKind::SeekCover ? 1 : 0;
                        CurrentAdvanceUsers += Decision->Action == EM2LocalCandidateKind::Advance ? 1 : 0;
                    }
                }
                for (const FM2TacticalDecisionEvent& Event : Tactical->GetDecisionEvents())
                {
                    PriorCoverSelections += Event.Action == EM2LocalCandidateKind::SeekCover ? 1 : 0;
                    PriorPeekSelections += Event.Action == EM2LocalCandidateKind::PeekFromCover ? 1 : 0;
                    PriorAdvanceSelections += Event.Action == EM2LocalCandidateKind::Advance ? 1 : 0;
                    PriorDisengagements += Event.Action == EM2LocalCandidateKind::Disengage ? 1 : 0;
                }
            }
            UE_LOG(LogTemp, Display,
                TEXT("M2 completed behavior: alive=%d minAllySpacing=%.1f currentAdvance=%d currentCover=%d priorAdvanceSelections=%d priorCoverSelections=%d priorPeekSelections=%d priorDisengagements=%d visibleContacts=%d feasibleCovers=%d feasiblePeeks=%d coverQueries=%d firingPositions=%d firingInRange=%d atCover=%d"),
                AliveUnits, MinimumAllySpacing, CurrentAdvanceUsers, CurrentCoverUsers,
                PriorAdvanceSelections, PriorCoverSelections, PriorPeekSelections, PriorDisengagements,
                VisibleEnemyContacts, FeasibleCoverCandidates, FeasiblePeekCandidates, PotentialCoverCount,
                FiringPositionCount, FiringPositionInRangeCount, AtProtectedApproachCount);
            UE_LOG(LogTemp, Display,
                TEXT("M2 combat formation telemetry: maxCoverUsers=%d maxPeekUsers=%d maxDistinctCoverClaims=%d maxSameTeamDuplicateCoverClaims=%d uniqueMembersEverCovered=%d uniqueMembersEverPeeked=%d minAllySpacingThroughout=%.1f spacingViolationSteps=%d maxVisibleContactsPerStep=%d minimumEnemyDistance=%.1f"),
                GameMode->GetM2MaxConcurrentCoverUsers(), GameMode->GetM2MaxConcurrentPeekUsers(),
                GameMode->GetM2MaxDistinctCoverClaims(), GameMode->GetM2MaxDuplicateCoverClaims(),
                GameMode->GetM2UniqueCoverParticipants(), GameMode->GetM2UniquePeekParticipants(),
                GameMode->GetM2MinimumObservedAllySpacing(), GameMode->GetM2SpacingViolationSteps(),
                GameMode->GetM2MaxVisibleContactsPerStep(), GameMode->GetM2MinimumEnemyDistance());
            if (Cycle == 2)
            {
                const float RequiredSeparation =
                    GameMode->GetM2NavigationConfiguration().AgentRadius * 2.f +
                    GameMode->GetM2NavigationConfiguration().SeparationPadding;
                if (GameMode->GetM2SpacingViolationSteps() != 0 ||
                    GameMode->GetM2MinimumObservedAllySpacing() + KINDA_SMALL_NUMBER < RequiredSeparation)
                {
                    FailM2SingleRoundSmoke(GameMode, PlayerController,
                        TEXT("second M2 smoke cycle violated the tactical minimum ally separation"));
                    return;
                }
                UE_LOG(LogTemp, Display,
                    TEXT("M2 single-round smoke: minimum tactical ally spacing verified at %.1f uu"),
                    RequiredSeparation);
            }
            UE_LOG(LogTemp, Display,
                TEXT("M2 single-round smoke: final settlement retained; completion=%d winner=%d reason=%d steps=%d shots=%d directHits=%d directMisses=%d incap=%d/%d"),
                M2SingleRoundCompletionCount, static_cast<int32>(Snapshot.RoundResult.Winner),
                static_cast<int32>(Snapshot.RoundResult.EndReason), Snapshot.RoundResult.FixedSteps,
                Snapshot.RoundResult.Projectiles, Snapshot.RoundResult.DirectHits, Snapshot.RoundResult.DirectMisses,
                Snapshot.RoundResult.VanguardIncapacitated, Snapshot.RoundResult.OppositionIncapacitated);
            if (Cycle == 2)
            {
                const UM2FixedStepSimulation* EvidenceSimulation = GameMode->GetM2FixedStepSimulation();
                const int32 EvidenceSeed = EvidenceSimulation ? EvidenceSimulation->GetConfiguration().Seed : 0;
                const int32 EvidenceStep = EvidenceSimulation ? EvidenceSimulation->GetStepIndex() : 0;
                const int64 CaptureTimestamp = FDateTime::UtcNow().ToUnixTimestamp();
                const FString EvidenceDirectory = FPaths::Combine(FPaths::ProjectSavedDir(),
                    TEXT("M2E0Evidence"), FString::Printf(TEXT("Seed_%d"), EvidenceSeed),
                    FString::Printf(TEXT("Run_%lld_Step_%d"), CaptureTimestamp, EvidenceStep));
                IFileManager::Get().MakeDirectory(*EvidenceDirectory, true);
                auto SaveEvidence = [&EvidenceDirectory](const TCHAR* Name, const FString& Transcript)
                {
                    const FString Path = FPaths::Combine(EvidenceDirectory, Name);
                    if (!FFileHelper::SaveStringToFile(Transcript, *Path))
                    {
                        UE_LOG(LogTemp, Error, TEXT("M2 replay evidence save failed: %s"), *Path);
                        return false;
                    }
                    UE_LOG(LogTemp, Display, TEXT("M2 replay evidence saved: %s bytes=%d"),
                        *Path, Transcript.Len() * static_cast<int32>(sizeof(TCHAR)));
                    return true;
                };
                if (const UM2CombatSimulationSubsystem* Combat = GameMode->GetM2CombatSimulationSubsystem())
                {
                    SaveEvidence(TEXT("combat.tsv"), Combat->GetCombatTranscript());
                }
                if (const UM2TacticalDecisionSubsystem* Tactical = GameMode->GetM2TacticalDecisionSubsystem())
                {
                    SaveEvidence(TEXT("tactical.tsv"), Tactical->GetDecisionTranscript());
                }
                if (const UM2NavigationController* Navigation = GameMode->GetM2NavigationController())
                {
                    SaveEvidence(TEXT("navigation.tsv"), Navigation->GetEventTranscript());
                }
                if (const UM2TeamCoordinationSubsystem* Coordination = GameMode->GetM2TeamCoordinationSubsystem())
                {
                    SaveEvidence(TEXT("coordination.tsv"), Coordination->GetCoordinationTranscript());
                }
                if (const UM2SuppressionSimulationSubsystem* Suppression = GameMode->GetM2SuppressionSimulationSubsystem())
                {
                    SaveEvidence(TEXT("suppression.tsv"), Suppression->GetStateTranscript());
                }
            }
            if (!bNaturalResultValid)
            {
                FailM2SingleRoundSmoke(GameMode, PlayerController,
                    TEXT("Unexpected natural round outcome or inconsistent totals"));
                return;
            }
			if (Cycle == 1)
			{
				M2SingleRoundPreviousSessionId = Snapshot.SessionId;
				if (!PlayerController->RestartSingleRound())
				{
					FailM2SingleRoundSmoke(GameMode, PlayerController, TEXT("restart action was unavailable after settlement"));
					return;
				}
				UE_LOG(LogTemp, Display, TEXT("M2 single-round smoke: restarted from settlement"));
				return;
			}

			if (bBasinElimination)
            {
                UE_LOG(LogTemp, Display, TEXT("M2 single-round smoke: simultaneous headquarters draw and verified elimination passed across two clean matches"));
            }
            else
            {
                UE_LOG(LogTemp, Display, TEXT("M2 single-round smoke: simultaneous headquarters draw and untouched timeout draw passed across two clean matches"));
            }
			UKismetSystemLibrary::QuitGame(GameMode, PlayerController, EQuitPreference::Quit, false);
			return;
		}

		if (World->GetTimeSeconds() >= Deadline)
		{
			FailM2SingleRoundSmoke(GameMode, PlayerController, TEXT("single-round clock did not settle in time"));
			return;
		}
		FTimerHandle PollHandle;
		World->GetTimerManager().SetTimer(PollHandle, FTimerDelegate::CreateLambda(
			[WeakGameMode, WeakPlayerController, Cycle, Deadline]
			{
				WaitForM2SingleRoundSmoke(WeakGameMode, WeakPlayerController, Cycle, Deadline);
			}), 0.1f, false);
	}


    void WaitForM2SceneBootstrap(TWeakObjectPtr<AFieldGameMode> WeakGameMode,
        TWeakObjectPtr<AFieldPlayerController> WeakPlayerController, const int32 Cycle,
        const int32 FramesWaited, const TFunction<void()>& OnReady)
    {
        AFieldGameMode* GameMode = WeakGameMode.Get();
        AFieldPlayerController* PlayerController = WeakPlayerController.Get();
        UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
        if (!GameMode || !PlayerController || !World)
        {
            FailM2SingleRoundSmoke(GameMode, PlayerController, TEXT("lost scene objects during M2 validation"));
            return;
        }

        const FString MapName = World->GetMapName();
        if (!MapName.Contains(TEXT("L_M2_Field")) || MapName.Contains(TEXT("L_M1_Field")))
        {
            FailM2SingleRoundSmoke(GameMode, PlayerController,
                *FString::Printf(TEXT("M2 smoke loaded the wrong map: %s"), *MapName));
            return;
        }

        AM2SceneService* SceneService = GameMode->GetM2SceneService();
        if (!SceneService)
        {
            FailM2SingleRoundSmoke(GameMode, PlayerController, TEXT("M2 map has no scene service"));
            return;
        }

        SceneService->RefreshScene();
        FM2SceneValidationResult Validation;
        if (SceneService->ValidateScene(Validation))
        {
            UE_LOG(LogTemp, Display,
                TEXT("M2 scene smoke: map=%s composition=complete targetsReachable=2 alternateRoute=1 losBlocked=1 coverRemoval=1"),
                *MapName);
            UE_LOG(LogTemp, Display,
                TEXT("M2 scene smoke: scenario API passed; covers=%d routes=%d blockers=%d targets=%d"),
                SceneService->GetCompositionSnapshot().Covers.Num(), SceneService->GetCompositionSnapshot().Routes.Num(),
                SceneService->GetCompositionSnapshot().Blockers.Num(), SceneService->GetCompositionSnapshot().Targets.Num());
            OnReady();
            return;
        }

        if (FramesWaited >= 240)
        {
            const FString Failures = FString::Join(Validation.Failures, TEXT(" | "));
            FailM2SingleRoundSmoke(GameMode, PlayerController,
                *FString::Printf(TEXT("scene validation did not become ready: %s"), *Failures));
            return;
        }

        World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda(
            [WeakGameMode, WeakPlayerController, Cycle, FramesWaited, OnReady]
            {
                WaitForM2SceneBootstrap(WeakGameMode, WeakPlayerController, Cycle, FramesWaited + 1, OnReady);
            }));
    }

    bool VerifyM2DefaultForces(AFieldGameMode* GameMode, const int32 Cycle, FString& OutFailure)
	{
		UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
		UUnitModel* Model = GameMode ? GameMode->GetUnitModel() : nullptr;
		UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
		if (!Session || !Model || !World)
		{
			OutFailure = TEXT("missing Mass model or session");
			return false;
		}

		const FFieldMatchSnapshot Snapshot = Session->GetSnapshot();
		if (Snapshot.Battalions.Num() != 2 || GameMode->GetM2MemberIds().Num() != 12 ||
			GameMode->GetM2UnitMarkers().Num() != 12)
		{
			OutFailure = TEXT("default force does not contain exactly twelve mapped entities and markers");
			return false;
		}

		TMap<FGuid, const AM2UnitMarker*> MarkersByMember;
		for (const TObjectPtr<AM2UnitMarker>& MarkerPtr : GameMode->GetM2UnitMarkers())
		{
			const AM2UnitMarker* Marker = MarkerPtr.Get();
			if (!Marker || !Marker->GetMemberId().IsValid() || MarkersByMember.Contains(Marker->GetMemberId()))
			{
				OutFailure = TEXT("invalid or duplicate unit marker mapping");
				return false;
			}
			MarkersByMember.Add(Marker->GetMemberId(), Marker);
		}

		int32 UnitMarkerActors = 0;
		for (TActorIterator<AM2UnitMarker> It(World); It; ++It)
		{
			++UnitMarkerActors;
		}
		if (UnitMarkerActors != 12)
		{
			OutFailure = TEXT("scene does not contain exactly twelve unit-marker actors");
			return false;
		}

		const FM2DefaultForceConfiguration& Defaults = GameMode->GetM2DefaultForceConfiguration();
		if (AM2SceneService* SceneService = GameMode->GetM2SceneService())
		{
			const AM2SceneTarget* VanguardObjective = nullptr;
			const AM2SceneTarget* OppositionObjective = nullptr;
			for (const TObjectPtr<AM2SceneTarget>& Target : SceneService->GetTargets())
			{
				if (!IsValid(Target)) continue;
				if (Target->GetTeam() == EM2SceneTeam::Vanguard) VanguardObjective = Target;
				else if (Target->GetTeam() == EM2SceneTeam::Opposition) OppositionObjective = Target;
			}
			for (const FGuid& MemberId : GameMode->GetM2MemberIds())
			{
				FUnitSimulationSnapshot Unit;
				if (!Model->ReadSimulationUnit(MemberId, Unit)) continue;
				const AM2SceneTarget* EnemyObjective = Unit.Team == EUnitTeam::Vanguard
					? OppositionObjective : VanguardObjective;
				if (EnemyObjective && FVector::DistSquared2D(Unit.Location, EnemyObjective->GetActorLocation()) <= FMath::Square(250.f))
				{
					OutFailure = FString::Printf(TEXT("default unit %s team=%d at=(%.1f,%.1f) entered enemy objective=(%.1f,%.1f) radius=250; origin spacing lateral=%.1f rank=%.1f"),
						*MemberId.ToString(EGuidFormats::Short), static_cast<int32>(Unit.Team),
						Unit.Location.X, Unit.Location.Y, EnemyObjective->GetActorLocation().X,
						EnemyObjective->GetActorLocation().Y, Defaults.DeploymentMemberSpacing,
						Defaults.DeploymentRankSpacing);
					return false;
				}
			}
		}
		int32 VanguardCount = 0;
		int32 OppositionCount = 0;
		FGuid FirstVanguardMember;
		for (int32 SideIndex = 0; SideIndex < Snapshot.Battalions.Num(); ++SideIndex)
		{
			const FFieldBattalionSnapshot& Battalion = Snapshot.Battalions[SideIndex];
			const EUnitTeam ExpectedTeam = SideIndex == 0 ? EUnitTeam::Vanguard : EUnitTeam::Opposition;
			const FUnitEquipmentProfile& ExpectedEquipment = SideIndex == 0
				? Defaults.VanguardEquipment : Defaults.OppositionEquipment;
			for (const FFieldMemberSnapshot& Member : Battalion.Members)
			{
				FUnitSimulationSnapshot Unit;
				if (!Model->ReadSimulationUnit(Member.Id, Unit) || Unit.MemberId != Member.Id ||
					Unit.BattalionId != Battalion.Id || Unit.Team != ExpectedTeam ||
					Unit.MaximumHealth != Defaults.MaximumHealth ||
					Unit.Equipment.Kind != ExpectedEquipment.Kind ||
					Unit.Equipment.Damage != ExpectedEquipment.Damage ||
					Unit.Equipment.Range != ExpectedEquipment.Range ||
					Unit.Equipment.Radius != ExpectedEquipment.Radius)
				{
					OutFailure = TEXT("Mass identity, faction, health, location, or equipment does not match the session/default configuration");
					return false;
				}

				const AM2UnitMarker* Marker = MarkersByMember.FindRef(Member.Id);
				if (!Marker || Marker->GetBattalionId() != Battalion.Id || Marker->GetTeam() != ExpectedTeam ||
					!Marker->GetActorLocation().Equals(Unit.Location, 1.f))
				{
					OutFailure = TEXT("unit marker does not match the Mass entity");
					return false;
				}
				VanguardCount += ExpectedTeam == EUnitTeam::Vanguard ? 1 : 0;
				OppositionCount += ExpectedTeam == EUnitTeam::Opposition ? 1 : 0;
				if (ExpectedTeam == EUnitTeam::Vanguard && !FirstVanguardMember.IsValid())
				{
					FirstVanguardMember = Member.Id;
				}
			}
		}

		if (Defaults.VanguardEquipment.Damage == Defaults.OppositionEquipment.Damage)
		{
			OutFailure = TEXT("default equipment profiles do not expose different game attributes");
			return false;
		}
		UE_LOG(LogTemp, Display, TEXT("M2 single-round smoke: default Mass forces verified; entities=%d unitMarkers=%d vanguard=%d opposition=%d"),
			Model->GetUnitCount(), UnitMarkerActors, VanguardCount, OppositionCount);

		if (Cycle == 1)
		{
			FUnitSimulationSnapshot Before;
			const AM2UnitMarker* Marker = MarkersByMember.FindRef(FirstVanguardMember);
			if (!Marker || !Model->ReadSimulationUnit(FirstVanguardMember, Before))
			{
				OutFailure = TEXT("could not read the first vanguard entity");
				return false;
			}
			const FVector NewLocation = Before.Location + FVector(100.f, 40.f, 0.f);
			if (!Model->SetUnitLocation(FirstVanguardMember, NewLocation))
			{
				OutFailure = TEXT("Mass position update failed");
				return false;
			}
			FUnitSimulationSnapshot Moved;
			if (!Model->ReadSimulationUnit(FirstVanguardMember, Moved) || Moved.Location != NewLocation ||
				!Marker->GetActorLocation().Equals(NewLocation, 1.f))
			{
				OutFailure = TEXT("Mass position did not synchronize to the scene marker");
				return false;
			}

			FUnitEquipmentProfile Replacement;
			Replacement.Kind = EUnitEquipmentKind::AreaEffect;
			Replacement.Damage = 75.f;
			Replacement.Range = 2200.f;
			Replacement.Radius = 500.f;
			FUnitSimulationSnapshot Reequipped;
			if (!Model->SetUnitEquipment(FirstVanguardMember, Replacement) ||
				!Model->ReadSimulationUnit(FirstVanguardMember, Reequipped) ||
				Reequipped.Equipment.Kind != Replacement.Kind ||
				Reequipped.Equipment.Damage != Replacement.Damage ||
				Reequipped.Equipment.Range != Replacement.Range ||
				Reequipped.Equipment.Radius != Replacement.Radius ||
				Reequipped.Equipment.Damage == Before.Equipment.Damage)
			{
				OutFailure = TEXT("replacement equipment did not change simulation attributes");
				return false;
			}
			M2SingleRoundPreviousMemberId = FirstVanguardMember;
			UE_LOG(LogTemp, Display, TEXT("M2 single-round smoke: Mass position and equipment replacement verified"));
		}
		else
		{
			FUnitSimulationSnapshot Stale;
			if (!M2SingleRoundPreviousMemberId.IsValid() || Model->ReadSimulationUnit(M2SingleRoundPreviousMemberId, Stale))
			{
				OutFailure = TEXT("restarted world still resolves the previous Mass member");
				return false;
			}
			for (const TPair<FGuid, const AM2UnitMarker*>& Pair : MarkersByMember)
			{
				if (Pair.Key == M2SingleRoundPreviousMemberId)
				{
					OutFailure = TEXT("restarted world reused the previous unit-marker identity");
					return false;
				}
			}
			UE_LOG(LogTemp, Display, TEXT("M2 single-round smoke: restart cleared previous Mass member and recreated 12 entities"));
		}
		return true;
	}

	void WaitForM1FinalAcceptanceNextRound(TWeakObjectPtr<AFieldGameMode> WeakGameMode,
		TWeakObjectPtr<AFieldPlayerController> WeakPlayerController, int32 FramesWaited)
	{
		AFieldGameMode* GameMode = WeakGameMode.Get();
		AFieldPlayerController* PlayerController = WeakPlayerController.Get();
		UFieldMatchSession* Session = GameMode ? GameMode->GetMatchSession() : nullptr;
		UWorld* World = GameMode ? GameMode->GetWorld() : nullptr;
		if (!GameMode || !PlayerController || !Session || !World)
		{
			FailM1FinalAcceptance(GameMode, PlayerController, TEXT("lost match objects while waiting for the next round"));
			return;
		}

		const FFieldMatchSnapshot Snapshot = Session->GetSnapshot();
		if (Snapshot.Round == 2 && Snapshot.Phase == EFieldMatchPhase::Deployment)
		{
			if (Snapshot.Battalions[0].Members.Num() != 9 || !Snapshot.Battalions[0].EnRouteMembers.IsEmpty())
            {
                FailM1FinalAcceptance(GameMode, PlayerController, TEXT("recovered member did not return"));
                return;
            }
            UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: reached round two deployment"));
			PlayerController->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Escape, IE_Pressed, 1.0f));
			if (!PlayerController->IsPauseMenuOpen() || !PlayerController->ReturnToMainMenu())
			{
				FailM1FinalAcceptance(GameMode, PlayerController, TEXT("could not return from round two to the main menu"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: returned to menu after round two"));
			return;
		}

		if (FramesWaited >= 10000)
		{
			FailM1FinalAcceptance(GameMode, PlayerController, TEXT("clock did not reach round two in time"));
			return;
		}
		World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateLambda(
			[WeakGameMode, WeakPlayerController, FramesWaited]
			{
				WaitForM1FinalAcceptanceNextRound(WeakGameMode, WeakPlayerController, FramesWaited + 1);
			}));
	}
#endif
}

AFieldGameMode::AFieldGameMode()
{
	DefaultPawnClass = AFieldCameraPawn::StaticClass();
	HUDClass = AFieldHud::StaticClass();
	PlayerControllerClass = AFieldPlayerController::StaticClass();

	M2DefaultForces.VanguardEquipment.Kind = EUnitEquipmentKind::DirectFire;
	M2DefaultForces.VanguardEquipment.Damage = 32.f;
	M2DefaultForces.VanguardEquipment.Range = 1400.f;
	M2DefaultForces.VanguardEquipment.Radius = 0.f;
	M2DefaultForces.VanguardEquipment.HitProbability = 0.01f;
	M2DefaultForces.OppositionEquipment.Kind = EUnitEquipmentKind::AreaEffect;
	M2DefaultForces.OppositionEquipment.Damage = 20.f;
	M2DefaultForces.OppositionEquipment.Range = 1800.f;
	M2DefaultForces.OppositionEquipment.Radius = 350.f;
	M2DefaultForces.OppositionEquipment.HitProbability = 0.01f;
	M2DefaultForces.OppositionEquipment.DispersionRadius = 1000.f;
}

void AFieldGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	bSingleRoundMode = UGameplayStatics::HasOption(Options, TEXT("M2SingleRound")) ||
		(GetWorld() && GetWorld()->URL.HasOption(TEXT("M2SingleRound")));
	if (bSingleRoundMode)
	{
		const auto Factions = FFieldFaction::Load();
		const int32 West = UGameplayStatics::GetIntOption(Options, TEXT("West"), 0);
		const int32 East = UGameplayStatics::GetIntOption(Options, TEXT("East"), 1);
		if (!Factions.IsValidIndex(West) || !Factions.IsValidIndex(East))
		{
			ErrorMessage = TEXT("Invalid field faction selection");
			return;
		}
		const auto Line = M2DefaultForces.VanguardEquipment;
		const auto Support = M2DefaultForces.OppositionEquipment;
		M2DefaultForces.VanguardEquipment = Factions[West].bSupport ? Support : Line;
		M2DefaultForces.OppositionEquipment = Factions[East].bSupport ? Support : Line;
		RestartOptions = FString::Printf(TEXT("M2SingleRound?West=%d?East=%d"), West, East);
		UE_LOG(LogTemp, Display, TEXT("Field roster %s vs %s"), *Factions[West].Name, *Factions[East].Name);
	}
    int32 RequestedM2Seed = M2FixedStepConfiguration.Seed;
    if (FParse::Value(FCommandLine::Get(), TEXT("M2Seed="), RequestedM2Seed))
    {
        M2FixedStepConfiguration.Seed = RequestedM2Seed;
    }
	// Only the authority owns the simulation. Network play uses the M2 field.
	if (GetNetMode() != NM_Standalone && MapName.Contains(TEXT("L_M2_Field"))) bSingleRoundMode = true;
	if ((GetNetMode() == NM_Standalone || bSingleRoundMode) && !MatchSession)
	{
		MatchSession = NewObject<UFieldMatchSession>(this);
		MatchSession->InitializeFixture(bSingleRoundMode);
	}
}


void AFieldGameMode::BeginPlay()
{
	Super::BeginPlay();
	if (MatchSession)
	{
		if (UUnitModel* UnitModel = GetUnitModel())
		{
			M2UnitChangedHandle = UnitModel->OnChanged().AddUObject(
				this, &ThisClass::HandleM2UnitChanged);
		}
		MatchChangedHandle = MatchSession->OnChanged().AddUObject(this, &ThisClass::HandleMatchChanged);
		const FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
		for (const FFieldBattalionSnapshot& Battalion : Snapshot.Battalions)
		{
			if (AFieldBattalionMarker* Marker = GetWorld()->SpawnActor<AFieldBattalionMarker>())
			{
				Marker->Initialize(Battalion.Id, Battalion.Name, Battalion.Location);
				Marker->SetSelectable(Snapshot.bDetailsAuthorized);
				if (!BattalionMarker)
				{
					BattalionMarker = Marker;
				}
			}
		}
		if (bSingleRoundMode)
		{
			const bool bM2FieldMapLoaded = GetWorld()->GetMapName().Contains(TEXT("L_M2_Field"));
			if (AM2SceneService* SceneService = GetM2SceneService())
			{
				SceneService->RefreshScene();
				if (GetNetMode() == NM_Standalone && !GIsAutomationTesting)
				{
					if (auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld())) Nav->Build();
				}
				FString SceneDiagnostic;
				const bool bSceneComplete = SceneService->IsSceneComplete(SceneDiagnostic);
				UE_LOG(LogTemp, Display, TEXT("M2 scene bootstrap: %s"), *SceneDiagnostic);
				if (!bSceneComplete)
				{
					UE_LOG(LogTemp, Error, TEXT("M2 scene bootstrap failed validation"));
				}
			}
			else if (bM2FieldMapLoaded)
			{
				UE_LOG(LogTemp, Error, TEXT("M2 field map requires an AM2SceneService"));
			}
			else
			{
				UE_LOG(LogTemp, Display, TEXT("M2 synthetic test world has no scene service"));
			}
			if (!InitializeM2Forces())
			{
				UE_LOG(LogTemp, Error, TEXT("M2 single-round default Mass forces failed to initialize"));
			}
			SampleM2Control();
			const float DeploymentSeconds = 15.0f;
			const float SpectatingSeconds = 95.0f;
			const float SettlementSeconds = 10.0f;
			if (GetNetMode() != NM_Standalone)
			{
				GetWorldTimerManager().SetTimer(FieldPublishTimer, this, &ThisClass::PublishFieldViews, .1f, true);
			}
			else if (!MatchSession->ConfigureAndStartClock(GetWorld(), DeploymentSeconds, SpectatingSeconds,
                SettlementSeconds, true, true))
			{
				UE_LOG(LogTemp, Error, TEXT("M2 single-round clock failed to start"));
			}
			UE_LOG(LogTemp, Display, TEXT("M2 single-round started: deployment=%.0f spectating=%.0f settlement=%.0f battalions=%d"),
				DeploymentSeconds, SpectatingSeconds, SettlementSeconds, Snapshot.Battalions.Num());
		}
		else
		{
			if (!GetM2SceneService()) GetWorld()->SpawnActor<AM2SceneService>();
			MatchSession->ConfigureAndStartClock(GetWorld());
		}
	}
	if (!UE_BUILD_SHIPPING && FParse::Param(FCommandLine::Get(), TEXT("M1PackageSmokeTest")))
	{
		UE_LOG(LogTemp, Display, TEXT("M1 package smoke: battlefield loaded: %s"), *GetWorld()->GetMapName());
		GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]
		{
			UKismetSystemLibrary::QuitGame(this, nullptr, EQuitPreference::Quit, false);
		}));
	}
	else if (!UE_BUILD_SHIPPING && FParse::Param(FCommandLine::Get(), TEXT("M1ReturnToMenuSmokeTest")))
	{
		const int32 Cycle = ++M1ReturnSmokeCycle;
		GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, Cycle]
		{
			AFieldPlayerController* PlayerController = Cast<AFieldPlayerController>(UGameplayStatics::GetPlayerController(this, 0));
			if (!MatchSession || !PlayerController)
			{
				QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("missing match session or local controller"));
				return;
			}

			if (Cycle == 1)
			{
				FFieldMatchSnapshot BeforeContinue = MatchSession->GetSnapshot();
				if (BeforeContinue.Battalions.IsEmpty() ||
					!MatchSession->BeginSkillSelection(EFieldSkillType::Trench).Succeeded() ||
					!PlayerController->SelectBattalion(BeforeContinue.Battalions[0].Id) ||
					!MatchSession->ToggleFrontlineSample())
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("could not prepare state before continuing"));
					return;
				}
				M1ReturnSmokeSessionId[0] = BeforeContinue.SessionId.A;
				M1ReturnSmokeSessionId[1] = BeforeContinue.SessionId.B;
				M1ReturnSmokeSessionId[2] = BeforeContinue.SessionId.C;
				M1ReturnSmokeSessionId[3] = BeforeContinue.SessionId.D;

				const FInputKeyEventArgs Escape = FInputKeyEventArgs::CreateSimulated(EKeys::Escape, IE_Pressed, 1.0f);
				PlayerController->InputKey(Escape);
				if (MatchSession->IsSkillSelectionActive() || PlayerController->IsPauseMenuOpen())
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("first Escape did not cancel skill selection before opening pause"));
					return;
				}

				PlayerController->InputKey(Escape);
				if (!PlayerController->IsPauseMenuOpen() || !UGameplayStatics::IsGamePaused(this))
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("second Escape did not open the paused menu"));
					return;
				}

				PlayerController->ResumeFromPauseMenu();
				const FFieldMatchSnapshot AfterContinue = MatchSession->GetSnapshot();
				if (PlayerController->IsPauseMenuOpen() || UGameplayStatics::IsGamePaused(this) ||
					AfterContinue.SessionId != BeforeContinue.SessionId || AfterContinue.Gold != BeforeContinue.Gold ||
					AfterContinue.FrontlineSample != 1 || PlayerController->GetSelectedBattalionId() != BeforeContinue.Battalions[0].Id)
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("Continue reset current match state"));
					return;
				}
				UE_LOG(LogTemp, Display, TEXT("M1 return smoke: continue preserved this session"));

				PlayerController->InputKey(Escape);
				if (!PlayerController->IsPauseMenuOpen() || !PlayerController->ReturnToMainMenu())
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("return-to-menu action failed"));
					return;
				}
				UE_LOG(LogTemp, Display, TEXT("M1 return smoke: returned to menu"));
				return;
			}

			if (Cycle != 2 && Cycle != 3)
			{
				QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("unexpected battlefield launch count"));
				return;
			}

			const FFieldMatchSnapshot Fresh = MatchSession->GetSnapshot();
			const int32 PreviousSessionOffset = Cycle == 2 ? 0 : 4;
			const bool bNewSession = Fresh.SessionId.A != M1ReturnSmokeSessionId[0] ||
				Fresh.SessionId.B != M1ReturnSmokeSessionId[1] || Fresh.SessionId.C != M1ReturnSmokeSessionId[2] ||
				Fresh.SessionId.D != M1ReturnSmokeSessionId[3];
			const bool bDifferentFromPreviousSession = Fresh.SessionId.A != M1ReturnSmokeSessionId[PreviousSessionOffset] ||
				Fresh.SessionId.B != M1ReturnSmokeSessionId[PreviousSessionOffset + 1] ||
				Fresh.SessionId.C != M1ReturnSmokeSessionId[PreviousSessionOffset + 2] ||
				Fresh.SessionId.D != M1ReturnSmokeSessionId[PreviousSessionOffset + 3];
			int32 HudCount = 0;
			for (TActorIterator<AFieldHud> It(GetWorld()); It; ++It)
			{
				++HudCount;
			}
			int32 ControllerCount = 0;
			for (TActorIterator<AFieldPlayerController> It(GetWorld()); It; ++It)
			{
				++ControllerCount;
			}
			UE_LOG(LogTemp, Display,
				TEXT("M1 return smoke: fresh=%d gold=%d round=%d phase=%d frontline=%d selected=%d fieldContext=%d HUDs=%d controllers=%d"),
				bNewSession && bDifferentFromPreviousSession, Fresh.Gold, Fresh.Round, static_cast<int32>(Fresh.Phase), Fresh.FrontlineSample,
				PlayerController->GetSelectedBattalionId().IsValid(), PlayerController->HasFieldInputContext(),
				HudCount, ControllerCount);
			if (!bNewSession || !bDifferentFromPreviousSession || Fresh.Gold != 100 || Fresh.Round != 1 || Fresh.Phase != EFieldMatchPhase::Deployment ||
				Fresh.FrontlineSample != 0 || PlayerController->GetSelectedBattalionId().IsValid() ||
				!PlayerController->HasFieldInputContext() || HudCount != 1 || ControllerCount != 1)
			{
				QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("reopened match did not have fresh state, one HUD, and one input context"));
				return;
			}

			UE_LOG(LogTemp, Display, TEXT("M1 return smoke: reopened cleanly with one HUD and input context"));
			if (Cycle == 2)
			{
				M1ReturnSmokeSessionId[4] = Fresh.SessionId.A;
				M1ReturnSmokeSessionId[5] = Fresh.SessionId.B;
				M1ReturnSmokeSessionId[6] = Fresh.SessionId.C;
				M1ReturnSmokeSessionId[7] = Fresh.SessionId.D;
				PlayerController->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Escape, IE_Pressed, 1.0f));
				if (!PlayerController->IsPauseMenuOpen() || !PlayerController->ReturnToMainMenu())
				{
					QuitM1ReturnSmokeWithFailure(this, PlayerController, TEXT("second return-to-menu action failed"));
					return;
				}
				UE_LOG(LogTemp, Display, TEXT("M1 return smoke: returned for second restart"));
				return;
			}

			UE_LOG(LogTemp, Display, TEXT("M1 return smoke: complete"));
			UKismetSystemLibrary::QuitGame(this, PlayerController, EQuitPreference::Quit, false);
		}));
	}
	else if (!UE_BUILD_SHIPPING && FParse::Param(FCommandLine::Get(), TEXT("M1FinalAcceptanceSmokeTest")))
	{
		const int32 Cycle = ++M1FinalAcceptanceCycle;
		GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, Cycle]
		{
			AFieldPlayerController* PlayerController = Cast<AFieldPlayerController>(UGameplayStatics::GetPlayerController(this, 0));
			if (!MatchSession || !PlayerController)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("missing match session or local controller"));
				return;
			}

			if (Cycle == 2)
			{
				const FFieldMatchSnapshot Reopened = MatchSession->GetSnapshot();
				const bool bDifferentSession = Reopened.SessionId.A != M1FinalAcceptanceSessionId[0] ||
					Reopened.SessionId.B != M1FinalAcceptanceSessionId[1] || Reopened.SessionId.C != M1FinalAcceptanceSessionId[2] ||
					Reopened.SessionId.D != M1FinalAcceptanceSessionId[3];
				int32 HudCount = 0;
				for (TActorIterator<AFieldHud> It(GetWorld()); It; ++It) ++HudCount;
			int32 ControllerCount = 0;
			for (TActorIterator<AFieldPlayerController> It(GetWorld()); It; ++It) ++ControllerCount;
			if (!bDifferentSession || Reopened.Round != 1 || Reopened.Phase != EFieldMatchPhase::Deployment ||
				Reopened.Gold != 100 || !PlayerController->HasFieldInputContext() || HudCount != 1 || ControllerCount != 1)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("reopened session was not clean"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: reopened cleanly with one HUD and input context"));
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: complete; exiting"));
			UKismetSystemLibrary::QuitGame(this, PlayerController, EQuitPreference::Quit, false);
			return;
		}
			if (Cycle != 1)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("unexpected battlefield launch count"));
				return;
			}

			FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
			if (Snapshot.Battalions.IsEmpty() || Snapshot.Battalions[0].Members.Num() < 2 || Snapshot.Inventory.Num() != 1)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("initial fixture does not match acceptance assumptions"));
				return;
			}
			M1FinalAcceptanceSessionId[0] = Snapshot.SessionId.A;
			M1FinalAcceptanceSessionId[1] = Snapshot.SessionId.B;
			M1FinalAcceptanceSessionId[2] = Snapshot.SessionId.C;
			M1FinalAcceptanceSessionId[3] = Snapshot.SessionId.D;
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: started from the main menu"));
			const FGuid BattalionId = Snapshot.Battalions[0].Id;
			const FGuid FirstMemberId = Snapshot.Battalions[0].Members[0].Id;
			const FGuid SecondMemberId = Snapshot.Battalions[0].Members[1].Id;
			const FGuid InitialEquipmentId = Snapshot.Inventory[0].Id;

			const int32 InitialGold = Snapshot.Gold;
			PlayerController->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::R, IE_Pressed, 1.0f));
			Snapshot = MatchSession->GetSnapshot();
			if (Snapshot.Gold != InitialGold - Snapshot.RefreshCost || Snapshot.EquipmentShopOffers.Num() != 3)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("shop refresh key did not refresh and charge exactly once"));
				return;
			}
#if WITH_DEV_AUTOMATION_TESTS
			// Fund this fixture independently of the randomly drawn price combination.
			MatchSession->SetGold(1000);
#endif
			TArray<FGuid> PurchasedEquipmentIds;
			for (const FFieldEquipmentShopOfferSnapshot& Offer : Snapshot.EquipmentShopOffers)
			{
				const int32 BeforePurchase = MatchSession->GetSnapshot().Gold;
				if (!PlayerController->PurchaseEquipmentShopOffer(Offer.Id) || MatchSession->GetSnapshot().Gold != BeforePurchase - Offer.Price)
				{
					FailM1FinalAcceptance(this, PlayerController, TEXT("could not purchase all three equipment offers"));
					return;
				}
				PurchasedEquipmentIds.Add(Offer.Id);
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: shop refresh and purchases passed"));

			if (PurchasedEquipmentIds.Num() != 3 ||
				!MatchSession->EquipEquipmentToMember(BattalionId, FirstMemberId, EFieldEquipmentSlot::PrimarySpecialization, InitialEquipmentId).Succeeded() ||
				!MatchSession->EquipEquipmentToMember(BattalionId, FirstMemberId, EFieldEquipmentSlot::SecondarySpecialization, PurchasedEquipmentIds[0]).Succeeded() ||
				!MatchSession->EquipEquipmentToMember(BattalionId, SecondMemberId, EFieldEquipmentSlot::PrimarySpecialization, PurchasedEquipmentIds[1]).Succeeded() ||
				!MatchSession->EquipEquipmentToMember(BattalionId, SecondMemberId, EFieldEquipmentSlot::SecondarySpecialization, PurchasedEquipmentIds[2]).Succeeded())
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("could not equip both specialization slots"));
				return;
			}
			Snapshot = MatchSession->GetSnapshot();
			if (!Snapshot.Inventory.IsEmpty())
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("equipment inventory was expected to be empty"));
				return;
			}
			const FFieldCommandResult EmptyInventoryReject = MatchSession->EquipEquipmentToMember(BattalionId, FirstMemberId,
				EFieldEquipmentSlot::PrimarySpecialization, FGuid::NewGuid());
			if (EmptyInventoryReject.Code != EFieldCommandCode::EquipmentUnavailable)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("empty-inventory equip was not rejected"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: dual-slot equipment and empty-inventory rejection passed"));

			for (int32 Index = 0; Index < 5; ++Index)
			{
				Snapshot = MatchSession->GetSnapshot();
				if (Snapshot.AvailableMembers.IsEmpty())
				{
					FailM1FinalAcceptance(this, PlayerController, TEXT("fixture ran out of available members during roster fill"));
					return;
				}
				const FGuid MemberId = Snapshot.AvailableMembers[0].Id;
				if (!MatchSession->AddMemberToTransit(BattalionId, MemberId).Succeeded())
				{
					FailM1FinalAcceptance(this, PlayerController, TEXT("could not add a reinforcement to the roster"));
					return;
				}
			}
			Snapshot = MatchSession->GetSnapshot();
			if (Snapshot.Battalions[0].Members.Num() != 3 || Snapshot.AvailableMembers.Num() != 1 || Snapshot.Battalions[0].EnRouteMembers.Num() != 6 ||
				MatchSession->AddMemberToTransit(BattalionId, Snapshot.AvailableMembers[0].Id).Code != EFieldCommandCode::CapacityExceeded)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("full-capacity reinforcement was not rejected"));
				return;
			}
			const FGuid RemovedMemberId = MatchSession->GetSnapshot().Battalions[0].Members[2].Id;
			if (!MatchSession->RemoveMemberFromBattalion(BattalionId, RemovedMemberId).Succeeded())
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("could not remove a member for the roster replacement"));
				return;
			}
			Snapshot = MatchSession->GetSnapshot();
			const FGuid ReplacementMemberId = Snapshot.AvailableMembers[0].Id;
			if (!MatchSession->AddMemberToTransit(BattalionId, ReplacementMemberId).Succeeded() ||
				MatchSession->GetSnapshot().Battalions[0].Members.Num() != 2 ||
				MatchSession->GetSnapshot().Battalions[0].EnRouteMembers.Num() != 7)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("roster replacement did not preserve full capacity"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: roster modification and full-capacity rejection passed"));

			PlayerController->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::R, IE_Pressed, 1.0f));
			Snapshot = MatchSession->GetSnapshot();
#if WITH_DEV_AUTOMATION_TESTS
			if (!Snapshot.EquipmentShopOffers.IsEmpty()) MatchSession->SetGold(Snapshot.EquipmentShopOffers[0].Price);
#endif
			if (Snapshot.EquipmentShopOffers.Num() != 3 ||
				!PlayerController->PurchaseEquipmentShopOffer(Snapshot.EquipmentShopOffers[0].Id))
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("could not spend the remaining balance on an affordable offer"));
				return;
			}
			const FFieldCommandResult InsufficientGoldReject = MatchSession->PurchaseEquipmentShopOffer(Snapshot.EquipmentShopOffers[1].Id);
			if (InsufficientGoldReject.Code != EFieldCommandCode::InsufficientGold || MatchSession->GetSnapshot().Gold != 0)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("insufficient-gold purchase was not rejected without charging"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: insufficient-gold rejection passed"));

			if (!PlayerController->SelectBattalion(BattalionId) || !MatchSession->BeginBattalionTargetSelection(BattalionId).Succeeded() ||
				!PlayerController->SubmitBattalionTargetAtLocation(FVector(1600.0f, -250.0f, 0.0f)) ||
				!MatchSession->SetBattalionOrderDraftTactic(BattalionId, EFieldBattalionTactic::Aggressive).Succeeded() ||
				!MatchSession->CommitBattalionOrderDraft(BattalionId).Succeeded())
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("could not commit the battalion order"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: battalion order committed"));

			const FString EvidenceDirectory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("M1I2/AcceptanceEvidence"));
			IFileManager::Get().MakeDirectory(*EvidenceDirectory, true);
			FScreenshotRequest::RequestScreenshot(FPaths::Combine(EvidenceDirectory, TEXT("Deployment.png")), true, false);
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: deployment screenshot requested"));
            if (!GetUnitModel() || !GetUnitModel()->SetHealth(FirstMemberId, 0.f))
            {
                FailM1FinalAcceptance(this, PlayerController, TEXT("could not initiate recovery"));
                return;
            }
			FTimerHandle ArrivalCheck;
            GetWorld()->GetTimerManager().SetTimer(ArrivalCheck, FTimerDelegate::CreateWeakLambda(this,
                [this, WeakPlayerController = TWeakObjectPtr<AFieldPlayerController>(PlayerController), EvidenceDirectory, FirstMemberId, InitialEquipmentId, Secondary = PurchasedEquipmentIds[0]]
				{
					if (!MatchSession || !WeakPlayerController.IsValid())
					{
						FailM1FinalAcceptance(this, WeakPlayerController.Get(), TEXT("lost match objects before entering spectating"));
						return;
					}
                    const auto Recovered = MatchSession->GetSnapshot();
                    UE_LOG(LogTemp, Display, TEXT("Roster status: present=%d inbound=%d evacuating=%d available=%d"),
                        Recovered.Battalions[0].Members.Num(), Recovered.Battalions[0].EnRouteMembers.Num(), Recovered.EvacuatingMembers.Num(), Recovered.AvailableMembers.Num());
                    const auto* Patient = Recovered.AvailableMembers.FindByPredicate(
                        [FirstMemberId](const auto& M){ return M.Id == FirstMemberId; });
                    if (!Patient || Patient->PrimarySpecialization.Id != InitialEquipmentId ||
                        Patient->SecondarySpecialization.Id != Secondary || Patient->Condition != EFieldUnitCondition::Healthy ||
                        Recovered.Battalions[0].Members.Num() != 8 || !Recovered.Battalions[0].EnRouteMembers.IsEmpty() ||
                        !MatchSession->AddMemberToTransit(Recovered.Battalions[0].Id, FirstMemberId).Succeeded())
                    {
                        FailM1FinalAcceptance(this, WeakPlayerController.Get(), TEXT("hospital or physical arrivals failed"));
                        return;
                    }
                    UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: hospital preserved identity and equipment"));
                    MatchSession->StopClock();
                    if (!MatchSession->ConfigureAndStartClock(GetWorld(), 0.3f, 4.5f, 0.1f) || !MatchSession->Ready() ||
						MatchSession->GetSnapshot().Phase != EFieldMatchPhase::Spectating)
					{
						FailM1FinalAcceptance(this, WeakPlayerController.Get(), TEXT("could not enter the spectating phase"));
						return;
					}
					FScreenshotRequest::RequestScreenshot(FPaths::Combine(EvidenceDirectory, TEXT("Spectating.png")), true, false);
					UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: spectating phase reached and screenshot requested"));
					WaitForM1FinalAcceptanceNextRound(this, WeakPlayerController, 0);
				}), 6.5f, false);
		}));
	}
	else if (!UE_BUILD_SHIPPING && FParse::Param(FCommandLine::Get(), TEXT("M2SingleRoundSmokeTest")))
	{
		const int32 Cycle = ++M2SingleRoundSmokeCycle;
		GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, Cycle]
		{
			AFieldPlayerController* PlayerController = Cast<AFieldPlayerController>(UGameplayStatics::GetPlayerController(this, 0));
			if (!bSingleRoundMode || !MatchSession || !PlayerController)
			{
				FailM2SingleRoundSmoke(this, PlayerController, TEXT("M2 single-round startup mode is not active"));
				return;
			}

			const FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
			if (Snapshot.Battalions.Num() != 2 || Snapshot.Battalions[0].Members.Num() != 6 || Snapshot.Battalions[1].Members.Num() != 6 ||
				Snapshot.Round != 1 || Snapshot.Phase != EFieldMatchPhase::Deployment || !MatchSession->IsSingleRound() || MatchSession->IsMatchComplete() ||
				MatchSession->GetConfiguredDuration(EFieldMatchPhase::Deployment) != 15.0f ||
				MatchSession->GetConfiguredDuration(EFieldMatchPhase::Spectating) != 95.0f ||
				MatchSession->GetConfiguredDuration(EFieldMatchPhase::Settlement) != 10.0f)
			{
				FailM2SingleRoundSmoke(this, PlayerController, TEXT("default M2 setup did not contain two six-person sides and a 15+95+10 budget"));
				return;
			}

			if (Cycle == 1)
			{
				M2SingleRoundCompletionCount = 0;
				UE_LOG(LogTemp, Display, TEXT("M2 single-round smoke: menu started two six-person sides with 15+95+10 budget"));
			}
			else if (Cycle != 2 || Snapshot.SessionId == M2SingleRoundPreviousSessionId)
			{
				FailM2SingleRoundSmoke(this, PlayerController, TEXT("restarted session reused the previous match state"));
				return;
			}

			FString ForceFailure;
			if (!VerifyM2DefaultForces(this, Cycle, ForceFailure))
			{
				FailM2SingleRoundSmoke(this, PlayerController, *ForceFailure);
				return;
			}

			int32 HudCount = 0;
			for (TActorIterator<AFieldHud> It(GetWorld()); It; ++It) ++HudCount;
			int32 ControllerCount = 0;
			for (TActorIterator<AFieldPlayerController> It(GetWorld()); It; ++It) ++ControllerCount;
			int32 BattalionMarkerCount = 0;
			for (TActorIterator<AFieldBattalionMarker> It(GetWorld()); It; ++It) ++BattalionMarkerCount;
			int32 UnitMarkerCount = 0;
			for (TActorIterator<AM2UnitMarker> It(GetWorld()); It; ++It) ++UnitMarkerCount;
			if (HudCount != 1 || ControllerCount != 1 || BattalionMarkerCount != 2 || UnitMarkerCount != 12 || !MatchSession->IsClockRunning())
			{
				FailM2SingleRoundSmoke(this, PlayerController, TEXT("reopened world has duplicate actors or a missing match clock"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M2 single-round smoke: world actors clean; HUDs=%d controllers=%d battalionMarkers=%d unitMarkers=%d"),
                HudCount, ControllerCount, BattalionMarkerCount, UnitMarkerCount);

            const TWeakObjectPtr<AFieldGameMode> WeakGameMode(this);
            const TWeakObjectPtr<AFieldPlayerController> WeakPlayerController(PlayerController);
            WaitForM2SceneBootstrap(WeakGameMode, WeakPlayerController, Cycle, 0,
                [WeakGameMode, WeakPlayerController, Cycle]
                {
                    AFieldGameMode* ActiveGameMode = WeakGameMode.Get();
                    AFieldPlayerController* ActivePlayerController = WeakPlayerController.Get();
                    UFieldMatchSession* ActiveSession = ActiveGameMode ? ActiveGameMode->GetMatchSession() : nullptr;
                    if (!ActiveGameMode || !ActivePlayerController || !ActiveSession)
                    {
                        FailM2SingleRoundSmoke(ActiveGameMode, ActivePlayerController,
                            TEXT("lost match objects after scene validation"));
                        return;
                    }

                    const TWeakObjectPtr<UFieldMatchSession> WeakSession(ActiveSession);
                    ActiveSession->OnChanged().AddLambda([WeakSession]
                    {
                        if (const UFieldMatchSession* ChangedSession = WeakSession.Get())
                        {
                            if (ChangedSession->IsMatchComplete())
                            {
                                ++M2SingleRoundCompletionCount;
                            }
                        }
                    });

                    const FFieldMatchSnapshot CycleSnapshot = ActiveSession->GetSnapshot();
                    UE_LOG(LogTemp, Display, TEXT("M2 smoke cycle %d starts phase=%d remaining=%d worldTime=%.3f"),
                        Cycle, static_cast<int32>(CycleSnapshot.Phase), CycleSnapshot.SecondsRemaining,
                        ActiveGameMode->GetWorld()->GetTimeSeconds());
                    if (Cycle == 1)
                    {
                        ActiveSession->StopClock();
                        if (!ActiveSession->ConfigureAndStartClock(ActiveGameMode->GetWorld(), 0.15f, 0.15f, 0.15f, true))
                        {
                            FailM2SingleRoundSmoke(ActiveGameMode, ActivePlayerController, TEXT("could not start fixture clock"));
                            return;
                        }
                        UM2FixedStepSimulation* ActiveSimulation = ActiveGameMode->GetM2FixedStepSimulation();
                        UUnitModel* ActiveUnitModel = ActiveGameMode->GetUnitModel();
                        AM2SceneService* ActiveScene = ActiveGameMode->GetM2SceneService();
                        AM2SceneTarget* VanguardObjective = nullptr;
                        AM2SceneTarget* OppositionObjective = nullptr;
                        if (ActiveScene)
                        {
                            for (const TObjectPtr<AM2SceneTarget>& Target : ActiveScene->GetTargets())
                            {
                                if (!IsValid(Target)) continue;
                                if (Target->GetTeam() == EM2SceneTeam::Vanguard) VanguardObjective = Target;
                                else if (Target->GetTeam() == EM2SceneTeam::Opposition) OppositionObjective = Target;
                            }
                        }
                        FGuid VanguardMember;
                        FGuid OppositionMember;
                        for (const FGuid& MemberId : ActiveGameMode->GetM2MemberIds())
                        {
                            FUnitSimulationSnapshot Unit;
                            if (!ActiveUnitModel || !ActiveUnitModel->ReadSimulationUnit(MemberId, Unit)) continue;
                            if (Unit.Team == EUnitTeam::Vanguard && !VanguardMember.IsValid()) VanguardMember = MemberId;
                            if (Unit.Team == EUnitTeam::Opposition && !OppositionMember.IsValid()) OppositionMember = MemberId;
                        }
                        if (VanguardObjective && OppositionObjective)
                        {
                            UE_LOG(LogTemp, Display, TEXT("M2 smoke objectives teamV=(%.1f,%.1f,%.1f) teamO=(%.1f,%.1f,%.1f)"),
                                VanguardObjective->GetActorLocation().X, VanguardObjective->GetActorLocation().Y,
                                VanguardObjective->GetActorLocation().Z, OppositionObjective->GetActorLocation().X,
                                OppositionObjective->GetActorLocation().Y, OppositionObjective->GetActorLocation().Z);
                        }
                        for (const FGuid& MemberId : ActiveGameMode->GetM2MemberIds())
                        {
                            FUnitSimulationSnapshot Unit;
                            if (ActiveUnitModel && ActiveUnitModel->ReadSimulationUnit(MemberId, Unit))
                            {
                                UE_LOG(LogTemp, Display, TEXT("M2 smoke initial cycle=%d team=%d member=%s location=(%.1f,%.1f,%.1f)"),
                                    Cycle, static_cast<int32>(Unit.Team), *MemberId.ToString(EGuidFormats::Short),
                                    Unit.Location.X, Unit.Location.Y, Unit.Location.Z);
                            }
                        }
                        if (!ActiveSimulation || !ActiveUnitModel || !VanguardObjective || !OppositionObjective ||
                            !VanguardMember.IsValid() || !OppositionMember.IsValid() ||
                            !ActiveUnitModel->SetUnitLocation(VanguardMember, VanguardObjective->GetActorLocation()) ||
                            !ActiveUnitModel->SetUnitLocation(OppositionMember, OppositionObjective->GetActorLocation()) ||
                            !ActiveSession->Ready())
                        {
                            FailM2SingleRoundSmoke(ActiveGameMode, ActivePlayerController,
                                TEXT("Could not prepare same-step mutual headquarters capture"));
                            return;
                        }
                        ActiveSimulation->AdvanceRenderTime(ActiveSimulation->GetConfiguration().FixedStepSeconds);
                        const FFieldMatchSnapshot RoundSnapshot = ActiveSession->GetSnapshot();
                        const FFieldRoundResultSnapshot& Result = RoundSnapshot.RoundResult;
                        if (!Result.bIsSet || !Result.bSummaryFinalized ||
                            Result.Winner != EFieldRoundWinner::Draw ||
                            Result.EndReason != EFieldRoundEndReason::SimultaneousHeadquartersCapture ||
                            RoundSnapshot.Phase != EFieldMatchPhase::Settlement ||
                            ActiveSimulation->IsRunning())
                        {
                            FailM2SingleRoundSmoke(ActiveGameMode, ActivePlayerController,
                                TEXT("Same-step mutual capture did not settle as a frozen draw"));
                            return;
                        }
                        UE_LOG(LogTemp, Display,
                            TEXT("M2 result smoke: same fixed step captured both headquarters; draw, steps=%d projectiles=%d hits=%d misses=%d"),
                            Result.FixedSteps, Result.Projectiles, Result.DirectHits, Result.DirectMisses);
                    }
                    const double Deadline = ActiveGameMode->GetWorld()->GetTimeSeconds() +
                        ActiveSession->GetConfiguredDuration(EFieldMatchPhase::Deployment) +
                        ActiveSession->GetConfiguredDuration(EFieldMatchPhase::Spectating) +
                        ActiveSession->GetConfiguredDuration(EFieldMatchPhase::Settlement) + 10.0;
                    WaitForM2SingleRoundSmoke(ActiveGameMode, ActivePlayerController, Cycle, Deadline);
                });
	}));
	}
}


UUnitModel* AFieldGameMode::GetUnitModel() const
{
	UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UUnitModel>() : nullptr;
}

UM2FixedStepSimulation* AFieldGameMode::GetM2FixedStepSimulation() const
{
	UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UM2FixedStepSimulation>() : nullptr;
}

AM2SceneService* AFieldGameMode::GetM2SceneService() const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AM2SceneService> It(World); It; ++It)
	{
		return *It;
	}
	return nullptr;
}

UM2NavigationController* AFieldGameMode::GetM2NavigationController() const
{
	UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UM2NavigationController>() : nullptr;
}

UM2LocalPerceptionSubsystem* AFieldGameMode::GetM2LocalPerceptionSubsystem() const
{
	UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UM2LocalPerceptionSubsystem>() : nullptr;
}

UM2TacticalDecisionSubsystem* AFieldGameMode::GetM2TacticalDecisionSubsystem() const
{
	UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UM2TacticalDecisionSubsystem>() : nullptr;
}

UM2CombatSimulationSubsystem* AFieldGameMode::GetM2CombatSimulationSubsystem() const
{
	UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UM2CombatSimulationSubsystem>() : nullptr;
}

UM2MineSimulationSubsystem* AFieldGameMode::GetM2MineSimulationSubsystem() const
{
	UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UM2MineSimulationSubsystem>() : nullptr;
}

UM2TeamCoordinationSubsystem* AFieldGameMode::GetM2TeamCoordinationSubsystem() const
{
	UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UM2TeamCoordinationSubsystem>() : nullptr;
}

UM2UnitStateResolverSubsystem* AFieldGameMode::GetM2UnitStateResolverSubsystem() const
{
	UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UM2UnitStateResolverSubsystem>() : nullptr;
}

UM2SuppressionSimulationSubsystem* AFieldGameMode::GetM2SuppressionSimulationSubsystem() const
{
	UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UM2SuppressionSimulationSubsystem>() : nullptr;
}

bool AFieldGameMode::InitializeM2Forces()
{
	if (!bSingleRoundMode || !MatchSession)
	{
		return false;
	}

	UUnitModel* UnitModel = GetUnitModel();
	if (!UnitModel)
	{
		UE_LOG(LogTemp, Error, TEXT("M2 default forces require the world unit model"));
		return false;
	}
	UnitModel->OnChanged().Remove(M2UnitChangedHandle);
	M2UnitChangedHandle = UnitModel->OnChanged().AddUObject(
		this, &ThisClass::HandleM2UnitChanged);

	const FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
	if (Snapshot.Battalions.Num() != 2 ||
		Snapshot.Battalions[0].Members.Num() != 6 ||
		Snapshot.Battalions[1].Members.Num() != 6)
	{
		UE_LOG(LogTemp, Error, TEXT("M2 default forces require exactly two six-member battalions"));
		return false;
	}
	if (!FMath::IsFinite(M2DefaultForces.MaximumHealth) || M2DefaultForces.MaximumHealth <= 0.f ||
		!FMath::IsFinite(M2DefaultForces.MemberSpacing) || M2DefaultForces.MemberSpacing <= 0.f ||
		!FMath::IsFinite(M2DefaultForces.RankSpacing) || M2DefaultForces.RankSpacing <= 0.f ||
		!FMath::IsFinite(M2DefaultForces.DeploymentMemberSpacing) || M2DefaultForces.DeploymentMemberSpacing <= 0.f ||
		!FMath::IsFinite(M2DefaultForces.DeploymentRankSpacing) || M2DefaultForces.DeploymentRankSpacing <= 0.f)
	{
		UE_LOG(LogTemp, Error, TEXT("M2 default force formation configuration is invalid"));
		return false;
	}

	TArray<FUnitSpawnDefinition> Definitions;
	Definitions.Reserve(12);
	for (int32 SideIndex = 0; SideIndex < Snapshot.Battalions.Num(); ++SideIndex)
	{
		const FFieldBattalionSnapshot& Battalion = Snapshot.Battalions[SideIndex];
		const EUnitTeam Team = SideIndex == 0 ? EUnitTeam::Vanguard : EUnitTeam::Opposition;
		const FUnitEquipmentProfile& Equipment = SideIndex == 0
			? M2DefaultForces.VanguardEquipment : M2DefaultForces.OppositionEquipment;
		const float TowardCenter = Team == EUnitTeam::Vanguard ? 1.f : -1.f;
		FVector FormationOrigin = Battalion.Location;
		if (AM2SceneService* SceneService = GetM2SceneService())
		{
			const EM2SceneTeam SceneTeam = Team == EUnitTeam::Vanguard
				? EM2SceneTeam::Vanguard : EM2SceneTeam::Opposition;
			const AM2SceneSpawnPoint* TeamSpawn = nullptr;
			for (const TObjectPtr<AM2SceneSpawnPoint>& Spawn : SceneService->GetSpawnPoints())
			{
				if (IsValid(Spawn) && Spawn->GetTeam() == SceneTeam)
				{
					TeamSpawn = Spawn;
					break;
				}
			}
			if (TeamSpawn)
			{
				FormationOrigin = TeamSpawn->GetActorLocation();
			}
			else if (GetWorld()->GetMapName().Contains(TEXT("L_M2_Field")))
			{
				UE_LOG(LogTemp, Error, TEXT("M2 field map has no authored spawn for team %d"), static_cast<int32>(SceneTeam));
				return false;
			}
		}

		for (int32 MemberIndex = 0; MemberIndex < Battalion.Members.Num(); ++MemberIndex)
		{
			const int32 Rank = MemberIndex / 2;
			const float Lateral = (MemberIndex % 2 == 0 ? -0.5f : 0.5f) * M2DefaultForces.DeploymentMemberSpacing;
			const FVector FormationOffset(
				-TowardCenter * Rank * M2DefaultForces.DeploymentRankSpacing, Lateral, 60.f);
			FUnitSpawnDefinition Definition;
			Definition.MemberId = Battalion.Members[MemberIndex].Id;
			Definition.BattalionId = Battalion.Id;
			Definition.Team = Team;
			Definition.Location = FormationOrigin + FormationOffset;
			Definition.MaximumHealth = M2DefaultForces.MaximumHealth;
			Definition.Equipment = Equipment;
			Definition.TriggerTags.AddTag(HOMG2GameplayTags::Unit_Infantry);
			Definitions.Add(Definition);
		}
	}

	ClearM2Forces();
	if (!UnitModel->CreateUnits(Definitions, &M2MemberIds))
	{
		UE_LOG(LogTemp, Error, TEXT("M2 default Mass force creation was rejected"));
		ClearM2Forces();
		return false;
	}

	M2UnitMarkers.Reset(Definitions.Num());
	for (const FUnitSpawnDefinition& Definition : Definitions)
	{
		AM2UnitMarker* Marker = GetWorld()->SpawnActor<AM2UnitMarker>();
		if (!Marker)
		{
			UE_LOG(LogTemp, Error, TEXT("M2 default unit marker spawn failed"));
			ClearM2Forces();
			return false;
		}
		const FString TeamTag = Definition.Team == EUnitTeam::Vanguard ? TEXT("V") : TEXT("O");
		const FString ShortId = Definition.MemberId.ToString(EGuidFormats::DigitsWithHyphens).Left(8);
		FText Label = FText::FromString(FString::Printf(TEXT("%s %s"), *TeamTag, *ShortId));
		if (!Marker->Initialize(UnitModel, Definition.MemberId, Definition.BattalionId, Definition.Team, Label))
		{
			Marker->Destroy();
			UE_LOG(LogTemp, Error, TEXT("M2 default unit marker could not bind its Mass entity"));
			ClearM2Forces();
			return false;
		}
		M2UnitMarkers.Add(Marker);
	}

	bool bAllOwnedUnitsExist = M2MemberIds.Num() == Definitions.Num();
	for (const FGuid& MemberId : M2MemberIds)
	{
		bAllOwnedUnitsExist = bAllOwnedUnitsExist && UnitModel->HasUnit(MemberId);
	}
	if (!bAllOwnedUnitsExist || M2UnitMarkers.Num() != Definitions.Num())
	{
		UE_LOG(LogTemp, Error, TEXT("M2 default force count mismatch: owned=%d markers=%d worldTotal=%d"),
			M2MemberIds.Num(), M2UnitMarkers.Num(), UnitModel->GetUnitCount());
		ClearM2Forces();
		return false;
	}
	if (!ConfigureM2FixedStepSimulation())
	{
		UE_LOG(LogTemp, Error, TEXT("M2 fixed-step simulation failed to configure"));
		ClearM2Forces();
		return false;
	}

	if (GetM2SceneService())
	{
		AM2UnitPresentation* Presentation = GetWorld()->SpawnActor<AM2UnitPresentation>();
		if (!Presentation || !Presentation->Initialize(
			UnitModel, GetM2FixedStepSimulation(), GetM2CombatSimulationSubsystem(),
			GetM2UnitStateResolverSubsystem(), GetM2LocalPerceptionSubsystem(), MatchSession, M2UnitMarkers))
		{
			if (Presentation)
			{
				Presentation->Destroy();
			}
			UE_LOG(LogTemp, Error, TEXT("M2 unit presentation failed to initialize on the scene-backed M2 world"));
			ClearM2Forces();
			return false;
		}
		M2UnitPresentation = Presentation;
	}

	UE_LOG(LogTemp, Display, TEXT("M2 default forces initialized: entities=%d unitMarkers=%d vanguard=%d opposition=%d"),
		UnitModel->GetUnitCount(), M2UnitMarkers.Num(), Snapshot.Battalions[0].Members.Num(), Snapshot.Battalions[1].Members.Num());
	bM2ConditionsReady = true;
	SyncM2MemberConditions();
	return true;
}

bool AFieldGameMode::ConfigureM2FixedStepSimulation()
{
	UM2FixedStepSimulation* Simulation = GetM2FixedStepSimulation();
	FM2FixedStepConfiguration FixedStepConfiguration = M2FixedStepConfiguration;
	const bool bRecordFullBattleEvidence = !UE_BUILD_SHIPPING &&
		FParse::Param(FCommandLine::Get(), TEXT("M2RecordBattleFrames"));
	if (bRecordFullBattleEvidence)
	{
		FixedStepConfiguration.DiagnosticRingCapacity = 2048;
	}
	if (!Simulation || !Simulation->Configure(FixedStepConfiguration))
	{
		return false;
	}

	// Local perception, utility decisions, and navigation only bind for the real M2 field.
	Simulation->ClearNavigationController();
	Simulation->SetLocalObservationSubsystem(nullptr);
	Simulation->ClearTacticalDecisionSubsystem();
	Simulation->ClearCoordinationSubsystem();
	Simulation->ClearCombatSimulationSubsystem();
	Simulation->ClearMineSimulationSubsystem();
	Simulation->ClearUnitStateResolverSubsystem();
		Simulation->ClearSuppressionSimulationSubsystem();
	UM2TacticalDecisionSubsystem* TacticalDecision = GetM2TacticalDecisionSubsystem();
	FM2TacticalConfiguration TacticalConfiguration;
	TacticalConfiguration.OrderArrivalTolerance = M2NavigationConfiguration.ArrivalTolerance;
	TacticalConfiguration.OrderFormationSpacingUU = M2DefaultForces.MemberSpacing;
	TacticalConfiguration.SquadCohesionRadiusUU = M2NavigationConfiguration.SquadCohesionRadiusUU;
	TacticalConfiguration.EnemyFrontlineStandoffUU = M2NavigationConfiguration.EnemyFrontlineStandoffUU;
	if (bRecordFullBattleEvidence)
	{
		TacticalConfiguration.DecisionRingCapacity = 24576;
	}
	if (!TacticalDecision || !TacticalDecision->Configure(TacticalConfiguration))
	{
		UE_LOG(LogTemp, Error, TEXT("M2 tactical decision subsystem failed to configure"));
		return false;
	}
	UM2TeamCoordinationSubsystem* Coordination = GetM2TeamCoordinationSubsystem();
	FM2TeamCoordinationConfiguration CoordinationConfiguration = M2TeamCoordinationConfiguration;
	if (bRecordFullBattleEvidence)
	{
		CoordinationConfiguration.EventRingCapacity = 24576;
	}
	if (!Coordination || !Coordination->Configure(CoordinationConfiguration))
	{
		UE_LOG(LogTemp, Error, TEXT("M2 team coordination subsystem failed to configure"));
		return false;
	}
	Simulation->SetTacticalDecisionSubsystem(TacticalDecision);
	Simulation->SetCoordinationSubsystem(Coordination);
	UM2UnitStateResolverSubsystem* UnitStateResolver = GetM2UnitStateResolverSubsystem();
	FString ResolverDiagnostic;
	if (!UnitStateResolver || !UnitStateResolver->Configure(
		M2UnitStateResolverConfiguration, &ResolverDiagnostic))
	{
		UE_LOG(LogTemp, Error, TEXT("M2 unit-state resolver failed to configure: %s"), *ResolverDiagnostic);
		return false;
	}
	Simulation->SetUnitStateResolverSubsystem(UnitStateResolver);
	SyncM2BattalionOrders(MatchSession ? MatchSession->GetSnapshot() : FFieldMatchSnapshot{});
	if (AM2SceneService* SceneService = GetM2SceneService())
	{
		if (UM2LocalPerceptionSubsystem* Perception = GetM2LocalPerceptionSubsystem();
			Perception && Perception->Configure(SceneService))
		{
			Simulation->SetLocalObservationSubsystem(Perception);
		}
		else
		{
			UE_LOG(LogTemp, Error, TEXT("M2 local perception failed to configure on a scene-backed world"));
			return false;
		}
		UM2SuppressionSimulationSubsystem* Suppression = GetM2SuppressionSimulationSubsystem();
		FString SuppressionDiagnostic;
		FM2SuppressionConfiguration SuppressionConfiguration = M2SuppressionConfiguration;
		if (bRecordFullBattleEvidence)
		{
			SuppressionConfiguration.EventRingCapacity = 24576;
		}
		if (!Suppression || !Suppression->Configure(SuppressionConfiguration, &SuppressionDiagnostic))
		{
			UE_LOG(LogTemp, Error, TEXT("M2 suppression simulation failed to configure on a scene-backed world: %s"),
				*SuppressionDiagnostic);
			return false;
		}
		Simulation->SetSuppressionSimulationSubsystem(Suppression);
		SceneService->RefreshScene();
		UM2CombatSimulationSubsystem* Combat = GetM2CombatSimulationSubsystem();
		FString CombatDiagnostic;
		if (!Combat || !Combat->Configure(SceneService, M2CombatSimulationConfiguration, &CombatDiagnostic))
		{
			UE_LOG(LogTemp, Error, TEXT("M2 combat simulation failed to configure on a scene-backed world: %s"),
				*CombatDiagnostic);
			return false;
		}
		Simulation->SetCombatSimulationSubsystem(Combat);
		UM2MineSimulationSubsystem* MineSimulation = GetM2MineSimulationSubsystem();
		FString MineDiagnostic;
		if (!MineSimulation || !MineSimulation->Configure(
			SceneService, Combat, M2MineSimulationConfiguration, &MineDiagnostic))
		{
			UE_LOG(LogTemp, Error, TEXT("M2 mine simulation failed to configure on a scene-backed world: %s"),
				*MineDiagnostic);
			return false;
		}
		Simulation->SetMineSimulationSubsystem(MineSimulation);
		// Keep several meters between autonomous infantry once field navigation is active.
		if (!GIsAutomationTesting) M2NavigationConfiguration.SeparationPadding = 250.f;
		if (UM2NavigationController* NavigationController = GetM2NavigationController();
			NavigationController && NavigationController->Configure(
				SceneService, M2NavigationConfiguration, M2FixedStepConfiguration.FixedStepSeconds))
		{
			Simulation->SetNavigationController(NavigationController);
			UE_LOG(LogTemp, Display, TEXT("M2 navigation bound: speed=%.1f radius=%.1f stall=%d blocked=%d"),
				M2NavigationConfiguration.MaxSpeedUUPerSecond, M2NavigationConfiguration.AgentRadius,
				M2NavigationConfiguration.StallReplanSteps, M2NavigationConfiguration.BlockedReplanSteps);
		}
		else
		{
			UE_LOG(LogTemp, Error, TEXT("M2 navigation controller failed to configure on a scene-backed M2 world"));
			return false;
		}
        if (!M2FixedStepCompletedHandle.IsValid())
        {
            M2FixedStepCompletedHandle = Simulation->OnFixedStepCompleted().AddUObject(
                this, &ThisClass::HandleM2FixedStepCompleted);
        }
	}
	for (const TObjectPtr<AM2UnitMarker>& Marker : M2UnitMarkers)
	{
		if (IsValid(Marker))
		{
			Marker->BindFixedStepSimulation(Simulation);
		}
	}
	UE_LOG(LogTemp, Display, TEXT("M2 fixed-step prepared (stopped outside Spectating): seed=%d step=%.3f units=%d"),
		M2FixedStepConfiguration.Seed, M2FixedStepConfiguration.FixedStepSeconds, M2MemberIds.Num());
	return true;
}

bool AFieldGameMode::StartM2FixedStepSimulation()
{
	UM2FixedStepSimulation* Simulation = GetM2FixedStepSimulation();
	if (!Simulation || !MatchSession || MatchSession->GetSnapshot().Phase != EFieldMatchPhase::Spectating)
	{
		return false;
	}
	if (Simulation->IsRunning())
	{
		return true;
	}
	SyncM2BattalionOrders(MatchSession->GetSnapshot());
	if (!Simulation->StartSimulation(M2MemberIds, static_cast<uint32>(M2FixedStepConfiguration.Seed)))
	{
		return false;
	}
	if (M2UnitPresentation)
	{
		M2UnitPresentation->ActivateRound();
	}
#if !UE_BUILD_SHIPPING
	if (FParse::Param(FCommandLine::Get(), TEXT("M2SingleRoundSmokeTest")) && M2SingleRoundSmokeCycle == 2)
	{
		// Capture the normal present. A UI screenshot forces a second Slate draw.
		if (FParse::Param(FCommandLine::Get(), TEXT("M2RecordBattleFrames")) && !GUsingNullRHI && GetWorld()->GetGameViewport())
		{
			const auto Widget = GetWorld()->GetGameViewport()->GetGameViewportWidget();
			const auto View = Widget ? Widget->GetViewportInterface().Pin() : nullptr;
			if (View && View.Get() == GetWorld()->GetGameViewport()->GetGameViewport())
			{
				BattleFrameDirectory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("M2E0Frames"),
					FString::Printf(TEXT("seed%d/Run_%lld"), Simulation->GetConfiguration().Seed, FDateTime::UtcNow().GetTicks()));
				IFileManager::Get().MakeDirectory(*BattleFrameDirectory, true);
				BattleGrabber = MakeShared<FFrameGrabber>(StaticCastSharedRef<FSceneViewport>(View.ToSharedRef()), View->GetSize());
				BattleGrabber->StartCapturingFrames();
			}
		}
		FrameIntervals.Reset();
		LastFrameTime = FPlatformTime::Seconds();
		FrameSampleHandle = FCoreDelegates::OnEndFrame.AddWeakLambda(this, [this]()
		{
			const double Now = FPlatformTime::Seconds();
			FrameIntervals.Add((Now - LastFrameTime) * 1000.);
			LastFrameTime = Now;
			if (BattleGrabber)
			{
				DrainBattleFrames();
			}
		});
	}
#endif
	UE_LOG(LogTemp, Display, TEXT("M2 fixed-step started for Spectating: seed=%d step=%.3f units=%d"),
		M2FixedStepConfiguration.Seed, M2FixedStepConfiguration.FixedStepSeconds, M2MemberIds.Num());
	return true;
}

void AFieldGameMode::ClearM2Forces()
{
    M2MaxConcurrentCoverUsers = 0;
    M2MaxConcurrentPeekUsers = 0;
    M2MaxDistinctCoverClaims = 0;
    M2MaxDuplicateCoverClaims = 0;
    M2MinimumObservedAllySpacing = TNumericLimits<float>::Max();
    M2SpacingViolationSteps = 0;
    M2MaxVisibleContactsPerStep = 0;
    M2MinimumEnemyDistance = TNumericLimits<float>::Max();
    M2UniqueCoverParticipants.Reset();
    M2UniquePeekParticipants.Reset();
    if (UM2FixedStepSimulation* Simulation = GetM2FixedStepSimulation();
        Simulation && M2FixedStepCompletedHandle.IsValid())
    {
        Simulation->OnFixedStepCompleted().Remove(M2FixedStepCompletedHandle);
    }
    M2FixedStepCompletedHandle.Reset();
	bM2ConditionsReady = false;
	bM2FullMapDebugEnabled = false;
	if (IsValid(M2UnitPresentation))
	{
		M2UnitPresentation->Shutdown();
		M2UnitPresentation->Destroy();
	}
	M2UnitPresentation = nullptr;
	if (AM2SceneService* SceneService = GetM2SceneService())
	{
		for (const FGuid& WireId : MaterializedM2WireIds)
		{
			SceneService->RemoveWire(WireId, true);
		}
		for (const FGuid& MineId : MaterializedM2MineIds)
		{
			SceneService->RemoveMine(MineId, true);
		}
	}
	MaterializedM2WireIds.Reset();
	MaterializedM2MineIds.Reset();
	MaterializedM2SkillSessionId.Invalidate();
	MaterializedM2SkillRound = 0;
	MaterializedM2SkillPreviewCount = 0;
	bMaterializedM2InDeployment = false;
	if (UM2FixedStepSimulation* Simulation = GetM2FixedStepSimulation())
	{
		Simulation->ClearNavigationController();
		Simulation->SetLocalObservationSubsystem(nullptr);
		Simulation->ClearTacticalDecisionSubsystem();
		Simulation->ClearCombatSimulationSubsystem();
		Simulation->ClearMineSimulationSubsystem();
		Simulation->ClearUnitStateResolverSubsystem();
		Simulation->ClearSuppressionSimulationSubsystem();
	}
	if (UM2SuppressionSimulationSubsystem* Suppression = GetM2SuppressionSimulationSubsystem())
	{
		Suppression->ResetRun();
	}
	if (UM2TacticalDecisionSubsystem* TacticalDecision = GetM2TacticalDecisionSubsystem())
	{
		TacticalDecision->ResetRun();
		TacticalDecision->ClearBattalionOrders();
	}
	if (UM2LocalPerceptionSubsystem* Perception = GetM2LocalPerceptionSubsystem())
	{
		Perception->ResetObservations();
	}
	if (UM2CombatSimulationSubsystem* Combat = GetM2CombatSimulationSubsystem())
	{
		Combat->ResetRun();
	}
	if (UM2MineSimulationSubsystem* MineSimulation = GetM2MineSimulationSubsystem())
	{
		MineSimulation->ResetRun();
	}
	if (UM2UnitStateResolverSubsystem* UnitStateResolver = GetM2UnitStateResolverSubsystem())
	{
		UnitStateResolver->ResetRun();
	}
	if (UM2NavigationController* NavigationController = GetM2NavigationController())
	{
		NavigationController->ResetRun();
	}
	if (UM2FixedStepSimulation* Simulation = GetM2FixedStepSimulation(); Simulation && Simulation->IsRunning())
	{
		Simulation->FreezeSimulation(EM2SimulationEndReason::WorldTeardown);
	}

	for (const TObjectPtr<AM2UnitMarker>& Marker : M2UnitMarkers)
	{
		if (IsValid(Marker))
		{
			Marker->Destroy();
		}
	}
	M2UnitMarkers.Reset();

	UUnitModel* UnitModel = GetUnitModel();
	if (!UnitModel)
	{
		M2MemberIds.Reset();
		return;
	}

	TArray<FGuid> RemainingIds;
	for (const FGuid& MemberId : M2MemberIds)
	{
		if (!UnitModel->DestroyUnit(MemberId) && UnitModel->HasUnit(MemberId))
		{
			RemainingIds.Add(MemberId);
		}
	}
	if (!RemainingIds.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("M2 force cleanup deferred for %d Mass entities"), RemainingIds.Num());
	}
	M2MemberIds = MoveTemp(RemainingIds);
}

void AFieldGameMode::SetSelectedBattalionMarker(const FGuid& BattalionId)
{
	for (TActorIterator<AFieldBattalionMarker> It(GetWorld()); It; ++It)
	{
		It->SetSelected(BattalionId.IsValid() && It->GetBattalionId() == BattalionId);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
bool AFieldGameMode::InitializeM2ForcesForTest(TOptional<uint32> ReplayGeneration)
{
	if (!MatchSession)
	{
		MatchSession = NewObject<UFieldMatchSession>(this);
		MatchChangedHandle = MatchSession->OnChanged().AddUObject(this, &ThisClass::HandleMatchChanged);
	}
	MatchSession->ResetFixtureForTest(true, ReplayGeneration);
	bSingleRoundMode = true;
	if (!MatchSession->ConfigureAndStartClock(GetWorld(), 15.f, 95.f, 10.f, true))
	{
		UE_LOG(LogTemp, Error, TEXT("M2 test helper failed to configure the single-round match clock"));
		return false;
	}
	return InitializeM2Forces();
}
void AFieldGameMode::ClearM2ForcesForTest()
{
	ClearM2Forces();
}
#endif

void AFieldGameMode::HandleM2UnitChanged(FGuid MemberId)
{
	if (!MatchSession || (!RosterEntities.Contains(MemberId) &&
        (!bM2ConditionsReady || !M2MemberIds.Contains(MemberId)))) return;
	UUnitModel* UnitModel = GetUnitModel();
	FUnitSnapshot Snapshot;
	if (!UnitModel || !UnitModel->ReadUnit(MemberId, Snapshot)) return;

	TArray<FFieldMemberConditionUpdate> Updates;
	FFieldMemberConditionUpdate& Update = Updates.AddDefaulted_GetRef();
	Update.MemberId = MemberId;
	Update.Condition = ToFieldCondition(Snapshot.Condition);
	MatchSession->ApplyAuthoritativeMemberConditions(Updates);
}

void AFieldGameMode::SyncM2MemberConditions()
{
	if (!bM2ConditionsReady || !MatchSession) return;
	UUnitModel* UnitModel = GetUnitModel();
	if (!UnitModel) return;

	TArray<FFieldMemberConditionUpdate> Updates;
	Updates.Reserve(M2MemberIds.Num());
	for (const FGuid& MemberId : M2MemberIds)
	{
		FUnitSnapshot Snapshot;
		if (!UnitModel->ReadUnit(MemberId, Snapshot)) continue;
		FFieldMemberConditionUpdate& Update = Updates.AddDefaulted_GetRef();
		Update.MemberId = MemberId;
		Update.Condition = ToFieldCondition(Snapshot.Condition);
	}
	if (!Updates.IsEmpty()) MatchSession->ApplyAuthoritativeMemberConditions(Updates);
}

void AFieldGameMode::SyncM2BattalionOrders(const FFieldMatchSnapshot& Snapshot)
{
	if (UM2TacticalDecisionSubsystem* TacticalDecision = GetM2TacticalDecisionSubsystem())
	{
		// This is the M1 -> M2 anti-corruption boundary. M2 never sees EFieldBattalionOrderSnapshot.
		TArray<FM2BattalionOrder> MappedOrders;
		MappedOrders.Reserve(Snapshot.CommittedBattalionOrders.Num());
		for (const FFieldBattalionOrderSnapshot& Source : Snapshot.CommittedBattalionOrders)
		{
			FM2BattalionOrder& Order = MappedOrders.AddDefaulted_GetRef();
			Order.BattalionId = Source.BattalionId;
			Order.TargetLocation = Source.TargetLocation;
			Order.Type = Source.Type == EFieldBattalionOrderType::Attack
				? EM2BattalionOrderType::Attack : EM2BattalionOrderType::Defend;
			Order.Tactic = Source.Tactic == EFieldBattalionTactic::Aggressive
				? EM2TacticalPreference::Aggressive : EM2TacticalPreference::Conservative;
		}

		// A single-round spectator match must start with playable orders. Preserve any
		// player-committed order and give each uncommanded side a conservative route
		// toward its authored objective so local tactical choices can use cover.
		if (bSingleRoundMode && !GIsAutomationTesting)
		{
			if (const AM2SceneService* SceneService = GetM2SceneService())
			{
				for (int32 SideIndex = 0; SideIndex < Snapshot.Battalions.Num(); ++SideIndex)
				{
					const FFieldBattalionSnapshot& Battalion = Snapshot.Battalions[SideIndex];
					if (MappedOrders.ContainsByPredicate([&Battalion](const FM2BattalionOrder& Existing)
						{ return Existing.BattalionId == Battalion.Id; }))
					{
						continue;
					}
					const EM2SceneTeam Team = SideIndex == 0 ? EM2SceneTeam::Vanguard : EM2SceneTeam::Opposition;
					const AM2SceneTarget* Objective = nullptr;
					for (const TObjectPtr<AM2SceneTarget>& Target : SceneService->GetTargets())
					{
						if (IsValid(Target) && Target->GetTeam() == Team)
						{
							Objective = Target;
							break;
						}
					}
					if (!Objective) continue;
					FM2BattalionOrder& DefaultOrder = MappedOrders.AddDefaulted_GetRef();
					DefaultOrder.BattalionId = Battalion.Id;
					DefaultOrder.TargetLocation = Objective->GetActorLocation();
					DefaultOrder.Type = EM2BattalionOrderType::Attack;
					DefaultOrder.Tactic = EM2TacticalPreference::Conservative;
					DefaultOrder.bUseFormationLanes = true;
				}
			}
		}
		FString Diagnostic;
		if (!TacticalDecision->SetBattalionOrders(MappedOrders, &Diagnostic))
		{
			UE_LOG(LogTemp, Error, TEXT("M2 battalion order mapping rejected: %s"), *Diagnostic);
		}
	}
}

FFieldRoundResultSnapshot AFieldGameMode::BuildM2RoundSummary() const
{
    FFieldRoundResultSnapshot Summary;
    if (const UM2FixedStepSimulation* Simulation = GetM2FixedStepSimulation())
    {
        Summary.FixedSteps = Simulation->GetStepIndex();
    }
    if (const UM2CombatSimulationSubsystem* Combat = GetM2CombatSimulationSubsystem())
    {
        Summary.Projectiles = Combat->GetProjectileEvents().Num();
        for (const FM2CombatProjectileEvent& Event : Combat->GetProjectileEvents())
        {
            if (Event.WeaponKind == EUnitEquipmentKind::DirectFire)
            {
                Summary.DirectHits += Event.Outcome == EM2CombatOutcome::Hit ? 1 : 0;
                Summary.DirectMisses += Event.Outcome == EM2CombatOutcome::Missed ? 1 : 0;
            }
        }
    }
    const UUnitModel* UnitModel = GetUnitModel();
    if (UnitModel)
    {
        for (const FGuid& MemberId : M2MemberIds)
        {
            FUnitSimulationSnapshot Unit;
            if (!UnitModel->ReadSimulationUnit(MemberId, Unit)) continue;
            const bool bAlive = Unit.CurrentHealth > 0.f;
            if (Unit.Team == EUnitTeam::Vanguard)
            {
                Summary.VanguardSurvivors += bAlive ? 1 : 0;
                Summary.VanguardIncapacitated += bAlive ? 0 : 1;
            }
            else if (Unit.Team == EUnitTeam::Opposition)
            {
                Summary.OppositionSurvivors += bAlive ? 1 : 0;
                Summary.OppositionIncapacitated += bAlive ? 0 : 1;
            }
        }
    }
    if (const AM2SceneService* SceneService = GetM2SceneService())
    {
        for (const EM2SceneTeam Team : {EM2SceneTeam::Vanguard, EM2SceneTeam::Opposition})
        {
            const AM2SceneSpawnPoint* Spawn = nullptr;
            const AM2SceneTarget* Objective = nullptr;
            for (const TObjectPtr<AM2SceneSpawnPoint>& Candidate : SceneService->GetSpawnPoints())
            {
                if (IsValid(Candidate) && Candidate->GetTeam() == Team) { Spawn = Candidate; break; }
            }
            for (const TObjectPtr<AM2SceneTarget>& Candidate : SceneService->GetTargets())
            {
                if (IsValid(Candidate) && Candidate->GetTeam() == Team) { Objective = Candidate; break; }
            }
            if (!Spawn || !Objective) continue;
            const float InitialDistance = FVector::Dist2D(Spawn->GetActorLocation(), Objective->GetActorLocation());
            float CurrentDistance = 0.f;
            int32 TeamMembers = 0;
            for (const FGuid& MemberId : M2MemberIds)
            {
                FUnitSimulationSnapshot Unit;
                if (!UnitModel || !UnitModel->ReadSimulationUnit(MemberId, Unit) || Unit.CurrentHealth <= 0.f) continue;
                const bool bTeamMember = Team == EM2SceneTeam::Vanguard
                    ? Unit.Team == EUnitTeam::Vanguard : Unit.Team == EUnitTeam::Opposition;
                if (!bTeamMember) continue;
                CurrentDistance += FVector::Dist2D(Unit.Location, Objective->GetActorLocation());
                ++TeamMembers;
            }
            const float Progress = TeamMembers > 0 ? InitialDistance - CurrentDistance / TeamMembers : 0.f;
            if (Team == EM2SceneTeam::Vanguard) Summary.VanguardOrderProgressUU = Progress;
            else Summary.OppositionOrderProgressUU = Progress;
        }
    }
    return Summary;
}

void AFieldGameMode::SampleM2Control()
{
    const UUnitModel* Model = GetUnitModel();
    if (!Model || !MatchSession) return;
    TArray<FVector> Allies, Rivals;
    for (const FGuid& Id : M2MemberIds)
    {
        FUnitSimulationSnapshot Unit;
        if (!Model->CanParticipateInObjectiveContest(Id) || !Model->ReadSimulationUnit(Id, Unit)) continue;
        if (Unit.Team == EUnitTeam::Vanguard) Allies.Add(Unit.Location);
        if (Unit.Team == EUnitTeam::Opposition) Rivals.Add(Unit.Location);
    }
    MatchSession->SampleControl(Allies, Rivals);
}

void AFieldGameMode::HandleM2FixedStepCompleted()
{
    if (!bSingleRoundMode || !bM2RoundResolutionEnabled || !MatchSession || MatchSession->HasRoundResult() ||
        MatchSession->GetSnapshot().Phase != EFieldMatchPhase::Spectating)
    {
        return;
    }
    const UM2FixedStepSimulation* FixedStepSimulation = GetM2FixedStepSimulation();
    if (FixedStepSimulation && FixedStepSimulation->GetStepIndex() % 10 == 0) SampleM2Control();
    if (MatchSession->IsSimulationTimedSpectating() && FixedStepSimulation)
    {
        const float StepSeconds = FixedStepSimulation->GetConfiguration().FixedStepSeconds;
        const int32 RoundStepBudget = FMath::RoundToInt(
            MatchSession->GetConfiguredDuration(EFieldMatchPhase::Spectating) / StepSeconds);
        const int32 RemainingSteps = FMath::Max(0, RoundStepBudget - FixedStepSimulation->GetStepIndex());
        MatchSession->UpdateSimulationTimedSpectatingClock(RemainingSteps, StepSeconds);
        if (RemainingSteps == 0)
        {
            const FFieldRoundResultSnapshot Summary = BuildM2RoundSummary();
            if (!MatchSession->SetRoundResult(EFieldRoundWinner::Draw, EFieldRoundEndReason::TimeLimit, Summary))
            {
                UE_LOG(LogTemp, Error, TEXT("M2 fixed-step time limit could not be committed at step %d"),
                    FixedStepSimulation->GetStepIndex());
            }
            return;
        }
    }
    if (BattleGrabber)
    {
        if (const UM2FixedStepSimulation* Simulation = GetM2FixedStepSimulation();
            Simulation && Simulation->GetStepIndex() % 2 == 0)
        {
            PendingBattleStep = Simulation->GetStepIndex();
        }
    }
    const UUnitModel* UnitModel = GetUnitModel();
    AM2SceneService* SceneService = GetM2SceneService();
    if (!UnitModel || !SceneService || !FMath::IsFinite(M2HeadquartersCaptureRadiusUU) ||
        M2HeadquartersCaptureRadiusUU <= 0.f)
    {
        return;
    }

    TArray<FUnitSimulationSnapshot> FormationSamples;
    TSet<FGuid> DistinctCoverClaims;
    TMap<FGuid, int32> VanguardCoverClaimCounts;
    TMap<FGuid, int32> OppositionCoverClaimCounts;
    int32 CoverUsers = 0;
    int32 PeekUsers = 0;
    UM2TacticalDecisionSubsystem* TacticalTelemetry = GetM2TacticalDecisionSubsystem();
    for (const FGuid& MemberId : M2MemberIds)
    {
        FUnitSimulationSnapshot Unit;
        if (UnitModel->ReadSimulationUnit(MemberId, Unit) && Unit.CurrentHealth > 0.f)
        {
            FormationSamples.Add(Unit);
        }
        const FM2TacticalActionDecision* Decision = TacticalTelemetry ? TacticalTelemetry->GetDecision(MemberId) : nullptr;
        if (!Decision || !Decision->bValid) continue;
        if (Decision->Action == EM2LocalCandidateKind::SeekCover ||
            Decision->Action == EM2LocalCandidateKind::PeekFromCover)
        {
            ++CoverUsers;
            M2UniqueCoverParticipants.Add(MemberId);
            if (Decision->CoverId.IsValid())
            {
                DistinctCoverClaims.Add(Decision->CoverId);
                TMap<FGuid, int32>& TeamClaims = Unit.Team == EUnitTeam::Vanguard
                    ? VanguardCoverClaimCounts : OppositionCoverClaimCounts;
                ++TeamClaims.FindOrAdd(Decision->CoverId);
            }
        }
        if (Decision->Action == EM2LocalCandidateKind::PeekFromCover)
        {
            ++PeekUsers;
            M2UniquePeekParticipants.Add(MemberId);
        }
    }
    int32 DuplicateClaims = 0;
    for (const TPair<FGuid, int32>& Claim : VanguardCoverClaimCounts)
    {
        DuplicateClaims += FMath::Max(0, Claim.Value - 1);
    }
    for (const TPair<FGuid, int32>& Claim : OppositionCoverClaimCounts)
    {
        DuplicateClaims += FMath::Max(0, Claim.Value - 1);
    }
    M2MaxConcurrentCoverUsers = FMath::Max(M2MaxConcurrentCoverUsers, CoverUsers);
    M2MaxConcurrentPeekUsers = FMath::Max(M2MaxConcurrentPeekUsers, PeekUsers);
    M2MaxDistinctCoverClaims = FMath::Max(M2MaxDistinctCoverClaims, DistinctCoverClaims.Num());
    M2MaxDuplicateCoverClaims = FMath::Max(M2MaxDuplicateCoverClaims, DuplicateClaims);
    int32 VisibleContactsThisStep = 0;
    if (const UM2LocalPerceptionSubsystem* Perception = GetM2LocalPerceptionSubsystem())
    {
        for (const TPair<FGuid, FM2LocalUnitObservation>& Pair : Perception->GetObservations())
        {
            VisibleContactsThisStep += Pair.Value.VisibleEnemies.Num();
            for (const FM2LocalEnemyObservation& Enemy : Pair.Value.EnemyObservations)
            {
                M2MinimumEnemyDistance = FMath::Min(M2MinimumEnemyDistance, Enemy.Member.Distance);
            }
        }
    }
    M2MaxVisibleContactsPerStep = FMath::Max(M2MaxVisibleContactsPerStep, VisibleContactsThisStep);
    float StepMinimumSpacing = TNumericLimits<float>::Max();
    const float RequiredSpacing = M2NavigationConfiguration.AgentRadius * 2.f +
        M2NavigationConfiguration.SeparationPadding;
    for (int32 Left = 0; Left < FormationSamples.Num(); ++Left)
    {
        for (int32 Right = Left + 1; Right < FormationSamples.Num(); ++Right)
        {
            if (FormationSamples[Left].Team != FormationSamples[Right].Team) continue;
            StepMinimumSpacing = FMath::Min(StepMinimumSpacing, FVector::Dist2D(
                FormationSamples[Left].Location, FormationSamples[Right].Location));
        }
    }
    if (FMath::IsFinite(StepMinimumSpacing))
    {
        M2MinimumObservedAllySpacing = FMath::Min(M2MinimumObservedAllySpacing, StepMinimumSpacing);
        M2SpacingViolationSteps += StepMinimumSpacing + KINDA_SMALL_NUMBER < RequiredSpacing ? 1 : 0;
    }

    // A scene target is tagged with the team assigned to reach it, as in scene reachability.
    bool bVanguardCapturedOppositionHQ = false;
    bool bOppositionCapturedVanguardHQ = false;
    TArray<FString> CaptureDiagnostics;
    for (const TObjectPtr<AM2SceneTarget>& Target : SceneService->GetTargets())
    {
        if (!IsValid(Target)) continue;
        for (const FGuid& MemberId : M2MemberIds)
        {
            FUnitSimulationSnapshot Unit;
            if (!UnitModel->ReadSimulationUnit(MemberId, Unit) || Unit.CurrentHealth <= 0.f) continue;
            if (FVector::DistSquared2D(Unit.Location, Target->GetActorLocation()) >
                FMath::Square(M2HeadquartersCaptureRadiusUU))
            {
                continue;
            }
            if (Target->GetTeam() == EM2SceneTeam::Vanguard && Unit.Team == EUnitTeam::Vanguard)
            {
                bVanguardCapturedOppositionHQ = true;
                CaptureDiagnostics.Add(FString::Printf(TEXT("vanguard member=%s at=(%.1f,%.1f) reached vanguard objective=(%.1f,%.1f)"),
                    *MemberId.ToString(EGuidFormats::Short), Unit.Location.X, Unit.Location.Y,
                    Target->GetActorLocation().X, Target->GetActorLocation().Y));
            }
            else if (Target->GetTeam() == EM2SceneTeam::Opposition && Unit.Team == EUnitTeam::Opposition)
            {
                bOppositionCapturedVanguardHQ = true;
                CaptureDiagnostics.Add(FString::Printf(TEXT("opposition member=%s at=(%.1f,%.1f) reached opposition objective=(%.1f,%.1f)"),
                    *MemberId.ToString(EGuidFormats::Short), Unit.Location.X, Unit.Location.Y,
                    Target->GetActorLocation().X, Target->GetActorLocation().Y));
            }
        }
    }

    int32 VanguardSurvivors = 0;
    int32 OppositionSurvivors = 0;
    for (const FGuid& MemberId : M2MemberIds)
    {
        FUnitSimulationSnapshot Unit;
        if (!UnitModel->ReadSimulationUnit(MemberId, Unit) || Unit.CurrentHealth <= 0.f) continue;
        if (Unit.Team == EUnitTeam::Vanguard) ++VanguardSurvivors;
        else if (Unit.Team == EUnitTeam::Opposition) ++OppositionSurvivors;
    }

    EFieldRoundWinner Winner = EFieldRoundWinner::None;
    EFieldRoundEndReason Reason = EFieldRoundEndReason::None;
    if (bVanguardCapturedOppositionHQ && bOppositionCapturedVanguardHQ)
    {
        Winner = EFieldRoundWinner::Draw;
        Reason = EFieldRoundEndReason::SimultaneousHeadquartersCapture;
    }
    else if (bVanguardCapturedOppositionHQ)
    {
        Winner = EFieldRoundWinner::Vanguard;
        Reason = EFieldRoundEndReason::HeadquartersCaptured;
    }
    else if (bOppositionCapturedVanguardHQ)
    {
        Winner = EFieldRoundWinner::Opposition;
        Reason = EFieldRoundEndReason::HeadquartersCaptured;
    }
    else if (VanguardSurvivors == 0 && OppositionSurvivors == 0)
    {
        Winner = EFieldRoundWinner::Draw;
        Reason = EFieldRoundEndReason::MutualIncapacitation;
    }
    else if (VanguardSurvivors == 0)
    {
        Winner = EFieldRoundWinner::Opposition;
        Reason = EFieldRoundEndReason::AllMembersIncapacitated;
    }
    else if (OppositionSurvivors == 0)
    {
        Winner = EFieldRoundWinner::Vanguard;
        Reason = EFieldRoundEndReason::AllMembersIncapacitated;
    }
    else
    {
        return;
    }

    const FFieldRoundResultSnapshot Summary = BuildM2RoundSummary();
    int32 HoldDecisions = 0;
    int32 AdvanceDecisions = 0;
    int32 CoverDecisions = 0;
    int32 DisengageDecisions = 0;
    int32 AreaShots = 0;
    int32 AreaResolved = 0;
    int32 AreaAffectedTargets = 0;
    float MinimumAllySpacing = TNumericLimits<float>::Max();
    TArray<FUnitSimulationSnapshot> FinalUnits;
    FinalUnits.Reserve(M2MemberIds.Num());
    if (UUnitModel* MutableUnitModel = GetUnitModel())
    {
        for (const FGuid& MemberId : M2MemberIds)
        {
            FUnitSimulationSnapshot Unit;
            if (MutableUnitModel->ReadSimulationUnit(MemberId, Unit)) FinalUnits.Add(Unit);
        }
    }
    for (int32 LeftIndex = 0; LeftIndex < FinalUnits.Num(); ++LeftIndex)
    {
        for (int32 RightIndex = LeftIndex + 1; RightIndex < FinalUnits.Num(); ++RightIndex)
        {
            if (FinalUnits[LeftIndex].Team == FinalUnits[RightIndex].Team)
            {
                MinimumAllySpacing = FMath::Min(MinimumAllySpacing,
                    FVector::Dist2D(FinalUnits[LeftIndex].Location, FinalUnits[RightIndex].Location));
            }
        }
    }
    if (UM2TacticalDecisionSubsystem* Tactical = GetM2TacticalDecisionSubsystem())
    {
        for (const FGuid& MemberId : M2MemberIds)
        {
            const FM2TacticalActionDecision* Decision = Tactical->GetDecision(MemberId);
            if (!Decision) continue;
            switch (Decision->Action)
            {
            case EM2LocalCandidateKind::Advance: ++AdvanceDecisions; break;
            case EM2LocalCandidateKind::SeekCover: ++CoverDecisions; break;
            case EM2LocalCandidateKind::Disengage: ++DisengageDecisions; break;
            default: ++HoldDecisions; break;
            }
        }
    }
    if (const UM2CombatSimulationSubsystem* Combat = GetM2CombatSimulationSubsystem())
    {
        for (const FM2CombatProjectileEvent& Projectile : Combat->GetProjectileEvents())
        {
            if (Projectile.WeaponKind == EUnitEquipmentKind::AreaEffect)
            {
                ++AreaShots;
                AreaResolved += Projectile.Outcome == EM2CombatOutcome::Hit ? 1 : 0;
                AreaAffectedTargets += Projectile.AffectedTargetIds.Num();
            }
        }
    }
    UE_LOG(LogTemp, Display,
        TEXT("M2 terminal behavior: units=%d decisions hold=%d advance=%d cover=%d disengage=%d minAllySpacing=%.1f areaShots=%d areaResolved=%d affected=%d"),
        FinalUnits.Num(), HoldDecisions, AdvanceDecisions, CoverDecisions, DisengageDecisions,
        MinimumAllySpacing, AreaShots, AreaResolved, AreaAffectedTargets);
    UE_LOG(LogTemp, Display,
        TEXT("M2 round summary winner=%d reason=%d steps=%d shots=%d direct=%d/%d incapacitated=%d/%d alive=%d/%d progress=%.1f/%.1f captures=%s"),
        static_cast<int32>(Winner), static_cast<int32>(Reason), Summary.FixedSteps, Summary.Projectiles,
        Summary.DirectHits, Summary.DirectMisses, Summary.VanguardIncapacitated, Summary.OppositionIncapacitated,
        Summary.VanguardSurvivors, Summary.OppositionSurvivors, Summary.VanguardOrderProgressUU,
        Summary.OppositionOrderProgressUU, *FString::Join(CaptureDiagnostics, TEXT("; ")));
    if (FixedStepSimulation && FixedStepSimulation->GetStepIndex() % 10 != 0) SampleM2Control();
    if (!MatchSession->SetRoundResult(Winner, Reason, Summary))
    {
        UE_LOG(LogTemp, Error, TEXT("M2 fixed-step terminal result could not be committed (reason=%d)"),
            static_cast<int32>(Reason));
    }
}

void AFieldGameMode::SyncRosterEntities(const FFieldMatchSnapshot& Snapshot)
{
    UUnitModel* Model = GetUnitModel();
    if (!Model) return;
    TSet<FGuid> Needed;
    if (Snapshot.bSampleMap)
    {
        for (const auto& Battalion : Snapshot.Battalions)
        {
            auto Register = [&](const FFieldMemberSnapshot& Member, FVector Location)
            {
                Needed.Add(Member.Id);
                if (RosterEntities.Contains(Member.Id)) return;
                FUnitSpawnDefinition Definition;
                Definition.MemberId = Member.Id;
                Definition.BattalionId = Battalion.Id;
                Definition.Location = Location;
                Definition.Team = EUnitTeam::Vanguard;
                Definition.Equipment = M2DefaultForces.VanguardEquipment;
                if (Model->CreateUnit(Definition).IsValid()) RosterEntities.Add(Member.Id);
            };
            for (const auto& Member : Battalion.Members) Register(Member, Battalion.Location);
            for (const auto& Member : Battalion.EnRouteMembers) Register(Member, AFieldTransport::Rear() + FVector(0, Member.TransitLane * 110, 0));
        }
    }
    for (const FGuid& Id : RosterEntities.Difference(Needed))
    {
        if (Model->DestroyUnit(Id) || !Model->HasUnit(Id)) RosterEntities.Remove(Id);
    }
}

void AFieldGameMode::SyncFieldSites(const FFieldMatchSnapshot& Snapshot)
{
	auto* Scene = GetM2SceneService();
	bool bRefresh = false;
	for (auto It = FieldSites.CreateIterator(); It; ++It)
	{
		if (Snapshot.SkillPreviews.ContainsByPredicate([&](const auto& S){ return S.StableId == It.Key() && !S.bRemoved; })) continue;
		if (auto* Actor = It.Value().Get()) Actor->Destroy();
		It.RemoveCurrent();
		bRefresh = true;
	}
	for (const auto& Site : Snapshot.SkillPreviews)
	{
		if (Site.bRemoved)
		{
			if (Scene && MaterializedM2WireIds.Remove(Site.StableId)) Scene->RemoveWire(Site.StableId, true);
			if (Scene && MaterializedM2MineIds.Remove(Site.StableId)) Scene->RemoveMine(Site.StableId, true);
			continue;
		}
		if (FieldSites.Contains(Site.StableId) || Site.Type == EFieldSkillType::AirSupport) continue;
		if (!bSingleRoundMode && Scene && Site.Type == EFieldSkillType::Wire)
		{
			if (auto* Wire = Scene->PlaceWire(Site.Location + FVector(0,0,100), FVector(25,400,100), FRotator::ZeroRotator, Site.StableId))
				FieldSites.Add(Site.StableId, Wire);
		}
		else if (!bSingleRoundMode && Scene && (Site.Type == EFieldSkillType::AntiPersonnelMine || Site.Type == EFieldSkillType::AntiTankMine))
		{
			const bool bAP = Site.Type == EFieldSkillType::AntiPersonnelMine;
			if (auto* Marker = Scene->PlaceMine(Site.Location + FVector(0,0,12), bAP ? EM2MineKind::AntiPersonnel : EM2MineKind::AntiTank,
				EUnitTeam::Vanguard, bAP ? M2MineSimulationConfiguration.AntiPersonnelTriggerRadius : M2MineSimulationConfiguration.AntiTankTriggerRadius, Site.StableId))
				FieldSites.Add(Site.StableId, Marker);
		}
		else if (Site.Type == EFieldSkillType::Trench)
		{
			if (auto* Cover = GetWorld()->SpawnActor<AM2SceneCover>(Site.Location + FVector(0,0,70), FRotator::ZeroRotator))
			{
				Cover->SetStableId(Site.StableId);
				Cover->SetSceneLabel(TEXT("Trench"));
				Cover->SetActorScale3D(FVector(3, .65, 1.4));
				FieldSites.Add(Site.StableId, Cover);
				bRefresh = true;
			}
		}
	}
	if (Scene && bRefresh) Scene->RefreshScene();
}

void AFieldGameMode::HandleMatchChanged()
{
	if (!MatchSession)
	{
		return;
	}
	const FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
	SyncFieldSites(Snapshot);
	if (!bSingleRoundMode) SyncRosterEntities(Snapshot);
	if (bSingleRoundMode)
	{
		SyncM2BattalionOrders(Snapshot);
		AM2SceneService* SceneService = GetM2SceneService();
		const bool bDeploymentRestart = Snapshot.Phase == EFieldMatchPhase::Deployment && !bMaterializedM2InDeployment;
		if (SceneService && (MaterializedM2SkillSessionId != Snapshot.SessionId ||
			MaterializedM2SkillRound != Snapshot.Round || bDeploymentRestart))
		{
			for (const FGuid& WireId : MaterializedM2WireIds)
			{
				SceneService->RemoveWire(WireId, true);
			}
			for (const FGuid& MineId : MaterializedM2MineIds)
			{
				SceneService->RemoveMine(MineId, true);
			}
			MaterializedM2WireIds.Reset();
			MaterializedM2MineIds.Reset();
			MaterializedM2SkillSessionId = Snapshot.SessionId;
			MaterializedM2SkillRound = Snapshot.Round;
			// Previews carried by the same snapshot are stale for the newly started
			// deployment. Consume them without respawning after the cleanup above.
			MaterializedM2SkillPreviewCount = Snapshot.SkillPreviews.Num();
		}
		bMaterializedM2InDeployment = Snapshot.Phase == EFieldMatchPhase::Deployment;

		if (SceneService && Snapshot.SkillPreviews.Num() > MaterializedM2SkillPreviewCount)
		{
			for (int32 PreviewIndex = MaterializedM2SkillPreviewCount;
				PreviewIndex < Snapshot.SkillPreviews.Num(); ++PreviewIndex)
			{
				const FFieldSkillPreview& Preview = Snapshot.SkillPreviews[PreviewIndex];
				if (Preview.bRemoved || (Preview.Type != EFieldSkillType::Wire &&
					Preview.Type != EFieldSkillType::AntiPersonnelMine &&
					Preview.Type != EFieldSkillType::AntiTankMine))
				{
					++MaterializedM2SkillPreviewCount;
					continue;
				}

				if (Preview.Type == EFieldSkillType::AntiPersonnelMine ||
					Preview.Type == EFieldSkillType::AntiTankMine)
				{
					const EM2MineKind Kind = Preview.Type == EFieldSkillType::AntiPersonnelMine
						? EM2MineKind::AntiPersonnel : EM2MineKind::AntiTank;
					const float TriggerRadius = Kind == EM2MineKind::AntiPersonnel
						? M2MineSimulationConfiguration.AntiPersonnelTriggerRadius
						: M2MineSimulationConfiguration.AntiTankTriggerRadius;
					if (!Preview.StableId.IsValid() || !SceneService->PlaceMine(
						Preview.Location + FVector(0.f, 0.f, 12.f), Kind, EUnitTeam::Vanguard,
						TriggerRadius, Preview.StableId))
					{
						UE_LOG(LogTemp, Error, TEXT("M2 mine materialization failed at preview %d; will retry"), PreviewIndex);
						break;
					}
					MaterializedM2MineIds.Add(Preview.StableId);
					++MaterializedM2SkillPreviewCount;
					UE_LOG(LogTemp, Display, TEXT("M2 %s mine materialized: id=%s location=(%.1f,%.1f,%.1f)"),
						*UM2MineSimulationSubsystem::MineKindText(Kind), *Preview.StableId.ToString(EGuidFormats::Short),
						Preview.Location.X, Preview.Location.Y, Preview.Location.Z);
					continue;
				}

				const uint32 Salt = static_cast<uint32>((Snapshot.Round * 101) + PreviewIndex + 1);
				const FGuid WireId = Preview.StableId.IsValid() ? Preview.StableId : FGuid(
					Snapshot.SessionId.A + Salt,
					Snapshot.SessionId.B + static_cast<uint32>(PreviewIndex + 1),
					Snapshot.SessionId.C ^ static_cast<uint32>(FMath::RoundToInt(Preview.Location.X * 10.0)),
					Snapshot.SessionId.D ^ static_cast<uint32>(FMath::RoundToInt(Preview.Location.Y * 10.0)));
				const FVector WireCenter = Preview.Location + FVector(0.f, 0.f, 100.f);
				if (!SceneService->PlaceWire(WireCenter, FVector(25.f, 400.f, 100.f), FRotator::ZeroRotator, WireId))
				{
					UE_LOG(LogTemp, Error, TEXT("M2 wire materialization failed at preview %d; will retry"), PreviewIndex);
					break;
				}

				MaterializedM2WireIds.Add(WireId);
				++MaterializedM2SkillPreviewCount;
				UE_LOG(LogTemp, Display, TEXT("M2 wire materialized: id=%s location=(%.1f,%.1f,%.1f)"),
					*WireId.ToString(EGuidFormats::Short), WireCenter.X, WireCenter.Y, WireCenter.Z);
			}
		}
		if (UM2FixedStepSimulation* Simulation = GetM2FixedStepSimulation())
		{
			switch (Snapshot.Phase)
			{
			case EFieldMatchPhase::Spectating:
				if (!Simulation->IsRunning() && !StartM2FixedStepSimulation())
				{
					UE_LOG(LogTemp, Error, TEXT("M2 fixed-step failed to start on Spectating entry"));
				}
				break;
			case EFieldMatchPhase::Settlement:
				if (Simulation->IsRunning())
				{
					if (M2UnitPresentation)
					{
						M2UnitPresentation->DeactivateRound();
					}
					Simulation->FreezeSimulation(EM2SimulationEndReason::MatchSettlementPhase);
					if (FrameSampleHandle.IsValid())
					{
						FCoreDelegates::OnEndFrame.Remove(FrameSampleHandle);
						FrameSampleHandle.Reset();
						if (!FrameIntervals.IsEmpty())
						{
							FrameIntervals.Sort();
							const int32 N = FrameIntervals.Num();
							double Total = 0;
							for (double Ms : FrameIntervals) Total += Ms;
							UE_LOG(LogTemp, Display, TEXT("Field frame intervals ms count=%d mean=%.3f median=%.3f p95=%.3f p99=%.3f max=%.3f"),
								N, Total/N, FrameIntervals[N/2], FrameIntervals[N*95/100], FrameIntervals[N*99/100], FrameIntervals.Last());
						}
					}
					Simulation->ClearNavigationController();
					UE_LOG(LogTemp, Display,
						TEXT("M2 fixed-step froze at MatchSession Settlement: steps=%d terminal=%016llX"),
						Simulation->GetStepIndex(), Simulation->GetTerminalStateChecksum());
				}
				break;
			case EFieldMatchPhase::Deployment:
			default:
				if (Simulation->IsRunning())
				{
					if (M2UnitPresentation)
					{
						M2UnitPresentation->DeactivateRound();
					}
					Simulation->FreezeSimulation(EM2SimulationEndReason::MatchDeploymentPhase);
				}
				break;
			}
		}
        const FFieldMatchSnapshot SettledSnapshot = MatchSession->GetSnapshot();
        if (SettledSnapshot.Phase == EFieldMatchPhase::Settlement &&
            SettledSnapshot.RoundResult.bIsSet && !SettledSnapshot.RoundResult.bSummaryFinalized)
        {
            MatchSession->SetRoundResult(SettledSnapshot.RoundResult.Winner,
                SettledSnapshot.RoundResult.EndReason, BuildM2RoundSummary());
        }
	}
	for (TActorIterator<AFieldBattalionMarker> It(GetWorld()); It; ++It)
	{
		const FGuid MarkerId = It->GetBattalionId();
        const bool bVisible = (Snapshot.bDetailsAuthorized || bSingleRoundMode) && Snapshot.Battalions.ContainsByPredicate(
			[MarkerId](const FFieldBattalionSnapshot& Battalion) { return Battalion.Id == MarkerId; });
		It->SetSelectable(bVisible);
	}
}

namespace
{
	struct FBattleFramePayload final : IFramePayload
	{
		int32 Step = 0;
	};
}

void AFieldGameMode::DrainBattleFrames()
{
	for (FCapturedFrameData& Frame : BattleGrabber->GetCapturedFrames())
	{
		auto Task = MakeUnique<FImageWriteTask>();
		Task->Filename = FPaths::Combine(BattleFrameDirectory,
			FString::Printf(TEXT("Battle_%06d.png"), Frame.GetPayload<FBattleFramePayload>()->Step));
		Task->Format = EImageFormat::PNG;
		Task->PixelData = MakeUnique<TImagePixelData<FColor>>(Frame.BufferSize, TArray64<FColor>(MoveTemp(Frame.ColorBuffer)));
		Task->AddPreProcessorToSetAlphaOpaque();
		IImageWriteQueueModule& Module = FModuleManager::LoadModuleChecked<IImageWriteQueueModule>("ImageWriteQueue");
		Module.GetWriteQueue().Enqueue(MoveTemp(Task));
	}
	if (PendingBattleStep != INDEX_NONE)
	{
		auto Payload = MakeShared<FBattleFramePayload>();
		Payload->Step = PendingBattleStep;
		BattleGrabber->CaptureThisFrame(Payload);
		PendingBattleStep = INDEX_NONE;
	}
}

void AFieldGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (BattleGrabber)
	{
		PendingBattleStep = INDEX_NONE;
		BattleGrabber->Shutdown();
		DrainBattleFrames();
		BattleGrabber.Reset();
	}
	GetWorldTimerManager().ClearTimer(FieldPublishTimer);
	if (FrameSampleHandle.IsValid()) FCoreDelegates::OnEndFrame.Remove(FrameSampleHandle);
	if (UUnitModel* UnitModel = GetUnitModel())
	{
		UnitModel->OnChanged().Remove(M2UnitChangedHandle);
        for (const FGuid& Id : RosterEntities) UnitModel->DestroyUnit(Id);
        RosterEntities.Reset();
	}
	M2UnitChangedHandle.Reset();
	ClearM2Forces();
	if (MatchSession)
	{
		MatchSession->OnChanged().Remove(MatchChangedHandle);
		MatchSession->StopClock();
	}
	BattalionMarker = nullptr;
	Super::EndPlay(EndPlayReason);
}

void AFieldGameMode::SetM2FullMapDebugEnabled(const bool bEnabled)
{
    if (!bSingleRoundMode || !M2UnitPresentation || bM2FullMapDebugEnabled == bEnabled)
    {
        return;
    }
    bM2FullMapDebugEnabled = bEnabled;
    M2UnitPresentation->SetFullMapDebugEnabled(bEnabled);
    UE_LOG(LogTemp, Display, TEXT("M2 full-map debug: %s"),
        bM2FullMapDebugEnabled ? TEXT("FULL MAP DEBUG - UNFILTERED") : TEXT("off"));
    if (UWorld* World = GetWorld())
    {
        if (APlayerController* PlayerController = World->GetFirstPlayerController())
        {
            if (AFieldHud* Hud = Cast<AFieldHud>(PlayerController->GetHUD()))
            {
                Hud->RefreshM2ObserverView();
            }
        }
    }
}

bool AFieldGameMode::IsBattalionVisibleToObserver(const FGuid& BattalionId) const
{
    if (!MatchSession)
    {
        return false;
    }
    const FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
    if (!Snapshot.Battalions.ContainsByPredicate(
        [&BattalionId](const FFieldBattalionSnapshot& Battalion) { return Battalion.Id == BattalionId; }))
    {
        return false;
    }
    if (bSingleRoundMode)
    {
        return true;
    }
    return bSingleRoundMode || Snapshot.bDetailsAuthorized || bM2FullMapDebugEnabled;
}

void AFieldGameMode::SetM2PresentationEnabled(const bool bEnabled)
{
	if (M2UnitPresentation)
	{
		M2UnitPresentation->SetPresentationEnabled(bEnabled);
	}
}

bool AFieldGameMode::IsM2PresentationEnabled() const
{
	return M2UnitPresentation && M2UnitPresentation->IsPresentationEnabled();
}
