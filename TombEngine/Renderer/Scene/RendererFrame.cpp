#include "framework.h"
#include "Renderer/Renderer.h"

#include "Game/Animation/Animation.h"
#include "Game/Animation/PoseCache.h"
#include "Game/camera.h"
#include "Game/collision/sphere.h"
#include "Game/effects/Decal.h"
#include "Game/effects/effects.h"
#include "Game/effects/weather.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Setup.h"
#include "Game/spotcam.h"
#include "Math/Math.h"
#include "Objects/Effects/LensFlare.h"
#include "Renderer/Scene/RenderView.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Specific/clock.h"
#include "Specific/level.h"
#include "Specific/Parallel.h"
#include "Specific/trutils.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Sphere;
using namespace TEN::Effects::Decal;
using namespace TEN::Effects::Environment;
using namespace TEN::Entities::Effects;
using namespace TEN::Math;
using namespace TEN::SpotCam;
using namespace TEN::Utils;

// Per-frame scene collection: portal culling of rooms starting from the camera room, and collection of the
// items, effects, statics, lights, decals, fog bulbs, lens flares and mirrors visible in the RenderView.
// Also keeps the previous-frame state used for high framerate interpolation.

namespace TEN::Renderer
{
	// Adds a fog bulb light to the list if it is in the frustum. A bigger radius is tested to avoid bad clipping.
	static void AddFogBulbIfVisible(const RendererLight& light, const RenderView& renderView, std::vector<RendererFogBulb>& fogBulbs)
	{
		if (!renderView.Camera.Frustum.SphereInFrustum(light.Position, light.Out * 1.2f))
			return;

		RendererFogBulb bulb;

		bulb.Position = light.Position;
		bulb.Density = light.Intensity;
		bulb.Color = light.Color;
		bulb.Radius = light.Out;
		bulb.FogBulbToCameraVector = bulb.Position - renderView.Camera.WorldPosition;
		bulb.Distance = bulb.FogBulbToCameraVector.Length();

		fogBulbs.push_back(bulb);
	}

	// Resets the per-frame room state, traverses the visible rooms through portals and collects the fog bulbs and
	// lens flares of the view.
	void Renderer::CollectRooms(RenderView& renderView, bool onlyRooms)
	{
		constexpr auto VIEW_PORT = Vector4(-1.0f, -1.0f, 1.0f, 1.0f);

		// Rooms start with an empty rectangle: traversal grows it to the union of the portals they are seen through, which
		// the backend uses as the room scissor.
		constexpr auto EMPTY_VIEW_PORT = Vector4(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);

		_visitedRoomsStack.clear();

		// Reset per-frame room and portal state.
		for (int i = 0; i < g_Level.Rooms.size(); i++)
		{
			auto& room = _rooms[i];

			room.ItemsToDraw.clear();
			room.EffectsToDraw.clear();
			room.LightsToDraw.clear();
			room.Decals.clear();
			room.Visited = false;
			room.ViewPort = EMPTY_VIEW_PORT;

			for (auto& door : room.Doors)
			{
				door.Visited = false;
				door.InvisibleFromCamera = false;
				door.DotProduct = FLT_MAX;
			}
		}

		// Traverse portals from the camera room with the full screen as the initial clip rectangle.
		GetVisibleRooms(NO_VALUE, renderView.Camera.RoomNumber, VIEW_PORT, false, 0, onlyRooms, renderView);

		_invalidateCache = false;

		// Make sure the player room is drawn, since the player is also needed as the shadow source and by reflections.
		bool laraFound = false;
		for (auto* roomPtr : renderView.RoomsToDraw)
		{
			if (roomPtr->RoomNumber == LaraItem->RoomNumber)
				laraFound = true;
		}

		// HACK: Force adding Lara's room to room list, in case she is in one of camera's neighbor rooms.
		if (!laraFound && Contains(_rooms[renderView.Camera.RoomNumber].Neighbors, (int)LaraItem->RoomNumber))
		{
			_rooms[LaraItem->RoomNumber].ViewPort = VIEW_PORT;
			renderView.RoomsToDraw.push_back(&_rooms[LaraItem->RoomNumber]);
			CollectItems(LaraItem->RoomNumber, renderView);
		}

		// Collect fog bulbs from dynamic and room lights; the nearest MAX_FOG_BULBS_DRAW are kept.
		auto tempFogBulbs = std::vector<RendererFogBulb>{};
		tempFogBulbs.reserve(MAX_FOG_BULBS_DRAW);

		for (const auto& light : _dynamicLights[_dynamicLightList])
		{
			if (light.Type == LightType::FogBulb)
				AddFogBulbIfVisible(light, renderView, tempFogBulbs);
		}

		for (auto& room : _rooms)
		{
			if (!g_Level.Rooms[room.RoomNumber].Active())
				continue;

			for (const auto& light : room.Lights)
			{
				if (light.Type == LightType::FogBulb)
					AddFogBulbIfVisible(light, renderView, tempFogBulbs);
			}
		}

		std::sort(
			tempFogBulbs.begin(), tempFogBulbs.end(),
			[](const RendererFogBulb& bulb0, const RendererFogBulb& bulb1)
			{
				return bulb0.Distance < bulb1.Distance;
			});

		for (int i = 0; i < std::min(MAX_FOG_BULBS_DRAW, (int)tempFogBulbs.size()); i++)
			renderView.FogBulbsToDraw.push_back(tempFogBulbs[i]);

		// Collect lens flares in front of the camera; global ones first, then by distance.
		auto tempLensFlares = std::vector<RendererLensFlare>{};
		tempLensFlares.reserve(MAX_LENS_FLARES_DRAW);

		for (const auto& lensFlare : LensFlares)
		{
			auto lensFlareToCamera = lensFlare.Position - renderView.Camera.WorldPosition;

			float dist = 0.0f;
			if (!lensFlare.IsGlobal)
				dist = lensFlareToCamera.Length();

			lensFlareToCamera.Normalize();

			auto cameraDir = renderView.Camera.WorldDirection;
			cameraDir.Normalize();

			if (lensFlareToCamera.Dot(cameraDir) >= 0.0f)
			{
				auto lensFlareToDraw = RendererLensFlare{};
				lensFlareToDraw.Position = lensFlare.Position;
				lensFlareToDraw.Distance = dist;
				lensFlareToDraw.Color = lensFlare.Color;
				lensFlareToDraw.SpriteID = lensFlare.SpriteID;
				lensFlareToDraw.Direction = lensFlareToCamera;
				lensFlareToDraw.IsGlobal = lensFlare.IsGlobal;
				lensFlareToDraw.EffectsEnabled = lensFlare.EffectsEnabled;

				tempLensFlares.push_back(lensFlareToDraw);
			}
		}

		std::sort(
			tempLensFlares.begin(), tempLensFlares.end(),
			[](const RendererLensFlare& lensFlare0, const RendererLensFlare& lensFlare1)
			{
				if (lensFlare0.IsGlobal && !lensFlare1.IsGlobal)
					return true;

				if (!lensFlare0.IsGlobal && lensFlare1.IsGlobal)
					return false;

				return (lensFlare0.Distance < lensFlare1.Distance);
			});

		for (int i = 0; i < std::min(MAX_LENS_FLARES_DRAW, (int)tempLensFlares.size()); i++)
			renderView.LensFlaresToDraw.push_back(tempLensFlares[i]);
	}

