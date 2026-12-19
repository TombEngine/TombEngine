#include "framework.h"
#include "Game/control/control.h"

#include "Game/Animation/PoseCache.h"
#include "Game/camera.h"
#include "Game/CameraProjection.h"
#include "Game/collision/collide_room.h"
#include "Game/control/flipeffect.h"
#include "Game/control/lot.h"
#include "Game/control/volume.h"
#include "Game/effects/debris.h"
#include "Game/effects/Blood.h"
#include "Game/effects/bubble.h"
#include "Game/effects/Decal.h"
#include "Game/effects/DisplaySprite.h"
#include "Game/effects/drip.h"
#include "Game/effects/effects.h"
#include "Game/effects/Electricity.h"
#include "Game/effects/explosion.h"
#include "Game/effects/footprint.h"
#include "Game/effects/hair.h"
#include "Game/effects/Ripple.h"
#include "Game/effects/simple_particle.h"
#include "Game/effects/ParticleGroup.h"
#include "Game/effects/smoke.h"
#include "Game/effects/spark.h"
#include "Game/effects/Splash.h"
#include "Game/effects/Streamer.h"
#include "Game/effects/tomb4fx.h"
#include "Game/effects/ViewEffects.h"
#include "Game/effects/weather.h"
#include "Game/gui.h"
#include "Game/Hud/Hud.h"
#include "Game/Hud/DrawItems/DisplayItem.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_cheat.h"
#include "Game/Lara/lara_fire.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/Lara/lara_one_gun.h"
#include "Game/items.h"
#include "Game/pickup/pickup.h"
#include "Game/room.h"
#include "Game/savegame.h"
#include "Game/Setup.h"
#include "Game/Sky/SkyCloudSystem.h"
#include "Game/Sky/SkySettings.h"
#include "Game/spotcam.h"
#include "Math/Math.h"
#include "Objects/Effects/LensFlare.h"
#include "Objects/Effects/Fireflies.h"
#include "Objects/Generic/Object/objects.h"
#include "Objects/Generic/Object/rope.h"
#include "Objects/Generic/Switches/generic_switch.h"
#include "Objects/TR3/Emitter/tr3_bats_emitter.h"
#include "Objects/TR3/Entity/SophiaLeigh.h"
#include "Objects/TR3/Entity/FishSwarm.h"
#include "Objects/TR4/Entity/tr4_beetle_swarm.h"
#include "Objects/TR4/Entity/Locust.h"
#include "Objects/TR5/Emitter/tr5_bats_emitter.h"
#include "Objects/TR5/Emitter/tr5_rats_emitter.h"
#include "Objects/TR5/Emitter/tr5_spider_emitter.h"
#include "Objects/TR5/Trap/LaserBarrier.h"
#include "Objects/TR5/Trap/LaserBeam.h"
#include "Renderer/Backend/SceneRenderer.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Scripting/Include/Objects/ScriptInterfaceObjectsHandler.h"
#include "Scripting/Include/ScriptInterfaceGame.h"
#include "Scripting/Include/Strings/ScriptInterfaceStringsHandler.h"
#include "Scripting/Internal/TEN/Flow/Level/FlowLevel.h"
#include "Scripting/Internal/TEN/Properties/PropertyHandler.h"
#include "Scripting/Internal/TEN/Properties/PropertyUtils.h"
#include "Sound/sound.h"
#include "Specific/clock.h"
#include "Specific/Discord.h"
#include "Specific/EngineMain.h"
#include "Specific/Input/Input.h"
#include "Specific/level.h"
#include "Specific/Video/Video.h"

