#pragma once
#include "CoreMinimal.h"
#include "Misc/ConfigCacheIni.h"

struct FFieldFaction
{
	FString Name, Infantry, Artillery, Armor, Air;
	bool bSupport = false;

	static TArray<FFieldFaction> Load()
	{
		TArray<FString> Rows;
		GConfig->GetArray(TEXT("HOMG2.Factions"), TEXT("Roster"), Rows, GGameIni);
		TArray<FFieldFaction> Result;
		for (const FString& Row : Rows)
		{
			TArray<FString> Parts;
			if (Row.ParseIntoArray(Parts, TEXT(","), false) != 6 ||
				Parts.ContainsByPredicate([](const FString& S){ return S.TrimStartAndEnd().IsEmpty(); }) ||
				(Parts[5] != TEXT("Line") && Parts[5] != TEXT("Support")) ||
				Result.ContainsByPredicate([&](const auto& F){ return F.Name == Parts[0]; })) continue;
			Result.Add(FFieldFaction{Parts[0], Parts[1], Parts[2], Parts[3], Parts[4], Parts[5] == TEXT("Support")});
		}
		return Result;
	}
};
