#include "framework.h"
#include "Game/Lara/Context/EdgeHang.h"

#include "Game/Animation/Animation.h"
#include "Game/collision/Attractor.h"
#include "Game/collision/collide_item.h"
#include "Game/collision/Point.h"
#include "Game/items.h"
#include "Game/Lara/Context/Vault.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/Lara/lara_tests.h"
#include "Specific/Input/Input.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Attractor;
using namespace TEN::Collision::Point;
using namespace TEN::Input;

namespace TEN::Entities::Player
{
    constexpr auto JOIN_TOLERANCE = 4.0f;
    constexpr auto CORNER_THRESHOLD = ANGLE(35.0f);
    constexpr auto HANG_SLOPE_LIMIT = ANGLE(26.565051f); // Two clicks of rise per block of horizontal run.

    struct EdgeTrace
    {
        AttractorCollisionData Edge;
        float Remaining;
    };

    static bool IsHangEdge(const AttractorCollisionData& edge)
    {
        return (edge.Attractor->IsEdge() || edge.Attractor->IsWallEdge()) &&
            abs(edge.SlopeAngle) < HANG_SLOPE_LIMIT;
    }

    static float GetRemainingLength(const AttractorCollisionData& edge, int direction)
    {
        float offset = edge.PathDistance - edge.Attractor->GetSegmentStartDistance(edge.SegmentID);
        return (direction > 0 ? edge.Attractor->GetSegmentLength(edge.SegmentID) - offset : offset);
    }

    static std::optional<AttractorCollisionData> GetContinuation(const AttractorCollisionData& edge, int direction)
    {
        // A bridge can have a sharp turn of its own and a straight continuation on a neighbor.
        auto contacts = GetAttractorCollisions(edge.Intersection, JOIN_TOLERANCE, edge.RoomNumber, edge.HeadingAngle);
        const AttractorCollisionData* best = nullptr;
        for (const auto& contact : contacts)
        {
            if ((contact.Attractor == edge.Attractor && contact.SegmentID == edge.SegmentID) ||
                !IsHangEdge(contact) || contact.Distance3D > JOIN_TOLERANCE ||
                GetRemainingLength(contact, direction) < 1.0f ||
                abs(Geometry::GetShortestAngle(edge.HeadingAngle, contact.HeadingAngle)) >= CORNER_THRESHOLD)
            {
                continue;
            }

            if (contact.Attractor == edge.Attractor)
                return contact;

            if (!best || contact.Distance3D < best->Distance3D)
                best = &contact;
        }

        if (best)
            return *best;

        return std::nullopt;
    }

    // Trace in horizontal units. Stop on the incoming face at an open end or a sharp bend.
    static EdgeTrace TraceEdge(AttractorCollisionData edge, int direction, float distance)
    {
        while (distance > 0.0f)
        {
            float scale = phd_cos(edge.SlopeAngle);
            float available = std::max(0.0f, GetRemainingLength(edge, direction));
            if (distance <= available * scale)
            {
                float path = edge.PathDistance + direction * distance / scale;
                return { edge.Attractor->GetCollision(path, edge.HeadingAngle), 0.0f };
            }

            edge.PathDistance += direction * available;
            edge.Intersection = edge.Attractor->GetIntersectionAtPathDistance(edge.PathDistance);
            distance -= available * scale;
            auto next = GetContinuation(edge, direction);
            if (!next)
                break;

            edge = *next;
        }

        return { edge, distance };
    }

    static bool TestHangSpace(const AttractorCollisionData& edge, int height)
    {
        constexpr auto SIDE = LARA_RADIUS - 2;
        for (int right : { 0, -SIDE, SIDE })
        {
            auto probe = GetPointCollision(edge.Intersection, edge.RoomNumber, edge.HeadingAngle,
                -LARA_RADIUS, height / 2, right);
            if (probe.IsWall() || probe.GetCeilingHeight() >= edge.Intersection.y ||
                probe.GetFloorHeight() < edge.Intersection.y + height)
            {
                return false;
            }

            if (right == 0 && probe.GetWaterTopHeight() != NO_HEIGHT &&
                probe.GetWaterTopHeight() <= edge.Intersection.y + height && probe.GetWaterBottomHeight() >= edge.Intersection.y)
            {
                return false;
            }
        }

        return !TestForObjectOnLedge(edge, LARA_RADIUS, height, false, height);
    }

