#include "framework.h"
#include "Objects/Generic/Object/Ladder.h"

#include "Game/collision/collide_item.h"
#include "Game/collision/collide_room.h"
#include "Game/collision/Interaction.h"
#include "Game/collision/sphere.h"
#include "Game/control/box.h"
#include "Game/control/control.h"
#include "Game/control/lot.h"
#include "Game/Hud/Hud.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/Lara/lara_struct.h"
#include "Game/Lara/lara_tests.h"
#include "Math/Math.h"
#include "Objects/game_object_ids.h"
#include "Renderer/Renderer.h"
#include "Specific/Input/Input.h"
#include "Specific/level.h"
#include "Specific/trutils.h"

using namespace TEN::Collision::Interaction;
using namespace TEN::Collision::Sphere;
using namespace TEN::Input;
using namespace TEN::Math;
using namespace TEN::Renderer;
using namespace TEN::Utils;

// NOTES:
// TriggerFlags:
//	1: is double-sided.

namespace TEN::Entities::Generic
{
	constexpr auto LADDER_STEP_HEIGHT = CLICK(0.5f);
	constexpr auto PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD = LARA_LEAN_MAX;

	// Largest vertical offset an air grab may apply. The grab bypasses gravity and snaps her straight onto
	// the rung, so a bigger offset would read as a teleport.
	constexpr auto AIR_GRAB_SNAP_DIST_MAX = CLICK(1);

	enum class LadderMountType
	{
		None,
		TopFront,
		TopBack,
		TopFrontBack,
		TopBackBack,
		Front,
		Back,
		Left,
		Right,
		JumpUp,
		JumpUpBack,
		JumpReach,
		JumpReachBack,
		Water,
		WaterBack
	};

	enum class LadderMountContext
	{
		Air,
		Ground,
		Water
	};

	const auto LadderMountedPlayerStates = std::vector<int>
	{
		LS_LADDER_IDLE,
		LS_LADDER_UP,
		LS_LADDER_DOWN,
		LS_LADDER_SWITCH_SIDE_LEFT,
		LS_LADDER_SWITCH_SIDE_RIGHT,
		LS_LADDER_HANG,
		LS_LADDER_HANG_UP,
		LS_LADDER_HANG_DOWN
	};
	const auto LadderGroundedMountPlayerStates = std::vector<int>
	{
		LS_IDLE,
		LS_TURN_LEFT_SLOW,
		LS_TURN_RIGHT_SLOW,
		LS_TURN_LEFT_FAST,
		LS_TURN_RIGHT_FAST,
		LS_WALK_FORWARD,
		LS_RUN_FORWARD
	};
	const auto LadderAirborneMountPlayerStates = std::vector<int>
	{
		LS_REACH,
		LS_JUMP_UP
	};
	const auto LadderWaterMountPlayerStates = std::vector<int>
	{
		LS_ONWATER_IDLE,
		LS_ONWATER_FORWARD,
		LS_ONWATER_BACK,
		LS_ONWATER_LEFT,
		LS_ONWATER_RIGHT
	};

	const auto LadderMountedOffset2D = Vector3i(0, 0, -LARA_RADIUS * 1.5f);
	const auto LadderMountedOffsetBack2D = Vector3i(0, 0, LARA_RADIUS * 1.5f);

	const auto LadderMountedOffsetTopFront2D = Vector3i(0, 0, 137.0f);
	const auto LadderMountedOffsetTopBack2D = Vector3i(0, 0, 165.0f);
	const auto LadderMountedOffsetTopFrontBack2D = Vector3i(0, 0, -137.0f);
	const auto LadderMountedOffsetTopBackBack2D = Vector3i(0, 0, -165.0f);
	const auto LadderInteractBounds2D = GameBoundingBox(
		-BLOCK(0.25f), BLOCK(0.25f),
		0, 0,
		-BLOCK(3 / 8.0f), BLOCK(3 / 8.0f));
	const auto LadderInteractBox2D = LadderInteractBounds2D.ToBoundingOrientedBox(Pose::Zero);

