#include "framework.h"
#include "Game/Lara/lara.h"

#include "Game/Animation/Animation.h"
#include "Game/camera.h"
#include "Game/collision/collide_item.h"
#include "Game/collision/floordata.h"
#include "Game/collision/Los.h"
#include "Game/collision/Point.h"
#include "Game/control/flipeffect.h"
#include "Game/control/volume.h"
#include "Game/effects/hair.h"
#include "Game/effects/item_fx.h"
#include "Game/effects/tomb4fx.h"
#include "Game/gui.h"
#include "Game/items.h"
#include "Game/Lara/lara_basic.h"
#include "Game/Lara/lara_cheat.h"
#include "Game/Lara/lara_climb.h"
#include "Game/Lara/lara_collide.h"
#include "Game/Lara/lara_crawl.h"
#include "Game/Lara/lara_fire.h"
#include "Game/Lara/lara_hang.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/Lara/lara_initialise.h"
#include "Game/Lara/lara_jump.h"
#include "Game/Lara/lara_monkey.h"
#include "Game/Lara/lara_objects.h"
#include "Game/Lara/lara_one_gun.h"
#include "Game/Lara/lara_overhang.h"
#include "Game/Lara/lara_slide.h"
#include "Game/Lara/lara_surface.h"
#include "Game/Lara/lara_swim.h"
#include "Game/Lara/lara_tests.h"
#include "Game/Lara/PlayerStateMachine.h"
#include "Game/misc.h"
#include "Game/ModernControls/Controls.h"
#include "Game/ModernControls/Input.h"
#include "Game/savegame.h"
#include "Objects/Generic/Doors/generic_doors.h"
#include "Renderer/Renderer.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Scripting/Include/ScriptInterfaceLevel.h"
#include "Sound/sound.h"
#include "Specific/Input/Input.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Floordata;
using namespace TEN::Collision::Los;
using namespace TEN::Collision::Point;
using namespace TEN::Control::Volumes;
using namespace TEN::Effects::Hair;
using namespace TEN::Effects::Items;
using namespace TEN::Entities::Doors;
using namespace TEN::Entities::Player;
using namespace TEN::Input;
using namespace TEN::Math;
using namespace TEN::Gui;
using TEN::Renderer::g_Renderer;

LaraInfo	  Lara			= {};
ItemHandler	  LaraItem		= {};
CollisionInfo LaraCollision = {};

static bool HandlePlayerInteractionMovement(ItemInfo& playerItem)
{
	constexpr auto WALK_VELOCITY		= BLOCK(0.02f);
	constexpr auto UNDERWATER_VELOCITY	= LARA_ALIGN_VELOCITY;
	constexpr auto TURN_RATE			= ANGLE(2.0f);

	auto& player = GetLaraInfo(playerItem);
	auto& interaction = player.Context.Interaction;
	const auto& interactable = g_Level.Items[player.Context.InteractedItem];

	bool isUnderwater = (player.Control.WaterStatus == WaterStatus::Underwater);

	// Calculate interaction pose.
	auto interactPose = TEN::Collision::Interaction::GetInteractionTargetPose(interactable, *interaction.Basis);
	auto interactPos = interactPose.Position;

	// Grounded (walking) interactions require a reachable, walkable target.
	if (!isUnderwater)
	{
		// Get point collision.
		auto pointColl = GetPointCollision(interactPos, playerItem.RoomNumber);
		int relFloorHeight = abs(pointColl.GetFloorHeight() - playerItem.Pose.Position.y);

		// 1) Test relative floor height.
		if (relFloorHeight > STEPUP_HEIGHT)
			return false;

		// 2) Set walk animation before moving.
		if (!player.Control.IsMoving)
		{
			short headingAngle = Geometry::GetOrientToPoint(playerItem.Pose.Position.ToVector3(), interactPos.ToVector3()).y;
			int cardinalDir = GetQuadrant(headingAngle - playerItem.Pose.Orientation.y);

			// Determine walk anim number.
			int animNumber = 0;
			switch (cardinalDir)
			{
			default:
			case NORTH:
				animNumber = LA_WALK;
				break;

			case SOUTH:
				animNumber = LA_WALK_BACK;
				break;

			case EAST:
				animNumber = LA_SIDESTEP_RIGHT;
				break;

			case WEST:
				animNumber = LA_SIDESTEP_LEFT;
				break;
			}

			SetAnimation(&playerItem, animNumber);
			player.Control.HandStatus = HandStatus::Busy;
		}
	}

	// 3) Set moving parameters.
	if (!player.Control.IsMoving)
	{
		player.Control.IsMoving = true;
		player.Control.Count.PositionAdjust = 0;
	}

	// 4) Translate.
	float velocity = isUnderwater ? UNDERWATER_VELOCITY : WALK_VELOCITY;
	float dist = Vector3i::Distance(playerItem.Pose.Position, interactPos);
	if (velocity < dist)
	{
		auto deltaPos = interactPos - playerItem.Pose.Position;
		playerItem.Pose.Position += deltaPos * (velocity / dist);
	}
	else
	{
		playerItem.Pose.Position = interactPos;
	}

	auto interactOrient = interactPose.Orientation;

	// 5) Rotate.
	playerItem.Pose.Orientation.InterpolateConstant(interactOrient, TURN_RATE);

	// 6) Set complete status.
	interaction.IsComplete = (playerItem.Pose == Pose(interactPos, interactOrient));

	return true;
}

