// TEN_SHADER: Vertex VS samplers=0 storage_textures=0 storage_buffers=2 uniform_buffers=4
// TEN_SHADER: Pixel PS samplers=9 storage_textures=0 storage_buffers=4 uniform_buffers=3 options=NO_ALPHA_TEST,NO_NORMAL_MAP,NO_ORSH_MAP,NO_EMISSIVE_MAP
// TEN_SHADER: Pixel PSDepthNormal samplers=9 storage_textures=0 storage_buffers=3 uniform_buffers=3 options=NO_ALPHA_TEST,NO_NORMAL_MAP,NO_ORSH_MAP,NO_EMISSIVE_MAP
// TEN_SHADER: Pixel PSDepthNormalOnly samplers=9 storage_textures=0 storage_buffers=3 uniform_buffers=3 options=NO_ALPHA_TEST,NO_NORMAL_MAP,NO_ORSH_MAP,NO_EMISSIVE_MAP

// Room geometry: baked vertex lighting plus the room's dynamic lights with specular, material maps (normal,
// ORSH, emissive, parallax), animated textures, vertex effects, water refraction and distance fog.
// Screen space ambient occlusion comes from the prepass (PSDepthNormal); shadows from the cube shadow map and
// blob spheres; fog bulbs per vertex; caustics in water rooms; decals; screen and sky reflections of reflective
// materials. Room lights are culled per pixel by the light clusters. PSDepthNormal writes the prepass targets.

#include "./ShaderInterop.hlsli"
#include "./Common.hlsli"
#include "./FrameUniforms.hlsli"
#include "./Lighting.hlsli"
#include "./Materials.hlsli"
#include "./Shadows.hlsli"
#include "./FogBulbs.hlsli"
#include "./Decals.hlsli"

// Vertex storage buffers 0 and 1 hold the animated texture data. Pixel storage buffers: 9 frame lights, 12 light cluster
// // masks (two words per cluster), 10 materials (Materials.hlsli) and 11 decals (Decals.hlsli).
TEN_VS_RAW_BUFFER(GpuAnimatedFrame, AnimatedFrames, 0);
TEN_VS_RAW_BUFFER(GpuAnimatedSet, AnimatedSets, 1);

TEN_PS_RAW_BUFFER(GpuLight, Lights, 9);
TEN_PS_RAW_BUFFER(uint2, LightClusters, 12);

#include "./LightClusters.hlsli"

// Room vertex layout: baked vertex color, packed effects and animation data (decoded in Common.hlsli), smooth normal,
// tangent and flat face normal.
struct VertexInput
{
    TEN_LOCATION(0) float3 Position      : TEXCOORD0;
    TEN_LOCATION(1) float2 UV            : TEXCOORD1;
    TEN_LOCATION(2) float4 Color         : TEXCOORD2;
    TEN_LOCATION(3) uint   Effects       : TEXCOORD3;
    TEN_LOCATION(4) uint   AnimationData : TEXCOORD4;
    TEN_LOCATION(5) float4 Normal        : TEXCOORD5;
    TEN_LOCATION(6) float4 Tangent       : TEXCOORD6;
    TEN_LOCATION(7) float4 FaceNormal    : TEXCOORD7;
};

struct PixelInput
{
    float4 Position                 : SV_POSITION;
    float2 UV                       : TEXCOORD0;
    float4 Color                    : TEXCOORD1;
    float  Fog                      : TEXCOORD2;
    // UVScroll is constant over the draw. FogBulbs holds the accumulated bulb color in xyz and density in w.
    nointerpolation float3 UVScroll : TEXCOORD3;
    float3 WorldPosition            : TEXCOORD4;
    float3 Normal                   : TEXCOORD5;
    float3 Tangent                  : TEXCOORD6;
    float3 Binormal                 : TEXCOORD7;
    float3 FaceNormal               : TEXCOORD8;
    float4 FogBulbs                 : TEXCOORD9;
};

