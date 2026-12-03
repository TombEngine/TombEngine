// ============================================================================
// RendererAtmosphericSky.cpp - Atmospheric sky dome CPU preparation.
//
// Fills the atmospheric sky uniform block (CAtmosphericSkyBuffer) once per frame:
//   - Sun direction and color from the level lens flare
//   - Day/night blend, starfield and moon visibility, moon phase
//   - Aurora and underwater sky parameters and preset fades
//
// Called from PrepareAtmosphericSky() in RendererSkyEffects.cpp; the scene
// renderer pushes the block as pixel uniforms of the dome, aurora and
// sun/moon disc passes.
// ============================================================================

#include "framework.h"
#include "Game/Sky/SkySettings.h"
#include "Renderer/Renderer.h"

#include "Game/Sky/SkyCloudSystem.h"
#include "Math/Utils.h"
#include "Renderer/ConstantBuffers/AtmosphericSkyBuffer.h"
#include "Renderer/Sky/AtmosphericSkySettings.h"
#include "Renderer/Sky/AuroraSettings.h"
#include "Renderer/Sky/MoonSettings.h"
#include "Renderer/Sky/SkyQuality.h"
#include "Renderer/Sky/UnderwaterSkySettings.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Scripting/Include/ScriptInterfaceLevel.h"
#include "Scripting/Internal/TEN/Flow/Level/FlowLevel.h"
#include "Specific/level.h"
#include "Specific/trutils.h"

using namespace TEN::Renderer::ConstantBuffers;
using namespace TEN::Sky;