static bool IsPlayerInteractionAnim(const ItemInfo& playerItem)
{
	switch (playerItem.Animation.AnimNumber)
	{
	case LA_WALK:
	case LA_WALK_BACK:
	case LA_SIDESTEP_RIGHT:
	case LA_SIDESTEP_LEFT:
		return true;

	default:
		return false;
	}
}

static void ClearPlayerInteractionData(ItemInfo& playerItem)
{
	auto& player = GetLaraInfo(playerItem);

	player.Context.Interaction.IsComplete = false;
	player.Context.Interaction.TimeActive = 0;
	player.Context.Interaction.Basis = std::nullopt;
	player.Context.Interaction.Routine = nullptr;
}

static void ResetPlayerInteraction(ItemInfo& playerItem, bool freeHands)
{
	auto& player = GetLaraInfo(playerItem);

	player.Control.IsMoving = false;
	if (freeHands)
		player.Control.HandStatus = HandStatus::Free;

	player.Context.InteractedItem = NO_VALUE;
	ClearPlayerInteractionData(playerItem);
}

static void HandlePlayerInteraction(ItemInfo& playerItem)
{
	constexpr auto INTERACTION_TIMEOUT = 10 * FPS;

	auto& player = GetLaraInfo(playerItem);
	auto& interaction = player.Context.Interaction;

	// No player interaction is active; don't touch state shared with legacy interactions.
	if (!interaction.Basis.has_value() ||
		interaction.Routine == nullptr)
	{
		// An interaction was in progress when the game was saved, but its basis and
		// routine cannot be serialized. Cancel it so Control.IsMoving doesn't block input.
		if (interaction.TimeActive > 0)
			ResetPlayerInteraction(playerItem, true);

		return;
	}

	// Interacted item was cleared elsewhere; cancel interaction.
	if (player.Context.InteractedItem == NO_VALUE)
	{
		ResetPlayerInteraction(playerItem, true);
		return;
	}

	bool isUnderwater = (player.Control.WaterStatus == WaterStatus::Underwater);

	// Abort if the player is dead, has left the walk animation, or has timed out.
	if (playerItem.HitPoints <= 0 ||
		(player.Control.IsMoving && !isUnderwater && !IsPlayerInteractionAnim(playerItem)) ||
		(player.Control.IsMoving && interaction.TimeActive >= INTERACTION_TIMEOUT))
	{
		ResetPlayerInteraction(playerItem, true);
		return;
	}

	interaction.TimeActive++;

	auto& interactable = g_Level.Items[player.Context.InteractedItem];

	// Abort interaction if the target position cannot be reached.
	if (!HandlePlayerInteractionMovement(playerItem))
	{
		ResetPlayerInteraction(playerItem, true);
		return;
	}

	// Interaction complete; call routine and reset context.
	if (interaction.IsComplete)
	{
		interaction.Routine(playerItem, interactable);
		player.Control.IsMoving = false;
		player.Control.HandStatus = HandStatus::Busy;

		ClearPlayerInteractionData(playerItem);
	}
	else
	{
		player.Context.InteractedItem = interactable.Index;
		player.Control.Count.PositionAdjust = 0;
	}
}

