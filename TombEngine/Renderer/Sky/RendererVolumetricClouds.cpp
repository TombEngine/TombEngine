// Volumetric cloud CPU preparation:
//   - Initialization: generation of the tileable cloud noise data.
//   - Per frame: fills the uniform block (CVolumetricCloudBuffer) of a layer from its settings and runtime state,
//     including the temporal reprojection parameters and the frame constants the raymarch would otherwise derive.
//   - Thunder scheduling for the lightning bolts of the cloud shader.
//
// Called from PrepareCloudLayer() in RendererSkyEffects.cpp; the uniforms are copied into the
// Backend::CloudLayerDraw records replayed by the scene renderer.

#include "framework.h"
#include "Game/Sky/SkySettings.h"
#include "Renderer/Renderer.h"

#include "Game/camera.h"
#include "Game/control/control.h"
#include "Renderer/Backend/SceneRenderer.h"
#include "Renderer/ConstantBuffers/VolumetricCloudBuffer.h"
#include "Renderer/Sky/CloudNoiseTexture.h"
#include "Renderer/Sky/MoonSettings.h"
#include "Renderer/Sky/SkyQuality.h"
#include "Renderer/Sky/VolumetricCloud.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Scripting/Include/ScriptInterfaceLevel.h"
#include "Scripting/Internal/TEN/Flow/Level/FlowLevel.h"
#include "Sound/sound.h"
#include "Sound/sound_effects.h"
#include "Specific/level.h"
#include "Specific/trutils.h"

using namespace TEN::Renderer::VolumetricCloud;
using namespace TEN::Renderer::ConstantBuffers;

namespace TEN::Renderer
{
	// GetLensFlarePitch/Yaw return TEN short angles (65536 = 360 degrees).
	constexpr auto SHORT_TO_RAD = PI_MUL_2 / 65536.0f;

	// Generates the cloud noise once and hands it to the scene renderer for the GPU noise textures.
	void Renderer::InitializeVolumetricClouds()
	{
		_cloudNoiseTextures.Initialize();

		// The GPU textures are created now, before any level fills the video memory.
		Backend::g_SceneRenderer.EnsureCloudNoise(Backend::CloudNoiseData{ _cloudNoiseTextures.Noise3DData.data(), _cloudNoiseTextures.Noise3DResolution,
			_cloudNoiseTextures.Worley2DData.data(), _cloudNoiseTextures.Worley2DResolution });
	}

	// Proves that EvalAltoDensityCore returns zero for every sample of a low gain layer, by bounding its maximum
	// density against its minimum coverage threshold. The shader then skips the raymarch entirely.
	static bool HasNoCloudDensity(const CVolumetricCloudBuffer& cloud, const CloudNoiseTextures& noise)
	{
		constexpr auto DENSITY_MARGIN = 0.001f;

		// The negated range tests also reject NaN.
		float gain = cloud.AltoFbmGain;
		if (cloud.MorphActive > 0.5f || !(gain >= 0.0f && gain <= 0.1f) ||
			!(cloud.AltoBillowStrength >= 0.0f && cloud.AltoBillowStrength <= 1.0f))
		{
			return false;
		}

		// Five octaves in [0, 1], followed by the two maximum Worley remaps.
		float maxFbm = 0.5f * (1.0f + gain * (1.0f + gain * (1.0f + gain * (1.0f + gain))));
		float maxDensity = 1.0f - (1.0f - maxFbm) / (1.30f * 1.15f);

		// Zenith bias can add at most 0.75 of its magnitude to coverage.
		float uncovered = 1.0f - std::clamp(cloud.AltoCloudAmount + 0.75f * std::abs(cloud.AltoZenithBias), 0.0f, 1.0f);
		float maxSwell = 0.0f;
		float formationStrength = 0.0f;
		if (cloud.EvolutionSpeed > 0.001f)
		{
			maxSwell = std::abs(std::sin(cloud.FlowAccumOffset * 0.25f)) *
					   (0.08f * std::clamp(cloud.EvolutionSpeed * 0.5f + 0.1f, 0.0f, 1.0f));
			formationStrength = 0.28f * std::clamp(cloud.EvolutionSpeed * 2.0f, 0.0f, 1.0f);
		}

		float minClustered = std::max(0.70f * uncovered - maxSwell, 0.0f);
		float minThreshold = minClustered * (1.0f - 0.5f * formationStrength);
		if (maxDensity + DENSITY_MARGIN < minThreshold)
			return true;

		// Formation samples only the near half of the distance LOD. At large noise coordinates
		// float rounding can exceed the texel margin used by the windward texture bound.
		float maxHorizontalDistance = std::max(6.0f * cloud.CloudBottomHeight, 2.0f);
		float maxNoisePosition = maxHorizontalDistance * (0.001f * std::abs(cloud.AltoCloudSize)) +
								 1.01f * (std::abs(cloud.WindSpeed) + std::abs(cloud.EvoAccumOffset)) +
								 std::abs(cloud.CurlWarpStrength);
		if (formationStrength == 0.0f || !(maxNoisePosition <= 4096.0f))
			return false;

		float maxWindward = noise.GetMaxWindwardNoise(cloud.WindDirection.x, cloud.WindDirection.y);
		float lowPerlin = CloudNoiseTextures::COVERAGE_CLUSTER_SPLIT + 0.001f;
		float lowThreshold = std::max((1.0f - 0.30f * lowPerlin) * uncovered - maxSwell, 0.0f) *
							 (1.0f - 0.5f * formationStrength);
		float highThreshold = minClustered * (1.0f - std::max(maxWindward - 0.5f, 0.0f) * formationStrength);
		return (maxDensity + DENSITY_MARGIN < std::min(lowThreshold, highThreshold));
	}

