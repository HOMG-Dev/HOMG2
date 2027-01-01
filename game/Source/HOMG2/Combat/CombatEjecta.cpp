#include "Combat/CombatBlastVolume.h"
#include "Components/InstancedStaticMeshComponent.h"

// Source emitter distances are in metres, time in seconds. Evaluate a burst
// from its seed and age so a late first draw reproduces the same particles.
namespace
{
enum class ECloudPart : uint8 {Surge,Body,Crown,Jet,Contact,Residual,Linger};

struct FDisturbance
{
    ECloudPart Part;
    FVector3f Start,Travel;
    float Delay,Life,Stop,Width,Rotation,Spin,Shade,Tile;
};

struct FBurstFragment
{
    FVector3f Start,Velocity,Axis;
    float Width,Spin,Drag;
    bool Ember;
};

struct FEmitterTuning
{
    int32 Count;
    float Radius,Lift,Spread,Flatness;
    float SpeedMin,SpeedMax,DampingMin,DampingMax,ScaleMin,ScaleMax;
    float Spin,RandomLife,Gravity,Peak,Growth,Opacity;
};

constexpr FEmitterTuning Layers[]={
    {22,.18f,.03f,92.f,.93f,2.1f,4.f,1.5f,2.7f,.11f,.27f,26.f,.38f,.30f,.010f,4.3f,.80f},
    {26,.34f,.16f,74.f,.44f,.30f,1.05f,.28f,.62f,.17f,.38f,11.f,.30f,.42f,.030f,3.4f,1.f},
    {10,.28f,.38f,52.f,.18f,.48f,1.45f,.34f,.70f,.16f,.42f,8.f,.42f,.66f,.075f,3.f,.30f},
    {54,.22f,.02f,21.f,0.f,2.4f,4.2f,4.2f,6.2f,.20f,.38f,34.f,.62f,-3.4f,.05f,.34f,1.f},
    {34,.22f,.16f,55.f,0.f,1.1f,3.1f,1.2f,2.4f,.147f,.578f,12.f,.42f,.86f,.1625f,2.6f,.63f},
    {34,.22f,.20f,55.f,0.f,1.1f,3.1f,1.2f,2.4f,.147f,.578f,12.f,.42f,.86f,.1625f,2.6f,.63f},
    {40,1.1f,1.6f,75.f,0.f,.05f,.30f,.4f,.9f,1.3f,2.6f,6.f,.12f,.129f,.05f,1.8f,.65f}
};

FVector3f ScatterDirection(FRandomStream& R,float Degrees,float Flatness)
{
    const float Bearing=R.FRandRange(-PI,PI);
    const float Angle=FMath::Acos(R.FRandRange(FMath::Cos(FMath::DegreesToRadians(Degrees)),1.f));
    const float XY=FMath::Sin(Angle);
    return FVector3f(XY*FMath::Cos(Bearing),XY*FMath::Sin(Bearing),FMath::Cos(Angle)*(1.f-Flatness)).GetSafeNormal();
}

float PuffRamp(float U,float Peak,bool Residual)
{
    if(U<Peak*.4f)return .74f*U/(Peak*.4f);
    if(U<Peak)return .74f+.26f*(U/Peak-.4f)/.6f;
    const float V=(U-Peak)/(1.f-Peak);
    if(Residual)
    {
        if(V<.22f)return 1.f-.28f*V/.22f;
        if(V<.46f)return .72f-.3f*(V-.22f)/.24f;
        if(V<.72f)return .42f-.25f*(V-.46f)/.26f;
        return .17f*(1.f-V)/.28f;
    }
    if(V<.14f)return 1.f-V;
    if(V<.32f)return .86f-.24f*(V-.14f)/.18f;
    if(V<.54f)return .62f-.24f*(V-.32f)/.22f;
    if(V<.76f)return .38f-.21f*(V-.54f)/.22f;
    return .17f*(1.f-V)/.24f;
}

// Keep allocated slots across replays, including when an emitter is hidden.
struct FParticleBatch
{
    TArray<FTransform> Transforms;
    TArray<FVector4f> Attributes;
    int32 Previous=0;

