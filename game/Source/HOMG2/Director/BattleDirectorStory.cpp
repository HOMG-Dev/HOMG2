#include "Director/BattleDirector.h"

bool FBattleDirector::RecentFall(const FCandidate& Shot,const FCombatFighter& Fighter,float Time)
{
    const bool bSubject=Fighter.Id==Shot.Primary || (!Shot.bSingleSubject && Fighter.Id==Shot.Secondary);
    return bSubject && !Fighter.Active() && !Fighter.bDead &&
        Time>=Fighter.DownAt && Time-Fighter.DownAt<=.7f;
}

float FBattleDirector::PairFOV(const FBattleDirectorPose& View,double Aspect,
    const FVector& Primary,const FVector& Secondary)
{
    // Reserve room on entry for both soldiers to take a step. This is a
    // single focal length for the entire composition, never a live zoom.
    double Extent=0.;
    const FVector Eye=CameraLocation(View);
    for(const FVector& Subject:{Primary,Secondary})
    {
        const FVector P=View.Look.UnrotateVector(Subject-Eye);
        if(P.X<=0.)return View.FOV;
        Extent=FMath::Max(Extent,FMath::Max(FMath::Abs(P.Y),FMath::Abs(P.Z)*Aspect)/P.X);
    }
    const double Required=FMath::RadiansToDegrees(2.*FMath::Atan(Extent/.82));
    return FMath::Clamp(float(Required),View.FOV,View.FOV+9.f);
}

bool FBattleDirector::FollowDeparture(const FCandidate& Shot,const FCombatFighter& Primary)
{
    if(Shot.Kind!=EBattleDirectorShot::Tactical || !Shot.bReveal || !Shot.bSupport)return false;
    if(Shot.bTrackRunner)return true; // do not snap back to the midpoint on arrival
    using EAction=ECombatAction;
    const bool bTravelling=Primary.Action==EAction::Bound || Primary.Action==EAction::Flank ||
        Primary.Action==EAction::Move || Primary.Action==EAction::Retreat || Primary.Action==EAction::GetCover;
    const FVector Origin=Shot.Focus*2.-Shot.SecondaryFocus;
    if(!bTravelling || Primary.Move.SizeSquared2D()<=FMath::Square(155.) ||
        FVector::DistSquared2D(Primary.Foot,Origin)<=FMath::Square(38.))return false;

    // Use depth along the original lens axis, not distance between soldiers.
    // A lateral step at half the depth covers twice as much of the frame.
    // With similar depths the midpoint protects both subjects better.
    const FVector Eye=CameraLocation(Shot.Pose);
    const FVector Forward=Shot.Pose.Look.Vector();
    const double NearDepth=FVector::DotProduct(Origin-Eye,Forward);
    const double FarDepth=FVector::DotProduct(Shot.SecondaryFocus-Eye,Forward);
    return NearDepth>0. && FarDepth>=NearDepth*2.;
}

double FBattleDirector::LeadPan(const FBattleDirectorPose& View,const FCombatFighter& Runner,
    const FVector& FilteredVelocity,const FVector& RigVelocity)
{
    // At full tracking speed a runner can be technically on screen while
    // half of the body and all of the space ahead are outside the picture.
    // Ask for one modest pan only after sustained lateral movement.
    using EAction=ECombatAction;
    if(!Runner.Active() || (Runner.Action!=EAction::GetCover && Runner.Action!=EAction::Retreat &&
       Runner.Action!=EAction::Bound && Runner.Action!=EAction::Flank &&
       Runner.Action!=EAction::Move && Runner.Action!=EAction::Rescue))return 0.;
    const FVector Torso=Runner.Foot+FVector(0,0,110.);
    const FVector P=View.Look.UnrotateVector(Torso-CameraLocation(View));
    const double Half=FMath::Tan(FMath::DegreesToRadians(double(View.FOV)*.5));
    const double Sign=P.Y>=0.?1.:-1.;
    const double Across=View.Look.UnrotateVector(FilteredVelocity).Y*Sign;
    if(P.X<=0. || Across<210. || View.Look.UnrotateVector(Runner.Move).Y*Sign<150.)return 0.;
    // Anticipate only a real counter-move. Ordinary tracking and a
    // runner slowing at the edge do not need an early pan.
    const double CameraAcross=View.Look.UnrotateVector(RigVelocity).Y*Sign;
    const bool bOpposed=CameraAcross<-90.;
    if(FMath::Abs(P.Y)<P.X*Half*(bOpposed?.22:.64))return 0.;
    const double Ahead=FMath::Abs(P.Y)+(bOpposed?(Across-CameraAcross)*.26:0.);
    if(Ahead<P.X*Half*.64)return 0.;
    const double Need=FMath::Atan2(Ahead,P.X)-FMath::Atan(.29*Half);
    return Sign*FMath::Clamp(FMath::RadiansToDegrees(Need),0.,11.);
}

