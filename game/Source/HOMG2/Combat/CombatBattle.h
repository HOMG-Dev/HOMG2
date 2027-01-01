#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Combat/CombatTypes.h"
#include "Combat/CombatRouteProvider.h"
#include "Combat/CombatInfantry.h"
#include "CombatBattle.generated.h"

class UCombatEffectsComponent;
class ACombatBattleSimulation;

class FCombatPresentationEvents final : public FCombatWitnessStream
{
    const ACombatBattleSimulation& Battle;
public:
    explicit FCombatPresentationEvents(const ACombatBattleSimulation& Owner) : Battle(Owner) {}
    void Fired(const FCombatFighter&,const FCombatShot&,bool,const FHitResult&) const override;
    void BurstInterrupted(int32) const override;
    void Released(const FCombatThrow&) const override;
    void Impacted(const FCombatThrow&) const override;
    void Bounced(const FVector&,float,bool) const override;
    void Collapsed(TConstArrayView<FBox>,float) const override;
    void OrdnanceCleared() const override;
};
class UCombatGroundComponent;
class UCombatDestructionComponent;

enum class ECombatPlacement : uint8
{
    Clear, Blocked, OffRoute, Occupied, NoGround, OverPanel, InvalidCommand
};

// Synchronous queries and side effects used by the simulation systems.
struct ICombatHost
{
    virtual ~ICombatHost()=default;
    virtual bool AssignPath(FCombatFighter& F,FVector Goal,bool Cautious=false)=0;
    virtual bool CanCommand(int32 Id,int32 Side) const=0;
    virtual void CancelRescue(int SquadId,const TCHAR* Reason)=0;
    virtual void ClearStrike(FCombatFighter& F)=0;
    virtual void CancelThrow(FCombatFighter& F,const TCHAR* Reason)=0;
    virtual ECombatPlacement CheckGround(FVector Hit,FVector& Foot) const=0;
    virtual ECombatPlacement CheckOrderAnchor(ECombatOrder Kind,FVector Point,FVector& Anchor,bool& AroundObstacle) const=0;
    virtual bool CheckReleasedBody(const FCombatFighter& H,const FCombatFighter& D) const=0;
    virtual bool ClearShot(const FCombatFighter& From,const FCombatFighter& To) const=0;
    virtual int32 CountActive(int Team) const=0;
    virtual bool FriendlyClear(const FCombatFighter& From,FVector Start,FVector End) const=0;
    virtual bool IsInside(int Zone, FVector P) const=0;
    virtual void LetGo(FCombatFighter& F)=0;
    virtual float Obscuration(FVector A,FVector B) const=0;
    virtual void PullBack(FCombatFighter& F)=0;
    virtual void SetAction(FCombatFighter& F,ECombatAction Action)=0;
    virtual bool TryRocketAttack(FCombatFighter& F)=0;
    virtual bool VisibleLine(FVector A,FVector B) const=0;
    virtual bool WithinGrip(const FCombatFighter& H,const FCombatFighter& D) const=0;
};

/**
 * Shared battle simulation. It owns team state, combat decisions, casualty
 * handling, rescue and presentation. A map derives from this class and
 * supplies its route and encounter layout through FCombatRouteProvider.
 */
UCLASS(Abstract)
class HOMG2_API ACombatBattleSimulation : public AActor, public ICombatHost
{
    GENERATED_BODY()
public:
    ACombatBattleSimulation();
    const FCombatWorldState& View() const { return State; }
    void SetFastForward(bool bEnabled) { State.bFastForward=bEnabled; }
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
    FCombatWorldState& EditForTest() { return State; }
#endif
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

    UPROPERTY(Transient)
    TArray<TObjectPtr<ACombatInfantry>> Figures;
    float EffectsTime() const {return State.Time+State.Aftermath;}
    float ProjectileAlpha() const {return State.bFinished?1.f:FMath::Clamp(Remainder/FixedStep,0.f,1.f);}
    float Obscuration(FVector A,FVector B) const override;
    bool SpectatorCanSee(FVector A,FVector B) const;
    const FCombatWitnessStream& SpectatorEvents() const {return Witnesses;}
    const FCombatRouteProvider* SpectatorRoutes() const {return RouteProvider;}
    // Read-only terrain forecast. A moving actor may still intercept the real projectile.
    FVector PreviewLanding(const FCombatThrow& Live,TArray<FVector>* Path=nullptr) const;

    static constexpr int32 ClockHz=120;
    // Asset naming only. Combat cadence belongs to each weapon.
    static constexpr int32 RecordedRPM=800;
    static constexpr float FixedStep=1.f/ClockHz;

