// Screen-space god ray CPU preparation. Fills the god ray uniform block (CGodRayBuffer) once per frame:
//   - Ray source (sun, or moon at night) direction, screen position and color.
//   - Automatic strength from elevation, cloud coverage and camera facing.
//   - Underwater shaft parameters when the underwater sky is visible.
//
// Called from PrepareGodRays() in RendererSkyEffects.cpp; the scene renderer replays the recorded
// Backend::GodRayDraw with these uniforms.

#include "framework.h"
#include "Game/Sky/SkySettings.h"
#include "Renderer/Renderer.h"

#include "Game/Sky/SkyCloudSystem.h"
#include "Renderer/ConstantBuffers/GodRayBuffer.h"
#include "Renderer/Sky/GodRaySettings.h"
#include "Renderer/Sky/MoonSettings.h"
#include "Renderer/Sky/SkyQuality.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Scripting/Include/ScriptInterfaceLevel.h"
#include "Scripting/Internal/TEN/Flow/Level/FlowLevel.h"
#include "Specific/level.h"
#include "Specific/trutils.h"

using namespace TEN::Sky;
using namespace TEN::Renderer::ConstantBuffers;
using namespace TEN::Renderer::GodRay;

namespace TEN::Renderer
{
	// Screen UV of a ray source behind the camera or too far off screen; PrepareGodRays skips the draw.
	constexpr auto GOD_RAY_SOURCE_HIDDEN = -10.0f;

	// Rays are slightly stronger when the source is low, since sunset is the most dramatic time for them, and need
	// cloud gaps: the coverage factor saturates at a third of coverage.
	static float ComputeGodRayAutoStrength(float sunElevation, float cloudCoverage)
	{
		float elevFactor = std::max(1.0f - sunElevation * 0.6f, 0.3f);
		float coverageFactor = std::clamp(cloudCoverage * 3.0f, 0.0f, 1.0f);
		return (elevFactor * coverageFactor);
	}

	// Projects a world position to screen UV. Positions behind the camera, or beyond 10 NDC units where near
	// clipped positions lose precision, return the hidden sentinel. The shader fades off screen sources smoothly.
	static Vector2 ProjectRaySource(const Vector3& position, const Matrix& viewProjection)
	{
		auto clip = Vector4::Transform(Vector4(position.x, position.y, position.z, 1.0f), viewProjection);
		if (clip.w > 0.0001f)
		{
			float ndcX = clip.x / clip.w;
			float ndcY = clip.y / clip.w;
			if (std::abs(ndcX) <= 10.0f && std::abs(ndcY) <= 10.0f)
				return Vector2(ndcX * 0.5f + 0.5f, ndcY * -0.5f + 0.5f);
		}

		return Vector2(GOD_RAY_SOURCE_HIDDEN, GOD_RAY_SOURCE_HIDDEN);
	}

	// Coverage of an active cloud layer. Aurora layers are not clouds and must not boost the rays.
	static float GetLayerCoverage(int layer)
	{
		bool isActive = (layer == 0) ? g_SkyCloudSystem.IsCloudAActive() : g_SkyCloudSystem.IsCloudBActive();
		if (!isActive)
			return 0.0f;

		auto settings = (layer == 0) ? g_SkyCloudSystem.GetCloudARenderSettings() : g_SkyCloudSystem.GetCloudBRenderSettings();
		if (settings.CloudType == (int)CloudCategory::Aurora)
			return 0.0f;

		return settings.Coverage;
	}