namespace TEN::Renderer
{
	void Renderer::UpdateAtmosphericSkyBuffer(RenderView& renderView)
	{
		const auto& settings = GetAtmosphericSkySettings();

		// --- Compute sun direction and color from lens flare system ---
		// TEN uses Y-down: negative Y = up. Default sun direction points upward.
		Vector3 sunDir(0.0f, -1.0f, 0.0f);  // Default: high sun (pointing up in Y-down space).
		Vector3 sunColor(1.0f, 0.95f, 0.85f);
		float   sunElevation = 1.0f;

		auto* levelPtr = g_GameFlow->GetLevel(CurrentLevel);
		if (levelPtr->GetLensFlareEnabled())
		{
			// GetLensFlarePitch/Yaw return TEN short angles (65536 = 360 degrees).
			constexpr float SHORT_TO_RAD = (PI_MUL_2 / 65536.0f);
			float pitch = (float)levelPtr->GetLensFlarePitch() * SHORT_TO_RAD;
			float yaw   = (float)levelPtr->GetLensFlareYaw()   * SHORT_TO_RAD;

			// Build direction in TEN Y-down space: negate Y so that a sun
			// above the horizon (positive pitch) has negative Y (= up in TEN).
			sunDir = Vector3(
				std::cos(pitch) * std::sin(yaw),
				-std::sin(pitch),
				std::cos(pitch) * std::cos(yaw));
			sunDir.Normalize();

			// Sun elevation: positive = above horizon (used for day/night blend).
			sunElevation = std::sin(pitch);

			auto flareColor = levelPtr->GetLensFlareEvaluatedColor();
			sunColor = Vector3(flareColor.x, flareColor.y, flareColor.z);
		}

		float dayNightBlend = ComputeDayNightBlend(sunElevation);
		float starfieldVis  = ComputeStarfieldVisibility(sunElevation);

		// --- Pre-compute moon data ---
		// Done before the uniform fill so phaseBrightness is available to modulate NightSkyBrightness.
		const auto& moon  = GetMoonSettings();
		float moonPitchRad    = moon.Pitch * (PI / 180.0f);
		float moonYawRad      = moon.Yaw   * (PI / 180.0f);
		Vector3 moonDir(
			std::cos(moonPitchRad) * std::sin(moonYawRad),
			-std::sin(moonPitchRad),
			std::cos(moonPitchRad) * std::cos(moonYawRad));
		moonDir.Normalize();
		float moonElevation   = std::sin(moonPitchRad);
		float moonPhase       = ComputeMoonPhase(sunDir, moonDir);
		// Phase brightness: full moon (phase~1) = 1, new moon (phase~0) = 0 (smoothstep).
		float phaseBrightness = moonPhase * moonPhase * (3.0f - 2.0f * moonPhase);
		float moonVisibility  = moon.Enabled ? ComputeMoonVisibility(sunElevation) : 0.0f;
		// Moon color: base color tinted slightly by sun warmth on the lit side.
		float sunTint = 0.15f * phaseBrightness;
		Vector3 moonColor(
			moon.BaseColorR + sunColor.x * sunTint,
			moon.BaseColorG + sunColor.y * sunTint,
			moon.BaseColorB + sunColor.z * sunTint);

		// --- Fill uniform block ---
		_stAtmosphericSky.SkyQualityLevel = (float)GetCurrentSkyQuality();
		_stAtmosphericSky.SunDirection    = sunDir;
		_stAtmosphericSky.SunElevation    = sunElevation;

		_stAtmosphericSky.SunColor        = sunColor;
		_stAtmosphericSky.DayNightBlend   = dayNightBlend;

		_stAtmosphericSky.SkyColor        = Vector3(settings.SkyColorR, settings.SkyColorG, settings.SkyColorB);
		_stAtmosphericSky.Density         = settings.Density;

		_stAtmosphericSky.ZenithOffset          = settings.ZenithOffset;
		_stAtmosphericSky.MultiScatterPhase     = settings.MultiScatterPhase;
		_stAtmosphericSky.AnisotropicIntensity  = settings.AnisotropicIntensity;
		_stAtmosphericSky.MieIntensity          = settings.MieIntensity;

		_stAtmosphericSky.RayleighIntensity     = settings.RayleighIntensity;
		_stAtmosphericSky.SunGlowIntensity      = settings.SunGlowIntensity;
		_stAtmosphericSky.HorizonDarkeningStr   = settings.HorizonDarkeningStr;
		_stAtmosphericSky.ExposureMultiplier    = settings.ExposureMultiplier;

		// NightSkyBrightness scales with moon phase:
		//   full moon  (phaseBrightness = 1) -> settings.NightSkyBrightness     (max)
		//   new moon   (phaseBrightness = 0) -> 5% of settings value           (minimal ambient)
		float nightBrightness = moon.Enabled
			? settings.NightSkyBrightness * (0.05f + 0.95f * phaseBrightness)
			: settings.NightSkyBrightness;
		_stAtmosphericSky.NightSkyBrightness    = nightBrightness;
		_stAtmosphericSky.StarfieldVisibility   = starfieldVis;
		_stAtmosphericSky.TwilightOffset        = settings.TwilightOffset;
		_stAtmosphericSky.NightBlendSpeed       = settings.NightBlendSpeed;

		_stAtmosphericSky.ViewSize     = Vector2((float)_screenWidth, (float)_screenHeight);
		_stAtmosphericSky.InvViewSize  = Vector2(1.0f / (float)_screenWidth, 1.0f / (float)_screenHeight);

		_stAtmosphericSky.SunElevationRampSpeed = settings.SunElevationRampSpeed;
		_stAtmosphericSky.SunWarmInfluence      = settings.SunWarmInfluence;

		// Pre-compute cos(half_angle) on CPU to avoid a cos() call per pixel in the shader.
		_stAtmosphericSky.SunDiskCosRadius  = std::cos(settings.SunDiskSize * (PI / 180.0f));
		_stAtmosphericSky.SunDiskIntensity  = settings.SunDiskIntensity;

		// --- Moon uniforms ---
		// Direction, phase, visibility and color are all pre-computed above.
		_stAtmosphericSky.MoonDirection      = moonDir;
		_stAtmosphericSky.MoonElevation      = moonElevation;
		_stAtmosphericSky.MoonColor          = moonColor;
		_stAtmosphericSky.MoonPhase          = moonPhase;
		_stAtmosphericSky.MoonDiskCosRadius  = std::cos(moon.DiskSize * (PI / 180.0f));
		_stAtmosphericSky.MoonDiskIntensity  = moon.DiskIntensity;
		_stAtmosphericSky.MoonGlowIntensity  = moon.GlowIntensity;
		_stAtmosphericSky.MoonGlowFalloff    = moon.GlowFalloff;
		_stAtmosphericSky.MoonEnabled        = moon.Enabled ? 1.0f : 0.0f;
		_stAtmosphericSky.MoonPhaseBrightness = phaseBrightness;
		_stAtmosphericSky.MoonVisibility     = moonVisibility;
		_stAtmosphericSky.AtmoSkyEnabled     = settings.Enabled ? 1.0f : 0.0f;

		// --- Aurora uniforms ---
		// The preset fade, the enabled state and the animation time advance with the game ticks (SkySettings.cpp).
		const auto& aurora = GetAuroraSettings();
		const auto& animation = GetSkyAnimationState();
		float interpolationFactor = g_FrameClock.GetInterpolationFactor(true);

		// Aurora visibility: computed from sun elevation, similar to starfield.
		// Fully visible at night, fades out during twilight, invisible during day.
		float auroraVisibility = 0.0f;
		if (aurora.Enabled)
		{
			float auroraFade = std::clamp((-sunElevation + aurora.NightFadeThreshold) * aurora.SunSuppressionStr, 0.0f, 1.0f);
			auroraVisibility = TEN::Math::Smoothstep(auroraFade);

			// Apply preset fade (smoothstepped) as an additional multiplier.
			auroraVisibility *= TEN::Math::Smoothstep(animation.AuroraPresetFade);
		}

		_stAtmosphericSky.AuroraEnabled          = aurora.Enabled ? 1.0f : 0.0f;
		_stAtmosphericSky.AuroraIntensity         = aurora.Intensity;
		_stAtmosphericSky.AuroraBrightness        = aurora.Brightness;
		_stAtmosphericSky.AuroraHeight            = aurora.Height;
		_stAtmosphericSky.AuroraSpread            = aurora.Spread;
		_stAtmosphericSky.AuroraSpeed             = aurora.Speed;
		_stAtmosphericSky.AuroraBandSharpness     = aurora.BandSharpness;
		_stAtmosphericSky.AuroraNoiseScale        = aurora.NoiseScale;
		_stAtmosphericSky.AuroraVerticalStretch   = aurora.VerticalStretch;
		_stAtmosphericSky.AuroraDistortionStr     = aurora.DistortionStrength;
		_stAtmosphericSky.AuroraLayerCount        = (float)std::max(1, aurora.LayerCount);
		_stAtmosphericSky.AuroraSoftness          = aurora.Softness;
		_stAtmosphericSky.AuroraColorPreset       = (float)aurora.ColorPreset;
		_stAtmosphericSky.AuroraColorIntensity    = aurora.ColorIntensity;
		_stAtmosphericSky.AuroraSaturation        = aurora.Saturation;
		_stAtmosphericSky.AuroraVisibility        = auroraVisibility;
		_stAtmosphericSky.AuroraNightFadeThreshold = aurora.NightFadeThreshold;
		_stAtmosphericSky.AuroraHorizonFade       = aurora.HorizonFade;
		_stAtmosphericSky.AuroraSunSuppressionStr = aurora.SunSuppressionStr;
		_stAtmosphericSky.AuroraTime              = Lerp(animation.PrevAuroraTime, animation.AuroraTime, interpolationFactor);
		_stAtmosphericSky.AuroraUseCustomColor    = aurora.UseCustomColor ? 1.0f : 0.0f;
		_stAtmosphericSky.AuroraCustomBottomR     = aurora.CustomColorBottom[0];
		_stAtmosphericSky.AuroraCustomBottomG     = aurora.CustomColorBottom[1];
		_stAtmosphericSky.AuroraCustomBottomB     = aurora.CustomColorBottom[2];
		_stAtmosphericSky.AuroraCustomTopR        = aurora.CustomColorTop[0];
		_stAtmosphericSky.AuroraCustomTopG        = aurora.CustomColorTop[1];
		_stAtmosphericSky.AuroraCustomTopB        = aurora.CustomColorTop[2];

		// Cloud disc occlusion: 1 - transmittance, clamped. Suppresses sun disc in shader
		// when clouds cover the sun position (prev-frame readback, 1-frame latency is fine).
		// Use combined dual-layer transmittance (Beer-Lambert product of both layers).
		float cloudTransmittance = g_SkyCloudSystem.GetCombinedCloudTransmittance();
		_stAtmosphericSky.CloudDiscOcclusion = 1.0f - cloudTransmittance;

		// --- Horizon ground color ---
		_stAtmosphericSky.HorizonColorR = settings.HorizonColorR;
		_stAtmosphericSky.HorizonColorG = settings.HorizonColorG;
		_stAtmosphericSky.HorizonColorB = settings.HorizonColorB;

		// --- Underwater sky uniforms ---
		{
			const auto& uw = GetUnderwaterSkySettings();
			float visibility = uw.Enabled ? animation.UnderwaterPresetFade : 0.0f;

			// Reuse existing global wind from the cloud system so underwater wave
			// drift follows the same direction users already configure in the wind tab.
			auto windA = g_SkyCloudSystem.GetCloudARenderSettings();
			auto windB = g_SkyCloudSystem.GetCloudBRenderSettings();
			Vector2 windDir = windA.WindDirection;

			if (windDir.LengthSquared() < 0.0001f)
				windDir = windB.WindDirection;

			if (windDir.LengthSquared() > 0.0001f)
				windDir.Normalize();
			else
				windDir = Vector2(1.0f, 0.0f);

			_stAtmosphericSky.UnderwaterSkyEnabled      = uw.Enabled ? 1.0f : 0.0f;
			_stAtmosphericSky.UnderwaterSkyVisibility   = visibility;
			_stAtmosphericSky.UnderwaterTime            = Lerp(animation.PrevUnderwaterTime, animation.UnderwaterTime, interpolationFactor);
			_stAtmosphericSky.UnderwaterIntensity       = uw.Intensity;
			_stAtmosphericSky.UnderwaterWaveSize        = uw.WaveSize;
			_stAtmosphericSky.UnderwaterWaveSpeed       = uw.WaveSpeed;
			_stAtmosphericSky.UnderwaterWaveSharpness   = uw.WaveSharpness;
			_stAtmosphericSky.UnderwaterDistortionAmount = uw.DistortionAmount;
			_stAtmosphericSky.UnderwaterDistortionStrength = uw.DistortionStrength;
			_stAtmosphericSky.UnderwaterWindDirX        = windDir.x;
			_stAtmosphericSky.UnderwaterWindDirY        = windDir.y;
			_stAtmosphericSky.UnderwaterColorR          = uw.ColorR;
			_stAtmosphericSky.UnderwaterColorG          = uw.ColorG;
			_stAtmosphericSky.UnderwaterColorB          = uw.ColorB;
			_stAtmosphericSky.UnderwaterLayerHeight     = uw.LayerHeight;
			_stAtmosphericSky.UnderwaterHorizonSoftness = uw.HorizonSoftness;
			_stAtmosphericSky.UnderwaterDepthFadeStr    = uw.DepthFadeStrength;
			_stAtmosphericSky.UnderwaterCausticStrength = uw.CausticStrength;
			_stAtmosphericSky.UnderwaterShaftStrength   = uw.ShaftStrength;
			_stAtmosphericSky.UnderwaterShaftSharpness  = uw.ShaftSharpness;
		}

	}

}