	// Derives the density terms of one cloud preset, following EvalAltoDensityCore, AltoBottomFade and FBMAlto5
	// in VolumetricCloudsCore.hlsli. Needs AltoAdvection, AltoFbmScale, Absorption, CurlWarpStrength and
	// FlowAccumOffset of the buffer.
	static CAltoDensityTerms GetAltoDensityTerms(const CVolumetricCloudBuffer& cloud, float cloudSize, float fbmGain,
												 float billowStrength, float bottomSoftness, float zenithBias, float evolutionSpeed)
	{
		auto terms = CAltoDensityTerms{};

		terms.BaseScale = 0.001f * cloudSize;
		terms.FbmShapeScale = terms.BaseScale * cloud.AltoFbmScale;
		terms.CurlAmplitude = Lerp(0.85f, 0.40f, evolutionSpeed * 0.25f) * cloud.CurlWarpStrength;
		terms.IsSingleOctave = (fbmGain == 0.0f && billowStrength >= 0.0f && billowStrength <= 1.0f) ? 1.0f : 0.0f;

		// High gain damps only octaves 3 and 4, so the large cloud masses stay unchanged.
		float fineGainFade = std::clamp((fbmGain - 0.38f) * 3.0f, 0.0f, 1.0f);
		float amplitudes[5];
		float amplitude = 0.5f;
		for (int i = 0; i < 5; i++)
		{
			amplitudes[i] = amplitude;
			amplitude *= fbmGain;
		}

		terms.OctaveAmplitudes = Vector4(amplitudes[0], amplitudes[1], amplitudes[2], amplitudes[3] * Lerp(1.0f, 0.60f, fineGainFade));
		terms.OctaveAmplitude4 = amplitudes[4] * Lerp(1.0f, 0.25f, fineGainFade);

		terms.DensityShiftScale = -zenithBias * 0.4f;
		terms.SwellTerm = std::sin(cloud.FlowAccumOffset * 0.25f) * (0.08f * std::clamp(evolutionSpeed * 0.5f + 0.1f, 0.0f, 1.0f));
		terms.EvolutionStrength = std::clamp(evolutionSpeed * 2.0f, 0.0f, 1.0f);

		terms.BottomDepthRange = bottomSoftness * 0.35f;
		terms.BottomFadeRange = 0.03f + (0.30f - 0.03f) * bottomSoftness;
		terms.BottomFadeEnd = 0.05f + terms.BottomDepthRange + terms.BottomFadeRange;
		if (terms.BaseScale != 0.0f)
			terms.BottomAdvection = Vector2(cloud.AltoAdvection.x, cloud.AltoAdvection.z) / terms.BaseScale;

		float absorptionEdgeFactor = Lerp(1.0f, 2.25f, (cloud.Absorption - 0.5f) * 0.25f);
		float sizeFactor = std::clamp(cloudSize - 0.5f, 0.0f, 1.0f);
		terms.CovSoftMinBase = (0.014f + std::clamp(evolutionSpeed * 0.20f, 0.0f, 1.0f) * 0.010f) * absorptionEdgeFactor;
		terms.CovSoftMinLod = 0.012f * absorptionEdgeFactor;
		terms.CovSoftLodScale = 1.5f * sizeFactor;
		terms.HorizonThinScale = sizeFactor * 0.28f;
		terms.ClusterScale = sizeFactor * 0.22f;
		return terms;
	}

