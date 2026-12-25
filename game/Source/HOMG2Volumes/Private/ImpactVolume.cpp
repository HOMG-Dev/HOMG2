#include "ImpactVolume.h"

#include "Engine/TextureRenderTargetVolume.h"
#include "GlobalShader.h"
#include "Modules/ModuleManager.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "ShaderParameterStruct.h"
#include "TextureResource.h"

// Register the global shaders during PostConfigInit. The game module and
// gameplay objects still load at their normal time.
IMPLEMENT_MODULE(FDefaultModuleImpl, HOMG2Volumes)

namespace
{
enum EGasPass
{
    Transport, CurlDivergence, Pressure, Project, Correct, Light, Measure, Eddies, Resample,
    ParticleDensity, ParticleLight, PassCount
};

class FImpactGasCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FImpactGasCS);
    SHADER_USE_PARAMETER_STRUCT(FImpactGasCS,FGlobalShader);

public:
    class FPass : SHADER_PERMUTATION_INT("GAS_PASS",PassCount);
    using FPermutationDomain=TShaderPermutationDomain<FPass>;

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER(FVector4f, PrevBox)
        SHADER_PARAMETER(FVector4f, NextBox)
        SHADER_PARAMETER(FVector4f, WindSeed)
        SHADER_PARAMETER(FVector4f, NormalScale)
        SHADER_PARAMETER(FVector4f, SunDust)
        SHADER_PARAMETER(FVector4f, Clock)
        SHADER_PARAMETER(FVector3f, InvSize)
        SHADER_PARAMETER(FVector2f, SmokeShape)
        SHADER_PARAMETER_SAMPLER(SamplerState, LinearClamp)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float>, Terrain)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Spray)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Billows)
        SHADER_PARAMETER(uint32, BillowCount)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, WriteTotals)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, Totals)
        SHADER_PARAMETER_RDG_TEXTURE(Texture3D<float4>, Air)
        SHADER_PARAMETER_RDG_TEXTURE(Texture3D<float4>, Medium)
        SHADER_PARAMETER_RDG_TEXTURE(Texture3D<float4>, Transported)
        SHADER_PARAMETER_RDG_TEXTURE(Texture3D<float4>, CurlDiv)
        SHADER_PARAMETER_RDG_TEXTURE(Texture3D<float4>, FlowLight)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, WriteFlowLight)
        SHADER_PARAMETER_RDG_TEXTURE(Texture3D<float>, P)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, WriteAir)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, WriteMedium)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float>, WriteP)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform,ERHIFeatureLevel::SM5);
    }
    static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& Env)
    {
        FGlobalShader::ModifyCompilationEnvironment(Parameters,Env);
        Env.SetDefine(TEXT("TERRAIN_SAMPLES"),FImpactEnvironment::Samples);
    }
};
IMPLEMENT_GLOBAL_SHADER(FImpactGasCS,"/Project/Combat/ImpactGas.usf","MainCS",SF_Compute);

