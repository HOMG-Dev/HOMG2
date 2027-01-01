#pragma once

#include "CoreMinimal.h"
#include "AI/TacticalMap.h"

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
    enum class EKind : uint8 { Solid, Low, Corner, Window };
    EKind Kind=EKind::Solid;
    float Height=150.f;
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
    virtual void RefreshGeometry(const struct FCombatGeometryChange& Change) {}
    virtual void RestoreGeometry() {}
    virtual FVector Ground(FVector P) const=0;
    virtual bool CanPass(FVector A,FVector B) const=0;
    // The vehicle's two track centres must fit alongside the body.
    bool CanDrive(FVector A,FVector B) const
    {
        if(IsIndoor(A) || IsIndoor(B) || FMath::Abs(A.Z-B.Z)>68.)return false;
        const FVector Axis=(B-A).GetSafeNormal2D();
        const FVector Side(-Axis.Y*48.,Axis.X*48.,0.);
        return CanPass(A,B) && CanPass(A+Side,B+Side) && CanPass(A-Side,B-Side);
    }
    virtual bool Sees(FVector A,FVector B,FHitResult* Impact=nullptr) const=0;
    virtual int32 Nearest(FVector P,bool CheckPath=true) const=0;
    virtual TArray<FVector> Plan(FVector Start,FVector Destination,const TArray<FVector>& Friends,
        TOptional<FVector> Threat,int Lane,bool Cautious) const=0;
    virtual TArray<FVector> TacticalPath(FVector Start,FVector Goal,const TArray<FVector>& Friends,
        TOptional<FVector> Threat,int Lane,bool Cautious,const FRouteRisk& Risk) const
        {return Plan(Start,Goal,Friends,Threat,Lane,Cautious);}
    virtual bool Road(FVector Pos) const=0;
    // A path edge can span a whole carriageway between two dry waypoints.
    // The walking controller also checks every actual step after steering.
    bool CrossesRoad(FVector A,FVector B,double Interval=75.) const
    {
        const int Count=FMath::Max(1,FMath::CeilToInt(FVector::Dist2D(A,B)/Interval));
        for(int I=1;I<=Count;++I)
            if(Road(Ground(FMath::Lerp(A,B,double(I)/Count))))return true;
        return false;
    }
    virtual bool Sheltered(FVector Pos,FVector Threat) const=0;
    virtual bool FireStep(int32 Slot,FVector Threat,FVector& Exposed) const=0;
    virtual bool IsIndoor(FVector Pos) const=0;

    // Objective markers are optional. Navigation and search use graph geometry.
    virtual int32 ObjectiveCount() const {return 0;}
    virtual FVector ObjectiveCenter(int32 Objective) const {return FVector::ZeroVector;}
    virtual bool ContainsObjective(int32 Objective,FVector Pos) const {return false;}
    virtual bool MayTargetObstacle(FVector P) const {return false;}
    virtual FVector SpawnPoint(int32 Team,int32 Slot) const=0;
    virtual bool IsCloseQuartersArea(FVector Pos) const=0;
};
