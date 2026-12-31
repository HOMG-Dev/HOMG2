#pragma once
#include "CoreMinimal.h"

struct FCombatWorldState;
struct FCombatRouteProvider;
struct FCombatFighter;

struct FTacticalCell
{
    float Fire=0, HeatAt=0, Danger=0, DangerAt=-1000, HazardUntil=0;
    float Cost(float Time,float HalfLife) const;
};

struct FCombatPortal
{
    FVector Outside=FVector::ZeroVector, Inside=FVector::ZeroVector;
    int32 Sector=INDEX_NONE;
};

// Coarse costs inform route choice. Collision and exact sight tests remain
// with the map adapter, including the final check before each step or shot.
struct FTacticalMap
{
    static constexpr double Size=350.;
    static FIntPoint Cell(FVector P) {return {int32(FMath::FloorToInt(P.X/Size)),int32(FMath::FloorToInt(P.Y/Size))};}
    TMap<FIntPoint,FTacticalCell> Fields[2];
    TMap<FIntPoint,TArray<int32>> CoverBuckets, People, Posts;
    TArray<FCombatPortal> Entrances;
    TArray<FVector> Sectors;
    float HalfLife=4.6f, NextUpdate=0;
    int32 Revision=0;
    mutable TMap<uint64,float> RoadLengths;
    float CrossingCost(const FCombatRouteProvider& Graph,int A,int B) const;
    void Rebuild(const FCombatRouteProvider& Map);
    void Locate(const FCombatWorldState& World);
    void Refresh(const FCombatWorldState& World,const FCombatRouteProvider& Map);
    void Stamp(int32 Team,FVector Where,float Time,float Force);
    void Hazard(int32 Team,FVector Where,float Until);
    float Cost(int32 Team,FVector P,float Now) const;
    float PathRisk(int32 Team,FVector A,FVector B,float Now) const;
    int32 StandingNode(const FCombatRouteProvider& Graph,FVector Desired,bool Exact) const;
    void NearbyPosts(FVector P,double Radius,TArray<int32>& Out) const;
    void NearbyCover(FVector P,double Radius,TArray<int32>& Out) const;
    void NearbyActors(FVector P,double Radius,TArray<int32>& Out) const;
};

struct FRouteRisk
{
    const FTacticalMap* Map=nullptr;
    int32 Team=0;
    float Now=0.f;
    bool bVehicle=false;
    float Cost(FVector A,FVector B) const {return Map?Map->PathRisk(Team,A,B,Now):0.f;}
};
