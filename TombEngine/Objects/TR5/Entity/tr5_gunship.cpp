#include "framework.h"
#include "Objects/TR5/Entity/tr5_gunship.h"

#include "Scripting/Internal/TEN/Objects/Creature/Creature.h"
#include "Scripting/Internal/TEN/Properties/PropertyHandler.h"
#include "Scripting/Internal/TEN/Properties/PropertyNames.h"
#include "Game/Animation/Animation.h"
#include "Game/camera.h"
#include "Game/collision/Los.h"
#include "Game/collision/collide_item.h"
#include "Game/collision/collide_room.h"
#include "Game/control/box.h"
#include "Game/control/control.h"
#include "Game/control/lot.h"
#include "Game/itemdata/creature_info.h"
#include "Game/items.h"
#include "Game/room.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/control/los.h"
#include "Math/Geometry.h"
#include "Sound/sound.h"
#include "Game/Setup.h"
#include "Game/effects/debris.h"
#include "Specific/level.h"

#include "Game/misc.h"
#include "Game/effects/tomb4fx.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Los;
using namespace TEN::Math;
using namespace TEN::Scripting::Properties;

namespace TEN::Entities::Creatures::TR5
{
	struct GunshipData
	{
		// Orbit/evade: +1 / -1 = direction of travel while evading.
		int Direction = 1;
		bool Initialized = false;

		// Auto-escape: when active, the escape target acts as the move target.
		bool Active = false;
		Vector3 TargetPos = Vector3::Zero;
		int Frames = 0;

		// Cached LOS result heli->shoot target + last test frame.
		int LastTestFrame = -1000000; 
		bool Clear = true;

		// Fire warm-up + first-frame orientation snap.
		int FireFrameCounter = 0;

		// Reset escape state (target gone, fresh timeout window).
		void ResetEscape()
		{
			Active = false;
			TargetPos = Vector3::Zero;
			Frames = 0;
		}
	};

	static GunshipData GunShip;

	enum class GunshipAxis : short
	{
		ZAxis = 0,		// like in TR5 Red alert.
		XAxis = 1,		// Free flying and shooting.		
	};

	enum class GunShipState : short
	{
		FOLLOW = 0,
		IDLE = 1,
		EVADE_NEAR = 2,
		ESCAPE = 3
	};

	// ItemFlags allocation (per heli); [0] and [3] are FREE - [0] is reserved for external code.
	// [1] = CurrentPitch (Rad x 1000)          [2] = CurrentBankAngle (Rad x 1000)
	// [4] = PrevState                          [5] = InertiaTimer
	// [6] = CurrentYSpeed (Units/Frame x 100)  [7] = EvadeActive (0/1)

	void InitializeGunShip(short itemNumber)
	{
		auto* item = &g_Level.Items[itemNumber];
		InitializeCreature(itemNumber);
		item->ItemFlags[3] = PropertyHandler::Get(*item, PropName_StopMovement, false);
	}

	// Behavior constants
	constexpr int FIRE_RATE = 2;
	constexpr int GUNSHIP_DAMAGE = 20; // Damage dealt by gunship to Lara when shooting

	constexpr float MOVEMENT_LERP_SPEED = 4.0f;
	constexpr int INERTIA_FRAMES = 25;
	constexpr float PITCH_LERP_SPEED = 5.0f;
	constexpr float BANK_LERP_SPEED = 3.0f;

	constexpr int MAX_PITCH_DEG = 20;
	constexpr int MAX_BANK_DEG = 15;
	constexpr float MAX_MOVE_SPEED = 64.0f;
	constexpr float FLY_UP_SPEED = 40.0f;
	constexpr float FLY_DOWN_SPEED = 40.0f;

	constexpr int SECTOR_SIZE = 1024;
	constexpr float EVADE_RAISE_HEIGHT = SECTOR_SIZE * 1.5f; // ~1.5 BLOCK, climb while evading so the tail does not touch the ground
	constexpr float HOVER_HEIGHT_OFFSET = SECTOR_SIZE * 2.0f; // Heli hovers ~1.5 sectors above the target so it can aim downward when firing
	constexpr float EVADE_OVERFLY_HEIGHT = SECTOR_SIZE * 3.0f; // Overfly: heli climbs high enough over Lara that the tail stays clear
	constexpr float MOVE_TARGET_REACH_RADIUS = SECTOR_SIZE * 0.5f; // moveTargetPos: one-shot radius (horizontal), after which the escape/move-target state is cleared
	constexpr float ESCAPE_EXCLUDE_RADIUS = SECTOR_SIZE * 2.0f; // Exclusion radius: the last failed escape target is not re-chosen on re-search
	constexpr int MAX_ESCAPE_FRAMES = 280; // Auto-escape: max frames before the escape flight is given up (combat resumes)
	constexpr int LOS_TEST_INTERVAL = FPS; // ~1 second: throttling of the expensive heli->shoot-target LOS test (applies to all distances)
	constexpr auto DAMAGE_LIMITER = 2.0f;

	// Helper: determines the current state based on distance and collisions
	GunShipState DetermineGunShipState(const ItemInfo& item, float horizontalDistance, bool hasMoveTargetPos)
	{
		int minDistance = PropertyHandler::Get(item, PropName_ShootTargetDistance, 3);
		minDistance = minDistance * SECTOR_SIZE;
		int maxShotsRange = minDistance + SECTOR_SIZE;

		if (hasMoveTargetPos)
		{
			// Escape flight: own state (free movement, Y free within room bounds).
			return GunShipState::ESCAPE;
		}

		if (horizontalDistance < minDistance)
			return GunShipState::EVADE_NEAR;

		// Within firing range: always hover steadily, regardless of evade flag or blockage.
		if (horizontalDistance < maxShotsRange)
			return GunShipState::IDLE;

		return GunShipState::FOLLOW;
	}

	// Helper: returns the room a probe position lies in: the current room or a directly
	// connected neighbor room (via portal, from NeighborRoomNumbers). NO_VALUE = outside the
	// valid, connected room geometry (e.g. horizon / open area without a connected room).
	int ResolveProbeRoom(const Vector3& probePos, int startRoomNumber)
	{
		Vector3i probe(probePos.x, probePos.y, probePos.z);
		if (IsPointInRoom(probe, startRoomNumber))
			return startRoomNumber;

		const auto& room = g_Level.Rooms[startRoomNumber];
		for (int neighborRoomNumber : room.NeighborRoomNumbers)
		{
			if (IsPointInRoom(probe, neighborRoomNumber))
				return neighborRoomNumber;
		}

		return NO_VALUE;
	}

