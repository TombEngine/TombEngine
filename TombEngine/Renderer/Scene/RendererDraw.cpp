#include "framework.h"

#include <algorithm>
#include <chrono>
#include <filesystem>

#include "Game/Animation/Animation.h"
#include "Game/camera.h"
#include "Game/control/control.h"
#include "Game/control/volume.h"
#include "Game/effects/DisplaySprite.h"
#include "Game/effects/hair.h"
#include "Game/effects/ParticleGroup.h"
#include "Game/effects/tomb4fx.h"
#include "Game/effects/ViewEffects.h"
#include "Game/effects/weather.h"
#include "Game/gui.h"
#include "Game/Hud/Hud.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/savegame.h"
#include "Game/Setup.h"
#include "Game/Sky/SkyCloudDebug.h"
#include "Game/Sky/SkyCloudSystem.h"
#include "Game/Sky/SkySettings.h"
#include "Objects/Generic/Object/rope.h"
#include "Objects/TR3/Emitter/tr3_bats_emitter.h"
#include "Objects/TR3/Entity/FishSwarm.h"
#include "Objects/TR4/Entity/Locust.h"
#include "Objects/TR4/Entity/tr4_beetle_swarm.h"
#include "Objects/TR5/Emitter/tr5_bats_emitter.h"
#include "Objects/TR5/Emitter/tr5_rats_emitter.h"
#include "Renderer/Backend/SceneRenderer.h"
#include "Renderer/Renderer.h"
#include "Renderer/Scene/RenderView.h"
#include "Renderer/Structures/RendererSortableObject.h"
#include "Renderer/UI/ImGuiIntegration.h"
#include "Scripting/Internal/TEN/Flow/Level/FlowLevel.h"
#include "Specific/clock.h"
#include "Specific/configuration.h"
#include "Specific/level.h"
#include "Specific/trutils.h"
#include "Specific/Video/Video.h"

using namespace TEN::Animation;
using namespace TEN::Effects::Hair;
using namespace TEN::Hud;
using namespace TEN::Effects::Environment;
using namespace TEN::Effects::DisplaySprite;
using namespace TEN::Entities::Creatures::TR3;
using namespace TEN::Entities::Generic;
using namespace TEN::Renderer::Structures;
using namespace TEN::Sky;

// Frame flow of the frontend: PrepareScene, RenderScene (collection, sprites, sky effects, sorted faces, HUD),
// SubmitFrame (fills Backend::FrameEnvironment and calls the scene renderer) and PresentFrame (2D layer composition).
// Also holds sorted face collection of rooms, items, statics and swarms, debug primitives, dynamic lights and
// recording of 2D layer objects.

namespace TEN::Renderer
{
	// Gathers the blob shadow spheres of the frame (player body parts and shadow-casting items), keeping the
	// ShadowBlobsMax ones nearest to the player.
	void Renderer::RenderBlobShadows(RenderView& renderView)
	{
		auto& nearestSpheres = _blobShadowSpheres;
		nearestSpheres.clear();
		nearestSpheres.reserve(g_Configuration.ShadowBlobsMax);

		// Player spheres (hips, torso and feet) and one ground-level sphere per other shadow-casting item.
		static const std::array<LARA_MESHES, 4> sphereMeshes = { LM_HIPS, LM_TORSO, LM_LFOOT, LM_RFOOT };
		static const std::array<float, 4> sphereScaleFactors = { 6.0f, 3.2f, 2.8f, 2.8f };

		for (auto& room : renderView.RoomsToDraw)
		{
			for (auto& i : room->ItemsToDraw)
			{
				auto& nativeItem = g_Level.Items[i->ItemNumber];

				if (Objects[nativeItem.ObjectNumber].shadowType == ShadowMode::None)
					continue;

				if (nativeItem.IsLara())
				{
					for (int j = 0; j < sphereMeshes.size(); j++)
					{
						if (!nativeItem.MeshBits.Test(sphereMeshes[j]))
							continue;

						auto& mesh = g_Level.Meshes[nativeItem.Model.MeshIndex[sphereMeshes[j]]];

						// Push foot spheres a little lower.
						auto offset = Vector3i(mesh.sphere.Center.x, mesh.sphere.Center.y, mesh.sphere.Center.z);
						if (sphereMeshes[j] == LM_LFOOT || sphereMeshes[j] == LM_RFOOT)
							offset.y += 8;

						auto& newSphere = nearestSpheres.emplace_back();
						newSphere.Center = GetJointPosition(LaraItem, sphereMeshes[j], offset).ToVector3();
						newSphere.Radius = mesh.sphere.Radius * sphereScaleFactors[j];
					}
				}
				else
				{
					auto bounds = GameBoundingBox(&nativeItem);
					auto extents = bounds.GetExtents();
					auto center = Geometry::TranslatePoint(nativeItem.Pose.Position.ToVector3(), nativeItem.Pose.Orientation, bounds.GetCenter());
					center.y = nativeItem.Pose.Position.y;

					auto& newSphere = nearestSpheres.emplace_back();
					newSphere.Center = center;
					newSphere.Radius = std::max(abs(extents.x), abs(extents.z)) * 1.5f;
				}
			}
		}

		// Over budget: keep only the spheres closest to the player, as distant blobs are the least visible.
		if (nearestSpheres.size() > g_Configuration.ShadowBlobsMax)
		{
			std::sort(nearestSpheres.begin(), nearestSpheres.end(), [](const BoundingSphere& a, const BoundingSphere& b)
				{
					auto& laraPos = LaraItem->Pose.Position;
					return Vector3::Distance(laraPos.ToVector3(), a.Center) < Vector3::Distance(laraPos.ToVector3(), b.Center);
				});

			nearestSpheres.resize(g_Configuration.ShadowBlobsMax);
		}
	}

	// Ropes are drawn as one constrained billboard per segment between interpolated joint positions.
	void Renderer::PrepareRopes(RenderView& view)
	{
		for (const auto& rope : Ropes)
		{
			if (!rope.active)
				continue;

			auto translationMatrix = Matrix::CreateTranslation(rope.position.ToVector3());

			// Joint points are interpolated between the previous and current game tick.
			auto absolutePoints = std::array<Vector3, 24>{};

			for (int i = 0; i < rope.segment.size(); i++)
			{
				const auto* segment = &rope.PrevMeshSegments[i];

				auto relPos = Vector3(segment->x >> FP_SHIFT, segment->y >> FP_SHIFT, segment->z >> FP_SHIFT);
				auto prevOutput = Vector3::Transform(relPos, translationMatrix);

				segment = &rope.meshSegment[i];

				relPos = Vector3(segment->x >> FP_SHIFT, segment->y >> FP_SHIFT, segment->z >> FP_SHIFT);
				auto currentOutput = Vector3::Transform(relPos, translationMatrix);

				auto absolutePos = Vector3::Lerp(prevOutput, currentOutput, g_FrameClock.GetInterpolationFactor());
				absolutePoints[i] = absolutePos;
			}

			for (int i = 0; i < (rope.segment.size() - 1); i++)
			{
				const auto& pos0 = absolutePoints[i];
				const auto& pos1 = absolutePoints[i + 1];
				auto pos = (pos0 + pos1) / 2.0f;

				auto dir = pos1 - pos0;
				dir.Normalize();

				AddSpriteBillboardConstrained(
					&_sprites[Objects[ID_DEFAULT_SPRITES].meshIndex + SPR_EMPTY1],
					pos, _rooms[rope.room].AmbientLight * g_Level.Items[rope.index].Model.Color,
					PI_DIV_2, 1.0f, Vector2(32.0f, Vector3::Distance(pos0, pos1)), BlendMode::AlphaBlend, dir, false, view);
			}
		}
	}

	// Swarm and particle group collectors below: only buckets with sorted blend modes are collected here; the
	// opaque parts of these meshes are drawn by the scene renderer.
	void Renderer::CollectSortedRatFaces(RenderView& view)
	{
		if (!Objects[ID_RATS_EMITTER].loaded)
			return;

		for (int i = 0; i < NUM_RATS; i++)
		{
			auto* rat = &Rats[i];

			if (rat->On)
			{
				// Each rat picks its animation mesh from the global counter, offset by its index to desynchronize them.
				// Unlike the other swarms, the rat transform is used as is, without interpolation.
				int index = (GlobalCounter + i) % Objects[ID_RATS_EMITTER].nmeshes;
				auto* mesh = GetMesh(Objects[ID_RATS_EMITTER].meshIndex + index);

				for (int j = 0; j < mesh->Buckets.size(); j++)
				{
					auto& bucket = mesh->Buckets[j];

					if (IsSortedBlendMode(bucket.BlendMode))
					{
						auto object = RendererSortableObject{};
						object.ObjectType = RendererObjectType::MoveableAsStatic;
						object.BlendMode = bucket.BlendMode;
						object.Bucket = &bucket;
						object.LightMode = mesh->LightMode;
						object.World = rat->Transform;
						object.Room = &_rooms[rat->RoomNumber];

						CollectSortedBucket(view, object, &object.World, view.Camera.WorldPosition);
					}
				}
			}
		}
	}