double FBattleDirector::ApproachTilt(const FBattleDirectorPose& View,const FVector& Eye,
    const FCombatFighter& Runner,const FVector& Velocity,double Aspect)
{
    // A close runner can overtake a reversing camera. Make a single small
    // tilt from the fixed running torso height. No head, lean or arm motion
    // feeds the lens, and arriving at cover cannot rewind the tilt.
    using EAction=ECombatAction;
    if(!Runner.Active() || (Runner.Action!=EAction::GetCover && Runner.Action!=EAction::Retreat &&
       Runner.Action!=EAction::Bound && Runner.Action!=EAction::Flank &&
       Runner.Action!=EAction::Move && Runner.Action!=EAction::Rescue))return 0.;
    const FVector P=View.Look.UnrotateVector(Runner.Foot+FVector(0,0,124.)-Eye);
    if(P.X<70. || P.X>650. || FVector::DotProduct(Velocity,View.Look.Vector())>=-160.)return 0.;
    const double Half=FMath::Tan(FMath::DegreesToRadians(double(View.FOV)*.5))/Aspect;
    const double Tilt=FMath::Atan2(P.Z,P.X)+FMath::Atan(.44*Half);
    return FMath::Clamp(FMath::RadiansToDegrees(Tilt),-8.,0.);
}

double FBattleDirector::RunoutPan(const FBattleDirectorPose& View,const FCombatFighter& Runner,
    const FVector& Partner)
{
    // When the foreground leaves faster than the rig can travel, reserve
    // space once along its line. The far partner constrains the other edge.
    if(!Runner.Active() || Runner.Move.SizeSquared2D()<FMath::Square(180.))return 0.;
    const FVector Eye=CameraLocation(View);
    const FVector Torso=Runner.Foot+FVector(0,0,100.);
    const FVector Future=Torso+Runner.Move.GetClampedToMaxSize(425.)*.90;
    const FVector Near=View.Look.UnrotateVector(Future-Eye);
    const FVector Far=View.Look.UnrotateVector(Partner+FVector(0,0,105.)-Eye);
    if(Near.X<=0. || Far.X<=0. || Near.Y*View.Look.UnrotateVector(Runner.Move).Y<=0.)return 0.;
    const double Sign=Near.Y>=0.?1.:-1.;
    const double Half=FMath::Tan(FMath::DegreesToRadians(double(View.FOV)*.5));
    const double Demand=FMath::Atan2(FMath::Abs(Near.Y),Near.X)-FMath::Atan(Half*.53);
    const double Spare=FMath::Atan(Half*.80)+FMath::Atan2(Far.Y*Sign,Far.X);
    return Sign*FMath::Clamp(FMath::RadiansToDegrees(FMath::Min(Demand,Spare)),0.,14.);
}

// A runner crossing the edge of a stopped tracking shot is an edit
// point. Passing behind a post, ducking or reloading in frame is not.
bool FBattleDirector::RanOffScreen(const FBattleDirectorPose& Pose,
    const FCombatFighter& Primary,double Age) const
{
    const bool bPortrait=(Current.Kind==EBattleDirectorShot::Micro && Current.bSingleSubject) ||
        Current.Kind==EBattleDirectorShot::OverShoulder;
    const bool bMovingPair=Current.Kind==EBattleDirectorShot::Tactical &&
        (Current.bReveal || Current.bReframe);
    if((!bPortrait && !bMovingPair && !Current.bTrackRunner) ||
       LostCompositionSeconds<.065f || !Primary.Active())return false;
    const FVector Torso=Primary.Foot+FVector(0,0,Primary.HeadHeight()*.72);
    const FVector Local=Pose.Look.UnrotateVector(Torso-CameraLocation(Pose));
    if(Local.X>0. && FMath::Abs(Local.Y)<Local.X*FMath::Tan(FMath::DegreesToRadians(double(Pose.FOV)*.5)))
        return false;
    if(BrakeReach>60. && Age>=FMath::Max(1.4,double(TransitionDuration)))return true;
    // A rescue run can start during a reveal. Do not spend the full
    // occlusion grace on a subject already sprinting off the side.
    const double Across=Pose.Look.UnrotateVector(Primary.Move).Y;
    return (Current.bTrackRunner || Current.bReveal || Current.bReframe) && Age+TransitionDuration>=1.15 &&
        FMath::Abs(Across)>160. && Local.Y*Across>0.;
}

// The combat visibility query handles tactical smoke. Rocket exhaust is
// visual only. Keep the next shot outside the dense part of the drifting
// plume without changing the combat line of sight or cutting mid-launch.
bool FBattleDirector::BackblastBlocks(const IDirectorObservation& Battle,
    const FVector& Eye,const FVector& Subject)
{
    for(const auto& Wake:Battle.View().RocketWake)
    {
        if(!Wake.bExhaust)continue;
        const float Age=Battle.View().Time-Wake.Born;
        const FVector Axis=(Wake.B-Wake.A).GetSafeNormal();
        if(ExhaustOccludes(Wake.A,Axis,Battle.View().Wind,Age,Eye,Subject))return true;
    }
    return false;
}

bool FBattleDirector::ExhaustOccludes(const FVector& Breech,const FVector& Rear,const FVector& Wind,
    float Age,const FVector& Eye,const FVector& Subject)
{
    if(Age<0.f || Age>2.25f)return false;
    const float Growth=1.f-FMath::Exp(-8.f*Age);
    const FVector Centre=Breech+Rear*(42.+Growth*165.)+Wind*(Age*.31)+FVector(0,0,Age*48.);
    const double Radius=55.+Growth*115.+Age*35.;
    return FMath::PointDistToSegmentSquared(Centre,Eye,Subject)<FMath::Square(Radius);
}

