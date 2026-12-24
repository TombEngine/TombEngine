#pragma once

#include "Math/Math.h"
#include "Specific/Input/Input.h"
#include "Renderer/RendererEnums.h"
#include "Renderer/Sky/SkyQuality.h"
#include "Sound/sound.h"

using namespace TEN::Input;
using namespace TEN::Math;
using TEN::AtmosphericSkyQuality;

enum class MenuOptionLoopingMode
{
	AllMenus,
	SaveLoadOnly,
	Disabled
};

struct GameConfiguration
{
	static constexpr auto DEFAULT_SHADOW_MAP_SIZE	= 1024;
	static constexpr auto DEFAULT_SHADOW_BLOBS_MAX	= 16;
	static constexpr auto DEFAULT_MOUSE_SENSITIVITY = 6;

	// Graphics

	int		   ScreenWidth		  = 0;
	int		   ScreenHeight		  = 0;
	float	   Gamma			  = 1.0f;
	bool	   EnableWindowedMode = false;
	ShadowMode ShadowType		  = ShadowMode::None;
	int		   ShadowMapSize	  = DEFAULT_SHADOW_MAP_SIZE;
	int		   ShadowBlobsMax	  = DEFAULT_SHADOW_BLOBS_MAX;
	bool	   EnableCaustics	  = false;
	bool	   EnableDecals		  = true;
	bool	   EnableAmbientOcclusion = false;
	bool	   EnableHighFramerate    = true;
	AntialiasingMode AntialiasingMode = AntialiasingMode::None;
	RenderScaleMode RenderScale = RenderScaleMode::Native;
	GraphicsBackend GraphicsBackend = GraphicsBackend::Default;
	AtmosphericSkyQuality AtmosphericSkyQuality = AtmosphericSkyQuality::Medium;

	// Sound

	int	 SoundDevice  = 0;
	bool EnableSound  = false;
	bool EnableReverb = false;
	int	 MusicVolume  = VOLUME_MAX;
	int	 SfxVolume	  = VOLUME_MAX;

	// Gameplay

	bool EnableSubtitles				= false;
	bool EnableAutoMonkeySwingJump		= false;
	bool EnableAutoTargeting			= false;
	bool EnableTargetHighlighter		= false;
	bool EnableInteractionHighlighter	= false;
	bool EnableRumble					= false;
	bool EnableThumbstickCamera			= false;

	// Input
	int					  MouseSensitivity		= DEFAULT_MOUSE_SENSITIVITY;
	MenuOptionLoopingMode MenuOptionLoopingMode = MenuOptionLoopingMode::SaveLoadOnly;
	GamepadType			  LastGamepadType		= GamepadType::Xbox;
	BindingProfile		  Bindings				= {};

	std::vector<Vector2i>	SupportedScreenResolutions	= {};
	std::string				AdapterName					= {};
	std::vector<BassDevice> SupportedSoundDevices				= {};
};

void InitDefaultConfiguration();
bool LoadConfiguration();
bool SaveConfiguration();
void SetAudioConfiguration(const GameConfiguration& config);
AntialiasingMode GetAntialiasingMode(int value);
RenderScaleMode GetRenderScaleMode(int value);
// Size of the game window in pixels, which the renderer follows.
Vector2i GetConfiguredScreenResolution();
// Incremented whenever the game changes a graphics setting the renderer shows, such as the resolution or gamma.
void InvalidateGraphicsSettings();
unsigned int GetGraphicsSettingsRevision();

std::vector<GraphicsBackend> GetSupportedGraphicsBackends();
GraphicsBackend GetEffectiveGraphicsBackend(GraphicsBackend backend);

extern GameConfiguration g_Configuration;
