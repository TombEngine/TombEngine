#pragma once

struct CollisionInfo;
struct ItemInfo;

namespace TEN::Entities::Player
{
    enum class EdgeCatchResult
    {
        NotFound,
        Blocked,
        Caught
    };

    EdgeCatchResult TryEdgeCatch(ItemInfo& item, CollisionInfo& coll, bool jumpUp);
    bool HandleEdgeHang(ItemInfo& item, CollisionInfo& coll, int direction);
    bool HandleEdgeCorner(ItemInfo& item, CollisionInfo& coll);
}
