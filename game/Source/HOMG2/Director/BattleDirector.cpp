#include "Director/BattleDirector.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
using BattleCinema::EScale;

double Saturate(double Value)
{
    return FMath::Clamp(Value,0.,1.);
}

double Turn(double From,double To)
{
    return FRotator::NormalizeAxis(To-From);
}

double Toward(double From,double To,double Dt,double Rate)
{
    return FMath::Lerp(From,To,1.-FMath::Exp(-Rate*Dt));
}
}

void FBattleDirector::Reset(double Now)
{
    *this=FBattleDirector();
    LastActivity=Now;
    bTrace=FParse::Param(FCommandLine::Get(),TEXT("SnowfordDirectorTrace"));
}

void FBattleDirector::MarkPlayerActivity(double Now)
{
    LastActivity=Now;
    if(bActive)Reset(Now);
}

bool FBattleDirector::Tick(IDirectorCameraHost& Host,const IDirectorObservation* Scene,
    float DeltaSeconds,double Now,bool bAllowed,bool bHoldOverview)
{
    if(!bAllowed || !Scene || Scene->View().bDeploying || Scene->View().Units.IsEmpty() ||
        Scene->View().Units.Num()>BattleCinema::FField::Capacity)
    {
        MarkPlayerActivity(Now);
        return false;
    }
    if(Host.Paused() || DeltaSeconds<=0.f)return bActive;
    if(!bActive && Now-LastActivity<3.)return false;

    bCut=false;
    const auto& World=Scene->View();
    const double Dt=FMath::Min(.12,double(DeltaSeconds));
    Aspect=FMath::Clamp(Host.Aspect(),.4,5.);
    if(!bActive)
    {
        Rig.Pose=Host.ReadPose();
        Field.Sample(*Scene,0.);
        LastWide=Field.Formation;
        Begin(World.bFinished?EScale::End:EScale::Overview,*Scene);
        bActive=true;
        Observe(*Scene,0.);
    }
    else
    {
        Elapsed+=Dt;
        SurveyClock+=Dt;
        if(SurveyClock>=.16 || (World.bFinished && !bFinishing))
        {
            Field.Sample(*Scene,SurveyClock);
            Field.Follow(*Scene,SurveyClock);
            Observe(*Scene,SurveyClock);
            SurveyClock=0.;
        }
        Direct(*Scene,Dt,bHoldOverview);
        Goal=BattleCinema::Compose(Field,Pass,Aspect,Rig.Lift,Rig.Detour);
        Rig.Glide(*Scene,Goal,Dt);
    }
    Host.Apply(Rig.Pose,bCut);
    if(bTrace)Trace(Host,World,DeltaSeconds);
    return true;
}