void Compute(FRHICommandListImmediate& RHICmdList,FRHITexture* AirTex,FRHITexture* GasTex,FRHITexture* FlowTex,
    const FImpactEnvironment& Env,const TArray<FImpactStep>& Steps,bool Reset)
{
    if(!AirTex || !GasTex || !FlowTex || Steps.IsEmpty())return;
    FRDGBuilder Graph(RHICmdList,RDG_EVENT_NAME("HOMG2 Impact gas"));
    const auto Air=RegisterExternalTexture(Graph,AirTex,TEXT("Impact.Velocity"));
    const auto Gas=RegisterExternalTexture(Graph,GasTex,TEXT("Impact.Medium"));
    const auto Flow=RegisterExternalTexture(Graph,FlowTex,TEXT("Impact.FlowLight"));
    const FIntVector Size=Air->Desc.GetSize();
    const FIntVector Dispatch=FComputeShaderUtils::GetGroupCount(Size,FIntVector(8,8,4));
    const auto Scratch=[&](const TCHAR* Name,EPixelFormat Format=PF_FloatRGBA)
    {
        const auto Desc=FRDGTextureDesc::Create3D(Size,Format,FClearValueBinding::None,TexCreate_ShaderResource|TexCreate_UAV);
        return Graph.CreateTexture(Desc,Name);
    };
    const auto TempAir=Scratch(TEXT("Impact.IntermediateVelocity"));
    const auto TempGas=Scratch(TEXT("Impact.Predictor"));
    const auto Omega=Scratch(TEXT("Impact.CurlDiv"));
    const auto Corrected=Scratch(TEXT("Impact.Corrected"));
    const auto Ping=Scratch(TEXT("Impact.Ping"),PF_R16F);
    const auto Pong=Scratch(TEXT("Impact.Pong"),PF_R16F);
    const auto Totals=Graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(uint32),4),TEXT("Impact.Mass"));
    const auto Terrain=Graph.CreateSRV(CreateStructuredBuffer(Graph,TEXT("Impact.Surfaces"),MakeArrayView(Env.Terrain)));
    TArray<FVector4f> Strokes;
    for(const auto& Step:Steps)Strokes.Append(Step.Spray);
    if(Strokes.IsEmpty())Strokes.Add(FVector4f(0.f,0.f,0.f,0.f));
    const auto Spray=Graph.CreateSRV(CreateStructuredBuffer(Graph,TEXT("Impact.Spray"),Strokes));
    int32 Offset=0;
    if(Reset)
    {
        AddClearUAVPass(Graph,Graph.CreateUAV(Air),FVector4f(0.f,0.f,0.f,0.f));
        AddClearUAVPass(Graph,Graph.CreateUAV(Gas),FVector4f(0.f,0.f,0.f,0.f));
        AddClearUAVPass(Graph,Graph.CreateUAV(Flow),FVector4f(0.f,0.f,0.f,0.f));
    }
    for(const auto& Step:Steps)
    {
        using FParams=FImpactGasCS::FParameters;
        FParams Common{};
        Common.PrevBox=FVector4f(Step.Before.Low,Step.Before.Cell);
        Common.NextBox=FVector4f(Step.After.Low,Step.After.Cell);
        Common.WindSeed=FVector4f(Env.Wind,Env.Seed);
        Common.NormalScale=FVector4f(Env.Normal,Env.Scale);
        Common.SunDust=FVector4f(Env.ToSun,Env.Dust);
        Common.SmokeShape=Env.SmokeShape;
        Common.Clock=FVector4f(Step.Age,Step.Delta,Offset,Offset+Step.Spray.Num());
        Offset+=Step.Spray.Num();
        Common.InvSize=FVector3f(1.f/Size.X,1.f/Size.Y,1.f/Size.Z);
        Common.LinearClamp=TStaticSamplerState<SF_Bilinear,AM_Clamp,AM_Clamp,AM_Clamp>::GetRHI();
        Common.Terrain=Terrain;
        auto Pass=[&](EGasPass Stage,const TCHAR* Label,FParams& Params)
        {
            FImpactGasCS::FPermutationDomain Key;
            Key.Set<FImpactGasCS::FPass>(Stage);
            TShaderMapRef<FImpactGasCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel),Key);
            auto* Args=Graph.AllocParameters<FParams>();
            *Args=Params;
            FComputeShaderUtils::AddPass(Graph,RDG_EVENT_NAME("Impact.%s",Label),Shader,Args,Dispatch);
        };

        FParams TransportArgs=Common;
        TransportArgs.Spray=Spray;
        TransportArgs.Air=Air;
        TransportArgs.Medium=Gas;
        TransportArgs.WriteAir=Graph.CreateUAV(TempAir);
        TransportArgs.WriteMedium=Graph.CreateUAV(TempGas);
        Pass(Transport,TEXT("Transport"),TransportArgs);

        FParams Vort=Common;
        Vort.Air=TempAir;
        Vort.WriteAir=Graph.CreateUAV(Omega);
        Vort.WriteP=Graph.CreateUAV(Ping);
        Pass(CurlDivergence,TEXT("CurlDivergence"),Vort);
        auto Read=Ping, Write=Pong;
        const int32 Iterations=Step.Age<2.5f?10:6;
        for(int32 I=0;I<Iterations;++I)
        {
            FParams Solve=Common;
            Solve.CurlDiv=Omega;
            Solve.P=Read;
            Solve.WriteP=Graph.CreateUAV(Write);
            Pass(Pressure,TEXT("Pressure"),Solve);
            Swap(Read,Write);
        }
        FParams Vel=Common;
        Vel.Air=TempAir;
        Vel.CurlDiv=Omega;
        Vel.P=Read;
        Vel.WriteAir=Graph.CreateUAV(Air);
        Pass(Project,TEXT("Project"),Vel);

        FParams Scalar=Common;
        Scalar.Air=Air;
        Scalar.Medium=Gas;
        Scalar.Transported=TempGas;
        Scalar.WriteMedium=Graph.CreateUAV(Corrected);
        // The curl field is dead after projection. Reuse it for the advected
        // detail displacement until the optical-depth pass stores the result.
        Scalar.FlowLight=Flow;
        Scalar.WriteFlowLight=Graph.CreateUAV(Omega);
        Pass(Correct,TEXT("Correct"),Scalar);

        // Compare the previous mass with the predictor after regridding.
        // The light pass removes only numerical gains, retaining physical
        // losses such as deposition and gas flowing out of the domain.
        auto Counts=Graph.CreateUAV(Totals);
        AddClearUAVPass(Graph,Counts,0u);
        FParams Mass=Common;
        Mass.Medium=Gas;
        Mass.Transported=Corrected;
        Mass.WriteTotals=Counts;
        Pass(Measure,TEXT("Mass"),Mass);

        FParams Lighting=Common;
        Lighting.Totals=Graph.CreateSRV(Totals);
        Lighting.Medium=Corrected;
        Lighting.FlowLight=Omega;
        Lighting.WriteFlowLight=Graph.CreateUAV(Flow);
        Lighting.WriteMedium=Graph.CreateUAV(Gas);
        Pass(Light,TEXT("OpticalDepth"),Lighting);
    }
    Graph.Execute();
}
}

