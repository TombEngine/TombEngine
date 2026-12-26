#include "framework.h"
#include "Game/collision/AttractorCatch.h"

namespace TEN::Collision::Attractor
{
    std::optional<AttractorCollisionData> GetForwardAttractorCatch(const AttractorCollisionData& candidate,
        const Vector3& previous, const Vector3& current, short approachAngle, float reach, float depth)
    {
        auto* path = candidate.Attractor;
        if (!path || reach <= 0.0f || depth < 0.0f)
            return std::nullopt;

        // Clip the frame to the time from first reach to crossing the attractor plane.
        auto normal = EulerAngles(0, approachAngle, 0).ToDirection();
        float before = (candidate.Intersection - previous).Dot(normal);
        float after = (candidate.Intersection - current).Dot(normal);
        float advance = before - after;
        if (advance <= EPSILON || before < 0.0f || after > reach)
            return std::nullopt;

        auto start = Vector3::Lerp(previous, current, std::max(0.0f, (before - reach) / advance));
        auto end = Vector3::Lerp(previous, current, std::min(1.0f, before / advance));

        // Reproject both ends onto the same segment. Its height can change during an oblique approach.
        float range = reach + depth + Vector3::Distance(start, end);
        auto last = path->GetCollision(end, range, approachAngle, candidate.SegmentID);
        if (!last)
            return std::nullopt;

        float endGap = last->Intersection.y - end.y;
        if (endGap >= 0.0f && endGap <= depth && last->Distance2D <= reach)
            return last;

        auto first = path->GetCollision(start, range, approachAngle, candidate.SegmentID);
        if (!first)
            return std::nullopt;

        float startGap = first->Intersection.y - start.y;
        if (startGap >= 0.0f && startGap <= depth && first->Distance2D <= reach)
            return first;

        // A fast jump can pass through the entire grip window between samples.
        if (std::min(startGap, endGap) > 0.0f || std::max(startGap, endGap) < 0.0f || startGap == endGap)
            return std::nullopt;

        auto grip = Vector3::Lerp(start, end, startGap / (startGap - endGap));
        auto hit = path->GetCollision(grip, range, approachAngle, candidate.SegmentID);
        if (!hit || hit->Distance2D > reach || abs(hit->Intersection.y - grip.y) > 1.0f)
            return std::nullopt;

        return hit;
    }
}