// If both opponents are behind cover, a portrait can degenerate into a
// wall. Test a slightly higher angle on the established side of the line.
// The near approach must be readable even if the enemy has ducked away.
bool FBattleDirector::FrameFireLane(const IDirectorCameraHost& Controller,
    const IDirectorObservation& Battle,FCandidate& Shot) const
{
    const auto& A=Battle.View().Units[Shot.Primary];
    const auto& B=Battle.View().Units[Shot.Secondary];
    const double Range=FVector::Dist2D(A.Foot,B.Foot);
    if(Range<1400. || A.Move.Size2D()>180.)return false;
    if(History.ContainsByPredicate([&](const FHistory& H)
        {return H.LaneSubject==A.Id && LastDecision-H.At<18. &&
            FVector::DistSquared2D(H.Focus,A.Foot)<FMath::Square(360.);}))return false;
    const FVector Axis=(B.Foot-A.Foot).GetSafeNormal2D();
    const FVector Side(-Axis.Y,Axis.X,0.);
    const double Preferred=FVector::DotProduct(CameraLocation(DesiredPose)-A.Foot,Side)>=0.?1.:-1.;
    const FVector Chest=A.Foot+FVector(0,0,90.);
    const FVector Far=B.Foot+FVector(0,0,B.HeadHeight()*.83);
    const FVector Top=B.Foot+FVector(0,0,160.);
    const FVector Near=FMath::Lerp(A.Foot,B.Foot,FMath::Min(.55,1550./Range))+FVector(0,0,116.);
    const FVector Along=FMath::Lerp(A.Foot,B.Foot,FMath::Min(.8,4000./Range))+FVector(0,0,140.);
    int32 Best=0;
    for(double Sign:{Preferred,-Preferred})
    {
        for(double Height:{255.,352.})
        {
            const double Back=Height>300.?620.:475.;
            const FVector Eye=A.Foot-Axis*Back+Side*(Sign*Back*.47)+FVector(0,0,Height);
            const FRotator Look=((Chest-Eye).GetSafeNormal()*.66+(Top-Eye).GetSafeNormal()*.34).Rotation();
            auto Pose=Shot.Pose;
            Pose.EyeHeight=FMath::Max(Height,DirectorOrbit::Minimum);
            Pose.Radius=FMath::Sqrt(Back*Back+Pose.EyeHeight*Pose.EyeHeight);
            Pose=PlaceLens(Pose,Eye,FVector(Look.Pitch,Look.Yaw,57.));
            if(!CameraHasGroundClearance(Controller,Eye) || BackblastBlocks(Battle,Eye,Chest) ||
                !SubjectVisible(Controller,Battle,Pose,A.Foot+FVector(0,0,A.HeadHeight()*.7)) ||
                !SubjectVisible(Controller,Battle,Pose,A.Foot+FVector(0,0,156.)) ||
                !SubjectVisible(Controller,Battle,Pose,Near))continue;
            const bool bEnemy=SubjectVisible(Controller,Battle,Pose,Far);
            const bool bRaised=SubjectVisible(Controller,Battle,Pose,Top);
            if(!bEnemy && !bRaised && !SubjectVisible(Controller,Battle,Pose,Along))continue;
            const int32 Quality=1+int32(bEnemy)*7+int32(bRaised)*3+int32(Height<300.)+int32(Sign==Preferred)*2;
            if(Quality>Best)
            {
                Shot.Pose=Pose;
                Shot.LaneMove=FVector::ZeroVector;
                // One short diagonal slider move. Preserve screen direction
                // and leave room for both a crouch and the next burst.
                for(double Slide:{-82.,48.,0.})
                {
                    const FVector Move=Side*(Sign*Slide)+FVector(0,0,38.);
                    const FRotator EndLook=(Look.Vector()*840.-Move).Rotation();
                    const auto End=PlaceLens(Pose,Eye+Move,FVector(EndLook.Pitch,EndLook.Yaw,Pose.FOV));
                    if(!Battle.SpectatorCanSee(Eye,Eye+Move) ||
                        !CameraHasGroundClearance(Controller,Eye+Move) ||
                        !SubjectVisible(Controller,Battle,End,Near) ||
                        !SubjectVisible(Controller,Battle,End,A.Foot+FVector(0,0,69.)) ||
                        (bEnemy && !SubjectVisible(Controller,Battle,End,Far)))continue;
                    Shot.LaneMove=Move;
                    break;
                }
                Best=Quality;
            }
            if(Best>=14)return true;
        }
    }
    return Best>0;
}

