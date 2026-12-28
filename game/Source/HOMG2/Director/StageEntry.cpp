#include "Director/Photography.h"

namespace BattleLens
{
bool FStudio::InCloud(const FFrame& Frame,const FVector& Eye,double Lead)
{
    const auto& Battle=Frame.Battle;
    const float Time=Battle.View().Time+float(Lead);
    if(TrailBlocks(Battle.View().RocketWake,Battle.View().Wind,Eye,Eye,Battle.EffectsTime()+Lead))return true;
    for(const auto& Cloud:Battle.View().Smoke)
    {
        if(Cloud.Density(Time)>.34f && ((Eye-Cloud.Center(Time))/Cloud.Extent(Time)).SizeSquared()<1.08)
            return true;
    }
    return BlastLight(Frame,Eye,Eye,Lead,0,true)<MinTransmission;
}

bool FStudio::FutureClear(const FFrame& Frame,const FPose& View,int32 Id,double Lead) const
{
    if(!Frame.Battle.View().Units.IsValidIndex(Id))return false;
    const auto& Unit=Frame.Battle.View().Units[Id];
    const auto& Track=Tracks[Id];
    const auto& Battle=Frame.Battle;
    const auto Camera=Eye(View);
    if(InCloud(Frame,Camera,Lead))return false;
    const auto Offset=Track.bLeaving && Track.Reverse<=0.?Track.Speed*FMath::Min(.65,Lead):FVector::ZeroVector;
    const auto Target=Track.Marks[1]+Offset;
    const double Time=Frame.Time+Lead;
    if(!Project(View,Camera,Target,Frame.Aspect).Inside(.07,.065,.93,.91) || !Clear(Frame,View,Target))return false;
    if(SmokeBlocks(Battle.View().Smoke,Camera,Target,Time) || TrailBlocks(Battle.View().RocketWake,Battle.View().Wind,Camera,Target,Time) ||
        BlastLight(Frame,Camera,Target,Lead)<MinTransmission)return false;
    for(const auto& Wake:Battle.View().RocketWake)
    {
        if(!Wake.bExhaust || Time-Wake.Born>2.25)continue;
        if(FDirector::ExhaustOccludes(Wake.A,(Wake.B-Wake.A).GetSafeNormal(),Battle.View().Wind,float(Time-Wake.Born),
            Camera,Target))return false;
    }
    if(Unit.Active() && Unit.Position.Valid() && !Track.bLeaving && Lead>=.4 &&
        FVector::Dist2D(Unit.Foot,Unit.Position.Hide)<225.)
    {
        const FVector Low=Unit.Position.Hide+FVector(0.,0.,78.);
        if(!Project(View,Camera,Low,Frame.Aspect).Inside(.06,.06,.94,.92) || !Clear(Frame,View,Low))return false;
    }
    return true;
}

bool FStudio::OpenFront(const FFrame& Frame,FPlan& Plan) const
{
    const auto& Topic=Plan.Question;
    const auto& Units=Frame.Battle.View().Units;
    if(!Units.IsValidIndex(Topic.Near()) || !Units.IsValidIndex(Topic.Secondary) ||
        !Plan.Reading.bValid || !Plan.Reading.Far.bPresent || FMath::CountBits(Plan.Reading.People)<3 ||
        Topic.Finishing() || (!Topic.bOpening && Frame.Now-LastSafety<3.2))return false;
    const auto& Start=Plan.Pose;
    const FVector Camera=Eye(Start);
    const auto Along=Start.Look.Vector().GetSafeNormal2D();
    const auto Side=Start.Look.RotateVector(FVector::RightVector);
    const auto Near=AnchorPoint(Units[Topic.Near()]);
    const auto Far=AnchorPoint(Units[Topic.Secondary]);
    const auto Close=Project(Start,Camera,Near,Frame.Aspect);
    const auto Back=Project(Start,Camera,Far,Frame.Aspect);
    const double Range=Close.Depth;
    if(Range<1800. || Back.Depth<1200.)return false;
    const auto Focus=(Near-Camera).GetSafeNormal()*.53+(Far-Camera).GetSafeNormal()*.47;
    const auto Pivot=Camera+Focus.GetSafeNormal()*FMath::Min(5300.,Range*1.28);
    const double Room=FMath::Clamp(Range*.15,265.,560.);
    const double Sign=Close.Horizontal>Back.Horizontal?-1.:1.;
    FPlan Best;
    for(double Direction:{Sign,-Sign})
    for(int32 Option=0;Option<3;++Option)
    {
        const bool bHigh=Option!=0;
        const FVector Offset=bHigh?
            Side*(Direction*Room*.36)-Along*(Room*.36)+FVector(0.,0.,Room*(Option==1?.55:.81)):
            Side*(Direction*Room)+Along*(Room*.28);
        const auto Shift=((Pivot-Camera-Offset).Rotation()-(Pivot-Camera).Rotation()).GetNormalized();
        const auto Look=Start.Look+Shift*.78;
        const auto End=At(Start,Camera+Offset,Look);
        if(!Safe(Frame,Camera,Eye(End)))continue;
        const auto Late=Read(Frame,Topic,End,true);
        if(!Late.bValid || !Late.Near.bPresent || !Late.Far.bPresent)continue;
        const auto First=Project(End,Eye(End),Near,Frame.Aspect);
        const auto Second=Project(End,Eye(End),Far,Frame.Aspect);
        const double Layer=FMath::Abs(First.Vertical-Second.Vertical)-FMath::Abs(Close.Vertical-Back.Vertical);
        const double Spread=First.Distance(Second,Frame.Aspect)-Close.Distance(Back,Frame.Aspect);
        const uint32 Added=Late.People&~Plan.Reading.People;
        const int32 Growth=FMath::CountBits(Late.People)-FMath::CountBits(Plan.Reading.People);
        if(Growth<0 || (!Added && (bHigh?Layer<.052:Spread<.046)))continue;
        if((Close.Horizontal-Back.Horizontal)*(First.Horizontal-Second.Horizontal)<0. &&
            FMath::Abs(Close.Horizontal-Back.Horizontal)>.07)continue;
        FBlocking Design;
        Design.Form=bHigh?EForm::Height:EForm::Slide;
        Design.Order=EOrder::Open;
        Design.From=Topic.Near();
        Design.To=Topic.Secondary;
        Design.Still=.85;
        Design.Merit=.94+Growth*.19+FMath::Min(.35,Spread+Layer);
        if(Best.bValid && Design.Merit<=Best.Blocking.Merit+.01)continue;
        auto Trial=Plan;
        if(!StageRoute(Frame,Trial,End,EMotion::District,Design))continue;
        bool bIntact=true;
        for(double Fraction:{.2,.4,.6,.8})
        {
            const auto Middle=Read(Frame,Topic,PoseAt(Trial.Path,Trial.Path.Duration*Fraction),true);
            if(!Middle.bValid || !Middle.Near.bPresent || !Middle.Far.bPresent){bIntact=false;break;}
        }
        if(!bIntact)continue;
        Trial.Path.RevealPeople=Added;
        Best=Trial;
    }
    if(!Best.bValid)return false;
    Plan=Best;
    return true;
}

bool FStudio::StageOpening(const FFrame& Frame,FPlan& Plan,const FPose& End,EForm Form,double Bend) const
{
    const auto& Topic=Plan.Question;
    const auto& Units=Frame.Battle.View().Units;
    if(!Units.IsValidIndex(Topic.Near()) || !Units.IsValidIndex(Topic.Secondary))return false;
    const auto& Early=Plan.Reading;
    const auto Late=Read(Frame,Topic,End,true);
    if(!Late.bValid || !(Late.Bits&Relation) || !Late.Near.bPresent || Late.Near.Size<.105 ||
        Late.Far.Size<.065 || !Early.Near.bPresent || Early.Near.Size<.125 ||
        Early.Near.Margin<.15 || !FutureClear(Frame,End,Topic.Near(),.60))return false;
    const bool bOpening=!Early.Far.bPresent || Early.Far.Size<.055 ||
        FMath::Abs(Early.Near.Centre.Horizontal-Early.Far.Centre.Horizontal)<.085;
    const double Gap=Late.Near.Centre.Horizontal-Late.Far.Centre.Horizontal;
    const double StartGap=Early.Near.Centre.Horizontal-Early.Far.Centre.Horizontal;
    if(!bOpening && Gap*StartGap<0.)return false;
    if(FMath::Abs(Gap)<.145)return false;
    const double Gain=bOpening?.25:FMath::Abs(Gap)-FMath::Abs(StartGap);
    const double Arrival=bOpening?.16:FMath::Abs(Early.Far.Centre.Horizontal-.5)-
        FMath::Abs(Late.Far.Centre.Horizontal-.5);
    const double Scale=Late.Near.Size/Early.Near.Size;
    const bool bThrough=Form==EForm::Passage || Form==EForm::Edge;
    const bool bLift=Form==EForm::Height;
    const double Layers=FMath::Abs(Late.Near.Centre.Vertical-Late.Far.Centre.Vertical)-
        FMath::Abs(Early.Near.Centre.Vertical-Early.Far.Centre.Vertical);
    const bool bGround=bLift && Layers>.055 && FMath::Abs(Gap)>.18;
    if(Form==EForm::Edge && !bOpening)return false;
    if(!bOpening && !bGround && Gain<.055 && Arrival<.085 && !(bThrough && Scale>1.20))return false;
    if(bLift && !bOpening && !bGround)return false;
    FBlocking Design;
    Design.From=Topic.Near();
    Design.To=Topic.Secondary;
    Design.bBridge=true;
    Design.bFallback=true;
    Design.bReveal=bOpening;
    Design.Form=Form;
    Design.Order=bOpening || bThrough?EOrder::Open:EOrder::Pass;
    Design.Still=Early.Far.bPresent?.72:.35;
    Design.Merit=1.08+(bOpening?.58:0.)+(bThrough?.24:0.)+(bGround?.15:0.)+
        FMath::Clamp(Gain*.9+Arrival*.75,-.16,.38);
    if(Stage.Forms.Num()>=2 && Stage.Forms.Last()==Form && Stage.Forms.Last(1)==Form)Design.Merit-=.33;
    if(!StageRoute(Frame,Plan,End,bThrough || bLift?EMotion::Lift:EMotion::Join,Design,Bend))return false;
    int32 SeenCount=0;
    double Begins=-1.;
    for(int32 Index=0;Index<=8;++Index)
    {
        const double At=Plan.Path.Duration*Index/8.;
        const auto View=PoseAt(Plan.Path,At);
        if(!FutureClear(Frame,View,Design.From,FMath::Min(At,.65)))return false;
        const auto BodyRead=Person(Frame,View,Design.From,false,false);
        const auto Layer=Person(Frame,View,Design.To,false,false);
        if(!BodyRead.bPresent || BodyRead.Size<.085)return false;
        const double Order=BodyRead.Centre.Horizontal-Layer.Centre.Horizontal;
        if(Layer.bPresent && Layer.Size>=.055 && Order*Gap>0. && FMath::Abs(Order)>.085)
        {
            if(!SeenCount)Begins=At;
            ++SeenCount;
        }
        else SeenCount=0;
    }
    if(SeenCount<2 || Begins<0. || Plan.Path.Duration-Begins<.30 || (bOpening && Begins<.20))return false;
    Plan.Blocking.RevealAt=Begins;
    Plan.Path.Blocking=Plan.Blocking;
    return true;
}

bool FStudio::RehearseAngle(const FFrame& Frame,FPlan& Plan) const
{
    const auto& Units=Frame.Battle.View().Units;
    const auto* Map=Frame.Battle.SpectatorRoutes();
    const auto& Topic=Plan.Question;
    const int32 First=Topic.Near(),Second=Topic.Secondary;
    if(!Map || !Units.IsValidIndex(First) || Topic.Outcome())return true;
    FPlan Winner=Plan;
    const bool bDirected=DirectBeat(Frame,Winner);
    if(Topic.bContext || !Units.IsValidIndex(Second) || First==Second || !(Plan.Reading.Bits&Relation) ||
        Plan.Reading.Far.Size<.065 || !Units[Second].Active() || Topic.Intent.Change==EChange::Pause ||
        Topic.Intent.Change==EChange::Pressure || Stage.Load>2.45 || Tempo.Forecast>.63 ||
        (Tracks[First].bLeaving && Tracks[Second].bLeaving))
    {
        Plan=Winner;
        return bDirected;
    }
    const auto End=Plan.Pose;
    const auto Finish=Eye(End);
    const auto Hero=AnchorPoint(Units[First]);
    const auto Side=End.Look.RotateVector(FVector::RightVector);
    const auto Facing=End.Look.Vector().GetSafeNormal2D();
    const double Range=FVector::Dist2D(Finish,Hero);
    const double Sign=FMath::Sign(Plan.Reading.Far.Centre.Horizontal-Plan.Reading.Near.Centre.Horizontal);
    const double Lateral=FMath::Clamp(Range*.18,64.,172.);
    int32 Tried=0,Valid=0;
    const auto Consider=[&](const FVector& Back,EForm Form,double Bend)
    {
        const auto Start=Finish+Back;
        if(!Safe(Frame,Start,Start) || FallenBlocks(Frame.Fallen,Start,Start) ||
            !Map->Sees(Start,Hero) || !Safe(Frame,Start,Finish))return;
        const auto Offset=((Hero-Start).Rotation()-(Hero-Finish).Rotation()).GetNormalized();
        auto Look=End.Look;
        Look.Pitch+=Offset.Pitch*.84;
        Look.Yaw+=Offset.Yaw*.76-Sign*2.8;
        const auto Delta=(Look-End.Look).GetNormalized();
        if(Delta.Euler().Size()>9.95)return;
        const auto Pose=At(End,Start,Look);
        ++Tried;
        FPlan Trial;
        if(!Framing(Frame,Topic,Pose,Plan.Card,Plan.Variant,Trial,true))return;
        if(Plan.bBridge && !Trial.bBridge)return;
        Trial.Request=Plan.Request;
        Trial.Request.bTravel=true;
        Trial.Request.bReset=!Trial.bBridge && !Trial.Request.bOpening && Live.Question.Id!=Topic.Id;
        if(Edit.Veto(Trial.Request,Frame.Now,Tempo,Route.Moving()))return;
        if(!StageOpening(Frame,Trial,End,Form,Bend))return;
        Score(Frame,Trial);
        if(!Trial.bValid)return;
        ++Valid;
        const double Added=Trial.Blocking.Merit-Winner.Blocking.Merit+
            FMath::Clamp((Trial.Quality-Winner.Quality)*.22,-.22,.22);
        if(Added>.08)Winner=Trial;
    };
    if(!Winner.Blocking.bNatural || Topic.Intent.Order==EOrder::Open)
    {
        for(double Heading:{Sign,-Sign})
        {
            const auto Ledge=Side*(Heading*Lateral);
            if(Stage.Mode.bArc)Consider(-Ledge-Facing*56.,EForm::Arc,Heading*32.);
            Consider(-Ledge*.68,EForm::Slide,0.);
            if(Range>=490. && !Tracks[First].bLeaving)
            {
                const double Rise=FMath::Min3(220.,Range*.16,Finish.Z-Map->Ground(Finish).Z-105.);
                if(Rise>65.)Consider(-Ledge*.42-FVector(0,0,Rise),EForm::Height,0.);
            }
        }
    }
    if(Frame.bTrace && Tried)
        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_design t=%.4f shadow=%d decision_id=%d question_id=%llu tested=%d feasible=%d form=%s reveal=%d reveal_at=%.3f"),
            Frame.Time,int32(Frame.bShadow),Decision,Topic.Id,Tried,Valid,Forms[int32(Winner.Blocking.Form)].Key,
            int32(Winner.Blocking.bReveal),Winner.Blocking.RevealAt);
    Plan=Winner;
    return bDirected || Plan.Path.Moving();
}