	void Renderer::CollectSortedFishFaces(RenderView& view)
	{
		if (!Objects[ID_FISH_EMITTER].loaded)
			return;

		for (const auto& fish : FishSwarm)
		{
			if (fish.Life <= 0.0f)
				continue;

			auto& mesh = *GetMesh(Objects[ID_FISH_EMITTER].meshIndex + fish.MeshIndex);
			auto worldMatrix = Matrix::Lerp(fish.PrevTransform, fish.Transform, g_FrameClock.GetInterpolationFactor());

			for (auto& bucket : mesh.Buckets)
			{
				if (!IsSortedBlendMode(bucket.BlendMode))
					continue;

				auto object = RendererSortableObject{};
				object.ObjectType = RendererObjectType::MoveableAsStatic;
				object.BlendMode = bucket.BlendMode;
				object.Bucket = &bucket;
				object.LightMode = mesh.LightMode;
				object.World = worldMatrix;
				object.Room = &_rooms[fish.RoomNumber];

				CollectSortedBucket(view, object, &worldMatrix, view.Camera.WorldPosition);
			}
		}
	}

	void Renderer::CollectSortedParticleGroupFaces(RenderView& view)
	{
		using namespace TEN::Effects::ParticleGroups;

		for (const auto& group : ParticleGroupList)
		{
			if (!group.Active)
				continue;

			if (!group.IsMeshGroup())
				continue;

			if (!Objects[group.ObjectID].loaded)
				continue;

			if (!_moveableObjects[group.ObjectID].has_value())
				continue;

			for (const auto& p : group.Particles)
			{
				if (!p.Active)
					continue;

				float dist = Vector3::Distance(p.Position, view.Camera.WorldPosition);
				if (dist > DEFAULT_RENDER_DISTANCE)
					continue;

				// Validate per-particle object ID (if overridden).
				if (!Objects[p.ObjectID].loaded)
					continue;

				// Ensure it's a moveable (positive nmeshes) with valid mesh data.
				if (Objects[p.ObjectID].nmeshes <= 0)
					continue;

				if (!_moveableObjects[p.ObjectID].has_value())
					continue;

				int clampedMeshIndex = std::clamp(p.SubIndex, 0, Objects[p.ObjectID].nmeshes - 1);
				auto& mesh = *GetMesh(Objects[p.ObjectID].meshIndex + clampedMeshIndex);

				// Transform is identical for all polygons of the particle; compute it once.
				auto worldMatrix = Matrix::Lerp(p.PrevTransform, p.Transform, g_FrameClock.GetInterpolationFactor());

				for (auto& bucket : mesh.Buckets)
				{
					if (!IsSortedBlendMode(bucket.BlendMode))
						continue;

					auto object = RendererSortableObject{};
					object.ObjectType = RendererObjectType::MoveableAsStatic;
					object.BlendMode = bucket.BlendMode;
					object.Bucket = &bucket;
					object.LightMode = mesh.LightMode;
					object.World = worldMatrix;
					object.Room = &_rooms[p.RoomNumber];

					CollectSortedBucket(view, object, &worldMatrix, view.Camera.WorldPosition);
				}
			}
		}
	}

	void Renderer::CollectSortedBatFaces(RenderView& view)
	{
		if (!Objects[ID_BATS_EMITTER].loaded)
			return;

		// All bats share the animation mesh of this frame.
		auto& mesh = *GetMesh(Objects[ID_BATS_EMITTER].meshIndex + (GlobalCounter & 3));

		for (const auto& bat : Bats)
		{
			if (!bat.On)
				continue;

			auto transformMatrix = Matrix::Lerp(bat.PrevTransform, bat.Transform, g_FrameClock.GetInterpolationFactor());

			for (auto& bucket : mesh.Buckets)
			{
				if (!IsSortedBlendMode(bucket.BlendMode))
					continue;

				auto object = RendererSortableObject{};
				object.ObjectType = RendererObjectType::MoveableAsStatic;
				object.BlendMode = bucket.BlendMode;
				object.Bucket = &bucket;
				object.LightMode = mesh.LightMode;
				object.World = transformMatrix;
				object.Room = &_rooms[bat.RoomNumber];

				CollectSortedBucket(view, object, &transformMatrix, view.Camera.WorldPosition);
			}
		}
	}

	void Renderer::CollectSortedScarabFaces(RenderView& view)
	{
		if (!Objects[ID_LITTLE_BEETLE].loaded)
			return;

		// All beetles share the animation mesh of this frame, flipped by the Wibble counter.
		auto& mesh = *GetMesh(Objects[ID_LITTLE_BEETLE].meshIndex + ((Wibble >> 2) % 2));

		for (const auto& beetle : TEN::Entities::TR4::BeetleSwarm)
		{
			if (!beetle.On)
				continue;

			auto transformMatrix = Matrix::Lerp(beetle.PrevTransform, beetle.Transform, g_FrameClock.GetInterpolationFactor());

			for (auto& bucket : mesh.Buckets)
			{
				if (!IsSortedBlendMode(bucket.BlendMode))
					continue;

				auto object = RendererSortableObject{};
				object.ObjectType = RendererObjectType::MoveableAsStatic;
				object.BlendMode = bucket.BlendMode;
				object.Bucket = &bucket;
				object.LightMode = mesh.LightMode;
				object.World = transformMatrix;
				object.Room = &_rooms[beetle.RoomNumber];

				CollectSortedBucket(view, object, &transformMatrix, view.Camera.WorldPosition);
			}
		}
	}

	void Renderer::CollectSortedLocustFaces(RenderView& view)
	{
		if (!Objects[ID_LOCUSTS].loaded)
			return;

		for (const auto& locust : TEN::Entities::TR4::Locusts)
		{
			if (!locust.On)
				continue;

			// The wing animation mesh is selected per locust from its own counter.
			auto& mesh = *GetMesh(Objects[ID_LOCUSTS].meshIndex + (-locust.Counter & 3));
			auto transformMatrix = Matrix::Lerp(locust.PrevTransform, locust.Transform, g_FrameClock.GetInterpolationFactor());

			for (auto& bucket : mesh.Buckets)
			{
				if (!IsSortedBlendMode(bucket.BlendMode))
					continue;

				auto object = RendererSortableObject{};
				object.ObjectType = RendererObjectType::MoveableAsStatic;
				object.BlendMode = bucket.BlendMode;
				object.Bucket = &bucket;
				object.LightMode = mesh.LightMode;
				object.World = transformMatrix;
				object.Room = &_rooms[locust.RoomNumber];

				CollectSortedBucket(view, object, &transformMatrix, view.Camera.WorldPosition);
			}
		}
	}

	// Poses the TR3 bats of this frame. Each bat is a rigid moveable whose wings flap through the first animation of the
	// object; every mesh follows one bone, so a bat becomes one posed mesh per bone, drawn by the scene renderer as an
	// effect mesh. Bone poses of an animation frame are computed once and shared by all bats with the same phase.
	void Renderer::PreparePosedMeshes()
	{
		using namespace TEN::Entities::TR3;

		_posedMeshesToDraw.clear();

		if (!Objects[ID_BATS_EMITTER_TR3].loaded || !_moveableObjects[ID_BATS_EMITTER_TR3].has_value())
			return;

		const auto& object = Objects[ID_BATS_EMITTER_TR3];
		auto& rendererObject = *_moveableObjects[ID_BATS_EMITTER_TR3];
		if (object.Animations.empty() || rendererObject.ObjectMeshes.empty())
			return;

		// The level may store fewer keyframes than the animation has frames.
		const auto& anim = object.Animations[0];
		int frameCount = std::min(anim.EndFrameNumber + 1, (int)anim.Frames.size());
		if (frameCount <= 0)
			return;

		int boneCount = std::min((int)rendererObject.AnimationTransforms.size(), BONE_COUNT_MAX);
		int meshCount = std::min((int)rendererObject.ObjectMeshes.size(), boneCount);

		// Game time scaled by the wing speed; the fraction blends two animation frames at any frame rate.
		float interpolationFactor = g_FrameClock.GetInterpolationFactor();
		float scaledTime = ((float)GlobalCounter + interpolationFactor) * TR3_BAT_WING_SPEED;
		int scaledFrame = (int)floorf(scaledTime);
		float frameAlpha = scaledTime - (float)scaledFrame;

		static auto frameBones = std::vector<std::array<Matrix, BONE_COUNT_MAX>>{};
		static auto isFrameCached = std::vector<bool>{};
		frameBones.resize(frameCount);
		isFrameCached.assign(frameCount, false);

		auto cacheFrame = [&](int frameNumber)
		{
			if (isFrameCached[frameNumber])
				return;

			UpdateAnimation(rendererObject, anim.Frames[frameNumber], UINT_MAX);
			std::copy(rendererObject.AnimationTransforms.begin(), rendererObject.AnimationTransforms.begin() + boneCount, frameBones[frameNumber].begin());
			isFrameCached[frameNumber] = true;
		};

		for (const auto& bat : Tr3Bats)
		{
			if (!bat.On || bat.RoomNumber == NO_VALUE || bat.RoomNumber >= (int)_rooms.size())
				continue;

			int frameNumber = ((scaledFrame + bat.FrameOffset) % frameCount + frameCount) % frameCount;
			int nextFrameNumber = (frameNumber + 1) % frameCount;
			cacheFrame(frameNumber);
			cacheFrame(nextFrameNumber);

			auto world = Matrix::Lerp(bat.PrevTransform, bat.Transform, interpolationFactor);
			for (int i = 0; i < meshCount; i++)
			{
				auto bone = Matrix::Lerp(frameBones[frameNumber][i], frameBones[nextFrameNumber][i], frameAlpha);
				_posedMeshesToDraw.push_back(RendererPosedMesh{ rendererObject.ObjectMeshes[i], bone * world, bat.RoomNumber });
			}
		}
	}