using namespace std::chrono;
using namespace TEN::Effects;
using namespace TEN::Effects::Blood;
using namespace TEN::Effects::Bubble;
using namespace TEN::Effects::Decal;
using namespace TEN::Effects::DisplaySprite;
using namespace TEN::Effects::Drip;
using namespace TEN::Effects::Electricity;
using namespace TEN::Effects::Environment;
using namespace TEN::Sky;
using namespace TEN::Effects::Explosion;
using namespace TEN::Effects::Fireflies;
using namespace TEN::Effects::Footprint;
using namespace TEN::Effects::Hair;
using namespace TEN::Effects::ParticleGroups;
using namespace TEN::Effects::Ripple;
using namespace TEN::Effects::Smoke;
using namespace TEN::Effects::Spark;
using namespace TEN::Effects::Splash;
using namespace TEN::Effects::Streamer;
using namespace TEN::Entities::Creatures::TR3;
using namespace TEN::Entities::Effects;
using namespace TEN::Entities::Generic;
using namespace TEN::Entities::Switches;
using namespace TEN::Entities::Traps;
using namespace TEN::Entities::TR3;
using namespace TEN::Entities::TR4;
using namespace TEN::Collision::Floordata;
using namespace TEN::Control::Volumes;
using namespace TEN::Hud;
using namespace TEN::Input;
using namespace TEN::Math;
using namespace TEN::Renderer;
using namespace TEN::Scripting::Properties;
using namespace TEN::SpotCam;
using namespace TEN::Utils::Discord;
using namespace TEN::Video;

constexpr auto DEATH_NO_INPUT_TIMEOUT = 10 * FPS;
constexpr auto DEATH_INPUT_TIMEOUT	  = 3 * FPS;

int GlobalCounter = 0;

bool InitializeGame	= false;
bool DoTheGame		= false;
bool JustLoaded		= false;
bool ThreadEnded	= false;
bool DebugMode		= false;

int RequiredStartPos;
int CurrentLevel;
int NextLevel;

bool  InItemControlLoop;
short ItemNewRoomNo;
short ItemNewRooms[MAX_ROOMS];

std::vector<int> ActiveItems;
std::vector<int> FreeItemSlots;

int ControlPhaseTime;

void DrawPhase(bool isTitle, float interpolationFactor)
{
	if (isTitle)
	{
		g_Renderer.RenderTitle(interpolationFactor);
	}
	else if (g_GameFlow->CurrentFreezeMode == FreezeMode::None)
	{
		g_Renderer.Render(interpolationFactor);
	}
	else
	{
		g_Renderer.RenderFreezeMode(interpolationFactor, g_GameFlow->CurrentFreezeMode == FreezeMode::Full);
	}

	g_Renderer.Lock();
	ApplyPendingWindowResize();
}

