#pragma once
#include "CoreMinimal.h"
#include "Combat/CombatOrdnance.h"

DECLARE_LOG_CATEGORY_EXTERN(LogCombat,Log,All);

// Existing soldiers retain their IDs when reinforcements are appended.
struct FCombatRoster
{
    static constexpr int32 OriginalSquadSize=7;
    static constexpr int32 SquadSize=8;
    static constexpr int32 Total=2*SquadSize;
    static constexpr int32 SoldierId(int32 Team,int32 Number)
    {
        return Number<OriginalSquadSize?Team*OriginalSquadSize+Number:
            2*OriginalSquadSize+2*(Number-OriginalSquadSize)+Team;
    }
    static constexpr int32 TeamFor(int32 Id)
    {
        return Id<2*OriginalSquadSize?Id/OriginalSquadSize:(Id-2*OriginalSquadSize)%2;
    }
    static constexpr int32 NumberFor(int32 Id)
    {
        return Id<2*OriginalSquadSize?Id%OriginalSquadSize:OriginalSquadSize+(Id-2*OriginalSquadSize)/2;
    }
};

enum class ECombatAction : uint8
{
    Deploy, Move, Bound, Flank, GetCover, CoverFire, Shoot, Aim, Reload, Retreat,
    Recover, Rescue, Aid, Bandage, Wounded, Lost, Hold, Look, Search,
    Hide, Peek, Retract, Scatter, Engage, Drag, Dragged, ThrowFrag, ThrowSmoke, Launch, BlindFire
};

struct FCombatContact
{
    FVector Last=FVector::ZeroVector;
    float Stamp=-1000;
    int32 Enemy=INDEX_NONE;
    bool bVisual=false;
};

struct FCombatEvacuation
{
    int32 Slot=INDEX_NONE;
    FVector Threat=FVector::ZeroVector;
    FVector PatientSpot=FVector::ZeroVector, MedicSpot=FVector::ZeroVector, Pickup=FVector::ZeroVector;
    // Breadcrumbs keep the casualty behind the helper even when rounding a corner.
    TArray<FVector> Trail;
    float Started=0, LastProgress=0, Lowering=-1, Dropped=-1;
    double Distance=0;
};

struct FCombatSquad
{
    FCombatContact Radio;
    FCombatContact Contacts[FCombatRoster::SquadSize];
    // Snapshots of visually confirmed hostile fire. Hearing a report alone
    // provides no aim point for a support weapon.
    FCombatContact ObservedFire[FCombatRoster::SquadSize];
    float NextSmoke=0, NextAttack=0;
    int32 ScreenGroup=INDEX_NONE;
    float ScreenFrom=0, ScreenUntil=0;
    float Cohesion=100, SwitchAfter=0, LastSupport[2]={-1000,-1000};
    float NextCoordination=0;
    int32 MovingGroup=0;
    int32 Helper=-1, Casualty=-1;
    FCombatEvacuation Evac;
    bool bWithdrawing=false;
    float ContactSince=-1000;
    float RallyUntil=0, NextWithdrawal=0;
};

enum class ECoverMove : uint8 { Scatter, Advance, Withdraw };

struct FCombatPosition
{
    int32 Slot=INDEX_NONE;
    FVector Hide=FVector::ZeroVector, Fire=FVector::ZeroVector;
    FCombatContact Watch;
    bool bReady=false;
    bool Valid() const {return Slot!=INDEX_NONE;}
};

struct FCombatObjective
{
    FVector Center;
};

// Long-lived player intent remains independent of the short actions chosen by the AI.
enum class ECombatOrder : uint8 { Auto, Move, Attack };

struct FCombatOrder
{
    ECombatOrder Kind=ECombatOrder::Auto;
    FVector Anchor=FVector::ZeroVector;
    FVector Slot=FVector::ZeroVector;
    // A command stores a fixed area, never a moving actor or a firing solution.
    int32 Objective=INDEX_NONE;
    bool bArrived=false;
    bool bClearing=false;
    static constexpr double AreaRadius=1500.;
    bool Active() const { return Kind!=ECombatOrder::Auto; }
    bool Attacking() const { return Kind==ECombatOrder::Attack; }
};

// Per-soldier threat memory. Only observations and incoming fire update it.
// A momentary break in sight while crouching must not restart an old run.
struct FCombatPressure
{
    static constexpr double CloseRange=1450.;
    FVector PinOrigin=FVector::ZeroVector;
    float LastVisual=-1000.f;
    float LastBearing[FCombatRoster::SquadSize];
    FCombatPressure()
    {
        for(float& Bearing:LastBearing)Bearing=-1000.f;
    }
    float HoldUntil=0;
    FVector LastShelter=FVector::ZeroVector;
    float LeftShelter=-1000.f;
    float RegroupUntil=0;
    void LeaveShelter(FVector Point,float Now)
    {
        LastShelter=Point;
        LeftShelter=Now;
    }
    float CloseUntil=-1000.f, CrossfireUntil=-1000.f;
    float PauseUntil=-1000.f;
    bool bLocalDanger=false;
    // Stay within a single nearby piece of protection during one contact.
    bool CanReachWhilePinned(FVector P) const
    {
        return FVector::DistSquared2D(P,PinOrigin)<=FMath::Square(275.);
    }
    bool Pinned(float Now) const {return Now<CloseUntil || Now<CrossfireUntil;}
};