    int32 CountActive(int Team) const override;
    bool IsInside(int Zone, FVector P) const override;
    bool HasIndoorPresence() const;
    void ResetEncounter();
    UCombatDestructionComponent* Structures() const {return Destruction;}
    const UCombatEffectsComponent* PresentationEffects() const {return Effects;}
    // Only an active round accepts commands. Failed placement leaves the prior order intact.
    bool CanCommand(int32 Id,int32 Side) const override;
    ECombatPlacement CheckGround(FVector Hit,FVector& Foot) const override;
    ECombatPlacement CheckOrderAnchor(ECombatOrder Kind,FVector Point,FVector& Anchor,bool& AroundObstacle) const override;
    ECombatPlacement IssueOrder(int32 Side,const TArray<int32>& Ids,ECombatOrder Kind,
        FVector Point);
    ECombatPlacement SubmitOrder(int32 Team,int32 Commander,int32 Generation,uint64 Sequence,
        const TArray<int32>& Ids,ECombatOrder Kind,FVector Point);
    bool AtOrderedPosition(const FCombatFighter& F) const;

    FCombatRocketChoice CheckRocketStrike(int32 Side,const TArray<int32>& Ids,FVector Point,
        FVector WallNormal=FVector::ZeroVector) const;
    FCombatRocketChoice IssueRocketStrike(int32 Side,const TArray<int32>& Ids,FVector Point,
        FVector WallNormal=FVector::ZeroVector);
    void CancelRocketStrike(int32 Side,int32 Id);
    FCombatRocketChoice SubmitRocketStrike(int32 Team,int32 Commander,int32 Generation,uint64 Sequence,
        const TArray<int32>& Ids,FVector Point,FVector WallNormal=FVector::ZeroVector);
    bool SubmitCancelRocketStrike(int32 Team,int32 Commander,int32 Generation,uint64 Sequence,
        const TArray<int32>& Ids);
    // A snapshot of the unobstructed firing sectors for the local HUD.
    void SampleRocketReach(int32 Id,int32 Samples,TArray<FVector>& Out) const;