	// Projects a portal to normalized device coordinates and returns its screen rectangle clipped to the parent
	// view port in clipPort. Returns false if the portal is fully behind the camera or outside the view port.
	// Portals crossing the near plane are conservatively widened to the screen edges.
	bool Renderer::CheckPortal(short parentRoomNumber, RendererDoor* door, Vector4 viewPort, Vector4* clipPort, RenderView& renderView)
	{
		_numCheckPortalCalls++;

		int zClip = 0;
		Vector4 p[4];

		*clipPort = Vector4(FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX);

		// Transform the portal corners once per frame and accumulate the bounds of those in front of the camera.
		for (int i = 0; i < 4; i++)
		{
			if (!door->Visited)
			{
				p[i] = Vector4::Transform(door->AbsoluteVertices[i], renderView.Camera.ViewProjection);
				if (p[i].w > 0.0f)
				{
					p[i].x *= (1.0f / p[i].w);
					p[i].y *= (1.0f / p[i].w);
				}
				door->TransformedVertices[i] = p[i];
			}
			else
			{
				p[i] = door->TransformedVertices[i];
			}

			if (p[i].w > 0.0f)
			{
				clipPort->x = std::min(clipPort->x, p[i].x);
				clipPort->y = std::min(clipPort->y, p[i].y);
				clipPort->z = std::max(clipPort->z, p[i].x);
				clipPort->w = std::max(clipPort->w, p[i].y);
			}
			else
			{
				zClip++;
			}
		}

		door->Visited = true;

		if (zClip == 4)
			return false;

		// Edges crossing the camera plane extend the rectangle to the screen borders they head towards.
		if (zClip > 0)
		{
			for (int i = 0; i < 4; i++)
			{
				auto a = p[i];
				auto b = p[(i + 1) % 4];

				if ((a.w > 0.0f) ^ (b.w > 0.0f))
				{
					if (a.x < 0.0f && b.x < 0.0f)
					{
						clipPort->x = -1.0f;
					}
					else
					{
						if (a.x > 0.0f && b.x > 0.0f)
						{
							clipPort->z = 1.0f;
						}
						else
						{
							clipPort->x = -1.0f;
							clipPort->z = 1.0f;
						}
					}

					if (a.y < 0.0f && b.y < 0.0f)
					{
						clipPort->y = -1.0f;
					}
					else
					{
						if (a.y > 0.0f && b.y > 0.0f)
						{
							clipPort->w = 1.0f;
						}
						else
						{
							clipPort->y = -1.0f;
							clipPort->w = 1.0f;
						}
					}
				}
			}
		}

		if (clipPort->x > viewPort.z ||
			clipPort->y > viewPort.w ||
			clipPort->z < viewPort.x ||
			clipPort->w < viewPort.y)
		{
			return false;
		}

		clipPort->x = std::max(clipPort->x, viewPort.x);
		clipPort->y = std::max(clipPort->y, viewPort.y);
		clipPort->z = std::min(clipPort->z, viewPort.z);
		clipPort->w = std::min(clipPort->w, viewPort.w);

		return true;
	}

