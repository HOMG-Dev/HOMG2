#pragma once

#include "Snowford/SnowfordStaging.h"
#include "Combat/CombatBlastSheet.h"

class FSnowfordDirectorPhotographyTest;
class UCombatBlastVolume;
namespace SnowfordLens
{
using FPose=FSnowfordDirectorPose;
using EFact=ECombatWitnessKind;

struct FChain
{
    static constexpr double ImpactReadLimit=4.2;
    uint64 Id=0;
    FCombatWitness Fact;
    double Started=0.,ReturnedUntil=-1.,ForecastAt=-1.;
    FVector End=FVector::ZeroVector,Position=FVector::ZeroVector,FirstEnd=FVector::ZeroVector;
    FWindow Window;
    double ReadGesture=0.,ReadBall=0.,VictimRead[FCombatRoster::Total]={};
    uint32 Observed=0;
    bool bRescue=false,bReleased=false,bSawRelease=false,bReadLaunch=false,bReported=false,bReleaseChecked=false;
    bool bFlightCut=false,bResultCut=false,bSalvo=false,bCrossed=false,bHadFocus=false,bBallReadable=false;
    bool bRocket=false,bTelemetryGap=false,bDrifted=false,bImpactChecked=false;
    uint32 Possible=0,Exposed=0,Confirmed=0;
    double LastRisk=-100.,Together=0.,Helping=0.,Explained=-1.,LastDrag=-100.;
    FVector Helper=FVector::ZeroVector,Patient=FVector::ZeroVector;
    bool bAidSample=false;
    void Assess(uint32 Candidates,uint32 AtRisk,double Time);
    int32 Scope(uint32 Familiar) const;
    void ObserveHelp(bool bPair,bool bHelping,double Time,double Step);
    bool Matches(const FCombatWitness& Other) const;
    bool Active() const;
    bool Preparing() const {return Fact.Kind==EFact::Prepare;}
    bool Flying() const {return Fact.Kind==EFact::Release;}
    bool Impact() const {return Fact.Kind==EFact::Impact;}
    double RocketSeconds() const
    {
        return FMath::Min(double(Fact.Arrival-Fact.Release),FVector::Dist(Fact.From,End)/FCombatThrow::RocketSpeed);
    }
    double Hold() const;
    double WindowLength(bool bStaging) const;
    void Update(const FCombatWitness& Input);
    uint32 ResultSubjects(uint32 Eligible) const;
    double ReadVictims(uint32 Visible,double Step,bool bDiscontinuity=false,uint32 Subjects=MAX_uint32);
};

struct FTrack
{
    FCombatWitness Shot,LastVisual;
    uint64 Volley=0,Pass=0,Run=0;
    int32 Slot=INDEX_NONE;
    FVector Root=FVector::ZeroVector,Speed=FVector::ZeroVector,TravelAxis=FVector::ZeroVector;
    FVector Border=FVector::ZeroVector,Across=FVector::ZeroVector;
    FVector Marks[5]={},Hand=FVector::ZeroVector;
    bool bWeapon=false,bSampled=false;
    double Fast=0.,Slow=0.,Reverse=0.,LastSeen=-100.,Visible=0.,Legible=0.,BoundaryAt=-100.,PassedAt=-100.;
    bool bSet=false,bRoad=false,bLeaving=false,bPassed=false;
    bool RunsInto(const FCombatFighter& Runner,const FVector& Camera) const;
    FVector PathOffset(const FCombatFighter& Runner,double Lead) const;
    void Follow(const FCombatFighter& Soldier,double Step,bool bStreet,double Time);
    void Sample(const ACombatBattleSimulation& Battle,const FCombatFighter& Soldier);
};

struct FDebt
{
    uint64 Id=0;
    double At=0.;
    int32 Weight=0;
    uint32 People=0,Other=0;
    FVector Place=FVector::ZeroVector;
};

struct FQuestion
{
    FStageIntent Intent;
    static constexpr uint64 Orientation=uint64(1)<<59;
    EEvent Event=EEvent::Opening;
    uint64 Id=0,ProofId=0;
    int32 Primary=INDEX_NONE,Secondary=INDEX_NONE,Aimed=INDEX_NONE;
    double At=0.,Due=1000000.;
    uint32 Wanted=Actor,Optional=0,Victims=0,Fallen=0;
    FVector Origin=FVector::ZeroVector,Destination=FVector::ZeroVector;
    uint64 Debt=0;
    uint32 FirstLine=0,SecondLine=0;
    FVector Crossing=FVector::ZeroVector;
    EFact Stage=EFact::Shot;
    bool bPayload=false,bRescue=false,bReply=false,bSalvo=false,bReturn=false,bReceiver=false;
    bool bOpening=false,bContext=false,bMoving=false,bCancelled=false,bLastMan=false,bRest=false,bCrossing=false;
    const TCHAR* Name() const {return Intent.bTableau?Changes[int32(Intent.Change)].Key:
        bRest?TEXT("rest"):bCancelled?TEXT("cancel"):Events[int32(Event)].Key;}
    bool Outcome() const {return Event==EEvent::Wound || Event==EEvent::Down || Event==EEvent::Turn || Event==EEvent::AidResult;}
    bool Preparation() const {return bPayload && Stage==EFact::Prepare;}
    bool Flight() const {return bPayload && Stage==EFact::Release;}
    bool Impact() const {return bPayload && Stage==EFact::Impact;}
    bool Finishing() const {return Event==EEvent::Finish;}
    int32 Near() const {return bReceiver?Secondary:Primary;}
    bool Includes(int32 IdToTest) const {return IdToTest>=0 && (Primary==IdToTest || Secondary==IdToTest);}
    uint32 Relevant() const {return Wanted|Optional;}
    double Lifetime(bool bStories) const
    {
        if(bStories && Fallen && Impact())return FMath::Min(Due-At,FChain::ImpactReadLimit);
        return bStories && Fallen && !bPayload?3.2:Events[int32(Event)].TTL;
    }
};

struct FPerson
{
    FProjection Centre;
    double Size=0.,HalfWidth=0.,Margin=-1.;
    uint8 Points=0;
    bool bPresent=false,bHand=false,bClear=false,bOutcome=false;
};

struct FReading
{
    FPerson Near,Far;
    uint32 Bits=0,Victims=0,People=0;
    double Margin=-1.,Bearing=0.;
    bool bValid=false,bDirection=false,bLanding=false,bSector=false,bRelease=false,bTwoLines=false,bPeople=false;
    bool bClearLaunch=false;
    const TCHAR* Reject=TEXT("no_fact");
    bool DetailScale() const {return Near.bPresent && (Near.Size>=.105 || (Bits&Relation));}
};

struct FSeen
{
    uint64 ActionId=0,ProofId=0;
    int32 Subject=INDEX_NONE,Partner=INDEX_NONE;
    EEvent Event=EEvent::Opening;
    uint32 Learned=0;
    double Last=-100.,Seconds[8]={};
    bool bFocused=false,bCutTo=false;
    bool AnsweredHit(const FQuestion& Topic) const
    {
        return !Topic.bPayload && !Topic.bRescue && Topic.Victims && Topic.ProofId &&
            ActionId==Topic.Id && ProofId==Topic.ProofId && Subject==Topic.Near() && (Learned&Result);
    }
    void Observe(const FQuestion& Question,uint32 Bits,double Time,double Step,bool bReset);
};

struct FPath
{
    EMotion Motion=EMotion::Hold;
    FPose Start,End;
    FVector Axis=FVector::ZeroVector;
    double Duration=0.,Elapsed=0.,Distance=0.,Cruise=0.,Brake=0.,Speed=0.,WorstFlow=0.,WorstAt=0.;
    double BrakeAt=-1.,EaseOut=0.,FullDuration=0.;
    uint32 RevealPeople=0;
    bool bBraking=false,bCoasting=false;
    FBlocking Blocking;
    double BodyStart=0.,BodyDuration=0.,GazeStart=0.,GazeDuration=0.,ArcRadians=0.;
    FVector Bend=FVector::ZeroVector;
    bool Staged() const {return BodyDuration>0. && GazeDuration>0.;}
    double Gaze(double Time) const;
    double Clock(double Time) const;
    FVector Position(const FVector& Origin,const FVector& Target,double Fraction) const;
    bool FitsKinematics(double Decel=0.) const;
    bool SoftenStop();
    double Fraction(double Time) const;
    static constexpr double MaxStep=1./12.,Discontinuity=.15;
    static int32 Substeps(double Interval) {return Interval>MaxStep && Interval<Discontinuity?2:1;}
    void Advance(double Step) {Elapsed=FMath::Min(Duration,Elapsed+FMath::Clamp(Step,0.,MaxStep));}
    bool Moving() const {return Motion!=EMotion::Hold && Elapsed<Duration;}
};

struct FPlan
{
    FBlocking Blocking;
    FQuestion Question;
    ECard Card=ECard::Player;
    EChoice Choice=EChoice::Hold;
    FPose Pose;
    FReading Reading;
    FPath Path;
    FRank Rank;
    FEdit::FRequest Request;
    double Remaining=1000000.,ReadAt=0.,Shift=9.,Quality=0.;
    uint32 Gain=0;
    int32 Variant=0;
    FVector CacheEye=FVector::ZeroVector,CacheSubject=FVector::ZeroVector;
    bool bValid=false,bBridge=false,bRecall=false,bRecovery=false,bClearFlight=false;
    bool bCollision=false,bRunway=false,bExitAnchor=false;
    double LostBefore=0.;
    const TCHAR* Reject=TEXT("no_fact");
};

struct FLocation
{
    FPose View;
    FProjection Mark;
    ECard Card=ECard::Player;
    uint64 Event=0;
    int32 Slot=INDEX_NONE;
    double At=-100.;
    FVector Foot=FVector::ZeroVector,Normal=FVector::ZeroVector;
    FName Surface;
};

struct FFallenCrown
{
    FTransform Pose;
    FVector Centre,Extent;
};

struct FStagePlume
{
    const FCombatBlast* Blast=nullptr;
    const UCombatBlastVolume* Volume=nullptr;
    uint64 Key=0;
    float Age=0.f;
    mutable TMap<int32,TArray<FCombatBlastPuff>> Samples;
    static double OpticalDepth(TConstArrayView<FCombatBlastPuff> Puffs,
        const FVector& From,const FVector& To,bool bLensOnly);
    double Transmission(const FVector& Origin,const FVector& Point,double Lead,bool bLensOnly) const;
};

struct FFrame
{
    FSnowfordDirector& Cine;
    ASnowfordController& Controller;
    const ACombatBattleSimulation& Battle;
    FPose View;
    double Now,Time,Step,Aspect;
    bool bTrace,bShadow;
    TArray<FFallenCrown,TInlineAllocator<4>> Fallen;
    bool bParticles=false;
    TArray<FStagePlume> Plumes={};
    uint32 ResultFigures=0;
};

class FStudio
{
    friend class ::FSnowfordDirectorPhotographyTest;
    friend struct FThresholdPIE;
    using FDirector=FSnowfordDirector;
    using FCandidate=FDirector::FCandidate;
    using EIntent=FDirector::EIntent;
    TUniquePtr<FDirector> Shadow;
    FStaging Stage;
    bool bRehearsal=false;
    TArray<FCombatWitness> Facts;
    TArray<FChain> Chains;
    TArray<FSeen> Seen;
    TArray<FDebt> Debts;
    TArray<FLocation> Locations;
    uint64 ReportedHit=0;
    TArray<FPlan> Cache;
    FTrack Tracks[FCombatRoster::Total];
    double CacheAt=-100.,LastTime=-1.,LastTrend=-1.,LastReview=-100.,LastContext=-100.,LastWide=-100.;
    double HoldUntil=-100.,LastAdvance=-100.,NextCheck=-100.,EndAt=-1.,LastSafety=-100.,ReadElapsed=0.,CheckedAt=-100.;
    double Drift=0.,MainLost=0.,LastFlow=0.,LastAcceleration=0.,LastJerk=0.,LastError=0.,AngleError=0.;
    double PartnerLost=0.;
    double LastSpeed=0.,LastAngular=0.,LastStep=0.,PriorStep=0.,LastPointTime=-1.,LastRecall=-100.,PrevCentre=-100.;
    int32 LastBalance=0,Missed=0,Decision=0,PlanId=0,Confirmation=0,LastVote=-1,CurrentSlot=INDEX_NONE;
    uint32 Round=0;
    uint64 Cursor=0,Pending=0,LastFallen[2]={},OrientationId=0,NextSynthetic=uint64(1)<<60;
    bool bPrepared=false,bChanged=false,bReacquire=false,bDrifting=false,bEntry=false,bAppliedCut=false;
    bool bLost=false,bUnsafe=false,bMeasured=false,bTraceEnabled=false;
    bool bLostPartner=false;
    FVector Anchor=FVector::ZeroVector,Velocity=FVector::ZeroVector,Acceleration=FVector::ZeroVector;
    FProjection Mark;
    FPose Applied,Requested;
    FPlan Live;
    FReading Screen;
    FTempo Tempo;
    FEdit Edit;
    FPath Route;
    bool MovingNow() const
    {
        return Route.Moving() && (Route.Elapsed>0. || !Live.Question.Preparation() || Live.Question.Event==EEvent::RpgReady);
    }
    const TCHAR* Gate=TEXT("idle");
    const TCHAR* Stop=TEXT("hold");
    FString Missing;
    FSnowfordDebugPanel Comparison;
    double Margin=0.,Challenger=0.,CurrentValue=0.;
    FChain* Chain(uint64 Id);
    const FChain* Chain(uint64 Id) const;
    const FSeen* Memory(uint64 Id) const;
    void Ingest(const FCombatWitness& Fact);
    uint32 CurrentVictims(uint64 ProofId,uint32 Affected) const;
    void UpdateFronts(const ACombatBattleSimulation& Battle);
    void RememberGap(const FDebt& Gap);
    void UpdateForecast(const ACombatBattleSimulation& Battle);
    void UpdateStage(const ACombatBattleSimulation& Battle);
    void StageIssues(const FFrame& Frame,TArray<FQuestion>& Issues) const;
    void Stabilize(const FFrame& Frame,TArray<FQuestion>& Issues);
    int32 ContinueWith(const FFrame& Frame) const;
    void Judge(const FFrame& Frame,FQuestion& Question) const;
    void StageRisk(const ACombatBattleSimulation& Battle);
    void StageGeometry(const FCombatWitness& Fact);
    void StageObserve(const FFrame& Frame,double Step);
    void StageBegin(const FFrame& Frame,const FPlan& Plan,bool bCut);
    void StageExit(const TCHAR* Reason);
    void StageOffer(const FFrame& Frame,const FPlan& Plan) const;
    void StageSample(const FFrame& Frame) const;
    void StageAngles(const FFrame& Frame,const FQuestion& Question,FPlan& Best,TArray<FPlan>* Angles=nullptr) const;
    bool StageEntry(const FFrame& Frame,FPlan& Plan) const;
    bool RehearseAngle(const FFrame& Frame,FPlan& Plan) const;
    bool OpenFront(const FFrame& Frame,FPlan& Plan) const;
    bool PortalRoute(const FFrame& Frame,const FPlan& Baseline,FPlan& Best) const;
    static constexpr double MinTransmission=.46;
    static void GatherPlumes(FFrame& Frame);
    static double BlastLight(const FFrame& Frame,const FVector& Origin,const FVector& Point,
        double Lead=0.,uint64 IgnoreBurst=0,bool bLensOnly=false);
    static bool InCloud(const FFrame& Frame,const FVector& Eye,double Lead);
    bool ExpectAnswer(const FFrame& Frame) const;
    bool WaitingForDust(const FFrame& Frame) const;
    bool RevealTogether(const FFrame& Frame,FPlan& Plan,int32 Partner) const;
    void OutcomeAngles(const FFrame& Frame,const FQuestion& Question,FPlan& Best) const;
    bool FutureClear(const FFrame& Frame,const FPose& View,int32 Id,double Lead) const;
    bool StageOpening(const FFrame& Frame,FPlan& Plan,const FPose& End,EForm Form,double Bend) const;
    void StageCoverage(const FFrame& Frame,double Step);
    bool DirectBeat(const FFrame& Frame,FPlan& Plan) const;
    bool StageRoute(const FFrame& Frame,FPlan& Plan,const FPose& End,EMotion Motion,
        const FBlocking& Blocking,double Bend=0.) const;
    bool ClearSegment(const FFrame& Frame,const FVector& From,const FVector& To,double Lead) const;
    bool SafeLanding(const FFrame& Frame,const FPath& Path,double From,bool bRequireActor) const;
    bool KeepsFrame(const FFrame& Frame,const FQuestion& Question,const FPose& View) const;
    bool HoldsExit(const FFrame& Frame,const FPose& View,int32 Id) const;
    bool ReserveFor(const FQuestion& Question) const;
    bool Preparing() const {return Stage.Mode.bStories && Stage.Mode.bRisk?Stage.Reservation.Held(LastTime):bPrepared;}
    void Questions(const FFrame& Frame,TArray<FQuestion>& Out) const;
    bool ReplyAllowed(const FFrame& Frame,int32 From,int32 To) const;
    bool SameLine(const FQuestion& Question) const;
    static FVector Body(const FCombatFighter& Unit);
    static FVector AnchorPoint(const FCombatFighter& Unit);
    static FVector Eye(const FPose& View) {return FDirector::CameraLocation(View);}
    static FPose At(FPose View,const FVector& Point,const FRotator& Angles);
    static FPose StageLens(const FVector& Camera,const FVector& Foot,const FVector& Aim,double Field);
    static FPose DepthLens(const FVector& Near,const FVector& Far,const FVector& Foot,
        double Aspect,double Gap,double Range,double Rise);
    static FPose DepthEnd(const FPose& Start,const FVector& Camera,const FVector& Near,
        const FVector& Far,double Aspect);
    void DepthAngles(const FFrame& Frame,const FQuestion& Question,FPlan& Best) const;
    bool DepthMove(const FFrame& Frame,FPlan& Plan) const;
    static void GatherCrowns(FFrame& Frame);
    static bool FallenBlocks(TConstArrayView<FFallenCrown> Crowns,const FVector& Origin,const FVector& Point);
    static bool Clear(const FFrame& Frame,const FPose& View,const FVector& Point,uint64 IgnoreBurst=0,double Lead=0.);
    static bool SmokeBlocks(TConstArrayView<FCombatSmoke> Clouds,const FVector& Eye,const FVector& Point,double At);
    static bool TrailBlocks(TConstArrayView<FCombatWake> Wakes,const FVector& Wind,const FVector& Eye,
        const FVector& Point,double At);
    static bool Safe(const FFrame& Frame,const FVector& From,const FVector& To);
    static bool Fit(const FFrame& Frame,const FQuestion& Question,ECard Card,double Side,
        double Depth,double Height,double Fov,double Azimuth,FPose& Out);
    FPerson Person(const FFrame& Frame,const FPose& View,int32 Id,bool bEntryView,bool bHands,
        bool bWide=false,bool bRocket=false,bool bGrenade=false,double DustLead=0.) const;
    FReading Read(const FFrame& Frame,const FQuestion& Question,const FPose& View,bool bEntryView) const;
    bool Framing(const FFrame& Frame,const FQuestion& Question,const FPose& Pose,ECard Card,
        int32 Variant,FPlan& Plan,bool bReveal=false) const;
    FPlan Cut(const FFrame& Frame,const FQuestion& Question);
    FPlan Move(const FFrame& Frame,const FQuestion& Question,const FPlan& Hold,const FPlan& Alternative) const;
    void ComposeEntry(const FFrame& Frame,FPlan& Plan) const;
    FPose PoseAt(const FPath& Path,double Elapsed) const;
    bool Validate(const FFrame& Frame,FPlan& Plan,EMotion Motion,const FPose& End,double Speed=0.) const;
    bool CheckPath(const FFrame& Frame,FPath& Path,const FQuestion& Question,double From,double Until) const;
    void Brake(const FFrame& Frame,const TCHAR* Why);
    void AdvanceMotion(FFrame& Frame);
    void Score(const FFrame& Frame,FPlan& Plan) const;
    static bool Prefer(const FPlan& Proposed,const FPlan& Existing,bool bSameQuestion);
    bool Licensed(const FFrame& Frame,FPlan& Plan,bool bRecovery) const;
    void Decide(FFrame& Frame,bool bSample);
    void Rest(FFrame& Frame);
    void Install(FFrame& Frame,FPlan Plan);
    void Sync(FFrame& Frame,bool bNew);
    void SampleTranslation(const FVector& Displacement,double Delta);
    void Observe(FFrame& Frame);
    void Finish(FFrame& Frame);
    void RecordPlan(const FFrame& Frame,const FPlan& Plan);
    void RecordEntry(const FFrame& Frame,const FCandidate& Previous,bool bInitial,bool bContinued,int32 PreviousThread);
    void RecordFrame(const FFrame& Frame) const;
    void RecordOutcome(const FFrame& Frame,FChain& Story);
    void ReportHits(const FFrame& Frame);
public:
    bool IsShadow() const {return Shadow.IsValid();}
    bool Readable() const {return Screen.bValid;}
    void Release();
    void Collect(const ACombatBattleSimulation& Battle,bool bPreview=false);
    void Tick(FDirector& Director,ASnowfordController& Controller,const ACombatBattleSimulation& Battle,
        float Delta,double Now,bool bShadow);
    void Describe(FSnowfordDirectorDebug& Out) const;
    FSnowfordDebugPanel Page(const FDirector& Director,int32 PageIndex,double Now,const ACombatBattleSimulation& Battle) const;
};
}
