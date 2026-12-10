#pragma once

// Runtime settings of the procedural aurora (northern lights), drawn with the atmospheric sky dome and sent to the
// GPU in its uniform block. The aurora shows only at night and during twilight.

namespace TEN::Renderer::Aurora
{
	// Indices of the color gradients in AtmosphericSkyCore.hlsli.
	enum class AuroraColorPreset
	{
		GreenClassic,        // Green dominant.
		GreenPurple,         // Green and purple.
		GreenRedTips,        // Green with red tips at the top.
		BluePurple,          // Blue and purple, a rare aurora.
		StrongMulticolor,    // Full multicolor display.
		TurquoiseBluePurple, // Turquoise bottom, blue middle, purple top.

		Count
	};

	struct AuroraSettings
	{
		bool  Enabled    = false;
		float Intensity  = 1.0f;   // [0, 3]       Overall brightness multiplier.
		float Brightness = 1.5f;   // [0, 5]       Base brightness of the bands.
		float Height     = 0.45f;  // [0.05, 1.0]  Ceiling as a hemisphere fraction (0 = horizon, 1 = zenith).
		float Spread     = 0.6f;   // [0.1, 1]     Horizontal noise spread across the dome.
		float Speed      = 0.679f; // [0, 2]       Animation drift speed.

		// Color.
		int   ColorPreset    = 0;    // [0, 5] AuroraColorPreset index.
		float ColorIntensity = 1.0f; // [0, 3] Color vibrancy multiplier.
		float Saturation     = 1.0f; // [0, 2] 1 = normal, 0 = grayscale.

		// Custom bottom and top colors that replace the preset gradient. The defaults match GreenClassic.
		bool  UseCustomColor       = false;
		float CustomColorBottom[3] = { 0.1f, 0.8f, 0.2f };
		float CustomColorTop[3]    = { 0.05f, 0.4f, 0.1f };

		// Shape.
		float BandSharpness      = 2.0f; // [0.5, 8]  Sharpness of the bands.
		float NoiseScale         = 1.0f; // [0.1, 5]  Scale of the noise pattern.
		float VerticalStretch    = 3.0f; // [0.5, 10] Vertical elongation of the curtains.
		float DistortionStrength = 0.3f; // [0, 1]    Wave warping of the noise.

		// Visibility.
		float NightFadeThreshold = 0.1f; // [0, 0.5] Sun elevation below which the aurora appears.
		float HorizonFade        = 1.0f; // [0, 2]   How quickly the aurora fades near the horizon.
		float SunSuppressionStr  = 8.0f; // [1, 20]  How strongly sunlight suppresses the aurora.

		int   LayerCount = 3;    // [1, 5] Number of overlapping bands.
		float Softness   = 0.5f; // [0, 1] Overall softness of the effect.
	};
}
