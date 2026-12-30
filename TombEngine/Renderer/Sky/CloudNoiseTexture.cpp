#include "framework.h"
#include "Renderer/Sky/CloudNoiseTexture.h"

#include <cmath>

// CPU generation of the tileable noise textures of the volumetric cloud shader. The functions reproduce the
// shader's procedural Hash31, value, Perlin, curl and Worley noise, but wrap their integer lattice by the tile size
// so the textures tile seamlessly under wrap addressing. Generated once at init time.

using namespace TEN::Math::Library;

namespace TEN::Renderer::VolumetricCloud
{
	constexpr auto NOISE_3D_RES  = 128; // Texels per axis of the 3D noise.
	constexpr auto NOISE_TILE    = 16;  // Noise cells per texture tile.
	constexpr auto WORLEY_2D_RES = 256; // Texels per axis of the 2D Worley noise.
	constexpr auto WORLEY_TILE   = 16;  // Worley cells per texture tile.

	// The shader's noise plane samples the Y = 0 edge of the wrapped volume, which stores the sum of the first and
	// last Y slices, so plane values span two UNORM8 samples.
	constexpr auto PLANE_SAMPLE_MAX = 510.0f;

	static float Frac(float x)
	{
		return (x - std::floor(x));
	}

	// Perlin fade curve: zero first and second derivatives at 0 and 1 hide the lattice.
	static float QuinticInterp(float t)
	{
		return (t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f));
	}

	// Positive modulo in [0, m).
	static int PosMod(int x, int m)
	{
		return (((x % m) + m) % m);
	}

	static unsigned char ToUnorm8(float value)
	{
		return (unsigned char)(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
	}

	// Shared scrambling step of the shader's Hash31 and gradient hash.
	static Vector3 ScrambleHashInput(float px, float py, float pz)
	{
		px = Frac(px * 0.1031f);
		py = Frac(py * 0.1030f);
		pz = Frac(pz * 0.0973f);
		float dotVal = px * (py + 33.33f) + py * (pz + 33.33f) + pz * (px + 33.33f);
		return Vector3(px + dotVal, py + dotVal, pz + dotVal);
	}

	// Pseudo random value in [0,1) of a lattice point, matching the shader's Hash31.
	static float Hash31(float px, float py, float pz)
	{
		auto p = ScrambleHashInput(px, py, pz);
		return Frac((p.x + p.y) * p.z);
	}

	// Unit gradient of a lattice point wrapped by the tile size.
	static Vector3 GradHash33Tiling(int ix, int iy, int iz, int tile)
	{
		auto p = ScrambleHashInput((float)PosMod(ix, tile), (float)PosMod(iy, tile), (float)PosMod(iz, tile));

		auto gradient = Vector3(
			Frac((p.x + p.y) * p.z) * 2.0f - 1.0f,
			Frac((p.x + p.z) * p.y) * 2.0f - 1.0f,
			Frac((p.y + p.z) * p.x) * 2.0f - 1.0f);

		float length = std::sqrt(gradient.x * gradient.x + gradient.y * gradient.y + gradient.z * gradient.z);
		if (length < 1e-6f)
			return Vector3(1.0f, 0.0f, 0.0f);

		return Vector3(gradient.x / length, gradient.y / length, gradient.z / length);
	}

	// Trilinear blend of the 8 cell corners, indexed as x + 2y + 4z.
	static float InterpolateCorners(const float (&corners)[8], float ux, float uy, float uz)
	{
		float n00 = corners[0] + (corners[1] - corners[0]) * ux;
		float n01 = corners[4] + (corners[5] - corners[4]) * ux;
		float n10 = corners[2] + (corners[3] - corners[2]) * ux;
		float n11 = corners[6] + (corners[7] - corners[6]) * ux;
		float n0  = n00 + (n10 - n00) * uy;
		float n1  = n01 + (n11 - n01) * uy;
		return (n0 + (n1 - n0) * uz);
	}

	// Value noise in [0,1] with the lattice wrapped by the tile size.
	static float ValueNoise3DTiling(float x, float y, float z, int tile)
	{
		int ix = (int)std::floor(x);
		int iy = (int)std::floor(y);
		int iz = (int)std::floor(z);
		float ux = QuinticInterp(x - std::floor(x));
		float uy = QuinticInterp(y - std::floor(y));
		float uz = QuinticInterp(z - std::floor(z));

		float corners[8];
		for (int i = 0; i < 8; i++)
		{
			int cx = ix + (i & 1);
			int cy = iy + ((i >> 1) & 1);
			int cz = iz + ((i >> 2) & 1);
			corners[i] = Hash31((float)PosMod(cx, tile), (float)PosMod(cy, tile), (float)PosMod(cz, tile));
		}

		return InterpolateCorners(corners, ux, uy, uz);
	}

	// Perlin gradient noise remapped to [0,1], with the lattice wrapped by the tile size.
	static float PerlinNoise3DTiling(float x, float y, float z, int tile)
	{
		int ix = (int)std::floor(x);
		int iy = (int)std::floor(y);
		int iz = (int)std::floor(z);
		float fx = x - std::floor(x);
		float fy = y - std::floor(y);
		float fz = z - std::floor(z);

		float corners[8];
		for (int i = 0; i < 8; i++)
		{
			int offsetX = i & 1;
			int offsetY = (i >> 1) & 1;
			int offsetZ = (i >> 2) & 1;

			auto gradient = GradHash33Tiling(ix + offsetX, iy + offsetY, iz + offsetZ, tile);
			corners[i] = gradient.x * (fx - (float)offsetX) + gradient.y * (fy - (float)offsetY) + gradient.z * (fz - (float)offsetZ);
		}

		float noise = InterpolateCorners(corners, QuinticInterp(fx), QuinticInterp(fy), QuinticInterp(fz));
		return std::clamp(noise + 0.5f, 0.0f, 1.0f);
	}

	// Worley F1 noise (distance to the nearest feature point) in [0,1], with the cells wrapped by the tile size.
	static float WorleyNoise2DTiling(float px, float py, int tile)
	{
		int ix = (int)std::floor(px);
		int iy = (int)std::floor(py);

		float minDist = 8.0f;
		for (int dy = -1; dy <= 1; dy++)
		{
			for (int dx = -1; dx <= 1; dx++)
			{
				int cx = ix + dx;
				int cy = iy + dy;

				float wrappedX = (float)PosMod(cx, tile);
				float wrappedY = (float)PosMod(cy, tile);

				float pointX = (float)cx + Frac(std::sin(wrappedX * 127.1f + wrappedY * 311.7f) * 43758.5453123f);
				float pointY = (float)cy + Frac(std::sin(wrappedX * 269.5f + wrappedY * 183.3f) * 43758.5453123f);

				float deltaX = px - pointX;
				float deltaY = py - pointY;
				minDist = std::min(minDist, std::sqrt(deltaX * deltaX + deltaY * deltaY));
			}
		}

		return std::clamp(minDist, 0.0f, 1.0f);
	}

	// Index of a texel offset in the windward bound table; offsets range from -WINDWARD_OFFSET_RADIUS to
	// WINDWARD_OFFSET_RADIUS on each axis.
	int CloudNoiseTextures::GetWindwardIndex(int x, int z)
	{
		return ((z + WINDWARD_OFFSET_RADIUS) * WINDWARD_OFFSET_COUNT + x + WINDWARD_OFFSET_RADIUS);
	}

	// A bilinear cell never exceeds its four corner values. For every cell whose Perlin plane value can exceed the
	// cluster split, keep the highest value noise found at each texel offset around it.
	void CloudNoiseTextures::BuildWindwardBounds()
	{
		_maxWindwardNoise.fill(0);

		int size = Noise3DResolution;
		int split = (int)(COVERAGE_CLUSTER_SPLIT * PLANE_SAMPLE_MAX);

		auto getPlaneSample = [&](int x, int z, int channel)
		{
			x = (x + size) % size;
			z = (z + size) % size;
			int first = ((z * size) * size + x) * 4 + channel;
			int last = first + (size - 1) * size * 4;
			return (unsigned short)(Noise3DData[first] + Noise3DData[last]);
		};

		for (int z = 0; z < size; z++)
		{
			for (int x = 0; x < size; x++)
			{
				auto highPerlin = std::max({ getPlaneSample(x, z, 0), getPlaneSample(x + 1, z, 0),
											 getPlaneSample(x, z + 1, 0), getPlaneSample(x + 1, z + 1, 0) });
				if (highPerlin <= split)
					continue;

				for (int dz = -WINDWARD_OFFSET_RADIUS; dz <= WINDWARD_OFFSET_RADIUS; dz++)
				{
					for (int dx = -WINDWARD_OFFSET_RADIUS; dx <= WINDWARD_OFFSET_RADIUS; dx++)
					{
						int index = GetWindwardIndex(dx, dz);
						_maxWindwardNoise[index] = std::max(_maxWindwardNoise[index], getPlaneSample(x + dx, z + dz, 1));
					}
				}
			}
		}
	}

	// Returns 1 (no bound) when the wind offset is out of the precomputed range or not a number.
	float CloudNoiseTextures::GetMaxWindwardNoise(float windX, float windZ) const
	{
		constexpr auto TEXEL_MARGIN = 0.25f;

		if (Noise3DResolution <= WINDWARD_OFFSET_RADIUS || !(std::abs(windX) <= 1.01f && std::abs(windZ) <= 1.01f))
			return 1.0f;

		// Shader offset: wind times 1.8 noise units, at the 0.18 coverage frequency.
		// The margin includes neighboring texels to account for coordinate and filter precision.
		float scale = 1.8f * 0.18f * (float)Noise3DResolution / (float)NOISE_TILE;
		int minX = (int)std::floor(windX * scale - TEXEL_MARGIN);
		int maxX = (int)std::ceil(windX * scale + 1.0f + TEXEL_MARGIN);
		int minZ = (int)std::floor(windZ * scale - TEXEL_MARGIN);
		int maxZ = (int)std::ceil(windZ * scale + 1.0f + TEXEL_MARGIN);
		if (minX < -WINDWARD_OFFSET_RADIUS || minZ < -WINDWARD_OFFSET_RADIUS ||
			maxX > WINDWARD_OFFSET_RADIUS || maxZ > WINDWARD_OFFSET_RADIUS)
		{
			return 1.0f;
		}

		unsigned short maxNoise = 0;
		for (int z = minZ; z <= maxZ; z++)
		{
			for (int x = minX; x <= maxX; x++)
				maxNoise = std::max(maxNoise, _maxWindwardNoise[GetWindwardIndex(x, z)]);
		}

		return std::min((float)maxNoise / PLANE_SAMPLE_MAX + 0.001f, 1.0f);
	}

	// Fills the RGBA8 3D noise volume and the RG8 2D Worley texture, and precomputes the windward noise bounds.
	void CloudNoiseTextures::Initialize()
	{
		// Central difference step of the curl, in noise cells.
		constexpr auto CURL_EPSILON = 0.5f;

		// 3D noise: Perlin, value and the two curl components of the value noise.
		constexpr auto CELLS_PER_TEXEL_3D = (float)NOISE_TILE / (float)NOISE_3D_RES;

		Noise3DResolution = NOISE_3D_RES;
		Noise3DData.assign(NOISE_3D_RES * NOISE_3D_RES * NOISE_3D_RES * 4, 0);

		for (int iz = 0; iz < NOISE_3D_RES; iz++)
		{
			for (int iy = 0; iy < NOISE_3D_RES; iy++)
			{
				for (int ix = 0; ix < NOISE_3D_RES; ix++)
				{
					float nx = (float)ix * CELLS_PER_TEXEL_3D;
					float ny = (float)iy * CELLS_PER_TEXEL_3D;
					float nz = (float)iz * CELLS_PER_TEXEL_3D;

					float perlin = PerlinNoise3DTiling(nx, ny, nz, NOISE_TILE);
					float value = ValueNoise3DTiling(nx, ny, nz, NOISE_TILE);

					float nz0 = ValueNoise3DTiling(nx, ny, nz + CURL_EPSILON, NOISE_TILE);
					float nz1 = ValueNoise3DTiling(nx, ny, nz - CURL_EPSILON, NOISE_TILE);
					float curlX = (nz0 - nz1) / (2.0f * CURL_EPSILON);

					float nx0 = ValueNoise3DTiling(nx + CURL_EPSILON, ny, nz, NOISE_TILE);
					float nx1 = ValueNoise3DTiling(nx - CURL_EPSILON, ny, nz, NOISE_TILE);
					float curlZ = -(nx0 - nx1) / (2.0f * CURL_EPSILON);

					int index = ((iz * NOISE_3D_RES + iy) * NOISE_3D_RES + ix) * 4;
					Noise3DData[index + 0] = ToUnorm8(perlin);
					Noise3DData[index + 1] = ToUnorm8(value);
					Noise3DData[index + 2] = ToUnorm8(curlX * 0.5f + 0.5f);
					Noise3DData[index + 3] = ToUnorm8(curlZ * 0.5f + 0.5f);
				}
			}
		}

		BuildWindwardBounds();

		// 2D Worley noise: the second channel samples an offset position for an uncorrelated cell pattern.
		constexpr auto CELLS_PER_TEXEL_2D = (float)WORLEY_TILE / (float)WORLEY_2D_RES;

		Worley2DResolution = WORLEY_2D_RES;
		Worley2DData.assign(WORLEY_2D_RES * WORLEY_2D_RES * 2, 0);

		for (int iy = 0; iy < WORLEY_2D_RES; iy++)
		{
			for (int ix = 0; ix < WORLEY_2D_RES; ix++)
			{
				float wx = (float)ix * CELLS_PER_TEXEL_2D;
				float wy = (float)iy * CELLS_PER_TEXEL_2D;

				int index = (iy * WORLEY_2D_RES + ix) * 2;
				Worley2DData[index + 0] = ToUnorm8(WorleyNoise2DTiling(wx, wy, WORLEY_TILE));
				Worley2DData[index + 1] = ToUnorm8(WorleyNoise2DTiling(wx + 7.31f, wy + 3.17f, WORLEY_TILE));
			}
		}
	}
}
