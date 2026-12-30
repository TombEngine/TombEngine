#pragma once

#include "Game/Animation/Animation.h"
#include "Game/control/box.h"
#include "Game/effects/effects.h"
#include "Game/effects/Electricity.h"
#include "Game/gui.h"
#include "Game/Hud/DrawItems/DrawItems.h"
#include "Game/Hud/Hud.h"
#include "Game/Hud/PickupSummary.h"
#include "Game/items.h"
#include "Game/Setup.h"
#include "Math/Math.h"
#include "Math/SimpleMath.h"
#include "Renderer/Backend/OverlayTypes.h"
#include "Renderer/Backend/SkyTypes.h"
#include "Renderer/ConstantBuffers/AtmosphericSkyBuffer.h"
#include "Renderer/ConstantBuffers/DustStormBuffer.h"
#include "Renderer/ConstantBuffers/GodRayBuffer.h"
#include "Renderer/ConstantBuffers/VolumetricCloudBuffer.h"
#include "Renderer/RendererEnums.h"
#include "Renderer/RendererUtils.h"
#include "Renderer/RHI/MemoryTracker.h"
#include "Renderer/Scene/Frustum.h"
#include "Renderer/Scene/RenderView.h"
#include "Renderer/Sky/AtmosphericSkySettings.h"
#include "Renderer/Sky/AuroraSettings.h"
#include "Renderer/Sky/CloudNoiseTexture.h"
#include "Renderer/Sky/DustStormSettings.h"
#include "Renderer/Sky/GodRaySettings.h"
#include "Renderer/Sky/MoonSettings.h"
#include "Renderer/Sky/UnderwaterSkySettings.h"
#include "Renderer/Sky/VolumetricCloud.h"
#include "Renderer/Structures/RendererAnimatedTexture.h"
#include "Renderer/Structures/RendererAnimatedTextureSet.h"
#include "Renderer/Structures/RendererBone.h"
#include "Renderer/Structures/RendererDofMode.h"
#include "Renderer/Structures/RendererDoor.h"
#include "Renderer/Structures/RendererEffect.h"
#include "Renderer/Structures/RendererHudBar.h"
#include "Renderer/Structures/RendererImage.h"
#include "Renderer/Structures/RendererItem.h"
#include "Renderer/Structures/RendererLight.h"
#include "Renderer/Structures/RendererLine3D.h"
#include "Renderer/Structures/RendererMesh.h"
#include "Renderer/Structures/RendererObject.h"
#include "Renderer/Structures/RendererPosedMesh.h"
#include "Renderer/Structures/RendererRoom.h"
#include "Renderer/Structures/RendererSprite.h"
#include "Renderer/Structures/RendererStringToDraw.h"
#include "Renderer/Structures/RendererTriangle3D.h"
#include "Renderer/Structures/Vertex.h"
#include "Renderer/UI/Font.h"
#include "Specific/Benchmark.h"
#include "Specific/level.h"
#include "Specific/Structures/fast_vector.h"

using namespace TEN::Animation;

enum GAME_OBJECT_ID : short;
enum class SphereSpaceType;
class EulerAngles;
struct AnimFrameInterpData;
struct CAMERA_INFO;

namespace TEN::Effects::Environment
{
	struct StarParticle;
	struct MeteorParticle;
}

namespace TEN::Renderer::Backend
{
	struct SceneFrameStats;
}

namespace TEN::Renderer
{
	using namespace TEN::Effects::Electricity;
	using namespace TEN::Gui;
	using namespace TEN::Hud;
	using namespace TEN::Renderer::ConstantBuffers;
	using namespace TEN::Renderer::Structures;
	using namespace TEN::Renderer::Utils;
	using namespace TEN::Math::Library;

	// CPU frontend of the renderer used by the game code (g_Renderer). Each frame it culls rooms through portals,
	// collects items, statics, lights, effects, sprites and sorted faces into a RenderView, prepares sky effects
	// and records the 2D layer; SubmitFrame then hands everything to Backend::g_SceneRenderer, which owns all GPU work.
	class Renderer
	{
	private:
		// Cameras: current game camera, previous one for interpolation and the interpolated one rendered this frame.
		RenderView _gameCamera;
		RenderView _oldGameCamera;
		RenderView _currentGameCamera;
		bool	   _isCameraInterpolationSuspended = false; // Set when the scene behind a menu is rebuilt from the current camera.
		std::vector<BoundingSphere> _blobShadowSpheres = {}; // Nearest blob shadow casters of the frame.

