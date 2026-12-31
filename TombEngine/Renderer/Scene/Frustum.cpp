#include "framework.h"
#include "Renderer/Scene/Frustum.h"

// View frustum used by the frontend for CPU culling of items, statics, decals, fog bulbs and weather particles.

namespace TEN::Renderer
{
	// Extracts the six normalized frustum planes from the combined view-projection matrix.
	void Frustum::Update(const Matrix& view, const Matrix& projection)
	{
		// Combined view-projection matrix, written in row-major order by hand to avoid a matrix temporary.
		std::array<float, 16> clip;
		clip[0] = view._11 * projection._11 + view._12 * projection._21 + view._13 * projection._31 + view._14 * projection._41;
		clip[1] = view._11 * projection._12 + view._12 * projection._22 + view._13 * projection._32 + view._14 * projection._42;
		clip[2] = view._11 * projection._13 + view._12 * projection._23 + view._13 * projection._33 + view._14 * projection._43;
		clip[3] = view._11 * projection._14 + view._12 * projection._24 + view._13 * projection._34 + view._14 * projection._44;

		clip[4] = view._21 * projection._11 + view._22 * projection._21 + view._23 * projection._31 + view._24 * projection._41;
		clip[5] = view._21 * projection._12 + view._22 * projection._22 + view._23 * projection._32 + view._24 * projection._42;
		clip[6] = view._21 * projection._13 + view._22 * projection._23 + view._23 * projection._33 + view._24 * projection._43;
		clip[7] = view._21 * projection._14 + view._22 * projection._24 + view._23 * projection._34 + view._24 * projection._44;

		clip[8] = view._31 * projection._11 + view._32 * projection._21 + view._33 * projection._31 + view._34 * projection._41;
		clip[9] = view._31 * projection._12 + view._32 * projection._22 + view._33 * projection._32 + view._34 * projection._42;
		clip[10] = view._31 * projection._13 + view._32 * projection._23 + view._33 * projection._33 + view._34 * projection._43;
		clip[11] = view._31 * projection._14 + view._32 * projection._24 + view._33 * projection._34 + view._34 * projection._44;

		clip[12] = view._41 * projection._11 + view._42 * projection._21 + view._43 * projection._31 + view._44 * projection._41;
		clip[13] = view._41 * projection._12 + view._42 * projection._22 + view._43 * projection._32 + view._44 * projection._42;
		clip[14] = view._41 * projection._13 + view._42 * projection._23 + view._43 * projection._33 + view._44 * projection._43;
		clip[15] = view._41 * projection._14 + view._42 * projection._24 + view._43 * projection._34 + view._44 * projection._44;

		// Right plane.
		_planes[1][0] = clip[3] - clip[0];
		_planes[1][1] = clip[7] - clip[4];
		_planes[1][2] = clip[11] - clip[8];
		_planes[1][3] = clip[15] - clip[12];
		NormalizePlane(1);

		// Left plane.
		_planes[0][0] = clip[3] + clip[0];
		_planes[0][1] = clip[7] + clip[4];
		_planes[0][2] = clip[11] + clip[8];
		_planes[0][3] = clip[15] + clip[12];
		NormalizePlane(0);

		// Bottom plane.
		_planes[2][0] = clip[3] + clip[1];
		_planes[2][1] = clip[7] + clip[5];
		_planes[2][2] = clip[11] + clip[9];
		_planes[2][3] = clip[15] + clip[13];
		NormalizePlane(2);

		// Top plane.
		_planes[3][0] = clip[3] - clip[1];
		_planes[3][1] = clip[7] - clip[5];
		_planes[3][2] = clip[11] - clip[9];
		_planes[3][3] = clip[15] - clip[13];
		NormalizePlane(3);

		// Near plane, from w + z: with a [0, 1] depth range it is looser than the real near plane, so still conservative.
		_planes[4][0] = clip[3] + clip[2];
		_planes[4][1] = clip[7] + clip[6];
		_planes[4][2] = clip[11] + clip[10];
		_planes[4][3] = clip[15] + clip[14];
		NormalizePlane(4);

		// Far plane.
		_planes[5][0] = clip[3] - clip[2];
		_planes[5][1] = clip[7] - clip[6];
		_planes[5][2] = clip[11] - clip[10];
		_planes[5][3] = clip[15] - clip[14];
		NormalizePlane(5);
	}

	// Conservative sphere test: the sphere is rejected only when it is fully behind one plane.
	bool Frustum::SphereInFrustum(const Vector3& position, float radius) const
	{
		for (unsigned int i = 0; i < 6; i++)
		{
			if (_planes[i][0] * position.x + _planes[i][1] * position.y + _planes[i][2] * position.z + _planes[i][3] <= -radius)
				return false;
		}

		return true;
	}

	// A box is outside when all of its corners are behind one of the planes.
	bool Frustum::AABBInFrustum(const Vector3& min, const Vector3& max) const
	{
		for (unsigned int i = 0; i < 6; i++)
		{
			if (_planes[i][0] * min.x + _planes[i][1] * min.y + _planes[i][2] * min.z + _planes[i][3] <= 0.0f &&
				_planes[i][0] * max.x + _planes[i][1] * min.y + _planes[i][2] * min.z + _planes[i][3] <= 0.0f &&
				_planes[i][0] * min.x + _planes[i][1] * max.y + _planes[i][2] * min.z + _planes[i][3] <= 0.0f &&
				_planes[i][0] * max.x + _planes[i][1] * max.y + _planes[i][2] * min.z + _planes[i][3] <= 0.0f &&
				_planes[i][0] * min.x + _planes[i][1] * min.y + _planes[i][2] * max.z + _planes[i][3] <= 0.0f &&
				_planes[i][0] * max.x + _planes[i][1] * min.y + _planes[i][2] * max.z + _planes[i][3] <= 0.0f &&
				_planes[i][0] * min.x + _planes[i][1] * max.y + _planes[i][2] * max.z + _planes[i][3] <= 0.0f &&
				_planes[i][0] * max.x + _planes[i][1] * max.y + _planes[i][2] * max.z + _planes[i][3] <= 0.0f)
			{
				return false;
			}
		}

		return true;
	}

	// Unit plane normals make the plane equation a signed distance, which the sphere test compares to the radius.
	void Frustum::NormalizePlane(int side)
	{
		float magnitude = sqrt(_planes[side][0] * _planes[side][0] + _planes[side][1] * _planes[side][1] + _planes[side][2] * _planes[side][2]);

		if (magnitude > EPSILON)
		{
			_planes[side][0] /= magnitude;
			_planes[side][1] /= magnitude;
			_planes[side][2] /= magnitude;
			_planes[side][3] /= magnitude;
		}
		else
		{
			// Degenerate plane: zero it out to avoid propagating NaNs.
			_planes[side][0] = _planes[side][1] = _planes[side][2] = _planes[side][3] = 0.0f;
		}
	}
}