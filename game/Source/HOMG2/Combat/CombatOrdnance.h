#pragma once

#include "CoreMinimal.h"

#include "CombatRules.h"
enum class ECombatPayload : uint8 { Frag, Smoke, RPG };
enum class EImpactGround : uint8 { None, Soil, Pavement, Dressing };
enum class ECombatRequest : uint8 { Attack, Advance, Withdraw, Evacuate, PlayerStrike, Vehicle, Crossing, DepotScreen };

// A surface designation is independent of both a unit's movement order and any
// particular throw animation. It can survive a cancelled windup, never a launch.
enum class ERocketCheck : uint8
{
    Unavailable, Empty, Assigned, NoGround, WallGone, TooClose, TooFar, Blocked, Friendly, Clear
};

struct FCombatRocketChoice
{
    ERocketCheck Check=ERocketCheck::Unavailable;
    int32 Shooter=INDEX_NONE;
    double Distance=0.;
    FVector WallNormal=FVector::ZeroVector;
    bool Valid() const { return Check==ERocketCheck::Clear && Shooter!=INDEX_NONE; }
};

struct FCombatRocketTask
{
    static constexpr double MinRange=2450., MaxRange=32000.;
    TOptional<FVector> Target;
    // Zero means ground. A wall retains both the picked elevation and facing
    // even if a new procedural mesh replaces the original facade.
    FVector WallNormal=FVector::ZeroVector;
    bool OnWall() const { return Active() && !WallNormal.IsZero(); }
    int32 SpreadSeed=0;
    float LastWallLost=-1000.f;
    ERocketCheck Lane=ERocketCheck::Clear;
    float LastLaunch=-1000.f;
    bool Active() const { return Target.IsSet(); }
};

// Gameplay damage and how much terrain it can disturb are separate properties.
// Footprint is derived from the integrated blast strength, not just peak damage.
struct FCombatBlastProfile
{
    float Radius, PeakDamage, GroundCoupling;
    static FCombatBlastProfile For(ECombatPayload Kind)
    {
        switch(Kind)
        {
            case ECombatPayload::RPG: return {1000.f,92.f,1.f};
            case ECombatPayload::Frag:return {455.f,110.f,.70f};
            default:return {};
        }
    }
    float ExcavationRadius() const
    {
        return .185f*Radius*FMath::Sqrt(PeakDamage/92.f)*GroundCoupling;
    }
};

// Per life inventory. A rescue continues the same life and preserves these counts.
struct FCombatLoadout
{
    ECombatRole Role=ECombatRole::Infantry;
    int32 Frags=4, Smokes=2, Rounds=0;

    FCombatWeaponSpec Weapon;
    double PaceScale=1.;

