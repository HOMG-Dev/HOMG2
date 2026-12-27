#include "Snowford/SnowfordPhotography.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"
#include "Camera/CameraActor.h"
#include "Engine/World.h"

namespace SnowfordLens
{
void FStudio::Release()
{
    if(Stage.Mode.Enabled())
    {
        StageExit(TEXT("player"));
        Stage.ResetView();
        Locations.Reset();
        for(auto& Story:Chains)
        {
            Story.Together=Story.Helping=0.;
            Story.bAidSample=false;
        }
    }
    if(Shadow)Shadow->MarkPlayerActivity(LastTime);
    bReacquire=true;
    Live={};
    Screen={};
    Route={};
    const int32 Number=Edit.Number;
    Edit={};
    Edit.Number=Number;
    Pending=0;
    Confirmation=0;
    LastVote=-1;
    CheckedAt=LastReview=LastSafety=HoldUntil=-100.;
    LastPointTime=-1.;
    EndAt=-1.;
    MainLost=PartnerLost=Drift=ReadElapsed=0.;
    bLostPartner=false;
    bLost=bUnsafe=bDrifting=bMeasured=false;
    PriorStep=LastStep=0.;
    for(auto& PersonTrack:Tracks)PersonTrack.Visible=PersonTrack.Legible=0.;
    for(auto& Entry:Seen)for(auto& ReadTime:Entry.Seconds)ReadTime=0.;
    for(auto& Story:Chains)
    {
        Story.ReadGesture=Story.ReadBall=0.;
        for(auto& ReadTime:Story.VictimRead)ReadTime=0.;
        Story.ReturnedUntil=-1.;
    }
    Cache.Reset();
}

void FStudio::Sync(FFrame& Frame,bool bNew)
{
    auto& Cine=Frame.Cine;
    const auto& Topic=Live.Question;
    auto& Shot=Cine.Current;
    if(bNew)Shot={};
    Shot.Primary=Topic.Primary;
    Shot.Secondary=Topic.Secondary;
    Shot.Pose=Live.Pose;
    Shot.Focus=Topic.Origin;
    Shot.SecondaryFocus=Topic.Destination;
    Shot.Score=Live.Rank.Value();
    Shot.Importance=Live.Rank.Base;
    Shot.Confidence=Live.Rank.Confidence;
    Shot.bShowsPair=Frame.Battle.Units.IsValidIndex(Topic.Secondary) &&
        (Live.Reading.Bits&Relation)!=0 && (bNew || !bLostPartner);
    Shot.bVisualBridge=Live.bBridge;
    Shot.bReply=Topic.bReply;
    Shot.bNewInformation=Live.Gain!=0;
    Shot.bSingleSubject=!Shot.bShowsPair;
    Shot.bReturn=Topic.bReturn;
    Shot.bSalvo=Topic.bSalvo;
    Shot.bTrackRunner=Route.Motion==EMotion::Run && Route.Moving();
    Shot.bReveal=Route.Motion==EMotion::Reveal || Route.Motion==EMotion::Lift;
    Shot.bSupport=Topic.bMoving && Topic.Secondary>=0 && !Topic.bRescue;
    if(Stage.Mode.Enabled() && Shot.bSupport)
    {
        const auto& Units=Frame.Battle.Units;
        Shot.bSupport=Units.IsValidIndex(Topic.Primary) && Units.IsValidIndex(Topic.Secondary) &&
            Units[Topic.Primary].Team==Units[Topic.Secondary].Team;
    }
    Shot.bUrgent=Live.Request.bDue;
    Shot.bRecovery=Live.bRecovery;
    Shot.Key=Topic.Id;
    if(Topic.bPayload && !Topic.bCancelled)
    {
        const auto* Story=Chain(Topic.Id);
        if(!Story)return;
        Shot.Kind=ESnowfordDirectorShot::Ordnance;
        Shot.Key=FDirector::OrdnanceKey(Topic.Primary,Story->Fact.Payload,Story->Fact.Stamp);
        Shot.bRocket=Story->bRocket;
        Shot.Stage=Topic.Flight()?2:Topic.Impact()?3:1;
        Shot.Intent=Topic.Preparation()?EIntent::Anticipate:
            Topic.Flight()?EIntent::Follow:EIntent::Impact;
        Shot.bSingleSubject=Shot.Stage==1;
        Shot.bImpactSubject=Topic.Impact() && Topic.Victims!=0;
        Shot.bPassView=Live.Card==ECard::D03;
        Shot.bTrackedProjectile=Story->bReleased;
        Shot.PredictedSeconds=FMath::Max(0.,Topic.Due-Frame.Time);
        Shot.LaunchOrigin=Story->Fact.From;
        Shot.Focus=Topic.Flight()?Story->Position:Topic.Impact()?Story->Fact.To:
            Frame.Battle.Units[Topic.Primary].Foot;
        Shot.SecondaryFocus=Story->End;
        Cine.bSawRelease=Story->bSawRelease;
        if(Topic.Flight())
        {
            const double Length=FVector::Dist(Story->Fact.From,Story->End);
            Cine.RocketTrackProgress=Length>1.?FMath::Clamp(FVector::Dist(Story->Fact.From,Story->Position)/Length,0.,1.):0.;
        }
    }
    else
    {
        Cine.bSawRelease=false;
        Shot.Stage=0;
        Shot.bTrackedProjectile=Shot.bRocket=Shot.bPassView=Shot.bImpactSubject=false;
        Shot.Kind=Topic.Finishing()?ESnowfordDirectorShot::Result:
            Topic.bRescue?ESnowfordDirectorShot::Rescue:
            Topic.bContext && (Live.Card==ECard::C02 || Live.Card==ECard::Player || Live.Card==ECard::Safe)?
                ESnowfordDirectorShot::Establishing:
            Live.Card==ECard::A02?ESnowfordDirectorShot::OverShoulder:
            Live.Card==ECard::A01 || Live.Card==ECard::B01 || Live.Card==ECard::B02 ||
            Live.Card==ECard::D01 || Live.Card==ECard::D02?
                ESnowfordDirectorShot::Micro:ESnowfordDirectorShot::Tactical;
        Shot.Intent=Topic.Finishing()?EIntent::Resolve:Topic.bRescue?EIntent::Rescue:
            Topic.bContext?EIntent::Establish:Topic.Outcome() || Topic.bRest || Topic.bCancelled?EIntent::React:Topic.bMoving?EIntent::Act:
            Shot.bShowsPair?EIntent::Explain:EIntent::Act;
        Shot.bContactFrame=!Topic.bMoving && !Topic.bContext && !Topic.bRescue && Shot.bShowsPair;
        Shot.bTreating=Topic.Stage==EFact::Aid;
        const bool bRestingDown=Topic.bRest && Frame.Battle.Units.IsValidIndex(Topic.Primary) &&
            !Frame.Battle.Units[Topic.Primary].Active() && !Frame.Battle.Units[Topic.Primary].bDead;
        Shot.FallenId=Topic.Fallen || bRestingDown?Topic.Primary:INDEX_NONE;
    }
}

void FStudio::Install(FFrame& Frame,FPlan Plan)
{
    auto& Cine=Frame.Cine;
    const auto& Topic=Plan.Question;
    const bool bInitial=!Live.bValid;
    const bool bSame=!bInitial && Topic.Id==Live.Question.Id;
    const bool bStage=bSame && (Topic.Stage!=Live.Question.Stage || Topic.Event!=Live.Question.Event);
    const bool bNewCast=bSame && (Topic.Primary!=Live.Question.Primary || Topic.Secondary!=Live.Question.Secondary ||
        Topic.Near()!=Live.Question.Near());
    const bool bCut=Plan.Choice==EChoice::Cut;
    Plan.bCollision=bUnsafe;
    Plan.LostBefore=MainLost;
    const bool bNewPlan=!bSame || bCut || bNewCast || Plan.Choice==EChoice::Move;
    if(bNewCast && !bCut && Stage.Read.bPassed && Topic.Near()==Stage.Blocking.To)
        Stage.Transferred=Topic.Id;
    bEntry=bNewPlan || bStage;
    if(Stage.Mode.Enabled() && bEntry)StageExit(Plan.bRecovery?TEXT("safety"):Topic.Finishing()?TEXT("finish"):
        Topic.bCancelled?TEXT("cancelled"):bCut?TEXT("cut"):TEXT("next"));
    const auto Before=Cine.Current;
    const int32 BeforeThread=Cine.EditorialThread;
    if(!bSame && Live.Question.bRescue)
    {
        auto* Interrupted=Chain(Live.Question.Id);
        if(Interrupted && Interrupted->Active())Interrupted->ReturnedUntil=Frame.Time+8.;
    }
    if(!bSame && !bInitial && Frame.Time-LastRecall>=.35 && CurrentSlot>=0)
    {
        const auto* Routes=Frame.Battle.SpectatorRoutes();
        const auto* Known=Memory(Live.Question.Id);
        if(Routes && Known && (Known->Learned&Landmark) && Routes->Cover.IsValidIndex(CurrentSlot))
        {
            const auto& Cover=Routes->Cover[CurrentSlot];
            const auto Centre=Project(Frame.View,Eye(Frame.View),Cover.Foot+FVector(0,0,78.),Frame.Aspect);
            if(Centre.Inside() && Clear(Frame,Frame.View,Cover.Foot+FVector(0,0,78.)))
            {
                Locations.RemoveAll([&](const FLocation& Old){return Old.Slot==CurrentSlot || Frame.Time-Old.At>40.;});
                Locations.Add({Frame.View,Centre,Live.Card,Live.Question.Id,CurrentSlot,Frame.Time,Cover.Foot,Cover.Normal,Cover.Surface});
            }
        }
    }
    if(bCut || Plan.Choice==EChoice::Move)
    {
        Route=Plan.Path;
        NextCheck=Frame.Now+.1;
        Cine.StopMotion();
        Stop=Route.Moving()?TEXT("committed"):TEXT("world_anchor");
    }
    else if(bInitial || !Route.Moving())Route={};
    if(bCut)
    {
        for(auto& Track:Tracks)Track.Visible=Track.Legible=0.;
        for(auto& Story:Chains)
        {
            Story.ReadGesture=Story.ReadBall=0.;
            Story.Together=Story.Helping=0.;
            Story.bAidSample=false;
            for(auto& ReadTime:Story.VictimRead)ReadTime=0.;
        }
        bAppliedCut=true;
        bMeasured=false;
        PriorStep=LastStep=0.;
        bUnsafe=false;
        if(Plan.bRecovery)
        {
            LastSafety=Frame.Now;
            Edit.ProtectedUntil=Frame.Now+1.6;
        }
    }
    if(bNewPlan)
    {
        ++PlanId;
        if(bInitial || bCut)++Cine.TraceShotIndex;
        if(bCut || bInitial)
        {
            Cine.ShotStarted=Frame.Now;
            ReadElapsed=0.;
            Edit.Read=0.;
        }
        if(!bSame || bCut || Plan.Choice==EChoice::Move || Topic.Near()!=Live.Question.Near())
        {
            PartnerLost=0.;
            bLostPartner=false;
            if(!bSame || bCut)LastReview=LastAdvance=Frame.Time;
            LastRecall=Frame.Time;
            CurrentSlot=Frame.Battle.Units.IsValidIndex(Topic.Near())?
                Frame.Battle.Units[Topic.Near()].Position.Slot:INDEX_NONE;
            MainLost=Drift=0.;
            bDrifting=bLost=false;
            Anchor=Frame.Battle.Units.IsValidIndex(Topic.Near())?AnchorPoint(Frame.Battle.Units[Topic.Near()]):Topic.Origin;
            Mark=Project(Plan.Choice==EChoice::Move?Frame.View:Plan.Pose,
                Eye(Plan.Choice==EChoice::Move?Frame.View:Plan.Pose),Anchor,Frame.Aspect);
        }
    }
    if(!bSame || bStage || bCut || bNewCast)
    {
        PartnerLost=0.;
        bLostPartner=false;
        Cine.OrbitSeconds=0.f;
        Cine.Viewer.Primary=Cine.Viewer.Secondary=Cine.Viewer.Pair=Cine.Viewer.Outcome=0.f;
        Cine.Viewer.bReadOutcome=Cine.Viewer.bReadPair=false;
        Cine.RocketTrackProgress=0.f;
    }
    if(auto* Story=Chain(Topic.Id))
    {
        if(Topic.Flight() && bCut)Story->bFlightCut=true;
        if(Topic.Impact() && bCut)Story->bResultCut=true;
        Story->bHadFocus=true;
        Story->bSalvo|=Topic.bSalvo;
        Story->ReturnedUntil=-1.;
        if(bStage || !bSame)
        {
            LastReview=LastAdvance=Frame.Time;
            HoldUntil=Frame.Now+FMath::Max(0.,Story->Hold()-(Frame.Time-Story->Fact.At));
            if(Stage.Mode.bStories && ((Stage.Mode.bRisk && !Story->bRescue && !Story->Fact.Affected) ||
                (Stage.Mode.bAid && Story->bRescue && Topic.Intent.Level<2)))HoldUntil=Frame.Now;
        }
    }
    else if(!bSame)HoldUntil=Topic.Fallen?Frame.Now+1.05:Frame.Now;
    if(Topic.bPayload && Edit.BurstCuts)Edit.EndBurst(Frame.Now);
    const bool bContinued=!bInitial && (bSame || SameLine(Topic));
    Edit.Commit(Plan.Request,Frame.Now);
    Live=Plan;
    bReacquire=false;
    Live.bValid=true;
    Cine.bHasShot=true;
    Cine.bActive=true;
    Cine.bTransitioning=Route.Moving();
    Cine.Transition=bCut?ESnowfordDirectorTransition::HardCut:
        Route.Blocking.Form==EForm::Pan?ESnowfordDirectorTransition::Pan:
        Route.Blocking.Form==EForm::Arc?ESnowfordDirectorTransition::OrbitArc:
        Route.Motion==EMotion::Lift?ESnowfordDirectorTransition::Crane:
        Route.Moving()?ESnowfordDirectorTransition::Truck:ESnowfordDirectorTransition::ActionMatch;
    Cine.StartPose=Frame.View;
    Cine.TargetPose=Cine.DesiredPose=Route.Moving()?Route.End:Plan.Pose;
    Cine.TransitionDuration=Route.Duration;
    Cine.ShotMotionDuration=Tempo.Times().Review;
    Cine.bQuickShot=Edit.BurstCuts>0 || Plan.Request.bBurst;
    Cine.QuickShotCount=Plan.Request.bBurst?(Edit.BurstCuts?2:3):0;
    Cine.MotionAmount=Route.Moving()?1.f:0.f;
    Sync(Frame,true);
    if(bNewPlan || bStage)
    {
        Cine.CommitThread(Cine.Current,Frame.Now);
        Cine.History.Add({Cine.Current.Key,Frame.Now,Topic.Origin,INDEX_NONE,Cine.EditorialThread});
        Cine.History.RemoveAll([&](const FDirector::FHistory& Entry){return Frame.Now-Entry.At>40.;});
        if(Plan.Card==ECard::C02)LastWide=Frame.Now;
    }
    if(bCut)Cine.RecordCut(Frame.Now);
    if(Stage.Mode.Enabled() && bEntry)StageBegin(Frame,Plan,bCut);
    Gate=bInitial?TEXT("opening"):Topic.Finishing()?TEXT("finish"):Plan.bRecovery?TEXT("safety"):
        bStage?TEXT("next_beat"):Plan.bRecall?TEXT("recall"):Plan.Request.bFlight?TEXT("receiver"):
        Plan.Request.bBurst?TEXT("burst"):Plan.Request.bDue?TEXT("deadline"):ChoiceName(Plan.Choice);
    if(bNewPlan || bStage)RecordEntry(Frame,Before,bInitial,bContinued,BeforeThread);
}

void FStudio::Finish(FFrame& Frame)
{
    const auto& Battle=Frame.Battle;
    const bool bEnding=Battle.bFinished;
    if(bEnding)
    {
        if(EndAt<0.)
        {
            EndAt=Frame.Now;
            Edit.EndBurst(Frame.Now);
            Debts.Reset();
            if(Route.Moving())Brake(Frame,TEXT("finish"));
        }
        if(Live.Question.Finishing() && !bUnsafe && Frame.Now-CheckedAt<6.)return;
        if(Live.Question.Finishing() && !bUnsafe && Safe(Frame,Eye(Frame.View),Eye(Frame.View)))
        {
            CheckedAt=Frame.Now;
            return;
        }
        if(Frame.Now-EndAt<1.45 && (Screen.Bits&Result) && !bUnsafe && Live.bValid)return;
    }
    FQuestion Topic;
    Topic.Event=bEnding?EEvent::Finish:EEvent::Opening;
    if(Stage.Mode.bStories)
    {
        Topic.Intent.Change=EChange::Orient;
        Topic.Intent.Level=bEnding?4:2;
        Topic.Intent.Order=bEnding?EOrder::Answer:EOrder::Open;
    }
    Topic.At=Frame.Time;
    Topic.Id=NextSynthetic++;
    Topic.Wanted=Front;
    Topic.bContext=true;
    Topic.bOpening=!Live.bValid && !bReacquire;
    FVector Centre=FVector::ZeroVector;
    int32 Count=0;
    for(const auto& Unit:Battle.Units)
    {
        if(!Unit.Active())continue;
        if(Topic.Primary==INDEX_NONE)Topic.Primary=Unit.Id;
        else if(Topic.Secondary==INDEX_NONE || (!bEnding && Unit.Team!=Battle.Units[Topic.Primary].Team))
            Topic.Secondary=Unit.Id;
        Centre+=Unit.Foot;
        ++Count;
    }
    if(!Count && !Battle.Units.IsEmpty())
    {
        Topic.Primary=Battle.Units[0].Id;
        for(const auto& Unit:Battle.Units)
            if(Unit.DownAt>Battle.Units[Topic.Primary].DownAt)Topic.Primary=Unit.Id;
        Centre=Battle.Units[Topic.Primary].Foot;
    }
    if(Topic.Primary<0)return;
    if(Count)Centre/=double(Count);
    Topic.Origin=Battle.Units[Topic.Primary].Foot;
    Topic.Destination=Topic.Secondary>=0?Battle.Units[Topic.Secondary].Foot:Centre+FVector(900,0,0);
    FPlan Best=Cut(Frame,Topic);
    if(!Best.bValid)
    {
        double Range=2000.;
        for(const auto& Unit:Battle.Units)
            if(Unit.Active())Range=FMath::Max(Range,FVector::Dist2D(Centre,Unit.Foot));
        for(double Heading:{Frame.View.Look.Yaw,90.,-90.,35.,-50.,130.})
        {
            const double Height=FMath::Max(3400.,Range*1.12);
            const FVector Position=Centre+FVector(0,0,Height)-FRotator(0.,Heading,0.).Vector()*Height*.88;
            const FPose Backup=FDirector::PoseFromCameraAndFocus(Position,Centre,70.f);
            if(!Safe(Frame,Position,Position))continue;
            auto Reading=Read(Frame,Topic,Backup,false);
            if(!Reading.bValid && Count>0)continue;
            Best.Pose=Backup;
            Best.Question=Topic;
            Best.Card=ECard::Safe;
            Best.Choice=EChoice::Cut;
            Best.Reading=Reading;
            Best.bValid=true;
            Best.Reject=nullptr;
            Score(Frame,Best);
            break;
        }
    }
    if(!Best.bValid)
    {
        Gate=TEXT("no_safe_view");
        return;
    }
    Best.bRecovery=!bEnding && Live.bValid;
    Best.Request.Choice=EChoice::Cut;
    Best.Request.bOverride=true;
    Best.Request.bOpening=!Live.bValid;
    CheckedAt=Frame.Now;
    Install(Frame,Best);
}

void FStudio::Tick(FDirector& Director,ASnowfordController& Controller,const ACombatBattleSimulation& Battle,
    float Delta,double Now,bool bShadow)
{
    if(bShadow && !Shadow)
    {
        Shadow=MakeUnique<FDirector>();
        Shadow->Reset(Now);
    }
    auto& Cine=bShadow?*Shadow:Director;
    const double Step=FMath::IsFinite(Delta) && Delta>0.f && !Controller.GetWorld()->IsPaused()?
        FMath::Min(.0834,double(Delta)):0.;
    int32 Width=0,Height=0;
    Controller.GetViewportSize(Width,Height);
    const double Aspect=Width>0 && Height>0?double(Width)/Height:16./9.;
    FPose Actual=Cine.CurrentPose(Controller);
    if(Controller.Rig)Actual=At(Actual,Controller.Rig->GetActorLocation(),Controller.Rig->GetActorRotation());
    if(bShadow && Live.bValid)Actual=Applied;
    FFrame Frame{Cine,Controller,Battle,Actual,Now,Battle.Time,Step,Aspect,bTraceEnabled,bShadow,{}};
    GatherCrowns(Frame);
    if(Stage.Mode.bMotion)GatherPlumes(Frame);
    for(const auto& Soldier:Battle.Units)Tracks[Soldier.Id].Sample(Battle,Soldier);
    if(!Live.bValid)
    {
        Cine.bHasShot=false;
        Cine.bActive=true;
        Cine.LastDecision=Now-.2;
        if(!bReacquire)Cine.ClearEditorialState();
    }
    bAppliedCut=false;
    bEntry=false;
    Edit.Refill(Step,Tempo.Forecast,Preparing());
    if(Edit.BurstCuts && Now-Edit.BurstAt>=3.8)Edit.EndBurst(Now);
    Cine.RhythmBudget=Edit.Credit;
    Cine.RhythmIntensity=Tempo.Heat;
    Cine.RhythmTrend=Tempo.Trend;
    Cine.UpdateContacts(Battle.Units,Battle.Time);
    bUnsafe=!Safe(Frame,Eye(Actual),Eye(Actual));
    const bool bSample=Now-Cine.LastDecision>=.0999;
    if(Battle.bFinished)Finish(Frame);
    else if(!Live.bValid || bSample || bChanged || bUnsafe || (bLost && Now-CheckedAt>.0999) ||
        (Live.Question.bPayload && Chain(Live.Question.Id) && Chain(Live.Question.Id)->Flying()))
    {
        if(bSample)Cine.LastDecision=Now;
        CheckedAt=Now;
        Decide(Frame,bSample);
    }
    bChanged=false;
    if(!Live.bValid)return;
    Sync(Frame,false);
    AdvanceMotion(Frame);
    Applied=Requested;
    if(!bShadow)
    {
        if(Controller.Storey!=Cine.Current.Storey)
        {
            Controller.ShowStorey(Cine.Current.Storey);
            Controller.bHallOpen=false;
        }
        Controller.ApplyDirectorPose(Requested,bAppliedCut);
        Applied=Cine.CurrentPose(Controller);
        if(Controller.Rig)Applied=At(Applied,Controller.Rig->GetActorLocation(),Controller.Rig->GetActorRotation());
    }
    Cine.OrbitSeconds+=Step;
    Cine.RhythmBudget=Edit.Credit;
    Observe(Frame);
    if(bShadow)return;
    const TCHAR* Phase=MovingNow()?TEXT("transition"):Live.Question.Flight()?
        Live.Card==ECard::D03?TEXT("flight_sector"):TEXT("flight_shoulder"):TEXT("hold");
    Cine.TraceCamera(Controller,Battle,float(Step),Phase,float(Route.Fraction(Route.Elapsed)),
        !bUnsafe,FDirector::CameraHasGroundClearance(Controller,Eye(Applied)));
    Cine.CaptureFrame(Battle,float(Step));
}
}