		// Sky effects state. The C*Buffer members are uniform blocks filled on the CPU and pushed by the scene renderer.
		// Volumetric cloud layer A uses _cloudState and layer B _cloudStateB; both share the noise textures.
		ConstantBuffers::CVolumetricCloudBuffer _stVolumetricCloud;
		VolumetricCloud::CloudNoiseTextures		_cloudNoiseTextures;
		VolumetricCloud::CloudRuntimeState		_cloudState;
		VolumetricCloud::CloudRuntimeState		_cloudStateB;
		ConstantBuffers::CAtmosphericSkyBuffer	_stAtmosphericSky;
		ConstantBuffers::CGodRayBuffer			_stGodRay;
		ConstantBuffers::CDustStormBuffer		_stDustStorm;

		// Text queued for the 2D layer, and the color of blinking strings.
		Font _gameFont = {};
		std::vector<RendererStringToDraw> _stringsToDraw;
		Vector4 _blinkColorValue = Vector4::Zero;
		float _blinkTime = 0.0f;

		// 2D layer recorded for the scene renderer until the frame is presented.
		Backend::UiFrame _uiFrame = {};

		// Images of the 2D layer and the white sprite of colored quads.
		RendererImage _logo = {};
		RendererSprite _whiteSprite;
		RendererImage _loadingBarBorder = {};
		RendererImage _loadingBarInner = {};
		RendererImage _loadingScreenTexture = {};

		// Level geometry built by PrepareDataForTheRenderer and passed to the scene renderer as Backend::LevelGeometry.
		std::vector<Vertex> _roomsVertices;
		std::vector<int> _roomsIndices;
		std::vector<Vertex> _moveablesVertices;
		std::vector<int> _moveablesIndices;
		std::unordered_map<int, std::vector<Vertex>> _skinVertexBackups;
		std::vector<Vertex> _staticsVertices;
		std::vector<int> _staticsIndices;

		// Parallel to g_Level.Rooms and indexed by room number; rebuilt on level load and swapped by FlipRooms.
		std::vector<RendererRoom> _rooms;
		// Cache invalidation forces statics to refresh their cached data on the next collection; the visited rooms
		// stack holds the rooms on the current portal traversal path, to detect cycles.
		bool _invalidateCache;
		std::vector<short> _visitedRoomsStack;
		std::vector<int> _itemCandidates;
		std::vector<unsigned char> _itemCandidateVisibility;

		// Dynamic lights are double buffered: this is the index of the list filled this frame, while the other list holds the
		// previous frame, from which lights with the same hash take their previous position for interpolation.
		int _dynamicLightList = 0;
		// Number of lights of the last game frame kept during spectator freeze mode, or NO_VALUE outside of it.
		int _frozenLightCount = NO_VALUE;

		// Screen fade applied to the color of the HUD objects recorded by CollectHud.
		float _uiObjectFade = 1.0f;
		std::vector<RendererLight> _dynamicLights[2];
		// Shadow casting light chosen by CollectLightsForCamera for this frame, or null; points into the room or dynamic lists.
		RendererLight* _shadowLight;

		// Debug primitives of the frame, cleared by PrepareScene.
		std::vector<RendererLine3D>		_lines3DToDraw = {};
		std::vector<RendererTriangle3D> _triangles3DToDraw = {};

		// Rigid creature meshes posed by PreparePosedMeshes for this frame (TR3 bats).
		std::vector<RendererPosedMesh>  _posedMeshesToDraw = {};

		// Objects are indexed by object ID (statics by Statics.GetIndex of the static ID); an empty slot means the object is not loaded.
		std::vector<std::optional<RendererObject>>			   _moveableObjects;
		std::vector<std::optional<RendererObject>>			   _staticObjects;
		std::vector<RendererSprite>							   _sprites;
		std::vector<RendererAnimatedTextureSet>				   _animatedTextureSets;
		// Global mesh list owned by the renderer (freed in FreeRendererData); items refer to meshes by index into it.
		std::vector<RendererMesh*>							   _meshes;
		RendererSprite										   _videoSprite; // Sprite of the video texture, sized by UpdateVideoSprite.

		// Sky draws of the frame, prepared by the frontend and replayed by the scene renderer.
		std::vector<RendererSpriteToDraw>        _skySprites    = {};
		RendererSpriteToDraw                     _sunSprite     = {}; // Classic sun sprite.
		std::vector<Backend::CloudLayerDraw>     _cloudDraws    = {};
		Backend::SkyEffectFlags                  _skyEffects    = {}; // Atmospheric sky passes.
		Backend::GodRayDraw                      _godRayDraw    = {};
		std::array<Backend::HorizonLayerDraw, 2> _horizonLayers = {};
		Backend::DustStormDraw                   _dustStormDraw = {};

		// Preallocated per-item pools, indexed by item number, so the Prev* state of a slot persists across frames.
		std::vector<RendererItem> _items;
		std::vector<RendererEffect> _effects;

