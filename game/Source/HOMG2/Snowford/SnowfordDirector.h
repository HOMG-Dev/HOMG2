#pragma once

#include "CoreMinimal.h"

class ASnowfordController;
class ACombatBattleSimulation;
struct FCombatFighter;
struct FCombatThrow;
enum class ECombatPayload : uint8;

/** The kind of story beat currently being filmed by the Snowford director. */
enum class ESnowfordDirectorShot : uint8
{
    Establishing,
    Tactical,
    Micro,
    Ordnance,
    Rescue,
    Result,
    OverShoulder
};

/** How the one shared camera should move to the next composition. */
enum class ESnowfordDirectorTransition : uint8
{
    Smooth,
    Pan,
    Truck,
    Crane,
    OrbitArc,
    ActionMatch,
    HardCut
};

/** A read-only snapshot of the selected shot, including off-screen participants. */
struct FSnowfordDirectorDebug
{
    const TCHAR* Scene=TEXT("手动运镜");
    const TCHAR* Move=TEXT("闲置 3 秒后接管");
    const TCHAR* PrimaryRole=TEXT("主拍");
    const TCHAR* SecondaryRole=TEXT("对手");
    int32 Primary=INDEX_NONE;
    int32 Secondary=INDEX_NONE;
    int32 QuickIndex=0;
    float CurrentFPS=0.f;
    bool bTransitioning=false;
};

/** A complete camera pose. It is deliberately the same pose used by the player rig. */
struct FSnowfordDirectorPose
{
    FVector Pivot=FVector::ZeroVector;
    FRotator Look=FRotator::ZeroRotator;
    double EyeHeight=14500.;
    double Radius=17000.;
    float FOV=62.f;
};

/**
 * Autonomous cinematographer for the Snowford battle.
 *
 * This is a plain stateful helper rather than a second camera actor. The
 * controller remains the sole owner of the playable camera and the director
 * only supplies poses when the player has been idle long enough.
 */
class FSnowfordDirector final
{
public:
    void Reset(double Now=0.);
    void MarkPlayerActivity(double Now);
    bool Tick(ASnowfordController& Controller,ACombatBattleSimulation* Battle,
        float DeltaSeconds,double Now,bool bAllowed);
    bool IsActive() const {return bActive;}
    FSnowfordDirectorDebug DescribeShot() const;
    bool IsShowingGlobal() const {return bHasShot && Current.Kind==ESnowfordDirectorShot::Establishing;}

private:
    friend class FSnowfordDirectorMotionTest;
    friend class FSnowfordDirectorPacingTest;

    struct FCandidate
    {
        ESnowfordDirectorShot Kind=ESnowfordDirectorShot::Establishing;
        uint64 Key=0;
        uint8 Stage=0;
        float Score=0.f;
        bool bValid=true;
        float PredictedSeconds=99.f;
        bool bUrgent=false;
        bool bSingleSubject=false;
        bool bFreshAction=false;
        bool bRocket=false;
        bool bTrackedProjectile=false;
        bool bIncoming=false;
        bool bOnSubject=false; // the current shot already shows the wind-up
        bool bPassView=false;
        bool bAwaitingApproach=false;
        bool bReveal=false;
        bool bSupport=false;
        bool bTrackRunner=false;
        double RunnerPan=0.;
        double ApproachTilt=0.;
        float EdgeSeconds=0.f;
        double ReactionUntil=0.;
        bool bSmokeWait=false;
        bool bSalvo=false;
        int32 FallenId=INDEX_NONE;
        double FallUntil=0.;
        bool bFireLane=false;
        FVector LaneMove=FVector::ZeroVector;
        bool bReturn=false;
        bool bRecovery=false;
        bool bTreating=false;
        float RevealDuration=0.f;
        bool bImpactSubject=false;
        // A reframe keeps the same live exchange while changing the
        // composition after a long hold. It is an editorial refresh, not a
        // new combat event.
        bool bReframe=false;
        int32 Primary=INDEX_NONE;
        int32 Secondary=INDEX_NONE;
        int32 Storey=0;
        FVector Focus=FVector::ZeroVector;
        FVector SecondaryFocus=FVector::ZeroVector;
        FVector LaunchOrigin=FVector::ZeroVector;
        FSnowfordDirectorPose Pose;
    };

