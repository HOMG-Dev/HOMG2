#include "Director/Battlefield.h"

namespace BattleCinema
{
namespace
{
double Kernel(double Distance,double Scale)
{
    return 1./(1.+FMath::Square(Distance/Scale));
}

double NearPoint(const FVector& A,const FVector& B,double Spread)
{
    return Kernel(FVector::Dist2D(A,B),Spread);
}

double Interest(const FCombatFighter& Watcher,const FCombatFighter& Other,float Time)
{
    const double Known=Watcher.Seen.Enemy==Other.Id?
        FMath::Exp(-FMath::Max(0.,double(Time-Watcher.Seen.Stamp))*.38):0.;
    const double Attention=Watcher.Target==Other.Id?.72:0.;
    const double Approach=Watcher.HasRoute()?NearPoint(Watcher.FinalGoal,Other.Foot,1850.):0.;
    return .7*FMath::Max(Known,Attention)+.3*Approach;
}

FVector Horizontal(const FVector& V)
{
    return FVector(V.X,V.Y,0.);
}
}

void FField::Sample(const IDirectorObservation& Scene,double Dt)
{
    const auto& World=Scene.View();
    Formation={};
    People.SetNum(World.Units.Num());
    FBox Bounds(ForceInit);
    const double Blend=bInitialised?1.-FMath::Exp(-Dt*4.6):1.;
    for(const auto& Unit:World.Units)
    {
        if(!People.IsValidIndex(Unit.Id))continue;
        auto& P=People[Unit.Id];
        const bool bAlive=Unit.Active();
        const double SinceFall=FMath::Max(0.,double(World.Time-Unit.DownAt));
        P.Presence=bAlive?1.:FMath::Exp(-SinceFall*.35);
        P.Point=Scene.Body(Unit);
        P.Velocity=FMath::Lerp(P.Velocity,Horizontal(Unit.Move).GetClampedToMaxSize(700.),Blend);
        if(bAlive)P.Forward=FMath::Lerp(P.Forward,Scene.Facing(Unit),Blend).GetSafeNormal2D();
        P.bInside=Scene.Indoors(Unit.Foot);
        const double Fire=FMath::Exp(-.43*FMath::Max(0.,double(World.Time-Unit.LastIncoming)));
        const double Danger=FMath::Clamp(Unit.Suppression*.01,0.,1.);
        P.Incoming=FMath::Lerp(P.Incoming,Fire*.7+Danger*.3,Blend);
        if(bAlive)
        {
            ++Formation.Count[Unit.Team];
            Formation.Team[Unit.Team]+=P.Point;
        }
        // A fresh casualty stays part of the geography, even at the instant
        // the last opponent goes down and the combat clock stops.
        if(bAlive || P.Presence>.18)
        {
            Formation.VisibleSet.Add(Unit.Id);
            Bounds+=P.Point;
        }
    }
    for(int32 Team=0;Team<2;++Team)
        if(Formation.Count[Team])Formation.Team[Team]/=double(Formation.Count[Team]);
    if(Bounds.IsValid)
    {
        Formation.Centre=Bounds.GetCenter();
        Formation.Spread=Bounds.GetSize().Size2D();
    }
    else Formation.Centre=(World.Zones[0].Center+World.Zones[1].Center)*.5;
    bInitialised=true;
}

FFront FField::ReadFront(const FCombatWorldState& World,int32 Blue,int32 Red) const
{
    FFront Result;
    const int32 Ids[2]={Blue,Red};
    const auto& A=People[Blue];
    const auto& B=People[Red];
    const double Distance=FVector::Dist2D(A.Point,B.Point);
    const auto Axis=(B.Point-A.Point).GetSafeNormal2D();
    const auto DeltaV=B.Velocity-A.Velocity;
    const double Future=FVector::Dist2D(A.Point,B.Point+DeltaV*3.4);
    Result.Closing=FMath::Clamp((Distance-Future)/1850.,-1.,1.);
    const double Proximity=.62*Kernel(Future,4600.)+.38*Kernel(Future,2050.);
    const double Mutual=FMath::Sqrt(Interest(World.Units[Blue],World.Units[Red],World.Time)*
        Interest(World.Units[Red],World.Units[Blue],World.Time));
    const double LocalWidth=FMath::Clamp(.29*Distance,950.,2450.);
    double Facing=0.;
    for(int32 Side=0;Side<2;++Side)
    {
        const int32 Id=Ids[Side];
        const auto& P=People[Id];
        const auto& Unit=World.Units[Id];
        const auto& Enemy=World.Units[Ids[1-Side]];
        const auto Toward=Side==0?Axis:-Axis;
        FBank& Bank=Result.Side[Side];
        Bank.Core=Id;
        Bank.Members.Add(Id);
        Bank.bStanding=Unit.Active();
        Bank.Facing=P.Forward;
        Bank.Pressure=.58*Interest(Enemy,Unit,World.Time)+.42*P.Incoming;
        Facing+=FMath::Max(0.,P.Forward.Dot(Toward))*.5;
        // Gather the neighbourhood around each end, not everyone between
        // the two. Distant crossfire should never centre a portrait on a void.
        FVector Offset=FVector::ZeroVector;
        FVector Motion=P.Velocity*2.6;
        for(const auto& Neighbour:World.Units)
        {
            if(Neighbour.Team!=Side || Neighbour.Id==Id)continue;
            const auto& N=People[Neighbour.Id];
            const double Gap=FVector::Dist2D(P.Point,N.Point);
            if(Gap>=LocalWidth || N.Presence<.12)continue;
            const double W=FMath::Square(1.-FMath::Square(Gap/LocalWidth))*N.Presence;
            Bank.Members.Add(Neighbour.Id);
            Bank.Support+=W;
            Bank.Span+=W*Gap;
            Offset+=(N.Point-P.Point)*W;
            Motion+=N.Velocity*W;
        }
        Bank.Velocity=Motion/(2.6+Bank.Support);
        Bank.Span/=(Bank.Support+.38);
        Bank.Point=P.Point+Offset/(3.4+Bank.Support)+Bank.Velocity*.72;
    }
    const auto& Left=Result.Side[0];
    const auto& Right=Result.Side[1];
    const double Support=FMath::Min(1.,FMath::Sqrt((1.+Left.Support)*(1.+Right.Support))*.31);
    const double Movement=FMath::Min(1.,(Left.Velocity.Size()+Right.Velocity.Size())/740.);
    const double Pressure=(Left.Pressure+Right.Pressure)*.5;
    Result.Contact=FMath::Clamp(.37*Proximity+.22*Facing+.22*Mutual+.29*Pressure,0.,1.);
    Result.Strength=.62*Proximity+.15*Result.Closing+.26*Result.Contact+.16*Support+
        .13*Movement+.08*Facing+.10*Kernel(Distance,15000.);
    return Result;
}

bool FField::Choose(const IDirectorObservation& Scene,double Time)
{
    const auto& World=Scene.View();
    TArray<FFront,TInlineAllocator<FCombatRoster::SquadSize*FCombatRoster::SquadSize>> Candidates;
    for(const auto& Blue:World.Units)
    {
        if(Blue.Team!=0 || !Blue.Active())continue;
        for(const auto& Red:World.Units)
        {
            if(Red.Team!=1 || !Red.Active())continue;
            FFront Trial=ReadFront(World,Blue.Id,Red.Id);
            for(const auto& Visit:Previous)
            {
                const double SameGround=NearPoint(Visit.Centre,Trial.Centre(),2350.);
                const double SameBanks=NearPoint(Visit.End[0],Trial.Side[0].Point,1700.)+
                    NearPoint(Visit.End[1],Trial.Side[1].Point,1700.);
                const double Familiar=.14*SameGround+.095*SameBanks;
                Trial.Strength*=1.-Familiar*FMath::Exp((Visit.Time-Time)/25.);
            }
            Candidates.Add(Trial);
        }
    }
    if(Candidates.IsEmpty())return false;
    Candidates.Sort([](const FFront& A,const FFront& B){return A.Strength>B.Strength;});
    // Clear contact is valuable, but a pair approaching opposite corners of
    // a wall should be filmable before either soldier has a firing solution.
    double Best=-1.;
    for(int32 I=0;I<FMath::Min(6,Candidates.Num());++I)
    {
        FFront& Trial=Candidates[I];
        const auto& A=People[Trial.Side[0].Core];
        const auto& B=People[Trial.Side[1].Core];
        const auto Up=FVector(0.,0.,27.);
        const double Line=Scene.Transmission(A.Point+Up,B.Point+Up);
        Trial.Strength*=.81+.19*Line;
        if(Trial.Strength>Best)
        {
            Best=Trial.Strength;
            Front=Trial;
        }
    }
    return true;
}

void FField::Follow(const IDirectorObservation& Scene,double Dt)
{
    if(!Front.Valid())return;
    const auto& World=Scene.View();
    // Ownership belongs to the ground. Let someone moving into the same
    // cover take over from a withdrawing or fallen neighbour, but never
    // import a louder engagement from the other end of town.
    int32 Ids[2]={Front.Side[0].Core,Front.Side[1].Core};
    for(int32 Side=0;Side<2;++Side)
    {
        const auto& Bank=Front.Side[Side];
        const auto& Owner=World.Units[Bank.Core];
        const auto& Other=World.Units[Front.Side[1-Side].Core];
        const double Radius=FMath::Clamp(Front.Separation()*.32,780.,1720.);
        const auto Score=[&](const FCombatFighter& Unit)
        {
            const auto& Person=People[Unit.Id];
            const auto Direction=(Other.Foot-Unit.Foot).GetSafeNormal2D();
            const double Holding=NearPoint(Person.Point+Person.Velocity*.85,Bank.Point,Radius*.78);
            const double Contact=Interest(Unit,Other,World.Time)+Interest(Other,Unit,World.Time);
            const double Heading=FMath::Max(0.,Person.Forward.Dot(Direction));
            return Holding*(.54+.2*Heading+.23*Contact+.17*Person.Incoming);
        };
        const double Recent=FMath::Max(0.,double(World.Time-Owner.DownAt));
        double Best=Owner.Active()?Score(Owner)+.29:1.7*FMath::Exp(-Recent*.52);
        for(const auto& Unit:World.Units)
        {
            if(!Unit.Active() || Unit.Team!=Side || Unit.Id==Bank.Core ||
                FVector::DistSquared2D(Unit.Foot,Bank.Point)>Radius*Radius)continue;
            const double Weight=Score(Unit);
            if(Weight>Best)
            {
                Best=Weight;
                Ids[Side]=Unit.Id;
            }
        }
    }
    const auto Current=ReadFront(World,Ids[0],Ids[1]);
    const double Blend=1.-FMath::Exp(-Dt*2.45);
    for(int32 Side=0;Side<2;++Side)
    {
        auto& Bank=Front.Side[Side];
        const auto Last=Bank;
        Bank=Current.Side[Side];
        Bank.Point=Last.Point+((Bank.Point-Last.Point)*Blend).GetClampedToMaxSize(760.*Dt);
        Bank.Span=FMath::Lerp(Last.Span,Bank.Span,Blend);
        Bank.Facing=FMath::Lerp(Last.Facing,Bank.Facing,Blend).GetSafeNormal2D();
        Bank.Pressure=FMath::Lerp(Last.Pressure,Bank.Pressure,Blend);
    }
    Front.Closing=FMath::Lerp(Front.Closing,Current.Closing,Blend);
    Front.Contact=FMath::Lerp(Front.Contact,Current.Contact,Blend);
    Front.Strength=FMath::Lerp(Front.Strength,Current.Strength,Blend);
}

int32 FField::ReceivingSide(double Time) const
{
    double Weight[2]={};
    for(int32 Side=0;Side<2;++Side)
    {
        const auto& Bank=Front.Side[Side];
        const auto Toward=(Front.Side[1-Side].Point-Bank.Point).GetSafeNormal2D();
        Weight[Side]=Bank.Pressure*.46+Bank.Facing.Dot(Toward)*.17+
            FMath::Min(1.,Bank.Support*.6)*.22+Bank.Velocity.Size()*.00048;
        for(const auto& Visit:Previous)
            if(Visit.NearSide==Side)
                Weight[Side]-=.42*FMath::Exp((Visit.Time-Time)/36.);
    }
    return Weight[0]>=Weight[1]?0:1;
}

void FField::Remember(double Time,int32 NearSide)
{
    if(!Front.Valid())return;
    for(int32 I=UE_ARRAY_COUNT(Previous)-1;I>0;--I)Previous[I]=Previous[I-1];
    Previous[0]={Front.Centre(),{Front.Side[0].Point,Front.Side[1].Point},Time,NearSide};
}
}
