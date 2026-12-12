#include "M1/FieldMatchSession.h"
#include "Misc/ConfigCacheIni.h"
#include "Algo/AllOf.h"

namespace
{
bool ParseCost(const FString& Text, int32& Value)
{
	return !Text.IsEmpty() && Text.Len() <= 6 && Algo::AllOf(Text, [](TCHAR C){ return FChar::IsDigit(C); })
		&& LexTryParseString(Value, *Text) && Value > 0;
}
}

bool FFieldEconomy::Load(uint32 Seed)
{
	const TCHAR* Section = TEXT("HOMG2.Economy");
	auto Read = [Section](const TCHAR* Key, int32& Value)
	{
		FString Raw;
		return GConfig->GetString(Section, Key, Raw, GGameIni) && ParseCost(Raw, Value);
	};
	auto Recipe = [Section](const TCHAR* Key, TArray<int32>& Costs)
	{
		FString Raw;
		TArray<FString> Entries;
		if (!GConfig->GetString(Section, Key, Raw, GGameIni)) return false;
		Raw.ParseIntoArray(Entries, TEXT(","), false);
		for (const FString& Entry : Entries)
		{
			if (!ParseCost(Entry, Costs.AddDefaulted_GetRef())) return false;
		}
		return !Costs.IsEmpty();
	};
	if (!Read(TEXT("StartingGold"), StartingGold) || !Read(TEXT("RefreshCost"), RefreshCost) ||
		!Read(TEXT("Slots"), Slots) || !Read(TEXT("NeutralIncome"), Neutral) ||
		!Read(TEXT("AdvantageIncome"), Advantage) || !Read(TEXT("DisadvantageIncome"), Disadvantage) ||
		!Read(TEXT("LossStep"), Step) || !Read(TEXT("LossCap"), Cap) ||
		!Recipe(TEXT("BattalionCosts"), BattalionCosts) || !Recipe(TEXT("EquipmentCosts"), EquipmentCosts)) return false;

	TArray<FString> Rows;
	GConfig->GetArray(Section, TEXT("Offer"), Rows, GGameIni);
	TSet<FName> Kinds;
	for (const FString& Row : Rows)
	{
		TArray<FString> Fields;
		if (Row.ParseIntoArray(Fields, TEXT(","), false) != 3) return false;
		auto& Offer = Pool.AddDefaulted_GetRef();
		Offer.Kind = FName(*Fields[0]);
		Offer.Specialization = FName(*Fields[1]);
		if (Offer.Kind.IsNone() || Offer.Specialization.IsNone() || Kinds.Contains(Offer.Kind) ||
			!ParseCost(Fields[2], Offer.Price)) return false;
		Kinds.Add(Offer.Kind);
	}
	if (Pool.Num() < Slots) return false;
	FRandomStream Random(Seed);
	for (int32 I = Pool.Num() - 1; I > 0; --I) Pool.Swap(I, Random.RandRange(0, I));
	return true;
}

void FFieldEconomy::Deal(FFieldMatchSnapshot& Snapshot)
{
	Snapshot.EquipmentShopOffers.Reset(Slots);
	for (int32 I = 0; I < Slots; ++I)
	{
		auto Offer = Pool[(Cursor + I) % Pool.Num()];
		Offer.Id = FGuid::NewGuid();
		Snapshot.EquipmentShopOffers.Add(Offer);
	}
	Cursor = (Cursor + 1) % Pool.Num();
	Snapshot.EquipmentShopMessage = FText::GetEmpty();
	Snapshot.bEquipmentShopMessageIsError = false;
}

bool UFieldMatchSession::SubmitEconomyOutcome(int32 Round, EFieldEconomyOutcome Outcome)
{
	if (bSingleRoundMode || Economy.Pool.IsEmpty() || State.Phase != EFieldMatchPhase::Settlement ||
		State.Round != Round || Economy.Pending.IsSet() || Outcome > EFieldEconomyOutcome::Disadvantage) return false;
	Economy.Pending = Outcome;
	return true;
}

void FFieldEconomy::Pay(FFieldMatchSnapshot& Snapshot)
{
	const auto Outcome = Pending.Get(EFieldEconomyOutcome::Neutral);
	Pending.Reset();
	int32 Income = Neutral;
	if (Outcome == EFieldEconomyOutcome::Disadvantage)
	{
		Income = Disadvantage + Snapshot.LossBonus;
		Snapshot.LossBonus = FMath::Min(Cap, Snapshot.LossBonus + Step);
	}
	else
	{
		Snapshot.LossBonus = 0;
		if (Outcome == EFieldEconomyOutcome::Advantage) Income = Advantage;
	}
	Snapshot.LastIncome = FMath::Min(Income, MAX_int32 - Snapshot.Gold);
	Snapshot.Gold += Snapshot.LastIncome;
}

FFieldCommandResult UFieldMatchSession::UpgradeEquipment(const FGuid& ItemId, int32 ExpectedLevel)
{
	auto Result = ValidateDeploymentCommand();
	if (!Result.Succeeded()) return Result;
	auto* Item = State.Inventory.FindByPredicate([ItemId](const auto& Entry){ return Entry.Id == ItemId; });
	if (bSingleRoundMode || !State.bDetailsAuthorized || !Item || Item->Level != ExpectedLevel || Item->UpgradeCost <= 0)
	{
		Result.Code = EFieldCommandCode::EquipmentUnavailable;
		return Result;
	}
	if (State.Gold < Item->UpgradeCost)
	{
		Result.Code = EFieldCommandCode::InsufficientGold;
		return Result;
	}
	State.Gold -= Item->UpgradeCost;
	++Item->Level;
	Item->UpgradeCost = Economy.EquipmentCosts.IsValidIndex(Item->Level - 1) ? Economy.EquipmentCosts[Item->Level - 1] : 0;
	Changed.Broadcast();
	return Result;
}
