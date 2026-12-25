#pragma once

#include "CoreMinimal.h"

class UTextureRenderTargetVolume;

// Positions are relative to impact in metres, independent of camera and world origin.
// The domain follows the wind and grows with age. Backtracing uses the preceding
// transform so the fluid never scales or slides when the bounds change.
struct FImpactDomain
{
    FVector3f Low;
    float Cell;
};

struct FImpactStep
{
    FImpactDomain Before, After;
    float Age;
    float Delta;
    // Three float4s per spray. Built for this exact substep rather than once
    // per rendered frame, so the fast leading edge survives frame hitches.
    TArray<FVector4f> Spray;
};

struct FImpactEnvironment
{
    FVector3f Normal;
    FVector3f Wind;
    FVector3f ToSun;
    float Seed;
    float Scale;
    float Dust;
    // Horizontal spread and upward motion of the rolling gas. The original
    // blast and the independent ballistic fraction use the neutral factors.
    FVector2f SmokeShape=FVector2f(1.f,1.f);
    static constexpr int32 Samples=48;
    // World-space surface heights for the static scene near the impact.
    TArray<float> Terrain;
};

// Snapshot for a particle blast. Root/axis/strength triplets describe the
// leading jets, centre/radius and axis/density pairs describe the billows.
struct FImpactParticles
{
    FImpactDomain Domain;
    FVector3f Normal, Wind, ToSun;
    float Scale, Seed, Dust, Age;
    TArray<FVector4f> Spray;
    TArray<FVector4f> Billows;
};

namespace ImpactVolume
{
    HOMG2VOLUMES_API bool Available();
    HOMG2VOLUMES_API void BuildEddies(UTextureRenderTargetVolume* Detail);
    HOMG2VOLUMES_API void RenderParticles(UTextureRenderTargetVolume* Medium,
        UTextureRenderTargetVolume* Lighting,FImpactParticles&& Frame);
#if WITH_EDITOR
    HOMG2VOLUMES_API void ProbeEddies(UTextureRenderTargetVolume* Detail);
    HOMG2VOLUMES_API void Probe(UTextureRenderTargetVolume* Medium,UTextureRenderTargetVolume* Air,
        const FImpactDomain& Box,float Age,float Fade,float Born,float Scale);
#endif
    HOMG2VOLUMES_API void Advance(UTextureRenderTargetVolume* Air,UTextureRenderTargetVolume* Medium,
        UTextureRenderTargetVolume* FlowLight,const FImpactEnvironment& Environment, TArray<FImpactStep>&& Steps, bool Reset);
    HOMG2VOLUMES_API bool Resample(UTextureRenderTargetVolume* SourceAir,UTextureRenderTargetVolume* SourceMedium,
        UTextureRenderTargetVolume* SourceFlow,UTextureRenderTargetVolume* TargetAir,
        UTextureRenderTargetVolume* TargetMedium,UTextureRenderTargetVolume* TargetFlow,
        const FImpactDomain& Source,const FImpactDomain& Target);
}