// Depth of a point below the camera relative to the water effect depth, from 0 at the camera height to 1 at that depth.
float GetWaterEffectDepthFactor(float3 position)
{
    float depth = max(0.0f, position.y - CameraPosition.y);
    return saturate(depth / max(WaterEffectDepth, 1.0f));
}

// Applies vertex effects, the refraction wobble of water rooms and animated textures; fog is evaluated per vertex.
PixelInput VS(VertexInput input)
{
    // The weight bit keeps portal vertices still and enables refraction.
    float weight = DecodeWeight(input.Effects);
    float wibble = Wibble(input.Effects, DecodeHash(input.AnimationData), InterpolatedFrame);

    // Vertex movement of water rooms is scaled by the water effect strength and fades in below the camera.
    float moveStrength = 1.0f;
    if (IsWaterRoom)
        moveStrength = (WaterEffectStrength > 0.0f) ? GetWaterEffectDepthFactor(input.Position) * WaterEffectStrength : 0.0f;

    float3 position = Move(input.Position, (weight > 0.0f) ? input.Effects : 0, wibble * moveStrength);

    float4 clipPosition = mul(float4(position, 1.0f), ViewProjection);
    // Water refraction: rooms on the other side of the water surface wobble in clip space, more with distance. Seen
    // from above, the wobble fades in below the camera over the water effect depth.
    if (CameraUnderwater != IsWaterRoom && WaterEffectStrength > 0.0f)
    {
        float depthAttenuation = CameraUnderwater ? 1.0f : smoothstep(0.0f, 1.0f, GetWaterEffectDepthFactor(position));
        float attenuation = depthAttenuation * WaterEffectStrength * weight;
        float factor = (InterpolatedFrame + (position.x + position.z) * 0.2f) * 3.14159265359f / 20.0f;
        clipPosition.x += sin(factor) * (clipPosition.z / 1024.0f) * 3.0f * attenuation;
        clipPosition.y += cos(factor) * (clipPosition.z / 1024.0f) * 3.0f * attenuation;
    }

    PixelInput output;
    output.Position = clipPosition;
    output.UV = input.UV;
    output.UVScroll = float3(0.0f, 0.0f, 0.0f);

    if (AnimatedSetIndex >= 0)
    {
        GpuAnimatedSet set = TEN_LOAD_RAW(GpuAnimatedSet, AnimatedSets, AnimatedSetIndex);
        if (set.Type == ANIM_TYPE_UVROTATE)
        {
            output.UVScroll = GetUVRotateScroll(TEN_LOAD_RAW(GpuAnimatedFrame, AnimatedFrames, set.FirstFrame), set, InterpolatedFrame);
        }
        else
        {
            uint frameIndex = GetAnimatedFrameIndex(set, Frame, DecodeAnimationFrameOffset(input.AnimationData));
            output.UV = GetFrameCorner(TEN_LOAD_RAW(GpuAnimatedFrame, AnimatedFrames, frameIndex), DecodeIndexInPoly(input.Effects));
        }
    }

    output.Color = float4(Glow(input.Color.rgb, input.Effects, wibble), input.Color.a);
    output.WorldPosition = position;
    output.Normal = input.Normal.xyz;
    output.Tangent = input.Tangent.xyz;
    output.Binormal = cross(input.Normal.xyz, input.Tangent.xyz);
    output.FaceNormal = input.FaceNormal.xyz;
    output.FogBulbs = GetFogBulbs(position, CameraPosition, false);
    output.Fog = GetDistanceFog(position, CameraPosition, FogMinDistance, FogMaxDistance);
    return output;
}

