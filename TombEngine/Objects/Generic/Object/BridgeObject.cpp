#include "framework.h"
#include "Objects/Generic/Object/BridgeObject.h"

#include "Game/collision/Attractor.h"
#include "Game/items.h"
#include "Game/room.h"
#include "Game/Setup.h"
#include "Math/Math.h"
#include "Objects/Generic/Object/Pushable/PushableInfo.h"
#include "Objects/Generic/Object/Pushable/PushableObject.h"
#include "Physics/Physics.h"

using namespace TEN::Collision::Attractor;
using namespace TEN::Collision::Room;
using namespace TEN::Math;
using namespace TEN::Physics;

namespace TEN::Entities::Generic
{
	const CollisionMesh& BridgeObject::GetCollisionMesh() const
	{
		return _collisionMesh;
	}

	const AttractorObject& BridgeObject::GetAttractor() const
	{
		return _attractor;
	}

	AttractorObject& BridgeObject::GetAttractor()
	{
		return _attractor;
	}

	bool BridgeObject::IsEnabled() const
	{
		return _isEnabled;
	}

	void BridgeObject::Initialize(const ItemInfo& item)
	{
		_isEnabled = true;

		InitializeCollisionMesh(item);
		InitializeAttractor(item);
		AssignSectors(item);

		// Insert into room bridge tree.
		auto& room = g_Level.Rooms[item.RoomNumber];
		room.Bridges.Insert(item.Index, item.GetAabb());

		// Store previous parameters.
		_prevTransform = item.Pose;
		_prevRoomNumber = item.RoomNumber;
		_prevAabb = item.GetAabb();
		_prevObb = item.GetObb();
	}

	void BridgeObject::Update(const ItemInfo& item)
	{
		if (!_isEnabled)
			return;

		if (item.Flags & IFLAG_KILLED)
		{
			Disable(item);
			return;
		}

		if (item.Pose == _prevTransform && item.RoomNumber == _prevRoomNumber)
			return;

		UpdateCollisionMesh(item);
		UpdateAttractor(item);
		UpdateSectorAssignments(item);

		// Update room bridge trees.
		if (item.Pose != _prevTransform && item.RoomNumber == _prevRoomNumber)
		{
			auto& room = g_Level.Rooms[item.RoomNumber];
			room.Bridges.Move(item.Index, item.GetAabb());
		}
		else if (item.RoomNumber != _prevRoomNumber)
		{
			auto& room = g_Level.Rooms[item.RoomNumber];
			auto& prevRoom = g_Level.Rooms[_prevRoomNumber];

			room.Bridges.Insert(item.Index, item.GetAabb());
			prevRoom.Bridges.Remove(item.Index);
		}

		// Store previous parameters.
		_prevTransform = item.Pose;
		_prevRoomNumber = item.RoomNumber;
		_prevAabb = item.GetAabb();
		_prevObb = item.GetObb();
	}

	void BridgeObject::Enable(const ItemInfo& item)
	{
		_isEnabled = true;

		UpdateCollisionMesh(item);
		InitializeAttractor(item);
		AssignSectors(item);

		// Insert into room bridge tree.
		auto& room = g_Level.Rooms[item.RoomNumber];
		room.Bridges.Insert(item.Index, item.GetAabb());

		// Store previous parameters.
		_prevTransform = item.Pose;
		_prevRoomNumber = item.RoomNumber;
		_prevAabb = item.GetAabb();
		_prevObb = item.GetObb();
	}

	void BridgeObject::Disable(const ItemInfo& item)
	{
		_isEnabled = false;

		DeassignSectors(item);
		_attractor.DetachAllItems();

		// Remove from previous room bridge tree.
		auto& prevRoom = g_Level.Rooms[_prevRoomNumber];
		prevRoom.Bridges.Remove(item.Index);
	}

	void BridgeObject::InitializeCollisionMesh(const ItemInfo& item)
	{
		// Determine relative tilt offset.
		auto offset = Vector3::Zero;
		switch (item.ObjectNumber)
		{
			case ID_BRIDGE_TILT1:
				offset = Vector3(0.0f, CLICK(1), 0.0f);
				break;

			case ID_BRIDGE_TILT2:
				offset = Vector3(0.0f, CLICK(2), 0.0f);
				break;

			case ID_BRIDGE_TILT3:
				offset = Vector3(0.0f, CLICK(3), 0.0f);
				break;

			case ID_BRIDGE_TILT4:
				offset = Vector3(0.0f, CLICK(4), 0.0f);
				break;

			default:
				break;
		}

		// Get local AABB corners.
		const auto& aabb = GetAnimData(item, 0).Frames[0].LocalAabb;
		auto corners = std::array<Vector3, BoundingBox::CORNER_COUNT>{};
		aabb.GetCorners(corners.data());

		// Offset key corners.
		corners[0] += offset;
		corners[4] += offset;
		corners[2] -= offset;
		corners[6] -= offset;

		// Set collision mesh.
		auto desc = CollisionMeshDesc();
		desc.InsertTriangle(corners[4], corners[1], corners[0]);
		desc.InsertTriangle(corners[1], corners[4], corners[5]);
		desc.InsertTriangle(corners[6], corners[3], corners[2]);
		desc.InsertTriangle(corners[3], corners[6], corners[7]);
		desc.InsertTriangle(corners[0], corners[1], corners[2]);
		desc.InsertTriangle(corners[0], corners[2], corners[3]);
		desc.InsertTriangle(corners[6], corners[5], corners[4]);
		desc.InsertTriangle(corners[7], corners[6], corners[4]);
		desc.InsertTriangle(corners[0], corners[3], corners[4]);
		desc.InsertTriangle(corners[7], corners[4], corners[3]);
		desc.InsertTriangle(corners[5], corners[2], corners[1]);
		desc.InsertTriangle(corners[2], corners[5], corners[6]);
		_collisionMesh = CollisionMesh(item.Pose.Position.ToVector3(), item.Pose.Orientation.ToQuaternion(), desc);
	}