GameStatus GamePhase(bool insideMenu)
{
	auto time1 = std::chrono::high_resolution_clock::now();
	bool isTitle = (CurrentLevel == 0);

	TEN::CameraView::BeginCameraProjectionTick();
	g_Renderer.PrepareScene();
	g_Renderer.SaveOldState();
	BeginPoseTick();

	ClearFires();
	ClearLensFlares();
	ClearAllDisplaySprites();

	SetupInterpolation();
	PrepareCamera();

	RegeneratePickups();

	g_DrawItems.Prepare();
	g_GameStringsHandler->ProcessDisplayStrings(DELTA_TIME);

	// Controls are polled before OnLoop to allow input data to be overwritten by script API methods.
	HandleControls(isTitle);

	// Snapshot particle group positions before Lua moves them so the renderer can interpolate.
	StoreParticleGroupsInterpolationData();

	// Pre-loop script and event handling.
	g_GameScript->OnLoop(DELTA_TIME, false); // TODO: Don't use DELTA_TIME constant with high framerate.

	// Queued input actions are read again after OnLoop, so that remaining control loop can immediately register
	// emulated keypresses from the script.
	ApplyActionQueue();

	// Control lock is processed after handling scripts because builder may want to process input externally
	// while locking player from input.
	if (!isTitle && Lara.Control.IsLocked)
		ClearAllActions();

	// Item update should happen before camera update, so potential flyby/track camera triggers
	// are processed correctly.
	UpdateAllItems();
	UpdateLara(LaraItem, isTitle);
	TEN::Parenting::Update();
	g_GameScriptEntities->TestCollidingObjects();

	// Smash shatters and clear stopper flags under them.
	UpdateShatters();

	// Clear last selected item in inventory (must be after on loop event handling, so they can detect that).
	g_Gui.CancelInventorySelection();

	// Update weather.
	Weather.Update();

	// Update layered sky/cloud/weather system.
	g_SkyCloudSystem.Update(1.0f / 30.0f); // TEN runs at 30 ticks/sec.
	TEN::Sky::UpdateSkyAnimation();

	// Update effects.
	StreamerEffect.Update();
	UpdateWibble();
	UpdateSparks();
	UpdateFireSparks();
	UpdateSmoke();
	UpdateBlood();
	UpdateBubbles();
	UpdateDebris();
	UpdateGunFlashes();
	UpdateGunShells();
	UpdateDecals();
	UpdateFootprints();
	UpdateSplashes();
	UpdateElectricityArcs();
	UpdateHelicalLasers();
	UpdateDrips();
	UpdateRats();
	UpdateRipples();
	UpdateBats();
	UpdateTr3Bats();
	UpdateSpiders();
	UpdateSparkParticles();
	UpdateSmokeParticles();
	UpdateSimpleParticles();
	UpdateParticleGroups();
	UpdateExplosionParticles();
	UpdateShockwaves();
	UpdateBeetleSwarm();
	UpdateLocusts();
	UpdateUnderwaterBloodParticles();
	UpdateFishSwarm();
	UpdateFireflySwarm();
	UpdateGlobalLensFlare();
	UpdateMaterials();

	// Update HUD.
	g_Hud.Update(*LaraItem);
	g_DrawItems.Update();
	UpdateFadeScreenAndCinematicBars();

	// Rumble screen (like in submarine level of TRC).
	if (g_GameFlow->GetLevel(CurrentLevel)->GetRumbleEnabled())
		RumbleScreen();

	DoFlipEffect(FlipEffect, LaraItem);

	PlaySoundSources();
	Sound_UpdateScene();

	auto gameStatus = GameStatus::Normal;

	if (!insideMenu)
	{
		// Handle inventory, pause, load, save screens.
		gameStatus = HandleMenuCalls(isTitle);

		// Handle global input events.
		if (gameStatus == GameStatus::Normal)
			gameStatus = HandleGlobalInputEvents(isTitle);
	}

	if (gameStatus != GameStatus::Normal)
	{
		// Call post-loop callbacks last time and end level.
		g_GameScript->OnLoop(DELTA_TIME, true);
		g_GameScript->OnEnd(gameStatus);
	}
	else
	{
		// Post-loop script and event handling.
		g_GameScript->OnLoop(DELTA_TIME, true);
	}

	UpdateCamera();

	// Clear savegame loaded flag.
	JustLoaded = false;

	// Update timers.
	SaveGame::Statistics.Game.TimeTaken++;
	SaveGame::Statistics.Level.TimeTaken++;
	GlobalCounter++;

	auto time2 = std::chrono::high_resolution_clock::now();
	ControlPhaseTime = (std::chrono::duration_cast<std::chrono::nanoseconds>(time2 - time1)).count() / 1000000;

	FinalizePoses();

	return gameStatus;
}

