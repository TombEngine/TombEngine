#include "framework.h"
#include "Renderer/Renderer.h"

#include "Game/Animation/Animation.h"
#include "Game/camera.h"
#include "Game/collision/sphere.h"
#include "Game/control/control.h"
#include "Game/itemdata/creature_info.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Setup.h"
#include "Math/Math.h"
#include "Renderer/Backend/SceneRenderer.h"
#include "Renderer/Scene/RenderView.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Specific/clock.h"
#include "Specific/configuration.h"
#include "Specific/EngineMain.h"
#include "Specific/level.h"
#include "Specific/trutils.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Sphere;
using namespace TEN::Math;

// Animation and query helpers: bone matrices of menu objects, skeleton bind poses, camera matrices, room flips, mesh
// spheres, frame rate and pacing, screen projection and display item bounds.

namespace TEN::Renderer
{
	// Walks the bone tree and computes the transforms of the bones of a renderer object selected by mask from an animation
	// frame, optionally blended with the previous animation. Used for objects of the menus; items are posed by the game.
	void Renderer::UpdateAnimation(RendererObject& rendererObject, const FrameData& frame, int mask, bool useObjectWorldRotation,
								   const MoveableAnimBlendData* blend, const RootMotionData* rootMotionOffset, const FrameData* interpolateWith, float interpolationAlpha)
	{
		// Bones are pushed after their parent on the stack, so a parent transform is always computed before its children.
		auto bones = std::array<RendererBone*, BONE_COUNT_MAX>{};
		int nextBoneID = 0;
		bones[nextBoneID++] = rendererObject.Skeleton;

		auto* transforms = rendererObject.AnimationTransforms.data();
		float blendAlpha = (blend != nullptr) ? blend->GetAlpha() : 0.0f;

		while (nextBoneID != 0)
		{
			auto* bone = bones[--nextBoneID];

			// Bone is nullptr; return early. NOTE: Avoids inventory crash.
			if (bone == nullptr)
				return;

			// Bad data; return early.
			if (frame.BoneOrientations.size() <= bone->Index ||
				(interpolateWith != nullptr && interpolateWith->BoneOrientations.size() <= bone->Index))
			{
				TENLog(
					"Attempted to animate object with ID " + GetObjectName((GAME_OBJECT_ID)rendererObject.Id) +
					" using incorrect animation data. Bad animations set for slot?",
					LogLevel::Error);

				return;
			}

			// Bones outside the mask keep their previous transform, but their children are still visited.
			bool animateBone = (mask >> bone->Index) & 1;
			if (animateBone)
			{
				auto rootPos = frame.RootPosition;
				auto boneOrient = frame.BoneOrientations[bone->Index];

				// Interpolate with another frame.
				if (interpolateWith != nullptr)
				{
					rootPos = Vector3::Lerp(rootPos, interpolateWith->RootPosition, interpolationAlpha);
					boneOrient = Quaternion::Slerp(boneOrient, interpolateWith->BoneOrientations[bone->Index], interpolationAlpha);
				}

				auto rotMatrix = Matrix::CreateFromQuaternion(boneOrient);

				// TODO: Address root motion rotation blending if any issues come up later. -- Sezz 2026.04.30

				// Apply blending.
				if (blend != nullptr)
				{
					auto offset = (rootMotionOffset != nullptr) ? rootMotionOffset->Translation : Vector3::Zero;
					rootPos = Vector3::Lerp(blend->RootPosition - offset, rootPos, blendAlpha);

					auto quat = Quaternion::Slerp(blend->BoneOrientations[bone->Index], Quaternion::CreateFromRotationMatrix(rotMatrix), blendAlpha);
					rotMatrix = Matrix::CreateFromQuaternion(quat);
				}

				auto translationMatrix = (bone == rendererObject.Skeleton) ? Matrix::CreateTranslation(rootPos) : Matrix::Identity;
				auto extraRotMatrix = Matrix::CreateFromQuaternion(bone->ExtraRotation);

				if (useObjectWorldRotation)
				{
					auto scale = Vector3::Zero;
					auto invQuat = Quaternion::Identity;
					auto translation = Vector3::Zero;
					transforms[bone->Parent->Index].Invert().Decompose(scale, invQuat, translation);

					rotMatrix = (rotMatrix * extraRotMatrix) * Matrix::CreateFromQuaternion(invQuat);
				}
				else
				{
					rotMatrix = extraRotMatrix * rotMatrix;
				}

				transforms[bone->Index] = rotMatrix * ((bone == rendererObject.Skeleton) ? translationMatrix : bone->Transform);
				if (bone != rendererObject.Skeleton)
					transforms[bone->Index] *= transforms[bone->Parent->Index];
			}

			for (auto*& child : bone->Children)
				bones[nextBoneID++] = child;
		}
	}

