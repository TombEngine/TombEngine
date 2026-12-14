#include "framework.h"
#include "Game/items.h"

#include "Game/Animation/Animation.h"
#include "Game/collision/floordata.h"
#include "Game/collision/collide_room.h"
#include "Game/collision/Point.h"
#include "Game/control/control.h"
#include "Game/control/volume.h"
#include "Game/effects/effects.h"
#include "Game/effects/item_fx.h"
#include "Game/effects/tomb4fx.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/pickup/pickup.h"
#include "Game/savegame.h"
#include "Game/Setup.h"
#include "Math/Math.h"
#include "Objects/Generic/Object/BridgeObject.h"
#include "Objects/Generic/Object/Pushable/PushableInfo.h"
#include "Objects/Generic/Object/Pushable/PushableObject.h"
#include "Renderer/Renderer.h"
#include "Scripting/Include/Objects/ScriptInterfaceObjectsHandler.h"
#include "Scripting/Include/ScriptInterfaceGame.h"
#include "Scripting/Internal/TEN/Objects/ObjectIDs.h"
#include "Sound/sound.h"
#include "Specific/clock.h"
#include "Specific/Input/Input.h"
#include "Specific/level.h"
#include "Specific/trutils.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Floordata;
using namespace TEN::Collision::Point;
using namespace TEN::Collision::Room;
using namespace TEN::Control::Volumes;
using namespace TEN::Effects::Items;
using namespace TEN::Entities::Generic;
using namespace TEN::Input;
using namespace TEN::Math;
using namespace TEN::Utils;
using TEN::Renderer::g_Renderer;

constexpr auto ITEM_DEATH_TIMEOUT = 4 * FPS;

void OffsetBlendData::SetLinear(const Vector3& posOffset, const EulerAngles& orientOffset, float vel, short turnRate, float delayInSec)
{
	Mode = OffsetBlendMode::Linear;
	IsActive = true;
	TimeDelay = (int)std::round(delayInSec * (float)FPS);

	PosOffset = posOffset;
	OrientOffset = orientOffset;
	Vel = std::max(vel, 0.0f);
	TurnRate = (short)std::max((int)turnRate, 0);
}

void OffsetBlendData::SetSmooth(const Vector3& posOffset, const EulerAngles& orientOffset, float alpha, float delayInSec)
{
	alpha = std::clamp(alpha, 0.0f, 1.0f);

	Mode = OffsetBlendMode::Smooth;
	IsActive = true;
	TimeDelay = (int)std::round(delayInSec * (float)FPS);
	PosOffset = posOffset;
	OrientOffset = orientOffset;
	Alpha = alpha;
}

void OffsetBlendData::Clear()
{
	*this = {};
}

void OffsetBlendData::DrawDebug() const
{
	g_Renderer.PrintDebugMessage("IsActive: %d", IsActive);
	g_Renderer.PrintDebugMessage("TimeAcive: %d", TimeActive);
	g_Renderer.PrintDebugMessage("DelayTime: %d", TimeDelay);
	g_Renderer.PrintDebugMessage("PosOffset: %.3f, %.3f, %.3f", PosOffset.x, PosOffset.y, PosOffset.z);
	g_Renderer.PrintDebugMessage("OrientOffset: %.3f, %.3f, %.3f", TO_DEGREES(OrientOffset.x), TO_DEGREES(OrientOffset.y), TO_DEGREES(OrientOffset.z));
	g_Renderer.PrintDebugMessage("Alpha: %.3f", Alpha);
}