	// Helper: direction-independent collision footprint check.
	bool CheckFootprintCollision(const ItemInfo& item, const Vector3& displacement)
	{
		auto& heliFrame = GetFrame(item);
		float bottomMeshY = item.Pose.Position.y + heliFrame.BoundingBox.Y1 + displacement.y;
		float topMeshY = item.Pose.Position.y + heliFrame.BoundingBox.Y2 + displacement.y;
		int bandHeight = (int)(topMeshY - bottomMeshY);
		float midY = (bottomMeshY + topMeshY) / 2.0f;

		float yawCos = cosf(item.Pose.Orientation.y);
		float yawSin = sinf(item.Pose.Orientation.y);
		float posX = item.Pose.Position.x;
		float posZ = item.Pose.Position.z;

		// Grid over the footprint area (local, relative to the pose origin): 4x4 = 16 samples.
		constexpr int FOOTPRINT_GRID = 4;
		float xSpan = (float)heliFrame.BoundingBox.X2 - (float)heliFrame.BoundingBox.X1;
		float zSpan = (float)heliFrame.BoundingBox.Z2 - (float)heliFrame.BoundingBox.Z1;

		for (int gx = 0; gx < FOOTPRINT_GRID; gx++)
		{
			for (int gz = 0; gz < FOOTPRINT_GRID; gz++)
			{
				float fx = (float)gx / (float)(FOOTPRINT_GRID - 1);
				float fz = (float)gz / (float)(FOOTPRINT_GRID - 1);
				float localX = (float)heliFrame.BoundingBox.X1 + fx * xSpan;
				float localZ = (float)heliFrame.BoundingBox.Z1 + fz * zSpan;

				// Yaw rotation (around Y) + world translation + proposed displacement.
				float worldX = posX + (localX * yawCos + localZ * yawSin) + displacement.x;
				float worldZ = posZ + (-localX * yawSin + localZ * yawCos) + displacement.z;

				Vector3 probePos(worldX, midY, worldZ);

				// Point must lie in a valid, connected room (no horizon, no unconnected exterior).
				int probeRoom = ResolveProbeRoom(probePos, item.RoomNumber);
				if (probeRoom == NO_VALUE)
					return true;

				auto pointColl = GetPointCollision(probePos, probeRoom);

				if (pointColl.IsWall())
					return true;

				// Exact penetration: footprint bottom below the floor or top above the ceiling.
				int floorHeight = pointColl.GetFloorHeight();
				int ceilingHeight = pointColl.GetCeilingHeight();
				if (floorHeight != NO_HEIGHT && floorHeight < bottomMeshY)
					return true;
				if (ceilingHeight != NO_HEIGHT && ceilingHeight > topMeshY)
					return true;

				if (abs(ceilingHeight - floorHeight) <= bandHeight)
					return true;
			}
		}

		return false;
	}

	// Sub-stepped collision check: checks the footprint along the
	// full displacement path (x+y+z) in small sub-steps. true = clear.
	bool SweptFootprintClear(const ItemInfo& item, const Vector3& displacement)
	{
		float stepLength = displacement.Length();
		if (stepLength < 1.0f)
			return !CheckFootprintCollision(item, displacement);

		// Sub-steps, max. SECTOR/4, so no wall is flown through during fast movement.
		constexpr float MAX_SUBSTEP = (float)SECTOR_SIZE * 0.25f;
		int steps = (int)(stepLength / MAX_SUBSTEP + 1.0f);

		Vector3 dir = displacement * (1.0f / stepLength);
		for (int i = 1; i <= steps; i++)
		{
			Vector3 offset = dir * (stepLength * ((float)i / (float)steps));
			if (CheckFootprintCollision(item, offset))
				return false;
		}

		return true;
	}

	// Helper: finds a free flight direction near the preferred direction (XZ plane).
	bool FindBestAvoidanceDirection(const ItemInfo& item, const Vector3& preferredDir, float probeDistance, Vector3& outDir)
	{
		// Five candidates in degrees, symmetric around the preferred direction.
		const float candidateAngles[5] = { 0.0f, 45.0f, -45.0f, 90.0f, -90.0f };
		const float RAD_PER_DEG = 0.0174532925f; 

		float bestScore = 1000.0f;
		Vector3 bestDir = preferredDir;
		bool found = false;

		int orbitSide = (GunShip.Direction > 0) ? 1 : -1;

		for (int i = 0; i < 5; i++)
		{
			float theta = candidateAngles[i] * RAD_PER_DEG;
			float cosT = cosf(theta);
			float sinT = sinf(theta);

			// 2D rotation around Y (XZ components only).
			Vector3 cand(preferredDir.x * cosT - preferredDir.z * sinT, 0.0f, preferredDir.x * sinT + preferredDir.z * cosT);
			cand.Normalize();

			if (!SweptFootprintClear(item, cand * probeDistance))
				continue;

			// Scoring: distance to the preferred direction, with a continuity bias toward the last evade side.
			float score = fabsf(candidateAngles[i]);
			int candidateSide = (candidateAngles[i] > 0.0f) ? 1 : ((candidateAngles[i] < 0.0f) ? -1 : 0);
			if (GunShip.Initialized && candidateSide != 0 && candidateSide != orbitSide)
				score += 0.5f;

			if (score < bestScore)
			{
				bestScore = score;
				bestDir = cand;
				found = true;
				if (candidateSide != 0)
					GunShip.Direction = candidateSide;
			}
		}

		if (!found)
			return false;

		GunShip.Initialized = true;
		outDir = bestDir;
		return true;
	}

