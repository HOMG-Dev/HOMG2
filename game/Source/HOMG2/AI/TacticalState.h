#pragma once

#include "CoreMinimal.h"
#include "CombatRules.h"

// All times and observations are simulation values. This layer owns no Actors.
struct FCombatContact
{
    FVector Last=FVector::ZeroVector;
    float Stamp=-1000;
    int32 Enemy=INDEX_NONE;
    bool bVisual=false;
};

enum class EIntelSource : uint8 { None, Hearing, Incoming, Radio, Visual };
enum class EBattlePhase : uint8 { Search, Approach, Establish, Screen, Manoeuvre, Enter, Secure, Disengage, Regroup };
enum class EBattleDuty : uint8 { Scout, Guard, Support, Move, Point, Rescue, Replenish };
enum class EBodyStance : uint8 { Upright, LowRun, Crouched, Prone };
enum class EWeaponPosture : uint8 { Ready, Shoulder, Lean, Raised, AroundCorner, Braced };
enum class EFireIntent : uint8 { Direct, LastKnown, Area };
enum class EAmmoBand : uint8 { Stocked, Steady, Conserve, Critical, Empty };
enum class ETaskResult : uint8 { Moving, Ready, Blocked, Pinned, Dry, Busy };

struct FPersonalContact
{
    FCombatContact Report;
    EIntelSource Source=EIntelSource::None;
    float ReadyAt=0, LastVisual=-1000, LastFiring=-1000, LastChecked=-1000;
    float Confidence(float Now,float Memory) const
    {
        const float Weight=Source==EIntelSource::Visual?1.f:Source==EIntelSource::Radio?.81f:.46f;
        return Weight*FMath::Clamp(1.f-(Now-Report.Stamp)/Memory,0.f,1.f);
    }
};

struct FContactMessage
{
    FCombatContact Report;
    float Due=0, FiringAt=-1000;
    int32 Destination=INDEX_NONE, Vehicle=INDEX_NONE;
};

// A map can be arbitrarily translated or rotated. Only its adapter knows
// world-space deployment points or the number of named objectives.
struct FCombatLayout
{
    FVector Origin[2]={};
    FVector Middle=FVector::ZeroVector, Axis=FVector::ForwardVector;
    double Span=0.,Width=0.;
    FVector Forward(int Team) const {return Team?-Axis:Axis;}
    FVector Right(int Team) const {const auto F=Forward(Team);return FVector(-F.Y,F.X,0.);}
    void Build(const struct FCombatRouteProvider& Graph);
    FVector PatrolPoint(int Team,int Section,int Serial) const;
};

// Intent lifetime and progress survive local avoidance and interruptions.
struct FTravelMemory
{
    FVector Anchor=FVector::ZeroVector, LastGoal=FVector::ZeroVector;
    FVector Escape=FVector::ZeroVector, Avoid=FVector::ZeroVector;
    FVector Sample=FVector::ZeroVector, Course=FVector::ZeroVector;
    float SampleAt=-1000, CourseAt=-1000, TurnSince=-1;
    static bool ReturnsToStart(FVector Foot,FVector Bend,TConstArrayView<FVector> Path);
    void RecordCourse(FVector Foot,float Now);
    bool AwaitTurn(FVector Next,float Now,float Commit);
    double Travel=0.,Best=1.e9;
    float MeasuredAt=-1, LastGain=0, DetourUntil=0, AvoidUntil=0;
    float YieldUntil=0, NextSplit=0, NextCrossing=0;
    float NextRetry=0, RetryRouteAt=0;
    FVector FailedOrigin=FVector::ZeroVector, FailedGoal=FVector::ZeroVector;
    int32 FailedRevision=INDEX_NONE;
    int Failures=0, Side=0;
    void ResetLeg(FVector Foot,FVector Goal,double Walked,float Now);
    bool Observe(FVector Foot,FVector Goal,double Walked,float Now,float Interval);
};

struct FCombatMind
{
    TArray<FPersonalContact> Tracks;
    int32 Cursor=0;
    float Reaction=.24f, Discipline=.62f, Aggression=.55f, Patience=1.f;
    FRandomStream Cadence;
    float Nerve=1.f, SightScale=1.f, TreatmentScale=1.f, SupportWeight=0.f;
    float NextSense=0, NextThink=0;
    float EvadeUntil=0, DiveUntil=0, NextEvade=0, NextBlind=0, ProneUntil=0, NextProne=0, NextCrawl=0;
    float BlindUntil=0;
    int32 BlindSlot=INDEX_NONE;
    EAmmoBand AmmoBand=EAmmoBand::Stocked;
    int32 AffordableBurst(int Rounds,int Remaining,int Capacity)
    {
        if(Capacity<=0)return Rounds;
        const double Load=double(Remaining)/Capacity;
        constexpr double Floors[]={.60,.30,.10,.0001};
        int Band=0;
        while(Band<4 && Load<Floors[Band]+(Band<int(AmmoBand)?.06:0.))++Band;
        AmmoBand=EAmmoBand(Band);
        switch(AmmoBand)
        {
            case EAmmoBand::Stocked:return Rounds;
            case EAmmoBand::Steady:return FMath::Max(1,FMath::RoundToInt(Rounds*.65));
            case EAmmoBand::Conserve:return FMath::Min(Rounds,2);
            case EAmmoBand::Critical:return 1;
            default:return 0;
        }
    }
    FTravelMemory Travel;
    bool bVisible=false;
};