    static FCombatLoadout FromSpec(ECombatRole InRole,const FCombatRoleSpec& Spec)
    {
        return {InRole,Spec.Frags,Spec.Smokes,Spec.Rockets,Spec.Weapon,Spec.PaceScale};
    }
    static FCombatLoadout For(ECombatRole InRole)
    {
        return FromSpec(InRole,FCombatRuleSet{}.ForRole(InRole));
    }
    bool IsHeavy() const { return Role==ECombatRole::Heavy; }
    int32 Capacity() const { return Weapon.Magazine; }
    int32 MinBurst() const { return Weapon.BurstMin; }
    int32 MaxBurst() const { return Weapon.BurstMax; }
    int32 Remaining(ECombatPayload Kind) const
    {
        if(Kind==ECombatPayload::Smoke)return Smokes;
        if(Kind==ECombatPayload::RPG)return IsHeavy()?Rounds:0;
        return Frags;
    }
    bool Spend(ECombatPayload Kind)
    {
        if(Remaining(Kind)<=0)return false;
        if(Kind==ECombatPayload::Smoke)--Smokes;
        else if(Kind==ECombatPayload::RPG)--Rounds;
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
    int32 VehicleTarget=INDEX_NONE;
    FVector Start=FVector::ZeroVector;
    FVector End=FVector::ZeroVector;
    // The original area report is frozen before dispersion. End is a point
    // along the chosen launch ray. Neither one steers the body after release.
    TOptional<FVector> RocketAim;
    bool bAimThroughSmoke=false;
    bool bWallStrike=false;
    FVector DesignatedSight() const {return ReservedArea()+FVector(0.,0.,bWallStrike?0.:90.);}
    const FVector& ReservedArea() const { return RocketAim.IsSet()?RocketAim.GetValue():End; }
    // Scale the sampled error, including the short-range cutoff, exactly once.
    static constexpr float RocketErrorScale=.5f;
    static float FragErrorCm(float Pressure){return 1.12f*(75.f+Pressure*1.4f);}
    static double DesignatedRadius(double Sample);
    static FVector RocketScatter(FRandomStream& Stream,float Range,float Pressure,float Age,float Cloud);
    float Release=0, Flight=0, Fuse=0;
    // Stable identity time for launch, flight and impact camera continuity.
    float StoryStamp=0.f;
    float AimHeight=5.8f; // Snapshot target height above ground. Diagnostics may still aim at the ground.
    FVector Position=FVector::ZeroVector, Previous=FVector::ZeroVector;
    FVector Velocity=FVector::ZeroVector, Angular=FVector::ZeroVector;
    FVector Acceleration=FVector::ZeroVector;
    FQuat Rotation=FQuat::Identity, PreviousRotation=FQuat::Identity;
    FVector ImpactNormal=FVector::UpVector;
    int32 Bounces=0;
    bool bResting=false;
    // Optional diagnostic snapshot of the planned lane, frozen at release.
    TSharedPtr<const struct FCombatCrossing> ScreenTrace;
    bool bCoveredFrag=false; // preserve the original reason across windup
    bool bFromPeek=false; // Return to the same cover slot after launching or cancelling.
    // Constant game speed in cm/s. No thrust phases, drag, drop or homing.
    static constexpr double RocketSpeed=22500.;
    static float DamageRadiusFor(ECombatPayload Payload){return FCombatBlastProfile::For(Payload).Radius;}
    static float WindupFor(ECombatPayload Payload){return Payload==ECombatPayload::RPG?.86f:.68f;}
    bool IsRocket() const {return Kind==ECombatPayload::RPG;}
    bool IsDepotScreen() const {return Kind==ECombatPayload::Smoke && Purpose==ECombatRequest::DepotScreen;}
    bool IsPlayerStrike() const {return IsRocket() && Purpose==ECombatRequest::PlayerStrike;}
    static constexpr double RocketRadius=5.8;
    double Radius() const {return IsRocket()?RocketRadius:Kind==ECombatPayload::Smoke?4.7:4.1;}
    double GroundOffset() const {return IsRocket()?AimHeight:10.;}
    float Arrival() const {return Release+(IsRocket()?Flight:Fuse);}
    void Launch(FVector Origin,float Seconds,double Gravity);
    FVector DisplayPoint(float Alpha) const {return FMath::Lerp(Previous,Position,double(Alpha));}
};

// A wake stays in world space after the projectile has left. VFX
// evolution uses render time, independent from gameplay RNG and visibility.
struct FCombatWake
{
    FVector A,B;
    float Born=0, Until=0;
    bool bExhaust=false;
    static constexpr float Lifetime=4.6f;
};

struct FCombatSmoke
{
    FVector Origin=FVector::ZeroVector;
    float Born=0;
    int32 Owner=INDEX_NONE;
    float StoryStamp=0.f;
    static constexpr float FullRadiusAt=2.5f, FadeAt=13.f, Lifetime=18.f;
    static constexpr float BlockThreshold=.64f;
    float Density(float Time) const
    {
        const float Age=Time-Born;
        return FMath::SmoothStep(0.f,1.65f,Age)*(1.f-FMath::SmoothStep(FadeAt,Lifetime,Age));
    }
    float Radius(float Time) const
    {
        return 710.f*FMath::Lerp(.17f,1.f,FMath::SmoothStep(0.f,FullRadiusAt,Time-Born));
    }
    FVector Center(float Time) const { return Origin+FVector(0,0,Radius(Time)*.185); }
    FVector Extent(float Time) const { return FVector(1.,1.,.51)*Radius(Time); }
    bool Contains(FVector Point,float Time,double Margin=0.) const
    {
        if(Density(Time)<BlockThreshold)return false;
        const FVector Size=Extent(Time)-FVector(Margin);
        return Size.GetMin()>0. && ((Point-Center(Time))/Size).SizeSquared()<1.;
    }
    // Fraction of vision lost along the actual segment. A cloud behind either
    // endpoint or below an elevated sightline cannot obscure that sightline.
    float Opacity(FVector A,FVector B,float Time) const;
};

struct FCombatBlast
{
    FVector Origin=FVector::ZeroVector;
    float Born=0;
    ECombatPayload Kind=ECombatPayload::Frag;
    FVector Normal=FVector::UpVector;
    EImpactGround Ground=EImpactGround::None;
    float CraterRadius=0.f;
    // Presentation-only ownership preserves the causal launch -> impact chain.
    int32 Owner=INDEX_NONE;
    float Release=0.f;
    float StoryStamp=0.f;
    // Exact hostile fighters that received damage from this blast. The
    // director uses this causal list when it follows the consequence.
    TArray<int32> Affected;
    // Cosmetic record only. The last residual puff can start 0.9 s after
    // the delayed emitter fires, then live for up to 16 seconds.
    static constexpr float ResidualDelay=.15f, EmitTime=.9f, PuffLife=16.f;
    static constexpr float MaximumLifetime=ResidualDelay+EmitTime+PuffLife;
};
