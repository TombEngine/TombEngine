#pragma once

#include "Math/Constants.h"
#include "Renderer/Sky/AtmosphericSkySettings.h"

// Runtime settings of the moon: appearance, position, glow and moon god rays. The phase follows the angle between
// the sun and the moon, so no texture swap is needed.

namespace TEN::Renderer::Moon
{
	using namespace TEN::Math::Library;

	struct MoonGodRaySettings
	{
		bool  Enabled      = true;

		float Length       = 0.242f;  // [0.05, 1.5] Max ray reach in UV space.
		float Intensity    = 0.005f;  // [0.0, 1.0]  Overall brightness (dimmer than sun).
		float Decay        = 0.9593f; // [0.90, 1.0] Per-sample exponential decay.
		int   SampleCount  = 43;      // [16, 128]   Radial sample count.
		float Softness     = 3.0f;    // [0.1, 3.0]  Moon glow source falloff.
		float AutoStrength = 1.0f;    // [0.0, 1.0]  Blend between manual and auto strength.
	};

	struct MoonSettings
	{
		bool Enabled = true;

		// Position in degrees, same convention as the sun.
		float Pitch = 45.0f;   // [-10, 90] Elevation angle (90 = zenith, 0 = horizon).
		float Yaw   = 180.0f;  // [0, 360]  Compass direction.

		// Appearance.
		float DiskSize      = 1.4f;  // [0.1, 10] Apparent half-angle in degrees.
		float DiskIntensity = 8.0f;  // [1, 100]  Brightness before tone mapping.
		float BaseColorR    = 0.75f; // [0, 1]    Moon surface base color.
		float BaseColorG    = 0.80f;
		float BaseColorB    = 0.90f;

		// Glow around the moon.
		float GlowIntensity = 0.162f; // [0, 2]   Halo brightness.
		float GlowFalloff   = 100.0f; // [1, 100] How quickly the glow fades from the moon center.

		// Moonlight on clouds.
		float CloudLightIntensity = 0.089f; // [0, 2]   Direct moonlight on clouds at night.
		float CloudAmbientBoost   = 0.285f; // [0, 0.5] Additional ambient for moonlit clouds.

		MoonGodRaySettings GodRays;
	};

	// Direction toward the moon in the Y-down world, where a positive pitch has a negative Y.
	inline Vector3 GetMoonDirection(const MoonSettings& moon)
	{
		return GetSkyDirection(moon.Pitch * (PI / 180.0f), moon.Yaw * (PI / 180.0f));
	}

	// Smoothstep of the phase: 1 at full moon, 0 at new moon.
	inline float GetMoonPhaseBrightness(float phase)
	{
		return (phase * phase * (3.0f - 2.0f * phase));
	}
}