bool ImpactVolume::Available()
{
    return FApp::CanEverRender() && !GUsingNullRHI && GMaxRHIFeatureLevel>=ERHIFeatureLevel::SM5;
}

bool ImpactVolume::Resample(UTextureRenderTargetVolume* SourceAir,UTextureRenderTargetVolume* SourceMedium,
    UTextureRenderTargetVolume* SourceFlow,UTextureRenderTargetVolume* TargetAir,
    UTextureRenderTargetVolume* TargetMedium,UTextureRenderTargetVolume* TargetFlow,
    const FImpactDomain& Source,const FImpactDomain& Target)
{
    if(!SourceAir || !SourceMedium || !SourceFlow || !TargetAir || !TargetMedium || !TargetFlow || !Available())return false;
    auto* SA=SourceAir->GameThread_GetRenderTargetResource();
    auto* SM=SourceMedium->GameThread_GetRenderTargetResource();
    auto* SF=SourceFlow->GameThread_GetRenderTargetResource();
    auto* TA=TargetAir->GameThread_GetRenderTargetResource();
    auto* TM=TargetMedium->GameThread_GetRenderTargetResource();
    auto* TF=TargetFlow->GameThread_GetRenderTargetResource();
    if(!SA || !SM || !SF || !TA || !TM || !TF)return false;
    ENQUEUE_RENDER_COMMAND(ResampleImpactFluid)([SA,SM,SF,TA,TM,TF,Source,Target](FRHICommandListImmediate& RHICmdList)
    {
        FRDGBuilder Graph(RHICmdList,RDG_EVENT_NAME("HOMG2 Impact resample"));
        const auto OldAir=RegisterExternalTexture(Graph,SA->GetRenderTargetTexture(),TEXT("Impact.ResampleSourceVelocity"));
        const auto OldGas=RegisterExternalTexture(Graph,SM->GetRenderTargetTexture(),TEXT("Impact.ResampleSourceMedium"));
        const auto OldFlow=RegisterExternalTexture(Graph,SF->GetRenderTargetTexture(),TEXT("Impact.ResampleSourceFlow"));
        const auto NewAir=RegisterExternalTexture(Graph,TA->GetRenderTargetTexture(),TEXT("Impact.ResampleTargetVelocity"));
        const auto NewGas=RegisterExternalTexture(Graph,TM->GetRenderTargetTexture(),TEXT("Impact.ResampleTargetMedium"));
        const auto NewFlow=RegisterExternalTexture(Graph,TF->GetRenderTargetTexture(),TEXT("Impact.ResampleTargetFlow"));
        const FIntVector SourceSize=OldAir->Desc.GetSize();
        const FIntVector TargetSize=NewAir->Desc.GetSize();
        using FParams=FImpactGasCS::FParameters;
        FParams Params{};
        Params.PrevBox=FVector4f(Source.Low,Source.Cell);
        Params.NextBox=FVector4f(Target.Low,Target.Cell);
        Params.InvSize=FVector3f(1.f/SourceSize.X,1.f/SourceSize.Y,1.f/SourceSize.Z);
        Params.LinearClamp=TStaticSamplerState<SF_Bilinear,AM_Clamp,AM_Clamp,AM_Clamp>::GetRHI();
        Params.Air=OldAir;
        Params.Medium=OldGas;
        Params.FlowLight=OldFlow;
        Params.WriteAir=Graph.CreateUAV(NewAir);
        Params.WriteMedium=Graph.CreateUAV(NewGas);
        Params.WriteFlowLight=Graph.CreateUAV(NewFlow);
        FImpactGasCS::FPermutationDomain Key;
        Key.Set<FImpactGasCS::FPass>(EGasPass::Resample);
        TShaderMapRef<FImpactGasCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel),Key);
        auto* Args=Graph.AllocParameters<FParams>();
        *Args=Params;
        FComputeShaderUtils::AddPass(Graph,RDG_EVENT_NAME("Impact.AdjustGrid %dx%dx%d -> %dx%dx%d",
            SourceSize.X,SourceSize.Y,SourceSize.Z,TargetSize.X,TargetSize.Y,TargetSize.Z),Shader,Args,
            FComputeShaderUtils::GetGroupCount(TargetSize,FIntVector(8,8,4)));
        Graph.Execute();
    });
    return true;
}