    // The map opts in at round creation. Preview moves never change the saved formation.
    bool IsDeploying() const { return State.bDeploying; }
    void BeginDeployment();
    void StartEncounter();
    ECombatPlacement CheckDeployment(int32 Id, FVector Hit, FVector& Foot) const;
    ECombatPlacement PlaceSoldier(int32 Id, FVector Hit, bool bCommit);
    void CancelPlacement();
    bool CanUndoDeployment() const { return State.bDeploying && !State.DeploymentHistory.IsEmpty(); }
    bool HasCustomDeployment() const { return State.bDeploying && State.Formation != State.DefaultFormation; }
    void UndoDeployment();
    void RestoreDeployment();
    bool ConfigureCQBProbe();
    void StepSimulation();
    void Present(float Delta);
#if WITH_EDITOR
    // Shared by the test projectile and its fixed review camera.
    FVector ProjectilePreviewTarget() const;
#endif

protected:
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UCombatGroundComponent> ImpactGround;
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UCombatDestructionComponent> Destruction;
    UPROPERTY(EditDefaultsOnly,Category="Battle")
    TObjectPtr<class UCombatMapData> MapData;
    virtual void SetupMap() {}
    /** Map adapter owned by the concrete map actor. */
    virtual FCombatRouteProvider* CreateRouteProvider() { return nullptr; }
    /** Concrete map class supplies its configured infantry presentation actor. */
    virtual ACombatInfantry* SpawnInfantry();
    FCombatRouteProvider& RoutesRef() { return *RouteProvider; }
    const FCombatRouteProvider& RoutesRef() const { return *RouteProvider; }

private:
    bool WithinGrip(const FCombatFighter& H,const FCombatFighter& D) const override;
    bool CheckReleasedBody(const FCombatFighter& H,const FCombatFighter& D) const override;
    friend class FCombatPresentationEvents;
    FCombatWorldState State;
    FCombatPresentationEvents Witnesses{*this};
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UCombatEffectsComponent> Effects;
    FCombatRouteProvider* RouteProvider=nullptr;
    float Remainder=0, NextSnapshot=0;
    bool bTrace=false;
    void RememberFormation();
    void ApplyFormation();
    void SetDeploymentFoot(int32 Id, const FVector& Foot);
#if WITH_EDITOR
    bool bEvacTest=false, bPoseStudy=false;
    double ProfileMs[4]={};
    void PoseStudy();
    bool RunTacticsTest();
    void EvacuationTestTick();
    bool RunSupportTest();
    bool RunFractureTest();
    int32 FractureScene=0;
    void FracturePreview();
    int32 ProjectileView=INDEX_NONE;
    void ProjectilePreviewTick();
#endif
    void Sense();
    void CoordinateForces();
    void RefreshParty(FPartyPlan& Plan);
    void UpdateVehicles(float Dt);
    void DeployVehicles();
    void PresentVehicles(float Alpha);
    void ReactToDanger();
    void RefreshStance(FCombatFighter& F);
    bool TryShelteredShot(FCombatFighter& F);
    bool ApproachCorner(FCombatFighter& F);
    bool TrySupportBurst(FCombatFighter& F);
    bool TryCrawl(FCombatFighter& F,FVector Goal);
    bool LeaveRoad(FCombatFighter& F,FVector Goal);
    bool CheckCrossing(FCombatFighter& F,float Dt);
    enum class ECoverLeg : uint8 { Advance, Recover, StageStrike };
    bool SelectCoverLeg(FCombatFighter& F,FVector Goal,ECoverLeg Purpose);
    bool MoveToCover(FCombatFighter& F,FVector Goal,bool Recover);
    bool PlanCrossing(FCombatFighter& F);
    void SurveyExposure(FCombatFighter& F);
    bool ValidScreenLanding(const FCombatFighter& F,FVector Point) const;
    bool CrossingProtected(const FCombatFighter& F,FVector& Gap,int* MinWidthPct=nullptr) const;
    bool RequestCrossingSmoke(FCombatFighter& F);
    bool CallDepotScreen(const FCombatFighter& F);
    bool ClearCrossing(const FCombatFighter& F) const;
    void RunCrossing(FCombatFighter& F,float Dt);
    void AuditRoadStep(const FCombatFighter& F);
    struct FRoadAudit
    {
        int Steps=0, Stops=0, Shots=0, Clear=0, Entries=0, Recoveries=0;
        int Legs=0, Screened=0, ScreenSteps=0, OpenSteps=0, OpenStops=0, Missing=0, Unsafe=0;
        int EdgeLegs=0, EdgeSteps=0;
    } RoadAudit;
    int32 FormationPost(const FCombatFighter& F,FVector Desired) const;
    bool SplitCrowd(FCombatFighter& F,FVector Goal);
    bool ResolveStall(FCombatFighter& F,FVector Goal);
    bool TakeDetour(FCombatFighter& F,FVector Goal);
    void RecheckEvacuation(FCombatFighter& H,const TCHAR* Reason);
    bool HandleSupplies(FCombatFighter& F);
    UPROPERTY(Transient) TArray<TObjectPtr<class UInstancedStaticMeshComponent>> VehicleParts;
    TArray<TArray<FTransform>> VehicleInstances;
    void ClearVehicleDisplay();
    bool InAttackArea(const FCombatOrder& Order,FVector Point) const;
    ECombatAction GuardAction(const FCombatFighter& F) const;
    bool HasLocalSupport(const FCombatFighter& F) const;
    bool CanBound(const FCombatFighter& F) const;
    bool SafeLeg(const FCombatFighter& F,FVector Start,FVector End,bool SeekingCover) const;
    bool TryCoveredAdvance(FCombatFighter& F,FVector Goal);
    bool HoldUnderFire(FCombatFighter& F,FVector Goal);
    bool VisibleLine(FVector A,FVector B) const override;
    void PlanSupport(int32 SquadId);
    bool TryRocketAttack(FCombatFighter& F) override;
    bool OwnsFighter(int32 Id,int32 Team,int32 Commander) const;
    bool AcceptCommand(int32 Team,int32 Commander,int32 Generation,uint64 Sequence,const TArray<int32>& Ids);
    FCombatRocketChoice ChooseRocketeer(int32 Side,int32 Commander,const TArray<int32>& Ids,
        FVector Point,FVector WallNormal) const;
    FCombatRocketChoice AssignRocket(const FCombatRocketChoice& Choice,FVector Point);
    void ClearStrike(FCombatFighter& F) override;
    ERocketCheck CheckRocketLane(const FCombatFighter& F,FVector Point,FVector WallNormal) const;
    ERocketCheck RefreshStrikeLane(FCombatFighter& F);
    bool PlanAutomaticThrow(const FCombatFighter& F,FCombatThrow& Choice,FVector Point,float Range) const;
    bool PlanDesignatedRocket(const FCombatFighter& F,FCombatThrow& Choice) const;
    bool RocketPositionSafe(const FCombatFighter& F) const;
    bool TryPlayerStrike(FCombatFighter& F);
    void AbortPreparation(FCombatFighter& F,const TCHAR* Reason);
    bool BlastAreaSafe(int32 Side,FVector Center,double Limit,float Arrival) const;
    bool PrepareThrow(FCombatFighter& F,ECombatPayload Kind,FVector Point,ECombatRequest Request,int32 Beneficiary);
    bool ClearArc(const FCombatThrow& Throw) const;
    bool AlliesSafe(const FCombatThrow& Throw) const;
    void CancelThrow(FCombatFighter& F,const TCHAR* Reason) override;
    void TickOrdnance();
    void TickProjectiles();
    bool IntegrateProjectile(FCombatThrow& P,float Dt,bool bForecast) const;
    void ReleaseProjectile(const FCombatThrow& P);
    void Detonate(const FCombatThrow& Throw);
    void DamageSurroundings(const FCombatBlast& Blast);
    void ApplyWound(FCombatFighter& F,float Damage,FVector Source,int32 Attacker);
    void StartBurst(FCombatFighter& F,ECombatAction Mode);
    void ClearOrdnance();
    void AssignRescue(int SquadId);
    void CancelRescue(int SquadId,const TCHAR* Reason) override;
    bool Rescue(FCombatFighter& Helper);
    void MoveEvacuation(FCombatFighter& Helper,float Dt);
    void DownFighter(FCombatFighter& F,FVector Source);
    void Decide(FCombatFighter& F);
    FVector Destination(FCombatFighter& F) const;
    bool HasUnfinishedTask(const FCombatFighter& F) const;
    bool TakeCover(FCombatFighter& F,FVector Goal,ECoverMove Order);
    bool StartPeek(FCombatFighter& F);
    void PullBack(FCombatFighter& F) override;
    void LetGo(FCombatFighter& F) override;
    bool HandleCover(FCombatFighter& F,FVector Goal);
    bool FindCQBApproach(FCombatFighter& F,FVector Enemy,FVector& Goal);
    bool FriendlyClear(const FCombatFighter& From,FVector Start,FVector End) const override;
    bool AssignPath(FCombatFighter& F,FVector Goal,bool Cautious=false) override;
    void SetAction(FCombatFighter& F,ECombatAction Action) override;
    void Walk(FCombatFighter& F,float Dt);
    void Fire(FCombatFighter& F);
    void UpdatePosture(FCombatFighter& F,float Dt);
    void ResolveElimination();
    bool ClearShot(const FCombatFighter& From,const FCombatFighter& To) const override;
    void Report() const;
};