// Triplanar projection of the animated caustics texture, brighter on upward facing surfaces.
float3 GetCaustics(float3 position, float3 normal)
{
    // World Y points down, so (0, -1, 0) is up.
    float attenuation = saturate(dot(float3(0.0f, -1.0f, 0.0f), normal));

    float3 blending = normalize(max(abs(normal), 0.00001f));
    blending /= blending.x + blending.y + blending.z;

    // The caustics pattern tiles every 2048 world units.
    float3 p = frac(position / 2048.0f);
    float3 xAxis = CausticsMap.SampleLevel(CausticsMapSampler, CausticsStartUV + p.zy * CausticsSize, 0.0f).rgb;
    float3 yAxis = CausticsMap.SampleLevel(CausticsMapSampler, CausticsStartUV + p.zx * CausticsSize, 0.0f).rgb;
    float3 zAxis = CausticsMap.SampleLevel(CausticsMapSampler, CausticsStartUV + p.yx * CausticsSize, 0.0f).rgb;

    return (xAxis * blending.x + yAxis * blending.y + zAxis * blending.z) * attenuation * 2.0f;
}

// Classic room light model: with mixed light types, point lights get the spot specular term.
// Room lights have no sheen, so without an ORSH map the specular intensity is zero and the terms are left out.
float3 GetRoomLight(GpuLight light, bool onlyPointLights, float3 position, Surface surface)
{
    float3 lighting = float3(0.0f, 0.0f, 0.0f);
    if (onlyPointLights)
    {
        lighting += DoPointLight(position, surface.Normal, light) * COLOR_MODULATION_SCALE * ROOM_LIGHT_COEFF;
#ifndef NO_ORSH_MAP
        lighting += DoSpecularPoint(position, surface.Normal, CameraDirection, light, 0.0f, surface.Specular, surface.Roughness) * COLOR_MODULATION_SCALE;
#endif
    }
    else if (light.Type == LT_POINT || light.Type == LT_SPOT)
    {
        float3 diffuse = (light.Type == LT_POINT) ? DoPointLight(position, surface.Normal, light) : DoSpotLight(position, surface.Normal, light);
        lighting += saturate(diffuse) * COLOR_MODULATION_SCALE * ROOM_LIGHT_COEFF;
#ifndef NO_ORSH_MAP
        lighting += DoSpecularSpot(position, surface.Normal, CameraDirection, light, 0.0f, surface.Specular, surface.Roughness) * COLOR_MODULATION_SCALE * ROOM_LIGHT_COEFF;
#endif
    }

    return lighting;
}

// Lights of one mask word, lowest bit first as in the light list.
float3 GetMaskedRoomLights(uint bits, uint firstLight, bool onlyPointLights, float3 position, Surface surface)
{
    float3 lighting = float3(0.0f, 0.0f, 0.0f);

    [loop]
    while (bits != 0)
    {
        uint light = firstLight + firstbitlow(bits);
        bits &= bits - 1;
        lighting += GetRoomLight(TEN_LOAD_RAW(GpuLight, Lights, LightOffset + light), onlyPointLights, position, surface);
    }

    return lighting;
}

// Baked vertex light darkened by shadows, plus the dynamic room lights; decals darken and caustics brighten the
// result, and the emissive is added last.
float3 GetRoomLighting(float3 vertexColor, float3 position, Surface surface, float3 tangent, float3 binormal)
{
    float3 lighting = vertexColor * COLOR_MODULATION_SCALE;
    lighting = DoShadow(position, surface.Normal, lighting, -2.5f, BlendMode);

    // The bounds of the shadow spheres skip the per sphere tests for most pixels.
    [branch]
    if (BlobShadowBoundsMin.w == 0.0f || (!any(position < BlobShadowBoundsMin.xyz) && !any(position > BlobShadowBoundsMax.xyz)))
        lighting = DoBlobShadows(position, lighting);

    // The light type mask in the high bits tells whether the room has only point lights, which skips the type checks.
    uint count = min(LightCount & LT_MASK, LIGHTS_PER_DRAW_MAX);
    bool onlyPointLights = (LightCount & ~LT_MASK) == LT_MASK_POINT;

    // Only the lights reaching the light cluster of the position are evaluated.
    uint2 mask;
    if (count > 0 && count <= LIGHT_CLUSTER_LIGHTS_MAX && GetClusterLightMask(position, mask))
    {
        lighting += GetMaskedRoomLights(mask.x, 0, onlyPointLights, position, surface);
        lighting += GetMaskedRoomLights(mask.y, 32, onlyPointLights, position, surface);
    }
    else
    {
        for (uint i = 0; i < count; i++)
            lighting += GetRoomLight(TEN_LOAD_RAW(GpuLight, Lights, LightOffset + i), onlyPointLights, position, surface);
    }

    if (DecalCount > 0)
        lighting *= 1.0f - GetDecalMask(position, tangent, binormal, DecalOffset, DecalCount);

    if (IsCausticsRoom)
        lighting += GetCaustics(position, surface.Normal);

    return lighting + surface.Emissive;
}

