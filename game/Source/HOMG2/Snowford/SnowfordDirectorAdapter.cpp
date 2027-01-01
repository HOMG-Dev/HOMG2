#include "Snowford/SnowfordDirectorAdapter.h"
#include "Snowford/SnowfordMode.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Combat/CombatBattle.h"
#include "Combat/CombatBlastVolume.h"
#include "Combat/CombatEffectsComponent.h"
#include "Engine/World.h"
#include "CollisionShape.h"

namespace
{
// Integrate only the segment in front of the subject. Three-point Gaussian
// quadrature integrates the quartic puff profile exactly, including dust.
double SmokeDepth(const FCombatBlastPuff& Puff,FVector From,FVector To)
{
    if(Puff.Radius<=0.f || Puff.Extinction<=0.f)return 0.;
    const FVector Flatten(1.,1.,Puff.bDust?1.69:1.);
    const FVector Start=(From-FVector(Puff.Centre))*Flatten;
    const FVector Ray=(To-From)*Flatten;
    const double R2=FMath::Square(double(Puff.Radius));
    const auto Density=[&](double T)
    {
        return FMath::Square(FMath::Max(0.,1.-(Start+T*Ray).SizeSquared()/R2));
    };
    if(Ray.IsNearlyZero())return Density(0.)*Puff.Radius*Puff.Extinction;
    const double Peak=-Ray.Dot(Start)/Ray.SizeSquared();
    const double H2=(R2-(Start+Peak*Ray).SizeSquared())/Ray.SizeSquared();
    if(H2<=0.)return 0.;
    const double H=FMath::Sqrt(H2);
    const double Enter=FMath::Max(0.,Peak-H),Exit=FMath::Min(1.,Peak+H);
    if(Exit<=Enter)return 0.;
    const double Mid=(Enter+Exit)*.5,Offset=(Exit-Enter)*.3872983346207417;
    const double Mean=(5.*Density(Mid-Offset)+8.*Density(Mid)+5.*Density(Mid+Offset))/18.;
    return Mean*(Exit-Enter)*(To-From).Size()*Puff.Extinction;
}

double WakeLight(const FCombatWorldState& World,FVector Eye,FVector Point)
{
    double Light=1.;
    const double Now=World.Time+World.Aftermath;
    for(const auto& Wake:World.RocketWake)
    {
        const auto Drifting=[&](FVector P,double Stamp)
        {
            const double Age=FMath::Max(0.,Now-Stamp);
            return P+World.Wind*(Age*.43)+FVector(0,0,Age*28.);
        };
        const FVector Start=Drifting(Wake.A,Wake.Born),End=Drifting(Wake.B,Wake.Until);
        FVector Closest,Trail;
        FMath::SegmentDistToSegmentSafe(Eye,Point,Start,End,Closest,Trail);
        const double T=FVector::Dist(Trail,Start)/FMath::Max(1.,FVector::Dist(Start,End));
        const double Age=FMath::Max(0.,Now-FMath::Lerp(double(Wake.Born),double(Wake.Until),T));
        const double Width=Wake.bExhaust?142.+Age*46.:72.+Age*91.;
        const double Fade=1.-FMath::SmoothStep(.25,Wake.bExhaust?2.8:double(FCombatWake::Lifetime),Age);
        Light*=1.-.73*Fade*FMath::Max(0.,1.-FVector::DistSquared(Closest,Trail)/(Width*Width));
    }
    return Light;
}
}

FSnowfordBlastView::FSnowfordBlastView(const FCombatBlast& Blast,const UCombatBlastVolume& Source,float Age)
    :Volume(Source),Origin(Blast.Origin),Clock(Age)
{
    if(Clock>=0.f && Clock<Volume.GetLifetime())Volume.SampleSmoke(Clock,Smoke);
}