	// Recursive portal traversal: adds room 'to' to the view on its first visit (with its lights, decals, items and
	// statics), grows its view port, then recurses through each portal facing the camera that passes CheckPortal.
	void Renderer::GetVisibleRooms(short from, short to, Vector4 viewPort, bool water, int count, bool onlyRooms, RenderView& renderView)
	{
		// FIXME: This is an urgent hack to fix stack overflow crashes.
		// See https://github.com/MontyTRC89/TombEngine/issues/947 for details.
		// NOTE by MontyTRC: I'd keep this as a failsafe solution for 0.00000001% of cases we could have problems.
		int stackSize = (int)_visitedRoomsStack.size();
		int stackMinIndex = std::max(0, stackSize - 5);

		for (int i = stackSize - 1; i >= stackMinIndex; i--)
		{
			if (_visitedRoomsStack[i] == to)
			{
				TENLog("Circle detected in room " + std::to_string(to), LogLevel::Warning, LogConfig::Debug);
				return;
			}
		}

		constexpr auto MAX_SEARCH_DEPTH = 64;
		if (_rooms[to].Visited && count > MAX_SEARCH_DEPTH)
		{
			TENLog(
				"Maximum room collection depth of " + std::to_string(MAX_SEARCH_DEPTH) + " was reached with room " + std::to_string(to),
				LogLevel::Warning, LogConfig::Debug);
			return;
		}

		_visitedRoomsStack.push_back(to);

		_numGetVisibleRoomsCalls++;

		auto* room = &_rooms[to];

		if (!room->Visited)
		{
			room->Visited = true;

			renderView.RoomsToDraw.push_back(room);

			CollectLightsForRoom(to, renderView);
			CollectDecalsForRoom(to, renderView);

			if (!onlyRooms)
			{
				CollectItems(to, renderView);
				CollectStatics(to, renderView);
			}
		}

		room->ViewPort.x = std::min(room->ViewPort.x, viewPort.x);
		room->ViewPort.y = std::min(room->ViewPort.y, viewPort.y);
		room->ViewPort.z = std::max(room->ViewPort.z, viewPort.z);
		room->ViewPort.w = std::max(room->ViewPort.w, viewPort.w);

		Vector4 clipPort;
		for (int i = 0; i < room->Doors.size(); i++)
		{
			auto* door = &room->Doors[i];

			if (door->InvisibleFromCamera)
				continue;

			if (!door->Visited)
			{
				door->CameraToDoor = Vector3(
					Camera.pos.x - (door->AbsoluteVertices[0].x),
					Camera.pos.y - (door->AbsoluteVertices[0].y),
					Camera.pos.z - (door->AbsoluteVertices[0].z));
				door->CameraToDoor.Normalize();
			}

			// IMPORTANT: dot = 0 would generate ambiguity because the door could be traversed in both directions, potentially
			// generating endless loops. We need to exclude this.
			if (door->DotProduct == FLT_MAX)
			{
				door->DotProduct =
					door->Normal.x * door->CameraToDoor.x +
					door->Normal.y * door->CameraToDoor.y +
					door->Normal.z * door->CameraToDoor.z;
				_numDotProducts++;
			}

			// Portal faces away from the camera: it stays hidden for the whole frame.
			if (door->DotProduct < 0.0f)
			{
				door->InvisibleFromCamera = true;
				continue;
			}

			// Never go straight back to the room we came from.
			if (from != door->RoomNumber && CheckPortal(to, door, viewPort, &clipPort, renderView))
				GetVisibleRooms(to, door->RoomNumber, clipPort, water, count + 1, onlyRooms, renderView);
		}

		_visitedRoomsStack.pop_back();
	}

	// Collects the enabled mirrors of the camera room and of the player room, copying the reflection settings.
	// Must run before the moveables are collected, as they test the mirror state of rooms.
	void Renderer::CollectMirrors(RenderView& renderView)
	{
		for (const auto& mirror : g_Level.Mirrors)
		{
			// TODO: Avoid LaraItem global.
			if (mirror.RoomNumber != Camera.pos.RoomNumber && mirror.RoomNumber != LaraItem->RoomNumber)
				continue;

			if (!mirror.Enabled)
				continue;

			auto& rendererMirror = renderView.Mirrors.emplace_back();
			rendererMirror.RoomNumber = mirror.RoomNumber;
			rendererMirror.ReflectionMatrix = mirror.ReflectionMatrix;
			rendererMirror.ReflectPlayer = mirror.ReflectPlayer;
			rendererMirror.ReflectMoveables = mirror.ReflectMoveables;
			rendererMirror.ReflectStatics = mirror.ReflectStatics;
			rendererMirror.ReflectSprites = mirror.ReflectSprites;
			rendererMirror.ReflectLights = mirror.ReflectLights;
		}
	}

