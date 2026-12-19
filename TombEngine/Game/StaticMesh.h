#pragma once

#include "Math/Math.h"
#include "Objects/objectslist.h"
#include "Scripting/Internal/TEN/Properties/PropertyMap.h"

using namespace TEN::Math;
using namespace TEN::Scripting::Properties;

enum GAME_OBJECT_ID : short;

// TODO: Come up with a namespace.
//namespace TEN
//{
	enum StaticMeshFlags : short
	{
		SM_VISIBLE	 = 1 << 0,
		SM_SOLID	 = 1 << 1,
		SM_COLLISION = 1 << 2
	};

	struct StaticMesh
	{
	public:
		// Fields

		std::string	   Name		= {};
		int			   Slot		= NO_VALUE;

		Pose  Pose		 = Pose::Zero;
		int	  RoomNumber = 0;
		Color Color		 = TEN::Math::Library::Color();

		PropertyMap Properties = {};

		int	 HitPoints = 0;
		int	 Flags	   = 0;

		unsigned int Revision = 0; // Incremented whenever the game changes the slot, pose or color.

		// Getters

		GameBoundingBox GetVisibilityAabb() const; // TODO: Use DX BoundingBox natively.
		GameBoundingBox GetCollisionAabb() const; // TODO: Use DX BoundingBox natively.
		BoundingOrientedBox GetObb() const;
		BoundingOrientedBox GetVisibilityObb() const;

	private:
		// Helpers

		void ScaleAabb(GameBoundingBox& aabb) const;
	};

	// TODO: Deprecate.
	GameBoundingBox& GetBoundsAccurate(const StaticMesh& staticObj, bool getVisibilityAabb);
//}
