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
// Only the shared, static field for muzzle smoke, tactical screens and
// small-arms impacts remains. There are no explosion solver permutations.
class FCombatDetailCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FCombatDetailCS);
    SHADER_USE_PARAMETER_STRUCT(FCombatDetailCS,FGlobalShader);
public:
    BEGIN_SHADER_PARAMETER_STRUCT(FParameters,)
        SHADER_PARAMETER(FVector3f, InvSize)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, WriteFlowLight)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform,ERHIFeatureLevel::SM5);
    }
};
IMPLEMENT_GLOBAL_SHADER(FCombatDetailCS,"/Project/Combat/ImpactGas.usf","MainCS",SF_Compute);
}

bool ImpactVolume::Available()
{
    return FApp::CanEverRender() && !GUsingNullRHI && GMaxRHIFeatureLevel>=ERHIFeatureLevel::SM5;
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
        TShaderMapRef<FCombatDetailCS> Shader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
        auto* Params=Graph.AllocParameters<FCombatDetailCS::FParameters>();
        Params->WriteFlowLight=Graph.CreateUAV(Field);
        const FIntVector Size=Field->Desc.GetSize();
        Params->InvSize=FVector3f(1.f/(Size.X-1),1.f/(Size.Y-1),1.f/(Size.Z-1));
        FComputeShaderUtils::AddPass(Graph,RDG_EVENT_NAME("Impact.BuildEddies"),Shader,Params,
            FComputeShaderUtils::GetGroupCount(Size,FIntVector(8,8,4)));
        Graph.Execute();
    });
}
