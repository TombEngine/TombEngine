#pragma once

// Single user-facing quality setting that scales the sky effects: volumetric cloud steps, render scale and
// temporal reuse, god ray samples, dust storm steps and the sky dome. High keeps the authored values; Low and
// Medium cap the most expensive per-pixel work.

namespace TEN
{
	enum class AtmosphericSkyQuality
	{
		Low    = 0,
		Medium = 1,
		High   = 2,

		Count
	};

	// Caps of the effects whose cost is set by the author.
	struct SkyQualityCaps
	{
		int GodRaySampleCountMax  = 128;
		int DustStormStepCountMax = 12;
	};

	inline SkyQualityCaps GetSkyQualityCaps(AtmosphericSkyQuality quality)
	{
		switch (quality)
		{
		case AtmosphericSkyQuality::Low:
			return SkyQualityCaps{ 20, 4 };

		case AtmosphericSkyQuality::Medium:
			return SkyQualityCaps{ 40, 7 };

		case AtmosphericSkyQuality::High:
		default:
			return SkyQualityCaps{ 128, 12 };
		}
	}

	// Implemented in its own module so callers need not include the configuration header, whose Windows headers
	// define min and max macros that break std::min and std::max.
	AtmosphericSkyQuality GetCurrentSkyQuality();
}