GameStatus FreezePhase()
{
	// If needed when first entering freeze mode, do initialization.
	if (g_GameFlow->LastFreezeMode == FreezeMode::None)
	{
		// Capture the screen for drawing it as a background.
		if (g_GameFlow->CurrentFreezeMode == FreezeMode::Full)
			g_Renderer.DumpGameScene(SceneRenderMode::NoHud);

		StopRumble();
	}
	
	// Update last freeze mode here, so that items won't update inside freeze loop.
	g_GameFlow->LastFreezeMode = g_GameFlow->CurrentFreezeMode;

	TEN::CameraView::BeginCameraProjectionTick();
	g_Renderer.PrepareScene();
	g_Renderer.SaveOldState();
	BeginPoseTick();

	ClearLensFlares();
	ClearAllDisplaySprites();

	SetupInterpolation();
	PrepareCamera();

	g_DrawItems.Prepare();
	g_GameStringsHandler->ProcessDisplayStrings(DELTA_TIME);

	// Track previous player animation to queue hair update if needed.
	int lastAnimNumber = LaraItem->Animation.AnimNumber;

	// Poll controls and call scripting events.
	HandleControls(false);
	g_GameScript->OnFreeze();

	// Partially update scene if not using full freeze mode.
	if (g_GameFlow->LastFreezeMode != FreezeMode::Full)
	{
		if (g_GameFlow->LastFreezeMode == FreezeMode::Player)
			UpdateLara(LaraItem, false);

		UpdateAllItems();
		TEN::Parenting::Update();
		UpdateGlobalLensFlare();
		UpdateFadeScreenAndCinematicBars();
		Weather.Update(true);

		UpdateCamera();

		PlaySoundSources();
		Sound_UpdateScene();
	}

	g_DrawItems.Update();

	// HACK: Update player hair if animation was switched in spectator mode.
	// Needed for photo mode and other similar functionality.
	if (g_GameFlow->LastFreezeMode == FreezeMode::Spectator &&
		lastAnimNumber != LaraItem->Animation.AnimNumber)
	{
		lastAnimNumber = LaraItem->Animation.AnimNumber;
		for (int i = 0; i < FPS; i++)
			HairEffect.Update(*LaraItem);
	}

	// Update last freeze mode again, as it may have been changed in a script.
	g_GameFlow->LastFreezeMode = g_GameFlow->CurrentFreezeMode;

	FinalizePoses();

	return GameStatus::Normal;
}

GameStatus ControlPhase(bool insideMenu)
{
	// For safety, only allow to break game loop in non-title levels.
	if (g_GameFlow->CurrentFreezeMode == FreezeMode::None || CurrentLevel == 0)
	{
		return GamePhase(insideMenu);
	}
	else
	{
		return FreezePhase();
	}
}

int SDLCALL GameMain(void *)
{
	TENLog("Starting GameMain()...", LogLevel::Info);

	TimeInit();

	// Proceed with intro content only if game isn't started from the editor.
	if (CurrentLevel == NO_VALUE)
	{
		// Do fixed-time title image.
		if (!g_GameFlow->IntroImagePath.empty())
			g_Renderer.RenderTitleImage();

		// Play intro video.
		if (!g_GameFlow->IntroVideoPath.empty())
		{
			g_VideoPlayer.Play(g_GameFlow->GetGameDir() + g_GameFlow->IntroVideoPath);
			while (DoTheGame && g_VideoPlayer.Update());
		}
	}

	// Execute Lua gameflow and play game.
	g_GameFlow->DoFlow();
	
	// Exit game.
	DeInitialize();
	TEN::Renderer::Backend::g_SceneRenderer.ReleaseThread();
	DoTheGame = false;

	SDL_Event ev{};
	ev.type = SDL_EVENT_QUIT;
	SDL_PushEvent(&ev);

	return 0;
}

