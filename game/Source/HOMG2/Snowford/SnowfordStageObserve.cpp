#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"
#include "Components/SkeletalMeshComponent.h"
#include "CoreGlobals.h"

namespace SnowfordLens
{
void FStageReading::Sample(bool bFrom,bool bTo,bool bPair,bool bLandmark,double Step,bool bNearMark,bool bFarMark)
{
    Step=FMath::Clamp(Step,0.,.0834);
    First=bFrom?First+Step:0.;
    Second=bTo?Second+Step:0.;
    Overlap=bFrom && bTo && bPair?Overlap+Step:0.;
    Common=bLandmark?Common+Step:0.;
    BestOverlap=FMath::Max(BestOverlap,Overlap);
    if(!bLandmark)MarkFrom=MarkTo=0.;
    else if(MarkFrom<.35-1.e-5)MarkFrom=bFrom && bNearMark?MarkFrom+Step:0.;
    else MarkTo=bTo && !bFrom && bFarMark?MarkTo+Step:0.;
    bVia|=MarkTo>=.35-1.e-5;
    LastShared=Overlap>=.20-1.e-5 || MarkTo>=.35-1.e-5?0.:LastShared+Step;
    BestFrom=FMath::Max(BestFrom,First);
    BestTo=FMath::Max(BestTo,Second);
    bFirst|=First>=.20-1.e-5;
    bSecond|=Second>=.30-1.e-5;
    bShared|=Overlap>=.20-1.e-5;
}

void FStudio::StageExit(const TCHAR* Reason)
{
    if(!Stage.OnAir)return;
    if(bTraceEnabled)
        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_exit round=%u shadow=%d t=%.4f seq=%d beat_id=%d question_id=%llu first=%.3f second=%.3f bridge=%d passed=%d exit=%s stop=%s via=%d best_overlap=%.3f"),
            Round,int32(Stage.bShadow),LastTime,Stage.Seq,Stage.Beat,Stage.OnAir,Stage.Read.BestFrom,Stage.Read.BestTo,
            int32(Stage.Read.bShared),int32(Stage.Read.bPassed),Reason,Stop,int32(Stage.Read.bVia),Stage.Read.BestOverlap);
    Stage.OnAir=0;
}

