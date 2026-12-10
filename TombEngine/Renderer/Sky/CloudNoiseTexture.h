#pragma once

#include <array>
#include <vector>

namespace TEN::Renderer::VolumetricCloud
{
	// Tileable noise textures that replace per-sample procedural noise in the cloud shader. Generated once on the
	// CPU at init time; the scene renderer uploads them and samples them with wrap addressing.
	//
	// Noise3D (128^3 RGBA8):
	//     R = Perlin gradient noise [0,1].
	//     G = Value noise [0,1].
	//     B = Curl X (dN/dz), remapped from [-1,1] to [0,1].
	//     A = Curl Z (-dN/dx), remapped from [-1,1] to [0,1].
	//
	// Worley2D (256^2 RG8):
	//     R = Worley F1 distance [0,1].
	//     G = Worley F1 distance at an offset position, a second uncorrelated cell pattern.
	struct CloudNoiseTextures
	{
		std::vector<unsigned char> Noise3DData        = {};
		std::vector<unsigned char> Worley2DData       = {};
		int                        Noise3DResolution  = 0;
		int                        Worley2DResolution = 0;

		// Perlin plane value above which a cell counts as a high coverage cluster in HasNoCloudDensity.
		static constexpr auto COVERAGE_CLUSTER_SPLIT = 0.94f;

		void Initialize();

		// Upper bound of the windward value noise sample in cells with high Perlin coverage.
		float GetMaxWindwardNoise(float windX, float windZ) const;

	private:
		static constexpr auto WINDWARD_OFFSET_RADIUS = 5;
		static constexpr auto WINDWARD_OFFSET_COUNT  =2 * WINDWARD_OFFSET_RADIUS + 1;

		// Maximum plane value noise per texel offset, in the 0-510 range of two summed UNORM8 samples.
		std::array<unsigned short, WINDWARD_OFFSET_COUNT * WINDWARD_OFFSET_COUNT> _maxWindwardNoise = {};

		static int GetWindwardIndex(int x, int z);

		void BuildWindwardBounds();
	};
}