double FSnowfordBlastView::Transmission(FVector From,FVector To) const
{
    if(Clock<0.f || Clock>=Volume.GetLifetime() ||
        FMath::PointDistToSegmentSquared(Origin,From,To)>FMath::Square(2800.))return 1.;
    const auto A=(From-Origin)*.01,B=(To-Origin)*.01;
    const double Plate=Volume.PlateOpacity(Clock,A,B);
    double Depth=0.;
    for(const auto& Puff:Smoke)Depth+=SmokeDepth(Puff,A,B);
    return (1.-Plate)*FMath::Exp(-Depth);
}

FSnowfordObservation::FSnowfordObservation(const ACombatBattleSimulation& InBattle)
    :Battle(InBattle),Routes(Battle.SpectatorRoutes()){}

const FCombatWorldState& FSnowfordObservation::View() const {return Battle.View();}

FVector FSnowfordObservation::Facing(const FCombatFighter& Unit) const
{
    if(Battle.Figures.IsValidIndex(Unit.Id))
        if(const auto* Figure=Battle.Figures[Unit.Id].Get())return Figure->GetActorForwardVector().GetSafeNormal2D();
    return (Unit.AimPoint-Unit.Foot).GetSafeNormal2D();
}

FVector FSnowfordObservation::Body(const FCombatFighter& Unit) const
{
    if(!Unit.Active() && Battle.Figures.IsValidIndex(Unit.Id))
        if(const auto* Figure=Battle.Figures[Unit.Id].Get();Figure && Figure->IsRagdoll())
        {
            const FVector Body=Figure->DragAnchor();
            if(!Body.ContainsNaN() && FVector::DistSquared(Body,Unit.Foot)<FMath::Square(500.))return Body;
        }
    return Unit.Foot+FVector(0.,0.,Unit.Active()?Unit.HeadHeight()*.67:38.);
}

bool FSnowfordObservation::Indoors(FVector Point) const
{
    return Routes && Routes->IsIndoor(Point);
}

bool FSnowfordObservation::ClearTravel(FVector From,FVector To) const
{
    if(!Routes || !Routes->World)return false;
    const auto Sphere=FCollisionShape::MakeSphere(32.f);
    if(From.Equals(To,.001))
        return !Routes->World->OverlapBlockingTestByChannel(To,FQuat::Identity,ECC_Visibility,Sphere,Routes->Geometry);
    return !Routes->World->SweepTestByChannel(From,To,FQuat::Identity,ECC_Visibility,Sphere,Routes->Geometry);
}

double FSnowfordObservation::Transmission(FVector Eye,FVector Point) const
{
    if(!Routes || !Routes->Sees(Eye,Point))return 0.;
    const auto& World=View();
    if(!bSampled)
    {
        bSampled=true;
        if(const auto* Effects=Battle.PresentationEffects())
            for(const auto& Hit:World.Blasts)
                if(const auto* Volume=Effects->FindActiveBlast(Hit))
                    Blasts.Emplace(Hit,*Volume,World.Time+World.Aftermath-Hit.Born);
    }
    double Light=(1.-Battle.Obscuration(Eye,Point))*WakeLight(World,Eye,Point);
    for(const auto& Blast:Blasts)Light*=Blast.Transmission(Eye,Point);
    return Light;
}

bool FSnowfordCameraHost::Paused() const {return !PC.GetWorld() || PC.GetWorld()->IsPaused();}

double FSnowfordCameraHost::Aspect() const
{
    int32 Width=0,Height=0;
    PC.GetViewportSize(Width,Height);
    return Width>0 && Height>0?double(Width)/Height:16./9.;
}

FBattleDirectorPose FSnowfordCameraHost::ReadPose() const
{
    return {PC.Pivot,PC.Look,PC.EyeHeight,PC.Radius,PC.Rig->GetCameraComponent()->FieldOfView};
}

void FSnowfordCameraHost::Apply(const FBattleDirectorPose& Pose,bool bCut)
{
    if(PC.Storey!=0)
    {
        PC.ShowStorey(0);
        PC.bHallOpen=false;
    }
    PC.ApplyDirectorPose(Pose,bCut);
}

#if WITH_EDITOR
uint64 FSnowfordCameraHost::RequestCapture(uint64 Frame,float Time,int32 Sequence)
{
    return PC.MotionCapture.Request(Frame,Time,Sequence);
}
#endif
