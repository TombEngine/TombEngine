#include "framework.h"
#include "Objects/TR4/Entity/tr4_enemy_jeep.h"

#include "Game/Animation/Animation.h"
#include "Game/collision/Point.h"
#include "Game/control/box.h"
#include "Game/control/lot.h"
#include "Game/control/trigger.h"
#include "Game/effects/effects.h"
#include "Game/effects/tomb4fx.h"
#include "Game/itemdata/creature_info.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_one_gun.h"
#include "Game/misc.h"
#include "Game/Setup.h"
#include "Math/Math.h"
#include "Sound/sound.h"
#include "Specific/level.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Point;
using namespace TEN::Math;

namespace TEN::Entities::TR4
{
    enum JeepState
    {
        JEEP_IDLE, JEEP_DRIVE, JEEP_STOP, JEEP_LEFT, JEEP_RIGHT, JEEP_LAND,
        JEEP_DROP, JEEP_JUMP, JEEP_CUSTOM_DROP, JEEP_CUSTOM_JUMP
    };

    // DoExplosiveDamage reads emitter flag 2 to suppress damage to other enemies.
    enum JeepFlag
    {
        SPEED, JUMP_PITCH, NO_FRIENDLY_FIRE, LOCATION, LAST_ACTION, WAIT_RADIUS, GRENADE_TIMER
    };

    static void SetJeepLights(ItemInfo& item, bool braking)
    {
        // The two light pairs have opposite mesh ordering in the TR4 rig.
        item.MeshBits.Clear(braking ? 15 : 14);
        item.MeshBits.Clear(braking ? 16 : 17);
        item.MeshBits.Set(braking ? 14 : 15);
        item.MeshBits.Set(braking ? 17 : 16);

        if (braking)
        {
            auto pos = GetJointPosition(item, 11, Vector3i(0, -144, -1024));
            SpawnDynamicLight(pos.x, pos.y, pos.z, 10, 64, 0, 0);
        }
    }

    static void LaunchJeepGrenade(ItemInfo& item)
    {
        if (!Objects[ID_GRENADE].loaded)
            return;

        short index = CreateItem();
        if (index == NO_VALUE)
            return;

        auto& grenade = g_Level.Items[index];
        grenade.ObjectNumber = ID_GRENADE;
        grenade.Model.Color = NEUTRAL_COLOR;
        grenade.Pose.Orientation = EulerAngles(item.Pose.Orientation.x, item.Pose.Orientation.y + ANGLE(180.0f), 0);
        grenade.Pose.Position = Geometry::TranslatePoint(item.Pose.Position, grenade.Pose.Orientation.y, BLOCK(1), -CLICK(3));
        grenade.RoomNumber = GetPointCollision(grenade.Pose.Position, item.RoomNumber).GetRoomNumber();
        InitializeItem(index);

        const auto& pos = grenade.Pose.Position;
        for (int i = 0; i < 5; i++)
            TriggerGunSmoke(pos.x, pos.y, pos.z, 0, 0, 0, 1, LaraWeaponType::GrenadeLauncher, 32);

        grenade.ItemFlags[0] = (short)(Random::TestProbability(0.75f) ? ProjectileType::Grenade : ProjectileType::FragGrenade);
        grenade.ItemFlags[4] = item.Index + 1;
        grenade.Animation.ActiveState = grenade.Pose.Orientation.x;
        grenade.Animation.TargetState = grenade.Pose.Orientation.y;
        grenade.Animation.RequiredState = NO_VALUE;
        grenade.Animation.Velocity.z = 32.0f;
        grenade.Animation.Velocity.y = -32.0f * phd_sin(grenade.Pose.Orientation.x);
        grenade.HitPoints = 120;
        AddActiveItem(index);
    }

    static void TryJeepGrenade(ItemInfo& item)
    {
        if (item.ItemFlags[GRENADE_TIMER])
            return;

        auto delta = LaraItem->Pose.Position - item.Pose.Position;
        float distance = SQUARE((float)delta.x) + SQUARE((float)delta.z);
        short angle = phd_atan(delta.z, delta.x) - item.Pose.Orientation.y;
        if (distance > SQUARE(BLOCK(2)) && distance < SQUARE(BLOCK(10)) && abs(angle) > ANGLE(112.5f))
        {
            LaunchJeepGrenade(item);
            item.ItemFlags[GRENADE_TIMER] = 150;
        }
    }

