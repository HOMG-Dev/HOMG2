#include "Snowford/SnowfordPhotography.h"
#include "Combat/CombatBattle.h"
#include "Combat/CombatBlastVolume.h"
#include "Combat/CombatEffectsComponent.h"

namespace SnowfordLens
{
double FStagePlume::OpticalDepth(TConstArrayView<FVector4f> Puffs,double Soot,
    const FVector& From,const FVector& To,bool bLensOnly)
{
    const FVector Ray=To-From;
    const double Length=Ray.Size();
    const FVector Direction=Ray.GetSafeNormal();
    const FVector FlatRay=Direction*FVector(1.,1.,1.69);
    const double Stretch=FlatRay.Size();
    const FVector FlatDir=FlatRay.GetSafeNormal();
    double Depth=0.;
    for(int32 Index=0;Index+1<Puffs.Num();Index+=2)
    {
        const auto& Puff=Puffs[Index];
        const double Strength=Puffs[Index+1].W;
        if(Puff.W<=0.f || Strength==0.)continue;
        const double Radius=Puff.W;
        const bool bDust=Strength<0.;
        const double Mass=bDust?-Strength*1.42:Strength*2.85*Soot;
        auto Offset=(From-FVector(Puff.X,Puff.Y,Puff.Z))/Radius;
        if(bDust)Offset.Z*=1.69;
        if(bLensOnly)
        {
            const double Weight=FMath::Max(0.,1.-Offset.SizeSquared());
            Depth+=Mass*Weight*Weight*.65;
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
    if(Clock<0.f || Clock>=UCombatEffectsComponent::PlumeDuration)return 1.;
    if(FMath::PointDistToSegmentSquared(Blast->Origin,Origin,Point)>FMath::Square(2400.))return 1.;
    const double Scale=Blast->Kind==ECombatPayload::RPG?1.:.58;
    if(Clock<.31f && FMath::PointDistToSegmentSquared(Blast->Origin+FVector(0,0,85.*Scale),
        Origin,Point)<FMath::Square(210.*Scale))return 0.;
    const int32 Slot=FMath::RoundToInt(Lead*10.);
    auto* Puffs=Samples.Find(Slot);
    if(!Puffs)
    {
        Puffs=&Samples.Add(Slot);
        Volume->SampleBillows(Age+Slot*.1f,*Puffs);
    }
    const double Depth=OpticalDepth(*Puffs,Volume->SootScale(),(Origin-Blast->Origin)*.01,
        (Point-Blast->Origin)*.01,bLensOnly);
    const double Fade=1.-FMath::SmoothStep(2.73f,UCombatEffectsComponent::PlumeDuration,Clock);
    return 1.-Fade*(1.-FMath::Exp(-Depth));
}

void FStudio::GatherPlumes(FFrame& Frame)
{
    const auto* Effects=Frame.Battle.PresentationEffects();
    if(!Effects || !Effects->UsesParticleBlasts())return;
    Frame.bParticles=true;
    for(const auto& Blast:Frame.Battle.Blasts)
    {
        const float Age=Frame.Battle.EffectsTime()-Blast.Born;
        if(Age<0.f || Age>=UCombatEffectsComponent::PlumeDuration || Blast.Kind==ECombatPayload::Smoke)continue;
        auto& Plume=Frame.Plumes.AddDefaulted_GetRef();
        Plume.Blast=&Blast;
        Plume.Volume=Effects->ParticlePlume(Blast);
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
            if(FDirector::PlumeBlocks(Blast,Battle.Time+float(Lead)-Blast.Born,Battle.Wind,
                Origin,Point,IgnoreBurst,true))return 0.;
        return 1.;
    }
    double Light=1.;
    for(const auto& Plume:Frame.Plumes)
    {
        if(IgnoreBurst && IgnoreBurst==Plume.Key)continue;
        if(Plume.Volume)Light*=Plume.Transmission(Origin,Point,Lead,bLensOnly);
        else if(Plume.Age+Lead<UCombatEffectsComponent::PlumeDuration &&
            FDirector::PlumeBlocks(*Plume.Blast,Plume.Age+Lead,Battle.Wind,Origin,Point,IgnoreBurst,bLensOnly))
            return 0.;
    }
    return Light;
}
}
