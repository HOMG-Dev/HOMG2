#include "Director/BattleDirector.h"

// Keep combat evidence on simulation time. Cuts and reading intervals use
// the camera clock, which can run while the simulation is stopped.
void FBattleDirector::ClearEditorialState()
{
    EditorialThread=0;
    EditorialAction=0;
    EditorialThreadPrimary=EditorialThreadSecondary=INDEX_NONE;
    EditorialThreadLast=-100.;
    Contacts.Reset();
    LastContactUpdate=-100.f;
    Viewer={};
}

bool FBattleDirector::ContinuesEditorialThread(const FCandidate& Shot,double Now) const
{
    return ThreadLink(Shot,Now)!=nullptr;
}

const TCHAR* FBattleDirector::ThreadLink(const FCandidate& Shot,double Now) const
{
    using EKind=EBattleDirectorShot;
    if(!EditorialThread || Shot.Kind==EKind::Establishing || Shot.Kind==EKind::Result)return nullptr;
    if(Now-EditorialThreadLast>16.)return nullptr;
    if(Shot.Key && Shot.Key==EditorialAction)return TEXT("同一行动");
    const auto Shares=[this](int32 Id)
    {
        return Id>=0 && (Id==EditorialThreadPrimary || Id==EditorialThreadSecondary);
    };
    if(!Shares(Shot.Primary) && !Shares(Shot.Secondary))return nullptr;
    if(Shares(Shot.Primary) && Shares(Shot.Secondary))return TEXT("同一对人物");
    // A single shared fighter must actually connect the shots. An old aim
    // target or two unrelated firefights on the same street are not a link.
    if(Shares(Shot.Primary) && Viewer.Saw(Shot.Primary))return TEXT("主角在前镜已可读");
    if(Shares(Shot.Secondary) && Viewer.Saw(Shot.Secondary))return TEXT("关联者在前镜已可读");
    if(Shot.Kind==EKind::Rescue && Shares(Shot.Secondary))return TEXT("接续伤员的救援");
    if(Shot.Kind==EKind::Ordnance && (Shot.bIncoming || Shot.bOnSubject || Shot.bSalvo))
        return TEXT("关联人物的连续投射");
    return nullptr;
}

void FBattleDirector::CommitThread(const FCandidate& Shot,double Now)
{
    if(Shot.Kind==EBattleDirectorShot::Establishing)
    {
        if(bDebug)Diagnostics.Link=EditorialThread?TEXT("全景插入，不另开故事线"):TEXT("全景定向，尚无局部故事线");
        return;
    }
    if(Shot.Kind==EBattleDirectorShot::Result)
    {
        ClearEditorialState();
        if(bDebug)Diagnostics.Link=TEXT("战斗结算，局部故事线已清空");
        return;
    }
    const FHistory* Interrupted=Shot.bReturn?History.FindByPredicate([&](const FHistory& H)
        {return H.Key==Shot.Key && H.Thread>0 && Now-H.At<=16.;}):nullptr;
    const TCHAR* Link=ThreadLink(Shot,Now);
    if(bDebug)
    {
        Diagnostics.Link=Interrupted?TEXT("恢复被打断的救援"):
            Link?FString::Printf(TEXT("延续 · %s"),Link):
            !EditorialThread?TEXT("新建 · 首个局部行动"):
            Now-EditorialThreadLast>16.?TEXT("新建 · 上一条线已超时"):TEXT("新建 · 与上一条线无有效关联");
    }
    if(Interrupted)EditorialThread=Interrupted->Thread;
    else if(!Link)EditorialThread=++NextEditorialThread;
    EditorialAction=Shot.Key;
    EditorialThreadLast=Now;
    // Replace both roles atomically, including INDEX_NONE on a miss. Never
    // carry a former opponent forward when the victim or the story changes.
    EditorialThreadPrimary=Shot.Primary;
    EditorialThreadSecondary=Shot.Secondary;
}

const FBattleDirector::FContact* FBattleDirector::FindContact(int32 A,int32 B) const
{
    return Contacts.FindByPredicate([=](const FContact& C){return C.Matches(A,B);});
}

