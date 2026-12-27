#include "SquirrelCoatCompute.h"

#include "Engine/TextureRenderTarget2D.h"
#include "GlobalShader.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "ShaderParameterStruct.h"
#include "TextureResource.h"

class FSquirrelSkinCS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSquirrelSkinCS);
    SHADER_USE_PARAMETER_STRUCT(FSquirrelSkinCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Motion)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Skin)
        SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<float4>, Vertices)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, Atlas)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
    }
};

class FSquirrelStrandsCS final : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FSquirrelStrandsCS);
    SHADER_USE_PARAMETER_STRUCT(FSquirrelStrandsCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Motion)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Skin)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Roots)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Loose)
        SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, Posed)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, Atlas)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM6);
    }
};

IMPLEMENT_GLOBAL_SHADER(FSquirrelSkinCS, "/SquirrelView/Private/Coat.usf", "Deform", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FSquirrelStrandsCS, "/SquirrelView/Private/Coat.usf", "Strands", SF_Compute);

// Only touched on the rendering thread. One set per world, including PIE.
struct FSquirrelCoatCompute::FBindings
{
    TRefCountPtr<FRDGPooledBuffer> Skin, Roots, Loose;
};

FSquirrelCoatCompute::~FSquirrelCoatCompute()
{
    if (Data)
    {
        ENQUEUE_RENDER_COMMAND(ReleaseSquirrelCoat)(
            [Bindings = MoveTemp(Data)](FRHICommandListImmediate&) mutable { Bindings.Reset(); });
    }
}

bool FSquirrelCoatCompute::Initialize(TArray<FVector4f>&& Skin, TArray<FVector4f>&& Roots,
                                      TArray<FVector4f>&& Loose, FString& Error)
{
    if (GMaxRHIFeatureLevel < ERHIFeatureLevel::SM6 || Skin.IsEmpty() || Roots.IsEmpty() || Loose.IsEmpty())
    {
        Error = TEXT("GPU coat requires SM6 and complete skin, root and strand buffers");
        return false;
    }
    Data = MakeShared<FBindings, ESPMode::ThreadSafe>();
    ENQUEUE_RENDER_COMMAND(BindSquirrelCoat)(
        [Bindings = Data, S = MoveTemp(Skin), R = MoveTemp(Roots), L = MoveTemp(Loose)]
        (FRHICommandListImmediate& RHICmdList) mutable
        {
            FRDGBuilder Graph(RHICmdList);
            Graph.QueueBufferExtraction(CreateStructuredBuffer(Graph, TEXT("Squirrel.Skin"), MoveTemp(S)), &Bindings->Skin);
            Graph.QueueBufferExtraction(CreateStructuredBuffer(Graph, TEXT("Squirrel.Roots"), MoveTemp(R)), &Bindings->Roots);
            Graph.QueueBufferExtraction(CreateStructuredBuffer(Graph, TEXT("Squirrel.Loose"), MoveTemp(L)), &Bindings->Loose);
            Graph.Execute();
        });
    return true;
}

bool FSquirrelCoatCompute::Animate(UTextureRenderTarget2D* Atlas, TConstArrayView<FVector4f> Motion,
                                   FString& Error)
{
    FTextureRenderTargetResource* Target = Atlas ? Atlas->GameThread_GetRenderTargetResource() : nullptr;
    if (!Data || !Target || Motion.Num() != 126)
    {
        Error = TEXT("Missing coat data, atlas or pose");
        return false;
    }

    // Copy exactly 126 float4s. The original array is stack storage on the game thread.
    ENQUEUE_RENDER_COMMAND(AnimateSquirrelCoat)(
        [Bindings = Data, Target, Pose = TArray<FVector4f>(Motion)](FRHICommandListImmediate& RHICmdList) mutable
        {
            const FVector4f Counts = Pose[116];
            const uint32 SkinCount = 2 * uint32(Counts.X);
            const uint32 StrandCount = 2 * uint32(Counts.Y) + uint32(Counts.Z) + uint32(Counts.W);
            FRDGBuilder Graph(RHICmdList);
            auto* Texture = Graph.RegisterExternalTexture(
                CreateRenderTarget(Target->GetRenderTargetTexture(), TEXT("Squirrel.Atlas")));
            auto* Output = Graph.CreateUAV(Texture);
            auto* MotionSRV = Graph.CreateSRV(CreateStructuredBuffer(Graph, TEXT("Squirrel.Motion"), MoveTemp(Pose)));
            auto* SkinSRV = Graph.CreateSRV(Graph.RegisterExternalBuffer(Bindings->Skin));
            auto* Posed = Graph.CreateBuffer(
                FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), SkinCount), TEXT("Squirrel.Posed"));
            FGlobalShaderMap* Shaders = GetGlobalShaderMap(GMaxRHIFeatureLevel);

            auto* Deform = Graph.AllocParameters<FSquirrelSkinCS::FParameters>();
            Deform->Motion = MotionSRV;
            Deform->Skin = SkinSRV;
            Deform->Vertices = Graph.CreateUAV(Posed);
            Deform->Atlas = Output;
            FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("Squirrel.Skin"),
                TShaderMapRef<FSquirrelSkinCS>(Shaders), Deform, FComputeShaderUtils::GetGroupCount(SkinCount, 64u));

            auto* Comb = Graph.AllocParameters<FSquirrelStrandsCS::FParameters>();
            Comb->Motion = MotionSRV;
            Comb->Skin = SkinSRV;
            Comb->Roots = Graph.CreateSRV(Graph.RegisterExternalBuffer(Bindings->Roots));
            Comb->Loose = Graph.CreateSRV(Graph.RegisterExternalBuffer(Bindings->Loose));
            Comb->Posed = Graph.CreateSRV(Posed);
            Comb->Atlas = Output;
            FComputeShaderUtils::AddPass(Graph, RDG_EVENT_NAME("Squirrel.Strands"),
                TShaderMapRef<FSquirrelStrandsCS>(Shaders), Comb, FComputeShaderUtils::GetGroupCount(StrandCount, 64u));

            Graph.SetTextureAccessFinal(Texture, ERHIAccess::SRVMask);
            Graph.Execute();
        });
    return true;
}
