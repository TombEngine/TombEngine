#pragma once

// Runtime settings of the dust storm: a screen-space raymarched sand layer in the outdoor air, driven by the wind.
// It is drawn after the scene geometry so the depth buffer clamps the march, and shows only where rain and snow
// would.

namespace TEN::Renderer::DustStorm
{
	struct DustStormSettings
	{
		bool Enabled = false;

		float Density   = 0.65f; // [0,2] Overall opacity multiplier.
		float MinHeight = 0.0f;  // [0,1] Normalized base height (0 = ground).
		float MaxHeight = 0.65f; // [0,1] Normalized cap height (1 = top of the weather column).
		float ColorR    = 0.85f;
		float ColorG    = 0.65f;
		float ColorB    = 0.50f;

		float WindSpeedScale = 1.0f; // [0,4]  Scale of the base wind coupling.
		float Turbulence     = 1.0f; // [0,2]  Noise intensity multiplier.
		int   StepCount      = 7;    // [3,12] Raymarch steps, capped by the sky quality.
	};
}