	// Derives the frame constants that RaymarchClouds and EvalAltoDensityCore would otherwise compute from other
	// uniforms and keep live across the raymarch loop.
	static void SetCloudDerivedTerms(CVolumetricCloudBuffer& cloud)
	{
		float sunFade = std::clamp(cloud.SunElevation * 6.0f + 0.5f, 0.0f, 1.0f);
		sunFade *= sunFade;
		float lightScale = std::max(sunFade, cloud.CloudMoonLightFactor) * cloud.CloudSunLightIntensity;
		float twilightBoost = std::clamp(1.0f - std::abs(cloud.SunElevation) * 8.0f, 0.0f, 1.0f) * cloud.CloudTwilightAmbient;
		float nightBase = Lerp(cloud.CloudNightAmbient, 0.0f, cloud.SunElevation * 4.0f);

		cloud.AltoLitColor = Vector3::Lerp(cloud.LightColor, cloud.LightColor * Vector3(1.0f, 0.88f, 0.65f), cloud.CloudSunWarmthInfluence * sunFade);
		cloud.AltoDirectScale = cloud.AltoCloudBrightness * lightScale;
		cloud.AltoAmbientTerm = (twilightBoost + nightBase) * std::max(cloud.CloudAmbientIntensity, 0.001f);
		cloud.AltoSilverScale = cloud.CloudSilverliningStrength * 0.25f * lightScale;
		cloud.AltoForwardTerm = cloud.CloudForwardScatterStrength * 0.12f * lightScale;

		float subJitterMin = Lerp(0.22f, 0.55f, (cloud.AltoThickness - 2600.0f) / 2200.0f);
		float subFbmDamp = Lerp(0.28f, 0.04f, (cloud.AltoFbmGain - 0.30f) * 2.2f);
		cloud.SubJitterScale = Lerp(subJitterMin, 0.7f, (cloud.AltoJitterAbsCap - 0.2f) * 2.5f) * subFbmDamp;

		float lodNear = std::max(cloud.CloudBottomHeight, 1.0f);
		float lodFar = std::max(cloud.CloudBottomHeight * 6.0f, lodNear + 1.0f);
		float horizonEdge = std::clamp(cloud.HorizonFade * 0.10f + cloud.DistanceFade * 0.06f, 0.0f, 1.0f);
		cloud.LodNear = lodNear;
		cloud.LodInvRange = 1.0f / (lodFar - lodNear);
		cloud.AltoHorizonEdge = horizonEdge;
		cloud.AltoInvActiveRange = 1.0f / std::max(0.65f - horizonEdge, 0.05f);

		// Evolution moves perpendicular to the wind, see EvalAltoDensityCore.
		auto wind = cloud.WindDirection;
		cloud.AltoAdvection = Vector3(wind.x * cloud.WindSpeed - wind.y * cloud.EvoAccumOffset, 0.0f,
									  wind.y * cloud.WindSpeed + wind.x * cloud.EvoAccumOffset);
		cloud.AltoFbmAdvection = Vector3(wind.x * cloud.WindAccumOffsetScaled - wind.y * cloud.EvoAccumOffsetScaled, 0.0f,
										 wind.y * cloud.WindAccumOffsetScaled + wind.x * cloud.EvoAccumOffsetScaled);

		// A high blend factor means the history diverges from the frame, so fewer pixels count as stable.
		float stableMargin = std::clamp((cloud.TemporalBlendFactor - 0.3f) / 0.5f, 0.0f, 1.0f);
		cloud.TemporalStableAlphaLow = Lerp(cloud.TemporalAlphaLow, 0.0f, stableMargin);
		cloud.TemporalStableAlphaHigh = Lerp(cloud.TemporalAlphaHigh, 1.0f, stableMargin);

		float flowTime = cloud.FlowAccumOffset;
		cloud.CurlLowOffset = Vector2(3.17f, 7.63f) + wind * (flowTime * 0.03f);
		cloud.CurlLowFlow = Vector2(0.7f, 0.5f) * (flowTime * 0.35f);
		cloud.CurlMidFlow = Vector2(0.9f, 0.6f) * (flowTime * 0.75f);
		cloud.CurlHighFlow = Vector2(1.2f, 0.8f) * (flowTime * 1.80f);

		cloud.AltoTerms = GetAltoDensityTerms(cloud, cloud.AltoCloudSize, cloud.AltoFbmGain, cloud.AltoBillowStrength,
											  cloud.AltoBottomSoftness, cloud.AltoZenithBias, cloud.EvolutionSpeed);
		cloud.MorphSrcTerms = GetAltoDensityTerms(cloud, cloud.MorphSrcCloudSize, cloud.MorphSrcFbmGain, cloud.MorphSrcBillowStr,
												  cloud.MorphSrcBottomSoft, cloud.MorphSrcZenithBias, cloud.MorphSrcEvolutionSpd);
	}

