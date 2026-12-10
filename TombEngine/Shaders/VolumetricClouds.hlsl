// TEN_SHADER: Vertex VS samplers=0 storage_textures=0 storage_buffers=0 uniform_buffers=0
// TEN_SHADER: Pixel PS samplers=5 storage_textures=0 storage_buffers=0 uniform_buffers=4 options=CLOUD_LOW_QUALITY,CLOUD_NO_LIGHTNING,CLOUD_NO_MORPH
// TEN_SHADER: Pixel PSCloudComposite samplers=2 storage_textures=0 storage_buffers=0 uniform_buffers=4
// TEN_SHADER: Pixel PSCloudOcclusion samplers=5 storage_textures=0 storage_buffers=0 uniform_buffers=4

// Volumetric clouds (SceneRendererSky.cpp), implemented in VolumetricCloudsCore.hlsli: raymarch, composite and sun
// occlusion passes, with the CBVolumetricCloud uniform block in slot 2 and the camera values it reads in slot 3.

#include "./ShaderInterop.hlsli"
#include "./Fullscreen.hlsli"

// Used by the Henyey-Greenstein phase function.
#define PI 3.1415926535897932384626433832795028841971693993751058209749445923

// Camera values used to rebuild view rays and anchor the clouds to the camera. CamPositionWS is the world
// position of the camera.
TEN_PS_UNIFORMS(CloudCameraUniforms, 3)
{
    float4x4 InverseView;
    float4x4 InverseProjection;
    float4   CamPositionWS;
};

#define TEN_VOLUMETRIC_CLOUD_UNIFORMS TEN_PS_UNIFORMS(CBVolumetricCloud, 2)
#include "CBVolumetricCloud.hlsli"

// Raymarch pass: history and noise textures. Perlin and value retain their separate 3D textures.
// Curl and other fixed-height samples read the prefiltered XZ plane instead.
TEN_PS_TEXTURE(Texture2D, CloudTexture, 0);
TEN_PS_TEXTURE(Texture3D<float>, CloudNoisePerlin, 1);
TEN_PS_TEXTURE(Texture2D<float2>, CloudWorley2D, 2);
TEN_PS_TEXTURE(Texture3D<float>, CloudNoiseValue, 3);
TEN_PS_TEXTURE(Texture2D<float4>, CloudNoisePlane, 4);

// Composite pass: cloud layer and scene copy. The sun occlusion pass reads the cloud layer and the noise textures.
TEN_PS_TEXTURE(Texture2D, SceneColorTexture, 0);
TEN_PS_TEXTURE(Texture2D, SceneBackgroundTex, 1);

// Names expected by VolumetricCloudsCore.hlsli.
#define SceneColorSamp      SceneColorTextureSampler
#define CloudHistorySamp    CloudTextureSampler
#define SceneBackgroundSamp SceneBackgroundTexSampler
#define NoiseSamp2D         CloudWorley2DSampler

struct VSOutput
{
    float4 Position     : SV_POSITION;
    float2 UV           : TEXCOORD0;
    float4 PositionCopy : TEXCOORD1;
};

// Fullscreen triangle on the far plane; PositionCopy passes the clip position to the pixel shaders.
VSOutput VS(uint vertexId : SV_VertexID)
{
    FullscreenPixelInput fullscreen = FullscreenVS(vertexId);

    VSOutput output;
    output.Position = float4(fullscreen.Position.xy, 1.0f, 1.0f);
    output.UV = fullscreen.UV;
    output.PositionCopy = output.Position;
    return output;
}

#include "VolumetricCloudsCore.hlsli"
