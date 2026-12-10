#pragma once

#include "Math/SimpleMath.h"

namespace TEN::Renderer::ConstantBuffers
{
	using namespace TEN::Math::Library;

	// Values derived from the density parameters of one cloud preset, so the raymarch reads them from the
	// uniform block instead of keeping them live across its loop. Must match AltoDensityTerms in HLSL.
	struct alignas(16) CAltoDensityTerms
	{
		float BaseScale;
		float FbmShapeScale;
		float CurlAmplitude;
		float IsSingleOctave;
		//--
		Vector4 OctaveAmplitudes;
		//--
		float OctaveAmplitude4;
		float DensityShiftScale;
		float SwellTerm;
		float EvolutionStrength;
		//--
		float BottomDepthRange;
		float BottomFadeRange;
		float BottomFadeEnd;
		float CovSoftLodScale;
		//--
		Vector2 BottomAdvection;
		float CovSoftMinBase;
		float CovSoftMinLod;
		//--
		float HorizonThinScale;
		float ClusterScale;
		float TermsPad0;
		float TermsPad1;
	};

	// Volumetric cloud uniform block of one layer, filled by UpdateVolumetricCloudBuffer, copied into its
	// Backend::CloudLayerDraw and pushed by the scene renderer as pixel uniforms of the cloud passes.
	// Must match CBVolumetricCloud.hlsli layout exactly.
	struct alignas(16) CVolumetricCloudBuffer
	{
		// Row 0
		float CloudBottomHeight;
		float CloudTopHeight;
		float CloudThickness;
		float Coverage;
		//--
		// Row 1 (generic cloud type only - not reached for AltocumulusMid)
		float CloudDensity;
		float ShapeScale;
		float DetailScale;
		float DetailStrength;
		//--
		// Row 2
		float WeatherScale;  // used for lightning suppression UV in AltocumulusMid path
		float Absorption;
		float AmbientContrib;
		float SilverliningStr;
		//--
		// Row 3
		float PhaseForward;
		float PhaseBackward;
		float WindSpeed;
		float EvolutionSpeed;
		//--
		// Row 4
		Vector2 WindDirection;
		float   Time;
		float   JitterStrength;
		//--
		// Row 5
		Vector3 LightDirection;
		float   Padding0;
		//--
		// Row 6
		Vector3 LightColor;
		float   Padding1;
		//--
		// Row 7
		int PrimaryStepCount;
		int ShadowStepCount;
		int DetailNoiseEnabled;
		int DebugView;
		//--
		// Row 8
		Vector2 CloudRenderSize;
		Vector2 InvCloudRenderSize;
		//--
		// Row 9
		int   TemporalEnabled;
		float FrameIndex;
		float EarthRadius;
		float PlanetCenterY;
		//--
		// Row 10
		float HorizonFade;    // Multiplier on horizon atmospheric fade (0 = none, 1 = full).
		float DistanceFade;   // Multiplier on distance-based opacity falloff (0 = none, 1 = full).
		int   CloudType;      // Cloud category enum: 0=None, 1=AltocumulusMid, 2=Aurora
		float CloudCompositeScale; // Composite alpha multiplier: 1.0 = normal, <1.0 = bleed-through pass.
		//--
		// Row 11 - Altocumulus-specific appearance parameters (only used when CloudType == 1)
		float AltoBillowStrength;  // [0,1]      blend toward billow (abs-value) FBM noise
		float AltoCovSoftWidth;    // [0,0.25]   self-referential coverage soft-threshold width
		float AltoAbsorption;      // [0.0,5.0]  absorption coefficient for Altocumulus
		float AltoCloudSize;       // [0.2,5.0]  feature scale multiplier
		//--
		// Row 12 - Altocumulus extended parameters
		float AltoCloudAmount;     // [0.0,1.0]  coverage/fill control
		float AltoCloudBrightness; // [0.1,4.0]  brightness multiplier
		float AltoFbmLacunarity;   // [1.5,4.0]  FBM frequency ratio per octave
		float AltoFbmGain;         // [0.1,0.9]  FBM amplitude scaling per octave
		//--
		// Row 13 - Altocumulus cloud color
		Vector3 AltoCloudColor;    // [0,1] per channel - RGB tint for cloud top/highlights
		float   AltoThickness;     // [50,15000] cloud slab thickness for Altocumulus
		//--
		// Row 14 - Altocumulus dark / shadow color + underside softness
		Vector3 AltoCloudColorDark;// [0,1] per channel - RGB tint for cloud base/shadow
		float   AltoBottomSoftness;// [0,1] 0=flat slab bottom, 1=organic irregular underside
		//--
		// Row 15 - Altocumulus sky-height redistribution
		// 0 = uniform distribution. (+) = more/larger toward horizon. (-) = more/larger toward zenith.
		float   AltoZenithBias;   // [-1,1]  cloud distribution bias
		float   AltoHorizonWidth; // [0,1]  0=wide (to near horizon), 1=zenith-only cap
		float   AltoBleedDepth;  // [0,100] bleed clouds depth (0.01*val*CloudBottomHeight)
		float   DissolvePhase;   // [0,1] Transform dissolve progress. 0 = off, 1 = fully dissolved.
		//--
		// Row 16 - Altocumulus sky-height modulation (continued)
		float   AltoHeightBlendPower;   // [0.25,4]  exponent on the skyHeight ramp
		float   SunElevation;           // sin(pitch): +1 = zenith, 0 = horizon, -1 = nadir.
		float   CloudNightAmbient;      // [0,0.5] minimum ambient when sun is below horizon.
		float   CloudTwilightAmbient;   // [0,1] ambient contribution during twilight.
		//--
		// Row 17 - Lightning enable + frequencies
		int     LightningEnabled;      // 0 or 1
		float   LightningStrikeFreq;   // [0,1]
		float   LightningInternalFreq; // [0,1]
		int     IsDensityEmpty;
		//--
		// Row 18 - Lightning speed + glow
		float   LightningSpeed;        // [0.5,10]
		float   LightningInternalSpeed;// [1,20]
		float   LightningGlowIntensity;// [0.5,10]
		float   LightningFlashIntensity;// [0.5,15]
		//--
		// Row 19 - Lightning bolt color + ambient
		Vector3 LightningBoltColor;    // [0,1] per channel
		float   LightningAmbientContrib;// [0,1]
		//--
		// Row 20 - Sun screen-space UV + bolt scale params.
		// Set to (-1,-1) when no global lens flare is active or sun is behind camera.
		Vector2 SunScreenUV;               // projected sun UV in [0,1] x [0,1]
		float   LightningBoltLengthScale;    // [0.1,5] bolt length multiplier
		float   LightningBoltThicknessScale; // [0.1,5] bolt radius multiplier
		//--
		// Row 21 - Atmospheric sun-lighting multipliers (from AtmosphericSkySettings).
		float CloudSunLightIntensity;       // [0,5]   direct sun brightness multiplier.
		float CloudAmbientIntensity;        // [0,2]   ambient light multiplier.
		float CloudSilverliningStrength;    // [0,3]   silverlining / forward-scatter boost.
		float CloudForwardScatterStrength;  // [0,3]   broad HG scatter strength.
		//--
		// Row 22
		float CloudLightAbsorption;         // [0.1,5] Beer-Lambert absorption exponent (standard clouds).
		float CloudSunWarmthInfluence;      // [0,1]   sun color warmth blend.
		float CloudIsBleedPass;             // 0 = normal composite, 1 = bleed-through-mountains pass (un-fades horizon).
		float DriftOutProgress;             // [0,1] wind-directional dissolution progress (0 = normal, 1 = fully dissolved).
		//--
		// Row 23 - Compositor hybrid-blend thresholds
		float BlendThresholdHigh;           // [0,1]     luminance above which screen blend starts (bright side).
		float BlendThresholdHighWidth;      // [0.005,0.4] half-width of bright->alpha smoothstep.
		float BlendThresholdLow;            // [0,1]     luminance below which screen blend starts (dark side).
		float CloudMoonLightFactor;         // [0,1]     moonlight direct illumination factor (0 = day/no moon, >0 = moon contributing).
		//--
		// Row 24 - Sunset underside lighting
		Vector3 SunsetUndersideColor;       // Pre-computed sunset color (yellow->orange->red->magenta gradient).
		float   SunsetUndersideIntensity;   // [0,1] overall sunset underside activation (0 = off, 1 = full).
		//--
		// Row 25 - Sunset underside parameters
		float   SunsetUndersideSpread;      // [0.5,4] angular spread of sunset glow around sun direction.
		float   SunsetUndersideHeightFade;  // [0.5,4] exponent controlling how quickly glow fades from base to top.
		float   SunsetPad0;
		float   FormationPhase;             // [0,1] cloud formation phase (reverse dissolve). 0 = suppressed, 1 = fully formed.
		//--
		// Row 26 - Morph source density params (only used during CloudMorph transitions)
		float MorphSrcCloudSize;     // Source preset AltoCloudSize
		float MorphSrcCloudAmount;   // Source preset AltoCloudAmount
		float MorphSrcBillowStr;     // Source preset AltoBillowStrength
		float MorphSrcCovSoftWidth;  // Source preset AltoCovSoftWidth
		//--
		// Row 27 - Morph source density params continued
		float MorphSrcFbmLac;        // Source preset AltoFbmLacunarity
		float MorphSrcFbmGain;       // Source preset AltoFbmGain
		float MorphSrcBottomSoft;    // Source preset AltoBottomSoftness
		float MorphSrcZenithBias;    // Source preset AltoZenithBias
		//--
		// Row 28 - Morph source density params continued + morph activation flag
		float MorphSrcEvolutionSpd;  // Source preset EvolutionSpeed
		float MorphSrcHorizonWidth;  // Source preset AltoHorizonWidth
		float MorphActive;           // 0 = normal rendering, 1 = dual-density morph active
		float AltoFbmScale;          // [0.5,4]   FBM input pre-scale (2.032=reference)
		//--
		// Row 29 - Edge quality tuning
		float UpsampleSpatialSigma2;  // [0.5,8]  2*sigma^2 for bilateral upsampler spatial kernel
		float TemporalAlphaLow;       // [0,0.2]  below this alpha: temporal reuse OK (clear sky)
		float TemporalAlphaHigh;      // [0.8,1]  above this alpha: temporal reuse OK (cloud core)
		float AltoJitterAbsCap;       // [0.1,10] absorption cap used only for jitter amplitude
		//--
		// Row 30 - Curl warp amplitude + temporal blend + pre-integrated offsets
		float CurlWarpStrength;       // [0,2] curl domain-warp amplitude multiplier (0 = no warp)
		float TemporalBlendFactor;    // [0.02,1] EMA blend factor for temporal accumulation (lower = smoother)
		float EvoAccumOffset;        // Pre-integrated evolution offset (EvolutionSpeed*dt*0.05 accumulated). Used in evoOfs instead of EvolutionSpd*(CloudTime*0.05+WindSpeed*0.15) to prevent backwards drift on EvolutionSpeed transitions.
		float FlowAccumOffset;       // Pre-integrated flow time (EvolutionSpeed*dt*0.16 accumulated). Used in flowTime instead of CloudTime*EvolutionSpd*0.16 to prevent curl-warp and windBias reversing when EvolutionSpeed transitions to a lower value.
		//--
		// Row 31 - Pre-integrated FbmScale-aware advection offsets.
		// Used by Alto FBM p_advect to prevent time-lapse during AltoFbmScale transitions.
		// AltoFbmScale acts as a multiplier on (windOfs+evoOfs) inside the FBM input space;
		// since the offsets are already accumulated over time, applying the *current* FbmScale
		// retroactively rescales all past wind+evo motion in FBM space whenever AltoFbmScale
		// changes (e.g. preset transitions), causing the cloud field to scroll fast = time-lapse.
		// These accumulators bake AltoFbmScale into the integral so changes only affect future frames.
		float WindAccumOffsetScaled; // Integral of WindSpeed * AltoFbmScale * dt
		float EvoAccumOffsetScaled;  // Integral of EvolutionSpeed * AltoFbmScale * dt * 0.05
		float QualityLevel;          // 0 = Low, 1 = Medium, 2 = High (mirrors AtmosphericSkyQuality enum).
		float _PadRow31_1;
		//--
		// Rows 32-35 - Previous frame ViewProjection matrix for temporal reprojection.
		// Clouds are at infinite distance so only camera rotation matters.
		// Used to reproject history buffer UVs when the camera has rotated.
		Matrix PrevViewProjection;
		//--
		// Rows 36-42 - Frame constants derived on the CPU, read by the raymarch instead of being recomputed per sample.
		Vector3 AltoLitColor;
		float   AltoDirectScale;
		//--
		float AltoAmbientTerm;
		float AltoSilverScale;
		float AltoForwardTerm;
		float SubJitterScale;
		//--
		float LodNear;
		float LodInvRange;
		float AltoHorizonEdge;
		float AltoInvActiveRange;
		//--
		Vector3 AltoAdvection;
		float   TemporalStableAlphaLow;
		//--
		Vector3 AltoFbmAdvection;
		float   TemporalStableAlphaHigh;
		//--
		Vector2 CurlLowOffset;
		Vector2 CurlLowFlow;
		//--
		Vector2 CurlMidFlow;
		Vector2 CurlHighFlow;
		//--
		// Rows 43-54 - Density terms of the layer preset and of the morph source preset.
		CAltoDensityTerms AltoTerms;
		CAltoDensityTerms MorphSrcTerms;
	};

	static_assert(sizeof(CAltoDensityTerms) == 96, "CAltoDensityTerms must match AltoDensityTerms in HLSL.");
	static_assert(sizeof(CVolumetricCloudBuffer) == 576 + 112 + 192, "CVolumetricCloudBuffer must match CBVolumetricCloud.hlsli.");
}
