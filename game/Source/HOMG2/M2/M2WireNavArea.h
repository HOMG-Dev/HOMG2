#pragma once

#include "CoreMinimal.h"
#include "NavAreas/NavArea.h"
#include "M2WireNavArea.generated.h"

// High-cost navigation area used by M2 wire obstacles. DefaultCost is a
// cost multiplier, not a speed value; 10 means a traversed cell costs ten times
// the equivalent default-area travel distance.
UCLASS()
class HOMG2_API UM2NavArea_WireCost : public UNavArea
{
    GENERATED_BODY()

public:
    UM2NavArea_WireCost(const FObjectInitializer& ObjectInitializer);
};