		// Per-frame counters of the portal traversal and the sorted faces, cleared by ResetDebugVariables.
		int _numDotProducts = 0;
		int _numCheckPortalCalls = 0;
		int _numGetVisibleRoomsCalls = 0;
		int _numInterleavedSortedGroups = 0;

		// Frontend timings of the last frame for the debug window, in whole milliseconds (sorted face times are fractional).
		int _timeUpdate;
		int _timeRoomsCollector;
		int _timeFrame;
		float _timeSortedCollect = 0.0f;
		float _timeSortedSort = 0.0f;

		// Benchmark statistics, frame pacing and frame rate.
		TEN::Benchmark::BenchmarkFrameStats   _frameStats      = {};
		std::chrono::steady_clock::time_point _lastPresentTime = {};
		const char*                           _benchmarkPassNames[TEN::Benchmark::BENCHMARK_GPU_PASSES_MAX] = {};
		unsigned long long                    _framePaceTime   = 0; // Start of the paced frame, in SDL nanosecond ticks.
		float                                 _fps;

		// ImGui debug window (RendererDebugWindow.cpp). Debug messages of the game code are kept for the window.

		// View counts of the last scene, kept for the debug window: the view is cleared before the window is drawn.
		struct DebugViewCounts
		{
			int Rooms       = 0;
			int Sprites     = 0;
			int Lights      = 0;
			int FogBulbs    = 0;
			int SortedFaces = 0;
		};

		DebugViewCounts _debugViewCounts = {};

		struct DebugPageTab
		{
			RendererDebugPage Page  = RendererDebugPage::None;
			const char*       Group = nullptr;
			const char*       Name  = nullptr;
			void (Renderer::* Draw)(const RenderView& view) = nullptr;
		};

		std::vector<std::string> _debugMessages               = {};
		int                      _debugPageSelectionFrames    = 0; // Frames until a page picked with the debug keys is the selected tab.
		bool                     _isPerformanceOverlayVisible = true; // Shown in debug mode, toggled with F8.
		RHI::MemoryStats         _memoryStats                 = {}; // Video memory, sampled by the performance panel.
		int                      _memoryStatsFrames           = 0;

		// Ring buffers of the last frame times for the performance graphs.
		static constexpr auto GRAPHICS_STATS_HISTORY = 240;

		std::array<float, GRAPHICS_STATS_HISTORY> _statsFrameTimes      = {};
		std::array<float, GRAPHICS_STATS_HISTORY> _statsBackendCpuTimes = {};
		int                                       _statsHistoryIndex    = 0;

		void DrawDebugOverlay(const RenderView& view);
		void RecordDebugOverlay();
		void DrawPerformancePanel();
		void DrawVideoMemoryStats();
		void DrawDebugMessageSection();
		void DrawDebugPagePanel(const RenderView& view);
		static const std::vector<DebugPageTab>& GetDebugPageTabs();
		void DrawDebugPageGroup(const char* group, const std::vector<DebugPageTab>& tabs, const RenderView& view, bool isSelectionPending);
		void DrawDebugRendererPage(const RenderView& view);
		void DrawDebugDimensionPage(const RenderView& view);
		void DrawDebugPlayerPage(const RenderView& view);
		void DrawDebugInputPage(const RenderView& view);
		void DrawDebugCollisionPage(const RenderView& view);
		void DrawDebugCollisionMeshPage(const RenderView& view);
		void DrawDebugPortalPage(const RenderView& view);
		void DrawDebugPathfindingPage(const RenderView& view);
		void DrawDebugWireframePage(const RenderView& view);
		void DrawDebugSkyPage(const RenderView& view);
		void DrawGraphicsStatsOverview();
		void DrawGraphicsStatsBackend();
		void DrawGraphicsStatsSky();
		void DrawGraphicsStatsFrontend();

		// Configured screen resolution the cached views were last built for.
		Vector2i _viewSize = Vector2i::Zero;

		// Set by Lock() to block debug primitives, debug messages and dynamic lights until the next PrepareScene.
		bool _isLocked = false;

		// Depth of field of the scene dumped behind menus, used instead of the game one while set.
		std::optional<DOFState> _dofOverride = std::nullopt;

		// Scratch buffer of the radix sort of the transparent faces, kept to avoid per-frame allocations.
		std::vector<RendererSortKey> _sortKeysScratch;

		// Graphics settings revision of the game the scene behind menus was last rendered for.
		unsigned int _graphicsSettingsRevision = 0;