	// Computes the global bind pose of every bone and its inverse, used for skinning.
	void Renderer::BuildHierarchyRecursive(RendererObject* obj, RendererBone* node, RendererBone* parentNode)
	{
		node->GlobalTransform = node->Transform * parentNode->GlobalTransform;
		obj->BindPoseTransforms[node->Index] = node->GlobalTransform.Invert();
		obj->Skeleton->GlobalTranslation = Vector3::Zero;
		node->GlobalTranslation = node->Translation + parentNode->GlobalTranslation;

		for (auto* childNode : node->Children)
			BuildHierarchyRecursive(obj, childNode, node);
	}

	// Entry point of the bind pose computation: seeds the skeleton root and walks its children.
	void Renderer::BuildHierarchy(RendererObject* obj)
	{
		obj->Skeleton->GlobalTransform = obj->Skeleton->Transform;
		obj->BindPoseTransforms[obj->Skeleton->Index] = obj->Skeleton->GlobalTransform.Invert();
		obj->Skeleton->GlobalTranslation = Vector3::Zero;

		for (auto* childNode : obj->Skeleton->Children)
			BuildHierarchyRecursive(obj, childNode, obj->Skeleton);
	}

	// Rebuilds the current game camera from the game camera state; a too short far view falls back to the default.
	void Renderer::UpdateCameraMatrices(CAMERA_INFO* cam, float farView)
	{
		if (farView < TEN::CameraView::CAMERA_FAR_VIEW_MIN)
			farView = TEN::CameraView::CAMERA_FAR_VIEW_DEFAULT;

		_currentGameCamera = RenderView(cam, cam->Roll, cam->Fov, TEN::CameraView::CAMERA_NEAR_PLANE, farView, g_Configuration.ScreenWidth, g_Configuration.ScreenHeight);
		_gameCamera = RenderView(cam, cam->Roll, cam->Fov, TEN::CameraView::CAMERA_NEAR_PLANE, farView, g_Configuration.ScreenWidth, g_Configuration.ScreenHeight);
	}

	// Swaps the renderer data of two rooms for a flip map and invalidates cached static data.
	void Renderer::FlipRooms(short roomNumber1, short roomNumber2)
	{
		std::swap(_rooms[roomNumber1], _rooms[roomNumber2]);

		UpdateRoomCrossReferences(roomNumber1);
		UpdateRoomCrossReferences(roomNumber2);

		_invalidateCache = true;
	}

	// The room data moves to another slot on a flip, so the room numbers cached by the statics it owns must follow it.
	void Renderer::UpdateRoomCrossReferences(short roomNumber)
	{
		auto& room = _rooms[roomNumber];
		room.RoomNumber = roomNumber;

		for (auto& staticObj : room.Statics)
			staticObj.RoomNumber = roomNumber;
	}

	// The player object resolves to the player skin when present.
	RendererObject& Renderer::GetRendererObject(GAME_OBJECT_ID id)
	{
		if (id == GAME_OBJECT_ID::ID_LARA || id == GAME_OBJECT_ID::ID_LARA_SKIN)
		{
			if (_moveableObjects[GAME_OBJECT_ID::ID_LARA_SKIN].has_value())
				return _moveableObjects[GAME_OBJECT_ID::ID_LARA_SKIN].value();

			return _moveableObjects[GAME_OBJECT_ID::ID_LARA].value();
		}

		return _moveableObjects[id].value();
	}

	// World matrix of an item (scale, rotation, translation) corrected by the root motion of its animation.
	Matrix Renderer::GetWorldMatrixForMoveable(const ItemInfo& item, Matrix* rotationMatrix, Matrix* translationMatrix) const
	{
		auto orient = item.Pose.Orientation;
		auto pos = item.Pose.Position.ToVector3();

		// Apply root motion counteraction only for animated objects. Virtual objects without
		// animations (e.g. ID_BODY_PART) would otherwise fetch a fallback animation and have their
		// world matrix polluted by bogus root motion, making them spin erratically.
		const auto& animObject = Objects[item.Animation.AnimObjectID];
		if (!animObject.Animations.empty())
		{
			const auto& anim = GetAnimData(item);
			auto rootMotionCounteract = anim.GetRootMotionCounteraction(item.Animation.FrameNumber);

			orient += rootMotionCounteract.Rotation;
			pos += Vector3::Transform(rootMotionCounteract.Translation, orient.ToRotationMatrix());
		}

		auto rotMatrix = orient.ToRotationMatrix();
		auto transMatrix = Matrix::CreateTranslation(pos);

		if (rotationMatrix != nullptr)
			*rotationMatrix = rotMatrix;

		if (translationMatrix != nullptr)
			*translationMatrix = transMatrix;

		return Matrix::CreateScale(item.Pose.Scale) * rotMatrix * transMatrix;
	}

