#include "framework.h"
#include "CameraObject.h"

#include "Game/camera.h"
#include "Game/collision/Point.h"
#include "Game/LevelCamera.h"
#include "Game/room.h"
#include "Scripting/Internal/ReservedScriptNames.h"
#include "Scripting/Internal/ScriptAssert.h"
#include "Scripting/Internal/ScriptUtil.h"
#include "Scripting/Internal/TEN/Types/Vec3/Vec3.h"
#include "Specific/level.h"

/***
Basic cameras that can point at Lara or at a CAMERA_TARGET.

@tenclass Objects.Camera
@pragma nostrip
*/

static auto IndexError = IndexErrorMaker(CameraObject, ScriptReserved_Camera);
static auto NewIndexError = NewIndexErrorMaker(CameraObject, ScriptReserved_Camera);

CameraObject::CameraObject(LevelCameraInfo & ref) : m_camera{ref}
{};

void CameraObject::Register(sol::table& parent)
{
	parent.new_usertype<CameraObject>(ScriptReserved_Camera,
		sol::no_constructor, // ability to spawn new ones could be added later
		sol::meta_function::index, IndexError,
		sol::meta_function::new_index, NewIndexError,

		/// Get the camera's position.
		// @function Camera:GetPosition
		// @treturn Vec3 Camera's position.
		ScriptReserved_GetPosition, &CameraObject::GetPos,

		/// Set the camera's position.
		// @function Camera:SetPosition
		// @tparam Vec3 position The new position of the camera.
        // @bool[opt=true] updateRoom Automatically detect the new room. Pass false to keep the current room when rooms overlap.
		ScriptReserved_SetPosition, &CameraObject::SetPos,

		/// Get the camera's unique string identifier
		// @function Camera:GetName
		// @treturn string the camera's name.
		ScriptReserved_GetName, &CameraObject::GetName,

		/// Set the camera's name (its unique string identifier).
		// @function Camera:SetName
		// @tparam string name The camera's new name.
		ScriptReserved_SetName, &CameraObject::SetName,

		/// Get the current room of the camera.
		// @function Camera:GetRoom
		// @treturn Objects.Room Current room of the camera.
		ScriptReserved_GetRoom, &CameraObject::GetRoom,

		/// Get the current room number of the camera.
		// @function Camera:GetRoomNumber
		// @treturn int Number representing the current room of the camera.
		ScriptReserved_GetRoomNumber, &CameraObject::GetRoomNumber,

		/// Set room of camera.
        // Use with SetPosition(position, false) to choose a room manually.
		// @function Camera:SetRoomNumber
		// @tparam int ID The ID of the new room.
		ScriptReserved_SetRoomNumber, &CameraObject::SetRoomNumber,

		/// Activate the camera for the current game frame.
		// @function Camera:Play
		// @tparam[opt] Objects.Moveable target If you put a moveable, the camera will look at it. Otherwise, it will look at Lara.
		ScriptReserved_PlayCamera, &CameraObject::Play,

		// Compatibility.
		"PlayCamera", &CameraObject::Play);
}

Vec3 CameraObject::GetPos() const
{
	return Vec3(m_camera.Position);
}

void CameraObject::SetPos(const Vec3& pos, sol::optional<bool> updateRoom)
{
    m_camera.Position = pos.ToVector3i();
    if (updateRoom.value_or(true))
    {
        // Follow portals first, then search for the destination of a teleport.
        int room = TEN::Collision::Point::GetPointCollision(m_camera.Position, m_camera.RoomNumber).GetRoomNumber();
        m_camera.RoomNumber = IsPointInRoom(m_camera.Position, room) ? room : FindRoomNumber(m_camera.Position, m_camera.RoomNumber);
    }

    if (Camera.number == m_camera.Index)
        RefreshFixedCamera(m_camera.Index);
}

std::string CameraObject::GetName() const
{
	return m_camera.Name;
}

void CameraObject::SetName(std::string const & id) 
{
	if (!ScriptAssert(!id.empty(), "Name cannot be blank. Not setting name."))
		return;

	if (_callbackSetName(id, m_camera))
	{
		// Remove old name if it exists.
		_callbackRemoveName(m_camera.Name);
		m_camera.Name = id;
	}
	else
	{
		ScriptAssertF(false, "Could not add name {} - does a camera with this name already exist?", id);
		TENLog("Name will not be set", LogLevel::Warning, LogConfig::All);
	}
}

std::unique_ptr<Room> CameraObject::GetRoom() const
{
	return std::make_unique<Room>(g_Level.Rooms[m_camera.RoomNumber]);
}

int CameraObject::GetRoomNumber() const
{
	return m_camera.RoomNumber;
}

void CameraObject::SetRoomNumber(short room)
{	
	const auto nRooms = g_Level.Rooms.size();
	if (room < 0 || (size_t)room >= nRooms)
	{
		ScriptAssertF(false, "Invalid room number: {}. Value must be in range [0, {})", room, nRooms);
		TENLog("Room number will not be set", LogLevel::Warning, LogConfig::All);
		return;
	}

	m_camera.RoomNumber = room;
}

void CameraObject::Play(sol::optional<Moveable&> targetObj)
{
	Camera.number = m_camera.Index;
	Camera.type = CameraType::Fixed;
	Camera.timer = 0;

	// Borrow camera speed from the static camera to keep momentum between gliding fixed cameras.
	Camera.speed = g_Level.Cameras[Camera.number].Speed + 1;

	// If camera has switched, and camera is gliding, disable interpolation.
	if (Camera.last != m_camera.Index || Camera.lastType != CameraType::Fixed)
		Camera.DisableInterpolation = (Camera.speed == 1);

	if (targetObj.has_value()) //Otherwise, it will point to Lara by default.
		Camera.item = &g_Level.Items[targetObj.value().GetIndex()];
}