bool FBattleDirector::FrameRescue(const IDirectorCameraHost& Controller,
    const IDirectorObservation& Battle,FCandidate& Shot)
{
    if(!Battle.View().Units.IsValidIndex(Shot.Primary) || !Battle.View().Units.IsValidIndex(Shot.Secondary))
        return false;
    const auto& Helper=Battle.View().Units[Shot.Primary];
    const auto& Patient=Battle.View().Units[Shot.Secondary];
    const auto& Squad=Battle.View().Squads[Helper.Team];
    if(!Helper.Active() || Patient.Active() || Patient.bDead ||
        Squad.Helper!=Helper.Id || Squad.Casualty!=Patient.Id)return false;

    // Use the escape route as the axis, never the pose of the helper, who
    // faces backwards. Leave space ahead of the pair and check the next
    // section of the track before committing to this side of the road.
    FVector Axis=(Squad.Evac.PatientSpot-Shot.Focus).GetSafeNormal2D();
    if(Axis.IsNearlyZero())Axis=Helper.Move.GetSafeNormal2D();
    if(Axis.IsNearlyZero())Axis=FVector::ForwardVector;
    const FVector Side(-Axis.Y,Axis.X,0.);
    // A clear endpoint says nothing about a post halfway down the pavement.
    // Walk the helper's actual upcoming waypoints, without advancing combat.
    // Sample both bodies and the space between them, including corners.
    TArray<FVector,TInlineAllocator<16>> Track;
    FVector Cursor=Helper.Foot;
    double Remaining=1080.;
    for(int32 I=Helper.Step;Helper.Path.IsValidIndex(I) && Remaining>1. && Track.Num()<16;++I)
    {
        const FVector Delta=Helper.Path[I]-Cursor;
        const double Gap=Delta.Size2D();
        if(Gap<1.)continue;
        const double Distance=FMath::Min(Gap,Remaining);
        const int32 Steps=FMath::CeilToInt(Distance/78.);
        for(int32 J=1;J<=Steps && Track.Num()<16;++J)
            Track.Add(Cursor-Helper.Foot+Delta*(Distance*J/(Gap*Steps)));
        Cursor=Helper.Path[I];
        Remaining-=Distance;
    }
    if(Track.IsEmpty())
        Track.Add(Axis*FMath::Min(410.,FVector::Dist2D(Shot.Focus,Squad.Evac.PatientSpot)));
    const FVector A=Helper.Foot+FVector(0,0,Helper.HeadHeight()*.73);
    const FVector B=Patient.Foot+FVector(0,0,55.);
    const FVector Focus=Shot.Focus+Axis*90.+FVector(0,0,88.);
    int32 Best=MIN_int32;
    int32 BestRouteCost=MAX_int32;
    auto BestView=Shot.Pose;
    for(double Sign:{1.,-1.})
    {
        for(double Span:{570.,840.,1190.,240.})
        for(double Along:{-.42,.58,-1.1,1.2,0.,-1.8,1.8,-2.5,2.5,-3.5,3.5})
        for(double Lift:{0.,270.,530.})
        {
            // Try to see over the corner before reversing screen direction.
            // At a turn, try looking back down the road from near
            // the axis before resorting to the opposite side.
            const bool bNearAxis=Span<300.;
            if(bNearAxis!=(FMath::Abs(Along)>2.))continue;
            if(!Shot.bRecovery && (Lift>0. || Along==0. || FMath::Abs(Along)>1.2))continue;
            const FVector Eye=Shot.Focus+Side*(Sign*Span)+Axis*(Span*Along)+FVector(0,0,Span*.55+85.+Lift);
            auto View=PoseFromCameraAndFocus(Eye,Focus,54.f);
            const FVector Actual=CameraLocation(View);
            if(!CameraHasGroundClearance(Controller,Actual) ||
               !SubjectVisible(Controller,Battle,View,A) || !SubjectVisible(Controller,Battle,View,B) ||
               !SubjectVisible(Controller,Battle,View,Helper.Foot+FVector(0,0,Helper.HeadHeight())))continue;
            // A legal line at the gameplay threshold can still produce a
            // grey image. Wait for a readable angle or a break in the cloud.
            const float Fog=FMath::Max(Battle.Obscuration(Actual,A),Battle.Obscuration(Actual,B));
            if(Fog>.17f)continue;
            int32 Blocked=0;
            FVector Previous=Actual;
            for(const FVector& Offset:Track)
            {
                const FVector Camera=Actual+Offset;
                const bool bClear=CameraHasGroundClearance(Controller,Camera) &&
                    Battle.SpectatorCanSee(Previous,Camera) &&
                    Battle.SpectatorCanSee(Camera,A+Offset) &&
                    (!Shot.bRecovery || Battle.SpectatorCanSee(Camera,Helper.Foot+Offset+FVector(0,0,Helper.HeadHeight()))) &&
                    Battle.SpectatorCanSee(Camera,B+Offset) &&
                    Battle.SpectatorCanSee(Camera,(A+B)*.5+Offset);
                Blocked+=int32(!bClear);
                Previous=Camera;
            }
            // A little extra distance is preferable to losing the crossing.
            // If every track is obstructed, retain the best visible start.
            const int32 Score=-Blocked*8-FMath::RoundToInt(Fog*20.f)+int32(Span<900.)*2+
                int32(Along==-.42)*2-int32(FMath::Abs(Along)>1.)*2+
                int32(Span<600.)+int32(SubjectVisible(Controller,Battle,View,
                    Squad.Evac.PatientSpot+FVector(0,0,85.)));
            int32 Continuity=0;
            int32 RouteCost=Blocked;
            if(Shot.bRecovery)
            {
                const FVector Before=CameraLocation(Shot.Pose)-Shot.Focus;
                const FVector After=Actual-Shot.Focus;
                // Around a corner the bodies can be at right angles to
                // the escape route. Preserve their actual screen order too.
                FCandidate Next=Shot;
                Next.Pose=View;
                // A single marginal route sample can be a fence post.
                // Cross only for a materially clearer path along the drag.
                if(CrossesAxis(Battle.View().Units,Shot,Next,Shot.Pose))
                {
                    RouteCost+=1;
                    Continuity-=12;
                }
                Continuity-=FMath::RoundToInt(Lift/100.);
                if(FVector::DotProduct(Before,Side)*FVector::DotProduct(After,Side)<0.)Continuity-=12;
                if(FVector::DotProduct(Before.GetSafeNormal2D(),After.GetSafeNormal2D())>.96)Continuity-=4;
            }
            if(RouteCost<BestRouteCost || (RouteCost==BestRouteCost && Score+Continuity>Best))
            {
                BestRouteCost=RouteCost;
                BestView=View;
                Best=Score+Continuity;
            }
        }
    }
    Shot.Pose=BestView;
    return Best!=MIN_int32;
}