void FBattleDirector::Begin(EScale Scale,const IDirectorObservation& Scene)
{
    const auto Previous=Pass;
    Pass={};
    Pass.Sequence=Previous.Sequence+1;
    Pass.Scale=Scale;
    Rig.Lift=Rig.Detour=0.;
    const auto& Line=Field.Front;
    const auto& Formation=Field.Formation;
    if(Scale==EScale::Overview || Scale==EScale::End)
    {
        if(Previous.Scale!=EScale::Overview && Previous.Scale!=EScale::End)
            Field.Remember(Elapsed,Previous.NearSide);
        // The overview stays aligned with the deployment map. Neither team
        // swaps sides just because somebody turned or changed targets.
        Pass.Axis=-90.;
        Pass.Sweep=Previous.NearSide==0?1.:-1.;
        Pass.BaseBearing=Previous.Sequence==0?0.:Pass.Sweep*5.;
        Pass.Elevation=Scale==EScale::End?47.:52.;
        Pass.Duration=Scale==EScale::End?9.:4.4+1.6*Context+.8*Saturate(Formation.Spread/20000.);
    }
    else
    {
        Pass.NearSide=Previous.Scale==EScale::Overview?Field.ReceivingSide(Elapsed):Previous.NearSide;
        if(Previous.Scale==EScale::Return && Scale==EScale::Flank)
        {
            Pass.NearSide=1-Pass.NearSide;
            Pass.bCrossing=true;
        }
        const int32 Side=Pass.NearSide;
        const auto& NearBank=Line.Side[Side];
        const auto Across=Line.Side[1].Point-Line.Side[0].Point;
        const double Axis=Across.Rotation().Yaw-90.;
        // Choose the face of the line that requires the smaller turn on entry
        // and then keep that hemisphere through the entire encounter.
        Pass.Axis=Previous.Scale==EScale::Overview?
            (FMath::Abs(Turn(Rig.Pose.Look.Yaw,Axis))>90.?Axis+180.:Axis):Previous.Axis;
        const auto Right=FRotator(0.,Pass.Axis+90.,0.).Vector();
        const double Sign=(Right.Dot(Across)<0.?-1.:1.)*(Side==0?-1.:1.);
        const double Length=Line.Separation();
        const double Long=FMath::SmoothStep(1700.,13400.,Length);
        const double Speed=Saturate(NearBank.Velocity.Size()/480.);
        const bool bBoth=Scale!=EScale::Flank || Line.SharedFrame()>.5;
        Pass.bInside=Field.People[NearBank.Core].bInside ||
            (bBoth && Field.People[Line.Side[1-Side].Core].bInside);
        if(Scale==EScale::Front)
        {
            Pass.BaseBearing=Sign*(12.+24.*Long);
            Pass.Elevation=40.-13.*Long;
            Pass.Sweep=Sign;
            Pass.Drift=18.+Long*10.;
            Pass.Duration=3.8+3.7*Line.Contact+1.2*FMath::Max(0.,Line.Closing)-1.7*Long;
        }
        else if(Scale==EScale::Flank)
        {
            // Travel into the open side of the engagement. When soldiers are
            // facing slightly away from the line, favour their actual faces.
            const double FaceYaw=(-NearBank.Facing).Rotation().Yaw;
            const double FaceAngle=Turn(Pass.Axis,FaceYaw);
            const double Bearing=Sign*(28.+26.*FMath::SmoothStep(900.,3200.,Length));
            Pass.BaseBearing=FMath::Clamp(Bearing+FMath::Clamp(Turn(Bearing,FaceAngle),-15.,15.)*.58,-61.,61.);
            Pass.Elevation=21.+8.*Speed+4.*(1.-Long);
            Pass.Sweep=Sign;
            Pass.Drift=18.+Speed*8.;
            Pass.Duration=5.+3.*Line.Contact+Speed*2.1+NearBank.Pressure*1.5;
        }
        else
        {
            Pass.BaseBearing=Sign*14.;
            Pass.Sweep=-Sign;
            Pass.Elevation=31.;
            Pass.Drift=28.;
            Pass.Duration=2.6+2.9*Line.Contact;
        }
        BattleCinema::Scout(Scene,Field,Pass,Aspect);
    }
    Goal=BattleCinema::Compose(Field,Pass,Aspect);
}

