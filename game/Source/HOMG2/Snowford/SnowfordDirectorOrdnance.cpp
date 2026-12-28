#include "Snowford/SnowfordDirector.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"
#include "Combat/CombatOrdnance.h"

#include "Combat/CombatDestruction.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"

// Sample an ellipsoid in tree-local space. Mesh half-extents include
// the taller birches and the twig cards above the solid branches.
double FSnowfordDirector::CrownOverlap(const FVector& Eye,const FVector& Target,
    const FVector& Centre,const FVector& Extent)
{
    if(Extent.GetMin()<=0.)return 0.;
    const FVector A=(Eye-Centre)/Extent;
    const FVector B=(Target-Centre)/Extent;
    const double Gap=FMath::Sqrt(FMath::PointDistToSegmentSquared(FVector::ZeroVector,A,B));
    return FMath::Clamp((1.12-Gap)*2.5,0.,1.);
}

double FSnowfordDirector::CanopyRisk(const ASnowfordController& Controller,
    const FSnowfordDirectorPose& Pose,const FVector& Target)
{
    const FVector Eye=CameraLocation(Pose);
    const auto* Battle=Controller.GetBattle();
    const auto* Structures=Battle?Battle->Structures():nullptr;
    const double Depth=FVector::DotProduct(Target-Eye,Pose.Look.Vector());
    const double Spread=FMath::Clamp(Depth*FMath::Tan(FMath::DegreesToRadians(Pose.FOV*.5))*.28,100.,540.);
    const FVector Right=Pose.Look.RotateVector(FVector::RightVector)*Spread;
    const FVector Up=Pose.Look.RotateVector(FVector::UpVector)*(Spread*.65);
    double Risk=0.;
    for(const auto& Tree:Controller.Canopies)
    {
        const auto* Grove=Tree.Component.Get();
        if(!Grove || !Grove->GetStaticMesh())continue;
        const FVector Root=Tree.Original.GetLocation();
        const double Scale=Tree.Original.GetScale3D().GetMax();
        if(FMath::PointDistToSegmentSquared(Root,Eye,Target)>FMath::Square(2600.*Scale+Spread))continue;
        if(Structures && Structures->IsFelled(Grove,Tree.Index))continue;
        const auto Bounds=Grove->GetStaticMesh()->GetBounds();
        const FVector LocalEye=Tree.Original.InverseTransformPosition(Eye);
        const FVector Centre=Bounds.Origin+FVector(0,0,Bounds.BoxExtent.Z*.15);
        const FVector Extent=Bounds.BoxExtent*FVector(1.,1.,.85);
        // A lens among the outer twigs can be blinded by a single
        // large card even when the centre line misses the dense crown.
        const FVector Gap=(LocalEye-Centre).GetAbs();
        const bool bInside=Gap.X<Extent.X && Gap.Y<Extent.Y && Gap.Z<Extent.Z;
        const auto Sample=[&](const FVector& Point)
        {
            return CrownOverlap(LocalEye,Tree.Original.InverseTransformPosition(Point),Centre,Extent);
        };
        const double Core=Sample(Target);
        const double Sides=(Sample(Target+Right)+Sample(Target-Right)+Sample(Target+Up)+Sample(Target-Up))*.25;
        Risk=FMath::Max(Risk,bInside?1.:.65*Core+.35*Sides);
        if(Risk>=1.)break;
    }
    return Risk;
}

// The visual wake fills the foreground of a telephoto lens placed on
// the flight line even when the gameplay visibility tests pass. Reserve
// a clear angle to the burst as well as clearance along the whole trail.
bool FSnowfordDirector::ClearOfTrail(const FVector& Eye,const FVector& Start,const FVector& End)
{
    const FVector Axis=(End-Start).GetSafeNormal();
    const FVector Delta=Eye-End;
    const double Along=FVector::DotProduct(Delta,Axis);
    if(Axis.IsNearlyZero() || FMath::PointDistToSegmentSquared(Eye,Start,End)<FMath::Square(280.))
        return false;
    return Along>=0. || (Delta-Axis*Along).SizeSquared()>=FMath::Square(Along*.115);
}