    void Upload(UInstancedStaticMeshComponent& Mesh)
    {
        const int32 Count=Transforms.Num();
        if(!Count)
        {
            Mesh.SetVisibility(false);
            return;
        }
        if(Count>Mesh.GetInstanceCount())
        {
            TArray<FTransform> Extra;
            Extra.Append(Transforms.GetData()+Mesh.GetInstanceCount(),Count-Mesh.GetInstanceCount());
            Mesh.AddInstances(Extra,false,true,false);
        }
        for(int32 I=0;I<Attributes.Num();++I)
            for(int32 C=0;C<4;++C)Mesh.SetCustomDataValue(I,C,Attributes[I][C],false);
        const FVector Parked=Transforms[0].GetLocation();
        for(int32 I=Count;I<Previous;++I)
            Transforms.Emplace(FQuat::Identity,Parked,FVector(.00001));
        Mesh.BatchUpdateInstancesTransforms(0,Transforms,true,true,true);
        Mesh.SetVisibility(true);
        Previous=Count;
        Transforms.Reset();
        Attributes.Reset();
    }
};
}

struct FCombatBurstParticles
{
    TArray<FDisturbance> Smoke;
    TArray<FBurstFragment> Fragments;
    FParticleBatch Haze,Stones,Sparks;
    FVector3f Drift;
    float LateLight;
};

void UCombatBlastVolume::StartEmitters(uint32 Seed,const FVector& Wind)
{
    if(!Particles)Particles=MakeShared<FCombatBurstParticles>();
    auto& P=*Particles;
    P.Smoke.Reset(180);
    P.Fragments.Reset(61);
    P.Drift=FVector3f(Wind.GetSafeNormal2D())*.88f;
    P.LateLight=FMath::Clamp(ActiveSheet->SmokeTint.GetLuminance()*.33f/.15f,.45f,1.6f);
    FRandomStream R(int32(Seed^0x9274d26bu));
    const float Stretch=(Timing.SmokeLife-.2f-Timing.Hold)/9.f;
    const float Drawn=Timing.Span*ActiveSheet->ContentWidth;
    const bool Ground=Hit.Ground!=EImpactGround::Dressing && Hit.Normal.Z>.47;
    for(int32 I=0;I<UE_ARRAY_COUNT(Layers);++I)
    {
        const auto Part=ECloudPart(I);
        const auto& L=Layers[I];
        const bool Jet=Part==ECloudPart::Jet;
        const bool Residual=I>=4;
        const bool Contact=Part==ECloudPart::Contact;
        const bool Linger=Part==ECloudPart::Linger;
        if((!Ground && I<5) || Timing.bHeavy!=Linger)continue;
        const float Span=Linger?41.3f*.29f*Timing.Size*.8f/11.f:
            Residual?Drawn*(Contact?1.05f:.62f/.93f):Timing.SmokeSpan;
        const float Life=Jet?1.45f*Stretch:Linger?28.f:Residual?FCombatBlast::PuffLife:Timing.SmokeLife;
        const float Emission=Jet?.82f*Life:Linger?.2f*Life:Residual?FCombatBlast::EmitTime:I==1?.75f:I==2?1.1f:0.f;
        const float Lift=Residual?L.Lift*((Contact || Linger)?Span:Timing.Span):.85f*Span*L.Lift;
        const float Begin=Contact?-1.8f:Part==ECloudPart::Residual?FCombatBlast::ResidualDelay:0.f;
        for(int32 J=0;J<L.Count;++J)
        {
            auto& S=P.Smoke.AddDefaulted_GetRef();
            S.Part=Part;
            S.Delay=Begin+Emission*J/L.Count;
            S.Life=FMath::Min(Life*(1.f-L.RandomLife*R.FRand()),(Residual?Timing.Life:Life)-S.Delay);
            S.Start=FVector3f(R.VRand())*(Span*L.Radius*FMath::Pow(R.FRand(),1.f/3.f));
            if(Jet)S.Start=ScatterDirection(R,90.f,1.f)*(Span*R.FRandRange(.04f,.22f));
            S.Start.Z=FMath::Max(.03f,S.Start.Z+Lift);
            const float Speed=R.FRandRange(L.SpeedMin,L.SpeedMax);
            S.Travel=ScatterDirection(R,L.Spread,L.Flatness)*(Residual?Speed:Speed*Span);
            S.Stop=Speed/R.FRandRange(L.DampingMin,L.DampingMax);
            S.Width=R.FRandRange(L.ScaleMin,L.ScaleMax)*(Linger?FMath::Sqrt(Span):Span);
            S.Spin=FMath::DegreesToRadians(R.FRandRange(-L.Spin,L.Spin));
            S.Rotation=R.FRandRange(-PI,PI);
            S.Shade=R.FRandRange(.46f,1.15f);
            S.Tile=float(R.RandRange(0,15));
        }
    }
    // Separate one-shot emitters for dark chunks and glowing embers.
    const FQuat4f Face=FQuat4f::FindBetweenNormals(FVector3f::UpVector,FVector3f(Hit.Normal.GetSafeNormal()));
    for(int32 I=0;I<61;++I)
    {
        auto& Chunk=P.Fragments.AddDefaulted_GetRef();
        Chunk.Ember=I>=48;
        Chunk.Start=Face*(FVector3f::UpVector*.35f+FVector3f(R.VRand())*R.FRandRange(.07f,.5f));
        Chunk.Velocity=Face*ScatterDirection(R,48.f,.25f)*(R.FRandRange(5.f,13.f)*Timing.Size);
        Chunk.Axis=FVector3f(R.VRand());
        Chunk.Width=Chunk.Ember?R.FRandRange(.0405f,.096f):R.FRandRange(.09f,.24f);
        Chunk.Spin=FMath::DegreesToRadians(R.FRandRange(-900.f,900.f));
        Chunk.Drag=R.FRandRange(0.f,Chunk.Ember?1.5f:.6f);
    }
}