void FStudio::StageBegin(const FFrame& Frame,const FPlan& Plan,bool bCut)
{
    const auto& Issue=Plan.Question;
    auto& Design=Stage.Blocking;
    Design=Plan.Blocking;
    Stage.Cast={};
    if(!bCut && Plan.Choice==EChoice::Hold && Route.Staged() && Route.Moving() &&
        (Issue.Near()==Route.Blocking.From || Issue.Near()==Route.Blocking.To))Design=Route.Blocking;
    if(Design.From<0)
    {
        Design.From=Issue.Near();
        Design.To=Issue.bReceiver?Issue.Primary:Issue.Secondary;
        Design.Order=Issue.Intent.Order;
        Design.bBridge=!!(Plan.Reading.Bits&Relation);
    }
    if(Plan.Path.Moving() && !Plan.Path.Staged())
    {
        Design.Form=Plan.Path.Motion==EMotion::Run?EForm::Follow:
            Plan.Path.Motion==EMotion::Lift?EForm::Height:Plan.Path.Motion==EMotion::Push?EForm::Press:EForm::Slide;
    }
    if(bCut || Plan.Choice==EChoice::Move)
    {
        if(bCut && !Plan.Request.bOpening)
        {
            Stage.Load=FMath::Min(3.,Stage.Load+(Plan.bBridge?.38:1.05)+(Plan.bRecovery?.55:0.));
            Stage.LastShift=Frame.Now;
        }
        Stage.Forms.Add(Design.Form);
        if(Stage.Forms.Num()>3)Stage.Forms.RemoveAt(0,1,EAllowShrinking::No);
        if(bCut)
        {
            if(Design.bDepth)Stage.LastDepth=Frame.Now;
            Stage.Remember(Issue.Id);
            Stage.LastAngle=Issue.Intent.Group;
            Stage.LastIssue=Issue.Intent.Change;
            Stage.AngleAt=Frame.Now;
        }
    }
    if(!Issue.bRest && Issue.Intent.Level>=2)Stage.LastEvent=Frame.Time;
    if(bCut && !Plan.bBridge)++Stage.Episode;
    Stage.Read={};
    Stage.Started=Frame.Time;
    Stage.OnAir=Issue.Id;
    Stage.Seq=Frame.Cine.TraceShotIndex;
    Stage.Place=CurrentSlot;
    const auto* Map=Frame.Battle.SpectatorRoutes();
    Stage.bReference=Map && Map->Cover.IsValidIndex(CurrentSlot) && (Plan.Reading.Bits&Landmark);
    if(Stage.bReference)Stage.Reference=Map->Cover[CurrentSlot].Foot+FVector(0,0,78.);
    if(Issue.Intent.bSite)
    {
        Stage.Reference=Issue.Intent.Site;
        Stage.bReference=bool(Plan.Reading.Bits&Landmark);
        if(Issue.Intent.Change==EChange::Exposure)Stage.Place=INDEX_NONE;
    }
    ++Stage.Beat;
    if(Frame.bTrace)
        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_commit round=%u shadow=%d t=%.4f now=%.4f seq=%d plan_id=%d thread=%d beat_id=%d episode=%llu question_id=%llu proof=%llu level=%d kind=%s order=%s form=%s first=%d second=%d group=%u slot=%d echo=%d cost=%.2f cut=%d bridge=%d choice=%s still=%.3f merit=%.3f natural=%d fallback=%d others=%llu pos_at=%.3f gaze_at=%.3f pos_s=%.3f gaze_s=%.3f bend=%.3f risk=%u known=%d reserve_id=%llu reveal=%d reveal_at=%.3f inplace=%d anchored=%d depth=%d field=%.2f"),
            Round,int32(Frame.bShadow),Frame.Time,Frame.Now,Stage.Seq,PlanId,Frame.Cine.EditorialThread,
            Stage.Beat,Stage.Episode,Issue.Id,Issue.ProofId,Issue.bRest?0:Issue.Intent.Level,
            Changes[int32(Issue.Intent.Change)].Key,Orders[int32(Design.Order)].Key,Forms[int32(Design.Form)].Key,
            Design.From,Design.To,Issue.Intent.Group,Stage.Place,int32(Issue.Intent.bEcho),Plan.Request.Cost(),
            int32(bCut),int32(Plan.bBridge),ChoiceName(Plan.Choice),Design.Still,Design.Merit,int32(Design.bNatural),
            int32(Design.bFallback),Stage.RunnerUp,Route.BodyStart,Route.GazeStart,Route.BodyDuration,Route.GazeDuration,
            Route.ArcRadians,Issue.Intent.Risk,int32(Issue.Intent.bKnown),Stage.Reservation.Id,
            int32(Design.bReveal),Design.RevealAt,int32(Issue.Intent.bInPlace),int32(Issue.Intent.bSite),
            int32(Design.bDepth),Plan.Pose.FOV);
}

