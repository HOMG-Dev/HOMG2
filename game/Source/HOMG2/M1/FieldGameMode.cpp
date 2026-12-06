#include "FieldGameMode.h"

#include "Engine/Engine.h"
#include "UnrealClient.h"
#include "EngineUtils.h"
#include "M1/FieldCameraPawn.h"
#include "M1/FieldBattalionMarker.h"
#include "M1/FieldPlayerController.h"
#include "M1/FieldMatchSession.h"
#include "M1/UI/FieldHud.h"
#include "HOMG2GameplayTags.h"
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
		TWeakObjectPtr<AFieldPlayerController> WeakPlayerController, const int32 Cycle, const int32 FramesWaited)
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
				Session->IsClockRunning() || M2SingleRoundCompletionCount != Cycle || !Simulation ||
				Simulation->IsRunning() || Simulation->GetEndReason() != EM2SimulationEndReason::MatchSettlementPhase ||
				Simulation->GetStepIndex() <= 0 || Simulation->GetTerminalStateChecksum() == 0 ||
				Simulation->GetDiagnostics().IsEmpty())
			{
				FailM2SingleRoundSmoke(GameMode, PlayerController,
					TEXT("match did not settle once, freeze simulation, and retain diagnostics in round one"));
				return;
			}

			UE_LOG(LogTemp, Display,
				TEXT("M2 fixed-step smoke: frozen at Settlement steps=%d terminal=%016llX keyEvents=%08X diagnostics=%d"),
				Simulation->GetStepIndex(), Simulation->GetTerminalStateChecksum(),
				Simulation->GetKeyEventChecksum(), Simulation->GetDiagnostics().Num());
			UE_LOG(LogTemp, Display, TEXT("M2 single-round smoke: final settlement retained; completion count=%d"), M2SingleRoundCompletionCount);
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

			UE_LOG(LogTemp, Display, TEXT("M2 single-round smoke: complete after two clean matches"));
			UKismetSystemLibrary::QuitGame(GameMode, PlayerController, EQuitPreference::Quit, false);
			return;
		}

		if (FramesWaited >= 400)
		{
			FailM2SingleRoundSmoke(GameMode, PlayerController, TEXT("short single-round clock did not settle in time"));
			return;
		}
		FTimerHandle PollHandle;
		World->GetTimerManager().SetTimer(PollHandle, FTimerDelegate::CreateLambda(
			[WeakGameMode, WeakPlayerController, Cycle, FramesWaited]
			{
				WaitForM2SingleRoundSmoke(WeakGameMode, WeakPlayerController, Cycle, FramesWaited + 1);
			}), 0.05f, false);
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

		if (FramesWaited >= 120)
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
	M2DefaultForces.OppositionEquipment.Kind = EUnitEquipmentKind::AreaEffect;
	M2DefaultForces.OppositionEquipment.Damage = 20.f;
	M2DefaultForces.OppositionEquipment.Range = 1800.f;
	M2DefaultForces.OppositionEquipment.Radius = 350.f;
}

void AFieldGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	bSingleRoundMode = UGameplayStatics::HasOption(Options, TEXT("M2SingleRound")) ||
		(GetWorld() && GetWorld()->URL.HasOption(TEXT("M2SingleRound")));
	// M1 is a local fixture, not a replicated multiplayer state source.
	if (GetNetMode() == NM_Standalone && !MatchSession)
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
			if (!InitializeM2Forces())
			{
				UE_LOG(LogTemp, Error, TEXT("M2 single-round default Mass forces failed to initialize"));
			}
			const bool bM2FieldMapLoaded = GetWorld()->GetMapName().Contains(TEXT("L_M2_Field"));
			if (AM2SceneService* SceneService = GetM2SceneService())
			{
				SceneService->RefreshScene();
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
			const float DeploymentSeconds = 15.0f;
			const float SpectatingSeconds = 95.0f;
			const float SettlementSeconds = 10.0f;
			if (!MatchSession->ConfigureAndStartClock(GetWorld(), DeploymentSeconds, SpectatingSeconds, SettlementSeconds, true))
			{
				UE_LOG(LogTemp, Error, TEXT("M2 single-round clock failed to start"));
			}
			UE_LOG(LogTemp, Display, TEXT("M2 single-round started: deployment=%.0f spectating=%.0f settlement=%.0f battalions=%d"),
				DeploymentSeconds, SpectatingSeconds, SettlementSeconds, Snapshot.Battalions.Num());
		}
		else
		{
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
			if (Snapshot.Gold != InitialGold - UFieldMatchSession::EquipmentShopRefreshCost || Snapshot.EquipmentShopOffers.Num() != 3)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("shop refresh key did not refresh and charge exactly once"));
				return;
			}
			TArray<FGuid> PurchasedEquipmentIds;
			for (const FFieldEquipmentShopOfferSnapshot& Offer : Snapshot.EquipmentShopOffers)
			{
				if (!PlayerController->PurchaseEquipmentShopOffer(Offer.Id))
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
				if (!MatchSession->AddMemberToTransit(BattalionId, MemberId).Succeeded() ||
					!MatchSession->ArriveEnRouteMember(BattalionId, MemberId).Succeeded())
				{
					FailM1FinalAcceptance(this, PlayerController, TEXT("could not add a reinforcement to the roster"));
					return;
				}
			}
			Snapshot = MatchSession->GetSnapshot();
			if (Snapshot.Battalions[0].Members.Num() != 8 || Snapshot.AvailableMembers.Num() != 1 || Snapshot.Battalions[0].EnRouteMembers.Num() != 1 ||
				MatchSession->AddMemberToTransit(BattalionId, Snapshot.AvailableMembers[0].Id).Code != EFieldCommandCode::CapacityExceeded)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("full-capacity reinforcement was not rejected"));
				return;
			}
			const FGuid CourierId = Snapshot.Battalions[0].EnRouteMembers[0].Id;
			if (!MatchSession->ArriveEnRouteMember(BattalionId, CourierId).Succeeded())
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("final en-route member could not arrive"));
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
				!MatchSession->ArriveEnRouteMember(BattalionId, ReplacementMemberId).Succeeded() ||
				MatchSession->GetSnapshot().Battalions[0].Members.Num() != 9)
			{
				FailM1FinalAcceptance(this, PlayerController, TEXT("roster replacement did not preserve full capacity"));
				return;
			}
			UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: roster modification and full-capacity rejection passed"));

			PlayerController->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::R, IE_Pressed, 1.0f));
			Snapshot = MatchSession->GetSnapshot();
			if (Snapshot.Gold != 20 || Snapshot.EquipmentShopOffers.Num() != 3 ||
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
			GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this,
				[this, WeakPlayerController = TWeakObjectPtr<AFieldPlayerController>(PlayerController), EvidenceDirectory]
				{
					if (!MatchSession || !WeakPlayerController.IsValid())
					{
						FailM1FinalAcceptance(this, WeakPlayerController.Get(), TEXT("lost match objects before entering spectating"));
						return;
					}
					MatchSession->StopClock();
					if (!MatchSession->ConfigureAndStartClock(GetWorld(), 0.3f, 0.3f, 0.1f) || !MatchSession->Ready() ||
						MatchSession->GetSnapshot().Phase != EFieldMatchPhase::Spectating)
					{
						FailM1FinalAcceptance(this, WeakPlayerController.Get(), TEXT("could not enter the spectating phase"));
						return;
					}
					FScreenshotRequest::RequestScreenshot(FPaths::Combine(EvidenceDirectory, TEXT("Spectating.png")), true, false);
					UE_LOG(LogTemp, Display, TEXT("M1 final acceptance: spectating phase reached and screenshot requested"));
					WaitForM1FinalAcceptanceNextRound(this, WeakPlayerController, 0);
				}));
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

                    ActiveSession->StopClock();
                    if (!ActiveSession->ConfigureAndStartClock(ActiveGameMode->GetWorld(), 0.15f, 0.15f, 0.15f, true) ||
                        !ActiveSession->IsClockRunning())
                    {
                        FailM2SingleRoundSmoke(ActiveGameMode, ActivePlayerController, TEXT("could not start short smoke clock"));
                        return;
                    }
                    UE_LOG(LogTemp, Display, TEXT("M2 single-round smoke: accelerated clock started"));
                    WaitForM2SingleRoundSmoke(ActiveGameMode, ActivePlayerController, Cycle, 0);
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
		!FMath::IsFinite(M2DefaultForces.RankSpacing) || M2DefaultForces.RankSpacing <= 0.f)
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

		for (int32 MemberIndex = 0; MemberIndex < Battalion.Members.Num(); ++MemberIndex)
		{
			const int32 Rank = MemberIndex / 2;
			const float Lateral = (MemberIndex % 2 == 0 ? -0.5f : 0.5f) * M2DefaultForces.MemberSpacing;
			const FVector FormationOffset(-TowardCenter * Rank * M2DefaultForces.RankSpacing, Lateral, 60.f);
			FUnitSpawnDefinition Definition;
			Definition.MemberId = Battalion.Members[MemberIndex].Id;
			Definition.BattalionId = Battalion.Id;
			Definition.Team = Team;
			Definition.Location = Battalion.Location + FormationOffset;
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
	if (!Simulation || !Simulation->Configure(M2FixedStepConfiguration))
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
	if (!TacticalDecision || !TacticalDecision->Configure(TacticalConfiguration))
	{
		UE_LOG(LogTemp, Error, TEXT("M2 tactical decision subsystem failed to configure"));
		return false;
	}
	UM2TeamCoordinationSubsystem* Coordination = GetM2TeamCoordinationSubsystem();
	if (!Coordination || !Coordination->Configure(M2TeamCoordinationConfiguration))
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
		if (!Suppression || !Suppression->Configure(M2SuppressionConfiguration, &SuppressionDiagnostic))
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
	UE_LOG(LogTemp, Display, TEXT("M2 fixed-step started for Spectating: seed=%d step=%.3f units=%d"),
		M2FixedStepConfiguration.Seed, M2FixedStepConfiguration.FixedStepSeconds, M2MemberIds.Num());
	return true;
}

