#include "Snowford/SnowfordDirector.h"
#include "Snowford/SnowfordMode.h"
#include "Combat/CombatBattle.h"
#include "Combat/CombatOrdnance.h"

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

void FSnowfordDirector::BeginFlight(ASnowfordController& Controller,const ACombatBattleSimulation& Battle,
    const FCombatThrow& P,double Now)
{
    const auto Lens=CurrentPose(Controller);
    const FVector Projectile=P.DisplayPoint(Battle.ProjectileAlpha());
    bool bPassView=false;
    TArray<FVector> Path;
    const FVector End=Battle.PreviewLanding(P,&Path);
    const bool bRocket=P.IsRocket();
    const FVector Axis=(End-P.Start).GetSafeNormal2D();
    const FVector Side(-Axis.Y,Axis.X,0.);
    const double Preferred=FVector::DotProduct(CameraLocation(Lens)-P.Start,Side)>=0.?1.:-1.;
    const FVector Landing=End+FVector(0.,0.,75.)-Axis*(bRocket?52.:0.);
    const float Remaining=FMath::Max(0.f,P.Arrival()-Battle.Time);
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
            return 1+int32(bMid)*3+int32(bLand)*5+int32(CanSee(View,NearEnd))*3+Frames*2;
        // A grenade may fly into the frame from the edge. Prioritise the
        // landing surface and the people there, including a projected drop
        // site, over keeping the thrower in a distant background.
        const bool bSurface=CanSee(View,End);
        if(Frames==0 || (!bLand && !bSurface && !bMid))return -1;
        int32 Value=int32(bLand)*6+int32(bStart)*4+int32(bMid)*4+Frames*2;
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
    auto Consider=[&](const FSnowfordDirectorPose& Option)
    {
        const int32 Value=Score(Option);
        if(Value<=Best)return;
        Best=Value;
        View=Option;
        bPassView=true;
    };
    if(!bRocket || Best<27)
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
            if(bRocket && Best>=31)break;
        }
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
    }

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
    Current.Stage=2;
    Current.bSingleSubject=false;
    Current.bTrackedProjectile=true;
    Current.Focus=Projectile;
    Current.SecondaryFocus=End;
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
        bCameraTraceCut=true;
        LastCut=Now;
    }
    const bool bVisible=CanSee(View,Current.Focus);
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector flight t=%.2f primary=%d payload=%s arrival=%.2f visible=%d rocketfr=%d cut=%d angle=%s lane=%d forecast=(%.0f,%.0f,%.0f) camera=(%.0f,%.0f,%.0f) key=%llu"),
        Battle.Time,Current.Primary,bRocket?TEXT("rpg"):TEXT("frag"),P.Arrival(),
        int32(bVisible),int32(bVisible),int32(bNewAngle),
        Current.bPassView?TEXT("sector"):TEXT("shoulder"),Best,End.X,End.Y,End.Z,
        CameraLocation(View).X,CameraLocation(View).Y,CameraLocation(View).Z,Current.Key);
}