	// Takes the bone transforms of an item from the pose cache of the game: those of the current game tick and, when the
	// item was posed on the tick before, the previous ones to interpolate from.
	void Renderer::FetchItemPose(const ItemInfo& item, RendererItem& rendererItem)
	{
		const auto& pose = GetItemPoseCache(item);
		bool hasPrevious = pose.HasPrevious();

		for (int i = 0; i < BONE_COUNT_MAX; i++)
		{
			rendererItem.AnimationTransforms[i] = pose.Current.Transforms[i];
			rendererItem.PrevAnimationTransforms[i] = hasPrevious ? pose.Previous[i] : pose.Current.Transforms[i];
		}

		rendererItem.MeshIndex = item.Model.MeshIndex;
		// Without the Skinning graphics setting, skin meshes are ignored and items draw their rigid meshes.
		rendererItem.SkinIndex = g_GameFlow->GetSettings()->Graphics.Skinning ? item.Model.GetSkinGlobalIndex() : NO_VALUE;
		rendererItem.IsCollected = true;
	}

	// Checks if the frustum of the camera intersects any mesh sphere of an item. Spheres come from the renderer item
	// transforms, so FetchItemPose must have run for the item this frame.
	bool Renderer::IsItemInFrustum(int itemNumber, RenderView& renderView)
	{
		BoundingSphere spheres[BONE_COUNT_MAX];
		int sphereCount = GetSpheres(itemNumber, spheres, BONE_COUNT_MAX);

		for (int i = 0; i < sphereCount; i++)
		{
			if (renderView.Camera.Frustum.SphereInFrustum(spheres[i].Center, spheres[i].Radius * 1.5f))
				return true;
		}

		return false;
	}

	// Collects the moveables of a room: updates their world and interpolated transforms, then adds those in the
	// frustum (or casting shadows, or in a reflected room) to the room draw list with their lights. Items are filtered
	// and posed on this thread, as game posing code is not thread safe; the per-item update runs in parallel in rooms
	// with many items, and the draw list keeps the room item order.
	void Renderer::CollectItems(short roomNumber, RenderView& renderView)
	{
		constexpr auto PARALLEL_ITEM_COUNT_MIN = 64;

		if (_rooms.size() <= roomNumber)
			return;

		auto& rendererRoom = _rooms[roomNumber];

		// Items of reflected rooms are never frustum-culled, as a mirror can show them from outside the view.
		bool isRoomReflected = IsRoomReflected(renderView, roomNumber);

		GetItemCandidates(rendererRoom);

		int count = (int)_itemCandidates.size();
		_itemCandidateVisibility.resize(count);
		auto update = [&](int start, int end)
		{
			for (int i = start; i < end; i++)
				_itemCandidateVisibility[i] = UpdateItemToDraw(_itemCandidates[i], isRoomReflected, renderView) ? 1 : 0;
		};

		if (count < PARALLEL_ITEM_COUNT_MIN)
			update(0, count);
		else
			g_Parallel.AddTasks(count, update).wait();

		for (int i = 0; i < count; i++)
		{
			if (_itemCandidateVisibility[i] != 0)
				rendererRoom.ItemsToDraw.push_back(&_items[_itemCandidates[i]]);
		}
	}

	// Moveables of a room that can be drawn, posed for the current game tick. Effect items are collected directly.
	void Renderer::GetItemCandidates(RendererRoom& rendererRoom)
	{
		const auto& nativeRoom = g_Level.Rooms[rendererRoom.RoomNumber];

		_itemCandidates.clear();
		for (int itemNumber : nativeRoom.itemNumbers)
		{
			const auto& item = g_Level.Items[itemNumber];

			if (item.Status == ITEM_INVISIBLE)
				continue;

			if (item.Model.Color.w < EPSILON)
				continue;

			// Items carrying FX data (e.g. body parts, projectiles) are drawn through the lightweight
			// effect path - a single mesh with no skeleton, animation, root motion or frustum culling.
			if (item.Data.is<FXInfo>())
			{
				CollectEffect(itemNumber, rendererRoom);
				continue;
			}

			if (item.ObjectNumber == ID_LARA && UseSpotCam && (SpotcamOverlay || SpotcamDontDrawLara))
				continue;

			if (item.ObjectNumber == ID_LARA && CurrentLevel == 0 && !g_GameFlow->IsLaraInTitleEnabled())
				continue;

			if (!_moveableObjects[item.ObjectNumber].has_value())
				continue;

			if (_moveableObjects[item.ObjectNumber]->Hidden)
				continue;

			GetItemPoseCache(item);
			_itemCandidates.push_back(itemNumber);
		}
	}