// Use the same trajectory, growth, luminance and opacity for drawing and camera forecasts.
template<typename Visitor>
static void VisitBlastSmoke(const FCombatBurstParticles& P,const FCombatBurstTiming& Timing,float Age,Visitor Visit)
{
    const float D=FMath::SmoothStep(0.f,.2f,Age)*FMath::Pow(1.f-FMath::Clamp(
        (Age-.2f-Timing.Hold)/(Timing.SmokeLife-.2f-Timing.Hold),0.f,1.f),2.5f);
    for(const auto& S:P.Smoke)
    {
        const float T=Age-S.Delay;
        if(T<0.f || T>=S.Life)continue;
        const int32 Layer=int32(S.Part);
        const auto& L=Layers[Layer];
        const bool Jet=Layer==3;
        const bool Residual=Layer>=4;
        const float U=T/S.Life;
        const bool Linger=S.Part==ECloudPart::Linger;
        const float Curve=Linger?FMath::SmoothStep(0.f,1.2f,T)*
            (1.f-FMath::SmoothStep(Timing.Duration+6.f,Timing.Duration+11.f,T)):PuffRamp(U,L.Peak,Residual);
        const float A=L.Opacity*Curve*(Residual?1.f:D);
        if(A<.003f)continue;
        const float Move=FMath::Min(T,S.Stop);
        FVector3f X=S.Start+S.Travel*(Move*(1.f-.5f*Move/S.Stop));
        // Buoyancy, wind and a seeded curl continue after the impulse.
        // Drag slows the residual clouds as they rise. A prewarmed contact
        // puff should remain at the foot of the explosion during ignition.
        const float Loft=Residual && !Linger?S.Stop/(S.Stop+2.3f):1.f;
        X.Z+=Loft*L.Gravity*(T-(1.f-FMath::Exp(-T)));
        X+=P.Drift*(T*(Linger?.08f:Residual?.45f:.21f));
        const float Phase=S.Rotation+.62f*T;
        const float Roll=S.Width*FMath::Min(1.f,.37f*T);
        X+=FVector3f(.44f*FMath::Sin(Phase),.38f*FMath::Cos(Phase),.22f*FMath::Sin(2.f*Phase))*Roll;
        X.Z=FMath::Max(.02f,X.Z);
        const float Growth=Jet?U:1.f-FMath::Square(1.f-U);
        const float Width=S.Width*FMath::Lerp(1.f,L.Growth,Growth);
        const float Tone=S.Shade*(Residual?P.LateLight:1.f)*(1.f+.1f*U);
        Visit(S,X,Width,A,Tone);
    }
}