	void BridgeObject::InitializeAttractor(const ItemInfo& item)
	{
		constexpr auto TILT_STEP = CLICK(1);

		// Determine tilt offset.
		auto offset = Vector3::Zero;
		switch (item.ObjectNumber)
		{
		case ID_BRIDGE_TILT1:
			offset = Vector3(0.0f, CLICK(1), 0.0f);
			break;

		case ID_BRIDGE_TILT2:
			offset = Vector3(0.0f, CLICK(2), 0.0f);
			break;

		case ID_BRIDGE_TILT3:
			offset = Vector3(0.0f, CLICK(3), 0.0f);
			break;

		case ID_BRIDGE_TILT4:
			offset = Vector3(0.0f, CLICK(4), 0.0f);
			break;

		default:
			break;
		}

		// Get AABB corners.
		auto bounds = GameBoundingBox(&item);
		auto aabb = BoundingBox(bounds.GetCenter() - (bounds.GetExtents() * (item.Pose.Scale - Vector3::One)), bounds.GetExtents() * item.Pose.Scale);
		auto corners = std::array<Vector3, BoundingBox::CORNER_COUNT>{};
		aabb.GetCorners(corners.data());

		// Collect attractor points. Traces only top plane of bridge.
		auto points = std::vector<Vector3>
		{
			corners[0] + offset,
			corners[4] + offset,
			corners[5],
			corners[1],
			corners[0] + offset
		};

        // The previous path is no longer valid when the bridge changes scale.
        _attractor.DetachAllItems();
		_attractor = AttractorObject(AttractorType::Edge, item.Pose.Position.ToVector3(), item.RoomNumber, item.Pose.Orientation.ToQuaternion(), points);
	}

	void BridgeObject::UpdateCollisionMesh(const ItemInfo& item)
	{
		if (item.Pose.Scale != _prevTransform.Scale)
		{
			InitializeCollisionMesh(item);
		}
		else
		{
			_collisionMesh.SetPosition(item.Pose.Position.ToVector3());
			_collisionMesh.SetOrientation(item.Pose.Orientation.ToQuaternion());
		}
	}

	void BridgeObject::UpdateAttractor(const ItemInfo& item)
	{
		if (item.Pose.Scale != _prevTransform.Scale)
		{
			InitializeAttractor(item);
		}
		else
		{
			_attractor.SetPosition(item.Pose.Position.ToVector3());
			_attractor.SetOrientation(item.Pose.Orientation.ToQuaternion());
            _attractor.SetRoomNumber(item.RoomNumber);
		}
	}

	void BridgeObject::UpdateSectorAssignments(const ItemInfo& item)
	{
		DeassignSectors(item);
		AssignSectors(item);
	}

	void BridgeObject::AssignSectors(const ItemInfo& item)
	{
		// Get AABB and OBB.
		auto aabb = item.GetAabb();
		auto obb = item.GetObb();

		// Assign to sectors.
		unsigned int searchDepth = (unsigned int)ceil(std::max({ obb.Extents.x, obb.Extents.y, obb.Extents.z }) / BLOCK(1));
		auto sectors = GetNeighborSectors(item.Pose.Position, item.RoomNumber, searchDepth);
		for (auto* sector : sectors)
		{
			// Test if AABB intersects sector.
			if (!aabb.Intersects(sector->Aabb))
				continue;

			// Test if OBB intersects sector.
			if (!obb.Intersects(sector->Aabb))
				continue;

			sector->AddBridge(item.Index);
		}
	}

	void BridgeObject::DeassignSectors(const ItemInfo& item) const
	{
		// Deassign from sectors.
		unsigned int searchDepth = (unsigned int)ceil(std::max({ _prevAabb.Extents.x, _prevAabb.Extents.y, _prevAabb.Extents.z }) / BLOCK(1));
		auto sectors = GetNeighborSectors(_prevTransform.Position, _prevRoomNumber, searchDepth);
		for (auto* sector : sectors)
		{
			// Test if previous AABB intersects sector.
			if (!_prevAabb.Intersects(sector->Aabb))
				continue;

			// Test if previous OBB intersects sector.
			if (!_prevObb.Intersects(sector->Aabb))
				continue;

			sector->RemoveBridge(item.Index);
		}
	}

	const BridgeObject& GetBridgeObject(const ItemInfo& item)
	{
		// HACK: Pushable bridges.
		if (item.Data.is<PushableInfo>())
		{
			const auto& pushable = GetPushableInfo(item);
			
			TENAssert(pushable.Bridge.has_value(), "`GetBridgeObject()` attempted to get bridge from non-climbable pushable.");
			return *pushable.Bridge;
		}

		return (BridgeObject&)item.Data;
	}

	BridgeObject& GetBridgeObject(ItemInfo& item)
	{
		// HACK: Pushable bridges.
		if (item.Data.is<PushableInfo>())
		{
			auto& pushable = GetPushableInfo(item);

			TENAssert(pushable.Bridge.has_value(), "`GetBridgeObject()` attempted to get bridge from non-climbable pushable.");
			return *pushable.Bridge;
		}

		return (BridgeObject&)item.Data;
	}
}