void ItemInfo::HandleOffsetBlend()
{
	constexpr auto TIME_ACTIVE_MAX = 3.0f;

	// Offset blend inactive; return early.
	if (!OffsetBlend.IsActive)
		return;

	// Update time delay.
	if (OffsetBlend.TimeDelay > 0)
	{
		OffsetBlend.TimeDelay--;
		if (OffsetBlend.TimeDelay < 0)
			OffsetBlend.TimeDelay = 0;

		return;
	}

	// Update time active.
	OffsetBlend.TimeActive++;

	// Handle offset blend.
	bool isPosStepStalled = false;
	switch (OffsetBlend.Mode)
	{
	default:
	case OffsetBlendMode::Linear:
	{
		// Calculate position step at constant speed.
		auto posOffsetStep = Vector3::Zero;
		if (OffsetBlend.Vel > 0.0f)
		{
			float dist = OffsetBlend.PosOffset.Length();
			posOffsetStep = (dist > OffsetBlend.Vel) ? (OffsetBlend.PosOffset * (OffsetBlend.Vel / dist)) : OffsetBlend.PosOffset;
		}
		auto posOffsetStepI = Vector3i(posOffsetStep);

		// Calculate orientation step at constant turn rate.
		auto orientOffsetStep = EulerAngles::Identity;
		if (OffsetBlend.TurnRate > 0)
		{
			auto prevOrient = OffsetBlend.OrientOffset;
			OffsetBlend.OrientOffset = EulerAngles::InterpolateConstant(OffsetBlend.OrientOffset, EulerAngles::Identity, OffsetBlend.TurnRate);
			orientOffsetStep = prevOrient - OffsetBlend.OrientOffset;
		}

		// Apply offsets.
		Pose.Position += posOffsetStepI;
		Pose.Orientation += orientOffsetStep;

		// Update offsets.
		OffsetBlend.PosOffset -= posOffsetStep;

		// A sub-unit remainder can never be applied step by step, so finish once the step stalls.
		isPosStepStalled = (posOffsetStepI == Vector3i::Zero);
	}
	break;

	case OffsetBlendMode::Smooth:
	{
		// Calculate offset steps.
		auto posOffsetStep = Vector3i(Vector3::Lerp(Vector3::Zero, OffsetBlend.PosOffset, OffsetBlend.Alpha));
		auto orientOffsetStep = EulerAngles::Lerp(EulerAngles::Identity, OffsetBlend.OrientOffset, OffsetBlend.Alpha);

		// TODO: Raycast to test for obstructions.
		//if (raycastFail)
		//	OffsetBlend.TimeActive = TIME_ACTIVE_MAX;

		// Apply offsets.
		Pose.Position += posOffsetStep;
		Pose.Orientation += orientOffsetStep;

		// Update offsets.
		OffsetBlend.PosOffset -= posOffsetStep.ToVector3();
		OffsetBlend.OrientOffset -= orientOffsetStep;

		// A sub-unit remainder can never be applied step by step, so finish once the step stalls.
		isPosStepStalled = (posOffsetStep == Vector3i::Zero);
	}
	break;
	}

	// Offset blending complete; apply remaining offset and clear.
	if (((isPosStepStalled || OffsetBlend.PosOffset.Length() <= EPSILON) &&
		EulerAngles::Compare(OffsetBlend.OrientOffset, EulerAngles::Identity)) ||
		OffsetBlend.TimeActive >= (int)round(TIME_ACTIVE_MAX * (float)FPS))
	{
		Pose.Position += OffsetBlend.PosOffset;
		Pose.Orientation += OffsetBlend.OrientOffset;
		OffsetBlend.Clear();
	}
}

float MoveableAnimBlendData::GetAlpha() const
{
	float curveX = (FrameCount != 0) ? ((float)FrameNumber / (float)FrameCount) : 0.0f;
	return Curve.GetY(curveX);
}

bool MoveableAnimBlendData::IsEnabled() const
{
	return (FrameCount != 0);
}

int MoveableModelData::GetSkinGlobalIndex() const
{
	if (SkinObjectID == NO_VALUE)
		return NO_VALUE;

	const auto& obj = Objects[SkinObjectID];

	if (SkinSwapIndex != NO_VALUE)
		return obj.meshIndex + SkinSwapIndex;

	return obj.skinIndex;
}

BoundingBox ItemInfo::GetAabb() const
{
	return Geometry::GetAabb(GetObb());
}

BoundingOrientedBox ItemInfo::GetObb() const
{
	// Get anim data.
	const auto& anim = GetAnimData(*this);
	int frameNumber = std::clamp(Animation.FrameNumber, 0, (int)anim.Frames.size() - 1);
	auto rootMotionCounteract = anim.GetRootMotionCounteraction(frameNumber);

	// Compute offset.
	const auto& relOffset = anim.Frames[frameNumber].LocalAabb.Center;
	const auto orient = Pose.Orientation + rootMotionCounteract.Rotation;

	auto rotMatrix = orient.ToRotationMatrix();
	auto offset = Vector3::Transform(relOffset + rootMotionCounteract.Translation, rotMatrix);

	// Get extents.
	const auto& extents = anim.Frames[frameNumber].LocalAabb.Extents;

	// Create and return OBB.
	return BoundingOrientedBox(Pose.Position.ToVector3() + offset, extents, orient.ToQuaternion());
}

