#include "framework.h"
#include "Game/Parenting/ParentingInfo.h"

#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Specific/level.h"

namespace TEN::Parenting
{
    struct AttachedItem
    {
        int Index;
        int Depth;
    };

    static std::vector<AttachedItem> g_AttachedItems = {}; // Attached items, sorted parents before children.
    static bool g_IsDirty = true;

    void MarkDirty()
    {
        g_IsDirty = true;
    }

    void Reset()
    {
        g_AttachedItems.clear();
        g_IsDirty = true;
    }

    void Refresh()
    {
        g_AttachedItems.clear();

        auto& items = g_Level.Items;
        int itemCount = (int)items.size();

        for (int i = 0; i < itemCount; i++)
        {
            auto& item = items[i];

            if (!item.Parenting.IsAttached())
                continue;

            // Detach items with a dead, unused or out of range parent, and skip unused slots.
            if (item.ObjectNumber == ID_NO_OBJECT || (item.Flags & IFLAG_KILLED) ||
                item.Parenting.GetParent() == nullptr)
            {
                item.Parenting.ParentObject = NO_VALUE;
                continue;
            }

            // Walk the parent chain to measure depth and detect cycles.
            int depth = 0;
            int current = i;

            while (depth < itemCount)
            {
                auto* parent = items[current].Parenting.GetParent();
                if (parent == nullptr)
                    break;

                current = parent->Index;
                depth++;
            }

            if (depth >= itemCount)
            {
                // A cycle was detected. Detach the whole chain to break it.
                TENLog("Detached items from a parenting cycle.", LogLevel::Warning);

                current = i;
                int guard = 0;

                while (guard < itemCount)
                {
                    auto& node = items[current];
                    int parentIndex = node.Parenting.ParentObject;

                    node.Parenting.ParentObject = NO_VALUE;

                    if (parentIndex < 0 || parentIndex >= itemCount)
                        break;

                    current = parentIndex;
                    guard++;
                }

                continue;
            }

            g_AttachedItems.push_back(AttachedItem{ i, depth });
        }

        // Sort parents before children so chained attachments propagate in one frame.
        std::sort(g_AttachedItems.begin(), g_AttachedItems.end(),
            [](const AttachedItem& a, const AttachedItem& b)
            {
                return a.Depth < b.Depth;
            });

        g_IsDirty = false;
    }

    void Update()
    {
        if (g_IsDirty)
            Refresh();

        auto& items = g_Level.Items;

        for (const auto& attached : g_AttachedItems)
        {
            auto& item = items[attached.Index];

            if (item.Parenting.IsAttached())
                item.Parenting.Update(item);
        }
    }
}

void ParentingInfo::Attach(ItemInfo& parent)
{
    ParentObject = parent.Index;
    PrevPose = parent.Pose;

    TEN::Parenting::MarkDirty();
}

void ParentingInfo::Detach()
{
    if (!IsAttached())
        return;

    ParentObject = NO_VALUE;

    TEN::Parenting::MarkDirty();
}

ItemInfo* ParentingInfo::GetParent() const
{
    if (ParentObject < 0 || ParentObject >= (int)g_Level.Items.size())
        return nullptr;

    auto& parent = g_Level.Items[ParentObject];

    // Reject unused or killed item slots.
    if (parent.ObjectNumber == ID_NO_OBJECT || (parent.Flags & IFLAG_KILLED))
        return nullptr;

    return &parent;
}

void ParentingInfo::Update(ItemInfo& item)
{
    if (ParentObject == NO_VALUE)
        return;

    auto* parent = GetParent();
    if (parent == nullptr || parent->Index == item.Index)
    {
        Detach();
        return;
    }

    if (PrevPose == parent->Pose)
        return;

    // A snapping parent and an interpolated child would separate for a tick.
    if (parent->DisableInterpolation)
        item.DisableInterpolation = true;

    auto deltaOrient = parent->Pose.Orientation - PrevPose.Orientation;

    // Compute the parent's relative rigid motion between frames in world space.
    // SimpleMath uses row vectors, so the delta rotation is inverse(prev) * new.
    auto prevRotMatrix = PrevPose.Orientation.ToRotationMatrix();
    auto newRotMatrix = parent->Pose.Orientation.ToRotationMatrix();
    auto deltaRotMatrix = prevRotMatrix.Invert() * newRotMatrix;

    // Propagate the parent's motion onto the child's current pose.
    if (deltaOrient.x == 0 && deltaOrient.z == 0)
    {
        // Only yaw changed. Apply it directly to avoid Euler round-trip drift.
        item.Pose.Orientation.y += deltaOrient.y;
    }
    else
    {
        item.Pose.Orientation = EulerAngles(item.Pose.Orientation.ToRotationMatrix() * deltaRotMatrix);
    }

    auto relOffset = (item.Pose.Position - PrevPose.Position).ToVector3();
    item.Pose.Position = parent->Pose.Position + Vector3i(Vector3::Transform(relOffset, deltaRotMatrix));

    if (item.IsLara())
        UpdateLaraRoom(&item, -item.GetObb().Extents.y);
    else
        UpdateItemRoom(item.Index);

    PrevPose = parent->Pose;
}

bool ParentingInfo::IsAttached() const
{
    return ParentObject != NO_VALUE;
}
