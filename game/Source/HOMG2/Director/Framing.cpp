#include "Director/BattleDirector.h"

namespace BattleCinema
{
FFraming::FFraming(const FBattleDirectorPose& Pose,double Aspect)
{
    Forward=Pose.Look.Vector();
    Right=FRotator(0.,Pose.Look.Yaw+90.,0.).Vector();
    Up=Forward.Cross(Right);
    Distance=Pose.Radius;
    Centre=Pose.Eye()+Forward*Distance;
    HalfWidth=FMath::Tan(FMath::DegreesToRadians(.5*Pose.FOV));
    HalfHeight=HalfWidth/Aspect;
}

double FFraming::RequiredRange(FVector Point,double Width,double Height) const
{
    // Project each point at its own depth. A circle around the midpoint
    // clips the near line as soon as the camera starts travelling sideways.
    const FVector Offset=Point-Centre;
    const double X=FMath::Abs(Offset.Dot(Right))/(Width*HalfWidth);
    const double Y=FMath::Abs(Offset.Dot(Up))/(Height*HalfHeight);
    return FMath::Max(X,Y)-Offset.Dot(Forward);
}

bool FFraming::Contains(FVector Point,double Margin) const
{
    return RequiredRange(Point,Margin,Margin)<Distance;
}

namespace
{
FBattleDirectorPose At(FVector Aim,double Yaw,double Slope,double Range,double Fov)
{
    const double Tilt=FMath::Clamp(Slope,12.,MaxDepression);
    // Stay above head level even in the closest receiving view.
    const double Radius=FMath::Max(Range,365./FMath::Sin(FMath::DegreesToRadians(Tilt)));
    return {Aim,FRotator(-Tilt,FRotator::NormalizeAxis(Yaw),0.),
        Radius*FMath::Sin(FMath::DegreesToRadians(Tilt)),Radius,float(Fov)};
}

double Fit(const FField& Field,FBattleDirectorPose Pose,double Aspect,TConstArrayView<int32> Members,
    double Width,double Height)
{
    const FFraming Frame(Pose,Aspect);
    double Range=Pose.Radius;
    for(int32 Id:Members)
    {
        const FVector Body=Field.People[Id].Point;
        Range=FMath::Max(Range,Frame.RequiredRange(Body+FVector(0,0,91.),Width,Height));
        Range=FMath::Max(Range,Frame.RequiredRange(Body-FVector(0,0,105.),Width,Height));
    }
    return Range;
}

double BankLight(const IDirectorObservation& Scene,const FField& Field,const FBank& Bank,
    const FFraming& Frustum,FVector Eye)
{
    const auto Body=Field.People[Bank.Core].Point;
    double Light=0.;
    if(Frustum.Contains(Body,.94))
    {
        Light=Scene.Transmission(Eye,Body);
        if(Light<.5 && Bank.bStanding && Frustum.Contains(Body+FVector(0,0,48.),.97))
            Light=FMath::Max(Light,.78*Scene.Transmission(Eye,Body+FVector(0,0,48.)));
    }
    if(Light>.85)return Light;
    // A covered rifleman can still be understood through the rest of his line.
    int32 Checks=0;
    for(int32 Id:Bank.Members)
    {
        if(Checks>=2)break;
        if(Id==Bank.Core)continue;
        const auto P=Field.People[Id].Point;
        if(!Frustum.Contains(P,.92))continue;
        Light=FMath::Max(Light,.52*Scene.Transmission(Eye,P)*Field.People[Id].Presence);
        ++Checks;
    }
    return Light;
}

FVector TravelAhead(const FCombatFighter& Unit,double Time)
{
    const double Speed=Unit.Move.Size2D();
    if(!Unit.Active() || Speed<5.)return FVector::ZeroVector;
    if(!Unit.HasRoute())return Unit.Move*Time;
    // Walk the existing route up to the next bends. A straight projection
    // would put a runner on the other side of the very wall he is rounding.
    FVector At=Unit.Foot;
    double Distance=Speed*Time;
    for(int32 I=Unit.Step;I<FMath::Min(Unit.Path.Num(),Unit.Step+8) && Distance>0.;++I)
    {
        const FVector Delta=Unit.Path[I]-At;
        const double Length=Delta.Size2D();
        if(Length>Distance)return At-Unit.Foot+Delta*(Distance/Length);
        At=Unit.Path[I];
        Distance-=Length;
    }
    return At-Unit.Foot;
}
}

FBattleDirectorPose Compose(const FField& Field,const FPass& Pass,double Aspect,double Lift,double Detour)
{
    const auto& Formation=Field.Formation;
    const auto& Front=Field.Front;
    const double Progress=FMath::Clamp(Pass.Dwell/FMath::Max(1.,Pass.Duration),0.,1.);
    const double Travel=FMath::SmoothStep(0.,1.,Progress);
    // A single continuous sweep carries through each set-up. The interpolator
    // in the rig keeps momentum when the next destination takes over.
    const double Sweep=Pass.Sweep*(Travel-.5);
    if(Pass.Scale==EScale::Overview || Pass.Scale==EScale::End || !Front.Valid())
    {
        const bool bEnd=Pass.Scale==EScale::End;
        const double Yaw=Pass.Axis+Pass.BaseBearing+Sweep*(bEnd?6.:15.);
        const auto Right=FRotator(0.,Yaw+90.,0.).Vector();
        const double Pitch=Pass.Elevation+(bEnd?6.:-5.)*Travel;
        const double Fov=58.;
        const auto Aim=Formation.Centre+Right*Sweep*Formation.Spread*.065;
        const double Floor=bEnd?5000.:6700.;
        const double Radius=Fit(Field,At(Aim,Yaw,Pitch,Floor,Fov),Aspect,Formation.VisibleSet,.82,.69);
        return At(Aim,Yaw,Pitch,Radius*(1.02+.045*(1.-Travel)),Fov);
    }

    const bool bFlank=Pass.Scale==EScale::Flank;
    const bool bReturn=Pass.Scale==EScale::Return;
    const double Gap=Front.Separation();
    const double Yaw=Pass.Axis+FMath::Clamp(Pass.BaseBearing+Detour+Sweep*Pass.Drift,-75.,75.);
    const auto Right=FRotator(0.,Yaw+90.,0.).Vector();
    const double Inside=Pass.bInside?FMath::Max(0.,58.-Pass.Elevation):0.;
    const double Tilt=Pass.Elevation+Lift+Inside;
    if(!bFlank)
    {
        const double Pitch=Tilt+(bReturn?10.:-7.)*Travel;
        const double Fov=bReturn?56.:53.;
        const auto A=Front.Side[0].Point;
        const auto B=Front.Side[1].Point;
        const auto Along=(B-A).GetSafeNormal2D();
        const auto Forward=FRotator(-Pitch,Yaw,0.).Vector();
        // Move the optical centre towards the near bank as depth opens up.
        // Both ends stay legible instead of one falling off the near edge.
        const auto Aim=Front.Centre()-Along*Forward.Dot(B-A)*.138+
            Right*Sweep*FMath::Min(460.,Gap*.075);
        const int32 Primary[]={Front.Side[0].Core,Front.Side[1].Core};
        TArray<int32,TInlineAllocator<24>> Neighbours;
        Neighbours.Append(Front.Side[0].Members);
        Neighbours.Append(Front.Side[1].Members);
        const auto Lens=At(Aim,Yaw,Pitch,bReturn?2850.:1990.,Fov);
        const double Two=Fit(Field,Lens,Aspect,Primary,.75,.70);
        const double Group=Fit(Field,Lens,Aspect,Neighbours,.89,.82);
        const double Radius=FMath::Clamp(Group,Two,Two*1.27);
        return At(Aim,Yaw,Pitch,Radius*(bReturn?1.04+.12*Travel:1.08-.07*Travel),Fov);
    }

    const auto& Bank=Front.Side[Pass.NearSide];
    const auto& Other=Front.Side[1-Pass.NearSide];
    const auto Toward=(Other.Point-Bank.Point).GetSafeNormal2D();
    const auto Movement=Bank.Velocity.GetSafeNormal2D();
    const double Pace=FMath::Clamp(Bank.Velocity.Size()/485.,0.,1.);
    const double Fov=48.+Pace*5.;
    const double Together=Front.SharedFrame();
    const double Pitch=Tilt+(1.-Travel)*6.+Together*9.;
    const double Distance=FMath::Clamp(1040.+Bank.Span*.81+Pace*390.,1080.,2200.);
    const auto Advance=FMath::Lerp(Toward,Movement,Pace*.58).GetSafeNormal2D();
    const auto Base=Bank.Point+Advance*(Distance*(Pass.bReverse?.21:.112))+Right*(Sweep*Distance*.18);
    // Keep enough ground ahead to see incoming rounds, the corner or the
    // next piece of cover. In close combat preserve the opposing bank too.
    const auto Aim=FMath::Lerp(Base,Front.Centre(),Together*.89);
    const auto Lens=At(Aim,Yaw,Pitch,Distance,Fov);
    const int32 Core[]={Bank.Core,Other.Core};
    const double Required=Fit(Field,Lens,Aspect,MakeArrayView(Core,1),.62,.60);
    const double Both=Fit(Field,Lens,Aspect,Core,.73,.65);
    const double Group=Fit(Field,Lens,Aspect,Bank.Members,.86,.81);
    const double Range=FMath::Max(FMath::Clamp(Group,Required,Required*1.22),
        FMath::Lerp(Required,Both,Together));
    return At(Aim,Yaw,Pitch,Range*(1.12-.16*Travel),Fov);
}

double Readability(const IDirectorObservation& Scene,const FField& Field,const FPass& Pass,
    const FBattleDirectorPose& Pose,double Aspect)
{
    if(!Field.Front.Valid() || Pass.Scale==EScale::Overview || Pass.Scale==EScale::End)return 1.;
    const FFraming Frame(Pose,Aspect);
    const auto Eye=Pose.Eye();
    const double Together=Pass.Scale==EScale::Flank?Field.Front.SharedFrame():1.;
    const double A=BankLight(Scene,Field,Field.Front.Side[Pass.NearSide],Frame,Eye);
    if(Together<=0.)return A;
    const double B=BankLight(Scene,Field,Field.Front.Side[1-Pass.NearSide],Frame,Eye);
    return FMath::Lerp(A,.72*FMath::Min(A,B)+.28*FMath::Max(A,B),Together);
}

void Scout(const IDirectorObservation& Scene,const FField& Field,FPass& Pass,double Aspect)
{
    // Look along the whole arc at entry. Never repeat a search per frame.
    // Alternatives all stay on the established side of the line of action.
    const auto Original=Pass;
    double Best=-1.e6;
    for(const FVector2D Offset:{FVector2D(0.,0.),FVector2D(-13.,5.),FVector2D(13.,6.),
            FVector2D(0.,17.),FVector2D(-21.,20.),FVector2D(21.,21.)})
    {
        auto Probe=Original;
        Probe.BaseBearing=FMath::Clamp(Original.BaseBearing+Offset.X,-65.,65.);
        Probe.Elevation=FMath::Min(67.,Original.Elevation+Offset.Y);
        double Score=-.003*FMath::Abs(Offset.X)-.005*Offset.Y;
        for(double U:{.12,.81})
        {
            Probe.Dwell=Probe.Duration*U;
            const auto Pose=Compose(Field,Probe,Aspect);
            const auto Eye=Pose.Eye();
            if(!Scene.ClearTravel(Eye,Eye)){Score-=2.;break;}
            Score+=.5*Readability(Scene,Field,Probe,Pose,Aspect);
            if(Pass.Scale==EScale::Flank)
            {
                const auto& NearBank=Field.Front.Side[Pass.NearSide];
                const auto LookBack=(Eye-NearBank.Point).GetSafeNormal2D();
                Score+=.18*LookBack.Dot(NearBank.Facing);
            }
        }
        if(Score>Best)
        {
            Best=Score;
            Pass.BaseBearing=Probe.BaseBearing;
            Pass.Elevation=Probe.Elevation;
        }
        if(Score>=.995)break;
    }
}

void Anticipate(const IDirectorObservation& Scene,const FField& Field,const FPass& Pass,
    double Aspect,double Dt,FRig& Rig)
{
    const double Occlusion=FMath::SmoothStep(.09,1.25,Pass.Hidden);
    double Lift=Occlusion*25.;
    double Detour=-Pass.Sweep*Occlusion*14.;
    if(Pass.Scale==EScale::Flank || Field.Front.SharedFrame()>.1)
    {
        const int32 Id=Field.Front.Side[Pass.NearSide].Core;
        const int32 FarId=Field.Front.Side[1-Pass.NearSide].Core;
        const double Together=Pass.Scale==EScale::Flank?Field.Front.SharedFrame():1.;
        struct FForecast {FPass Future; FVector Shift; FVector A; FVector B;};
        FForecast Ahead[2];
        for(int32 I=0;I<2;++I)
        {
            const double Lead=I?1.72:.5;
            auto& Sample=Ahead[I];
            Sample.Future=Pass;
            Sample.Future.Dwell+=Lead;
            const auto A=TravelAhead(Scene.View().Units[Id],Lead);
            const auto B=TravelAhead(Scene.View().Units[FarId],Lead);
            Sample.Shift=FMath::Lerp(A,B,.5*Together);
            Sample.A=Field.People[Id].Point+A;
            Sample.B=Field.People[FarId].Point+B;
        }
        // Forecast just the next piece of the move. This is bounded even on a
        // long street with many doorways. Start clearing a roof before it fills
        // the foreground, while maintaining the current side of the axis.
        const auto Corridor=[&](double Up,double Side)
        {
            double Visibility=1.;
            for(const auto& Sample:Ahead)
            {
                auto Camera=Compose(Field,Sample.Future,Aspect,Up,Side);
                Camera.Pivot+=Sample.Shift;
                const auto Eye=Camera.Eye();
                if(!Scene.ClearTravel(Eye,Eye))return 0.;
                double Light=Scene.Transmission(Eye,Sample.A);
                if(Together>0.)
                {
                    const double FarLight=Scene.Transmission(Eye,Sample.B);
                    Light=FMath::Lerp(Light,.75*FMath::Min(Light,FarLight)+.25*FMath::Max(Light,FarLight),Together);
                }
                Visibility=FMath::Min(Visibility,Light);
                if(Light<.1)break;
            }
            return Visibility;
        };
        const double Straight=Corridor(0.,0.);
        if(Straight<.65)
        {
            double Best=Straight;
            for(auto Shift:{FVector2D(0.,-18.),FVector2D(0.,18.),FVector2D(12.,0.),
                FVector2D(6.,-28.),FVector2D(6.,28.),FVector2D(21.,-20.),FVector2D(21.,20.)})
            {
                const double Slide=FMath::Clamp(Pass.BaseBearing+Shift.Y,-67.,67.)-Pass.BaseBearing;
                const double Light=Corridor(Shift.X,Slide);
                const double Quality=Light-.004*Shift.X-.003*FMath::Abs(Slide-Rig.Detour);
                if(Quality>Best)
                {
                    Best=Quality;
                    Lift=FMath::Max(Occlusion*25.,Shift.X);
                    Detour=Slide;
                }
                if(Quality>.92)break;
            }
        }
    }
    // Rise promptly, return gradually. Do not chase each gap between posts.
    Rig.Lift=FMath::Lerp(Rig.Lift,Lift,1.-FMath::Exp(-Dt*(Lift>Rig.Lift?5.:.38)));
    Rig.Detour=FMath::Lerp(Rig.Detour,Detour,1.-FMath::Exp(-Dt*(Detour==0.?.75:3.5)));
}
}