	// Side mount interaction box. Sits beside the ladder (local +X) so a player standing
	// against the ladder's edge is picked up instead of one standing in front of it.
	const auto LadderInteractRightBounds2D = GameBoundingBox(
		BLOCK(0.25f), BLOCK(0.75f),
		-CLICK(2), -CLICK(1),
		-BLOCK(3 / 8.0f), 0);
	const auto LadderInteractRightBox2D = LadderInteractRightBounds2D.ToBoundingOrientedBox(Pose::Zero);

	// Side mount interaction box. Sits beside the ladder (local -X).
	const auto LadderInteractLeftBounds2D = GameBoundingBox(
		-BLOCK(0.75f), -BLOCK(0.25f),
		-CLICK(2), -CLICK(1),
		-BLOCK(3 / 8.0f), 0);
	const auto LadderInteractLeftBox2D = LadderInteractLeftBounds2D.ToBoundingOrientedBox(Pose::Zero);

	const auto LadderMountTopFrontBasis = InteractionBasis(
		LadderMountedOffsetTopFront2D,
		EulerAngles(0, ANGLE(180.0f), 0),
		LadderInteractBox2D,
		std::pair(
			EulerAngles(-PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, ANGLE(180.0f) - LARA_GRAB_THRESHOLD, -PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD),
			EulerAngles(PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, ANGLE(180.0f) + LARA_GRAB_THRESHOLD, PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD)));

	const auto LadderMountTopBackBasis = InteractionBasis(
		LadderMountedOffsetTopBack2D,
		LadderInteractBox2D,
		std::pair(
			EulerAngles(-PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, -LARA_GRAB_THRESHOLD, -PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD),
			EulerAngles(PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, LARA_GRAB_THRESHOLD, PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD)));

	// Back-side top mounts. A double-sided ladder can be mounted over the top from either face; these are
	// the mirrored counterparts of the front-side top mounts and reuse the same animations.
	const auto LadderMountTopFrontBackBasis = InteractionBasis(
		LadderMountedOffsetTopFrontBack2D,
		LadderInteractBox2D,
		std::pair(
			EulerAngles(-PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, -LARA_GRAB_THRESHOLD, -PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD),
			EulerAngles(PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, LARA_GRAB_THRESHOLD, PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD)));

	const auto LadderMountTopBackBackBasis = InteractionBasis(
		LadderMountedOffsetTopBackBack2D,
		EulerAngles(0, ANGLE(180.0f), 0),
		LadderInteractBox2D,
		std::pair(
			EulerAngles(-PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, ANGLE(180.0f) - LARA_GRAB_THRESHOLD, -PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD),
			EulerAngles(PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, ANGLE(180.0f) + LARA_GRAB_THRESHOLD, PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD)));

	const auto LadderMountFrontBasis = InteractionBasis(
		LadderMountedOffset2D,
		LadderInteractBox2D,
		std::pair(
			EulerAngles(-PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, -LARA_GRAB_THRESHOLD, -PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD),
			EulerAngles(PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, LARA_GRAB_THRESHOLD, PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD)));

	const auto LadderMountBackBasis = InteractionBasis(
		LadderMountedOffsetBack2D,
		EulerAngles(0, ANGLE(180.0f), 0),
		LadderInteractBox2D,
		std::pair(
			EulerAngles(-PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, ANGLE(180.0f) - LARA_GRAB_THRESHOLD, -PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD),
			EulerAngles(PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, ANGLE(180.0f) + LARA_GRAB_THRESHOLD, PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD)));

	const auto LadderMountLeftBasis = InteractionBasis(
		LadderMountedOffset2D + Vector3i(-BLOCK(0.25f), 0, 0),
		EulerAngles(0, ANGLE(90.0f), 0),
		LadderInteractLeftBox2D,
		std::pair(
			EulerAngles(-PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, ANGLE(90.0f) - LARA_GRAB_THRESHOLD, -PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD),
			EulerAngles(PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, ANGLE(90.0f) + LARA_GRAB_THRESHOLD, PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD)));

