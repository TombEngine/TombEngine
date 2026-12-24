#include "framework.h"
#include "Game/Hud/DrawItems/DisplayItem.h"

#include "Game/Animation/Animation.h"
#include "Game/Animation/Skeleton.h"
#include "Game/Hud/DrawItems/DrawItems.h"
#include "Game/items.h"
#include "Game/Setup.h"
#include "Math/Math.h"
#include "Objects/game_object_ids.h"
#include "Specific/clock.h"
#include "Specific/configuration.h"
#include "Specific/level.h"
#include "Specific/Structures/BitField.h"

using namespace TEN::Animation;
using namespace TEN::Math;

namespace TEN::Hud
{
	DisplayItem::DisplayItem(unsigned int id, GAME_OBJECT_ID objectID, const Vector3& pos, const EulerAngles& orient, const Vector3& scale)
	{
		_id = id;
		_objectID = objectID;
		_position = pos;
		_orientation = orient;
		_scale = scale;
		_prevPosition = pos;
		_prevOrientation = orient;
		_prevScale = scale;
	}

	unsigned int DisplayItem::GetID() const
	{
		return _id;
	}

	GAME_OBJECT_ID DisplayItem::GetObjectID() const
	{
		return _objectID;
	}

	const Vector3& DisplayItem::GetPosition() const
	{
		return _position;
	}

	// Mesh transforms relative to the display item: posed from its animation frame and mesh rotations, or, for objects
	// without animations, the inverse bind pose the renderer draws them with.
	static void GetDisplayItemMeshTransforms(const DisplayItem& item, float alpha, SkeletonPose& pose)
	{
		auto objectID = item.GetObjectID();
		const auto& object = Objects[objectID];
		const auto& skeleton = GetSkeleton(objectID);
		int boneCount = std::min((int)skeleton.size(), BONE_COUNT_MAX);

		if (object.Animations.empty())
		{
			auto globalOffsets = std::array<Vector3, BONE_COUNT_MAX>{};
			for (int i = 0; i < boneCount; i++)
			{
				const auto& bone = skeleton[i];
				globalOffsets[i] = (bone.Parent == NO_VALUE) ? bone.Offset : (globalOffsets[bone.Parent] + bone.Offset);
				pose.Transforms[i] = Matrix::CreateTranslation(-globalOffsets[i]);
			}

			return;
		}

		auto extraRotations = BoneRotations{};
		for (int i = 0; i < boneCount; i++)
			extraRotations[i] = item.GetInterpolatedMeshRotation(i, alpha).ToQuaternion();

		const auto& frame = GetFrame(objectID, item.GetAnimNumber(), item.GetFrameNumber());
		PoseBones(objectID, frame, (int)ALL_JOINT_BITS, extraRotations, pose);
	}

	// Projects a point with the display item camera to screen pixels. Points behind the camera are pushed off screen along
	// their direction, and the others are clamped to an extended screen area for a better size estimate.
	static Vector2 ProjectDisplayItemPoint(const Vector3& pos, const Matrix& viewProj, const Vector3& cameraPos,
										   const Vector3& cameraRight, const Vector3& cameraUp, const Vector2& screenSize)
	{
		constexpr auto NDC_LIMIT = 3.0f;

		auto clipPos = Vector4::Transform(Vector4(pos.x, pos.y, pos.z, 1.0f), viewProj);
		if (clipPos.w <= 0.01f)
		{
			auto dir = pos - cameraPos;
			dir.Normalize();

			return Vector2(
				(dir.Dot(cameraRight) * screenSize.x * 2.0f) + (screenSize.x * 0.5f),
				(-dir.Dot(cameraUp) * screenSize.y * 2.0f) + (screenSize.y * 0.5f));
		}

		float ndcX = std::clamp(clipPos.x / clipPos.w, -NDC_LIMIT, NDC_LIMIT);
		float ndcY = std::clamp(clipPos.y / clipPos.w, -NDC_LIMIT, NDC_LIMIT);
		return Vector2((ndcX + 1.0f) * screenSize.x * 0.5f, (1.0f - ndcY) * screenSize.y * 0.5f);
	}

