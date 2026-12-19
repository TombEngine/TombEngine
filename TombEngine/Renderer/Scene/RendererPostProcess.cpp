#include "framework.h"
#include "Renderer/Renderer.h"

#include "Game/spotcam.h"
#include "Game/Sky/SkyCloudSystem.h"

using namespace TEN::Sky;

// Lens flare colors, passed to the scene renderer with the frame environment. The post-process and depth of field
// state is owned by the game (Game/effects/ViewEffects.h).

namespace TEN::Renderer
{
	// Combined transmittance of the active volumetric cloud layers, used to dim the sun and its lens flare.
	float Renderer::GetLensFlareCloudOcclusion() const
	{
		// The cloud layer transmittances are read back by PrepareCloudLayers.
		if (g_SkyCloudSystem.IsCloudAActive() || g_SkyCloudSystem.IsCloudBActive())
			return g_SkyCloudSystem.GetCombinedCloudTransmittance();

		return 1.0f;
	}

	// Final color of a lens flare: zero when the effect is disabled, scaled by the cloud cover and the sun elevation for
	// the global (sun) flare.
	Vector3 Renderer::GetLensFlareColor(const RendererLensFlare& lensFlare, float cloudOcclusion) const
	{
		// Suppress procedural starburst spike and ghost lens artifacts when the scripted lens flare disabled them
		// (e.g. moon-only night levels).
		if (!lensFlare.EffectsEnabled)
			return Vector3::Zero;

		auto flareColor = lensFlare.Color.ToVector3();
		if (!lensFlare.IsGlobal)
			return flareColor;

		// Hide global lens flares while the underwater sky preset is active: the sun is below the surface.
		if (g_SkyCloudSystem.IsUnderwaterSkyPresetActive())
			return Vector3::Zero;

		// Attenuate by cloud transmittance and fade below the horizon regardless of atmospheric sky state.
		// Direction.y = -sin(pitch) in TEN Y-down, so elevation = -Direction.y.
		float sunElevation = -lensFlare.Direction.y;
		float sunBelowFade = std::clamp(1.0f + sunElevation * 8.0f, 0.0f, 1.0f);
		sunBelowFade = sunBelowFade * sunBelowFade * (3.0f - 2.0f * sunBelowFade);
		return flareColor * cloudOcclusion * sunBelowFade;
	}
}