	const auto LadderMountRightBasis = InteractionBasis(
		LadderMountedOffset2D + Vector3i(BLOCK(0.25f), 0, 0),
		EulerAngles(0, ANGLE(-90.0f), 0),
		LadderInteractRightBox2D,
		std::pair(
			EulerAngles(-PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, ANGLE(-90.0f) - LARA_GRAB_THRESHOLD, -PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD),
			EulerAngles(PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, ANGLE(-90.0f) + LARA_GRAB_THRESHOLD, PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD)));

	// Bounds must be queried from the object rather than the item: an item's AnimObjectID is only armed by
	// its own Initialize() call, so probing a neighbour that hasn't been initialized yet would return empty
	// bounds, silently dropping it from the stack.
	static GameBoundingBox GetLadderBounds(const ItemInfo& ladderItem)
	{
		return GameBoundingBox(ladderItem.ObjectNumber);
	}

	LadderObject::LadderObject(int itemNumber)
	{
		constexpr auto ALIGN_XZ_TOLERANCE = BLOCK(0.25f);
		constexpr auto ALIGN_YAW_TOLERANCE = ANGLE(5.0f);

		auto& ladderItem = g_Level.Items[itemNumber];
		auto bounds = GetLadderBounds(ladderItem);

		int topY = bounds.Y1;
		int bottomY = bounds.Y2;
		short lowestItemNumber = itemNumber;

		// The stack is probed from the item list directly
		for (int i = 0; i < g_Level.NumItems; i++)
		{
			auto& item = g_Level.Items[i];

			if (item.ObjectNumber != ID_LADDER_ONE_SIDED &&
				item.ObjectNumber != ID_LADDER_DOUBLE_SIDED)
			{
				continue;
			}

			int relX = item.Pose.Position.x - ladderItem.Pose.Position.x;
			int relY = item.Pose.Position.y - ladderItem.Pose.Position.y;
			int relZ = item.Pose.Position.z - ladderItem.Pose.Position.z;
			int relYaw = Geometry::GetShortestAngle(item.Pose.Orientation.y, ladderItem.Pose.Orientation.y);

			// Only merge ladders that are horizontally aligned. A double-sided ladder is symmetric, so a
			// stacked item flipped 180 degrees still occupies the same column; a one-sided ladder is not.
			bool isDoubleSidedPair = (item.ObjectNumber == ID_LADDER_DOUBLE_SIDED &&
				ladderItem.ObjectNumber == ID_LADDER_DOUBLE_SIDED);

			short flippedYaw = (short)(item.Pose.Orientation.y + ANGLE(180.0f));
			bool isYawAligned = (abs(relYaw) <= ALIGN_YAW_TOLERANCE ||
				(isDoubleSidedPair &&
					abs(Geometry::GetShortestAngle(flippedYaw, ladderItem.Pose.Orientation.y)) <= ALIGN_YAW_TOLERANCE));

			bool isAligned = (abs(relX) <= ALIGN_XZ_TOLERANCE &&
				abs(relZ) <= ALIGN_XZ_TOLERANCE &&
				isYawAligned);

			if (!isAligned)
				continue;

			// Merge the neighbour's vertical extents into this ladder's local space.
			auto itemBounds = GetLadderBounds(item);
			topY = std::min(topY, relY + itemBounds.Y1);

			if ((relY + itemBounds.Y2) > bottomY)
			{
				bottomY = relY + itemBounds.Y2;
				lowestItemNumber = item.Index;
			}
		}

		// Rebase the extents on the lowest ladder item of the stack.
		int baseShift = g_Level.Items[lowestItemNumber].Pose.Position.y - ladderItem.Pose.Position.y;

		_baseItemNumber = lowestItemNumber;
		_topY = topY - baseShift;
		_bottomY = bottomY - baseShift;
		_isDoubleSided = (ladderItem.ObjectNumber == ID_LADDER_DOUBLE_SIDED);

		// A double-sided ladder is symmetric under 180 degrees, so a stacked item may be flipped and its
		// own yaw is ambiguous. Normalize it to the base item's yaw so front/back mounts resolve against a
		// single consistent reference.
		if (_isDoubleSided)
			ladderItem.Pose.Orientation.y = g_Level.Items[_baseItemNumber].Pose.Orientation.y;
	}

	int LadderObject::GetBaseItemNumber() const
	{
		return _baseItemNumber;
	}