std::vector<BoundingSphere> ItemInfo::GetSpheres() const
{
	return g_Renderer.GetSpheres(Index);
}

bool ItemInfo::TestOcb(short ocbFlags) const
{
	return ((TriggerFlags & ocbFlags) == ocbFlags);
}

void ItemInfo::RemoveOcb(short ocbFlags)
{
	TriggerFlags &= ~ocbFlags;
}

void ItemInfo::ClearAllOcb()
{
	TriggerFlags = 0;
}

bool ItemInfo::TestFlags(int id, short flags) const
{
	if (id < 0 || id > 7)
		return false;

	return (ItemFlags[id] & flags) != 0;
}

bool ItemInfo::TestFlagField(int id, short flags) const
{
	if (id < 0 || id > 7)
		return false;

	return (ItemFlags[id] == flags);
}

short ItemInfo::GetFlagField(int id) const
{
	if (id < 0 || id > 7)
		return 0;

	return ItemFlags[id];
}

void ItemInfo::SetFlagField(int id, short flags)
{
	if (id < 0 || id > 7)
		return;

	ItemFlags[id] = flags;
}

void ItemInfo::ClearFlags(int id, short flags)
{
	if (id < 0 || id > 7)
		return;

	ItemFlags[id] &= ~flags;
}

bool ItemInfo::TestMeshSwapFlags(unsigned int flags)
{
	for (int i = 0; i < Model.MeshIndex.size(); i++)
	{
		if (flags & (1 << i))
		{
			if (Model.MeshIndex[i] == (Model.BaseMesh + i))
				return false;
		}
	}

	return true;
}

bool ItemInfo::TestMeshSwapFlags(const std::vector<unsigned int>& flags)
{
	auto bits = BitField::Default;
	bits.Set(flags);
	return TestMeshSwapFlags(bits.ToPackedBits());
}

void ItemInfo::SetMeshSwapFlags(unsigned int flags, bool clear)
{
	const auto& object = Objects[ObjectNumber];

	bool isMeshSwapPresent = (object.meshSwapSlot != NO_VALUE && Objects[object.meshSwapSlot].loaded);

	for (int i = 0; i < Model.MeshIndex.size(); i++)
	{
		if (isMeshSwapPresent && (flags & (1 << i)))
		{
			if (clear)
			{
				Model.MeshIndex[i] = Model.BaseMesh + i;
			}
			else
			{
				const auto& meshSwapObject = Objects[object.meshSwapSlot];
				Model.MeshIndex[i] = meshSwapObject.meshIndex + i;
			}
		}
		else
		{
			Model.MeshIndex[i] = Model.BaseMesh + i;
		}
	}
}

void ItemInfo::SetMeshSwapFlags(const std::vector<unsigned int>& flags, bool clear)
{
	auto bits = BitField::Default;
	bits.Set(flags);
	SetMeshSwapFlags(bits.ToPackedBits(), clear);
}

void ItemInfo::ResetModelToDefault()
{
	const auto& object = Objects[ObjectNumber];

	if (object.nmeshes > 0)
	{
		Model.MeshIndex.resize(object.nmeshes);
		Model.BaseMesh = object.meshIndex;
		Model.SkinObjectID = ObjectNumber;
		Model.SkinSwapIndex = NO_VALUE;

		for (int i = 0; i < Model.MeshIndex.size(); i++)
			Model.MeshIndex[i] = Model.BaseMesh + i;

		Model.Mutators.resize(object.nmeshes);
		for (auto& mutator : Model.Mutators)
			mutator = {};
	}
	else
	{
		Model.Mutators.clear();
		Model.MeshIndex.clear();

		// Reset skinning for mesh-less/virtual objects (e.g. ID_BODY_PART), otherwise a reused item
		// slot keeps a stale skin index and renders garbage when drawn with the borrowed mesh.
		Model.SkinObjectID = NO_VALUE;
		Model.SkinSwapIndex = NO_VALUE;
	}
}

