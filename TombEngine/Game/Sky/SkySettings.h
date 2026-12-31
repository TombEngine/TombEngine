#pragma once

#include "Renderer/Sky/AtmosphericSkySettings.h"
#include "Renderer/Sky/AuroraSettings.h"
#include "Renderer/Sky/DustStormSettings.h"
#include "Renderer/Sky/GodRaySettings.h"
#include "Renderer/Sky/MoonSettings.h"
#include "Renderer/Sky/UnderwaterSkySettings.h"

// Settings of the dynamic sky owned by the game: atmospheric scattering, moon, aurora, underwater sky, god rays and
// dust storm, set by the sky cloud system, weather presets, scripts and the sky debug window. The animation of the
// aurora and underwater sky advances once per game tick; the renderer reads all of it and blends the animation time
// between the last two ticks.

namespace TEN::Sky
{
	using TEN::Renderer::AtmosphericSkySettings;
	using TEN::Renderer::Aurora::AuroraSettings;
	using TEN::Renderer::DustStorm::DustStormSettings;
	using TEN::Renderer::GodRay::GodRaySettings;
	using TEN::Renderer::Moon::MoonSettings;
	using TEN::Renderer::UnderwaterSky::UnderwaterSkySettings;

	struct SkyAnimationState
	{
		float AuroraTime			   = 0.0f; // Accumulated aurora animation time, in seconds.
		float PrevAuroraTime		   = 0.0f;
		float AuroraPresetFade		   = 0.0f; // [0, 1] fade of the aurora preset, linear.
		float AuroraPresetFadeDuration = 5.0f; // Fade in and out time of the aurora preset, in seconds.
		float UnderwaterTime		   = 0.0f; // Accumulated underwater wave time, scaled by the wave speed.
		float PrevUnderwaterTime	   = 0.0f;
		float UnderwaterPresetFade	   = 0.0f; // 0 or 1: the underwater preset switches instantly.
	};

	AtmosphericSkySettings& GetAtmosphericSkySettings();
	MoonSettings&			GetMoonSettings();
	AuroraSettings&			GetAuroraSettings();
	UnderwaterSkySettings&	GetUnderwaterSkySettings();
	GodRaySettings&			GetGodRaySettings();
	DustStormSettings&		GetDustStormSettings();
	SkyAnimationState&		GetSkyAnimationState();

	// Advances the preset fades and animation times of the aurora and underwater sky by one game tick, and enables
	// them from the presets of the sky cloud system.
	void UpdateSkyAnimation();

	// Sun elevation is sin(pitch): 1 at the zenith, 0 at the horizon, -1 at the nadir.
	float GetSunElevation();
	float ComputeDayNightBlend(float sunElevation);
	float ComputeStarfieldVisibility(float sunElevation);
	float ComputeMoonVisibility(float sunElevation);

	// 1 for a full moon (opposite the sun), 0 for a new moon (toward the sun).
	float ComputeMoonPhase(const Vector3& sunDir, const Vector3& moonDir);
}
