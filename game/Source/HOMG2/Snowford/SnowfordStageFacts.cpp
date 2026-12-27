#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"

namespace SnowfordLens
{
FStageMode FStageMode::Options(bool bRehearsal)
{
    const auto Flag=[](const TCHAR* Key){return FParse::Param(FCommandLine::Get(),Key);};
    FStageMode Mode;
    if(!bRehearsal && (Flag(TEXT("SnowfordDirectorV1")) || Flag(TEXT("SnowfordStageShadow")) ||
        Flag(TEXT("SnowfordDirectorShadow"))))return Mode;
    Mode.bStories=!Flag(TEXT("SnowfordStageMotionOnly"));
    Mode.bMotion=!Flag(TEXT("SnowfordStageStoriesOnly"));
    Mode.bRisk=Mode.bStories && !Flag(TEXT("SnowfordStageNoRisk"));
    Mode.bAid=Mode.bStories && !Flag(TEXT("SnowfordStageNoAid"));
    Mode.bEcho=Mode.bStories && !Flag(TEXT("SnowfordStageNoEcho"));
    Mode.bArc=Mode.bMotion && !Flag(TEXT("SnowfordStageNoArc"));
    Mode.bPan=Mode.bMotion && !Flag(TEXT("SnowfordStageNoPan"));
    Mode.bPassage=Mode.bMotion && !Flag(TEXT("SnowfordStageNoPassage"));
    Mode.bDepth=Mode.bMotion && !Flag(TEXT("SnowfordStageNoDepth"));
    return Mode;
}

void FStaging::ResetView()
{
    Reservation={};
    Opening={};
    Read={};
    Blocking={};
    Cast={};
    Thread={};
    Contested=0;
    LastAngle=0;
    AngleAt=-100.;
    LastIssue=EChange::None;
    Load=0.;
    LastShift=-100.;
    LastDepth=-100.;
    bReference=false;
    Echoes.Reset();
    Used.Reset();
    Forms.Reset();
    Visible=Readable=0;
    OnAir=RunnerUp=Episode=Transferred=0;
    Started=LastEvent=PassedAt=LastAid=-100.;
    Place=INDEX_NONE;
    bGeometryRisk=false;
}

void FStaging::Remember(uint64 Id)
{
    if(!Id || Already(Id))return;
    if(Used.Num()>=40)Used.RemoveAt(0,1,EAllowShrinking::No);
    Used.Add(Id);
}

void FChain::Assess(uint32 Candidates,uint32 AtRisk,double Time)
{
    if(Time-LastRisk<.0999 && Preparing())return;
    Possible=Candidates;
    Confirmed=Flying()?AtRisk:Time-LastRisk<=.26?Exposed&AtRisk:0u;
    Exposed=AtRisk;
    LastRisk=Time;
}

int32 FChain::Scope(uint32 Familiar) const
{
    if(Impact())return FMath::CountBits(Fact.Fallen)>1?4:Fact.Fallen || Fact.Affected?3:1;
    if(!Active() || bTelemetryGap)return 1;
    if(!Confirmed)return Fact.bPlayerStrike?2:1;
    return FMath::CountBits(Confirmed)>1 || (Confirmed&Familiar)?3:2;
}

void FChain::ObserveHelp(bool bPair,bool bHelping,double Time,double Step)
{
    Together=bPair?Together+Step:0.;
    Helping=bPair && bHelping?Helping+Step:0.;
    if(Explained<0. && Together>=.45-1.e-5 && Helping>=.25-1.e-5)Explained=Time;
}

void FStudio::StageRisk(const ACombatBattleSimulation& Battle)
{
    const auto* Map=Battle.SpectatorRoutes();
    const double Time=Battle.Time;
    FReservation Next;
    int32 Best=0;
    for(auto& Story:Chains)
    {
        if(!Map || Story.bRescue || !Story.Active() || !Battle.Units.IsValidIndex(Story.Fact.Source))continue;
        const auto& Source=Battle.Units[Story.Fact.Source];
        if(Story.Preparing() && (!Source.Active() || !Source.Throwing() ||
            Source.Pending.StoryStamp!=Story.Fact.Stamp || Source.Pending.Kind!=Story.Fact.Payload))continue;
        if(Story.ForecastAt>Story.LastRisk && Story.ForecastAt>=0.)
        {
            const double Radius=FCombatThrow::DamageRadiusFor(Story.Fact.Payload);
            const double Lead=FMath::Clamp(Story.Fact.Arrival-Time,0.,.65);
            uint32 Possible=0,Exposed=0;
            for(const auto& Person:Battle.Units)
            {
                if(!Person.Active() || Person.Team==Source.Team)continue;
                const uint32 Bit=FCombatWitness::Bit(Person.Id);
                const auto& Track=Tracks[Person.Id];
                FVector NextFoot=Person.Foot;
                if(Track.bLeaving && Track.Reverse==0.)
                {
                    const FVector Advance=Track.Speed*Lead;
                    if(Map->CanPass(Person.Foot,Person.Foot+Advance))NextFoot+=Advance;
                }
                const FVector Nearest=NextFoot.Equals(Person.Foot,.01)?Person.Foot:
                    FMath::ClosestPointOnSegment(Story.End,Person.Foot,NextFoot);
                if(FVector::Dist2D(Nearest,Story.End)>Radius*1.12)continue;
                Possible|=Bit;
                if(FVector::Dist(Nearest,Story.End)>=Radius || FMath::Abs(Nearest.Z-Story.End.Z)>230.)continue;
                if(Map->Sees(Story.End+FVector(0,0,22.),Nearest+FVector(0,0,Person.HeadHeight()*.62)))Exposed|=Bit;
            }
            const uint32 Former=Story.Confirmed;
            Story.Assess(Possible,Exposed,Story.ForecastAt);
            bChanged|=Former!=Story.Confirmed;
        }
        if(!Story.Preparing() || Time>Story.Fact.Release+.12 || Story.Fact.Release-Time>1.2 ||
            Story.Scope(Stage.Readable)<3)continue;
        for(const auto& Person:Battle.Units)
        {
            const uint32 Bit=FCombatWitness::Bit(Person.Id);
            if(!(Story.Confirmed&Bit) || !Person.Active())continue;
            const int32 Value=1+4*int32(bool(Bit&Stage.Readable))+2*int32(Story.Fact.bPlayerStrike)+
                int32(Story.Id==Stage.Reservation.Id && Stage.Reservation.Receiver==Person.Id);
            if(Value>Best)
            {
                Best=Value;
                Next={Story.Id,Person.Id,Story.Fact.Release+.12};
            }
        }
    }
    Stage.Reservation=Next;
}

bool FStudio::ReserveFor(const FQuestion& Question) const
{
    if(!Stage.Mode.bStories || !Stage.Mode.bRisk)return bPrepared;
    return Stage.Reservation.Held(LastTime) && Stage.Reservation.Id==Question.Id &&
        !!(Question.Intent.Risk&FCombatWitness::Bit(Stage.Reservation.Receiver));
}

EChange FRelationDelta::Movement(const FVector& Separation,const FVector& Earlier,const FVector& FirstMove,
    const FVector& SecondMove,bool bAlly)
{
    const double Now=Separation.Size2D(),Then=Earlier.Size2D();
    if(Now>1650. || FMath::Abs(Separation.Z)>175. || FMath::Max(FirstMove.Size2D(),SecondMove.Size2D())<85.)
        return EChange::None;
    if(Now<720. && FirstMove.Size2D()>65. && SecondMove.Size2D()>65. &&
        FVector::DotProduct(FirstMove.GetSafeNormal2D(),SecondMove.GetSafeNormal2D())<-.56)
        return EChange::Counterflow;
    if(Then-Now>=140. && Now<950.)return EChange::Approach;
    if(bAlly && Now-Then>=135. && Then<570.)return EChange::Divide;
    return EChange::None;
}

void FStudio::StageGeometry(const FCombatWitness& Fact)
{
    const auto& Change=Fact.Change;
    if(!Change.Bounds.IsValid)return;
    Stage.Geometry=Fact.Serial;
    const FBox Region=Change.Bounds.ExpandBy(120.);
    if(Stage.bReference && Region.IsInsideOrOnXY(Stage.Reference))Stage.bReference=false;
    Locations.RemoveAll([&](const FLocation& Item){return Region.IsInsideOrOnXY(Item.Foot);});
    Stage.Echoes.RemoveAll([&](const FViewerMark& Item){return Region.IsInsideOrOnXY(Item.Place);});
    Stage.Relations.RemoveAll([&](const FRelationDelta& Edge)
    {
        if(Edge.Kind==EChange::Exposure)
        {
            const auto* Previous=Facts.FindByPredicate([&](const FCombatWitness& Past){return Past.Serial==Edge.Evidence;});
            return !Previous || Region.Intersect(Previous->Change.Bounds);
        }
        return Edge.Kind==EChange::Replace && !Stage.Echoes.ContainsByPredicate([&](const FViewerMark& Cue)
        {return Cue.Slot==Edge.Slot;});
    });
    Cache.Reset();
    if(Route.Moving())
    {
        const auto EyeNow=Eye(PoseAt(Route,Route.Elapsed));
        Stage.bGeometryRisk|=Region.ExpandBy(Route.Distance*100.).IsInsideOrOnXY(EyeNow);
    }
    NextCheck=-100.;
}

void FStudio::UpdateStage(const ACombatBattleSimulation& Battle)
{
    const double Time=Battle.Time;
    const auto& Units=Battle.Units;
    const auto* Map=Battle.SpectatorRoutes();
    auto& Relations=Stage.Relations;
    Relations.RemoveAll([&](const FRelationDelta& Edge)
    {
        return Time>Edge.Until || !Units.IsValidIndex(Edge.First) || !Units[Edge.First].Active() ||
            (Units.IsValidIndex(Edge.Second) && !Units[Edge.Second].Active());
    });
    Stage.Echoes.RemoveAll([&](const FViewerMark& Marked){return Time-Marked.At>45.;});
    if(Time-Stage.SampleAt<.0999 || !Map)return;
    Stage.SampleAt=Time;
    Stage.Contested=0;
    auto& Recent=Stage.Recent;
    Recent.RemoveAll([Time](const FSceneSample& Item){return Time-Item.Time>.80;});
    FSceneSample Now;
    Now.Time=Time;
    for(const auto& Unit:Units)
    {
        Now.Foot[Unit.Id]=Unit.Foot;
        if(!Unit.Active())continue;
        Now.Active|=FCombatWitness::Bit(Unit.Id);
        if(Tracks[Unit.Id].bLeaving && !Unit.Exposing() && Unit.Action!=ECombatAction::Retract)
            Now.Moving|=FCombatWitness::Bit(Unit.Id);
        const int32 Slot=Unit.Position.Slot;
        if(Map->Cover.IsValidIndex(Slot) && FVector::Dist2D(Map->Cover[Slot].Foot,Unit.Foot)<=185.)
        {
            Stage.LastSlot[Unit.Id]=Slot;
            Stage.Vacated[Unit.Id]=Time;
        }
    }
    const auto Add=[&](EChange Kind,int32 First,int32 Second,uint32 Group,uint64 Evidence,
        double Before,double After,bool bDanger,int32 Slot=INDEX_NONE)
    {
        if(Kind==EChange::None)return;
        const uint32 Pair=FCombatWitness::Bit(First)|FCombatWitness::Bit(Second);
        auto* Found=Relations.FindByPredicate([&](const FRelationDelta& Edge)
        {
            return Edge.Kind==Kind && (FCombatWitness::Bit(Edge.First)|FCombatWitness::Bit(Edge.Second))==Pair &&
                ((Kind!=EChange::Pause && Kind!=EChange::Replace && Kind!=EChange::Pressure) || Edge.First==First) &&
                (Kind!=EChange::Exposure || Evidence==Edge.Evidence);
        });
        const double Life=Kind==EChange::Exposure?2.4:Kind==EChange::Replace?2.:Kind==EChange::Pause?.85:1.15;
        if(Found)
        {
            Found->Until=Time+Life;
            Found->Updated=Time;
            Found->Evidence=Evidence;
            Found->Group=Group;
            Found->After=After;
            Found->bThreat=bDanger;
            return;
        }
        const uint64 Id=NextSynthetic++;
        Relations.Add({Kind,First,Second,Slot,Id,Evidence,Group,Time,Time+Life,Before,After,Time,bDanger});
        if(bTraceEnabled)
            UE_LOG(LogTemp,Display,TEXT("SnowfordDirector stage_delta round=%u shadow=%d t=%.4f uid=%llu kind=%s first=%d second=%d group=%u slot=%d before=%.2f after=%.2f proof=%llu geometry=%llu"),
                Round,int32(bRehearsal),Time,Id,Changes[int32(Kind)].Key,First,Second,Group,Slot,Before,After,Evidence,Stage.Geometry);
    };
    for(const auto& Unit:Units)
    {
        if(!Unit.Active())continue;
        const int32 First=Unit.Id;
        const uint32 Bit=FCombatWitness::Bit(First);
        if(Stage.Mode.bEcho && Map->Cover.IsValidIndex(Unit.Position.Slot) && Time-Stage.Vacated[First]<.01)
        {
            for(const auto& Marked:Stage.Echoes)
            {
                if(Marked.Slot!=Unit.Position.Slot || Marked.Focus==First || Time-Marked.At<.80 ||
                    !Units.IsValidIndex(Marked.Focus) || !(Marked.Actors&FCombatWitness::Bit(Marked.Focus)) ||
                    FVector::Dist2D(Marked.Place,Unit.Foot)>285. ||
                    (Stage.LastSlot[Marked.Focus]==Marked.Slot && Time-Stage.Vacated[Marked.Focus]<=.20))continue;
                const auto& Departed=Units[Marked.Focus];
                if(FVector::Dist2D(Departed.Foot,Unit.Foot)<245.)continue;
                Add(EChange::Replace,First,INDEX_NONE,Bit,Marked.Subject,Time-Marked.At,
                    FVector::Dist2D(Departed.Foot,Unit.Foot),Departed.Team!=Unit.Team,Marked.Slot);
            }
        }
        uint32 Directions=0;
        int32 LastShooter=INDEX_NONE;
        for(const auto& Other:Units)
        {
            if(!Other.Active() || Other.Id==First)continue;
            const int32 Second=Other.Id;
            const uint32 Pair=Bit|FCombatWitness::Bit(Second);
            const bool bAlly=Unit.Team==Other.Team;
            const double Range=FVector::Dist2D(Unit.Foot,Other.Foot);
            const auto& Incoming=Tracks[Second].Shot;
            const auto& Outgoing=Tracks[First].Shot;
            const bool bThreat=!bAlly && Incoming.VisualFire() && Incoming.Target==First && Time-Incoming.At<1.35;
            if(bThreat && (Unit.Health<=40.f || (Time-Unit.LastHit<1.7 && (Unit.Pressure.Pinned(Time) ||
                (Outgoing.VisualFire() && Outgoing.Target==Second && Time-Outgoing.At<1.7)))))
                Stage.Contested|=Bit;
            if(bThreat)
            {
                if(LastShooter>=0 && FVector::DotProduct((Other.Foot-Unit.Foot).GetSafeNormal2D(),
                    (Units[LastShooter].Foot-Unit.Foot).GetSafeNormal2D())<.866)
                    Add(EChange::Pressure,First,Second,Directions|Pair,Incoming.Serial,0.,Range,true);
                LastShooter=Second;
                Directions|=FCombatWitness::Bit(Second);
            }
            const auto& PriorAim=Tracks[First].LastVisual;
            if(!bAlly && Unit.Action==ECombatAction::Reload && Range<=4600. &&
                ((Outgoing.Target==Second && PriorAim.Target==Second && PriorAim.VisualFire() && Time-PriorAim.At<3.) || bThreat))
                Add(EChange::Pause,First,Second,Pair,bThreat?Incoming.Serial:PriorAim.Serial,0.,Range,true);
            if(Second<=First || Recent.IsEmpty() || Time-Recent[0].Time<.48 || Range>1650. ||
                !(Now.Moving&Pair) || (Recent[0].Active&Pair)!=Pair)continue;
            const auto& Past=Recent[0];
            const auto Previous=Past.Foot[First]-Past.Foot[Second];
            const auto Delta=FRelationDelta::Movement(Unit.Foot-Other.Foot,Previous,
                Unit.Foot-Past.Foot[First],Other.Foot-Past.Foot[Second],bAlly);
            if(Delta==EChange::None)continue;
            const bool bContested=!bAlly && Battle.SpectatorCanSee(Body(Unit),Body(Other));
            if(!bAlly && !bContested)continue;
            const bool bLead=bool(Now.Moving&Bit);
            Add(Delta,bLead?First:Second,bLead?Second:First,Pair,0,Previous.Size2D(),Range,bContested);
        }
    }
    for(const auto& Fact:Facts)
    {
        if(Time-Fact.At>.12 || !Fact.Change.Bounds.IsValid)continue;
        const uint32 Loss=Fact.Change.LostCover|Fact.Change.LostRoute;
        for(const auto& Person:Units)
        {
            if(!(FCombatWitness::Bit(Person.Id)&Loss) || !Person.Active())continue;
            Add(EChange::Exposure,Person.Id,INDEX_NONE,Loss,Fact.Serial,
                Fact.Change.LostCover,Fact.Change.LostRoute,true);
        }
    }
    Recent.Add(Now);
}
}
