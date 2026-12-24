#pragma once

#include "Math/Math.h"

struct CAMERA_INFO;

// View and projection of the game camera, owned by the game: the ones at the end of the last two game ticks, and the
// one of the frame being rendered, blended between them. Game code projects positions to the screen with them, and
// the renderer builds its views with the same math.

namespace TEN::CameraView
{
	constexpr auto CAMERA_NEAR_PLANE	   = 32.0f;
	constexpr auto CAMERA_FAR_VIEW_MIN	   = 3200.0f;
	constexpr auto CAMERA_FAR_VIEW_DEFAULT = 102400.0f; // Used when a level far view is shorter than CAMERA_FAR_VIEW_MIN.

	// Matrices use the row-vector convention: ViewProjection = View * Projection. Positions are in world units and the
	// view size in pixels.
	struct CameraProjection
	{
		Vector3 Position	   = Vector3::Zero;
		Vector3 Direction	   = Vector3::UnitZ;
		Matrix	View		   = Matrix::Identity;
		Matrix	Projection	   = Matrix::Identity;
		Matrix	ViewProjection = Matrix::Identity;
		Vector2 ViewSize	   = Vector2::One;
		int		RoomNumber	   = 0;
		float	NearPlane	   = 1.0f;
		float	FarPlane	   = 1.0f;
		float	Fov			   = 0.0f;
	};

	CameraProjection GetCameraProjection(const CAMERA_INFO& camera, float roll, float fov, float nearPlane, float farPlane, int width, int height);
	CameraProjection InterpolateCameraProjection(const CameraProjection& previous, const CameraProjection& current, float factor);

	// Starts a game tick: the projection of the last tick becomes the interpolation start, and camera cuts of the
	// last tick no longer disable the interpolation.
	void BeginCameraProjectionTick();

	// Rebuilds the projection of the current tick from the game camera, after the camera logic of the tick.
	void UpdateCameraProjection(float farView);

	// Projection of the rendered frame, or of the current tick until a frame is rendered after it.
	CameraProjection GetFrameCameraProjection();

	// Display space position of a world position, nullopt behind the camera, and the world ray through a screen pixel.
	std::optional<Vector2>		GetScreenPosition(const Vector3& pos);
	std::pair<Vector3, Vector3> GetScreenRay(const Vector2& pos);
}