	// Updates the renderer item of a posed moveable and returns true when it must be drawn. Only writes the renderer item
	// slot of the moveable, so moveables can be updated in parallel.
	bool Renderer::UpdateItemToDraw(int itemNumber, bool isRoomReflected, RenderView& renderView)
	{
		const auto& item = g_Level.Items[itemNumber];
		const auto& rendererObject = _moveableObjects[item.ObjectNumber].value();

		auto worldMatrix = GetWorldMatrixForMoveable(item);

		auto& newItem = _items[itemNumber];

		newItem.ItemNumber = itemNumber;
		newItem.ObjectID = item.ObjectNumber;
		newItem.Color = item.Model.Color;
		newItem.Position = item.Pose.Position.ToVector3();
		newItem.World = worldMatrix;
		FetchItemPose(item, newItem);

		// Disable interpolation either when renderer slot or item slot has flag.
		// Renderer slot has no interpolation flag set in case it is fetched for the first time (e.g. item first time in frustum).
		newItem.DisableInterpolation = item.DisableInterpolation || newItem.DisableInterpolation;

		// Disable interpolation when object has traveled significant distance.
		// Needed because when object goes out of frustum, previous position doesn't update.
		bool posChanged = Vector3::Distance(newItem.PrevPosition, newItem.Position) > BLOCK(1);

		if (newItem.DisableInterpolation || posChanged)
		{
			// NOTE: Interpolation always returns same result.
			newItem.PrevPosition = newItem.Position;
			newItem.PrevWorld = newItem.World;

			// Otherwise all frames until next ControlPhase will not be interpolated.
			newItem.DisableInterpolation = false;

			for (int j = 0; j < BONE_COUNT_MAX; j++)
				newItem.PrevAnimationTransforms[j] = newItem.AnimationTransforms[j];
		}

		// Fraction of the current game tick elapsed at render time. Interpolation is forced only for the player in
		// player freeze mode.
		bool forceValue = g_GameFlow->CurrentFreezeMode == FreezeMode::Player && item.ObjectNumber == ID_LARA;
		float interpFactor = g_FrameClock.GetInterpolationFactor(forceValue);

		newItem.InterpolatedPosition = Vector3::Lerp(newItem.PrevPosition, newItem.Position, interpFactor);
		newItem.InterpolatedWorld = Matrix::Lerp(newItem.PrevWorld, newItem.World, interpFactor);

		for (int j = 0; j < BONE_COUNT_MAX; j++)
			newItem.InterpolatedAnimationTransforms[j] = Matrix::Lerp(newItem.PrevAnimationTransforms[j], newItem.AnimationTransforms[j], interpFactor);

		// Clip object by frustum only if it does not cast shadows and is not in mirror room, otherwise disappearing
		// shadows or reflections may be seen if object gets out of frustum.
		bool inFrustum = (isRoomReflected || rendererObject.ShadowType != ShadowMode::None || IsItemInFrustum(itemNumber, renderView));

		// NOTE: Positions and animations are updated above even for culled items, because GetJointPosition and
		// similar functions need them off-screen too.
		if (!inFrustum)
			return false;

		CalculateLightFades(&newItem);
		CollectLightsForItem(&newItem);

		return true;
	}

	// Collects an item carrying FX data as a single-mesh effect of the room. Effect slots are indexed by item number,
	// so the Prev* state survives across frames until SaveOldState.
	void Renderer::CollectEffect(int itemNumber, RendererRoom& room)
	{
		const auto& item = g_Level.Items[itemNumber];

		const auto& object = Objects[item.ObjectNumber];
		if (!object.loaded || item.Model.MeshIndex.empty())
			return;

		auto& effect = _effects[itemNumber];

		effect.ObjectID = item.ObjectNumber;
		effect.RoomNumber = item.RoomNumber;
		effect.Position = item.Pose.Position.ToVector3();
		effect.World = item.Pose.Orientation.ToRotationMatrix() * Matrix::CreateTranslation(effect.Position);
		effect.Color = item.Model.Color;
		effect.AmbientLight = room.AmbientLight;
		effect.Mesh = GetMesh(item.Model.MeshIndex[0]);

		// On the first frame after spawn (or a teleport) collapse interpolation onto the current pose.
		if (item.DisableInterpolation)
		{
			effect.PrevPosition = effect.Position;
			effect.PrevWorld = effect.World;
		}

		float interpFactor = g_FrameClock.GetInterpolationFactor();
		effect.InterpolatedPosition = Vector3::Lerp(effect.PrevPosition, effect.Position, interpFactor);
		effect.InterpolatedWorld = Matrix::Lerp(effect.PrevWorld, effect.World, interpFactor);

		CollectLightsForEffect(item.RoomNumber, &effect);

		room.EffectsToDraw.push_back(&effect);
	}