    static void AnimateJeep(ItemInfo& item)
    {
        AnimateItem(item);
        auto probe = GetPointCollision(item);
        if (probe.GetRoomNumber() != item.RoomNumber)
            ItemNewRoom(item.Index, probe.GetRoomNumber());

        item.Floor = probe.GetFloorHeight();
    }

    static const AI_OBJECT* GetJeepAction(ItemInfo& item)
    {
        auto& last = item.ItemFlags[LAST_ACTION];
        for (int i = 0; i < g_Level.AIObjects.size(); i++)
        {
            const auto& marker = g_Level.AIObjects[i];
            if (marker.objectNumber != ID_AI_X2 || marker.roomNumber == NO_VALUE ||
                Vector3i::DistanceSquared(item.Pose.Position, marker.pos.Position) > SQUARE(BLOCK(0.75f)))
                continue;

            if (last == i)
                return nullptr;

            last = i;
            return &marker;
        }

        last = NO_VALUE;
        return nullptr;
    }

    static int GetJeepHeight(const ItemInfo& item, int dx, int dz)
    {
        auto pos = item.Pose.Position + Vector3i(dx, 0, dz);
        int height = GetPointCollision(pos, item.RoomNumber).GetFloorHeight();
        return height == NO_HEIGHT ? item.Pose.Position.y + BLOCK(1) : height;
    }

    static int ProbeJeepSide(ItemInfo& item, int dx, int dz, int turn)
    {
        int height = GetJeepHeight(item, dx, dz);
        if (abs(item.Pose.Position.y - height) <= CLICK(3))
            return height;

        item.Pose.Position.x -= dx / 64;
        item.Pose.Position.z -= dz / 64;
        item.Pose.Orientation.y += turn;
        return item.Pose.Position.y;
    }

    static EulerAngles ProbeJeepFloor(ItemInfo& item, int& front, int& rear)
    {
        constexpr auto HALF_TRACK = 682;
        int dx = HALF_TRACK * phd_sin(item.Pose.Orientation.y);
        int dz = HALF_TRACK * phd_cos(item.Pose.Orientation.y);
        int left = ProbeJeepSide(item, -dz, dx, ANGLE(2.0f));
        int right = ProbeJeepSide(item, dz, -dx, -ANGLE(2.0f));
        front = GetJeepHeight(item, dx, dz);
        rear = GetJeepHeight(item, -dx, -dz);

        int y = item.Pose.Position.y;
        int frontHeight = abs(y - front) > CLICK(3) ? y : front;
        int rearHeight = abs(y - rear) > CLICK(3) ? y : rear;
        return EulerAngles(phd_atan(2 * HALF_TRACK, rearHeight - frontHeight), item.Pose.Orientation.y,
            phd_atan(2 * HALF_TRACK, right - left));
    }

    static void UpdateJeepJump(ItemInfo& item, int front, int rear, short& pitch)
    {
        auto& creature = *GetCreatureInfo(&item);
        auto& jumpPitch = item.ItemFlags[JUMP_PITCH];
        creature.LOT.IsJumping = front > item.Floor + CLICK(2);
        if (creature.LOT.IsJumping)
        {
            if (jumpPitch > 0)
            {
                pitch = jumpPitch;
                jumpPitch -= 8;
                item.Pose.Position.y += jumpPitch / 64;
                if (jumpPitch < 0)
                    creature.LOT.IsJumping = false;
            }
            else
            {
                jumpPitch = 2 * pitch;
            }

            if (creature.LOT.IsJumping)
                item.Animation.TargetState = JEEP_DRIVE;
        }
        else if (rear > item.Floor + CLICK(2) && item.Animation.ActiveState != JEEP_LAND)
        {
            jumpPitch = 0;
            SetAnimation(item, 8);
            item.Animation.TargetState = JEEP_DRIVE;
        }
    }