	bool FindEscapeTarget(const ItemInfo& item, const Vector3& shootTargetPos, float minEscapeDist, const Vector3& excludePos, float excludeRadius, Vector3& outPos)
	{
		Vector3 heliPos = item.Pose.Position.ToVector3();
		float bestScore = 10000000.0f;
		bool found = false;

		// Ring of candidates around the shoot target (horizontal), at the current heli height.
		constexpr int DIRS = 12;
		constexpr float TWO_PI = 6.28318530718f;

		for (int k = 0; k < DIRS; k++)
		{
			float angle = ((float)k / (float)DIRS) * TWO_PI;
			Vector3 cand(
				shootTargetPos.x + cosf(angle) * minEscapeDist,
				heliPos.y,
				shootTargetPos.z + sinf(angle) * minEscapeDist);

			Vector3 disp = cand - heliPos;
			if (disp.Length() < (float)SECTOR_SIZE * 2.0f)
				continue; // too close to the heli, no useful escape point

			// Destination must offer clearance + connected geometry (ResolveProbeRoom + walls/ceiling).
			if (CheckFootprintCollision(item, disp))
				continue;

			if (CheckFootprintCollision(item, disp * 0.33f) ||
				CheckFootprintCollision(item, disp * 0.66f) ||
				CheckFootprintCollision(item, disp * 0.9f))
				continue;

			// LOS: no geometry (wall) may lie between the heli and the escape target - otherwise the
			// escape target is unreachable (flying through walls). FindEscapeTarget then picks the next candidate.
			auto losOrigin = GameVector(heliPos, item.RoomNumber);
			auto losTarget = GameVector(cand, item.RoomNumber);
			if (!LOS(&losOrigin, &losTarget))
				continue;

			if (excludePos != Vector3::Zero)
			{
				float exx = cand.x - excludePos.x;
				float exz = cand.z - excludePos.z;
				if (sqrtf(exx * exx + exz * exz) < excludeRadius)
					continue;
			}

			float score = disp.Length();
			if (score < bestScore)
			{
				bestScore = score;
				outPos = cand;
				found = true;
			}
		}

		return found;
	}

	// Cached LOS test heli->shoot target (geometry check: is a wall in between?).
	bool GetGunShipLosToShootTarget(const ItemInfo& item, int shootTargetNum)
	{
		if (GlobalCounter - GunShip.LastTestFrame < LOS_TEST_INTERVAL)
			return GunShip.Clear;

		GunShip.LastTestFrame = GlobalCounter;

		auto origin = GameVector(item.Pose.Position.ToVector3(), item.RoomNumber);
		auto target = GameVector(g_Level.Items[shootTargetNum].Pose.Position.ToVector3(), g_Level.Items[shootTargetNum].RoomNumber);

		target += GameVector(0, -512, 0, target.RoomNumber);

		auto clamped = target;
		GunShip.Clear = LOS(&origin, &clamped);
		return GunShip.Clear;
	}

	// Helper: computes the distance and direction to the target
	struct GunShipTargetInfo
	{
		float horizontalDistance = 0.0f;
		float verticalDifference = 0.0f;
		Vector3 targetPos;
		bool hasMoveTarget = false;

		void Calculate(ItemInfo* item, ItemInfo* moveTargetItem, const Vector3& moveTargetPos)
		{
			if (moveTargetPos != Vector3::Zero)
			{
				targetPos = moveTargetPos;
				hasMoveTarget = true;
			}
			else
			{
				targetPos = moveTargetItem->Pose.Position.ToVector3();
				hasMoveTarget = false;
			}

			float dx = targetPos.x - item->Pose.Position.x;
			float dz = targetPos.z - item->Pose.Position.z;
			horizontalDistance = sqrtf(dx * dx + dz * dz);

			verticalDifference = item->Pose.Position.y - targetPos.y;
		}
	};

	// Helper: sets the Y position based on ceiling/floor
	void FixYPosition(ItemInfo* item, float currentYSpeed = 0.0f)
	{
		auto& frameData = GetFrame(*item);
		float bottomMeshY = item->Pose.Position.y + frameData.BoundingBox.Y1;
		float topMeshY = item->Pose.Position.y + frameData.BoundingBox.Y2;

		FloorInfo* floorCheck = GetFloor(item->Pose.Position.x, item->Pose.Position.y, item->Pose.Position.z, &item->RoomNumber);
		if (floorCheck != nullptr)
		{
			const int floorHeight = GetFloorHeight(floorCheck, item->Pose.Position.x, item->Pose.Position.y, item->Pose.Position.z);
			const int ceilingHeight = GetCeiling(floorCheck, item->Pose.Position.x, item->Pose.Position.y, item->Pose.Position.z);

			// Guarantee minimum clearance to the floor (NEVER sink into the ground!)
			if (floorHeight != NO_VALUE)
			{
				const int minGroundClearance = SECTOR_SIZE / 4;

				if (bottomMeshY > floorHeight - minGroundClearance)
					item->Pose.Position.y = floorHeight - frameData.BoundingBox.Y1 - minGroundClearance;
			}

			// Guarantee minimum clearance to the ceiling
			if (ceilingHeight != NO_VALUE)
			{
				const int minCeilingClearance = SECTOR_SIZE / 16; 
				if (topMeshY < ceilingHeight + minCeilingClearance)
					item->Pose.Position.y = ceilingHeight + minCeilingClearance - frameData.BoundingBox.Y2;
			}
		}
	}

	// Helper: updates Y movement and orientation in the IDLE state
	void UpdateIdleOrientation(ItemInfo* item, const Vector3& targetPos, float ySpeedTargetGlobal, float& pitchTarget, float& bankTarget)
	{
		if (ySpeedTargetGlobal == 0.0f)
			return;

		auto fwdVec = Vector3(
			cosf(item->Pose.Orientation.x) * sinf(item->Pose.Orientation.y),
			sinf(item->Pose.Orientation.x),
			cosf(item->Pose.Orientation.x) * cosf(item->Pose.Orientation.y));
		fwdVec.Normalize();

		Vector3 toTarget = targetPos - item->Pose.Position.ToVector3();
		toTarget.y = 0.0f;
		toTarget.Normalize();

		float crossY = fwdVec.z * toTarget.x - fwdVec.x * toTarget.z;

		// Pitch based on forward/backward movement
		float dotForward = fwdVec.Dot(toTarget);
		if (dotForward < 0.0f)
			pitchTarget = -(float)DEG_TO_RAD(MAX_PITCH_DEG); // flying backward - pitch back
		else
			pitchTarget = (float)DEG_TO_RAD(MAX_PITCH_DEG); // flying forward - pitch forward

		bankTarget = DEG_TO_RAD(MAX_BANK_DEG) * crossY;
	}

	void CalculatePitchAndBank(const ItemInfo& item, GunShipState state, const Vector3& targetPos, float yDodgingFactor, float& pitchTarget, float& bankTarget)
	{
		switch (state)
		{
		case GunShipState::FOLLOW:
		case GunShipState::ESCAPE:
			pitchTarget = (float)DEG_TO_RAD(MAX_PITCH_DEG);
			break;
		case GunShipState::EVADE_NEAR:
			pitchTarget = -(float)DEG_TO_RAD(MAX_PITCH_DEG);
			break;
		default:
			pitchTarget = 0.0f;
			return;
		}

		auto fwdVec = Vector3(
			cosf(item.Pose.Orientation.x) * sinf(item.Pose.Orientation.y),
			sinf(item.Pose.Orientation.x),
			cosf(item.Pose.Orientation.x) * cosf(item.Pose.Orientation.y));
		fwdVec.Normalize();

		Vector3 toTarget = targetPos - item.Pose.Position.ToVector3();
		toTarget.y = 0.0f;
		toTarget.Normalize();

		float crossY = fwdVec.z * toTarget.x - fwdVec.x * toTarget.z;

		if (state == GunShipState::EVADE_NEAR && yDodgingFactor != 0.0f)
			bankTarget = DEG_TO_RAD(MAX_BANK_DEG) * crossY;
		else
			bankTarget = DEG_TO_RAD(MAX_BANK_DEG) * crossY;
	}

