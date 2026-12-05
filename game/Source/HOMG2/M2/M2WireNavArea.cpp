#include "M2/M2WireNavArea.h"

UM2NavArea_WireCost::UM2NavArea_WireCost(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    DefaultCost = 10.f;
    FixedAreaEnteringCost = 0.f;
    DrawColor = FColor(210, 205, 200);
}