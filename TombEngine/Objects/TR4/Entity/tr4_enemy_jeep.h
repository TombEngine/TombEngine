#pragma once

struct ObjectInfo;

namespace TEN::Entities::TR4
{
    void ConfigureEnemyJeepBones(ObjectInfo& object);
    void InitializeEnemyJeep(short itemNumber);
    void EnemyJeepControl(short itemNumber);
}