static void HandlePlayerDebug(const ItemInfo& item)
{
	// Collision stats.
	if (g_Renderer.GetDebugPage() == RendererDebugPage::CollisionStats)
	{
		DrawNearbySectorFlags(item);
	}
	// Pathfinding stats.
	else if (g_Renderer.GetDebugPage() == RendererDebugPage::PathfindingStats)
	{
		DrawPathfindingDebug(GetPointCollision(item).GetBottomSector().PathfindingBoxID);
	}
	// Collision mesh stats.
	else if (g_Renderer.GetDebugPage() == RendererDebugPage::CollisionMeshStats)
	{
		auto bridgeItemNumbers = std::set<int>{};
		const auto& room = g_Level.Rooms[Camera.pos.RoomNumber];

		PrintDebugMessage("Room number: %d", Camera.pos.RoomNumber);
		PrintDebugMessage("Sectors: %d", room.Sectors.size());
		PrintDebugMessage("Bridges: %d", room.Bridges.GetIds().size());
		PrintDebugMessage("Trigger volumes: %d", room.TriggerVolumes.size());

		for (int neighborRoomNumber : room.NeighborRoomNumbers)
		{
			const auto& neighborRoom = g_Level.Rooms[neighborRoomNumber];

			neighborRoom.CollisionMesh.DrawDebug();

			// Draw door collision meshes.
			for (int doorItemNumber : neighborRoom.Doors.GetIds())
			{
				const auto& doorItem = g_Level.Items[doorItemNumber];
				const auto& door = GetDoorObject(doorItem);

				door.CollisionMesh.DrawDebug();
			}

			// Collect bridge item numbers.
			for (int bridgeItemNumber : neighborRoom.Bridges.GetIds())
				bridgeItemNumbers.insert(bridgeItemNumber);

			// Draw bridge tree.
			neighborRoom.Bridges.DrawDebug();
		}

		// Draw bridge collision meshes.
		for (int bridgeItemNumber : bridgeItemNumbers)
		{
			auto& bridgeItem = g_Level.Items[bridgeItemNumber];
			auto& bridge = GetBridgeObject(bridgeItem);

			bridge.GetCollisionMesh().DrawDebug();
		}

		// Print bridge item numbers in sector.
		auto pointColl = GetPointCollision(item);
		PrintDebugMessage("Bridge moveable IDs in room %d, sector %d:", pointColl.GetRoomNumber(), pointColl.GetSector().ID);
		if (!pointColl.GetSector().BridgeItemNumbers.empty())
		{
			for (int bridgeItemNumber : pointColl.GetSector().BridgeItemNumbers)
				PrintDebugMessage("%d", bridgeItemNumber);
		}
	}
	// Portal stats.
	else if (g_Renderer.GetDebugPage() == RendererDebugPage::PortalStats)
	{
		const auto& room = g_Level.Rooms[Camera.pos.RoomNumber];
		PrintDebugMessage("Portals in room %d: %d", Camera.pos.RoomNumber, room.Portals.size());

		for (int neighborRoomNumber : room.NeighborRoomNumbers)
		{
			const auto& neighborRoom = g_Level.Rooms[neighborRoomNumber];
			for (const auto& portal : neighborRoom.Portals)
				portal.CollisionMesh.DrawDebug();
		}
	}
}