GameStatus DoLevel(int levelIndex, bool loadGame)
{
	bool isTitle = !levelIndex;

	TENLog(isTitle ? "DoTitle" : "DoLevel", LogLevel::Info);

	// Load level. Fall back to title if unsuccessful.
	if (!LoadLevelFile(levelIndex))
		return (isTitle ? GameStatus::ExitGame : GameStatus::ExitToTitle);

	// Initialize items, effects, lots, and cameras.
	HairEffect.Initialize();
	InitializeCamera();
	InitializeSpotCamSequences(isTitle);
	InitializeItemBoxData();
	InitializeSpecialEffects();

	// Initialize scripting.
	InitializeScripting(levelIndex, loadGame);
	InitializeProperties();
	InitializeNodeScripts();

	// Initialize menu and inventory state.
	g_Gui.Initialize();

	// Initialize game variables and optionally load game.
	InitializeOrLoadGame(loadGame);

	// Refresh Discord presence.
	UpdateDiscordPresence(levelIndex);

	// DoGameLoop() returns only when level has ended.
	return DoGameLoop(levelIndex);
}

void UpdateShatters()
{
	if (!SmashedMeshCount)
		return;

	do
	{
		SmashedMeshCount--;

		auto* floor = GetFloor(
			SmashedMesh[SmashedMeshCount]->Pose.Position.x,
			SmashedMesh[SmashedMeshCount]->Pose.Position.y,
			SmashedMesh[SmashedMeshCount]->Pose.Position.z,
			&SmashedMeshRoom[SmashedMeshCount]);

		TestTriggers(SmashedMesh[SmashedMeshCount]->Pose.Position.x,
			SmashedMesh[SmashedMeshCount]->Pose.Position.y,
			SmashedMesh[SmashedMeshCount]->Pose.Position.z,
			SmashedMeshRoom[SmashedMeshCount], true);

		TestVolumes(SmashedMeshRoom[SmashedMeshCount], SmashedMesh[SmashedMeshCount]);

		floor->Stopper = false;
		SmashedMesh[SmashedMeshCount] = 0;
	}
	while (SmashedMeshCount != 0);
}

void KillMoveItems()
{
	if (ItemNewRoomNo > 0)
	{
		for (int i = 0; i < ItemNewRoomNo; i++)
		{
			int itemNumber = ItemNewRooms[i * 2];
			if (itemNumber >= 0)
			{
				ItemNewRoom(itemNumber, ItemNewRooms[(i * 2) + 1]);
			}
			else
			{
				KillItem(itemNumber & 0x7FFF);
			}
		}
	}

	ItemNewRoomNo = 0;
}

// NOTE: No one should use this ever again.
int GetRandomControl()
{
	return Random::GenerateInt();
}

int GetRandomDraw()
{
	return Random::GenerateInt();
}

void DeInitialize()
{
	g_VideoPlayer.DeInitialize();
	Sound_DeInit();
	DeinitializeInput();
	DeInitializeDiscord();

	delete g_GameScript;
	g_GameScript = nullptr;

	delete g_GameFlow;
	g_GameFlow = nullptr;

	delete g_GameScriptEntities;
	g_GameScriptEntities = nullptr;

	delete g_GameStringsHandler;
	g_GameStringsHandler = nullptr;
}

void CleanUp()
{
	// Reset oscillator seed.
	Wibble = 0;

	// Reset extra camera angles.
	Camera.extraAngle = 0;
	Camera.extraElevation = 0;

	// Clear player lock, otherwise controls will lock if user exits to title while playing flyby with locked controls.
	Lara.Control.IsLocked = false;

	// Resets lightning and wind parameters to avoid holding over previous weather to new level.
	Weather.Clear();
	TEN::Sky::GetDustStormSettings() = {};

	// Reset the layered sky/cloud/weather system to default state for the new level.
	g_SkyCloudSystem.Initialize();

	// Clear creatures, otherwise list of active creatures from previous level will spill into new level.
	ActiveCreatures.clear();

	// Clear ropes.
	Ropes.clear();

	// Clear camera data.
	ClearSpotCamSequences();
	ClearCinematicBars();

	// Clear effects.
	StreamerEffect.Clear();
	ClearUnderwaterBloodParticles();
	ClearBubbles();
	ClearAllDisplaySprites();
	ClearDecals();
	ClearFootprints();
	ClearDrips();
	ClearRipples();
	ClearSplashes();
	ClearLaserBarrierEffects();
	ClearLaserBeamEffects();
	ClearSophiaLeighEffects();
	DisableSmokeParticles();
	DisableSparkParticles();
	DisableDebris();

	// Clear swarm enemies.
	ClearSwarmEnemies(nullptr);

	// Clear HUD.
	g_Hud.Clear();
	g_DrawItems.Clear();

	// Clear soundtrack masks.
	ClearSoundTrackMasks();

	// Clear all remaining renderer data.
	g_Renderer.ClearScene();
	TEN::Effects::ViewEffects::ResetViewEffects();

	// Reset Itemcamera
	ClearObjCamera();
}