	// Fills _stGodRay for the frame: picks the sun or the moon as ray source, projects it to the screen and scales
	// the strength by facing, elevation and cloud or underwater sky coverage.
	void Renderer::UpdateGodRayBuffer(RenderView& renderView)
	{
		const auto& settings = TEN::Sky::GetGodRaySettings();
		const auto& moon = TEN::Sky::GetMoonSettings();
		const auto& underwater = TEN::Sky::GetUnderwaterSkySettings();

		// Sun from the level lens flare, or else from the cloud light direction.
		auto sunDir = Vector3(0.0f, -1.0f, 0.0f);
		auto sunColor = Vector3(1.0f, 0.95f, 0.85f);
		float sunElevation = 1.0f;

		auto* levelPtr = g_GameFlow->GetLevel(CurrentLevel);
		if (levelPtr->GetLensFlareEnabled())
		{
			constexpr auto SHORT_TO_RAD = PI_MUL_2 / 65536.0f;
			float pitch = (float)levelPtr->GetLensFlarePitch() * SHORT_TO_RAD;
			float yaw = (float)levelPtr->GetLensFlareYaw() * SHORT_TO_RAD;

			sunDir = GetSkyDirection(pitch, yaw);
			sunElevation = std::sin(pitch);

			auto flareColor = levelPtr->GetLensFlareEvaluatedColor();
			sunColor = Vector3(flareColor.x, flareColor.y, flareColor.z);
		}
		else
		{
			sunDir = _stVolumetricCloud.LightDirection;
			if (sunDir.LengthSquared() > 0.001f)
			{
				sunDir.Normalize();
				sunElevation = -sunDir.y;
			}
		}

		// At night the moon becomes the ray source, with its own settings.
		float dayNightBlend = TEN::Sky::ComputeDayNightBlend(sunElevation);
		bool useMoonRays = moon.Enabled && moon.GodRays.Enabled && dayNightBlend > 0.5f;

		auto rayDir = sunDir;
		auto rayColor = sunColor;
		auto rayScreenUV = Vector2(GOD_RAY_SOURCE_HIDDEN, GOD_RAY_SOURCE_HIDDEN);
		float rayLength, rayIntensity, rayDecay, raySoftness, rayAutoMix;
		int raySampleCount;

		if (useMoonRays)
		{
			rayDir = Moon::GetMoonDirection(moon);

			float phaseBrightness = Moon::GetMoonPhaseBrightness(TEN::Sky::ComputeMoonPhase(sunDir, rayDir));
			rayColor = Vector3(moon.BaseColorR, moon.BaseColorG, moon.BaseColorB) * phaseBrightness;

			rayLength = moon.GodRays.Length;
			rayIntensity = moon.GodRays.Intensity * phaseBrightness;
			rayDecay = moon.GodRays.Decay;
			raySampleCount = moon.GodRays.SampleCount;
			raySoftness = moon.GodRays.Softness;
			rayAutoMix = moon.GodRays.AutoStrength;
		}
		else
		{
			rayLength = settings.Length;
			rayIntensity = settings.Intensity;
			rayDecay = settings.Decay;
			raySampleCount = settings.SampleCount;
			raySoftness = settings.Softness;
			rayAutoMix = settings.AutoStrengthMix;
		}

		// The sun uses the global lens flare position; otherwise a virtual source far along the ray direction.
		if (!useMoonRays && !renderView.LensFlaresToDraw.empty() && renderView.LensFlaresToDraw[0].IsGlobal)
			rayScreenUV = ProjectRaySource(renderView.LensFlaresToDraw[0].Position, renderView.Camera.ViewProjection);

		if (rayScreenUV.x < -5.0f && rayDir.LengthSquared() > 0.001f)
		{
			constexpr auto VIRTUAL_SUN_DIST = 500000.0f;
			rayScreenUV = ProjectRaySource(renderView.Camera.WorldPosition + rayDir * VIRTUAL_SUN_DIST, renderView.Camera.ViewProjection);
		}

		// Mute the rays smoothly as the camera turns away from the source.
		float rayFacingDot = rayDir.Dot(renderView.Camera.WorldDirection);
		float rayFacingFade = std::clamp((rayFacingDot - (-0.25f)) / (0.15f - (-0.25f)), 0.0f, 1.0f);
		rayFacingFade = rayFacingFade * rayFacingFade * (3.0f - 2.0f * rayFacingFade);

		float cloudCoverage = std::max(GetLayerCoverage(0), GetLayerCoverage(1));

		// The underwater sky occludes the sun like a cloud layer, so rays emerge from the bright Snell's window
		// without volumetric clouds. 0.5 is the peak of the shader's breakup parabola 4x(1 - x).
		float underwaterVis = _stAtmosphericSky.UnderwaterSkyVisibility;
		if (underwaterVis > 0.001f)
			cloudCoverage = std::max(cloudCoverage, 0.5f * underwaterVis);

		float rayElevation = useMoonRays ? std::sin(moon.Pitch * (PI / 180.0f)) : sunElevation;
		float autoStrength = ComputeGodRayAutoStrength(rayElevation, cloudCoverage);

		// Fade out as the source sets below the horizon.
		float belowHorizonFade = std::clamp(1.0f + rayElevation * 8.0f, 0.0f, 1.0f);
		belowHorizonFade = belowHorizonFade * belowHorizonFade * (3.0f - 2.0f * belowHorizonFade);

		float finalAutoStrength = (1.0f + (autoStrength - 1.0f) * rayAutoMix) * rayFacingFade * belowHorizonFade;

		// Through the water surface the rays shine even with a low sun, at the strength of the shaft setting.
		bool isUnderwaterShaft = underwaterVis > 0.001f && !useMoonRays;
		if (isUnderwaterShaft)
			finalAutoStrength = std::max(finalAutoStrength, underwaterVis * underwater.ShaftStrength * rayFacingFade);

		auto caps = GetSkyQualityCaps(GetCurrentSkyQuality());

		_stGodRay.SunScreenPos = rayScreenUV;
		_stGodRay.RayLength = rayLength;
		_stGodRay.Intensity = rayIntensity;
		_stGodRay.Decay = rayDecay;
		_stGodRay.SampleCount = std::min(raySampleCount, caps.GodRaySampleCountMax);
		_stGodRay.SunElevation = rayElevation;
		_stGodRay.AutoStrength = finalAutoStrength;
		_stGodRay.SunColor = useMoonRays ? rayColor : GetWarmSunColor(rayColor, sunElevation, TEN::Sky::GetAtmosphericSkySettings());
		_stGodRay.Softness = raySoftness;

		auto screenRes = GetScreenResolution().ToVector2();
		_stGodRay.ViewSize = screenRes;
		_stGodRay.InvViewSize = Vector2::One / screenRes;

		// Underwater, the shader marches a procedural wave mask instead of the empty cloud occlusion mask, drifting
		// with the wind of the atmospheric sky uniforms.
		if (isUnderwaterShaft)
		{
			_stGodRay.UnderwaterShaftActive = 1.0f;
			_stGodRay.UnderwaterShaftBrightness = underwaterVis * underwater.ShaftStrength;
			_stGodRay.UnderwaterShaftTime = _stAtmosphericSky.UnderwaterTime;
			_stGodRay.UnderwaterShaftSharpness = std::max(0.25f, underwater.ShaftSharpness);
			_stGodRay.UnderwaterWindX = _stAtmosphericSky.UnderwaterWindDirX;
			_stGodRay.UnderwaterWindY = _stAtmosphericSky.UnderwaterWindDirY;
			_stGodRay.UnderwaterRayLength = underwater.RayLength;
			_stGodRay.UnderwaterRayDecay = underwater.RayDecay;
			_stGodRay.UnderwaterRayIntensity = underwater.RayIntensity;
			_stGodRay.UnderwaterSampleCount = std::min(std::max(8, underwater.RaySampleCount), caps.GodRaySampleCountMax);
		}
		else
		{
			_stGodRay.UnderwaterShaftActive = 0.0f;
			_stGodRay.UnderwaterShaftBrightness = 0.0f;
			_stGodRay.UnderwaterShaftTime = 0.0f;
			_stGodRay.UnderwaterShaftSharpness = 1.0f;
			_stGodRay.UnderwaterWindX = 0.0f;
			_stGodRay.UnderwaterWindY = 0.0f;
			_stGodRay.UnderwaterRayLength = 0.0f;
			_stGodRay.UnderwaterRayDecay = 0.0f;
			_stGodRay.UnderwaterRayIntensity = 0.0f;
			_stGodRay.UnderwaterSampleCount = 8;
		}
	}
}
