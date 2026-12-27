#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"

namespace SnowfordLens
{
FPose FStudio::DepthLens(const FVector& Near,const FVector& Far,const FVector& Foot,
    double Aspect,double Gap,double Range,double Rise)
{
    const FVector Along=(Far-Near).GetSafeNormal2D();
    const FVector Side=FVector::CrossProduct(FVector::UpVector,Along);
    const double Span=FMath::Max(1.,FVector::Dist2D(Near,Far));
    const double Width=FMath::Clamp(160.*Aspect/.338,645.,1000.);
    const double Field=FMath::Clamp(2.*FMath::RadiansToDegrees(FMath::Atan2(.5*Width,Range)),7.,34.);
    const double Offset=Gap*2.*Range*FMath::Tan(FMath::DegreesToRadians(Field*.5))*(1.+Range/Span);
    const auto Lens=Near-Along*Range+Side*Offset+FVector(0,0,Rise+(Near.Z-Far.Z)*Range/Span);
    const auto Focus=((Near-Lens).GetSafeNormal()*.57+(Far-Lens).GetSafeNormal()*.43).GetSafeNormal();
    return StageLens(Lens,Foot,Focus,Field);
}

void FStudio::DepthAngles(const FFrame& Frame,const FQuestion& Question,FPlan& Best) const
{
    const auto& Units=Frame.Battle.Units;
    const int32 First=Question.Near(),Second=Question.bReceiver?Question.Primary:Question.Secondary;
    if(Question.bContext || Question.bPayload || Question.bRest || Question.bRescue || Question.Fallen ||
        Question.bLastMan || Question.Intent.bSite || !Units.IsValidIndex(First) || !Units.IsValidIndex(Second) ||
        Units[First].Team==Units[Second].Team || !Units[First].Active() || !Units[Second].Active() ||
        Frame.Now-Stage.LastDepth<5.4 || Question.Event==EEvent::Aim)return;
    const auto FiresAt=[&](int32 Source,int32 Target)
    {
        const auto& Shot=Tracks[Source].Shot;
        return Shot.VisualFire() && Shot.Target==Target && Frame.Time-Shot.At<=1.35;
    };
    if(!FiresAt(First,Second) && !FiresAt(Second,First))return;
    const double Range=FVector::Dist2D(Units[First].Foot,Units[Second].Foot);
    if(Range<2600. || Range>29000.)return;
    const auto* Routes=Frame.Battle.SpectatorRoutes();
    if(!Routes)return;
    const auto& Flight=Tracks[First].Shot;
    int32 Tried=0,Passed=0;
    const bool bPreferSecond=Tracks[First].bLeaving || (Stage.Readable&FCombatWitness::Bit(Second));
    for(bool bReverse:{bPreferSecond,!bPreferSecond})
    {
        const int32 Lead=bReverse?Second:First,Target=bReverse?First:Second;
        const auto Near=Tracks[Lead].Marks[1],Far=Tracks[Target].Marks[1];
        const auto Offset=Near-Far;
        const auto Side=FVector::CrossProduct(FVector::UpVector,Offset.GetSafeNormal2D());
        const double Sign=(Eye(Frame.View)-Near).Dot(Side)>0.?-1.:1.;
        int32 Accepted=0;
        for(double Factor:{.245,.34,.19,.425})
        {
            const double Depth=FMath::Clamp(Range*Factor,1560.,6900.);
            for(double Rise:{105.,196.,55.,244.})
            for(double Edge:{.33*Sign,-.33*Sign,.23*Sign,-.23*Sign,.44*Sign,-.44*Sign})
            {
                if(Accepted>=5)break;
                const auto Pose=DepthLens(Near,Far,Units[Lead].Foot,Frame.Aspect,Edge,Depth,Rise);
                const auto Lens=Eye(Pose);
                ++Tried;
                if(Lens.Z-Routes->Ground(Lens).Z<119. || !Safe(Frame,Lens,Lens) ||
                    !Routes->Sees(Lens,Near) || !Routes->Sees(Lens,Far))continue;
                const auto Front=Project(Pose,Lens,Near,Frame.Aspect);
                const auto Back=Project(Pose,Lens,Far,Frame.Aspect);
                if(!Front.Inside(.19,.23,.81,.76) || !Back.Inside(.15,.16,.85,.82) ||
                    FMath::Abs(Front.Horizontal-Back.Horizontal)<.19)continue;
                FPlan Test;
                if(!Framing(Frame,Question,Pose,ECard::A03,4000+Tried,Test) ||
                    !(Test.Reading.Bits&Relation))continue;
                const auto& Foreground=bReverse?Test.Reading.Far:Test.Reading.Near;
                const auto& Background=bReverse?Test.Reading.Near:Test.Reading.Far;
                if(Foreground.Size<.145 || Foreground.Size>.65 || Background.Size<.060 ||
                    !FutureClear(Frame,Pose,Lead,.42) || !FutureClear(Frame,Pose,Target,.42) ||
                    !FutureClear(Frame,Pose,Target,.65) || !HoldsExit(Frame,Pose,Lead))continue;
                const auto& LeadTrack=Tracks[Lead];
                if(LeadTrack.bLeaving && LeadTrack.Speed.Size2D()>85. &&
                    FMath::Abs(LeadTrack.Speed.GetSafeNormal2D().Dot(Side))>.48)continue;
                const auto NextFront=Project(Pose,Lens,Near+LeadTrack.PathOffset(Units[Lead],.52),Frame.Aspect);
                const auto NextBack=Project(Pose,Lens,Far+Tracks[Target].PathOffset(Units[Target],.52),Frame.Aspect);
                const double KeptGap=(NextBack.Horizontal-NextFront.Horizontal)*FMath::Sign(Back.Horizontal-Front.Horizontal);
                if(!NextFront.Inside(.11,.10,.89,.86) || !NextBack.Inside(.10,.09,.90,.88) || KeptGap<.095)continue;
                auto& Design=Test.Blocking;
                Design.From=Lead;
                Design.To=Target;
                Design.Order=EOrder::Pass;
                Design.bDepth=Design.bBridge=Design.bFallback=true;
                Design.Still=.45+FMath::Min(.35,Foreground.Size)+FMath::Min(.36,Background.Size*3.);
                Design.Merit=Design.Still;
                Test.Quality+=.58+FMath::Min(.34,Background.Size*2.7)+
                    .18*int32(!!(Stage.Readable&FCombatWitness::Bit(Lead)))+.08*int32(!bReverse)-
                    .14*int32(LeadTrack.bLeaving)-FMath::Max(0.,.20-KeptGap)*2.;
                Score(Frame,Test);
                if(!Test.bValid)continue;
                ++Accepted;
                ++Passed;
                if(Prefer(Test,Best,true))Best=Test;
            }
            if(Accepted>=5)break;
        }
    }
    if(Frame.bTrace)
        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_depth t=%.4f shadow=%d decision_id=%llu first=%d second=%d range=%.2f before=%llu after=%llu tried=%d passed=%d wins=%d field=%.2f"),
            Frame.Time,int32(Frame.bShadow),uint64(Decision),First,Second,Range*.01,Flight.Serial,Tracks[Second].Shot.Serial,
            Tried,Passed,int32(Best.Blocking.bDepth),Best.bValid?Best.Pose.FOV:0.f);
}

