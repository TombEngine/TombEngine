#pragma once
#include "Math/SimpleMath.h"

namespace TEN::Renderer::Structures
{
	using namespace TEN::Math::Library;

	struct RendererMesh;

	// Rigid creature mesh posed by the frontend (one mesh per bone, as for TR3 bats), drawn by the scene renderer as an
	// effect mesh with neutral color and the ambient and lights of its room.
	struct RendererPosedMesh
	{
		RendererMesh*		Mesh	   = nullptr;
		Matrix				World	   = Matrix::Identity;
		int					RoomNumber = 0;
	};
}
