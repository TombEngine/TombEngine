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

	// Sentinel state for a mount row that accepts any player state.
	constexpr auto ANY_PLAYER_STATE = -1;

	enum class LadderMountContext
	{
		Air,
		Ground,
		Water
	};

	// The face the player is standing on. Front is the ladder's local +Z side.
	enum class LadderFace
	{
		Front,
		Back
	};

	// Mount shapes are authored for the ladder's front face; the back face is derived by mirroring.
	enum class LadderMountShape
	{
		Front,
		Left,
		Right,
		TopFront,
		TopBack
	};

	enum class LadderAttachHeight
	{
		PlayerOrigin, // Keep the player's current height.
		StackTop, // Top of the ladder stack.
		Rung // Snap to the rung nearest the player.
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

	const auto LadderMountedOffsetTopFront2D = Vector3i(0, 0, 137.0f);
	const auto LadderMountedOffsetTopBack2D = Vector3i(0, 0, 165.0f);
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

	struct LadderMountShapeDef
	{
		Vector3i PosOffset;
		short FacingYaw;
		BoundingOrientedBox Box;
	};

	static LadderMountShapeDef GetLadderMountShapeDef(LadderMountShape shape)
	{
		switch (shape)
		{
		default:
		case LadderMountShape::Front:
			return LadderMountShapeDef{ LadderMountedOffset2D, 0, LadderInteractBox2D };

		case LadderMountShape::Left:
			return LadderMountShapeDef{ LadderMountedOffset2D + Vector3i(-BLOCK(0.25f), 0, 0), ANGLE(90.0f), LadderInteractLeftBox2D };

		case LadderMountShape::Right:
			return LadderMountShapeDef{ LadderMountedOffset2D + Vector3i(BLOCK(0.25f), 0, 0), ANGLE(-90.0f), LadderInteractRightBox2D };

		case LadderMountShape::TopFront:
			return LadderMountShapeDef{ LadderMountedOffsetTopFront2D, ANGLE(180.0f), LadderInteractBox2D };

		case LadderMountShape::TopBack:
			return LadderMountShapeDef{ LadderMountedOffsetTopBack2D, 0, LadderInteractBox2D };
		}
	}

	// A back-face basis is the front-face basis rotated 180 degrees about Y. Only the offset and box centre
	// need mirroring because every mount box is axis-aligned and TestInteraction ignores box orientation.
	static InteractionBasis MakeLadderMountBasis(LadderMountShape shape, LadderFace face)
	{
		auto def = GetLadderMountShapeDef(shape);

		if (face == LadderFace::Back)
		{
			def.PosOffset.x = -def.PosOffset.x;
			def.PosOffset.z = -def.PosOffset.z;
			def.Box.Center.x = -def.Box.Center.x;
			def.Box.Center.z = -def.Box.Center.z;
			def.FacingYaw = (short)(def.FacingYaw + ANGLE(180.0f));
		}

		auto yawMin = (short)(def.FacingYaw - LARA_GRAB_THRESHOLD);
		auto yawMax = (short)(def.FacingYaw + LARA_GRAB_THRESHOLD);

		return InteractionBasis(
			def.PosOffset,
			EulerAngles(0, def.FacingYaw, 0),
			def.Box,
			std::pair(
				EulerAngles(-PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, yawMin, -PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD),
				EulerAngles(PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD, yawMax, PLAYER_MOUNT_LEAN_ANGLE_THRESHOLD)));
	}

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

		// Every ladder segment that shares this item's column, in this item's local space.
		struct StackSegment
		{
			int TopY;
			int BottomY;
			short ItemNumber;
		};

		auto segments = std::vector<StackSegment>{ StackSegment{ bounds.Y1, bounds.Y2, (short)itemNumber } };

		// The stack is probed from the item list directly
		for (int i = 0; i < g_Level.NumItems; i++)
		{
			if (i == itemNumber)
				continue;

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

			auto itemBounds = GetLadderBounds(item);
			segments.push_back(StackSegment{ relY + itemBounds.Y1, relY + itemBounds.Y2, (short)item.Index });
		}

		// Grow the stack only through segments that touch or overlap vertically, so two aligned ladders
		// separated by an empty gap stay independent stacks.
		auto isMerged = std::vector<bool>(segments.size(), false);
		isMerged[0] = true;

		bool hasChanged = true;
		while (hasChanged)
		{
			hasChanged = false;

			for (int i = 1; i < (int)segments.size(); i++)
			{
				if (isMerged[i])
					continue;

				for (int j = 0; j < (int)segments.size(); j++)
				{
					if (!isMerged[j])
						continue;

					// Y grows down: the segment is connected when its extents reach a merged one.
					bool isSeparated = (segments[i].TopY > segments[j].BottomY ||
						segments[i].BottomY < segments[j].TopY);
					if (isSeparated)
						continue;

					isMerged[i] = true;
					hasChanged = true;
					break;
				}
			}
		}

		int topY = segments[0].TopY;
		int bottomY = segments[0].BottomY;
		short lowestItemNumber = (short)itemNumber;

		for (int i = 1; i < (int)segments.size(); i++)
		{
			if (!isMerged[i])
				continue;

			topY = std::min(topY, segments[i].TopY);

			if (segments[i].BottomY > bottomY)
			{
				bottomY = segments[i].BottomY;
				lowestItemNumber = segments[i].ItemNumber;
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

		// Rounding can land above the permitted top (Y grows down), so clamp to the first grid step at or
		// below it.
		int topStepY = (int)CeilToStep((float)topGrabY, (float)STEP);
		output = std::max(output, topStepY);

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

	static InteractionRoutine MakeLadderMountRoutine(int animNumber, bool leavesWater, int blendFrameCount = 0)
	{
		return [animNumber, leavesWater, blendFrameCount](ItemInfo& interactor, ItemInfo& interactable)
		{
			SetAnimation(interactor, animNumber, 0, blendFrameCount);
			interactor.Animation.IsAirborne = false;

			// Attach only when the mount actually starts. A Walk mount has merely been queued before this runs,
			// so attaching earlier would leave her parented if the approach is aborted.
			interactor.Parenting.Attach(interactable);

			// She is leaving the water to grab the ladder.
			if (leavesWater)
				GetLaraInfo(interactor).Control.WaterStatus = WaterStatus::Dry;
		};
	}

	struct LadderMountDef
	{
		LadderMountContext Context;
		LadderFace Face;
		int RequiredState;
		InteractionBasis Basis;
		InteractionRoutine Routine;
		InteractionBasisType BasisType;
		LadderAttachHeight Height;
		int RungReach;
	};

	struct LadderMountParams
	{
		int RungReach = 0;
		int RequiredState = ANY_PLAYER_STATE;
		bool LeavesWater = false;
		int BlendFrameCount = 0;
	};

	static LadderMountDef Mount(LadderMountContext context, LadderMountShape shape, LadderFace face, int animNumber,
		InteractionBasisType basisType, LadderAttachHeight height, const LadderMountParams& params = {})
	{
		return LadderMountDef
		{
			context, face, params.RequiredState,
			MakeLadderMountBasis(shape, face),
			MakeLadderMountRoutine(animNumber, params.LeavesWater, params.BlendFrameCount),
			basisType, height, params.RungReach
		};
	}

	// Every ladder mount. Within a context, the first row whose interaction box contains the player wins.
	static const auto LadderMounts = []()
	{
		constexpr auto AIR_REACH = (int)(LARA_HEIGHT_STRETCH + LADDER_STEP_HEIGHT);
		constexpr auto WATER_REACH = (int)(LADDER_STEP_HEIGHT * 4);

		auto mounts = std::vector<LadderMountDef>{};

		// Air. Jump up and jump reach are told apart by player state.
		for (auto face : { LadderFace::Front, LadderFace::Back })
		{
			mounts.push_back(Mount(LadderMountContext::Air, LadderMountShape::Front, face,
				LA_LADDER_MOUNT_JUMP_UP, InteractionBasisType::Latch, LadderAttachHeight::Rung,
				{ AIR_REACH, LS_JUMP_UP, false, 4 }));
			mounts.push_back(Mount(LadderMountContext::Air, LadderMountShape::Front, face,
				LA_LADDER_MOUNT_JUMP_REACH, InteractionBasisType::Latch, LadderAttachHeight::Rung,
				{ AIR_REACH, LS_REACH }));
		}

		// Water.
		for (auto face : { LadderFace::Front, LadderFace::Back })
		{
			mounts.push_back(Mount(LadderMountContext::Water, LadderMountShape::Front, face,
				LA_LADDER_MOUNT_WATER, InteractionBasisType::Latch, LadderAttachHeight::Rung,
				{ WATER_REACH, ANY_PLAYER_STATE, true }));
		}

		// Ground, over the top. Face is the face the player is standing on.
		for (auto face : { LadderFace::Front, LadderFace::Back })
		{
			mounts.push_back(Mount(LadderMountContext::Ground, LadderMountShape::TopFront, face,
				LA_LADDER_MOUNT_TOP_FRONT, InteractionBasisType::Latch, LadderAttachHeight::StackTop));
			mounts.push_back(Mount(LadderMountContext::Ground, LadderMountShape::TopBack, face,
				LA_LADDER_MOUNT_TOP_BACK, InteractionBasisType::Latch, LadderAttachHeight::StackTop));
		}

		// Ground, regular mounts.
		for (auto face : { LadderFace::Front, LadderFace::Back })
		{
			mounts.push_back(Mount(LadderMountContext::Ground, LadderMountShape::Front, face,
				LA_LADDER_MOUNT_FRONT, InteractionBasisType::Walk, LadderAttachHeight::PlayerOrigin));
		}

		for (auto face : { LadderFace::Front, LadderFace::Back })
		{
			mounts.push_back(Mount(LadderMountContext::Ground, LadderMountShape::Left, face,
				LA_LADDER_MOUNT_LEFT, InteractionBasisType::Latch, LadderAttachHeight::Rung));
			mounts.push_back(Mount(LadderMountContext::Ground, LadderMountShape::Right, face,
				LA_LADDER_MOUNT_RIGHT, InteractionBasisType::Latch, LadderAttachHeight::Rung));
		}

		return mounts;
	}();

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

	// Front is the ladder's local +Z side. A one-sided ladder can only be mounted from the front.
	static LadderFace GetPlayerFace(const ItemInfo& ladderItem, const ItemInfo& playerItem)
	{
		if (!GetLadderObject(ladderItem).IsDoubleSided())
			return LadderFace::Front;

		auto deltaPos = (playerItem.Pose.Position - ladderItem.Pose.Position).ToVector3();
		auto invRotMatrix = ladderItem.Pose.Orientation.ToRotationMatrix().Invert();
		auto relPos = Vector3::Transform(deltaPos, invRotMatrix);

		return (relPos.z > 0.0f) ? LadderFace::Front : LadderFace::Back;
	}

	static const LadderMountDef* FindLadderMountInContext(const ItemInfo& ladderItem, const ItemInfo& playerItem,
		LadderMountContext context)
	{
		auto bounds = GameBoundingBox(&ladderItem);

		// A hang grab holds the lowest rung with her hands while her feet dangle a full stretch height below
		// it, so airborne mounts need a taller test box.
		int extensionY2 = (context == LadderMountContext::Air) ?
			(int)(bounds.Y2 + LARA_HEIGHT_STRETCH - LADDER_STEP_HEIGHT) :
			(int)(bounds.Y2 + LADDER_STEP_HEIGHT);
		auto extensionBox = GameBoundingBox(0, 0, bounds.Y1, extensionY2, 0, 0).ToBoundingOrientedBox(Pose::Zero);

		auto& ladder = GetLadderObject(ladderItem);

		if (context == LadderMountContext::Air && !TestLadderAirGrabReach(ladder, playerItem))
			return nullptr;

		bool isDoubleSided = ladder.IsDoubleSided();
		bool isNearTop = (abs(playerItem.Pose.Position.y - ladder.GetTopPosition().y) <= LADDER_STEP_HEIGHT);
		auto playerFace = GetPlayerFace(ladderItem, playerItem);

		for (const auto& mount : LadderMounts)
		{
			if (mount.Context != context)
				continue;

			if (mount.Face == LadderFace::Back && !isDoubleSided)
				continue;

			if (mount.RequiredState != ANY_PLAYER_STATE &&
				mount.RequiredState != playerItem.Animation.ActiveState)
			{
				continue;
			}

			// Top mounts only apply near the top, from the face the player is standing on.
			if (mount.Height == LadderAttachHeight::StackTop &&
				(!isNearTop || mount.Face != playerFace))
			{
				continue;
			}

			if (TestInteraction(playerItem, ladderItem, mount.Basis, extensionBox))
				return &mount;
		}

		return nullptr;
	}

	// The first context the player qualifies for is the only one considered.
	static const LadderMountDef* FindLadderMount(const ItemInfo& ladderItem, const ItemInfo& playerItem)
	{
		for (auto context : { LadderMountContext::Air, LadderMountContext::Water, LadderMountContext::Ground })
		{
			if (!TestLadderMount(ladderItem, playerItem, context))
				continue;

			// A jump may catch a rung while still rising, but a falling grab must be descending.
			if (context == LadderMountContext::Air && playerItem.Animation.Velocity.y <= 0.0f)
				return nullptr;

			return FindLadderMountInContext(ladderItem, playerItem, context);
		}

		return nullptr;
	}

	// Resolve the vertical attach offset in the ladder item's space. Returns nothing when the mount would
	// place the player below her current height.
	static std::optional<int> GetLadderMountOffsetY(const LadderObject& ladder, const ItemInfo& ladderItem,
		const ItemInfo& playerItem, const LadderMountDef& mount)
	{
		switch (mount.Height)
		{
		case LadderAttachHeight::PlayerOrigin:
			return (playerItem.Pose.Position.y - ladderItem.Pose.Position.y);

		case LadderAttachHeight::StackTop:
			return (ladder.GetTopPosition().y - ladderItem.Pose.Position.y);

		case LadderAttachHeight::Rung:
		{
			int attachmentY = ladder.GetAttachmentHeight(playerItem.Pose.Position.y, mount.RungReach);

			// Water mounts must not push the player below the surface.
			if (mount.Context == LadderMountContext::Water && attachmentY > playerItem.Pose.Position.y)
				return std::nullopt;

			return (attachmentY - ladderItem.Pose.Position.y);
		}
		}

		return std::nullopt;
	}

	static bool ApplyLadderMount(ItemInfo& ladderItem, ItemInfo& playerItem, const LadderMountDef& mount)
	{
		auto& player = *GetLaraInfo(&playerItem);

		// Avoid interference if already interacting.
		if (playerItem.OffsetBlend.IsActive)
			player.Context.InteractedItem = ladderItem.Index;

		auto offsetY = GetLadderMountOffsetY(GetLadderObject(ladderItem), ladderItem, playerItem, mount);
		if (!offsetY.has_value())
			return false;

		auto bounds = GameBoundingBox(&ladderItem);
		int offsetZ = (mount.Face == LadderFace::Front) ? bounds.Z1 : bounds.Z2;

		auto extraPosOffset = Vector3i(0, *offsetY, offsetZ);
		SetInteraction(playerItem, ladderItem, mount.Basis, mount.Routine, mount.BasisType, extraPosOffset);

		player.Control.IsMoving = false;
		player.Control.HandStatus = HandStatus::Busy;

		return true;
	}

	void CollideLadder(short itemNumber, ItemInfo* playerItem, CollisionInfo* coll)
	{
		auto& ladderItem = g_Level.Items[itemNumber];

		if (g_Renderer.GetDebugPage() == RendererDebugPage::CollisionStats)
			DrawLadderDebug(ladderItem);

		g_Hud.InteractionHighlighter.Test(*playerItem, ladderItem);

		// Try to mount the ladder.
		auto mount = FindLadderMount(ladderItem, *playerItem);
		if (mount != nullptr && ApplyLadderMount(ladderItem, *playerItem, *mount))
			return;

		// Player is not mounting the ladder; do regular object collision.
		if (!TestState(playerItem->Animation.ActiveState, LadderMountedPlayerStates) &&
			playerItem->Animation.ActiveState != LS_JUMP_BACK) // TODO: Player can jump through ladders.
		{
			ObjectCollision(itemNumber, playerItem, coll);
		}
	}
}