void FStudio::StageOffer(const FFrame& Frame,const FPlan& Plan) const
{
    const auto& Issue=Plan.Question;
    const auto& Story=Issue.Intent;
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_offer t=%.4f shadow=%d decision_id=%d question_id=%llu proof=%llu level=%d kind=%s order=%s choice=%s form=%s first=%d second=%d known=%d viewers=%u risk=%u reserve=%llu receiver=%d until=%.3f due=%.3f worst=%d merit=%.3f reject=%s"),
        Frame.Time,int32(Frame.bShadow),Decision,Issue.Id,Issue.ProofId,Story.Level,Changes[int32(Story.Change)].Key,
        Orders[int32(Plan.Blocking.From>=0?Plan.Blocking.Order:Story.Order)].Key,ChoiceName(Plan.Choice),
        Forms[int32(Plan.Blocking.Form)].Key,Issue.Near(),Issue.Secondary,int32(Story.bKnown),Stage.Readable,Story.Risk,
        Stage.Reservation.Id,Stage.Reservation.Receiver,Stage.Reservation.Until,Issue.Due,
        int32(Plan.Blocking.bFallback || (!Plan.Path.Moving() && Plan.bValid)),Plan.Blocking.Merit,
        Plan.Reject?Plan.Reject:TEXT("none"));
}

void FStudio::StageSample(const FFrame& Frame) const
{
    const auto& Proof=Stage.Read;
    const auto& Topic=Live.Question;
    const auto& Design=Stage.Blocking;
    const auto Origin=Eye(Applied);
    for(const auto& Unit:Frame.Battle.Units)
    {
        const auto& Track=Tracks[Unit.Id];
        const FVector Delta=Origin-Unit.Foot;
        if(!Unit.Active() || Delta.Z<0. || Delta.Z>225. || Delta.SizeSquared2D()>FMath::Square(bAppliedCut?650.:110.))continue;
        const auto Next=Unit.HasRoute()?Unit.Path[Unit.Step]-Unit.Foot:FVector::ZeroVector;
        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_near t=%.4f engineframe=%llu shadow=%d seq=%d beat_id=%d cut=%d unit=%d gap=%.1f offset=(%.1f,%.1f,%.1f) speed=(%.1f,%.1f) raw=(%.1f,%.1f) next=(%.1f,%.1f) fast=%.2f leaving=%d reverse=%.2f predicted=%d"),
            Frame.Time,static_cast<unsigned long long>(GFrameCounter),int32(Frame.bShadow),Stage.Seq,Stage.Beat,
            int32(bAppliedCut),Unit.Id,Delta.Size2D(),Delta.X,Delta.Y,Delta.Z,Track.Speed.X,Track.Speed.Y,
            Unit.Move.X,Unit.Move.Y,Next.X,Next.Y,Track.Fast,int32(Track.bLeaving),Track.Reverse,int32(Track.RunsInto(Unit,Origin)));
    }
    const auto ProjectId=[&](int32 Id)
    {
        return Frame.Battle.Units.IsValidIndex(Id)?Project(Applied,Origin,Tracks[Id].Marks[1],Frame.Aspect):FProjection();
    };
    const auto Light=[&](int32 Id)
    {
        return Frame.Battle.Units.IsValidIndex(Id)?BlastLight(Frame,Origin,Tracks[Id].Marks[1]):-1.;
    };
    const auto First=ProjectId(Design.From),Second=ProjectId(Design.To);
    const auto* Story=Chain(Topic.Id);
    const bool bInWake=Stage.Mode.bMotion && TrailBlocks(Frame.Battle.RocketWake,Frame.Battle.Wind,
        Origin,Origin,Frame.Battle.EffectsTime());
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_sample t=%.4f now=%.5f engineframe=%llu shadow=%d seq=%d beat_id=%d plan_id=%d body=%.5f gaze=%.5f form=%s level=%d visible=%u actors=%u first=%d second=%d from_uv=(%.4f,%.4f) to_uv=(%.4f,%.4f) from_s=%.3f to_s=%.3f overlap=%.3f shared=%d passed=%d eye=(%.2f,%.2f,%.2f) yaw=%.4f pitch=%.4f fov=%.2f speed=%.4f turn=%.4f accel=%.4f jerk=%.4f flow=%.4f braking=%d stop=%s care=%.3f risk=%u reserve_id=%llu via=%d place_s=%.3f load=%.3f strand=%u reveal=%d light_from=%.3f light_to=%.3f plumes=%d result_figures=%u wake_lens=%d"),
        Frame.Time,Frame.Now,static_cast<unsigned long long>(GFrameCounter),int32(Frame.bShadow),Stage.Seq,
        Stage.Beat,PlanId,Route.Fraction(Route.Elapsed),Route.Gaze(Route.Elapsed),
        Forms[int32(Route.Staged()?Route.Blocking.Form:Design.Form)].Key,Topic.bRest?0:Topic.Intent.Level,
        Stage.Visible,Stage.Readable,Design.From,Design.To,First.Horizontal,First.Vertical,Second.Horizontal,Second.Vertical,
        Proof.First,Proof.Second,Proof.Overlap,int32(Proof.bShared),int32(Proof.bPassed),Origin.X,Origin.Y,Origin.Z,
        Applied.Look.Yaw,Applied.Look.Pitch,Applied.FOV,LastSpeed,LastAngular,LastAcceleration,LastJerk,LastFlow,
        int32(Route.bBraking),Stop,Story?Story->Explained:-1.,Topic.Intent.Risk,Stage.Reservation.Id,int32(Proof.bVia),
        Proof.Common,Stage.Load,Stage.Thread.Cast,int32(Design.bReveal),Light(Design.From),Light(Design.To),Frame.Plumes.Num(),
        Frame.ResultFigures,int32(bInWake));
}