void LaraControl(ItemInfo* item, CollisionInfo* coll)
{
	auto& player = GetLaraInfo(*item);

	// Alert nearby creatures.
	if (player.Control.Weapon.HasFired)
	{
		AlertNearbyGuards(item);
		player.Control.Weapon.HasFired = false;
	}

	// Handle object interation adjustment parameters.
	if (player.Control.IsMoving)
	{
		if (player.Control.Count.PositionAdjust > PLAYER_POSITION_ADJUST_MAX_TIME)
		{
			player.Control.IsMoving = false;
			player.Control.HandStatus = HandStatus::Free;
		}

		player.Control.Count.PositionAdjust++;
	}
	else
	{
		player.Control.Count.PositionAdjust = 0;
	}

	if (!player.Control.IsLocked)
		player.LocationPad = NO_VALUE;

	// FAILSAFE: Force hand status reset.
	if (item->Animation.AnimNumber == LA_STAND_IDLE &&
		item->Animation.ActiveState == LS_IDLE &&
		item->Animation.TargetState == LS_IDLE &&
		!item->Animation.IsAirborne &&
		player.Control.HandStatus == HandStatus::Busy)
	{
		player.Control.HandStatus = HandStatus::Free;
	}

	HandlePlayerQuickActions(*item);
	RumbleLaraHealthCondition(item);

	auto water = GetPlayerWaterData(*item);
	player.Context.WaterSurfaceDist = -water.HeightFromWater;

	if (player.Context.Vehicle == NO_VALUE)
		SpawnPlayerWaterSurfaceEffects(*item, water.WaterHeight, water.WaterDepth);

	int headOffset = 0;
	bool isWaterOnHeadspace = false;

	// TODO: Move unrelated handling elsewhere.
	// Handle environment state transition.
	if (player.Context.Vehicle == NO_VALUE && player.ExtraAnim == NO_VALUE)
	{
		switch (player.Control.WaterStatus)
		{
		case WaterStatus::Dry:
			for (int i = 0; i < NUM_LARA_MESHES; i++)
				player.Effect.BubbleNodes[i] = 0.0f;

			if (water.HeightFromWater == NO_HEIGHT || water.HeightFromWater < WADE_WATER_DEPTH)
				break;

			Camera.targetElevation = ANGLE(-22.0f);

			// Water is at swim depth; dispatch dive.
			if (water.WaterDepth >= SWIM_WATER_DEPTH && !water.IsSwamp)
			{
				if (water.IsWater)
				{
					item->Pose.Position.y += CLICK(0.5f) - 28; // TODO: Demagic.
					item->Animation.IsAirborne = false;
					player.Control.WaterStatus = WaterStatus::Underwater;
					player.Status.Air = LARA_AIR_MAX;

					for (int i = 0; i < NUM_LARA_MESHES; i++)
						player.Effect.BubbleNodes[i] = PLAYER_BUBBLE_NODE_MAX;

					UpdateLaraRoom(item, 0);
					StopSoundEffect(SFX_TR4_LARA_FALL);

					if (item->Animation.ActiveState == LS_SWAN_DIVE)
					{
						SetAnimation(item, LA_SWANDIVE_DIVE);
						item->Animation.Velocity.y /= 2;
						item->Pose.Orientation.x = ANGLE(-45.0f);
						player.Control.HandStatus = HandStatus::Free;
					}
					else if (item->Animation.ActiveState == LS_FREEFALL_DIVE)
					{
						SetAnimation(item, LA_SWANDIVE_FREEFALL_DIVE);
						item->Animation.Velocity.y /= 2;
						item->Pose.Orientation.x = ANGLE(-85.0f);
						player.Control.HandStatus = HandStatus::Free;
					}
					else
					{
						SetAnimation(item, LA_FREEFALL_DIVE, 0, 15, BezierCurve2::EaseOut);
						item->Animation.Velocity.y = item->Animation.Velocity.y * (3 / 8.0f);
						item->Pose.Orientation.x = ANGLE(-45.0f);
					}

					ResetPlayerFlex(item);
				}
			}
			// Water is at wade depth; update water status and do special handling.
			else if (water.HeightFromWater >= WADE_WATER_DEPTH)
			{
				player.Control.WaterStatus = WaterStatus::Wade;

				// Make splash ONLY within this particular threshold before swim depth while airborne (SpawnPlayerSplash() above interferes otherwise).
				if (water.WaterDepth > (SWIM_WATER_DEPTH - CLICK(1)) &&
					item->Animation.IsAirborne && !water.IsSwamp)
				{
					item->Animation.TargetState = LS_IDLE;
				}
				// Player is grounded; don't splash again.
				else if (!item->Animation.IsAirborne)
				{
					item->Animation.TargetState = LS_IDLE;
				}
				else if (water.IsSwamp)
				{
					if (item->Animation.ActiveState == LS_SWAN_DIVE ||
						item->Animation.ActiveState == LS_FREEFALL_DIVE)
					{
						item->Pose.Position.y = water.WaterHeight + (BLOCK(1) - 24); // TODO: Demagic.
					}

					SetAnimation(item, LA_WADE);
				}
			}

			break;

		case WaterStatus::Underwater:
			// Disable potential player resurfacing if health is <= 0.
			// Originals worked without this condition, but TEN does not. -- Lwmte, 11.08.22
			if (item->HitPoints <= 0)
				break;

			// Determine if player's head is above water surface. Needed to prevent
			// pre-TR5 bug where player would keep submerged until root mesh was above water level.
			// Account for pitch: when angled upward, head position is higher than root position.
			// LARA_HEADROOM / 2 - Allow half of the head to be above water before resurfacing.
			headOffset = (LARA_HEADROOM / 2) + (int)(CLICK(1) * phd_sin(item->Pose.Orientation.x));
			isWaterOnHeadspace = TestEnvironment(
				ENV_FLAG_WATER, item->Pose.Position.x, item->Pose.Position.y - headOffset, item->Pose.Position.z,
				GetPointCollision(*item, 0, 0, -headOffset).GetRoomNumber());

			if (water.WaterDepth == NO_HEIGHT || abs(water.HeightFromWater) >= CLICK(1) || isWaterOnHeadspace ||
				item->Animation.AnimNumber == LA_UNDERWATER_RESURFACE || item->Animation.AnimNumber == LA_ONWATER_DIVE)
			{
				if (!water.IsWater)
				{
					if (water.WaterDepth == NO_HEIGHT || abs(water.HeightFromWater) >= CLICK(1))
					{
						SetAnimation(item, LA_FALL_START);
						ResetPlayerLean(item);
						ResetPlayerFlex(item);
						item->Animation.IsAirborne = true;
						item->Animation.Velocity.z = item->Animation.Velocity.y;
						item->Animation.Velocity.y = 0.0f;
						player.Control.WaterStatus = WaterStatus::Dry;
					}
					else
					{
						SetAnimation(item, LA_UNDERWATER_RESURFACE);
						ResetPlayerLean(item);
						ResetPlayerFlex(item);
						item->Animation.Velocity.y = 0.0f;
						item->Pose.Position.y = water.WaterHeight;
						player.Control.WaterStatus = WaterStatus::TreadWater;

						UpdateLaraRoom(item, -(STEPUP_HEIGHT - 3));
					}
				}
			}
			else
			{
				SetAnimation(item, LA_UNDERWATER_RESURFACE);
				ResetPlayerLean(item);
				ResetPlayerFlex(item);
				item->Animation.Velocity.y = 0.0f;
				item->Pose.Position.y = water.WaterHeight + 1;
				player.Control.WaterStatus = WaterStatus::TreadWater;

				UpdateLaraRoom(item, 0);
			}

			break;

		case WaterStatus::TreadWater:
			if (!water.IsWater)
			{
				if (water.HeightFromWater <= WADE_WATER_DEPTH)
				{
					SetAnimation(item, LA_FALL_START);
					item->Animation.IsAirborne = true;
					item->Animation.Velocity.z = item->Animation.Velocity.y;
					player.Control.WaterStatus = WaterStatus::Dry;
				}
				else
				{
					SetAnimation(item, LA_STAND_IDLE);
					player.Control.WaterStatus = WaterStatus::Wade;
				}

				ResetPlayerLean(item);
				ResetPlayerFlex(item);
				item->Animation.Velocity.y = 0.0f;
			}

			break;

		case WaterStatus::Wade:
			Camera.targetElevation = ANGLE(-22.0f);

			if (water.HeightFromWater >= WADE_WATER_DEPTH)
			{
				if (water.HeightFromWater > SWIM_WATER_DEPTH && !water.IsSwamp)
				{
					SetAnimation(item, LA_ONWATER_IDLE);
					ResetPlayerLean(item);
					ResetPlayerFlex(item);
					item->Animation.IsAirborne = false;
					item->Animation.Velocity.y = 0.0f;
					item->Pose.Position.y += 1 - water.HeightFromWater;
					player.Control.WaterStatus = WaterStatus::TreadWater;

					UpdateLaraRoom(item, 0);
				}
			}
			else
			{
				player.Control.WaterStatus = WaterStatus::Dry;

				if (item->Animation.ActiveState == LS_WADE_FORWARD)
					item->Animation.TargetState = LS_RUN_FORWARD;
			}

			break;
		}
	}

	HandlePlayerStatusEffects(*item, player.Control.WaterStatus, water);

	auto prevPos = item->Pose.Position;

	// Handle environment state.
	switch (player.Control.WaterStatus)
	{
	case WaterStatus::Dry:
	case WaterStatus::Wade:
		LaraAboveWater(item, coll);
		break;

	case WaterStatus::Underwater:
		LaraUnderwater(item, coll);
		break;

	case WaterStatus::TreadWater:
		LaraWaterSurface(item, coll);
		break;

	case WaterStatus::FlyCheat:
		LaraCheat(item, coll);
		break;
	}

	int deltaDist = (int)round(Vector3i::Distance(prevPos, item->Pose.Position));
	SaveGame::Statistics.Game.Distance  += deltaDist;
	SaveGame::Statistics.Level.Distance += deltaDist;

	HandlePlayerDebug(*item);
}