	// Sets the cloud light source: the lens flare sun, tinted like the sky dome, blended toward the moon at night.
	// The moon factor restores the direct, silver lining and forward scatter terms that the shader's sun fade
	// removes at night.
	static void SetCloudLightSource(CVolumetricCloudBuffer& cloud, const CloudRenderSettings& settings, const AtmosphericSkySettings& atmo)
	{
		auto* level = g_GameFlow->GetLevel(CurrentLevel);

		auto sunLightDir = Vector3(0.3f, 0.85f, 0.2f);
		auto sunLightColor = Vector3(1.0f, 0.95f, 0.85f);
		float sunElevation = 1.0f;

		if (level->GetLensFlareEnabled())
		{
			float pitch = (float)level->GetLensFlarePitch() * SHORT_TO_RAD;
			float yaw = (float)level->GetLensFlareYaw() * SHORT_TO_RAD;
			sunLightDir = GetSkyDirection(pitch, yaw);
			sunElevation = std::sin(pitch);

			auto flareColor = level->GetLensFlareEvaluatedColor();
			sunLightColor = GetWarmSunColor(Vector3(flareColor.x, flareColor.y, flareColor.z), sunElevation, atmo);
		}
		else if (settings.LightDirection.LengthSquared() > 0.001f)
		{
			sunLightDir = settings.LightDirection;
			sunLightDir.Normalize();
		}
		else
		{
			sunLightDir.Normalize();
		}

		cloud.SunElevation = sunElevation;
		cloud.LightDirection = sunLightDir;
		cloud.LightColor = sunLightColor;
		cloud.CloudMoonLightFactor = 0.0f;

		float dayNightBlend = TEN::Sky::ComputeDayNightBlend(sunElevation);
		const auto& moon = TEN::Sky::GetMoonSettings();
		if (!(moon.Enabled && dayNightBlend > 0.01f))
			return;

		auto moonLightDir = Moon::GetMoonDirection(moon);
		float phaseBrightness = Moon::GetMoonPhaseBrightness(TEN::Sky::ComputeMoonPhase(sunLightDir, moonLightDir));
		auto moonLightColor = Vector3(
			moon.BaseColorR * moon.CloudLightIntensity * phaseBrightness,
			moon.BaseColorG * moon.CloudLightIntensity * phaseBrightness,
			moon.BaseColorB * moon.CloudLightIntensity * phaseBrightness);

		cloud.LightDirection = Vector3::Lerp(sunLightDir, moonLightDir, dayNightBlend);
		cloud.LightDirection.Normalize();
		cloud.LightColor = Vector3::Lerp(sunLightColor, moonLightColor, dayNightBlend);
		cloud.CloudMoonLightFactor = dayNightBlend * phaseBrightness;
	}

	// Four stop sunset gradient: yellow, orange, red, magenta, for colorT from 0 (early sunset) to 1 (after sunset).
	static Vector3 GetSunsetGradientColor(float colorT)
	{
		auto yellow = Vector3(1.0f, 0.85f, 0.35f);
		auto orange = Vector3(1.0f, 0.55f, 0.15f);
		auto red = Vector3(1.0f, 0.25f, 0.10f);
		auto magenta = Vector3(0.90f, 0.25f, 0.45f);

		if (colorT < 0.333f)
			return Vector3::Lerp(yellow, orange, colorT / 0.333f);

		if (colorT < 0.666f)
			return Vector3::Lerp(orange, red, (colorT - 0.333f) / 0.333f);

		return Vector3::Lerp(red, magenta, (colorT - 0.666f) / 0.334f);
	}

