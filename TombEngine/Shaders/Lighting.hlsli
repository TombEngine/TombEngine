#ifndef TEN_LIGHTING
#define TEN_LIGHTING

// Light model of the room and object shaders: diffuse point, spot, sun and shadow lights with linear
// attenuation between In and Out (world units), plus specular terms. Light lists are slices of the frame light
// buffer: rooms pass offset and count per room, object instances store them in their instance data.

#include "./Common.hlsli"

// Values of GpuLight.Type, written by SceneRenderer::ToGpuLight.
#define LT_SUN    0
#define LT_POINT  1
#define LT_SPOT   2
#define LT_SHADOW 3

// A light count holds the count in the low 16 bits (LT_MASK) and one bit per present light type from bit 31 down.
#define LT_MASK        0xFFFF
#define LIGHTS_PER_DRAW_MAX 256 // Loop bound: a corrupted count must not hang the GPU (Vulkan loses the device).
#define LT_MASK_SUN    (1 << (31 - LT_SUN))
#define LT_MASK_POINT  (1 << (31 - LT_POINT))
#define LT_MASK_SPOT   (1 << (31 - LT_SPOT))
#define LT_MASK_SHADOW (1 << (31 - LT_SHADOW))

// ROOM_LIGHT_COEFF scales the room light contribution. SPEC_FACTOR is the base specular exponent.
#define ROOM_LIGHT_COEFF 0.7f
#define SPEC_FACTOR      64.0f

// Smallest attenuation range: lights with equal inner and outer bounds fall off as a step instead of dividing by zero,
// whose NaN saturate filters on D3D but not on GLSL and MSL.
#define LIGHT_RANGE_MIN 0.001f

// Attenuation range kept away from zero with its sign, so levels with inverted bounds keep their legacy falloff.
float GetSafeLightRange(float range)
{
    return (abs(range) < LIGHT_RANGE_MIN) ? LIGHT_RANGE_MIN : range;
}

// Linear attenuation, full at In and zero at Out, times the Lambert term.
float GetPointLightFalloff(float3 position, float3 normal, GpuLight light)
{
    float3 lightVector = light.Position - position;
    float  distance = length(lightVector);
    float3 lightDirection = normalize(lightVector);

    float attenuation = saturate((light.Out - distance) / GetSafeLightRange(light.Out - light.In));
    float d = saturate(dot(normal, lightDirection));
    return attenuation * d;
}

float3 DoPointLight(float3 position, float3 normal, GpuLight light)
{
    return saturate(light.Color * light.Intensity * GetPointLightFalloff(position, normal, light));
}

// Shadow lights darken the ambient term (see CombineLights in Objects.hlsl): one third uniform and two thirds
// directional, using the red channel of the color as strength.
float3 DoShadowLight(float3 position, float3 normal, GpuLight light)
{
    float3 lightVector = light.Position - position;
    float distance = length(lightVector);
    float3 lightDirection = normalize(lightVector);

    float attenuation = saturate((light.Out - distance) / GetSafeLightRange(light.Out - light.In));
    float d = saturate(dot(normal, lightDirection));

    float absolute = light.Color.x * light.Intensity * attenuation;
    float directional = absolute * d;

    return saturate((absolute * 0.33f) + (directional * 0.66f)) * 2.0f;
}

// Angular falloff between the cosines of the outer and inner cone angles.
float GetSpotLightFalloff(float3 position, float3 normal, GpuLight light)
{
    float3 lightVector = position - light.Position;
    float  distance = length(lightVector);
    float3 lightDirection = normalize(lightVector);

    float cosine = dot(lightDirection, light.Direction);
    float angleAttenuation = saturate((cosine - light.OutRange) / GetSafeLightRange(light.InRange - light.OutRange));
    float distanceAttenuation = saturate((light.Out - distance) / GetSafeLightRange(light.Out - light.In));

    float d = saturate(dot(normal, -lightDirection));
    return angleAttenuation * distanceAttenuation * d;
}

float3 DoSpotLight(float3 position, float3 normal, GpuLight light)
{
    return saturate(light.Color * light.Intensity * GetSpotLightFalloff(position, normal, light));
}

// Direction points from the light toward the scene.
float3 DoDirectionalLight(float3 normal, GpuLight light)
{
    float d = saturate(dot(-light.Direction, normal));
    return light.Color * light.Intensity * d;
}

// Specular terms. A positive strength (vertex sheen) overrides the material specular intensity and
// roughness. The model uses the camera direction rather than the per-pixel view vector.

// Smoother surfaces get a larger exponent, so a tighter highlight.
float RoughnessToExponentMultiplier(float roughness)
{
    float gloss = 1.0f - max(saturate(roughness), 0.04f);
    return lerp(0.04f, 4.0f, gloss * gloss);
}

// m is 1 when a positive strength (vertex sheen) is given: the exponent is then strength times SPEC_FACTOR instead of
// // the one derived from the roughness.
float GetSpecularTerm(float3 lightDirection, float3 normal, float3 cameraDirection, float strength, float roughness)
{
    float m = saturate(sign(strength));
    float exponentMultiplier = lerp(RoughnessToExponentMultiplier(roughness), 1.0f, m);
    float exponent = max(lerp(1.0f, strength, m) * SPEC_FACTOR * exponentMultiplier, 1.0f);
    return pow(saturate(dot(cameraDirection, reflect(lightDirection, normal))), exponent);
}

// A vertex sheen forces full intensity, otherwise the material specular scales the light intensity.
float GetSpecularIntensity(GpuLight light, float strength, float specular)
{
    return lerp(saturate(specular), 1.0f, saturate(sign(strength))) * light.Intensity;
}

// Specular attenuation is linear from the light position to Out, without the inner range of the diffuse term.
float3 DoSpecularPoint(float3 position, float3 normal, float3 cameraDirection, GpuLight light, float strength, float specular, float roughness)
{
    float attenuation = saturate((light.Out - distance(light.Position, position)) / max(light.Out, 0.001f));
    float3 lightDirection = normalize(light.Position - position);
    return attenuation * GetSpecularTerm(lightDirection, normal, cameraDirection, strength, roughness) * light.Color * GetSpecularIntensity(light, strength, specular);
}

float3 DoSpecularSun(float3 normal, float3 cameraDirection, GpuLight light, float strength, float specular, float roughness)
{
    float3 lightDirection = -normalize(light.Direction);
    return GetSpecularTerm(lightDirection, normal, cameraDirection, strength, roughness) * light.Color * GetSpecularIntensity(light, strength, specular);
}

float3 DoSpecularSpot(float3 position, float3 normal, float3 cameraDirection, GpuLight light, float strength, float specular, float roughness)
{
    float lightDistance = distance(light.Position, position);
    float3 lightDirection = normalize(light.Position - position);

    float cosine = dot(-lightDirection, light.Direction);
    float angleAttenuation = saturate((cosine - light.OutRange) / GetSafeLightRange(light.InRange - light.OutRange));
    float distanceAttenuation = saturate((light.Out - lightDistance) / GetSafeLightRange(light.Out - light.In));

    return angleAttenuation * distanceAttenuation * GetSpecularTerm(lightDirection, normal, cameraDirection, strength, roughness) *
           light.Color * GetSpecularIntensity(light, strength, specular);
}

#endif // TEN_LIGHTING
