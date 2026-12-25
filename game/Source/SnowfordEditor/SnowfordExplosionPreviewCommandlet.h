#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "SnowfordExplosionPreviewCommandlet.generated.h"

/** Builds the loop asset. Pass -RebuildPreview to replace the isolated review map. */
UCLASS()
class USnowfordExplosionPreviewCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    USnowfordExplosionPreviewCommandlet();
    virtual int32 Main(const FString& Params) override;
};
