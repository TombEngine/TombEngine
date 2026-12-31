#pragma once

// Runtime settings of the underwater sky, which replaces the atmospheric sky dome with a water surface seen from
// below: animated wave caustics overhead, a dark pit below the water line and light shafts toward the sun. It
// shares cloud layer A with the aurora, so the two presets are mutually exclusive.

namespace TEN::Renderer::UnderwaterSky
{
	struct UnderwaterSkySettings
	{
		bool  Enabled   = false;
		float Intensity = 1.0f; // [0, 3] Overall brightness multiplier.

		// Waves.
		float WaveSize           = 1.0f; // [0.1, 5] Spatial scale of the caustics.
		float WaveSpeed          = 0.4f; // [0, 3]   Animation drift speed.
		float WaveSharpness      = 2.5f; // [0.5, 8] Contrast of the caustic ridges.
		float DistortionAmount   = 2.2f; // [0.5, 8] Frequency of the UV distortion; higher is denser.
		float DistortionStrength = 1.0f; // [0, 2]   Distortion amplitude multiplier.

		// Water color, cyan by default.
		float ColorR = 0.10f;
		float ColorG = 0.45f;
		float ColorB = 0.65f;

		// Geometry.
		float LayerHeight       = 0.35f; // [0.05, 1.0] Water line as a hemisphere fraction (0 = horizon, 1 = zenith).
		float HorizonSoftness   = 0.20f; // [0.01, 1.0] Fade width around the water line.
		float DepthFadeStrength = 1.3f;  // [0.1, 4.0]  How quickly looking down fades into the pit.

		// Light shafts toward the sun.
		float CausticStrength = 1.8f;  // [0, 4]  Brightness of the caustic peaks.
		float ShaftStrength   = 1.2f;  // [0, 4]  Brightness of the shafts piercing the surface.
		float ShaftSharpness  = 12.0f; // [1, 64] Tightness of the cone around the sun direction.

		// Underwater god rays, independent from the regular god ray settings.
		float RayLength      = 0.65f;  // [0.05, 1.5] March reach in UV space.
		float RayDecay       = 0.966f; // [0.90, 1.0] Per-sample exponential decay.
		float RayIntensity   = 2.5f;   // [0.0, 8.0]  Final brightness multiplier.
		int   RaySampleCount = 48;     // [8, 128]    Radial sample count.
	};
}
