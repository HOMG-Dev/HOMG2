#include "SnowfordIndirect.h"

#include "FXRenderingUtils.h"
#include "GlobalShader.h"
#include "PixelShaderUtils.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneTexturesConfig.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "ShaderParameterStruct.h"

namespace
{
DECLARE_GPU_STAT_NAMED(SnowfordRoomBounce,TEXT("SnowfordRoomBounce"));

class FSnowfordBouncePS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSnowfordBouncePS);
    SHADER_USE_PARAMETER_STRUCT(FSnowfordBouncePS,FGlobalShader);
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters,View)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D,Depth)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D,Albedo)
        SHADER_PARAMETER_RDG_TEXTURE(Texture2D,Normals)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,Samples)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>,Lots)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>,Rooms)
        SHADER_PARAMETER(FVector4f,Grid)
        SHADER_PARAMETER(FVector3f,Translation)
        SHADER_PARAMETER(float,CellSize)
        RENDER_TARGET_BINDING_SLOTS()
    END_SHADER_PARAMETER_STRUCT()
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Params)
    {
        return IsFeatureLevelSupported(Params.Platform,ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FSnowfordBouncePS,"/Project/Snowford/Indirect.usf","MainPS",SF_Pixel);

class FSnowfordLightView final : public FWorldSceneViewExtension, public ISnowfordIndirect
{
public:
    FSnowfordLightView(const FAutoRegister& Register, UWorld* World, TSharedRef<const FSnowfordOcclusion> InData)
        : FWorldSceneViewExtension(Register,World), Data(InData) {}

    virtual void Update(TArray<FVector4f>&& Rows) override
    {
        bEnabled.Store(!Rows.IsEmpty());
        ENQUEUE_RENDER_COMMAND(SnowfordRoomUpdate)(
            [Self=StaticCastSharedRef<FSnowfordLightView>(AsShared()),NewRows=MoveTemp(Rows)](FRHICommandListImmediate&) mutable
            {
                Self->Parameters=MoveTemp(NewRows);
                Self->RoomBuffer.SafeRelease();
            });
    }

    virtual bool IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const override
    {
        return bEnabled.Load() && FWorldSceneViewExtension::IsActiveThisFrame_Internal(Context);
    }

    virtual void PostRenderBasePassDeferred_RenderThread(FRDGBuilder& Graph, FSceneView& View,
        const FRenderTargetBindingSlots& Targets, TRDGUniformBufferRef<FSceneTextureUniformParameters>) override
    {
        // Add diffuse bounce to opaque surfaces before direct lighting, fog, smoke and TAA.
        if(Parameters.IsEmpty() || !View.bIsGameView || View.bIsSceneCapture || View.bIsReflectionCapture ||
           View.bIsPlanarReflection || !View.Family->EngineShowFlags.Lighting ||
           View.GetFeatureLevel()<ERHIFeatureLevel::SM5)return;
        const auto& Config=FSceneTexturesConfig::Get();
        const auto& G=Config.GBufferBindings[GBL_Default];
        if(!Config.bIsUsingGBuffers || G.GBufferC.Index<1 || G.GBufferA.Index<1 ||
           !Targets.DepthStencil.GetTexture() || !Targets[G.GBufferC.Index].GetTexture() ||
           !Targets[G.GBufferA.Index].GetTexture() || Targets[0].GetTexture()->Desc.NumSamples!=1)return;

        RDG_EVENT_SCOPE_STAT(Graph,SnowfordRoomBounce,"SnowfordRoomBounce");
        auto Buffer=[&Graph](const auto& Array,const TCHAR* Label,TRefCountPtr<FRDGPooledBuffer>& Cached)
        {
            if(Cached)return Graph.CreateSRV(Graph.RegisterExternalBuffer(Cached));
            auto* Upload=CreateStructuredBuffer(Graph,Label,MakeArrayView(Array));
            Cached=Graph.ConvertToExternalBuffer(Upload);
            return Graph.CreateSRV(Upload);
        };
        auto* P=Graph.AllocParameters<FSnowfordBouncePS::FParameters>();
        P->View=View.ViewUniformBuffer;
        P->Depth=Targets.DepthStencil.GetTexture();
        P->Albedo=Targets[G.GBufferC.Index].GetTexture();
        P->Normals=Targets[G.GBufferA.Index].GetTexture();
        P->Samples=Buffer(Data->Samples,TEXT("Snowford.Occlusion"),SampleBuffer);
        P->Lots=Buffer(Data->Lots,TEXT("Snowford.Lots"),LotBuffer);
        P->Rooms=Buffer(Parameters,TEXT("Snowford.Rooms"),RoomBuffer);
        P->Grid=FVector4f(Data->MinCell.X,Data->MinCell.Y,Data->Extent.X,Data->Extent.Y);
        P->Translation=FVector3f(View.ViewMatrices.GetPreViewTranslation());
        P->CellSize=FSnowfordOcclusion::CellSize;
        P->RenderTargets[0]=FRenderTargetBinding(Targets[0].GetTexture(),ERenderTargetLoadAction::ELoad);
        const auto* Shaders=GetGlobalShaderMap(View.GetFeatureLevel());
        TShaderMapRef<FSnowfordBouncePS> Shader(Shaders);
        FPixelShaderUtils::AddFullscreenPass(Graph,Shaders,RDG_EVENT_NAME("SnowfordRoomBounce"),Shader,P,
            UE::FXRenderingUtils::GetRawViewRectUnsafe(View),
            TStaticBlendState<CW_RGB,BO_Add,BF_One,BF_One>::GetRHI());
    }

private:
    TAtomic<bool> bEnabled{false};
    TSharedRef<const FSnowfordOcclusion> Data;
    TArray<FVector4f> Parameters;
    TRefCountPtr<FRDGPooledBuffer> SampleBuffer,LotBuffer,RoomBuffer;
};
}

TSharedPtr<ISnowfordIndirect> ISnowfordIndirect::Create(UWorld* World,TSharedRef<const FSnowfordOcclusion> Data)
{
    return FSceneViewExtensions::NewExtension<FSnowfordLightView>(World,Data);
}
