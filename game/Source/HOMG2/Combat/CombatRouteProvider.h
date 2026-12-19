#pragma once

#include "CoreMinimal.h"

/** A sampled walkable point in a map-provided tactical graph. */
struct FCombatStreetPoint
{
    FVector Foot=FVector::ZeroVector;
    TArray<int32> Nearby;
    uint8 CoverMask=0;
    bool bRoad=false;
    FCombatStreetPoint()=default;
    explicit FCombatStreetPoint(FVector InPoint):Foot(InPoint){}
};

/** Cover point discovered from the map's real collision geometry. */
struct FCombatCover
{
    FVector Foot=FVector::ZeroVector;
    FVector Normal=FVector::ZeroVector;
    FName Surface;
};

/**
 * Contract between shared combat logic and a particular map. The map owns
 * collision, cover surveying, route finding, objectives and deployment points.
 */
struct FCombatRouteProvider
{
    virtual ~FCombatRouteProvider()=default;
    UWorld* World=nullptr;
    TArray<FCombatStreetPoint> Nodes;
    TArray<FCombatCover> Cover;
    FCollisionQueryParams Geometry;

    virtual void Build(UWorld* Map)=0;
    virtual FVector Ground(FVector P) const=0;
    virtual bool CanPass(FVector A,FVector B) const=0;
    virtual bool Sees(FVector A,FVector B,FHitResult* Impact=nullptr) const=0;
    virtual int32 Nearest(FVector P,bool CheckPath=true) const=0;
    virtual TArray<FVector> Plan(FVector Start,FVector Destination,const TArray<FVector>& Friends,
        TOptional<FVector> Threat,int Lane,bool Cautious) const=0;
    virtual bool Road(FVector Pos) const=0;
    virtual bool Sheltered(FVector Pos,FVector Threat) const=0;
    virtual bool FireStep(int32 Slot,FVector Threat,FVector& Exposed) const=0;
    virtual bool IsIndoor(FVector Pos) const=0;

    virtual FVector ObjectiveCenter(int32 Objective) const=0;
    virtual bool ContainsObjective(int32 Objective,FVector Pos) const=0;
    virtual FVector SpawnPoint(int32 Team,int32 Slot) const=0;
    virtual FVector RallyPoint(int32 Team,int32 Approach) const=0;
    virtual FVector AssignedPoint(int32 Team,int32 Objective,int32 Member) const=0;
    virtual FVector DoorScreenPoint(int32 Team,int32 Objective,int32 Member) const=0;
    virtual bool IsCloseQuartersArea(FVector Pos) const=0;
};
