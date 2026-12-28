#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"
#include "Combat/CombatBlastVolume.h"
#include "Combat/CombatEffectsComponent.h"

namespace SnowfordLens
{
double FStagePlume::OpticalDepth(TConstArrayView<FCombatBlastPuff> Puffs,
    const FVector& From,const FVector& To,bool bLensOnly)
{
    const FVector Ray=To-From;
    const double Length=Ray.Size();
    const FVector Direction=Ray.GetSafeNormal();
    const FVector FlatRay=Direction*FVector(1.,1.,1.69);
    const double Stretch=FlatRay.Size();
    const FVector FlatDir=FlatRay.GetSafeNormal();
    double Depth=0.;
    for(const auto& Puff:Puffs)
    {
        const double Radius=Puff.Radius;
        const bool bDust=Puff.bDust;
        const double Mass=Puff.Extinction;
        auto Offset=(From-FVector(Puff.Centre))/Radius;
        if(bDust)Offset.Z*=1.69;
        if(bLensOnly)
        {
            const double Weight=FMath::Max(0.,1.-Offset.SizeSquared());
            Depth+=Mass*Radius*Weight*Weight*.65;
            continue;
        }
        const auto& Axis=bDust?FlatDir:Direction;
        const double Along=-FVector::DotProduct(Offset,Axis);
        const double Peak=1.-(Offset+Along*Axis).SizeSquared();
        if(Peak<=0.)continue;
        const double Size=Radius/(bDust?FMath::Max(Stretch,1.):1.);
        const double Half=FMath::Sqrt(Peak);
        const double First=FMath::Max(-Half,-Along);
        const double Last=FMath::Min(Half,Length/Size-Along);
        if(First>=Last)continue;
        const auto Primitive=[Peak](double Param)
        {
            const double Squared=Param*Param;
            return Param*(Peak*Peak+Squared*(Squared*.2-Peak*(2./3.)));
        };
        Depth+=Mass*Size*(Primitive(Last)-Primitive(First));
    }
    return FMath::Max(0.,Depth);
}

double FStagePlume::Transmission(const FVector& Origin,const FVector& Point,double Lead,bool bLensOnly) const
{
    const float Clock=Age+float(Lead);
    if(!Volume || Clock<0.f || Clock>=Volume->GetLifetime())return 1.;
    if(FMath::PointDistToSegmentSquared(Blast->Origin,Origin,Point)>FMath::Square(2400.))return 1.;
    const double Scale=Blast->Kind==ECombatPayload::RPG?1.:.58;
    if(Clock<.31f && FMath::PointDistToSegmentSquared(Blast->Origin+FVector(0,0,85.*Scale),
        Origin,Point)<FMath::Square(210.*Scale))return 0.;
    const FVector From=(Origin-Blast->Origin)*.01,To=(Point-Blast->Origin)*.01;
    const double Plate=bLensOnly?0.:Volume->PlateOpacity(Clock,From,To);
    if(Plate>=1.)return 0.;
    const int32 Slot=FMath::RoundToInt(Lead*10.);
    auto* Puffs=Samples.Find(Slot);
    if(!Puffs)
    {
        Puffs=&Samples.Add(Slot);
        Volume->SampleSmoke(Age+Slot*.1f,*Puffs);
    }
    return (1.-Plate)*FMath::Exp(-OpticalDepth(*Puffs,From,To,bLensOnly));
}

void FStudio::GatherPlumes(FFrame& Frame)
{
    const auto* Effects=Frame.Battle.PresentationEffects();
    if(!Effects || !Effects->UsesBlastSheets())return;
    Frame.bParticles=true;
    for(const auto& Blast:Frame.Battle.Blasts)
    {
        const float Age=Frame.Battle.EffectsTime()-Blast.Born;
        if(Age<0.f || Blast.Kind==ECombatPayload::Smoke)continue;
        // A burst outside the display budget cannot mask the view.
        const auto* Volume=Effects->FindActiveBlast(Blast);
        if(!Volume || Age>=Volume->GetLifetime())continue;
        auto& Plume=Frame.Plumes.AddDefaulted_GetRef();
        Plume.Blast=&Blast;
        Plume.Volume=Volume;
        Plume.Age=Age;
        Plume.Key=FDirector::OrdnanceKey(Blast.Owner,Blast.Kind,Blast.StoryStamp);
    }
}

double FStudio::BlastLight(const FFrame& Frame,const FVector& Origin,const FVector& Point,
    double Lead,uint64 IgnoreBurst,bool bLensOnly)
{
    const auto& Battle=Frame.Battle;
    if(!Frame.bParticles)
    {
        if(!bLensOnly)return FDirector::DebrisBlocks(Battle,Origin,Point,IgnoreBurst,float(Lead))?0.:1.;
        for(const auto& Blast:Battle.Blasts)
            if(FDirector::PlumeBlocks(Blast,Battle.EffectsTime()+float(Lead)-Blast.Born,Battle.Wind,
                Origin,Point,IgnoreBurst,true))return 0.;
        return 1.;
    }
    double Light=1.;
    for(const auto& Plume:Frame.Plumes)
    {
        if(IgnoreBurst && IgnoreBurst==Plume.Key)continue;
        Light*=Plume.Transmission(Origin,Point,Lead,bLensOnly);
        if(Light==0.)break;
    }
    return Light;
}
}
