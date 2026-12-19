#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Combat/CombatTypes.h"
#include "Combat/CombatRouteProvider.h"
#include "Combat/CombatInfantry.h"
#include "CombatBattle.generated.h"

class UCombatEffectsComponent;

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
    float Obscuration(FVector A,FVector B) const;
    float Time=0, Score[2]={0,0};
    int32 Winner=-1;
    bool bFinished=false, bFastForward=false;
    static constexpr float Duration=180.f;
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

protected:
    /** Called before route surveying so the map can add authored cover props. */
    virtual void SetupMap() {}
    /** Map adapter owned by the concrete map actor. */
    virtual FCombatRouteProvider* CreateRouteProvider() { return nullptr; }
    /** Concrete map class supplies its configured infantry presentation actor. */
    virtual ACombatInfantry* SpawnInfantry();
    FCombatRouteProvider& RoutesRef() { return *RouteProvider; }
    const FCombatRouteProvider& RoutesRef() const { return *RouteProvider; }

private:
    UPROPERTY(VisibleAnywhere)
    TObjectPtr<UCombatEffectsComponent> Effects;
    FCombatRouteProvider* RouteProvider=nullptr;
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
    void RunSupportTest();
#endif
    void Sense();
    bool VisibleLine(FVector A,FVector B) const;
    void PlanSupport(int32 Side);
    bool PrepareThrow(FCombatFighter& F,ECombatPayload Kind,FVector Point,ECombatRequest Request,int32 Beneficiary);
    bool ClearArc(const FCombatThrow& Throw) const;
    bool AlliesSafe(const FCombatThrow& Throw) const;
    void CancelThrow(FCombatFighter& F,const TCHAR* Reason);
    void TickOrdnance();
    void Detonate(const FCombatThrow& Throw);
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
    FVector AssignedPoint(const FCombatFighter& F) const;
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
    void ResolveZones(float Dt);
    bool ClearShot(const FCombatFighter& From,const FCombatFighter& To) const;
    void Report() const;
};