		// Frame collection, lights and 2D layer helpers (RendererFrame.cpp, RendererHelper.cpp, RendererDraw.cpp, UI/).
		void BuildHierarchy(RendererObject* obj);
		void BuildHierarchyRecursive(RendererObject* obj, RendererBone* node, RendererBone* parentNode);
		void UpdateAnimation(RendererObject& rendererObject, const FrameData& frame, int mask, bool useObjectWorldRotation = false, const MoveableAnimBlendData* blend = nullptr, const RootMotionData* rootMotionOffset = nullptr, const FrameData* interpolateWith = nullptr, float interpolationAlpha = 0.0f);
		bool CheckPortal(short parentRoomNumber, RendererDoor* door, Vector4 viewPort, Vector4* clipPort, RenderView& renderView);
		void GetVisibleRooms(short from, short to, Vector4 viewPort, bool water, int count, bool onlyRooms, RenderView& renderView);
		void CollectMirrors(RenderView& renderView);
		void CollectRooms(RenderView& renderView, bool onlyRooms);
		void CollectItems(short roomNumber, RenderView& renderView);
		void GetItemCandidates(RendererRoom& rendererRoom);
		bool UpdateItemToDraw(int itemNumber, bool isRoomReflected, RenderView& renderView);
		void FetchItemPose(const ItemInfo& item, RendererItem& rendererItem);
		bool IsItemInFrustum(int itemNumber, RenderView& renderView);
		void CollectStatics(short roomNumber, RenderView& renderView);
		void CollectLights(const Vector3& pos, float radius, int roomNumber, int prevRoomNumber, bool prioritizeShadowLight, bool useCachedRoomLights, std::vector<RendererLightNode>* roomsLights, std::vector<RendererLight*>* outputLights, bool isDynamicIncluded = true);
		void CollectLightsForItem(RendererItem* item);
		void CollectLightsForEffect(short roomNumber, RendererEffect* effect);
		void CollectLightsForRoom(short roomNumber, RenderView& renderView);
		void CollectLightsForCamera();
		void CalculateLightFades(RendererItem* item);
		void CollectDecalsForRoom(short roomNumber, RenderView& renderView);
		void UpdateViewSizes();
		void InitializeCommonTextures();
		void InitializeGameBars();
		void InitializeMenuBars(int y);
		void DrawAllStrings();
		void GetResolvedStrings(std::vector<Backend::OverlayText>& texts);
		const RendererSprite* GetOpticOverlaySprite() const;
		void AddUiLayer(Backend::OverlayLayerType type, int first);
		void AddUiImage(const std::string& path, const Vector2& min, const Vector2& max, const Vector2& uvMin, const Vector2& uvMax, const Vector4& color, BlendMode blendMode);
		void BeginUiObject(const Matrix& viewProjection, const Vector4& color, const Vector4& ambientLight, unsigned int frame, float interpolatedFrame, bool isAlphaTested);
		void AddUiObjectMesh(const RendererMesh* mesh, const Matrix& world, const Matrix* bones = nullptr, int boneCount = 0);
		void AddUiSkinMesh(const RendererObject& moveableObject, const RendererMesh* skinMesh, const Matrix& world);
		void PresentFrame();
		void ClearUiFrame();
		void PaceFrame();
		void PrepareDynamicLight(RendererLight& light);
		void PrepareLaserBarriers(RenderView& view);
		void PrepareSingleLaserBeam(RenderView& view);
		float GetStarfieldAlphaScale() const;
		RendererSpriteToDraw GetStarSprite(const TEN::Effects::Environment::StarParticle& star, const RenderView& renderView, float alphaScale);
		RendererSpriteToDraw GetMeteorSprite(const TEN::Effects::Environment::MeteorParticle& meteor, const RenderView& renderView, float alphaScale);
		bool GetSunSprite(const RenderView& renderView, RendererSpriteToDraw& sprite);

		// Sky effect uniform blocks, filled once per frame for the scene renderer, and volumetric cloud setup.
		void UpdateAtmosphericSkyBuffer(RenderView& renderView);
		void UpdateGodRayBuffer(RenderView& renderView);
		void UpdateDustStormBuffer(RenderView& view);
		void InitializeVolumetricClouds();
		void UpdateVolumetricCloudBuffer(const VolumetricCloud::CloudRenderSettings& settings,
		                                 const VolumetricCloud::CloudRuntimeState& runtimeState,
		                                 RenderView& view);
		void UpdateLightningThunder(const VolumetricCloud::CloudRenderSettings& settings, VolumetricCloud::CloudRuntimeState& state, float dt);

		// Configured screen resolution, which the window follows.
		Vector2i GetScreenResolution() const;

	public:
		float GetLensFlareCloudOcclusion() const;
		Vector3 GetLensFlareColor(const RendererLensFlare& lensFlare, float cloudOcclusion) const;