void FStudio::StageObserve(const FFrame& Frame,double Step)
{
    const auto& Units=Frame.Battle.Units;
    const auto& Topic=Live.Question;
    const auto& Cue=Stage.Blocking;
    auto& Proof=Stage.Read;
    const bool bFrom=bool(Stage.Visible&FCombatWitness::Bit(Cue.From));
    const bool bTo=bool(Stage.Visible&FCombatWitness::Bit(Cue.To));
    const FVector Position=Eye(Applied);
    const auto Spot=[&](int32 Id)
    {
        return Units.IsValidIndex(Id)?Project(Applied,Position,Tracks[Id].Marks[1],Frame.Aspect):FProjection();
    };
    const auto First=Spot(Cue.From),Second=Spot(Cue.To);
    if(bFrom && Proof.InitialFrom>2.)Proof.InitialFrom=First.Horizontal;
    if(bTo && Proof.InitialTo>2.)Proof.InitialTo=Second.Horizontal;
    const bool bMark=Stage.bReference && Project(Applied,Position,Stage.Reference,Frame.Aspect).Inside() &&
        Clear(Frame,Applied,Stage.Reference) && FDirector::CanopyRisk(Frame.Controller,Applied,Stage.Reference)<.65;
    const auto AtMark=[&](int32 Id,const FProjection& Point)
    {
        return bMark && Units.IsValidIndex(Id) && FVector::Dist2D(Units[Id].Foot,Stage.Reference)<=340. &&
            FMath::Abs(Units[Id].Foot.Z-Stage.Reference.Z)<195. &&
            Point.Distance(Project(Applied,Position,Stage.Reference,Frame.Aspect),Frame.Aspect)<.27;
    };
    Proof.Sample(bFrom,bTo,FMath::Abs(First.Horizontal-Second.Horizontal)>.085,bMark,Step,
        AtMark(Cue.From,First),AtMark(Cue.To,Second));
    if(!Proof.bPassed && Proof.bFirst && Proof.Bridge() && Proof.LastShared<=1.2 &&
        Stage.Transferred!=Topic.Id && Proof.Second>=.30-1.e-5 && bTo &&
        Cue.bBridge && !Topic.bPayload && !Topic.bRescue && !Topic.Outcome() && !Topic.bContext &&
        Frame.Time-Stage.Started>.52 && Units[Cue.To].Active())
    {
        const bool bShift=FMath::Abs(Proof.InitialTo-.5)-FMath::Abs(Second.Horizontal-.5)>.052;
        const bool bLeaving=!bFrom || FMath::Abs(First.Horizontal-.5)-FMath::Abs(Proof.InitialFrom-.5)>.08;
        const auto& Next=Units[Cue.To];
        const bool bActs=Next.LastShot>Stage.Started && Frame.Time-Next.LastShot<.35 &&
            Tracks[Cue.To].Shot.VisualFire() && (Tracks[Cue.To].Shot.Target==Cue.From || Topic.Intent.bTableau);
        const bool bReceived=bActs || Next.Throwing() || Next.Action==ECombatAction::Reload ||
            (Tracks[Cue.To].bLeaving && Next.Moving()) || (bShift && Cue.Order!=EOrder::Stay);
        if(bReceived && (bShift || bLeaving || bActs))
        {
            Proof.bPassed=true;
            Stage.PassedAt=LastAdvance=Frame.Time;
            bChanged=true;
        }
    }
    if(Stage.Mode.bEcho && !Topic.bRest && !Topic.bContext && Proof.bFirst &&
        (Proof.Common>=.35 || Proof.bShared || (Screen.Bits&Result)))
    {
        const uint32 People=Stage.Readable&(Topic.Intent.Group|FCombatWitness::Bit(Topic.Near()));
        const int32 ActorId=Topic.Near();
        if((People&FCombatWitness::Bit(ActorId)) && Units.IsValidIndex(ActorId))
        {
            const bool bLocation=Proof.Common>=.35 && Stage.Place>=0 && AtMark(ActorId,Spot(ActorId)) &&
                Units[ActorId].Position.Slot==Stage.Place;
            auto* Prior=Stage.Echoes.FindByPredicate([&](const FViewerMark& Item){return Item.Subject==Topic.Id;});
            if(!Prior)
            {
                if(Stage.Echoes.Num()>=2)Stage.Echoes.RemoveAt(0,1,EAllowShrinking::No);
                Prior=&Stage.Echoes.AddDefaulted_GetRef();
            }
            if(!Prior->Subject || (bLocation && Prior->Slot<0))
                *Prior={Topic.Id,People,bLocation?Stage.Place:INDEX_NONE,ActorId,Units[ActorId].Foot,
                    Topic.Intent.Change,Frame.Time};
        }
    }
    if(!Stage.Mode.bStories)return;
    for(auto& Story:Chains)
    {
        const auto& Fact=Story.Fact;
        if(!Story.bRescue)
        {
            if(!Stage.Mode.bRisk || Story.bReported || Story.Id==Topic.Id)continue;
            if(Story.Active() && Units.IsValidIndex(Fact.Source))
            {
                FQuestion Background;
                Background.Id=Story.Id;
                Background.Stage=Fact.Kind;
                Background.Event=Story.Flying()?EEvent::Released:Story.bRocket?EEvent::RpgReady:EEvent::FragReady;
                Background.Primary=Fact.Source;
                Background.Secondary=Fact.Target;
                Background.bPayload=true;
                Background.Origin=Fact.From;
                Background.Destination=Story.End;
                Background.Wanted=Story.Flying()?uint32(Direction):uint32(Actor|Action|Direction);
                const bool bInFrame=bool(Stage.Visible&FCombatWitness::Bit(Fact.Source));
                const auto View=bInFrame || Story.Flying()?Read(Frame,Background,Applied,false):FReading();
                if(Story.Preparing())
                {
                    Story.ReadGesture=View.bValid?Story.ReadGesture+Step:0.;
                    Story.bReadLaunch|=Story.ReadGesture>=.28-1.e-5;
                }
                else
                {
                    if(!Story.bReleaseChecked)
                    {
                        Story.bReleaseChecked=true;
                        const auto Launch=Project(Applied,Position,Fact.From,Frame.Aspect);
                        Story.bSawRelease=Story.ReadGesture>=.28-1.e-5 && Frame.Time-Fact.Release<=.12 &&
                            Launch.Inside(.04,.05,.96,.93) && Clear(Frame,Applied,Fact.From) && (View.Bits&Direction);
                        if(Frame.bTrace && Story.bSawRelease)
                            UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_background t=%.4f shadow=%d uid=%llu source=%d gesture=%.3f seq=%d"),
                                Frame.Time,int32(Frame.bShadow),Story.Id,Fact.Source,Story.ReadGesture,Stage.Seq);
                    }
                    Story.ReadBall=View.bRelease?Story.ReadBall+Step:0.;
                    Story.bBallReadable|=Story.ReadBall>=.16-1.e-5;
                }
                continue;
            }
            if(!Story.Impact() || !Fact.Affected)continue;
            uint32 Visible=0;
            const uint32 Eligible=CurrentVictims(Fact.Serial,Fact.Affected)&Frame.ResultFigures;
            for(const auto& Unit:Units)
            {
                const uint32 Bit=FCombatWitness::Bit(Unit.Id);
                if((Eligible&Bit) && Unit.LastHelped<=Fact.At)
                    Visible|=Bit;
            }
            Story.ReadVictims(Visible,Step,bAppliedCut);
            continue;
        }
        if(!Stage.Mode.bAid || Story.Explained>=0. || !Units.IsValidIndex(Fact.Source) || !Units.IsValidIndex(Fact.Target))
            continue;
        if(Fact.Kind!=EFact::Drag && Fact.Kind!=EFact::Aid)
        {
            Story.bAidSample=false;
            Story.Together=Story.Helping=0.;
            continue;
        }
        const auto& Medic=Units[Fact.Source];
        const auto& Patient=Units[Fact.Target];
        const uint32 Pair=FCombatWitness::Bit(Medic.Id)|FCombatWitness::Bit(Patient.Id);
        const bool bTogether=(Stage.Visible&Pair)==Pair && Tracks[Medic.Id].bSampled && Tracks[Patient.Id].bSampled &&
            Person(Frame,Applied,Medic.Id,false,false).Size>=.12 && Person(Frame,Applied,Patient.Id,false,false).Size>=.07;
        bool bHelping=false;
        if(bTogether && Medic.Action==ECombatAction::Drag && Patient.Action==ECombatAction::Dragged)
        {
            const auto Nurse=Medic.Foot-Story.Helper;
            const auto Hurt=Patient.Foot-Story.Patient;
            bHelping=Story.bAidSample && FVector::DotProduct(Nurse.GetSafeNormal2D(),Hurt.GetSafeNormal2D())>.3 &&
                FVector::Dist2D(Medic.Foot,Patient.Foot)<230.;
            if(bHelping)Story.LastDrag=Frame.Time;
            else if(Story.bAidSample && Nurse.IsNearlyZero() && Hurt.IsNearlyZero())
                bHelping=Story.Helping>0. && Frame.Time-Story.LastDrag<.085;
            if(!Nurse.IsNearlyZero() || !Hurt.IsNearlyZero() || !Story.bAidSample)
            {
                Story.Helper=Medic.Foot;
                Story.Patient=Patient.Foot;
            }
            Story.bAidSample=true;
        }
        else if(bTogether && Medic.Action==ECombatAction::Aid && Frame.Battle.Figures.IsValidIndex(Medic.Id))
        {
            const auto* Actor=Frame.Battle.Figures[Medic.Id].Get();
            if(Actor && Actor->Body)
            {
                const auto Hand=Actor->Body->GetSocketLocation(TEXT("hand_r"));
                bHelping=FVector::Dist(Hand,Tracks[Patient.Id].Marks[1])<140. &&
                    Project(Applied,Position,Hand,Frame.Aspect).Inside() && Clear(Frame,Applied,Hand);
            }
        }
        else Story.bAidSample=false;
        Story.ObserveHelp(bTogether,bHelping,Frame.Time,Step);
        if(Story.Explained>=0.)
        {
            Stage.LastAid=Frame.Time;
            if(Story.Id==Topic.Id)HoldUntil=Frame.Now;
            bChanged=true;
            if(Frame.bTrace)UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_aid t=%.4f shadow=%d uid=%llu source=%d patient=%d pair=%.3f action=%.3f"),
                Frame.Time,int32(Frame.bShadow),Story.Id,Medic.Id,Patient.Id,Story.Together,Story.Helping);
        }
    }
}

