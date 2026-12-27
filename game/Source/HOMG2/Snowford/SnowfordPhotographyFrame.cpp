#include "Snowford/SnowfordPhotography.h"
#include "Snowford/SnowfordCamera.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"
#include "Combat/CombatDestruction.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"

namespace SnowfordLens
{
void FTrack::Sample(const ACombatBattleSimulation& Battle,const FCombatFighter& Soldier)
{
    bWeapon=bSampled=false;
    const auto* Figure=Battle.Figures.IsValidIndex(Soldier.Id)?Battle.Figures[Soldier.Id].Get():nullptr;
    const bool bStanding=Soldier.Active();
    const double Height=Soldier.HeadHeight();
    Marks[0]=Soldier.Foot+FVector(0,0,bStanding?Height+10.:51.);
    Marks[1]=Soldier.Foot+FVector(0,0,bStanding?Height*.74:38.);
    Marks[2]=Soldier.Foot+FVector(0,0,bStanding?Height*.50:24.);
    Marks[3]=Marks[4]=Soldier.Foot+FVector(0,0,9.);
    if(!Figure || !Figure->Body || Figure->IsHidden())return;
    static const FName Sockets[]={TEXT("head"),TEXT("spine_03"),TEXT("pelvis"),TEXT("foot_l"),TEXT("foot_r")};
    for(int32 Index=0;Index<UE_ARRAY_COUNT(Sockets);++Index)
    {
        if(!Figure->Body->DoesSocketExist(Sockets[Index]))continue;
        const FVector Point=Index==1?Figure->DragAnchor():Figure->Body->GetSocketLocation(Sockets[Index]);
        if(Point.ContainsNaN() || FVector::Dist(Point,Soldier.Foot)>(bStanding?240.:480.))continue;
        if(FVector::Dist2D(Point,Soldier.Foot)>95. && bStanding)continue;
        if(bStanding && Index==0 && Point.Z-Soldier.Foot.Z<60.)continue;
        Marks[Index]=Point;
        if(Index==0 && bStanding)Marks[Index].Z+=10.;
        if(Index==1)bSampled=true;
    }
    const auto Phase=Soldier.Action;
    if(!bStanding || !Figure->VisibleWeapon(Phase))return;
    Hand=Phase==ECombatAction::Launch?Figure->ReleasePoint(ECombatPayload::RPG):
        Phase==ECombatAction::ThrowFrag?Figure->ReleasePoint(ECombatPayload::Frag):Figure->Muzzle();
    bWeapon=!Hand.ContainsNaN() && FVector::Dist(Hand,Soldier.Foot)<270. && Hand.Z-Soldier.Foot.Z>30.;
}

FVector FStudio::Body(const FCombatFighter& Unit)
{
    return Unit.Foot+FVector(0,0,Unit.Active()?Unit.HeadHeight()*.7:38.);
}

FVector FStudio::AnchorPoint(const FCombatFighter& Unit)
{
    FVector Point=Unit.Foot;
    if(Unit.Position.Valid() && Unit.Active() && (Unit.Exposing() || Unit.Action==ECombatAction::Hide ||
        Unit.Action==ECombatAction::Retract) && FVector::Dist2D(Point,Unit.Position.Hide)<225. &&
        FVector::Dist2D(Unit.Position.Fire,Unit.Position.Hide)<245.)
        Point=FMath::Lerp(Unit.Position.Hide,Unit.Position.Fire,.5);
    return Point+FVector(0,0,Unit.Active()?85.:43.);
}

FPose FStudio::At(FPose View,const FVector& Point,const FRotator& Angles)
{
    return FDirector::PlaceLens(View,Point,FVector(Angles.Pitch,Angles.Yaw,View.FOV));
}

void FStudio::GatherCrowns(FFrame& Frame)
{
    const auto* Structures=Frame.Battle.Structures();
    if(!Structures)return;
    for(const auto& Tree:Frame.Controller.Canopies)
    {
        const auto* Grove=Tree.Component.Get();
        if(!Grove || !Structures->IsFelled(Grove,Tree.Index))continue;
        const UStaticMesh* Mesh=Grove->GetStaticMesh();
        FTransform Pose;
        if(!Mesh || !Grove->GetInstanceTransform(Tree.Index,Pose,true))continue;
        const auto Bounds=Mesh->GetBounds();
        Frame.Fallen.Add({Pose,Bounds.Origin+FVector(0,0,Bounds.BoxExtent.Z*.15),
            Bounds.BoxExtent*FVector(1.,1.,.85)});
    }
}

bool FStudio::FallenBlocks(TConstArrayView<FFallenCrown> Crowns,const FVector& Origin,const FVector& Point)
{
    for(const auto& Crown:Crowns)
    {
        const FVector LocalEye=Crown.Pose.InverseTransformPosition(Origin);
        const FVector Gap=(LocalEye-Crown.Centre).GetAbs();
        if(Gap.X<Crown.Extent.X && Gap.Y<Crown.Extent.Y && Gap.Z<Crown.Extent.Z)return true;
        const FVector Target=Crown.Pose.InverseTransformPosition(Point);
        if(FDirector::CrownOverlap(LocalEye,Target,Crown.Centre,Crown.Extent)>.65)return true;
    }
    return false;
}

bool FStudio::Clear(const FFrame& Frame,const FPose& View,const FVector& Point,uint64 IgnoreBurst,double Lead)
{
    const FVector Origin=Eye(View);
    return !FallenBlocks(Frame.Fallen,Origin,Point) && Frame.Battle.SpectatorCanSee(Origin,Point) &&
        BlastLight(Frame,Origin,Point,Lead,IgnoreBurst)>=MinTransmission &&
        !FDirector::BackblastBlocks(Frame.Battle,Origin,Point);
}

bool FStudio::SmokeBlocks(TConstArrayView<FCombatSmoke> Clouds,const FVector& Eye,const FVector& Point,double At)
{
    float Transmission=1.f;
    for(const auto& Cloud:Clouds)
        Transmission*=1.f-Cloud.Opacity(Eye,Point,float(At));
    return 1.f-Transmission>=FCombatSmoke::BlockThreshold;
}

bool FStudio::TrailBlocks(TConstArrayView<FCombatWake> Wakes,const FVector& Wind,const FVector& Eye,
    const FVector& Point,double At)
{
    const FVector Drift=Wind*.43+FVector(0,0,28.);
    for(const auto& Wake:Wakes)
    {
        const double Age=At-Wake.Born;
        if(Wake.bExhaust || Age<=0. || At-Wake.Until>=FCombatWake::Lifetime)continue;
        const double Length=FVector::Dist(Wake.A,Wake.B);
        if(Length<.1)continue;
        const double Travel=Length/FCombatThrow::RocketSpeed;
        const FVector Start=Wake.A+Drift*Age;
        const FVector End=Wake.B+Drift*FMath::Max(0.,Age-Travel);
        FVector Sight,Trail;
        const double Span=FVector::Dist(Start,End);
        if(Span<.01)continue;
        if(Eye.Equals(Point,.01))
        {
            Sight=Eye;
            Trail=FMath::ClosestPointOnSegment(Eye,Start,End);
        }
        else FMath::SegmentDistToSegmentSafe(Eye,Point,Start,End,Sight,Trail);
        const double Fraction=FVector::Dist(Trail,Start)/Span;
        const double Local=Age-Fraction*Travel;
        if(Local<.01 || Local>=FCombatWake::Lifetime)continue;
        const double Fade=1.-FMath::SmoothStep(.25,double(FCombatWake::Lifetime),Local);
        const double Core=11.+7.*FMath::SmoothStep(.01,.16,Local)+19.*Local+10.*FMath::Sqrt(Local);
        if(Fade>=.2 && FVector::Dist(Sight,Trail)<Core*(1.+.6*Fade))return true;
    }
    return false;
}

bool FStudio::Safe(const FFrame& Frame,const FVector& From,const FVector& To)
{
    const auto* Routes=Frame.Battle.SpectatorRoutes();
    if(!Routes || !Routes->World || To.ContainsNaN() ||
        !FDirector::CameraHasGroundClearance(Frame.Controller,To))return false;
    const auto Shape=FCollisionShape::MakeSphere(12.f);
    if(From.Equals(To,.001))
        return !Routes->World->OverlapBlockingTestByChannel(To,FQuat::Identity,ECC_Visibility,Shape,Routes->Geometry);
    return !Routes->World->SweepTestByChannel(From,To,FQuat::Identity,ECC_Visibility,Shape,Routes->Geometry);
}

bool FStudio::Fit(const FFrame& Frame,const FQuestion& Question,ECard Card,double Side,
    double Depth,double Height,double Fov,double Azimuth,FPose& Out)
{
    const auto& Units=Frame.Battle.Units;
    const auto* Routes=Frame.Battle.SpectatorRoutes();
    if(!Routes || !Units.IsValidIndex(Question.Near()))return false;
    const auto& Unit=Units[Question.Near()];
    const auto& Rules=Cards[int32(Card)];
    FVector Anchor=AnchorPoint(Unit);
    FVector Axis=(Question.Destination-Question.Origin).GetSafeNormal2D();
    if(Card==ECard::B02 || Card==ECard::B03 || (Card==ECard::E01 && Question.bMoving))
    {
        Axis=Unit.Move.GetSafeNormal2D();
        if(Axis.IsNearlyZero())Axis=(Unit.FinalGoal-Unit.Foot).GetSafeNormal2D();
        if(Card==ECard::E01 && Units.IsValidIndex(Question.Secondary))
            Anchor=FMath::Lerp(Anchor,AnchorPoint(Units[Question.Secondary]),.43);
    }
    if(Card==ECard::D03 && !Question.Impact())
    {
        if(FVector::Dist2D(Anchor,Question.Destination)>2300.)return false;
        Anchor=FMath::Lerp(Anchor,Question.Destination+FVector(0,0,65.),.36);
        Axis=-Axis;
    }
    if(Card==ECard::D01 || Card==ECard::D02)Anchor=Unit.Foot+FVector(0,0,85.);
    if(Axis.IsNearlyZero())Axis=(Unit.AimPoint-Unit.Foot).GetSafeNormal2D();
    if(Axis.IsNearlyZero())return false;
    const double Bearing=Axis.Rotation().Yaw+Side*Azimuth;
    const bool bMirror=(Side>0.)!=(Card==ECard::D03 && !Question.Impact());
    const double Horizontal=bMirror?1.-Rules.Horizontal:Rules.Horizontal;
    FVector Centre;
    FRotator Look;
    double Ground=Unit.Foot.Z;
    for(int32 Pass=0;Pass<2;++Pass)
    {
        if(!SeedLens(Anchor,Ground+Height*100.,Depth*100.,Bearing,Fov,Frame.Aspect,
            Horizontal,Rules.Vertical,Centre,Look))return false;
        Ground=Routes->Ground(Centre).Z;
        if(FMath::Abs(Centre.Z-Ground-Height*100.)<=6.)break;
        if(Pass==1)return false;
    }
    Out.FOV=float(Fov);
    Out.EyeHeight=FMath::Clamp(Centre.Z-Unit.Foot.Z,SnowfordCamera::Minimum,SnowfordCamera::Maximum);
    Out.Radius=FMath::Sqrt(FMath::Square(Out.EyeHeight)+FVector::DistSquared2D(Centre,Anchor));
    Out=At(Out,Centre,Look);
    const FVector Bar=Anchor-FVector(0,0,85.);
    const double Scale=Project(Out,Centre,Bar,Frame.Aspect).Vertical-
        Project(Out,Centre,Bar+FVector(0,0,170.),Frame.Aspect).Vertical;
    if(Scale<Rules.MinBar || Scale>Rules.MaxBar)return false;
    return Safe(Frame,Centre,Centre);
}

FPerson FStudio::Person(const FFrame& Frame,const FPose& View,int32 Id,bool bEntryView,bool bHands,
    bool bWide,bool bRocket,bool bGrenade,double DustLead) const
{
    FPerson PersonRead;
    if(!Frame.Battle.Units.IsValidIndex(Id))return PersonRead;
    const auto& Subject=Frame.Battle.Units[Id];
    const auto& Track=Tracks[Id];
    const auto& Points=Track.Marks;
    const FVector Origin=Eye(View);
    if(Stage.Mode.bMotion && InCloud(Frame,Origin,DustLead))return PersonRead;
    const FVector Centre=Subject.Active()?(Points[0]+Points[2])*.5:Points[1];
    const FProjection ScreenPoint=Project(View,Origin,Centre,Frame.Aspect);
    PersonRead.Centre=ScreenPoint;
    PersonRead.Margin=ScreenPoint.Margin();
    if(!(bEntryView?ScreenPoint.Inside():ScreenPoint.Inside(.04,.05,.96,.93)))return PersonRead;
    const double FullWidth=2.*ScreenPoint.Depth*FMath::Tan(FMath::DegreesToRadians(View.FOV*.5));
    const double Marker=Subject.Active()?175.:205.;
    if(Marker*Frame.Aspect/FullWidth<(bWide?.009:.012))return PersonRead;
    const auto ThroughWake=[&](const FVector& Point)
    {
        return Stage.Mode.bMotion && TrailBlocks(Frame.Battle.RocketWake,Frame.Battle.Wind,
            Origin,Point,Frame.Battle.EffectsTime()+DustLead);
    };
    const auto Line=[&](const FVector& Point)
    {
        if(ThroughWake(Point) || !Clear(Frame,View,Point,0,DustLead))return false;
        const double Range=FVector::Dist(Origin,Point);
        for(const auto& Other:Frame.Battle.Units)
        {
            if(Other.Id==Id || !Other.Active())continue;
            const FVector OtherBody=Body(Other);
            if(FVector::DistSquared(Origin,OtherBody)>FMath::Square(FMath::Max(0.,Range-50.)))continue;
            if(FMath::PointDistToSegmentSquared(OtherBody,Origin,Point)<FMath::Square(26.))return false;
            if(Stage.Mode.bMotion && FVector::DistSquared(Origin,OtherBody)<FMath::Square(285.))
            {
                const auto& OtherTrack=Tracks[Other.Id];
                const auto Head=OtherTrack.Marks[0]-FVector(0,0,14.);
                const auto Shoulders=FMath::Lerp(Head,OtherTrack.Marks[1],.62);
                if(FMath::PointDistToSegmentSquared(Head,Origin,Point)<FMath::Square(17.) ||
                    FMath::PointDistToSegmentSquared(Shoulders,Origin,Point)<FMath::Square(28.) ||
                    FMath::PointDistToSegmentSquared(OtherTrack.Marks[2],Origin,Point)<FMath::Square(21.))return false;
            }
        }
        return true;
    };
    double Top=1.,Bottom=0.,Left=1.,Right=0.;
    const auto Include=[&](const FProjection& Sample)
    {
        Top=FMath::Min(Top,Sample.Vertical);
        Bottom=FMath::Max(Bottom,Sample.Vertical);
        Left=FMath::Min(Left,Sample.Horizontal);
        Right=FMath::Max(Right,Sample.Horizontal);
    };
    for(int32 Index=0;Index<5;++Index)
    {
        const auto Sample=Project(View,Origin,Points[Index],Frame.Aspect);
        if(!Sample.Inside(.02,.025,.98,.98) || !Line(Points[Index]))continue;
        Include(Sample);
        if(Index<3)++PersonRead.Points;
    }
    if(PersonRead.Points<2)return PersonRead;
    PersonRead.Size=Subject.Active()?Bottom-Top:FMath::Max(Bottom-Top,(Right-Left)*Frame.Aspect);
    PersonRead.HalfWidth=FMath::Max(22./FullWidth,(Right-Left)*.5);
    const double Minimum=bWide?.009:.012;
    if(PersonRead.Size<Minimum)return PersonRead;
    if(FDirector::CanopyRisk(Frame.Controller,View,Centre)>.65)return PersonRead;
    int32 ClearCount=0;
    for(int32 Index=0;Index<8;++Index)
    {
        const double Angle=Index*PI*.25;
        const FVector Around=View.Look.RotateVector(FVector(-16.,FMath::Cos(Angle)*29.,
            FMath::Sin(Angle)*(Subject.Active()?42.:18.)));
        if(!ThroughWake(Centre+Around) && Clear(Frame,View,Centre+Around,0,DustLead))++ClearCount;
    }
    PersonRead.bClear=ClearCount>=6;
    if(!PersonRead.bClear)return PersonRead;
    PersonRead.bPresent=true;
    PersonRead.bOutcome=PersonRead.Size>=.105 && ScreenPoint.Inside(.15,.12,.85,.86) &&
        (Subject.Active() || Track.bSampled) && !ThroughWake(Points[1]) && (!Frame.bParticles ||
            BlastLight(Frame,Origin,Points[1],DustLead)>=MinTransmission);
    if(bHands && Track.bWeapon && (!bRocket || Subject.Action==ECombatAction::Launch) &&
       (!bGrenade || Subject.Action==ECombatAction::ThrowFrag))
    {
        const auto Gesture=Project(View,Origin,Track.Hand,Frame.Aspect);
        const FVector Padding=View.Look.RotateVector(FVector(0.,FMath::Min(46.,.035*FullWidth),0.));
        PersonRead.bHand=Gesture.Inside(.08,.08,.92,.92) && Line(Track.Hand) &&
            Clear(Frame,View,Track.Hand+Padding) && Clear(Frame,View,Track.Hand-Padding);
    }
    return PersonRead;
}

FReading FStudio::Read(const FFrame& Frame,const FQuestion& Question,const FPose& View,bool bEntryView) const
{
    FReading Reading;
    const auto& Units=Frame.Battle.Units;
    const auto* Story=Question.bPayload?Chain(Question.Id):nullptr;
    if(Question.bPayload && !Story){Reading.Reject=TEXT("event_mismatch");return Reading;}
    const int32 NearId=Question.Near();
    const FTrack* NearTrack=Units.IsValidIndex(NearId)?&Tracks[NearId]:nullptr;
    const int32 FarId=Question.bReceiver?Question.Primary:Question.Secondary;
    const bool bArmed=Question.Preparation() || (!Question.bRest && !Question.bContext && !Question.bMoving && !Question.bRescue &&
        !Question.bPayload && !Question.Outcome());
    const bool bWide=Question.bContext || Question.Finishing();
    const FVector Origin=Eye(View);
    if(FallenBlocks(Frame.Fallen,Origin,Origin)){Reading.Reject=TEXT("fallen_canopy");return Reading;}
    const auto Visible=[&](const FVector& Point,uint64 Ignore=0)
    {
        return Project(View,Origin,Point,Frame.Aspect).Inside(.06,.07,.94,.91) && Clear(Frame,View,Point,Ignore);
    };
    Reading.Near=Person(Frame,View,NearId,bEntryView,bArmed,bWide,Story && Story->bRocket,Story && !Story->bRocket);
    const auto& Near=Reading.Near;
    if(Near.bPresent)Reading.Bits|=Actor;
    Reading.Margin=Near.Margin;
    if(Question.bPayload && !Question.bCancelled)
    {
        const uint64 Ignore=Question.Impact()?FDirector::OrdnanceKey(Story->Fact.Source,Story->Fact.Payload,Story->Fact.Stamp):0;
        Reading.bLanding=Visible(Story->End+FVector(0,0,22.),Ignore);
        Reading.bSector=Reading.bLanding || (Visible(Story->End+FVector(0,0,105.),Ignore) &&
            FDirector::CanopyRisk(Frame.Controller,View,Story->End+FVector(0,0,105.))<=.64);
        if(Reading.bLanding)Reading.Bits|=Landing;
        if(Question.Impact())
        {
            const uint32 Eligible=CurrentVictims(Question.ProofId,Question.Victims);
            for(const auto& Unit:Units)
            {
                const uint32 Bit=FCombatWitness::Bit(Unit.Id);
                if(!(Eligible&Bit) || Unit.LastHelped>Question.At)continue;
                if((Unit.Id==NearId?Near:Person(Frame,View,Unit.Id,bEntryView,false)).bOutcome)Reading.Victims|=Bit;
            }
            const uint32 Answer=Stage.Mode.bStories && Stage.Mode.bRisk?Story->ResultSubjects(Eligible):Eligible;
            if(Reading.Victims&Answer)Reading.Bits|=Result;
        }
        if(Question.Flight())
        {
            const bool bBall=Visible(Story->Position);
            const auto Projection=Project(View,Origin,Story->Position,Frame.Aspect);
            const double Width=2.*Projection.Depth*FMath::Tan(FMath::DegreesToRadians(View.FOV*.5));
            Reading.bRelease=bBall && Width>1. && 1280.*(Story->bRocket?11.6:8.2)/Width>=6.;
            const FVector Toward=(Story->End-Story->Fact.From).GetSafeNormal();
            if(bBall || (Near.bPresent && (Reading.bLanding || Visible(Story->Fact.From+Toward*230.))))
                Reading.Bits|=Direction;
        }
    }
    if(!Near.bPresent && !Question.Impact() && !Question.Flight() && !Question.Finishing() && bEntryView)
    {
        Reading.Reject=NearTrack && FallenBlocks(Frame.Fallen,Origin,NearTrack->Marks[1])?
            TEXT("fallen_canopy"):Near.Points>=2?TEXT("too_small"):TEXT("hidden");
        return Reading;
    }
    Reading.Far=Person(Frame,View,FarId,bEntryView,false,bWide);
    const auto& Far=Reading.Far;
    Reading.bPeople=Near.bPresent || (Far.bPresent && (Question.bRescue || Question.bMoving || Question.Flight() ||
        (Question.Impact() && Question.bReceiver && Frame.Time-Question.At<.80) ||
        (!Question.bPayload && !Question.Outcome() && Units.IsValidIndex(FarId) && Units[FarId].Active())));
    if(Question.Flight() && !Question.bReceiver && Story->bSawRelease && Reading.bLanding && Far.bPresent)
        Reading.Bits|=Direction;
    const double Gap=FMath::Abs(Near.Centre.Horizontal-Far.Centre.Horizontal);
    const bool bPair=Near.bPresent && Far.bPresent && FMath::Min(Near.Size,Far.Size)>=.026 &&
        Gap>=.085 && Gap-Near.HalfWidth-Far.HalfWidth>=.025;
    if(bPair)Reading.Margin=FMath::Min(Reading.Margin,Far.Margin);
    if(Question.bContext || Question.Finishing())
    {
        uint32 People=0;
        int32 Teams=0;
        for(const auto& Unit:Units)
        {
            const uint32 Bit=FCombatWitness::Bit(Unit.Id);
            if(!Unit.Active() && !(Bit&Question.FirstLine))continue;
            const auto BodyRead=Unit.Id==NearId?Near:Unit.Id==FarId?Far:Person(Frame,View,Unit.Id,bEntryView,false,true);
            if(!BodyRead.bPresent)continue;
            People|=Bit;
            if(Unit.Active())Teams|=1<<Unit.Team;
        }
        const auto Includes=[People](uint32 Line){return (Line&People)==Line;};
        Reading.bPeople=People!=0;
        Reading.People=People;
        Reading.bTwoLines=Question.SecondLine && Includes(Question.FirstLine) && Includes(Question.SecondLine);
        const bool bRoad=!Question.bCrossing || Visible(Question.Crossing+FVector(0,0,12.));
        if(Question.Finishing()?People!=0:Teams==3 && bRoad && Includes(Question.FirstLine) && Includes(Question.SecondLine))
            Reading.Bits|=Front;
    }
    else if(Question.Intent.bTableau)
    {
        if(bPair && Near.Size>=.065 && Far.Size>=.048)
        {
            bool bThird=Question.Intent.Change!=EChange::Pressure;
            if(!bThird)for(const auto& PersonAt:Units)
            {
                if(Question.Includes(PersonAt.Id) || !(Question.Intent.Group&FCombatWitness::Bit(PersonAt.Id)))continue;
                const auto& Previous=Tracks[PersonAt.Id].Shot;
                if(!Previous.VisualFire() || Previous.Target!=NearId || Frame.Time-Previous.At>1.35)continue;
                const auto Third=Person(Frame,View,PersonAt.Id,bEntryView,false);
                if(!Third.bPresent || Third.Size<.048 || FMath::Abs(Third.Centre.Horizontal-Near.Centre.Horizontal)<.08 ||
                    FMath::Abs(Third.Centre.Horizontal-Far.Centre.Horizontal)<.08)continue;
                Reading.People|=FCombatWitness::Bit(PersonAt.Id);
                bThird=true;
            }
            if(bThird)Reading.Bits|=Relation;
        }
        if(Units.IsValidIndex(NearId) && Near.bPresent && Near.Size>=.105)
        {
            const auto& Soldier=Units[NearId];
            if((NearTrack->bLeaving && Soldier.Moving()) ||
                (Near.bHand && Near.Size>=.20 && (Soldier.Firing() || Soldier.Action==ECombatAction::Reload)))
                Reading.Bits|=Action;
        }
    }
    else if(Question.bRescue)
    {
        if(Near.bPresent && Far.bPresent && Far.Size>=.026 && Near.Size>=.026)
        {
            Reading.Bits|=Relation;
            if(Question.Stage!=EFact::Rescue)Reading.Bits|=Action;
            if(Question.Outcome() && (Far.bOutcome || Near.bOutcome))Reading.Bits|=Result;
        }
    }
    else if(Question.bMoving)
    {
        const bool bCrossed=NearTrack && NearTrack->bPassed && Frame.Time-NearTrack->PassedAt<=2.5;
        if(Near.bPresent && NearTrack && (NearTrack->bLeaving || bCrossed))
        {
            Reading.Bits|=Action;
            if(bCrossed && Question.Event==EEvent::Break &&
                Visible(NearTrack->Border+FVector(0,0,12.)))Reading.Bits|=Front;
        }
        if(bPair)Reading.Bits|=Relation;
    }
    else if(!Question.bPayload && Question.Outcome() && !Question.bLastMan)
    {
        if(Near.bOutcome && (CurrentVictims(Question.ProofId,Question.Victims)&FCombatWitness::Bit(NearId)))
        {
            Reading.Bits|=Result;
            Reading.Victims=FCombatWitness::Bit(NearId);
        }
        if(bPair && Tracks[FarId].Shot.Target==NearId && (!Stage.Mode.bStories ||
            (Tracks[FarId].Shot.VisualFire() && Tracks[FarId].Shot.Serial==Question.ProofId)))Reading.Bits|=Relation;
    }
    else if(Question.Preparation() || (!Question.bRest && !Question.bPayload && Units.IsValidIndex(NearId)))
    {
        const auto& Main=Units[NearId];
        const FVector Start=Tracks[NearId].bWeapon?Tracks[NearId].Hand:Body(Main);
        const FVector Axis=(Question.Destination-Start).GetSafeNormal();
        const auto Muzzle=Project(View,Origin,Start,Frame.Aspect);
        const auto Forward=Project(View,Origin,Start+Axis*240.,Frame.Aspect);
        const double Offset=Forward.Horizontal-Muzzle.Horizontal;
        const bool bLead=Offset>=0.?Muzzle.Horizontal<=.82:Muzzle.Horizontal>=.18;
        Reading.Bearing=FMath::RadiansToDegrees(FMath::Atan2(
            (Forward.Vertical-Muzzle.Vertical)/Frame.Aspect,Offset));
        const bool bExact=Question.Preparation() || Question.Event==EEvent::Aim ||
            (Tracks[NearId].Shot.Target==FarId && Frame.Time-Tracks[NearId].Shot.At<=2.);
        const bool bLane=Forward.Inside(.03,.04,.97,.94) && Visible(Start+Axis*180.);
        Reading.bDirection=bExact && bLead && Near.bPresent && (bLane || Reading.bLanding || bPair);
        if(Reading.bDirection)Reading.Bits|=Direction;
        if(bPair && bExact && Question.Event!=EEvent::Aim && !Question.Preparation())Reading.Bits|=Relation;
        if(Near.bHand && Near.Size>=.24 && (Question.Preparation() ||
            Main.Firing() || Frame.Time-Main.LastShot<.2 || Main.Action==ECombatAction::Aim))Reading.Bits|=Action;
        if(Question.Preparation() && Story && Story->bRocket && (Reading.Bits&Action))
        {
            const FVector Breech=Start-Axis*127.;
            Reading.bClearLaunch=Near.Size>=.255 && !Axis.IsNearlyZero();
            for(float Age:{0.f,.06f,.12f})
            {
                const FVector Exit=Start+Axis*FMath::Min(450.,double(Age)*FCombatThrow::RocketSpeed);
                Reading.bClearLaunch&=Visible(Exit) &&
                    !FDirector::ExhaustOccludes(Breech,-Axis,Frame.Battle.Wind,Age,Origin,Exit);
            }
        }
    }
    if(Question.Intent.bSite)
    {
        const auto& Site=Question.Intent.Site;
        const auto Place=Project(View,Origin,Site,Frame.Aspect);
        const bool bClose=Question.Intent.Change==EChange::Replace || Place.Distance(Near.Centre,Frame.Aspect)>.065;
        if(Place.Inside(.10,.10,.90,.89) && bClose && Near.bPresent && Near.Size>=.105 &&
            Visible(Site) && FDirector::CanopyRisk(Frame.Controller,View,Site)<.65)Reading.Bits|=Landmark;
    }
    else if(Units.IsValidIndex(NearId))
    {
        const auto& Unit=Units[NearId];
        const auto* Routes=Frame.Battle.SpectatorRoutes();
        if(Routes && Routes->Cover.IsValidIndex(Unit.Position.Slot))
        {
            const auto& Cover=Routes->Cover[Unit.Position.Slot];
            if(Visible(Cover.Foot+FVector(0,0,78.)))Reading.Bits|=Landmark;
        }
    }
    Reading.bValid=(Reading.Bits&Question.Wanted)==Question.Wanted;
    Reading.Reject=Reading.bValid?nullptr:Question.Preparation() && !Near.bHand?TEXT("arm_hidden"):
        Question.bRescue?TEXT("partner_hidden"):Question.Outcome()?TEXT("missing_result"):
        Question.bContext?TEXT("front_hidden"):!(Reading.Bits&Direction)?TEXT("lane_hidden"):TEXT("too_small");
    return Reading;
}
}