	// Collects the visible statics of a room, grouped by static ID in the view.
	// Room lights are cached per static and only dynamic lights are gathered again each frame.
	void Renderer::CollectStatics(short roomNumber, RenderView& renderView)
	{
		if (_rooms.size() <= roomNumber)
			return;

		auto& rendererRoom = _rooms[roomNumber];
		auto& nativeRoom = g_Level.Rooms[rendererRoom.RoomNumber];

		if (nativeRoom.mesh.empty())
			return;

		bool isRoomReflected = IsRoomReflected(renderView, roomNumber);

		for (int i = 0; i < rendererRoom.Statics.size(); i++)
		{
			auto& rendererStatic = rendererRoom.Statics[i];
			auto& nativeStatic = nativeRoom.mesh[i];

			if (rendererStatic.IsUpdatePending || rendererStatic.Revision != nativeStatic.Revision || _invalidateCache)
			{
				rendererStatic.ObjectNumber = nativeStatic.Slot;
				rendererStatic.Color = nativeStatic.Color;
				rendererStatic.OriginalSphere = Statics[rendererStatic.ObjectNumber].visibilityBox.ToLocalBoundingSphere();
				rendererStatic.Pose = nativeStatic.Pose;
				rendererStatic.Update(g_FrameClock.GetInterpolationFactor());

				rendererStatic.Revision = nativeStatic.Revision;
				rendererStatic.IsUpdatePending = (rendererStatic.PrevPose != rendererStatic.Pose);
			}

			if (!(nativeStatic.Flags & StaticMeshFlags::SM_VISIBLE))
				continue;

			if (nativeStatic.Color.w < EPSILON)
				continue;

			if (!_staticObjects[Statics.GetIndex(rendererStatic.ObjectNumber)].has_value())
				continue;

			const auto& rendererObj = GetStaticRendererObject(rendererStatic.ObjectNumber);
			if (rendererObj.ObjectMeshes.empty())
				continue;

			if (!isRoomReflected && !renderView.Camera.Frustum.SphereInFrustum(rendererStatic.Sphere.Center, rendererStatic.Sphere.Radius))
				continue;

			// Collect the room lights once and keep them until the cache is invalidated: dynamic lights reach statics
			// through the light clusters of the scene renderer, so the list does not change between frames.
			if (rendererObj.ObjectMeshes.front()->LightMode == LightMode::Static)
			{
				rendererStatic.LightsToDraw.clear();
			}
			else if (rendererStatic.CacheLights || _invalidateCache)
			{
				auto cachedRoomLights = std::vector<RendererLightNode>{};
				CollectLights(rendererStatic.Pose.Position.ToVector3(), ITEM_LIGHT_COLLECTION_RADIUS, rendererRoom.RoomNumber, NO_VALUE, false, false, &cachedRoomLights, &rendererStatic.LightsToDraw, false);
				rendererStatic.CacheLights = false;
				rendererStatic.CachedRoomLights = cachedRoomLights;
			}

			renderView.SortedStaticsToDraw[rendererStatic.ObjectNumber].push_back(&rendererStatic);
		}
	}