	bool LadderObject::IsDoubleSided() const
	{
		return _isDoubleSided;
	}

	int LadderObject::GetHeight() const
	{
		return _bottomY -_topY;
	}

	Vector3i LadderObject::GetBasePosition() const
	{
		auto pos = g_Level.Items[_baseItemNumber].Pose.Position;
		pos.y += _bottomY;
		return pos;
	}

	Vector3i LadderObject::GetTopPosition() const
	{
		auto pos = g_Level.Items[_baseItemNumber].Pose.Position;
		pos.y += _topY;
		return pos;
	}

	int LadderObject::GetAttachmentHeight(int positionY, int topOffset) const
	{
		constexpr int STEP = (int)LADDER_STEP_HEIGHT;

		// Never grab above the height where the top dismount can fire. Both values are in the same (world)
		// space, so the limit does not need to be rebased onto the requested position.
		int topGrabY = GetTopPosition().y + topOffset;
		int targetY = std::max(positionY, topGrabY);

		// Re-anchor the result to the grid.
		int output = (int)RoundToStep((float)targetY, (float)STEP);

		// Global height. Callers convert it to the collided item's space via (result - itemY).
		return output;
	}

	bool LadderObject::IsHeightWithin(int positionY) const
	{
		int topY = GetTopPosition().y;
		int baseY = GetBasePosition().y;

		return (positionY >= topY && positionY <= baseY);
	}

	LadderObject& GetLadderObject(const ItemInfo& item)
	{
		return (LadderObject&)item.Data;
	}

	void InitializeLadder(short itemNumber)
	{
		auto& ladderItem = g_Level.Items[itemNumber];

		ladderItem.Data = LadderObject(itemNumber);

		AddActiveItem(itemNumber);
	}

	static void DrawLadderDebug(ItemInfo& ladderItem)
	{
		// Draw stack bounds. Only the base item of the stack draws them, so overlapping ladders don't produce duplicate boxes.
		const auto& ladder = GetLadderObject(ladderItem);
		if (ladderItem.Index != ladder.GetBaseItemNumber())
			return;

		const auto& baseItem = g_Level.Items[ladder.GetBaseItemNumber()];
		auto baseBounds = GameBoundingBox(&baseItem);

		int topRelY = ladder.GetTopPosition().y - baseItem.Pose.Position.y;
		int bottomRelY = ladder.GetBasePosition().y - baseItem.Pose.Position.y;

		auto stackBounds = GameBoundingBox(baseBounds.X1, baseBounds.X2, topRelY, bottomRelY, baseBounds.Z1, baseBounds.Z2);
		auto stackBox = stackBounds.ToBoundingOrientedBox(baseItem.Pose);
		g_Renderer.AddDebugBox(stackBox, Vector4(0, 1, 0, 1), RendererDebugPage::None);
	}

	static bool TestLadderMount(const ItemInfo& ladderItem, const ItemInfo& playerItem, LadderMountContext context)
	{
		const auto& player = GetLaraInfo(playerItem);

		// 1) Check ladder usability.
		if (ladderItem.Flags & IFLAG_INVISIBLE)
			return false;

		// 2) Check hand status.
		if (player.Control.HandStatus != HandStatus::Free)
			return false;

		// 3) Test active player state for the requested mount context.
		switch (context)
		{
		default:
		case LadderMountContext::Ground:
			if (!TestState(playerItem.Animation.ActiveState, LadderGroundedMountPlayerStates))
				return false;
			break;

		case LadderMountContext::Air:
			if (!playerItem.Animation.IsAirborne ||
				!TestState(playerItem.Animation.ActiveState, LadderAirborneMountPlayerStates))
			{
				return false;
			}
			break;

		case LadderMountContext::Water:
			if (player.Control.WaterStatus != WaterStatus::TreadWater ||
				!TestState(playerItem.Animation.ActiveState, LadderWaterMountPlayerStates) ||
				!GetLadderObject(ladderItem).IsHeightWithin(playerItem.Pose.Position.y))
			{
				return false;
			}
			break;
		}

		// 4) Test for input action. Grounded and water mounts need a FRESH Action press, so simply
		// holding Action (e.g. straight after a top dismount or after surfacing) doesn't immediately
		// re-mount. An airborne grab may hold Action from the jump, and an in-progress walk-to-ladder
		// interaction keeps its mount.
		bool isInteracting = (context == LadderMountContext::Ground &&
			player.Control.IsMoving && player.Context.InteractedItem == ladderItem.Index);
		if (!isInteracting)
		{
			bool hasInput = (context == LadderMountContext::Air) ? IsHeld(In::Action) : IsClicked(In::Action);
			if (!hasInput)
				return false;
		}

		// TODO: Assess whether ladder is in front.

		return true;
	}