		// Sky effect state and draw records, prepared once per frame (RendererSkyEffects.cpp).
		void PrepareSkyEffects(RenderView& view);
		void PrepareAtmosphericSky(RenderView& view);
		void PrepareCloudLayers(RenderView& view);
		bool PrepareCloudLayer(const VolumetricCloud::CloudRenderSettings& settings, VolumetricCloud::CloudRuntimeState& state, int layer, RenderView& view, bool isBleed);
		void AdvanceCloudLayer(const VolumetricCloud::CloudRenderSettings& settings, VolumetricCloud::CloudRuntimeState& state);
		void UpdateCloudOcclusion(int layer, VolumetricCloud::CloudRuntimeState& state, Backend::CloudLayerDraw& draw);
		void PrepareHorizonLayers(RenderView& view);
		void GetHorizonMeshHeightRange(int layer, const RenderView& view, float& yMin, float& yRange);
		void PrepareCloudBleed(RenderView& view);
		void PrepareGodRays(RenderView& view);
		bool AreGodRaysEnabled();
		void PrepareDustStorm(RenderView& view);
		bool IsSkyboxVisible(const RenderView& view) const;
		bool IsHorizonLayerDrawn(int layer);
		Matrix GetHorizonWorldMatrix(int layer, const RenderView& view);

		// Sorted face collection (RendererDraw.cpp, RendererLara.cpp, RendererDrawEffect.cpp, RendererSorted.cpp),
		// effect sprite preparation (RendererDrawEffect.cpp) and 2D layer recording (UI/).
		void CollectSortedRoomFaces(RenderView& view);
		void CollectSortedItemFaces(RenderView& view);
		void CollectSortedMoveableFaces(RendererItem* item, RenderView& view);
		void CollectSortedEffectFaces(RenderView& view);
		void CollectEffect(int itemNumber, RendererRoom& room);
		void CollectSortedStaticFaces(RenderView& view);
		void CollectSortedPlayerFaces(RenderView& view);
		void PrepareFires(RenderView& view);
		void PrepareParticles(RenderView& view);
		void PrepareSmokes(RenderView& view);
		void PrepareFireflies(RenderView& view);
		void PrepareElectricity(RenderView& view);
		void PrepareHelicalLasers(RenderView& view);
		void PrepareBlood(RenderView& view);
		void PrepareWeatherParticles(RenderView& view);
		void PrepareDrips(RenderView& view);
		void PrepareBubbles(RenderView& view);
		void CollectSortedFaces(RenderView& view);
		void PrepareSplashes(RenderView& view);
		void DrawDisplaySprites(RenderView& view, bool negativePriority);
		void DrawDisplayItems();
		void AddLine3D(const Vector3& origin, const Vector3& target, const Color& color);
		void AddTriangle3D(const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Color& color);
		void DrawOverlays(RenderView& view);
		void PrepareRopes(RenderView& view);
		void CollectSortedFishFaces(RenderView& view);
		void CollectSortedBatFaces(RenderView& view);
		void CollectSortedRatFaces(RenderView& view);
		void CollectSortedScarabFaces(RenderView& view);
		void CollectSortedLocustFaces(RenderView& view);
		void CollectSortedPosedMeshFaces(RenderView& view);
		void PreparePosedMeshes();
		void DrawStatistics();
		void DrawExamines();
		void DrawFullScreenImage(const RendererImage& image, float fade);
		void PrepareShockwaves(RenderView& view);
		void PrepareRipples(RenderView& view);
		void PrepareUnderwaterBloodParticles(RenderView& view);
		void DrawFullScreenQuad(const RendererImage& image, Vector3 color, bool fit = true, float customAspect = 0.0f);
		void PrepareSmokeParticles(RenderView& view);
		void PrepareSparkParticles(RenderView& view);
		void PrepareExplosionParticles(RenderView& view);
		void CollectSortedPlayerHolsterFaces(RendererItem* itemToDraw, RenderView& view);
		void CollectSortedPlayerJointFaces(RendererItem* itemToDraw, RenderView& view);
		void CollectSortedPlayerHairFaces(RendererItem* itemToDraw, RenderView& view);
		void CollectSortedMeshFaces(RendererItem* itemToDraw, RendererMesh* mesh, RendererObjectType type, int boneIndex, bool skinned, RenderView& view);
		void PrepareSimpleParticles(RenderView& view);
		void PrepareParticleGroups(RenderView& view);
		void CollectSortedParticleGroupFaces(RenderView& view);
		void PrepareStreamers(RenderView& view);
		void PrepareFootprints(RenderView& view);
		void DrawLoadingBar(float percent);
		void RenderInventoryScene(float backgroundFade);
		void AddTitleLogo();
		void RenderTitleMenu(Menu menu);
		void RenderPauseMenu(Menu menu);
		void RenderLoadSaveMenu();
		void RenderSelectLevel();
		void RenderOptionsMenu(Menu menu, int initialY);
		void RenderActionBindingsMenu(const char* titleStringKey, const std::vector<std::string>& actionStrings, TEN::Input::ActionID baseActionID,
									  bool hasPrevPage, bool hasNextPage);
		void RenderNewInventory();
		void RenderBlobShadows(RenderView& renderView);
		void SortAndPrepareSprites(RenderView& view);
		void SortTransparentFaces(RenderView& view);
		void CollectSortedBucket(RenderView& view, const RendererSortableObject& object, const Matrix* world, const Vector3& cameraPosition);
		void CollectSortedSprite(RenderView& view, const RendererSortableObject& object, int distance);
		void ResetItems();
		void ResetDebugVariables();
		void CollectFrameStats(const RenderView& view);
		void FillBenchmarkPassTimes(const Backend::SceneFrameStats& stats);
		void RecordBenchmarkFrame(std::chrono::steady_clock::time_point renderStartTime, std::chrono::steady_clock::time_point presentStartTime);
		float CalculateFrameRate();
		void InterpolateCamera(float interpFactor);