void InitializeScripting(int levelIndex, bool loadGame)
{
	g_GameStringsHandler->ClearDisplayStrings();
	g_GameScript->ResetScripts(!levelIndex || loadGame);

	auto gameDir = g_GameFlow->GetGameDir();
	auto autoexecScriptFileName = gameDir + "Scripts/Autoexec.lua";

	if (std::filesystem::is_regular_file(autoexecScriptFileName))
	{
		TENLog("Loading autoexec script...", LogLevel::Info);
		g_GameScript->ExecuteScriptFile(gameDir + "Scripts/Autoexec.lua");
	}

	const auto& level = *g_GameFlow->GetLevel(levelIndex);

	// Run level script if it exists.
	if (!level.ScriptFileName.empty())
	{
		auto levelScriptName = gameDir + level.ScriptFileName;
		if (std::filesystem::is_regular_file(levelScriptName))
		{
			TENLog("Loading level script...", LogLevel::Info);
			g_GameScript->ExecuteScriptFile(levelScriptName);
		}
		else
		{
			TENLog("Level script not found: " + levelScriptName, LogLevel::Warning);
		}

		g_GameScript->InitCallbacks();
		g_GameStringsHandler->SetCallbackDrawString([](const std::string& key, D3DCOLOR color, Vec2 pos, Vec2 area, float scale, int flags)
		{
			g_Renderer.AddString(
				key,
				Vector2((pos.x / g_Configuration.ScreenWidth)  * DISPLAY_SPACE_RES.x,
						(pos.y / g_Configuration.ScreenHeight) * DISPLAY_SPACE_RES.y),
				Vector2((area.x / g_Configuration.ScreenWidth)  * DISPLAY_SPACE_RES.x,
						(area.y / g_Configuration.ScreenHeight) * DISPLAY_SPACE_RES.y),
				Color(color), scale, flags);
		});
	}

	// Execute property script blob.
	if (!g_Level.PropertyBlob.empty())
	{
		TENLog("Executing property script blob...", LogLevel::Info);
		g_GameScript->ExecuteString(g_Level.PropertyBlob);
	}

	// Play default background music.
	if (!loadGame)
		PlaySoundTrack(level.GetAmbientTrack(), SoundTrackType::BGM, 0, SOUND_XFADETIME_LEVELJUMP);
}

void DeInitializeScripting(int levelIndex, GameStatus reason)
{
	// Reload gameflow script to clear level script variables.
	if (reason != GameStatus::ExitGame)
		g_GameFlow->LoadFlowScript();

	g_GameScript->FreeLevelScripts();
	g_GameScriptEntities->FreeEntities();

	// If level index is 0, it means we are in a title level and game variables should be cleared.
	if (levelIndex == 0)
		g_GameScript->ResetScripts(true);

	// Always save global variables on any script deinit event.
	SaveGame::SaveGlobalVars();
}

