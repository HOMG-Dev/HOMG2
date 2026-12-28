#include "Director/Photography.h"

namespace BattleLens
{
bool FStudio::Framing(const FFrame& Frame,const FQuestion& Question,const FPose& Pose,ECard Card,
    int32 Variant,FPlan& Plan,bool bReveal) const
{
    Plan.Choice=EChoice::Cut;
    Plan.Question=Question;
    Plan.Card=Card;
    Plan.Variant=Variant;
    Plan.Pose=Pose;
    const auto& Units=Frame.Battle.View().Units;
    const auto* Story=Chain(Question.Id);
    const auto Reject=[&](const TCHAR* Code){Plan.Reject=Code;return false;};
    if(!Units.IsValidIndex(Question.Near()))return Reject(TEXT("no_subject"));
    if(Question.bCancelled || (Question.Impact() && !Question.Victims))return Reject(TEXT("no_fact"));
    if(Question.Preparation() && Question.Due-Frame.Time<.35)return Reject(TEXT("late"));
    if(Question.Flight())
    {
        if(!Story || Story->bFlightCut || !Story->Window.Contains(Frame.Time))return Reject(TEXT("late"));
        if(!Story->bRocket && !Story->bCrossed)return Reject(TEXT("before_wall"));
        if(Story->bHadFocus && (!Story->bSawRelease || !Story->bReadLaunch))return Reject(TEXT("release_unseen"));
        if(Story->bRocket && !FDirector::ClearOfTrail(Eye(Pose),Question.Origin,Question.Destination))
            return Reject(TEXT("trail"));
        if(Story->bRocket && (!Project(Pose,Eye(Pose),Story->Position,Frame.Aspect).Inside(.025,.045,.975,.955) ||
            !Clear(Frame,Pose,Story->Position)))return Reject(TEXT("incoming_hidden"));
    }
    if(Question.Impact() && (!Story || Story->bResultCut || (Stage.Mode.bStories && Stage.Mode.bRisk?
        !(CurrentVictims(Question.ProofId,Question.Victims)&~Story->Observed) || Frame.Time-Question.At<(Story->bHadFocus?.25:.08):
        Story->Observed || Frame.Time-Question.At<.45)))
        return Reject(TEXT("wait_result"));
    FCandidate Proposed;
    Proposed.Primary=Question.Primary;
    Proposed.Secondary=Question.Secondary;
    Proposed.Pose=Pose;
    if(Live.bValid && !Question.bContext &&
        FDirector::CrossesAxis(Units,Frame.Cine.Current,Proposed,Frame.View))return Reject(TEXT("axis"));
    Plan.Reading=Read(Frame,Question,Pose,true);
    auto& Reading=Plan.Reading;
    if(!Reading.bValid)return Reject(Reading.Reject);
    if(!bReveal && Question.Intent.Pair() && !(Reading.Bits&Relation))return Reject(TEXT("pair_hidden"));
    if(!bReveal && (Card==ECard::A03 || Card==ECard::A04) && !Question.bContext && !Question.Outcome() &&
        !(Reading.Bits&Relation))return Reject(TEXT("pair_hidden"));
    if(Card==ECard::A02 && !Reading.Near.bHand)return Reject(TEXT("arm_hidden"));
    if(Card==ECard::D03 && !Question.Impact() && (!Reading.Near.bPresent || !Reading.bLanding))
        return Reject(TEXT("landing_hidden"));
    if(Question.Impact() && !(Reading.Victims&FCombatWitness::Bit(Question.Secondary)))
        return Reject(TEXT("missing_result"));
    if(!bReveal && Card==ECard::B03 && !(Reading.Bits&Relation) && !Question.bRescue &&
        !Tracks[Question.Primary].bRoad)return Reject(TEXT("no_handoff"));
    if(Card==ECard::C02 && Question.SecondLine && !Reading.bTwoLines)return Reject(TEXT("single_front"));
    if(Card==ECard::C02 && Frame.Now-LastWide<18. && !bLost && !Question.bOpening &&
        !Question.Finishing() && (!Question.Debt || Question.Debt==OrientationId))
        return Reject(TEXT("repeat_wide"));
    const int32 NearId=Question.Near();
    const auto& ActorTrack=Tracks[NearId];
    if(Stage.Mode.bMotion && !Question.bContext && !Question.Finishing())
    {
        const auto Lens=Eye(Pose);
        for(const auto& Unit:Units)
            if(Unit.Active() && Tracks[Unit.Id].RunsInto(Unit,Lens))return Reject(TEXT("runner_lane"));
        if(!FutureClear(Frame,Pose,NearId,.20) && !Question.Flight())return Reject(TEXT("foreground_risk"));
        const bool bNear=FutureClear(Frame,Pose,NearId,.48) && FutureClear(Frame,Pose,NearId,.65);
        const bool bFar=(Reading.Bits&Relation) && Reading.Far.Size>=.08 &&
            FutureClear(Frame,Pose,Question.Secondary,.48) && FutureClear(Frame,Pose,Question.Secondary,.65);
        Plan.bRunway=bNear || bFar;
        if((bLost || bUnsafe) && !Question.bPayload && !Question.Outcome() && !Question.bRescue)
            Plan.bExitAnchor=(bNear && HoldsExit(Frame,Pose,NearId)) ||
                (bFar && HoldsExit(Frame,Pose,Question.Secondary));
        if(!Plan.bRunway && (!ActorTrack.bLeaving || Question.Outcome() || bLost) &&
            !Question.Flight() && !Question.Preparation())return Reject(TEXT("unstable_foreground"));
    }
    if(ActorTrack.bLeaving && Units[NearId].Active())
    {
        for(double Lead:{.30,.50,Stage.Mode.bMotion?.65:.75})
        {
            const FVector Future=Body(Units[NearId])+ActorTrack.Speed*Lead;
            const auto Anticipated=Project(Pose,Eye(Pose),Future,Frame.Aspect);
            if((!Anticipated.Inside(.055,.065,.945,.92) || !Clear(Frame,Pose,Future)) &&
                (Lead<=.30 || !Question.bMoving) && (!Question.bContext || FMath::CountBits(Reading.People)<4))
                return Reject(TEXT("exit_risk"));
        }
    }
    if(!Question.bContext && !Question.bPayload && NearId==Live.Question.Near() &&
        bLost && Frame.Now-LastSafety<1.6 && !Reading.Far.bPresent)return Reject(TEXT("unstable_return"));
    for(int32 Id:{Question.Primary,Question.Secondary})
    {
        if(!Units.IsValidIndex(Id) || Tracks[Id].Visible<.1999)continue;
        const auto& After=Id==NearId?Reading.Near:Reading.Far;
        if(!After.bPresent)continue;
        const auto Before=Project(Frame.View,Eye(Frame.View),Tracks[Id].Marks[1],Frame.Aspect);
        const auto Next=Project(Pose,Eye(Pose),Tracks[Id].Marks[1],Frame.Aspect);
        if(!Before.Inside(.04,.05,.96,.93) || !Next.Inside())continue;
        Plan.Shift=FMath::Min(Plan.Shift,Before.Distance(Next,Frame.Aspect));
    }
    const bool bDirection=Reading.bDirection && Screen.bDirection &&
        FDirector::AngleDistance(Reading.Bearing,Screen.Bearing+(Question.bReply?180.:0.))<=24. &&
        Question.Includes(Live.Question.Primary) && Question.Includes(Live.Question.Secondary);
    Plan.bBridge=Plan.Shift<=.18 || (Plan.Shift<=.30 && bDirection) || bDirection ||
        (Story && Live.Question.Id==Question.Id && (Story->bSawRelease || Story->bRescue));
    if(Question.bReply && !ReplyAllowed(Frame,Question.Secondary,Question.Primary))
        return Reject(TEXT("stale_target"));
    if(Stage.Mode.bStories && Question.Victims && !Question.bPayload && !Question.Fallen &&
        !SameLine(Question) && Live.bValid && !Live.Question.bContext && !Live.Question.bRest &&
        !Plan.bBridge && Frame.Time-LastAdvance<1.2 && !(Reading.Bits&Landmark) && !(Reading.Bits&Relation))
        return Reject(TEXT("no_bridge"));
    if(Live.bValid && NearId==Live.Question.Near() && Reading.Near.Size>0. && Screen.Near.Size>0.)
    {
        const double Scale=FMath::Max(Reading.Near.Size,Screen.Near.Size)/FMath::Min(Reading.Near.Size,Screen.Near.Size);
        const double Turn=FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
            FVector::DotProduct(Pose.Look.Vector(),Frame.View.Look.Vector()),-1.,1.)));
        if(Turn<12. && Scale<1.18 && !(Reading.Bits&~Screen.Bits) && !bLost)return Reject(TEXT("jump"));
    }
    const double Contrast=(Reading.Bits&Relation)?FMath::Min(.45,
        FMath::Abs(Reading.Near.Centre.Horizontal-Reading.Far.Centre.Horizontal)):0.;
    const double SizeFit=1.-FMath::Abs(Reading.Near.Size-(Question.bContext?.10:Question.bMoving?.32:.43));
    Plan.Quality=Reading.Margin+.22*Contrast+.18*SizeFit+(Plan.bBridge?.15:0.)+
        (Reading.bLanding?.22:0.)+.06*int32(bool(Reading.Bits&Landmark));
    if(Stage.Mode.bMotion)
    {
        if(Reading.Bits&Relation)
            Plan.Quality+=.16+FMath::Min(.40,Reading.Far.Size*1.45)+.12*int32(Reading.Near.Size>=.24);
        if(Question.Impact())Plan.Quality+=1.25*FMath::CountBits(Question.Fallen&Reading.Victims);
        if(Question.bMoving && KeepsFrame(Frame,Question,Pose))Plan.Quality+=.20;
        if(Plan.bRunway)Plan.Quality+=.23;
        if(Question.Fallen)Plan.Quality+=FMath::Min(.44,Reading.Near.Size)+.35*Reading.Near.Margin;
        if(!Question.bContext && !Question.bPayload && !Question.bRescue && !Question.Outcome() &&
            (Reading.Bits&Relation) && Reading.Far.Size>=.10 && Units.IsValidIndex(Question.Secondary) &&
            !Tracks[Question.Secondary].bLeaving)
            Plan.Quality+=.25;
    }
    if(!Question.bContext && !Question.bPayload && !Question.Outcome() && Reading.bDirection && Reading.Near.bHand)
    {
        const double Forward=FVector::DotProduct(Pose.Look.Vector(),(Question.Destination-Question.Origin).GetSafeNormal());
        Plan.Quality+=.20*FMath::Clamp((Forward-.90)*10.,0.,1.)*FMath::Min(1.,Reading.Near.Size/.42);
    }
    if(Question.bContext)
    {
        if(Stage.Mode.bMotion && !Question.Finishing())
        {
            int32 StableSides=0;
            int32 StablePeople=0;
            for(const auto& PersonAt:Units)
            {
                if(!PersonAt.Active() || !(Reading.People&FCombatWitness::Bit(PersonAt.Id)) ||
                    !FutureClear(Frame,Pose,PersonAt.Id,.35) || !FutureClear(Frame,Pose,PersonAt.Id,.65))continue;
                StableSides|=1<<PersonAt.Team;
                ++StablePeople;
            }
            if(!StablePeople || (!Question.bOpening && !bLost && StableSides!=3 && StablePeople<3))
                return Reject(TEXT("front_departing"));
            Plan.bRunway=StableSides==3;
            Plan.Quality+=.32*int32(Plan.bRunway)+.045*StablePeople;
        }
        if(Reading.Far.bPresent)
            Plan.Quality+=.18+.18*FMath::Min(.5,FMath::Abs(Reading.Far.Centre.Horizontal-Reading.Near.Centre.Horizontal));
        const int32 Count=FMath::CountBits(Reading.People);
        const bool bSafety=bLost || !Live.bValid;
        Plan.Quality+=(bSafety?.12:.045)*Count;
        if(bSafety && Count<3 && !Question.Finishing() && !Question.Debt)Plan.Quality-=.45;
    }
    if(!Question.bContext && !Question.bPayload && !ActorTrack.bLeaving && Units[NearId].Active())
    {
        const auto& Person=Units[NearId];
        const FVector Low=Person.Foot+FVector(0,0,80.);
        if(Clear(Frame,Pose,Low) && Project(Pose,Eye(Pose),Low,Frame.Aspect).Inside())Plan.Quality+=.10;
        if(Person.Position.Valid() && FVector::Dist2D(Person.Position.Hide,Person.Foot)<245.)
        {
            const FVector Rest=Person.Position.Hide+FVector(0,0,84.);
            const FVector Exposed=Person.Position.Fire+FVector(0,0,118.);
            if(Clear(Frame,Pose,Rest) && Project(Pose,Eye(Pose),Rest,Frame.Aspect).Inside())Plan.Quality+=.22;
            if(Clear(Frame,Pose,Exposed) && Project(Pose,Eye(Pose),Exposed,Frame.Aspect).Inside())Plan.Quality+=.12;
        }
    }
    if(ActorTrack.bLeaving && !Question.bPayload)
    {
        const auto Lead=Project(Pose,Eye(Pose),Body(Units[NearId])+ActorTrack.Speed*.75,Frame.Aspect);
        Plan.Quality+=.55*FMath::Min(Lead.Margin(),Reading.Near.Margin)+
            .12*FMath::Min(1.,Lead.Depth/Reading.Near.Centre.Depth);
    }
    if(Question.Preparation() && Story && Story->bRocket)
    {
        const auto& Shooter=Units[NearId];
        const FVector Muzzle=ActorTrack.bWeapon?ActorTrack.Hand:Question.Origin;
        const FVector Rear=(Muzzle-Question.Destination).GetSafeNormal();
        const FVector Breech=Muzzle+Rear*127.;
        const FVector Lens=Eye(Pose);
        const FVector Exit=Muzzle-Rear*450.;
        const FVector Target=Question.Destination+FVector(0,0,105.);
        const double Flight=FVector::Dist(Muzzle,Question.Destination)/FCombatThrow::RocketSpeed;
        const double Arrival=FMath::Min(double(Story->Fact.Arrival),Story->Fact.Release+Flight);
        const auto Window=FWindow::For(true,Story->Fact.Release,Arrival);
        const auto Masked=[&](const FVector& Point,double At)
        {
            return SmokeBlocks(Frame.Battle.View().Smoke,Lens,Point,At) ||
                BlastLight(Frame,Lens,Point,At-Frame.Time)<MinTransmission;
        };
        if(Masked(Muzzle,Story->Fact.Release))return Reject(TEXT("smoke_forecast"));
        for(double At:{Frame.Time,double(Story->Fact.Release)})
        {
            if(TrailBlocks(Frame.Battle.View().RocketWake,Frame.Battle.View().Wind,Lens,Muzzle,At) ||
                TrailBlocks(Frame.Battle.View().RocketWake,Frame.Battle.View().Wind,Lens,Body(Shooter),At))
                return Reject(TEXT("trail_forecast"));
        }
        const bool bMaskedTarget=Masked(Target,Arrival);
        if(bMaskedTarget && Window.Earliest>Window.Latest)return Reject(TEXT("smoke_forecast"));
        const auto Sector=Project(Pose,Lens,Target,Frame.Aspect);
        const bool bBurst=!bMaskedTarget && Sector.Inside(.09,.115,.91,.86) && Clear(Frame,Pose,Target) &&
            FDirector::CanopyRisk(Frame.Controller,Pose,Target)<=.64;
        int32 ClearSteps=0;
        for(double Progress:{.12,.35,.65,.85})
        {
            const FVector Point=FMath::Lerp(Muzzle,Question.Destination,Progress);
            const float Age=float(FVector::Dist(Point,Muzzle)/FCombatThrow::RocketSpeed);
            if(Project(Pose,Lens,Point,Frame.Aspect).Inside(.04,.06,.96,.93) && Clear(Frame,Pose,Point) &&
                !Masked(Point,Story->Fact.Release+Age) &&
                !FDirector::ExhaustOccludes(Breech,Rear,Frame.Battle.View().Wind,Age,Lens,Point))++ClearSteps;
        }
        Plan.Quality+=.22*ClearSteps;
        if(!Reading.bSector && !bBurst && (Window.Earliest>Window.Latest || ClearSteps<2) && !Reading.Far.bPresent)
            return Reject(TEXT("no_follow_through"));
        if(bBurst)Plan.Quality+=.4+Sector.Margin();
        bool bVisibleAtImpact=bBurst;
        for(float Age:{.18f,float(Flight),float(Flight+.16)})
        {
            const bool bClearExit=!FDirector::ExhaustOccludes(Breech,Rear,Frame.Battle.View().Wind,Age,Lens,Exit);
            const bool bClearTarget=!FDirector::ExhaustOccludes(Breech,Rear,Frame.Battle.View().Wind,Age,Lens,Target);
            const bool bClearActor=!FDirector::ExhaustOccludes(Breech,Rear,Frame.Battle.View().Wind,Age,Lens,Body(Shooter));
            bVisibleAtImpact&=bClearTarget;
            Plan.Quality+=(bClearTarget?.16:0.)+(bClearExit?.10:0.)+(bClearActor?.06:0.);
        }
        Plan.bClearFlight=Reading.bClearLaunch && bVisibleAtImpact && ClearSteps>=3;
        if(!bVisibleAtImpact && Window.Earliest>Window.Latest && ClearSteps<2)
            return Reject(TEXT("no_follow_through"));
    }
    Plan.bValid=true;
    Plan.Reject=nullptr;
    return true;
}