void LaraAboveWater(ItemInfo* item, CollisionInfo* coll)
{
	auto& player = GetLaraInfo(*item);

	// Reset collision setup.
	coll->Setup.Mode = CollisionProbeMode::Quadrants;
	coll->Setup.Radius = LARA_RADIUS;
	coll->Setup.Height = LARA_HEIGHT;
	coll->Setup.UpperCeilingBound = NO_UPPER_BOUND;
	coll->Setup.BlockFloorSlopeUp = false;
	coll->Setup.BlockFloorSlopeDown = false;
	coll->Setup.BlockCeilingSlope = false;
	coll->Setup.BlockDeathFloorDown = false;
	coll->Setup.BlockMonkeySwingEdge = false;
	coll->Setup.EnableObjectPush = true;
	coll->Setup.EnableSpasm = true;
	coll->Setup.ForceSolidStatics = false;
	coll->Setup.PrevPosition = item->Pose.Position;
	coll->Setup.PrevAnimObjectID = item->Animation.AnimObjectID;
	coll->Setup.PrevAnimNumber = item->Animation.AnimNumber;
	coll->Setup.PrevFrameNumber = item->Animation.FrameNumber;
	coll->Setup.PrevState = item->Animation.ActiveState;

	// Modern controls fix: without it, Toggle Look works as Hold in vehicles. -- divezzi, 02.11.26
	// Handle look-around.
	if (((ModernControls::IsLookAroundHeld(player) && CanPlayerLookAround(*item)) ||
			(player.Control.Look.IsUsingBinoculars || player.Control.Look.IsUsingLasersight)) &&
		player.ExtraAnim == NO_VALUE)
	{
		HandlePlayerLookAround(*item);
	}
	else
	{
		// TODO: Extend ResetLaraFlex() to be a catch-all function.
		ResetPlayerLookAround(*item);
	}
	player.Control.Look.Mode = LookMode::None;

	UpdateLaraRoom(item, -coll->Setup.Height / 2);

	// Process vehicles.
	if (HandleLaraVehicle(item, coll))
	{
		DoObjectCollision(item, coll);
		return;
	}

	HandlePlayerExtraAnim(*item);
	// Modern controls: turns the player toward the stick direction before her state runs. -- divezzi, 10.10.26
	ModernControls::HandleHeading(*item);
	HandlePlayerBehaviorState(*item, *coll, PlayerBehaviorStateRoutineType::Control);
	HandleLaraMovementParameters(item, coll);
	AnimateItem(item);

	if (player.ExtraAnim == NO_VALUE)
	{
		// Check for collision with items.
		DoObjectCollision(item, coll);
		HandlePlayerInteraction(*item);

		// Handle player behavior state collision.
		if (player.Context.Vehicle == NO_VALUE)
			HandlePlayerBehaviorState(*item, *coll, PlayerBehaviorStateRoutineType::Collision);
	}

	HandleWeapon(*item);
	LaraBreath(item);

	ProcessSectorFlags(item);
	TestTriggers(item, false);
	TestVolumes(item->Index, &coll->Setup);
}

