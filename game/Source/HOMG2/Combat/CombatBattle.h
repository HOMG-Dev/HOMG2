#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Combat/CombatTypes.h"
#include "Combat/CombatRouteProvider.h"
#include "Combat/CombatInfantry.h"
#include "CombatBattle.generated.h"

class UCombatEffectsComponent;
class UCombatGroundComponent;
class UCombatDestructionComponent;

enum class ECombatPlacement : uint8
{
    Clear, Blocked, OffRoute, Occupied, NoGround, OverPanel
};

/**
 * Shared battle simulation. It owns team state, combat decisions, casualty
 * handling, rescue and presentation. A map derives from this class and
 * supplies its route and encounter layout through FCombatRouteProvider.
 */
UCLASS(Abstract)
class HOMG2_API ACombatBattleSimulation : public AActor
{
    GENERATED_BODY()
public:
    ACombatBattleSimulation();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

    TArray<FCombatFighter> Units;
    UPROPERTY(Transient)
    TArray<TObjectPtr<ACombatInfantry>> Figures;
    FCombatSquad Squads[2];
    FCombatObjective Zones[2];
    TArray<FCombatShot> Shots;
    TArray<FCombatThrow> Projectiles;
    TArray<FCombatSmoke> Smoke;
    TArray<FCombatBlast> Blasts;
    TArray<FCombatWake> RocketWake;
    FVector Wind=FVector(117.,-57.,0.);
    float Aftermath=0;
    float EffectsTime() const {return Time+Aftermath;}
    float ProjectileAlpha() const {return bFinished?1.f:FMath::Clamp(Remainder/FixedStep,0.f,1.f);}
    float Obscuration(FVector A,FVector B) const;
    bool SpectatorCanSee(FVector A,FVector B) const;
    const FCombatWitnessStream& SpectatorEvents() const {return Witnesses;}
    const FCombatRouteProvider* SpectatorRoutes() const {return RouteProvider;}
    // Read-only terrain forecast. A moving actor may still intercept the real projectile.
    FVector PreviewLanding(const FCombatThrow& Live,TArray<FVector>* Path=nullptr) const;
    float Time=0;
    int32 Winner=-1;
    bool bFinished=false, bFastForward=false;
    static constexpr float RescueWindow=60.f; // Includes approach, dragging and treatment.
    static constexpr int32 ClockHz=120;
    static constexpr int32 RifleRPM=800;
    static constexpr int32 RoundTicks=ClockHz*60/RifleRPM;
    static_assert(RoundTicks*RifleRPM==ClockHz*60);
    static constexpr float FixedStep=1.f/ClockHz;

    int32 CountActive(int Team) const;
    bool IsInside(int Zone, FVector P) const;
    bool HasIndoorPresence() const;
    void ResetEncounter();
    UCombatDestructionComponent* Structures() const {return Destruction;}
    const UCombatEffectsComponent* PresentationEffects() const {return Effects;}
    // Only an active round accepts commands. Failed placement leaves the prior order intact.
    bool CanCommand(int32 Id,int32 Side) const;
    ECombatPlacement CheckGround(FVector Hit,FVector& Foot) const;
    ECombatPlacement CheckOrderAnchor(ECombatOrder Kind,FVector Point,FVector& Anchor,bool& AroundObstacle) const;
    ECombatPlacement IssueOrder(int32 Side,const TArray<int32>& Ids,ECombatOrder Kind,
        FVector Point);
    bool AtOrderedPosition(const FCombatFighter& F) const;

    FCombatRocketChoice CheckRocketStrike(int32 Side,const TArray<int32>& Ids,FVector Point,
        FVector WallNormal=FVector::ZeroVector) const;
    FCombatRocketChoice IssueRocketStrike(int32 Side,const TArray<int32>& Ids,FVector Point,
        FVector WallNormal=FVector::ZeroVector);
    void CancelRocketStrike(int32 Side,int32 Id);
    // A snapshot of the unobstructed firing sectors for the local HUD.
    void SampleRocketReach(int32 Id,int32 Samples,TArray<FVector>& Out) const;