void ImpactVolume::BuildEddies(UTextureRenderTargetVolume* Detail)
{
    if(!Detail || !Available())return;
    auto* Resource=Detail->GameThread_GetRenderTargetResource();
    if(!Resource)return;
    ENQUEUE_RENDER_COMMAND(BuildImpactEddies)([Resource](FRHICommandListImmediate& RHICmdList)
    {
        FRDGBuilder Graph(RHICmdList,RDG_EVENT_NAME("HOMG2 Impact detail"));
        auto* Field=RegisterExternalTexture(Graph,Resource->GetRenderTargetTexture(),TEXT("Impact.Eddies"));
        FImpactGasCS::FPermutationDomain Key;
        Key.Set<FImpactGasCS::FPass>(Eddies);
        TShaderMapRef<FImpactGasCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel),Key);
        auto* Params=Graph.AllocParameters<FImpactGasCS::FParameters>();
        Params->WriteFlowLight=Graph.CreateUAV(Field);
        const FIntVector Size=Field->Desc.GetSize();
        Params->InvSize=FVector3f(1.f/(Size.X-1),1.f/(Size.Y-1),1.f/(Size.Z-1));
        FComputeShaderUtils::AddPass(Graph,RDG_EVENT_NAME("Impact.BuildEddies"),Shader,Params,
            FComputeShaderUtils::GetGroupCount(Size,FIntVector(8,8,4)));
        Graph.Execute();
    });
}