void InitializeOrLoadGame(bool loadGame)
{
	g_Gui.SetInventoryItemChosen(NO_VALUE);
	g_Gui.SetEnterInventory(NO_VALUE);

	// Restore game?
	if (loadGame)
	{
		// Cancel any in-progress transitions before restoring the saved state,
		// so the saved sky/preset takes effect cleanly without interference.
		g_SkyCloudSystem.StopAllTransitions();

		if (!SaveGame::Load(g_GameFlow->SelectedSaveGame))
		{
			NextLevel = g_GameFlow->GetNumLevels();
			return;
		}

		InitializeGame = false;

		g_Hud.StatusBars.Clamp(*LaraItem);
		g_GameFlow->SelectedSaveGame = 0;
		g_GameScript->OnLoad();
	}
	else
	{
		// If not loading savegame, clear all info.
		SaveGame::Statistics.Level = {};
		SaveGame::Statistics.SecretBits = 0;

		if (InitializeGame)
		{
			// Clear all game info as well.
			SaveGame::Statistics.Game = {};
			InitializeGame = false;

			SaveGame::ResetHub();
			TENLog("Starting new game.", LogLevel::Info);
		}
		else
		{
			SaveGame::LoadHub(CurrentLevel);
			TENLog("Starting new level.", LogLevel::Info);
		}

		g_GameScript->OnStart();
	}
}

GameStatus DoGameLoop(int levelIndex)
{
	int frameCount = LOOP_FRAME_COUNT;
	auto& status = g_GameFlow->LastGameStatus;

	// Before entering actual game loop, GamePhase() must be called once to sort out
	// various runtime shenanigangs (e.g. hair or freeze mode initialization).
	status = GamePhase(false);

	g_Synchronizer.Init();
	bool legacy30FpsDoneDraw = false;

	while (DoTheGame)
	{
		g_Synchronizer.Sync();

		if (g_VideoPlayer.Update())
			continue;

		while (g_Synchronizer.Synced())
		{
			status = ControlPhase(false);
			g_Synchronizer.Step();

			legacy30FpsDoneDraw = false;
		}

		if (g_VideoPlayer.IsBackgroundPlaybackQueued())
			continue;

		if (status != GameStatus::Normal)
			break;

		if (g_GameFlow->LastFreezeMode != g_GameFlow->CurrentFreezeMode)
			continue;

		if (!g_Configuration.EnableHighFramerate)
		{
			if (!legacy30FpsDoneDraw)
			{
				DrawPhase(!levelIndex, 0.0f);
				legacy30FpsDoneDraw = true;
			}
		}
		else
		{
			DrawPhase(!levelIndex, g_Synchronizer.GetInterpolationFactor());
		}
	}

	EndGameLoop(levelIndex, DoTheGame ? status : GameStatus::ExitGame);

	return status;
}

void EndGameLoop(int levelIndex, GameStatus reason)
{
	// Stop all sky transitions so the loading-screen screenshot and any remaining
	// frames are free of mid-transition artefacts.
	g_SkyCloudSystem.StopAllTransitions();

	// Save last screenshot for loading screen.
	g_Renderer.DumpGameScene(SceneRenderMode::Full);

	if (reason == GameStatus::LevelComplete)
		SaveGame::SaveHub(levelIndex);

	DeInitializeScripting(levelIndex, reason);

	g_VideoPlayer.Stop();
	StopAllSounds();
	StopSoundTracks(SOUND_XFADETIME_LEVELJUMP, true);
	StopRumble();
}

void SetupInterpolation()
{
	for (auto& item : g_Level.Items)
		item.DisableInterpolation = false;

	// HACK: Remove after ScriptInterfaceFlowHandler is deprecated.
	auto* level = (Level*)g_GameFlow->GetLevel(CurrentLevel);
	level->Horizon1.SetPosition(level->Horizon1.GetPosition(), true);
	level->Horizon2.SetPosition(level->Horizon2.GetPosition(), true);
	level->Horizon1.SetRotation(level->Horizon1.GetRotation(), true);
	level->Horizon2.SetRotation(level->Horizon2.GetRotation(), true);
}

