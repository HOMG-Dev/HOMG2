#include "M1/FieldGameMode.h"
#include "M1/FieldPlayerController.h"
#include "Framework/Network/UnitFeed.h"
#include "GameFramework/GameSession.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "TimerManager.h"
#include "NavigationSystem.h"

void AFieldGameMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);
	if (!bSingleRoundMode || GetNetMode() == NM_Standalone) return;
	auto* PC = Cast<AFieldPlayerController>(NewPlayer);
	if (!PC) return;
	for (auto& Seat : FieldSeats)
	{
		if (!Seat.IsValid()) { Seat = PC; return; }
	}
	if (GameSession) GameSession->KickPlayer(PC, FText::FromString(TEXT("Field full")));
}

void AFieldGameMode::Logout(AController* Exiting)
{
	for (auto& Seat : FieldSeats)
	{
		if (Seat.Get() != Exiting) continue;
		Seat.Reset();
		PendingSpeed = 0;
		Proposer = INDEX_NONE;
	}
	Super::Logout(Exiting);
}

void AFieldGameMode::SubmitFieldSpeed(AFieldPlayerController* Voter, uint8 Speed)
{
	if (!bNetworkStarted || !FieldSeats[0].IsValid() || !FieldSeats[1].IsValid() || Speed > 2 ||
		!MatchSession || MatchSession->GetSnapshot().Phase == EFieldMatchPhase::Settlement) return;
	const int32 Side = FieldSeats[0].Get() == Voter ? 0 : FieldSeats[1].Get() == Voter ? 1 : INDEX_NONE;
	if (Side == INDEX_NONE) return;
	const double Now = FPlatformTime::Seconds();
	if (Speed != 0 && Speed != ActiveSpeed)
	{
		if (PendingSpeed != Speed || Now >= VoteDeadline)
		{
			PendingSpeed = Speed;
			Proposer = Side;
			VoteDeadline = Now + 15.;
			return;
		}
		if (Side == Proposer) return;
		ActiveSpeed = Speed;
		UGameplayStatics::SetGlobalTimeDilation(this, ActiveSpeed);
		UE_LOG(LogTemp, Display, TEXT("Field consensus applied speed=%d"), ActiveSpeed);
	}
	PendingSpeed = 0;
	Proposer = INDEX_NONE;
}

void AFieldGameMode::PublishFieldViews()
{
	if (!MatchSession || !GetUnitModel()) return;
	if (!bNetworkStarted && FieldSeats[0].IsValid() && FieldSeats[1].IsValid())
	{
		// Dynamic navigation can still be empty in a headless world with no invokers.
		if (auto* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld())) Nav->Build();
		bNetworkStarted = MatchSession->ConfigureAndStartClock(GetWorld(), 15.f, 95.f, 10.f, true, true);
	}
	if (PendingSpeed && FPlatformTime::Seconds() >= VoteDeadline)
	{
		Proposer = INDEX_NONE;
		PendingSpeed = 0;
	}
	const auto Snapshot = MatchSession->GetSnapshot();
	const auto* Perception = GetM2LocalPerceptionSubsystem();
	for (int32 Side = 0; Side < 2; ++Side)
	{
		auto* PC = FieldSeats[Side].Get();
		if (!PC || !Snapshot.Battalions.IsValidIndex(Side)) continue;
		FFieldSeatView View;
		View.Match = Snapshot.SessionId;
		View.Side = Side;
		View.bStarted = bNetworkStarted;
		View.Phase = Snapshot.Phase;
		View.Seconds = Snapshot.SecondsRemaining;
		View.Speed = ActiveSpeed;
		View.Proposal = PendingSpeed;
		View.Proposer = Proposer;
		if (Snapshot.RoundResult.bSummaryFinalized) View.Result = Snapshot.RoundResult;
		TSet<FGuid> Seen;
		for (const auto& Member : Snapshot.Battalions[Side].Members)
		{
			FUnitSimulationSnapshot Unit;
			if (!GetUnitModel()->ReadSimulationUnit(Member.Id, Unit)) continue;
			PC->GetUnitFeed()->Grant(Member.Id);
			View.OwnIds.Add(Member.Id);
			View.OwnPositions.Emplace(Unit.Location);
			if (!Perception || Unit.CurrentHealth <= 0 || Snapshot.Phase != EFieldMatchPhase::Spectating) continue;
			if (const auto* Observation = Perception->GetObservation(Member.Id))
			{
				for (const auto& Enemy : Observation->VisibleEnemies)
				{
					if (Seen.Contains(Enemy.MemberId)) continue;
					Seen.Add(Enemy.MemberId);
					View.Contacts.Emplace(Enemy.Location);
				}
			}
		}
		PC->PublishSeat(MoveTemp(View));
	}
}

void AFieldPlayerController::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(AFieldPlayerController, SeatView, COND_OwnerOnly);
}

void AFieldPlayerController::PublishSeat(FFieldSeatView&& View)
{
	if (!HasAuthority()) return;
	SeatView = MoveTemp(View);
	ForceNetUpdate();
}

void AFieldPlayerController::FieldSpeed(int32 Speed)
{
	if (Speed >= 0 && Speed <= 2 && GetNetMode() != NM_Standalone) ServerFieldSpeed(Speed);
}

void AFieldPlayerController::ServerFieldSpeed_Implementation(uint8 Speed)
{
	if (auto* Mode = GetWorld()->GetAuthGameMode<AFieldGameMode>()) Mode->SubmitFieldSpeed(this, Speed);
}

void AFieldPlayerController::OnRep_SeatView()
{
#if !UE_BUILD_SHIPPING
	if (!FParse::Param(FCommandLine::Get(), TEXT("FieldNetSmoke")) || !SeatView.bStarted || bSmokeFinished) return;
	const auto& V = SeatView;
	for (const auto& Item : GetUnitFeed()->GetVisible())
	{
		if (!V.OwnIds.Contains(Item.Id)) UE_LOG(LogTemp, Error, TEXT("FieldNet foreign private unit"));
	}
	if (V.OwnPositions.Num() && V.Seconds % 10 == 0)
	{
		UE_LOG(LogTemp, Display, TEXT("FieldNet sample side=%d time=%d unit=%s contacts=%d"), V.Side, V.Seconds, *V.OwnPositions[0].ToString(), V.Contacts.Num());
	}
	if (!bSmokeVoted && (V.Side == 0 || (V.Proposal == 2 && V.Seconds <= 13)))
	{
		UE_LOG(LogTemp, Display, TEXT("FieldNet vote side=%d before=%d proposal=%d"), V.Side, V.Speed, V.Proposal);
		bSmokeVoted = true;
		FieldSpeed(2);
		if (V.Side == 0) FieldSpeed(2);
	}
	if (V.Result.bSummaryFinalized)
	{
		bSmokeFinished = true;
		FString Ids;
		for (const auto& Id : V.OwnIds) Ids += Id.ToString() + TEXT(",");
		UE_LOG(LogTemp, Display, TEXT("FieldNet result match=%s winner=%d reason=%d steps=%d shots=%d speed=%d side=%d feed=%d ids=%s"),
			*V.Match.ToString(), int32(V.Result.Winner), int32(V.Result.EndReason), V.Result.FixedSteps, V.Result.Projectiles,
			V.Speed, V.Side, GetUnitFeed()->GetVisible().Num(), *Ids);
	}
#endif
}