	// The air grab snaps her onto the rung resolved by GetAttachmentHeight, so only allow it while that
	// rung is close enough to her current height.
	static bool TestLadderAirGrabReach(const LadderObject& ladder, const ItemInfo& playerItem)
	{
		int attachmentY = ladder.GetAttachmentHeight(playerItem.Pose.Position.y, LARA_HEIGHT_STRETCH + LADDER_STEP_HEIGHT);

		return (abs(attachmentY - playerItem.Pose.Position.y) <= AIR_GRAB_SNAP_DIST_MAX);
	}

	static LadderMountType GetLadderMountType(ItemInfo& ladderItem, const ItemInfo& playerItem)
	{
		auto bounds = GameBoundingBox(&ladderItem);
		auto boundsExtension = GameBoundingBox(0, 0, bounds.Y1, bounds.Y2 + LADDER_STEP_HEIGHT, 0, 0).ToBoundingOrientedBox(Pose::Zero);
		auto airBoundsExtension = GameBoundingBox(0, 0, bounds.Y1, bounds.Y2 + LARA_HEIGHT_STRETCH - LADDER_STEP_HEIGHT, 0, 0).ToBoundingOrientedBox(Pose::Zero);

		// Air mounts. Front face, and back face when double-sided.
		if (TestLadderMount(ladderItem, playerItem, LadderMountContext::Air))
		{
			if (playerItem.Animation.Velocity.y <= 0.0f)
				return LadderMountType::None;

			// Reject grabs that would need a large vertical snap.
			if (!TestLadderAirGrabReach(GetLadderObject(ladderItem), playerItem))
				return LadderMountType::None;

			bool isJumpUp = (playerItem.Animation.ActiveState == LS_JUMP_UP);

			if (TestInteraction(playerItem, ladderItem, LadderMountFrontBasis, airBoundsExtension))
				return (isJumpUp ? LadderMountType::JumpUp : LadderMountType::JumpReach);

			if (GetLadderObject(ladderItem).IsDoubleSided() &&
				TestInteraction(playerItem, ladderItem, LadderMountBackBasis, airBoundsExtension))
			{
				return (isJumpUp ? LadderMountType::JumpUpBack : LadderMountType::JumpReachBack);
			}

			return LadderMountType::None;
		}

		// Water mount. Front face, and back face when double-sided.
		if (TestLadderMount(ladderItem, playerItem, LadderMountContext::Water))
		{
			if (TestInteraction(playerItem, ladderItem, LadderMountFrontBasis, boundsExtension))
				return LadderMountType::Water;

			if (GetLadderObject(ladderItem).IsDoubleSided() &&
				TestInteraction(playerItem, ladderItem, LadderMountBackBasis, boundsExtension))
			{
				return LadderMountType::WaterBack;
			}

			return LadderMountType::None;
		}

		// Ground mounts.
		if (!TestLadderMount(ladderItem, playerItem, LadderMountContext::Ground))
			return LadderMountType::None;

		// Top mounts. On a double-sided ladder the player can be on either face; front is local -Z.
		// The stack top is used rather than the collided item's own bounds, because a segment's bounds
		// depend on how the object was modelled and can place its "top" at the floor she stands on.
		auto& ladderStack = GetLadderObject(ladderItem);
		int stackTopWorldY = ladderStack.GetTopPosition().y;
		if (abs(playerItem.Pose.Position.y - stackTopWorldY) <= LADDER_STEP_HEIGHT)
		{
			bool isFrontSide = true;
			if (GetLadderObject(ladderItem).IsDoubleSided())
			{
				auto deltaPos = (playerItem.Pose.Position - ladderItem.Pose.Position).ToVector3();
				auto invRotMatrix = ladderItem.Pose.Orientation.ToRotationMatrix().Invert();
				auto relPos = Vector3::Transform(deltaPos, invRotMatrix);
				isFrontSide = (relPos.z > 0);
			}

			if (isFrontSide)
			{
				if (TestInteraction(playerItem, ladderItem, LadderMountTopFrontBasis, boundsExtension))
					return LadderMountType::TopFront;

				if (TestInteraction(playerItem, ladderItem, LadderMountTopBackBasis, boundsExtension))
					return LadderMountType::TopBack;
			}
			else
			{
				if (TestInteraction(playerItem, ladderItem, LadderMountTopFrontBackBasis, boundsExtension))
					return LadderMountType::TopFrontBack;

				if (TestInteraction(playerItem, ladderItem, LadderMountTopBackBackBasis, boundsExtension))
					return LadderMountType::TopBackBack;
			}
		}

		// Front mount.
		if (TestInteraction(playerItem, ladderItem, LadderMountFrontBasis, boundsExtension))
			return LadderMountType::Front;

		if (GetLadderObject(ladderItem).IsDoubleSided() &&
			TestInteraction(playerItem, ladderItem, LadderMountBackBasis, boundsExtension))
		{
			return LadderMountType::Back;
		}

		if (TestInteraction(playerItem, ladderItem, LadderMountLeftBasis, boundsExtension))
			return LadderMountType::Left;

		if (TestInteraction(playerItem, ladderItem, LadderMountRightBasis, boundsExtension))
			return LadderMountType::Right;

		return LadderMountType::None;
	}

