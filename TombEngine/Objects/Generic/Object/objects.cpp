#include "framework.h"
#include "Objects/Generic/Object/objects.h"

#include "Game/Animation/Animation.h"
#include "Game/camera.h"
#include "Game/collision/collide_item.h"
#include "Game/control/control.h"
#include "Game/effects/effects.h"
#include "Game/Hud/Hud.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/ModernControls/ModernControls.h"
#include "Game/Setup.h"
#include "Renderer/RendererEnums.h"
#include "Sound/sound.h"
#include "Specific/configuration.h"
#include "Specific/Input/Input.h"
#include "Specific/level.h"

using namespace TEN::Animation;
using namespace TEN::Hud;
using namespace TEN::Input;

const auto TightRopePos = Vector3i::Zero;
const ObjectCollisionBounds TightRopeBounds =
{
	GameBoundingBox(
		-CLICK(1), CLICK(1),
		0, 0,
		-CLICK(1), CLICK(1)
	),
	std::pair(
		EulerAngles(ANGLE(-10.0f), ANGLE(-30.0f), ANGLE(-10.0f)),
		EulerAngles(ANGLE(10.0f), ANGLE(30.0f), ANGLE(10.0f))
	)
};
const ObjectCollisionBounds ParallelBarsBounds =
{
	GameBoundingBox(
		-640, 640,
		704, 832,
		-96, 96
	),
	std::pair(
		EulerAngles(ANGLE(-10.0f), ANGLE(-30.0f), ANGLE(-10.0f)),
		EulerAngles(ANGLE(10.0f), ANGLE(30.0f), ANGLE(10.0f))
	)
};

void ControlAnimatingSlots(short itemNumber)
{
	// TODO: TR5 has here a series of hardcoded OCB codes, this function actually is just a placeholder
	auto* item = &g_Level.Items[itemNumber];

	if (TriggerActive(item))
		AnimateItem(item);
}

void ControlTriggerTriggerer(short itemNumber)
{
	auto* item = &g_Level.Items[itemNumber];
	FloorInfo* floor = GetFloor(item->Pose.Position.x, item->Pose.Position.y, item->Pose.Position.z, &item->RoomNumber);

	if (floor->Flags.MarkTriggerer)
	{
		if (TriggerActive(item))
			floor->Flags.MarkTriggererActive = true;
		else
			floor->Flags.MarkTriggererActive = false;
	}
}

void TightropeCollision(short itemNumber, ItemInfo* laraItem, CollisionInfo* coll)
{
	auto* laraInfo = GetLaraInfo(laraItem);
	auto* tightropeItem = &g_Level.Items[itemNumber];

	g_Hud.InteractionHighlighter.Test(*laraItem, *tightropeItem, InteractionMode::Custom);
	
	if ((!IsHeld(In::Action) ||
		laraItem->Animation.ActiveState != LS_IDLE ||
		laraItem->Animation.AnimNumber != LA_STAND_IDLE ||
		laraItem->Status == ITEM_INVISIBLE ||
		laraInfo->Control.HandStatus != HandStatus::Free) &&
		(!laraInfo->Control.IsMoving || laraInfo->Context.InteractedItem !=itemNumber))
	{
		if (laraItem->Animation.ActiveState == LS_TIGHTROPE_WALK &&
		   laraItem->Animation.TargetState != LS_TIGHTROPE_DISMOUNT &&
		   !laraInfo->Control.Tightrope.CanDismount)
		{
			if (tightropeItem->Pose.Orientation.y == laraItem->Pose.Orientation.y)
			{
				if (abs(tightropeItem->Pose.Position.x - laraItem->Pose.Position.x) + abs(tightropeItem->Pose.Position.z - laraItem->Pose.Position.z) < 640)
					laraInfo->Control.Tightrope.CanDismount = true;
			}
		}
	}
	else
	{
		tightropeItem->Pose.Orientation.y += -ANGLE(180.0f);

		if (TestLaraPosition(TightRopeBounds, tightropeItem, laraItem))
		{
			if (MoveLaraPosition(TightRopePos, tightropeItem, laraItem))
			{
				laraItem->Animation.ActiveState = LS_TIGHTROPE_ENTER;
				laraItem->Animation.AnimNumber = LA_TIGHTROPE_START;
				laraItem->Animation.FrameNumber = 0;
				laraInfo->Control.IsMoving = false;
				ResetPlayerFlex(laraItem);
				laraInfo->Control.Tightrope.Balance = 0;
				laraInfo->Control.Tightrope.CanDismount = false;
				laraInfo->Control.Tightrope.TightropeItem = itemNumber;
				laraInfo->Control.Tightrope.TimeOnTightrope = 0;

				// Remastered controls: each tightrope starts with the turn latch released. -- divezzi, 11.10.26
				if (g_Configuration.IsUsingRemasteredControls())
					laraInfo->Control.Modern.IsTightropeTurnLatched = false;
			}
			else
			{
				laraInfo->Context.InteractedItem = itemNumber;
			}

			tightropeItem->Pose.Orientation.y += -ANGLE(180.0f);
		}
		else
		{
			if (laraInfo->Control.IsMoving && laraInfo->Context.InteractedItem == itemNumber)
				laraInfo->Control.IsMoving = false;

			tightropeItem->Pose.Orientation.y += -ANGLE(180.0f);
		}
	}
}

