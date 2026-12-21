#pragma once

#include "CoreMinimal.h"
#include "Combat/CombatTypes.h"
#include "Snowford/SnowfordDeployment.h"

// Viewport selection is local to the player. Clearing it does not cancel a command.
struct FSnowfordOrderInput
{
    static constexpr int32 Team=0;
    static constexpr double RingRadiusCm=125.;
    static constexpr double DecalHalfWidth=RingRadiusCm*6./5.; // See order_material.py.
    static constexpr double DecalHalfDepth=22.;
    TOptional<FVector> Preview;
    bool Aiming() const { return Tool!=ECombatOrder::Auto && bValidPointer && !bOverPanel; }
    TOptional<FVector> Destination(const FCombatOrder& Order) const
    {
        if(Aiming())return Preview;
        if(Order.Active())return Order.Anchor;
        return {};
    }
    TArray<int32> Selected;
    FDeploymentTarget Pressed;
    TOptional<FVector> RightArea;
    FVector2D Pointer=FVector2D(-1,-1),Start=FVector2D::ZeroVector,RightAt=FVector2D::ZeroVector;
    ECombatOrder Tool=ECombatOrder::Auto;
    bool bLeft=false,bAdd=false,bRight=false,bValidPointer=false,bOverPanel=false;
    bool bShiftLeft=false,bShiftRight=false;
    float OrbitMotion=0,NoticeUntil=0;
    FString Notice;
    bool bError=false;
    bool IsBox() const
    {
        return bLeft && !Pressed.IsPanel() && Tool==ECombatOrder::Auto && FVector2D::Distance(Start,Pointer)>5.;
    }
    FBox2D Rect() const
    {
        FBox2D Area(ForceInit);
        Area+=Start;
        Area+=Pointer;
        return Area;
    }
};
