#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"

namespace SnowfordLens
{
void FStudio::Questions(const FFrame& Frame,TArray<FQuestion>& Out) const
{
    const auto& Units=Frame.Battle.Units;
    const auto& Previous=Live.Question;
    const double Time=Frame.Time;
    const bool bOpening=!Live.bValid && !bReacquire;
    const auto Valid=[&](int32 Id){return Units.IsValidIndex(Id) && Units[Id].Active();};
    const auto Opposed=[&](int32 First,int32 Second)
    {
        return Valid(First) && Valid(Second) && Units[First].Team!=Units[Second].Team;
    };
    const auto Append=[&](FQuestion Shot)
    {
        if(!Shot.Id || !Units.IsValidIndex(Shot.Primary))return;
        const double TTL=Shot.Lifetime(Stage.Mode.bStories);
        if(TTL>0. && Time-Shot.At>=TTL)return;
        if(!Shot.ProofId)Shot.ProofId=Shot.Id;
        if(!Shot.bPayload)
        {
            Shot.Origin=Units[Shot.Primary].Foot;
            if(Units.IsValidIndex(Shot.Secondary))Shot.Destination=Units[Shot.Secondary].Foot;
        }
        if(Stage.Mode.bStories)Judge(Frame,Shot);
        Out.Add(Shot);
    };

    for(const auto& Story:Chains)
    {
        const auto& Fact=Story.Fact;
        if(!Units.IsValidIndex(Fact.Source) || Fact.Kind==EFact::Expired)continue;
        const bool bCurrent=Story.Id==Previous.Id;
        FQuestion Shot;
        Shot.Id=Story.Id;
        Shot.ProofId=Fact.Serial;
        Shot.Stage=Fact.Kind;
        Shot.At=Fact.At;
        Shot.Primary=Fact.Source;
        Shot.Secondary=Fact.Target;
        Shot.Origin=Fact.From;
        Shot.Destination=Story.End;
        if(Story.bRescue)
        {
            if(!Units.IsValidIndex(Fact.Target) || (!Story.Active() && (!bCurrent || Time-Fact.At>Story.Hold())))continue;
            if(Fact.Kind==EFact::Rescue && !bCurrent && Time-Story.Started<.35)continue;
            const auto& Squad=Frame.Battle.Squads[Units[Fact.Source].Team];
            if(Story.Active() && (Squad.Helper!=Fact.Source || Squad.Casualty!=Fact.Target))continue;
            Shot.Event=Story.Hold()>0.?EEvent::AidResult:EEvent::Rescue;
            Shot.bRescue=true;
            Shot.bReturn=Story.ReturnedUntil>=Time && Story.Active();
            Shot.bMoving=Fact.Kind==EFact::Drag;
            Shot.Wanted=Actor|Relation;
            Shot.Optional=Action|Landmark;
            if(Shot.Outcome())
            {
                Shot.Optional|=Result;
                Shot.Due=Fact.At+Story.Hold();
            }
            Append(Shot);
            continue;
        }
        Shot.bPayload=true;
        Shot.Aimed=Fact.Target;
        Shot.bReceiver=bCurrent && Previous.bReceiver;
        if(Story.Preparing())
        {
            if(!Valid(Fact.Source) || Time>Fact.Release+.12)continue;
            Shot.Event=Story.bRocket?EEvent::RpgReady:EEvent::FragReady;
            Shot.Due=Fact.Release;
            Shot.Wanted=Actor|Action|Direction;
            Shot.Optional=Landing|Relation;
            if(!bCurrent && Previous.bPayload && Previous.Primary==Fact.Source)
            {
                const auto* Before=Chain(Previous.Id);
                const bool bPendingAid=Chains.ContainsByPredicate([Time](const FChain& Aid)
                    {return Aid.bRescue && Aid.Active() && Aid.ReturnedUntil>=Time;});
                if(Before && Before->bReleased)
                {
                    if(Before->bSalvo || Time-Before->Fact.Release<2.65 || !Before->Observed ||
                       !(Before->Observed&FCombatWitness::Bit(Fact.Target)) || bPendingAid)continue;
                    Shot.bSalvo=true;
                }
            }
        }
        else if(Story.Flying())
        {
            Shot.Event=EEvent::Released;
            Shot.Due=Story.Window.Latest;
            if(Shot.bReceiver)Shot.Secondary=Previous.Secondary;
            Shot.Wanted=Shot.bReceiver?Landing:Direction;
            Shot.Optional=Actor|Action|Landing|Relation;
            if(!bCurrent)
            {
                if(!Story.Window.Contains(Time))continue;
                Shot.Secondary=INDEX_NONE;
                Shot.Wanted=Landing|Actor;
            }
        }
        else if(Story.Impact())
        {
            const double Window=Story.WindowLength(Stage.Mode.bStories && Stage.Mode.bRisk);
            if(Time-Fact.At>Window || (!Fact.Affected && !bCurrent))continue;
            const uint32 Eligible=CurrentVictims(Fact.Serial,Fact.Affected);
            if(Fact.Affected && !Eligible)continue;
            Shot.Fallen=Fact.Fallen&Eligible;
            Shot.Event=FMath::CountBits(Shot.Fallen)>=2?EEvent::Turn:Shot.Fallen?EEvent::Down:
                Fact.Affected?EEvent::Wound:EEvent::Impact;
            Shot.Victims=Fact.Affected;
            Shot.Secondary=INDEX_NONE;
            Shot.Wanted=Fact.Affected?Result:Landing;
            Shot.Optional=Landing|Actor;
            int32 Best=-1;
            const uint32 Answer=Stage.Mode.bStories && Stage.Mode.bRisk?Story.ResultSubjects(Eligible):Eligible;
            for(const auto& Unit:Units)
            {
                const uint32 Bit=FCombatWitness::Bit(Unit.Id);
                if(!(Answer&Bit))continue;
                const int32 Priority=(Stage.Mode.bStories && Stage.Mode.bRisk?
                    64*int32(bCurrent && Previous.Impact() && Previous.Secondary==Unit.Id)+
                    32*int32(bCurrent && bool(Screen.Victims&Bit))+16*int32(!(Story.Observed&Bit))+
                    8*int32(bool(Fact.Fallen&Bit)):0)+
                    4*int32(Tracks[Unit.Id].Visible>=.1999)+2*int32(bool(Fact.Fallen&Bit))+
                    (Story.bResultCut?8:1)*int32(Unit.Id==Previous.Secondary && bCurrent);
                if(Priority>Best){Shot.Secondary=Unit.Id;Best=Priority;}
            }
            Shot.bReceiver=Shot.Secondary>=0;
            Shot.Due=Fact.At+Window;
        }
        else
        {
            if(!bCurrent || Time-Fact.At>Story.Hold())continue;
            Shot.bCancelled=true;
            Shot.bReceiver=false;
            Shot.Secondary=INDEX_NONE;
            Shot.Event=EEvent::Aim;
            Shot.Wanted=Actor;
        }
        Append(Shot);
    }

    for(int32 Index=Facts.Num()-1;Index>=0;--Index)
    {
        const auto& Fact=Facts[Index];
        if(Time-Fact.At>=3.2)break;
        if(Fact.Kind!=EFact::Shot || !CurrentVictims(Fact.Serial,Fact.Affected) || !Units.IsValidIndex(Fact.Target))continue;
        if(Units[Fact.Target].LastHelped>Fact.At)continue;
        FQuestion Shot;
        Shot.Id=Fact.Serial|(uint64(1)<<61);
        Shot.ProofId=Fact.Serial;
        Shot.Primary=Fact.Target;
        Shot.Secondary=Fact.Source;
        Shot.Aimed=Fact.Target;
        Shot.Event=Fact.Fallen?EEvent::Down:EEvent::Wound;
        Shot.At=Fact.At;
        Shot.Victims=Fact.Affected;
        Shot.Fallen=Fact.Fallen;
        Shot.Wanted=Actor|Result;
        Shot.Optional=Relation|Direction;
        Shot.bReply=Previous.Primary==Fact.Source && Previous.Secondary==Fact.Target &&
            ReplyAllowed(Frame,Fact.Source,Fact.Target);
        for(const auto& Gap:Debts)
        {
            if(Gap.Weight!=3 || !(Fact.Fallen&Gap.People))continue;
            if(FMath::CountBits(Gap.People)>=2)Shot.Event=EEvent::Turn;
            Shot.Debt=Gap.Id;
            Shot.FirstLine=Gap.People;
            Shot.Optional|=Front;
            break;
        }
        Append(Shot);
    }

    for(const auto& Unit:Units)
    {
        if(!Unit.Active())continue;
        const auto& Track=Tracks[Unit.Id];
        const auto& Fire=Track.Shot;
        const int32 Opponent=Fire.Target;
        const bool bAim=Unit.Action==ECombatAction::Aim && Time-Unit.AimFrom<1.2 &&
            Opposed(Unit.Id,Unit.Position.Watch.Enemy);
        const bool bNewAim=bAim && Unit.AimFrom>Fire.At && Unit.Position.Watch.Enemy!=Opponent;
        if(Opposed(Unit.Id,Opponent) && !bNewAim && Time-Fire.At<2. && (!Stage.Mode.bStories || Fire.VisualFire()))
        {
            const auto& Return=Tracks[Opponent].Shot;
            const bool bDuel=Return.Target==Unit.Id && Time-Return.At<2. && (!Stage.Mode.bStories || Return.VisualFire());
            const bool bLast=Frame.Battle.CountActive(Units[Opponent].Team)==1 &&
                Units[Opponent].LastIncomingFrom==Unit.Id && Time-Units[Opponent].LastIncoming<1.95;
            FQuestion Shot;
            Shot.Id=Track.Volley;
            Shot.ProofId=Fire.Serial;
            Shot.Primary=Unit.Id;
            Shot.Secondary=Shot.Aimed=Opponent;
            Shot.At=bDuel?FMath::Min(Fire.At,Return.At):Fire.At;
            Shot.Event=bLast?EEvent::Turn:bDuel?EEvent::Duel:EEvent::Fire;
            Shot.bLastMan=bLast;
            Shot.bReply=Previous.Primary==Opponent && Previous.Secondary==Unit.Id && ReplyAllowed(Frame,Opponent,Unit.Id);
            Shot.Wanted=Actor|Direction;
            Shot.Optional=Relation|Action|Landmark;
            if(!bDuel || Shot.bReply || Shot.Id==Previous.Id || Fire.Serial>Return.Serial)Append(Shot);
        }
        else if(bAim && (!Stage.Mode.bStories || (Unit.Position.Watch.bVisual && Time-Unit.Position.Watch.Stamp<=1.2)))
        {
            FQuestion Shot;
            Shot.Id=FDirector::MakeKey(ESnowfordDirectorShot::OverShoulder,Unit.Id,Unit.Position.Watch.Enemy,
                FMath::RoundToInt(Unit.AimFrom*10.f));
            Shot.Event=EEvent::Aim;
            Shot.Primary=Unit.Id;
            Shot.Secondary=Shot.Aimed=Unit.Position.Watch.Enemy;
            Shot.At=Unit.AimFrom;
            Shot.Wanted=Actor|Direction;
            Shot.Optional=Action;
            Append(Shot);
        }
        if(!Track.bLeaving || Track.Reverse>0. || Unit.Throwing() || Unit.Action==ECombatAction::Drag)continue;
        const bool bRelaying=Previous.bMoving && !Previous.bRescue && Unit.Id==Previous.Secondary &&
            Track.Visible>=.1999 && (bDrifting || !Screen.Near.bPresent) &&
            FVector::DotProduct(Track.TravelAxis,Tracks[Previous.Primary].TravelAxis)>.5;
        const bool bUnderFire=Time-Unit.LastIncoming<3.5;
        const bool bPass=Track.bPassed && Time-Track.PassedAt<2.5 && bUnderFire;
        const bool bContinuing=Previous.bMoving && !Previous.bRescue && Unit.Id==Previous.Primary &&
            Previous.Id==Track.Run && Screen.Near.bPresent;
        const bool bReceiving=Stage.Mode.bStories && Track.Legible>=.25 && Track.Fast>=.5 &&
            (Previous.bRest || (Stage.Read.bPassed && Stage.Blocking.To==Unit.Id)) && Unit.Moving() &&
            (Previous.Near()==Unit.Id || Stage.Blocking.To==Unit.Id) && !Stage.Already(Track.Run);
        if(!bRelaying && !bUnderFire && !bContinuing && !bReceiving)continue;
        FQuestion Shot;
        Shot.Id=bPass?Track.Pass:Track.Run;
        Shot.Intent.bInPlace=!bRelaying && !bUnderFire && (bReceiving || (bContinuing && Previous.Intent.bInPlace));
        Shot.Event=bPass?EEvent::Break:EEvent::Cross;
        Shot.Primary=Unit.Id;
        Shot.bMoving=true;
        Shot.At=bPass?Track.PassedAt:Time;
        Shot.Destination=Unit.Foot+Track.TravelAxis*800.;
        Shot.Wanted=Actor|Action;
        Shot.Optional=Relation|Landmark;
        double Distance=1800.;
        for(const auto& Partner:Units)
        {
            if(Partner.Team!=Unit.Team || Partner.Id==Unit.Id || !Partner.Active())continue;
            const FVector Offset=Partner.Foot-Unit.Foot;
            if(FVector::DotProduct(Offset,Track.TravelAxis)<-100. || Offset.Size2D()>Distance)continue;
            Distance=Offset.Size2D();
            Shot.Secondary=Partner.Id;
        }
        if(bPass)
        {
            Shot.Debt=Track.Pass;
            Shot.Optional|=Front;
        }
        Append(Shot);
    }

    for(const auto& Gap:Debts)
    {
        FQuestion Shot;
        Shot.Id=Gap.Id|(uint64(1)<<62);
        Shot.Event=Gap.Weight==3?EEvent::Turn:Gap.Weight==2?EEvent::Break:EEvent::Opening;
        Shot.bContext=true;
        Shot.Debt=Gap.Id;
        Shot.FirstLine=Gap.People;
        Shot.SecondLine=Gap.Other;
        Shot.At=Gap.At;
        if(Time-Gap.At>2.45)Shot.Event=EEvent::Opening;
        Shot.Wanted=Front;
        Shot.Optional=Actor|Relation|Landmark;
        double Best=1.e10;
        for(const auto& Unit:Units)
        {
            const double Distance=FVector::Dist2D(Unit.Foot,Gap.Place);
            if(!(Gap.People&FCombatWitness::Bit(Unit.Id)) || Distance>=Best)continue;
            Shot.Primary=Unit.Id;
            Best=Distance;
        }
        if(!Units.IsValidIndex(Shot.Primary))continue;
        if(Gap.Weight==2)
        {
            const auto& Runner=Units[Shot.Primary];
            const auto& Track=Tracks[Shot.Primary];
            if(!Runner.Active() || Track.Pass!=Gap.Id || !Track.bPassed ||
               (Time-Gap.At>=2.5 && (FVector::Dist2D(Gap.Place,Runner.Foot)>800. ||
                (Time-Runner.LastShot>=3.5 && Time-Runner.LastIncoming>=3.5))))continue;
            Shot.bCrossing=true;
            Shot.Crossing=Gap.Place;
        }
        Best=1.e10;
        for(const auto& Unit:Units)
        {
            const double Distance=FVector::Dist2D(Unit.Foot,Gap.Place);
            if(!Unit.Active() || Distance>=Best || Unit.Id==Shot.Primary)continue;
            if(Gap.Other?!(Gap.Other&FCombatWitness::Bit(Unit.Id)):Unit.Team==Units[Shot.Primary].Team)continue;
            if(!Gap.Other && Time-Unit.LastShot>3.5 && !Tracks[Unit.Id].bLeaving)continue;
            Shot.Secondary=Unit.Id;
            Best=Distance;
        }
        if(Shot.Secondary!=INDEX_NONE)Append(Shot);
    }

    if(Stage.Mode.bStories)StageIssues(Frame,Out);
    if(bOpening || Out.IsEmpty() || bLost || !Live.bValid || Previous.bContext || (Stage.Mode.bStories &&
        !Out.ContainsByPredicate([](const FQuestion& Issue){return Issue.Intent.Level>=2;})))
    {
        FQuestion Shot;
        Shot.Id=FQuestion::Orientation;
        Shot.Event=EEvent::Opening;
        Shot.bContext=true;
        Shot.bOpening=bOpening;
        Shot.Wanted=Front;
        Shot.Optional=Actor|Relation;
        Shot.At=Time;
        if(Previous.bContext && Opposed(Previous.Primary,Previous.Secondary) && Screen.bValid && !bLost)
        {
            Shot.Primary=Previous.Primary;
            Shot.Secondary=Previous.Secondary;
            Append(Shot);
            return;
        }
        double Best=1.e10;
        for(const auto& Near:Units)
        for(const auto& Far:Units)
        {
            if(!Near.Active() || !Far.Active() || Near.Team!=0 || Far.Team!=1)continue;
            const double Range=FVector::Dist2D(Near.Foot,Far.Foot);
            if(Range>=Best)continue;
            Shot.Primary=Near.Id;
            Shot.Secondary=Far.Id;
            Best=Range;
        }
        if(Shot.Primary!=INDEX_NONE)Append(Shot);
    }
}
}
