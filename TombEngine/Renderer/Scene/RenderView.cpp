#include "framework.h"
#include "Renderer/Scene/RenderView.h"

namespace TEN::Renderer
{
	RenderView::RenderView(CAMERA_INFO* cam, float roll, float fov, float nearPlane, float farPlane, int w, int h) : Camera(cam, roll, fov, nearPlane, farPlane, w, h)
	{
	}

	RenderView::RenderView(const Vector3& pos, const Vector3& dir, const Vector3& up, int w, int h, int room, float nearPlane, float farPlane, float fov) : Camera(pos, dir, up, room, w, h, fov, nearPlane, farPlane)
	{
	}

	// Empties the draw lists of the view before it is collected again; the camera is kept.
	void RenderView::Clear()
	{
		RoomsToDraw.clear();
		LightsToDraw.clear();
		SpritesToDraw.clear();
		BatchedSprites.clear();
		DisplaySpritesToDraw.clear();
		SortedStaticsToDraw.clear();
		FogBulbsToDraw.clear();
		LensFlaresToDraw.clear();
		TransparentObjectsToDraw.clear();
		TransparentPolygonsToDraw.clear();
		TransparentSortKeys.clear();
		Mirrors.clear();
	}

	// Camera looking from the game camera position to its target, rolled around the view direction.
	RenderViewCamera::RenderViewCamera(CAMERA_INFO* cam, float roll, float fov, float n, float f, int w, int h) :
		RenderViewCamera(TEN::CameraView::GetCameraProjection(*cam, roll, fov, n, f, w, h))
	{
	}

	RenderViewCamera::RenderViewCamera(const TEN::CameraView::CameraProjection& projection)
	{
		RoomNumber = projection.RoomNumber;
		WorldPosition = projection.Position;
		WorldDirection = projection.Direction;
		View = projection.View;
		Projection = projection.Projection;
		ViewProjection = projection.ViewProjection;
		ViewSize = projection.ViewSize;
		InvViewSize = Vector2(1.0f / projection.ViewSize.x, 1.0f / projection.ViewSize.y);
		Frustum.Update(View, Projection);
		NearPlane = projection.NearPlane;
		FarPlane = projection.FarPlane;
		FOV = projection.Fov;
	}

	// Inverse of the projection constructor: packs the camera back into a CameraProjection.
	TEN::CameraView::CameraProjection RenderViewCamera::GetProjection() const
	{
		auto projection = TEN::CameraView::CameraProjection{};
		projection.Position = WorldPosition;
		projection.Direction = WorldDirection;
		projection.View = View;
		projection.Projection = Projection;
		projection.ViewProjection = ViewProjection;
		projection.ViewSize = ViewSize;
		projection.RoomNumber = RoomNumber;
		projection.NearPlane = NearPlane;
		projection.FarPlane = FarPlane;
		projection.Fov = FOV;
		return projection;
	}

	RenderViewCamera::RenderViewCamera(const Vector3& pos, const Vector3& dir, const Vector3& up, int room, int width, int height, float fov, float n, float f)
	{
		RoomNumber = room;
		WorldPosition = pos;
		WorldDirection = dir;
		// Target is an arbitrary point along the direction; only the direction matters.
		View = Matrix::CreateLookAt(pos, pos + dir * 10240.0f, up);
		float aspect = (float)width / (float)height;
		Projection = Matrix::CreatePerspectiveFieldOfView(fov, aspect, n, f);
		ViewProjection = View * Projection;
		ViewSize = { (float)width, (float)height };
		InvViewSize = { 1.0f / width, 1.0f / height };
		Frustum.Update(View, Projection);
		NearPlane = n;
		FarPlane = f;
		FOV = fov;
	}
}
