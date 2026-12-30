#pragma once

#include "Game/collision/Attractor.h"

namespace TEN::Collision::Attractor
{
    // Sweep a grip past one candidate segment. Reach is measured forward from the grip
    // and depth down from it. The caller supplies the approach side and interaction rules.
    std::optional<AttractorCollisionData> GetForwardAttractorCatch(const AttractorCollisionData& candidate,
        const Vector3& previous, const Vector3& current, short approachAngle, float reach, float depth);
}