struct FCombatOrderSystem
{
    FCombatWorldState& State;
    FCombatRouteProvider& Routes;
    ICombatHost& Host;
    bool Trace;

    ECombatPlacement IssueOrder(int32 Side,const TArray<int32>& Ids,ECombatOrder Kind,
        FVector Point);
};

struct FCombatRescueSystem
{
    FCombatWorldState& State;
    FCombatRouteProvider& Routes;
    ICombatHost& Host;
    ICombatEventSink& Events;
    bool Trace;

    void CancelRescue(int SquadId,const TCHAR* Reason);
    void AssignRescue(int SquadId);
    void RecheckEvacuation(FCombatFighter& Helper,const TCHAR* Reason);
    bool ProtectedForAid(const FCombatFighter& Helper,const FCombatFighter& Patient,FVector Point) const;
    bool SelectEvacuationRoute(FCombatFighter& Helper,FCombatFighter& Patient);
    bool SafeForAid(const FCombatFighter& Helper,const FCombatFighter& Patient) const;
    bool Rescue(FCombatFighter& Helper);
};

struct FCombatWeaponSystem
{
    FCombatWorldState& State;
    FCombatRouteProvider& Routes;
    ICombatHost& Host;
    ICombatEventSink& Events;
    bool Trace;

    bool CanFireFrom(const FCombatFighter& F,FVector Target) const;
    bool HandFireClear(const FCombatFighter& F,FVector Foot,FVector Axis,FVector Target,int Side) const;
    void Fire(FCombatFighter& F);
    void StartBurst(FCombatFighter& F,ECombatAction Mode);
    void Suppress(int32 Team,int32 Shooter,FVector From,FVector To,int32 HitId,float Radius,float Force);
    void ApplyWound(FCombatFighter& F,float Damage,FVector Source,int32 Attacker);
    void DownFighter(FCombatFighter& F,FVector Source);
};