void ItemInfo::SetAnimBlend(int frameCount, const BezierCurve2& curve)
{
	// Return early if no new blend.
	if (frameCount <= 0)
		return;

	const auto& object = Objects[ObjectNumber];

	const auto& anim = GetAnimData(*this);
	auto rootMotionCounteract = anim.GetRootMotionCounteraction(Animation.FrameNumber);

	const auto& rootPos = anim.Frames[Animation.FrameNumber].RootPosition;
	auto boneRot = rootMotionCounteract.Rotation.ToQuaternion();

	// HACK: Update bone orientations in renderer if blend is engaged to prevent blending from default pose.
	if (IsLara())
	{
		g_Renderer.UpdateLaraAnimations(true);
	}
	else
	{
		g_Renderer.UpdateItemAnimations(Index, true);
	}

	Animation.Blend.FrameNumber = 0;
	Animation.Blend.FrameCount = frameCount;
	Animation.Blend.Curve = curve;
	Animation.Blend.Velocity = Animation.Velocity;
	Animation.Blend.RootPosition = rootPos + rootMotionCounteract.Translation;

	for (int i = 0; i < object.nmeshes; i++)
	{
		auto boneOrient = GetBoneOrientation(*this, i);
		Animation.Blend.BoneOrientations[i] = boneOrient * boneRot;
	}
}

void ItemInfo::DisableAnimBlend()
{
	Animation.Blend = {};
}

bool ItemInfo::IsLara() const
{
	return Data.is<LaraInfo*>();
}

bool ItemInfo::IsCreature() const
{
	return Data.is<CreatureInfo>();
}

bool ItemInfo::IsBridge() const
{
	return Contains(BRIDGE_OBJECT_IDS, ObjectNumber);
}

ItemInfo* ItemHandler::Get() const
{
	if (g_Level.Items.empty() || _index == NO_VALUE)
		return nullptr;

	if (_index < 0 || _index >= g_Level.Items.size())
	{
#if _DEBUG
		TENLog(fmt::format("Attempt to access invalid item index {}.", _index), LogLevel::Warning);
#endif
		return &g_Level.Items[0];
	}

	return &g_Level.Items[_index];
}

ItemHandler& ItemHandler::operator=(ItemInfo* ptr)
{
	if (ptr)
		_index = ptr->Index;
	else
		_index = NO_VALUE;

	return *this;
}

ItemHandler::operator ItemInfo* () const
{
	return Get();
}

ItemInfo* ItemHandler::operator->() const
{
	return static_cast<ItemInfo*>(*this);
}

ItemInfo& ItemHandler::operator*() const
{
	if (_index < 0 || _index >= g_Level.Items.size())
	{
#if _DEBUG
		TENLog(fmt::format("Attempt to dereference invalid item index {}.", _index), LogLevel::Warning);
#endif
		return g_Level.Items[0];
	}

	return g_Level.Items[_index];
}

bool TestState(int refState, const std::vector<int>& stateList)
{
	for (const auto& state : stateList)
	{
		if (state == refState)
			return true;
	}

	return false;
}

static void GameScriptHandleKilled(short itemNumber, bool destroyed)
{
	auto* item = &g_Level.Items[itemNumber];

	g_GameScriptEntities->TryRemoveColliding(itemNumber, true);
	if (!item->Callbacks[(int)EntityCallbackPoint::Killed].empty())
		g_GameScript->ExecuteFunction(item->Callbacks[(int)EntityCallbackPoint::Killed], itemNumber);

	if (destroyed)
	{
		g_GameScriptEntities->NotifyKilled(item);
		item->Name.clear();
		item->Callbacks = {};
	}
}

void KillItem(short const itemNumber)
{
	if (itemNumber < 0 || itemNumber >= g_Level.Items.size())
	{
		TENLog(fmt::format("Attempted to kill item with invalid index {}.", itemNumber), LogLevel::Error);
		return;
	}

	if (InItemControlLoop)
	{
		ItemNewRooms[2 * ItemNewRoomNo] = itemNumber | 0x8000;
		ItemNewRoomNo++;
		return;
	}

	auto* item = &g_Level.Items[itemNumber];

	DetatchSpark(itemNumber, SP_ITEM);
	item->Active = false;

	RemoveFromVector(ActiveItems, itemNumber);

	// Detach the killed item from its own parent, and detach all children.
	item->Parenting.Detach();

	for (auto& otherItem : g_Level.Items)
	{
		if (otherItem.Parenting.ParentObject == itemNumber)
			otherItem.Parenting.Detach();
	}

	if (item->RoomNumber != NO_VALUE)
		RemoveFromVector(g_Level.Rooms[item->RoomNumber].itemNumbers, itemNumber);

	if (item == Lara.TargetEntity)
		Lara.TargetEntity = nullptr;

	if (item->ObjectNumber != GAME_OBJECT_ID::ID_NO_OBJECT && item->IsBridge())
	{
		auto& bridge = GetBridgeObject(*item);
		bridge.Disable(*item);
	}

	GameScriptHandleKilled(itemNumber, true);

	if (itemNumber >= g_Level.NumItems)
		FreeItemSlots.push_back(itemNumber);
	else
		item->Flags |= IFLAG_KILLED;
}