void ImpactVolume::RenderParticles(UTextureRenderTargetVolume* Medium,UTextureRenderTargetVolume* Lighting,
    FImpactParticles&& Frame)
{
    if(!Medium || !Lighting || !Available())return;
    auto* M=Medium->GameThread_GetRenderTargetResource();
    auto* L=Lighting->GameThread_GetRenderTargetResource();
    if(!M || !L)return;
    ENQUEUE_RENDER_COMMAND(RenderImpactParticles)([M,L,Frame=MoveTemp(Frame)](FRHICommandListImmediate& Cmd)
    {
        FRDGBuilder Graph(Cmd,RDG_EVENT_NAME("HOMG2 Impact particles"));
        const auto Gas=RegisterExternalTexture(Graph,M->GetRenderTargetTexture(),TEXT("Impact.Particles"));
        const auto LightField=RegisterExternalTexture(Graph,L->GetRenderTargetTexture(),TEXT("Impact.Shading"));
        const FIntVector Size=Gas->Desc.GetSize();
        const auto Dispatch=FComputeShaderUtils::GetGroupCount(Size,FIntVector(8,8,4));
        using FParams=FImpactGasCS::FParameters;
        const auto AddPass=[&](EGasPass Stage,FParams& Params,const TCHAR* Label)
        {
            FImpactGasCS::FPermutationDomain Key;
            Key.Set<FImpactGasCS::FPass>(Stage);
            TShaderMapRef<FImpactGasCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel),Key);
            auto* Args=Graph.AllocParameters<FParams>();
            *Args=Params;
            FComputeShaderUtils::AddPass(Graph,RDG_EVENT_NAME("Impact.%s",Label),Shader,Args,Dispatch);
        };
        FParams Common{};
        Common.NextBox=FVector4f(Frame.Domain.Low,Frame.Domain.Cell);
        Common.InvSize=FVector3f(1.f/Size.X,1.f/Size.Y,1.f/Size.Z);
        Common.SunDust=FVector4f(Frame.ToSun,Frame.Dust);
        Common.NormalScale=FVector4f(Frame.Normal,Frame.Scale);
        Common.Clock=FVector4f(Frame.Age,1.f/60.f,0.f,Frame.Spray.Num());
        FParams Density=Common;
        Density.WindSeed=FVector4f(Frame.Wind,Frame.Seed);
        Density.SmokeShape=FVector2f(1.f,1.f);
        Density.BillowCount=Frame.Billows.Num()/2;
        check(Density.BillowCount<=64);
        const FVector4f Empty(0,0,0,0);
        const auto Upload=[&](const TCHAR* Name,const TArray<FVector4f>& Data)
        {
            const TConstArrayView<FVector4f> View=Data.IsEmpty()?MakeArrayView(&Empty,1):MakeArrayView(Data);
            return Graph.CreateSRV(CreateStructuredBuffer(Graph,Name,View));
        };
        Density.Spray=Upload(TEXT("Impact.Jets"),Frame.Spray);
        Density.Billows=Upload(TEXT("Impact.Billows"),Frame.Billows);
        Density.WriteMedium=Graph.CreateUAV(Gas);
        Density.WriteFlowLight=Graph.CreateUAV(LightField);
        AddPass(ParticleDensity,Density,TEXT("ParticleDensity"));
        FParams Shadows=Common;
        Shadows.Medium=Gas;
        Shadows.LinearClamp=TStaticSamplerState<SF_Bilinear,AM_Clamp,AM_Clamp,AM_Clamp>::GetRHI();
        Shadows.WriteFlowLight=Graph.CreateUAV(LightField);
        AddPass(ParticleLight,Shadows,TEXT("ParticleLight"));
        Graph.Execute();
    });
}

void ImpactVolume::Advance(UTextureRenderTargetVolume* Air,UTextureRenderTargetVolume* Medium,
    UTextureRenderTargetVolume* FlowLight,const FImpactEnvironment& Environment,TArray<FImpactStep>&& Steps,bool Reset)
{
    if(!Air || !Medium || !FlowLight || Steps.IsEmpty() || !Available())return;
    auto* A=Air->GameThread_GetRenderTargetResource();
    auto* M=Medium->GameThread_GetRenderTargetResource();
    auto* F=FlowLight->GameThread_GetRenderTargetResource();
    if(!A || !M || !F)return;
    ENQUEUE_RENDER_COMMAND(AdvanceImpactFluid)(
        [A,M,F,Environment,Steps=MoveTemp(Steps),Reset](FRHICommandListImmediate& RHICmdList)
        {
            Compute(RHICmdList,A->GetRenderTargetTexture(),M->GetRenderTargetTexture(),F->GetRenderTargetTexture(),Environment,Steps,Reset);
        });
}

