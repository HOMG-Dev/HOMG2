#include "Snowford/SnowfordPhotography.h"
#include "Snowford/SnowfordCamera.h"
#include "Combat/CombatBattle.h"

namespace SnowfordLens
{
FPose FStudio::StageLens(const FVector& Camera,const FVector& Foot,const FVector& Aim,double Field)
{
    FPose Pose;
    Pose.FOV=Field;
    Pose.EyeHeight=FMath::Clamp(Camera.Z-Foot.Z,SnowfordCamera::Minimum,SnowfordCamera::Maximum);
    Pose.Radius=FMath::Sqrt(FMath::Square(Pose.EyeHeight)+FVector::DistSquared2D(Camera,Foot));
    return At(Pose,Camera,Aim.Rotation());
}

bool FStudio::RevealTogether(const FFrame& Frame,FPlan& Plan,int32 Partner) const
{
    const auto& Topic=Plan.Question;
    const int32 First=Topic.Near();
    const auto& Units=Frame.Battle.Units;
    if(!Topic.Impact() || !Stage.Mode.bRisk || !Stage.Mode.bStories || Frame.Plumes.IsEmpty() ||
        !Units.IsValidIndex(Partner) || Units[Partner].Active() || Units[First].Active() ||
        !Plan.Reading.Near.bOutcome || Plan.Reading.Near.Size<.120 || Plan.Reading.Near.Margin<.185 ||
        (Plan.Reading.Victims&FCombatWitness::Bit(Partner)))return false;
    const auto& View=Plan.Pose;
    const auto Lens=Eye(View);
    const auto PartnerPoint=Tracks[Partner].Marks[1];
    if(BlastLight(Frame,Lens,PartnerPoint)>=MinTransmission ||
        !Project(View,Lens,PartnerPoint,Frame.Aspect).Inside(.16,.14,.84,.83))return false;
    const double Available=FMath::Min(2.85,Topic.Due-Frame.Time-.45);
    for(double Lead=.35;Lead<=Available;Lead+=.20)
    {
        if(BlastLight(Frame,Lens,PartnerPoint,Lead)<.63)continue;
        const auto Other=Person(Frame,View,Partner,true,false,false,false,false,Lead);
        const double Gap=FMath::Abs(Plan.Reading.Near.Centre.Horizontal-Other.Centre.Horizontal);
        if(!Other.bOutcome || Other.Margin<.17 || Gap<.15)continue;
        bool bLegible=true;
        for(double At:{Lead,Lead+.40})
        for(int32 Subject:{First,Partner})
        {
            const auto Point=Tracks[Subject].Marks[1];
            if(SmokeBlocks(Frame.Battle.Smoke,Lens,Point,Frame.Time+At) ||
                TrailBlocks(Frame.Battle.RocketWake,Frame.Battle.Wind,Lens,Point,Frame.Time+At) ||
                !Person(Frame,View,Subject,true,false,false,false,false,At).bOutcome)bLegible=false;
        }
        if(!bLegible)continue;
        auto& Design=Plan.Blocking;
        Design.From=First;
        Design.To=Partner;
        Design.Order=EOrder::Answer;
        Design.bBridge=Design.bNatural=Design.bReveal=true;
        Design.RevealAt=Lead;
        Design.Merit=.64+FMath::Min(.24,Other.Size)+FMath::Min(.32,Gap)-Lead*.06;
        Plan.Quality+=Design.Merit;
        return true;
    }
    return false;
}

void FStudio::OutcomeAngles(const FFrame& Frame,const FQuestion& Question,FPlan& Best) const
{
    const auto& Units=Frame.Battle.Units;
    const auto* Map=Frame.Battle.SpectatorRoutes();
    const auto* Story=Chain(Question.Id);
    const int32 Main=Question.Near();
    if(!Map || !Units.IsValidIndex(Main) || !Tracks[Main].bSampled ||
        !(Question.Fallen&FCombatWitness::Bit(Main)))return;
    const uint32 Affected=CurrentVictims(Question.ProofId,Question.Fallen);
    const auto SubjectPoint=Tracks[Main].Marks[1];
    const bool bSeveral=FMath::CountBits(Affected)>1;
    FVector Centre=FVector::ZeroVector;
    int32 Total=0,Partner=INDEX_NONE;
    for(const auto& Unit:Units)
    {
        if(!(Affected&FCombatWitness::Bit(Unit.Id)) || !Tracks[Unit.Id].bSampled)continue;
        Centre+=Tracks[Unit.Id].Marks[1];
        if(Unit.Id!=Main)Partner=Unit.Id;
        ++Total;
    }
    if(!Total)return;
    Centre/=double(Total);
    const auto Direction=bSeveral && Partner>=0?Tracks[Partner].Marks[1]-SubjectPoint:
        Question.Impact()?Centre-Question.Destination:Question.Destination-Centre;
    const auto Axis=Direction.IsNearlyZero()?Frame.View.Look.Yaw:Direction.Rotation().Yaw;
    const double Spread=bSeveral?FVector::Dist2D(Centre,SubjectPoint)*2.:0.;
    int32 Variant=2000;
    for(double Pitch:{19.,36.,55.,68.})
    for(double Sign:{1.,-1.})
    for(double Bearing:{83.,49.,132.,18.,164.})
    {
        if(Pitch>55. && !bSeveral)continue;
        const auto Look=FRotator(-Pitch,Axis+Bearing*Sign,0.);
        const double Projected=Spread*FMath::Sin(FMath::DegreesToRadians(Bearing));
        const double Range=FMath::Clamp(600.+Projected*.82,600.,1700.);
        const auto Lens=Centre-Look.Vector()*Range;
        if(!Safe(Frame,Lens,Lens) || InCloud(Frame,Lens,0.) ||
            !Map->Sees(Lens,SubjectPoint) || !Map->Sees(Lens,SubjectPoint+FVector(0,0,24.)))continue;
        FPose View;
        View.Radius=Range;
        View.EyeHeight=FMath::Clamp(Lens.Z-Units[Main].Foot.Z,SnowfordCamera::Minimum,SnowfordCamera::Maximum);
        const double HalfWidth=bSeveral?FMath::Max(372.,Projected*.86+48.):440.;
        View.FOV=FMath::Clamp(2.*FMath::RadiansToDegrees(FMath::Atan2(HalfWidth,Range)),41.,66.);
        View=At(View,Lens,Look);
        FPlan Candidate;
        if(!Framing(Frame,Question,View,Question.Impact()?ECard::D03:ECard::A01,++Variant,Candidate))continue;
        if(Story && (Candidate.Reading.Victims&~Story->Observed)==0)continue;
        const auto& PersonRead=Candidate.Reading.Near;
        Candidate.Quality+=.45*FMath::Min(.32,PersonRead.Size)+.14*int32(Pitch<50.);
        if(Partner>=0 && (Candidate.Reading.Victims&FCombatWitness::Bit(Partner)))
        {
            const auto Other=Person(Frame,View,Partner,true,false);
            const double Gap=FMath::Abs(PersonRead.Centre.Horizontal-Other.Centre.Horizontal);
            if(Gap<.11 || !FutureClear(Frame,View,Partner,.40))continue;
            Candidate.Blocking.From=Main;
            Candidate.Blocking.To=Partner;
            Candidate.Blocking.Order=EOrder::Answer;
            Candidate.Blocking.bBridge=true;
            Candidate.Quality+=.45+FMath::Min(.30,Other.Size)+FMath::Min(.35,Gap);
        }
        else if(Partner>=0)RevealTogether(Frame,Candidate,Partner);
        Score(Frame,Candidate);
        if(Prefer(Candidate,Best,true))Best=Candidate;
    }
}

void FStudio::StageAngles(const FFrame& Frame,const FQuestion& Question,FPlan& Best,TArray<FPlan>* Angles) const
{
    const auto* Map=Frame.Battle.SpectatorRoutes();
    const auto& Units=Frame.Battle.Units;
    const int32 First=Question.Near();
    int32 Second=Question.Secondary;
    if(!Map || !Units.IsValidIndex(First))return;
    if(Question.Intent.bSite)
    {
        const FVector Subject=AnchorPoint(Units[First]);
        const FVector Place=Question.Intent.Site;
        const auto Direction=(Place-Subject).GetSafeNormal2D();
        const auto Normal=Question.Intent.Normal.GetSafeNormal2D();
        const auto Axis=Normal.IsNearlyZero()?Direction:Normal;
        const double Span=FVector::Dist2D(Subject,Place);
        if(Axis.IsNearlyZero())return;
        int32 SiteIndex=3000;
        for(double Offset:{-72.,-32.,5.,37.,77.,130.,-133.,180.})
        for(double Lift:{175.,325.,520.})
        {
            const auto Heading=Axis.RotateAngleAxis(Offset,FVector::UpVector);
            auto Camera=(Subject+Place)*.5-Heading*FMath::Clamp(495.+Span*.98,520.,2400.);
            Camera.Z=Map->Ground(Camera).Z+Lift;
            if(!Safe(Frame,Camera,Camera) || !Map->Sees(Camera,Place) || !Map->Sees(Camera,Subject))continue;
            const auto Aim=((Subject-Camera).GetSafeNormal()*.56+(Place-Camera).GetSafeNormal()*.44).GetSafeNormal();
            const auto Pose=StageLens(Camera,Units[First].Foot,Aim,55.);
            FPlan Site;
            if(!Framing(Frame,Question,Pose,ECard::A01,++SiteIndex,Site))continue;
            const auto PlaceOnScreen=Project(Pose,Camera,Place,Frame.Aspect);
            const double Gap=PlaceOnScreen.Distance(Site.Reading.Near.Centre,Frame.Aspect);
            if(Span>340. && Gap<.12)continue;
            Site.Quality+=.15+FMath::Min(.33,Gap);
            Site.Blocking.From=First;
            Site.Blocking.Order=Question.Intent.Order;
            Score(Frame,Site);
            if(Prefer(Site,Best,true))Best=Site;
        }
        return;
    }
    if(Question.Impact())
    {
        Second=INDEX_NONE;
        const uint32 Eligible=CurrentVictims(Question.ProofId,Question.Victims);
        for(const auto& Victim:Units)
        {
            const auto Bit=FCombatWitness::Bit(Victim.Id);
            if(Victim.Id==First || !(Eligible&Bit))continue;
            Second=Victim.Id;
            if(Bit&Question.Fallen)break;
        }
    }
    if(!Units.IsValidIndex(Second) || First==Second)return;
    const auto& Main=Units[First];
    const auto& Other=Units[Second];
    const FVector Near=AnchorPoint(Main);
    const FVector Far=AnchorPoint(Other);
    const double Separation=FVector::Dist2D(Near,Far);
    if(Separation<95. || Separation>8200.)return;
    const FVector Along=(Far-Near).GetSafeNormal2D();
    const FVector Across=FVector::CrossProduct(FVector::UpVector,Along);
    const bool bPresent=bool(Stage.Readable&FCombatWitness::Bit(First));
    const bool bSecond=bool(Stage.Readable&FCombatWitness::Bit(Second));
    const bool bParallel=Tracks[First].bLeaving && Tracks[Second].bLeaving &&
        FVector::DotProduct(Tracks[First].TravelAxis,Tracks[Second].TravelAxis)>.65;
    const double Bias=bPresent && !bSecond?.61:bSecond && !bPresent?.36:.49;
    int32 Variant=1000;
    for(double Side:{-1.,1.})
    for(double Degrees:{19.,42.,78.,139.,162.,28.,61.,112.,151.})
    {
        if(!Angles && (Degrees==28. || Degrees==61. || Degrees==112. || Degrees==151.))continue;
        if(Separation>3000. && Degrees>50.)continue;
        const double Angle=FMath::DegreesToRadians(Degrees);
        const FVector Axis=Along*FMath::Cos(Angle)+Across*Side*FMath::Sin(Angle);
        const double Depth=FMath::Max(525.,Separation*FMath::Sin(Angle)*1.45);
        const FVector Pivot=Degrees>90.?Far:Near;
        for(double Elevation:{155.,345.,224.,495.})
        {
            if(!Angles && (Elevation==224. || Elevation==495.))continue;
            ++Variant;
            FVector Camera=Pivot-Axis*FMath::Min(2350.,Depth);
            Camera.Z=Map->Ground(Camera).Z+Elevation;
            if(!Safe(Frame,Camera,Camera) || FallenBlocks(Frame.Fallen,Camera,Camera))continue;
            const FVector Left=(Near-Camera).GetSafeNormal(),Right=(Far-Camera).GetSafeNormal();
            const double Gap=FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Left.Dot(Right),-1.,1.)));
            if(Gap>42. || Gap<3.8)continue;
            const double Fov=FMath::Clamp(Gap*(Question.Impact()?2.7:2.20),Separation>2000.?32.:46.,66.);
            const double Lead=bParallel?.26:Tracks[First].bLeaving?.15:0.;
            FVector Focus=(Left*(1.-Bias)+Right*Bias).GetSafeNormal();
            Focus=(Focus+Tracks[First].Speed*Lead/FMath::Max(550.,Depth)).GetSafeNormal();
            const auto Pose=StageLens(Camera,Main.Foot,Focus,Fov);
            const auto Point=Project(Pose,Camera,Near,Frame.Aspect);
            const auto Back=Project(Pose,Camera,Far,Frame.Aspect);
            if(!Point.Inside(.16,.15,.84,.83) || !Back.Inside(.15,.12,.85,.85) ||
                FMath::Abs(Point.Horizontal-Back.Horizontal)<.135)continue;
            FPlan Test;
            if(!Framing(Frame,Question,Pose,Question.Impact()?ECard::D03:ECard::A04,Variant,Test))continue;
            if(Question.Impact())
            {
                if(!(Test.Reading.Victims&FCombatWitness::Bit(Second)))continue;
            }
            else if(!(Test.Reading.Bits&Relation) || FMath::Max(Test.Reading.Near.Size,Test.Reading.Far.Size)<.125 ||
                FMath::Min(Test.Reading.Near.Size,Test.Reading.Far.Size)<.050)continue;
            if(Test.Reading.Near.Size>.66 || Test.Reading.Far.Size>.66)continue;
            const bool bReverse=Degrees>90. && !Question.Outcome();
            Test.Blocking.Order=bReverse?EOrder::Watch:Question.Intent.Order;
            Test.Blocking.From=bReverse?Second:First;
            Test.Blocking.To=bReverse?First:Second;
            Test.Blocking.bBridge=true;
            Test.Quality+=.16+.20*int32(bPresent!=bSecond && bPresent!=bReverse)+
                .12*int32(bParallel && Degrees>=42. && Degrees<150.);
            Score(Frame,Test);
            if(Angles && Test.bValid && Test.bRunway && Test.Reading.Near.Size>=.115 && Test.Reading.Far.Size>=.067)
                Angles->Add(Test);
            if(Prefer(Test,Best,true))Best=Test;
        }
    }
}