    static void UpdateJeepDrive(ItemInfo& item, short angle, bool stop)
    {
        auto& speed = item.ItemFlags[SPEED];
        if (stop && item.Animation.ActiveState != JEEP_IDLE && item.Animation.ActiveState != JEEP_STOP)
            SetAnimation(item, 1);

        switch (item.Animation.ActiveState)
        {
        case JEEP_IDLE:
        case JEEP_STOP:
            speed = std::max(0, speed - 128);
            SetJeepLights(item, true);
            if (stop)
            {
                item.Animation.TargetState = item.Animation.ActiveState;
            }
            else
            {
                item.Animation.TargetState = item.Animation.RequiredState != NO_VALUE ? item.Animation.RequiredState : JEEP_DRIVE;
            }
            break;

        case JEEP_DRIVE:
            speed = std::min(8704, speed + 37);
            SetJeepLights(item, false);
            if (angle < -256)
            {
                item.Animation.TargetState = JEEP_LEFT;
            }
            else if (angle > 256)
            {
                item.Animation.TargetState = JEEP_RIGHT;
            }
            else
            {
                item.Animation.TargetState = JEEP_DRIVE;
            }
            break;

        case JEEP_LEFT:
        case JEEP_RIGHT:
            item.Animation.TargetState = JEEP_DRIVE;
            speed = std::min(8704, speed + 18);
            break;

        case JEEP_LAND:
            speed = std::max(1184, (int)speed);
            break;
        }
    }

    static const AI_OBJECT* FindJeepTarget(ItemInfo& item)
    {
        int location = item.ItemFlags[LOCATION];
        auto& cached = GetCreatureInfo(&item)->Flags;
        if (cached > 0 && cached <= g_Level.AIObjects.size())
        {
            const auto& marker = g_Level.AIObjects[cached - 1];
            if (marker.triggerFlags == location && marker.roomNumber != NO_VALUE)
                return &marker;
        }

        cached = 0;
        for (int i = 0; i < g_Level.AIObjects.size(); i++)
        {
            const auto& marker = g_Level.AIObjects[i];
            if (marker.roomNumber == NO_VALUE || marker.triggerFlags != location)
                continue;

            if (marker.objectNumber == ID_AI_X1 || marker.objectNumber == ID_AI_FOLLOW)
            {
                if (i < SHRT_MAX)
                    cached = i + 1;

                if (marker.objectNumber == ID_AI_X1)
                    return &marker;
            }
        }

        return cached > 0 ? &g_Level.AIObjects[cached - 1] : nullptr;
    }

    static void RemoveJeep(ItemInfo& item)
    {
        item.Status = ITEM_INVISIBLE;
        RemoveActiveItem(item.Index);
        DisableEntityAI(item.Index);
    }

    static bool ProcessJeepAction(ItemInfo& item)
    {
        const auto* marker = GetJeepAction(item);
        if (!marker)
            return true;

        int action = marker->triggerFlags;
        switch (action)
        {
        case 1:
            LaunchJeepGrenade(item);
            break;

        case 2:
        case 3:
        case 7:
        case 8:
        {
            int state = (action <= 3) ? JEEP_DROP + action - 2 : JEEP_CUSTOM_DROP + action - 7;
            // Stock TR4 has no scripted drop/jump dispatches. Keep its floor physics.
            if (TestStateDispatch(item, state))
                item.Animation.RequiredState = state;

            break;
        }

        case 5:
            RemoveJeep(item);
            return false;

        case 6:
            TestTriggers(marker->pos.Position.x, marker->pos.Position.y, marker->pos.Position.z, marker->roomNumber, true);
            break;

        default:
            if ((action & 0xFF) == 4)
                item.ItemFlags[WAIT_RADIUS] = (action == 4) ? BLOCK(6) : action - 4;
            break;
        }

        return true;
    }

    static bool ReachJeepTarget(ItemInfo& item, const AI_OBJECT& target)
    {
        auto& location = item.ItemFlags[LOCATION];
        const auto& pos = target.pos.Position;
        TestTriggers(pos.x, pos.y, pos.z, target.roomNumber, true);
        TryJeepGrenade(item);

        if (target.flags == 62)
        {
            RemoveJeep(item);
            return false;
        }

        if (target.objectNumber == ID_AI_FOLLOW && Lara.Location < location && item.Animation.ActiveState != JEEP_STOP)
            SetAnimation(item, 1);

        if ((target.flags & 4) && Lara.Location < location)
        {
            item.Pose = target.pos;
            if (target.roomNumber != item.RoomNumber)
                ItemNewRoom(item.Index, target.roomNumber);

            item.ItemFlags[SPEED] = 0;
            return true;
        }

        location++;
        return true;
    }