    static float GetHandShortfall(const AttractorCollisionData& edge, int direction, float span)
    {
        // Most hand probes stay on the current segment and need no collision query.
        if (GetRemainingLength(edge, direction) * phd_cos(edge.SlopeAngle) >= span)
            return 0.0f;

        return TraceEdge(edge, direction, span).Remaining;
    }

    static bool HasHandSupport(const AttractorCollisionData& edge)
    {
        return GetHandShortfall(edge, -1, LARA_RADIUS) < 1.0f &&
            GetHandShortfall(edge, 1, LARA_RADIUS) < 1.0f;
    }

    static void SetHangParent(ItemInfo& item, const AttractorCollisionData& edge, int height)
    {
        auto& player = GetLaraInfo(item);
        auto offset = Vector3(0.0f, (float)height, -LARA_RADIUS);
        player.Context.Attractor.Attach(item, *edge.Attractor, edge.PathDistance, offset,
            EulerAngles::Identity, Vector3::Zero, EulerAngles::Identity);
        item.Pose = Pose(Geometry::TranslatePoint(edge.Intersection, edge.HeadingAngle, offset),
            EulerAngles(0, edge.HeadingAngle, 0));
        player.Control.MoveAngle = edge.HeadingAngle;
    }

    static bool TestForwardCatch(AttractorCollisionData& edge, const Vector3& origin, const Vector3& travel,
        float reach, float minY, float maxY)
    {
        // A free edge does not stop forward motion. Test where the hands passed it, even if
        // the player origin is already on the far side at the end of this frame.
        auto normal = EulerAngles(0, edge.HeadingAngle, 0).ToDirection();
        float advance = travel.Dot(normal);
        float distance = (edge.Intersection - origin).Dot(normal);
        if (advance <= 0.0f || distance > LARA_RADIUS || distance + advance < 0.0f)
            return false;

        float back = std::clamp((LARA_RADIUS - distance) / advance, 0.0f, 1.0f);
        auto grip = origin - travel * back;
        constexpr auto GRIP_DEPTH = CLICK(0.5f);
        auto contact = edge.Attractor->GetCollision(grip, reach + GRIP_DEPTH, edge.HeadingAngle, edge.SegmentID);
        if (!contact || contact->Distance2D > reach)
            return false;

        float y = contact->Intersection.y;
        if (y < minY || y > maxY)
        {
            // Only allow a sideways interception below the fingertips when there is room to swing.
            if (y < grip.y || y > grip.y + GRIP_DEPTH || !edge.Attractor->IsEdge())
                return false;

            auto space = GetPointCollision(contact->Intersection, contact->RoomNumber, contact->HeadingAngle,
                LARA_RADIUS, LARA_HEIGHT / 2);
            if (space.IsWall() || space.GetFloorHeight() <= y + LARA_HEIGHT || space.GetCeilingHeight() >= y + LARA_HEIGHT / 2)
                return false;
        }

        edge = *contact;
        return true;
    }

    static std::optional<AttractorCollisionData> GetCatchEdge(const ItemInfo& item, float reach, float handY,
        float minY, float maxY, bool& found, const Vector3& travel = Vector3::Zero)
    {
        auto origin = item.Pose.Position.ToVector3();
        origin.y = handY;
        auto heading = item.Pose.Orientation.y;
        float range = reach + std::max(maxY - handY, handY - minY);
        if (travel != Vector3::Zero)
            range += travel.Length() + CLICK(0.5f);

        int room = GetPointCollision(origin, item.RoomNumber).GetRoomNumber();
        auto contacts = GetAttractorCollisions(origin, range, room, heading);
        for (auto edge : contacts)
        {
            if (!TestPlayerInteractAngle(heading, edge.HeadingAngle))
                continue;

            bool verticalCatch = edge.IsInFront && edge.Distance2D <= reach &&
                edge.Intersection.y >= minY && edge.Intersection.y <= maxY;
            if (!verticalCatch && (travel == Vector3::Zero || !TestForwardCatch(edge, origin, travel, reach, minY, maxY)))
                continue;

            found = true;
            if (!IsHangEdge(edge) || (edge.Attractor->IsWallEdge() && item.Animation.Velocity.y < 0.0f))
                continue;

            // Allow a one-handed catch near an end, but settle with both hands supported.
            float catchY = edge.Intersection.y;
            for (int direction : { -1, 1 })
            {
                float shortfall = GetHandShortfall(edge, direction, LARA_RADIUS);
                if (shortfall > 0.0f)
                    edge = TraceEdge(edge, -direction, shortfall).Edge;
            }

            auto tangent = EulerAngles(0, edge.HeadingAngle + ANGLE(90.0f), 0).ToDirection();
            if (abs((edge.Intersection - origin).Dot(tangent)) > LARA_RADIUS + 1.0f ||
                abs(edge.Intersection.y - catchY) > SLOPE_DIFFERENCE ||
                !TestPlayerInteractAngle(heading, edge.HeadingAngle) || !HasHandSupport(edge) ||
                !TestHangSpace(edge, -GetFrame(item, LA_HANG_IDLE).BoundingBox.Y1))
            {
                continue;
            }

            return edge;
        }

        return std::nullopt;
    }