void HorizontalBarCollision(short itemNumber, ItemInfo* laraItem, CollisionInfo* coll)
{
	auto* laraInfo = GetLaraInfo(laraItem);
	auto* barItem = &g_Level.Items[itemNumber];

	if (ModernControls::IsGrabHeld() &&
		laraItem->Animation.ActiveState == LS_REACH &&
		laraItem->Animation.AnimNumber == LA_REACH &&
		laraInfo->Control.HandStatus == HandStatus::Free)
	{
		int test1 = TestLaraPosition(ParallelBarsBounds, barItem, laraItem);
		int test2 = 0;
		if (!test1)
		{
			barItem->Pose.Orientation.y += -ANGLE(180.0f);
			test2 = TestLaraPosition(ParallelBarsBounds, barItem, laraItem);
			barItem->Pose.Orientation.y += -ANGLE(180);
		}

		if (test1 || test2)
		{
			laraItem->Animation.ActiveState = LS_MISC_CONTROL;
			laraItem->Animation.AnimNumber = LA_SWINGBAR_GRAB;
			laraItem->Animation.FrameNumber = 0;
			laraItem->Animation.Velocity.y = false;
			laraItem->Animation.IsAirborne = false;

			ResetPlayerFlex(laraItem);

			if (test1)
				laraItem->Pose.Orientation.y = barItem->Pose.Orientation.y;
			else
				laraItem->Pose.Orientation.y = barItem->Pose.Orientation.y - ANGLE(180.0f);

			auto pos1 = GetJointPosition(laraItem, LM_LHAND, Vector3i(0, -128, 512));
			auto pos2 = GetJointPosition(laraItem, LM_RHAND, Vector3i(0, -128, 512));
		
			if (laraItem->Pose.Orientation.y & 0x4000)
				laraItem->Pose.Position.x += barItem->Pose.Position.x - ((pos1.x + pos2.x) >> 1);
			else
				laraItem->Pose.Position.z += barItem->Pose.Position.z - ((pos1.z + pos2.z) / 2);
			laraItem->Pose.Position.y += barItem->Pose.Position.y - ((pos1.y + pos2.y) / 2);
			laraItem->Parenting.Attach(*barItem);
			laraInfo->Context.InteractedItem = itemNumber;
		}
		else
			ObjectCollision(itemNumber, laraItem, coll);
	}
	else if (laraItem->Animation.ActiveState != LS_HORIZONTAL_BAR_SWING)
		ObjectCollision(itemNumber, laraItem, coll);
}

void CutsceneRopeControl(short itemNumber) 
{
	auto* ropeItem = &g_Level.Items[itemNumber];

	auto pos1 = GetJointPosition(&g_Level.Items[ropeItem->ItemFlags[2]], 0, Vector3i(-128, -72, -16));
	auto pos2 = GetJointPosition(&g_Level.Items[ropeItem->ItemFlags[3]], 0, Vector3i(830, -12, 0));

	ropeItem->Pose.Position = pos2;

	int dx = (pos2.x - pos1.x) * (pos2.x - pos1.x);
	int dy = (pos2.y - pos1.y) * (pos2.y - pos1.y);
	int dz = (pos2.z - pos1.z) * (pos2.z - pos1.z);

	ropeItem->ItemFlags[1] = ((sqrt(dx + dy + dz) * 2) + sqrt(dx + dy + dz)) * 2;
	ropeItem->Pose.Orientation.x = ANGLE(-26.75f);
}

void HybridCollision(short itemNumber, ItemInfo* laraItem, CollisionInfo* coll) 
{
	auto* item = &g_Level.Items[itemNumber];

	/*if (gfCurrentLevel == LVL5_SINKING_SUBMARINE)
	{
		if (item->frameNumber < g_Level.Anims[item->animNumber].frame_end)
		{
			ObjectCollision(itemNumber, laraitem, coll);
		}
	}*/
}

