#pragma once

#include "Renderer/RendererEnums.h"
#include "Renderer/Structures/RendererDofMode.h"

// Full screen effects of the view set by game code, scripts and savegames: the post-process color scheme, its strength
// and tint, and the depth of field. The renderer reads them for each frame.

namespace TEN::Effects::ViewEffects
{
	using TEN::Renderer::Structures::DOFState;

	void ResetViewEffects();

	PostProcessMode GetPostProcessMode();
	float			GetPostProcessStrength();
	Vector3			GetPostProcessTint();
	void			SetPostProcessMode(PostProcessMode mode);
	void			SetPostProcessStrength(float strength);
	void			SetPostProcessTint(const Vector3& tint);

	// The saved depth of field, which temporary overrides (flyby cameras) do not change, and the one used by the frame.
	DOFState GetDOF();
	DOFState GetCurrentDOF();

	// Range is clamped to zero or more and strength to [0, 1]. A saved state is restored by RestoreDOF after overrides.
	void SetDOF(const DOFState& state, bool save = true);
	void RestoreDOF();
}
