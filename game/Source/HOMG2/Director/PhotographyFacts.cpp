#include "Director/Photography.h"

namespace BattleLens
{
bool FChain::Matches(const FCombatWitness& Other) const
{
    if(Fact.Source!=Other.Source)return false;
    if(bRescue)return Other.Kind>=EFact::Rescue && Other.Target==Fact.Target && Active();
    return Other.Kind>=EFact::Prepare && Other.Kind<=EFact::Expired &&
        Fact.Stamp==Other.Stamp && Fact.Payload==Other.Payload;
}

bool FChain::Active() const
{
    return Preparing() || Flying() || (bRescue && Fact.Kind!=EFact::Revive && Fact.Kind!=EFact::Abort);
}

double FChain::Hold() const
{
    if(Fact.Kind==EFact::Cancel)return .55;
    if(Fact.Kind==EFact::Drop)return .70;
    if(Fact.Kind==EFact::Revive)return 1.20;
    if(Fact.Kind==EFact::Abort)return .75;
    if(!Impact())return 0.;
    return Fact.Fallen?1.70:Fact.Affected?1.30:.65;
}

double FChain::WindowLength(bool bStaging) const
{
    if(!Impact())return Hold();
    if(bStaging && (Fact.Fallen&~Observed))return ImpactReadLimit;
    return Hold()+(Fact.Affected && !Observed?.65:0.);
}

void FChain::Update(const FCombatWitness& Input)
{
    if(!Id)
    {
        Id=Input.Serial;
        Started=Input.At;
        bRescue=Input.Kind>=EFact::Rescue;
        bRocket=Input.Payload==ECombatPayload::RPG;
        bTelemetryGap=Input.Kind!=EFact::Rescue && Input.Kind!=EFact::Prepare;
    }
    Fact=Input;
    if(!bRescue)
    {
        if(Flying())
        {
            bReleased=true;
            ForecastAt=-1.;
            Window=FWindow::For(bRocket,Input.Release,Input.Arrival);
        }
        if(Fact.Kind==EFact::Cancel || Fact.Kind==EFact::Expired)Window={};
        if(!Impact())FirstEnd=Input.To;
        End=Input.To;
    }
}

uint32 FChain::ResultSubjects(uint32 Eligible) const
{
    const uint32 Down=Fact.Fallen&Eligible;
    return Down?Down:Fact.Affected&Eligible;
}

double FChain::ReadVictims(uint32 Visible,double Step,bool bDiscontinuity,uint32 Subjects)
{
    double Longest=0.;
    for(int32 VictimId=0;VictimId<FCombatRoster::Total;++VictimId)
    {
        const uint32 Bit=FCombatWitness::Bit(VictimId);
        auto& Timer=VictimRead[VictimId];
        Timer=(Visible&Fact.Affected&Bit)?(bDiscontinuity?0.:Timer)+FMath::Clamp(Step,0.,.0834):0.;
        if(Timer>=.40-1.e-5)Observed|=Bit;
        if(Subjects&Bit)Longest=FMath::Max(Longest,Timer);
    }
    return Longest;
}

void FTrack::Follow(const FCombatFighter& Soldier,double Step,bool bStreet,double Time)
{
    const FVector Position=Soldier.Foot;
    if(!bSet || !Soldier.Active())
    {
        Root=Position;
        Speed=TravelAxis=FVector::ZeroVector;
        Fast=Slow=Reverse=0.;
        bLeaving=false;
        bSet=Soldier.Active();
        bRoad=bStreet;
        bPassed=false;
        BoundaryAt=-100.;
        return;
    }
    const FVector Raw(Soldier.Move.X,Soldier.Move.Y,0.);
    Speed=FMath::Lerp(Speed,Raw,1.-FMath::Exp(-Step/.24));
    const bool bPeek=Soldier.Action==ECombatAction::Peek || Soldier.Action==ECombatAction::Retract;
    const double SpeedNow=Raw.Size();
    Fast=SpeedNow>135. && !bPeek?Fast+Step:0.;
    Slow=SpeedNow<55. || bPeek?Slow+Step:0.;
    if(Slow>=.35)
    {
        bLeaving=false;
        Root=Position;
        TravelAxis=FVector::ZeroVector;
    }
    if(!bLeaving && Fast>=.32 && FVector::Dist2D(Position,Root)>=85.)
    {
        bLeaving=true;
        TravelAxis=Speed.GetSafeNormal2D();
    }
    const bool bTurning=bLeaving && FVector::DotProduct(Raw,TravelAxis)<-55.;
    if(bTurning && Reverse==0.)Root=Position;
    Reverse=bTurning?Reverse+Step:0.;
    if(Reverse>=.45 && FVector::Dist2D(Position,Root)>85.)
    {
        TravelAxis=Speed.GetSafeNormal2D();
        Reverse=0.;
    }
    if(bRoad!=bStreet)
    {
        Border=Position;
        Across=Speed.GetSafeNormal2D();
        BoundaryAt=Time;
        bRoad=bStreet;
        bPassed=false;
    }
    if(!bPassed && Time-BoundaryAt>=.6 && Time-BoundaryAt<=2.5 &&
       FVector::DotProduct(Position-Border,Across)>=400.)
    {
        bPassed=true;
        PassedAt=Time;
    }
}

void FSeen::Observe(const FQuestion& Question,uint32 Bits,double Time,double Step,bool bReset)
{
    const int32 Far=Question.bReceiver?Question.Primary:Question.Secondary;
    const bool bNewAction=ActionId!=Question.Id || Subject!=Question.Near();
    if(bNewAction || Partner!=Far || Event!=Question.Event || (Question.Outcome() && Question.ProofId!=ProofId))
    {
        Learned=bNewAction?0u:Learned&(Actor|Landmark);
        ActionId=Question.Id;
        Subject=Question.Near();
        Partner=Far;
        Event=Question.Event;
        bReset=true;
    }
    ProofId=Question.ProofId;
    static constexpr double Thresholds[]={.20,.20,.30,.20,.40,.50,.35,.20};
    for(int32 Index=0;Index<UE_ARRAY_COUNT(Thresholds);++Index)
    {
        const uint32 Bit=1u<<Index;
        if(bReset || !(Bits&Bit))Seconds[Index]=0.;
        if(Bits&Bit)Seconds[Index]+=FMath::Clamp(Step,0.,.0834);
        if(Seconds[Index]+1.e-5>=Thresholds[Index])Learned|=Bit;
    }
    if(Bits)Last=Time;
}

FChain* FStudio::Chain(uint64 Id)
{
    return Chains.FindByPredicate([Id](const FChain& Story){return Story.Id==Id;});
}

const FChain* FStudio::Chain(uint64 Id) const
{
    return Chains.FindByPredicate([Id](const FChain& Story){return Story.Id==Id;});
}

const FSeen* FStudio::Memory(uint64 Id) const
{
    return Seen.FindByPredicate([Id](const FSeen& Entry){return Entry.ActionId==Id;});
}

void FStudio::Ingest(const FCombatWitness& Fact)
{
    if(!FCombatWitness::Bit(Fact.Source))return;
    Facts.Add(Fact);
    if(Stage.Mode.Enabled())
    {
        StageGeometry(Fact);
        if(bTraceEnabled)
            UE_LOG(LogTemp,Display,TEXT("SnowfordDirector stage_fact round=%u shadow=%d t=%.4f serial=%llu kind=%d source=%d target=%d sight=%d wall=%d player=%d affected=%u fallen=%u geometry=%llu cover=%u route=%u openings=%d collapsed=%d bounds=(%.1f,%.1f,%.1f,%.1f,%.1f,%.1f)"),
                Round,int32(bRehearsal),Fact.At,Fact.Serial,int32(Fact.Kind),Fact.Source,Fact.Target,int32(Fact.Sight),
                int32(Fact.bWallStopped),int32(Fact.bPlayerStrike),Fact.Affected,Fact.Fallen,Stage.Geometry,Fact.Change.LostCover,
                Fact.Change.LostRoute,Fact.Change.Openings,Fact.Change.Collapsed,Fact.Change.Bounds.Min.X,Fact.Change.Bounds.Min.Y,
                Fact.Change.Bounds.Min.Z,Fact.Change.Bounds.Max.X,Fact.Change.Bounds.Max.Y,Fact.Change.Bounds.Max.Z);
    }
    if(Fact.Kind==EFact::Shot)
    {
        auto& Shooter=Tracks[Fact.Source];
        if(Fact.VisualFire())Shooter.LastVisual=Fact;
        const bool bChange=Shooter.Shot.Target!=Fact.Target || Fact.At-Shooter.Shot.At>1.95f ||
            (Stage.Mode.bStories && Shooter.Shot.VisualFire()!=Fact.VisualFire());
        if(bChange)Shooter.Volley=Fact.Serial;
        Shooter.Shot=Fact;
        bChanged|=bChange || Fact.Affected!=0;
        return;
    }
    bChanged=true;
    FChain* Existing=Chains.FindByPredicate([&](const FChain& Story){return Story.Matches(Fact);});
    if(Fact.Kind==EFact::Prepare || Fact.Kind==EFact::Rescue)Existing=nullptr;
    if(!Existing)Existing=&Chains.AddDefaulted_GetRef();
    Existing->Update(Fact);
}

uint32 FStudio::CurrentVictims(uint64 ProofId,uint32 Affected) const
{
    for(int32 Index=Facts.Num()-1;Affected && Index>=0;--Index)
    {
        const auto& Later=Facts[Index];
        if(Later.Serial<=ProofId)break;
        if(Later.Kind==EFact::Shot || Later.Kind==EFact::Impact)Affected&=~Later.Affected;
        else if(Later.Kind==EFact::Revive)Affected&=~FCombatWitness::Bit(Later.Target);
    }
    return Affected;
}

void FStudio::UpdateForecast(const IDirectorObservation& Battle)
{
    bPrepared=false;
    for(auto& Story:Chains)
    {
        if(Story.Preparing())
        {
            if(Battle.View().Time>Story.Fact.Release+.12)
            {
                Story.Fact.Kind=EFact::Cancel;
                Story.Fact.At=Battle.View().Time;
                Story.bTelemetryGap=bChanged=true;
                Story.Window={};
            }
            else
            {
                bPrepared|=Story.Fact.Release-Battle.View().Time<=1.2;
                const auto& Shooter=Battle.View().Units[Story.Fact.Source];
                if(Shooter.Throwing() && Shooter.Pending.StoryStamp==Story.Fact.Stamp &&
                    Shooter.Pending.Kind==Story.Fact.Payload && Battle.View().Time-Story.ForecastAt>=.0999)
                {
                    Story.End=Battle.PreviewLanding(Shooter.Pending);
                    Story.FirstEnd=Story.End;
                    Story.ForecastAt=Battle.View().Time;
                }
            }
        }
        if(!Story.Flying())continue;
        const auto* Projectile=Battle.View().Projectiles.FindByPredicate([&](const FCombatThrow& LiveProjectile)
        {
            return LiveProjectile.Owner==Story.Fact.Source && LiveProjectile.StoryStamp==Story.Fact.Stamp &&
                LiveProjectile.Kind==Story.Fact.Payload;
        });
        if(!Projectile)
        {
            if(Battle.View().Time>Story.Fact.Arrival+.12)
            {
                Story.bTelemetryGap=bChanged=true;
                Story.Fact.Kind=EFact::Expired;
                Story.Fact.At=Battle.View().Time;
                Story.Window={};
            }
            continue;
        }
        Story.Position=Projectile->DisplayPoint(Battle.ProjectileAlpha());
        if(Story.ForecastAt<0. || Battle.View().Time-Story.ForecastAt>=.0999)
        {
            const FVector LandingPoint=Battle.PreviewLanding(*Projectile);
            if(Story.ForecastAt<0.)Story.FirstEnd=LandingPoint;
            Story.bDrifted|=FVector::Dist(Story.FirstEnd,LandingPoint)>240.;
            Story.End=LandingPoint;
            Story.ForecastAt=Battle.View().Time;
            const double Earliest=Story.bRocket?FMath::Min(double(Projectile->Arrival()),
                Projectile->Release+FVector::Dist(Projectile->Start,LandingPoint)/FCombatThrow::RocketSpeed):
                double(Projectile->Release+Projectile->Fuse);
            Story.Window=FWindow::For(Story.bRocket,Projectile->Release,Earliest);
        }
        if(!Story.bRocket && !Story.bCrossed)
        {
            const FVector Axis=(Story.End-Projectile->Start).GetSafeNormal2D();
            FHitResult Obstacle;
            const auto* Routes=Battle.SpectatorRoutes();
            const bool bWall=Routes && !Routes->Sees(Projectile->Start,Story.End+FVector(0,0,85.),&Obstacle);
            Story.bCrossed=!bWall || FVector::DotProduct(Story.Position-Obstacle.ImpactPoint,Axis)>0.;
        }
    }
}

void FStudio::RememberGap(const FDebt& Gap)
{
    if(!Gap.Id || Debts.ContainsByPredicate([&](const FDebt& Old){return Old.Id==Gap.Id;}))return;
    Debts.Add(Gap);
    Debts.Sort([](const FDebt& Left,const FDebt& Right)
    {
        return Left.Weight==Right.Weight?Left.At>Right.At:Left.Weight>Right.Weight;
    });
    if(Debts.Num()>3)
    {
        Debts.Pop(EAllowShrinking::No);
        ++Missed;
    }
    bChanged=true;
}

void FStudio::UpdateFronts(const IDirectorObservation& Battle)
{
    const double Time=Battle.View().Time;
    const auto* Routes=Battle.SpectatorRoutes();
    const double Step=LastTrend<0.?0.:FMath::Clamp(Time-LastTrend,0.,.25);
    LastTrend=Time;
    Debts.RemoveAll([&](const FDebt& Gap)
    {
        if(Time-Gap.At<=8.)return false;
        ++Missed;
        if(bTraceEnabled)UE_LOG(LogTemp,Display,TEXT("SnowfordDirector missed t=%.4f event_uid=%llu reason=front_expired"),Time,Gap.Id);
        return true;
    });
    uint32 Fallen[2]={},Local[2]={};
    FVector Focus[2]={FVector::ZeroVector,FVector::ZeroVector};
    uint64 Latest[2]={};
    double Stamp[2]={};
    for(int32 Index=Facts.Num()-1;Index>=0;--Index)
    {
        const auto& Fact=Facts[Index];
        if(Time-Fact.At>=1.6)break;
        if(!Fact.Fallen)continue;
        for(const auto& Unit:Battle.View().Units)
        {
            const uint32 Bit=FCombatWitness::Bit(Unit.Id);
            if(!(Fact.Fallen&Bit))continue;
            const int32 Team=Unit.Team;
            Fallen[Team]|=Bit;
            if(!Latest[Team])
            {
                Latest[Team]=Fact.Serial;
                Focus[Team]=Unit.Foot;
                Stamp[Team]=Fact.At;
            }
            if(FVector::Dist2D(Unit.Foot,Focus[Team])<=1800. || Fact.Serial==Latest[Team])Local[Team]|=Bit;
        }
    }
    const int32 Balance=Battle.CountActive(0)-Battle.CountActive(1);
    for(int32 Team=0;Team<2;++Team)
    {
        if(Latest[Team]>LastFallen[Team] && (FMath::CountBits(Local[Team])>=2 ||
            FMath::Abs(Balance-LastBalance)>=2))
        {
            LastFallen[Team]=Latest[Team];
            const uint32 People=FMath::CountBits(Local[Team])>=2?Local[Team]:Fallen[Team];
            RememberGap({Latest[Team],Stamp[Team],3,People,0,Focus[Team]});
        }
    }
    if(!Fallen[0] && !Fallen[1])LastBalance=Balance;
    struct FLine {uint32 Mask;FVector Centre;};
    TArray<FLine,TInlineAllocator<16>> Lines;
    for(const auto& Unit:Battle.View().Units)
    {
        auto& Track=Tracks[Unit.Id];
        const bool bStreet=Routes && Routes->Road(Unit.Foot);
        const bool bRunning=Track.bLeaving;
        Track.Follow(Unit,Step,bStreet,Time);
        if(Track.bLeaving && !bRunning)Track.Run=NextSynthetic++;
        if(Track.PassedAt==Time && Track.bPassed)
        {
            Track.Pass=NextSynthetic++;
            if(Time-Track.LastSeen>.2 && (Time-Unit.LastIncoming<3.5 || Time-Unit.LastShot<3.5))
                RememberGap({Track.Pass,Time,2,FCombatWitness::Bit(Unit.Id),0,Track.Border});
        }
        const int32 Target=Track.Shot.Target;
        if(Stage.Mode.bStories && !Track.Shot.VisualFire())continue;
        if(!Unit.Active() || !Battle.View().Units.IsValidIndex(Target) || !Battle.View().Units[Target].Active() ||
            Time-Track.Shot.At>=3.5)continue;
        const uint32 People=FCombatWitness::Bit(Unit.Id)|FCombatWitness::Bit(Target);
        const FVector Centre=(Unit.Foot+Battle.View().Units[Target].Foot)*.5;
        if(Time-LastContext>14. && Time-PrevCentre>=14.)
        {
            for(const auto& Other:Lines)
            {
                if((Other.Mask&People) || FVector::Dist2D(Centre,Other.Centre)<=2500.)continue;
                OrientationId=NextSynthetic++;
                RememberGap({OrientationId,Time,1,People,Other.Mask,(Centre+Other.Centre)*.5});
                PrevCentre=Time;
                break;
            }
        }
        Lines.Add({People,Centre});
    }
}

void FStudio::Collect(const IDirectorObservation& Battle,bool bPreview)
{
    const auto& Stream=Battle.SpectatorEvents();
    if(LastTime<0. || Round!=Stream.Generation() || LastTime>Battle.View().Time+.001)
    {
        StageExit(TEXT("round"));
        *this=FStudio();
        bRehearsal=bPreview;
        Stage.Mode=FStageMode::Options(bPreview);
        Stage.bShadow=bPreview || FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorShadow"));
        for(auto& Slot:Stage.LastSlot)Slot=INDEX_NONE;
        Round=Stream.Generation();
        bTraceEnabled=FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorTrace"));
        if(bTraceEnabled)UE_LOG(LogTemp,Display,TEXT("SnowfordDirector staging round=%u shadow=%d stories=%d motion=%d risk=%d aid=%d echo=%d arc=%d pan=%d passage=%d depth=%d"),
            Round,int32(Stage.bShadow),int32(Stage.Mode.bStories),int32(Stage.Mode.bMotion),
            int32(Stage.Mode.bRisk),int32(Stage.Mode.bAid),int32(Stage.Mode.bEcho),
            int32(Stage.Mode.bArc),int32(Stage.Mode.bPan),int32(Stage.Mode.bPassage),int32(Stage.Mode.bDepth));
    }
    if(LastTime==Battle.View().Time && Cursor==Stream.Last())return;
    LastTime=Battle.View().Time;
    while(Cursor<Stream.Last())
    {
        if(const auto* Fact=Stream.Find(++Cursor))Ingest(*Fact);
        else
        {
            Facts.Reset();
            Chains.Reset();
            if(Stage.Mode.Enabled())
            {
                StageExit(TEXT("gap"));
                Stage.ResetView();
                Stage.Recent.Reset();
                Stage.Relations.Reset();
                for(auto& Track:Tracks)Track={};
                for(auto& Slot:Stage.LastSlot)Slot=INDEX_NONE;
                Locations.Reset();
                Seen.Reset();
                Debts.Reset();
                Cache.Reset();
                HoldUntil=-100.;
                Pending=0;
                Confirmation=0;
                Stage.bGeometryRisk=true;
            }
            bChanged=true;
        }
    }
    UpdateForecast(Battle);
    if(Battle.View().Time-LastTrend>=.0999 || bChanged)UpdateFronts(Battle);
    if(Stage.Mode.bStories)
    {
        if(Stage.Mode.bRisk)StageRisk(Battle);
        UpdateStage(Battle);
    }
    Tempo.Advance(Battle.View().Time,Facts,Preparing(),Stage.Mode.bStories);
    Facts.RemoveAll([&](const FCombatWitness& Fact){return Battle.View().Time-Fact.At>8.1;});
    Chains.RemoveAll([&](const FChain& Story){return !Story.Active() && Battle.View().Time-Story.Fact.At>8.1;});
    Seen.RemoveAll([&](const FSeen& Entry){return Battle.View().Time-Entry.Last>16. && Entry.ActionId!=Live.Question.Id;});
}

bool FStudio::ReplyAllowed(const FFrame& Frame,int32 From,int32 To) const
{
    if(!Frame.Battle.View().Units.IsValidIndex(From) || !Frame.Battle.View().Units.IsValidIndex(To))return false;
    const auto& Source=Tracks[From].Shot;
    const auto& Opponent=Tracks[To].Shot;
    if(Source.Target!=To || Frame.Time-Source.At>1.95)return false;
    if(Stage.Mode.bStories && (!Source.VisualFire() || (!Source.Affected &&
        (Opponent.Target!=From || !Opponent.VisualFire()))))return false;
    const auto& Receiver=Frame.Battle.View().Units[To];
    const bool bReact=Receiver.LastIncomingFrom==From && Frame.Time-Receiver.LastIncoming<=1.95 &&
        (Receiver.bIncomingHit || Receiver.Pressure.Pinned(Frame.Time) || Receiver.Action==ECombatAction::Retreat ||
         Receiver.Action==ECombatAction::Retract || Receiver.Action==ECombatAction::Scatter);
    const auto* Previous=Memory(Live.Question.Id);
    return bReact || (Opponent.Target==From && (!Stage.Mode.bStories || Opponent.VisualFire()) && Frame.Time-Opponent.At<=.5 && Previous &&
        (Previous->Learned&Relation) && Live.Question.Includes(From) && Live.Question.Includes(To));
}

bool FStudio::SameLine(const FQuestion& Question) const
{
    const auto& Before=Live.Question;
    if(Before.Id==Question.Id)return true;
    if(Before.bContext || Question.bContext)return false;
    const auto Shares=[&](int32 Id)
    {
        return Before.Includes(Id) && (Tracks[Id].Visible>=.2-1.e-5 ||
            (Question.Includes(Before.Primary) && Question.Includes(Before.Secondary)));
    };
    return Shares(Question.Primary) || Shares(Question.Secondary);
}
}
