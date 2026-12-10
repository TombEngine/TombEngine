#pragma once

// ============================================================================
// SkyCloudDebug.h — ImGui-based debug overlay for the sky/cloud system.
//
// Contains:
//   - Parameter metadata system (CloudDebugParam)
//   - Full interactive editor with sliders, combo boxes, mouse-wheel editing
//   - Live runtime editing of current state and stored preset definitions
//   - Preset switching, transition triggering, random weather control
// ============================================================================

#include <string>
#include <vector>
#include "Game/Sky/SkyCloudSystem.h"
#include "Renderer/ConstantBuffers/GodRayBuffer.h"
#include "Renderer/ConstantBuffers/VolumetricCloudBuffer.h"

namespace TEN::Sky
{
	// ====================================================================
	// Parameter metadata — drives slider range, step, format.
	// ====================================================================

	struct CloudDebugParam
	{
		const char* Label    = "";
		float*      ValuePtr = nullptr;
		float       MinValue = 0.0f;
		float       MaxValue = 1.0f;
		float       Step     = 0.01f;      // Mouse-wheel increment.
		const char* Format   = "%.3f";     // Printf format for display.
		float       Default  = 0.0f;       // Preset default (for diff highlighting).
	};

	// ====================================================================
	// Public API
	// ====================================================================

	// Uniform values of the renderer shown by the window, passed in by the renderer that draws it.
	struct SkyDebugRendererState
	{
		const TEN::Renderer::ConstantBuffers::CVolumetricCloudBuffer* CloudBuffer		 = nullptr;
		const TEN::Renderer::ConstantBuffers::CGodRayBuffer*		  GodRayBuffer		 = nullptr;
		int														  CloudFrameCounterA = 0;
		int														  CloudFrameCounterB = 0;
	};

	/// Draw the unified sky debug window with "Clouds", "Sun/Moon/Horizon/Stars", "Atmospheric Sky", and "God Rays" tabs.
	/// Call once per frame when the debug overlay is visible.
	void DrawSkyDebugContents(const SkyDebugRendererState& rendererState);
	void DrawSkyDebugWindow(const SkyDebugRendererState& rendererState);

	/// Plain-text summary (for legacy debug page compatibility).
	std::string GetSkyCloudDebugText();
}