FPose FStudio::DepthEnd(const FPose& Start,const FVector& Camera,const FVector& Near,
    const FVector& Far,double Aspect)
{
    const auto Front=Project(Start,Camera,Near,Aspect);
    const auto Back=Project(Start,Camera,Far,Aspect);
    const double Span=FMath::Max(.01,FMath::Abs(Back.Horizontal-Front.Horizontal));
    const double Share=FMath::Clamp(.34/Span,.57,.86);
    const auto Forward=(Near-Camera).GetSafeNormal();
    const auto Distant=(Far-Camera).GetSafeNormal();
    auto Look=FMath::Lerp(Forward,Distant,Share).Rotation();
    Look.Pitch=FMath::Lerp(Forward,Distant,.53).Rotation().Pitch;
    return At(Start,Camera,Look);
}

bool FStudio::DepthMove(const FFrame& Frame,FPlan& Plan) const
{
    const auto& Design=Plan.Blocking;
    const auto& Topic=Plan.Question;
    if(!Design.bDepth || Plan.bRecovery || Topic.Outcome() || Topic.bMoving || Stage.Load>1.8 ||
        Stage.Reservation.Held(Frame.Time) || Tracks[Design.From].bLeaving || Tracks[Design.To].bLeaving ||
        (Stage.Read.bPassed && Stage.OnAir==Topic.Id) || Plan.Pose.FOV<7.)return false;
    const auto& Start=Plan.Choice==EChoice::Cut?Plan.Pose:Frame.View;
    const auto Lens=Eye(Start);
    const auto Side=Start.Look.RotateVector(FVector::RightVector);
    const auto Near=Tracks[Design.From].Marks[1],Far=Tracks[Design.To].Marks[1];
    const auto From=Project(Start,Lens,Near,Frame.Aspect),To=Project(Start,Lens,Far,Frame.Aspect);
    const double Width=2.*From.Depth*FMath::Tan(FMath::DegreesToRadians(Start.FOV*.5));
    const double Sign=From.Horizontal<To.Horizontal?1.:-1.;
    for(double Sweep:{.145,.105,.077})
    {
        const auto Camera=Lens+Side*Sign*FMath::Clamp(Width*Sweep,56.,112.);
        const auto End=DepthEnd(Start,Camera,Near,Far,Frame.Aspect);
        const auto Close=Project(End,Camera,Near,Frame.Aspect),Distant=Project(End,Camera,Far,Frame.Aspect);
        if(!Close.Inside(.13,.14,.87,.82) || !Distant.Inside(.15,.14,.85,.86))continue;
        const double Shift=FMath::Abs(To.Horizontal-.5)-FMath::Abs(Distant.Horizontal-.5);
        if(Shift<.068 || (Distant.Horizontal-Close.Horizontal)*Sign<.25)continue;
        const auto Check=Read(Frame,Topic,End,true);
        if(!Check.bValid || !(Check.Bits&Relation) || FMath::Min(Check.Near.Size,Check.Far.Size)<.060)continue;
        auto Motion=Design;
        Motion.Form=EForm::Slide;
        Motion.Merit=Design.Still+Shift+.14;
        if(StageRoute(Frame,Plan,End,EMotion::Reveal,Motion))return true;
    }
    return false;
}
}
