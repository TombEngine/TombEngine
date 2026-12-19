#pragma once

// Runtime settings of the screen-space god rays. The rays follow the lens flare sun and the volumetric cloud
// occlusion automatically; only a few controls are exposed.

namespace TEN::Renderer::GodRay
{
	struct GodRaySettings
	{
		bool  Enabled         = true;

		float Length          = 0.779f;  // [0.05, 1.5] Max ray reach in UV space.
		float Intensity       = 0.139f;  // [0.0, 3.0]  Overall brightness multiplier.
		float Decay           = 0.9433f; // [0.90, 1.0] Per-sample exponential decay.
		int   SampleCount     = 58;      // [16, 128]   Radial sample count.
		float Softness        = 3.0f;    // [0.1, 3.0]  Sun glow source falloff scale.
		float AutoStrengthMix = 1.0f;    // [0.0, 1.0]  Blend between manual (0) and automatic (1) strength.
	};
}
