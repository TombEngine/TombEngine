#pragma once

#include "Math/SimpleMath.h"

namespace TEN::Renderer::VolumetricCloud
{
	using namespace TEN::Math::Library;

	enum class CloudQualityPreset
	{
		Low,
		Medium,
		High,

		Count
	};

	// Diagnostic outputs of the cloud shader. The values are compared by number in VolumetricCloudsCore.hlsli.
	enum class CloudDebugView
	{
		None,
		CoverageMask,       // Grayscale coverage noise.
		DensityField,       // Cloud density before lighting.
		StepCountHeatmap,   // Number of march steps taken.
		TransmittanceOnly,  // Raw transmittance output.
		LensFlareOcclusion, // Flare visibility factor.
		NoDetailNoise,      // Shape noise only, without erosion.

		Count
	};

	enum class CloudLayerMode
	{
		LegacyBitmap, // Classic flat scrolling bitmap layer.
		Volumetric    // Raymarched volumetric cloud layer.
	};

	struct CloudQualityParams
	{
		int   PrimaryStepCount      = 12;
		int   ShadowStepCount       = 4;
		float RenderResolutionScale = 0.25f; // Fraction of the screen resolution per axis.
		bool  DetailNoiseEnabled    = true;
		bool  TemporalReprojection  = true;

		// Base EMA blend factor of the temporal accumulation for still clouds. Lower values smooth more but ghost
		// more; the renderer raises it while the clouds move.
		float TemporalBaseBlend = 0.15f;
	};

	// Settings of one cloud layer, filled from the sky cloud system (presets and Lua) every frame.
	struct CloudRenderSettings
	{
		bool           Enabled = false;
		CloudLayerMode Mode    = CloudLayerMode::LegacyBitmap;

		// Atmosphere.
		float Coverage          = 0.55f;   // [0,1] Layer coverage, used by transitions and god rays; the Altocumulus shader uses AltoCloudAmount.
		float Density           = 0.8f;    // Unused by the Altocumulus shader.
		float CloudBottomHeight = 1536.0f; // World units above the camera.
		float CloudThickness    = 2500.0f; // Vertical extent of the cloud slab.

		// Wind and evolution.
		Vector2 WindDirection  = Vector2(1.0f, 0.0f);
		float   WindSpeed      = 0.003f;
		float   EvolutionSpeed = 0.15f;

		// Lighting.
		float Absorption      = 1.1f;  // Beer-Lambert extinction.
		float AmbientContrib  = 0.35f; // Sky ambient added to the cloud base.
		float SilverliningStr = 0.4f;  // Forward scattering and powder effect.
		float PhaseForward    = 0.6f;  // Henyey-Greenstein forward lobe.
		float PhaseBackward   = 0.3f;  // Henyey-Greenstein backward lobe.

		// Fading.
		float HorizonFade      = 1.0f; // Horizon atmospheric fade multiplier: 0 = no fade, 1 = full fade.
		float DistanceFade     = 1.0f; // Distance opacity falloff multiplier: 0 = no fade, 1 = full fade.
		float HorizonMeshBleed = 0.0f; // [0,1] Cloud alpha composited again over the horizon meshes.

		// Set by PrepareCloudBleed only, never saved: 0 for the normal pass, the bleed strength for the pass drawn
		// over the horizon meshes.
		float BleedPassStrength = 0.0f;

		int CloudType = 0; // CloudCategory value.

