#include "framework.h"
#include "Game/effects/ViewEffects.h"

namespace TEN::Effects::ViewEffects
{
	static auto PostProcess			= PostProcessMode::None;
	static auto PostProcessStrength = 1.0f;
	static auto PostProcessTint		= (Vector3)NEUTRAL_COLOR;
	static auto CurrentDOF			= DOFState{};
	static auto SavedDOF			= DOFState{};

	void ResetViewEffects()
	{
		PostProcess = PostProcessMode::None;
		PostProcessStrength = 1.0f;
		PostProcessTint = (Vector3)NEUTRAL_COLOR;
		SetDOF({});
	}

	PostProcessMode GetPostProcessMode()
	{
		return PostProcess;
	}

	float GetPostProcessStrength()
	{
		return PostProcessStrength;
	}

	Vector3 GetPostProcessTint()
	{
		return PostProcessTint;
	}

	void SetPostProcessMode(PostProcessMode mode)
	{
		PostProcess = mode;
	}

	void SetPostProcessStrength(float strength)
	{
		PostProcessStrength = strength;
	}

	void SetPostProcessTint(const Vector3& tint)
	{
		PostProcessTint = tint;
	}

	DOFState GetDOF()
	{
		return SavedDOF;
	}

	DOFState GetCurrentDOF()
	{
		return CurrentDOF;
	}

	void SetDOF(const DOFState& state, bool save)
	{
		CurrentDOF.Mode = state.Mode;
		CurrentDOF.Distance = state.Distance;
		CurrentDOF.Range = std::max(0.0f, state.Range);
		CurrentDOF.Strength = std::clamp(state.Strength, 0.0f, 1.0f);

		if (save)
			SavedDOF = CurrentDOF;
	}

	void RestoreDOF()
	{
		CurrentDOF = SavedDOF;
	}
}