	static void SetPlayerLadderMountInteraction(ItemInfo& interactor, ItemInfo&)
	{
		SetAnimation(&interactor, LA_LADDER_MOUNT_FRONT);
		interactor.Animation.IsAirborne = false;
	}

	static void SetPlayerLadderMountRightInteraction(ItemInfo& interactor, ItemInfo&)
	{
		SetAnimation(&interactor, LA_LADDER_MOUNT_RIGHT);
		interactor.Animation.IsAirborne = false;
	}

	static void SetPlayerLadderMountLeftInteraction(ItemInfo& interactor, ItemInfo&)
	{
		SetAnimation(&interactor, LA_LADDER_MOUNT_LEFT);
		interactor.Animation.IsAirborne = false;
	}

	static void SetPlayerLadderMountTopFrontInteraction(ItemInfo& interactor, ItemInfo&)
	{
		SetAnimation(&interactor, LA_LADDER_MOUNT_TOP_FRONT);
		interactor.Animation.IsAirborne = false;
	}

	static void SetPlayerLadderMountTopBackInteraction(ItemInfo& interactor, ItemInfo&)
	{
		SetAnimation(&interactor, LA_LADDER_MOUNT_TOP_BACK);
		interactor.Animation.IsAirborne = false;
	}

	static void SetPlayerLadderAirGrabInteraction(ItemInfo& interactor, ItemInfo&)
	{
		SetAnimation(&interactor, LA_LADDER_MOUNT_JUMP_UP, 0, 4);
		interactor.Animation.IsAirborne = false;
	}

	static void SetPlayerLadderAirReachInteraction(ItemInfo& interactor, ItemInfo&)
	{
		SetAnimation(&interactor, LA_LADDER_MOUNT_JUMP_REACH);
		interactor.Animation.IsAirborne = false;
	}

	static void SetPlayerLadderMountWaterInteraction(ItemInfo& interactor, ItemInfo&)
	{
		auto& player = GetLaraInfo(interactor);

		SetAnimation(&interactor, LA_LADDER_MOUNT_WATER);

		// She is leaving the water to grab the ladder.
		player.Control.WaterStatus = WaterStatus::Dry;
		interactor.Animation.IsAirborne = false;
	}