void RemoveAllItemsInRoom(short roomNumber, short objectNumber)
{
	auto& room = g_Level.Rooms[roomNumber];

	for (int itemNumber : room.itemNumbers)
	{
		auto& item = g_Level.Items[itemNumber];

		if (item.ObjectNumber == objectNumber)
		{
			RemoveActiveItem(itemNumber);
			item.Status = ITEM_NOT_ACTIVE;
			item.Flags &= 0xC1;
		}
	}
}

void AddActiveItem(short itemNumber)
{
	auto* item = &g_Level.Items[itemNumber];
	item->Flags |= IFLAG_TRIGGERED;

	if (Objects[item->ObjectNumber].control == nullptr)
	{
		item->Status = ITEM_NOT_ACTIVE;
		return;
	}

	if (!item->Active)
	{
		item->Active = true;
		ActiveItems.push_back(itemNumber);
	}
}

void ItemNewRoom(short itemNumber, short roomNumber)
{
	if (InItemControlLoop)
	{
		ItemNewRooms[2 * ItemNewRoomNo] = itemNumber;
		ItemNewRooms[2 * ItemNewRoomNo + 1] = roomNumber;
		ItemNewRoomNo++;
		return;
	}

	auto* item = &g_Level.Items[itemNumber];

	if (item->RoomNumber != NO_VALUE)
		RemoveFromVector(g_Level.Rooms[item->RoomNumber].itemNumbers, itemNumber);

	item->RoomNumber = roomNumber;
	g_Level.Rooms[roomNumber].itemNumbers.push_back(itemNumber);
}

short CreateNewEffect(short roomNumber, GAME_OBJECT_ID objectID, const Pose& pose)
{
	int fxNumber = CreateItem();

	if (fxNumber != NO_VALUE)
	{
		auto& fx = g_Level.Items[fxNumber];

		fx.Data = FXInfo();
		fx.RoomNumber = roomNumber;
		fx.Pose = pose;
		fx.ObjectNumber = objectID;
		fx.Model.Color = Vector4::One;

		InitializeItem(fxNumber);
		AddActiveItem(fxNumber);
	}

	return fxNumber;
}

void RemoveDrawnItem(short itemNumber)
{
	auto* item = &g_Level.Items[itemNumber];

	if (item->RoomNumber == NO_VALUE)
		return;

	RemoveFromVector(g_Level.Rooms[item->RoomNumber].itemNumbers, itemNumber);
}

void RemoveActiveItem(short itemNumber, bool killed)
{
	auto& item = g_Level.Items[itemNumber];

	if (item.Active)
	{
		item.Active = false;
		RemoveFromVector(ActiveItems, itemNumber);

		if (killed)
			GameScriptHandleKilled(itemNumber, false);
	}
}

bool IsItemInRoom(short itemNumber, short roomNumber)
{
	const auto& room = g_Level.Rooms[roomNumber];
	auto it = std::find(room.itemNumbers.begin(), room.itemNumbers.end(), itemNumber);
	return (it != room.itemNumbers.end());
}