FPlan FStudio::Cut(const FFrame& Frame,const FQuestion& Source)
{
    FPlan Best;
    Best.Question=Source;
    Best.Choice=EChoice::Cut;
    FQuestion Question=Source;
    if(Question.Flight() && !Question.bReceiver)
    {
        Question.bReceiver=true;
        Question.Wanted=Landing|Actor;
        const auto& People=Frame.Battle.View().Units;
        double Closest=2300.;
        int32 Receiver=INDEX_NONE;
        for(const auto& Person:People)
        {
            if(!Person.Active() || Person.Id==Question.Primary)continue;
            if(Stage.Mode.bStories && Stage.Mode.bRisk && !(Question.Intent.Risk&FCombatWitness::Bit(Person.Id)))continue;
            const double Range=FVector::Dist2D(Person.Foot,Question.Destination);
            if(Range>2300.)continue;
            const double Priority=Range-(Person.Id==Source.Aimed?360.:0.);
            if(Priority>=Closest)continue;
            Closest=Priority;
            Receiver=Person.Id;
        }
        Question.Secondary=Receiver;
        Best.Question=Question;
        if(Receiver==INDEX_NONE){Best.Reject=TEXT("no_receiver");return Best;}
    }
    const auto& Units=Frame.Battle.View().Units;
    if(!Units.IsValidIndex(Question.Near())){Best.Reject=TEXT("no_receiver");return Best;}
    const auto* Story=Chain(Question.Id);
    if(Stage.Mode.bMotion && Stage.Mode.bRisk && Question.Impact() && FMath::CountBits(Question.Fallen)>1 &&
        Frame.Time-Question.At<.42)
    {
        Best.Reject=TEXT("wait_result");
        return Best;
    }
    if(Question.bCancelled || (Question.Impact() && (!Story || !Question.Victims || Story->bResultCut ||
        (Stage.Mode.bStories && Stage.Mode.bRisk?
            !(CurrentVictims(Question.ProofId,Question.Victims)&~Story->Observed) || Frame.Time-Question.At<(Story->bHadFocus?.25:.08):
            Story->Observed || Frame.Time-Question.At<.45))))
    {
        Best.Reject=TEXT("wait_result");
        return Best;
    }
    if((Question.Flight() && (!Story || Story->bFlightCut || !Story->Window.Contains(Frame.Time))) ||
       (Question.Preparation() && Question.Due-Frame.Time<.35))
    {
        Best.Reject=TEXT("late");
        return Best;
    }
    const auto& Main=Units[Question.Near()];
    if(CacheAt>=0. && Frame.Time-CacheAt<.20)
    {
        for(const auto& Saved:Cache)
        {
            if(Question.Impact() && Saved.Blocking.bReveal)continue;
            if(Saved.Question.Id!=Question.Id || Saved.Question.Stage!=Question.Stage ||
               Saved.Question.Near()!=Question.Near() || Saved.Question.Secondary!=Question.Secondary ||
               Saved.Question.Event!=Question.Event || FVector::Dist(Eye(Frame.View),Saved.CacheEye)>25. ||
               FVector::Dist(Main.Foot,Saved.CacheSubject)>60. || !Safe(Frame,Eye(Saved.Pose),Eye(Saved.Pose)))continue;
            FPlan Retest;
            if(Framing(Frame,Question,Saved.Pose,Saved.Card,Saved.Variant,Retest))
            {
                Retest.Blocking=Saved.Blocking;
                Retest.bRecall=Saved.bRecall;
                Score(Frame,Retest);
                return Retest;
            }
        }
    }
    const auto Try=[&](const FPose& Pose,ECard Card,int32 Variant,bool bRecall=false)
    {
        FPlan Test;
        if(!Framing(Frame,Question,Pose,Card,Variant,Test))
        {
            if(!Best.bValid)Best.Reject=Test.Reject;
            return false;
        }
        Test.bRecall=bRecall;
        if(bRecall)Test.Quality+=.15;
        Score(Frame,Test);
        if(Prefer(Test,Best,true))Best=Test;
        return Test.bValid;
    };
    const auto* Routes=Frame.Battle.SpectatorRoutes();
    if(Routes && (Question.Intent.bEcho || Question.bRescue || Question.Event==EEvent::Break || Main.Action==ECombatAction::Retreat))
    {
        for(const auto& Location:Locations)
        {
            if(Frame.Time-Location.At<6. || Frame.Time-Location.At>40. || Location.Event==Question.Id ||
                !Routes->Cover.IsValidIndex(Location.Slot))continue;
            const auto& Cover=Routes->Cover[Location.Slot];
            if(Cover.Surface!=Location.Surface || !Cover.Foot.Equals(Location.Foot,6.) ||
                FVector::DotProduct(Cover.Normal,Location.Normal)<.995 ||
                FVector::Dist2D(Cover.Foot,Main.Foot)>650. || !Safe(Frame,Eye(Location.View),Eye(Location.View)))continue;
            const auto Repeated=Project(Location.View,Eye(Location.View),Cover.Foot+FVector(0,0,78.),Frame.Aspect);
            if(Repeated.Distance(Location.Mark,Frame.Aspect)>.06 || !Clear(Frame,Location.View,Cover.Foot+FVector(0,0,78.)))continue;
            Try(Location.View,Location.Card,-1,true);
        }
    }
    if(Stage.Mode.bMotion && Question.Fallen)OutcomeAngles(Frame,Question,Best);
    if(Stage.Mode.bDepth)DepthAngles(Frame,Question,Best);
    if(Stage.Mode.bMotion && !Question.bContext && !Question.bRescue && !Question.Preparation() && !Question.Flight())
        StageAngles(Frame,Question,Best);
    TArray<ECard,TInlineAllocator<6>> Options;
    if(Question.bPayload)Options.Add(Question.Preparation()?(Story && Story->bRocket?ECard::D01:ECard::D02):ECard::D03);
    else if(Question.bRescue)Options.Add(ECard::E01);
    else if(Question.bContext || Question.Finishing())
    {
        if(!Question.bOpening)
        {
            Options.Add(ECard::C01);
            if(Question.Debt)Options.Add(ECard::B04);
        }
        if(Question.bOpening)Options.Add(ECard::C01);
        if(Question.bOpening || Question.SecondLine || bLost || !Live.bValid || Question.Finishing())Options.Add(ECard::C02);
    }
    else if(Question.Intent.bTableau)Options={ECard::A04,ECard::B03,ECard::A01,ECard::A03};
    else if(Question.bMoving)Options={ECard::B03,ECard::B02};
    else if(Question.Outcome() && !Question.bLastMan)Options={ECard::A01,ECard::A04};
    else
    {
        if(Main.Position.Valid())Options.Add(ECard::A01);
        Options.Add(ECard::A02);
        Options.Add(ECard::A03);
        Options.Add(ECard::A04);
        Options.Add(ECard::B01);
        if(!Main.Position.Valid())Options.Add(ECard::A01);
    }
    int32 Variant=0;
    for(const ECard Card:Options)
    {
        if(Card==ECard::C02 && Best.bValid && !(bLost && Frame.Now-LastWide>=18. &&
            FMath::CountBits(Best.Reading.People)<4))break;
        const FCard& Config=Cards[int32(Card)];
        const double Facing=(Question.Destination-Question.Origin).GetSafeNormal2D().Rotation().Yaw;
        const double Before=FRotator::NormalizeAxis((Main.Foot-Eye(Frame.View)).Rotation().Yaw-Facing);
        const double First=Before<0.?-1.:1.;
        int32 Accepted=0;
        const auto Search=[&](double Side,double Depth,double Height,double Fov,double Azimuth)
        {
            ++Variant;
            FPose View;
            if(!Fit(Frame,Question,Card,Side,Config.Depth.Limit(Depth),Config.Height.Limit(Height),
                Config.Fov.Limit(Fov),Config.Azimuth.Limit(Azimuth),View))return false;
            if(!Try(View,Card,Variant))return false;
            ++Accepted;
            return true;
        };
        const double Nominal=Config.Azimuth.Default;
        const double Depth=Config.Depth.Default,Height=Config.Height.Default,Fov=Config.Fov.Default;
        const auto Sweep=[&](double Side,double Angle)
        {
            if(!Search(Side,Depth,Height,Fov,Angle))return;
            for(double Refine:{-2.,2.})Search(Side,Depth,Height,Fov,Angle+Refine);
        };
        for(double Side:{First,-First})Sweep(Side,Nominal);
        if(Card==ECard::D01 && Routes)
        {
            for(double Lift:{0.,45.,75.,105.,125.,150.})
            for(uint64 Shoulder:{uint64(0),uint64(1)<<32})
            {
                const auto Pose=FDirector::MakeRocketLaunchPose(Main,Question.Destination,Shoulder,Lift);
                const auto Point=Eye(Pose);
                const double HeightAboveGround=(Point.Z-Routes->Ground(Point).Z)*.01;
                if(HeightAboveGround<Config.Height.Min || HeightAboveGround>Config.Height.Max ||
                    !Safe(Frame,Point,Point))continue;
                Try(Pose,Card,++Variant);
            }
        }
        if(Card==ECard::D03 && Question.Flight() && Story && Story->bRocket && Routes)
        {
            for(double Side:{First,-First})
            for(double Angle:{Config.Azimuth.Min,32.,40.})
            for(double Range:{Depth,14.,Config.Depth.Max})
            for(double Elevation:{Height,3.8,Config.Height.Max})
                Search(Side,Range,Elevation,Config.Fov.Max,Angle);
            const FVector Approach=(Question.Origin-Question.Destination).GetSafeNormal2D();
            const FVector Across(-Approach.Y,Approach.X,0.);
            const FVector BodyPoint=AnchorPoint(Main);
            const FVector ImpactPoint=Question.Destination+FVector(0,0,75.);
            const FVector Centre=FMath::Lerp(BodyPoint,ImpactPoint,.4);
            for(double Side:{First,-First})
            for(double Range:{800.,1200.,1650.})
            for(double Elevation:{240.,390.,530.})
            {
                FVector Lens=Centre-Approach*Range+Across*Side*Range*.58;
                Lens.Z=Routes->Ground(Lens).Z+Elevation;
                if(!Safe(Frame,Lens,Lens))continue;
                const FVector Incoming=(Story->Position-Lens).GetSafeNormal();
                const FVector Close=(BodyPoint-Lens).GetSafeNormal();
                const FVector Burst=(ImpactPoint-Lens).GetSafeNormal();
                const FVector Look=(Incoming*.40+Close*.34+Burst*.26).GetSafeNormal();
                const auto View=FDirector::PoseFromCameraAndFocus(Lens,Lens+Look*Range,float(Config.Fov.Max));
                const double DepthToActor=FVector::DotProduct(BodyPoint-Lens,Look);
                if(DepthToActor<Config.Depth.Min*100. || DepthToActor>Config.Depth.Max*100.)continue;
                Try(View,Card,++Variant);
            }
        }
        if(Card==ECard::A03)
        {
            for(double Side:{First,-First})
            for(double Angle:{Config.Azimuth.Min,11.,Nominal})
            for(double Elevation:{Height,Config.Height.Max})
                Search(Side,Config.Depth.Max,Elevation,Config.Fov.Min,Angle);
        }
        if((Card==ECard::B02 || Card==ECard::B03 || Card==ECard::E01) && Tracks[Main.Id].bLeaving)
        {
            for(double Side:{First,-First})
            for(double Angle:{Config.Azimuth.Min,Nominal,Config.Azimuth.Max})
            {
                Search(Side,Config.Depth.Max,Height,Fov,Angle);
                Search(Side,Depth*1.25,Config.Height.Max,Fov,Angle);
            }
        }
        const bool bNeedLanding=Question.Preparation() && (!Best.bValid || !Best.Reading.bLanding);
        if(Accepted && !bNeedLanding && Card!=ECard::D01 && !Question.bContext)continue;
        for(double Side:{First,-First})
        {
            Search(Side,Depth,Height,Config.Fov.Min,Nominal);
            Search(Side,Depth,Height,Config.Fov.Max,Nominal);
            Search(Side,Depth,Config.Height.Min,Fov,Nominal);
            Search(Side,Depth,Config.Height.Max,Fov,Nominal);
            if(Card==ECard::D01)
            {
                for(double Angle:{Config.Azimuth.Min,28.,Nominal,39.,Config.Azimuth.Max})
                for(double Length:{Config.Depth.Min,Depth,7.25,Config.Depth.Max})
                for(double Altitude:{Height,3.3,Config.Height.Max})
                {
                    Search(Side,Length,Altitude,Config.Fov.Max,Angle);
                    FPose AngleView;
                    if(!Fit(Frame,Question,Card,Side,Length,Altitude,Fov,Angle,AngleView))continue;
                    const FVector Lens=Eye(AngleView);
                    const FVector Shoulder=(Body(Main)-Lens).GetSafeNormal();
                    const FVector End=(Question.Destination+FVector(0,0,105.)-Lens).GetSafeNormal();
                    if(FVector::DotProduct(Shoulder,End)<.50)continue;
                    const auto Balanced=At(AngleView,Lens,(Shoulder*.46+End*.54).Rotation());
                    Try(Balanced,Card,++Variant);
                }
            }
            for(double Ratio:{.8,1.25})
            {
                Search(Side,Depth*Ratio,Height*Ratio,Fov,Nominal);
                Search(Side,Depth*Ratio,Height,Fov,Nominal);
            }
            Search(Side,Config.Depth.Min,Height,Fov,Nominal);
            Search(Side,Config.Depth.Max,Config.Height.Max,Config.Fov.Min,Nominal);
            for(double Offset=8.;Offset<Config.Azimuth.Max-Config.Azimuth.Min && Accepted<3;Offset+=8.)
            {
                if(Nominal-Offset>Config.Azimuth.Min)Sweep(Side,Nominal-Offset);
                if(Nominal+Offset<Config.Azimuth.Max)Sweep(Side,Nominal+Offset);
            }
            if(Card!=ECard::D01 && !Question.bContext && Accepted>=3 && (!bNeedLanding || Best.Reading.bLanding))break;
            for(double Edge:{Config.Azimuth.Min,Config.Azimuth.Max})
            {
                Search(Side,Depth,Height,Fov,Edge);
                Search(Side,Depth,Config.Height.Max,Config.Fov.Max,Edge);
            }
        }
        if(Card==ECard::D01 && (!Best.bValid || !Best.bClearFlight))
        {
            const auto& Track=Tracks[Main.Id];
            if(!Track.bWeapon)continue;
            const FVector Upper=FMath::Lerp(Track.Marks[1],Track.Hand,.22);
            const FVector ShotAxis=(Question.Destination-Track.Hand).GetSafeNormal2D();
            if(!Routes || ShotAxis.IsNearlyZero())continue;
            const FVector Across(-ShotAxis.Y,ShotAxis.X,0.);
            for(double Side:{First,-First})
            for(double Angle:{Config.Azimuth.Min,32.,40.,Config.Azimuth.Max})
            for(double Range:{470.,530.,605.})
            for(double Elevation:{Config.Height.Min,Height,3.25})
            {
                const double Radians=FMath::DegreesToRadians(Angle);
                FVector Lens=Upper-Range*(ShotAxis*FMath::Cos(Radians)+Across*(Side*FMath::Sin(Radians)));
                Lens.Z=Routes->Ground(Lens).Z+Elevation*100.;
                if(!Safe(Frame,Lens,Lens))continue;
                const FVector Near=(Upper-Lens).GetSafeNormal();
                const FVector Far=(Question.Destination+FVector(0,0,105.)-Lens).GetSafeNormal();
                const FVector Forward=(Near*.51+Far*.49).GetSafeNormal();
                const double Distance=FVector::DotProduct(Upper-Lens,Forward);
                if(Distance<Config.Depth.Min*100. || Distance>Config.Depth.Max*100.)continue;
                for(double LensFov:{Config.Fov.Min,Fov})
                {
                    const auto View=FDirector::PoseFromCameraAndFocus(Lens,Lens+Forward*Distance,float(LensFov));
                    const auto Bottom=Project(View,Lens,Main.Foot,Frame.Aspect);
                    const auto Top=Project(View,Lens,Main.Foot+FVector(0,0,170.),Frame.Aspect);
                    const double Bar=Bottom.Vertical-Top.Vertical;
                    if(Bar<Config.MinBar || Bar>Config.MaxBar)continue;
                    Try(View,Card,++Variant);
                }
            }
        }
    }
    if(Best.bValid && !Best.Blocking.bDepth)
    {
        Best.CacheEye=Eye(Frame.View);
        Best.CacheSubject=Main.Foot;
        Cache.Add(Best);
    }
    return Best;
}
}