bool FSnowfordDirector::PlumeBlocks(const FCombatBlast& Blast,double Age,const FVector& Wind,
    const FVector& Eye,const FVector& Point,uint64 FilmedBlast,bool bLensOnly)
{
    // Approximate the cloud only for the original camera and non-rendering runs.
    const double DenseUntil=FCombatBlast::MaximumLifetime;
    if(Age<=.14 || Age>=DenseUntil || Blast.Kind==ECombatPayload::Smoke)return false;
    if(FilmedBlast && FilmedBlast==OrdnanceKey(Blast.Owner,Blast.Kind,Blast.StoryStamp))return false;
    const double Scale=Blast.Kind==ECombatPayload::RPG?1.:.58;
    const double Lift=Scale*(188.+147.*(1.-FMath::Exp(-Age*1.3))+FMath::Min(Age,12.)*28.+
        115.*FMath::SmoothStep(1.8,6.5,Age));
    const double Drift=.59+.12*FMath::SmoothStep(4.,17.,Age);
    const FVector Centre=Blast.Origin+Wind*(Age*Drift)+FVector(0,0,Lift);
    const double Radius=620.*Scale*(1.-FMath::Exp(-1.65*Age));
    const FVector Extent(Radius,Radius,1.30*Lift);
    const FVector Start=(Eye-Centre)/Extent;
    if(bLensOnly)return Start.SizeSquared()<1.08 && Age<DenseUntil*.72;
    const FVector Ray=(Point-Eye)/Extent;
    const double Length=Ray.Size();
    if(Length<.9)return false;
    const FVector Direction=Ray/Length;
    const double Along=-FVector::DotProduct(Start,Direction);
    const double Radicand=1.-(Start+Direction*Along).SizeSquared();
    if(Radicand<=0.)return false;
    const double Half=FMath::Sqrt(Radicand);
    const double Chord=FMath::Min(Length,Along+Half)-FMath::Max(0.,Along-Half);
    const double Density=1.-FMath::SmoothStep(DenseUntil*.4,DenseUntil,Age);
    return Chord*Density>=.9;
}

bool FSnowfordDirector::DebrisBlocks(const ACombatBattleSimulation& Battle,
    const FVector& Eye,const FVector& Point,uint64 FilmedBlast,float Lead)
{
    return Battle.Blasts.ContainsByPredicate([&](const FCombatBlast& Blast)
    {
        return PlumeBlocks(Blast,Battle.EffectsTime()-Blast.Born+Lead,Battle.Wind,Eye,Point,FilmedBlast);
    });
}

bool FSnowfordDirector::BurstVisible(const ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,const FCandidate& Shot,const FSnowfordDirectorPose& View)
{
    const FVector Burst=Shot.Focus+FVector(0,0,105.);
    return SubjectVisible(Controller,Battle,View,Burst,Shot.Key) && CanopyRisk(Controller,View,Burst)<=.64;
}

bool FSnowfordDirector::DetailInRange(const FSnowfordDirectorPose& View,const FVector& Body,double MaxHalfWidth)
{
    const double Depth=FVector::DotProduct(Body-CameraLocation(View),View.Look.Vector());
    const double HalfWidth=Depth*FMath::Tan(FMath::DegreesToRadians(double(View.FOV)*.5));
    return HalfWidth>1. && HalfWidth<=MaxHalfWidth;
}

bool FSnowfordDirector::ReactionReadable(const ASnowfordController& Controller,
    const ACombatBattleSimulation& Battle,const FSnowfordDirectorPose& View,const FVector& Body)
{
    return DetailInRange(View,Body,ReactionHalfWidth) && SubjectVisible(Controller,Battle,View,Body) &&
        CanopyRisk(Controller,View,Body)<=.64;
}

bool FSnowfordDirector::WaitingForClearance(const FCombatThrow& Rocket,float Time,float Fog)
{
    // At 225 m/s a rocket traverses a typical smoke screen in a few
    // frames. Avoid committing a receiving angle inside that screen.
    return Rocket.IsRocket() && Fog>.32f && Time-Rocket.Release<.28f &&
        Rocket.Arrival()-Time>.13f;
}

// A fixed side of the line, with room for the projectile to cross the shot.
// Distance is chosen once at release. A bounce never moves this camera.
FSnowfordDirectorPose FSnowfordDirector::MakePassPose(const FVector& Projectile,
    const FVector& End,double Side,double Height,bool bRocket)
{
    const FVector Axis=(End-Projectile).GetSafeNormal2D();
    const FVector Across(-Axis.Y,Axis.X,0.);
    const double Span=FVector::Dist2D(Projectile,End);
    const double Back=FMath::Max(680.,Span*(bRocket?.18:.34));
    const double Lateral=FMath::Clamp(Span*.31,440.,bRocket?1450.:970.);
    const FVector Eye=Projectile-Axis*Back+Across*(Side*Lateral)+FVector(0,0,Height);
    const FVector Focus=FMath::Lerp(Projectile,End,bRocket?.27:.42)+FVector(0,0,bRocket?40.:100.);
    return PoseFromCameraAndFocus(Eye,Focus,bRocket?58.f:61.f);
}

float FSnowfordDirector::RocketFlightProgress(const FCombatThrow& Rocket,
    const FVector& End,float Alpha)
{
    const FVector Delta=End-Rocket.Start;
    const float Length=Delta.Size();
    if(Length<=1.f)return 1.f;
    const FVector Axis=Delta/Length;
    const FVector Point=Rocket.DisplayPoint(FMath::Clamp(Alpha,0.f,1.f));
    return FMath::Clamp(float(FVector::DotProduct(Point-Rocket.Start,Axis)/Length),0.f,1.f);
}