void InitializeItem(short itemNumber) 
{
	auto& item = g_Level.Items[itemNumber];
	const auto& object = Objects[item.ObjectNumber];

	if (!object.Animations.empty())
		SetAnimation(item, 0);

	item.Animation.RequiredState = NO_VALUE;
	item.Animation.Velocity = Vector3::Zero;
	item.Animation.AnimObjectID = item.ObjectNumber;

	for (int i = 0; i < ITEM_FLAG_COUNT; i++)
		item.ItemFlags[i] = 0;

	item.Active = false;
	item.Status = ITEM_NOT_ACTIVE;
	item.Animation.IsAirborne = false;
	item.HitStatus = false;
	item.Collidable = true;
	item.LookedAt = false;
	item.Timer = 0;
	item.HitPoints = object.HitPoints;

	item.Effect = {};
	item.Parenting = {};

	if (item.ObjectNumber == ID_HK_ITEM ||
		item.ObjectNumber == ID_HK_AMMO_ITEM ||
		item.ObjectNumber == ID_CROSSBOW_ITEM ||
		item.ObjectNumber == ID_REVOLVER_ITEM)
	{
		item.MeshBits = 1 << 0;
	}
	else
	{
		item.MeshBits = ALL_JOINT_BITS;
	}

	item.TouchBits = NO_JOINT_BITS;
	item.AfterDeath = 0;

	if (item.Flags & IFLAG_INVISIBLE)
	{
		item.Flags &= ~IFLAG_INVISIBLE;
		item.Status = ITEM_INVISIBLE;
	}
	else if (object.intelligent)
	{
		item.Status = ITEM_INVISIBLE;
	}

	if ((item.Flags & IFLAG_ACTIVATION_MASK) == IFLAG_ACTIVATION_MASK)
	{
		item.Flags &= ~IFLAG_ACTIVATION_MASK;
		item.Flags |= IFLAG_REVERSE;
		AddActiveItem(itemNumber);
		item.Status = ITEM_ACTIVE;
	}

	auto& room = g_Level.Rooms[item.RoomNumber];
	room.itemNumbers.push_back(itemNumber);

	FloorInfo* floor = GetSector(&room, item.Pose.Position.x - room.Position.x, item.Pose.Position.z - room.Position.z);
	item.Floor = floor->GetSurfaceHeight(item.Pose.Position.x, item.Pose.Position.z, true);
	item.BoxNumber = floor->PathfindingBoxID;

	item.ResetModelToDefault();

	if (object.Initialize != nullptr)
		object.Initialize(itemNumber);
}

short CreateItem()
{
	if (FreeItemSlots.empty())
		return NO_VALUE;

	short itemNumber = FreeItemSlots.back();
	FreeItemSlots.pop_back();

	g_Level.Items[itemNumber].Flags = 0;
	g_Level.Items[itemNumber].DisableInterpolation = true;
	g_Level.Items[itemNumber].Parenting = {};

	return itemNumber;
}

void InitializeItemArray(int totalItem)
{
	g_Level.Items.clear();
	g_Level.Items.resize(totalItem);
	
	ActiveItems.clear();
	ActiveItems.reserve(totalItem);

	for (int i = 0; i < totalItem; i++)
		g_Level.Items[i].Index = i;

	FreeItemSlots.clear();
	FreeItemSlots.reserve(totalItem - g_Level.NumItems);
	for (int i = g_Level.NumItems; i < totalItem; i++)
		FreeItemSlots.push_back(i);

	RPickups.clear();

	TEN::Parenting::Reset();
}

short SpawnItem(const ItemInfo& item, GAME_OBJECT_ID objectID)
{
	int itemNumber = CreateItem();
	if (itemNumber != NO_VALUE)
	{
		auto& newItem = g_Level.Items[itemNumber];

		newItem.ObjectNumber = objectID;
		newItem.RoomNumber = item.RoomNumber;
		newItem.Pose = item.Pose;
		newItem.Model.Color = NEUTRAL_COLOR;

		InitializeItem(itemNumber);

		newItem.Status = ITEM_NOT_ACTIVE;
	}
	else
	{
		TENLog("Failed to create new item.", LogLevel::Warning);
		itemNumber = NO_VALUE;
	}

	return itemNumber;
}

int GlobalItemReplace(short search, GAME_OBJECT_ID replace)
{
	int changed = 0;

	for (auto& room : g_Level.Rooms)
	{
		for (int itemNumber : room.itemNumbers)
		{
			if (g_Level.Items[itemNumber].ObjectNumber == search)
			{
				g_Level.Items[itemNumber].ObjectNumber = replace;
				changed++;
			}
		}
	}

	return changed;
}

const std::string& GetObjectName(GAME_OBJECT_ID objectID)
{
	static const auto UNKNOWN_OBJECT = std::string("Unknown Object");

	for (const auto& [name, id] : GAME_OBJECT_IDS)
	{
		if (id == objectID)
			return name;
	}

	return UNKNOWN_OBJECT;
}

std::vector<int> FindAllItems(GAME_OBJECT_ID objectID)
{
	auto itemNumbers = std::vector<int>{};

	for (int i = 0; i < g_Level.NumItems; i++)
	{
		if (g_Level.Items[i].ObjectNumber == objectID)
			itemNumbers.push_back(i);
	}

	return itemNumbers;
}

