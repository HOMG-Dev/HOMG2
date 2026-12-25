#pragma once

#include "CoreMinimal.h"
#include "SnowfordIndirect.h"

class UCombatDestructionComponent;
class URectLightComponent;
struct FCombatGeometryChange;

// The simulation owns the geometry. These values only control indirect lighting.
class FSnowfordLighting final : public TSharedFromThis<FSnowfordLighting>
{
public:
    bool Bind(UCombatDestructionComponent& Structures);
    void Enable(bool bEnable);
private:
    struct FKit
    {
        int32 Width,Depth,Height,Columns,Rows,Levels,Offset;
    };
    struct FBuilding
    {
        FTransform Pose;
        int32 Kit;
        bool bDown=false;
        TArray<FVector4f> Openings;
    };
    bool ReadKits();
    void OnChange(const FCombatGeometryChange& Change);
    void Restore();
    void Publish();
    void HideHallLights(bool bHide);
    TWeakObjectPtr<UWorld> World;
    TSharedRef<FSnowfordOcclusion> Data=MakeShared<FSnowfordOcclusion>();
    TArray<FKit> Kits;
    TArray<FBuilding> Buildings;
    TArray<TWeakObjectPtr<URectLightComponent>> HallLights;
    TSharedPtr<ISnowfordIndirect> View;
    bool bTrace=false;
    bool bLightsHidden=false;
};