		// Level load helpers (RendererCompatibility.cpp).
		void ProcessSkinJoints(RendererObject& jointsMoveable, RendererObject& skinMoveable, ObjectInfo& jointsObj);
		void ProcessHair(GAME_OBJECT_ID hairID, RendererObject& skinMoveable, bool isSecond);

		// Sprite and quad records added to the view (RendererSprites.cpp).
		void AddSpriteBillboard(RendererSprite* sprite, const Vector3& pos, const Vector4& color, float orient2D, float scale,
			Vector2 size, BlendMode blendMode, bool isSoftParticle, RenderView& view, SpriteRenderType renderType = SpriteRenderType::Default);
		void AddSpriteBillboardConstrained(RendererSprite* sprite, const Vector3& pos, const Vector4& color, float orient2D,
			float scale, Vector2 size, BlendMode blendMode, const Vector3& constrainAxis,
			bool isSoftParticle, RenderView& view, SpriteRenderType renderType = SpriteRenderType::Default);
		void AddSpriteBillboardConstrainedLookAt(RendererSprite* sprite, const Vector3& pos, const Vector4& color, float orient2D,
			float scale, Vector2 size, BlendMode blendMode, const Vector3& lookAtAxis,
			bool isSoftParticle, RenderView& view, SpriteRenderType renderType = SpriteRenderType::Default);
		void AddQuad(RendererSprite* sprite, const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Vector3& vertex3,
			const Vector4 color, float orient2D, float scale, Vector2 size, BlendMode blendMode, bool softParticles,
			RenderView& view);
		void AddQuad(RendererSprite* sprite, const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Vector3& vertex3,
			const Vector4& color0, const Vector4& color1, const Vector4& color2, const Vector4& color3, float orient2D,
			float scale, Vector2 size, BlendMode blendMode, bool isSoftParticle, RenderView& view, SpriteRenderType renderType = SpriteRenderType::Default);
		void AddQuad(RendererSprite* sprite, const Vector3& pos, const Vector4& color, float orient2D,
			float scale, float size, BlendMode blendMode, const Vector3& constraintAxis,
			bool isSoftParticle, RenderView& view, SpriteRenderType renderType = SpriteRenderType::Default);
		void AddColoredQuad(const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Vector3& vertex3,
			const Vector4& color, BlendMode blendMode, RenderView& view);
		void AddColoredQuad(const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Vector3& vertex3,
			const Vector4& color0, const Vector4& color1, const Vector4& color2, const Vector4& color3,
			BlendMode blendMode, RenderView& view, SpriteRenderType renderType = SpriteRenderType::Default);

		// Object, mesh and blend mode helpers.
		Matrix GetWorldMatrixForMoveable(const ItemInfo& item, Matrix* rotationMatrix = nullptr, Matrix* translationMatrix = nullptr) const;
		RendererObject& GetRendererObject(GAME_OBJECT_ID id);
		RendererMesh* GetMesh(int meshIndex);
		void BackupObjectVertices(GAME_OBJECT_ID objectID);
		void RestoreObjectVertices(GAME_OBJECT_ID objectID);
		bool IsRoomReflected(RenderView& renderView, int roomNumber);

		// Blend modes whose faces are depth sorted with the transparent faces instead of drawn in batches.
		static inline bool IsSortedBlendMode(BlendMode blendMode)
		{
			return !(blendMode == BlendMode::Opaque ||
				blendMode == BlendMode::AlphaTest ||
				blendMode == BlendMode::Additive ||
				blendMode == BlendMode::Distortion ||
				blendMode == BlendMode::FastAlphaBlend);
		}