std::vector<int> FindCreatedItems(GAME_OBJECT_ID objectID)
{
	std::vector<int> result;

	for (int itemNumber : ActiveItems)
	{
		if (g_Level.Items[itemNumber].ObjectNumber == objectID)
			result.push_back(itemNumber);
	}

	return result;
}

ItemInfo* FindItem(GAME_OBJECT_ID objectID)
{
	for (int i = 0; i < g_Level.NumItems; i++)
	{
		auto* item = &g_Level.Items[i];

		if (item->ObjectNumber == objectID)
			return item;
	}

	return nullptr;
}

int FindItem(ItemInfo* item)
{
	if (item == LaraItem)
		return item->Index;

	for (int i = 0; i < g_Level.NumItems; i++)
		if (item == &g_Level.Items[i])
			return i;

	return NO_VALUE;
}

void UpdateAllItems()
{
	InItemControlLoop = true;

	auto itemsToUpdate = ActiveItems;

	for (int itemNumber : itemsToUpdate)
	{
		auto& item = g_Level.Items[itemNumber];

		if (!item.Active) 
			continue;

		if (!Objects.CheckID(item.ObjectNumber))
			continue;

		if (g_GameFlow->LastFreezeMode != FreezeMode::None && !Objects[item.ObjectNumber].AlwaysActive)
			continue;

		if (item.AfterDeath <= ITEM_DEATH_TIMEOUT)
		{
			if (!item.Callbacks[(int)EntityCallbackPoint::PreLoop].empty())
				g_GameScript->ExecuteFunction(item.Callbacks[(int)EntityCallbackPoint::PreLoop], item.Index);

			if (Objects[item.ObjectNumber].control)
				Objects[item.ObjectNumber].control(item.Index);

			if (!item.Callbacks[(int)EntityCallbackPoint::PostLoop].empty())
				g_GameScript->ExecuteFunction(item.Callbacks[(int)EntityCallbackPoint::PostLoop], item.Index);

			TestVolumes(item.Index);
			ProcessEffects(&item);

			if (item.AfterDeath > 0 && item.AfterDeath < ITEM_DEATH_TIMEOUT && !(Wibble & 3))
				item.AfterDeath++;
			if (item.AfterDeath == ITEM_DEATH_TIMEOUT)
				KillItem(item.Index);
		}
		else
		{
			KillItem(item.Index);
		}
	}

	InItemControlLoop = false;
	KillMoveItems();
}

void UpdateItemParenting()
{
	auto& items = g_Level.Items;
	int itemCount = (int)items.size();

	struct AttachedItem
	{
		int Index;
		int Depth;
	};

	std::vector<AttachedItem> attachedItems;
	attachedItems.reserve(itemCount);

	for (int i = 0; i < itemCount; i++)
	{
		auto& item = items[i];

		if (!item.Parenting.IsAttached())
			continue;

		// Skip dead or unused slots.
		if (item.ObjectNumber == ID_NO_OBJECT || (item.Flags & IFLAG_KILLED))
		{
			item.Parenting.Detach();
			continue;
		}

		// Walk the parent chain to measure depth and detect cycles.
		int depth = 0;
		int current = i;

		while (depth < itemCount)
		{
			auto* parent = items[current].Parenting.GetParent();
			if (parent == nullptr)
				break;

			current = parent->Index;
			depth++;
		}

		if (depth >= itemCount)
		{
			// A cycle was detected. Detach the whole chain to break it.
			TENLog("Detached items from a parenting cycle.", LogLevel::Warning);

			current = i;
			int guard = 0;

			while (guard < itemCount)
			{
				auto& node = items[current];
				int parentIndex = node.Parenting.ParentObject;

				node.Parenting.Detach();

				if (parentIndex < 0 || parentIndex >= itemCount)
					break;

				current = parentIndex;
				guard++;
			}

			continue;
		}

		attachedItems.push_back(AttachedItem{ i, depth });
	}

	// Process parents before children so chained attachments propagate in one frame.
	std::sort(attachedItems.begin(), attachedItems.end(),
		[](const AttachedItem& a, const AttachedItem& b)
		{
			return a.Depth < b.Depth;
		});

	for (const auto& attached : attachedItems)
	{
		auto& item = items[attached.Index];

		if (item.Parenting.IsAttached())
			item.Parenting.Update(item);
	}
}