	void Renderer::CollectSortedPosedMeshFaces(RenderView& view)
	{
		for (auto& posedMesh : _posedMeshesToDraw)
		{
			auto& mesh = *posedMesh.Mesh;

			for (auto& bucket : mesh.Buckets)
			{
				if (!IsSortedBlendMode(bucket.BlendMode))
					continue;

				auto object = RendererSortableObject{};
				object.ObjectType = RendererObjectType::MoveableAsStatic;
				object.BlendMode = bucket.BlendMode;
				object.Bucket = &bucket;
				object.LightMode = mesh.LightMode;
				object.World = posedMesh.World;
				object.Room = &_rooms[posedMesh.RoomNumber];

				CollectSortedBucket(view, object, &posedMesh.World, view.Camera.WorldPosition);
			}
		}
	}

	// Debug primitives: lines and triangles passed to the scene renderer with the frame environment; shapes are built
	// from them. All debug additions share one filter: they are dropped while locked or outside debug mode, and are shown
	// only on their own debug page (RendererDebugPage::None shows on every page).
	void Renderer::AddLine3D(const Vector3& origin, const Vector3& target, const Color& color)
	{
		auto line = RendererLine3D{};
		line.Origin = origin;
		line.Target = target;
		line.Color = color;

		_lines3DToDraw.push_back(line);
	}

	void Renderer::AddTriangle3D(const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Color& color)
	{
		auto tri = RendererTriangle3D{};
		tri.Vertices = { vertex0, vertex1, vertex2 };
		tri.Color = color;

		_triangles3DToDraw.push_back(tri);
	}

	void Renderer::AddDebugLine(const Vector3& origin, const Vector3& target, const Color& color, RendererDebugPage page)
	{
		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		AddLine3D(origin, target, color);
	}

	void Renderer::AddDebugTriangle(const Vector3& vertex0, const Vector3& vertex1, const Vector3& vertex2, const Color& color, RendererDebugPage page)
	{
		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		AddTriangle3D(vertex0, vertex1, vertex2, color);
	}

	void Renderer::AddDebugTarget(const Vector3& center, const Quaternion& orient, float radius, const Color& color, RendererDebugPage page)
	{
		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		auto rotMatrix = Matrix::CreateFromQuaternion(orient);

		auto origin0 = center + Vector3::Transform(Vector3(radius, 0.0f, 0.0f), rotMatrix);
		auto target0 = center + Vector3::Transform(Vector3(-radius, 0.0f, 0.0f), rotMatrix);
		AddDebugLine(origin0, target0, color);

		auto origin1 = center + Vector3::Transform(Vector3(0.0f, radius, 0.0f), rotMatrix);
		auto target1 = center + Vector3::Transform(Vector3(0.0f, -radius, 0.0f), rotMatrix);
		AddDebugLine(origin1, target1, color);

		auto origin2 = center + Vector3::Transform(Vector3(0.0f, 0.0f, radius), rotMatrix);
		auto target2 = center + Vector3::Transform(Vector3(0.0f, 0.0f, -radius), rotMatrix);
		AddDebugLine(origin2, target2, color);
	}

	void Renderer::AddDebugBox(const std::array<Vector3, BOX_VERTEX_COUNT>& corners, const Color& color, RendererDebugPage page, bool isWireframe)
	{
		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		// Corner index pairs of the box edges and corner index triples of the two triangles of each face.
		constexpr int EDGE_CORNERS[BOX_EDGE_COUNT][2] =
		{
			{ 0, 1 }, { 1, 2 }, { 2, 3 }, { 3, 0 },
			{ 4, 5 }, { 5, 6 }, { 6, 7 }, { 7, 4 },
			{ 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 }
		};
		constexpr int FACE_TRIANGLE_CORNERS[BOX_FACE_COUNT * 2][3] =
		{
			{ 0, 1, 2 }, { 0, 2, 3 },
			{ 4, 5, 6 }, { 4, 6, 7 },
			{ 0, 1, 4 }, { 1, 4, 5 },
			{ 1, 2, 5 }, { 2, 5, 6 },
			{ 2, 3, 6 }, { 3, 6, 7 },
			{ 0, 3, 4 }, { 3, 4, 7 }
		};

		if (isWireframe)
		{
			for (const auto& edge : EDGE_CORNERS)
				AddDebugLine(corners[edge[0]], corners[edge[1]], color, page);
		}
		else
		{
			for (const auto& triangle : FACE_TRIANGLE_CORNERS)
				AddDebugTriangle(corners[triangle[0]], corners[triangle[1]], corners[triangle[2]], color, page);
		}
	}

	void Renderer::AddDebugBox(const Vector3& min, const Vector3& max, const Color& color, RendererDebugPage page, bool isWireframe)
	{
		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		auto box = BoundingBox((max + min) / 2.0f, (max - min) / 2.0f);
		AddDebugBox(box, color, page, isWireframe);
	}

	void Renderer::AddDebugBox(const BoundingOrientedBox& box, const Color& color, RendererDebugPage page, bool isWireframe)
	{
		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		auto corners = std::array<Vector3, BOX_VERTEX_COUNT>{};
		box.GetCorners(corners.data());

		AddDebugBox(corners, color, page, isWireframe);
	}

	void Renderer::AddDebugBox(const BoundingBox& box, const Color& color, RendererDebugPage page, bool isWireframe)
	{
		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		auto corners = std::array<Vector3, BOX_VERTEX_COUNT>{};
		box.GetCorners(corners.data());

		AddDebugBox(corners, color, page, isWireframe);
	}

	void Renderer::AddDebugCone(const Vector3& center, const Quaternion& orient, float radius, float length, const Vector4& color, RendererDebugPage page, bool isWireframe)
	{
		constexpr auto SUBDIVISION_COUNT = 32;

		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		auto rotMatrix = Matrix::CreateFromQuaternion(orient);

		auto baseVertices = std::vector<Vector3>{};
		baseVertices.reserve(SUBDIVISION_COUNT);
		float angle = 0.0f;

		// Calculate base circle vertices.
		for (int i = 0; i <= SUBDIVISION_COUNT; i++)
		{
			float sinAngle = sin(angle);
			float cosAngle = cos(angle);

			auto vertex = center + Vector3::Transform(Vector3(radius * sinAngle, radius * cosAngle, 0.0f), rotMatrix);
			baseVertices.push_back(vertex);

			angle += PI_MUL_2 / SUBDIVISION_COUNT;
		}

		auto dir = Geometry::ConvertQuatToDirection(orient);
		auto topCenter = Geometry::TranslatePoint(center, dir, length);

		// Construct cone.
		for (int i = 0; i < baseVertices.size(); i++)
		{
			const auto& vertex0 = baseVertices[i];
			const auto& vertex1 = baseVertices[(i == (baseVertices.size() - 1)) ? 0 : (i + 1)];

			if (isWireframe)
			{
				AddDebugLine(vertex0, vertex1, color);

				if ((i % (SUBDIVISION_COUNT / 8)) == 0)
					AddDebugLine(vertex0, topCenter, color);
			}
			else
			{
				AddDebugTriangle(vertex0, vertex1, center, color);
				AddDebugTriangle(vertex0, vertex1, topCenter, color);
			}
		}
	}