bool FBattleDirector::ActionFinished(const IDirectorObservation& Battle,double Age) const
{
    using EKind=EBattleDirectorShot;
    if(Current.Kind==EKind::Rescue)return RescueEndAge>=.9f;
    if(!Battle.View().Units.IsValidIndex(Current.Primary))return false;
    const auto& F=Battle.View().Units[Current.Primary];
    if(!F.Active())return Age>=1.35;
    if(F.Firing() || F.Throwing() || F.Exposing())return false;
    const float Quiet=Battle.View().Time-FMath::Max3(F.LastShot,F.LastHit,F.LastIncoming);
    // The preceding move has already established the reaction. Once it
    // settles, do not spend another full portrait hold on an idle crouch.
    if(Current.bReveal && Current.bSingleSubject && !F.Moving() &&
       F.Action!=ECombatAction::Reload && Age>=1.85 &&
       (Quiet>1.5f || F.Action==ECombatAction::Hide || F.Action==ECombatAction::Hold))return true;
    // Judge inactivity on the current shot, including an ordinary portrait
    // that started before the soldier took cover. Keep a busy partner in view.
    if(PassiveSeconds>=2.2f || (Current.bSingleSubject && PassiveSeconds>=2.f))
    {
        if(Current.bSingleSubject || !Battle.View().Units.IsValidIndex(Current.Secondary))return true;
        const auto& Other=Battle.View().Units[Current.Secondary];
        if(!Other.Moving() && !Other.Throwing() && !Other.Firing() && !Other.Exposing() &&
           Other.Action!=ECombatAction::Reload)return true;
    }
    if(Age<3.25)return false;
    if(Current.Kind==EKind::Tactical)return Age>=4.4 && !F.Moving() && Quiet>1.3f;
    if(Current.Kind==EKind::Micro || Current.Kind==EKind::OverShoulder)
    {
        // Let the recoil and the first reaction play. Returning to cover or
        // sprinting out of a spent position is a natural point to move on.
        return (Quiet>1.3f && (!F.Moving() || Age>4.2)) ||
            (Quiet>.65f && Age>3.6 && F.Move.Size2D()>250.);
    }
    return false;
}


bool FBattleDirector::CanReframe(const FCombatFighter& Primary,double Now) const
{
    using EKind=EBattleDirectorShot;
    if(Current.Kind!=EKind::Micro && Current.Kind!=EKind::OverShoulder &&
       Current.Kind!=EKind::Tactical)return false;
    // When the far actor has just left a shoulder composition, the
    // foreground is free to step out at any moment. Keep tracking live.
    if(Current.Kind==EKind::OverShoulder && Current.bSingleSubject)return false;
    // Running already changes the composition. Freezing a follow to perform
    // an extra slider move lets the subject run out during the transfer.
    return Primary.Active() && !Primary.Firing() && !Primary.Throwing() &&
        Primary.Move.Size2D()<=75. && SubjectVelocity.Size2D()<=75. &&
        Velocity.Travel.Size()<=85. && Velocity.Aim.Size()<=5. &&
        !Current.bReframe && !Current.bReveal && !Current.bContactFrame &&
        !Current.bTrackRunner && Current.FallenId==INDEX_NONE &&
        Current.Stage==0 && !bTransitioning && !bQuickShot && BrakeReach==0. &&
        LostCompositionSeconds==0.f && Now-LastReframe>=14. &&
        Now-ShotStarted>=ShotReframeAge(Current.Kind,RhythmIntensity);
}