void LaraWaterSurface(ItemInfo* item, CollisionInfo* coll)
{
	auto& player = GetLaraInfo(*item);

	player.Control.IsLow = false;
	Camera.targetElevation = -ANGLE(22.0f);

	// Reset collision setup.
	coll->Setup.Mode = CollisionProbeMode::FreeForward;
	coll->Setup.Radius = LARA_RADIUS;
	coll->Setup.Height = LARA_HEIGHT_SURFACE;
	coll->Setup.LowerFloorBound = NO_LOWER_BOUND;
	coll->Setup.UpperFloorBound = -CLICK(0.5f);
	coll->Setup.LowerCeilingBound = LARA_RADIUS;
	coll->Setup.UpperCeilingBound = NO_UPPER_BOUND;
	coll->Setup.BlockFloorSlopeUp = false;
	coll->Setup.BlockFloorSlopeDown = false;
	coll->Setup.BlockCeilingSlope = false;
	coll->Setup.BlockDeathFloorDown = false;
	coll->Setup.BlockMonkeySwingEdge = false;
	coll->Setup.EnableObjectPush = true;
	coll->Setup.EnableSpasm = false;
	coll->Setup.ForceSolidStatics = false;
	coll->Setup.PrevPosition = item->Pose.Position;

	// Handle look-around.
	if (IsHeld(In::Look) && CanPlayerLookAround(*item))
	{
		HandlePlayerLookAround(*item);
	}
	else
	{
		ResetPlayerLookAround(*item);
	}

	player.Control.Count.Pose = 0;

	HandlePlayerBehaviorState(*item, *coll, PlayerBehaviorStateRoutineType::Control);

	const auto& level = *g_GameFlow->GetLevel(CurrentLevel);
	bool hasDivesuit = (level.GetLaraType() == LaraType::Divesuit);

	// Modern controls: the player turns toward the stick direction instead of using the turn rate. -- divezzi, 12.10.26
	ModernControls::HandleWaterHeading(*item);

	// TODO: Subsuit gradually slows down at rate of 0.5 degrees. @Sezz 2022.06.23
	// Apply and reset turn rate.
	item->Pose.Orientation.y += player.Control.TurnRate;
	if (!(IsHeld(In::Left) || IsHeld(In::Right)))
		player.Control.TurnRate = 0;

	if (hasDivesuit)
		UpdateLaraSubsuitAngles(item);

	// Reset lean.
	if (!player.Control.IsMoving && !(IsHeld(In::Left) || IsHeld(In::Right)))
		ResetPlayerLean(item, 1 / 8.0f);

	if (player.Context.WaterCurrentActive && player.Control.WaterStatus != WaterStatus::FlyCheat)
		LaraWaterCurrent(item, coll);

	AnimateItem(item);
	item->Pose.Translate(player.Control.MoveAngle, item->Animation.Velocity.y);

	DoObjectCollision(item, coll);
	HandlePlayerInteraction(*item);

	if (player.Context.Vehicle == NO_VALUE)
		HandlePlayerBehaviorState(*item, *coll, PlayerBehaviorStateRoutineType::Collision);

	UpdateLaraRoom(item, coll->Setup.Radius);
	HandleWeapon(*item);

	ProcessSectorFlags(item);
	TestTriggers(item, false);
	TestVolumes(item->Index);
}