		// Opaque, alpha tested and fast alpha blended faces of a translucent object become alpha blended.
		static inline BlendMode GetBlendModeFromAlpha(BlendMode blendMode, float alpha)
		{
			if (alpha < ALPHA_BLEND_THRESHOLD &&
				(blendMode == BlendMode::Opaque || blendMode == BlendMode::AlphaTest || blendMode == BlendMode::FastAlphaBlend))
			{
				return BlendMode::AlphaBlend;
			}

			return blendMode;
		}

		inline RendererObject& GetStaticRendererObject(short objectNumber)
		{
			return _staticObjects[Statics.GetIndex(objectNumber)].value();
		}

		// Vertex packing helpers used when building level geometry (bit layouts in Vertex.h and RendererEnums.h).
		// Effect values are scaled to 254 (UCHAR_MAX - 1) to avoid overflow during back conversion in shaders.
		static inline unsigned int PackEffectsAndIndexInPoly(Vector3 effects, float sheen, int indexInPoly)
		{
			int packed =
				((int)floor(effects.x * (UCHAR_MAX - 1)) << GLOW_VERTEX_SHIFT) |
				((int)floor(effects.y * (UCHAR_MAX - 1)) << MOVE_VERTEX_SHIFT) |
				((int)floor(sheen     * (UCHAR_MAX - 1)) << SHININESS_VERTEX_SHIFT) |
				((int)effects.z << LOCKED_VERTEX_SHIFT) |
				(indexInPoly << INDEX_IN_POLY_VERTEX_SHIFT);

			return packed;
		}

		// Normalizes a vector and packs it as four signed bytes, in little-endian byte order X, Y, Z, W, read by the GPU
		// as an RGBA8 signed normalized attribute.
		static inline unsigned int PackVector3(Vector3 n)
		{
			if (n.Length() > EPSILON)
				n.Normalize();

			auto toSignedByte = [](float value) -> unsigned int
			{
				float scaled = std::clamp(value, -1.0f, 1.0f) * CHAR_MAX;
				return (char)std::lround(scaled);
			};

			auto x = (unsigned char)toSignedByte(n.x);
			auto y = (unsigned char)toSignedByte(n.y);
			auto z = (unsigned char)toSignedByte(n.z);
			auto w = (unsigned char)toSignedByte(0.0f);

			return (unsigned int)x | ((unsigned int)y << 8) | ((unsigned int)z << 16) | ((unsigned int)w << 24);
		}

		static inline unsigned int PackAnimationFrameOffsetIndexHash(int frameOffset, int meshIndex, int hash)
		{
			int packed =
				((hash & 0xFF) << 0) |
				((meshIndex & 0xFFFF) << 8) |
				((frameOffset & 0xFF) << 24);

			return packed;
		}

		// Original vertex index stored by PackAnimationFrameOffsetIndexHash.
		static inline int GetOriginalIndex(unsigned int value)
		{
			return ((value >> 8) & 0xFFFF);
		}

	public:
		// Public API used by the game code.
		Renderer();
		~Renderer();

		RendererMesh* GetRendererMeshFromTrMesh(RendererObject* obj, MESH* meshPtr, int* lastVertex, int* lastIndex);
		void DrawBar(float percent, const RendererHudBar& bar, GAME_OBJECT_ID textureSlot, int frame, bool isPoisoned);
		void Initialize(const std::string& gameDir);

		// Frame and scene flow.
		void ReloadShaders();
		bool IsVideoSpriteActive() const;
		void Render(float interpFactor);
		void RenderTitle(float interpFactor);
		void Lock();
		bool PrepareDataForTheRenderer();
		void UpdateCameraMatrices(CAMERA_INFO* cam, float farView);
		void DumpGameScene(SceneRenderMode renderMode = SceneRenderMode::Full, float blur = 0.0f);
		void RenderInventory();
		void CaptureMenuScreenshot();
		void RenderScene(RenderView& view, SceneRenderMode renderMode = SceneRenderMode::Full);
		void PrepareSceneSprites(RenderView& view);
		void CollectHud(RenderView& view, SceneRenderMode renderMode);
		void SubmitFrame(RenderView& view, SceneRenderMode renderMode);
		void PrepareScene();
		void ClearScene();
		void DrawDisplayPickup(const DisplayPickup& pickup);
		int  Synchronize();
		void AddString(int x, int y, const std::string& string, unsigned int color, int flags);
		void AddString(const std::string& string, const Vector2& pos, const Color& color, float scale, int flags);
		void AddString(const std::string& string, const Vector2& pos, const Vector2& area, const Color& color, float scale, int flags);
		void AddString(const std::string& string, const Vector2& currentPos, const Vector2& prevPos, const Vector2& area, const Color& color, float scale, int flags);
		void AddDebugString(const std::string& string, const Vector2& pos, const Color& color, float scale, RendererDebugPage page = RendererDebugPage::None);
		void FreeRendererData();
		void AddDynamicPointLight(const Vector3& pos, float radius, const Color& color, bool castShadows, int hash = 0);
		void AddDynamicFogBulb(const Vector3& pos, float radius, float density, const Color& color, int hash = 0);
		void AddDynamicSpotLight(const Vector3& pos, const Vector3& dir, float radius, float falloff, float distance, const Color& color, bool castShadows, int hash = 0);
		void RenderLoadingScreen(float percentage);
		void RenderFreezeMode(float interpFactor, bool staticBackground);
		void RenderVideoFrame(float aspect);
		void UpdateVideoSprite(int width, int height);
		void ClearVideoSprite();
		void UpdateProgress(float value);
		void UpdatePlayerSkinVertices(GAME_OBJECT_ID skinID, GAME_OBJECT_ID skinJointsID, GAME_OBJECT_ID hairPrimaryID, GAME_OBJECT_ID hairSecondaryID);
		void RenderTitleImage();