	// Gathers the lights affecting a sphere: dynamic lights first (unless isDynamicIncluded is false, for objects lit by
	// the light clusters), then lights of the room and its neighbours (or the cached room lights). Outputs at most
	// MAX_LIGHTS_PER_ITEM lights, with the brightest shadow caster first if requested.
	void Renderer::CollectLights(const Vector3& pos, float radius, int roomNumber, int prevRoomNumber, bool prioritizeShadowLight, bool useCachedRoomLights,
								 std::vector<RendererLightNode>* roomsLights, std::vector<RendererLight*>* outputLights, bool isDynamicIncluded)
	{
		if (_rooms.size() <= roomNumber)
			return;

		auto tempLights = std::vector<RendererLightNode>{};
		tempLights.reserve(MAX_LIGHTS_DRAW);

		auto& room = _rooms[roomNumber];

		RendererLight* brightestLight = nullptr;
		float brightest = 0.0f;

		// Dynamic lights have the priority.
		for (auto& light : _dynamicLights[_dynamicLightList])
		{
			if (!isDynamicIncluded)
				break;

			float distSqr = Vector3::DistanceSquared(pos, light.Position);

			// Collect only lights nearer than 20 blocks.
			if (distSqr >= SQUARE(BLOCK(20)))
				continue;

			// Check out radius.
			if (distSqr > SQUARE(light.Out + radius))
				continue;

			float distance = sqrt(distSqr);
			float attenuation = 1.0f - distance / light.Out;
			float intensity = attenuation * light.Intensity * light.Luma;

			// If collecting shadows, try collecting shadow-casting light.
			if (prioritizeShadowLight && light.CastShadows && intensity >= brightest)
			{
				brightest = intensity;
				brightestLight = &light;
			}

			RendererLightNode node = { &light, intensity, distance, 1 };
			tempLights.push_back(node);
		}

		if (!useCachedRoomLights)
		{
			// Check current room and neighbor rooms.
			for (int roomToCheck : room.Neighbors)
			{
				auto& currentRoom = _rooms[roomToCheck];
				int lightCount = (int)currentRoom.Lights.size();

				for (int j = 0; j < lightCount; j++)
				{
					auto& light = currentRoom.Lights[j];

					float intensity = 0.0f;
					float dist = 0.0f;

					// Check only lights different from sun.
					if (light.Type == LightType::Sun)
					{
						// Suns from non-adjacent rooms not added.
						if (roomToCheck != roomNumber && (prevRoomNumber != roomToCheck || prevRoomNumber == NO_VALUE))
							continue;

						// Sun is added without distance checks.
						intensity = light.Intensity * Luma(light.Color);
					}
					else if (light.Type == LightType::Point || light.Type == LightType::Shadow)
					{
						float distSqr = Vector3::DistanceSquared(pos, light.Position);

						// Collect only lights nearer than 20 blocks.
						if (distSqr >= SQUARE(BLOCK(20)))
							continue;

						// Check out radius.
						if (distSqr > SQUARE(light.Out + radius))
							continue;

						dist = sqrt(distSqr);
						float attenuation = 1.0f - dist / light.Out;
						intensity = attenuation * light.Intensity * Luma(light.Color);

						// If collecting shadows, try collecting shadow-casting light.
						if (prioritizeShadowLight && light.CastShadows && light.Type == LightType::Point && intensity >= brightest)
						{
							brightest = intensity;
							brightestLight = &light;
						}
					}
					else if (light.Type == LightType::Spot)
					{
						float distSqr = Vector3::DistanceSquared(pos, light.Position);

						// Collect only lights nearer than 20 blocks.
						if (distSqr >= SQUARE(BLOCK(20)))
							continue;

						// Check range.
						if (distSqr > SQUARE(light.Out + radius))
							continue;

						dist = sqrt(distSqr);
						float attenuation = 1.0f - dist / light.Out;
						intensity = attenuation * light.Intensity * light.Luma;

						// If collecting shadows, try collecting shadow-casting light.
						if (prioritizeShadowLight && light.CastShadows && intensity >= brightest)
						{
							brightest = intensity;
							brightestLight = &light;
						}
					}
					else
					{
						// Other light types (fog bulbs) do not light objects.
						continue;
					}

					RendererLightNode node = { &light, intensity, dist, 0 };

					if (roomsLights != nullptr)
						roomsLights->push_back(node);

					tempLights.push_back(node);
				}
			}
		}
		else
		{
			for (auto& node : *roomsLights)
				tempLights.push_back(node);
		}

		// Dynamic lights first, then by decreasing intensity.
		if (tempLights.size() > MAX_LIGHTS_PER_ITEM)
		{
			std::sort(tempLights.begin(), tempLights.end(), [](const RendererLightNode& a, const RendererLightNode& b)
			{
				return (a.Dynamic == b.Dynamic) ? (a.LocalIntensity > b.LocalIntensity) : (a.Dynamic > b.Dynamic);
			});
		}

		outputLights->clear();

		// Add brightest light, if collecting shadow light is specified, even if it's far in range.
		if (prioritizeShadowLight && brightestLight)
			outputLights->push_back(brightestLight);

		// Add at most MAX_LIGHTS_PER_ITEM lights, including the shadow light.
		for (auto& l : tempLights)
		{
			if (prioritizeShadowLight && brightestLight == l.Light)
				continue;

			outputLights->push_back(l.Light);

			if (outputLights->size() == MAX_LIGHTS_PER_ITEM)
				break;
		}
	}

	// Picks the shadow casting light of the frame: the brightest shadow light near the camera, if shadows are enabled.
	void Renderer::CollectLightsForCamera()
	{
		auto lightsToDraw = std::vector<RendererLight*>{};
		CollectLights(Vector3(Camera.pos.x, Camera.pos.y, Camera.pos.z), CAMERA_LIGHT_COLLECTION_RADIUS, Camera.pos.RoomNumber, NO_VALUE, true, false, nullptr, &lightsToDraw);

		if (g_Configuration.ShadowType != ShadowMode::None && !lightsToDraw.empty() && lightsToDraw.front()->CastShadows)
		{
			_shadowLight = lightsToDraw.front();
		}
		else
		{
			_shadowLight = nullptr;
		}
	}

	// Collects the room lights around an effect or an item into its own light list. Dynamic lights are excluded because
	// they reach these objects through the light clusters of the scene renderer.
	void Renderer::CollectLightsForEffect(short roomNumber, RendererEffect* effect)
	{
		CollectLights(effect->Position, ITEM_LIGHT_COLLECTION_RADIUS, roomNumber, NO_VALUE, false, false, nullptr, &effect->LightsToDraw, false);
	}