bool FStudio::DirectBeat(const FFrame& Frame,FPlan& Plan) const
{
    const auto& Topic=Plan.Question;
    const auto& Units=Frame.Battle.Units;
    const auto* Map=Frame.Battle.SpectatorRoutes();
    const bool bReverse=Plan.Blocking.From>=0 && Plan.Blocking.From==Topic.Secondary &&
        Plan.Blocking.To==Topic.Near() && !Topic.Outcome() && Plan.Reading.Far.bPresent;
    const int32 First=bReverse?Topic.Secondary:Topic.Near();
    if(!Map || !Units.IsValidIndex(First) || !Plan.Reading.Near.bPresent || Topic.Intent.bSite ||
        Topic.Fallen || Topic.bPayload || Topic.bRescue || Topic.bLastMan || Plan.bRecovery ||
        Topic.Finishing() || Topic.bRest || (Topic.Outcome() && !Plan.Reading.Near.bOutcome))return false;
    const auto& Main=Units[First];
    const auto& Track=Tracks[First];
    const FPose Start=Plan.Choice==EChoice::Cut?Plan.Pose:Frame.View;
    const auto Camera=Eye(Start);
    const auto Forward=Start.Look.Vector().GetSafeNormal2D();
    const auto Side=FVector::CrossProduct(FVector::UpVector,Forward);
    const auto Origin=AnchorPoint(Main);
    const double Range=FVector::Dist2D(Camera,Origin);
    const bool bWide=Topic.bContext && Range>2050.;
    const auto Facing=Project(Start,Camera,Origin,Frame.Aspect);
    if(!Facing.Inside(.11,.10,.89,.90) || Range<230.)return false;
    int32 Second=bReverse?Topic.Near():Topic.Secondary;
    if(!Units.IsValidIndex(Second) || !Units[Second].Active())
    {
        double Best=-1.;
        Second=INDEX_NONE;
        for(const auto& Person:Units)
        {
            if(Person.Id==First || !Person.Active())continue;
            const auto& OtherTrack=Tracks[Person.Id];
            const bool bShared=!!(Topic.Intent.Group&FCombatWitness::Bit(Person.Id));
            if(!bShared && (!Topic.bContext && !Topic.bMoving))continue;
            if(!bShared && (Person.Team!=Main.Team || FVector::Dist2D(Person.Foot,Main.Foot)>1950.))continue;
            if(!bShared && !OtherTrack.bLeaving && !Track.bLeaving && !Person.Firing())continue;
            const auto Point=Project(Start,Camera,Body(Person),Frame.Aspect);
            if(!Point.Inside(-.13,.04,1.13,.94))continue;
            const double Value=double(bShared)*2.+double(OtherTrack.bLeaving)+
                FMath::Min(.6,FMath::Abs(Point.Horizontal-Facing.Horizontal));
            if(Value>Best){Best=Value;Second=Person.Id;}
        }
    }
    const bool bTwo=Units.IsValidIndex(Second);
    const bool bRunning=Track.bLeaving && Track.Reverse==0.;
    if(!bTwo && !bRunning && !bWide && !Main.Position.Valid() && !Topic.Outcome())return false;
    const auto Other=bTwo?AnchorPoint(Units[Second]):Origin;
    const auto Before=bTwo?Person(Frame,Start,Second,false,false,bWide):FPerson();
    const auto Far=Project(Start,Camera,Other,Frame.Aspect);
    const double Gap=bTwo?Far.Horizontal-Facing.Horizontal:0.;
    const bool bTogether=bTwo && Before.bPresent && Before.Size>=.065 && FMath::Abs(Gap)>.095;
    const bool bMovingOther=bTwo && Tracks[Second].bLeaving;
    const double Direction=Gap>=0.?1.:-1.;
    const double Width=2.*FMath::Tan(FMath::DegreesToRadians(Start.FOV*.5));
    const double Travel=FVector::DotProduct(Track.Speed,Side);
    const double Natural=bRunning?Travel*.65/FMath::Max(1.,Facing.Depth*Width):0.;
    const bool bStillGood=KeepsFrame(Frame,Topic,Start);
    const bool bBusy=Frame.Now-LastSafety<3.2 || Edit.Count(Frame.Now)>=2 || Stage.Load>=1.7;
    const bool bRepeated=Stage.Forms.Num()>=2 && Stage.Forms.Last()==Stage.Forms.Last(1);
    const bool bWait=Topic.Intent.Change==EChange::Pause && bTogether;
    const bool bAction=bTogether && (bRunning || bMovingOther);
    FBlocking Base;
    Base.From=First;
    Base.To=Second;
    Base.Order=bReverse?Plan.Blocking.Order:Topic.Intent.Order;
    Base.bBridge=bTwo;
    Base.bFallback=true;
    Base.Still=Base.Merit=bWait?1.6:bAction && bStillGood?.83:bTogether?.57:.16;
    if(bBusy)Base.Merit+=.28;
    if(bRunning && !bStillGood)Base.Merit=-.1;
    if(bAction && bStillGood && FMath::Abs(Natural)>.07)
    {
        Base.Order=EOrder::Watch;
        Base.bNatural=true;
        Base.Merit+=.22;
    }
    Plan.Blocking=Base;
    if(bWait || (bBusy && bStillGood && bAction))return true;
    struct FOption
    {
        FPose End;
        EMotion Motion;
        FBlocking Design;
        double Bend;
    };
    TArray<FOption,TInlineAllocator<16>> Options;
    const auto Consider=[&](EForm Form,EOrder Order,const FVector& Offset,double Yaw,double Tilt,
        EMotion Motion,double Bend=0.)
    {
        const auto Position=Camera+Offset;
        FPose End=At(Start,Position,Start.Look+FRotator(Tilt,Yaw,0.));
        const auto Close=Project(End,Position,Origin,Frame.Aspect);
        const auto Distant=Project(End,Position,Other,Frame.Aspect);
        if(!Close.Inside(.09,.09,.91,.89) || !Safe(Frame,Position,Position) || !Clear(Frame,End,Origin))return;
        if(bRunning)
        {
            const auto Future=Origin+Track.Speed*.65;
            const auto Step=Project(End,Position,Future,Frame.Aspect);
            if(!Step.Inside(.06,.06,.94,.92) && !bTogether)return;
        }
        const double Spacing=Distant.Horizontal-Close.Horizontal;
        const double NewSeparation=FMath::Abs(Spacing)-FMath::Abs(Gap);
        const double SizeChange=Facing.Depth/Close.Depth-1.;
        const double Approach=bTwo?FMath::Abs(Far.Horizontal-.5)-FMath::Abs(Distant.Horizontal-.5):0.;
        const bool bArrival=bTwo && Distant.Inside(.11,.08,.89,.89) && Clear(Frame,End,Other) &&
            FMath::Abs(Spacing)>.092 && Gap*Spacing>=0.;
        if(bTogether && !bArrival)return;
        if(bTwo && !bArrival && !bRunning && !bWide)return;
        if(bTwo && bArrival)
        {
            const auto Check=Person(Frame,End,Second,true,false,bWide);
            if(!Check.bPresent || Check.Size<(bWide?.016:.060))return;
        }
        if(Topic.Outcome() && !Person(Frame,End,First,true,false).bOutcome)return;
        const double ScreenTravel=Close.Horizontal-Facing.Horizontal;
        const double Runway=bRunning?-ScreenTravel*FMath::Sign(Natural):0.;
        const bool bNewLayer=bArrival && !bTogether;
        const bool bNewSpace=bArrival && NewSeparation>=.045 && FMath::Abs(Spacing)<.65;
        const bool bPassing=bArrival && Approach>.060 && FMath::Abs(Distant.Horizontal-.5)<.22 &&
            (bMovingOther || bRunning || Topic.Intent.Order==EOrder::Pass || Topic.Intent.Order==EOrder::Open);
        const bool bAhead=bRunning && Runway>.052 && FMath::Abs(Natural)>.05;
        const bool bScale=FMath::Abs(SizeChange)>.10 && (bRunning || bWide || Topic.Outcome() ||
            (bArrival && (bMovingOther || FMath::Abs(Other.Z-Origin.Z)>60.)));
        bool bExpansion=false;
        if(bWide)
        {
            const auto Final=Read(Frame,Topic,End,true);
            if(!Final.bValid)return;
            bExpansion=(Final.People&~Plan.Reading.People)!=0;
        }
        if(!bNewLayer && !bNewSpace && !bPassing && !bAhead && !bScale && !bExpansion)return;
        if(Form==EForm::Pan && !bPassing && !bAhead)return;
        if(Form==EForm::Height && !bExpansion && !bNewLayer && !bScale)return;
        if(Form==EForm::Arc && !bNewLayer && !bNewSpace && !bPassing)return;
        auto Design=Base;
        Design.Order=Order;
        Design.Form=Form;
        Design.bNatural=false;
        Design.bBridge=bArrival;
        Design.bReveal=bNewLayer && (!Before.bPresent || Before.Size<.055 || FMath::Abs(Gap)<.085);
        Design.Merit=(bNewLayer?1.55:bExpansion?1.45:bPassing?1.07:bNewSpace?.96:bAhead?.92:.80)+
            FMath::Clamp(Approach*.8+NewSeparation*.9+FMath::Abs(SizeChange)*.55,-.20,.28);
        if(bRepeated && Stage.Forms.Last()==Form)Design.Merit-=.27;
        if(bBusy)Design.Merit-=.18;
        if(Order==Topic.Intent.Order)Design.Merit+=.10;
        if(bMovingOther && bPassing)Design.Merit+=.13;
        if(bRunning && !bStillGood && !bArrival && Motion!=EMotion::Run)return;
        if(Design.Merit<Base.Merit+.045)return;
        Options.Add({End,Motion,Design,Bend});
    };
    if(bTwo && Far.Depth>100.)
    {
        const double Lower=bWide?210.:52.;
        const double Upper=bWide?610.:128.;
        const double Offset=FMath::Clamp(Range*.143,Lower,Upper);
        const double Parallax=Far.Depth>Facing.Depth?Direction:-Direction;
        const double Swing=FMath::Min(8.5,FMath::RadiansToDegrees(FMath::Atan2(Offset,Range)));
        const auto Sweep=Side*Parallax*Offset;
        if(Stage.Mode.bPan && FMath::Abs(Gap)>.145)
            Consider(EForm::Pan,EOrder::Pass,FVector::ZeroVector,Direction*FMath::Clamp(
                FMath::Abs(Gap)*Start.FOV*.42,4.,8.2),0.,EMotion::Join);
        if(Stage.Mode.bArc && !bWide)
        {
            Consider(EForm::Arc,EOrder::Open,Sweep-Forward*24.,-Parallax*Swing*.74,0.,EMotion::Join,23.*Parallax);
            Consider(EForm::Arc,EOrder::Pass,Sweep*.75+Forward*46.,-Parallax*Swing*.35,0.,EMotion::Join,18.*Parallax);
        }
        Consider(EForm::Slide,EOrder::Open,Sweep*.78,-Parallax*Swing*.50,0.,bWide?EMotion::District:EMotion::Join);
        if(!bWide && !bTogether)
            Consider(EForm::Slide,EOrder::Open,-Sweep*.75,Parallax*Swing*.68,0.,EMotion::Join);
        const double Rise=FMath::Clamp(Range*.120,50.,330.);
        const auto Above=Sweep*.30+FVector(0.,0.,Rise)-Forward*Rise*.33;
        const double Tilt=FRotator::NormalizeAxis((Origin-Camera-Above).Rotation().Pitch-(Origin-Camera).Rotation().Pitch);
        Consider(EForm::Height,EOrder::Open,Above,-Parallax*Swing*.23,Tilt*.76,EMotion::Lift);
    }
    if(bRunning && !Track.TravelAxis.IsNearlyZero())
    {
        const double Amount=FMath::Clamp(Track.Speed.Size2D()*.78,85.,325.);
        const double Follow=FMath::Clamp(FMath::RadiansToDegrees(FMath::Atan2(Travel*.55,Range)),-8.,8.);
        const FVector Along=Track.TravelAxis*Amount;
        Consider(EForm::Release,EOrder::Watch,Along,Follow*.53,0.,EMotion::Run);
        if(!bStillGood && Range>540.)
            Consider(EForm::Follow,EOrder::Watch,Along*1.55,Follow*.82,0.,EMotion::Run);
        if(Stage.Mode.bPan && FMath::Abs(Follow)>=3.5)
            Consider(EForm::Pan,EOrder::Watch,FVector::ZeroVector,Follow,0.,EMotion::Join);
    }
    if(bWide || bTogether || Topic.Outcome() || bRunning)
    {
        const double Amount=FMath::Clamp(Range*.145,68.,bWide?590.:172.);
        const double Pitch=(Origin-Camera).Rotation().Pitch;
        const auto Offset=Forward*(Topic.Outcome() || (bTogether && !bRunning)?Amount:-Amount);
        const double Tilt=FRotator::NormalizeAxis((Origin-Camera-Offset).Rotation().Pitch-Pitch);
        Consider(Forward.Dot(Offset)>0.?EForm::Press:EForm::Release,bRunning?EOrder::Watch:EOrder::Open,
            Offset,Direction*(bTogether?3.3:0.),Tilt*.68,bWide?EMotion::District:EMotion::Join);
    }
    Options.StableSort([](const FOption& Left,const FOption& Right){return Left.Design.Merit>Right.Design.Merit;});
    for(const auto& Option:Options)
    {
        if(StageRoute(Frame,Plan,Option.End,Option.Motion,Option.Design,Option.Bend))return true;
    }
    return Base.bNatural || (bTogether && bStillGood && !bRunning);
}
}
