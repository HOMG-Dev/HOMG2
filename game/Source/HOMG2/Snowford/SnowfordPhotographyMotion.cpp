#include "Snowford/SnowfordPhotography.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"

namespace SnowfordLens
{
double FPath::Fraction(double Time) const
{
    if(Duration<=0.)return 1.;
    if(Time<=0.)return 0.;
    if(Staged())
    {
        const double Progress=FMath::Clamp((Clock(Time)-BodyStart)/BodyDuration,0.,1.);
        return Progress*Progress*Progress*(10.-15.*Progress+6.*Progress*Progress);
    }
    if(BrakeAt>=0. && Time>BrakeAt)
    {
        const double Progress=FMath::Min(1.,(Time-BrakeAt)/EaseOut);
        Time=BrakeAt+EaseOut*Progress*(1.-Progress*Progress*(1.-.5*Progress));
    }
    else if(Time>=Duration)return 1.;
    if(Brake>0. && Speed>0. && Distance>0.)
    {
        const double Alpha=FMath::Clamp((Time-Cruise)/Brake,0.,1.);
        const double Travel=FMath::Min(Cruise,Time)+Brake*Alpha*(1.-Alpha*Alpha*(1.-.5*Alpha));
        return FMath::Clamp(Speed*Travel/Distance,0.,1.);
    }
    const double Alpha=Time/(FullDuration>0.?FullDuration:Duration);
    return Alpha*Alpha*Alpha*(10.-15.*Alpha+6.*Alpha*Alpha);
}

static bool FitsBrake(const FPath& Path,double Seconds)
{
    const auto& Cap=Limits[int32(Path.Motion)];
    const double Angle=(Path.End.Look-Path.Start.Look).GetNormalized().Euler().Size();
    const int32 Steps=FMath::Max(96,FMath::CeilToInt(Seconds*120.));
    for(int32 Index=0;Index<=Steps;++Index)
    {
        const double Unit=double(Index)/Steps;
        const double Alpha=(Path.Elapsed+Seconds*Unit*(1.-Unit*Unit*(1.-.5*Unit)))/Path.Duration;
        const double Rate=(1.-Unit*Unit*(3.-2.*Unit))/Path.Duration;
        const double Change=-6.*Unit*(1.-Unit)/(Seconds*Path.Duration);
        const double Slope=(12.*Unit-6.)/(Seconds*Seconds*Path.Duration);
        const double First=30.*FMath::Square(Alpha*(1.-Alpha));
        const double Second=60.*Alpha*(1.-Alpha)*(1.-2.*Alpha);
        const double Third=60.*(1.-6.*Alpha*(1.-Alpha));
        const double Accel=FMath::Abs(Second*Rate*Rate+First*Change);
        const double Jerk=FMath::Abs(Third*Rate*Rate*Rate+3.*Second*Rate*Change+First*Slope);
        if(Accel*Path.Distance>Cap.Accel || Accel*Angle>Cap.TurnAccel ||
            Jerk*Path.Distance>Cap.Jerk || Jerk*Angle>Cap.TurnJerk)return false;
    }
    return true;
}

bool FPath::SoftenStop()
{
    if(!Moving() || bBraking)return false;
    if(Brake>0.)
    {
        if(Elapsed>=Cruise)return false;
        bBraking=true;
        Cruise=Elapsed;
        Duration=Cruise+Brake;
        Distance=(Cruise+.5*Brake)*Speed;
        return true;
    }
    const double Remaining=Duration-Elapsed;
    if(Remaining<=(Staged()?.30:.75))return false;
    double Seconds=FMath::Min(Staged()?.58:1.45,Remaining);
    while(!(Staged()?FitsKinematics(Seconds):FitsBrake(*this,Seconds)))
    {
        if(Seconds>=Remaining)return false;
        Seconds=FMath::Min(Remaining,Seconds+.05);
    }
    bBraking=true;
    FullDuration=Duration;
    BrakeAt=Elapsed;
    EaseOut=Seconds;
    Duration=Elapsed+EaseOut;
    return true;
}

FPose FStudio::PoseAt(const FPath& Path,double Elapsed) const
{
    const double Fraction=Path.Fraction(Elapsed);
    const double Look=Path.Gaze(Elapsed);
    if(Fraction<=0. && Look<=0.)return Path.Start;
    if(Fraction>=1. && Look>=1.)return Path.End;
    FPose Pose=Path.Start;
    Pose.EyeHeight=FMath::Lerp(Path.Start.EyeHeight,Path.End.EyeHeight,Fraction);
    Pose.Radius=FMath::Lerp(Path.Start.Radius,Path.End.Radius,Fraction);
    const auto Turn=(Path.End.Look-Path.Start.Look).GetNormalized();
    return At(Pose,Path.Position(Eye(Path.Start),Eye(Path.End),Fraction),Path.Start.Look+Turn*Look);
}

bool FStudio::CheckPath(const FFrame& Frame,FPath& Path,const FQuestion& Question,double From,double Until) const
{
    const auto& Units=Frame.Battle.Units;
    const int32 AnchorId=Path.Staged()?Path.Blocking.From:Question.Near();
    if(!Units.IsValidIndex(AnchorId) || Until<=From)return false;
    const auto& Main=Units[AnchorId];
    const auto& Cap=Limits[int32(Path.Motion)];
    const FVector Origin=Body(Main);
    const auto& Track=Tracks[Main.Id];
    const int32 Receiver=Path.Blocking.To;
    const bool bRelay=Path.Staged() && Units.IsValidIndex(Receiver) && Receiver!=Main.Id &&
        Units[Receiver].Active() && Path.Blocking.bBridge;
    const bool bAnchored=bRelay && Stage.Blocking.From==Main.Id && Stage.Blocking.To==Receiver &&
        Stage.Read.Bridge() && Stage.Read.bSecond && From>0.;
    const bool bRun=Path.Motion==EMotion::Run;
    const auto* Routes=Frame.Battle.SpectatorRoutes();
    const double Span=Until-From;
    const double MaxStep=FMath::Min3(.05,.20/Cap.Speed,1./Cap.Turn);
    const int32 Count=FMath::Max(12,4*FMath::CeilToInt(Span/(4.*MaxStep)));
    FPose Last=PoseAt(Path,From);
    const FVector FirstEye=Eye(Last);
    const double Depth=FMath::Max(150.,FVector::DotProduct(Origin-FirstEye,Last.Look.Vector()));
    TArray<FVector,TInlineAllocator<6>> Foreground;
    if(Routes)
    {
        for(double Side:{-.65,0.,.65})
        {
            FHitResult Hit;
            const FVector Ray=Last.Look.RotateVector(FVector(1.,Side*FMath::Tan(FMath::DegreesToRadians(.5*Last.FOV)),0.));
            if(!Routes->Sees(FirstEye,FirstEye+Ray*Depth,&Hit) && Hit.Distance>1.f)Foreground.Add(Hit.ImpactPoint);
        }
    }
    TArray<double,TInlineAllocator<128>> Samples;
    for(int32 Index=1;Index<=Count;++Index)Samples.Add(From+Span*Index/Count);
    for(double Check:{From+.15,From+.30,From+.50,From+.75,Path.Cruise,
        Path.Duration*.211324865,Path.Duration*.5,Path.Duration*.788675135,Path.Cruise+.5*Path.Brake})
        if(Check>From && Check<Until)Samples.Add(Check);
    Samples.Sort();
    double Empty=0.,LastAt=From,Overlap=0.,Stable=0.,Began=-1.;
    bool bCrossed=bAnchored;
    bool bKeptMain=true;
    double SideOrder=0.;
    int32 Useful=0;
    for(double Time:Samples)
    {
        const double Step=Time-LastAt;
        if(Step<1.e-6)continue;
        const FPose Next=PoseAt(Path,Time);
        const FVector Here=Eye(Next),Before=Eye(Last);
        if(FVector::DotProduct(Here-Before,Path.Axis)<-3.)return false;
        if(Path.Staged())
        {
            if(!ClearSegment(Frame,Before,Here,Time-From))return false;
        }
        else if(!Safe(Frame,Before,Here) || FallenBlocks(Frame.Fallen,Here,Here))return false;
        if(Stage.Mode.bMotion && InCloud(Frame,Here,Time-From))return false;
        FVector Turn=FDirector::LensAngles(Next)-FDirector::LensAngles(Last);
        Turn.Y=FRotator::NormalizeAxis(Turn.Y);
        const double Flow=FDirector::SurfaceSpeed(Next,(Here-Before)/Step,Turn/Step,Depth);
        if(Flow>Path.WorstFlow){Path.WorstFlow=Flow;Path.WorstAt=Time;}
        if(Flow>Cap.Flow+1.e-5)return false;
        for(const auto& Point:Foreground)
        {
            const auto First=Project(Last,Before,Point,Frame.Aspect);
            const auto Second=Project(Next,Here,Point,Frame.Aspect);
            if(First.Inside(.01,.01,.99,.99) && Second.Inside(.01,.01,.99,.99) &&
                First.Distance(Second,Frame.Aspect)/Step>.5)return false;
        }
        const double Lead=Time-From;
        const FVector Continued=bRun?Origin+(Here-FirstEye):Origin;
        const FVector Predicted=Track.bLeaving && Lead<=(Stage.Mode.bMotion?.65:.75)?Origin+Track.Speed*Lead:Continued;
        const bool bVisible=Project(Next,Here,Predicted,Frame.Aspect).Inside(.055,.055,.945,.93) && Clear(Frame,Next,Predicted);
        const bool bStopped=bRun && Lead>.75 && Project(Next,Here,Origin,Frame.Aspect).Inside(.055,.055,.945,.93) &&
            Clear(Frame,Next,Origin);
        bool bPartner=false;
        if(Path.Staged())
        {
            const auto Still=Project(Next,Here,Origin,Frame.Aspect);
            const bool bFallback=Still.Inside(.075,.075,.925,.90) && Clear(Frame,Next,Origin);
            bKeptMain&=bFallback;
            if(bRelay)
            {
                const auto& Other=Units[Receiver];
                const FVector Centre=Body(Other);
                const auto OtherScreen=Project(Next,Here,Centre,Frame.Aspect);
                const FVector Ahead=Centre+Tracks[Receiver].Speed*FMath::Min(.65,Lead);
                bPartner=OtherScreen.Inside(.08,.08,.92,.90) && Clear(Frame,Next,Centre) &&
                    (!Tracks[Receiver].bLeaving || (Project(Next,Here,Ahead,Frame.Aspect).Inside(.06,.06,.94,.92) &&
                    Clear(Frame,Next,Ahead)));
                const double Width=2.*OtherScreen.Depth*FMath::Tan(FMath::DegreesToRadians(.5*Next.FOV));
                bPartner&=Width>1. && 165.*Frame.Aspect/Width>=.060;
                const double Order=OtherScreen.Horizontal-Still.Horizontal;
                if(bPartner && bFallback && FMath::Abs(Order)>.085)
                {
                    if(SideOrder*Order<0.)return false;
                    SideOrder=Order;
                    if(Overlap<=0. && !bCrossed)Began=LastAt;
                    Overlap+=Step;
                }
                else Overlap=0.;
                Stable=bPartner?Stable+Step:0.;
                bCrossed|=Overlap>=.20-1.e-5 && Stable>=.30-1.e-5;
            }
            if(!bFallback && !bCrossed)return false;
            if(!bVisible && !(bPartner && bCrossed) && Lead<=.65 && !bFallback)return false;
        }
        const bool bContent=bVisible || bStopped || (bPartner && bCrossed);
        Empty=bContent?0.:Empty+Step;
        if(Empty>.12 || ((Question.Preparation() || Question.Flight()) && !bVisible))return false;
        if(Question.Preparation() && Frame.Time+Lead<=Question.Due && Track.bWeapon &&
            (!Project(Next,Here,Track.Hand,Frame.Aspect).Inside(.08,.08,.92,.92) || !Clear(Frame,Next,Track.Hand)))return false;
        if(FMath::Abs(Lead-Span*.25)<1.e-5 || FMath::Abs(Lead-Span*.5)<1.e-5 || FMath::Abs(Lead-Span*.75)<1.e-5)
        {
            if((bVisible && FDirector::CanopyRisk(Frame.Controller,Next,Predicted)<.65) ||
                (bPartner && bCrossed && FDirector::CanopyRisk(Frame.Controller,Next,Body(Units[Receiver]))<.65))++Useful;
        }
        Last=Next;
        LastAt=Time;
    }
    if(Path.Staged() && From==0.)
    {
        Path.Blocking.bFallback=bKeptMain;
        if(Path.Blocking.bBridge && (!bRelay || !bCrossed))return false;
        if(Path.Blocking.bReveal)
        {
            if(Began<0.)return false;
            Path.Blocking.RevealAt=Began;
        }
    }
    return Useful>=2 && (!Path.Staged() || bKeptMain || bCrossed);
}

bool FStudio::Validate(const FFrame& Frame,FPlan& Plan,EMotion Motion,const FPose& End,double Speed) const
{
    const auto& Cap=Limits[int32(Motion)];
    FPath Trial;
    Trial.Motion=Motion;
    Trial.Start=Plan.Choice==EChoice::Cut?Plan.Pose:Frame.View;
    Trial.End=End;
    const FVector Travel=Eye(End)-Eye(Trial.Start);
    const auto Turn=(End.Look-Trial.Start.Look).GetNormalized();
    const double Angle=FMath::Sqrt(Turn.Yaw*Turn.Yaw+Turn.Pitch*Turn.Pitch);
    Trial.Axis=Travel.GetSafeNormal();
    Trial.Distance=Travel.Size()*.01;
    if(Trial.Distance>Cap.Travel+.00001 || Trial.Distance<.015 || Angle>10. ||
        FMath::Abs(End.FOV-Trial.Start.FOV)>.01 || End.Look.Roll!=0.)return false;
    if(Motion==EMotion::Run && Speed>0.)
    {
        Trial.Speed=FMath::Min(Cap.Speed,Speed);
        Trial.Brake=FMath::Max3(1.5,1.5*Trial.Speed/Cap.Accel,FMath::Sqrt(6.*Trial.Speed/Cap.Jerk));
        Trial.Cruise=Trial.Distance/Trial.Speed-.5*Trial.Brake;
        Trial.Duration=Trial.Cruise+Trial.Brake;
        if(Trial.Cruise<.12 || Trial.Duration>Cap.Longest ||
            !Safe(Frame,Eye(End),Eye(End)+Trial.Axis*(Trial.Speed*12.)))return false;
    }
    else Trial.Duration=MinimumTime(Motion,Trial.Distance,Angle);
    for(;Trial.Duration<=Cap.Longest+1.e-5;Trial.Duration+=.05)
    {
        if(Frame.Time+Trial.Duration>Plan.Question.Due)
        {
            const auto* Story=Plan.Question.Preparation()?Chain(Plan.Question.Id):nullptr;
            if(!Story || Plan.Choice!=EChoice::Cut)return false;
            if(Story->bRocket)
            {
                const double Flight=Story->RocketSeconds();
                if(!Plan.bClearFlight || Flight<1.05 || Trial.Duration>Story->Fact.Release-Frame.Time+Flight-.1 ||
                    Trial.Distance>1.10 || Motion!=EMotion::Reveal)return false;
            }
            else if(Story->Fact.Release+Trial.Duration>Story->Fact.Arrival-.65)return false;
        }
        Trial.WorstFlow=Trial.WorstAt=0.;
        if(CheckPath(Frame,Trial,Plan.Question,0.,Trial.Duration))
        {
            Plan.Path=Trial;
            Plan.bValid=true;
            Plan.Reject=nullptr;
            return true;
        }
        if(Trial.Brake>0. || Trial.WorstFlow<=Cap.Flow)return false;
    }
    return false;
}

void FStudio::ComposeEntry(const FFrame& Frame,FPlan& Plan) const
{
    const auto& Question=Plan.Question;
    const auto& Units=Frame.Battle.Units;
    if(!Units.IsValidIndex(Question.Near()) || Question.Finishing() || Plan.bRecall ||
        Plan.Card==ECard::Safe || !Plan.Reading.Near.bPresent)return;
    if(Stage.Mode.bMotion && (Plan.bRecovery || Question.Fallen || Question.Intent.bSite || (Question.bContext &&
        (Edit.Count(Frame.Now)>0 || Tempo.Forecast>=.36 || Edit.Credit<2.55))))return;
    if(Stage.Mode.bStories && !Question.bPayload && ExpectAnswer(Frame) && !Question.bMoving)return;
    const double Left=Edit.Credit-Plan.Request.Cost()-.35;
    if(Left<0. || (!Plan.Request.bResult && !Plan.Request.bDue && !Plan.Request.bOverride && Left<Edit.Reserve) ||
        Plan.Request.bBurst || Plan.Request.bFlight)return;
    if(Plan.Blocking.bDepth)
    {
        Plan.Request.bTravel=DepthMove(Frame,Plan);
        return;
    }
    const auto& Unit=Units[Question.Near()];
    const auto& Track=Tracks[Unit.Id];
    const FPose Start=Plan.Pose;
    const FVector Camera=Eye(Start);
    if(Stage.Mode.bMotion && Question.bContext && OpenFront(Frame,Plan))
    {
        Plan.Request.bTravel=true;
        return;
    }
    if(Stage.Mode.bMotion && !Question.bPayload && !Question.bRescue && StageEntry(Frame,Plan))
    {
        Plan.Request.bTravel=Plan.Path.Moving();
        return;
    }
    const auto Accept=[&](EMotion Motion,const FPose& End,double Speed=0.)
    {
        if(!Validate(Frame,Plan,Motion,End,Speed))return false;
        Plan.Request.bTravel=true;
        return true;
    };
    if(Track.bLeaving && Track.Reverse==0. && !Question.bPayload && !Question.bContext)
    {
        const double Depth=Plan.Reading.Near.Centre.Depth;
        const double Flow=FDirector::SurfaceSpeed(Start,Track.TravelAxis*100.,FVector::ZeroVector,Depth);
        const double TopSpeed=FMath::Min3(3.6,Track.Speed.Size2D()*.01,.315/FMath::Max(.01,Flow));
        if(TopSpeed<.55 || Track.TravelAxis.IsNearlyZero())return;
        for(double Speed:{TopSpeed,TopSpeed*.78,TopSpeed*.55})
        {
            const double BrakeTime=FMath::Max3(1.50,1.5*Speed/3.2,FMath::Sqrt(6.*Speed/10.));
            for(double Cruise:{1.75,1.2,.65,.25})
            {
                const double Travel=Speed*(Cruise+BrakeTime*.5)*100.;
                const auto End=At(Start,Camera+Track.TravelAxis*Travel,Start.Look);
                if(Accept(EMotion::Run,End,Speed))return;
            }
        }
        return;
    }
    const auto* Story=Question.Preparation()?Chain(Question.Id):nullptr;
    if(Question.bPayload && (!Story || !Plan.Reading.bLanding || (Story->bRocket && !Plan.bClearFlight)))return;
    if(!Units.IsValidIndex(Question.Secondary) && !Story)return;
    const bool bStreet=Question.bContext;
    const FVector Close=Body(Unit);
    const FVector Far=Story?Story->End+FVector(0,0,22.):Body(Units[Question.Secondary]);
    if(bStreet && Plan.Card!=ECard::C02 && !Track.bLeaving)
    {
        uint32 Action=0;
        for(const auto& Person:Units)
        {
            const auto& Other=Tracks[Person.Id];
            if(Person.Active() && (Other.bLeaving || (Other.Shot.Serial && Frame.Time-Other.Shot.At<2.) ||
                Person.Throwing()))Action|=FCombatWitness::Bit(Person.Id);
        }
        Action&=~Plan.Reading.People;
        const double Pitch=(Close-Camera).Rotation().Pitch;
        for(double Rise=55.;Action && Rise<=450.;Rise+=25.)
        {
            const FVector Elevated=Camera+FVector(0,0,Rise);
            const double Turn=(Close-Elevated).Rotation().Pitch-Pitch;
            if(FMath::Abs(Turn)>10.)break;
            const auto End=At(Start,Elevated,Start.Look+FRotator(Turn,0.,0.));
            const auto Final=Read(Frame,Question,End,true);
            if(!Final.bValid || !(Action&Final.People) || (Plan.Reading.Far.bPresent && !Final.Far.bPresent))continue;
            if(Accept(EMotion::Lift,End))
            {
                Plan.Path.RevealPeople=Action&Final.People;
                return;
            }
        }
    }
    if(!Story && !bStreet && !Track.bLeaving && !Question.bMoving)
    {
        for(double Travel:{36.,60.,80.,100.})
        {
            const auto End=At(Start,Camera+Start.Look.Vector()*Travel,Start.Look);
            const auto Final=Read(Frame,Question,End,true);
            if(!Final.bValid || (Plan.Reading.Bits&~Final.Bits&Question.Relevant()))continue;
            const bool bDetail=Question.bRescue && Final.Far.bOutcome &&
                (!Plan.Reading.Far.bOutcome || (Question.Stage==EFact::Aid &&
                 Final.Far.Size>=Plan.Reading.Far.Size*1.12 && Final.Near.Margin>=.16));
            const bool bNew=(Final.Bits&~Plan.Reading.Bits&Question.Relevant()&(Action|Relation|Result))!=0;
            if((bDetail || bNew) && Accept(EMotion::Push,End))return;
        }
    }
    const auto Foreground=Project(Start,Camera,Close,Frame.Aspect);
    const auto Back=Project(Start,Camera,Far,Frame.Aspect);
    const bool bPair=Plan.Reading.Far.bPresent || Story;
    const double Gap=Foreground.Horizontal-Back.Horizontal;
    if(Foreground.Depth<100. || Back.Depth<=Foreground.Depth+125. || FMath::Abs(Gap)>.62)return;
    const FVector Side=Start.Look.RotateVector(FVector::RightVector);
    const double Scale=2.*FMath::Tan(FMath::DegreesToRadians(.5*Start.FOV));
    const double Parallax=(1./Foreground.Depth-1./Back.Depth)/Scale;
    const double MaxDistance=bStreet?650.:110.;
    if(Parallax*MaxDistance<.035)return;
    for(double Sign:{Gap<0.?1.:-1.,Gap<0.?-1.:1.})
    {
        for(double Shift:{.085,.060,.036})
        {
            const double Distance=Shift/Parallax;
            if(Distance>MaxDistance || Distance<12.)continue;
            const FVector Point=Camera+Side*(Sign*Distance);
            const auto End=At(Start,Point,Start.Look);
            const auto Target=Project(End,Point,Far,Frame.Aspect);
            const auto Subject=Project(End,Point,Close,Frame.Aspect);
            if(!Target.Inside(.08,.08,.92,.9) || !Subject.Inside(.15,.12,.85,.86))continue;
            const double FinalGap=FMath::Abs(Subject.Horizontal-Target.Horizontal);
            if(bPair && (FinalGap<FMath::Abs(Gap)+.035 || FinalGap>.65))continue;
            const auto Final=Read(Frame,Question,End,true);
            if(!Final.bValid || !(Story?Final.bLanding:Final.Far.bPresent))continue;
            if((Plan.Reading.Bits&~Final.Bits&Question.Relevant())!=0)continue;
            if(!bPair && !(Final.Bits&(Relation|Front)))continue;
            if(Story && Story->bRocket)
            {
                if(Story->RocketSeconds()<1.05)return;
                FPlan EndFrame;
                if(!Framing(Frame,Question,End,Plan.Card,Plan.Variant,EndFrame) || !EndFrame.bClearFlight)continue;
            }
            if(Accept(bStreet?EMotion::District:EMotion::Reveal,End))
            {
                Plan.Path.RevealPeople=Final.People&~Plan.Reading.People;
                return;
            }
        }
    }
}

FPlan FStudio::Move(const FFrame& Frame,const FQuestion& Question,const FPlan& Hold,const FPlan& Alternative) const
{
    FPlan Best;
    Best.Question=Question;
    Best.Choice=EChoice::Move;
    Best.Card=Live.Card;
    Best.Reject=TEXT("no_reveal");
    const auto& Units=Frame.Battle.Units;
    if(!Live.bValid || Route.Moving() || ReserveFor(Question) || !Units.IsValidIndex(Question.Near()) ||
        !Hold.Reading.Near.bPresent || Edit.Read<.45 || Question.bPayload || Question.Finishing())return Best;
    if(Stage.Mode.bMotion && (Question.bContext || Question.Outcome()) && (Tempo.Forecast>=.36 ||
        Edit.Credit<2.35 || Edit.Count(Frame.Now)>=2 || Frame.Now-LastSafety<3.2))return Best;
    if(Stage.Mode.bStories && (Question.Intent.bSite || ExpectAnswer(Frame) || (Question.Intent.Level<=2 &&
        (Tempo.Forecast>=.32 || Edit.Credit<2.15) && !bDrifting && !Question.Intent.bInPlace)))return Best;
    const auto& Main=Units[Question.Near()];
    const auto& Track=Tracks[Main.Id];
    const FVector Camera=Eye(Frame.View);
    const FVector Centre=Body(Main);
    const FVector Side=Frame.View.Look.RotateVector(FVector::RightVector);
    if(Stage.Mode.bMotion && !Question.bRescue && !Question.Outcome() && Hold.bValid &&
        Edit.Read>=.65 && Frame.Now-Edit.Landed>1.4 && Frame.Time-Stage.PassedAt>1.2 &&
        (Live.Question.Id==Question.Id || SameLine(Question)) &&
        (Stage.Blocking.Form==EForm::Still || Live.Question.Id!=Question.Id))
    {
        FPlan Staged=Hold;
        Staged.Choice=EChoice::Move;
        Staged.bBridge=true;
        const auto& Angle=Stage.Blocking;
        if(Angle.bDepth && !Stage.Read.bPassed && Question.Includes(Angle.From) && Question.Includes(Angle.To) &&
            (Hold.Reading.Bits&Relation) && Stage.Read.bShared && Units[Angle.To].Active() && Units[Angle.From].Active())
        {
            const auto& Answer=Tracks[Angle.To].Shot;
            if(Answer.VisualFire() && Answer.Target==Angle.From && Frame.Time-Answer.At<.65)
            {
                Staged.Blocking=Angle;
                if(!DepthMove(Frame,Staged))Staged.Blocking=Hold.Blocking;
            }
        }
        if(Staged.Path.Moving() || (DirectBeat(Frame,Staged) && Staged.Path.Moving()))
        {
            Staged.Pose=Staged.Path.End;
            Score(Frame,Staged);
            if(Staged.bValid)return Staged;
        }
    }
    const auto Try=[&](const FPose& End,EMotion Motion,ECard Card)
    {
        FPlan Test;
        Test.Choice=EChoice::Move;
        Test.Pose=End;
        Test.Card=Card;
        Test.Question=Question;
        Test.bBridge=true;
        Test.Reading=Read(Frame,Question,End,true);
        const uint32 New=Test.Reading.Bits&~Hold.Reading.Bits&Question.Relevant();
        if(!Test.Reading.bValid || !New)return false;
        if(Motion==EMotion::Push && !(New&(Result|Action|Relation)))return false;
        if((Motion==EMotion::Lift || Motion==EMotion::District || Motion==EMotion::Reveal) &&
            !(New&(Relation|Front|Direction)))return false;
        if(!Validate(Frame,Test,Motion,End)){Best.Reject=TEXT("path_unsafe");return false;}
        Test.ReadAt=Test.Path.Duration;
        Score(Frame,Test);
        if(Prefer(Test,Best,true))Best=Test;
        return true;
    };
    if(!Question.bContext && Hold.Reading.DetailScale() && Track.bLeaving && Track.Reverse==0. &&
       (Question.bMoving || (Live.Question.Includes(Main.Id) && bDrifting)))
    {
        const FVector Lead=(Track.Speed*.26).GetClampedToMaxSize(105.);
        const FVector Axis=Track.TravelAxis;
        const double Range=FMath::Clamp(FVector::DotProduct(Track.Speed,Axis)*1.15+Lead.Size2D(),100.,650.);
        for(double Factor:{1.,.75,.50})
        {
            FPlan Follow;
            Follow.Question=Question;
            Follow.Pose=At(Frame.View,Camera+Axis*(Range*Factor),Frame.View.Look);
            Follow.Card=Live.Card;
            Follow.Choice=EChoice::Move;
            Follow.Reading=Hold.Reading;
            if(!Follow.Reading.bValid || (!bDrifting && Hold.bValid))continue;
            Follow.bBridge=true;
            if(!Validate(Frame,Follow,EMotion::Run,Follow.Pose))continue;
            Follow.Quality+=.15;
            Score(Frame,Follow);
            if(Prefer(Follow,Best,true))Best=Follow;
            break;
        }
        if(Best.bValid)return Best;
    }
    if(!SameLine(Question) && !Question.bContext)return Best;
    const bool bHiddenPartner=Units.IsValidIndex(Question.Secondary) && !(Hold.Reading.Bits&Relation) &&
        (Question.Optional&Relation) && !Question.bRescue;
    if(bHiddenPartner || (Question.bContext && !Hold.Reading.bValid && Units.IsValidIndex(Question.Secondary)))
    {
        const auto& Other=Units[Question.Secondary];
        const FVector Distant=Body(Other);
        const FVector Anticipated=Distant+Tracks[Other.Id].Speed*.30;
        if(Tracks[Other.Id].bLeaving && Project(Frame.View,Camera,Anticipated,Frame.Aspect).Inside() &&
            Clear(Frame,Frame.View,Anticipated) && !Hold.Reading.Far.bPresent)return Best;
        const auto First=Project(Frame.View,Camera,Centre,Frame.Aspect);
        const auto Second=Project(Frame.View,Camera,Distant,Frame.Aspect);
        const bool bStreet=Question.bContext;
        const double Limit=bStreet?800.:120.;
        const double Step=bStreet?25.:5.;
        for(double Sign:{-1.,1.})
        {
            for(double Distance=12.;Distance<=Limit+.01;Distance+=Step)
            {
                const FVector Offset=Side*(Sign*Distance);
                const FPose End=At(Frame.View,Camera+Offset,Frame.View.Look);
                const auto Near=Project(End,Camera+Offset,Centre,Frame.Aspect);
                const auto Far=Project(End,Camera+Offset,Distant,Frame.Aspect);
                const double Shift=FMath::Abs((Near.Horizontal-Far.Horizontal)-(First.Horizontal-Second.Horizontal));
                if(!bStreet && Shift<.035)continue;
                if(!bStreet && Shift>.22)break;
                if(!Near.Inside() || !Far.Inside() || !Clear(Frame,End,Distant))continue;
                if(!Try(End,bStreet?EMotion::District:EMotion::Reveal,bStreet?ECard::C01:ECard::B01))continue;
                if(!bStreet)
                {
                    for(double Fine=FMath::Max(12.,Distance-4.);Fine<Distance;Fine+=1.)
                    {
                        const FVector Refined=Camera+Side*(Sign*Fine);
                        if(Try(At(Frame.View,Refined,Frame.View.Look),EMotion::Reveal,ECard::B01))break;
                    }
                }
                break;
            }
        }
        if(!Best.bValid && (Question.Debt || Question.bContext || Main.Position.Valid()))
        {
            for(double Rise=25.;Rise<=450.;Rise+=15.)
            {
                const FVector Position=Camera+FVector(0,0,Rise);
                auto Look=Frame.View.Look;
                Look.Pitch+=((Centre-Position).Rotation()-(Centre-Camera).Rotation()).GetNormalized().Pitch;
                if(FMath::Abs(Look.Pitch-Frame.View.Look.Pitch)>10.)break;
                const FPose End=At(Frame.View,Position,Look);
                if(Clear(Frame,End,Distant) && Try(End,EMotion::Lift,ECard::B04))break;
            }
        }
    }
    if(!Best.bValid && (Question.bRescue || Question.Outcome() || (Question.Optional&Action)))
    {
        for(double Distance:{30.,55.,80.,100.})
            if(Try(At(Frame.View,Camera+Frame.View.Look.Vector()*Distance,Frame.View.Look),EMotion::Push,Live.Card))break;
    }
    if(!Best.bValid && Alternative.bValid && Alternative.bBridge &&
       FVector::Dist(Camera,Eye(Alternative.Pose))<=280. && FMath::Abs(Frame.View.FOV-Alternative.Pose.FOV)<.01)
        Try(Alternative.Pose,EMotion::Join,Alternative.Card);
    return Best;
}

void FStudio::Brake(const FFrame& Frame,const TCHAR* Why)
{
    if(!Route.Moving() || Route.bBraking || Route.bCoasting)return;
    auto Short=Route;
    bool bShort=Short.SoftenStop();
    if(Stage.Mode.bMotion)
    {
        const bool bOriginal=SafeLanding(Frame,Route,Route.Elapsed,false);
        if(bShort && Route.Staged() && !SafeLanding(Frame,Short,Route.Elapsed,bOriginal))
            bShort=!bOriginal && SafeLanding(Frame,Short,Route.Elapsed,false);
        if(Frame.bTrace)
            UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_stop t=%.4f shadow=%d beat_id=%d reason=%s action=%s elapsed=%.3f remaining=%.3f planned=%.3f"),
                Frame.Time,int32(Frame.bShadow),Stage.Beat,Why,bShort?TEXT("brake"):bOriginal?TEXT("coast"):TEXT("guard"),
                Route.Elapsed,Route.Duration-Route.Elapsed,bShort?Short.Duration-Short.Elapsed:Route.Duration-Route.Elapsed);
        if(!bShort)
        {
            Route.bCoasting=bOriginal;
            Stop=bOriginal?TEXT("settle_end"):TEXT("guard_path");
            return;
        }
    }
    Stop=Why;
    if(!bShort){Route.bBraking=true;return;}
    Route=Short;
    if(Route.Brake>0.)
        Route.End=At(Route.Start,Eye(Route.Start)+Route.Axis*(Route.Distance*100.),Route.Start.Look);
    Frame.Cine.TargetPose=PoseAt(Route,Route.Duration);
    Frame.Cine.TransitionDuration=Route.Duration;
    Frame.Cine.BrakeReach=FVector::Dist(Eye(Frame.View),Eye(Frame.Cine.TargetPose));
}