    // No result means this ledge has no matching attractor; retain legacy ladder and floor catches.
    EdgeCatchResult TryEdgeCatch(ItemInfo& item, CollisionInfo& coll, bool jumpUp)
    {
        if (GetLaraInfo(item).Control.CanClimbLadder)
            return EdgeCatchResult::NotFound;

        // Collision runs after animation. Sweep the hands over the frame just played.
        int top = GameBoundingBox(&item).Y1;
        float handY = (float)(item.Pose.Position.y + top);
        if (coll.Setup.PrevAnimNumber == item.Animation.AnimNumber)
            top = GetFrame(item, coll.Setup.PrevAnimNumber, coll.Setup.PrevFrameNumber).BoundingBox.Y1;

        float prevHandY = (float)(coll.Setup.PrevPosition.y + top);
        auto travel = Vector3::Zero;
        if (!jumpUp)
        {
            travel = item.Pose.Position.ToVector3() - coll.Setup.PrevPosition.ToVector3();
            travel.y = handY - prevHandY;
        }

        float reach = std::max<float>(OFFSET_RADIUS(coll.Setup.Radius), abs(item.Animation.Velocity.z));
        bool found = false;
        auto edge = GetCatchEdge(item, reach, handY, std::min(handY, prevHandY) - 1.0f,
            std::max(handY, prevHandY) + 1.0f, found, travel);
        if (!edge)
            return found ? EdgeCatchResult::Blocked : EdgeCatchResult::NotFound;

        bool swing = !jumpUp && TestHangSwingIn(&item, &coll);
        SetAnimation(&item, swing ? LA_REACH_TO_HANG_OSCILLATE : LA_REACH_TO_HANG, jumpUp ? 12 : 0);
        SetHangParent(item, *edge, -GameBoundingBox(&item).Y1);
        ResetPlayerFlex(&item);
        item.Animation.IsAirborne = false;
        item.Animation.Velocity = Vector3::Zero;
        auto& player = GetLaraInfo(item);
        player.Control.TurnRate = 0;
        player.Control.HandStatus = HandStatus::Busy;
        return EdgeCatchResult::Caught;
    }

    static void ReleaseHang(ItemInfo& item, CollisionInfo& coll)
    {
        auto& player = GetLaraInfo(item);
        player.Context.Attractor.Detach(item);

        // Probe before lowering the root. The last room collision may predate the entire shimmy.
        int floor = GetPointCollision(item, item.Pose.Orientation.y, 0.0f, -LARA_HEIGHT_CRAWL).GetFloorHeight();
        SetAnimation(&item, LA_JUMP_UP, 9);
        item.Pose.Position.y += GameBoundingBox(&item).Y2 * 1.8f;
        if (floor != NO_HEIGHT)
            item.Pose.Position.y = std::min(item.Pose.Position.y, floor);

        coll.Middle.Floor = floor == NO_HEIGHT ? NO_HEIGHT : floor - item.Pose.Position.y;
        item.Animation.IsAirborne = true;
        item.Animation.Velocity = Vector3(0.0f, 1.0f, 2.0f);
        player.Control.HandStatus = HandStatus::Free;
    }

    static LaraState GetCornerState(int turn, int direction)
    {
        bool outer = turn * direction < 0;
        if (abs(abs(turn) - ANGLE(90.0f)) <= ANGLE(10.0f))
        {
            if (outer)
                return direction > 0 ? LS_SHIMMY_OUTER_RIGHT : LS_SHIMMY_OUTER_LEFT;

            return direction > 0 ? LS_SHIMMY_INNER_RIGHT : LS_SHIMMY_INNER_LEFT;
        }

        if (abs(abs(turn) - ANGLE(45.0f)) <= ANGLE(10.0f))
        {
            if (outer)
                return direction > 0 ? LS_SHIMMY_45_OUTER_RIGHT : LS_SHIMMY_45_OUTER_LEFT;

            return direction > 0 ? LS_SHIMMY_45_INNER_RIGHT : LS_SHIMMY_45_INNER_LEFT;
        }

        return LS_HANG;
    }

