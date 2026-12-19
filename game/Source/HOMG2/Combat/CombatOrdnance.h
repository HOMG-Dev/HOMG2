#pragma once

#include "CoreMinimal.h"

enum class ECombatRole : uint8 { Infantry, Heavy };
enum class ECombatPayload : uint8 { Frag, Smoke, Launcher };
enum class ECombatRequest : uint8 { Attack, Advance, Withdraw, Evacuate };

// Per life inventory. A rescue continues the same life and preserves these counts.
struct FCombatLoadout
{
    ECombatRole Role=ECombatRole::Infantry;
    int32 Frags=2, Smokes=1, Rounds=0;

    static FCombatLoadout For(ECombatRole InRole)
    {
        return InRole==ECombatRole::Heavy ? FCombatLoadout{InRole,4,3,3} : FCombatLoadout{};
    }
    bool IsHeavy() const { return Role==ECombatRole::Heavy; }
    int32 Capacity() const { return IsHeavy()?60:24; }
    int32 MinBurst() const { return IsHeavy()?6:3; }
    int32 MaxBurst() const { return IsHeavy()?9:5; }
    int32 Remaining(ECombatPayload Kind) const
    {
        if(Kind==ECombatPayload::Smoke)return Smokes;
        if(Kind==ECombatPayload::Launcher)return IsHeavy()?Rounds:0;
        return Frags;
    }
    bool Spend(ECombatPayload Kind)
    {
        if(Remaining(Kind)<=0)return false;
        if(Kind==ECombatPayload::Smoke)--Smokes;
        else if(Kind==ECombatPayload::Launcher)--Rounds;
        else --Frags;
        return true;
    }
};

struct FCombatThrow
{
    ECombatPayload Kind=ECombatPayload::Frag;
    ECombatRequest Purpose=ECombatRequest::Attack;
    int32 Owner=INDEX_NONE;
    int32 Beneficiary=INDEX_NONE;
    FVector Start=FVector::ZeroVector;
    FVector End=FVector::ZeroVector;
    float Release=0, Flight=0, Arch=0;
    FVector HandOffset=FVector::ZeroVector;

    static float WindupFor(ECombatPayload Payload) {return Payload==ECombatPayload::Launcher?.86f:.68f;}
    float Arrival() const { return Release+Flight; }
    FVector At(float T) const
    {
        const double U=FMath::Clamp(double(T),0.,1.);
        return FMath::Lerp(Start,End,U)+FVector(0,0,4.*Arch*U*(1.-U));
    }
    // Blend from the animated hand/muzzle in the first few frames. The path
    // used for collision and damage stays independent of the renderer.
    FVector VisualAt(float T) const
    {
        return At(T)+HandOffset*(1.f-FMath::SmoothStep(0.f,.11f,T*Flight));
    }
};

struct FCombatSmoke
{
    FVector Origin=FVector::ZeroVector;
    float Born=0;
    static constexpr float Lifetime=18.f;
    static constexpr float BlockThreshold=.64f;
    float Density(float Time) const
    {
        const float Age=Time-Born;
        return FMath::SmoothStep(0.f,1.65f,Age)*(1.f-FMath::SmoothStep(13.f,Lifetime,Age));
    }
    float Radius(float Time) const
    {
        return 710.f*FMath::Lerp(.17f,1.f,FMath::SmoothStep(0.f,2.5f,Time-Born));
    }
    FVector Center(float Time) const { return Origin+FVector(0,0,Radius(Time)*.185); }
    FVector Extent(float Time) const { return FVector(1.,1.,.51)*Radius(Time); }
    // Fraction of vision lost along the actual segment. A cloud behind either
    // endpoint or below an elevated sightline cannot obscure that sightline.
    float Opacity(FVector A,FVector B,float Time) const;
};

struct FCombatBlast
{
    FVector Origin=FVector::ZeroVector;
    float Born=0;
    ECombatPayload Kind=ECombatPayload::Frag;
    static constexpr float Lifetime=2.1f;
};