bool FStudio::StageEntry(const FFrame& Frame,FPlan& Plan) const
{
    const auto& Topic=Plan.Question;
    FPlan Winner=Plan;
    bool bDirected=RehearseAngle(Frame,Winner);
    if(Topic.Outcome() || Topic.bLastMan || Topic.bContext || (Topic.Secondary<0 && !Topic.bMoving) ||
        Topic.Intent.Change==EChange::Pressure || Topic.Intent.Change==EChange::Pause ||
        Stage.Load>2.45 || Frame.Time+.85>=Topic.Due || Tempo.Forecast>.63 ||
        (Winner.Blocking.bNatural && Winner.Blocking.Merit>=1.1))
    {
        Plan=Winner;
        return bDirected;
    }
    TArray<FPlan> Alternatives;
    FPlan Best;
    if(Topic.Secondary>=0)StageAngles(Frame,Topic,Best,&Alternatives);
    Alternatives.StableSort([](const FPlan& Left,const FPlan& Right){return Left.Quality>Right.Quality;});
    TArray<FPose,TInlineAllocator<6>> Used;
    Used.Add(Plan.Pose);
    int32 Normal=0,Reverse=0;
    const auto Value=[&](const FPlan& Candidate)
    {
        const auto& Design=Candidate.Blocking;
        const double Change=FMath::Clamp(Candidate.Quality-Plan.Quality,-.65,.25);
        const double TimeCost=FMath::Max(0.,Candidate.Path.Duration-2.4)*.095;
        return Design.Merit+Change*.54+(Candidate.bBridge?.23:0.)+(!Design.bFallback?-.24:0.)-
            TimeCost+FMath::Min(.22,Candidate.Reading.Near.Size*.65);
    };
    for(auto& Option:Alternatives)
    {
        if(Plan.bBridge && !Option.bBridge)continue;
        if((Plan.Gain&~Option.Reading.Bits&Topic.Wanted) || Option.Quality+.65<Plan.Quality)continue;
        int32& Count=Option.Blocking.From==Topic.Near()?Normal:Reverse;
        if(Count>=2 || Used.ContainsByPredicate([&](const FPose& SeenAngle)
        {
            return FDirector::AngleDistance(SeenAngle.Look.Yaw,Option.Pose.Look.Yaw)<16. &&
                FMath::Abs(SeenAngle.Look.Pitch-Option.Pose.Look.Pitch)<9.;
        }))continue;
        ++Count;
        Used.Add(Option.Pose);
        Option.Request=Plan.Request;
        Option.Request.bReset=!Option.bBridge && !Option.Request.bOpening && Topic.Id!=Live.Question.Id;
        if(!RehearseAngle(Frame,Option) || !Option.Path.Moving())continue;
        Option.Request.bTravel=true;
        if(Edit.Veto(Option.Request,Frame.Now,Tempo,Route.Moving()))continue;
        const bool bJoint=(Option.Reading.Bits&Relation) || Option.Blocking.bReveal;
        if((Plan.Reading.Bits&Relation) && !bJoint)continue;
        if(Value(Option)>Value(Winner)+.095)
        {
            Winner=Option;
            bDirected=true;
        }
    }
    if(Stage.Mode.bPassage && !Winner.Blocking.bNatural &&
        !ExpectAnswer(Frame) && Stage.Load<1.6 && Frame.Now-LastSafety>2.6)
    {
        FPlan Portal;
        if(PortalRoute(Frame,Plan,Portal) && Value(Portal)>Value(Winner)+.055)
        {
            Winner=Portal;
            bDirected=true;
        }
    }
    if(Frame.bTrace && Used.Num()>1)
        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_angles t=%.4f shadow=%d decision_id=%d question_id=%llu available=%d normal=%d reverse=%d initial=%d chosen=%d form=%s"),
            Frame.Time,int32(Frame.bShadow),Decision,Topic.Id,Alternatives.Num(),Normal,Reverse,Plan.Variant,
            Winner.Variant,Forms[int32(Winner.Blocking.Form)].Key);
    Plan=Winner;
    return bDirected;
}
}
