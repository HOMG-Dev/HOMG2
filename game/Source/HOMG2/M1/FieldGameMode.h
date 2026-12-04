#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "FieldGameMode.generated.h"

class UFieldMatchSession;
class AFieldBattalionMarker;

UCLASS()
class HOMG2_API AFieldGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AFieldGameMode();

	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION(BlueprintPure, Category="M1|Match")
	UFieldMatchSession* GetMatchSession() const { return MatchSession; }
	AFieldBattalionMarker* GetBattalionMarker() const { return BattalionMarker; }
	bool IsSingleRoundMode() const { return bSingleRoundMode; }
	void SetSelectedBattalionMarker(const FGuid& BattalionId);

private:
	void HandleMatchChanged();

	UPROPERTY(Transient)
	TObjectPtr<UFieldMatchSession> MatchSession;

	UPROPERTY(Transient)
	TObjectPtr<AFieldBattalionMarker> BattalionMarker;

	FDelegateHandle MatchChangedHandle;
	bool bSingleRoundMode = false;
};