    struct FHistory
    {
        uint64 Key=0;
        double At=0.;
        FVector Focus=FVector::ZeroVector;
        int32 LaneSubject=INDEX_NONE;
    };

    bool bActive=false;
    bool bHasShot=false;
    bool bTransitioning=false;
    double LastPlayerActivity=0.;
    double LastDecision=0.;
    double LastCut= -100.;
    double PreviousCut= -100.;
    static bool CrossesAxis(const ACombatBattleSimulation& Battle,const FCandidate& Previous,
        const FCandidate& Next,const FSnowfordDirectorPose& From,
        float* OutFrom=nullptr,float* OutTo=nullptr);
    void RecordCut(double Now);
    bool NeedsReadingTime(double Now) const;
    bool CanReframe(const FCombatFighter& Primary,double Now) const;
    FCandidate FindReframe(const ASnowfordController& Controller,
        const ACombatBattleSimulation& Battle,double Now) const;
    double ShotStarted=0.;
    double HoldUntil=0.;
    double LastMacro= -100.;
    double LastDetail=0.;
    double LastShoulder=0.;
    double LastReframe= -100.;
    double LocalStarted=0.;
    double LastPreparationCheck= -100.;
    double LastPreparation= -100.;
    double LastRelease= -100.;
    double NextQuickSequence=0.;
    double QuickSequenceStarted=0.;
    int32 QuickShotCount=0;
    bool bQuickShot=false;
    bool bSawRelease=false;
    float TransitionElapsed=0.f;
    float TransitionDuration=.8f;
    ESnowfordDirectorTransition Transition=ESnowfordDirectorTransition::Smooth;
    float OrbitSeconds=0.f;
    float ShotMotionDuration=10.f;
    float PassiveSeconds=0.f;
    float RhythmIntensity=0.f;
    float RhythmBudget=0.f;
    float RhythmTrend=0.f;
    int32 MacroViewIndex=0;
    FVector LastPlayerFocus=FVector::ZeroVector;
    FVector LocalAnchor=FVector::ZeroVector;
    bool bHasLocalAnchor=false;
    FSnowfordDirectorPose StartPose;
    FSnowfordDirectorPose TargetPose;
    FSnowfordDirectorPose DesiredPose;
    // Keep the staged composition separate from the continuously tracked base.
    // The dolly and orbit offsets are applied to the base without feeding back.
    float MotionAmount=1.f;
    // Velocities in world cm/s and degrees/s at the actual lens, after
    // tracking and the authored move have been composed.
    struct FMotion
    {
        FVector Travel=FVector::ZeroVector;
        FVector Aim=FVector::ZeroVector; // pitch, continuous yaw, horizontal FOV
    };
    FMotion Velocity,Acceleration,EntryVelocity,EntryAcceleration,ExitVelocity;
    FVector SubjectVelocity=FVector::ZeroVector;
    FVector TrackOffset=FVector::ZeroVector;
    FVector RocketTrackAxis=FVector::ZeroVector;
    FVector RocketTrackOffset=FVector::ZeroVector;
    float RocketTrackStartProgress=0.f;
    float RocketTrackProgress=0.f;
    bool bRocketLandingVisibleAtEntry=false;
    bool bRocketTrackFallback=false;
    static FVector LensAngles(const FSnowfordDirectorPose& Pose);
    static FSnowfordDirectorPose PlaceLens(FSnowfordDirectorPose Pose,
        const FVector& Position,const FVector& Angles);
    static double SurfaceSpeed(const FSnowfordDirectorPose& Pose,const FVector& Travel,
        const FVector& Aim,double Depth);
    bool TransitionReadable(const ASnowfordController& Controller,
        const ACombatBattleSimulation& Battle,const FCandidate& Previous) const;
    FSnowfordDirectorPose DampMotion(const FSnowfordDirectorPose& Applied,
        const FSnowfordDirectorPose& Goal,float Step);
    void StopMotion();
    float MotionStep(float DeltaSeconds);
    float FrameInterval=1.f/30.f;
    float LostCompositionSeconds=0.f;
    double BrakeReach=0.;
    bool RanOffScreen(const FSnowfordDirectorPose& Pose,const FCombatFighter& Primary,double Age) const;
    bool bCameraTraceInitialized=false;
    bool bCameraTraceCut=false;
    int32 TraceShotIndex=0;
    FVector CameraTracePrevious=FVector::ZeroVector;
    FRotator CameraTracePreviousLook=FRotator::ZeroRotator;
    // A tactical composition keeps its current exchange for a short editorial
    // window. A new nearby pair must earn a switch instead of replacing one
    // half of the frame every decision tick.
    double TacticalLockUntil=0.;
    FCandidate Current;
    TArray<FHistory> History;