float FSnowfordDirector::AdvanceDolly(float Progress,float Measured,float Step,float PathLength)
{
    if(PathLength<=1.f || Step<=0.f)return Progress;
    // The projectile belongs to the previous combat tick. Driving the
    // camera directly from its samples alternates fast/slow on uneven
    // frames. Integrate with the lens clock, easing out any phase error.
    const float Rate=float(FCombatThrow::RocketSpeed)/PathLength;
    const float Advance=Rate*Step;
    const float Correction=(Measured-Progress-Advance)*(1.f-FMath::Exp(-Step*4.f));
    return FMath::Min(1.f,Progress+Advance+FMath::Clamp(Correction,-.12f*Advance,.12f*Advance));
}

FVector FSnowfordDirector::RocketTrackOffsetForProgress(float Progress,
    float StartProgress,const FVector& Axis,float PathLength)
{
    if(Axis.IsNearlyZero() || PathLength<=1.f || Progress<=StartProgress)return FVector::ZeroVector;
    const float Remaining=FMath::Max(.001f,1.f-StartProgress);
    const float U=FMath::Clamp((Progress-StartProgress)/Remaining,0.f,1.f);
    // Scale travel to the *remaining* flight, then ease it. Clamping the
    // eased position forced the dolly to hit the stop at full speed. For a
    // quintic, peak speed = 1.875 D/T and peak acceleration = 5.774 D/T².
    const double Seconds=PathLength*Remaining/FCombatThrow::RocketSpeed;
    const double Span=FMath::Min3(420.,210.*Seconds,125.*Seconds*Seconds);
    const double Distance=Span*(U*U*U*(10.-15.*U+6.*U*U));
    return Axis*Distance;
}