	// Helper: IDLE pitch that aims the tail gun at the target's lower-leg height.
	float CalculateIdlePitch(const ItemInfo& item, const Vector3& targetPos)
	{
		float dx = targetPos.x - item.Pose.Position.x;
		float dz = targetPos.z - item.Pose.Position.z;
		float hDist = sqrtf(dx * dx + dz * dz);
		if (hDist < 1.0f)
			hDist = 1.0f;

		constexpr float LOWER_LEG_OFFSET = SECTOR_SIZE * 0.25f;
		float dy = (targetPos.y - LOWER_LEG_OFFSET) - item.Pose.Position.y;

		float pitch = atan2f(dy, hDist) - (float)DEG_TO_RAD(8.0f);

		constexpr float maxPitch = (float)DEG_TO_RAD(MAX_PITCH_DEG);
		if (pitch > maxPitch)
			pitch = maxPitch;
		if (pitch < 0.0f)
			pitch = 0.0f;
		return pitch;
	}

	bool CanFireShot(ItemInfo* shooter, const Vector3& muzzlePos, const EulerAngles& orientation, float range)
	{
		auto rot = orientation.ToRotationMatrix();
		Vector3 aimed = muzzlePos + Vector3::Transform(Vector3(0.0f, -512.0f, -range * 2), rot);
		auto dir = aimed - muzzlePos;
		float dist = dir.Length();
		dir.Normalize();

		shooter->Collidable = false;
		auto los = GetLosCollision(muzzlePos, shooter->RoomNumber, dir, dist, true, false, true, true);
		shooter->Collidable = true;

		for (auto& itemLos : los.Items)
		{
			if (itemLos.Item == shooter)
				continue;
			return true;
		}

		return !los.Statics.empty();
	}

	void FireShot(ItemInfo* shooter, const Vector3& muzzlePos, const EulerAngles& orientation, float range, int damage, LaraWeaponType weaponType, int sfxID)
	{
		SoundEffect(sfxID, &shooter->Pose, SoundEnvironment::Land, 0.8f);

		auto lightColor = Vector3(Random::GenerateFloat(0.75f, 0.85f), Random::GenerateFloat(0.5f, 0.6f), 0.0f) * 255;
		SpawnDynamicLight(muzzlePos.x, muzzlePos.y, muzzlePos.z, 10, lightColor.x, lightColor.y, lightColor.z);

		TriggerGunShellAt(Vector3i(muzzlePos.x, muzzlePos.y, muzzlePos.z), shooter->RoomNumber, ID_GUNSHELL, weaponType);

		TriggerGunSmoke(muzzlePos.x, muzzlePos.y, muzzlePos.z, 0, 0, 0, 0, weaponType, 16);

		const float aimSpread = BLOCK(0.2f);
		auto rot = orientation.ToRotationMatrix();
		auto origin = GameVector(muzzlePos, shooter->RoomNumber);

		float spreadX = Random::GenerateFloat(-aimSpread, aimSpread);
		float spreadY = Random::GenerateFloat(-aimSpread, aimSpread);
		float spreadZ = Random::GenerateFloat(-aimSpread, aimSpread);
		Vector3 aimedPos = muzzlePos + Vector3::Transform(Vector3(spreadX, spreadY, spreadZ) + Vector3(0.0f, 0.0f, -range * 2), rot);

		auto shotDir = aimedPos - muzzlePos;
		float shotDist = shotDir.Length();
		shotDir.Normalize();

		shooter->Collidable = false;
		auto shotLos = GetLosCollision(muzzlePos, shooter->RoomNumber, shotDir, shotDist, true, false, true, true);
		shooter->Collidable = true;

		TriggerBulletTracer(origin, GameVector(aimedPos, shooter->RoomNumber));

		float bestDist = shotDist;
		bool hitIsItem = false;
		ItemInfo* hitItem = nullptr;
		StaticMesh* hitStatic = nullptr;
		Vector3 hitPos = Vector3::Zero;

		for (auto& itemLos : shotLos.Items)
		{
			if (itemLos.Item == shooter)
				continue;
			if (itemLos.Distance < bestDist)
			{
				bestDist = itemLos.Distance;
				hitIsItem = true;
				hitItem = itemLos.Item;
				hitPos = itemLos.Position;
			}
		}

		for (auto& staticLos : shotLos.Statics)
		{
			if (staticLos.Distance < bestDist)
			{
				bestDist = staticLos.Distance;
				hitIsItem = false;
				hitStatic = staticLos.Static;
				hitPos = staticLos.Position;
			}
		}

		bool hasHit = (hitItem != nullptr || hitStatic != nullptr);

		if (hasHit)
		{
			if (!hitIsItem)
			{
				// Static mesh hit.
				auto* mesh = hitStatic;
				int slot = mesh->Slot;

				if (Statics[slot].shatterType != ShatterType::None)
				{
					mesh->HitPoints -= damage;
					ShatterImpactData.impactDirection = Vector3(0, 0, 0);
					ShatterImpactData.impactLocation = hitPos;
					int shatterRoomNumber = FindRoomNumber(Vector3i(hitPos), mesh->RoomNumber, true);
					ShatterObject(nullptr, mesh, 128, shatterRoomNumber, 0);
					SoundEffect(GetShatterSound(slot), &mesh->Pose);
				}

				GameVector impactPos(hitPos.x, hitPos.y, hitPos.z, origin.RoomNumber);
				TriggerRicochetSpark(impactPos, Random::GenerateAngle());
			}
			else
			{
				// Item hit (creature or object).
				if (hitItem->Index == LaraItem->Index || hitItem->IsCreature())
					DoDamage(hitItem, damage);

				GameVector impactPos(hitPos.x, hitPos.y, hitPos.z, origin.RoomNumber);
				TriggerRicochetSpark(impactPos, Random::GenerateAngle());
			}
		}
		else if (shotLos.Room.IsIntersected)
		{
			// Room geometry hit (wall/floor/ceiling) - ricochet at the hit point.
			hitPos = shotLos.Room.Position;
			GameVector impactPos(hitPos.x, hitPos.y, hitPos.z, shotLos.Room.RoomNumber);
			TriggerRicochetSpark(impactPos, Random::GenerateAngle());
		}
	}