	void Renderer::AddDebugCylinder(const Vector3& center, const Quaternion& orient, float radius, float length, const Color& color, RendererDebugPage page, bool isWireframe)
	{
		constexpr auto SUBDIVISION_COUNT = 32;

		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		auto rotMatrix = Matrix::CreateFromQuaternion(orient);

		auto baseVertices = std::vector<Vector3>{};
		baseVertices.reserve(SUBDIVISION_COUNT);
		float angle = 0.0f;

		// Calculate base circle vertices.
		for (int i = 0; i <= SUBDIVISION_COUNT; i++)
		{
			float sinAngle = sin(angle);
			float cosAngle = cos(angle);

			auto vertex = center + Vector3::Transform(Vector3(radius * sinAngle, radius * cosAngle, 0.0f), rotMatrix);
			baseVertices.push_back(vertex);

			angle += PI_MUL_2 / SUBDIVISION_COUNT;
		}

		auto dir = Geometry::ConvertQuatToDirection(orient);

		// Calculate top circle vertices.
		auto topVertices = baseVertices;
		for (auto& vertex : topVertices)
			vertex = Geometry::TranslatePoint(vertex, dir, length);

		// Construct cylinder.
		auto topCenter = Geometry::TranslatePoint(center, dir, length);
		for (int i = 0; i < baseVertices.size(); i++)
		{
			const auto& baseVertex0 = baseVertices[i];
			const auto& baseVertex1 = baseVertices[(i == (baseVertices.size() - 1)) ? 0 : (i + 1)];

			const auto& topVertex0 = topVertices[i];
			const auto& topVertex1 = topVertices[(i == (topVertices.size() - 1)) ? 0 : (i + 1)];

			if (isWireframe)
			{
				AddDebugLine(baseVertex0, baseVertex1, color);
				AddDebugLine(topVertex0, topVertex1, color);

				if ((i % (SUBDIVISION_COUNT / 8)) == 0)
					AddDebugLine(baseVertex0, topVertex0, color);
			}
			else
			{
				AddDebugTriangle(baseVertex0, baseVertex1, center, color);
				AddDebugTriangle(topVertex0, topVertex1, topCenter, color);
				AddDebugTriangle(baseVertex0, baseVertex1, topVertex1, color);
				AddDebugTriangle(baseVertex0, topVertex0, topVertex1, color);
			}
		}
	}

	void Renderer::DrawSphere(const Vector3& center, float radius, const Color& color, bool isWireframe)
	{
		constexpr auto AXIS_COUNT = 3;
		constexpr auto SUBDIVISION_COUNT = 16;
		constexpr auto STEP_ANGLE = PI / (SUBDIVISION_COUNT / 4);

		if (_isLocked)
			return;

		// Construct sphere.
		if (isWireframe)
		{
			auto prevVertices = std::array<Vector3, AXIS_COUNT>{};
			for (int i = 0; i < (SUBDIVISION_COUNT / 4); i++)
			{
				float x = sin(STEP_ANGLE * i) * radius;
				float z = cos(STEP_ANGLE * i) * radius;

				float angle = 0.0f;

				for (int j = 0; j < SUBDIVISION_COUNT; j++)
				{
					auto vertices = std::array<Vector3, AXIS_COUNT>
					{
						center + Vector3(sin(angle) * abs(x), z, cos(angle) * abs(x)),
						center + Vector3(cos(angle) * abs(x), sin(angle) * abs(x), z),
						center + Vector3(z, sin(angle) * abs(x), cos(angle) * abs(x))
					};

					if (j > 0)
					{
						for (int k = 0; k < vertices.size(); k++)
							AddLine3D(prevVertices[k], vertices[k], color);
					}

					prevVertices = vertices;
					angle += PI_MUL_2 / (SUBDIVISION_COUNT - 1);
				}
			}
		}
		else
		{
			auto vertices = std::vector<Vector3>{};
			for (int i = 0; i <= SUBDIVISION_COUNT; i++)
			{
				float pitch = ((float)i / SUBDIVISION_COUNT) * PI;
				float y = cos(pitch) * radius;
				float radiusAtY = sin(pitch) * radius;

				for (int j = 0; j < SUBDIVISION_COUNT; j++)
				{
					float theta = ((float)j / SUBDIVISION_COUNT) * PI_MUL_2;
					float x = cos(theta) * radiusAtY;
					float z = sin(theta) * radiusAtY;

					auto vertex = center + Vector3(x, y, z);
					vertices.push_back(vertex);
				}
			}

			for (int i = 0; i < SUBDIVISION_COUNT; i++)
			{
				for (int j = 0; j < SUBDIVISION_COUNT; j++)
				{
					int index0 = i * SUBDIVISION_COUNT + j;
					int index1 = ((i + 1) * SUBDIVISION_COUNT) + j;
					int index2 = ((i + 1) * SUBDIVISION_COUNT) + (j + 1) % SUBDIVISION_COUNT;
					int index3 = (i * SUBDIVISION_COUNT) + ((j + 1) % SUBDIVISION_COUNT);

					AddTriangle3D(vertices[index0], vertices[index1], vertices[index2], color);
					AddTriangle3D(vertices[index0], vertices[index2], vertices[index3], color);
				}
			}
		}
	}

	void Renderer::AddDebugSphere(const Vector3& center, float radius, const Color& color, RendererDebugPage page, bool isWireframe)
	{
		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		DrawSphere(center, radius, color, isWireframe);
	}

	void Renderer::AddDebugSphere(const BoundingSphere& sphere, const Color& color, RendererDebugPage page, bool isWireframe)
	{
		if (_isLocked)
			return;

		if (!DebugMode || (GetDebugPage() != page && page != RendererDebugPage::None))
			return;

		AddDebugSphere(sphere.Center, sphere.Radius, color, page, isWireframe);
	}

	// Dynamic lights added by the game code for the current frame. Ignored while the renderer is locked or the game
	// is fully frozen, since the light lists are not swapped then.
	void Renderer::AddDynamicSpotLight(const Vector3& pos, const Vector3& dir, float radius, float falloff, float distance, const Color& color, bool castShadows, int hash)
	{
		if (_isLocked || g_GameFlow->LastFreezeMode == FreezeMode::Full)
			return;

		auto dynamicLight = RendererLight{};

		dynamicLight.Color = Vector3(color.x, color.y, color.z);
		if (falloff < 8.0f)
			dynamicLight.Color *= (falloff / 8.0f);

		// Calculate outer cone angle (degrees) based on radius at the cone's end distance.
		float outerConeAngle = atan(radius / distance) * (180.0f / PI);
		float innerConeAngle = atan((radius - falloff) / distance) * (180.0f / PI);
		float innerDistance = std::max(0.0f, distance - distance * (falloff / radius));

		// Normalize direction for safety.
		auto normalizedDirection = dir;
		normalizedDirection.Normalize();

		dynamicLight.RoomNumber = NO_VALUE;
		dynamicLight.Intensity = 1.0f;
		dynamicLight.Position = pos;
		dynamicLight.Direction = normalizedDirection;
		dynamicLight.In = innerDistance;
		dynamicLight.Out = distance;
		dynamicLight.InRange = innerConeAngle > 0.0f ? innerConeAngle : 0.5f;
		dynamicLight.OutRange = outerConeAngle;
		dynamicLight.Type = LightType::Spot;
		dynamicLight.CastShadows = castShadows;
		dynamicLight.BoundingSphere = BoundingSphere(pos, distance);
		dynamicLight.Luma = Luma(dynamicLight.Color);
		dynamicLight.Hash = hash;

		PrepareDynamicLight(dynamicLight);
	}

	void Renderer::AddDynamicPointLight(const Vector3& pos, float radius, const Color& color, bool castShadows, int hash)
	{
		if (_isLocked || g_GameFlow->LastFreezeMode == FreezeMode::Full)
			return;

		if (radius <= EPSILON)
			return;

		auto dynamicLight = RendererLight{};

		dynamicLight.Color = Vector3(color.x, color.y, color.z);
		if (radius < BLOCK(2))
			dynamicLight.Color *= (radius / BLOCK(2));

		dynamicLight.RoomNumber = NO_VALUE;
		dynamicLight.Intensity = 1.0f;
		dynamicLight.Position = pos;
		dynamicLight.In = 1.0f;
		dynamicLight.Out = radius;
		dynamicLight.Type = LightType::Point;
		dynamicLight.CastShadows = castShadows;
		dynamicLight.BoundingSphere = BoundingSphere(pos, radius);
		dynamicLight.Luma = Luma(dynamicLight.Color);
		dynamicLight.Hash = hash;

		PrepareDynamicLight(dynamicLight);
	}

	void Renderer::AddDynamicFogBulb(const Vector3& pos, float radius, float density, const Color& color, int hash)
	{
		if (_isLocked || g_GameFlow->LastFreezeMode == FreezeMode::Full)
			return;

		auto dynamicLight = RendererLight{};

		dynamicLight.Color = Vector3(color.x, color.y, color.z);

		dynamicLight.RoomNumber = NO_VALUE;
		dynamicLight.Intensity = density;
		dynamicLight.Position = pos;
		dynamicLight.In = 1.0f;
		dynamicLight.Out = radius;
		dynamicLight.Type = LightType::FogBulb;
		dynamicLight.CastShadows = false;
		dynamicLight.BoundingSphere = BoundingSphere(pos, radius);
		dynamicLight.Luma = Luma(dynamicLight.Color);
		dynamicLight.Hash = hash;

		PrepareDynamicLight(dynamicLight);
	}