FBattleDirector::FCandidate FBattleDirector::FindReframe(const IDirectorCameraHost& Controller,
    const IDirectorObservation& Battle,double Now) const
{
    FCandidate Shot;
    Shot.bValid=false;
    if(!Battle.View().Units.IsValidIndex(Current.Primary))return Shot;
    const auto& A=Battle.View().Units[Current.Primary];
    if(!CanReframe(A,Now) || A.Exposing() || A.Action==ECombatAction::Reload ||
        Battle.View().Time-FMath::Max3(A.LastShot,A.LastIncoming,A.LastHit)<1.0f)return Shot;
    const bool bPair=!Current.bSingleSubject && Current.Kind!=EBattleDirectorShot::OverShoulder;
    const auto* B=Battle.View().Units.IsValidIndex(Current.Secondary)?&Battle.View().Units[Current.Secondary]:nullptr;
    if(bPair && (!B || !B->Active() || B->Move.Size2D()>95.))return Shot;
    const auto From=CurrentPose(Controller);
    if(!ShotCompositionVisible(Controller,Battle,Current,From))return Shot;
    const FVector Eye=CameraLocation(From);
    const FVector Forward=From.Look.Vector();
    const FVector Right=FRotator(0.,From.Look.Yaw+90.,0.).Vector();
    const FVector Centre=A.Foot+FVector(0,0,A.HeadHeight()*.72);
    const double Depth=FVector::DotProduct(Centre-Eye,Forward);
    if(Depth<175.)return Shot;
    // Maintain the optical depth of the person, not that of the ground pivot.
    // Counter-pan against the truck. Never reuse an already-applied tracking
    // offset, tilt or runout pan as a second instruction on the new pose.
    Shot=Current;
    Shot.bValid=false;
    Shot.bReframe=true;
    Shot.bReveal=Shot.bFreshAction=Shot.bUrgent=false;
    Shot.RunnerPan=Shot.ApproachTilt=Shot.ReactionUntil=0.;
    Shot.EdgeSeconds=0.f;
    Shot.Focus=bPair?(A.Foot+B->Foot)*.5:A.Foot;
    if(B)Shot.SecondaryFocus=B->Foot;
    Shot.RevealDuration=bPair?1.55f:1.30f;
    const FVector Axis=B?(B->Foot-A.Foot).GetSafeNormal2D():FVector::ZeroVector;
    const FVector Side(-Axis.Y,Axis.X,0.);
    const double SignedSide=FVector::DotProduct(Eye-A.Foot,Side);
    const double Sign=SignedSide*FVector::DotProduct(Right,Side)<0.?-1.:1.;
    const double Travel=FMath::Min(bPair?76.:42.,Depth*.083);
    const FVector NewEye=Eye+Right*(Sign*Travel)-Forward*(Travel*.32);
    const FRotator Pan=(Eye+Forward*Depth-NewEye).Rotation();
    Shot.Pose=PlaceLens(From,NewEye,FVector(Pan.Pitch,Pan.Yaw,From.FOV));
    const bool bComposition=ShotCompositionVisible(Controller,Battle,Shot,Shot.Pose);
    FBattleDirector Probe=*this;
    Probe.StartPose=From;
    Probe.EntryVelocity=Velocity;
    Probe.EntryAcceleration=Acceleration;
    Probe.ExitVelocity={};
    Probe.Current=Shot;
    Probe.DesiredPose=Shot.Pose;
    Probe.TransitionDuration=Shot.RevealDuration;
    Shot.bValid=bComposition && Probe.TransitionReadable(Controller,Battle,Current);
    UE_LOG(LogTemp,Display,TEXT("SnowfordDirector reframe_probe t=%.3f seq=%d age=%.2f composition=%d readable=%d travel=%.0f yaw=%.1f primary=%d secondary=%d"),
        Battle.View().Time,TraceShotIndex,Now-ShotStarted,int32(bComposition),int32(Shot.bValid),
        FVector::Dist(Eye,NewEye),AngleDistance(From.Look.Yaw,Pan.Yaw),A.Id,Shot.Secondary);
    return Shot;
}