#if WITH_EDITOR
// Opt-in diagnostics only. Read actual voxels, independently of the camera.
static bool ReadGrid(UTextureRenderTargetVolume* Grid,TArray<FFloat16Color>& Values)
{
    const FIntVector Size(Grid->SizeX,Grid->SizeY,Grid->SizeZ);
    auto* Resource=Grid->GameThread_GetRenderTargetResource();
    if(!Resource)return false;
    ENQUEUE_RENDER_COMMAND(ReadImpactGas)([Resource,Size,&Values](FRHICommandListImmediate& Cmd)
    {
        Cmd.Read3DSurfaceFloatData(Resource->GetRenderTargetTexture(),FIntRect(0,0,Size.X,Size.Y),FIntPoint(0,Size.Z),Values);
    });
    FlushRenderingCommands();
    if(Values.Num()==Size.X*Size.Y*Size.Z)return true;
    UE_LOG(LogTemp,Error,TEXT("SmokeGrid readback incomplete %d"),Values.Num());
    return false;
}

void ImpactVolume::ProbeEddies(UTextureRenderTargetVolume* Detail)
{
    TArray<FFloat16Color> Values;
    if(!ReadGrid(Detail,Values))return;
    const int32 X=Detail->SizeX,Y=Detail->SizeY,Z=Detail->SizeZ;
    int32 Seams=0;
    double Energy=0.;
    for(int32 K=0;K<Values.Num();++K)
    {
        const FLinearColor V(Values[K]);
        if(!FMath::IsFinite(V.R+V.G+V.B+V.A))
        {
            UE_LOG(LogTemp,Error,TEXT("SmokeGrid invalid detail cell %d"),K);
            return;
        }
        Energy+=V.R*V.R+V.G*V.G+V.B*V.B+V.A*V.A;
        // A difference in any component introduces a visible slice boundary.
        if(K%X==X-1 && V!=FLinearColor(Values[K-(X-1)]))++Seams;
        if(K/X%Y==Y-1 && V!=FLinearColor(Values[K-(Y-1)*X]))++Seams;
        if(K/(X*Y)==Z-1 && V!=FLinearColor(Values[K-(Z-1)*X*Y]))++Seams;
    }
    UE_LOG(LogTemp,Display,TEXT("SmokeGrid detail seams=%d energy=%.5f"),Seams,Energy/Values.Num());
}