	// Approximate screen center and size of the display item, from its largest visible mesh sphere projected with the
	// display item camera.
	std::optional<std::pair<Vector2, Vector2>> DisplayItem::GetBounds() const
	{
		constexpr auto RADIUS_DEFAULT = 10.0f;

		const auto& object = Objects[_objectID];
		if (!object.loaded || object.nmeshes <= 0)
			return std::nullopt;

		float alpha = g_FrameClock.GetInterpolationFactor(true);

		auto pose = SkeletonPose{};
		GetDisplayItemMeshTransforms(*this, alpha, pose);

		auto pos = GetInterpolatedPosition(alpha);
		auto orient = GetInterpolatedOrientation(alpha);
		float scale = GetInterpolatedScale(alpha).x;
		auto worldMatrix = Matrix::CreateScale(scale) * orient.ToRotationMatrix() * Matrix::CreateTranslation(pos);

		// Find largest visible mesh sphere.
		float radiusMax = 0.0f;
		auto worldCenter = pos;
		int meshCount = std::min(object.nmeshes, BONE_COUNT_MAX);
		for (int i = 0; i < meshCount; i++)
		{
			if (GetMeshBits() && !GetMeshVisible(i))
				continue;

			const auto& sphere = g_Level.Meshes[object.meshIndex + i].sphere;
			float radius = sphere.Radius * scale;
			if (radius > radiusMax)
			{
				radiusMax = radius;
				worldCenter = Vector3::Transform(sphere.Center, pose.Transforms[i] * worldMatrix);
			}
		}

		if (radiusMax <= 0.0f)
			radiusMax = RADIUS_DEFAULT;

		// Display item camera, as the renderer draws it.
		auto screenSize = GetConfiguredScreenResolution().ToVector2();
		float aspectRatio = screenSize.x / screenSize.y;
		float fov = g_DrawItems.GetInterpolatedFov(alpha);
		auto cameraPos = g_DrawItems.GetInterpolatedCameraPosition(alpha);
		auto cameraTarget = g_DrawItems.GetInterpolatedCameraTargetPosition(alpha);

		auto viewMatrix = Matrix::CreateLookAt(cameraPos, cameraTarget, Vector3::Down);
		auto projMatrix = Matrix::CreatePerspectiveFieldOfView(fov, aspectRatio, DISPLAY_ITEM_NEAR_PLANE, DISPLAY_ITEM_FAR_PLANE);
		auto viewProj = viewMatrix * projMatrix;

		auto cameraForward = cameraTarget - cameraPos;
		cameraForward.Normalize();
		auto cameraRight = cameraForward.Cross(Vector3::Down);
		cameraRight.Normalize();
		auto cameraUp = cameraRight.Cross(cameraForward);
		cameraUp.Normalize();

		// Half extents from the sphere edges along the camera axes.
		auto project = [&](const Vector3& point) { return ProjectDisplayItemPoint(point, viewProj, cameraPos, cameraRight, cameraUp, screenSize); };
		auto center = project(worldCenter);
		auto right = project(worldCenter + (cameraRight * radiusMax));
		auto left = project(worldCenter - (cameraRight * radiusMax));
		auto up = project(worldCenter + (cameraUp * radiusMax));
		auto down = project(worldCenter - (cameraUp * radiusMax));

		float halfWidth = std::max(std::abs(right.x - center.x), std::abs(left.x - center.x));
		float halfHeight = std::max(std::abs(up.y - center.y), std::abs(down.y - center.y));

		// Keep at least the size expected from the angular size of the sphere.
		float dist = (worldCenter - cameraPos).Length();
		float angularSize = 2.0f * atan(radiusMax / std::max(dist, 1.0f));
		float expectedHeight = (angularSize / fov) * screenSize.y;
		float expectedWidth = expectedHeight * aspectRatio;

		halfWidth = std::max({ halfWidth, expectedWidth * 0.5f, 1.0f });
		halfHeight = std::max({ halfHeight, expectedHeight * 0.5f, 1.0f });

		return std::make_pair(center, Vector2(halfWidth * 2.0f, halfHeight * 2.0f));
	}

	const EulerAngles& DisplayItem::GetRotation() const
	{
		return _orientation;
	}

	const Vector3& DisplayItem::GetScale() const
	{
		return _scale;
	}

	const Color& DisplayItem::GetColor() const
	{
		return _color;
	}

	const EulerAngles& DisplayItem::GetMeshOrientation(int meshIndex) const
	{
		auto it = _meshOrientations.find(meshIndex);
		if (it != _meshOrientations.end())
		{
			return it->second;
		}
		else
		{
			return EulerAngles::Identity;
		}
	}

	int DisplayItem::GetMeshBits() const
	{
		return _meshBits.ToPackedBits();
	}

	int DisplayItem::GetAnimNumber() const
	{
		return _animNumber;
	}

	int DisplayItem::GetFrameNumber() const
	{
		return _frameNumber;
	}

	int DisplayItem::GetEndFrameNumber() const
	{
		const auto& anim = GetAnimData(_objectID, _animNumber);
		return (anim.EndFrameNumber);
	}

	int DisplayItem::GetPrevAnimNumber() const
	{
		return _prevAnimNumber;
	}

	int DisplayItem::GetPrevFrameNumber() const
	{
		return _prevFrameNumber;
	}

	Vector3 DisplayItem::GetInterpolatedPosition(float alpha) const
	{
		return Vector3::Lerp(_prevPosition, _position, alpha);
	}

	EulerAngles DisplayItem::GetInterpolatedOrientation(float alpha) const
	{
		return EulerAngles::Lerp(_prevOrientation, _orientation, alpha);
	}

	Vector3 DisplayItem::GetInterpolatedScale(float alpha) const
	{
		return Vector3::Lerp(_prevScale, _scale, alpha);
	}