	// Queues a dynamic light, taking its previous position and direction from the light with the same hash of the
	// previous frame (for interpolation), and adds its reflection for mirrors that reflect lights.
	void Renderer::PrepareDynamicLight(RendererLight& light)
	{
		// No interpolation by default: a new light starts where it is.
		light.PrevPosition = light.Position;
		light.PrevDirection = light.Direction;

		// A non-zero hash identifies the same light across frames, which lets its movement be interpolated.
		if (light.Hash != 0)
		{
			const auto& prevList = _dynamicLights[1 - _dynamicLightList];
			auto it = std::find_if(
				prevList.begin(), prevList.end(),
				[&light](const auto& prevLight)
				{
					return (prevLight.Hash == light.Hash);
				});

			if (it != prevList.end())
			{
				const auto& prevLight = *it;
				light.PrevPosition = prevLight.Position;
				light.PrevDirection = prevLight.Direction;
			}
		}

		_dynamicLights[_dynamicLightList].push_back(light);

		// Reflect lights spawned in a mirrored room.
		for (const auto& mirror : g_Level.Mirrors)
		{
			if (!mirror.ReflectLights)
				continue;

			// TODO: Avoid LaraItem global.
			if ((Camera.pos.RoomNumber == mirror.RoomNumber || LaraItem->RoomNumber == mirror.RoomNumber) &&
				IsPointInRoom(light.Position, mirror.RoomNumber))
			{
				auto reflectedLight = light;
				reflectedLight.Position = Vector3::Transform(light.Position, mirror.ReflectionMatrix);
				reflectedLight.Direction = Vector3::Transform(light.Direction, mirror.ReflectionMatrix);
				reflectedLight.Hash = 0;

				_dynamicLights[_dynamicLightList].push_back(reflectedLight);
			}
		}
	}

	// Called at the start of a game frame: swaps the double-buffered dynamic light lists, clears per-frame debug
	// primitives and strings, updates the blink color and unlocks the renderer for new additions.
	void Renderer::PrepareScene()
	{
		UpdateViewSizes();

		if (g_GameFlow->CurrentFreezeMode != FreezeMode::Full &&
			g_Gui.GetInventoryMode() == InventoryMode::None)
		{
			if (g_GameFlow->CurrentFreezeMode == FreezeMode::Spectator)
			{
				// Keep the lights of the last game frame and discard only those spawned during the previous freeze frame.
				if (_frozenLightCount < 0)
					_frozenLightCount = (int)_dynamicLights[_dynamicLightList].size();

				_dynamicLights[_dynamicLightList].resize(_frozenLightCount);
			}
			else
			{
				// The previous list stays readable by PrepareDynamicLight until the next swap.
				_dynamicLightList ^= 1;
				_dynamicLights[_dynamicLightList].clear();
				_frozenLightCount = NO_VALUE;
			}
		}

		_lines3DToDraw.clear();
		_triangles3DToDraw.clear();
		_stringsToDraw.clear();
		_debugMessages.clear();

		constexpr auto BLINK_VALUE_MAX = 1.0f;
		constexpr auto BLINK_VALUE_MIN = 0.1f;
		constexpr auto BLINK_TIME_STEP = 0.2f;

		float blink = ((sin(_blinkTime) + BLINK_VALUE_MAX) * 0.5f) + BLINK_VALUE_MIN;
		_blinkColorValue = Vector4(blink, blink, blink, 1.0f);

		_blinkTime += BLINK_TIME_STEP;
		if (_blinkTime > PI_MUL_2)
			_blinkTime -= PI_MUL_2;

		// The camera of the last tick becomes the interpolation start; InterpolateCamera blends it towards the new one.
		_oldGameCamera = _currentGameCamera;
		_isCameraInterpolationSuspended = false;

		_isLocked = false;

		DrawDebugInfo(_gameCamera);
	}

	void Renderer::ClearScene()
	{
		_gameCamera.Clear();

		ResetItems();
	}

	// CPU frontend of the frame: culls the view, collects lights, sprites, sky effects and sorted faces,
	// records the HUD and 2D layer, and passes everything to the scene renderer.
	void Renderer::RenderScene(RenderView& view, SceneRenderMode renderMode)
	{
		using ns = std::chrono::nanoseconds;
		using ms = std::chrono::duration<float, std::milli>;

		ResetDebugVariables();

		// Cull rooms through portals and collect their contents.
		auto time1 = std::chrono::high_resolution_clock::now();
		CollectMirrors(view);
		CollectRooms(view, false);
		auto time = std::chrono::high_resolution_clock::now();
		_timeRoomsCollector = (std::chrono::duration_cast<ns>(time - time1)).count() / 1000000;
		time1 = time;

		// Shadow light, blob shadows and sprites.
		CollectLightsForCamera();
		RenderBlobShadows(view);
		PrepareSceneSprites(view);

		auto time2 = std::chrono::high_resolution_clock::now();
		_timeUpdate = (std::chrono::duration_cast<ns>(time2 - time1)).count() / 1000000;
		time1 = time2;

		PrepareSkyEffects(view);
		PreparePosedMeshes();

		// Transparent faces, collected and sorted back to front.
		auto sortedTime0 = std::chrono::high_resolution_clock::now();
		CollectSortedFaces(view);
		auto sortedTime1 = std::chrono::high_resolution_clock::now();
		SortTransparentFaces(view);
		auto sortedTime2 = std::chrono::high_resolution_clock::now();
		_timeSortedCollect = ms(sortedTime1 - sortedTime0).count();
		_timeSortedSort = ms(sortedTime2 - sortedTime1).count();

		CollectHud(view, renderMode);

		time2 = std::chrono::high_resolution_clock::now();
		_timeFrame = (std::chrono::duration_cast<ns>(time2 - time1)).count() / 1000000;

		// Hand the view to the scene renderer; the 2D layer is composed later by PresentFrame.
		CollectFrameStats(view);
		SubmitFrame(view, renderMode);

		ClearScene();
		CalculateFrameRate();
	}

	// Collects the sprites of all effects into the view. SortAndPrepareSprites then moves sprites with sorted blend
	// modes to the sorted faces; the others stay in the view list and are batched by the scene renderer.
	void Renderer::PrepareSceneSprites(RenderView& view)
	{
		PrepareFires(view);
		PrepareSmokes(view);
		PrepareSmokeParticles(view);
		PrepareSimpleParticles(view);
		PrepareParticleGroups(view);
		PrepareSparkParticles(view);
		PrepareExplosionParticles(view);
		PrepareFootprints(view);
		PrepareBlood(view);
		PrepareWeatherParticles(view);
		PrepareParticles(view);
		PrepareBubbles(view);
		PrepareDrips(view);
		PrepareRipples(view);
		PrepareUnderwaterBloodParticles(view);
		PrepareSplashes(view);
		PrepareShockwaves(view);
		PrepareElectricity(view);
		PrepareHelicalLasers(view);
		PrepareRopes(view);
		PrepareStreamers(view);
		PrepareLaserBarriers(view);
		PrepareSingleLaserBeam(view);
		PrepareFireflies(view);

		SortAndPrepareSprites(view);
	}

	// HUD objects, HUD bars and texts, screen overlays and display sprites of the 2D layer.
	void Renderer::CollectHud(RenderView& view, SceneRenderMode renderMode)
	{
		bool isHudDrawn = (renderMode == SceneRenderMode::Full && g_GameFlow->LastGameStatus == GameStatus::Normal);
		if (isHudDrawn)
		{
			_uiObjectFade = ScreenFadeCurrent;
			g_Hud.Draw3D();
			g_DrawItems.Draw();
			_uiObjectFade = 1.0f;
		}

		ClearDrawPhaseDisplaySprites();
		if (isHudDrawn)
			g_Hud.Draw2D(*LaraItem);

		DrawOverlays(view);

		if (isHudDrawn)
		{
			CollectDisplaySprites(view);
			DrawDisplaySprites(view, false);

			// Strings in the title level are drawn in a separate menu pass.
			if (CurrentLevel != 0)
				DrawAllStrings();

			DrawDisplaySprites(view, true);
		}
	}

	// Distance fog of the level; a zero maximum distance turns it off.
	static void SetFrameFog(Backend::FrameEnvironment& environment)
	{
		const auto& level = *g_GameFlow->GetLevel(CurrentLevel);
		if (level.GetFogMaxDistance() <= 0)
			return;

		auto fogColor = level.GetFogColor();
		environment.FogColor = Vector4(fogColor.GetR() / 255.0f, fogColor.GetG() / 255.0f, fogColor.GetB() / 255.0f, 1.0f);
		environment.FogMinDistance = level.GetFogMinDistance();
		environment.FogMaxDistance = level.GetFogMaxDistance();
	}