void InitializeTightrope(short itemNumber)
{
	auto* tightropeItem = &g_Level.Items[itemNumber];

	if (tightropeItem->Pose.Orientation.y > 0)
	{
		if (tightropeItem->Pose.Orientation.y == ANGLE(90.0f))
			tightropeItem->Pose.Position.x -= CLICK(1);
	}
	else if (tightropeItem->Pose.Orientation.y)
	{
		if (tightropeItem->Pose.Orientation.y == ANGLE(-180.0f))
			tightropeItem->Pose.Position.z += CLICK(1);
		else if (tightropeItem->Pose.Orientation.y == ANGLE(-90.0f))
			tightropeItem->Pose.Position.x += CLICK(1);
	}
	else
		tightropeItem->Pose.Position.z -= CLICK(1);
}

void InitializeAnimating(short itemNumber)
{
	/*auto* item = &g_Level.Items[itemNumber];
	item->ActiveState = 0;
	item->animNumber = 0;
	item->frameNumber = 0;*/
}

void AnimatingControl(short itemNumber)
{
	auto& item = g_Level.Items[itemNumber];

	if (TriggerActive(&item))
	{
		item.Status = ITEM_ACTIVE;
		AnimateItem(item);

		if (item.TriggerFlags == 666) //OCB used for the helicopter animating in the Train level.
		{
			auto pos = GetJointPosition(item, 0);
			SoundEffect(SFX_TR4_HELICOPTER_LOOP, (Pose*)&pos);

			if (TestLastFrame(item))
			{
				item.Flags &= 0xC1;
				RemoveActiveItem(itemNumber);
				item.Status = ITEM_NOT_ACTIVE;
			}
		}
	}
	else if (item.TriggerFlags == 2) //Make the animating dissapear when anti-triggered.
	{
		RemoveActiveItem(itemNumber);
		item.Status = ITEM_INVISIBLE;
	}

	// TODO: ID_SHOOT_SWITCH2 is probably the bell in Trajan Markets, use Lua for that.
	/*if (TestLastFrame(item))
	{
		item->frameNumber = 0;
		RemoveActiveItem(itemNumber);
		item->aiBits = 0;
		item->status = ITEM_NOT_ACTIVE;
	}*/
}

void EarthquakeControl(short itemNumber)
{
	auto& item = g_Level.Items[itemNumber];

	if (!TriggerActive(&item))
		return;

	if (item.TriggerFlags)
	{
		// OCB 333 and 888 are legacy modes for TR4 compatibility.
		// Any other positive OCB value triggers an earthquake for specified amount of seconds.
		// Any negative OCB value triggers a rumble sound effect for specified amount of seconds.

		bool legacyMode888 = (item.TriggerFlags == 888);
		bool legacyMode333 = (item.TriggerFlags == 333);

		int timeout = (legacyMode888 ? 5 : (legacyMode333 ? 16 : abs(item.TriggerFlags))) * FPS;
		float volume = std::clamp((float)(timeout - item.ItemFlags[0]) / (float)FPS, 0.01f, 1.0f); // Fadeout for the last second.

		if (!legacyMode333 && item.TriggerFlags > 0)
			Camera.bounce = -64 - (GetRandomControl() & 0x1F);

		SoundEffect(SFX_TR4_EARTHQUAKE_LOOP, nullptr, SoundEnvironment::Always, 1.0f, volume);

		item.ItemFlags[0]++;

		if (item.ItemFlags[0] >= timeout)
			KillItem(itemNumber);
	}
	else
	{
		if (!item.ItemFlags[1])
			item.ItemFlags[1] = 100;

		if (!item.ItemFlags[2])
		{
			if (abs(item.ItemFlags[0] - item.ItemFlags[1]) < 16)
			{
				if (item.ItemFlags[1] == 20)
				{
					item.ItemFlags[1] = 100;
					item.ItemFlags[2] = (GetRandomControl() & 0x7F) + 90;
				}
				else
				{
					item.ItemFlags[1] = 20;
					item.ItemFlags[2] = (GetRandomControl() & 0x7F) + 30;
				}
			}
		}

		if (item.ItemFlags[2])
			item.ItemFlags[2]--;

		if (item.ItemFlags[0] <= item.ItemFlags[1])
			item.ItemFlags[0] += (GetRandomControl() & 7) + 2;
		else
			item.ItemFlags[0] -= (GetRandomControl() & 7) + 2;

		float pitch = (item.ItemFlags[0] / 100.0f) / 2.0f;
		SoundEffect(SFX_TR4_EARTHQUAKE_LOOP, nullptr, SoundEnvironment::Always, 1.0f + pitch);
		Camera.bounce = -item.ItemFlags[0];
	}
}


