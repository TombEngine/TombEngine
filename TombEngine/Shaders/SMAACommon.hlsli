#ifndef TEN_SMAA_COMMON
#define TEN_SMAA_COMMON

// SMAA 1x (SceneRendererSMAA.cpp) on the shared SMAA library (SMAA.hlsli), in three passes: edge detection,
// blending weights and neighborhood blending. Every texture
// carries its own sampler, so the library macros pass texture and sampler together. The preset is defined by the
// including shader. Vertex offsets are computed in the pixel shaders, which use the shared fullscreen triangle.

#include "./ShaderInterop.hlsli"
#include "./Fullscreen.hlsli"

// Render target metrics, pushed by RenderAntialiasing for the output target size.
TEN_PS_UNIFORMS(SmaaUniforms, 2)
{
    float4 SmaaMetrics; // 1 / width, 1 / height, width, height.
};

// SMAA_CUSTOM_SL selects the porting macros below instead of the library ones for HLSL 3 / 4 or GLSL.
// Texture and sampler are separate objects here, so a texture argument expands to both.
#define SMAA_RT_METRICS SmaaMetrics
#define SMAA_CUSTOM_SL

#define SMAATexture2D(tex) Texture2D tex, SamplerState tex##Sampler
#define SMAATexturePass2D(tex) tex, tex##Sampler
#define SMAASampleLevelZero(tex, coord) tex.SampleLevel(tex##Sampler, coord, 0)
#define SMAASampleLevelZeroPoint(tex, coord) tex.SampleLevel(tex##Sampler, coord, 0)
#define SMAASampleLevelZeroOffset(tex, coord, offset) tex.SampleLevel(tex##Sampler, coord, 0, offset)
#define SMAASample(tex, coord) tex.Sample(tex##Sampler, coord)
#define SMAASamplePoint(tex, coord) tex.Sample(tex##Sampler, coord)
#define SMAASampleOffset(tex, coord, offset) tex.Sample(tex##Sampler, coord, offset)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]
#define SMAATexture2DMS2(tex) Texture2DMS<float4, 2> tex
#define SMAALoad(tex, pos, sample) tex.Load(pos, sample)

#include "SMAA.hlsli"

// Edge detection: Map0 is the image (point sampled). Weights: Map0 edges, Map1 area, Map2 search (linear sampled).
// Neighborhood blending: Map0 is the image, Map1 the weights (linear sampled).
TEN_PS_TEXTURE(Texture2D, Map0, 0);
TEN_PS_TEXTURE(Texture2D, Map1, 1);
TEN_PS_TEXTURE(Texture2D, Map2, 2);

// The vertex stage is the shared fullscreen triangle. The SMAA vertex offsets are recomputed per pixel.
FullscreenPixelInput VS(uint vertexId : SV_VertexID)
{
    return FullscreenVS(vertexId);
}

// Pass 1: color based edge detection into a two channel target (left and top edges). Texels without an
// edge are discarded by the library, so a cleared target and the edge stencil mark where pass 2 runs.
float4 PSEdgeDetection(FullscreenPixelInput input) : SV_Target
{
    float4 offset[3];
    SMAAEdgeDetectionVS(input.UV, offset);
    return float4(SMAAColorEdgeDetectionPS(input.UV, offset, SMAATexturePass2D(Map0)), 0.0f, 0.0f);
}

// Pass 2: computes the blending weights of each edge pixel from the edges, the precomputed area texture
// and the search texture. The last argument is the subsample indices, zero for plain SMAA 1x.
float4 PSBlendingWeight(FullscreenPixelInput input) : SV_Target
{
    float2 pixelCoord;
    float4 offset[3];
    SMAABlendingWeightCalculationVS(input.UV, pixelCoord, offset);
    return SMAABlendingWeightCalculationPS(input.UV, pixelCoord, offset, SMAATexturePass2D(Map0), SMAATexturePass2D(Map1), SMAATexturePass2D(Map2), 0.0f);
}

// Pass 3: blends each pixel with its neighbors by the weights of pass 2 and writes the antialiased image.
float4 PSNeighborhoodBlending(FullscreenPixelInput input) : SV_Target
{
    float4 offset;
    SMAANeighborhoodBlendingVS(input.UV, offset);
    return SMAANeighborhoodBlendingPS(input.UV, offset, SMAATexturePass2D(Map0), SMAATexturePass2D(Map1));
}

float4 PSNeighborhoodBlendingOpaque(FullscreenPixelInput input) : SV_Target
{
    // A zero bilinear sample means every weight in the nonnegative 2x2 footprint is zero.
    float2 neighborhoodCenter = input.UV + 0.5f * SMAA_RT_METRICS.xy;
    float4 weights = SMAASampleLevelZero(Map1, neighborhoodCenter);
    [branch]
    if (all(weights == 0.0f))
        return float4(Map0.Load(int3(int2(input.Position.xy), 0)).rgb, 1.0f);

    return float4(PSNeighborhoodBlending(input).rgb, 1.0f);
}

#endif // TEN_SMAA_COMMON