void HandleControls(bool isTitle)
{
	SetRelativeMouseMode(!isTitle && g_GameFlow->CurrentFreezeMode != FreezeMode::Full);

	// Poll input devices and update input variables.
	// TODO: To allow cutscene skipping later, don't clear Deselect action.
	UpdateInputActions(false, true);

	if (isTitle)
		ClearAction(In::Look);
}

GameStatus HandleMenuCalls(bool isTitle)
{
	auto gameStatus = GameStatus::Normal;

	if (ScreenFading)
		return gameStatus;

	if (isTitle)
	{
		auto invStatus = g_Gui.TitleOptions(LaraItem);

		switch (invStatus)
		{
		case InventoryResult::NewGame:
		case InventoryResult::NewGameSelectedLevel:
			return GameStatus::NewGame;

		case InventoryResult::HomeLevel:
			return GameStatus::HomeLevel;
			break;

		case InventoryResult::LoadGame:
			return GameStatus::LoadGame;

		case InventoryResult::ExitGame:
			return GameStatus::ExitGame;
		}

		return gameStatus;
	}

	bool playerAlive = LaraItem->HitPoints > 0;
	bool inventoryEnabled = g_GameFlow->GetSettings()->Gameplay.EnableInventory;
	
	bool doLoad      = IsClicked(In::Load) || 
					   (!IsClicked(In::Inventory) && !NoAction() && SaveGame::IsLoadGamePossible() && Lara.Control.Count.Death > DEATH_INPUT_TIMEOUT);
	bool doSave      = IsClicked(In::Save) && playerAlive;
	bool doPause     = IsClicked(In::Pause) && playerAlive;
	bool doInventory = (IsClicked(In::Inventory) || g_Gui.GetEnterInventory() != NO_VALUE) && playerAlive;

	// Handle inventory.
	if (doSave && g_GameFlow->IsLoadSaveEnabled() && g_Gui.GetInventoryMode() != InventoryMode::Save && inventoryEnabled)
	{
		SaveGame::LoadHeaders();
		g_Gui.SetInventoryMode(InventoryMode::Save);
		g_Gui.CallInventory(LaraItem, false);
	}
	else if (doLoad && g_GameFlow->IsLoadSaveEnabled() && g_Gui.GetInventoryMode() != InventoryMode::Load && inventoryEnabled)
	{
		SaveGame::LoadHeaders();
		g_Gui.SetInventoryMode(InventoryMode::Load);
		if (g_Gui.CallInventory(LaraItem, false))
			gameStatus = GameStatus::LoadGame;
	}
	else if (doPause && g_Gui.GetInventoryMode() != InventoryMode::Pause)
	{
		if (g_Gui.CallPause())
			gameStatus = GameStatus::ExitToTitle;
	}
	else if (doInventory && LaraItem->HitPoints > 0 && !Lara.Control.Look.IsUsingBinoculars && inventoryEnabled)
	{

		if (g_Gui.CallInventory(LaraItem, true))
			gameStatus = GameStatus::LoadGame;
	}

	if (gameStatus != GameStatus::Normal)
	{
		StopAllSounds();
		StopRumble();
	}

	return gameStatus;
}

GameStatus HandleGlobalInputEvents(bool isTitle)
{
	if (isTitle)
		return GameStatus::Normal;

	// Check if player dead.
	if (Lara.Control.Count.Death > DEATH_NO_INPUT_TIMEOUT ||
		Lara.Control.Count.Death > DEATH_INPUT_TIMEOUT && !NoAction())
	{
		// TODO: Maybe do game over menu like some PSX versions have?
		return GameStatus::LaraDead;
	}

	// Check if level has been completed.
	// Negative NextLevel indicates that a savegame must be loaded from corresponding slot.
	if (NextLevel > 0)
	{
		return GameStatus::LevelComplete;
	}
	else if (NextLevel < 0)
	{
		g_GameFlow->SelectedSaveGame = -(NextLevel + 1);
		return GameStatus::LoadGame;
	}

	return GameStatus::Normal;
}