	// Warm underside lighting around sunset, by sun elevation (sin of the pitch):
	//   0.15 to 0.05: early sunset, yellow and amber fade in.
	//   0.05 to -0.02: deep sunset, orange and red at peak intensity.
	//   -0.02 to -0.10: after sunset, red and magenta fading out.
	//   Below -0.10: night, no underside lighting.
	static void SetSunsetUndersideTerms(CVolumetricCloudBuffer& cloud, float sunElevation, const AtmosphericSkySettings& atmo)
	{
		// Bell shaped activation envelope, smoothstepped.
		float onset = std::clamp((0.15f - sunElevation) * 8.0f, 0.0f, 1.0f);
		float fadeOut = std::clamp((sunElevation + 0.10f) * 10.0f, 0.0f, 1.0f);
		float activation = onset * fadeOut;
		activation = activation * activation * (3.0f - 2.0f * activation);

		if (atmo.HasSunsetUndersideColor)
		{
			cloud.SunsetUndersideColor = Vector3(atmo.SunsetUndersideColorR, atmo.SunsetUndersideColorG, atmo.SunsetUndersideColorB);
		}
		else
		{
			float colorT = std::clamp((0.10f - sunElevation) * 6.0f, 0.0f, 1.0f);
			cloud.SunsetUndersideColor = GetSunsetGradientColor(colorT);
		}

		cloud.SunsetUndersideIntensity = activation * atmo.SunsetUndersideIntensity;
		cloud.SunsetUndersideSpread = atmo.SunsetUndersideSpread;
		cloud.SunsetUndersideHeightFade = atmo.SunsetUndersideHeightFade;
	}

	// Sets the EMA blend factor of the temporal accumulation from the noise motion of the frame. Wind, evolution and
	// morph progress move the cloud content, so the blend factor rises with them and very fast motion disables the
	// history. Camera rotation is reprojected through PrevViewProjection and only gets a small capped boost for the
	// newly exposed frustum edges: a full refresh would show the bimodal raw raymarch output, which makes
	// semi-transparent veils look opaque.
	static void SetTemporalBlendTerms(CVolumetricCloudBuffer& cloud, const CloudRenderSettings& settings,
									  const CloudRuntimeState& runtimeState, const CloudQualityParams& quality, const RenderView& view)
	{
		constexpr auto CAMERA_RAMP_END = 0.000610f; // 1 - cos(2 degrees): 2 degrees per frame reaches the cap.
		constexpr auto CAMERA_BLEND_MAX = 0.25f;
		constexpr auto NOISE_RAMP_END = 0.05f;

		float deltaWind = runtimeState.WindAccumOffset - runtimeState.PrevWindAccumOffset;
		float deltaEvo = runtimeState.EvoAccumOffset - runtimeState.PrevEvoAccumOffset;
		float deltaDissolve = settings.DissolvePhase - runtimeState.PrevDissolvePhase;
		float deltaFormation = settings.FormationPhase - runtimeState.PrevFormationPhase;
		float morphDisplace = (settings.MorphActive > 0.5f) ? (std::abs(deltaDissolve) + std::abs(deltaFormation)) : 0.0f;
		float noiseDisplace = std::abs(deltaWind) * 2.032f + std::abs(deltaEvo) * 2.032f + morphDisplace;

		float camDot = runtimeState.PrevCameraForward.Dot(view.Camera.WorldDirection);
		camDot = std::max(-1.0f, std::min(1.0f, camDot));
		float camMotion = 1.0f - camDot;

		float baseBlend = quality.TemporalBaseBlend;
		float noiseBoost = (1.0f - baseBlend) * (noiseDisplace / NOISE_RAMP_END);
		float cameraBoost = (CAMERA_BLEND_MAX - baseBlend) * std::min(1.0f, camMotion / CAMERA_RAMP_END);
		float blend = baseBlend + std::max(noiseBoost, cameraBoost);

		// Low quality keeps its accumulation depth: an uncapped blend would make every pixel unstable and stop the
		// smoothing of the coarse steps. For the same reason it keeps the history under fast motion.
		bool isLowQuality = quality.PrimaryStepCount <= 8;
		if (isLowQuality)
			blend = std::min(blend, 0.15f);

		cloud.TemporalBlendFactor = quality.TemporalReprojection ? std::min(1.0f, blend) : 1.0f;

		if (noiseDisplace > 0.10f && !isLowQuality)
			cloud.TemporalEnabled = 0;
	}