void FBattleDirector::UpdateContacts(const TArray<FCombatFighter>& Units,float Time)
{
    if(Time-LastContactUpdate<.09f)return;
    const float Step=FMath::Clamp(Time-LastContactUpdate,0.f,.5f);
    LastContactUpdate=Time;
    // A pair defines a firing lane, even when the ends are hundreds of
    // metres apart. Do not merge parallel streets by midpoint proximity.
    for(const FCombatFighter& A:Units)
    for(const FCombatFighter& B:Units)
    {
        if(A.Team==B.Team || A.Id>=B.Id)continue;
        const auto LastFire=[Time](const FCombatFighter& S,const FCombatFighter& T)
        {
            const float Sent=S.BurstTarget.Enemy==T.Id?S.LastShot:-100.f;
            const float Received=T.LastIncomingFrom==S.Id?T.LastIncoming:-100.f;
            const float Aim=S.Action==ECombatAction::Aim && S.Position.Watch.Enemy==T.Id &&
                Time-S.AimFrom<1.2f?S.AimFrom:-100.f;
            return FMath::Max3(Sent,Received,Aim);
        };
        const float AB=LastFire(A,B),BA=LastFire(B,A);
        const float Stamp=FMath::Max(AB,BA);
        if(Stamp<0.f || Time-Stamp>3.5f || Time<Stamp)continue;
        FContact* Found=Contacts.FindByPredicate([&](const FContact& C){return C.Matches(A.Id,B.Id);});
        if(!Found)Found=&Contacts.AddDefaulted_GetRef();
        FContact& Lane=*Found;
        const auto& Source=AB>=BA?A:B;
        const auto& Target=AB>=BA?B:A;
        Lane.Source=Source.Id;
        Lane.Target=Target.Id;
        Lane.Centre=(Source.Foot+Target.Foot)*.5;
        Lane.LastEvidence=Stamp;
        Lane.bCasualty=!A.Active() || !B.Active();
        Lane.bCounterfire=Time-FMath::Min(AB,BA)<2.f;
        Lane.bPinned=Target.Pressure.Pinned(Time);
        Lane.bWithdrawal=A.Action==ECombatAction::Retreat || B.Action==ECombatAction::Retreat;
        const bool bIncoming=Target.LastIncomingFrom==Source.Id && Time-Target.LastIncoming<1.6f;
        const bool bFired=Source.BurstTarget.Enemy==Target.Id && Time-Source.LastShot<1.6f;
        Lane.bFired=bFired;
        Lane.bIncoming=bIncoming;
        Lane.bAimed=Source.Action==ECombatAction::Aim && Source.Position.Watch.Enemy==Target.Id &&
            Time-Source.AimFrom<1.2f;
        const float Decay=FMath::Exp(-(Time-Stamp)/2.3f);
        Lane.Confidence=(bIncoming?1.f:bFired?.9f:.62f)*Decay;
        const FVector Axis=(Target.Foot-Source.Foot).GetSafeNormal2D();
        const float Rate=float(FVector::DotProduct(Axis,Source.Move-Target.Move));
        Lane.Closing=FMath::Lerp(Lane.Closing,Rate,1.f-FMath::Exp(-Step*2.f));
        const float Force=Decay*(.28f+.24f*int32(bFired)+.18f*int32(bIncoming)+
            .18f*int32(Lane.bCounterfire)+.12f*int32(Lane.bPinned || Lane.bWithdrawal));
        const float Old=Lane.Heat;
        Lane.Heat=FMath::Lerp(Old,Force,1.f-FMath::Exp(-Step*2.6f));
        Lane.Trend=FMath::Lerp(Lane.Trend,(Lane.Heat-Old)/FMath::Max(.01f,Step),.32f);
    }
    Contacts.RemoveAll([&](const FContact& C)
    {
        return !Units.IsValidIndex(C.Source) || !Units.IsValidIndex(C.Target) ||
            Time-C.LastEvidence>(C.bCasualty?1.8f:3.5f);
    });
}