    static LaraState GetPlayingCornerState(const ItemInfo& item)
    {
        // The 45-degree dispatches can play clips sharing the active states of the 90-degree turns.
        switch (item.Animation.AnimNumber)
        {
        case LA_SHIMMY_LEFT_CORNER_OUTER_45:
            return LS_SHIMMY_45_OUTER_LEFT;
        case LA_SHIMMY_RIGHT_CORNER_OUTER_45:
            return LS_SHIMMY_45_OUTER_RIGHT;
        case LA_SHIMMY_LEFT_CORNER_INNER_45:
            return LS_SHIMMY_45_INNER_LEFT;
        case LA_SHIMMY_RIGHT_CORNER_INNER_45:
            return LS_SHIMMY_45_INNER_RIGHT;
        default:
            return (LaraState)item.Animation.ActiveState;
        }
    }

    static bool TryCorner(ItemInfo& item, const AttractorCollisionData& edge, int direction, int height, bool finish)
    {
        // The leading hand is the pivot. Re-query on the last frame instead of holding a raw
        // destination pointer across the animation: either platform may have moved away.
        auto pivot = TraceEdge(edge, direction, LARA_RADIUS).Edge;
        auto contacts = GetAttractorCollisions(pivot.Intersection, JOIN_TOLERANCE, pivot.RoomNumber, edge.HeadingAngle);
        for (const auto& contact : contacts)
        {
            if (!IsHangEdge(contact) || contact.Distance3D > JOIN_TOLERANCE || GetRemainingLength(contact, direction) < 1.0f)
                continue;

            int turn = Geometry::GetShortestAngle(edge.HeadingAngle, contact.HeadingAngle);
            auto state = GetCornerState(turn, direction);
            if (state == LS_HANG || (finish && state != GetPlayingCornerState(item)))
                continue;

            auto dest = TraceEdge(contact, direction, LARA_RADIUS);
            if (dest.Remaining > 0.0f || !HasHandSupport(dest.Edge) || !TestHangSpace(dest.Edge, height))
                continue;

            if (turn * direction < 0)
            {
                auto mid = pivot;
                mid.HeadingAngle = edge.HeadingAngle + turn / 2;
                if (!TestHangSpace(mid, height))
                    continue;
            }

            if (finish)
            {
                SetHangParent(item, dest.Edge, height);
            }
            else
            {
                // A removed source must not send the legacy corner fallback to a stale position.
                GetLaraInfo(item).Context.NextCornerPos = item.Pose;
                item.Animation.TargetState = state;
            }

            return true;
        }

        return false;
    }

    static bool TryShimmy(ItemInfo& item, const AttractorCollisionData& edge, int direction, int height, bool idle)
    {
        // Animation has already run. Consume its translation once, along the path rather than world X/Z.
        float distance = idle ? 1.0f : abs(item.Animation.Velocity.z);
        if (distance == 0.0f)
            return true;

        float step = distance - GetHandShortfall(edge, direction, LARA_RADIUS + distance);
        while (step > 0.01f)
        {
            auto next = TraceEdge(edge, direction, step);
            if (next.Remaining == 0.0f && TestHangSpace(next.Edge, height))
            {
                if (idle)
                {
                    item.Animation.TargetState = direction > 0 ? LS_SHIMMY_RIGHT : LS_SHIMMY_LEFT;
                }
                else
                {
                    SetHangParent(item, next.Edge, height);
                }

                return true;
            }

            // A wall may meet the middle of this segment. Approach it to within the join tolerance.
            if (step <= 1.0f)
                break;

            step = std::max(1.0f, step * 0.5f);
        }

        return idle && TryCorner(item, edge, direction, height, false);
    }

    static void TryPullUp(ItemInfo& item, const AttractorCollisionData& edge)
    {
        auto back = GetPointCollision(edge.Intersection, edge.RoomNumber, edge.HeadingAngle, -LARA_RADIUS);
        float clearance = edge.Intersection.y - back.GetCeilingHeight();
        if (clearance >= CLICK(1) && TestLedgeDestination(edge, LARA_RADIUS, LARA_HEIGHT, -MAX_HEIGHT, true, true))
        {
            if (IsHeld(In::Walk) && clearance >= CLICK(3))
            {
                item.Animation.TargetState = LS_HANDSTAND;
                return;
            }

            if (!IsHeld(In::Crouch))
            {
                item.Animation.TargetState = LS_GRABBING;
                return;
            }
        }
        else if (clearance < LARA_HEADROOM ||
            !TestLedgeDestination(edge, LARA_RADIUS, LARA_HEIGHT_CRAWL, LARA_HEIGHT, true, true))
        {
            return;
        }

        item.Animation.TargetState = LS_HANG_TO_CRAWL;
        item.Animation.RequiredState = LS_CROUCH_IDLE;
    }