bool UpdateItemRoom(short itemNumber)
{
	auto* item = &g_Level.Items[itemNumber];
	auto yOffset = GameBoundingBox(item).GetCenter().y;

	auto roomNumber = GetPointCollision(
		Vector3i(item->Pose.Position.x, item->Pose.Position.y + yOffset, item->Pose.Position.z),
		item->RoomNumber).GetRoomNumber();

	if (roomNumber != item->RoomNumber)
	{
		ItemNewRoom(itemNumber, roomNumber);
		return true;
	}

	return false;
}

void DoDamage(ItemInfo* item, int damage, bool silent)
{
	static int lastHurtTime = 0;

	if (!item || item->HitPoints <= 0)
		return;

	if (item->IsLara() && GetLaraInfo(*item).Control.WaterStatus == WaterStatus::FlyCheat)
		return;
	
	const int oldHitPoints = item->HitPoints;

	item->HitStatus = true;
	item->HitPoints -= damage;

	if (item->HitPoints <= 0)
	{
		item->HitPoints = 0;

		if (!item->IsLara())
		{
			SaveGame::Statistics.Level.Kills++;
			SaveGame::Statistics.Game.Kills++;
		}
	}

	if (item->IsLara())
	{
		if (damage > 0)
		{
			if (!silent)
			{
				float power = item->HitPoints ? Random::GenerateFloat(0.1f, 0.4f) : 0.5f;
				Rumble(power, 0.15f);
			}

			int damageDelta = std::max(0, oldHitPoints - item->HitPoints);
			SaveGame::Statistics.Game.DamageTaken += damageDelta;
			SaveGame::Statistics.Level.DamageTaken += damageDelta;
		}

		if (!silent && (GlobalCounter - lastHurtTime) > (FPS * 2 + Random::GenerateInt(0, FPS)))
		{
			SoundEffect(SFX_TR4_LARA_INJURY, &LaraItem->Pose);
			lastHurtTime = GlobalCounter;
		}
	}
}

void DoItemHit(ItemInfo* target, int damage, bool isExplosive, bool allowBurn)
{
	const auto& object = Objects[target->ObjectNumber];

	if ((object.damageType == DamageMode::Any) ||
		(object.damageType == DamageMode::Explosion && isExplosive))
	{
		if (target->HitPoints > 0)
		{
			SaveGame::Statistics.Game.AmmoHits++;
			SaveGame::Statistics.Level.AmmoHits++;
			DoDamage(target, damage);
		}
	}

	if (isExplosive && allowBurn && g_GameFlow->GetSettings()->Gameplay.SetEnemiesOnFireWithWeapons && Random::TestProbability(1 / 2.0f))
		ItemBurn(target);

	if (!target->Callbacks[(int)EntityCallbackPoint::Hit].empty())
	{
		int index = g_GameScriptEntities->GetIndexByName(target->Name);
		if (index != NO_VALUE)
			g_GameScript->ExecuteFunction(target->Callbacks[(int)EntityCallbackPoint::Hit], index);
	}
}

void DefaultItemHit(ItemInfo& target, ItemInfo& source, std::optional<GameVector> pos, int damage, bool isExplosive, int jointIndex)
{
	const auto& object = Objects[target.ObjectNumber];

	if (object.hitEffect != HitEffect::None && pos.has_value())
	{
		switch (object.hitEffect)
		{
		case HitEffect::Blood:
			DoBloodSplat(pos->x, pos->y, pos->z, Random::GenerateInt(4, 8), target.Pose.Orientation.y, target.RoomNumber);
			break;

		case HitEffect::Richochet:
			TriggerRicochetSpark(pos.value(), source.Pose.Orientation.y);
			break;

		case HitEffect::Smoke:
			TriggerShatterSmoke(pos.value().x, pos.value().y, pos.value().z);
			break;

		case HitEffect::NonExplosive:
			DoBloodSplat(pos->x, pos->y, pos->z, Random::GenerateInt(4, 8), target.Pose.Orientation.y, target.RoomNumber);
			break;
		}
	}

	DoItemHit(&target, damage, isExplosive);
}

void SyncItemAnimation(ItemInfo& item0, const ItemInfo& item1)
{
	SetAnimation(item0, item1.Animation.AnimNumber, item1.Animation.FrameNumber);
}

void RemoveFromVector(std::vector<int>& vec, int value)
{
	auto it = std::find(vec.begin(), vec.end(), value);
	if (it != vec.end())
	{
		*it = vec.back();
		vec.pop_back();
	}
}
