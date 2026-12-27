#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"

namespace SnowfordLens
{
bool FStudio::PortalRoute(const FFrame& Frame,const FPlan& Baseline,FPlan& Best) const
{
    const auto& Topic=Baseline.Question;
    const auto* Map=Frame.Battle.SpectatorRoutes();
    const auto& Units=Frame.Battle.Units;
    const int32 First=Topic.Near(),Second=Topic.Secondary;
    if(!Map || !Units.IsValidIndex(First) || !Units[First].Active() || First==Second ||
        Topic.bRescue || Topic.bPayload || Tracks[First].Reverse>0.)return false;
    const auto& Track=Tracks[First];
    const bool bMoving=Track.bLeaving && Track.Fast>.32 && !Track.TravelAxis.IsNearlyZero();
    const bool bFollow=Topic.bMoving && bMoving && !Topic.Intent.Pair() && !(Baseline.Reading.Bits&Relation);
    if(!bFollow && (!Units.IsValidIndex(Second) || !Units[Second].Active() || Tracks[Second].Reverse>0.))return false;
    const auto Hero=Tracks[First].Marks[1];
    const auto Partner=bFollow?Hero+Track.TravelAxis*390.:Tracks[Second].Marks[1];
    const auto Axis=(Partner-Hero).GetSafeNormal2D();
    const double Range=FVector::Dist2D(Hero,Partner);
    if(Range<145. || Range>3300.)return false;
    struct FGate
    {
        FVector Entry,Exit;
        EForm Form;
        double Priority;
    };
    TArray<FGate,TInlineAllocator<24>> Gates;
    const auto Find=[&](const FVector& Heading,const FVector& Exit)
    {
        if(!Map->Sees(Exit,Hero) || (!bFollow && !Map->Sees(Exit,Partner)))return;
        const auto ToFirst=(Hero-Exit).GetSafeNormal();
        const auto ToSecond=(Partner-Exit).GetSafeNormal();
        const double Width=FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(ToFirst.Dot(ToSecond),-1.,1.)));
        if(!bFollow && (Width<6. || Width>38.))return;
        const auto Side=FVector::CrossProduct(FVector::UpVector,Heading);
        const auto Narrow=[&](const FVector& Point)
        {
            const bool bLeft=!Map->Sees(Point,Point+Side*225.);
            const bool bRight=!Map->Sees(Point,Point-Side*225.);
            return int32(bLeft)+int32(bRight);
        };
        const int32 EndEdges=Narrow(Exit);
        if(EndEdges==2 || !ClearSegment(Frame,Exit,Exit,0.))return;
        for(double Slide:{0.,.32,-.32})
        {
            const auto Flow=(Heading+Side*Slide).GetSafeNormal2D();
            if(bMoving && Flow.Dot(Track.TravelAxis)<(bFollow?.72:.35))continue;
            const auto Mid=Exit-Flow*135.;
            const int32 Sides=FMath::Max3(Narrow(Mid),Narrow(Exit-Flow*72.),Narrow(Exit-Flow*195.));
            if(Sides<=EndEdges)continue;
            for(double Length:{bFollow?345.:235.,bFollow?455.:335.})
            {
                const auto Entry=Exit-Flow*Length;
                if(!Map->Sees(Entry,Hero) || !ClearSegment(Frame,Entry,Exit,0.) || !Safe(Frame,Entry,Entry))continue;
                const bool bOccluded=!bFollow && !Map->Sees(Entry,Partner);
                const auto Form=FBlocking::Threshold(Sides,EndEdges,Map->IsIndoor(Entry)!=Map->IsIndoor(Exit),bOccluded);
                if(Form==EForm::Still)continue;
                if(bFollow)
                {
                    if(!Map->Sees(Entry,Hero+Track.Speed*.5))continue;
                    const auto EdgeVisible=[&](double Across)
                    {
                        const auto Ray=((Hero-Entry).GetSafeNormal2D()+Side*Across)*510.;
                        return !Map->Sees(Entry,Entry+Ray) && Map->Sees(Exit,Exit+Ray);
                    };
                    if(!EdgeVisible(-.44) && !EdgeVisible(.44))continue;
                }
                const auto Priority=.6*int32(bOccluded)+.45*int32(Form==EForm::Passage)+
                    FMath::Min(.24,Width*.012)+.12*int32(Length<300.);
                Gates.Add({Entry,Exit,Form,Priority});
                break;
            }
        }
    };
    const auto& Hint=Stage.Opening;
    const bool bRecheck=Pending==Topic.Id &&
        Hint.Matches(Topic.Id,Stage.Geometry,First,bFollow?INDEX_NONE:Second,Frame.Time);
    if(bRecheck)Find(Hint.Heading,Hint.Exit);
    for(double Shoulder:{1.,-1.})
    for(double Angle:{4.,18.,32.,51.,76.,105.,134.,156.})
    {
        if(bFollow && Angle>32.)continue;
        if(!bFollow && Angle<5.)continue;
        const auto Facing=Axis.RotateAngleAxis(Angle*Shoulder,FVector::UpVector);
        for(double Height:{123.,177.})
        for(double Distance:{475.,680.,925.,1170.})
        {
            auto Exit=Hero-Facing*Distance;
            Exit.Z=Map->Ground(Exit).Z+Height;
            if(!bRecheck || !Exit.Equals(Hint.Exit,1.))Find(Facing,Exit);
        }
    }
    Gates.StableSort([](const FGate& Left,const FGate& Right){return Left.Priority>Right.Priority;});
    int32 Tried=0,Reached=0;
    for(const auto& Opening:Gates)
    {
        if(++Tried>12)break;
        const auto& From=Opening.Entry;
        const auto& To=Opening.Exit;
        const auto Near=(Hero-To).GetSafeNormal(),Far=(Partner-To).GetSafeNormal();
        const auto Aim=bFollow?(Hero+Track.Speed*.60-To).GetSafeNormal():(Near*.54+Far*.46).GetSafeNormal();
        const double Gap=FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Near.Dot(Far),-1.,1.)));
        const float Field=bFollow?58.f:FMath::Clamp(2.15*Gap,48.,68.);
        const auto End=StageLens(To,Units[First].Foot,Aim,Field);
        const auto Delta=((Hero-From).Rotation()-(Hero-To).Rotation()).GetNormalized();
        const double Sign=FMath::Sign(Project(End,To,Partner,Frame.Aspect).Horizontal-.5);
        auto Look=bFollow?(Hero-From).Rotation():End.Look+Delta*.78;
        Look.Yaw-=Sign*(bFollow?1.8:3.4);
        const double Turn=(Look-End.Look).GetNormalized().Euler().Size();
        const auto Start=At(End,From,Look);
        FPlan Offer;
        const auto Omit=[&](const TCHAR* Cause)
        {
            if(Frame.bTrace)
                UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_gate t=%.4f shadow=%d decision_id=%d question_id=%llu form=%s reject=%s turn=%.3f size=%.3f far=%.3f margin=%.3f depth=%.1f entry=(%.1f,%.1f,%.1f) exit=(%.1f,%.1f,%.1f)"),
                    Frame.Time,int32(Frame.bShadow),Decision,Topic.Id,Forms[int32(Opening.Form)].Key,Cause,Turn,
                    Offer.Reading.Near.Size,Offer.Reading.Far.Size,Offer.Reading.Near.Margin,
                    Offer.Reading.Near.Centre.Depth,From.X,From.Y,From.Z,To.X,To.Y,To.Z);
        };
        if(Turn>9.95){Omit(TEXT("turn"));continue;}
        if(!Framing(Frame,Topic,Start,bFollow?ECard::B01:ECard::A04,4000+Tried,Offer,true)){Omit(Offer.Reject);continue;}
        if(!Offer.bRunway){Omit(TEXT("no_runway"));continue;}
        if(Baseline.bBridge && !Offer.bBridge){Omit(TEXT("no_bridge"));continue;}
        if(Offer.Reading.Near.Size<.145){Omit(TEXT("entry_size"));continue;}
        Offer.Request=Baseline.Request;
        Offer.Request.bTravel=true;
        Offer.Request.bReset=!Offer.bBridge && !Offer.Request.bOpening && Live.Question.Id!=Topic.Id;
        if(const auto* Veto=Edit.Veto(Offer.Request,Frame.Now,Tempo,Route.Moving())){Omit(Veto);continue;}
        ++Reached;
        if(bFollow)
        {
            FBlocking Design;
            Design.From=First;
            Design.Order=EOrder::Open;
            Design.Form=EForm::Passage;
            Design.bFallback=true;
            Design.Still=.38;
            Design.Merit=1.60+FMath::Min(.22,Offer.Reading.Near.Size*.75);
            const auto Standing=Person(Frame,End,First,true,false);
            if(!Standing.bPresent || Standing.Size>.62 || Standing.Margin<.20 || !FutureClear(Frame,End,First,.65))
                {Omit(TEXT("arrival"));continue;}
            if(!StageRoute(Frame,Offer,End,EMotion::Run,Design)){Omit(TEXT("path"));continue;}
        }
        else if(!StageOpening(Frame,Offer,End,Opening.Form,0.)){Omit(TEXT("path"));continue;}
        if(!Offer.Blocking.bFallback || (!bFollow && !FutureClear(Frame,End,Second,.65)))
            {Omit(TEXT("arrival"));continue;}
        Score(Frame,Offer);
        if(!Offer.bValid || (Offer.Gain&Topic.Wanted)!=(Baseline.Gain&Topic.Wanted)){Omit(TEXT("evidence"));continue;}
        if(!Best.bValid || Offer.Blocking.Merit+Offer.Quality*.35>Best.Blocking.Merit+Best.Quality*.35)Best=Offer;
    }
    if(Frame.bTrace)
        UE_LOG(LogTemp,Display,TEXT("SnowfordDirector beat_portal t=%.4f shadow=%d decision_id=%d question_id=%llu gates=%d framed=%d approved=%d form=%s follow=%d recheck=%d retained=%d"),
            Frame.Time,int32(Frame.bShadow),Decision,Topic.Id,Gates.Num(),Reached,int32(Best.bValid),
            Forms[int32(Best.Blocking.Form)].Key,int32(bFollow),int32(bRecheck),
            int32(bRecheck && Best.bValid && Eye(Best.Path.End).Equals(Hint.Exit,1.)));
    return Best.bValid;
}
}