	// Gunship - Original (normal mode, TR5 red-alert behavior)
	void ControlOriginalGunShip(short itemNumber)
	{
		auto* item = &g_Level.Items[itemNumber];

		if (!TriggerActive(item))
			return;

		item->HitPoints = NOT_TARGETABLE;

		SoundEffect(SFX_TR4_HELICOPTER_LOOP, &item->Pose);

		auto playerPos = g_Level.Items[LaraItem->Index].Pose.Position.ToVector3();
		auto pos = GameVector(
			playerPos + Vector3(
				Random::GenerateFloat(-255.0f, 255.0f),
				Random::GenerateFloat(-255.0f, 255.0f),
				Random::GenerateFloat(-255.0f, 255.0f)),
			LaraItem->RoomNumber);

		if (!item->ItemFlags[1] && !item->ItemFlags[2] && !item->ItemFlags[4])
		{
			item->ItemFlags[1] = pos.x / 16;
			item->ItemFlags[2] = pos.y / 16;
			item->ItemFlags[4] = pos.z / 16;
		}

		pos.x = (pos.x + 80 * item->ItemFlags[1]) / 6;
		pos.y = (pos.y + 80 * item->ItemFlags[2]) / 6;
		pos.z = (pos.z + 80 * item->ItemFlags[4]) / 6;

		item->ItemFlags[1] = pos.x / 16;
		item->ItemFlags[2] = pos.y / 16;
		item->ItemFlags[4] = pos.z / 16;

		short movementAxis = PropertyHandler::Get(*item, PropName_HorizontalVelocity, (short)GunshipAxis::XAxis);

		if (movementAxis == (short)GunshipAxis::ZAxis)
			item->Pose.Position.z += (pos.z - item->Pose.Position.z) / 32;
		else
			item->Pose.Position.x += (pos.x - item->Pose.Position.x) / 32;
		item->Pose.Position.y += (pos.y - item->Pose.Position.y - 256) / 32;

		float maxShotsRange = PropertyHandler::Get(item, PropName_ShootTargetDistance, 3);
		maxShotsRange = maxShotsRange * SECTOR_SIZE;
		auto muzzlePos = GetJointPosition(item, 8, Vector3i::Zero).ToVector3();

		Vector3i randomOffset(
			Random::GenerateInt(-125, 125),
			Random::GenerateInt(-125, 125),
			Random::GenerateInt(-125, 125));
		auto laraPos = GetJointPosition(LaraItem, LM_HIPS, randomOffset).ToVector3();
		laraPos.y += 125;

		auto aimPoint = 3.0f * laraPos - 2.0f * item->Pose.Position.ToVector3();
		auto fireOrientation = Geometry::GetOrientToPoint(muzzlePos, aimPoint);
		fireOrientation.y += ANGLE(180.0f);

		float distanceToLara = Vector3::Distance(item->Pose.Position.ToVector3(), laraPos);
		bool inRange = distanceToLara <= maxShotsRange;

		if (inRange)
			item->MeshBits |= 0x100;
		else
			item->MeshBits &= 0xFEFF;

		if (inRange && GlobalCounter % FIRE_RATE == 0)
			FireShot(item, muzzlePos, fireOrientation, maxShotsRange, GUNSHIP_DAMAGE, LaraWeaponType::HK, SFX_TR4_HK_FIRE);

		AnimateItem(item);
	}