void AFieldGameMode::ClearM2Forces()
{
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
bool AFieldGameMode::InitializeM2ForcesForTest()
{
	if (!MatchSession)
	{
		MatchSession = NewObject<UFieldMatchSession>(this);
		MatchChangedHandle = MatchSession->OnChanged().AddUObject(this, &ThisClass::HandleMatchChanged);
	}
	MatchSession->ResetFixtureForTest(true);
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
	if (!bM2ConditionsReady || !MatchSession || !M2MemberIds.Contains(MemberId)) return;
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
		FString Diagnostic;
		if (!TacticalDecision->SetBattalionOrders(MappedOrders, &Diagnostic))
		{
			UE_LOG(LogTemp, Error, TEXT("M2 battalion order mapping rejected: %s"), *Diagnostic);
		}
	}
}

void AFieldGameMode::HandleMatchChanged()
{
	if (!MatchSession)
	{
		return;
	}
	const FFieldMatchSnapshot Snapshot = MatchSession->GetSnapshot();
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
				if (Preview.Type != EFieldSkillType::Wire &&
					Preview.Type != EFieldSkillType::AntiPersonnelMine &&
					Preview.Type != EFieldSkillType::AntiTankMine)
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
	}
	for (TActorIterator<AFieldBattalionMarker> It(GetWorld()); It; ++It)
	{
		const FGuid MarkerId = It->GetBattalionId();
		const bool bVisible = Snapshot.bDetailsAuthorized && Snapshot.Battalions.ContainsByPredicate(
			[MarkerId](const FFieldBattalionSnapshot& Battalion) { return Battalion.Id == MarkerId; });
		It->SetSelectable(bVisible);
	}
}

void AFieldGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UUnitModel* UnitModel = GetUnitModel())
	{
		UnitModel->OnChanged().Remove(M2UnitChangedHandle);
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
    if (bSingleRoundMode && !bM2FullMapDebugEnabled)
    {
        return Snapshot.bDetailsAuthorized && !Snapshot.Battalions.IsEmpty() &&
            Snapshot.Battalions[0].Id == BattalionId;
    }
    return Snapshot.bDetailsAuthorized || bM2FullMapDebugEnabled;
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