void UCombatBlastVolume::SampleSmoke(float Age,TArray<FCombatBlastPuff>& Out) const
{
    Out.Reset();
    if(!ActiveSheet || !Particles || Age<0.f || Age>=Timing.Life)return;
    Out.Reserve(Particles->Smoke.Num());
    VisitBlastSmoke(*Particles,Timing,Age,[&](const FDisturbance& S,FVector3f X,float Width,float A,float Tone)
    {
        // Approximate the torn atlas edge with a quartic radial kernel. Its full
        // central chord integrates to 16*radius/15, independent of view distance.
        const float Radius=Width*(S.Part==ECloudPart::Jet?.25f:.29f);
        if(Radius<.001f)return;
        const float Alpha=FMath::Min(.995f,A*FMath::Clamp(Tone,.4f,1.f));
        const float Extinction=-FMath::Loge(1.f-Alpha)*15.f/(16.f*Radius);
        Out.Add({X,Radius,Extinction,S.Part==ECloudPart::Surge});
    });
}

void UCombatBlastVolume::DrawEmitters(float Age,const FRotator& View)
{
    auto& P=*Particles;
    const FQuat Facing=FRotationMatrix::MakeFromXZ(View.Quaternion().GetRightVector(),-View.Vector()).ToQuat();
    VisitBlastSmoke(P,Timing,Age,[&](const FDisturbance& S,FVector3f X,float Width,float A,float Tone)
    {
        const float T=Age-S.Delay;
        const bool Jet=S.Part==ECloudPart::Jet;
        const float Light=(1.f-FMath::SmoothStep(0.f,1.8f,Age))*FMath::Exp(-.35f*X.Size());
        P.Haze.Transforms.Emplace(Facing*FQuat(FVector::UpVector,S.Rotation+S.Spin*T),
            Hit.Origin+FVector(X)*100.,FVector(Width*(Jet?.78f:1.f),Width,1.));
        P.Haze.Attributes.Emplace(S.Tile+16.f*int32(S.Part),A,Tone,Light);
    });
    P.Haze.Upload(*Puffs);
    if(Age<4.25f)
    {
        for(const auto& F:P.Fragments)
        {
            const float Life=F.Ember?4.25f:3.4f;
            if(Age>=Life)continue;
            FVector3f X=F.Start+F.Velocity*(Age*(1.f-.5f*F.Drag*Age/F.Velocity.Size()));
            X.Z-=(F.Ember?7.15f:13.f)*Age*Age;
            if(X.Z<-.25f)continue;
            const float Width=F.Width*(F.Ember?1.f-.85f*Age/Life:1.f);
            auto& Batch=F.Ember?P.Sparks:P.Stones;
            Batch.Transforms.Emplace(FQuat(FVector(F.Axis),Age*F.Spin),Hit.Origin+FVector(X)*100.,FVector(Width));
        }
    }
    P.Stones.Upload(*Chunks);
    P.Sparks.Upload(*Embers);
}