void FSnowfordDirector::BeginFlight(ASnowfordController& Controller,const ACombatBattleSimulation& Battle,
    const FCombatThrow& P,double Now)
{
    const auto Lens=CurrentPose(Controller);
    const FVector Projectile=P.DisplayPoint(Battle.ProjectileAlpha());
    bool bPassView=false;
    TArray<FVector> Path;
    const FVector End=Battle.PreviewLanding(P,&Path);
    const bool bRocket=P.IsRocket();
    const bool bApproach=bRocket && Current.Stage==2;
    const FVector Axis=(End-P.Start).GetSafeNormal2D();
    const FVector Side(-Axis.Y,Axis.X,0.);
    const double Preferred=FVector::DotProduct(CameraLocation(Lens)-P.Start,Side)>=0.?1.:-1.;
    const FVector Landing=End+FVector(0.,0.,75.)-Axis*(bRocket?52.:0.);
    const float Remaining=bRocket?float(FVector::Dist(Projectile,End)/FCombatThrow::RocketSpeed):
        FMath::Max(0.f,P.Arrival()-Battle.Time);
    const bool bLandingFrame=bApproach || (bRocket && Battle.Time-P.Release>=.28f && Remaining<=.36f);
    FVector Mid=FMath::Lerp(Projectile,End,.5);
    if(!bRocket && P.Bounces==0)
    {
        const double Ahead=FMath::Max(0.,double(P.Release+P.Flight-Battle.Time)*.5);
        Mid=P.Position+P.Velocity*Ahead+P.Acceleration*(.5*Ahead*Ahead);
    }
    const auto CanSee=[&](const FSnowfordDirectorPose& View,const FVector& Point)
    {
        return SubjectVisible(Controller,Battle,View,Point);
    };
    const auto ClearArrival=[&](const FSnowfordDirectorPose& View)
    {
        const FVector Burst=End+FVector(0,0,105.);
        if(!CanSee(View,Burst) || DebrisBlocks(Battle,CameraLocation(View),Burst,0,Remaining))return false;
        for(const FVector& Normal:{FVector::ZeroVector,FVector::UpVector,-Axis,Side,-Side})
            if(CanopyRisk(Controller,View,Burst+Normal*ImpactSurfaceOffset)>.64)return false;
        return true;
    };
    const FCombatFighter* AtRisk=Battle.Units.IsValidIndex(Current.Secondary)?
        &Battle.Units[Current.Secondary]:nullptr;
    FVector RiskPoint=Landing;
    if(AtRisk)
    {
        const auto& Squad=Battle.Squads[AtRisk->Team];
        RiskPoint=AtRisk->Foot+AtRisk->Move.GetClampedToMaxSize(250.)*.42+FVector(0,0,85.);
        if(Squad.Helper==AtRisk->Id && AtRisk->Action==ECombatAction::Drag)
            RiskPoint=Squad.Evac.PatientSpot+FVector(0,0,85.);
        // The intended target may have left the blast area completely.
        if(FVector::Dist2D(RiskPoint,Landing)>950.)AtRisk=nullptr;
    }
    const FVector NearEnd=End-Axis*FMath::Min(430.,FVector::Dist2D(End,Projectile)*.25);
    int32 Width=0,Height=0;
    Controller.GetViewportSize(Width,Height);
    const double Aspect=Width>0 && Height>0?double(Width)/Height:16./9.;
    const auto Score=[&](const FSnowfordDirectorPose& View)
    {
        const FVector Eye=CameraLocation(View);
        if(!CameraHasGroundClearance(Controller,Eye))return -1;
        const bool bStart=CanSee(View,Projectile);
        const bool bMid=CanSee(View,Mid);
        const bool bLand=CanSee(View,Landing);
        if(bRocket && !bStart)return -1;

        int32 Frames=0;
        for(const auto& Point:Path)Frames+=int32(CanSee(View,Point));
        if(bRocket)
        {
            // Coarse probes can miss a roof between two samples. Check
            // the whole push, including lanes with a poor first estimate.
            int32 Value=1+int32(bMid)*3+int32(bLand)*5+int32(CanSee(View,NearEnd))*3+Frames*2;
            const float Start=RocketFlightProgress(P,End,Battle.ProjectileAlpha());
            const FVector Direction=(End-P.Start).GetSafeNormal();
            int32 Hidden=0;
            for(int32 Index=1;Index<25;++Index)
            {
                const float U=Index/25.f;
                const FVector Offset=RocketTrackOffsetForProgress(FMath::Lerp(Start,1.f,U),
                    Start,Direction,FVector::Dist(P.Start,End));
                const auto At=PlaceLens(View,Eye+Offset,LensAngles(View));
                if(!CanSee(At,FMath::Lerp(Projectile,End,U)))++Hidden;
            }
            // A short crossing behind a pole should not force an
            // extra cut between recoil and impact. Give only the
            // existing lens this tolerance, never a new angle.
            const bool bKeepLaunch=!Current.bOnSubject && bMid && bLand &&
                Remaining<=.50f && Hidden<=5 && Hidden*Remaining<=.075f*25.f &&
                Eye.Equals(CameraLocation(Lens),.01) && CanSee(View,NearEnd);
            if(!bKeepLaunch)Value=FMath::Max(0,Value-Hidden*2);
            return Value;
        }
        // A grenade may fly into the frame from the edge. Prioritise the
        // landing surface and the people there, including a projected drop
        // site, over keeping the thrower in a distant background.
        const bool bSurface=CanSee(View,End);
        if(Frames==0 || (!bLand && !bSurface && !bMid))return -1;
        // A high arc can be invisible for a second in a close landing
        // angle. Give the spectator a visible hand-off, including the
        // first part of the predicted arc, not just ten identical rest points.
        int32 Value=int32(bLand)*6+int32(bStart)*20+int32(bMid)*7+Frames*2;
        for(int32 I=0;I<FMath::Min(3,Path.Num());++I)
            if(CanSee(View,Path[I]))Value+=7;
        if(Frames*2>Path.Num())Value+=35;
        if(bSurface)Value+=9;
        if(CanSee(View,End+FVector(0,0,6.)))Value+=6;
        if(CanSee(View,End-Axis*185.+FVector(0,0,9.)))Value+=3;
        const double Range=FVector::Distance(Eye,Landing);
        if(Range<1650.)Value+=8;
        if(Range<1250.)Value+=2;
        if(Eye.Z-End.Z<860.)Value+=2;
        const double Tan=FMath::Tan(FMath::DegreesToRadians(double(View.FOV)*.5));
        const auto Screen=[&](const FVector& Point)
        {
            const FVector Local=View.Look.UnrotateVector(Point-Eye);
            const double Scale=FMath::Max(1.,Local.X*Tan);
            return FVector2D(Local.Y/Scale,Local.Z*Aspect/Scale);
        };
        // Leave ground below the burst. A visible grenade on the bottom
        // edge can still put the detonation outside the usable composition.
        const auto Burst=Screen(End);
        if(FMath::Abs(Burst.X)<.7 && FMath::Abs(Burst.Y)<.65)Value+=12;
        if(AtRisk)
        {
            if(CanSee(View,AtRisk->Foot+FVector(0,0,AtRisk->HeadHeight()*.72)))Value+=6;
            if(CanSee(View,RiskPoint))
            {
                Value+=6;
                // Separate the patient and the smoke column laterally.
                const auto Person=Screen(RiskPoint);
                if(FMath::Abs(Person.X)<.8 && FMath::Abs(Person.Y)<.77 &&
                    FMath::Abs(Person.X-Burst.X)>.34)Value+=14;
            }
            if(CanSee(View,RiskPoint-FVector(0,0,50.)))Value+=4;
        }
        return Value;
    };

    auto View=Lens;
    int32 Best=Score(Lens);
    if(bRocket && Best>=0 && !ClearArrival(Lens))Best=FMath::Min(Best,10);
    // An ordinary close-up can be inside the backblast. Even an unobstructed
    // geometric line then turns grey just after ignition. Look along the
    // flight from outside the exhaust cone on the same side of the line.
    if(bRocket && Current.bOnSubject)
    {
        const FVector Relative=CameraLocation(Lens)-P.Start;
        if(FVector::DotProduct(Relative,Axis)<0. &&
            FMath::Abs(FVector::DotProduct(Relative,Side))<400.)Best=FMath::Min(Best,10);
    }
    // A second projectile entering the same patch of street is already
    // established. Prefer the existing view if the new landing stays clear.
    if(Current.bIncoming && Best>=76)Best+=17;
    // Compare scale at mid-flight and reserve space at both ends of
    // the line. A visible point against the top border is hard to read.
    const auto FlightFraming=[&](const FSnowfordDirectorPose& Option)
    {
        const FVector Eye=CameraLocation(Option);
        const double Half=FMath::Tan(FMath::DegreesToRadians(double(Option.FOV)*.5));
        const auto MarginCost=[&](const FVector& Point)
        {
            const FVector Local=Option.Look.UnrotateVector(Point-Eye);
            const double Edge=FMath::Max(FMath::Abs(Local.Y),Aspect*FMath::Abs(Local.Z))/
                FMath::Max(1.,Local.X*Half);
            return 6.*FMath::Max(0.,Edge-.78);
        };
        const auto Scale=[&](const FVector& Point)
        {
            const double Depth=FVector::DotProduct(Point-Eye,Option.Look.Vector());
            return FMath::Min(3.,1280.*FCombatThrow::RocketRadius/FMath::Max(1.,Depth*Half));
        };
        // The landing stays on screen longer than the first few frames.
        // Keep the approach legible and favour the established screen side.
        const double Reverse=FVector::DotProduct(Eye-P.Start,Side)*Preferred<0.?.5:0.;
        return .55*Scale(Mid)+.45*Scale(Landing)-Reverse-MarginCost(Projectile)-MarginCost(Landing);
    };
    const int32 LaunchScore=Best;
    // A receiving shot needs a legible landing, even when most of
    // the flight is clear. Measure the width of the field at the burst.
    const auto FlightQuality=[&](const FSnowfordDirectorPose& Option,int32 Value,double Fit)
    {
        if(!bRocket)return double(Value);
        // Keep the existing launch angle unless a new angle has a better
        // route. Among alternatives prefer one that also sees the actual
        // burst from the end of the planned dolly.
        const float Start=RocketFlightProgress(P,End,Battle.ProjectileAlpha());
        const FVector Offset=RocketTrackOffsetForProgress(1.f,Start,(End-P.Start).GetSafeNormal(),
            FVector::Dist(P.Start,End));
        const auto Finish=PlaceLens(Option,CameraLocation(Option)+Offset,LensAngles(Option));
        if(!ClearArrival(Finish))return -DBL_MAX;
        const bool bImpact=CanSee(Finish,End+FVector(0,0,85.)) || CanSee(Finish,End+FVector(0,0,135.));
        if(!bLandingFrame)
        {
            const double Distance=FVector::DotProduct(Landing-CameraLocation(Finish),Finish.Look.Vector());
            const double Span=Distance*FMath::Tan(FMath::DegreesToRadians(double(Finish.FOV)*.5));
            const double Wide=FMath::Clamp((Span-3000.)/1500.,0.,4.);
            return double(Value)+Fit*1.6+(bImpact?3.:0.)-Wide-CanopyRisk(Controller,Finish,Landing)*9.;
        }
        const FVector Far=Option.Look.UnrotateVector(Landing-CameraLocation(Option));
        const double Half=FMath::Tan(FMath::DegreesToRadians(double(Option.FOV)*.5));
        const double Depth=FMath::Max(1.,Far.X*Half);
        const double Burst=FMath::Clamp(2200./Depth,0.,2.)-
            2.*FMath::Max(0.,Aspect*Far.Z/Depth-.22);
        const FVector Cross=Option.Look.RotateVector(FVector::RightVector)*125.;
        const int32 Open=int32(CanSee(Finish,Landing+Cross))+int32(CanSee(Finish,Landing-Cross))+
            int32(CanSee(Finish,Landing+FVector(0,0,160.)));
        const FVector Screen=Option.Look.UnrotateVector(Projectile-CameraLocation(Option));
        const FVector Previous=Lens.Look.UnrotateVector(Current.Focus-CameraLocation(Lens));
        const double OldHalf=FMath::Tan(FMath::DegreesToRadians(double(Lens.FOV)*.5));
        const FVector2D Before(Previous.Y,Previous.Z);
        const FVector2D After(Screen.Y,Screen.Z);
        const double Shift=bApproach && LostCompositionSeconds<=.15f?
            (After/FMath::Max(1.,Screen.X*Half)-Before/FMath::Max(1.,Previous.X*OldHalf)).Size()*.5:0.;
        if(Shift>=.4 && Previous.X>1. &&
            FMath::Max(FMath::Abs(Previous.Y),Aspect*FMath::Abs(Previous.Z))<Previous.X*OldHalf*.96)
            return -DBL_MAX;
        const double Trees=CanopyRisk(Controller,Finish,Landing);
        return double(Value)+Fit*1.6+(bImpact?3.:0.)+Burst*8.+Open*2.-Shift*11.-Trees*14.;
    };
    double Quality=-DBL_MAX;
    auto Consider=[&](const FSnowfordDirectorPose& Option)
    {
        const FVector Eye=CameraLocation(Option);
        if(bRocket)
        {
            if(!ClearOfTrail(Eye,P.Start,End) || BackblastBlocks(Battle,Eye,Projectile))return;
            if(bApproach && FVector::DotProduct(Eye-P.Start,Side)*Preferred<0.)return;
            const double Depth=FVector::DotProduct(Landing-Eye,Option.Look.Vector());
            const double Half=FMath::Tan(FMath::DegreesToRadians(double(Option.FOV)*.5));
            // Keep a 1.8 m reference at least 3% of frame width.
            if(Depth<=0. || Depth*Half>ReactionHalfWidth || Option.Look.Pitch<-60. ||
                !CanSee(Option,End+FVector(0,0,85.)))return;
        }
        const int32 Value=Score(Option);
        if(Value<0 || (!bApproach && Value<=LaunchScore))return;
        const double Fit=bRocket?FlightFraming(Option):0.;
        // Apply eligibility before ranking so a distant high-scoring
        // angle cannot hide a readable alternative.
        if(bApproach && (Value<18 || Fit<1.10))return;
        const double Rank=FlightQuality(Option,Value,Fit);
        if(Rank<=Quality)return;
        Quality=Rank;
        Best=Value;
        View=Option;
        bPassView=true;
    };
    if(bApproach || !bRocket || Best<27)
    {
        for(double Sign:{Preferred,-Preferred})
        {
            if(bRocket)
            {
                // Start just past the exhaust and low enough to keep the
                // street, rather than a nearby roof, in the foreground.
                const FVector Aim=FMath::Lerp(Projectile,End,.30)+FVector(0,0,45.);
                for(double Lift:{280.,470.,690.})
                {
                    const FVector Eye=Projectile-Axis*1040.+Side*(Sign*590.)+FVector(0,0,Lift);
                    if(!BackblastBlocks(Battle,Eye,Projectile))
                        Consider(PoseFromCameraAndFocus(Eye,Aim,57.f));
                }
            }
            else
            {
                // In the receiving angle the audience sees the danger cross
                // the street. Keep the final aim fixed through every bounce.
                const FVector Centre=AtRisk?FMath::Lerp(Landing,RiskPoint,.35):Landing;
                // A three-quarter view along the approaching arc can show
                // the airborne grenade and the street at the same time.
                for(double Distance:{1050.,1550.,2150.})
                {
                    const FVector Eye=End+Side*(Sign*Distance)-Axis*(Distance*.33)+FVector(0,0,Distance*.82);
                    const FVector Arc=(Projectile-Eye).GetSafeNormal();
                    const FVector Street=(Centre-Eye).GetSafeNormal();
                    const FVector Aim=Eye+(Arc*.43+Street*.57).GetSafeNormal()*Distance;
                    Consider(PoseFromCameraAndFocus(Eye,Aim,64.f));
                }
                for(double Distance:{850.,1100.,1450.})
                {
                    for(double Lift:{470.,800.,1120.})
                    {
                        for(double Along:{.4,1.05,-.2})
                        {
                            const FVector Eye=End+Side*(Sign*Distance)-Axis*(Distance*Along)+FVector(0,0,Lift);
                            FVector Aim=FMath::Lerp(Centre,Mid,.25);
                            Aim.Z=FMath::Min(Aim.Z+40.,End.Z+135.);
                            Consider(PoseFromCameraAndFocus(Eye,Aim,58.f));
                        }
                    }
                }
            }
            for(double Lift:{350.,575.,850.,1150.,1650.,2300.})
                Consider(MakePassPose(Projectile,End,Sign,Lift,bRocket));
            if(bRocket && (bLandingFrame || Best<30 || Remaining>.45f))
            {
                // A shallow projectile may disappear behind cover when
                // seen from the muzzle. Try a wider view along the street.
                for(double Lift:{1200.,2000.,3200.})
                {
                    const FVector Eye=Projectile-Axis*4600.+Side*(Sign*2300.)+FVector(0,0,Lift);
                    const FVector Aim=FMath::Lerp(Projectile,End,.31);
                    Consider(PoseFromCameraAndFocus(Eye,Aim,64.f));
                }
                // A roof can hide the far end even from a high diagonal.
                // On long flights also look back down the *same* side of
                // the street, so the rocket grows as it reaches the target.
                const auto Diagonal=[&](const FVector& Eye,double Back)
                {
                    if(BackblastBlocks(Battle,Eye,Projectile))return;
                    const FVector Aim=(Projectile-Eye).GetSafeNormal()+
                        (Landing-Eye).GetSafeNormal()*(bLandingFrame?1.48:1.);
                    const auto Look=Aim.Rotation();
                    auto Angle=PlaceLens(PoseFromCameraAndFocus(Eye,Eye+Aim.GetSafeNormal()*Back*1.5,64.f),
                        Eye,FVector(Look.Pitch,Look.Yaw,64.));
                    Consider(Angle);
                    // Choose a single focal length before cutting to the
                    // diagonal. Leave an overscan margin for the push.
                    const FVector Local=Angle.Look.UnrotateVector(Projectile-Eye);
                    const FVector Far=Angle.Look.UnrotateVector(Landing-Eye);
                    const double Extent=FMath::Max(
                        FMath::Max(FMath::Abs(Local.Y),Aspect*FMath::Abs(Local.Z))/FMath::Max(1.,Local.X),
                        FMath::Max(FMath::Abs(Far.Y),Aspect*FMath::Abs(Far.Z))/FMath::Max(1.,Far.X));
                    Angle.FOV=FMath::Clamp(float(FMath::RadiansToDegrees(2.*FMath::Atan(Extent/.78))),
                        bLandingFrame?14.f:24.f,72.f);
                    Consider(Angle);
                };
                if(bLandingFrame)
                {
                    for(double Back:{750.,1200.,1800.,2600.,3700.,5800.,9000.,14000.})
                    for(double Lateral:{.025,.05,.09,.15,.20,.3,.5})
                    for(double Lift:{.04,.09,.12,.18,.28,.44,.55,.72})
                    {
                        const FVector Offset=Side*(Sign*Back*Lateral)+FVector(0,0,Lift*Back);
                        Diagonal(Landing+Axis*Back+Offset,Back);
                        Diagonal(Projectile-Axis*Back+Offset,Back);
                    }
                }
                for(double Back:{1000.,1450.,2000.,3000.,4100.,5400.,8000.})
                for(double Lateral:{.06,.12,.18,.24,.34,.44,.65,1.05})
                for(double Lift:{.08,.15,.24,.35,.47,.62,.82,1.15})
                {
                    const FVector Rise=Side*(Sign*Back*Lateral)+FVector(0,0,Lift*Back);
                    Diagonal(Projectile-Axis*Back+Rise,Back);
                    if((bLandingFrame || Remaining>.45f) && Sign==Preferred && Lateral>=.12)
                        Diagonal(Landing+Axis*Back+Rise,Back);
                }
            }
            if(bApproach || (bRocket && Best>=31))break;
        }
    }

    // A distant overhead view can make the rocket unreadable. Keep the
    // outgoing trail while it is clear. Spend the single change of angle
    // on the shortened approach, where it can also show the detonation.
    if(!bApproach && bRocket && !Current.bOnSubject && Remaining>.40f &&
        (bPassView?FlightFraming(View)<1.70:LaunchScore<27) && CanSee(Lens,Projectile) &&
        CanSee(Lens,FMath::Lerp(Projectile,End,.32)) &&
        !BackblastBlocks(Battle,CameraLocation(Lens),Projectile))
    {
        const auto Arrival=MakeArrivalPose(P.Start,End,CameraLocation(Lens),true);
        if(CameraHasGroundClearance(Controller,CameraLocation(Arrival)) &&
            CanSee(Arrival,End+FVector(0,0,85.)))
        {
            View=Lens;
            Best=LaunchScore;
            bPassView=false;
            Current.bAwaitingApproach=true;
        }
    }
    if(bApproach)
    {
        Current.bAwaitingApproach=!bPassView && Remaining>.13f;
        if(!bPassView)return;
    }

    if(bRocket && Best<0)
    {
        // The nose can already be in clear air while every viable camera
        // is still on the wrong side of the screen. Retry from the actual
        // flight path before committing any change of stage, pose or focus.
        const float Fog=Battle.Obscuration(CameraLocation(Lens),Projectile);
        if(WaitingForClearance(P,Battle.Time,Fog))
        {
            if(!Current.bSmokeWait)
                UE_LOG(LogTemp,Display,TEXT("SnowfordDirector smoke_wait t=%.3f key=%llu fog=%.2f"),
                    Battle.Time,Current.Key,Fog);
            Current.bSmokeWait=true;
            return;
        }
        // The receiving-angle search requires a close, visible landing.
        // A wall can make that impossible from the present projectile
        // position. Retain the visible departure, then retry the approach
        // when there is less distance left to fit into the receiving shot.
        if(Battle.Units.IsValidIndex(P.Owner))
        {
            const auto& Shooter=Battle.Units[P.Owner];
            for(double Lift:{0.,125.,250.,450.})
            for(uint64 Key:{Current.Key,Current.Key^(uint64(1)<<32)})
            {
                const auto Option=MakeRocketLaunchPose(Shooter,End,Key,Lift);
                if(BackblastBlocks(Battle,CameraLocation(Option),Projectile))continue;
                const int32 Value=Score(Option);
                if(Value<=Best)continue;
                Best=Value;
                View=Option;
                bPassView=true;
            }
        }
        // Never announce an invisible flight or lock onto an empty camera.
        // Stage 1 continues to poll this exact projectile and its blast.
        if(Best<0)return;
        Current.bAwaitingApproach=Remaining>.4f && Best<27;
    }

    // If the grenade has not entered the receiving frame yet, stay with
    // the thrower for a few more frames. Never delay an incoming cutaway
    // or the impact, and never wait on a hidden thrower.
    if(!bRocket && !Current.bIncoming && bPassView && !CanSee(View,Projectile) &&
        Remaining>1.05f && Battle.Time-P.Release<1.35f &&
        ShotCompositionVisible(Controller,Battle,Current,Lens))return;

    if(!bRocket && AtRisk && bPassView && CanSee(View,RiskPoint))
    {
        // Check the bottom margin at the end of the planned push, including
        // where a casualty will be set down. Tilt once before the cut. Do
        // not chase individual steps or recenter on the blast afterwards.
        const FVector Eye=CameraLocation(View);
        const FVector Finish=Eye+View.Look.Vector()*FMath::Min(75.,View.Radius*.055);
        const FVector Low=RiskPoint-FVector(0,0,62.);
        const double Frame=FMath::Tan(FMath::DegreesToRadians(double(View.FOV)*.5))/Aspect;
        const FVector Local=View.Look.UnrotateVector(Low-Finish);
        if(Local.X>0. && Local.Z<-Local.X*Frame*.57)
        {
            const double Tilt=FMath::RadiansToDegrees(FMath::Atan2(Local.Z,Local.X)+FMath::Atan(Frame*.57));
            auto Angles=LensAngles(View);
            // Split the correction between headroom and the bottom edge.
            // Only a new angle can change focal length. Preserve the high
            // arc when it would leave the frame during this correction.
            Angles.X+=FMath::Max(-2.6,Tilt);
            const FRotator Aim(Angles.X,Angles.Y,0.);
            double Required=0.;
            for(const auto& Point:Path)
            {
                const FVector Pinhole=Aim.UnrotateVector(Point-Eye);
                if(Pinhole.X<=0. || FMath::Abs(Pinhole.Y)>Pinhole.X*Frame*Aspect*1.12)continue;
                Required=FMath::Max(Required,Pinhole.Z*Aspect/(Pinhole.X*.93));
            }
            Angles.Z=FMath::Clamp(FMath::RadiansToDegrees(2.*FMath::Atan(Required)),
                Angles.Z,Angles.Z+7.);
            const auto Lower=PlaceLens(View,Eye,Angles);
            const int32 Value=Score(Lower);
            if(Value>=0 && Value>=Best-6 && CanSee(Lower,End) && CanSee(Lower,Low))
            {
                View=Lower;
                Best=Value;
            }
        }
    }
    if(bRocket && !bPassView && Best<27 && Remaining>.13f)
        Current.bAwaitingApproach=true;
    Current.Stage=2;
    Current.Intent=EIntent::Follow;
    Current.bSingleSubject=false;
    Current.bTrackedProjectile=true;
    Current.Focus=Projectile;
    Current.SecondaryFocus=End;
    Current.LaunchOrigin=P.Start;
    RocketTrackAxis=(End-P.Start).GetSafeNormal();
    RocketTrackProgress=RocketFlightProgress(P,End,Battle.ProjectileAlpha());
    RocketTrackStartProgress=RocketTrackProgress;
    RocketDollyProgress=RocketTrackStartProgress;
    RocketTrackOffset=FVector::ZeroVector;
    bRocketLandingVisibleAtEntry=bRocket && CanSee(View,End+FVector(0,0,75.));
    bRocketTrackFallback=false;
    Current.bPassView=bPassView;
    ShotStarted=Now;
    OrbitSeconds=0.f;
    ShotMotionDuration=FMath::Max(.2f,Remaining);
    LostCompositionSeconds=0.f;
    Current.Pose=TargetPose=DesiredPose=View;
    const bool bNewAngle=Current.bPassView;
    Current.bPassView|=Current.bIncoming;
    if(bNewAngle)
    {
        StopMotion();
        Controller.ApplyDirectorPose(View,true);
        RecordCut(Now);
    }
    const bool bVisible=CanSee(View,Current.Focus);
    if(bDebug)
    {
        Diagnostics.Payload.Add(FString::Printf(TEXT("%.2f 秒  %s    弹体%s    预计 %.2f 秒到达"),
            Battle.Time,bNewAngle?TEXT("切入落区"):TEXT("延续原机位"),bVisible?TEXT("可见"):TEXT("不可见"),P.Arrival()));
        Diagnostics.Payload.Add(FString::Printf(TEXT("预测落点 (%.1f, %.1f, %.1f) m    机位分 %d"),
            End.X*.01,End.Y*.01,End.Z*.01,Best));
    }
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector flight t=%.2f primary=%d payload=%s arrival=%.2f visible=%d rocketfr=%d landingvis=%d cut=%d angle=%s lane=%d forecast=(%.0f,%.0f,%.0f) camera=(%.0f,%.0f,%.0f) key=%llu"),
        Battle.Time,Current.Primary,bRocket?TEXT("rpg"):TEXT("frag"),P.Arrival(),
        int32(bVisible),int32(bVisible),int32(bRocketLandingVisibleAtEntry),int32(bNewAngle),
        Current.bPassView?TEXT("sector"):TEXT("shoulder"),Best,End.X,End.Y,End.Z,
        CameraLocation(View).X,CameraLocation(View).Y,CameraLocation(View).Z,Current.Key);
}