    void GatherCandidates(ASnowfordController& Controller,ACombatBattleSimulation& Battle,
        double Now,TArray<FCandidate>& Out) const;
    FCandidate FindPreparation(const ASnowfordController& Controller,const ACombatBattleSimulation& Battle,
        double Now) const;
    bool CanFilmPreparation(double Now,bool bInPlace=false) const;
    static uint64 MakeKey(ESnowfordDirectorShot Kind,int32 A=INDEX_NONE,int32 B=INDEX_NONE,int32 Extra=0);
    static uint64 OrdnanceKey(int32 Owner,ECombatPayload Kind,float StoryStamp);
    FCandidate FindTreatment(const ASnowfordController& Controller,
        const ACombatBattleSimulation& Battle) const;
    FCandidate FindReveal(const ASnowfordController& Controller,
        const ACombatBattleSimulation& Battle,double Now) const;
    static bool RecentFall(const FCandidate& Shot,const FCombatFighter& Fighter,float Time);
    static double CrownOverlap(const FVector& Eye,const FVector& Target,const FVector& Centre,const FVector& Extent);
    static double CanopyRisk(const ASnowfordController& Controller,const FSnowfordDirectorPose& Pose,const FVector& Target);
    static bool ClearOfTrail(const FVector& Eye,const FVector& Start,const FVector& End);
    static bool WaitingForClearance(const FCombatThrow& Rocket,float Time,float Fog);
    static float PairFOV(const FSnowfordDirectorPose& View,double Aspect,
        const FVector& Primary,const FVector& Secondary);
    static double LeadPan(const FSnowfordDirectorPose& View,const FCombatFighter& Runner,
        const FVector& FilteredVelocity,const FVector& RigVelocity=FVector::ZeroVector);
    static double ApproachTilt(const FSnowfordDirectorPose& View,const FVector& Eye,
        const FCombatFighter& Runner,const FVector& Velocity,double Aspect);
    static double RunoutPan(const FSnowfordDirectorPose& View,const FCombatFighter& Runner,
        const FVector& Partner);
    static bool FollowDeparture(const FCandidate& Shot,const FCombatFighter& Primary);
    static bool BackblastBlocks(const ACombatBattleSimulation& Battle,
        const FVector& Eye,const FVector& Subject);
    bool FrameFireLane(const ASnowfordController& Controller,
        const ACombatBattleSimulation& Battle,FCandidate& Shot) const;
    static bool FrameRescue(const ASnowfordController& Controller,
        const ACombatBattleSimulation& Battle,FCandidate& Shot);
    bool ActionFinished(const ACombatBattleSimulation& Battle,double Age) const;
    float RescueEndAge=0.f;
    uint64 InterruptedRescue=0;
    FCandidate FindQuickCut(const TArray<FCandidate>& Candidates,double Now) const;
    bool CanBeginQuickSequence(double Now) const;
    bool CanContinueQuickSequence(double Now) const;
    void EndQuickSequence(double Now);
    bool AdvanceOrdnance(ASnowfordController& Controller,const ACombatBattleSimulation& Battle,double Now);
    static FSnowfordDirectorPose MakeArrivalPose(const FVector& Start,const FVector& End,
        const FVector& SourceCamera,bool bRocket);
    static float ShotCost(const FCandidate& Candidate);
    static int32 ExchangePartner(const TArray<FCombatFighter>& Units,const FCombatFighter& F,float Time);
    static bool ShoulderActionVisible(const FCombatFighter& Shooter,float Time,
        bool bShooterVisible,bool bOpponentVisible);
    FCandidate MakeCandidate(ASnowfordController& Controller,ACombatBattleSimulation& Battle,
        ESnowfordDirectorShot Kind,float Score,uint64 Key,const FVector& Focus,
        const FVector& Secondary,int32 Primary,int32 SecondaryId,bool bUrgent,
        float PredictedSeconds,bool bSingleSubject=false,uint8 Stage=0) const;
    FSnowfordDirectorPose MakePose(ASnowfordController& Controller,
        ESnowfordDirectorShot Kind,const FVector& Focus,const FVector& Secondary,
        uint64 Key,int32 Storey) const;
    static FSnowfordDirectorPose MakeShoulderPose(const FCombatFighter& Shooter,
        const FCombatFighter& Opponent,uint64 Key);
    static FSnowfordDirectorPose MakeRocketLaunchPose(const FCombatFighter& Shooter,
        const FVector& Target,uint64 Key,double Lift=0.);
    static FSnowfordDirectorPose MakePassPose(const FVector& Projectile,const FVector& End,
        double Side,double Height,bool bRocket);
    static float RocketFlightProgress(const FCombatThrow& Rocket,const FVector& End,float Alpha);
    static FVector RocketTrackOffsetForProgress(float Progress,float StartProgress,
        const FVector& Axis,float PathLength);
    void BeginFlight(ASnowfordController& Controller,const ACombatBattleSimulation& Battle,
        const FCombatThrow& Projectile,double Now);
    static FSnowfordDirectorPose MakeGrenadeThrowPose(const FCombatFighter& Thrower,
        const FVector& Target,uint64 Key);
    FSnowfordDirectorPose MakeSubjectPose(const ASnowfordController& Controller,
        const FVector& Foot,const FVector& Aim,double HeadHeight,uint64 Key) const;
    FSnowfordDirectorPose MakeSubjectRelationshipPose(const FCombatFighter& Subject,
        const FCombatFighter& Opponent,uint64 Key) const;
    FCandidate SelectBest(ASnowfordController& Controller,ACombatBattleSimulation& Battle,
        double Now,const TArray<FCandidate>& Candidates) const;
    bool ShouldBlockLocalHop(const FCandidate& Candidate,double Now) const;
    bool ShouldSwitch(const FCandidate& Candidate,double Now) const;
    void BeginCandidate(ASnowfordController& Controller,const ACombatBattleSimulation& Battle,
        const FCandidate& Candidate,double Now,bool bInitial=false,bool bForceCut=false,
        bool bQuick=false,bool bContinuityFallback=false);
    FSnowfordDirectorPose TransitionPose(float Progress) const;
    void UpdateShotTracking(ASnowfordController& Controller,const ACombatBattleSimulation& Battle,
        float DeltaSeconds);
    FSnowfordDirectorPose ShotMotionPose(float Progress,float Amount) const;
    bool ShotCompositionVisible(const ASnowfordController& Controller,
        const ACombatBattleSimulation& Battle,const FCandidate& Shot,
        const FSnowfordDirectorPose& Pose) const;
    static bool SubjectVisible(const ASnowfordController& Controller,
        const ACombatBattleSimulation& Battle,const FSnowfordDirectorPose& Pose,
        const FVector& Subject);
    static bool CameraHasGroundClearance(const ASnowfordController& Controller,const FVector& Camera);
    void UpdatePose(ASnowfordController& Controller,const ACombatBattleSimulation& Battle,
        float DeltaSeconds);
	void TraceCamera(ASnowfordController& Controller,const ACombatBattleSimulation& Battle,
        float DeltaSeconds,const TCHAR* Phase,float Progress,
        bool bPathClear=true,bool bGroundClear=true);
    void UpdateRhythm(const ACombatBattleSimulation& Battle,float DeltaSeconds);
    FSnowfordDirectorPose CurrentPose(const ASnowfordController& Controller) const;
    static float Ease(float T);
    static float AngleDistance(float A,float B);
    static float ShotMinimumHold(ESnowfordDirectorShot Kind,float Intensity);
    static float ShotMaximumHold(ESnowfordDirectorShot Kind,float Intensity);
    static float ShotReframeAge(ESnowfordDirectorShot Kind,float Intensity);
    static float ShotTransitionSeconds(ESnowfordDirectorShot Kind,float Distance);
    static bool IsMajorInterrupt(const FCandidate& Candidate);
    static bool SameSubject(const FCandidate& A,const FCandidate& B);
    static FVector CameraLocation(const FSnowfordDirectorPose& Pose);
    static FSnowfordDirectorPose PoseFromCameraAndFocus(const FVector& Camera,
        const FVector& Focus,float FOV);
};
