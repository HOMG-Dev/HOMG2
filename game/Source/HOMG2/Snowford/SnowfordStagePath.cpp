#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"

namespace SnowfordLens
{
static double StageEase(double Unit)
{
    const double Alpha=FMath::Clamp(Unit,0.,1.);
    return Alpha*Alpha*Alpha*(10.-15.*Alpha+6.*Alpha*Alpha);
}

double FPath::Clock(double Time) const
{
    if(BrakeAt<0. || Time<=BrakeAt)return Time;
    const double Alpha=FMath::Min(1.,(Time-BrakeAt)/EaseOut);
    return BrakeAt+EaseOut*Alpha*(1.-Alpha*Alpha*(1.-.5*Alpha));
}

double FPath::Gaze(double Time) const
{
    return Staged()?StageEase((Clock(Time)-GazeStart)/GazeDuration):Fraction(Time);
}

FVector FPath::Position(const FVector& Origin,const FVector& Target,double Progress) const
{
    if(ArcRadians<=.0001)return FMath::Lerp(Origin,Target,Progress);
    const double Half=ArcRadians*.5;
    const double Angle=ArcRadians*(Progress-.5);
    const double Radius=FVector::Dist(Origin,Target)*.5/FMath::Sin(Half);
    return (Origin+Target)*.5+Radius*(Axis*FMath::Sin(Angle)+Bend*(FMath::Cos(Angle)-FMath::Cos(Half)));
}

bool FPath::FitsKinematics(double Decel) const
{
    if(!Staged())return false;
    const auto& Limit=Limits[int32(Motion)];
    const double Angle=(End.Look-Start.Look).GetNormalized().Euler().Size();
    const double Span=Decel>0.?Decel:Duration;
    const int32 Steps=FMath::CeilToInt(Span*120.);
    for(int32 Index=0;Index<=Steps;++Index)
    {
        const double Unit=double(Index)/Steps;
        const double Time=Decel>0.?Elapsed+Decel*Unit*(1.-Unit*Unit*(1.-.5*Unit)):Unit*Span;
        const double Rate=Decel>0.?1.-Unit*Unit*(3.-2.*Unit):1.;
        const double Accel=Decel>0.?-6.*Unit*(1.-Unit)/Decel:0.;
        const double Jerk=Decel>0.?(12.*Unit-6.)/(Decel*Decel):0.;
        const auto Derivatives=[&](double At,double Seconds)
        {
            const double Alpha=(Time-At)/Seconds;
            if(Alpha<0. || Alpha>1.)return FVector::ZeroVector;
            const double First=30.*FMath::Square(Alpha*(1.-Alpha))/Seconds;
            const double Second=60.*Alpha*(1.-Alpha)*(1.-2.*Alpha)/(Seconds*Seconds);
            const double Third=60.*(1.-6.*Alpha*(1.-Alpha))/(Seconds*Seconds*Seconds);
            return FVector(First*Rate,Second*Rate*Rate+First*Accel,
                Third*Rate*Rate*Rate+3.*Second*Rate*Accel+First*Jerk);
        };
        const auto Body=Derivatives(BodyStart,BodyDuration);
        const auto Turn=Derivatives(GazeStart,GazeDuration)*Angle;
        const double Curve=ArcRadians*Body.X;
        const double LinearAccel=Distance*FMath::Sqrt(FMath::Square(Body.Y)+FMath::Square(Curve*Body.X));
        const double LinearJerk=Distance*FMath::Sqrt(FMath::Square(Body.Z-Curve*Curve*Body.X)+
            FMath::Square(3.*Curve*Body.Y));
        if(Body.X*Distance>Limit.Speed+.0001 || LinearAccel>Limit.Accel+.0001 || LinearJerk>Limit.Jerk+.0001 ||
            Turn.X>Limit.Turn+.0001 || FMath::Abs(Turn.Y)>Limit.TurnAccel+.0001 ||
            FMath::Abs(Turn.Z)>Limit.TurnJerk+.0001)return false;
    }
    return true;
}

FVector FTrack::PathOffset(const FCombatFighter& Runner,double Lead) const
{
    if(!bLeaving || Reverse>0. || Fast<.18 || Lead<=0.)return FVector::ZeroVector;
    if(!Runner.HasRoute())return Speed*FMath::Min(Lead,.65);
    double Range=FMath::Min(Lead,1.55)*Speed.Size2D();
    FVector Position=Runner.Foot;
    for(int32 Index=Runner.Step;Index<Runner.Path.Num() && Range>0.;++Index)
    {
        const auto& Waypoint=Runner.Path[Index];
        const double Segment=FVector::Dist2D(Position,Waypoint);
        if(Segment>Range)
            return FMath::Lerp(Position,Waypoint,Range/Segment)-Runner.Foot;
        Position=Waypoint;
        Range-=Segment;
    }
    return Position-Runner.Foot;
}

bool FTrack::RunsInto(const FCombatFighter& Runner,const FVector& Camera) const
{
    const FVector Offset=Camera-Runner.Foot;
    if(Offset.Z<0. || Offset.Z>208.)return false;
    if(Offset.SizeSquared2D()<FMath::Square(68.))return true;
    if(!bLeaving || Reverse>0. || Fast<.18)return false;
    const double Pace=FMath::Max(Speed.Size2D(),Runner.Move.Size2D());
    double Left=Pace*1.25;
    if(Pace<90. || Offset.SizeSquared2D()>FMath::Square(Left+86.))return false;
    const double Measured=Runner.Move.SizeSquared2D();
    if(Measured>=FMath::Square(90.))
    {
        const double Closest=FMath::Clamp(Offset.Dot(Runner.Move)/Measured,0.,1.16);
        if(Closest>0. && (Offset-Runner.Move*Closest).SizeSquared2D()<FMath::Square(80.))return true;
    }
    FVector Start=Runner.Foot;
    const auto Crosses=[&](const FVector& End)
    {
        const FVector Step=(End-Start).GetSafeNormal2D();
        const double Range=FMath::Min(Left,FVector::Dist2D(Start,End));
        const double Closest=FMath::Clamp((Camera-Start).Dot(Step),0.,Range);
        const bool bHit=Closest>0. && FVector::DistSquared2D(Camera,Start+Closest*Step)<FMath::Square(86.);
        Left-=Range;
        Start=End;
        return bHit;
    };
    if(!Runner.HasRoute())return Crosses(Start+Speed*1.25);
    for(int32 Index=Runner.Step;Index<Runner.Path.Num() && Left>0.;++Index)
        if(Crosses(Runner.Path[Index]))return true;
    return false;
}

bool FStudio::ClearSegment(const FFrame& Frame,const FVector& From,const FVector& To,double Lead) const
{
    if(!Safe(Frame,From,To) || FallenBlocks(Frame.Fallen,From,To))return false;
    for(const auto& Person:Frame.Battle.Units)
    {
        const auto Point=Body(Person);
        if(FMath::PointDistToSegmentSquared(Point,From,To)<FMath::Square(68.))return false;
        if(Lead<=0. || Lead>.65 || !Person.Active() || !Tracks[Person.Id].bLeaving)continue;
        const FVector Future=Point+Tracks[Person.Id].Speed*Lead;
        if(FMath::PointDistToSegmentSquared(Future,From,To)<FMath::Square(82.))return false;
    }
    return true;
}

bool FStudio::SafeLanding(const FFrame& Frame,const FPath& Path,double From,bool bRequireActor) const
{
    FPose Last=PoseAt(Path,From);
    const double Span=Path.Duration-From;
    const int32 Count=FMath::Max(1,FMath::CeilToInt(Span/.045));
    const int32 First=Path.Blocking.From;
    const int32 Second=Path.Blocking.To;
    for(int32 Index=1;Index<=Count;++Index)
    {
        const double Lead=Span*Index/Count;
        const auto Next=PoseAt(Path,From+Lead);
        if(!ClearSegment(Frame,Eye(Last),Eye(Next),Lead))return false;
        if(bRequireActor && (Index==Count || Index*2==Count) &&
            !FutureClear(Frame,Next,First,Lead) && !(Path.Blocking.bBridge &&
            Frame.Battle.Units.IsValidIndex(Second) && Frame.Battle.Units[Second].Active() &&
            FutureClear(Frame,Next,Second,Lead)))return false;
        Last=Next;
    }
    return true;
}

bool FStudio::StageRoute(const FFrame& Frame,FPlan& Plan,const FPose& End,EMotion Motion,
    const FBlocking& Blocking,double Bend) const
{
    const auto& Cap=Limits[int32(Motion)];
    FPath Trial;
    Trial.Start=Plan.Choice==EChoice::Cut?Plan.Pose:Frame.View;
    Trial.End=End;
    Trial.Motion=Motion;
    Trial.Blocking=Blocking;
    const auto Offset=Eye(End)-Eye(Trial.Start);
    Trial.Distance=Offset.Size()*.01;
    Trial.Axis=Offset.GetSafeNormal();
    if(FMath::Abs(Bend)>.001 && Trial.Distance>.1)
    {
        Trial.ArcRadians=FMath::DegreesToRadians(FMath::Abs(Bend));
        Trial.Bend=FVector::CrossProduct(Trial.Axis,FVector::UpVector).GetSafeNormal()*FMath::Sign(Bend);
        if(Trial.Bend.IsNearlyZero())return false;
        Trial.Distance*=.5*Trial.ArcRadians/FMath::Sin(.5*Trial.ArcRadians);
    }
    const double Angle=(End.Look-Trial.Start.Look).GetNormalized().Euler().Size();
    if((Trial.Distance<.015 && Angle<2.5) || Angle>10. || Trial.Distance>Cap.Travel ||
        FMath::Abs(End.FOV-Trial.Start.FOV)>.01 || FMath::Abs(End.Look.Roll)>.001)return false;
    const bool bPan=Trial.Distance<.015;
    const bool bLead=Blocking.Order==EOrder::Open || Blocking.Form==EForm::Passage;
    const double Phase=bPan || Angle<.5?0.:bLead?.18:.30;
    const double BodyTime=MinimumTime(Motion,Trial.Distance,0.);
    const double LookTime=MinimumTime(Motion,0.,Angle);
    Trial.BodyStart=bLead?Phase:0.;
    Trial.GazeStart=bLead?0.:Phase;
    Trial.Duration=FMath::Max3(BodyTime+Trial.BodyStart,LookTime+Trial.GazeStart,
        Motion==EMotion::Join?1.65:Motion==EMotion::Lift?2.7:2.15);
    if(Trial.Duration>Cap.Longest+.00001)return false;
    Trial.Duration=FMath::Min(Cap.Longest,Trial.Duration+.12);
    for(;;)
    {
        if(Frame.Time+Trial.Duration>Plan.Question.Due)return false;
        Trial.BodyDuration=Trial.Duration-Trial.BodyStart;
        Trial.GazeDuration=Trial.Duration-Trial.GazeStart;
        if(Blocking.Order==EOrder::Watch && Trial.BodyDuration>BodyTime+.27)Trial.BodyDuration-=.24;
        if(bLead && Trial.GazeDuration>LookTime+.19)Trial.GazeDuration-=.16;
        Trial.WorstFlow=Trial.WorstAt=0.;
        if(Trial.FitsKinematics() && CheckPath(Frame,Trial,Plan.Question,0.,Trial.Duration))
        {
            if(!Trial.Blocking.bFallback)
            {
                auto Escape=Trial;
                Escape.Elapsed=Trial.Duration*.24;
                if(!Escape.SoftenStop() || !SafeLanding(Frame,Escape,Escape.Elapsed,true))return false;
                const auto Halt=PoseAt(Escape,Escape.Duration);
                if(!FutureClear(Frame,Halt,Blocking.From,0.))return false;
            }
            Plan.Path=Trial;
            Plan.Blocking=Trial.Blocking;
            Plan.Reject=nullptr;
            Plan.bValid=true;
            return true;
        }
        if(Trial.Duration>=Cap.Longest-.0001 || (Trial.WorstFlow>0. && Trial.WorstFlow<Cap.Flow))return false;
        Trial.Duration=FMath::Min(Cap.Longest,Trial.Duration+.15);
    }
}
}
