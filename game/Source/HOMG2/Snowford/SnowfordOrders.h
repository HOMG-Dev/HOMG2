#pragma once

#include "CoreMinimal.h"
#include "Combat/CombatTypes.h"
#include "Snowford/SnowfordDeployment.h"

struct FSnowfordRocketSelection
{
    int32 Heavies=0, Rounds=0, Available=0, AssignedCount=0;
    int32 Assigned=INDEX_NONE, LastShooter=INDEX_NONE;
    float LastWallLost=-1000.f;
};

// Viewport selection is local to the player. Clearing it does not cancel a command.
struct FSnowfordOrderInput
{
    static constexpr int32 Team=0;
    static constexpr double RingRadiusCm=125.;
    static constexpr double DecalHalfWidth=RingRadiusCm*6./5.; // See order_material.py.
    static constexpr double DecalHalfDepth=22.;
    TOptional<FVector> Preview;
    FCombatRocketChoice Rocket;
    FSnowfordRocketSelection Rockets(const TArray<FCombatFighter>& Units) const;
    bool TargetingRocket() const {return Tool==EDeploymentControl::RocketOrder;}
    bool Targeting() const {return Tool!=EDeploymentControl::None;}
    bool Aiming() const {return Targeting() && bValidPointer && !bOverPanel;}
    ECombatOrder GroundOrder() const
    {
        return Tool==EDeploymentControl::AttackOrder?ECombatOrder::Attack:ECombatOrder::Move;
    }
    FVector TargetWallNormal(const FCombatFighter& F) const
    {
        if(Aiming())return TargetingRocket()?Rocket.WallNormal:FVector::ZeroVector;
        return F.Strike.OnWall()?F.Strike.WallNormal:FVector::ZeroVector;
    }
    TOptional<FVector> Destination(const FCombatFighter& F) const
    {
        if(TargetingRocket())return F.Id==Rocket.Shooter?Preview:TOptional<FVector>();
        if(Aiming())return Preview;
        if(F.Strike.Active())return F.Strike.Target;
        if(F.Order.Active())return F.Order.Anchor;
        return {};
    }
    TArray<int32> Selected;
    FDeploymentTarget Pressed;
    TOptional<FVector> RightArea;
    FVector2D Pointer=FVector2D(-1,-1),Start=FVector2D::ZeroVector,RightAt=FVector2D::ZeroVector;
    EDeploymentControl Tool=EDeploymentControl::None;
    bool bLeft=false,bAdd=false,bRight=false,bValidPointer=false,bOverPanel=false;
    bool bShiftLeft=false,bShiftRight=false;
    bool bControlLeft=false,bControlRight=false,bWholeSquad=false;
    float OrbitMotion=0,NoticeUntil=0;
    FString Notice;
    bool bError=false;
    bool IsBox() const
    {
        return bLeft && !Pressed.IsPanel() && !Targeting() && FVector2D::Distance(Start,Pointer)>5.;
    }
    FBox2D Rect() const
    {
        FBox2D Area(ForceInit);
        Area+=Start;
        Area+=Pointer;
        return Area;
    }
};
