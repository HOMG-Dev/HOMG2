#include "Combat/CombatBattle.h"

namespace Exposure
{
constexpr double Interval=30.;
constexpr double LandingClearance=745.;
constexpr double EyeHeight=147.;
constexpr double RunHeight=132.;

struct FSample
{
    FVector Point;
    float Distance;
    bool bRoad;
};

bool Between(const FCombatExposure& Ray,FVector Origin)
{
    const FVector Delta=Ray.Source-Ray.Point;
    const double Length=Delta.Size2D();
    if(Length<1.)return false;
    const double Lead=(Origin-Ray.Point).Dot(Delta.GetSafeNormal2D());
    return Lead>125. && Lead<Length-90.;
}
}

// Measure the runner's apparent width from this observer, not the fraction
// of the route in smoke. Each strip must independently lose line of sight.
int FCombatExposure::ScreenWidthPct(const FCombatWorldState& State,float Until,const FCombatCrossing* Lane) const
{
    if(State.Smoke.IsEmpty())return 0;
    const FVector Delta=Source-Point;
    const double Length=Delta.Size2D();
    if(Length<1.)return 0;
    const FVector Axis(Delta.X/Length,Delta.Y/Length,0.);
    const FVector Side(-Axis.Y,Axis.X,0.);
    constexpr double Radius=FCombatFighter::BodyRadius;
    constexpr int WidthSlices=10;
    float Loss[WidthSlices]={};
    int Covered=0;
    for(const FCombatSmoke& S:State.Smoke)
    {
        // Aim new throws well off the path, but allow a runner to skim
        // existing smoke. A canister on the track or behind us won't do.
        const FVector Offset=S.Origin-Point;
        const double Lead=Offset.Dot(Axis);
        if(Lead<=0. || Until-S.Born>=FCombatSmoke::Lifetime)continue;
        // The observer can stand in smoke. Crossing the plane of their
        // eyes by a centimetre doesn't erase the part in front of them.
        // Opacity clips each ray at the observer, never counting smoke beyond.
        const double Reach=S.Radius(State.Time);
        if(Lead>Length+Reach || FMath::Abs(Offset.Dot(Side))>Reach+Radius ||
            (Lane && Lane->Clearance(S.Origin)<Radius))continue;
        const bool Steady=Until==State.Time ||
            (State.Time-S.Born>=FCombatSmoke::FullRadiusAt && Until-S.Born<=FCombatSmoke::FadeAt);
        for(int I=0;I<WidthSlices;++I)
        {
            if(Loss[I]>=FCombatSmoke::BlockThreshold)continue;
            const FVector Strip=Point+Side*(Radius*((2.*I+1.)/WidthSlices-1.));
            float Opacity=S.Opacity(Strip,Source,State.Time);
            if(Opacity<=0.f)continue;
            // Use each cloud's weakest opacity through passage. A fading
            // cloud cannot borrow a strip from a still-forming one.
            if(!Steady)Opacity=FMath::Min(Opacity,S.Opacity(Strip,Source,Until));
            Loss[I]+=(1.f-Loss[I])*Opacity;
            if(Loss[I]>=FCombatSmoke::BlockThreshold)++Covered;
        }
        if(Covered==WidthSlices)return 100;
    }
    return Covered*100/WidthSlices;
}

double FCombatCrossing::Clearance(FVector Point) const
{
    double D=MAX_dbl;
    FVector Prev=Start;
    for(FVector P:Route)
    {
        P.Z=Prev.Z=Point.Z;
        D=FMath::Min(D,FMath::PointDistToSegmentSquared(Point,Prev,P));
        Prev=P;
    }
    return FMath::Sqrt(D);
}

bool FCombatCrossing::ScreensLine(FVector Origin,const FCombatExposure& Ray) const
{
    return Exposure::Between(Ray,Origin) && Clearance(Origin)>=Exposure::LandingClearance &&
        FCombatSmoke{Origin,0.f}.Opacity(Ray.Point,Ray.Source,2.55f)>=FCombatSmoke::BlockThreshold;
}

