#include "framework.h"
#include "Game/Sky/SkySettings.h"

#include "Game/control/control.h"
#include "Game/Sky/SkyCloudSystem.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Scripting/Include/ScriptInterfaceLevel.h"
#include "Specific/clock.h"

namespace TEN::Sky
{
	static auto AtmosphericSky = AtmosphericSkySettings{};
	static auto Moon		   = MoonSettings{};
	static auto Aurora		   = AuroraSettings{};
	static auto UnderwaterSky  = UnderwaterSkySettings{};
	static auto GodRays		   = GodRaySettings{};
	static auto DustStorm	   = DustStormSettings{};
	static auto Animation	   = SkyAnimationState{};

	AtmosphericSkySettings& GetAtmosphericSkySettings()
	{
		return AtmosphericSky;
	}

	MoonSettings& GetMoonSettings()
	{
		return Moon;
	}

	AuroraSettings& GetAuroraSettings()
	{
		return Aurora;
	}

	UnderwaterSkySettings& GetUnderwaterSkySettings()
	{
		return UnderwaterSky;
	}

	GodRaySettings& GetGodRaySettings()
	{
		return GodRays;
	}

	DustStormSettings& GetDustStormSettings()
	{
		return DustStorm;
	}

	SkyAnimationState& GetSkyAnimationState()
	{
		return Animation;
	}

	// Sun elevation of the level lens flare, which the sky uses as the sun; levels without it keep a high sun.
	float GetSunElevation()
	{
		constexpr auto SHORT_TO_RAD = PI_MUL_2 / 65536.0f;

		const auto* level = g_GameFlow->GetLevel(CurrentLevel);
		if (!level->GetLensFlareEnabled())
			return 1.0f;

		return std::sin((float)level->GetLensFlarePitch() * SHORT_TO_RAD);
	}

	// The aurora fades linearly toward its preset state and stays enabled until the fade out is complete.
	static void UpdateAuroraAnimation()
	{
		bool isWanted = g_SkyCloudSystem.IsAuroraPresetActive();

		float fadeTarget = isWanted ? 1.0f : 0.0f;
		float fadeStep = (Animation.AuroraPresetFadeDuration > 0.0f) ? (DELTA_TIME / Animation.AuroraPresetFadeDuration) : 1.0f;
		if (Animation.AuroraPresetFade < fadeTarget)
		{
			Animation.AuroraPresetFade = std::clamp(Animation.AuroraPresetFade + fadeStep, 0.0f, 1.0f);
		}
		else if (Animation.AuroraPresetFade > fadeTarget)
		{
			Animation.AuroraPresetFade = std::clamp(Animation.AuroraPresetFade - fadeStep, 0.0f, 1.0f);
		}

		Aurora.Enabled = isWanted || (Animation.AuroraPresetFade > 0.001f);
		if (Aurora.Enabled)
			Animation.AuroraTime += DELTA_TIME;
	}

	// The underwater sky switches instantly with its preset.
	static void UpdateUnderwaterSkyAnimation()
	{
		bool isWanted = g_SkyCloudSystem.IsUnderwaterSkyPresetActive();

		Animation.UnderwaterPresetFade = isWanted ? 1.0f : 0.0f;
		UnderwaterSky.Enabled = isWanted;
		if (UnderwaterSky.Enabled)
			Animation.UnderwaterTime += DELTA_TIME * UnderwaterSky.WaveSpeed;
	}

	void UpdateSkyAnimation()
	{
		Animation.PrevAuroraTime = Animation.AuroraTime;
		Animation.PrevUnderwaterTime = Animation.UnderwaterTime;

		UpdateAuroraAnimation();
		UpdateUnderwaterSkyAnimation();

		// Probabilistic preset chains of the sky cloud system blend between day and night weights.
		g_SkyCloudSystem.SetNightBlend(ComputeStarfieldVisibility(GetSunElevation()));
	}

	// Night blend: 0 down to the twilight offset above the horizon, 1 once the sun is low enough, smoothstepped.
	float ComputeDayNightBlend(float sunElevation)
	{
		float nightFactor = std::clamp((-sunElevation + AtmosphericSky.TwilightOffset) * AtmosphericSky.NightBlendSpeed, 0.0f, 1.0f);
		return (nightFactor * nightFactor * (3.0f - 2.0f * nightFactor));
	}

	// Stars fade in at the same time as the moon.
	float ComputeStarfieldVisibility(float sunElevation)
	{
		float twilightStart = AtmosphericSky.TwilightOffset * 0.25f;
		float starFade = std::clamp((-sunElevation + twilightStart) * 3.0f, 0.0f, 1.0f);
		return TEN::Math::Smoothstep(starFade);
	}

	// The moon appears slightly before the stars as the sky darkens.
	float ComputeMoonVisibility(float sunElevation)
	{
		float twilightStart = AtmosphericSky.TwilightOffset * 1.5f;
		float moonFade = std::clamp((-sunElevation + twilightStart) * 3.0f, 0.0f, 1.0f);
		return TEN::Math::Smoothstep(moonFade);
	}

	float ComputeMoonPhase(const Vector3& sunDir, const Vector3& moonDir)
	{
		return (0.5f * (1.0f - sunDir.Dot(moonDir)));
	}
}