void ImpactVolume::Probe(UTextureRenderTargetVolume* Medium,UTextureRenderTargetVolume* Air,
    const FImpactDomain& Box,float Age,float Fade,float Born,float Scale)
{
    TArray<FFloat16Color> Values;
    if(!ReadGrid(Medium,Values))return;
    TArray<FFloat16Color> Particles;
    if(Age<2.1f && !ReadGrid(Air,Particles))return;
    const FIntVector Size(Medium->SizeX,Medium->SizeY,Medium->SizeZ);
    double Total=0, Dust=0, Heat=0, MaxDepth=0, Peak=0;
    double Soot=0.,SootZ=0.,DustZ=0.;
    double Ejected=0.,Tip=0.,Span=0.,SootTop=0.;
    // Measure only smoke in motion, separate from the ballistic tips and
    // surface dust. Follow the drifting grid for the first two seconds.
    const FVector Drift=FVector(Box.Low)+.5*Box.Cell*FVector(Size);
    double Column=0.,Inner=0.,Rise=0.,Flank=0.,Outward=0.,Return=0.,RadiusSq=0.;
    // Count groups of protruding fingers by azimuth above the dust skirt.
    constexpr int32 Sectors=72;
    bool Occupied[Sectors]={};
    FVector Sum(0);
    int32 Active=0;
    for(int32 K=0;K<Values.Num();++K)
    {
        const FLinearColor V(Values[K]);
        if(!FMath::IsFinite(V.R+V.G+V.B+V.A) || V.R<0.f || V.G<0.f || V.A<0.f)
        {
            UE_LOG(LogTemp,Error,TEXT("SmokeGrid invalid cell %d"),K);
            return;
        }
        const double D=V.R*1.15+V.G*.62;
        const FVector C=FVector(Box.Low)+Box.Cell*FVector(.5+K%Size.X,.5+(K/Size.X)%Size.Y,.5+K/(Size.X*Size.Y));
        if(V.R>.085f)SootTop=FMath::Max(SootTop,C.Z);
        const FVector Offset=C-Drift;
        const double RadiusSquared=Offset.SizeSquared2D();
        RadiusSq+=V.R*RadiusSquared;
        if(RadiusSquared<FMath::Square(2.*Scale))Column+=V.R;
        if(!Particles.IsEmpty())
        {
            const FLinearColor Motion(Particles[K]);
            if(!FMath::IsFinite(Motion.R+Motion.G+Motion.B+Motion.A))
            {
                UE_LOG(LogTemp,Error,TEXT("SmokeGrid invalid motion %d"),K);
                return;
            }
            const double Grains=FMath::Max(0.f,-Motion.A);
            if(V.R>0.f)
            {
                if(C.Z>1.15*Scale && V.R>.085f)
                {
                    const double R=FMath::Sqrt(RadiusSquared);
                    if(R<1.06*Scale)
                    {
                        Inner+=V.R;
                        Rise+=V.R*Motion.B;
                    }
                    else if(R<3.6*Scale)
                    {
                        const double Radial=(Offset.X*Motion.R+Offset.Y*Motion.G)/R;
                        Flank+=V.R;
                        Outward+=V.R*FMath::Max(0.,Radial);
                        Return+=V.R*FMath::Max(0.f,-Motion.B);
                    }
                }
            }
            Ejected+=Grains;
            if(Grains>.18)
            {
                Tip=FMath::Max(Tip,C.Z);
                const double Radius=C.Size2D();
                Span=FMath::Max(Span,Radius);
                if(Grains>.4 && Radius>1.95*Scale && C.Z>1.65*Scale)
                {
                    const double Angle=FMath::Atan2(C.Y,C.X)+UE_DOUBLE_PI;
                    Occupied[FMath::Clamp(FMath::FloorToInt(Angle*Sectors/(2.*UE_DOUBLE_PI)),0,Sectors-1)]=true;
                }
            }
        }
        Sum+=C*D;
        Soot+=V.R;
        SootZ+=C.Z*V.R;
        DustZ+=C.Z*V.G;
        Total+=D;
        Dust+=V.G;
        Heat+=V.B;
        MaxDepth=FMath::Max(MaxDepth,double(V.A));
        Peak=FMath::Max(Peak,D);
        if(D>.005)++Active;
    }
    const FVector Center=Sum/FMath::Max(1.e-8,Total);
    const double Voxel=FMath::Cube(Box.Cell);
    int32 Lobes=0;
    for(int32 I=0;I<Sectors;++I)if(Occupied[I] && !Occupied[(I+1)%Sectors])++Lobes;
    UE_LOG(LogTemp,Display,TEXT("SmokeGrid t=%.2f active=%d mass=%.3f dust=%.3f heat=%.3f peak=%.3f depth=%.3f center=%.2f,%.2f,%.2f fade=%.4f sootz=%.3f dustz=%.3f tip=%.3f span=%.3f grains=%.3f soottop=%.3f ceiling=%.3f lobes=%d born=%.4f column=%.3f width=%.3f rise=%.3f outward=%.3f return=%.3f"),
        Age,Active,Total*Voxel,Dust*Voxel,Heat*Voxel,Peak,MaxDepth,Center.X,Center.Y,Center.Z,Fade,
        SootZ/FMath::Max(1.e-8,Soot),DustZ/FMath::Max(1.e-8,Dust),Tip,Span,Ejected*Voxel,SootTop,Box.Low.Z+Box.Cell*Size.Z,Lobes,Born,
        Column/FMath::Max(1.e-8,Soot),FMath::Sqrt(RadiusSq/FMath::Max(1.e-8,Soot)),Rise/FMath::Max(1.e-8,Inner),
        Outward/FMath::Max(1.e-8,Flank),Return/FMath::Max(1.e-8,Flank));
}
#endif
