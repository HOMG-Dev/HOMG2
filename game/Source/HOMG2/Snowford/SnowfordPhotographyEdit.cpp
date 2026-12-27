#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"
#include "Snowford/SnowfordMode.h"

namespace SnowfordLens
{
void FStudio::Score(const FFrame& Frame,FPlan& Plan) const
{
    const auto& Question=Plan.Question;
    const auto* SeenBefore=Memory(Question.Id);
    const bool bSame=Live.bValid && Live.Question.Id==Question.Id;
    const bool bKnown=SeenBefore && SeenBefore->Subject==Question.Near() &&
        SeenBefore->Partner==(Question.bReceiver?Question.Primary:Question.Secondary) && Frame.Time-SeenBefore->Last<=8. &&
        Question.Event==SeenBefore->Event && (!Question.Outcome() || Question.ProofId==SeenBefore->ProofId);
    uint32 Known=bKnown?SeenBefore->Learned:0;
    if(FCombatWitness::Bit(Question.Near()) && Frame.Time-Tracks[Question.Near()].LastSeen<8.)Known|=Actor;
    Plan.Gain=Plan.Reading.Bits&Question.Relevant()&~Known;
    const double Lead=Question.Preparation()?(Plan.Choice==EChoice::Cut?.35:.28):0.;
    if(Question.Victims && Plan.Choice!=EChoice::Hold)
    {
        const double TTL=Question.Lifetime(Stage.Mode.bStories);
        const double Until=FMath::Min(Question.Due,Question.At+TTL);
        if(Until-Frame.Time-Plan.ReadAt<.40-1.e-5){Plan.bValid=false;Plan.Reject=TEXT("late_result");return;}
    }
    const bool bDeadline=Question.Due<1000000. && !(Question.Flight() && Plan.Choice==EChoice::Hold);
    Plan.Remaining=bDeadline?Question.Due-Frame.Time-Lead-Plan.ReadAt:1000000.;
    if(Plan.Remaining<0. && bSame && Plan.Choice==EChoice::Hold)Plan.Remaining=0.;
    if(Plan.Remaining<0.){Plan.bValid=false;Plan.Reject=TEXT("late");return;}
    const bool bRelevant=Question.Outcome() || Question.Preparation() || Question.Flight() || Question.bRescue;
    const bool bUnresolved=bRelevant && (Question.Preparation() || Question.Flight() || Question.bRescue ||
        !(Known&Result));
    const bool bLink=bSame || (SameLine(Question) && (Plan.bBridge || Plan.Choice!=EChoice::Cut));
    const bool bDebt=Question.Debt && (Plan.Reading.Bits&Front) && Debts.ContainsByPredicate([&](const FDebt& Gap)
        {return Gap.Id==Question.Debt;});
    Plan.Rank=FRank::Score(Question.Event,Frame.Time-Question.At,Plan.Remaining,Plan.Gain,
        bLink,bDebt,bKnown && Plan.Gain==0 && !bUnresolved,Question.Lifetime(Stage.Mode.bStories));
    if(Plan.Rank.Base<=0.){Plan.bValid=false;Plan.Reject=TEXT("stale_target");return;}
    if(Stage.Mode.bStories)
    {
        const auto& Intent=Question.Intent;
        if(Question.bPayload && Stage.Mode.bRisk && !Question.Impact())
        {
            if(Intent.Level<=2)Plan.Rank.Urgency=0.;
            if(Intent.Level==2 && !bLink)Plan.Rank.Base*=.78;
        }
        if(Intent.bEcho)Plan.Rank.Link+=.75;
        if(Plan.Blocking.bDepth && (Plan.Reading.Bits&Relation))
        {
            const double Gap=FMath::Clamp((Frame.Now-Stage.LastDepth-5.)/12.,0.,1.);
            Plan.Rank.Link+=Gap*(Question.bReply?2.:1.15);
            Plan.Rank.Context+=Gap*1.72;
        }
        if(Plan.bBridge && Plan.Choice==EChoice::Cut && (Stage.Readable&Intent.Group) &&
            (Plan.Reading.Bits&Relation) && !Question.bContext)Plan.Rank.Link+=.65;
        if(Plan.Choice==EChoice::Cut && !Plan.bBridge && Intent.Level==2 && !bLink &&
            Stage.Readable && Frame.Now-Stage.LastShift<Tempo.Times().Review)
            Plan.Rank.Repeat+=.45;
        if(Stage.Thread.Watches(Intent.Group,Frame.Time) && bLink && Stage.Thread.Work>=.2)
            Plan.Rank.Link+=1.4;
        if(Plan.Choice==EChoice::Cut && !Plan.bBridge && !Question.Fallen && !Question.bContext)
            Plan.Rank.Repeat+=Stage.Load*.65;
        if(Intent.Level<=1)Plan.Rank.Base=0.;
        else if(Intent.Level==4)Plan.Rank.Base+=32.;
        else if(Intent.Level==3)Plan.Rank.Base+=9.;
        if(Intent.bTableau && (Plan.Reading.Bits&Relation))
        {
            Plan.Rank.Link+=.6;
            if((Stage.Readable&Intent.Group) && bLink)Plan.Rank.Link+=.55;
        }
        if(bLink && Question.Fallen && !Intent.bKnown)Plan.Rank.Link+=1.;
        if(Question.Intent.bTableau && bSame && (Stage.Read.bPassed ||
            Frame.Time-LastAdvance>Tempo.Times().Passive))Plan.Rank.Repeat+=1.5;
        if(Plan.Choice==EChoice::Cut && !Plan.bBridge && !Question.Victims && !Question.bContext &&
            (Edit.Count(Frame.Now)>=2 || Frame.Now-LastSafety<3.2))Plan.Rank.Repeat+=.75;
        if(Plan.Choice==EChoice::Hold && Intent.Pair() && !(Plan.Reading.Bits&Relation) &&
           !bSame){Plan.bValid=false;Plan.Reject=TEXT("pair_hidden");return;}
    }
    if(Plan.Rank.Value()<=0.){Plan.bValid=false;Plan.Reject=TEXT("stale_target");}
}

bool FStudio::Prefer(const FPlan& Proposed,const FPlan& Existing,bool bSameQuestion)
{
    if(!Proposed.bValid)return false;
    if(!Existing.bValid)return true;
    if(bSameQuestion)
    {
        if(Proposed.Choice==EChoice::Cut && Existing.Choice==EChoice::Cut &&
            Proposed.bExitAnchor!=Existing.bExitAnchor)return Proposed.bExitAnchor;
        if(Proposed.Choice==EChoice::Cut && Existing.Choice==EChoice::Cut &&
            Proposed.Blocking.bDepth!=Existing.Blocking.bDepth && !Proposed.Question.Outcome() &&
            (!(Proposed.Reading.Bits&Relation) || !(Existing.Reading.Bits&Relation) ||
             FMath::Min(Proposed.Reading.Far.Size,Existing.Reading.Far.Size)<.055))
            return Proposed.Blocking.bDepth;
        if(Proposed.Question.Intent.Change==EChange::Consequence && Proposed.Question.Fallen)
        {
            const int32 More=FMath::CountBits(Proposed.Reading.Victims&Proposed.Question.Fallen)-
                FMath::CountBits(Existing.Reading.Victims&Existing.Question.Fallen);
            if(More)return More>0;
            if(Proposed.Question.Impact() && Proposed.Choice==EChoice::Cut && Existing.Choice==EChoice::Cut &&
                Proposed.Blocking.bReveal!=Existing.Blocking.bReveal)
                return Proposed.Blocking.bReveal;
            const auto Secure=[](const FPlan& Plan)
            {
                return Plan.Reading.Near.bOutcome && Plan.Reading.Near.Size>=.165 && Plan.Reading.Near.Margin>=.20;
            };
            if(Secure(Proposed)!=Secure(Existing))return Secure(Proposed);
        }
        if(Proposed.Question.Event==EEvent::RpgReady && Proposed.Reading.bClearLaunch!=Existing.Reading.bClearLaunch &&
            Proposed.Reading.bLanding==Existing.Reading.bLanding)return Proposed.Reading.bClearLaunch;
        if(Proposed.Question.Preparation() && Proposed.Choice==EChoice::Cut && Existing.Choice==EChoice::Cut &&
            Proposed.bClearFlight!=Existing.bClearFlight)return Proposed.bClearFlight;
        if(Proposed.Question.Flight() && Proposed.Reading.bLanding!=Existing.Reading.bLanding)
            return Proposed.Reading.bLanding;
        const int32 Difference=FRank::Information(Proposed.Gain)-FRank::Information(Existing.Gain);
        if(Difference)return Difference>0;
        if(Proposed.Question.Preparation() && Proposed.Reading.bLanding!=Existing.Reading.bLanding)
            return Proposed.Reading.bLanding;
        if(Proposed.Choice!=Existing.Choice)
        {
            if(FMath::Abs(Proposed.ReadAt-Existing.ReadAt)>.15)return Proposed.ReadAt<Existing.ReadAt;
            if(FMath::Abs(Proposed.Blocking.Merit-Existing.Blocking.Merit)>.35)
                return Proposed.Blocking.Merit>Existing.Blocking.Merit;
            return Proposed.Choice<Existing.Choice;
        }
        if(FMath::Abs(Proposed.Quality-Existing.Quality)>.0001)return Proposed.Quality>Existing.Quality;
    }
    else
    {
        if(Proposed.Question.Intent.Level!=Existing.Question.Intent.Level)
            return Proposed.Question.Intent.Level>Existing.Question.Intent.Level;
        const double Difference=Proposed.Rank.Value()-Existing.Rank.Value();
        if(FMath::Abs(Difference)>.5)return Difference>0.;
        if((Proposed.Choice==EChoice::Hold)!=(Existing.Choice==EChoice::Hold))return Proposed.Choice==EChoice::Hold;
        if(Proposed.Remaining!=Existing.Remaining)return Proposed.Remaining<Existing.Remaining;
        if(Proposed.Question.Id!=Existing.Question.Id)return Proposed.Question.Id<Existing.Question.Id;
    }
    return Proposed.Card<Existing.Card;
}

bool FStudio::Licensed(const FFrame& Frame,FPlan& Plan,bool bRecovery) const
{
    if(!Plan.bValid)return false;
    const auto& Question=Plan.Question;
    const bool bSame=Live.bValid && Question.Id==Live.Question.Id;
    const bool bRelated=SameLine(Question);
    const auto& Intent=Question.Intent;
    const bool bRisk=Stage.Mode.bStories && Stage.Mode.bRisk;
    const bool bDeadline=(Plan.Remaining<=.45 && (((Question.Preparation() || Question.Flight()) &&
        (!bRisk || (Question.Preparation()?ReserveFor(Question):Intent.Level>=3))) ||
        Question.Event==EEvent::Turn || (Question.Event==EEvent::AidResult && Intent.Level>=2))) ||
        (Stage.Mode.bStories && Intent.bHot && Question.Fallen && !Intent.bKnown);
    auto& Request=Plan.Request;
    Request.Choice=Plan.Choice;
    Request.bOpening=!Live.bValid;
    Request.bResult=Question.Outcome() && (Plan.Reading.Bits&Result);
    Request.bDue=bDeadline;
    Request.bFlight=Question.Flight() && Plan.Choice==EChoice::Cut && bSame && (!bRisk || Intent.Level>=3);
    Request.bOverride=Question.Finishing() || bRecovery;
    Request.bReset=Plan.Choice==EChoice::Cut && !Plan.bBridge && !Request.bOpening && !bSame;
    const bool bAfterAction=Question.bReply || Request.bResult || Question.Event==EEvent::Break;
    const bool bRelation=(Screen.Bits&Relation) || (Plan.Reading.Bits&Relation);
    Request.bBurst=Plan.Choice==EChoice::Cut && !Question.bPayload && !Live.Question.bPayload &&
        bRelated && !bSame && bAfterAction && Plan.bBridge && bRelation &&
        (Edit.BurstCuts || (Tempo.Phase==EPhase::Crest && Frame.Now>=Edit.NextBurst &&
         Edit.Credit>=2. && Edit.Count(Frame.Now)==0 && Edit.Read>=1.35));
    const auto Block=[&](const TCHAR* Code){Plan.Reject=Code;return false;};
    if(Stage.Mode.bStories && !Question.Finishing())
    {
        if(Intent.Level<2 && (!bSame || Plan.Choice!=EChoice::Hold))return Block(TEXT("incidental"));
        if(!bSame && Live.bValid && Screen.bValid && !bRecovery && !Live.Question.bRest &&
            !Question.Fallen && !Question.bLastMan && !Request.bDue)
        {
            if(Plan.Choice==EChoice::Hold && Frame.Time-Stage.Started<.48 && !Question.bPayload)
                return Block(TEXT("read_beat"));
            if(Stage.Thread.Work>=.2 && Stage.Thread.Watches(Live.Question.Intent.Group,Frame.Time) &&
                !(Stage.Thread.Cast&Intent.Group) && Intent.Level<=2 && !Question.bReply &&
                (Screen.Bits&Relation))return Block(TEXT("wait_exchange"));
            if(Plan.Choice==EChoice::Cut && !Plan.bBridge && !bRelated && Intent.Level<=2 &&
                (Stage.Load>1.7 || (Tempo.Forecast>=.40 && Edit.Credit-Request.Cost()<2.2)) &&
                Edit.Read<Tempo.Times().Review)return Block(TEXT("viewer_load"));
        }
        if(Intent.Level==2 && Intent.bCutUsed && Plan.Choice==EChoice::Cut && !bRecovery)
            return Block(TEXT("one_beat"));
        if(Plan.Choice==EChoice::Cut && !bRecovery && !Request.bDue && !Question.Outcome() && !Question.bReply &&
            Intent.Change==EChange::Exchange && Stage.LastIssue==Intent.Change && Stage.LastAngle==Intent.Group &&
            Frame.Now-Stage.AngleAt<4.8 && (Stage.Readable&Intent.Group) &&
            !(Plan.Gain&~Screen.Bits&(Relation|Front)))return Block(TEXT("same_exchange"));
        if(Plan.Choice==EChoice::Cut && !bRecovery && !Request.bDue && !Question.Outcome() &&
            Intent.Change==EChange::Exchange && Stage.LastAngle==Intent.Group &&
            (Stage.Readable&Intent.Group)==Intent.Group && Stage.Read.bShared &&
            (Screen.Bits&Relation) && (Intent.Group&FCombatWitness::Bit(Live.Question.Near())) &&
            (Frame.Now-Stage.AngleAt<2.8 || (Stage.Thread.Watches(Intent.Group,Frame.Time) &&
                Edit.Count(Frame.Now)>0 && Edit.Credit-Request.Cost()<1.6)))
            return Block(TEXT("wait_response"));
        if(bRisk && Plan.Choice==EChoice::Cut && !bRecovery && !Question.Fallen && !Question.bLastMan &&
            !Request.bOpening && !Request.bDue && !Request.bBurst && Intent.Level<=3 &&
            !Question.bPayload && WaitingForDust(Frame))return Block(TEXT("wait_dust"));
        if(Plan.Choice==EChoice::Cut && !bRecovery && !Question.Fallen && Intent.Level<=2 &&
            !Request.bOpening && Screen.bPeople && Edit.Count(Frame.Now)>0 &&
            Facts.ContainsByPredicate([&](const FCombatWitness& Fact)
            {
                if(!Fact.Fallen || Frame.Time-Fact.At>(Fact.Kind==EFact::Impact?1.10:.85) ||
                    !CurrentVictims(Fact.Serial,Fact.Fallen))return false;
                if(Fact.Kind==EFact::Shot)
                {
                    const auto* SeenHit=Memory(Fact.Serial|(uint64(1)<<61));
                    return !SeenHit || !(SeenHit->Learned&Result);
                }
                const auto* Hit=Chains.FindByPredicate([&](const FChain& Story){return Story.Fact.Serial==Fact.Serial;});
                return Hit && bool(Fact.Fallen&~Hit->Observed);
            }))return Block(TEXT("seek_result"));
        const auto* PreparingStory=Question.Preparation()?Chain(Question.Id):nullptr;
        if(!bSame && bRisk && PreparingStory && Intent.Level==2 &&
            Plan.Choice==EChoice::Cut && !bRelated && !PreparingStory->Fact.bPlayerStrike &&
            Live.bValid && Screen.bValid && !Live.Question.bRest && Edit.Read<Tempo.Times().Review)
            return Block(TEXT("incidental"));
        if(!bSame && Route.Staged() && Route.Moving() && !bRecovery &&
            !Question.Fallen && !Question.bPayload && !Question.bRescue &&
            !(Stage.Read.bPassed && Question.Near()==Route.Blocking.To) && !bLost)
            return Block(TEXT("completing"));
        if(Stage.Mode.bRisk && Stage.Reservation.Held(Frame.Time) && Stage.Reservation.Id!=Question.Id &&
            !Question.Fallen && Intent.Level<=2 && !bRecovery && !Request.bOpening && Plan.Choice!=EChoice::Hold)
            return Block(TEXT("reserved_action"));
        if(!bRecovery && !Request.bOpening && Plan.Choice==EChoice::Cut && !Question.Fallen &&
            !Question.bLastMan && !Request.bDue && Intent.Level<=2 && !bRelated && ExpectAnswer(Frame) &&
            Frame.Time-LastAdvance<Tempo.Times().Review)
            return Block(TEXT("wait_answer"));
        if(Plan.Choice==EChoice::Cut && Question.Impact() && bSame && !bRecovery &&
            (Screen.Victims&Plan.Reading.Victims)==Plan.Reading.Victims && Screen.Victims)
            return Block(TEXT("answered"));
        if(Plan.Choice==EChoice::Cut && Question.Impact() && bRisk && !bRecovery)
        {
            const auto* Story=Chain(Question.Id);
            if(Story && !(Story->ResultSubjects(CurrentVictims(Question.ProofId,Question.Victims))&
                Plan.Reading.Victims&~Story->Observed))return Block(TEXT("answered"));
        }
    }
    if(!Request.bOverride && !Request.bOpening)
    {
        if(!bSame && Question.Victims && !(Plan.Gain&Front))
        {
            const auto* SeenBefore=Memory(Question.Id);
            if(SeenBefore && SeenBefore->AnsweredHit(Question))return Block(TEXT("answered"));
        }
        if(Request.bResult && Question.Event==EEvent::Wound && Request.bReset && !bRelated &&
            Edit.Credit-Request.Cost()<Edit.Reserve)return Block(TEXT("reserve"));
        if(Plan.Choice==EChoice::Cut && Frame.Now-LastSafety<1.60)return Block(TEXT("safe_read"));
        if(!bSame && Frame.Now<HoldUntil && !(Stage.Mode.bStories && Intent.Level==4 &&
            Live.Question.Intent.Level<4))return Block(TEXT("answer"));
        if(Route.Moving() && !bSame && (!bRelated || !Question.Includes(Live.Question.Near())))return Block(TEXT("moving"));
        if(!bSame && Live.Question.bPayload)
        {
            const auto* Current=Chain(Live.Question.Id);
            if(Current && Current->Active() && (!bRisk || (Live.Question.Intent.Level>=3 &&
                Intent.Level<=Live.Question.Intent.Level && !Question.Fallen)))return Block(TEXT("committed"));
            if(Current && Frame.Time-Current->Fact.At<Current->Hold() && (!bRisk ||
                (Live.Question.Intent.Level>=2 && !Current->Observed && Intent.Level<4)))return Block(TEXT("answer"));
        }
        if(!bSame && Live.Question.bRescue)
        {
            const auto* Current=Chain(Live.Question.Id);
            if(Current && Current->Active() && Current->Fact.Kind!=EFact::Drop &&
                (!Stage.Mode.bStories || !Stage.Mode.bAid || (Current->Explained<0. &&
                   Frame.Time-LastReview<2.2 && Intent.Level<3)) &&
                Frame.Time-LastReview<4. && !bRelated && Question.Event!=EEvent::Turn &&
                !(Request.bDue && Edit.Read>=1.85 && (Screen.Bits&Relation)))
                return Block(TEXT("evacuation"));
        }
        if(Request.bReset && !Question.bContext && !Question.bPayload && !Question.bRescue &&
            !Question.Outcome() && FVector::Dist2D(Question.Origin,Live.Question.Origin)>6800. &&
            Screen.bValid && Live.Question.Event!=EEvent::Opening &&
            !(Stage.Mode.bStories && Intent.Level>=3 && (Plan.Reading.Bits&Relation) &&
              (Intent.Change==EChange::Pause || Intent.Change==EChange::Pressure ||
                (Intent.Group&Stage.Contested))))return Block(TEXT("district"));
        if(bSame && Plan.Choice==EChoice::Cut && Screen.bValid && !Plan.Gain &&
            !Request.bFlight && !Question.Impact())return Block(TEXT("repeat"));
        if(Plan.Choice==EChoice::Cut && !bSame && Plan.Rank.Value()<32.)return Block(TEXT("minimum"));
    }
    if(const TCHAR* Reason=Edit.Veto(Request,Frame.Now,Tempo,Route.Moving()))return Block(Reason);
    if(Plan.Choice==EChoice::Cut)
    {
        Plan.bRecovery=bRecovery;
        ComposeEntry(Frame,Plan);
        if(Question.bMoving && !Plan.Path.Moving() && Tracks[Question.Near()].bLeaving &&
            (!Stage.Mode.bMotion || !KeepsFrame(Frame,Question,Plan.Pose)))
            return Block(TEXT("no_runway"));
        if(Stage.Mode.bMotion && !Question.bContext && !Question.bPayload && !Question.bRescue &&
            !Question.Fallen && Tracks[Question.Near()].bLeaving && !(Plan.Reading.Bits&Relation) &&
            !Plan.bRunway && Plan.Path.Motion!=EMotion::Run)return Block(TEXT("no_runway"));
        if(Stage.Mode.Enabled())
            if(const TCHAR* Reason=Edit.Veto(Plan.Request,Frame.Now,Tempo,Route.Moving()))return Block(Reason);
    }
    return true;
}

void FStudio::Rest(FFrame& Frame)
{
    const auto Before=Live.Question;
    const auto& Units=Frame.Battle.Units;
    if(!Units.IsValidIndex(Before.Near()))return;
    const int32 Next=Stage.Mode.bStories?ContinueWith(Frame):INDEX_NONE;
    if(Before.bRest && (Next<0 || Next==Before.Near() || Screen.Near.bPresent))return;
    if(const auto* Story=Chain(Before.Id);Story && Story->Active() && !Story->bRescue &&
        !(Stage.Mode.bStories && Stage.Mode.bRisk && Before.Intent.Level<2))return;
    const auto Previous=Frame.Cine.Current;
    FQuestion Topic;
    Topic.Id=NextSynthetic++;
    Topic.bRest=true;
    Topic.At=Frame.Time;
    Topic.Primary=Before.Near();
    const int32 Other=Before.bReceiver?Before.Primary:Before.Secondary;
    if(!Screen.Near.bPresent && Screen.Far.bPresent && Units.IsValidIndex(Other) && Units[Other].Active())
        Topic.Primary=Other;
    if(Next>=0)Topic.Primary=Next;
    Topic.Origin=Units[Topic.Primary].Foot;
    if(Stage.Mode.Enabled())StageExit(TEXT("rest"));
    Live.Question=Topic;
    Live.Choice=EChoice::Hold;
    Live.Pose=Frame.View;
    Live.Gain=0;
    Live.Rank={};
    Live.Request={};
    Live.Blocking={};
    Live.Reading=Read(Frame,Topic,Frame.View,false);
    Live.bBridge=Live.bRecovery=Live.bRecall=Live.bCollision=false;
    Live.LostBefore=0.;
    Live.Reject=nullptr;
    ++PlanId;
    bEntry=true;
    Gate=TEXT("rest");
    PartnerLost=0.;
    bLostPartner=false;
    ReadElapsed=0.;
    LastAdvance=Frame.Time;
    if(Stage.Mode.bStories)
    {
        CurrentSlot=Units[Topic.Primary].Position.Slot;
        Anchor=AnchorPoint(Units[Topic.Primary]);
        Mark=Project(Frame.View,Eye(Frame.View),Anchor,Frame.Aspect);
        bDrifting=false;
        Drift=0.;
        if(Live.Reading.Near.bPresent)
        {
            Screen=Live.Reading;
            MainLost=0.;
            bLost=false;
        }
    }
    if(Route.Moving() && (Before.bPayload || (Before.Near()!=Topic.Primary &&
        !(Route.Staged() && Route.Blocking.To==Topic.Primary))))Brake(Frame,TEXT("end_beat"));
    Frame.Cine.Viewer.Secondary=Frame.Cine.Viewer.Pair=Frame.Cine.Viewer.Outcome=0.f;
    Frame.Cine.Viewer.bReadPair=Frame.Cine.Viewer.bReadOutcome=false;
    Frame.Cine.RocketTrackProgress=0.f;
    Sync(Frame,true);
    if(Stage.Mode.Enabled())StageBegin(Frame,Live,false);
    RecordEntry(Frame,Previous,false,true,Frame.Cine.EditorialThread);
    if(Frame.Cine.bDebug)Frame.Cine.Diagnostics.Link=TEXT("上一拍收束 · 原位等待新行动");
}

void FStudio::Decide(FFrame& Frame,bool bSample)
{
    ++Decision;
    Comparison.Lines.Reset();
    if(Frame.Time-CacheAt>=.20 || bChanged)
    {
        Cache.Reset();
        CacheAt=Frame.Time;
    }
    const auto& Units=Frame.Battle.Units;
    TArray<FQuestion> Issues;
    Questions(Frame,Issues);
    if(Stage.Mode.bStories)Stabilize(Frame,Issues);
    const auto HoldView=[&](const FQuestion& Question)
    {
        FPlan Plan;
        Plan.Question=Question;
        Plan.Pose=Frame.View;
        Plan.Card=Live.bValid?Live.Card:ECard::Player;
        Plan.Blocking.Order=Question.Intent.Order;
        Plan.Choice=EChoice::Hold;
        Plan.Reading=Read(Frame,Question,Frame.View,false);
        Plan.bValid=Plan.Reading.bValid && !bUnsafe;
        Plan.Reject=bUnsafe?TEXT("path_unsafe"):Plan.Reading.Reject;
        Plan.bBridge=SameLine(Question);
        if(Plan.bValid && Question.Flight() && Question.Id!=Live.Question.Id &&
            (!Plan.Reading.Near.bPresent || Plan.Reading.Near.Size<.105 || !Plan.Reading.bLanding))
        {
            Plan.bValid=false;
            Plan.Reject=TEXT("too_small");
        }
        if(Plan.bValid && Question.bContext && !Plan.Reading.Near.bPresent && Question.Id!=Live.Question.Id)
        {
            Plan.bValid=false;
            Plan.Reject=TEXT("hidden");
        }
        if(Plan.bValid && !Question.bContext && !Question.bPayload && !Question.bRescue &&
            !Plan.Reading.DetailScale())
        {
            Plan.bValid=false;
            Plan.Reject=TEXT("too_small");
        }
        if(Plan.bValid)Score(Frame,Plan);
        return Plan;
    };
    const FQuestion* Current=Issues.FindByPredicate([&](const FQuestion& Topic){return Topic.Id==Live.Question.Id;});
    if(!Current && Live.bValid && Live.Question.bContext)
        Current=Issues.FindByPredicate([](const FQuestion& Topic){return Topic.Id==FQuestion::Orientation;});
    FPlan Incumbent;
    if(Current)
    {
        Incumbent=HoldView(*Current);
        const bool bStage=Current->Stage!=Live.Question.Stage || Current->Event!=Live.Question.Event;
        if(bStage || Current->Id!=Live.Question.Id || Current->Secondary!=Live.Question.Secondary ||
           Current->Primary!=Live.Question.Primary)
        {
            if(Current->bPayload || Current->bRescue || Incumbent.bValid || Current->Id!=Live.Question.Id)
            {
                Incumbent.Choice=EChoice::Hold;
                Incumbent.Request.Choice=EChoice::Hold;
                Install(Frame,Incumbent);
                if(Stage.Mode.Enabled() && !bUnsafe && (bStage || Incumbent.bValid))return;
            }
        }
        else Live.Question=*Current;
    }
    else if(Live.bValid && (!Live.Question.bRest || (Stage.Mode.bStories && MainLost>=.1)))
    {
        Rest(Frame);
        if(Stage.Mode.Enabled() && bEntry && !bUnsafe && !bLost)return;
    }
    if(Stage.Mode.bStories && Current && !Incumbent.bValid && !bUnsafe && MainLost>=.10 &&
        !Live.Question.bPayload && !Live.Question.bRescue && !Live.Question.bContext &&
        ContinueWith(Frame)>=0)
    {
        Rest(Frame);
        if(bEntry)return;
    }
    const bool bExpired=!Current || Frame.Time-LastAdvance>=Tempo.Times().Passive;
    const auto* ReadBefore=Memory(Live.Question.Id);
    const bool bAnswered=ReadBefore && (ReadBefore->Learned&Live.Question.Wanted)==Live.Question.Wanted;
    const bool bReview=Edit.Read>=Tempo.Times().Review || (bExpired && Edit.Read>=Tempo.Times().Read);
    CurrentValue=Incumbent.bValid?Incumbent.Rank.Value():0.;
    if(Incumbent.bValid)Live.Rank=Incumbent.Rank;
    FPlan Winner;
    double TopBlocked=-1.;
    const TCHAR* Rejected=TEXT("hold");
    const auto* Active=Live.Question.bPayload?Chain(Live.Question.Id):nullptr;
    const bool bWait=Active && (!Stage.Mode.bStories || Live.Question.Intent.Level>=2) &&
        (Active->Flying() || Active->Preparing() ||
        (Active->Impact() && Frame.Time-Active->Fact.At<(Active->Fact.Affected?.45:.35)));
    const bool bRecovery=bUnsafe || (bLost && !bWait && !Incumbent.bValid && !Screen.bPeople && !Screen.bLanding &&
        !(Screen.Bits&(Front|Result)));
    int32 RescuePriority=-1;
    FPlan RunnerUp;
    Stage.RunnerUp=0;
    for(const auto& Topic:Issues)
    {
        if(!Live.bValid && !bReacquire && !Topic.bContext)continue;
        if(!Live.bValid && Topic.bOpening==false && !bReacquire && Frame.Time<6. && !Topic.bPayload)continue;
        const bool bSame=Live.bValid && Topic.Id==Live.Question.Id;
        if(Stage.Mode.bStories && Topic.Intent.Level<2)
        {
            if(Frame.bTrace && bSample)
            {
                FPlan Incidental;
                Incidental.Question=Topic;
                Incidental.Reject=TEXT("incidental");
                StageOffer(Frame,Incidental);
            }
            continue;
        }
        if(bRecovery && !bUnsafe && !bSame && Active && Active->Impact() && Active->Fact.Affected &&
            !Active->Observed && Frame.Time-Active->Fact.At<.80)continue;
        FPlan Holding=bSame?Incumbent:HoldView(Topic);
        if(Holding.bValid && (Topic.bMoving || (Topic.bRescue && Topic.Stage==EFact::Drag)) &&
            !Route.Moving() && Units.IsValidIndex(Topic.Near()))
        {
            const auto& Track=Tracks[Topic.Near()];
            const FVector Future=Body(Units[Topic.Near()])+Track.Speed*(Stage.Mode.bMotion?.65:.75);
            if(Track.bLeaving && (!Project(Frame.View,Eye(Frame.View),Future,Frame.Aspect).Inside(.10,.10,.9,.90) ||
                !Clear(Frame,Frame.View,Future) || (bSame && bDrifting)) &&
                !(Stage.Mode.bMotion && KeepsFrame(Frame,Topic,Frame.View)))
            {
                Holding.bValid=false;
                Holding.Reject=TEXT("departure");
            }
        }
        const auto* Payload=Topic.Impact()?Chain(Topic.Id):nullptr;
        const uint32 UnseenFallen=Stage.Mode.bStories && Stage.Mode.bRisk && Payload && !Payload->bResultCut?
            Topic.Fallen&~Payload->Observed&~Holding.Reading.Victims:0u;
        const bool bHasAll=!UnseenFallen && Holding.bValid && (Topic.bContext ||
            !(Topic.Relevant()&~Holding.Reading.Bits&~uint32(Landmark))) &&
            (!Topic.Preparation() || Holding.Reading.bLanding);
        const bool bContinuingFlight=bSame && Topic.Flight() && Holding.bValid && Holding.Reading.bLanding &&
            (Holding.Reading.Far.bPresent || Topic.Secondary<0 || Live.Card==ECard::D03);
        FPlan Cutting;
        Cutting.Question=Topic;
        Cutting.Choice=EChoice::Cut;
        const bool bNeedsAngle=!bHasAll && !bContinuingFlight;
        const bool bCanSearch=bNeedsAngle && !Topic.Intent.bInPlace && (!Route.Moving() || bRecovery) &&
            (!Stage.Mode.bStories || bRecovery || !Live.bValid || Edit.Count(Frame.Now)<2);
        Cutting.Reject=bNeedsAngle && !bCanSearch?(Route.Moving()?TEXT("moving"):TEXT("cut_cap")):TEXT("no_gain");
        if(bCanSearch &&
            (!bSame || !Holding.bValid || Topic.bPayload || bReview || Topic.bRescue))Cutting=Cut(Frame,Topic);
        if(Topic.Flight() && !Topic.bReceiver && !Cutting.bValid && bCanSearch)
        {
            const auto* Story=Chain(Topic.Id);
            if(Story && !Story->bFlightCut && Story->Window.Contains(Frame.Time))
            {
                for(const auto& Candidate:Units)
                {
                    if(!Candidate.Active() || Candidate.Id==Topic.Primary || Candidate.Id==Cutting.Question.Secondary ||
                        FVector::Dist2D(Candidate.Foot,Topic.Destination)>2300.)continue;
                    if(Stage.Mode.bStories && Stage.Mode.bRisk && !(Topic.Intent.Risk&FCombatWitness::Bit(Candidate.Id)))continue;
                    auto Receiver=Topic;
                    Receiver.bReceiver=true;
                    Receiver.Secondary=Candidate.Id;
                    Receiver.Wanted=Landing|Actor;
                    auto Alternate=Cut(Frame,Receiver);
                    if(Prefer(Alternate,Cutting,true))Cutting=Alternate;
                }
            }
        }
        const bool bMissing=bool(UnseenFallen&~Cutting.Reading.Victims);
        if(Topic.Impact() && Topic.Victims && ((!Cutting.bValid && !Holding.bValid) || bMissing) &&
            (!Route.Moving() || bRecovery) && Frame.Time-Topic.At>=.45)
        {
            const uint32 Affected=CurrentVictims(Topic.ProofId,Topic.Victims);
            const uint32 Eligible=Stage.Mode.bStories && Stage.Mode.bRisk && Payload?
                Payload->ResultSubjects(Affected):Affected;
            for(const auto& Victim:Units)
            {
                if(Victim.Id==Topic.Secondary || !(Eligible&FCombatWitness::Bit(Victim.Id)))continue;
                auto Alternate=Topic;
                Alternate.Secondary=Victim.Id;
                auto Proposal=Cut(Frame,Alternate);
                if(!Proposal.bValid)continue;
                if(!bMissing || Prefer(Proposal,Cutting,true) || (Payload &&
                    !(Cutting.Reading.Victims&~Payload->Observed) && (Proposal.Reading.Victims&~Payload->Observed)))
                    Cutting=Proposal;
                if(!bMissing || (Cutting.Reading.Victims&Topic.Fallen)==Topic.Fallen)break;
            }
        }
        FPlan Moving=Move(Frame,Topic,Holding,Cutting);
        FPlan Best;
        for(auto* Proposal:{&Holding,&Moving,&Cutting})
        {
            const bool bAccept=Licensed(Frame,*Proposal,bRecovery && Proposal->Choice==EChoice::Cut);
            if(Frame.bTrace || Frame.Cine.bDebug)RecordPlan(Frame,*Proposal);
            if(!bAccept)
            {
                if(Proposal->bValid && Proposal->Rank.Value()>TopBlocked)
                {
                    TopBlocked=Proposal->Rank.Value();
                    Rejected=Proposal->Reject;
                }
                continue;
            }
            if(Prefer(*Proposal,Best,true))Best=*Proposal;
        }
        if(!Best.bValid || (bSame && Best.Choice==EChoice::Hold))continue;
        if(bSame && Best.Choice==EChoice::Cut && Holding.bValid && !Topic.bPayload &&
            !(Best.Gain&~Holding.Gain))continue;
        const bool bSameFrame=Best.Choice==EChoice::Hold && SameLine(Topic);
        if(!bSame && Live.bValid && !bRecovery)
        {
            if(Best.Rank.Value()<32.)continue;
            const double Lead=Best.Request.bDue?6.:SameLine(Topic)?10.:18.;
            const bool bDone=(bAnswered && bReview && (!Live.Question.bPayload || Live.Question.bCancelled ||
                (Live.Question.Impact() && Frame.Now>=HoldUntil))) ||
                (Stage.Mode.bStories && (Live.Question.Intent.Level<2 ||
                (Live.Question.Intent.bTableau && bExpired && Edit.Read>=Tempo.Times().Read)));
            const bool bPriority=Stage.Mode.bStories && Topic.Intent.Level>Live.Question.Intent.Level;
            if(Incumbent.bValid && !bDone && Best.Rank.Value()-CurrentValue<Lead &&
                !(bSameFrame && (Topic.bPayload || (Topic.Outcome() && (!Stage.Mode.bStories ||
                    Topic.Fallen || !Live.Question.Victims)))) && !Best.Request.bBurst && !bPriority)continue;
            if(Stage.Mode.bStories && !bDone && Incumbent.bValid && Topic.Intent.Level<Live.Question.Intent.Level &&
                !Topic.Fallen && !bSameFrame && !bReview)continue;
            if(Stage.Mode.bStories && !bDone && Live.Question.Intent.bTableau && !Topic.Intent.bHot &&
                !bSameFrame && Frame.Time-Stage.Started<1.15 && Screen.bValid)continue;
            if(!bSameFrame && !Best.Request.bDue && !Best.Request.bBurst && !bDone &&
                Best.Choice==EChoice::Hold && Edit.Read<Tempo.Times().Read)continue;
            if(!bSameFrame && bDone && !Best.Gain && !Topic.Debt && !Topic.bRescue)continue;
        }
        const bool bUnstable=Frame.Now-LastSafety<3.2 || Edit.Count(Frame.Now)>=2;
        const bool bStationary=Best.Reading.Far.bPresent && Units.IsValidIndex(Topic.Near()) &&
            !Tracks[Topic.Near()].bLeaving;
        const bool bNear=FVector::Dist2D(Topic.Origin,Live.Question.Origin)<3000.;
        const bool bStreet=Topic.bContext && Best.Card!=ECard::C02 && Best.Card!=ECard::Safe;
        const bool bGroup=Topic.bContext && FMath::CountBits(Best.Reading.People)>=4;
        const int32 Priority=!bRecovery?0:Best.Choice==EChoice::Hold?9:
            Stage.Mode.bStories && Topic.Fallen?8:
            Stage.Mode.bMotion && Best.bExitAnchor && Best.Reading.Far.bPresent?7:
            Stage.Mode.bMotion && Best.bExitAnchor?6:
            Stage.Mode.bStories && !Stage.Mode.bMotion && Best.bRunway && Best.Reading.Far.bPresent && !Topic.bContext?7:
            bSame && Topic.Impact()?8:bSame && (!bUnstable || bStationary)?7:
            bStreet && (bGroup || (bStationary && bNear))?6:
            bUnstable && bGroup && Frame.Now-LastWide>=18.?5:
            SameLine(Topic) && (!bUnstable || bStationary)?4:
            bStreet || (bStationary && bNear)?3:
            (Topic.bContext || bStationary)?2:bNear?1:0;
        if(Priority>RescuePriority || (Priority==RescuePriority && Prefer(Best,Winner,false)))
        {
            if(Winner.bValid)RunnerUp=Winner;
            Winner=Best;
            RescuePriority=Priority;
        }
        else if(Prefer(Best,RunnerUp,false))RunnerUp=Best;
    }
    Stage.RunnerUp=RunnerUp.bValid?RunnerUp.Question.Id:0;
    Challenger=Winner.bValid?Winner.Rank.Value():0.;
    Margin=Challenger-CurrentValue;
    if(!Winner.bValid)
    {
        if(bSample){Pending=0;Confirmation=0;}
        Gate=TopBlocked>=0.?Rejected:bReview?TEXT("no_progress"):TEXT("hold");
        const bool bCheckResult=Active && Active->Impact() && Active->Fact.Affected &&
            !Active->Observed && Frame.Time-Active->Fact.At<.80;
        if(!Live.bValid || bUnsafe || (bRecovery && MainLost>.5 && !bCheckResult))Finish(Frame);
        return;
    }
    const bool bSame=Winner.Question.Id==Live.Question.Id;
    const bool bNow=!Live.bValid || bRecovery || bSame || Winner.Request.bDue || Winner.Request.bBurst ||
        Winner.Question.Intent.bHot ||
        (Winner.Choice==EChoice::Hold && (Winner.Question.bPayload || Winner.Question.Outcome()));
    if(!bNow)
    {
        if(Pending!=Winner.Question.Id){Confirmation=0;Pending=Winner.Question.Id;}
        if(bSample && LastVote!=Tempo.Tick){++Confirmation;LastVote=Tempo.Tick;}
        if(Confirmation<2)
        {
            const auto& Design=Winner.Blocking;
            if(Stage.Mode.bPassage && Winner.Choice==EChoice::Cut && Winner.Path.Staged() &&
                (Design.Form==EForm::Passage || Design.Form==EForm::Edge) && Units.IsValidIndex(Design.From))
            {
                const FVector Exit=Eye(Winner.Path.End);
                Stage.Opening={Pending,Stage.Geometry,Design.From,Design.To,Frame.Time,Exit,
                    (Tracks[Design.From].Marks[1]-Exit).GetSafeNormal2D()};
            }
            Gate=TEXT("confirm");
            return;
        }
    }
    Pending=0;
    Confirmation=0;
    Winner.bRecovery=bRecovery && Winner.Choice==EChoice::Cut;
    Install(Frame,Winner);
}
}
