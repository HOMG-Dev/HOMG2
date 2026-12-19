#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "SnowfordBuildCommandlet.generated.h"

/** Offline importer for the authored Snowford level. No Python or generator needed to open or cook it. */
UCLASS()
class USnowfordBuildCommandlet : public UCommandlet
{
    GENERATED_BODY()
public:
    USnowfordBuildCommandlet();
    virtual int32 Main(const FString& Params) override;
};