	// Fills the Backend::FrameEnvironment of the frame (camera, fog, post-process, video, sky draws and uniforms,
	// depth of field, lens flares, debug primitives and shadows) and renders the 3D scene with the scene renderer.
	void Renderer::SubmitFrame(RenderView& view, SceneRenderMode renderMode)
	{
		if (!Backend::g_SceneRenderer.IsActive())
			return;

		// Camera, fog, timing and post-process settings.
		auto environment = Backend::FrameEnvironment{};
		environment.CameraPosition = view.Camera.WorldPosition;
		SetFrameFog(environment);
		environment.Frame = GlobalCounter;
		environment.InterpolatedFrame = (float)GlobalCounter + g_FrameClock.GetInterpolationFactor();
		environment.InterpolationFactor = g_FrameClock.GetInterpolationFactor();
		environment.IsCameraUnderwater = ((g_Level.Rooms[view.Camera.RoomNumber].flags & ENV_FLAG_WATER) != 0);
		environment.IsAmbientOcclusionEnabled = (g_GameFlow->GetSettings()->Graphics.AmbientOcclusion && g_Configuration.EnableAmbientOcclusion);
		environment.Tint = TEN::Effects::ViewEffects::GetPostProcessTint();
		environment.Gamma = g_Configuration.Gamma;
		environment.ColorScheme = (int)TEN::Effects::ViewEffects::GetPostProcessMode();
		environment.ColorSchemeStrength = TEN::Effects::ViewEffects::GetPostProcessStrength();
		// Scenes without HUD (menu backgrounds, live freeze mode) show no screen fade and no cinematic bars.
		bool isFullScene = (renderMode == SceneRenderMode::Full);
		environment.ScreenFade = isFullScene ? ScreenFadeCurrent : 1.0f;
		environment.CinematicBarsHeight = isFullScene ? CinematicBarsHeight : 0.0f;
		environment.AntialiasingMode = (int)g_Configuration.AntialiasingMode;

		// Scale factors of the AMD FSR 1 quality modes.
		constexpr float RENDER_SCALES[(int)RenderScaleMode::Count] = { 1.0f, 1.0f / 1.3f, 1.0f / 1.5f, 1.0f / 1.7f, 0.5f };
		environment.RenderScale = RENDER_SCALES[std::clamp((int)g_Configuration.RenderScale, 0, (int)RenderScaleMode::Count - 1)];

		// Background video, shown by video animated sets and sprites while it plays.
		environment.VideoSprite = &_videoSprite;
		environment.WhiteSprite = &_whiteSprite;
		if (IsVideoSpriteActive())
		{
			auto videoSize = TEN::Video::g_VideoPlayer.GetFrameSize();
			environment.VideoFrame = (const unsigned char*)TEN::Video::g_VideoPlayer.GetFrameData();
			environment.VideoWidth = videoSize.x;
			environment.VideoHeight = videoSize.y;
		}

		// Stars, meteors and the sun sprite.
		_skySprites.clear();
		float starfieldAlphaScale = GetStarfieldAlphaScale();
		for (const auto& star : Weather.GetStars())
			_skySprites.push_back(GetStarSprite(star, view, starfieldAlphaScale));

		for (const auto& meteor : Weather.GetMeteors())
		{
			if (meteor.Active)
				_skySprites.push_back(GetMeteorSprite(meteor, view, starfieldAlphaScale));
		}

		if (GetSunSprite(view, _sunSprite))
			environment.SkySunSprite = &_sunSprite;

		// Sky draw records and uniforms prepared by PrepareSkyEffects.
		environment.SkySprites = &_skySprites;
		environment.CloudDraws = &_cloudDraws;
		environment.CloudNoise = Backend::CloudNoiseData{ _cloudNoiseTextures.Noise3DData.data(), _cloudNoiseTextures.Noise3DResolution, _cloudNoiseTextures.Worley2DData.data(), _cloudNoiseTextures.Worley2DResolution };

		environment.SkyEffects = _skyEffects;
		environment.GodRays = _godRayDraw;
		environment.HorizonLayers = _horizonLayers;
		environment.DustStorm = _dustStormDraw;
		if (_skyEffects.IsDomeDrawn || _skyEffects.IsSunMoonDiscDrawn || _skyEffects.IsAuroraDrawn)
		{
			environment.AtmosphericSkyUniforms = &_stAtmosphericSky;
			environment.AtmosphericSkyUniformsSize = (int)sizeof(_stAtmosphericSky);
		}

		// Depth of field, lens flares, debug primitives and shadows.
		auto dof = _dofOverride.value_or(TEN::Effects::ViewEffects::GetCurrentDOF());
		environment.DofMode = (int)dof.Mode;
		environment.DofDistance = dof.Distance;
		environment.DofRange = dof.Range;
		environment.DofStrength = dof.Strength;

		float cloudOcclusion = GetLensFlareCloudOcclusion();
		environment.LensFlareCount = std::min((int)view.LensFlaresToDraw.size(), Backend::LENS_FLARES_MAX);
		for (int i = 0; i < environment.LensFlareCount; i++)
		{
			environment.LensFlarePositions[i] = view.LensFlaresToDraw[i].Position;
			environment.LensFlareColors[i] = GetLensFlareColor(view.LensFlaresToDraw[i], cloudOcclusion);
		}
		environment.DebugLines = &_lines3DToDraw;
		environment.DebugTriangles = &_triangles3DToDraw;
		environment.PosedMeshes = &_posedMeshesToDraw;
		environment.ShadowLight = _shadowLight;
		environment.IsShadowMapEnabled = (g_Configuration.ShadowType != ShadowMode::None);
		environment.IsPlayerShadowOnly = (g_Configuration.ShadowType == ShadowMode::Player);
		environment.ShadowMapSize = g_Configuration.ShadowMapSize;
		environment.ShadowSphereCount = std::min((int)_blobShadowSpheres.size(), Backend::SHADOW_SPHERES_MAX);
		for (int i = 0; i < environment.ShadowSphereCount; i++)
			environment.ShadowSpheres[i] = Vector4(_blobShadowSpheres[i].Center.x, _blobShadowSpheres[i].Center.y, _blobShadowSpheres[i].Center.z, _blobShadowSpheres[i].Radius);

		Backend::g_SceneRenderer.RenderFrame(view, environment);
	}

	// Exclusive video playback: the current frame of the video handler over the whole screen.
	void Renderer::RenderVideoFrame(float aspect)
	{
		auto video = RendererImage{ Backend::OVERLAY_VIDEO_PATH, _videoSprite.Width, _videoSprite.Height };
		DrawFullScreenQuad(video, Vector3::One, true, aspect);

		ClearScene();

		_uiFrame.BackgroundFade = 0.0f;
		PresentFrame();
	}

	// Renders the game scene without presenting it (e.g. behind menus), optionally blurred with full-screen depth of field.
	void Renderer::DumpGameScene(SceneRenderMode renderMode, float blur)
	{
		if (blur > EPSILON)
			_dofOverride = DOFState{ DOFMode::Full, 0.0f, 0.0f, std::clamp(blur, 0.0f, 1.0f) };

		RenderScene(_gameCamera, renderMode);
		_dofOverride = std::nullopt;
	}

	// Collects the faces with sorted blend modes of rooms, moveables, effects, swarms, particle groups and statics.
	// Sprites with sorted blend modes were already added by SortAndPrepareSprites.
	void Renderer::CollectSortedFaces(RenderView& view)
	{
		// Collection order only matters for equal sort keys; back-to-front order is established later by SortTransparentFaces.
		CollectSortedRoomFaces(view);
		CollectSortedItemFaces(view);
		CollectSortedEffectFaces(view);
		CollectSortedScarabFaces(view);
		CollectSortedBatFaces(view);
		CollectSortedRatFaces(view);
		CollectSortedLocustFaces(view);
		CollectSortedPosedMeshFaces(view);
		CollectSortedFishFaces(view);
		CollectSortedParticleGroupFaces(view);
		CollectSortedStaticFaces(view);
	}

	void Renderer::CollectSortedItemFaces(RenderView& view)
	{
		for (auto room : view.RoomsToDraw)
		{
			for (auto itemToDraw : room->ItemsToDraw)
			{
				switch (itemToDraw->ObjectID)
				{
				case ID_LARA:
					CollectSortedPlayerFaces(view);
					continue;

				default:
					CollectSortedMoveableFaces(itemToDraw, view);
					continue;
				}
			}
		}
	}

