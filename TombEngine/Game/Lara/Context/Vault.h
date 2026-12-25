#pragma once
#include "Game/Lara/PlayerContextData.h"

namespace TEN::Collision::Attractor { struct AttractorCollisionData; }

struct CollisionInfo;
struct ItemInfo;

namespace TEN::Entities::Player
{
	struct ClimbContextData;
	struct WaterTreadStepOutContextData;

    bool TestLedgeDestination(const AttractorCollisionData& attracColl, int radius, int minHeight, int maxHeight, bool testFront, bool testSteepFloor);

	// Vault contexts

	std::optional<ClimbContextData>				GetStandVaultClimbContext(const ItemInfo& item, const CollisionInfo& coll);
	std::optional<ClimbContextData>				GetCrawlVaultClimbContext(const ItemInfo& item, const CollisionInfo& coll);
	std::optional<ClimbContextData>				GetTreadWaterVaultClimbContext(ItemInfo& item, const CollisionInfo& coll);
	std::optional<WaterTreadStepOutContextData> GetTreadWaterStepOutContext(const ItemInfo& item);
}