		// Altocumulus appearance, used when CloudType is AltocumulusMid.
		float AltoBillowStrength  = 0.75f;   // [0,1] Blend toward billow (absolute value) FBM noise.
		float AltoCovSoftWidth    = 0.08f;   // [0,0.25] Width of the self-referential coverage soft threshold.
		float AltoAbsorption      = 1.0f;    // [0,5] Absorption coefficient.
		float AltoCloudSize       = 1.0f;    // [0.2,5] Feature scale multiplier.
		float AltoCloudAmount     = 0.6875f; // [0,1] Coverage and fill.
		float AltoCloudBrightness = 1.0f;    // [0.1,4] Brightness multiplier.
		float AltoCloudColorR     = 1.0f;    // [0,1] Highlight tint.
		float AltoCloudColorG     = 1.0f;
		float AltoCloudColorB     = 1.0f;
		float AltoFbmLacunarity   = 2.6434f; // [1.5,4] FBM frequency ratio per octave.
		float AltoFbmGain         = 0.5f;    // [0.1,0.9] FBM amplitude ratio per octave.
		float AltoThickness       = 1800.0f; // [50,15000] Cloud slab thickness.
		float AltoCloudColorDarkR = 0.55f;   // [0,1] Shadow tint.
		float AltoCloudColorDarkG = 0.55f;
		float AltoCloudColorDarkB = 0.65f;
		float AltoBottomSoftness  = 0.35f;   // [0,1] 0 = flat bottom, 1 = organic underside.

		// Altocumulus distribution over the sky height. Positive bias puts more and larger clouds toward the
		// horizon, negative bias toward the zenith.
		float AltoZenithBias          = 0.0f;  // [-1,1] Distribution bias.
		float AltoHeightBlendPower    = 1.0f;  // [0.25,4] Exponent of the sky height ramp.
		float AltoHorizonWidth        = 0.0f;  // [0,1] 0 = down to the horizon, 1 = zenith cap only.
		float AltoBleedDepth          = 30.0f; // [0,100] Bleed depth, as a percentage of CloudBottomHeight.
		float AltoHorizonGradientFade = 0.0f;  // [0,1] Top to bottom alpha gradient on the horizon meshes.

		// Compositor hybrid blend thresholds.
		float BlendThresholdHigh      = 0.85f;  // [0,1] Luminance above which screen blend is used.
		float BlendThresholdHighWidth = 0.05f;  // [0.005,0.4] Half width of the bright to alpha smoothstep.
		float BlendThresholdLow       = 0.106f; // [0,1] Luminance below which screen blend is used.

		// Lightning.
		int   LightningEnabled            = 0;
		float LightningStrikeFreq         = 0.1f;
		float LightningInternalFreq       = 0.5f;
		float LightningSpeed              = 2.5f;
		float LightningInternalSpeed      = 5.0f;
		float LightningGlowIntensity      = 3.0f;
		float LightningBoltColorR         = 0.3f;
		float LightningBoltColorG         = 0.6f;
		float LightningBoltColorB         = 1.0f;
		float LightningFlashIntensity     = 4.0f;
		float LightningAmbientContrib     = 0.15f;
		float LightningBoltLengthScale    = 1.0f;
		float LightningBoltThicknessScale = 1.0f;

		// Wind directional dissolution: 0 = normal, 1 = fully dissolved.
		float DriftOutProgress = 0.0f;

		// Morph transition phases. Dissolve: 0 = off, 1 = fully dissolved. Formation is the reverse, clouds appear.
		float DissolvePhase  = 0.0f;
		float FormationPhase = 0.0f;

		// Density parameters of the source preset, used only while a morph is active.
		float MorphActive          = 0.0f;
		float MorphSrcCloudSize    = 1.0f;
		float MorphSrcCloudAmount  = 0.6875f;
		float MorphSrcBillowStr    = 0.75f;
		float MorphSrcCovSoftWidth = 0.08f;
		float MorphSrcFbmLac       = 2.6434f;
		float MorphSrcFbmGain      = 0.5f;
		float MorphSrcBottomSoft   = 0.35f;
		float MorphSrcZenithBias   = 0.0f;
		float MorphSrcEvolutionSpd = 0.15f;
		float MorphSrcHorizonWidth = 0.0f;

