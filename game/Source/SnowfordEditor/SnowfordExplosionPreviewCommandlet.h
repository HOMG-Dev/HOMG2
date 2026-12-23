#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "SnowfordExplosionPreviewCommandlet.generated.h"

/** Builds only the reusable blast Blueprint and its isolated preview map, if missing. */
UCLASS()
class USnowfordExplosionPreviewCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    USnowfordExplosionPreviewCommandlet();
    virtual int32 Main(const FString& Params) override;
};