// After a burst, try to reveal another participant from the current side
// of the street. No simulated actor or synthetic event is needed. The lens
// must see both people, and the complete route is validated before selection.
FBattleDirector::FCandidate FBattleDirector::FindReveal(const IDirectorCameraHost& Controller,
    const IDirectorObservation& Battle,double Now) const
{
    using EKind=EBattleDirectorShot;
    FCandidate Best;
    Best.bValid=false;
    if(Current.bContactFrame || Current.bReveal || Current.bReframe ||
        (!Current.bSingleSubject && Current.Kind!=EKind::OverShoulder) ||
        !Battle.View().Units.IsValidIndex(Current.Primary) || Velocity.Travel.Size()>100.)return Best;
    const auto& A=Battle.View().Units[Current.Primary];
    if(!A.Active() || A.Move.Size2D()>75. || A.Action==ECombatAction::Drag)return Best;
    const auto From=CurrentPose(Controller);
    const FVector Eye=CameraLocation(From);
    const FVector Centre=A.Foot+FVector(0,0,A.HeadHeight()*.74);
    if(!SubjectVisible(Controller,Battle,From,Centre))return Best;
    const FVector Forward=From.Look.Vector().GetSafeNormal2D();
    const FVector Side(-Forward.Y,Forward.X,0.);
    const double Depth=FVector::Dist(Eye,Centre);
    const auto ViewWidth=FMath::Tan(FMath::DegreesToRadians(double(From.FOV)*.5));
    FBattleDirector Probe=*this;
    Probe.StartPose=From;
    Probe.EntryVelocity=Velocity;
    Probe.EntryAcceleration=Acceleration;
    Probe.ExitVelocity={};
    const auto Readable=[&](FCandidate& Shot)
    {
        const double Travel=FVector::Dist(Eye,CameraLocation(Shot.Pose));
        const double Angle=AngleDistance(From.Look.Yaw,Shot.Pose.Look.Yaw);
        Shot.RevealDuration=FMath::Clamp(float(.84+Travel*.0038+Angle*.015),1.25f,2.4f);
        Probe.TransitionDuration=Shot.RevealDuration;
        Probe.DesiredPose=Shot.Pose;
        Probe.Current=Shot;
        return Probe.TransitionReadable(Controller,Battle,Current);
    };
    const auto Match=[&](const FCombatFighter& B,double Back,double Lift,double Shift)
    {
        const FVector Camera=Eye-Forward*Back+Side*Shift+FVector(0,0,Lift);
        const FVector ToA=(Centre-Camera).GetSafeNormal();
        const FVector ToB=(B.Foot+FVector(0,0,B.HeadHeight()*.78)-Camera).GetSafeNormal();
        if(FVector::DotProduct(ToA,ToB)<FMath::Cos(FMath::DegreesToRadians(double(From.FOV)*.83)))return;
        const FRotator Look=(ToA*.54+ToB*.46).Rotation();
        if(AngleDistance(Look.Yaw,From.Look.Yaw)>17. || AngleDistance(Look.Pitch,From.Look.Pitch)>13.)return;
        auto Pose=From;
        Pose.EyeHeight+=Lift;
        Pose.Radius=FMath::Max(Pose.EyeHeight+1.,Depth+Back);
        Pose=PlaceLens(Pose,Camera,FVector(Look.Pitch,Look.Yaw,From.FOV));
        const auto Screen=[&](const FVector& Point)
        {
            const FVector Local=Pose.Look.UnrotateVector(Point-Camera);
            return Local.Y/(FMath::Max(1.,Local.X)*ViewWidth);
        };
        const double Separation=FMath::Abs(Screen(Centre)-Screen(B.Foot));
        if(Separation<.23)return;
        FCandidate Shot;
        Shot.Kind=EKind::Tactical;
        Shot.Intent=EIntent::Explain;
        Shot.Primary=A.Id;
        Shot.Secondary=B.Id;
        Shot.Focus=(A.Foot+B.Foot)*.5;
        Shot.SecondaryFocus=B.Foot;
        Shot.Storey=Current.Storey;
        Shot.bSupport=B.Team==A.Team;
        Shot.bReveal=true;
        Shot.Pose=Pose;
        Shot.Key=MakeKey(EKind::Tactical,A.Id,B.Id,7);
        if(!Shot.bSupport && CrossesAxis(Battle.View().Units,Current,Shot,From))return;
        Shot.Score=84.f+(B.Exposing()?8.f:0.f)+(B.Id==Current.Secondary?12.f:0.f)+
            (SubjectVisible(Controller,Battle,From,B.Foot+FVector(0,0,B.HeadHeight()))?0.f:7.f)-
            9.f*FMath::Abs(float(Separation)-.84f);
        if((Best.bValid && Best.Score>=Shot.Score) ||
            History.ContainsByPredicate([&](const FHistory& H){return H.Key==Shot.Key && Now-H.At<14.;}) ||
            !ShotCompositionVisible(Controller,Battle,Shot,Pose) ||
            !SubjectVisible(Controller,Battle,Pose,Centre))return;
        if(Readable(Shot))Best=Shot;
    };
    for(const auto& B:Battle.View().Units)
    {
        if(!B.Active() || B.Id==A.Id || B.Move.Size2D()>180. ||
            FVector::DistSquared2D(A.Foot,B.Foot)>FMath::Square(B.Team==A.Team?3100.:6800.))continue;
        if(B.Id!=Current.Secondary && !B.Exposing() && !B.Moving() &&
            Battle.View().Time-FMath::Max(B.LastShot,B.LastIncoming)>3.2f)continue;
        for(double Sign:{-1.,1.})
        {
            Match(B,180.,70.,Sign*64.);
            Match(B,258.,110.,Sign*118.);
            Match(B,120.,115.,Sign*42.);
        }
    }
    if(Best.bValid)return Best;

    // When the opponent ducks, the recoil or the reload still belongs to
    // this soldier. Ease out to show the cover and the threatened lane
    // before leaving him. Do not pan to an unrelated distant exchange.
    // A long quiet crouch can outlive the event that put the soldier
    // here. Open the frame along the threat line before returning to a
    // wide view. The same history and path checks apply to this move.
    const bool bQuietCover=Current.Kind==EKind::Micro && Current.bSingleSubject &&
        PassiveSeconds>=2.f && !A.Exposing() && !A.Throwing() &&
        Battle.View().Units.IsValidIndex(Current.Secondary) && Battle.View().Units[Current.Secondary].Active();
    const bool bReaction=bQuietCover || Current.Kind==EKind::OverShoulder ||
        (Current.Kind==EKind::Ordnance && !bSawRelease) ||
        (Now-ShotStarted<5. && Battle.View().Time-FMath::Max(A.LastShot,A.LastIncoming)<2.6f);
    if(!bReaction || Current.bOnSubject || A.Firing() ||
        !Battle.View().Units.IsValidIndex(Current.Secondary))return Best;
    const FVector Threat=Battle.View().Units[Current.Secondary].Foot;
    const FVector Lane=(Threat-A.Foot).GetSafeNormal2D();
    if(Lane.IsNearlyZero())return Best;
    const double Sign=FVector::DotProduct(Lane,Side)>0.?1.:-1.;
    const uint64 Key=MakeKey(EKind::Micro,A.Id,Current.Secondary,9);
    if(History.ContainsByPredicate([&](const FHistory& H){return H.Key==Key && Now-H.At<18.;}))return Best;
    // Give lateral cover more parallax and a deep lane a rising reveal.
    const double Across=FMath::Abs(FVector::DotProduct(Lane,Side));
    // A withdrawn launch often precedes a second attempt. Keep the
    // reaction short enough that the lens is ready when the tube comes up.
    const double Reach=Current.Kind==EKind::Ordnance?125.:FMath::Clamp(Depth*.43,135.,225.);
    for(double Span:{Reach,Reach*.77,Reach*.58})
    {
        const FVector Camera=Eye-Forward*Span+Side*(Sign*Span*(.17+.28*Across))+FVector(0,0,Span*(.55-.28*Across));
        const FVector Aim=Centre+Lane*FMath::Min(155.,Span*.72);
        const FRotator Look=(Aim-Camera).Rotation();
        auto Pose=From;
        Pose.EyeHeight+=Camera.Z-Eye.Z;
        Pose.Radius+=Span;
        Pose=PlaceLens(Pose,Camera,FVector(Look.Pitch,Look.Yaw,From.FOV));
        FCandidate Shot;
        Shot.Kind=EKind::Micro;
        Shot.Intent=EIntent::React;
        Shot.Primary=A.Id;
        Shot.Secondary=Current.Secondary;
        Shot.Focus=A.Foot;
        Shot.SecondaryFocus=Threat;
        Shot.bSingleSubject=Shot.bReveal=true;
        Shot.Score=84.f;
        Shot.Key=Key;
        Shot.Pose=Pose;
        Shot.Storey=Current.Storey;
        if(!ShotCompositionVisible(Controller,Battle,Shot,Pose) ||
           !SubjectVisible(Controller,Battle,Pose,A.Foot+FVector(0,0,A.HeadHeight())) ||
           !Readable(Shot))continue;
        return Shot;
    }
    return Best;
}