struct FCombatFighter
{
    FCombatOrder Order;
    FCombatRocketTask Strike;
    FCombatPressure Pressure;
    int32 Id=0, Team=0, Group=0, Lane=0, Number=0, Target=-1;
    FVector Foot=FVector::ZeroVector, Move=FVector::ZeroVector, AimPoint=FVector::ZeroVector;
    FVector FinalGoal=FVector::ZeroVector;
    FVector SearchPoint=FVector::ZeroVector;
    float SearchUntil=0, LastSurvey=-1000;
    int32 SearchIndex=0;
    FVector PreviousFoot=FVector::ZeroVector;
    TArray<FVector> Path;
    int32 Step=0;
    FCombatContact Seen;
    FCombatPosition Position;
    FCombatContact BurstTarget;
    FCombatContact CloseContact;
    FCombatLoadout Kit;
    FCombatThrow Pending;
    float NextThrow=0;
    int32 AvailableRockets() const
    {
        // An autonomous launch already winding up may spend its round first.
        return Kit.Remaining(ECombatPayload::RPG)-(Pending.Owner==Id && Pending.IsRocket()?1:0);
    }
    bool Throwing() const {return Action==ECombatAction::ThrowFrag || Action==ECombatAction::ThrowSmoke || Action==ECombatAction::Launch;}
    ECombatAction Action=ECombatAction::Deploy;
    float Health=100,Stamina=100,Suppression=0,Organisation=100;
    float NextShot=0,LastShot=-100,LastHit=-100,LastAction=0,LastThreat=-100,LastIncoming=-100;
    // Attribution only. A near miss supplies no coordinates for an attack.
    int32 LastIncomingFrom=INDEX_NONE, IncomingRounds=0;
    bool bIncomingHit=false;
    void RecordIncoming(int32 Shooter,float Now,bool bHit)
    {
        if(Shooter!=LastIncomingFrom || Now-LastIncoming>.75f)
        {
            IncomingRounds=0;
            bIncomingHit=false;
        }
        LastIncomingFrom=Shooter;
        LastIncoming=Now;
        ++IncomingRounds;
        bIncomingHit|=bHit;
    }
    float NextPlan=0,Arrival=0,ActionEnd=0,DownAt=-100,LastHelped=-100;
    float RetreatUntil=-1, StopUntil=0, Trapped=0;
    float ExposeUntil=0, NextBound=0, NextCover=0, TuckUntil=0, Crouch=0;
    float RespondedAt=-1000;
    float BoundUntil=0;
    FVector BlockedAt=FVector::ZeroVector;
    FVector FallVelocity=FVector::ZeroVector, WoundSource=FVector::ZeroVector;
    float RetryRescueAt=0, Lift=0;
    int32 FailedHelper=INDEX_NONE, FailedShelter=INDEX_NONE;
    float RetryShelterAt=0;
    FVector CQBGoal=FVector::ZeroVector;
    int32 CQBGoalTarget=INDEX_NONE;
    float AvoidUntil=-100, SupportSince=-100, ReserveUntil=-100, LastCQBLog=-1000;
    bool bOverwatch=false, bCQBSearch=false;
    bool bDirectRoomFire=false, bDefensiveFire=false;
    float CQBUntil=0;
    float LastTransit=-100.f;
    float AidTime=0, AimFrom=0, Travel=0;
    int32 Ammo=24, Burst=0, BurstSize=0, Shots=0,Rescues=0;
    bool bSheltered=false, bDead=false, bDressing=false, bBandaged=false;
    bool Active() const {return Health>0 && !bDead;}
    bool HasRoute() const {return Path.IsValidIndex(Step);}
    bool Moving() const {return !Move.IsNearlyZero();}
    bool Firing() const {return Action==ECombatAction::Shoot || Action==ECombatAction::CoverFire || Action==ECombatAction::BlindFire;}
    bool Exposing() const {return Action==ECombatAction::Peek || Action==ECombatAction::Aim || Firing();}
    double HeadHeight() const {return 153.-55.*Crouch;}
    bool AtCover() const {return Position.Valid() && FVector::DistSquared2D(Foot,Position.Hide)<=3.*3.;}
    const TCHAR* Label() const;
};


struct FCombatShot
{
    int32 Id;
    FVector From,To;
    float At;
};