// Material surface, reflections, lighting, ambient occlusion, fog bulbs and finally distance fog.
float4 PS(PixelInput input) : SV_TARGET
{
    GpuMaterial material = TEN_LOAD_RAW(GpuMaterial, Materials, MaterialIndex);
    Surface surface = SampleSurface(material, ApplyUVScroll(input.UV, input.UVScroll), AlphaThreshold, input.WorldPosition, PixelCameraPosition,
                                    input.Normal, input.Tangent, input.Binormal, input.FaceNormal);
    // Reflections use mostly the flat face normal, so that normal maps do not break up the reflected image.
    surface.Color.rgb = ApplyReflections(material, surface.Color.rgb, input.WorldPosition, PixelCameraPosition,
                                         normalize(lerp(input.FaceNormal, surface.Normal, 0.1f)), surface.Specular, View,
                                         InverseViewportSize.y / InverseViewportSize.x);

    float occlusion = surface.Occlusion * GetAmbientOcclusion(material, input.Position.xy * InverseViewportSize, AmbientOcclusionExponent, BlendMode, surface.Color.a);
    // Fog bulb density darkens the lighting before the bulb color is added.
    float3 lighting = GetRoomLighting(input.Color.rgb, input.WorldPosition, surface, input.Tangent, input.Binormal) - input.FogBulbs.w;
    float4 color = float4(saturate(surface.Color.rgb * lighting * occlusion), surface.Color.a);
    // These blend modes use the unmodulated fog colors.
    [branch]
    if (BlendMode == BLENDMODE_OPAQUE || BlendMode == BLENDMODE_ALPHATEST || BlendMode == BLENDMODE_ALPHABLEND)
    {
        color.rgb += saturate(input.FogBulbs.rgb);
        float fogAlpha = BlendMode == BLENDMODE_ALPHABLEND ? color.a : min(FogColor.w, color.a);
        return lerp(color, float4(FogColor.rgb, fogAlpha), input.Fog);
    }

    color = ApplyFogBulbs(color, input.FogBulbs.rgb, BlendMode);
    float4 result = ApplyDistanceFog(color, FogColor, input.Fog, BlendMode);
    if (BlendMode == BLENDMODE_DISTORTION)
        return EncodeDistortionPayload(result, dot(input.WorldPosition - PixelCameraPosition, CameraDirection), 1.0f);

    return result;
}

// Prepass variant: samples the same parallax and alpha test as PS, so that both agree on the cut-out texels.
PrepassOutput PSDepthNormal(PixelInput input)
{
    float3 emissive;
    float3 normal = SampleSurfaceNormal(TEN_LOAD_RAW(GpuMaterial, Materials, MaterialIndex), ApplyUVScroll(input.UV, input.UVScroll), AlphaThreshold, input.WorldPosition,
                                        PixelCameraPosition, input.Normal, input.Tangent, input.Binormal, input.FaceNormal, emissive);
    return GetPrepassOutput(EncodeViewNormal(normal, View), emissive, input.Fog, IsOutdoorRoom != 0, input.Position.z);
}

float4 PSDepthNormalOnly(PixelInput input) : SV_Target0
{
    return PSDepthNormal(input).Normal;
}