    // The map opts in at round creation. Preview moves never change the saved formation.
    bool IsDeploying() const { return bDeploying; }
    void BeginDeployment();
    void StartEncounter();
    ECombatPlacement CheckDeployment(int32 Id, FVector Hit, FVector& Foot) const;
    ECombatPlacement PlaceSoldier(int32 Id, FVector Hit, bool bCommit);
    void CancelPlacement();
    bool CanUndoDeployment() const { return bDeploying && !DeploymentHistory.IsEmpty(); }
    bool HasCustomDeployment() const { return bDeploying && Formation != DefaultFormation; }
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
    /** Called before route surveying so the map can add authored cover props. */
    virtual void SetupMap() {}
    /** Map adapter owned by the concrete map actor. */
    virtual FCombatRouteProvider* CreateRouteProvider() { return nullptr; }
    /** Concrete map class supplies its configured infantry presentation actor. */
    virtual ACombatInfantry* SpawnInfantry();
    FCombatRouteProvider& RoutesRef() { return *RouteProvider; }
    const FCombatRouteProvider& RoutesRef() const { return *RouteProvider; }

private:
    FCombatWitnessStream Witnesses;
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UCombatEffectsComponent> Effects;
    FCombatRouteProvider* RouteProvider=nullptr;
    // Keep slot identities stable as the ground changes under existing cover.
    TMap<int32,double> OriginalCoverHeights;
    FRandomStream Random;
    int Seed=323;
    float Remainder=0, NextSnapshot=0;
    bool bTrace=false;
    bool bDeploying=false;
    float DeploymentIdle=0.f;
    int32 PreviewId=INDEX_NONE;
    TArray<FVector> Formation, DefaultFormation;
    TArray<TArray<FVector>> DeploymentHistory;
    void RememberFormation();
    void ApplyFormation();
    void SetDeploymentFoot(int32 Id, const FVector& Foot);
    int32 SimFrame=0;
    bool bCQBProbe=false;
#if WITH_EDITOR
    bool bEvacTest=false;
    void EvacuationTestTick();
    bool RunSupportTest();
    bool RunFractureTest();
    int32 FractureScene=0;
    void FracturePreview();
    int32 ProjectileView=INDEX_NONE;
    void ProjectilePreviewTick();
#endif
    void Sense();
    bool InAttackArea(const FCombatOrder& Order,FVector Point) const;
    ECombatAction GuardAction(const FCombatFighter& F) const;
    bool HasLocalSupport(const FCombatFighter& F) const;
    bool CanBound(const FCombatFighter& F) const;
    bool SafeLeg(const FCombatFighter& F,FVector Start,FVector End,bool SeekingCover) const;
    bool TryCoveredAdvance(FCombatFighter& F,FVector Goal);
    bool HoldUnderFire(FCombatFighter& F,FVector Goal);
    bool VisibleLine(FVector A,FVector B) const;
    void PlanSupport(int32 Side);
    bool TryRocketAttack(FCombatFighter& F);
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
    void CancelThrow(FCombatFighter& F,const TCHAR* Reason);
    void TickOrdnance();
    void TickProjectiles();
    bool IntegrateProjectile(FCombatThrow& P,float Dt,bool bForecast) const;
    void ReleaseProjectile(const FCombatThrow& P);
    void Detonate(const FCombatThrow& Throw);
    void DamageSurroundings(const FCombatBlast& Blast);
    void ApplyWound(FCombatFighter& F,float Damage,FVector Source,int32 Attacker);
    void StartBurst(FCombatFighter& F,ECombatAction Mode);
    void ClearOrdnance();
    void Command(int Team);
    void AssignRescue(int Team);
    void CancelRescue(int Team,const TCHAR* Reason);
    bool Rescue(FCombatFighter& Helper);
    bool SelectEvacuationRoute(FCombatFighter& Helper,FCombatFighter& Patient);
    void MoveEvacuation(FCombatFighter& Helper,float Dt);
    bool SafeForAid(const FCombatFighter& Helper,const FCombatFighter& Patient) const;
    void DownFighter(FCombatFighter& F,FVector Source);
    void Decide(FCombatFighter& F);
    FVector Destination(FCombatFighter& F) const;
    void CoordinateSearch(int32 Side);
    bool HasUnfinishedTask(const FCombatFighter& F) const;
    bool TakeCover(FCombatFighter& F,FVector Goal,ECoverMove Order);
    bool StartPeek(FCombatFighter& F);
    void PullBack(FCombatFighter& F);
    void LetGo(FCombatFighter& F);
    bool HandleCover(FCombatFighter& F,FVector Goal);
    bool FindCQBApproach(FCombatFighter& F,FVector Enemy,FVector& Goal);
    bool FriendlyClear(const FCombatFighter& From,FVector Start,FVector End) const;
    bool AssignPath(FCombatFighter& F,FVector Goal,bool Cautious=false);
    void SetAction(FCombatFighter& F,ECombatAction Action);
    void Walk(FCombatFighter& F,float Dt);
    void Fire(FCombatFighter& F);
    void UpdatePosture(FCombatFighter& F,float Dt);
    void ResolveElimination();
    bool ClearShot(const FCombatFighter& From,const FCombatFighter& To) const;
    void Report() const;
};
