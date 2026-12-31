#include "framework.h"
#include "Game/CameraProjection.h"

#include "Game/camera.h"
#include "Specific/clock.h"
#include "Specific/configuration.h"
#include "Specific/trutils.h"

namespace TEN::CameraView
{
	static auto PreviousProjection = CameraProjection{};
	static auto CurrentProjection  = CameraProjection{};
	static auto UpdateFrameIndex   = 0u; // Frame clock index when CurrentProjection was rebuilt.

	CameraProjection GetCameraProjection(const CAMERA_INFO& camera, float roll, float fov, float nearPlane, float farPlane, int width, int height)
	{
		auto projection = CameraProjection{};
		projection.RoomNumber = camera.pos.RoomNumber;
		projection.Position = Vector3(camera.pos.x, camera.pos.y, camera.pos.z);

		auto target = Vector3(camera.target.x, camera.target.y, camera.target.z);

		// Camera exactly on its target, or looking straight up or down: nudge the target so the view direction is defined.
		auto rawDirection = target - projection.Position;
		if (rawDirection == Vector3::Zero)
			target.y -= 10;

		if (std::abs(rawDirection.x) < EPSILON && std::abs(rawDirection.z) < EPSILON)
			target.x -= 1;

		projection.Direction = target - projection.Position;
		projection.Direction.Normalize();

		// TEN uses Y down, so the up vector of the camera is -Y, rotated around the view direction by the roll.
		auto up = Vector3::Transform(-Vector3::UnitY, Matrix::CreateFromAxisAngle(projection.Direction, roll));
		up.Normalize();

		projection.View = Matrix::CreateLookAt(projection.Position, target, up);
		projection.Projection = Matrix::CreatePerspectiveFieldOfView(fov, width / (float)height, nearPlane, farPlane);
		projection.ViewProjection = projection.View * projection.Projection;
		projection.ViewSize = Vector2((float)width, (float)height);
		projection.NearPlane = nearPlane;
		projection.FarPlane = farPlane;
		projection.Fov = fov;
		return projection;
	}

	// Matrices are blended component-wise, as the legacy renderer did; the room, view size and planes are the current ones.
	CameraProjection InterpolateCameraProjection(const CameraProjection& previous, const CameraProjection& current, float factor)
	{
		auto projection = current;
		projection.Position = Vector3::Lerp(previous.Position, current.Position, factor);
		projection.Direction = Vector3::Lerp(previous.Direction, current.Direction, factor);
		projection.View = Matrix::Lerp(previous.View, current.View, factor);
		projection.Projection = Matrix::Lerp(previous.Projection, current.Projection, factor);
		projection.ViewProjection = projection.View * projection.Projection;
		projection.Fov = Lerp(previous.Fov, current.Fov, factor);
		return projection;
	}

	void BeginCameraProjectionTick()
	{
		PreviousProjection = CurrentProjection;
		Camera.DisableInterpolation = false;
	}

	void UpdateCameraProjection(float farView)
	{
		if (farView < CAMERA_FAR_VIEW_MIN)
			farView = CAMERA_FAR_VIEW_DEFAULT;

		CurrentProjection = GetCameraProjection(Camera, Camera.Roll, Camera.Fov, CAMERA_NEAR_PLANE, farView, g_Configuration.ScreenWidth, g_Configuration.ScreenHeight);
		UpdateFrameIndex = g_FrameClock.GetFrameIndex();
	}

	// Camera cuts disable the interpolation for the tick, to avoid sweeping between unrelated positions.
	CameraProjection GetFrameCameraProjection()
	{
		if (g_FrameClock.GetFrameIndex() == UpdateFrameIndex || Camera.DisableInterpolation)
			return CurrentProjection;

		return InterpolateCameraProjection(PreviousProjection, CurrentProjection, g_FrameClock.GetInterpolationFactor(true));
	}

	std::optional<Vector2> GetScreenPosition(const Vector3& pos)
	{
		auto projection = GetFrameCameraProjection();
		auto point = Vector4(pos.x, pos.y, pos.z, 1.0f);
		auto cameraPos = Vector4(projection.Position.x, projection.Position.y, projection.Position.z, 1.0f);
		auto cameraDir = Vector4(projection.Direction.x, projection.Direction.y, projection.Direction.z, 1.0f);

		// Point behind the camera.
		if ((point - cameraPos).Dot(cameraDir) < 0.0f)
			return std::nullopt;

		// Clip space w close to 0.
		point = Vector4::Transform(point, projection.ViewProjection);
		if (std::abs(point.w) <= EPSILON)
			return std::nullopt;

		point /= point.w;
		return TEN::Utils::ConvertNDCTo2DPosition(Vector2(point));
	}

	std::pair<Vector3, Vector3> GetScreenRay(const Vector2& pos)
	{
		auto projection = GetFrameCameraProjection();
		auto viewport = TEN::Math::Library::Viewport(0.0f, 0.0f, (float)g_Configuration.ScreenWidth, (float)g_Configuration.ScreenHeight);
		auto nearPoint = viewport.Unproject(Vector3(pos.x, pos.y, 0.0f), projection.Projection, projection.View, Matrix::Identity);
		auto farPoint = viewport.Unproject(Vector3(pos.x, pos.y, 1.0f), projection.Projection, projection.View, Matrix::Identity);
		return std::pair<Vector3, Vector3>(nearPoint, farPoint);
	}
}
