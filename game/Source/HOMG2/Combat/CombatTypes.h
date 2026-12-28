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

enum class ECombatWitnessKind : uint8
{
    Shot, Prepare, Cancel, Release, Impact, Expired, Rescue, Drag, Drop, Aid, Revive, Abort
};

enum class ECombatSight : uint8 {Unknown,Visual,LastPosition,Blind};

struct FCombatStageChange
{
    FBox Bounds=FBox(ForceInit);
    FVector Aperture=FVector::ZeroVector,Normal=FVector::ZeroVector;
    uint32 LostCover=0,LostRoute=0;
    int32 Openings=0,Collapsed=0;
};

struct FCombatWitness
{
    ECombatWitnessKind Kind=ECombatWitnessKind::Shot;
    float At=0.f;
    int32 Source=INDEX_NONE,Target=INDEX_NONE;
    FVector From=FVector::ZeroVector,To=FVector::ZeroVector;
    uint32 Affected=0,Fallen=0;
    ECombatPayload Payload=ECombatPayload::Smoke;
    float Stamp=0.f,Release=0.f,Arrival=0.f;
    uint64 Serial=0;
    ECombatSight Sight=ECombatSight::Unknown;
    bool bWallStopped=false,bPlayerStrike=false;
    FCombatStageChange Change;

    bool VisualFire() const {return Kind==ECombatWitnessKind::Shot && Sight==ECombatSight::Visual && !bWallStopped;}

    static uint32 Bit(int32 Id)
    {
        static_assert(FCombatRoster::Total<=32);
        return Id>=0 && Id<FCombatRoster::Total?1u<<Id:0u;
    }
};

class ICombatEventSink
{
public:
    virtual ~ICombatEventSink()=default;
    // Synchronous cues borrow simulation data only for the call. They never
    // consume a spectator serial or wait for post-damage evidence.
    virtual void Fired(const FCombatFighter&,const FCombatShot&,bool,const FHitResult&) const {}
    virtual void BurstInterrupted(int32) const {}
    virtual void Released(const FCombatThrow&) const {}
    virtual void Impacted(const FCombatThrow&) const {}
    virtual void Bounced(const FVector&,float,bool) const {}
    virtual void Collapsed(TConstArrayView<FBox>,float) const {}
    virtual void OrdnanceCleared() const {}
    virtual void Add(FCombatWitness Fact)=0;
};

class FCombatWitnessStream : public ICombatEventSink
{
    static constexpr int32 Capacity=512;
    TArray<FCombatWitness> Records;
    uint64 Latest=0;
    uint32 Round=0;
public:
    void Reset()
    {
        Records.Reset();
        Latest=0;
        ++Round;
    }
    void Add(FCombatWitness Fact) override
    {
        Fact.Serial=++Latest;
        if(Records.Num()<Capacity)Records.Add(MoveTemp(Fact));
        else Records[(Latest-1)%Capacity]=MoveTemp(Fact);
    }
    void Payload(ECombatWitnessKind Kind,float Time,const FCombatThrow& Throw,const FCombatBlast* Blast=nullptr,
        uint32 Fallen=0)
    {
        if(Throw.Owner<0 || Throw.Kind==ECombatPayload::Smoke)return;
        FCombatWitness Fact{Kind,Time,Throw.Owner,Throw.Beneficiary,Throw.Start,Blast?Blast->Origin:Throw.End};
        Fact.Payload=Throw.Kind;
        Fact.Stamp=Throw.StoryStamp;
        Fact.Release=Throw.Release;
        Fact.Arrival=Throw.Arrival();
        Fact.bPlayerStrike=Throw.IsPlayerStrike();
        if(Blast)for(int32 Id:Blast->Affected)Fact.Affected|=FCombatWitness::Bit(Id);
        Fact.Fallen=Fallen;
        Add(Fact);
    }
    void AttachGeometry(const FCombatBlast& Blast,const FCombatStageChange& Change)
    {
        for(uint64 Number=Latest;Number>Latest-Records.Num();--Number)
        {
            auto& Fact=Records[(Number-1)%Capacity];
            if(Fact.At<Blast.Born)break;
            if(Fact.Kind!=ECombatWitnessKind::Impact || Fact.At!=Blast.Born || Fact.Source!=Blast.Owner ||
                Fact.Stamp!=Blast.StoryStamp || Fact.Payload!=Blast.Kind)continue;
            Fact.Change=Change;
            return;
        }
    }
    uint32 Generation() const {return Round;}
    uint64 Last() const {return Latest;}
    const FCombatWitness* Find(uint64 Serial) const
    {
        return Serial>Latest-Records.Num() && Serial<=Latest?&Records[(Serial-1)%Capacity]:nullptr;
    }
};

// One live encounter. FRandomStream advances even on const draws, so only
// writers may obtain the stream. Render interpolation stays on the actor.
struct FCombatWorldState
{
    FCombatRuleSet Rules;
    FCombatWorldState()=default;
    FCombatWorldState(const FCombatWorldState&)=delete;
    FCombatWorldState& operator=(const FCombatWorldState&)=delete;
    TArray<FCombatFighter> Units;
    FCombatSquad Squads[2];
    FCombatObjective Zones[2];
    TArray<FCombatShot> Shots;
    TArray<FCombatThrow> Projectiles;
    TArray<FCombatSmoke> Smoke;
    TArray<FCombatBlast> Blasts;
    TArray<FCombatWake> RocketWake;
    FVector Wind=FVector(117.,-57.,0.);
    float Aftermath=0;
    float Time=0;
    int32 Winner=-1;
    bool bFinished=false, bFastForward=false;
    TMap<int32,double> OriginalCoverHeights;
    int Seed=323;
    bool bDeploying=false;
    float DeploymentIdle=0.f;
    int32 PreviewId=INDEX_NONE;
    TArray<FVector> Formation, DefaultFormation;
    TArray<TArray<FVector>> DeploymentHistory;
    int32 SimFrame=0;
    bool bCQBProbe=false;
    FRandomStream& Rng() { return Random; }
private:
    FRandomStream Random;
};
