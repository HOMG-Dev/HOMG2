#pragma once
#include "CoreMinimal.h"
#include "Combat/CombatOrdnance.h"

DECLARE_LOG_CATEGORY_EXTERN(LogCombat,Log,All);

enum class ECombatAction : uint8
{
    Deploy, Move, Bound, Flank, GetCover, CoverFire, Shoot, Aim, Reload, Retreat,
    Recover, Rescue, Aid, Bandage, Wounded, Lost, Capture, Hold, Look,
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
    FCombatContact Contacts[7];
    float NextSmoke=0, NextAttack=0, NextRequest=0;
    int32 ScreenGroup=INDEX_NONE;
    float ScreenFrom=0, ScreenUntil=0;
    float Cohesion=100, SwitchAfter=0, LastSupport[2]={-1000,-1000};
    float ReassignAfter=0;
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
    int32 Owner=-1;
    int32 Count[2]={0,0};
    float Progress=0;
};

struct FCombatFighter
{
    int32 Id=0, Team=0, Group=0, Lane=0, Number=0, Target=-1, Approach=-1;
    FVector Foot=FVector::ZeroVector, Move=FVector::ZeroVector, AimPoint=FVector::ZeroVector;
    FVector FinalGoal=FVector::ZeroVector;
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
    float RespondedAt=-1000,LastCheck=-1000;
    float BoundUntil=0, BoundDistance=0;
    FVector BlockedAt=FVector::ZeroVector;
    FVector FallVelocity=FVector::ZeroVector, WoundSource=FVector::ZeroVector;
    float RetryRescueAt=0, Lift=0;
    int32 FailedHelper=INDEX_NONE, FailedShelter=INDEX_NONE;
    float RetryShelterAt=0;
    FVector CQBGoal=FVector::ZeroVector;
    int32 CQBGoalTarget=INDEX_NONE;
    float AvoidUntil=-100, SupportSince=-100, ReserveUntil=-100, LastCQBLog=-1000;
    bool bOverwatch=false, bCQBSearch=false, bDirectRoomFire=false;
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
