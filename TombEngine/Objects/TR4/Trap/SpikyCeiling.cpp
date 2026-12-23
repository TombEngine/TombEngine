#include "framework.h"
#include "Objects/TR4/Trap/SpikyCeiling.h"

#include "Game/Animation/Animation.h"
#include "Game/collision/collide_item.h"
#include "Game/collision/collide_room.h"
#include "Game/collision/Point.h"
#include "Game/collision/sphere.h"
#include "Game/control/control.h"
#include "Game/effects/effects.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Scripting/Internal/TEN/Properties/PropertyHandler.h"
#include "Scripting/Internal/TEN/Properties/PropertyNames.h"
#include "Sound/sound.h"
#include "Specific/level.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Point;
using namespace TEN::Collision::Sphere;
using namespace TEN::Scripting::Properties;

namespace TEN::Entities::Traps
{
	constexpr auto SPIKY_CEILING_HARM_DAMAGE = 15;
	constexpr auto SPIKY_CEILING_DEFAULT_SPEED = 5;

	void ControlSpikyCeiling(short itemNumber)
	{
		auto& item = g_Level.Items[itemNumber];

		if (!TriggerActive(&item) || item.Status == ITEM_DEACTIVATED)
			return;

		// Stop moving on collision with floor or ceiling.
		bool shatterStatics = PropertyHandler::Get(item, PropName_ShatterStatics, true);
		bool killEnemies = PropertyHandler::Get(item, PropName_KillEnemies, true);
		if (TestMovingTrapCollision(item, shatterStatics, killEnemies))
		{
			item.Status = ITEM_DEACTIVATED;
			StopSoundEffect(SFX_TR4_ROLLING_BALL);
			return;
		}

		// Move. Positive value moves down, negative value moves up.
		int defaultVelocity = item.TriggerFlags ? item.TriggerFlags : SPIKY_CEILING_DEFAULT_SPEED;
		item.Pose.Position.y += PropertyHandler::Get(item, PropName_VerticalVelocity, defaultVelocity, item.TriggerFlags != 0);

		auto pointColl = GetPointCollision(item);
		if (pointColl.GetRoomNumber() != item.RoomNumber)
			ItemNewRoom(itemNumber, pointColl.GetRoomNumber());

		SoundEffect(SFX_TR4_ROLLING_BALL, &item.Pose);
	}

	void CollideSpikyCeiling(short itemNumber, ItemInfo* playerItem, CollisionInfo* coll)
	{
		auto& item = g_Level.Items[itemNumber];

		if (item.ObjectNumber != ID_SPIKY_CEILING)
			return;

		// Collide with objects.
		if (item.Status == ITEM_ACTIVE)
		{
			if (!TestBoundsCollide(&item, playerItem, coll->Setup.Radius))
				return;

			HandleItemSphereCollision(item, *playerItem);
		}
		else if (item.Status != ITEM_INVISIBLE)
		{
			ObjectCollision(itemNumber, playerItem, coll);
		}
		
		// Damage entity.
		if (TestBoundsCollide(&item, playerItem, coll->Setup.Radius))
		{
			DoDamage(playerItem, PropertyHandler::Get(item, PropName_Damage, SPIKY_CEILING_HARM_DAMAGE));
			DoLotsOfBlood(playerItem->Pose.Position.x, playerItem->Pose.Position.y - CLICK(3), playerItem->Pose.Position.z, 4, playerItem->Pose.Orientation.y, playerItem->RoomNumber, 3);
			playerItem->TouchBits.ClearAll();

			SoundEffect(SFX_TR4_LARA_GRABFEET, &playerItem->Pose);
		}
	}
}