		float AltoFbmScale          = 2.032f; // FBM input scale; lower is coarser.
		float CurlWarpStrength      = 1.0f;   // [0,2] Curl domain warp amplitude; 0 = no warp.
		float JitterStrength        = 0.3f;
		float UpsampleSpatialSigma2 = 2.0f;   // Spatial spread (2 * sigma^2) of the 5x5 bilateral upsampler.
		float TemporalAlphaLow      = 0.05f;  // Alpha below which temporal reuse is allowed (clear sky).
		float TemporalAlphaHigh     = 0.95f;  // Alpha above which temporal reuse is allowed (cloud core).
		float AltoJitterAbsCap      = 5.0f;   // Absorption cap used only for the jitter amplitude.

		// Light direction used when the level has no lens flare; zero falls back to a default direction.
		Vector3 LightDirection = Vector3::Zero;
	};

	struct LensFlareCloudOcclusionState
	{
		float SmoothedTransmittance = 1.0f; // [0,1] Temporally smoothed sun transmittance; 1 = fully visible.
		int   CacheValidFrames      = 0;    // Frames since the last transmittance query.
	};

	// Per layer state kept by the renderer across frames.
	struct CloudRuntimeState
	{
		// Time offsets are integrated per frame from the current speeds, so they never move backwards and a speed
		// change between presets never rescales past motion. The scaled variants also integrate AltoFbmScale,
		// so changing it does not make the FBM advection jump either.
		float AccumulatedTime       = 0.0f;
		float WindAccumOffset       = 0.0f; // Integral of WindSpeed.
		float EvoAccumOffset        = 0.0f; // Integral of EvolutionSpeed * 0.05.
		float FlowAccumOffset       = 0.0f; // Integral of EvolutionSpeed * 0.16, drives curl warp and swell.
		float WindAccumOffsetScaled = 0.0f; // Integral of WindSpeed * AltoFbmScale.
		float EvoAccumOffsetScaled  = 0.0f; // Integral of EvolutionSpeed * AltoFbmScale * 0.05.
		int   FrameCounter          = 0;    // Frames since the history was reset; also cycles the jitter.

		CloudQualityParams ActiveQuality = {};

		// Previous frame values. Their deltas estimate how far the cloud noise moved, which raises the temporal
		// blend factor or disables temporal reuse; morph phases count as motion so the history tracks the morph
		// instead of averaging its stages into a blur.
		Vector3 PrevCameraForward  = Vector3(0.0f, 0.0f, 1.0f);
		float   PrevWindAccumOffset = 0.0f;
		float   PrevEvoAccumOffset  = 0.0f;
		float   PrevDissolvePhase   = 0.0f;
		float   PrevFormationPhase  = 0.0f;

		// The clouds are at infinite distance, so reprojecting the history only needs the camera rotation.
		Matrix PrevViewProjection = Matrix::Identity;

		LensFlareCloudOcclusionState FlareOcclusion = {};

		// Previous cloud type, to reset the history on a preset switch; -1 = none.
		int PrevCloudType = -1;

		float LightningPrevFlashCycle   = -1.0f; // Flash cycle of the previous frame; -1 = not initialized.
		float LightningThunderCountdown = -1.0f; // Seconds until the next thunder sound; -1 = none pending.

		CloudDebugView DebugView = CloudDebugView::None;
	};

	inline CloudQualityParams GetQualityParams(CloudQualityPreset preset)
	{
		// Fields: PrimaryStepCount, ShadowStepCount, RenderResolutionScale, DetailNoiseEnabled, TemporalReprojection,
		// TemporalBaseBlend.
		switch (preset)
		{
		// No shadow march and no detail noise; the checkerboard still halves the raymarched pixels per frame.
		case CloudQualityPreset::Low:
			return CloudQualityParams{ 4, 0, 0.25f, false, true, 0.10f };

		case CloudQualityPreset::High:
			return CloudQualityParams{ 32, 6, 0.25f, true, true, 0.10f };

		case CloudQualityPreset::Medium:
		default:
			return CloudQualityParams{ 12, 4, 0.25f, true, true, 0.10f };
		}
	}
}
