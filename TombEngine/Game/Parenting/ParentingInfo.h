#pragma once

#include "Math/Objects/Pose.h"
#include "Types.h"

struct ItemInfo;

// Describes a one-way parenting relationship in which an item follows a parent item.
struct ParentingInfo
{
    int  ParentObject = NO_VALUE; // Parent item index. NO_VALUE means no parent.
    Pose PrevPose     = Pose::Zero;

    void Attach(ItemInfo& parent);
    void Detach();
    void Update(ItemInfo& item);

    ItemInfo* GetParent() const;
    bool IsAttached() const;
};

namespace TEN::Parenting
{
    void Reset();     // Clears and invalidates the attached item list (call on level load).
    void MarkDirty(); // Invalidates the attached item list so it is rebuilt on next update.
    void Refresh();   // Rebuilds and sorts the attached item list.
    void Update();    // Updates all attached items, parents before children.
}