void LaraUnderwater(ItemInfo* item, CollisionInfo* coll)
{
	auto& player = GetLaraInfo(*item);

	player.Control.IsLow = false;

	// Reset collision setup.
	coll->Setup.Mode = CollisionProbeMode::Quadrants;
	coll->Setup.Radius = LARA_RADIUS_UNDERWATER;
	coll->Setup.Height = LARA_HEIGHT;
	coll->Setup.LowerFloorBound = NO_LOWER_BOUND;
	coll->Setup.UpperFloorBound = -(LARA_RADIUS_UNDERWATER + (LARA_RADIUS_UNDERWATER / 3));
	coll->Setup.LowerCeilingBound = LARA_RADIUS_UNDERWATER + (LARA_RADIUS_UNDERWATER / 3);
	coll->Setup.UpperCeilingBound = NO_UPPER_BOUND;
	coll->Setup.BlockFloorSlopeUp = false;
	coll->Setup.BlockFloorSlopeDown = false;
	coll->Setup.BlockCeilingSlope = false;
	coll->Setup.BlockDeathFloorDown = false;
	coll->Setup.BlockMonkeySwingEdge = false;
	coll->Setup.EnableObjectPush = true;
	coll->Setup.EnableSpasm = false;
	coll->Setup.ForceSolidStatics = false;
	coll->Setup.PrevPosition = item->Pose.Position;

	// Handle look-around.
	if (IsHeld(In::Look) && CanPlayerLookAround(*item))
	{
		HandlePlayerLookAround(*item);
	}
	else
	{
		ResetPlayerLookAround(*item);
	}

	player.Control.Count.Pose = 0;

	HandlePlayerBehaviorState(*item, *coll, PlayerBehaviorStateRoutineType::Control);

	const auto& level = *g_GameFlow->GetLevel(CurrentLevel);
	bool hasDivesuit = (level.GetLaraType() == LaraType::Divesuit);

	// Modern controls: the player turns toward the stick and pitches toward the camera instead of using the turn rate. -- divezzi, 12.10.26
	ModernControls::HandleWaterHeading(*item);

	// TODO: Subsuit gradually slowed down at rate of 0.5 degrees. @Sezz 2022.06.23
	// Apply and reset turn rate.
	item->Pose.Orientation.y += player.Control.TurnRate;
	if (!(IsHeld(In::Left) || IsHeld(In::Right)))
		player.Control.TurnRate = 0;

	if (hasDivesuit)
		UpdateLaraSubsuitAngles(item);

	if (!player.Control.IsMoving && !(IsHeld(In::Left) || IsHeld(In::Right)))
		ResetPlayerLean(item, 1 / 8.0f, true, false);

	if (item->Pose.Orientation.x < -ANGLE(85.0f))
	{
		item->Pose.Orientation.x = -ANGLE(85.0f);
	}
	else if (item->Pose.Orientation.x > ANGLE(85.0f))
	{
		item->Pose.Orientation.x = ANGLE(85.0f);
	}

	if (hasDivesuit)
	{
		if (item->Pose.Orientation.z > ANGLE(44.0f))
		{
			item->Pose.Orientation.z = ANGLE(44.0f);
		}
		else if (item->Pose.Orientation.z < -ANGLE(44.0f))
		{
			item->Pose.Orientation.z = -ANGLE(44.0f);
		}
	}
	else
	{
		if (item->Pose.Orientation.z > ANGLE(22.0f))
		{
			item->Pose.Orientation.z = ANGLE(22.0f);
		}
		else if (item->Pose.Orientation.z < -ANGLE(22.0f))
		{
			item->Pose.Orientation.z = -ANGLE(22.0f);
		}
	}

	if (player.Context.WaterCurrentActive && player.Control.WaterStatus != WaterStatus::FlyCheat)
		LaraWaterCurrent(item, coll);

	AnimateItem(item);
	item->Pose.Translate(item->Pose.Orientation, item->Animation.Velocity.y);

	DoObjectCollision(item, coll);
	HandlePlayerInteraction(*item);

	if (player.Context.Vehicle == NO_VALUE)
		HandlePlayerBehaviorState(*item, *coll, PlayerBehaviorStateRoutineType::Collision);

	UpdateLaraRoom(item, 0);
	HandleWeapon(*item);

	ProcessSectorFlags(item);
	TestTriggers(item, false);
	TestVolumes(item->Index);
}