void FBattleDirector::ObserveEvidence(float Time,float Step,bool bPrimary,bool bSecondary,
    bool bPair,bool bOutcome)
{
    // Require a continuous readable interval, not a glimpse on a cut or a
    // large delta from a hitch. The on-screen subjects can change in flight.
    const auto Streak=[Step](float& Seconds,bool bVisible)
    {
        Seconds=bVisible?Seconds+FMath::Clamp(Step,0.f,.0834f):0.f;
        return Seconds>=.2f-1.e-4f;
    };
    Viewer.VisibleA=Streak(Viewer.Primary,bPrimary)?Current.Primary:INDEX_NONE;
    Viewer.VisibleB=Streak(Viewer.Secondary,bSecondary)?Current.Secondary:INDEX_NONE;
    const bool bRead=Streak(Viewer.Pair,bPair);
    const bool bResult=Streak(Viewer.Outcome,bOutcome);
    Viewer.bReadPair|=bRead;
    Viewer.bReadOutcome|=bResult;
    Viewer.ReactionGap=Current.Stage==3 && Current.bImpactSubject && Viewer.bReadOutcome && !bOutcome?
        Viewer.ReactionGap+FMath::Clamp(Step,0.f,.0834f):0.f;
    if(bRead)Viewer.LastContext=Time;
    for(FContact& Lane:Contacts)
    {
        if(!Lane.Matches(Current.Primary,Current.Secondary))continue;
        if(bRead)Lane.LastRead=Time;
        if(bResult)Lane.LastOutcome=Time;
        if(Viewer.Saw(Lane.Source) && (Current.Intent==EIntent::Act ||
            Current.Intent==EIntent::Anticipate))Lane.LastAction=Time;
    }
}

void FBattleDirector::ObserveFrame(const IDirectorCameraHost& Controller,
    const IDirectorObservation& Battle,float DeltaSeconds)
{
    if(!bHasShot)return;
    const auto View=CurrentPose(Controller);
    if(Current.Kind==EBattleDirectorShot::Establishing)
    {
        int32 Teams=0;
        for(const auto& F:Battle.View().Units)
        {
            if(!F.Active() || (Teams&(1<<F.Team)))continue;
            if(SubjectVisible(Controller,Battle,View,F.Foot+FVector(0,0,F.HeadHeight())))
                Teams|=1<<F.Team;
            if(Teams==3)break;
        }
        Viewer.Pair=Teams==3?Viewer.Pair+FMath::Clamp(DeltaSeconds,0.f,.0834f):0.f;
        if(Viewer.Pair>=.5f)Viewer.LastContext=Battle.View().Time;
        return;
    }
    const auto Visible=[&](int32 Id)
    {
        if(!Battle.View().Units.IsValidIndex(Id))return false;
        const auto& F=Battle.View().Units[Id];
        return !F.bDead && SubjectVisible(Controller,Battle,View,
            F.Foot+FVector(0,0,F.Active()?F.HeadHeight()*.72:55.));
    };
    const bool bA=Visible(Current.Primary),bB=Visible(Current.Secondary);
    const bool bPair=bA && bB && Current.Stage==0 && !Current.bSupport &&
        Current.Kind!=EBattleDirectorShot::Rescue && PairReadable(Controller,Battle,Current,View);
    const auto ReadImpact=[&]()
    {
        if(!Current.bImpactSubject)return BurstVisible(Controller,Battle,Current,View);
        if(!Battle.View().Units.IsValidIndex(Current.Secondary))return false;
        const auto& Victim=Battle.View().Units[Current.Secondary];
        const FVector Body=Victim.Foot+FVector(0,0,Victim.Active()?Victim.HeadHeight()*.72:55.);
        return ReactionReadable(Controller,Battle,View,Body);
    };
    const bool bOutcome=Current.FallenId!=INDEX_NONE?
        (Current.FallenId==Current.Primary?bA:bB):
        Current.Stage==3?ReadImpact():
        (Current.Intent==EIntent::React && bA);
    ObserveEvidence(Battle.View().Time,DeltaSeconds,bA,bB,bPair,bOutcome);
}