	// Items also pass their previous room, whose sun lights stay included after a room change.
	void Renderer::CollectLightsForItem(RendererItem* item)
	{
		CollectLights(item->Position, ITEM_LIGHT_COLLECTION_RADIUS, item->RoomNumber, item->PrevRoomNumber, false, false, nullptr, &item->LightsToDraw, false);
	}

	// Blends the ambient light of an item from its previous room to the current one after a room change.
	void Renderer::CalculateLightFades(RendererItem* item)
	{
		auto* nativeItem = &g_Level.Items[item->ItemNumber];

		if (item->PrevRoomNumber == NO_VALUE)
		{
			item->PrevRoomNumber = nativeItem->RoomNumber;
			item->RoomNumber = nativeItem->RoomNumber;
			item->LightFade = 1.0f;
		}
		else if (nativeItem->RoomNumber != item->RoomNumber)
		{
			item->PrevRoomNumber = item->RoomNumber;
			item->RoomNumber = nativeItem->RoomNumber;
			item->LightFade = 0.0f;
		}
		else if (item->LightFade < 1.0f)
		{
			item->LightFade += AMBIENT_LIGHT_INTERPOLATION_STEP;
			item->LightFade = std::clamp(item->LightFade, 0.0f, 1.0f);
		}

		if (item->PrevRoomNumber == NO_VALUE || item->LightFade == 1.0f)
		{
			item->AmbientLight = _rooms[nativeItem->RoomNumber].AmbientLight;
		}
		else
		{
			auto prev = _rooms[item->PrevRoomNumber].AmbientLight;
			auto next = _rooms[item->RoomNumber].AmbientLight;

			item->AmbientLight.x = Lerp(prev.x, next.x, item->LightFade);
			item->AmbientLight.y = Lerp(prev.y, next.y, item->LightFade);
			item->AmbientLight.z = Lerp(prev.z, next.z, item->LightFade);
		}
	}

	// Collects the decals in the frustum belonging to a room or touching it from a neighbour room.
	void Renderer::CollectDecalsForRoom(short roomNumber, RenderView& renderView)
	{
		if (_rooms.size() <= roomNumber)
			return;

		auto& room = _rooms[roomNumber];

		room.Decals.clear();

		if (Decals.empty())
			return;

		for (auto& decal : Decals)
		{
			if (!renderView.Camera.Frustum.SphereInFrustum(decal.Sphere.Center, decal.Sphere.Radius))
				continue;

			bool decalInRoom = (decal.RoomNumber == room.RoomNumber);

			if (!decalInRoom)
			{
				for (int neighborNumber : decal.Neighbors)
				{
					if (neighborNumber == roomNumber)
					{
						decalInRoom = true;
						break;
					}
				}
			}

			if (decalInRoom)
			{
				RendererDecal newDecal;

				newDecal.Position = decal.Sphere.Center;
				newDecal.Radius = decal.Sphere.Radius;
				newDecal.Opacity = decal.Opacity;
				newDecal.Pattern = (int)decal.Type;

				room.Decals.push_back(newDecal);
			}
		}
	}

	// Adds the dynamic lights intersecting the room bounds to the room and to the view light list.
	void Renderer::CollectLightsForRoom(short roomNumber, RenderView& renderView)
	{
		if (_rooms.size() <= roomNumber)
			return;

		auto& room = _rooms[roomNumber];

		for (int i = 0; i < _dynamicLights[_dynamicLightList].size(); i++)
		{
			auto* light = &_dynamicLights[_dynamicLightList][i];

			if (light->Out == 0.0f)
				continue;

			// View light list is full.
			if (renderView.LightsToDraw.size() >= NUM_LIGHTS_PER_BUFFER)
				break;

			// Light already in the list.
			if (TEN::Utils::Contains(renderView.LightsToDraw, light))
				continue;

			if (!room.BoundingBox.Intersects(light->BoundingSphere))
				continue;

			renderView.LightsToDraw.push_back(light);
			room.LightsToDraw.push_back(light);
		}
	}

	// Clears the collected flag of all items at the start of a frame; FetchItemPose sets it again for the visible ones.
	void Renderer::ResetItems()
	{
		for (auto& item : _items)
			item.IsCollected = false;
	}

	// Stores the current transforms of items, effects and statics as the previous state for interpolation.
	// Bone transforms are not saved here: previous bones come from the pose cache in FetchItemPose.
	void Renderer::SaveOldState()
	{
		for (auto& item : _items)
		{
			item.PrevPosition = item.Position;
			item.PrevWorld = item.World;
		}

		for (auto& effect : _effects)
		{
			effect.PrevPosition = effect.Position;
			effect.PrevWorld = effect.World;
		}

		for (auto& room : _rooms)
		{
			for (auto& stat : room.Statics)
				stat.PrevPose = stat.Pose;
		}
	}
}
