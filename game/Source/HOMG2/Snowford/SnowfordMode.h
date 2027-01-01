#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/PlayerController.h"
#include "Snowford/SnowfordDeployment.h"
#include "Snowford/SnowfordOrders.h"
#include "Director/BattleDirector.h"
#if WITH_EDITOR
#include "Snowford/SnowfordMotionCapture.h"
#endif
#include "SnowfordMode.generated.h"

class ACameraActor;
class ACombatBattleSimulation;
class UDecalComponent;
class UMaterialInterface;
class UInstancedStaticMeshComponent;

struct FSnowfordCanopy
{
    TWeakObjectPtr<UInstancedStaticMeshComponent> Component;
    FTransform Original;
    int32 Index=0;
    bool Hidden=false;
};

/** Snowford overrides the global GameModeBase in World Settings. */
UCLASS()
class HOMG2_API ASnowfordMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ASnowfordMode();
    virtual void StartPlay() override;
    static bool WantsDeployment();
    UPROPERTY(Transient)
    TObjectPtr<ACombatBattleSimulation> Battle;
};

UCLASS()
class HOMG2_API ASnowfordController : public APlayerController
{
    GENERATED_BODY()
public:
    ASnowfordController();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void PlayerTick(float DeltaSeconds) override;
    virtual void UpdateCameraManager(float DeltaSeconds) override;
    virtual bool InputKey(const FInputKeyEventArgs& Params) override;
    virtual void FlushPressedKeys() override;
    /** 0 restores user settings, 1 keeps Lumen, 2 uses direct light, 3 adds room bounce. */
    UFUNCTION(Exec)
    void SnowfordFast(int32 Mode);
    bool UsesRoomLighting() const {return FastRenderMode==3;}
    ACombatBattleSimulation* GetBattle() const;
    bool bDrawStatus=true;
    bool bDrawBattleStatus=true;
    double GetEyeHeight() const {return EyeHeight;}
    int32 VisibleFloor() const {return Storey;}
    const FSnowfordDeployment& DeploymentState() const { return Deployment; }
    const FSnowfordOrderInput& OrderState() const { return Orders; }
    bool InSelectionBox(int32 Id) const;
    bool IsAutoDirectorActive() const { return Director.IsActive(); }
    bool IsAutoDirectorShowingGlobal() const { return Director.IsShowingGlobal(); }
    const FBattleDirectorPose& DirectorView() const {return Director.CurrentView();}
    bool GetDirectorDebug(FBattleDirectorDebug& Out) const;
    void SetDirectorScrollRange(int32 MaxScroll)
    {
        DirectorMaxScroll=MaxScroll;
        DirectorScroll=FMath::Min(DirectorScroll,MaxScroll);
    }
private:
    friend struct FSnowfordCameraHost;
    int32 FastRenderMode=0;
    UPROPERTY(Transient)
    TObjectPtr<ACameraActor> Rig;
    TMap<int32, TWeakObjectPtr<ACameraActor>> Locations;
    TArray<TWeakObjectPtr<AActor>> Shells;
    TArray<TWeakObjectPtr<AActor>> HallShells;
    TArray<FSnowfordCanopy> Canopies;
    void ClearSightline(bool Restore=false);
    bool bAnyClipped=false;
    FCollisionQueryParams GroundQuery;
    double EyeHeight = 14500., DesiredHeight=14500., PendingTurn=0., PendingTilt=0.;
    double FPSWindowSeconds=0.;
    int32 FPSWindowFrames=0;
    float CurrentFPS=0.f;
    bool bOrbit=false, bHallOpen=false, bFloorPlan=false, bPreserveDirectorGround=false;
    double ManualRadiusScale=1.;
    FVector2D LocalPanVelocity=FVector2D::ZeroVector;
    void FreeLook(float DeltaSeconds);
    void RefreshHall(bool bOpen);
    void FocusBattle(int Index);
    FSnowfordDeployment Deployment;
    FSnowfordOrderInput Orders;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> OrderGroundMaterial;
    UPROPERTY()
    TObjectPtr<UMaterialInterface> OrderWallMaterial;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UDecalComponent>> OrderDecals;
    ECombatPlacement ResolveOrderTarget(const ACombatBattleSimulation& Battle,FVector2D Pixel,
        FDeploymentTarget Hit,ECombatOrder Kind,FVector& Ground) const;
    bool HandleOrderInput(const FInputKeyEventArgs& Params);
    void TickOrders(float Dt);
    void CancelOrderGesture();
    void SetOrderTool(EDeploymentControl Control);
    void TargetRocket(ACombatBattleSimulation& Battle,bool bConfirm);
    void GiveOrder(FVector2D Pixel,ECombatOrder Type,TOptional<FVector> PressArea={});
    bool TraceCommandSurface(FVector2D Pixel,FHitResult& Hit,bool AllowUpward=false) const;
    ECombatPlacement TraceCommandGround(FVector2D Pixel,FVector& Ground) const;
    void CancelDeploymentInput();
    bool ReadPointer(FVector2D& Out) const;
    bool HandleDeploymentInput(const FInputKeyEventArgs& Params);
    void TickDeployment(float Dt);
    void UpdatePlacement(bool bCommit);
    void ActivateDeploymentControl(EDeploymentControl Control);
    void FocusSoldier();
#if !UE_BUILD_SHIPPING
    bool bDeploymentTest=false;
    bool bFilmDeployment=false;
    int32 DeploymentFrame=0;
    FVector2D TestPointer=FVector2D(-1,-1);
    TArray<FVector> TestFormation;
    FVector TestPosition=FVector::ZeroVector;
    int32 DeploymentFailures=0;
    void CheckDeploymentInput();
public:
    bool HasTestPointer() const { return bDeploymentTest; }
private:
#endif
    FVector Pivot = FVector::ZeroVector;
    FRotator Look = FRotator(-39., -56., 0.);
    double Radius = 8500.;
    int32 Storey = 0;
    void ShowStorey(int32 Index);
    void MoveTo(int32 Index);
    void UpdateRig();
    void ApplyDirectorPose(const FBattleDirectorPose& Pose,bool bCut);
    bool bDirectorEnabled=true;
    bool bDirectorDebug=false;
    int32 DirectorPage=0,DirectorScroll=0,DirectorMaxScroll=0;
    bool bDirectorCompact=false,bDirectorRight=false;
    TArray<FBattleDirectorDebug> FrozenDirectorPages;
    FBattleDirectorDebug ReadDirectorPage(int32 Page) const;
    TOptional<float> PriorMaxFPS;
    void ApplyFrameLimit();
    FBattleDirector Director;
#if WITH_EDITOR
    FSnowfordMotionCapture MotionCapture;
    FString ShotList;
    int32 ShotFrame = 0;
    int32 Warmup = 75;
    int32 TourLength = 0;
    int32 TourFrame = 0;
    int32 TourSegment = 0;
    FRotator OriginalLook = FRotator::ZeroRotator;
    double OriginalRadius = 0.;
    FVector OriginalPivot = FVector::ZeroVector;
    void CaptureTick();
    bool bAudit=false;
    float DirectorAuditSeconds=0.f;
    float DirectorAuditElapsed=0.f;
    bool bDirectorAudio=false;
    bool bDirectorTake=false;
    FDelegateHandle TakeHandle;
    int32 TakeFrames=0;
    double TakeStart=0.,TakeStamp=-1.;
    float TakeBattleTime=0.f;
    void WriteTakeFrame(int32 Width,int32 Height,const TArray<FColor>& Pixels);
    bool bRecord=false;
    bool bListen=false;
    float AudioStart=-1.f;
    int32 ListenFromMs=0;
    void RecordOutput(bool Start);
    void CheckCombatMix(ACombatBattleSimulation& Battle);
    float AuditAt=0;
    int32 RecordIndex=0;
    int32 CheckRounds=1;
    int32 SceneIndex=0;
    int32 FrameCount=0;
    int32 Substep=0;
    bool bTestCamera=false;
    void CheckCamera();
    int32 ShotNumber=0;
    FVector OriginAim=FVector::ZeroVector;
    double OriginHeight=0.,OriginYaw=0.;
    bool bSeries=false;
    FString RecordDir;
    void AuditTick(float Dt);
#endif
};