// Movement, exposure and the use of the weapon are independent channels.
struct FCombatBody
{
    EBodyStance Stance=EBodyStance::Upright;
    EWeaponPosture Weapon=EWeaponPosture::Ready;
    EFireIntent Intent=EFireIntent::Direct;
    float Yaw=0, PreviousYaw=0, Fold=0, Prone=0, Lift=0, Lean=0, Brace=0, Flinch=0;
    float Slope=0,Roll=0;
    float LeanSide=0, CrawlCycle=0, Settled=0, RaiseTime=.3f;
    FVector Forward() const {return FRotator(0,Yaw,0).Vector();}
    bool HandOnly() const {return Weapon==EWeaponPosture::Raised || Weapon==EWeaponPosture::AroundCorner;}
    // Horizontal and vertical clearance at the receiver. Both the cover
    // probe and the simulated muzzle use the same crouching rifle pose.
    static constexpr double OverHeight=144., SideHeight=101., SideReach=45., BarrelLength=63.;
    static FVector HandPort(FVector Foot,FVector Axis,int Side)
    {
        return Foot+FVector(-Axis.Y*SideReach*Side,Axis.X*SideReach*Side,Side?SideHeight:OverHeight);
    }
    static FVector HandMuzzle(FVector Port,FVector Aim)
    {
        return Port+(Aim-Port).GetSafeNormal()*BarrelLength;
    }
};

struct FCombatAssignment
{
    EBattleDuty Duty=EBattleDuty::Scout;
    EBattlePhase Phase=EBattlePhase::Search;
    ETaskResult Result=ETaskResult::Moving;
    FVector Goal=FVector::ZeroVector;
    FCombatContact Focus;
    bool bGoal=false, bCanMove=false, bCovering=false;
    float CommitUntil=0;
    int32 SupportingSquad=INDEX_NONE;
};

// One squad can split into several independently commanded parties. A zero
// order ID represents its autonomous members. IDs survive leadership changes.
struct FPartyPlan
{
    int32 Squad=INDEX_NONE, Leader=INDEX_NONE, Partner=INDEX_NONE;
    uint64 OrderId=0;
    TArray<int32> Members;
    TArray<int32> Base;
    EBattlePhase Phase=EBattlePhase::Search;
    FVector Centre=FVector::ZeroVector, Stage=FVector::ZeroVector, Objective=FVector::ZeroVector;
    FCombatContact Focus;
    float Since=0, NextPlan=0, NextSplit=0, LastSupport=-1000, LastProgress=0;
    float FocusSince=-1000;
    FVector Heading=FVector::ZeroVector;
    int32 FailedWing=0;
    float AvoidWingUntil=0;
    double BestDistance=1.e9;
    int32 InitialStrength=0, Wing=0, Serial=0, Cleared=0, Entry=INDEX_NONE, Bounds=0;
    bool bSupporting=false, bUseSmoke=false, bEstablished=false;
};

struct FTacticalVehicle
{
    FCombatVehicleSpec Spec;
    int32 Id=INDEX_NONE, Assigned=INDEX_NONE, Waypoint=0, Stores=0;
    FVector Foot=FVector::ZeroVector, Previous=FVector::ZeroVector, Aim=FVector::ZeroVector;
    FVector Goal=FVector::ZeroVector, LastImpact=FVector::ZeroVector;
    TArray<FVector> Path;
    float Health=100.f, Yaw=0, NextOrder=0, NextScan=0, NextFire=0, LastShot=-1000;
    FVector Home=FVector::ZeroVector;
    float LastSupply=-1000, LastReport=-1000, Travel=0, Stuck=0, HitAt=-1000, LoadingUntil=0;
    bool bReturning=false;
    FVector HullAxis() const {return FRotator(0,Yaw,0).Vector()*58.;}
    FVector Centre() const {return Foot+FVector(0,0,62.);}
    static constexpr double Radius=65.;
    bool BlocksBound(FVector Origin,FVector A,FVector B) const
    {
        // Allow a soldier already next to a hull to move away from it.
        const double Near=FMath::PointDistToSegmentSquared(Foot,A,B);
        return Near<FMath::Square(164.) && Near<FVector::DistSquared(Origin,Foot);
    }
    bool Active() const {return Health>0.f;}
};

struct FCombatSlot
{
    int32 Team=0,Squad=0,Number=0,Local=0;
    ECombatRole Role=ECombatRole::Infantry;
    FVector Offset=FVector::ZeroVector;
};

struct FCombatCommandSeat
{
    int32 Team=0, Commander=0;
    uint64 Sequence=0;
};

struct FCombatSound
{
    FVector Location=FVector::ZeroVector;
    float Time=0, Range=0;
    int32 Source=INDEX_NONE;
};