	// Projects the global lens flare to screen UV, so PSCloudOcclusion samples the cloud target around the sun.
	// (-1, -1) means no sun or off screen.
	static Vector2 GetSunScreenUV(const RenderView& view)
	{
		if (view.LensFlaresToDraw.empty() || !view.LensFlaresToDraw[0].IsGlobal)
			return Vector2(-1.0f, -1.0f);

		const auto& sunPos = view.LensFlaresToDraw[0].Position;
		auto clip = Vector4::Transform(Vector4(sunPos.x, sunPos.y, sunPos.z, 1.0f), view.Camera.ViewProjection);
		if (clip.w <= 0.001f)
			return Vector2(-1.0f, -1.0f);

		float ndcX = clip.x / clip.w;
		float ndcY = clip.y / clip.w;
		if (!(ndcX > -1.0f && ndcX < 1.0f && ndcY > -1.0f && ndcY < 1.0f))
			return Vector2(-1.0f, -1.0f);

		// V grows downward.
		return Vector2(ndcX * 0.5f + 0.5f, ndcY * -0.5f + 0.5f);
	}

	// Fills _stVolumetricCloud for one layer from its settings, runtime state and quality, then the light source,
	// temporal blend and derived frame terms. The empty density test needs the fields set before it.
	void Renderer::UpdateVolumetricCloudBuffer(const CloudRenderSettings& settings, const CloudRuntimeState& runtimeState, RenderView& view)
	{
		// Large enough to curve the cloud shell visibly at cloud altitudes.
		constexpr auto EARTH_RADIUS = 600000.0f;

		// Each layer uses its own quality and frame counter.
		const auto& quality = runtimeState.ActiveQuality;
		const auto& atmo = TEN::Sky::GetAtmosphericSkySettings();
		auto& cloud = _stVolumetricCloud;

		cloud.CloudBottomHeight = settings.CloudBottomHeight;
		cloud.CloudTopHeight = settings.CloudBottomHeight + settings.CloudThickness;
		cloud.CloudThickness = settings.CloudThickness;
		cloud.Coverage = settings.Coverage;

		// Generic cloud type terms, unused by AltocumulusMid.
		cloud.CloudDensity = 0.0f;
		cloud.ShapeScale = 0.0f;
		cloud.DetailScale = 0.0f;
		cloud.DetailStrength = 0.0f;

		cloud.WeatherScale = 0.00002f;
		cloud.Absorption = settings.Absorption;
		cloud.AmbientContrib = settings.AmbientContrib;
		cloud.SilverliningStr = settings.SilverliningStr;

		cloud.PhaseForward = settings.PhaseForward;
		cloud.PhaseBackward = settings.PhaseBackward;

		// The wind uniform carries the integrated wind offset rather than the speed, so a speed change never moves
		// the clouds backwards.
		cloud.WindSpeed = runtimeState.WindAccumOffset;
		cloud.EvolutionSpeed = settings.EvolutionSpeed;

		cloud.WindDirection = settings.WindDirection;
		cloud.Time = runtimeState.AccumulatedTime;
		cloud.JitterStrength = settings.JitterStrength;

		SetCloudLightSource(cloud, settings, atmo);

		cloud.PrimaryStepCount = quality.PrimaryStepCount;
		cloud.ShadowStepCount = quality.ShadowStepCount;
		cloud.DetailNoiseEnabled = quality.DetailNoiseEnabled ? 1 : 0;
		cloud.DebugView = (int)runtimeState.DebugView;

		float scale = quality.RenderResolutionScale;
		auto screenRes = GetScreenResolution();
		float width = (float)std::max(1, (int)(screenRes.x * scale));
		float height = (float)std::max(1, (int)(screenRes.y * scale));
		cloud.CloudRenderSize = Vector2(width, height);
		cloud.InvCloudRenderSize = Vector2(1.0f / width, 1.0f / height);

		// 0 = off (raymarch every pixel), 1 = warmup (history copied, no checkerboard skip yet), 2 = checkerboard.
		cloud.TemporalEnabled = quality.TemporalReprojection ? (runtimeState.FrameCounter > 1 ? 2 : 1) : 0;
		cloud.FrameIndex = (float)(runtimeState.FrameCounter % 256);

		cloud.EarthRadius = EARTH_RADIUS;
		cloud.PlanetCenterY = -EARTH_RADIUS;

		cloud.HorizonFade = settings.HorizonFade;
		cloud.DistanceFade = settings.DistanceFade;
		cloud.CloudType = settings.CloudType;
		cloud.CloudCompositeScale = 1.0f;
		cloud.CloudIsBleedPass = settings.BleedPassStrength;

		cloud.AltoBillowStrength = settings.AltoBillowStrength;
		cloud.AltoCovSoftWidth = settings.AltoCovSoftWidth;
		cloud.AltoAbsorption = settings.AltoAbsorption;
		cloud.AltoCloudSize = settings.AltoCloudSize;

		cloud.AltoCloudAmount = settings.AltoCloudAmount;
		cloud.AltoCloudBrightness = settings.AltoCloudBrightness;
		cloud.AltoFbmLacunarity = settings.AltoFbmLacunarity;
		cloud.AltoFbmGain = settings.AltoFbmGain;

		cloud.AltoCloudColor = Vector3(settings.AltoCloudColorR, settings.AltoCloudColorG, settings.AltoCloudColorB);
		cloud.AltoThickness = settings.AltoThickness;
		cloud.AltoCloudColorDark = Vector3(settings.AltoCloudColorDarkR, settings.AltoCloudColorDarkG, settings.AltoCloudColorDarkB);
		cloud.AltoBottomSoftness = settings.AltoBottomSoftness;

		cloud.AltoZenithBias = settings.AltoZenithBias;
		cloud.AltoHorizonWidth = settings.AltoHorizonWidth;
		cloud.AltoBleedDepth = settings.AltoBleedDepth;
		cloud.DissolvePhase = settings.DissolvePhase;
		cloud.AltoHeightBlendPower = settings.AltoHeightBlendPower;

		cloud.CloudNightAmbient = atmo.CloudNightAmbient;
		cloud.CloudTwilightAmbient = atmo.CloudTwilightAmbient;

		cloud.LightningEnabled = settings.LightningEnabled;
		cloud.LightningStrikeFreq = settings.LightningStrikeFreq;
		cloud.LightningInternalFreq = settings.LightningInternalFreq;
		cloud.LightningSpeed = settings.LightningSpeed;
		cloud.LightningInternalSpeed = settings.LightningInternalSpeed;
		cloud.LightningGlowIntensity = settings.LightningGlowIntensity;
		cloud.LightningFlashIntensity = settings.LightningFlashIntensity;
		cloud.LightningBoltColor = Vector3(settings.LightningBoltColorR, settings.LightningBoltColorG, settings.LightningBoltColorB);
		cloud.LightningAmbientContrib = settings.LightningAmbientContrib;
		cloud.LightningBoltLengthScale = settings.LightningBoltLengthScale;
		cloud.LightningBoltThicknessScale = settings.LightningBoltThicknessScale;

		cloud.CloudSunLightIntensity = atmo.CloudSunLightIntensity;
		cloud.CloudAmbientIntensity = atmo.CloudAmbientIntensity;
		cloud.CloudSilverliningStrength = atmo.CloudSilverliningStrength;
		cloud.CloudForwardScatterStrength = atmo.CloudForwardScatterStrength;
		cloud.CloudLightAbsorption = atmo.CloudLightAbsorption;
		cloud.CloudSunWarmthInfluence = atmo.CloudSunWarmthInfluence;
		cloud.DriftOutProgress = settings.DriftOutProgress;

		cloud.BlendThresholdHigh = settings.BlendThresholdHigh;
		cloud.BlendThresholdHighWidth = settings.BlendThresholdHighWidth;
		cloud.BlendThresholdLow = settings.BlendThresholdLow;

		SetSunsetUndersideTerms(cloud, cloud.SunElevation, atmo);
		cloud.SunsetPad0 = 0.0f;
		cloud.FormationPhase = settings.FormationPhase;

		cloud.MorphSrcCloudSize = settings.MorphSrcCloudSize;
		cloud.MorphSrcCloudAmount = settings.MorphSrcCloudAmount;
		cloud.MorphSrcBillowStr = settings.MorphSrcBillowStr;
		cloud.MorphSrcCovSoftWidth = settings.MorphSrcCovSoftWidth;
		cloud.MorphSrcFbmLac = settings.MorphSrcFbmLac;
		cloud.MorphSrcFbmGain = settings.MorphSrcFbmGain;
		cloud.MorphSrcBottomSoft = settings.MorphSrcBottomSoft;
		cloud.MorphSrcZenithBias = settings.MorphSrcZenithBias;
		cloud.MorphSrcEvolutionSpd = settings.MorphSrcEvolutionSpd;
		cloud.MorphSrcHorizonWidth = settings.MorphSrcHorizonWidth;
		cloud.MorphActive = settings.MorphActive;
		cloud.AltoFbmScale = settings.AltoFbmScale;

		// Curl warp costs extra texture fetches per step and is not worth it without detail noise (Low quality).
		cloud.CurlWarpStrength = quality.DetailNoiseEnabled ? settings.CurlWarpStrength : 0.0f;
		cloud.EvoAccumOffset = runtimeState.EvoAccumOffset;
		cloud.FlowAccumOffset = runtimeState.FlowAccumOffset;

		// Reads the density, wind and evolution fields set above.
		cloud.IsDensityEmpty = HasNoCloudDensity(cloud, _cloudNoiseTextures);

		cloud.WindAccumOffsetScaled = runtimeState.WindAccumOffsetScaled;
		cloud.EvoAccumOffsetScaled = runtimeState.EvoAccumOffsetScaled;
		cloud.QualityLevel = (float)TEN::GetCurrentSkyQuality();
		cloud._PadRow31_1 = 0.0f;
		cloud.UpsampleSpatialSigma2 = settings.UpsampleSpatialSigma2;

		// Pixels with alpha inside the temporal band are raymarched every frame instead of reusing the checkerboard
		// history. Few steps make thin borders flicker there, so lower qualities narrow the band.
		float alphaBandShrink = 0.0f;
		if (quality.PrimaryStepCount <= 8)
		{
			alphaBandShrink = 0.25f;
		}
		else if (quality.PrimaryStepCount <= 16)
		{
			alphaBandShrink = 0.10f;
		}

		cloud.TemporalAlphaLow = settings.TemporalAlphaLow + alphaBandShrink;
		cloud.TemporalAlphaHigh = settings.TemporalAlphaHigh - alphaBandShrink;
		cloud.AltoJitterAbsCap = settings.AltoJitterAbsCap;

		cloud.PrevViewProjection = runtimeState.PrevViewProjection;
		SetTemporalBlendTerms(cloud, settings, runtimeState, quality, view);

		cloud.SunScreenUV = GetSunScreenUV(view);

		SetCloudDerivedTerms(cloud);
	}

