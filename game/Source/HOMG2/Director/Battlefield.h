#pragma once

#include "Director/DirectorView.h"

namespace BattleCinema
{
// Each end of a contested stretch of ground has a core, nearby support and
// a direction of travel. Indices always refer to the actual combat roster.
struct FBank
{
    int32 Core=INDEX_NONE;
    uint32 Members=0;
    FVector Point=FVector::ZeroVector;
    FVector Facing=FVector::ZeroVector;
    FVector Velocity=FVector::ZeroVector;
    double Support=0.;
    double Pressure=0.;
    double Span=0.;
    bool bStanding=false;
};

struct FFront
{
    FBank Side[2];
    FVector Centre() const {return (Side[0].Point+Side[1].Point)*.5;}
    double Separation() const {return FVector::Dist2D(Side[0].Point,Side[1].Point);}
    double SharedFrame() const {return 1.-FMath::SmoothStep(2050.,3550.,Separation());}
    bool Valid() const {return Side[0].Core!=INDEX_NONE && Side[1].Core!=INDEX_NONE;}
    bool Contested() const {return Side[0].bStanding && Side[1].bStanding;}
    double Contact=0.;
    double Closing=0.;
    double Strength=0.;
};

struct FFormation
{
    FVector Centre=FVector::ZeroVector;
    FVector Team[2]={FVector::ZeroVector,FVector::ZeroVector};
    int32 Count[2]={};
    double Spread=0.;
    uint32 VisibleSet=0;
};

struct FVisit
{
    FVector Centre=FVector::ZeroVector;
    FVector End[2]={FVector::ZeroVector,FVector::ZeroVector};
    double Time=-1000.;
    int32 NearSide=INDEX_NONE;
};

struct FField
{
    static constexpr int32 Capacity=FCombatRoster::Total;
    struct FPerson
    {
        FVector Point=FVector::ZeroVector;
        FVector Forward=FVector::ZeroVector;
        FVector Velocity=FVector::ZeroVector;
        double Presence=0.;
        double Incoming=0.;
        bool bInside=false;
    };
    FPerson People[Capacity];
    FFormation Formation;
    FVisit Previous[3];
    FFront Front;
    bool bInitialised=false;

    void Sample(const IDirectorObservation& Scene,double Dt);
    bool Choose(const IDirectorObservation& Scene,double Time);
    void Follow(const IDirectorObservation& Scene,double Dt);
    int32 ReceivingSide(double Time) const;
    void Remember(double Time,int32 NearSide);
private:
    FFront ReadFront(const FCombatWorldState& World,int32 Blue,int32 Red) const;
};
}