	void Renderer::CollectSortedMoveableFaces(RendererItem* item, RenderView& view)
	{
		auto* nativeItem = &g_Level.Items[item->ItemNumber];
		auto& moveableObj = *_moveableObjects[item->ObjectID];

		auto skinMode = GetSkinningMode(moveableObj, item->SkinIndex);

		// The skin mesh is drawn with bind pose bones, the rigid meshes it hides are skipped.
		if (skinMode == SkinningMode::Full)
			CollectSortedMeshFaces(item, GetMesh(item->SkinIndex), RendererObjectType::Moveable, 0, true, view);

		for (int k = 0; k < item->MeshIndex.size(); k++)
		{
			if (!nativeItem->MeshBits.Test(k))
				continue;

			if (skinMode == SkinningMode::Full && g_Level.Meshes[nativeItem->Model.MeshIndex[k]].hidden)
				continue;

			CollectSortedMeshFaces(item, GetMesh(item->MeshIndex[k]), RendererObjectType::Moveable, k, false, view);
		}
	}

	void Renderer::CollectSortedStaticFaces(RenderView& view)
	{
		if (view.SortedStaticsToDraw.empty())
			return;

		// Statics are grouped by static ID; buckets become sorted when their blend mode or the static alpha requires it.
		for (auto it = view.SortedStaticsToDraw.begin(); it != view.SortedStaticsToDraw.end(); it++)
		{
			const auto& statics = it->second;

			auto* refStatic = statics[0];
			auto& refStaticObj = GetStaticRendererObject(refStatic->ObjectNumber);
			if (refStaticObj.ObjectMeshes.size() == 0)
				continue;

			auto* refMesh = refStaticObj.ObjectMeshes[0];

			for (int i = 0; i < statics.size(); i++)
			{
				for (int j = 0; j < refMesh->Buckets.size(); j++)
				{
					auto& bucket = refMesh->Buckets[j];

					if (bucket.NumVertices == 0)
						continue;

					auto blendMode = GetBlendModeFromAlpha(bucket.BlendMode, statics[i]->Color.w);

					if (IsSortedBlendMode(blendMode) || statics[i]->Color.w < ALPHA_BLEND_THRESHOLD)
					{
						auto object = RendererSortableObject{};
						object.ObjectType = RendererObjectType::Static;
						object.Bucket = &bucket;
						object.Static = statics[i];
						object.BlendMode = blendMode;
						object.LightMode = refMesh->LightMode;
						object.Room = &_rooms[statics[i]->RoomNumber];

						CollectSortedBucket(view, object, &statics[i]->World, view.Camera.WorldPosition);
					}
				}
			}
		}
	}

	void Renderer::CollectSortedRoomFaces(RenderView& view)
	{
		for (int i = (int)view.RoomsToDraw.size() - 1; i >= 0; i--)
		{
			auto* room = view.RoomsToDraw[i];

			for (int j = 0; j < room->Buckets.size(); j++)
			{
				auto& bucket = room->Buckets[j];

				if (IsSortedBlendMode(bucket.BlendMode))
				{
					auto object = RendererSortableObject{};
					object.ObjectType = RendererObjectType::Room;
					object.BlendMode = bucket.BlendMode;
					object.Bucket = &bucket;
					object.Room = room;

					CollectSortedBucket(view, object, nullptr, view.Camera.WorldPosition);
				}
			}
		}
	}

	// When the atmospheric sky dome is active, star and meteor visibility follows the day/night factor.
	float Renderer::GetStarfieldAlphaScale() const
	{
		constexpr auto SHORT_TO_RAD = PI_MUL_2 / 65536.0f;

		auto* levelPtr = g_GameFlow->GetLevel(CurrentLevel);
		if (!TEN::Sky::GetAtmosphericSkySettings().Enabled || !levelPtr->GetLensFlareEnabled())
			return 1.0f;

		float pitch = (float)levelPtr->GetLensFlarePitch() * SHORT_TO_RAD;
		return TEN::Sky::ComputeStarfieldVisibility(std::sin(pitch));
	}

	RendererSpriteToDraw Renderer::GetStarSprite(const StarParticle& star, const RenderView& renderView, float alphaScale)
	{
		constexpr auto STAR_SIZE = 2;

		auto sprite = RendererSpriteToDraw{};
		sprite.Sprite = &_sprites[Objects[ID_DEFAULT_SPRITES].meshIndex + SPR_LENS_FLARE_3];
		sprite.Type = SpriteType::Billboard;
		sprite.pos = renderView.Camera.WorldPosition + star.Direction * BLOCK(1);
		sprite.Rotation = 0.0f;
		sprite.Scale = 1.0f;
		sprite.Width = STAR_SIZE * star.Scale;
		sprite.Height = STAR_SIZE * star.Scale;

		// Underwater sky occlusion: stars below the water-line are fully hidden.
		// TEN Y-down: star.Direction.y < 0 means the star is above the horizon.
		float underwaterStarMask = 1.0f;
		if (TEN::Sky::GetUnderwaterSkySettings().Enabled && _stAtmosphericSky.UnderwaterSkyVisibility > 0.001f)
		{
			float upY = -star.Direction.y;
			float layerH = std::max(TEN::Sky::GetUnderwaterSkySettings().LayerHeight, 0.05f);
			float soft = std::max(TEN::Sky::GetUnderwaterSkySettings().HorizonSoftness, 0.005f);
			float t = std::clamp((upY - (layerH - soft)) / (2.0f * soft), 0.0f, 1.0f);
			float aboveFactor = t * t * (3.0f - 2.0f * t);
			underwaterStarMask = Lerp(1.0f, aboveFactor * 0.3f, _stAtmosphericSky.UnderwaterSkyVisibility);
		}

		sprite.color = Vector4(star.Color.x, star.Color.y, star.Color.z, star.Blinking * star.Extinction * alphaScale * underwaterStarMask);
		sprite.c1 = sprite.c2 = sprite.c3 = sprite.c4 = sprite.color;
		return sprite;
	}

	RendererSpriteToDraw Renderer::GetMeteorSprite(const MeteorParticle& meteor, const RenderView& renderView, float alphaScale)
	{
		auto sprite = RendererSpriteToDraw{};
		sprite.Sprite = &_sprites[Objects[ID_DEFAULT_SPRITES].meshIndex + SPR_LENS_FLARE_3];
		sprite.Type = SpriteType::CustomBillboard;
		sprite.pos = renderView.Camera.WorldPosition + Vector3::Lerp(meteor.PrevPosition, meteor.Position, g_FrameClock.GetInterpolationFactor());
		sprite.Rotation = 0.0f;
		sprite.Scale = 1.0f;
		sprite.Width = 2.0f;
		sprite.Height = 192.0f;
		sprite.ConstrainAxis = meteor.Direction;
		sprite.color = Vector4(meteor.Color.x, meteor.Color.y, meteor.Color.z, Lerp(meteor.PrevFade, meteor.Fade, g_FrameClock.GetInterpolationFactor()) * alphaScale);
		sprite.c1 = sprite.c2 = sprite.c3 = sprite.c4 = sprite.color;
		return sprite;
	}

	// Sun sprite of the global lens flare, drawn when the atmospheric sky dome (which has its own sun) is off.
	bool Renderer::GetSunSprite(const RenderView& renderView, RendererSpriteToDraw& sprite)
	{
		constexpr auto SUN_SIZE = 64;

		if (renderView.LensFlaresToDraw.empty() || !renderView.LensFlaresToDraw[0].IsGlobal || TEN::Sky::GetAtmosphericSkySettings().Enabled)
			return false;

		const auto& lensFlare = renderView.LensFlaresToDraw[0];

		// Attenuate sun sprite by volumetric cloud transmittance, as the lens flare halo.
		float sunCloudOcclusion = GetLensFlareCloudOcclusion();
		auto sunColor = Color(lensFlare.Color.x * sunCloudOcclusion, lensFlare.Color.y * sunCloudOcclusion, lensFlare.Color.z * sunCloudOcclusion, lensFlare.Color.w);

		// Scale sun sprite larger near horizon. TombEngine uses Y-down: Direction.y is -1 at zenith, ~0 at horizon.
		float sunElevation = -lensFlare.Direction.y;
		float sunSizeScale = 1.0f + (1.0f - std::clamp(sunElevation, 0.0f, 1.0f)) * 0.8f;

		// Fade the sun sprite below the horizon: full at elevation 0, gone by about -7 degrees.
		float sunHorizonFade = std::clamp(1.0f + sunElevation * 8.0f, 0.0f, 1.0f);
		sunHorizonFade = sunHorizonFade * sunHorizonFade * (3.0f - 2.0f * sunHorizonFade);
		sunColor = Color(sunColor.x * sunHorizonFade, sunColor.y * sunHorizonFade, sunColor.z * sunHorizonFade, sunColor.w);

		sprite = RendererSpriteToDraw{};
		sprite.Sprite = &_sprites[Objects[ID_DEFAULT_SPRITES].meshIndex + lensFlare.SpriteID];
		sprite.Type = SpriteType::Billboard;
		sprite.pos = renderView.Camera.WorldPosition + lensFlare.Direction * BLOCK(1);
		sprite.Rotation = 0.0f;
		sprite.Scale = 1.0f;
		sprite.Width = SUN_SIZE * sunSizeScale;
		sprite.Height = SUN_SIZE * sunSizeScale;
		sprite.color = sunColor;
		sprite.c1 = sprite.c2 = sprite.c3 = sprite.c4 = sprite.color;
		return true;
	}