bool FBattleDirector::PairReadable(const IDirectorCameraHost& Controller,
    const IDirectorObservation& Battle,const FCandidate& Shot,const FBattleDirectorPose& View) const
{
    if(!Battle.View().Units.IsValidIndex(Shot.Primary) || !Battle.View().Units.IsValidIndex(Shot.Secondary))return false;
    const auto& A=Battle.View().Units[Shot.Primary];
    const auto& B=Battle.View().Units[Shot.Secondary];
    if(!A.Active() || !B.Active() || A.Team==B.Team)return false;
    const FVector Eye=CameraLocation(View);
    const double Tangent=FMath::Tan(FMath::DegreesToRadians(double(View.FOV)*.5));
    double X[2];
    int32 Index=0;
    for(const auto* F:{&A,&B})
    {
        const FVector Body=F->Foot+FVector(0,0,F->HeadHeight()*.72);
        const FVector Local=View.Look.UnrotateVector(Body-Eye);
        const double Half=Local.X*Tangent;
        // A projected speck directly behind a helmet cannot explain a duel.
        if(Half<=1. || F->HeadHeight()/(2.*Half)<.005 ||
            !SubjectVisible(Controller,Battle,View,Body))return false;
        X[Index++]=Local.Y/Half;
    }
    return FMath::Abs(X[0]-X[1])>.17;
}

bool FBattleDirector::IsReply(const TArray<FCombatFighter>& Units,
    const FCandidate& Shot,float Time) const
{
    using EKind=EBattleDirectorShot;
    if(!bHasShot || Current.Stage!=0 || Current.bSupport || Current.Kind==EKind::Rescue ||
       Shot.Primary!=Current.Secondary || Shot.Secondary!=Current.Primary ||
       !Viewer.Saw(Current.Primary) || !Units.IsValidIndex(Shot.Primary) ||
       !Units.IsValidIndex(Shot.Secondary) || !Shot.bFreshAction)return false;
    const auto& Recipient=Units[Shot.Primary];
    const auto& Sender=Units[Shot.Secondary];
    if(!Recipient.Active() || !Sender.Active() || Recipient.Team==Sender.Team)return false;
    // A name in a target slot alone cannot license a long reverse cut.
    const bool bReceived=Recipient.LastIncomingFrom==Sender.Id &&
        Time-Recipient.LastIncoming<1.95f && Time>=Recipient.LastIncoming;
    const bool bReturns=Recipient.BurstTarget.Enemy==Sender.Id &&
        (Recipient.Firing() || Time-Recipient.LastShot<.5f);
    return (bReceived && (Recipient.bIncomingHit || Recipient.Pressure.Pinned(Time) ||
            Recipient.Moving() || Recipient.Crouch>.5f || Recipient.bDressing)) ||
        (bReturns && (bReceived || Viewer.bReadPair ||
            (Sender.LastIncomingFrom==Recipient.Id && Time-Sender.LastIncoming<.7f)));
}

void FBattleDirector::AssessCandidate(const IDirectorCameraHost& Controller,
    const IDirectorObservation& Battle,FCandidate& Shot) const
{
    if(!Shot.bValid || !Battle.View().Units.IsValidIndex(Shot.Primary))return;
    Shot.bShowsPair=Shot.Stage==0 && PairReadable(Controller,Battle,Shot,Shot.Pose);
    if((Shot.Intent==EIntent::Explain || Shot.Kind==EBattleDirectorShot::OverShoulder) &&
       !Shot.bShowsPair)
    {
        Shot.bValid=false;
        return;
    }
    const auto Retains=[&](int32 Id)
    {
        if(!Viewer.Saw(Id) || !Battle.View().Units.IsValidIndex(Id))return false;
        const auto& F=Battle.View().Units[Id];
        return SubjectVisible(Controller,Battle,Shot.Pose,
            F.Foot+FVector(0,0,F.Active()?F.HeadHeight()*.72:55.));
    };
    Shot.bVisualBridge=Retains(Shot.Primary) || Retains(Shot.Secondary);
    Shot.bReply=IsReply(Battle.View().Units,Shot,Battle.View().Time) &&
        !CrossesAxis(Battle.View().Units,Current,Shot,CurrentPose(Controller));
    Shot.bNewInformation=Shot.bReply;
    const FContact* Lane=FindContact(Shot.Primary,Shot.Secondary);
    if(!Lane || Lane->bCasualty)return;
    Shot.Confidence=Lane->Confidence;
    Shot.Importance=Lane->Heat;
    const bool bNewPair=Shot.bShowsPair && Battle.View().Time-Lane->LastRead>6.f;
    const bool bResponse=Shot.Intent==EIntent::React && Shot.Primary==Lane->Target &&
        Lane->LastAction>Lane->LastOutcome && Battle.View().Time-Lane->LastAction<3.f;
    const bool bReturnFire=Lane->bCounterfire && Shot.Primary==Current.Secondary &&
        Shot.Secondary==Current.Primary && Shot.Intent==EIntent::Act;
    Shot.bNewInformation|=bNewPair || bResponse || bReturnFire;
}