	static void HandleLadderMount(ItemInfo& ladderItem, ItemInfo& playerItem, LadderMountType mountType)
	{
		auto& player = *GetLaraInfo(&playerItem);

		// Avoid interference if already interacting.
		if (playerItem.OffsetBlend.IsActive)
			player.Context.InteractedItem = ladderItem.Index;

		auto bounds = GameBoundingBox(&ladderItem);

		// Top mounts latch onto the top of the stack, matching the mount detection.
		int topRelY = GetLadderObject(ladderItem).GetTopPosition().y - ladderItem.Pose.Position.y;

		switch (mountType)
		{
		default:
		case LadderMountType::None:
			return;

		case LadderMountType::TopFront:
		{
			auto extraPosOffset = Vector3i(0, topRelY, bounds.Z1);
			SetInteraction(playerItem, ladderItem, LadderMountTopFrontBasis, SetPlayerLadderMountTopFrontInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}

		case LadderMountType::TopBack:
		{
			auto extraPosOffset = Vector3i(0, topRelY, bounds.Z1);
			SetInteraction(playerItem, ladderItem, LadderMountTopBackBasis, SetPlayerLadderMountTopBackInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}

		case LadderMountType::TopFrontBack:
		{
			auto extraPosOffset = Vector3i(0, topRelY, bounds.Z2);
			SetInteraction(playerItem, ladderItem, LadderMountTopFrontBackBasis, SetPlayerLadderMountTopFrontInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}

		case LadderMountType::TopBackBack:
		{
			auto extraPosOffset = Vector3i(0, topRelY, bounds.Z2);
			SetInteraction(playerItem, ladderItem, LadderMountTopBackBackBasis, SetPlayerLadderMountTopBackInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}

		case LadderMountType::Front:
		{
			// Walk to the ladder at her own height. The walk target takes its Y from the collided segment's
			// origin, which may sit at a different level, dragging her vertically and aborting the walk.
			auto extraPosOffset = Vector3i(0, playerItem.Pose.Position.y - ladderItem.Pose.Position.y, bounds.Z1);
			SetInteraction(playerItem, ladderItem, LadderMountFrontBasis, SetPlayerLadderMountInteraction, InteractionBasisType::Walk, extraPosOffset);
			break;
		}

		case LadderMountType::Back:
		{
			auto extraPosOffset = Vector3i(0, playerItem.Pose.Position.y - ladderItem.Pose.Position.y, bounds.Z2);
			SetInteraction(playerItem, ladderItem, LadderMountBackBasis, SetPlayerLadderMountInteraction, InteractionBasisType::Walk, extraPosOffset);
			break;
		}

		case LadderMountType::Left:
		{
			auto& ladder = GetLadderObject(ladderItem);
			int attachmentY = ladder.GetAttachmentHeight(playerItem.Pose.Position.y);
			auto extraPosOffset = Vector3i(0, attachmentY - ladderItem.Pose.Position.y, bounds.Z1);
			SetInteraction(playerItem, ladderItem, LadderMountLeftBasis, SetPlayerLadderMountLeftInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}

		case LadderMountType::Right:
		{
			auto& ladder = GetLadderObject(ladderItem);
			int attachmentY = ladder.GetAttachmentHeight(playerItem.Pose.Position.y);
			auto extraPosOffset = Vector3i(0, attachmentY - ladderItem.Pose.Position.y, bounds.Z1);
			SetInteraction(playerItem, ladderItem, LadderMountRightBasis, SetPlayerLadderMountRightInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}

		case LadderMountType::JumpUp:
		{
			auto& ladder = GetLadderObject(ladderItem);

			// Snap her feet to the rung closest to her current height.
			int attachmentY = ladder.GetAttachmentHeight(playerItem.Pose.Position.y, LARA_HEIGHT_STRETCH + LADDER_STEP_HEIGHT);
			auto extraPosOffset = Vector3i(0, attachmentY - ladderItem.Pose.Position.y, bounds.Z1);

			SetInteraction(playerItem, ladderItem, LadderMountFrontBasis, SetPlayerLadderAirGrabInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}

		case LadderMountType::JumpUpBack:
		{
			auto& ladder = GetLadderObject(ladderItem);

			// Snap her feet to the rung closest to her current height.
			int attachmentY = ladder.GetAttachmentHeight(playerItem.Pose.Position.y, LARA_HEIGHT_STRETCH + LADDER_STEP_HEIGHT);
			auto extraPosOffset = Vector3i(0, attachmentY - ladderItem.Pose.Position.y, bounds.Z2);

			SetInteraction(playerItem, ladderItem, LadderMountBackBasis, SetPlayerLadderAirGrabInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}
		case LadderMountType::JumpReach:
		{
			auto& ladder = GetLadderObject(ladderItem);

			// Snap her feet to the rung closest to her current height.
			int attachmentY = ladder.GetAttachmentHeight(playerItem.Pose.Position.y, LARA_HEIGHT_STRETCH + LADDER_STEP_HEIGHT);
			auto extraPosOffset = Vector3i(0, attachmentY - ladderItem.Pose.Position.y, bounds.Z1);

			SetInteraction(playerItem, ladderItem, LadderMountFrontBasis, SetPlayerLadderAirReachInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}

		case LadderMountType::JumpReachBack:
		{
			auto& ladder = GetLadderObject(ladderItem);

			// Snap her feet to the rung closest to her current height.
			int attachmentY = ladder.GetAttachmentHeight(playerItem.Pose.Position.y, LARA_HEIGHT_STRETCH + LADDER_STEP_HEIGHT);
			auto extraPosOffset = Vector3i(0, attachmentY - ladderItem.Pose.Position.y, bounds.Z2);

			SetInteraction(playerItem, ladderItem, LadderMountBackBasis, SetPlayerLadderAirReachInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}
		case LadderMountType::Water:
		{
			auto& ladder = GetLadderObject(ladderItem);

			// Grab the rung at the player's current height (the water surface).
			int attachmentY = ladder.GetAttachmentHeight(playerItem.Pose.Position.y, LADDER_STEP_HEIGHT * 4);

			// Don't mount if the returned rung is below the player; it would push her down into the water.
			if (attachmentY > playerItem.Pose.Position.y)
				return;

			// Keep her current height out of the smooth latch, then place her on the rung in one step.
			auto extraPosOffset = Vector3i(0, attachmentY - ladderItem.Pose.Position.y, bounds.Z1);
			SetInteraction(playerItem, ladderItem, LadderMountFrontBasis, SetPlayerLadderMountWaterInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}

		case LadderMountType::WaterBack:
		{
			auto& ladder = GetLadderObject(ladderItem);

			// Grab the rung at the player's current height (the water surface).
			int attachmentY = ladder.GetAttachmentHeight(playerItem.Pose.Position.y, LADDER_STEP_HEIGHT * 4);

			// Don't mount if the returned rung is below the player; it would push her down into the water.
			if (attachmentY > playerItem.Pose.Position.y)
				return;

			auto extraPosOffset = Vector3i(0, attachmentY - ladderItem.Pose.Position.y, bounds.Z2);
			SetInteraction(playerItem, ladderItem, LadderMountBackBasis, SetPlayerLadderMountWaterInteraction, InteractionBasisType::Latch, extraPosOffset);
			break;
		}
		}

		playerItem.Parenting.Attach(ladderItem);
		player.Control.IsMoving = false;
		player.Control.HandStatus = HandStatus::Busy;
	}

	void CollideLadder(short itemNumber, ItemInfo* playerItem, CollisionInfo* coll)
	{
		auto& ladderItem = g_Level.Items[itemNumber];

		if (g_Renderer.GetDebugPage() == RendererDebugPage::CollisionStats)
			DrawLadderDebug(ladderItem);

		g_Hud.InteractionHighlighter.Test(*playerItem, ladderItem);

		// Try to mount the ladder.
		auto mountType = GetLadderMountType(ladderItem, *playerItem);
		if (mountType != LadderMountType::None)
		{
			HandleLadderMount(ladderItem, *playerItem, mountType);
			return;
		}

		// Player is not mounting the ladder; do regular object collision.
		if (!TestState(playerItem->Animation.ActiveState, LadderMountedPlayerStates) &&
			playerItem->Animation.ActiveState != LS_JUMP_BACK) // TODO: Player can jump through ladders.
		{
			ObjectCollision(itemNumber, playerItem, coll);
		}
	}
}