void FStudio::StageCoverage(const FFrame& Frame,double Step)
{
    const auto& Topic=Live.Question;
    const auto& Units=Frame.Battle.Units;
    Stage.Load=FMath::Clamp(Stage.Load+Step*(.026*FMath::Max(0.,LastAngular)+
        .09*FMath::Max(0.,LastSpeed)+(MainLost>0.?.68:0.)-.45),0.,3.);
    if(!Topic.bContext && !Topic.bPayload && !Topic.bRest && Units.IsValidIndex(Topic.Secondary) &&
        Units.IsValidIndex(Topic.Primary) && Units[Topic.Primary].Team!=Units[Topic.Secondary].Team &&
        Stage.Read.bShared && Screen.Near.bPresent && Screen.Far.bPresent)
    {
        const auto& First=Tracks[Topic.Primary].Shot;
        const auto& Second=Tracks[Topic.Secondary].Shot;
        const bool bTrade=First.VisualFire() && Second.VisualFire() && First.Target==Topic.Secondary &&
            Second.Target==Topic.Primary && Frame.Time-FMath::Min(First.At,Second.At)<2.8;
        if(bTrade || Topic.Intent.Change==EChange::Pause)
            Stage.Thread.Observe(FCombatWitness::Bit(Topic.Primary)|FCombatWitness::Bit(Topic.Secondary),Frame.Time,Step);
    }
    for(int32 Index=Facts.Num()-1;Index>=0;--Index)
    {
        const auto& Fact=Facts[Index];
        if(Frame.Time-Fact.At>3.2)break;
        if(Fact.Kind!=EFact::Shot || !Fact.Affected || !Units.IsValidIndex(Fact.Target) ||
            Frame.Time-Fact.At>=(Fact.Fallen?3.2:2.2) || Units[Fact.Target].LastHelped>Fact.At)continue;
        const uint64 HitId=Fact.Serial|(uint64(1)<<61);
        if(HitId==Topic.Id || !CurrentVictims(Fact.Serial,Fact.Affected))continue;
        FSeen* Record=Seen.FindByPredicate([&](const FSeen& Item){return Item.ActionId==HitId;});
        if(Record && (Record->Learned&Result))continue;
        const uint32 Subject=FCombatWitness::Bit(Fact.Target);
        const bool bWatch=bool(Stage.Visible&Subject) && (Fact.Fallen ||
            (Topic.Includes(Fact.Target) && (Record || Frame.Time-Fact.At<=.20)));
        if(!bWatch || !(Frame.ResultFigures&Subject))
        {
            if(Record)Record->Seconds[4]=0.;
            continue;
        }
        if(!Record)Record=&Seen.AddDefaulted_GetRef();
        FQuestion Reading;
        Reading.Id=HitId;
        Reading.ProofId=Fact.Serial;
        Reading.Primary=Fact.Target;
        Reading.Secondary=Fact.Source;
        Reading.Event=Fact.Fallen?EEvent::Down:EEvent::Wound;
        Record->Observe(Reading,Result,Frame.Time,Step,bAppliedCut || Frame.Time-Record->Last>.15);
        if(Frame.bTrace && (Record->Learned&Result))
            UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_hit t=%.4f shadow=%d serial=%llu victim=%d seen=%.3f seq=%d"),
                Frame.Time,int32(Frame.bShadow),Fact.Serial,Fact.Target,Record->Seconds[4],Stage.Seq);
    }
}
}