// Find an oblique two-shot along a *specific* exchange. At long range the
// near fighter supplies scale. The opposite end stays clear of that fighter,
// trees and cover. Both the start and the slide must be readable.
bool FBattleDirector::FrameContact(const IDirectorCameraHost& Controller,
    const IDirectorObservation& Battle,FCandidate& Shot) const
{
    const auto& A=Battle.View().Units[Shot.Primary];
    const auto& B=Battle.View().Units[Shot.Secondary];
    const FVector Axis=(B.Foot-A.Foot).GetSafeNormal2D();
    const FVector Side(-Axis.Y,Axis.X,0.);
    const double Span=FVector::Dist2D(A.Foot,B.Foot);
    if(Span<450. || Span>30000.)return false;
    const FVector Near=A.Foot+FVector(0,0,A.HeadHeight()*.72);
    const FVector Far=B.Foot+FVector(0,0,B.HeadHeight()*.72);
    const bool bScale=Shot.Intent==EIntent::Scale;
    const auto From=CurrentPose(Controller);
    const double Back=FMath::Clamp(Span*(bScale?.17:.28),650.,bScale?3850.:2800.);
    double Best=-DBL_MAX;
    for(double Sign:{-1.,1.})
    for(double Height:{.16,.27,.39,.53,.73,1.05})
    {
        const FVector Eye=Near-Axis*Back+Side*(Sign*Back*(bScale?.44:.73))+
            FVector(0.,0.,FMath::Max(300.,Back*Height));
        if(!CameraHasGroundClearance(Controller,Eye))continue;
        const FVector Ray=(Near-Eye).GetSafeNormal()*.54+(Far-Eye).GetSafeNormal()*.46;
        const double Depth=FVector::Dist(Eye,Near);
        auto View=PoseFromCameraAndFocus(Eye,Near,bScale?37.f:50.f);
        const FRotator Look=Ray.Rotation();
        View=PlaceLens(View,Eye,FVector(Look.Pitch,Look.Yaw,View.FOV));
        int32 Width=0,HeightPx=0;
        Controller.GetViewportSize(Width,HeightPx);
        const double Aspect=Width>0 && HeightPx>0?double(Width)/HeightPx:16./9.;
        View.FOV=PairFOV(View,Aspect,Near,Far);
        if(!PairReadable(Controller,Battle,Shot,View) ||
            !SubjectVisible(Controller,Battle,View,A.Foot+FVector(0,0,A.HeadHeight())) ||
            !SubjectVisible(Controller,Battle,View,B.Foot+FVector(0,0,B.HeadHeight())))continue;
        const double Trees=FMath::Max(CanopyRisk(Controller,View,Near),CanopyRisk(Controller,View,Far));
        if(Trees>.64)continue;
        const double Travel=Sign*FMath::Min(Depth*.125,bScale?520.:260.);
        const FVector Right=FRotator(0.,Look.Yaw+90.,0.).Vector();
        bool bSlide=true;
        for(double U:{.5,1.})
        {
            const FVector End=Eye+Right*Travel*U;
            const FRotator Pan=(Eye+Look.Vector()*Depth-End).Rotation();
            const auto Future=PlaceLens(View,End,FVector(Pan.Pitch,Pan.Yaw,View.FOV));
            if(!Battle.SpectatorCanSee(Eye,End) || !CameraHasGroundClearance(Controller,End) ||
                !PairReadable(Controller,Battle,Shot,Future) ||
                !ShotCompositionVisible(Controller,Battle,Shot,Future) ||
                CanopyRisk(Controller,Future,Near)>.64 || CanopyRisk(Controller,Future,Far)>.64)
            {bSlide=false;break;}
        }
        FCandidate Option=Shot;
        Option.Pose=View;
        const bool bFlip=bHasShot && CrossesAxis(Battle.View().Units,Current,Option,From);
        if(bFlip)continue;
        const double Score=(bSlide?3.:0.)-Height*2.-Trees*8.-
            Battle.Obscuration(Eye,Far)*4.-AngleDistance(From.Look.Yaw,Look.Yaw)*.008;
        if(Score<=Best)continue;
        Best=Score;
        Shot.Pose=View;
        Shot.ContactTravel=bSlide?Travel:0.;
    }
    return Best>-DBL_MAX;
}