	void ControlGunShip(short itemNumber)
	{
		auto* item = &g_Level.Items[itemNumber];

		if (!TriggerActive(item))
			return;

		if (!CreatureActive(itemNumber))
			return;

		SoundEffect(SFX_TR4_HELICOPTER_LOOP, &item->Pose);

		item->ItemFlags[0] = PropertyHandler::Get(*item, PropName_AttackType, false);

		if (item->ItemFlags[0] == 1)
		{
			ControlOriginalGunShip(itemNumber);
			return;
		}

		if (item->HitPoints <= 0)
		{
			ExplodingDeath(itemNumber, BODY_DO_EXPLOSION | BODY_NO_BOUNCE);
			DisableEntityAI(itemNumber);
			KillItem(itemNumber);

			item->Flags |= 1;
			item->Status = ITEM_DEACTIVATED;

			TriggerExplosionSparks(item->Pose.Position.x, item->Pose.Position.y - CLICK(3), item->Pose.Position.z, 3, -2, 0, item->RoomNumber);
			for (int i = 0; i < 2; i++)
				TriggerExplosionSparks(item->Pose.Position.x, item->Pose.Position.y - CLICK(3), item->Pose.Position.z, 3, -1, 0, item->RoomNumber);

			SoundEffect(SFX_TR4_EXPLOSION1, &item->Pose, SoundEnvironment::Land, 1.5f);
			SoundEffect(SFX_TR4_EXPLOSION2, &item->Pose);
		}

		int shootTargetNum = PropertyHandler::Get(*item, PropName_EnemyTarget, LaraItem->Index);
		bool hasShootTarget = (shootTargetNum >= 0);

		Vector3 moveTargetPos = (Vector3)PropertyHandler::Get(*item, PropName_GoToTarget, Vec3());
		bool hasLuaTarget = (moveTargetPos != Vector3::Zero);

		if (!hasLuaTarget && GunShip.Active)
		{
			moveTargetPos = GunShip.TargetPos;

			if (++GunShip.Frames > MAX_ESCAPE_FRAMES)
			{
				GunShip.ResetEscape();
				item->ItemFlags[3] = 0;
				moveTargetPos = Vector3::Zero;
			}
		}

		bool hasMoveTargetPos = (moveTargetPos != Vector3::Zero);

		item->ItemFlags[3] = PropertyHandler::Get(*item, PropName_StopMovement, item->ItemFlags[3]);

		if (hasMoveTargetPos)
		{
			float dmx = moveTargetPos.x - item->Pose.Position.x;
			float dmz = moveTargetPos.z - item->Pose.Position.z;
			if (sqrtf(dmx * dmx + dmz * dmz) < MOVE_TARGET_REACH_RADIUS)
			{
				GunShip.ResetEscape();
				hasMoveTargetPos = false;
				moveTargetPos = Vector3::Zero;

				if (hasLuaTarget)
				{
					// Lua target reached: clear the property + latch the stop flag (heli parks & hovers/shoots).
					item->Properties.Set(PropName_GoToTarget, Vec3());
					item->ItemFlags[3] = 1;
				}
			}
		}

		ItemInfo* moveTargetItem = hasMoveTargetPos ? nullptr : LaraItem.Get();
		if (!hasMoveTargetPos && hasShootTarget)
			moveTargetItem = &g_Level.Items[shootTargetNum];

		int minDistance = PropertyHandler::Get(item, PropName_ShootTargetDistance, 3);
		minDistance = minDistance * SECTOR_SIZE;
		int maxShotsRange = minDistance + SECTOR_SIZE;

		GunShipTargetInfo targetInfo;
		targetInfo.Calculate(item, moveTargetItem, moveTargetPos);

		float yDiff = targetInfo.verticalDifference;
		float horizontalDist = targetInfo.horizontalDistance;

		GunShipState currentState = DetermineGunShipState(*item, horizontalDist, hasMoveTargetPos);

		if (item->ItemFlags[3] == 1)
			currentState = GunShipState::IDLE;

		int prevStates = item->ItemFlags[4];
		int inertiaTimer = item->ItemFlags[5];

		if (prevStates != (int)currentState && !item->ItemFlags[7])
		{
			inertiaTimer = INERTIA_FRAMES;
			item->ItemFlags[4] = (int)currentState;
			item->ItemFlags[5] = INERTIA_FRAMES;
		}

		if (currentState == GunShipState::EVADE_NEAR && !item->ItemFlags[7] && horizontalDist < SECTOR_SIZE * 3 && yDiff >= -SECTOR_SIZE * 6)
			item->ItemFlags[7] = 1;

		if (item->ItemFlags[7] && horizontalDist > maxShotsRange && currentState != GunShipState::EVADE_NEAR)
		{
			item->ItemFlags[7] = 0;
			inertiaTimer = 0;
			item->ItemFlags[5] = 0;
		}

		if (item->ItemFlags[7] && currentState != GunShipState::ESCAPE)
			currentState = GunShipState::EVADE_NEAR;

		bool engaging = (currentState == GunShipState::FOLLOW || currentState == GunShipState::IDLE);
			if (engaging && hasShootTarget && shootTargetNum >= 0 && !GetGunShipLosToShootTarget(*item, shootTargetNum))
			currentState = GunShipState::IDLE;

		if (engaging && hasShootTarget && shootTargetNum >= 0 && Lara.Control.WaterStatus == WaterStatus::Underwater)
			currentState = GunShipState::IDLE;

		float currentYSpeed = item->ItemFlags[6] / 100.0f;
		const float yLerpAlpha = 1.0f / powf(2.0f, MOVEMENT_LERP_SPEED);
		const int minYDiff = SECTOR_SIZE;

		float ySpeedTargetIdle = 0.0f;
		Vector3 targetPosIdle = targetInfo.targetPos;

		float targetSpeed = 0.0f;
		float idleTargetY = 0.0f;
		switch (currentState)
		{
			case GunShipState::FOLLOW:
			targetSpeed = hasMoveTargetPos ? MAX_MOVE_SPEED : (horizontalDist > maxShotsRange) ? MAX_MOVE_SPEED : MAX_MOVE_SPEED * 0.25f;

			if (hasMoveTargetPos)
				idleTargetY = moveTargetPos.y;
			else
				idleTargetY = targetPosIdle.y - HOVER_HEIGHT_OFFSET;
			if (fabsf(item->Pose.Position.y - idleTargetY) > minYDiff)
				ySpeedTargetIdle = (idleTargetY > item->Pose.Position.y) ? FLY_DOWN_SPEED : -FLY_UP_SPEED;
			currentYSpeed += (ySpeedTargetIdle - currentYSpeed) * yLerpAlpha;
			
			break;

			case GunShipState::IDLE:
			targetSpeed = 0.0f;

				if (Lara.Control.WaterStatus == WaterStatus::Underwater)
				{
					ySpeedTargetIdle = 0.0f;
				}
				else
				{
					idleTargetY = targetPosIdle.y - HOVER_HEIGHT_OFFSET;
					if (fabsf(item->Pose.Position.y - idleTargetY) > minYDiff)
						ySpeedTargetIdle = (idleTargetY > item->Pose.Position.y) ? FLY_DOWN_SPEED : -FLY_UP_SPEED;
				}
			currentYSpeed += (ySpeedTargetIdle - currentYSpeed) * yLerpAlpha;
			
			break;

			case GunShipState::EVADE_NEAR:
			{
			targetSpeed = MAX_MOVE_SPEED * 2.5f;

				float evadeTargetY = targetPosIdle.y - EVADE_RAISE_HEIGHT;
				if (fabsf(item->Pose.Position.y - evadeTargetY) > minYDiff)
					ySpeedTargetIdle = (evadeTargetY > item->Pose.Position.y) ? FLY_DOWN_SPEED : -FLY_UP_SPEED;
				else
					ySpeedTargetIdle = 0.0f;
			
			currentYSpeed += (ySpeedTargetIdle - currentYSpeed) * yLerpAlpha;
			break;
			}

			case GunShipState::ESCAPE:
			targetSpeed = MAX_MOVE_SPEED;

			idleTargetY = moveTargetPos.y;
			if (fabsf(item->Pose.Position.y - idleTargetY) > minYDiff)
				ySpeedTargetIdle = (idleTargetY > item->Pose.Position.y) ? FLY_DOWN_SPEED : -FLY_UP_SPEED;
			currentYSpeed += (ySpeedTargetIdle - currentYSpeed) * yLerpAlpha;
			break;
		}

		if (item->ItemFlags[3] == 1)
			currentYSpeed = 0.0f;

		if (inertiaTimer > 0)
		{
			targetSpeed *= 0.15f;
			inertiaTimer--;
			item->ItemFlags[5] = inertiaTimer;
		}

		float currentPitch = item->ItemFlags[1] / 1000.0f;
		float pitchRatio = fabsf(currentPitch) / ((float)MAX_PITCH_DEG * DEG_TO_RAD(1.0f));
		float currentSpeed = (currentState == GunShipState::ESCAPE) ? targetSpeed : targetSpeed * pitchRatio;
		bool isMoving = currentSpeed > 1.0f;

		EulerAngles targetOrient;
		if (hasShootTarget && shootTargetNum >= 0)
			targetOrient = Geometry::GetOrientToPoint(item->Pose.Position.ToVector3(), g_Level.Items[shootTargetNum].Pose.Position.ToVector3());
		else
			targetOrient = Geometry::GetOrientToPoint(item->Pose.Position.ToVector3(), targetInfo.targetPos);

		float pitchTarget = 0.0f;
		float bankTarget = 0.0f;
		switch (currentState)
		{
			case GunShipState::FOLLOW:
			pitchTarget = (float)DEG_TO_RAD(MAX_PITCH_DEG);
			CalculatePitchAndBank(*item, currentState, targetInfo.targetPos, 0.0f, pitchTarget, bankTarget);
			break;

			case GunShipState::ESCAPE:
			pitchTarget = (float)DEG_TO_RAD(MAX_PITCH_DEG);
			CalculatePitchAndBank(*item, currentState, targetInfo.targetPos, 0.0f, pitchTarget, bankTarget);
			break;

			case GunShipState::EVADE_NEAR:
			pitchTarget = -(float)DEG_TO_RAD(MAX_PITCH_DEG);
			CalculatePitchAndBank(*item, currentState, targetInfo.targetPos, 0.0f, pitchTarget, bankTarget);
			break;

			case GunShipState::IDLE:
			pitchTarget = CalculateIdlePitch(*item, targetInfo.targetPos);
			bankTarget = 0.0f;
			break;

			default:
			pitchTarget = 0.0f;
			bankTarget = 0.0f;
			break;
		}

		Vector3 moveDir(0.0f, 0.0f, 0.0f);
		if (horizontalDist > 1.0f)
		{
			moveDir = Vector3(targetInfo.targetPos.x - item->Pose.Position.x, 0.0f, targetInfo.targetPos.z - item->Pose.Position.z);
			moveDir = moveDir * (1.0f / horizontalDist);
			if (currentState == GunShipState::EVADE_NEAR)
				moveDir = -moveDir;
		}

		bool blocked = false;
		bool overfly = false;

		if (isMoving && horizontalDist > 1.0f && currentState != GunShipState::FOLLOW && currentState != GunShipState::ESCAPE)
		{
			float probeDistance = (currentSpeed > (float)SECTOR_SIZE) ? currentSpeed : (float)SECTOR_SIZE;

			if (!SweptFootprintClear(*item, moveDir * probeDistance))
			{
				Vector3 avoidDir = moveDir;
				if (!FindBestAvoidanceDirection(*item, moveDir, probeDistance, avoidDir))
				{
					if (SweptFootprintClear(*item, moveDir * probeDistance + Vector3(0.0f, -EVADE_OVERFLY_HEIGHT, 0.0f)))
						overfly = true;
					else
						blocked = true;
				}
				else
				{
					moveDir = avoidDir;
				}
			}
			else if (!SweptFootprintClear(*item, moveDir * probeDistance * 2.0f))
			{
				currentSpeed *= 0.5f;
			}

			if (overfly)
			{
				Vector3 overPoint = item->Pose.Position.ToVector3() + moveDir * probeDistance;
				overPoint.y = targetInfo.targetPos.y - EVADE_OVERFLY_HEIGHT;
				targetOrient = Geometry::GetOrientToPoint(item->Pose.Position.ToVector3(), overPoint);
			}
		}

		if (isMoving && !blocked && currentState != GunShipState::FOLLOW && currentState != GunShipState::ESCAPE)
		{
			Vector3 finalDisplacement = moveDir * currentSpeed;
			if (overfly)
				finalDisplacement += Vector3(0.0f, -EVADE_OVERFLY_HEIGHT, 0.0f);

			if (!SweptFootprintClear(*item, finalDisplacement))
				blocked = true;
		}

		if (blocked)
		{
			const GunShipState blockedState = currentState;

			currentSpeed = 0.0f;

			currentState = GunShipState::IDLE;

			if (blockedState == GunShipState::EVADE_NEAR && hasShootTarget && shootTargetNum >= 0)
			{
				Vector3 escapeTarget = Vector3::Zero;
				if (FindEscapeTarget(*item, g_Level.Items[shootTargetNum].Pose.Position.ToVector3(), (float)(maxShotsRange + SECTOR_SIZE), GunShip.TargetPos, ESCAPE_EXCLUDE_RADIUS, escapeTarget))
				{
					GunShip.Active = true;
					GunShip.TargetPos = escapeTarget;
					GunShip.Frames = 0; // New target - fresh timeout window (otherwise Frames carries over from the reset).
					item->ItemFlags[7] = 0; // Reset the evade flag so the ESCAPE state is not forced to EVADE_NEAR.
				}
			}

			FixYPosition(item);

			pitchTarget = 0.0f;
			bankTarget = 0.0f;

			AnimateItem(item);

			blocked = CheckFootprintCollision(*item, moveDir * SECTOR_SIZE);
			
			if (!blocked)
			{
				currentState = GunShipState::IDLE;
			}
			else
			{
				currentState = GunShipState::IDLE;
				currentSpeed = 0.0f;
			}
		}

		if (!blocked)
		{
			switch (currentState)
			{
			case GunShipState::FOLLOW:
			case GunShipState::ESCAPE:
				CalculatePitchAndBank(*item, currentState, targetInfo.targetPos, 0.0f, pitchTarget, bankTarget);
				break;
			case GunShipState::EVADE_NEAR:
				pitchTarget = -(float)DEG_TO_RAD(MAX_PITCH_DEG);
				CalculatePitchAndBank(*item, currentState, targetInfo.targetPos, 0.0f, pitchTarget, bankTarget);
				break;
			case GunShipState::IDLE:
				pitchTarget = CalculateIdlePitch(*item, targetInfo.targetPos);
				bankTarget = 0.0f;
				break;
			default:
				pitchTarget = 0.0f;
				bankTarget = 0.0f;
				break;
			}

			if (isMoving)
			{
				float moveDist = currentSpeed;

				switch (currentState)
				{
					case GunShipState::FOLLOW:
					if (horizontalDist > 1.0f)
					{
						item->Pose.Position.x += (int)(moveDir.x * moveDist);
						item->Pose.Position.z += (int)(moveDir.z * moveDist);
					}

					if (item->ItemFlags[7])
					{
						float targetY = hasMoveTargetPos ? moveTargetPos.y : moveTargetItem->Pose.Position.y;
						if (fabsf(item->Pose.Position.y - targetY) < SECTOR_SIZE)
							item->ItemFlags[7] = 0;
					}

					break;

					case GunShipState::EVADE_NEAR:
					if (horizontalDist > 1.0f)
					{
						item->Pose.Position.x += (int)(moveDir.x * moveDist);
						item->Pose.Position.z += (int)(moveDir.z * moveDist);
					}

					break;

					case GunShipState::ESCAPE:
					if (horizontalDist > 1.0f)
					{
						item->Pose.Position.x += (int)(moveDir.x * moveDist);
						item->Pose.Position.z += (int)(moveDir.z * moveDist);
					}

					break;
				}

				if (currentState != GunShipState::IDLE)
				{
					short newRoomNum = GetPointCollision(item->Pose.Position, item->RoomNumber).GetRoomNumber();
					if (newRoomNum != item->RoomNumber)
						ItemNewRoom(itemNumber, newRoomNum);
				}
			}
		}

		if (!blocked)
		{
			int yDelta = (int)currentYSpeed;
			if (overfly)
			{
				float overflyTargetY = targetInfo.targetPos.y - EVADE_OVERFLY_HEIGHT;
				float dy = overflyTargetY - (float)item->Pose.Position.y;
				yDelta = (fabsf(dy) > 1.0f) ? ((dy < 0.0f) ? -FLY_UP_SPEED : FLY_DOWN_SPEED) : 0;
			}
			if (yDelta != 0 && CheckFootprintCollision(*item, Vector3(0.0f, (float)yDelta, 0.0f)))
				yDelta = 0;

			item->Pose.Position.y += yDelta;

			FixYPosition(item);

			if (currentState != GunShipState::IDLE)
				UpdateIdleOrientation(item, targetInfo.targetPos, currentYSpeed, pitchTarget, bankTarget);

			const float pitchLerpAlpha = 1.0f / powf(2.0f, PITCH_LERP_SPEED);
			const float bankLerpAlpha = 1.0f / powf(2.0f, BANK_LERP_SPEED);

			float currentPitch = item->ItemFlags[1] / 1000.0f;
			float currentBankAngle = item->ItemFlags[2] / 1000.0f;

			currentPitch += (pitchTarget - currentPitch) * pitchLerpAlpha;
			currentBankAngle += (bankTarget - currentBankAngle) * bankLerpAlpha;

			item->ItemFlags[1] = (short)(currentPitch * 1000.0f);
			item->ItemFlags[2] = (short)(currentBankAngle * 1000.0f);

			if (!isMoving)
			{
				if (currentState != GunShipState::IDLE)
				{
					currentPitch *= 0.95f;
					currentBankAngle *= 0.95f;
					item->ItemFlags[1] = (short)(currentPitch * 1000.0f);
					item->ItemFlags[2] = (short)(currentBankAngle * 1000.0f);
				}

				if (fabsf(currentYSpeed) > 0.1f)
					currentYSpeed += (-currentYSpeed) * 0.1f;
				else
					currentYSpeed *= 0.95f;
			}

			float lerpAlpha = 1.0f / powf(2.0f, 3);
			if (GunShip.FireFrameCounter == 1)
				lerpAlpha = 1.0f;

			EulerAngles orientResult = targetOrient;
			orientResult.y += ANGLE(180.0f);

			constexpr float RAD_TO_SHORTS = (float)(65536.0 / (2.0 * PI));
			orientResult.x = (short)(currentPitch * RAD_TO_SHORTS);
			orientResult.z = (short)(currentBankAngle * RAD_TO_SHORTS);

			item->Pose.Orientation = EulerAngles::Lerp(item->Pose.Orientation, orientResult, lerpAlpha);

			if (GetFloor(item->Pose.Position.x, item->Pose.Position.y, item->Pose.Position.z, &item->RoomNumber) != nullptr)
				GetCeiling(GetFloor(item->Pose.Position.x, item->Pose.Position.y, item->Pose.Position.z, &item->RoomNumber), item->Pose.Position.x, item->Pose.Position.y, item->Pose.Position.z);

			GunShip.FireFrameCounter++;

			CollisionInfo coll{};
			auto collObjects = GetCollidedObjects(*item, true, true);

			if (!collObjects.Statics.empty())
			{
				for (const StaticMesh* staticMesh : collObjects.Statics)
					ItemPushStatic(item, *staticMesh, &coll);
			}

			int shootHdx = 0.0f, shootHdz = 0.0f, shootHLen = 0.0f;
			if (hasShootTarget && shootTargetNum >= 0)
			{
				shootHdx = g_Level.Items[shootTargetNum].Pose.Position.x - item->Pose.Position.x;
				shootHdz = g_Level.Items[shootTargetNum].Pose.Position.z - item->Pose.Position.z;
				shootHLen = sqrtf(shootHdx * shootHdx + shootHdz * shootHdz);
			}

			const bool hasShootTargetInRange = hasShootTarget && shootHLen <= maxShotsRange;

			if (hasShootTargetInRange)
			{
				auto muzzleJoint = GetJointPosition(item, 8, Vector3i::Zero);
				auto muzzlePos = muzzleJoint.ToVector3();
				auto fireOrientation = EulerAngles(item->Pose.Orientation.x + ANGLE(8.0f), item->Pose.Orientation.y, item->Pose.Orientation.z);
				bool canFire = CanFireShot(item, muzzlePos, fireOrientation, maxShotsRange);

				if (canFire)
				{
					if (GunShip.FireFrameCounter > FIRE_RATE)
						item->MeshBits |= 0x100;
					else
						item->MeshBits &= 0xFEFF;
				}

				if (canFire && (GlobalCounter % FIRE_RATE) == 0 && GunShip.FireFrameCounter > FIRE_RATE)
					FireShot(item, muzzlePos, fireOrientation, maxShotsRange, GUNSHIP_DAMAGE, LaraWeaponType::HK, SFX_TR4_HK_FIRE);
			}
			else
			{
				item->MeshBits &= 0xFEFF;
			}

			item->ItemFlags[6] = (short)(currentYSpeed * 100.0f);

			AnimateItem(item);
		}
	}

	void HitGunship(ItemInfo& target, ItemInfo& source, std::optional<GameVector> pos, int damage, bool isExplosive, int jointIndex)
	{
		const auto& player = *GetLaraInfo(&source);

		if (player.Control.Weapon.GunType == LaraWeaponType::Uzi ||	player.Control.Weapon.GunType == LaraWeaponType::HK || player.Control.Weapon.GunType == LaraWeaponType::Revolver)
			DefaultItemHit(target, source, pos, damage / DAMAGE_LIMITER, isExplosive, jointIndex);
		else
			DefaultItemHit(target, source, pos, damage, isExplosive, jointIndex);
	}
}
