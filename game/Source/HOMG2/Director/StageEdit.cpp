#include "Director/Photography.h"

namespace BattleLens
{
bool FStudio::ExpectAnswer(const FFrame& Frame) const
{
    if(Stage.Contested && Tempo.Forecast>=.31)return true;
    if(!Stage.Mode.bRisk)return false;
    if(Stage.Reservation.Held(Frame.Time))return true;
    return Chains.ContainsByPredicate([&](const FChain& Action)
    {
        return !Action.bRescue && ((Action.Flying() && Action.Confirmed && Action.Fact.Arrival-Frame.Time<1.55) ||
            (Action.Impact() && (Action.Fact.Fallen&~Action.Observed) &&
             Frame.Time-Action.Fact.At<Action.WindowLength(true)));
    });
}

bool FStudio::WaitingForDust(const FFrame& Frame) const
{
    if(Frame.Plumes.IsEmpty() || !Screen.bPeople || bLost || !Stage.Visible || Edit.Read>=5.6)return false;
    for(const auto& Story:Chains)
    {
        if(!Story.Impact() || Story.bReported || Story.bRescue || !Story.Fact.Fallen)continue;
        const auto& Fact=Story.Fact;
        const double Age=Frame.Time-Fact.At;
        const uint32 Unanswered=CurrentVictims(Fact.Serial,Fact.Fallen)&~Story.Observed;
        if(!Unanswered || Age<0. || Age>3.32)continue;
        if(Story.bResultCut)
        {
            if(Live.Question.Id==Story.Id && Stage.Blocking.bNatural && Stage.Blocking.bReveal &&
                (Unanswered&FCombatWitness::Bit(Stage.Blocking.To)) &&
                Frame.Time-Stage.Started<=Stage.Blocking.RevealAt+.52)return true;
            continue;
        }
        const auto Connected=FCombatWitness::Bit(Fact.Source)|Fact.Affected;
        if(!(Connected&Stage.Visible) && Live.Question.Id!=Story.Id)continue;
        const auto Key=FDirector::OrdnanceKey(Fact.Source,Fact.Payload,Fact.Stamp);
        for(const auto& Plume:Frame.Plumes)
        {
            if(Plume.Key!=Key || !Plume.Volume)continue;
            for(const auto& Unit:Frame.Battle.View().Units)
            {
                if(!(Unanswered&FCombatWitness::Bit(Unit.Id)))continue;
                const auto Point=Tracks[Unit.Id].Marks[1];
                if(Plume.Transmission(Point,Point,0.,true)<.72 ||
                    Plume.Transmission(Point+FVector(0,0,180.),Point,0.,false)<.72)return true;
            }
        }
    }
    return false;
}

void FStudio::Judge(const FFrame& Frame,FQuestion& Question) const
{
    auto& Intent=Question.Intent;
    const auto& Units=Frame.Battle.View().Units;
    const uint32 Pair=FCombatWitness::Bit(Question.Primary)|FCombatWitness::Bit(Question.Secondary);
    const auto* Story=Chain(Question.Id);
    const auto* Learned=Memory(Question.Id);
    const bool bCurrent=Question.Id==Live.Question.Id;
    const bool bRealResult=Question.Victims!=0;
    const bool bSeen=Learned && Learned->Subject==Question.Near() &&
        Learned->Partner==(Question.bReceiver?Question.Primary:Question.Secondary) && Learned->Event==Question.Event &&
        (!Question.Outcome() || Learned->ProofId==Question.ProofId) &&
        (Learned->Learned&Question.Wanted)==Question.Wanted;
    Intent.Group|=Pair;
    Intent.bCutUsed=Stage.Already(Question.Id);
    Intent.bKnown=bSeen;
    if(Question.bContext)
    {
        Intent.Change=EChange::Orient;
        Intent.Group|=Question.FirstLine|Question.SecondLine;
        Intent.Level=Question.Event==EEvent::Turn?3:2;
    }
    else if(Question.bPayload && Story)
    {
        Intent.Change=bRealResult?EChange::Consequence:EChange::Risk;
        Intent.Risk=Story->Active()?Story->Confirmed:0u;
        Intent.Level=Stage.Mode.bRisk?Story->Scope(Stage.Readable):3;
        Intent.Group=FCombatWitness::Bit(Question.Primary)|Intent.Risk|Question.Victims;
        if(Stage.Mode.bRisk && Question.Preparation() && !Story->Fact.bPlayerStrike &&
            Chains.ContainsByPredicate([&](const FChain& Previous)
            {
                return Previous.Id!=Story->Id && Previous.Fact.Kind==EFact::Cancel &&
                    Previous.Fact.Source==Story->Fact.Source && Frame.Time-Previous.Fact.At<=3. &&
                    Previous.bReadLaunch && FVector::Dist2D(Previous.End,Story->End)<650.;
            }))Intent.Level=1;
        if(Stage.Mode.bRisk && Question.Impact() && Question.Victims &&
            !(Story->ResultSubjects(CurrentVictims(Question.ProofId,Question.Victims))&~Story->Observed))Intent.Level=1;
        if(Question.Flight() && Story->bSawRelease && Story->Confirmed)Intent.Order=EOrder::Open;
    }
    else if(Question.bRescue && Story)
    {
        Intent.Change=EChange::Rescue;
        if(Stage.Mode.bAid)
        {
            const bool bWorking=Question.Stage==EFact::Drag || Question.Stage==EFact::Aid;
            const auto& Helper=Units[Question.Primary];
            const bool bThreat=Helper.LastHit>=Story->Started && Frame.Time-Helper.LastHit<=1.25;
            const bool bReturn=Question.Stage==EFact::Revive && Story->bHadFocus;
            Intent.Level=bThreat || bReturn?3:!bWorking || Story->Explained>=0. ||
                (Frame.Time-Stage.LastAid<4.5 && !bCurrent)?1:2;
            Intent.bKnown=Story->Explained>=0.;
        }
    }
    else if(Question.bLastMan)
    {
        Intent.Change=EChange::Last;
        Intent.Level=bSeen?1:4;
    }
    else if(bRealResult)
    {
        Intent.Change=EChange::Consequence;
        Intent.Level=Learned && Learned->AnsweredHit(Question)?1:Question.Event==EEvent::Turn?4:
            Question.Fallen || SameLine(Question)?3:2;
        if(!Question.Fallen && !Question.bReply && Intent.Level==2 && Units.IsValidIndex(Question.Near()) &&
            Live.bValid && !Live.Question.bContext && !(Pair&Stage.Readable))
        {
            const auto& Recipient=Units[Question.Near()];
            const bool bChangedPosture=Recipient.Pressure.Pinned(Frame.Time) ||
                Recipient.Action==ECombatAction::Retreat || Recipient.Action==ECombatAction::Scatter;
            if(!bChangedPosture && Recipient.Health>40.f && !(Stage.Contested&Pair))Intent.Level=1;
        }
    }
    else if(!Intent.bTableau)
    {
        Intent.Change=Question.bMoving?EChange::Advance:EChange::Exchange;
        if(Intent.bInPlace)Intent.Order=EOrder::Watch;
        Intent.Level=Question.Event==EEvent::Aim?1:Question.bReply || Question.Debt?3:2;
        if(Question.Event==EEvent::Duel && FVector::Dist2D(Question.Origin,Question.Destination)<5000.)
            Intent.Level=3;
        if(Question.Event==EEvent::Fire && (Stage.Contested&FCombatWitness::Bit(Question.Secondary)))
            Intent.Level=3;
        if(Question.bMoving && Units.IsValidIndex(Question.Primary))
        {
            const auto& Runner=Units[Question.Primary];
            const int32 Source=Runner.LastIncomingFrom;
            if(Units.IsValidIndex(Source) && Units[Source].Active() && Frame.Time-Runner.LastIncoming<=1.4 &&
                Tracks[Source].Shot.VisualFire() && Tracks[Source].Shot.Target==Runner.Id &&
                Frame.Time-Tracks[Source].Shot.At<=1.4)
            {
                Question.Secondary=Source;
                Question.Destination=Units[Source].Foot;
                Intent.Group=FCombatWitness::Bit(Question.Primary)|FCombatWitness::Bit(Source);
                Intent.Change=EChange::Incoming;
                Question.ProofId=Tracks[Source].Shot.Serial;
                Intent.Level=3;
            }
        }
        if(bSeen && !bCurrent && !Question.bReply && !Question.Debt && !Intent.bInPlace)Intent.Level=1;
    }
    if(!Question.bPayload && !Question.bRescue && !Question.bContext && !Question.Victims &&
        Stage.Thread.Watches(Intent.Group,Frame.Time) && Intent.Level>=2)
        Intent.Level=FMath::Max(3,Intent.Level);
    if(Stage.Mode.bEcho && Intent.Level>=2 && Units.IsValidIndex(Question.Near()) && !Question.bContext)
    {
        const auto& Person=Units[Question.Near()];
        for(const auto& Cue:Stage.Echoes)
        {
            if(Cue.Subject==Question.Id || Cue.Change==Intent.Change || Frame.Time-Cue.At<3.)continue;
            const bool bShared=bool(Cue.Actors&Intent.Group&Stage.Readable);
            const bool bLandmark=Cue.Slot>=0 && Cue.Slot==Person.Position.Slot &&
                FVector::Dist2D(Person.Foot,Cue.Place)<285.;
            if(!bLandmark && !bShared)continue;
            Intent.bEcho=true;
            Intent.Order=bLandmark?EOrder::Compare:EOrder::Pass;
            break;
        }
    }
    if(bRealResult)Intent.Order=EOrder::Answer;
    else if(Intent.Order==EOrder::Stay && !Question.bRescue && !Intent.bTableau)
    {
        const bool bHere=bool(Stage.Readable&FCombatWitness::Bit(Question.Near()));
        const bool bThere=bool(Stage.Readable&FCombatWitness::Bit(Question.Secondary));
        if(Question.bContext)Intent.Order=EOrder::Open;
        else if(Question.bMoving && bThere)Intent.Order=EOrder::Watch;
        else if(Question.Secondary>=0 && (!bThere || bHere))Intent.Order=bHere?EOrder::Pass:EOrder::Open;
    }
    Intent.bHot=Intent.Level>=4 || (Intent.Level>=3 && (Question.Fallen || Question.bReply));
}

void FStudio::StageIssues(const FFrame& Frame,TArray<FQuestion>& Issues) const
{
    const auto& Units=Frame.Battle.View().Units;
    for(const auto& Edge:Stage.Relations)
    {
        const bool bCurrent=Edge.Id==Live.Question.Id;
        if(!Units.IsValidIndex(Edge.First) || !Units[Edge.First].Active() || Frame.Time>Edge.Until ||
            (Edge.Second>=0 && (!Units.IsValidIndex(Edge.Second) || !Units[Edge.Second].Active())))continue;
        if(!bCurrent && Stage.Already(Edge.Id))continue;
        if(!bCurrent && Edge.Kind==EChange::Pause && Units[Edge.First].Action!=ECombatAction::Reload)continue;
        if(Edge.Kind==EChange::Replace && Units[Edge.First].Position.Slot!=Edge.Slot)continue;
        if(Edge.Kind==EChange::Pressure && (!Tracks[Edge.Second].Shot.VisualFire() ||
            Tracks[Edge.Second].Shot.Target!=Edge.First))continue;
        FQuestion Topic;
        Topic.Id=Edge.Id;
        Topic.ProofId=Edge.Evidence?Edge.Evidence:Edge.Id;
        Topic.Primary=Edge.First;
        Topic.Secondary=Edge.Second;
        const bool bReversible=Edge.Second>=0 && Edge.Kind!=EChange::Exposure && Edge.Kind!=EChange::Pressure &&
            Edge.Kind!=EChange::Pause && Edge.Kind!=EChange::Replace;
        const bool bSecondKnown=bool(Stage.Readable&FCombatWitness::Bit(Edge.Second));
        const int32 Lead=bCurrent && Stage.Read.bPassed && Stage.Transferred!=Edge.Id?
            Stage.Blocking.To:Live.Question.Primary;
        if(bReversible && (bCurrent?Lead==Edge.Second:bSecondKnown &&
            !(Stage.Readable&FCombatWitness::Bit(Edge.First))))Swap(Topic.Primary,Topic.Secondary);
        Topic.Origin=Units[Topic.Primary].Foot;
        Topic.Destination=Topic.Secondary>=0?Units[Topic.Secondary].Foot:Units[Topic.Primary].AimPoint;
        Topic.At=Edge.Updated;
        Topic.Event=Edge.bThreat?EEvent::Break:EEvent::Cross;
        Topic.bMoving=Tracks[Topic.Primary].bLeaving;
        Topic.Wanted=Actor|(Edge.Kind==EChange::Pressure?uint32(Relation):0u);
        Topic.Optional=Action|Landmark|(Edge.Second>=0?uint32(Relation):0u);
        auto& Intent=Topic.Intent;
        Intent.bTableau=true;
        Intent.Group=Edge.Group;
        Intent.Change=Edge.Kind;
        Intent.Level=Edge.bThreat?3:2;
        if(Edge.Kind==EChange::Replace)
        {
            const auto* Map=Frame.Battle.SpectatorRoutes();
            if(!Map || !Map->Cover.IsValidIndex(Edge.Slot) || !Stage.Mode.bEcho ||
                !Stage.Echoes.ContainsByPredicate([&](const FViewerMark& Cue)
                    {return Cue.Slot==Edge.Slot && Cue.Subject==Edge.Evidence && Cue.Focus!=Edge.First;}))continue;
            const auto& Shelter=Map->Cover[Edge.Slot];
            Intent.bSite=Intent.bEcho=true;
            Intent.Site=Shelter.Foot+FVector(0,0,78.);
            Intent.Normal=Shelter.Normal;
            Topic.Wanted|=Landmark;
        }
        if(Edge.Kind==EChange::Exposure)
        {
            const auto* Cause=Facts.FindByPredicate([&](const FCombatWitness& Fact){return Fact.Serial==Edge.Evidence;});
            if(!Cause || !Cause->Change.Bounds.IsValid)continue;
            const auto& Change=Cause->Change;
            Intent.bSite=true;
            Intent.Site=Change.Openings?Change.Aperture:Change.Bounds.GetClosestPointTo(Topic.Origin+FVector(0,0,95.));
            Intent.Normal=Change.Normal;
            if(FVector::Dist2D(Topic.Origin,Intent.Site)>2050.)continue;
            Topic.Wanted|=Landmark;
            Topic.Due=Edge.Until;
        }
        if(Intent.bSite)Topic.Destination=Intent.Site;
        Intent.Order=Edge.Kind==EChange::Pause?EOrder::Stay:Edge.Kind==EChange::Replace?EOrder::Compare:
            Edge.Kind==EChange::Divide?EOrder::Watch:Edge.Kind==EChange::Counterflow?EOrder::Pass:EOrder::Open;
        Judge(Frame,Topic);
        if(bCurrent && (Stage.Read.bPassed || Stage.Transferred==Edge.Id))Intent.Order=EOrder::Stay;
        Issues.Add(Topic);
    }
}

void FStudio::Stabilize(const FFrame& Frame,TArray<FQuestion>& Issues)
{
    const auto& Units=Frame.Battle.View().Units;
    const auto& Before=Live.Question;
    if(!Live.bValid || Before.bPayload || Before.bRescue || Before.Outcome() || Before.bContext || Before.bRest)return;
    auto* Current=Issues.FindByPredicate([&](const FQuestion& Topic){return Topic.Id==Before.Id;});
    if(Current && Before.Primary==Current->Primary && Before.bMoving && !Before.Intent.bTableau)
    {
        const bool bSame=Current->Secondary==Before.Secondary;
        if(bSame)Stage.Cast={};
        else if(Route.Moving() || Frame.Time-Stage.Started<.8 ||
            !Stage.Cast.Confirm(Current->Secondary,Stage.SampleAt))
        {
            Current->Secondary=Before.Secondary;
            Current->Destination=Before.Destination;
            Current->Intent=Before.Intent;
            Current->ProofId=Before.ProofId;
            if(Units.IsValidIndex(Before.Secondary))Current->Destination=Units[Before.Secondary].Foot;
            if(Current->Intent.Change==EChange::Incoming && (!Units.IsValidIndex(Before.Secondary) ||
                !Units[Before.Secondary].Active() || Frame.Time-Tracks[Before.Secondary].Shot.At>1.4 ||
                Tracks[Before.Secondary].Shot.Target!=Current->Primary || !Tracks[Before.Secondary].Shot.VisualFire()))
            {
                Current->Intent.Change=EChange::Advance;
                Current->Intent.Level=2;
                Current->ProofId=Current->Id;
            }
        }
    }
    if(!Current && Route.Staged() && Route.Moving() && Units.IsValidIndex(Before.Near()) &&
        (Stage.Visible&(FCombatWitness::Bit(Route.Blocking.From)|FCombatWitness::Bit(Route.Blocking.To))))
    {
        auto Keep=Before;
        Keep.Intent.Change=EChange::Continuity;
        Keep.Intent.Level=1;
        Keep.Intent.bTableau=true;
        Keep.Intent.bHot=false;
        Keep.Wanted=Actor;
        Keep.Optional=Relation;
        Keep.Origin=Units[Before.Primary].Foot;
        if(Units.IsValidIndex(Before.Secondary))Keep.Destination=Units[Before.Secondary].Foot;
        Issues.Add(Keep);
    }
}

int32 FStudio::ContinueWith(const FFrame& Frame) const
{
    const auto& Units=Frame.Battle.View().Units;
    const auto& Before=Live.Question;
    int32 Winner=INDEX_NONE;
    double Best=-1.;
    for(const auto& Unit:Units)
    {
        const uint32 Bit=FCombatWitness::Bit(Unit.Id);
        if(!Unit.Active() || !(Stage.Readable&Bit))continue;
        const auto ReadNow=Person(Frame,Frame.View,Unit.Id,false,false);
        if(!ReadNow.bPresent || ReadNow.Size<.055 || ReadNow.Margin<.085)continue;
        const auto& Track=Tracks[Unit.Id];
        if(Track.bLeaving)
        {
            const FVector Next=Body(Unit)+Track.Speed*.35;
            if(!Project(Frame.View,Eye(Frame.View),Next,Frame.Aspect).Inside(.08,.08,.92,.89) ||
                !Clear(Frame,Frame.View,Next))continue;
        }
        const bool bPassed=Stage.Read.bPassed && Unit.Id==Stage.Blocking.To;
        const bool bInScene=Before.Includes(Unit.Id) || bool(Before.Intent.Group&Bit);
        const bool bAction=Unit.Firing() || Unit.Throwing() || Track.bLeaving || Unit.Action==ECombatAction::Reload;
        const double Value=2.*int32(bPassed)+.75*int32(bInScene)+.46*int32(bAction)+
            FMath::Min(.45,ReadNow.Size)+ReadNow.Margin+.25*int32(Unit.Id==Before.Near());
        if(Value>Best){Best=Value;Winner=Unit.Id;}
    }
    return Winner;
}

bool FStudio::HoldsExit(const FFrame& Frame,const FPose& View,int32 Id) const
{
    if(!Frame.Battle.View().Units.IsValidIndex(Id))return false;
    const auto& Unit=Frame.Battle.View().Units[Id];
    const auto& Track=Tracks[Id];
    if(!Unit.Active() || (Track.bLeaving && Track.Reverse>0.))return false;
    const auto Lens=Eye(View);
    for(double Lead:{.40,.75,1.15,1.55})
    {
        const auto Offset=Track.PathOffset(Unit,Lead);
        const auto Target=Track.Marks[1]+Offset;
        const auto Framed=Project(View,Lens,Target,Frame.Aspect);
        if(!Framed.Inside(.11,.125,.89,.84) || !Clear(Frame,View,Target,0,Lead) ||
            SmokeBlocks(Frame.Battle.View().Smoke,Lens,Target,Frame.Time+Lead))return false;
        const FVector Low=Unit.Foot+Offset+FVector(0,0,78.);
        if(!Project(View,Lens,Low,Frame.Aspect).Inside(.09,.08,.91,.92) ||
            !Clear(Frame,View,Low,0,Lead))return false;
    }
    return true;
}

bool FStudio::KeepsFrame(const FFrame& Frame,const FQuestion& Question,const FPose& View) const
{
    const auto& Units=Frame.Battle.View().Units;
    const int32 First=Question.Near();
    if(!Units.IsValidIndex(First))return false;
    const auto ClearAt=[&](int32 Id,double Lead)
    {
        if(!Units.IsValidIndex(Id) || !Units[Id].Active())return false;
        const FVector Future=Body(Units[Id])+Tracks[Id].Speed*Lead;
        const auto Spot=Project(View,Eye(View),Future,Frame.Aspect);
        return Spot.Inside(.105,.10,.895,.87) && Clear(Frame,View,Future);
    };
    if(!ClearAt(First,.24))return false;
    if(Question.Secondary>=0 && Question.Secondary!=First && ClearAt(Question.Secondary,.40) &&
        ClearAt(Question.Secondary,.65) && Person(Frame,View,Question.Secondary,true,false).Size>=.065)
        return true;
    const auto Facing=View.Look.Vector().GetSafeNormal2D();
    return ClearAt(First,.65) && (!Tracks[First].bLeaving || FVector::DotProduct(Facing,Tracks[First].TravelAxis)>.55);
}
}
