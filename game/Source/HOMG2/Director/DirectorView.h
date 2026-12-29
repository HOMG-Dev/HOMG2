#pragma once

#include "CoreMinimal.h"
#include "Combat/CombatTypes.h"

// The player rig orbits a pivot. Its optical pitch is independent of its boom.
struct FBattleDirectorPose
{
    FVector Pivot=FVector::ZeroVector;
    FRotator Look=FRotator::ZeroRotator;
    double EyeHeight=14500.;
    double Radius=17000.;
    float FOV=62.f;

    FVector Eye() const
    {
        const double Back=FMath::Sqrt(FMath::Max(0.,Radius*Radius-EyeHeight*EyeHeight));
        return Pivot-FRotator(0.,Look.Yaw,0.).Vector()*Back+FVector(0,0,EyeHeight);
    }
};

// Borrowed only during Tick. The director cannot issue orders, advance a
// projectile, draw from simulation randomness or consume a combat event.
struct IDirectorObservation
{
    virtual ~IDirectorObservation()=default;
    virtual const FCombatWorldState& View() const=0;
    virtual FVector Facing(const FCombatFighter& Unit) const=0;
    virtual FVector Body(const FCombatFighter& Unit) const=0;
    virtual bool Indoors(FVector Point) const=0;
    virtual bool ClearTravel(FVector From,FVector To) const=0;
    virtual double Transmission(FVector Eye,FVector Point) const=0;
};

struct IDirectorCameraHost
{
    virtual ~IDirectorCameraHost()=default;
    virtual bool Paused() const=0;
    virtual double Aspect() const=0;
    virtual FBattleDirectorPose ReadPose() const=0;
    virtual void Apply(const FBattleDirectorPose& Pose,bool bCut)=0;
#if WITH_EDITOR
    virtual uint64 RequestCapture(uint64 Frame,float Time,int32 Sequence)=0;
#endif
};