	// Reproduces the HLSL hash frac(sin(x) * 43758.5453).
	static float LightningHash(float x)
	{
		float value = std::sin(x) * 43758.5453f;
		return (value - std::floor(value));
	}

	// When the shader fires a bolt in a new flash cycle, schedules a thunder sound delayed by the horizontal distance
	// to the strike. The hashes and conditions must stay identical to the shader.
	void Renderer::UpdateLightningThunder(const CloudRenderSettings& settings, CloudRuntimeState& state, float dt)
	{
		if (state.LightningThunderCountdown >= 0.0f)
		{
			state.LightningThunderCountdown -= dt;
			if (state.LightningThunderCountdown <= 0.0f)
			{
				SoundEffect(SFX_TR4_THUNDER_RUMBLE, nullptr);
				state.LightningThunderCountdown = -1.0f;
			}
		}

		float flashCycle = std::floor(state.AccumulatedTime * settings.LightningInternalSpeed);

		// The first cycle only initializes, to avoid a spurious thunder on level start.
		if (state.LightningPrevFlashCycle < 0.0f)
		{
			state.LightningPrevFlashCycle = flashCycle;
			return;
		}

		if (flashCycle == state.LightningPrevFlashCycle)
			return;

		state.LightningPrevFlashCycle = flashCycle;

		float flashRand = LightningHash(flashCycle * 127.1f + 311.7f);
		if (flashRand >= settings.LightningInternalFreq)
			return;

		float boltGateRand = LightningHash(flashCycle * 179.3f + 43.7f);
		if (boltGateRand >= settings.LightningStrikeFreq)
			return;

		// Camera relative bolt position in the sky.
		float altoExtentXZ = std::max(settings.CloudBottomHeight * 0.8f, 25000.0f);
		float boltSkyX = (LightningHash(flashCycle * 73.1f + 1.3f) - 0.5f) * altoExtentXZ;
		float boltSkyZ = (LightningHash(flashCycle * 53.3f + 3.7f) - 0.5f) * altoExtentXZ;

		float boltDist = std::sqrt(boltSkyX * boltSkyX + boltSkyZ * boltSkyZ);
		float maxDist = altoExtentXZ * 0.5f * 1.41421356f;
		float boltDistNorm = std::min(boltDist / std::max(maxDist, 1.0f), 1.0f);

		// 1 second for a nearby strike, up to 8 for a distant one. Only one thunder is pending at a time.
		if (state.LightningThunderCountdown < 0.0f)
			state.LightningThunderCountdown = 1.0f + boltDistNorm * 7.0f;
	}
}
