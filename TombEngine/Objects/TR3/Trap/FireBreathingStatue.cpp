#include "framework.h"
#include "Objects/TR3/Trap/FireBreathingStatue.h"

#include "Game/Animation/Animation.h"
#include "Game/control/trigger.h"
#include "Game/effects/tomb4fx.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Math/Math.h"
#include "Scripting/Internal/TEN/Properties/PropertyHandler.h"
#include "Scripting/Internal/TEN/Properties/PropertyNames.h"
#include "Sound/sound.h"
#include "Specific/level.h"

using namespace TEN::Animation;
using namespace TEN::Scripting::Properties;

namespace TEN::Entities::Traps
{
	constexpr auto FIRE_BREATHING_STATUE_EMITTER_JOINT = 6;   // Muzzle joint (original TR3 spawns from joint 7).
	constexpr auto FIRE_BREATHING_STATUE_DURATION      = 90;  // frames (~3 seconds).
	constexpr auto FIRE_BREATHING_STATUE_FLAME_SPEED   = 156; // Max spray strength, adjustable.
	constexpr auto FIRE_BREATHING_STATUE_SPEED_RAMP    = 10;  // Speed increment per frame (ramp-up), adjustable.
	constexpr auto FIRE_BREATHING_STATUE_UPWARD_TILT   = 12;   // Degrees. Original TR3 has no tilt; the flame drifts up via particle gravity.

	enum FireBreathingStatueState
	{
		FIRE_BREATHING_STATUE_STATE_IDLE = 0,
		FIRE_BREATHING_STATUE_STATE_WINDUP = 1,
		FIRE_BREATHING_STATUE_STATE_SHOOTING = 2,
	};

	enum FireBreathingStatueAnim
	{
		FIRE_BREATHING_STATUE_ANIM_IDLE = 0,
		FIRE_BREATHING_STATUE_ANIM_WINDUP = 1,
		FIRE_BREATHING_STATUE_ANIM_SHOOTING = 2,
	};

	// Original TR3 culls the flame when Lara is farther than 16 blocks away.
	static bool IsLaraInRange(const ItemInfo& item)
	{
		int dx = LaraItem->Pose.Position.x - item.Pose.Position.x;
		int dz = LaraItem->Pose.Position.z - item.Pose.Position.z;

		return dx >= -BLOCK(16) && dx <= BLOCK(16) && dz >= -BLOCK(16) && dz <= BLOCK(16);
	}

	static Vector3i GetHorizontalSprayVelocity(const ItemInfo& item, int emitterJointID, int speed)
	{
		auto origin = GetJointPosition(item, emitterJointID, Vector3i(0, 0, 0)).ToVector3();
		auto ax = GetJointPosition(item, emitterJointID, Vector3i(1, 0, 0)).ToVector3() - origin;
		auto ay = GetJointPosition(item, emitterJointID, Vector3i(0, 1, 0)).ToVector3() - origin;
		auto az = GetJointPosition(item, emitterJointID, Vector3i(0, 0, 1)).ToVector3() - origin;

		auto rootOrigin = GetJointPosition(item, 0, Vector3i(0, 0, 0)).ToVector3();
		auto worldDir = GetJointPosition(item, 0, Vector3i(1, 0, 0)).ToVector3() - rootOrigin;
		worldDir.y = 0;
		worldDir.Normalize();

		auto tiltRad = (float)FIRE_BREATHING_STATUE_UPWARD_TILT * RADIAN;
		worldDir = worldDir * cos(tiltRad) + Vector3(0, -1, 0) * sin(tiltRad);
		worldDir.Normalize();

		// Solve M * localVel = worldDir * speed for localVel (M = emitter joint's world transform).
		// For orthogonal axes this is exact: localVel.x = (ax . worldDir) / |ax|^2 * speed, et cetera.
		constexpr auto MIN_AXIS_LEN_SQ = 1.0f;

		auto axSq = ax.Dot(ax);
		auto aySq = ay.Dot(ay);
		auto azSq = az.Dot(az);

		auto localVel = Vector3(
			ax.Dot(worldDir) * (float)speed / (axSq < MIN_AXIS_LEN_SQ ? MIN_AXIS_LEN_SQ : axSq),
			ay.Dot(worldDir) * (float)speed / (aySq < MIN_AXIS_LEN_SQ ? MIN_AXIS_LEN_SQ : aySq),
			az.Dot(worldDir) * (float)speed / (azSq < MIN_AXIS_LEN_SQ ? MIN_AXIS_LEN_SQ : azSq)
		);

		return Vector3i((int)localVel.x, (int)localVel.y, (int)localVel.z);
	}

	void InitializeFireBreathingStatue(short itemNumber)
	{
		auto& item = g_Level.Items[itemNumber];
		SetAnimation(item, FIRE_BREATHING_STATUE_ANIM_WINDUP);
		item.ItemFlags[0] = FIRE_BREATHING_STATUE_DURATION;
		item.ItemFlags[1] = FIRE_BREATHING_STATUE_EMITTER_JOINT;
	}

	void FireBreathingStatueControl(short itemNumber)
	{
		auto& item = g_Level.Items[itemNumber];

		switch (item.Animation.ActiveState)
		{
			case FIRE_BREATHING_STATUE_STATE_IDLE:
				if (TriggerActive(&item))
					item.Animation.TargetState = FIRE_BREATHING_STATUE_STATE_WINDUP;
				break;

			case FIRE_BREATHING_STATUE_STATE_WINDUP:
				if (TriggerActive(&item))
				{
					item.ItemFlags[0] = PropertyHandler::Get(item, PropName_EffectDuration, FIRE_BREATHING_STATUE_DURATION);
					item.ItemFlags[1] = PropertyHandler::Get(item, PropName_EffectMeshID, FIRE_BREATHING_STATUE_EMITTER_JOINT);
					item.ItemFlags[2] = 0; // Reset speed for the ramp-up.

				}
				else
					item.Animation.TargetState = FIRE_BREATHING_STATUE_STATE_IDLE;
				break;

			case FIRE_BREATHING_STATUE_STATE_SHOOTING:
				if (TriggerActive(&item))
				{
					item.ItemFlags[1] = PropertyHandler::Get(item, PropName_EffectMeshID, FIRE_BREATHING_STATUE_EMITTER_JOINT);

					// Ramp-up: speed ramps from 0 up to max.
					if (item.ItemFlags[2] < FIRE_BREATHING_STATUE_FLAME_SPEED)
						item.ItemFlags[2] += FIRE_BREATHING_STATUE_SPEED_RAMP;

					SoundEffect(SFX_TR4_FLAME_EMITTER, &item.Pose);

					if (IsLaraInRange(item))
						ThrowFire(itemNumber, item.ItemFlags[1], Vector3i(0, 0, 0), GetHorizontalSprayVelocity(item, item.ItemFlags[1], item.ItemFlags[2]));

					if (item.ItemFlags[0] > 0)
						item.ItemFlags[0]--;
					else
						item.Animation.TargetState = FIRE_BREATHING_STATUE_STATE_WINDUP;
				}
				else
					item.Animation.TargetState = FIRE_BREATHING_STATUE_STATE_IDLE;
				break;
		}

		AnimateItem(&item);
	}
}