void FBattleDirector::Observe(const IDirectorObservation& Scene,double Dt)
{
    const auto& Formation=Field.Formation;
    const auto& World=Scene.View();
    const BattleCinema::FFraming Frame(Rig.Pose,Aspect);
    OnScreen[0]=OnScreen[1]=0;
    for(const auto& Unit:World.Units)
        if(Unit.Active() && Frame.Contains(Field.People[Unit.Id].Point,.93))++OnScreen[Unit.Team];

    Coverage=1.;
    double Movement=0.;
    for(int32 Team=0;Team<2;++Team)
    {
        if(!Formation.Count[Team])continue;
        Coverage=FMath::Min(Coverage,double(OnScreen[Team])/Formation.Count[Team]);
        Movement+=FVector::Dist2D(Formation.Team[Team],LastWide.Team[Team]);
    }
    const double NeedWidth=FMath::Max(4050.,Formation.Spread*.68);
    bWide=Coverage>.92 && Rig.Pose.Radius>NeedWidth && Rig.Pose.Look.Pitch< -30.;
    if(bWide)
    {
        LastWide=Formation;
        SinceWide=0.;
    }
    else SinceWide+=Dt;
    const double Change=FMath::Abs(LastWide.Count[0]-Formation.Count[0])+
        FMath::Abs(LastWide.Count[1]-Formation.Count[1]);
    Context=Saturate(SinceWide/22.+.22*Saturate(Movement/4800.)+.08*Change+.12*(1.-Coverage));
    if(Pass.Scale==EScale::Overview || Pass.Scale==EScale::End)return;

    const auto& Line=Field.Front;
    const bool bFlank=Pass.Scale==EScale::Flank;
    const auto& NearBank=Line.Side[Pass.NearSide];
    const bool bBoth=!bFlank || Line.SharedFrame()>.5;
    Pass.bInside=Field.People[NearBank.Core].bInside ||
        (bBoth && Field.People[Line.Side[1-Pass.NearSide].Core].bInside);
    const auto Axis=(Line.Side[1].Point-Line.Side[0].Point);
    const double AxisChange=Turn(Pass.Axis,Axis.Rotation().Yaw-90.);
    // A pair crossing at arm's length must not turn the camera through 180°.
    if(Axis.Size2D()>800. && FMath::Abs(AxisChange)<79.)
        Pass.Axis+=FMath::Clamp(AxisChange*.21,-Dt*5.,Dt*5.);
    // The far bank is expected to be off screen at the beginning of a
    // pullback. Do not confuse that with a house masking the intended view.
    const bool bInPosition=Rig.Pose.Radius<Goal.Radius*1.55 &&
        Frame.Contains(Field.People[NearBank.Core].Point,.95) &&
        (!bBoth || Frame.Contains(Field.People[Line.Side[1-Pass.NearSide].Core].Point,.97));
    const double Light=bInPosition?BattleCinema::Readability(Scene,Field,Pass,Rig.Pose,Aspect):1.;
    Pass.Openness=Toward(Pass.Openness,Light,Dt,3.);
    const bool bOccluded=Pass.Openness<(bBoth?.56:.47);
    Pass.Hidden=FMath::Max(0.,Pass.Hidden+Dt*(bOccluded?1.:-1.6));
    BattleCinema::Anticipate(Scene,Field,Pass,Aspect,Dt,Rig);
}

bool FBattleDirector::TryReverse(const IDirectorObservation& Scene)
{
    // Only borrow the end of a completed frontal take. Keep close exchanges
    // in the two-shot and never cut to a stationary soldier's back.
    const auto& Line=Field.Front;
    if(Pass.bReverse || Pass.bCrossing || Elapsed-LastCut<35. || Line.SharedFrame()>0. || Context>.9)return false;
    const auto& Person=Field.People[Line.Side[Pass.NearSide].Core];
    if(Person.Velocity.Dot(Person.Forward)<100. ||
        (Rig.Pose.Eye()-Person.Point).GetSafeNormal2D().Dot(Person.Forward)<.25)return false;

    auto Tail=Pass;
    Tail.bReverse=true;
    Tail.Sequence++;
    Tail.Age=Tail.Dwell=Tail.Hidden=Tail.Settling=0.;
    Tail.Openness=1.;
    Tail.Duration=3.2;
    Tail.Drift=12.;
    Tail.Elevation=22.;
    const double Heading=Turn(Pass.Axis,Person.Forward.Rotation().Yaw);
    const double Sign=Heading<0.?-1.:1.;
    Tail.Sweep=-Sign;
    // Check nearby positions on the same side of the line. If the street
    // behind the runner is blocked, continue the existing pullback.
    for(double Bearing:{FMath::Clamp(FMath::Abs(Heading),18.,60.),68.,43.})
    {
        Tail.BaseBearing=Sign*Bearing;
        const auto View=BattleCinema::Compose(Field,Tail,Aspect);
        const auto Eye=View.Eye();
        if((Person.Point-Eye).GetSafeNormal2D().Dot(Person.Forward)<.55 ||
            !Scene.ClearTravel(Eye,Eye) || Scene.Transmission(Eye,Person.Point)<.7 ||
            !BattleCinema::FFraming(View,Aspect).Contains(Person.Point,.84))continue;
        Pass=Tail;
        Rig=BattleCinema::FRig{};
        Rig.Pose=View;
        LastCut=Elapsed;
        bCut=true;
        return true;
    }
    return false;
}