		// Debug primitives and messages, shown in debug mode.
		void AddDebugLine(const Vector3& origin, const Vector3& target, const Color& color, RendererDebugPage page = RendererDebugPage::None);
		void AddDebugTriangle(const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Color& color, RendererDebugPage page = RendererDebugPage::None);
		void AddDebugTarget(const Vector3& center, const Quaternion& orient, float radius, const Color& color, RendererDebugPage page = RendererDebugPage::None);
		void AddDebugBox(const std::array<Vector3, BOX_VERTEX_COUNT>& corners, const Color& color, RendererDebugPage page = RendererDebugPage::None, bool isWireframe = true);
		void AddDebugBox(const Vector3& min, const Vector3& max, const Color& color, RendererDebugPage page = RendererDebugPage::None, bool isWireframe = true);
		void AddDebugBox(const BoundingOrientedBox& box, const Color& color, RendererDebugPage page = RendererDebugPage::None, bool isWireframe = true);
		void AddDebugBox(const BoundingBox& box, const Color& color, RendererDebugPage page = RendererDebugPage::None, bool isWireframe = true);
		void AddDebugCone(const Vector3& center, const Quaternion& orient, float radius, float length, const Vector4& color, RendererDebugPage page, bool isWireframe = true);
		void AddDebugCylinder(const Vector3& center, const Quaternion& orient, float radius, float length, const Color& color, RendererDebugPage page = RendererDebugPage::None, bool isWireframe = true);
		void AddDebugSphere(const Vector3& center, float radius, const Color& color, RendererDebugPage page = RendererDebugPage::None, bool isWireframe = true);
		void AddDebugSphere(const BoundingSphere& sphere, const Color& color, RendererDebugPage page = RendererDebugPage::None, bool isWireframe = true);
		void DrawSphere(const Vector3& center, float radius, const Color& color, bool isWireframe = true);

		void PrintDebugMessage(const char* msg, va_list args);
		void PrintDebugMessage(const char* msg, ...);
		void DrawDebugInfo(RenderView& view);
		void SwitchDebugPage(bool goBack, bool byGroup = false);

		// Level, animation, bone and 2D layer object helpers.
		void FlipRooms(short roomNumber1, short roomNumber2);
		void UpdateRoomCrossReferences(short roomNumber);
		std::vector<BoundingSphere> GetSpheres(int itemNumber);
		int GetSpheres(int itemNumber, BoundingSphere* spheres, int maxCount);
		SkinningMode GetSkinningMode(const RendererObject& obj, int skinIndex);
		void DrawObjectIn2DSpace(int objectNumber, Vector2 pos2D, EulerAngles orient, float scale, float opacity = 1.0f, int meshBits = NO_JOINT_BITS);
		void DrawObjectIn3DSpace(const DisplayItem& item);
		void SetLoadingScreen(const std::string& fileName);
		RendererImage LoadImage(const std::string& path);
		void RequestScreenshot(const std::string& path);
		void SaveOldState();

		// Scripted display sprites of the 2D layer.
		void AddDisplaySprite(const RendererSprite& sprite, const Vector2& pos2D, short orient, const Vector2& size, const Vector4& color,
			int priority, BlendMode blendMode, const Vector2& aspectCorrection, RenderView& renderView);
		void CollectDisplaySprites(RenderView& renderView);

		void UpdateDumpScreenRenderTarget();

		// Debug overlay visibility.
		void TogglePerformanceOverlay();
		bool IsDebugOverlayVisible() const;
	};

	extern Renderer g_Renderer;
}

// Game code refers to the renderer and its structures without namespaces.
using namespace TEN::Renderer;
using namespace TEN::Renderer::Structures;