bool ACombatBattleSimulation::ValidScreenLanding(const FCombatFighter& F,FVector Point) const
{
    const auto& C=F.Crossing;
    return C.bWaiting && FVector::DistSquared2D(Point,C.Screen)<FMath::Square(230.) &&
        C.Rays.ContainsByPredicate([&](const auto& Ray){return C.ScreensLine(Point,Ray);});
}

// Survey the entire walking polyline before leaving shelter. Geometry is
// tested without smoke here so a fading cloud cannot erase a threat.
void ACombatBattleSimulation::SurveyExposure(FCombatFighter& F)
{
    using namespace Exposure;
    const auto& Map=RoutesRef();
    const auto& Rules=State.Rules.Decisions;
    const auto& Q=State.Squads[F.Squad];
    auto& C=F.Crossing;
    auto Previous=MoveTemp(C.Threats);
    const bool Reuse=C.Revision==State.Tactics.Revision;
    const bool Forecast=C.bForecast;
    C.Revision=State.Tactics.Revision; C.ReviewAt=State.Time+.47f;
    auto Add=[&](FVector Foot,double Height=EyeHeight)
    {
        const FVector Eye=Foot+FVector(0,0,Height);
        if(!C.Threats.ContainsByPredicate([&](const FVector& P){return FVector::DistSquared(P,Eye)<FMath::Square(75.);}))
            C.Threats.Add(Eye);
    };
    auto Known=[&](const FCombatContact& Report)
    {
        return Report.bVisual && State.Time-Report.Stamp<=Rules.MemorySeconds;
    };
    if(Known(F.Seen))Add(F.Seen.Last);
    for(const auto& Track:F.Mind.Tracks)
        if(State.Time>=Track.ReadyAt && Known(Track.Report))Add(Track.Report.Last);
    if(Known(F.Assignment.Focus))Add(F.Assignment.Focus.Last);
    for(const auto& V:Q.VehicleContacts)if(Known(V))Add(V.Last,205.);
    if(C.bPickup && State.Units.IsValidIndex(Q.Casualty) &&
        State.Time-State.Units[Q.Casualty].DownAt<Rules.MemorySeconds)Add(Q.Evac.Threat);
    // No omniscient access to enemy actors. Absent reports, look toward
    // the opposing deployment axis for an open approach, never a target.
    C.bForecast=C.Threats.IsEmpty();
    if(C.bForecast)
    {
        const FVector Ahead=State.Layout.Forward(F.Team);
        Add(Map.Ground((C.Start+C.Exit)*.5+Ahead*(2450.+C.Length*.55)));
    }
    if(Reuse && Forecast==C.bForecast && Previous==C.Threats)return;
    C.Rays.Reset();
    TArray<FSample,TInlineAllocator<64>> Samples;
    float Along=0.f;
    FVector Prev=C.Start;
    for(const FVector& P:C.Route)
    {
        const double D=FVector::Dist2D(Prev,P);
        const int N=FMath::Max(1,FMath::CeilToInt(D/Interval));
        for(int I=Samples.IsEmpty()?0:1;I<=N;++I)
        {
            const auto Foot=Map.Ground(FMath::Lerp(Prev,P,double(I)/N));
            Samples.Add({Foot+FVector(0,0,RunHeight),Along+float(D*I/N),Map.Road(Foot)});
        }
        Along+=float(D); Prev=P;
    }
    int Group=0;
    for(FVector Eye:C.Threats)
    {
        int Start=-1;
        bool Street=false;
        for(int I=0;I<=Samples.Num();++I)
        {
            if(I<Samples.Num() && Map.Sees(Samples[I].Point,Eye))
            {
                if(Start<0)Start=I;
                Street|=Samples[I].bRoad;
                continue;
            }
            if(Start<0)continue;
            const double Visible=Samples[I-1].Distance-Samples[Start].Distance+Interval;
            if(Street || Visible>=(C.bForecast?Rules.OpenGroundCm:Rules.ExposedRunCm) ||
               (C.bPickup && I==Samples.Num() && !C.bForecast))
            {
                // Include both sides of an occlusion transition. A few cm
                // past a corner may already have an unbroken line of sight.
                for(int J=FMath::Max(0,Start-1);J<FMath::Min(I+1,Samples.Num());++J)
                    C.Rays.Add({Samples[J].Point,Eye,Samples[J].Distance,Group});
                ++Group;
            }
            Start=-1; Street=false;
        }
    }
}