    static int GetShimmyInput()
    {
        if (IsHeld(In::Left) || IsHeld(In::StepLeft))
            return -1;

        if (IsHeld(In::Right) || IsHeld(In::StepRight))
            return 1;

        return 0;
    }

    static bool CanChooseHangAction(const ItemInfo& item)
    {
        return item.Animation.AnimNumber == LA_REACH_TO_HANG || item.Animation.AnimNumber == LA_HANG_IDLE;
    }

    bool HandleEdgeHang(ItemInfo& item, CollisionInfo& coll, int direction)
    {
        auto& player = GetLaraInfo(item);
        auto& parent = player.Context.Attractor;
        if (player.Control.CanClimbLadder || item.Animation.AnimNumber == LA_LEDGE_JUMP_UP_START ||
            item.Animation.AnimNumber == LA_LEDGE_JUMP_BACK_START)
        {
            parent.Detach(item);
            return false;
        }

        // Recover the parent after a crawl descent or loading a save made while hanging.
        int height = -GameBoundingBox(&item).Y1;
        if (!parent.Attractor)
        {
            if ((!CanChooseHangAction(item) && !direction) || !IsHeld(In::Action) || item.HitPoints <= 0)
                return false;

            float handY = (float)(item.Pose.Position.y - height);
            bool found = false;
            auto edge = GetCatchEdge(item, OFFSET_RADIUS(LARA_RADIUS), handY, handY - SLOPE_DIFFERENCE,
                handY + SLOPE_DIFFERENCE, found);
            if (!edge)
            {
                if (found)
                    ReleaseHang(item, coll);

                return found;
            }

            SetHangParent(item, *edge, height);
        }

        auto edge = parent.Attractor->GetCollision(parent.PathDistance, item.Pose.Orientation.y);
        SetHangParent(item, edge, height);
        if (!IsHeld(In::Action) || item.HitPoints <= 0 || !IsHangEdge(edge) ||
            !HasHandSupport(edge) || !TestHangSpace(edge, height))
        {
            ReleaseHang(item, coll);
            return true;
        }

        int input = GetShimmyInput();
        if (direction)
        {
            if (input != direction || !TryShimmy(item, edge, direction, height, false))
                item.Animation.TargetState = LS_HANG;

            player.Control.MoveAngle = item.Pose.Orientation.y + direction * ANGLE(90.0f);
            return true;
        }

        if (!CanChooseHangAction(item))
            return true;

        item.Animation.TargetState = LS_HANG;
        if (input && TryShimmy(item, edge, input, height, true))
            return true;

        if (IsHeld(In::Jump) && CanPerformLedgeJump(item, coll))
        {
            item.Animation.TargetState = IsHeld(In::Back) ? LS_JUMP_FORWARD : LS_JUMP_UP;
        }
        else if (IsHeld(In::Forward))
        {
            TryPullUp(item, edge);
        }

        return true;
    }

    bool HandleEdgeCorner(ItemInfo& item, CollisionInfo& coll)
    {
        auto& parent = GetLaraInfo(item).Context.Attractor;
        if (!parent.Attractor)
            return false;

        coll.Setup.EnableObjectPush = false;
        coll.Setup.EnableSpasm = false;
        HandlePlayerAttractorParent(item);
        if (!IsHeld(In::Action) || item.HitPoints <= 0)
        {
            ReleaseHang(item, coll);
            return true;
        }

        if (!TestLastFrame(item))
            return true;

        auto state = GetPlayingCornerState(item);
        bool right = state == LS_SHIMMY_INNER_RIGHT || state == LS_SHIMMY_OUTER_RIGHT ||
            state == LS_SHIMMY_45_INNER_RIGHT || state == LS_SHIMMY_45_OUTER_RIGHT;
        auto edge = parent.Attractor->GetCollision(parent.PathDistance, item.Pose.Orientation.y);
        TryCorner(item, edge, right ? 1 : -1, -GetFrame(item, LA_HANG_IDLE).BoundingBox.Y1, true);
        SetAnimation(&item, LA_HANG_IDLE);
        coll.Setup.PrevPosition = item.Pose.Position;
        return true;
    }
}