// Treatment is quieter than the evacuation. Move in only after the actual
// medic animation starts, and retain the view if the shelter obstructs the move.
FBattleDirector::FCandidate FBattleDirector::FindTreatment(const IDirectorCameraHost& Controller,
    const IDirectorObservation& Battle) const
{
    FCandidate Shot=Current;
    Shot.bValid=false;
    if(!Battle.View().Units.IsValidIndex(Current.Secondary))return Shot;
    const auto& Helper=Battle.View().Units[Current.Primary];
    const auto& Patient=Battle.View().Units[Current.Secondary];
    Shot.Focus=(Helper.Foot+Patient.Foot)*.5;
    Shot.SecondaryFocus=Patient.Foot;
    Shot.bUrgent=false;
    Shot.bReturn=false;
    Shot.bRecovery=false;
    Shot.bReveal=true;
    Shot.RevealDuration=1.38f;
    const auto From=CurrentPose(Controller);
    const FVector Eye=CameraLocation(From);
    const FVector Centre=Shot.Focus+FVector(0,0,66.);
    const FVector Lane=(Centre-Eye).GetSafeNormal();
    const FVector Side=FVector(-Lane.Y,Lane.X,0.).GetSafeNormal();
    FBattleDirector Probe=*this;
    Probe.StartPose=From;
    Probe.EntryVelocity=Velocity;
    Probe.EntryAcceleration=Acceleration;
    Probe.ExitVelocity={};
    Probe.TransitionDuration=Shot.RevealDuration;
    const double Advance=FMath::Min(194.,FVector::Distance(Centre,Eye)*.26);
    for(double Shift:{.42,-.42,0.})
    {
        const FVector Camera=Eye+Lane*Advance+Side*(Shift*Advance);
        const FRotator Look=(Centre-Camera).Rotation();
        auto Pose=From;
        Pose.EyeHeight=FMath::Max(From.EyeHeight+Camera.Z-Eye.Z,DirectorOrbit::Minimum);
        Pose.Radius=FMath::Max(From.Radius-Advance,Pose.EyeHeight+1.);
        Shot.Pose=PlaceLens(Pose,Camera,FVector(Look.Pitch,Look.Yaw,From.FOV));
        if(!ShotCompositionVisible(Controller,Battle,Shot,Shot.Pose) ||
           !SubjectVisible(Controller,Battle,Shot.Pose,Helper.Foot+FVector(0,0,Helper.HeadHeight()*.7)))continue;
        Probe.DesiredPose=Shot.Pose;
        Probe.Current=Shot;
        if(!Probe.TransitionReadable(Controller,Battle,Current))continue;
        Shot.bValid=true;
        break;
    }
    return Shot;
}