// Place a screen *between* a visible stretch and its observer. Optimise
// the number of unblocked rays from every sector, including bends. A route
// parallel to the enemy bearing can use a point beyond the far shelter.
bool ACombatBattleSimulation::CrossingProtected(const FCombatFighter& F,FVector& Gap,int* MinWidthPct) const
{
    using namespace Exposure;
    const auto& C=F.Crossing;
    const double Slowest=F.BoundSpeed(State.Rules,0.);
    constexpr int RequiredWidthPct=FCombatExposure::RequiredWidthPct;
    TArray<int32,TInlineAllocator<64>> Missing;
    int Worst=100;
    // A hand throw needs a wind-up, fuse and bloom. A depot shot also
    // needs time in flight. Plan the next cloud for that handover, but
    // authorise departure only from the smoke actually present right now.
    constexpr float HandoverSeconds=5.6f;
    for(int I=0;I<C.Rays.Num();++I)
    {
        const auto& Ray=C.Rays[I];
        const double ETA=C.bPickup?C.Length/Slowest+(C.Length-Ray.Distance+130.)/(.75*State.Rules.DragSpeed):
            Ray.Distance/Slowest;
        // Keep a time margin for movement between adjacent samples.
        const float Until=State.Time+float(ETA)+.46f;
        const int Width=Ray.ScreenWidthPct(State,Until,&C);
        Worst=FMath::Min(Worst,Width);
        if(Width>=RequiredWidthPct && Ray.ScreenWidthPct(State,Until+HandoverSeconds,&C)>=RequiredWidthPct)continue;
        Missing.Add(I);
    }
    if(MinWidthPct)*MinWidthPct=C.Rays.IsEmpty()?0:Worst;
    if(Worst>=RequiredWidthPct)return true;
    Gap=C.Start; // No valid off-route solution yet.
    const auto& First=C.Rays[Missing[0]];
    int N=1;
    while(N<Missing.Num() && C.Rays[Missing[N]].Group==First.Group)++N;
    double Best=MAX_dbl;
    auto Consider=[&](FVector Raw,double Offset)
    {
        const double Away=C.Clearance(Raw);
        if(Away<LandingClearance+65.)return;
        const FVector Ground=RoutesRef().Ground(Raw);
        if(RoutesRef().IsIndoor(Ground))return;
        const FCombatSmoke Trial{Ground,0.f};
        auto Covers=[&](const FCombatExposure& R)
        {
            return Between(R,Ground) && Trial.Opacity(R.Point,R.Source,2.55f)>=FCombatSmoke::BlockThreshold+.16f;
        };
        if(!Covers(First))return;
        int Count=0,Early=0;
        for(int Id:Missing)
        {
            const auto& R=C.Rays[Id];
            if(!Covers(R))continue;
            ++Count;
            Early+=Trial.Opacity(R.Point,R.Source,1.65f)>=FCombatSmoke::BlockThreshold+.16f;
        }
        // A second throw needs time to land and bloom. Prefer a single
        // cloud that spans the whole run, including both ends of a bend.
        double Cost=(Missing.Num()-Count)*350.+(Count-Early)*28.+FMath::Abs(Away-1170.)*.26+
            FVector::Dist2D(F.Foot,Ground)*.12+FMath::Abs(Offset)*.15;
        if(Count==Missing.Num())Cost-=1800.;
        if(C.Attempt && FVector::Dist2D(Ground,C.Screen)<340.)Cost+=2400.;
        if(Cost<Best){Gap=Ground;Best=Cost;}
    };
    // The middle of the path need not be the middle of its apparent
    // width from the observer. Also sample the bisector of the outer rays.
    if(N>1)
    {
        const FVector Start=(First.Point-First.Source).GetSafeNormal2D();
        double Left=0.,Right=0.;
        for(int K=1;K<N;++K)
        {
            const FVector V=(C.Rays[Missing[K]].Point-First.Source).GetSafeNormal2D();
            const double Angle=FMath::Atan2(Start.X*V.Y-Start.Y*V.X,Start.Dot(V));
            Left=FMath::Min(Left,Angle);
            Right=FMath::Max(Right,Angle);
        }
        const FVector Mid=Start.RotateAngleAxis(FMath::RadiansToDegrees((Left+Right)*.5),FVector::UpVector);
        for(double D:{820.,1250.,1650.,2150.,2700.})Consider(First.Source+Mid*D,0.);
    }
    for(int K:{N/2,N/3,0})
    {
        const auto& Ray=C.Rays[Missing[K]];
        const FVector Axis=(Ray.Source-Ray.Point).GetSafeNormal2D();
        const double Range=FVector::Dist2D(Ray.Source,Ray.Point);
        const FVector Side(-Axis.Y,Axis.X,0.);
        for(double Depth:{1250.,940.,1690.,2220.,2840.,Range*.64,Range*.84})
        {
            if(Depth>=Range-110.)continue;
            for(double Offset:{0.,-290.,290.})Consider(Ray.Point+Axis*Depth+Side*Offset,Offset);
        }
    }
    return false;
}