void FBattleDirector::PlanContact(const IDirectorCameraHost& Controller,
    const IDirectorObservation& Battle,double Now,TArray<FCandidate>& Out) const
{
    using EKind=EBattleDirectorShot;
    if(!bHasShot || Battle.View().bFinished)return;
    // Choose a missing relationship before generating camera positions.
    // A long firing lane should not be discarded by the close-up range cap.
    TArray<const FContact*> Options;
    const auto Priority=[&](const FContact& Lane)
    {
        const bool bSame=Lane.Matches(EditorialThreadPrimary,EditorialThreadSecondary);
        const bool bBridge=Viewer.Saw(Lane.Source) || Viewer.Saw(Lane.Target);
        const float Momentum=FMath::Clamp(Lane.Trend,0.f,1.f);
        return Lane.Heat*14.f+Momentum*3.f+Lane.Confidence*7.f+
            (bSame?22.f:bBridge?11.f:0.f)+(Lane.bCounterfire?6.f:0.f)+
            (Lane.bWithdrawal || Lane.bPinned || FMath::Abs(Lane.Closing)>145.f?4.f:0.f);
    };
    for(const auto& Lane:Contacts)
    {
        if(Lane.bCasualty || Lane.Confidence<.30f || Battle.View().Time-Lane.LastRead<8.f)continue;
        const bool bRelated=Lane.Matches(EditorialThreadPrimary,EditorialThreadSecondary) ||
            Viewer.Saw(Lane.Source) || Viewer.Saw(Lane.Target);
        if(!bRelated && Battle.View().Time-Viewer.LastContext<8.f)continue;
        if(bRelated && !Lane.Matches(EditorialThreadPrimary,EditorialThreadSecondary) &&
            Battle.View().Time-Viewer.LastContext<4.f)continue;
        Options.Add(&Lane);
    }
    Options.Sort([&](const FContact& A,const FContact& B){return Priority(A)>Priority(B);});
    for(const auto* Lane:Options)
    {
        const bool bReverse=Viewer.Saw(Lane->Target) && !Viewer.Saw(Lane->Source);
        const auto& A=Battle.View().Units[bReverse?Lane->Target:Lane->Source];
        const auto& B=Battle.View().Units[bReverse?Lane->Source:Lane->Target];
        FCandidate Shot;
        Shot.Kind=EKind::Tactical;
        Shot.Intent=FVector::DistSquared2D(A.Foot,B.Foot)>FMath::Square(7600.)?
            EIntent::Scale:EIntent::Explain;
        Shot.Primary=A.Id;
        Shot.Secondary=B.Id;
        Shot.Focus=Lane->Centre;
        Shot.SecondaryFocus=B.Foot;
        Shot.bFreshAction=Battle.View().Time-Lane->LastEvidence<1.5f;
        Shot.bContactFrame=true;
        Shot.Key=MakeKey(EKind::Tactical,A.Id,B.Id,12);
        Shot.Storey=FMath::Max(Battle.StoreyFor(A.Foot),Battle.StoreyFor(B.Foot));
        Shot.Score=76.f+Priority(*Lane)*.54f;
        if(History.ContainsByPredicate([&](const FHistory& H){return H.Key==Shot.Key && Now-H.At<12.;}))
            continue;
        if(!FrameContact(Controller,Battle,Shot))continue;
        Shot.bShowsPair=true;
        Shot.bNewInformation=true;
        Out.Add(Shot);
        return;
    }
}
