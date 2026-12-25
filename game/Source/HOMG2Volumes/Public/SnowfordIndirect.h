#pragma once

#include "CoreMinimal.h"

class UWorld;

// Local kit samples and the XY indirection table are immutable for a map.
struct FSnowfordOcclusion
{
    TArray<uint32> Samples;
    TArray<uint32> Lots;
    FIntPoint MinCell;
    FIntPoint Extent;
    static constexpr int32 CellSize=128;
};

// Only building transforms, active openings and their start times change during play.
class HOMG2VOLUMES_API ISnowfordIndirect
{
public:
    static TSharedPtr<ISnowfordIndirect> Create(UWorld* World, TSharedRef<const FSnowfordOcclusion> Data);
    virtual ~ISnowfordIndirect() = default;
    // Empty rows deactivate this extension even if the renderer still owns a view.
    virtual void Update(TArray<FVector4f>&& Rows) = 0;
};