	Color DisplayItem::GetInterpolatedColor(float alpha) const
	{
		return Color::Lerp(_prevColor, _color, alpha);
	}

	EulerAngles DisplayItem::GetInterpolatedMeshRotation(int meshIndex, float alpha) const
	{
		auto it = _meshOrientations.find(meshIndex);
		auto prevIt = _prevMeshOrientations.find(meshIndex);

		// If only current orientation exists or no interpolation available, return it.
		if (it == _meshOrientations.end())
			return EulerAngles::Identity;
		if (prevIt == _prevMeshOrientations.end())
			return it->second;

		return EulerAngles::Lerp(prevIt->second, it->second, alpha);
	}

	void DisplayItem::SetObjectID(GAME_OBJECT_ID objectID)
	{
		_objectID = objectID;

		// Reset animation state for the new object.
		_animNumber = 0;
		_frameNumber = 0;
	}

	void DisplayItem::SetPosition(const Vector3& pos, bool disableInterpolation)
	{
		constexpr auto DELTA_TOLERANCE = 1000.0f;

		if (!_wasInterpolated || disableInterpolation || Vector3::Distance(pos, _position) > DELTA_TOLERANCE)
			_prevPosition = pos;

		_position = pos;
	}

	void DisplayItem::SetOrientation(const EulerAngles& orient, bool disableInterpolation)
	{
		constexpr auto DELTA_TOLERANCE = ANGLE(90);

		if (!_wasInterpolated || disableInterpolation || !EulerAngles::Compare(orient, _orientation, DELTA_TOLERANCE))
			_prevOrientation = orient;

		_orientation = orient;
	}

	void DisplayItem::SetScale(const Vector3& scale, bool disableInterpolation)
	{
		if (!_wasInterpolated || disableInterpolation)
			_prevScale = scale;

		_scale = scale;
	}

	void DisplayItem::SetColor(const Color& color, bool disableInterpolation)
	{
		if (!_wasInterpolated || disableInterpolation)
			_prevColor = color;

		_color = color;
	}

	void DisplayItem::SetVisible(bool visible)
	{
		_visible = visible;
	}

	void DisplayItem::SetDisposing(bool disposing)
	{
		_disposing = disposing;
	}

	void DisplayItem::SetMeshBits(int meshBits)
	{
		_meshBits = meshBits;
	}

	void DisplayItem::SetMeshVisible(int meshIndex, bool isVisible)
	{
		if (!MeshExists(meshIndex))
			return;

		if (isVisible)
		{
			_meshBits.Set(meshIndex);
		}
		else
		{
			_meshBits.Clear(meshIndex);
		}
	}

	void DisplayItem::SetMeshOrientation(int meshIndex, const EulerAngles& orient, bool disableInterpolation)
	{
		if (disableInterpolation)
			_prevMeshOrientations[meshIndex] = orient;

		_meshOrientations[meshIndex] = orient;
	}

	void DisplayItem::SetAnimation(int animNumber)
	{
		const auto& object = Objects[_objectID];
		if (animNumber >= 0 && animNumber < object.Animations.size())
			_animNumber = animNumber;
		else
			_animNumber = 0;
	}

	void DisplayItem::SetFrame(int frameNumber)
	{
		const auto& anim = GetAnimData(_objectID, _animNumber);
		_frameNumber = std::clamp(frameNumber, 0, anim.EndFrameNumber);
	}

	void DisplayItem::Enable()
	{
		_animationEnabled = true;
	}

	void DisplayItem::Disable()
	{
		_animationEnabled = false;
	}

	bool DisplayItem::GetVisible() const
	{
		return _visible;
	}

	bool DisplayItem::GetDisposing() const
	{
		return _disposing;
	}

	bool DisplayItem::GetMeshVisible(int meshIndex) const
	{
		return _meshBits.Test(meshIndex);
	}

	bool DisplayItem::MeshExists(int meshIndex) const
	{
		if (meshIndex < 0 || meshIndex >= Objects[_objectID].nmeshes)
		{
			return false;
		}

		return true;
	}

	void DisplayItem::StoreInterpolationData()
	{
		_prevPosition = _position;
		_prevOrientation = _orientation;
		_prevScale = _scale;
		_prevColor = _color;
		_prevMeshOrientations = _meshOrientations;
		_prevAnimNumber = _animNumber;
		_prevFrameNumber = _frameNumber;
		_wasInterpolated = true;
	}

	void DisplayItem::Animate()
	{
		// Animations only advance while enabled.
		if (!_animationEnabled)
			return;

		// Objects without animations have nothing to advance.
		if (Objects[_objectID].Animations.empty())
			return;

		// Advance frame number.
		_frameNumber++;

		// Handle end frame link transition.
		const auto& anim = GetAnimData(_objectID, _animNumber);
		if (_frameNumber > anim.EndFrameNumber)
		{
			_animNumber = anim.NextAnimNumber;
			_frameNumber = anim.NextFrameNumber;
		}
	}
}