// Independently measure the real step. The old road counter alone missed
// open fields, shoulders and fire outside a reserved position.
void ACombatBattleSimulation::AuditRoadStep(const FCombatFighter& F)
{
    const bool Still=FVector::DistSquared2D(F.Foot,F.PreviousFoot)<.0001;
    const bool Fighting=F.Firing() || F.Throwing() || F.Action==ECombatAction::Aim ||
        F.Action==ECombatAction::Reload || F.Action==ECombatAction::Bandage || F.Action==ECombatAction::Aid;
    bool Blocked=true,Visible=false;
    const auto& C=F.Crossing;
    if(C.bRunning)
    {
        ++RoadAudit.OpenSteps;
        RoadAudit.OpenStops+=Still || Fighting;
        int Worst=100;
        FVector Observer=FVector::ZeroVector;
        for(const auto& Sample:C.Rays)
        {
            if(FMath::Abs(Sample.Distance-C.Travelled)>Exposure::Interval*.55)continue;
            auto Ray=Sample;
            Ray.Point=F.Foot+FVector(0,0,Exposure::RunHeight);
            if(!RoutesRef().Sees(Ray.Point,Ray.Source))continue;
            Visible=true;
            const int Width=Ray.ScreenWidthPct(State,State.Time,&C);
            if(Width<Worst){Worst=Width;Observer=Ray.Source;}
            if(Width<FCombatExposure::RequiredWidthPct){Blocked=false;break;}
        }
        RoadAudit.ScreenSteps+=Visible;
        if(Blocked && Worst<100)
        {
            ++RoadAudit.EdgeSteps;
            if(bTrace)UE_LOG(LogCombat,Display,TEXT("exposure_edge %.3f %d at=%.2f,%.2f observer=%.2f,%.2f width_pct=%d"),
                State.Time,F.Id,F.Foot.X*.01,F.Foot.Y*.01,Observer.X*.01,Observer.Y*.01,Worst);
        }
        RoadAudit.Missing+=!Blocked;
        RoadAudit.Recoveries+=C.bRecovery;
        if((!Blocked || Still || Fighting) && RoadAudit.Missing+RoadAudit.OpenStops<=8)
            UE_LOG(LogCombat,Display,TEXT("exposure_violation %.3f %d at=%.2f,%.2f recovery=%d still=%d blocked=%d width_pct=%d observer=%.2f,%.2f"),
                State.Time,F.Id,F.Foot.X*.01,F.Foot.Y*.01,C.bRecovery,Still,Blocked,Worst,Observer.X*.01,Observer.Y*.01);
    }
    if(!RoutesRef().Road(F.Foot))return;
    ++RoadAudit.Steps;
    RoadAudit.Entries+=!RoutesRef().Road(F.PreviousFoot);
    RoadAudit.Stops+=Still;
    RoadAudit.Shots+=Fighting;
    RoadAudit.Clear+=!Blocked;
}