void FBattleDirector::Direct(const IDirectorObservation& Scene,double Dt,bool bHoldOverview)
{
    Pass.Age+=Dt;
    const auto& Line=Field.Front;
    const auto& World=Scene.View();
    const double ScaleError=FMath::Abs(FMath::Loge(Rig.Pose.Radius/Goal.Radius));
    const double Offset=FVector::Dist(Rig.Pose.Pivot,Goal.Pivot)/Goal.Radius;
    const double Direction=FMath::Abs(Turn(Rig.Pose.Look.Yaw,Goal.Look.Yaw))/55.;
    // Only accrue screen time as the intended space arrives. The route and
    // time spent watching it depend on what the two formations actually do.
    const double Arrived=1./(1.+4.*ScaleError*ScaleError+7.*Offset*Offset+Direction*Direction);
    Pass.Dwell+=Dt*Arrived;
    if(World.bFinished)
    {
        bFinishing=true;
        FinishAge+=Dt;
        if(FinishAge>2.1 && Pass.Scale!=EScale::End)Begin(EScale::End,Scene);
        return;
    }
    if(bHoldOverview)
    {
        if(Pass.Scale!=EScale::Overview)Begin(EScale::Overview,Scene);
        else Pass.Dwell=FMath::Min(Pass.Dwell,Pass.Duration*.7);
        return;
    }
    if(Pass.Scale==EScale::Overview)
    {
        if(Pass.Dwell>=Pass.Duration && Field.Choose(Scene,Elapsed))
        {
            // When the exchange spans almost the whole map the overview has
            // already established both banks. Follow a moving wing directly.
            const double Span=Line.Separation()/FMath::Max(1.,Field.Formation.Spread);
            const bool bEstablished=bWide && Span>.69 && Line.Separation()>9500.;
            Begin(bEstablished?EScale::Flank:EScale::Front,Scene);
        }
        return;
    }

    const bool bSpent=!Line.Contested() || (Line.Closing<-.45 && Line.Contact<.4);
    Pass.Settling=bSpent?Pass.Settling+Dt:0.;
    const double Need=FMath::Lerp(1.,.69,FMath::SmoothStep(.65,1.,Context));
    const bool bReady=bSpent?(Pass.Settling>=2.4 && Pass.Dwell>1.6):Pass.Dwell>=Pass.Duration*Need;
    const bool bLost=Pass.Hidden>3.1 || Pass.Age>Pass.Duration+12.;
    if(!bReady && !bLost)return;
    if(Pass.Scale==EScale::Front && !bLost && !bSpent && Context<.91)
    {
        Begin(EScale::Flank,Scene);
        return;
    }
    if(Pass.Scale==EScale::Flank && !bLost && !bSpent && TryReverse(Scene))return;
    if(Pass.Scale==EScale::Flank && !bLost && !Pass.bCrossing && Context<.96 &&
        Line.Separation()<Field.Formation.Spread*.73)
    {
        Begin(EScale::Return,Scene);
        return;
    }
    if(Pass.Scale==EScale::Return && !bSpent && !bLost &&
        Line.Contact>.46 && Line.Separation()<5400. && Context<.79)
    {
        Begin(EScale::Flank,Scene);
        return;
    }
    Begin(EScale::Overview,Scene);
}

int32 FBattleDirector::Sightlines(FVector (&Points)[2]) const
{
    if(!bActive || Pass.NearSide==INDEX_NONE)return 0;
    const auto& Line=Field.Front;
    const BattleCinema::FFraming Frame(Rig.Pose,Aspect);
    int32 Count=0;
    for(const auto& Bank:Line.Side)
    {
        const auto Point=Field.People[Bank.Core].Point;
        if(Frame.Contains(Point,.96))Points[Count++]=Point;
    }
    return Count;
}
