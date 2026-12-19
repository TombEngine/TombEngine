#pragma once

#include "Math/SimpleMath.h"

// Runtime settings of the atmospheric sky dome, copied into the CAtmosphericSkyBuffer uniform block every frame.
// Several cloud lighting values live here too, so the clouds follow the sky. Defaults match the reference shader.

namespace TEN::Renderer
{
	using namespace TEN::Math::Library;

	struct AtmosphericSkySettings
	{
		bool Enabled = false; // When false, the classic bitmap sky is used instead.

		// Scattering.
		float SkyColorR            = 0.065f; // [0,1]   Base sky color (Rayleigh tint).
		float SkyColorG            = 0.145f;
		float SkyColorB            = 0.422f;
		float Density              = 0.470f; // [0.1,3] Atmospheric density factor.
		float ZenithOffset         = 0.039f; // [0,0.5] Vertical offset of the zenith density.
		float MultiScatterPhase    = 0.902f; // [0,1]   Sun elevation influence of multiple scattering.
		float AnisotropicIntensity = 0.0f;   // [0,2]   Mie anisotropic scattering strength.

		// Glow and brightness.
		float MieIntensity        = 0.0f;   // [0,5]   Mie glow disk intensity around the sun.
		float RayleighIntensity   = 0.0f;   // [0,5]   Rayleigh brightness multiplier.
		float SunGlowIntensity    = 0.248f; // [0,10]  Broad sun glow intensity.
		float HorizonDarkeningStr = 0.656f; // [0.1,5] Horizon darkening exponent.
		float ExposureMultiplier  = 2.032f; // [0.1,5] Tone mapping exposure.

		// Night sky.
		float NightSkyBrightness = 5.0f;    // [0,5]   Night sky base brightness.
		float TwilightOffset     = 0.0387f; // [0,0.3] Sun elevation where twilight starts (radians).
		float NightBlendSpeed    = 6.29f;   // [1,20]  How quickly night blends in.

		// Sun lighting of the volumetric clouds.
		float CloudSunLightIntensity      = 1.0f;   // [0,5]   Direct sunlight on clouds.
		float CloudAmbientIntensity       = 0.0f;   // [0,2]   Ambient light on clouds.
		float CloudSilverliningStrength   = 0.40f;  // [0,3]   Silver lining forward scattering.
		float CloudForwardScatterStrength = 0.60f;  // [0,3]   Broad Henyey-Greenstein forward scattering.
		float CloudLightAbsorption        = 1.10f;  // [0.1,5] Beer-Lambert absorption coefficient.
		float CloudSunWarmthInfluence     = 0.30f;  // [0,1]   How much the sun color tints the clouds.
		float CloudTwilightAmbient        = 0.432f; // [0,1]   Twilight ambient contribution.
		float CloudNightAmbient           = 0.0f;   // [0,0.5] Minimum night ambient.

		// Sun color ramp from white at the zenith to the warm lens flare color at the horizon. A ramp speed of 1
		// removes the tint at 90 degrees of elevation, 2 at 30 degrees.
		float SunElevationRampSpeed = 5.0f; // [0.1,5] Higher values start the white zone lower.
		float SunWarmInfluence      = 1.0f; // [0,1]   Maximum weight of the sun color at the horizon.

		// Sun disk drawn by the scattering pass, so the horizon band darkens its lower half when it sets.
		float SunDiskSize      = 1.62f; // [0.1,10] Apparent half-angle in degrees.
		float SunDiskIntensity = 4.1f;  // [1,200]  Brightness before tone mapping.

		// Warm sunset light on cloud undersides when the sun is low.
		float SunsetUndersideIntensity  = 2.881f; // [0,3]   Overall brightness.
		float SunsetUndersideSpread     = 4.0f;   // [0.5,4] Angular spread around the sun direction; higher is wider.
		float SunsetUndersideHeightFade = 3.26f;  // [0.5,4] Fade exponent from cloud base to top; higher stays nearer the base.

		// Optional static color that replaces the procedural yellow to magenta gradient, still modulated by the
		// activation envelope and the intensity.
		bool  HasSunsetUndersideColor = false;
		float SunsetUndersideColorR   = 1.0f;
		float SunsetUndersideColorG   = 0.55f;
		float SunsetUndersideColorB   = 0.15f;

		// Color of the band below the horizon; black gives the classic falloff.
		float HorizonColorR = 0.0f;
		float HorizonColorG = 0.0f;
		float HorizonColorB = 0.0f;

		// [0,1] Bottom to top alpha gradient of each horizon mesh layer.
		float HorizonGradientRise[2] = { 0.0f, 0.0f };
	};

	// Direction toward a sky body in the Y-down world, where a positive pitch (radians) has a negative Y.
	inline Vector3 GetSkyDirection(float pitch, float yaw)
	{
		auto direction = Vector3(
			std::cos(pitch) * std::sin(yaw),
			-std::sin(pitch),
			std::cos(pitch) * std::cos(yaw));
		direction.Normalize();
		return direction;
	}

	// Fades the sun color to white as the sun rises, with the gradient of the sky dome.
	inline Vector3 GetWarmSunColor(const Vector3& color, float sunElevation, const AtmosphericSkySettings& settings)
	{
		float sunInfluence = std::max(0.0f, 1.0f - sunElevation * settings.SunElevationRampSpeed);
		float blend = sunInfluence * settings.SunWarmInfluence;
		return Vector3(
			1.0f + (color.x - 1.0f) * blend,
			1.0f + (color.y - 1.0f) * blend,
			1.0f + (color.z - 1.0f) * blend);
	}
}