void LaraCheat(ItemInfo* item, CollisionInfo* coll)
{
	auto& player = GetLaraInfo(*item);

	item->HitPoints = LARA_HEALTH_MAX;
	player.Status.Air = LARA_AIR_MAX;
	player.Status.Exposure = LARA_EXPOSURE_MAX;
	player.Status.Poison = 0;
	player.Status.Stamina = LARA_STAMINA_MAX;
	player.Context.InteractedItem = NO_VALUE;

	LaraUnderwater(item, coll);

	if (IsHeld(In::Walk) && !IsHeld(In::Look))
	{
		if (TestEnvironment(ENV_FLAG_WATER, item) ||
			(player.Context.WaterSurfaceDist > 0 && player.Context.WaterSurfaceDist != -NO_HEIGHT))
		{
			SetAnimation(item, LA_UNDERWATER_IDLE);
			player.Control.WaterStatus = WaterStatus::Underwater;
		}
		else
		{
			SetAnimation(item, LA_STAND_IDLE);
			item->Pose.Orientation.x = 0;
			item->Pose.Orientation.z = 0;
			player.Control.WaterStatus = WaterStatus::Dry;
		}

		ResetPlayerFlex(item);
		InitializeLaraMeshes(item);
		item->Animation.IsAirborne = false;
		item->HitPoints = LARA_HEALTH_MAX;
		player.Control.HandStatus = HandStatus::Free;
		player.ExtraAnim = NO_VALUE;
	}

	// Open doors in front by pressing the Draw button.
	if (IsClicked(In::Draw))
	{
		auto los = GetItemLosCollision(item->Pose.Position.ToVector3(), item->RoomNumber, item->Pose.Orientation.ToDirection(), BLOCK(2));

		if (los.has_value() && los.value().Item)
		{
			auto& losValue = los.value();
			auto objectName = GetObjectName(losValue.Item->ObjectNumber);

			if (losValue.Distance <= BLOCK(1.5f) && objectName.find("DOOR") != std::string::npos)
			{
				losValue.Item->Flags |= CODE_BITS;
				Trigger(losValue.Item->Index);
			}
		}
	}
}

void UpdateLara(ItemInfo* item, bool isTitle)
{
	if (isTitle && !g_GameFlow->IsLaraInTitleEnabled())
		return;

	// HACK: backup controls until proper control lock is implemented -- Lwmte, 07.12.22
	auto actionMap = ActionMap;

	if (isTitle)
		ClearAllActions();

	// Control player.
	InItemControlLoop = true;

	// Modern controls: the player input is rewritten for the player's tick, then restored. -- divezzi, 10.10.26
	ModernControls::ApplyInput(*item);
	LaraControl(item, &LaraCollision);
	ModernControls::RestorePlayerInput();
	HandlePlayerFlyCheat(*item);
	InItemControlLoop = false;
	KillMoveItems();

	if (isTitle)
		ActionMap = actionMap;

	// Update player animations.
	g_Renderer.UpdateLaraAnimations(true);

	// Update player effects.
	HairEffect.Update(*item);
	HandlePlayerWetnessDrips(*item);
	HandlePlayerDiveBubbles(*item);
	ProcessEffects(item);
}

// Offset values may be used to account for the quirk of room traversal only being able to occur at portals.
bool UpdateLaraRoom(ItemInfo* item, int height, int xOffset, int zOffset)
{
	auto point = Geometry::TranslatePoint(item->Pose.Position, item->Pose.Orientation.y, zOffset, height, xOffset);

	// Hacky L-shaped Location traversal.
	item->Location = GetRoomVector(item->Location, point);
	item->Location = GetRoomVector(item->Location, Vector3i(item->Pose.Position.x, point.y, item->Pose.Position.z));
	item->Floor = GetSurfaceHeight(item->Location, item->Pose.Position.x, item->Pose.Position.z, true).value_or(NO_HEIGHT);

	if (item->RoomNumber != item->Location.RoomNumber)
	{
		ItemNewRoom(item->Index, item->Location.RoomNumber);
		return true;
	}

	return false;
}
