#include "Snowford/SnowfordLens.h"

namespace SnowfordLens
{
void FTempo::Sample(double Signal,bool bAction,bool bMultiple)
{
    ++Tick;
    Raw=Signal;
    const double Old=Heat;
    Heat+=(Signal-Heat)*(1.-FMath::Exp(-.1/(Signal>Heat?.30:1.25)));
    Trend=(Heat-Old)*10.;
    const bool bNewBatch=bMultiple && !bBatch;
    bBatch=bMultiple;
    const int32 AgeTicks=Tick-Entered;
    EPhase Next=Phase;
    CrestCount=Phase!=EPhase::Crest && Phase!=EPhase::Settle && Heat>=.5 && bAction?CrestCount+1:0;
    if(Phase==EPhase::Crest)
    {
        ExitCount=Heat<.39?ExitCount+1:0;
        if(AgeTicks>=38 || (AgeTicks>=8 && ExitCount>=4))Next=EPhase::Settle;
    }
    else if(bNewBatch || CrestCount>=2)Next=EPhase::Crest;
    else if(Phase==EPhase::Settle)
    {
        if(AgeTicks>=24)Next=Heat>=.36?EPhase::Build:Heat>=.20?EPhase::Contest:EPhase::Quiet;
    }
    else
    {
        const auto Wanted=Heat>=.36 || (Phase==EPhase::Build && Heat>=.32)?EPhase::Build:
            Heat>=.20 || (Phase!=EPhase::Quiet && Heat>=.16)?EPhase::Contest:EPhase::Quiet;
        TransitionCount=Wanted==Phase?0:Wanted==Pending?TransitionCount+1:1;
        Pending=Wanted;
        if(TransitionCount>=(Wanted>Phase?3:6))Next=Wanted;
    }
    if(Next!=Phase)
    {
        Phase=Pending=Next;
        Entered=Tick;
        TransitionCount=CrestCount=ExitCount=0;
    }
}

void FTempo::Advance(double Time,TConstArrayView<FCombatWitness> Facts,bool bPreparing,bool bVerified)
{
    const int32 Last=FMath::FloorToInt(Time*10.+.0001);
    while(Tick<Last)
    {
        const double At=(Tick+1)*.1;
        uint32 Shooters=0,Fallen=0,Targets[FCombatRoster::Total]={};
        int32 Pairs=0,Hits=0;
        bool bPayload=false;
        for(const auto& Fact:Facts)
        {
            const double Age=At-Fact.At;
            if(Age<-.00001 || Age>=2.-.00001)continue;
            if(Fact.Kind==ECombatWitnessKind::Shot && FCombatWitness::Bit(Fact.Source) && FCombatWitness::Bit(Fact.Target) &&
                (!bVerified || Fact.VisualFire()))
            {
                const uint32 From=FCombatWitness::Bit(Fact.Source),To=FCombatWitness::Bit(Fact.Target);
                if(!(Targets[Fact.Source]&To) && (Targets[Fact.Target]&From))++Pairs;
                Targets[Fact.Source]|=To;
                Shooters|=From;
            }
            if(Fact.Kind==ECombatWitnessKind::Release && Age<1.2-.00001)bPayload=true;
            if(Fact.Kind==ECombatWitnessKind::Impact && Age<.8-.00001)bPayload=true;
            Hits+=FMath::CountBits(Fact.Affected);
            if(Age<1.6-.00001)Fallen|=Fact.Fallen;
        }
        const double Input=.34*FMath::Min(1.,FMath::CountBits(Shooters)/6.)+.18*FMath::Min(1.,Pairs/2.)+
            .20*FMath::Min(1.,Hits/3.)+.16*int32(bPayload)+.12*int32(Fallen!=0);
        Sample(Input,Pairs>0 || Hits>0 || Fallen!=0,FMath::CountBits(Fallen)>=2);
    }
    Forecast=FMath::Min(1.,Heat+FMath::Min(.25,.45*FMath::Max(0.,Trend)+.18*int32(bPreparing)));
}

void FEdit::Refill(double Step,double Forecast,bool bPreparing)
{
    Credit=FMath::Min(6.,Credit+.42*FMath::Clamp(Step,0.,.0834));
    Reserve=bPreparing || Forecast>=.48?2.:.6;
}

void FEdit::EndBurst(double Now)
{
    if(!BurstCuts)return;
    BurstCuts=0;
    NextBurst=Now+14.;
    ProtectedUntil=FMath::Max(ProtectedUntil,Last+2.4);
}

const TCHAR* FEdit::Veto(const FRequest& Request,double Now,const FTempo& Tempo,bool bMoving) const
{
    if(Request.bOverride || Request.bOpening || Request.Choice==EChoice::Hold)return nullptr;
    if(bMoving)return TEXT("moving");
    if(Request.Choice==EChoice::Cut && Count(Now)>=2)return TEXT("cut_cap");
    if(Request.Cost()>Credit+1.e-6)return TEXT("credit");
    if(!Request.bResult && !Request.bDue && !Request.bBurst && !Request.bFlight &&
       Credit-Request.Cost()<Reserve-1.e-6)return TEXT("reserve");
    if(Request.bFlight)return Now-Last<.8?TEXT("release_read"):nullptr;
    if(Now<ProtectedUntil || Now-Landed<Tempo.Times().Settle)return TEXT("settling");
    if(Request.Choice==EChoice::Move)return Read<.45?TEXT("read_anchor"):nullptr;
    if(Request.bBurst)
    {
        if(!BurstCuts)
        {
            if(Tempo.Phase!=EPhase::Crest || Now<NextBurst || Credit<2. || Count(Now)>0 || Read<1.35)
                return TEXT("burst_entry");
        }
        else if(BurstCuts>=2 || Now-BurstAt>3.8 || Now-Last<1.05)return TEXT("burst_gap");
        return nullptr;
    }
    return Read+.00001<(Request.bDue?1.25:Tempo.Times().Read)?TEXT("reading"):nullptr;
}

void FEdit::Commit(const FRequest& Request,double Now)
{
    Credit=FMath::Max(0.,Credit-Request.Cost());
    if(Request.Choice!=EChoice::Cut)return;
    ++Number;
    Read=0.;
    if(!Request.bOpening)
    {
        Recent.RemoveAll([Now](double Time){return Now-Time>=5.-1.e-5;});
        Recent.Add(Now);
        Last=Now;
    }
    if(Request.bBurst)
    {
        if(!BurstCuts)BurstAt=Now;
        if(++BurstCuts>=2)EndBurst(Now);
    }
    else EndBurst(Now);
    if(Request.bReset)ProtectedUntil=FMath::Max(ProtectedUntil,Now+2.6);
}

double MinimumTime(EMotion Move,double Metres,double Degrees)
{
    if(Move==EMotion::Hold)return 0.;
    const auto& Profile=Limits[int32(Move)];
    if(Metres>Profile.Travel+.00001 || Degrees>10.)return TNumericLimits<double>::Max();
    const auto Bound=[](double Amount,double Speed,double Accel,double Jerk)
    {
        return FMath::Max3(1.875*Amount/Speed,FMath::Sqrt(10.*FMath::Sqrt(3.)*Amount/(3.*Accel)),
            FMath::Pow(60.*Amount/Jerk,1./3.));
    };
    return FMath::Max3(Profile.Shortest,Bound(Metres,Profile.Speed,Profile.Accel,Profile.Jerk),
        Bound(Degrees,Profile.Turn,Profile.TurnAccel,Profile.TurnJerk));
}

FProjection Project(const FSnowfordDirectorPose& View,const FVector& Eye,const FVector& Point,double Aspect)
{
    const FVector Local=View.Look.UnrotateVector(Point-Eye);
    if(Local.X<=1.)return {};
    const double Width=2.*Local.X*FMath::Tan(FMath::DegreesToRadians(View.FOV*.5));
    return {.5+Local.Y/Width,.5-Local.Z*Aspect/Width,Local.X};
}

bool SeedLens(const FVector& Anchor,double Height,double Depth,double Bearing,double Fov,double Aspect,
    double Horizontal,double Vertical,FVector& Eye,FRotator& Look)
{
    if(Depth<=1. || Aspect<=0. || Fov<=0. || Fov>=179.)return false;
    const double Half=FMath::Tan(FMath::DegreesToRadians(.5*Fov));
    const double Side=(2.*Horizontal-1.)*Half,Up=(1.-2.*Vertical)*Half/Aspect;
    const double Sine=(Anchor.Z-Height)/(Depth*FMath::Sqrt(1.+Up*Up));
    if(FMath::Abs(Sine)>1.)return false;
    const double Pitch=FMath::Asin(Sine)-FMath::Atan(Up);
    const double Forward=FMath::Cos(Pitch)-Up*FMath::Sin(Pitch);
    if(Forward<=0. || FMath::Abs(Pitch)>=HALF_PI)return false;
    const double Yaw=Bearing-FMath::RadiansToDegrees(FMath::Atan2(Side,Forward));
    Look=FRotator(FMath::RadiansToDegrees(Pitch),FRotator::NormalizeAxis(Yaw),0.);
    Eye=Anchor-Look.RotateVector(FVector(1.,Side,Up))*Depth;
    return !Eye.ContainsNaN() && !Look.ContainsNaN();
}
}
