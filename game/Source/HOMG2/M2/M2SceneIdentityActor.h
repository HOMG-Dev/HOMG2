#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "M2SceneIdentityActor.generated.h"

UCLASS(Abstract)
class HOMG2_API AM2SceneIdentityActor : public AActor
{
    GENERATED_BODY()

public:
    AM2SceneIdentityActor();

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    FGuid GetStableId() const;

    UFUNCTION(BlueprintPure, Category = "M2|Scene")
    FString GetSceneLabel() const { return SceneLabel; }

    void SetStableId(const FGuid& InStableId);
    void SetSceneLabel(const FString& InSceneLabel) { SceneLabel = InSceneLabel; }

protected:
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    FString StableGuid;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "M2|Scene")
    FString SceneLabel;
};