	// Mesh by index in the global level mesh array.
	RendererMesh* Renderer::GetMesh(int meshIndex)
	{
		return _meshes[meshIndex];
	}

	// Allocating convenience overload of the sphere query below.
	std::vector<BoundingSphere> Renderer::GetSpheres(int itemNumber)
	{
		BoundingSphere spheres[BONE_COUNT_MAX];
		int count = GetSpheres(itemNumber, spheres, BONE_COUNT_MAX);
		return std::vector<BoundingSphere>(spheres, spheres + count);
	}

	// Writes up to maxCount mesh spheres of an item at its current pose without allocating, and returns their count.
	int Renderer::GetSpheres(int itemNumber, BoundingSphere* spheres, int maxCount)
	{
		// Uses the transforms already stored in the renderer item slot, which is refreshed by FetchItemPose.
		auto& itemToDraw = _items[itemNumber];
		itemToDraw.ItemNumber = itemNumber;

		const auto* nativeItem = &g_Level.Items[itemNumber];
		const auto& moveable = GetRendererObject(nativeItem->ObjectNumber);
		auto worldMatrix = GetWorldMatrixForMoveable(*nativeItem);

		// Virtual objects (e.g. ID_BODY_PART) have no object meshes; each instance borrows its
		// mesh per-instance, so derive the bounding spheres from the item's own mesh list.
		bool isVirtual = moveable.ObjectMeshes.empty();
		int meshCount = std::min(isVirtual ? (int)itemToDraw.MeshIndex.size() : (int)moveable.ObjectMeshes.size(), maxCount);
		for (int i = 0; i < meshCount; i++)
		{
			const auto& mesh = isVirtual ? *GetMesh(itemToDraw.MeshIndex[i]) : *moveable.ObjectMeshes[i];

			const auto& animationTransform = itemToDraw.AnimationTransforms[i];
			auto pos = Vector3::Transform(mesh.Sphere.Center, animationTransform * worldMatrix);
			spheres[i] = BoundingSphere(pos, mesh.Sphere.Radius);
		}

		return meshCount;
	}

	// Full skinning when enabled and a skin mesh exists; otherwise classic skinning for the player and rigid meshes
	// for other moveables.
	SkinningMode Renderer::GetSkinningMode(const RendererObject& obj, int skinIndex)
	{
		if (g_GameFlow->GetSettings()->Graphics.Skinning && skinIndex != NO_VALUE)
			return SkinningMode::Full;

		if (obj.Id == GAME_OBJECT_ID::ID_LARA || obj.Id == GAME_OBJECT_ID::ID_LARA_SKIN)
			return SkinningMode::Classic;

		return SkinningMode::None;
	}

	// Vulkan presents the latest frame on the window thread at vertical sync, so the game thread is not paced by it. Without
	// pacing it draws frames faster than the display shows them, and the shown frames are sampled at uneven times, which
	// makes continuous motion stutter. The game thread therefore starts frames one refresh interval apart.
	void Renderer::PaceFrame()
	{
		if (!g_Configuration.EnableHighFramerate || !Backend::g_SceneRenderer.IsPresentedOnWindowThread() || !Backend::g_SceneRenderer.IsVsyncEnabled())
			return;

		auto interval = (unsigned long long)(1000000000.0 / g_FrameClock.GetScreenRefreshRate());
		auto deadline = _framePaceTime + interval;
		auto now = SDL_GetTicksNS();

		// Late frames restart the cadence, so a slow frame is not followed by a burst of unpaced ones.
		if (now >= deadline)
		{
			_framePaceTime = now;
			return;
		}

		SDL_DelayPrecise(deadline - now);
		_framePaceTime = deadline;
	}

	Vector2i Renderer::GetScreenResolution() const
	{
		return GetConfiguredScreenResolution();
	}

	// A room is reflected when it holds a mirror of the view and the camera or the player is in it.
	bool Renderer::IsRoomReflected(RenderView& renderView, int roomNumber)
	{
		for (const auto& mirror : renderView.Mirrors)
		{
			// TODO: Avoid LaraItem global.
			if (roomNumber == mirror.RoomNumber && (Camera.pos.RoomNumber == mirror.RoomNumber || LaraItem->RoomNumber == mirror.RoomNumber))
				return true;
		}

		return false;
	}

	// The scene renderer saves the image when its next frame reaches the readback.
	void Renderer::RequestScreenshot(const std::string& path)
	{
		Backend::g_SceneRenderer.RequestScreenshot(path);
	}
}
