#ifndef TEN_SHADOWS
#define TEN_SHADOWS

// Shadows of the room and object shaders: a cube shadow map for the shadow casting light, stored as six depth layers
// and filtered with hardware comparison (3x3 bilinear PCF), and blob shadows from up to 16 spheres around the player
// and creatures.

#include "./ShaderInterop.hlsli"
#include "./Common.hlsli"
#include "./Lighting.hlsli"

// SHADOW_INTENSITY is the darkening of a fully shadowed surface. SHADOW_BLUR is the half extent of the PCF kernel in
// texels: 1 gives 3x3 bilinear comparisons, which cover the 4x4 texels of the former 5x5 point taps.
#define SHADOW_INTENSITY 0.6f
#define SHADOW_BLUR      1.0f

// Instances receiving shadows have this bit in their light count.
#define SHADOWABLE_MASK (1 << 16)

TEN_PS_UNIFORMS(ShadowUniforms, 2)
{
    TEN_SHADOW_UNIFORMS
};

// Cube faces as depth array layers, in the order of LightViewProjections (-X, +X, -Y, +Y, +Z, -Z), sampled with a
// LessOrEqual comparison sampler: 1 where the position is lit.
TEN_PS_COMPARISON_TEXTURE(Texture2DArray, ShadowMap, 5);

// Each sphere darkens linearly toward its center; overlapping spheres combine multiplicatively.
float3 DoBlobShadows(float3 position, float3 lighting)
{
    float shadowFactor = 1.0f;

    for (int i = 0; i < min(SphereCount, SHADOW_SPHERES_MAX); i++)
    {
        float distanceToCenter = distance(position, Spheres[i].xyz);
        float inside = 1.0f - step(Spheres[i].w, distanceToCenter);
        float factor = (1.0f - saturate(distanceToCenter / Spheres[i].w)) * inside;
        shadowFactor -= factor * shadowFactor;
    }

    return lighting * saturate(1.0f - (1.0f - saturate(shadowFactor)) * (SHADOW_INTENSITY * 0.5f));
}

// Cube face of the shadow map that contains a direction from the light, in the layer order of LightViewProjections.
uint GetShadowFace(float3 direction)
{
    float3 axis = abs(direction);
    if (axis.x >= axis.y && axis.x >= axis.z)
        return (direction.x < 0.0f) ? 0 : 1;

    if (axis.y >= axis.z)
        return (direction.y < 0.0f) ? 2 : 3;

    return (direction.z > 0.0f) ? 4 : 5;
}

// Lit fraction of the position on its cube face, filtered by 3x3 bilinear comparisons; 1 beyond the light range, on
// faces without casters and outside the caster rectangle of the face, where every tap would read cleared texels.
float GetShadowVisibility(float3 position)
{
    uint face = GetShadowFace(position - ShadowLight.Position);
    if ((ShadowFaceMask & (1 << face)) == 0)
        return 1.0f;

    float4 lightClip = mul(float4(position, 1.0f), LightViewProjections[face]);
    if (lightClip.w <= 0.0f)
        return 1.0f;

    lightClip.xyz /= lightClip.w;
    if (lightClip.z < 0.0f || lightClip.z > 1.0f)
        return 1.0f;

    float2 uv = float2(lightClip.x * 0.5f + 0.5f, lightClip.y * -0.5f + 0.5f);
    float4 casterBounds = ShadowFaceBounds[face];
    if (any(uv < casterBounds.xy) || any(uv > casterBounds.zw))
        return 1.0f;

    float texel = SHADOW_BLUR / ShadowMapSize;

    float sum = 0.0f;
    [unroll]
    for (int y = -1; y <= 1; y++)
    {
        [unroll]
        for (int x = -1; x <= 1; x++)
            sum += ShadowMap.SampleCmpLevelZero(ShadowMapSampler, float3(uv + float2(x, y) * texel, face), lightClip.z);
    }

    return sum / 9.0f;
}

// Filters the cube face that contains the position. Surfaces facing away from the light fade out of the shadow by the
// bias, and the darkening scales with the light's own contribution.
// bias is the facing term below which the surface fades out of the shadow: rooms pass -2.5 and objects -0.5.
float3 DoShadow(float3 position, float3 normal, float3 lighting, float bias, uint blendMode)
{
    if (!CastShadows)
        return lighting;

    if (blendMode != BLENDMODE_OPAQUE && blendMode != BLENDMODE_ALPHATEST && blendMode != BLENDMODE_ALPHABLEND)
        return lighting;

    float3 lightDirection = normalize(ShadowLight.Position - position);
    float facingFactor = saturate((dot(normal, lightDirection) - bias) / (1.0f - bias + 0.001f));
    float shadowFactor = lerp(1.0f, GetShadowVisibility(position), facingFactor);

    // Only point and spot lights cast shadows; the darkening follows the contribution of the light at the position.
    float lightFactor = 0.0f;
    if (ShadowLight.Type == LT_POINT)
        lightFactor = saturate(ShadowLight.Intensity * GetPointLightFalloff(position, normal, ShadowLight));
    else if (ShadowLight.Type == LT_SPOT)
        lightFactor = saturate(ShadowLight.Intensity * GetSpotLightFalloff(position, normal, ShadowLight));
    else
        return lighting;

    return lighting * saturate(1.0f - (1.0f - shadowFactor) * SHADOW_INTENSITY * lightFactor);
}

#endif // TEN_SHADOWS