	// Entry point of a game frame: interpolates the camera, renders the scene, records the ImGui debug overlay and
	// presents the frame.
	void Renderer::Render(float interpFactor)
	{
		auto renderStartTime = std::chrono::steady_clock::now();

		bool captureScreenshots = TEN::Benchmark::ConsumeBenchmarkScreenshotRequest(GlobalCounter);
		if (captureScreenshots && Backend::g_SceneRenderer.IsActive())
			Backend::g_SceneRenderer.RequestScreenshot(g_GameFlow->GetGameDir() + "Logs/" + TEN::Benchmark::GetBenchmarkScreenshotName());

		// Screenshots show the game frame itself: the interpolation between game frames depends on the frame pacing of the run.
		if (captureScreenshots || g_IsFixedStep)
			interpFactor = 1.0f;

		InterpolateCamera(interpFactor);

		RenderScene(_gameCamera);

		auto presentStartTime = std::chrono::steady_clock::now();
		PresentFrame();

		RecordBenchmarkFrame(renderStartTime, presentStartTime);
	}

	// Extends the last layer of the scene renderer 2D layer when the element follows it, or starts a new layer.
	void Renderer::AddUiLayer(Backend::OverlayLayerType type, int first)
	{
		auto& layers = _uiFrame.Layers;
		if (!layers.empty() && layers.back().Type == type && layers.back().First + layers.back().Count == first && type != Backend::OverlayLayerType::ScreenOverlays)
		{
			layers.back().Count++;
			return;
		}

		layers.push_back(Backend::OverlayLayer{ type, first, 1 });
	}

	// Adds an image file to the 2D layer; images without a file path are skipped.
	void Renderer::AddUiImage(const std::string& path, const Vector2& min, const Vector2& max, const Vector2& uvMin, const Vector2& uvMax, const Vector4& color, BlendMode blendMode)
	{
		if (path.empty())
			return;

		_uiFrame.Images.push_back(Backend::OverlayImage{ path, min, max, uvMin, uvMax, color, blendMode });
		AddUiLayer(Backend::OverlayLayerType::Images, (int)_uiFrame.Images.size() - 1);
	}

	// Starts a 3D object of the 2D layer (inventory and HUD objects); its meshes follow with AddUiObjectMesh.
	void Renderer::BeginUiObject(const Matrix& viewProjection, const Vector4& color, const Vector4& ambientLight, unsigned int frame, float interpolatedFrame, bool isAlphaTested)
	{
		if (!Backend::g_SceneRenderer.IsActive())
			return;

		// HUD objects are drawn after the post-process, so they take the screen fade of the scene here.
		auto fadedColor = Vector4(color.x * _uiObjectFade, color.y * _uiObjectFade, color.z * _uiObjectFade, color.w);
		auto object = Backend::OverlayObject{ viewProjection, fadedColor, ambientLight, frame, interpolatedFrame, isAlphaTested, (int)_uiFrame.ObjectMeshes.size(), 0 };
		_uiFrame.Objects.push_back(object);
		AddUiLayer(Backend::OverlayLayerType::Objects, (int)_uiFrame.Objects.size() - 1);
	}

	// Adds a mesh to the last 2D layer object, with optional bone matrices for skinned meshes.
	void Renderer::AddUiObjectMesh(const RendererMesh* mesh, const Matrix& world, const Matrix* bones, int boneCount)
	{
		if (!Backend::g_SceneRenderer.IsActive() || _uiFrame.Objects.empty())
			return;

		int firstBone = (int)_uiFrame.ObjectBones.size();
		if (bones != nullptr)
			_uiFrame.ObjectBones.insert(_uiFrame.ObjectBones.end(), bones, bones + boneCount);

		_uiFrame.ObjectMeshes.push_back(Backend::OverlayObjectMesh{ mesh, world, firstBone, (bones != nullptr) ? boneCount : 0 });
		_uiFrame.Objects.back().MeshCount++;
	}

	// ImGui debug overlay, shown in debug mode with the performance panel or a debug page. Recorded once per present, so it
	// stays visible in menus, freeze mode and loading screens, and is drawn on top of the 2D layer.
	void Renderer::RecordDebugOverlay()
	{
		ImGuiSetOverlayVisible(IsDebugOverlayVisible());
		ImGuiNewFrame();
		if (ImGuiIsOverlayVisible())
			DrawDebugOverlay(_gameCamera);

		ImGuiRenderFrame();
		_uiFrame.DebugDrawData = ImGuiGetDrawData();
	}

	// Every present goes through here: the scene renderer composes its frame from the recorded 2D layer.
	void Renderer::PresentFrame()
	{
		g_FrameClock.RecordPresent();
		RecordDebugOverlay();

		if (Backend::g_SceneRenderer.IsActive())
		{
			auto screenResolution = GetScreenResolution();
			_uiFrame.ScreenWidth = screenResolution.x;
			_uiFrame.ScreenHeight = screenResolution.y;
			_uiFrame.Gamma = g_Configuration.Gamma;
			_uiFrame.AntialiasingMode = (int)g_Configuration.AntialiasingMode;
			if (IsVideoSpriteActive())
			{
				auto videoSize = TEN::Video::g_VideoPlayer.GetFrameSize();
				_uiFrame.VideoFrame = (const unsigned char*)TEN::Video::g_VideoPlayer.GetFrameData();
				_uiFrame.VideoWidth = videoSize.x;
				_uiFrame.VideoHeight = videoSize.y;
			}

			Backend::g_SceneRenderer.FinishFrame(_uiFrame);
		}

		ClearUiFrame();
		PaceFrame();
	}

	// Drops the recorded 2D layer. Vectors keep their capacity across frames.
	void Renderer::ClearUiFrame()
	{
		_uiFrame.BackgroundFade = 1.0f;
		_uiFrame.Texts.clear();
		_uiFrame.Bars.clear();
		_uiFrame.Sprites.clear();
		_uiFrame.Images.clear();
		_uiFrame.Layers.clear();
		_uiFrame.Objects.clear();
		_uiFrame.ObjectMeshes.clear();
		_uiFrame.ObjectBones.clear();
		_uiFrame.VideoFrame = nullptr;
		_uiFrame.IsMenu = false;
		_uiFrame.DebugDrawData = nullptr;
		_uiFrame.FlashColor = Vector3::Zero;
		_uiFrame.OpticSprite = nullptr;
		_uiFrame.IsLaserSight = false;
	}

	// Collects the buckets of an item mesh that are sorted, either by blend mode or because of the item alpha.
	void Renderer::CollectSortedMeshFaces(RendererItem* itemToDraw, RendererMesh* mesh, RendererObjectType type, int boneIndex, bool skinned, RenderView& view)
	{
		auto world = itemToDraw->InterpolatedAnimationTransforms[boneIndex] * itemToDraw->InterpolatedWorld;
		const auto& cameraPosition = view.Camera.WorldPosition;

		for (auto& bucket : mesh->Buckets)
		{
			if (bucket.NumVertices == 0)
				continue;

			auto blendMode = GetBlendModeFromAlpha(bucket.BlendMode, itemToDraw->Color.w);
			if (!IsSortedBlendMode(blendMode))
				continue;

			auto object = RendererSortableObject{};
			object.ObjectType = type;
			object.Skinned = skinned;
			object.BlendMode = blendMode;
			object.Bucket = &bucket;
			object.Item = itemToDraw;
			object.LightMode = mesh->LightMode;

			CollectSortedBucket(view, object, &world, cameraPosition);
		}
	}

	// Blends the rendered camera between the previous and current game camera for high framerate.
	void Renderer::InterpolateCamera(float interpFactor)
	{
		g_FrameClock.SetInterpolationFactor(interpFactor);

		// Interpolation is skipped when disabled for the tick (camera cuts), to avoid sweeping between unrelated positions,
		// and after the scene behind a menu was rebuilt from the current camera.
		auto projection = _currentGameCamera.Camera.GetProjection();
		if (!Camera.DisableInterpolation && !_isCameraInterpolationSuspended)
			projection = TEN::CameraView::InterpolateCameraProjection(_oldGameCamera.Camera.GetProjection(), projection, interpFactor);

		_gameCamera.Camera = RenderViewCamera(projection);
	}
}