void FStudio::AdvanceMotion(FFrame& Frame)
{
    Requested=Frame.View;
    if(bAppliedCut){Requested=Live.Pose;return;}
    if(!MovingNow())return;
    if(Live.Question.bCancelled && Route.Elapsed==0.)
    {
        Route={};
        Frame.Cine.bTransitioning=false;
        Frame.Cine.TargetPose=Frame.View;
        Stop=TEXT("cancelled");
        return;
    }
    if(Frame.Battle.Units.IsValidIndex(Live.Question.Near()))
    {
        const auto& Track=Tracks[Live.Question.Near()];
        const bool bReverse=Track.bLeaving && FVector::DotProduct(Track.TravelAxis,Route.Axis)<-.2;
        if(Route.Motion==EMotion::Run && (Track.Slow>=.35 || bReverse))
            Brake(Frame,bReverse?TEXT("reverse"):TEXT("stopped"));
    }
    if(Frame.Now>=NextCheck || Stage.bGeometryRisk)
    {
        NextCheck=Frame.Now+.1;
        const bool bCheckAll=Route.Staged() || Stage.bGeometryRisk;
        Stage.bGeometryRisk=false;
        if(Route.Staged() && Route.Blocking.bBridge && Frame.Battle.Units.IsValidIndex(Route.Blocking.To) &&
            (!Frame.Battle.Units[Route.Blocking.To].Active() || (Stage.Read.bSecond && !Stage.Read.bPassed &&
            !(Stage.Visible&FCombatWitness::Bit(Route.Blocking.To)) && Route.Elapsed>.45)))
            Brake(Frame,TEXT("handoff_lost"));
        if(Route.bCoasting && !SafeLanding(Frame,Route,Route.Elapsed,false))Route.bCoasting=false;
        if(!CheckPath(Frame,Route,Live.Question,Route.Elapsed,bCheckAll?Route.Duration:FMath::Min(Route.Duration,Route.Elapsed+.75)))
            Brake(Frame,TEXT("path_risk"));
    }
    const double Interval=Frame.Step>0. && LastPointTime>=0.?Frame.Now-LastPointTime:Frame.Step;
    const int32 Steps=FPath::Substeps(Interval);
    for(int32 Index=0;Index<Steps && Route.Moving();++Index)
    {
        Route.Advance(Interval/Steps);
        const auto Pose=PoseAt(Route,Route.Elapsed);
        if(Route.Staged()?!ClearSegment(Frame,Eye(Requested),Eye(Pose),0.):
            !Safe(Frame,Eye(Requested),Eye(Pose)))
        {
            Route.Elapsed=Route.Duration;
            Stop=TEXT("blocked");
            bUnsafe=!Safe(Frame,Eye(Requested),Eye(Requested));
            bChanged=true;
            break;
        }
        Requested=Pose;
    }
    if(!Route.Moving())
    {
        Edit.Landed=Frame.Now;
        if(!Route.bBraking && !Route.bCoasting && !bUnsafe && !bChanged)Stop=TEXT("landed");
        Frame.Cine.BrakeReach=0.;
        Frame.Cine.bTransitioning=false;
        Frame.Cine.TargetPose=Requested;
    }
}
}