    static void DriveJeep(ItemInfo& item, short angle, bool stop)
    {
        auto& speed = item.ItemFlags[SPEED];
        if (stop && !speed && !item.Animation.IsAirborne)
        {
            UpdateJeepDrive(item, 0, true);
            AnimateJeep(item);
            return;
        }

        int front, rear;
        auto slope = ProbeJeepFloor(item, front, rear);
        bool scripted = item.Animation.ActiveState >= JEEP_DROP;
        if (!scripted)
        {
            UpdateJeepDrive(item, angle, stop);
            if (!stop)
                UpdateJeepJump(item, front, rear, slope.x);

            if (item.Animation.RequiredState >= JEEP_DROP)
                item.Animation.TargetState = item.Animation.RequiredState;

            item.Pose.Orientation.InterpolateConstant(slope, 256);
            if (!stop || speed)
                speed = std::max(0, speed - (slope.x >> 9) - 2);

            item.Pose.Position.x += (int)(speed * phd_sin(item.Pose.Orientation.y)) >> 6;
            item.Pose.Position.z += (int)(speed * phd_cos(item.Pose.Orientation.y)) >> 6;
            for (auto& rotation : GetCreatureInfo(&item)->JointRotation)
                rotation -= speed;

            if (!stop)
                ClampRotation(item.Pose, angle, speed / 16);
        }

        AnimateJeep(item);
        if (item.Animation.ActiveState >= JEEP_DROP)
        {
            item.Animation.IsAirborne = false;
            item.Animation.Velocity.y = 0.0f;
            return;
        }

        if (item.Floor != NO_HEIGHT && item.Pose.Position.y < item.Floor)
        {
            item.Animation.IsAirborne = true;
        }
        else if (item.Floor != NO_HEIGHT)
        {
            item.Pose.Position.y = item.Floor;
            item.Animation.IsAirborne = false;
            item.Animation.Velocity.y = 0.0f;
        }

        SoundEffect(SFX_TR4_VEHICLE_JEEP_MOVING, &item.Pose, SoundEnvironment::Land, 1.0f + speed / 16384.0f);
    }

    void InitializeEnemyJeep(short itemNumber)
    {
        auto& item = g_Level.Items[itemNumber];
        InitializeCreature(itemNumber);

        SetAnimation(item, 14);
        item.ItemFlags[NO_FRIENDLY_FIRE] = 1;
        item.ItemFlags[LAST_ACTION] = NO_VALUE;
        item.MeshBits.Clear(14);
        item.MeshBits.Clear(17);

        if (item.Status == ITEM_INVISIBLE)
            item.Status = ITEM_NOT_ACTIVE;
    }

    void EnemyJeepControl(short itemNumber)
    {
        if (!CreatureActive(itemNumber))
            return;

        auto& item = g_Level.Items[itemNumber];
        if (item.ItemFlags[GRENADE_TIMER] > 0)
            item.ItemFlags[GRENADE_TIMER]--;

        bool needsVehicle = item.TriggerFlags != 1 && Lara.Context.Vehicle == NO_VALUE;
        if (!needsVehicle && !ProcessJeepAction(item))
            return;

        auto& wait = item.ItemFlags[WAIT_RADIUS];
        if (wait > 0 && Vector3i::DistanceSquared(item.Pose.Position, LaraItem->Pose.Position) <= SQUARE((float)wait))
            wait = 0;

        bool stop = wait > 0 || needsVehicle;
        const auto* target = FindJeepTarget(item);
        short angle = 0;
        if (target && !stop)
        {
            auto destination = target->pos.Position;
            if (!(target->flags & IFLAG_TRIGGERED))
                destination = Geometry::TranslatePoint(destination, target->pos.Orientation.y, CLICK(1));

            auto pivot = Geometry::TranslatePoint(item.Pose.Position, item.Pose.Orientation.y, Objects[item.ObjectNumber].pivotLength);
            auto offset = destination - pivot;
            angle = phd_atan(offset.z, offset.x) - item.Pose.Orientation.y;
            float distance = SQUARE((float)offset.x) + SQUARE((float)offset.z);
            if (distance < SQUARE(BLOCK(1.5f)))
            {
                int location = item.ItemFlags[LOCATION];
                if (!ReachJeepTarget(item, *target))
                    return;

                stop = location == item.ItemFlags[LOCATION];
            }
        }

        DriveJeep(item, angle, stop || !target);
    }
}
