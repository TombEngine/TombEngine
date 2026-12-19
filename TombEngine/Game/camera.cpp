#include "framework.h"
#include "Game/camera.h"

#include "Game/Animation/Animation.h"
#include "Game/collision/collide_room.h"
#include "Game/collision/floordata.h"
#include "Game/collision/Point.h"
#include "Game/control/los.h"
#include "Game/effects/debris.h"
#include "Game/effects/effects.h"
#include "Game/effects/weather.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_fire.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/Lara/Optics.h"
#include "Game/room.h"
#include "Game/savegame.h"
#include "Game/Setup.h"
#include "Game/spotcam.h"
#include "Game/StaticMesh.h"
#include "Math/Math.h"
#include "Objects/Generic/Object/burning_torch.h"
#include "Sound/sound.h"
#include "Specific/Input/Input.h"
#include "Specific/Input/ModernControls.h"
#include "Specific/level.h"
#include "Specific/trutils.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Point;
using namespace TEN::Effects::Environment;
using namespace TEN::Entities::Generic;
using namespace TEN::Input;
using namespace TEN::Math;
using namespace TEN::SpotCam;
using TEN::Renderer::g_Renderer;

constexpr auto PARTICLE_FADE_THRESHOLD = BLOCK(14);
constexpr auto COLL_CHECK_THRESHOLD    = BLOCK(4);
constexpr auto COLL_CANCEL_THRESHOLD   = BLOCK(2);
constexpr auto COLL_DISCARD_THRESHOLD  = CLICK(0.5f);
constexpr auto CAMERA_RADIUS           = CLICK(1);

constexpr auto MANUAL_ROTATION_THRESHOLD         = 0.01f;
constexpr auto MANUAL_ROTATION_SPEED             = 6.0f;
constexpr auto MANUAL_ROTATION_LOWER_ANGLE_LIMIT = ANGLE(-70.0f);
constexpr auto MANUAL_ROTATION_UPPER_ANGLE_LIMIT = ANGLE(90.0f);

struct OLD_CAMERA
{
	short ActiveState;
	short TargetState;
	int targetDistance;
	short actualElevation;
	short targetElevation;
	short actualAngle;
	Pose pos;
	Pose pos2;
	Vector3i target;
};

bool ItemCameraOn;
bool UseForcedFixedCamera;

GameVector LookCamPosition;
GameVector LookCamTarget;
GameVector LastPosition;
GameVector LastTarget;
GameVector LastIdeal;
GameVector Ideals[5];
GameVector ForcedFixedCamera;

CAMERA_INFO Camera;
OLD_CAMERA OldCam;

int CameraSnaps = 0;
int TargetSnaps = 0;

CameraType BinocularOldCamera;

short CurrentFOV;
short LastFOV;

int RumbleTimer = 0;
int RumbleCounter = 0;

bool  ScreenFadedOut = false;
bool  ScreenFading = false;
float ScreenFadeSpeed = 0;
float ScreenFadeStart = 0;
float ScreenFadeEnd = 0;
float ScreenFadeCurrent = 0;

float CinematicBarsHeight = 0;
float CinematicBarsDestinationHeight = 0;
float CinematicBarsSpeed = 0;

void DoThumbstickCamera()
{
	// FIXME: IsHeld and IsClicked isn't working here for some reason.
	if (IsReleased(In::Look))
	{
		Camera.extraAngle = 0;
		Camera.extraElevation = 0;
		return;
	}

	if (!g_Configuration.EnableThumbstickCamera)
		return;

	if (g_GameFlow->CurrentFreezeMode == FreezeMode::Spectator)
		return;

	if (Camera.laraNode != NO_VALUE)
		return;

	// Only read axis values if overall magnitude is above threshold.
	auto axisCoeff = Vector2::Zero;
	if (AxisMap[AxisID::Camera].Length() > MANUAL_ROTATION_THRESHOLD)
		axisCoeff = AxisMap[AxisID::Camera] * MANUAL_ROTATION_SPEED;
	
	// Accumulate extra angles to gradually rotate camera around Lara over time.
	Camera.extraAngle += ANGLE(axisCoeff.x);
	Camera.extraElevation += ANGLE(axisCoeff.y);

	// Limit vertical camera movement to avoid clipping.
	Camera.extraElevation = std::clamp(Camera.extraElevation, MANUAL_ROTATION_LOWER_ANGLE_LIMIT, MANUAL_ROTATION_UPPER_ANGLE_LIMIT);

	// Apply extra angles to target angles instead of actual angles for smooth movement.
	Camera.targetAngle += Camera.extraAngle;
	Camera.targetElevation += Camera.extraElevation;
}

static int GetLookCameraVerticalOffset(const ItemInfo& item, const CollisionInfo& coll)
{
	constexpr auto VERTICAL_OFFSET_DEFAULT		  = -BLOCK(1 / 16.0f);
	constexpr auto VERTICAL_OFFSET_SWAMP		  = BLOCK(0.4f);
	constexpr auto VERTICAL_OFFSET_MONKEY_SWING	  = BLOCK(0.25f);
	constexpr auto VERTICAL_OFFSET_TREADING_WATER = BLOCK(0.5f);

	const auto& player = GetLaraInfo(item);

	bool isInSwamp = TestEnvironment(ENV_FLAG_SWAMP, item.RoomNumber);

	// Determine contextual vertical offset.
	float verticalOffset = coll.Setup.Height;
	if (player.Control.IsMonkeySwinging)
	{
		verticalOffset -= VERTICAL_OFFSET_MONKEY_SWING;
	}
	else if (player.Control.WaterStatus == WaterStatus::TreadWater)
	{
		verticalOffset -= VERTICAL_OFFSET_TREADING_WATER;
	}
	else if (isInSwamp)
	{
		verticalOffset = VERTICAL_OFFSET_SWAMP;
	}
	else
	{
		verticalOffset -= VERTICAL_OFFSET_DEFAULT;
	}

	// Get floor-to-ceiling height.
	auto pointColl = GetPointCollision(item);
	int floorToCeilHeight = abs(pointColl.GetCeilingHeight() - pointColl.GetFloorHeight());

	// Return appropriate vertical offset.
	return -((verticalOffset < floorToCeilHeight) ? verticalOffset : floorToCeilHeight);
}

void LookCamera(ItemInfo& item, const CollisionInfo& coll)
{
	constexpr auto POS_LERP_ALPHA	 = 0.25f;
	constexpr auto COLL_PUSH		 = BLOCK(0.25f) - BLOCK(1 / 16.0f);
	constexpr auto LOOK_AT_DIST		 = BLOCK(0.5f);
	constexpr auto CAMERA_DIST_COEFF = 0.7f;
	constexpr auto CAMERA_DIST_MAX	 = BLOCK(0.75f);

	const auto& player = GetLaraInfo(item);

	int verticalOffset = GetLookCameraVerticalOffset(item, coll);
	auto pivotOffset = Vector3i(0, verticalOffset, 0);

	float idealDist = -std::max(Camera.targetDistance * CAMERA_DIST_COEFF, CAMERA_DIST_MAX);

	// Define absolute camera orientation.
	auto orient = player.Control.Look.Orientation +
		EulerAngles(item.Pose.Orientation.x, item.Pose.Orientation.y, 0) +
		EulerAngles(0, Camera.targetAngle, 0);
	orient.x = std::clamp(orient.x, LOOKCAM_ORIENT_CONSTRAINT.first.x, LOOKCAM_ORIENT_CONSTRAINT.second.x);

	// Determine base position.
	bool isInSwamp = TestEnvironment(ENV_FLAG_SWAMP, item.RoomNumber);
	auto basePos = Vector3i(
		item.Pose.Position.x,
		isInSwamp ? g_Level.Rooms[item.RoomNumber].TopHeight : item.Pose.Position.y,
		item.Pose.Position.z);

	// Define landmarks.
	auto pivotPos = Geometry::TranslatePoint(basePos, item.Pose.Orientation.y, pivotOffset);
	auto idealPos = Geometry::TranslatePoint(pivotPos, orient, idealDist);
	auto lookAtPos = Geometry::TranslatePoint(pivotPos, orient, LOOK_AT_DIST);

	// Determine best position.
	auto origin = GameVector(pivotPos, GetPointCollision(item, item.Pose.Orientation.y, pivotOffset.z, pivotOffset.y).GetRoomNumber());
	auto target = GameVector(idealPos, GetPointCollision(origin.ToVector3i(), origin.RoomNumber, orient.ToDirection(), idealDist).GetRoomNumber());

	// Handle room and object collisions.
	LOSAndReturnTarget(&origin, &target, 0);
	CameraCollisionBounds(&target, COLL_PUSH, true);
	ItemsCollideCamera();

	// Smoothly update camera position.
	MoveCamera(&target, Camera.speed);
	Camera.target = GameVector(Camera.target.ToVector3i() + (lookAtPos - Camera.target.ToVector3i()) * POS_LERP_ALPHA, item.RoomNumber);

	LookAt(&Camera, GetCurrentRoll());
	UpdateMikePos(item);
	Camera.oldType = Camera.type;
}

void LookAt(CAMERA_INFO* cam, short roll)
{
	cam->Fov = TO_RAD(CurrentFOV / 1.333333f);
	cam->Roll = TO_RAD(roll);
}

void AlterFOV(short value, bool store)
{
	if (store)
		LastFOV = value;

	CurrentFOV = value;
}

short GetCurrentFOV()
{
	return CurrentFOV;
}

void AlterRoll(short value)
{
	Camera.Roll = TO_RAD(value);
}

short GetCurrentRoll()
{
	return FROM_RAD(Camera.Roll);
}

inline void RumbleFromBounce()
{
	Rumble(std::clamp((float)abs(Camera.bounce) / 70.0f, 0.0f, 0.8f), 0.2f);
}

void CalculateBounce(bool binocularMode)
{
	if (Camera.bounce == 0)
		return;

	if (Camera.bounce <= 0)
	{
		if (binocularMode)
		{
			Camera.target.x += (CLICK(0.25f) / 4) * (GetRandomControl() % (-Camera.bounce) - (-Camera.bounce / 2));
			Camera.target.y += (CLICK(0.25f) / 4) * (GetRandomControl() % (-Camera.bounce) - (-Camera.bounce / 2));
			Camera.target.z += (CLICK(0.25f) / 4) * (GetRandomControl() % (-Camera.bounce) - (-Camera.bounce / 2));
		}
		else
		{
			int bounce = -Camera.bounce;
			int bounce2 = bounce / 2;
			Camera.target.x += GetRandomControl() % bounce - bounce2;
			Camera.target.y += GetRandomControl() % bounce - bounce2;
			Camera.target.z += GetRandomControl() % bounce - bounce2;
		}

		Camera.bounce += 5;
		RumbleFromBounce();
	}
	else
	{
		Camera.pos.y += Camera.bounce;
		Camera.target.y += Camera.bounce;
		Camera.bounce = 0;
	}
}

void InitializeCamera()
{
	Camera.shift = LaraItem->Pose.Position.y - BLOCK(1);

	LastTarget = GameVector(
		LaraItem->Pose.Position.x,
		Camera.shift,
		LaraItem->Pose.Position.z,
		LaraItem->RoomNumber);

	Camera.target = GameVector(
		LastTarget.x,
		Camera.shift,
		LastTarget.z,
		LaraItem->RoomNumber);

	Camera.pos = GameVector(
		LastTarget.x,
		Camera.shift,
		LastTarget.z - 100,
		LaraItem->RoomNumber);

	Camera.targetDistance = BLOCK(1.5f);
	Camera.item = nullptr;
	Camera.type = CameraType::Chase;
	Camera.speed = 1;
	Camera.flags = CF_NONE;
	Camera.bounce = 0;
	Camera.number = NO_VALUE;
	Camera.fixedCamera = false;
	Camera.DisableInterpolation = true;

	AlterFOV(ANGLE(DEFAULT_FOV));
	AlterRoll(0);

	UseForcedFixedCamera = false;
	CalculateCamera(LaraCollision);

	// Fade in screen.
	SetScreenFadeIn(FADE_SCREEN_SPEED);
}

void MoveCamera(GameVector* ideal, int speed, bool force)
{
	if (Lara.Control.Look.IsUsingBinoculars)
		speed = 1;

	if (OldCam.pos.Orientation != LaraItem->Pose.Orientation ||
		OldCam.pos2.Orientation.x != Lara.ExtraHeadRot.x ||
		OldCam.pos2.Orientation.y != Lara.ExtraHeadRot.y ||
		OldCam.pos2.Position.x != Lara.ExtraTorsoRot.x ||
		OldCam.pos2.Position.y != Lara.ExtraTorsoRot.y ||
		OldCam.pos.Position != LaraItem->Pose.Position ||
		OldCam.ActiveState != LaraItem->Animation.ActiveState ||
		OldCam.TargetState != LaraItem->Animation.TargetState ||
		OldCam.targetDistance != Camera.targetDistance ||
		OldCam.targetElevation != Camera.targetElevation ||
		OldCam.actualElevation != Camera.actualElevation ||
		OldCam.actualAngle != Camera.actualAngle ||
		OldCam.target.x != Camera.target.x ||
		OldCam.target.y != Camera.target.y ||
		OldCam.target.z != Camera.target.z ||
		Camera.oldType != Camera.type ||
		Lara.Control.Look.IsUsingBinoculars ||
		force)
	{
		OldCam.pos.Orientation = LaraItem->Pose.Orientation;
		OldCam.pos2.Orientation.x = Lara.ExtraHeadRot.x;
		OldCam.pos2.Orientation.y = Lara.ExtraHeadRot.y;
		OldCam.pos2.Position.x = Lara.ExtraTorsoRot.x;
		OldCam.pos2.Position.y = Lara.ExtraTorsoRot.y;
		OldCam.pos.Position = LaraItem->Pose.Position;
		OldCam.ActiveState = LaraItem->Animation.ActiveState;
		OldCam.TargetState = LaraItem->Animation.TargetState;
		OldCam.targetDistance = Camera.targetDistance;
		OldCam.targetElevation = Camera.targetElevation;
		OldCam.actualElevation = Camera.actualElevation;
		OldCam.actualAngle = Camera.actualAngle;
		OldCam.target.x = Camera.target.x;
		OldCam.target.y = Camera.target.y;
		OldCam.target.z = Camera.target.z;
		LastIdeal.x = ideal->x;
		LastIdeal.y = ideal->y;
		LastIdeal.z = ideal->z;
		LastIdeal.RoomNumber = ideal->RoomNumber;
	}
	else
	{
		ideal->x = LastIdeal.x;
		ideal->y = LastIdeal.y;
		ideal->z = LastIdeal.z;
		ideal->RoomNumber = LastIdeal.RoomNumber;
	}

	Camera.pos.x += (ideal->x - Camera.pos.x) / speed;
	Camera.pos.y += (ideal->y - Camera.pos.y) / speed;
	Camera.pos.z += (ideal->z - Camera.pos.z) / speed;
	Camera.pos.RoomNumber = ideal->RoomNumber;

	CalculateBounce(false);

	int y = Camera.pos.y;
	if (TestEnvironment(ENV_FLAG_SWAMP, Camera.pos.RoomNumber))
		y = g_Level.Rooms[Camera.pos.RoomNumber].Position.y - CLICK(1);

	auto pointColl = GetPointCollision(Vector3i(Camera.pos.x, y, Camera.pos.z), Camera.pos.RoomNumber);
	if (y < pointColl.GetCeilingHeight() ||
		y > pointColl.GetFloorHeight())
	{
		LOSAndReturnTarget(&Camera.target, &Camera.pos, 0);

		if (abs(Camera.pos.x - ideal->x) < BLOCK(0.5f) &&
			abs(Camera.pos.y - ideal->y) < BLOCK(0.5f) &&
			abs(Camera.pos.z - ideal->z) < BLOCK(0.5f))
		{
			auto origin = *ideal;
			auto target = Camera.pos;
			if (!LOSAndReturnTarget(&origin, &target, 0) &&
				++CameraSnaps >= 8)
			{
				Camera.pos = *ideal;
				CameraSnaps = 0;
			}
		}
	}

	pointColl = GetPointCollision(Camera.pos.ToVector3i(), Camera.pos.RoomNumber);

	int buffer = CLICK(1) - 1;
	if ((Camera.pos.y - buffer) < pointColl.GetCeilingHeight() &&
		(Camera.pos.y + buffer) > pointColl.GetFloorHeight() &&
		pointColl.GetCeilingHeight() < pointColl.GetFloorHeight() &&
		pointColl.GetCeilingHeight() != NO_HEIGHT &&
		pointColl.GetFloorHeight() != NO_HEIGHT)
	{
		Camera.pos.y = (pointColl.GetFloorHeight() + pointColl.GetCeilingHeight()) / 2;
	}
	else if ((Camera.pos.y + buffer) > pointColl.GetFloorHeight() &&
		pointColl.GetCeilingHeight() < pointColl.GetFloorHeight() &&
		pointColl.GetCeilingHeight() != NO_HEIGHT &&
		pointColl.GetFloorHeight() != NO_HEIGHT)
	{
		Camera.pos.y = pointColl.GetFloorHeight() - buffer;
	}
	else if ((Camera.pos.y - buffer) < pointColl.GetCeilingHeight() &&
		pointColl.GetCeilingHeight() < pointColl.GetFloorHeight() &&
		pointColl.GetCeilingHeight() != NO_HEIGHT &&
		pointColl.GetFloorHeight() != NO_HEIGHT)
	{
		Camera.pos.y = pointColl.GetCeilingHeight() + buffer;
	}
	else if (pointColl.GetCeilingHeight() >= pointColl.GetFloorHeight() ||
		pointColl.GetFloorHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() == NO_HEIGHT)
	{
		Camera.pos = *ideal;
	}

	ItemsCollideCamera();

	Camera.pos.RoomNumber = GetPointCollision(Camera.pos.ToVector3i(), Camera.pos.RoomNumber).GetRoomNumber();
	LookAt(&Camera, GetCurrentRoll());
	UpdateMikePos(*LaraItem);
	Camera.oldType = Camera.type;
}

void ObjCamera(ItemInfo* camSlotId, int camMeshId, ItemInfo* targetItem, int targetMeshId, bool cond)
{
	if (ItemCameraOn != cond)
		Camera.DisableInterpolation = true;

	//camSlotId and targetItem stay the same object until I know how to expand targetItem to another object.
	//activates code below ->  void CalculateCamera().
	ItemCameraOn = cond;

	UpdateCameraElevation();

	//get mesh 0 coordinates.	
	auto pos = GetJointPosition(camSlotId, camMeshId, Vector3i::Zero);
	auto dest = Vector3(pos.x, pos.y, pos.z);

	GameVector from = GameVector(dest, camSlotId->RoomNumber);
	Camera.fixedCamera = true;

	MoveObjCamera(&from, camSlotId, camMeshId, targetItem, targetMeshId);
	Camera.timer = NO_VALUE;
	Camera.speed = 1;
}

void ClearObjCamera()
{
	ItemCameraOn = false;
}

void MoveObjCamera(GameVector* ideal, ItemInfo* camSlotId, int camMeshId, ItemInfo* targetItem, int targetMeshId)
{
	int	speed = 1;
	//Get mesh1 to attach camera to
	//Vector3i pos = Vector3i::Zero;
	auto pos = GetJointPosition(camSlotId, camMeshId, Vector3i::Zero);
	//Get mesh2 to attach target to
	//Vector3i pos2 = Vector3i::Zero;
	auto pos2 = GetJointPosition(targetItem, targetMeshId, Vector3i::Zero);

	if (OldCam.pos.Position != pos ||
		OldCam.targetDistance  != Camera.targetDistance  ||
		OldCam.targetElevation != Camera.targetElevation ||
		OldCam.actualElevation != Camera.actualElevation ||
		OldCam.actualAngle != Camera.actualAngle ||
		OldCam.target != Camera.target.ToVector3i() ||
		LastTarget.ToVector3i() != pos2 ||
		Camera.oldType != Camera.type ||
		Lara.Control.Look.IsUsingBinoculars)
	{
		OldCam.pos.Position = pos;
		OldCam.targetDistance = Camera.targetDistance;
		OldCam.targetElevation = Camera.targetElevation;
		OldCam.actualElevation = Camera.actualElevation;
		OldCam.actualAngle = Camera.actualAngle;
		OldCam.target = Camera.target.ToVector3i();
		LastIdeal = pos;
		LastIdeal.RoomNumber = ideal->RoomNumber;
		LastTarget = pos2;
	}
	else
	{
		pos  = LastIdeal.ToVector3i();
		pos2 = LastTarget.ToVector3i();
		ideal->RoomNumber = LastIdeal.RoomNumber;
	}

	Camera.pos += (ideal->ToVector3i() - Camera.pos.ToVector3i()) / speed;
	Camera.pos.RoomNumber = GetPointCollision(Camera.pos.ToVector3i(), Camera.pos.RoomNumber).GetRoomNumber();
	LookAt(&Camera, GetCurrentRoll());

	auto angle = Camera.target.ToVector3i() - Camera.pos.ToVector3i();
	auto position = Vector3i(Camera.target.ToVector3i() - Camera.pos.ToVector3i());

	// write last frame camera angle to LastAngle to compare if next frame camera angle has a bigger step than 100.
	// To make camera movement smoother a speed of 2 is used.
	// While for big camera angle steps (cuts) -
	// the speed is set to 1 to make the cut immediatelly.
	constexpr int angleThresholdDegrees = 100;

	if (LastTarget.x - Camera.target.x > angleThresholdDegrees ||
		LastTarget.y - Camera.target.y > angleThresholdDegrees ||
		LastTarget.z - Camera.target.z > angleThresholdDegrees)
	{
		speed = 1;
	}
	else
	{
		speed = 2;
	}

	// Actual movement of the target.
	Camera.target.x += (pos2.x - Camera.target.x) / speed;
	Camera.target.y += (pos2.y - Camera.target.y) / speed;
	Camera.target.z += (pos2.z - Camera.target.z) / speed;
}

void RefreshFixedCamera(short camNumber)
{
	if (Camera.type != CameraType::Fixed && Camera.type != CameraType::Heavy)
		return;

	auto& camera = g_Level.Cameras[camNumber];

	auto origin = GameVector(camera.Position, camera.RoomNumber);
	int moveSpeed = camera.Speed * 8 + 1;

	if (moveSpeed == 1)
		Camera.DisableInterpolation = true;

	MoveCamera(&origin, moveSpeed, true);
}

namespace TEN::Input::ModernControls
{
	constexpr auto CAMERA_ALTITUDE_DEFAULT = ANGLE(-10.0f);
	constexpr auto CAMERA_ALTITUDE_MIN     = ANGLE(-85.0f);
	constexpr auto CAMERA_ALTITUDE_MAX     = ANGLE(85.0f);
	constexpr auto CAMERA_WALL_PUSH        = 32;

	// Remastered controls: orbit angles and last tick's values; not saved in savegames. -- divezzi, 08.10.26
	static short CameraAzimuth      = 0;
	static short CameraAltitude     = CAMERA_ALTITUDE_DEFAULT;
	static short CameraPrevAzimuth  = 0;
	static short CameraPrevAltitude = CAMERA_ALTITUDE_DEFAULT;

	// Remastered controls fix: right stick and mouse steer the player under fixed and flyby cameras. -- divezzi, 06.11.26
	static auto CameraHeldTurn = Vector2i(0, 0); // Turn the orbit camera held by a wall has not taken yet. Only the fly cheat keeps one.
	static auto ViewTurn	   = Vector2i(0, 0); // Turn added to the frame of a fixed shot or a flyby.

	// Share of the camera ray left after last tick's clip.
	static float CameraClipRatio = 1.0f;

	// Ticks since the right stick or mouse last turned the camera while the player rides a vehicle.
	static int CameraIdleTicks = 0;

	// OrbitCamera() ran this tick.
	static bool IsOrbitCameraRun = false;

	// Last tick's stick frame came from a fixed shot or a flyby.
	static bool IsViewFrame = false;

	struct CameraDiagonalFace
	{
		bool  IsFound		   = false;
		bool  IsFarSideBlocked = false;
		short Angle			   = 0;	   // From the point toward the split line.
		float Distance		   = 0.0f; // From the point to the split line.
	};

	void ResetCameraOrient(const ItemInfo& item)
	{
		CameraAzimuth = item.Pose.Orientation.y;
		CameraAltitude = CAMERA_ALTITUDE_DEFAULT;
		CameraPrevAzimuth = CameraAzimuth;
		CameraPrevAltitude = CameraAltitude;
		CameraHeldTurn = Vector2i::Zero;
		ViewTurn = Vector2i::Zero;
		CameraClipRatio = 1.0f;
	}

	// Move axis pushed, or Accelerate held in a vehicle.
	static bool IsMovePushed(const ItemInfo& item)
	{
		if (GetHeldMoveAxis() != Vector2::Zero)
			return true;

		const auto& player = GetLaraInfo(item);
		return (player.Context.Vehicle != NO_VALUE && IsHeld(In::Accelerate));
	}

	// The pitch stays within the orbit limits.
	static void ApplyFrameTurn(EulerAngles& orient, const Vector2i& turn)
	{
		if (turn == Vector2i::Zero)
			return;

		orient.y = (short)(orient.y + turn.x);
		orient.x = (short)std::clamp(orient.x + turn.y, (int)CAMERA_ALTITUDE_MIN, (int)CAMERA_ALTITUDE_MAX);
	}

	// Recovers the mouse movement in pixels from the normalized mouse axis.
	// NOTE: Reverses the scaling done in ReadMouse() (Specific/Input/Input.cpp). Keep the two in step.
	static Vector2 GetCameraMousePixels()
	{
		constexpr auto SENSITIVITY_COEFF = 0.1f;
		constexpr auto SENSITIVITY_BASE	 = 0.4f;

		float sensitivity = (g_Configuration.MouseSensitivity * SENSITIVITY_COEFF) + SENSITIVITY_BASE;
		if (sensitivity <= 0.0f)
			return Vector2::Zero;

		const auto& normAxis = GetMouseAxis();
		return (Vector2(normAxis.x * DISPLAY_SPACE_RES.x, normAxis.y * DISPLAY_SPACE_RES.y) / sensitivity);
	}

	// Yaw and pitch step of the right stick and mouse this tick, in orbit angles.
	static Vector2i GetCameraTurn()
	{
		constexpr auto MOUSE_ROTATION_GAIN	   = 3.2f;
		constexpr auto MOUSE_SENSITIVITY_SCALE = 5.0f / 6.0f;

		if (g_GameFlow->CurrentFreezeMode == FreezeMode::Spectator || Camera.laraNode != NO_VALUE)
			return Vector2i::Zero;

		auto stickAxis = Vector2::Zero;
		if (AxisMap[AxisID::Camera].Length() > MANUAL_ROTATION_THRESHOLD)
			stickAxis = AxisMap[AxisID::Camera] * MANUAL_ROTATION_SPEED;

		// The mouse has no threshold, so a single pixel of movement turns the camera.
		auto mouseAxis = GetCameraMousePixels() * (g_Configuration.MouseSensitivity * MOUSE_SENSITIVITY_SCALE * MOUSE_ROTATION_GAIN);

		int yaw = (int)std::round(mouseAxis.x) + ANGLE(stickAxis.x);
		int pitch = (int)std::round(mouseAxis.y) + ANGLE(stickAxis.y);

		// Without inversion, pushing the stick up or moving the mouse forward aims the camera up.
		return Vector2i(yaw, g_Configuration.InvertCameraYAxis ? pitch : -pitch);
	}

	// Right stick and mouse turn under Remastered controls with a fixed or flyby camera. False otherwise.
	bool GetViewFrameTurn(Vector2i& turn)
	{
		turn = Vector2i::Zero;
		if (!g_Configuration.IsUsingRemasteredControls() || !IsViewFrame)
			return false;

		turn = GetCameraTurn();
		return true;
	}

	// Camera frame the stick is read in: the orbit angle, or the level view direction in a flyby or a fixed camera shot.
	// A flyby is followed every frame. In a fixed shot the frame keeps its direction while she moves and takes the view's
	// direction once she stops. On land, the right stick and mouse turn it while she moves.
	void UpdatePlayerRefCameraOrient(ItemInfo& item)
	{
		constexpr auto VIEW_TURN_COEFF = 0.8f; // Share of the camera's turn rate.

		if (!g_Configuration.IsUsingRemasteredControls())
			return;

		auto& player = GetLaraInfo(item);
		bool isInVehicle = (player.Context.Vehicle != NO_VALUE);

		// The fly cheat moves on Velocity.y.
		bool isFlyCheat = (item.Animation.ActiveState == LS_FLY_CHEAT);
		float vel = isFlyCheat ?
			item.Animation.Velocity.y :
			Vector2(item.Animation.Velocity.x, item.Animation.Velocity.z).Length();
		bool isStopped = (((GetHeldMoveAxis() == Vector2::Zero && !IsHeld(In::StepLeft) && !IsHeld(In::StepRight)) || vel == 0.0f) &&
						  TestState(item.Animation.ActiveState, PLAYER_IDLE_STATE_IDS));

		// In a vehicle, she is stopped while no direction is held.
		if (isInVehicle)
			isStopped = (GetHeldMoveAxis() == Vector2::Zero);

		// NOTE: CalculateCamera() has already reset Camera.type to Chase; Camera.lastType holds this tick's camera type.
		bool isFixedShot = (!UseSpotCam && (Camera.lastType == CameraType::Fixed || Camera.lastType == CameraType::Heavy));
		player.Control.LockRefCameraOrient = (isFixedShot && !isStopped);

		// A held turn belongs to the orbit camera. A fixed camera that chases with the orbit camera takes no view turn.
		bool isOrbit = (IsOrbitCameraRun && !UseSpotCam);
		IsOrbitCameraRun = false;
		if (!isOrbit || !isFlyCheat)
			CameraHeldTurn = Vector2i::Zero;

		// The view turn is collected only while she moves on land, outside vehicles.
		bool isOnLand =(player.Control.WaterStatus == WaterStatus::Dry || player.Control.WaterStatus == WaterStatus::Wade);
		bool isMoving = (IsMovePushed(item) && !isInVehicle && isOnLand && !isStopped);
		IsViewFrame = ((UseSpotCam || isFixedShot) && !isOrbit);
		bool isViewTurning = (IsViewFrame && isMoving);
		auto turn = isViewTurning ? (GetCameraTurn() * VIEW_TURN_COEFF) : Vector2i::Zero;
		if (isViewTurning)
		{
			ViewTurn.x = (short)(ViewTurn.x + turn.x);
			ViewTurn.y = std::clamp(ViewTurn.y + turn.y, (int)CAMERA_ALTITUDE_MIN, (int)CAMERA_ALTITUDE_MAX);
		}
		else
		{
			ViewTurn = Vector2i::Zero;
		}

		if (player.Control.LockRefCameraOrient)
		{
			ApplyFrameTurn(player.Control.RefCameraOrient, turn);
			return;
		}

		auto frameOrient = EulerAngles(Camera.actualElevation, CameraAzimuth, 0);
		if (IsViewFrame)
			frameOrient = EulerAngles(0, Geometry::GetOrientToPoint(Camera.pos.ToVector3(), Camera.target.ToVector3()).y, 0);

		player.Control.RefCameraOrient = frameOrient;
		ApplyFrameTurn(player.Control.RefCameraOrient, CameraHeldTurn + ViewTurn);
	}

	// Restores last tick's orbit angles, used when the camera cannot be placed this tick.
	// The turn it drops stays in CameraHeldTurn, so the stick frame still takes it.
	static void HoldCameraFrame()
	{
		CameraAzimuth = CameraPrevAzimuth;
		CameraAltitude = CameraPrevAltitude;

		Camera.actualAngle = CameraAzimuth;
		Camera.actualElevation = CameraAltitude;
	}

	static bool IsCameraPointBlocked(const Vector3i& pos, int roomNumber)
	{
		auto pointColl = GetPointCollision(pos, roomNumber);
		int floorHeight = pointColl.GetFloorHeight();
		int ceilingHeight = pointColl.GetCeilingHeight();

		return (floorHeight == NO_HEIGHT || ceilingHeight == NO_HEIGHT || ceilingHeight >= floorHeight ||
				pos.y > floorHeight || pos.y < ceilingHeight);
	}

	// Moves the look-at inside its floor-to-ceiling column. Returns true if it had to be moved.
	static bool ClampCameraLookAtHeight(GameVector& target)
	{
		constexpr auto COLUMN_HEIGHT_MIN = 32;
		constexpr auto HEIGHT_BUFFER	 = 16;

		auto pointColl = GetPointCollision(target.ToVector3i(), target.RoomNumber);
		int floorHeight = pointColl.GetFloorHeight();
		int ceilingHeight = pointColl.GetCeilingHeight();

		// Column has no valid inside; return to the last look-at, as ChaseCamera() does.
		if (floorHeight == NO_HEIGHT || ceilingHeight == NO_HEIGHT || ceilingHeight >= floorHeight)
		{
			TargetSnaps++;
			target = LastTarget;
			return true;
		}

		TargetSnaps = 0;

		int clampedY = ((floorHeight - ceilingHeight) < COLUMN_HEIGHT_MIN) ?
			((floorHeight + ceilingHeight) / 2) :
			std::clamp(target.y, ceilingHeight + HEIGHT_BUFFER, floorHeight - HEIGHT_BUFFER);

		if (clampedY == target.y)
			return false;

		target.y = clampedY;
		target.RoomNumber = GetPointCollision(target.ToVector3i(), target.RoomNumber).GetRoomNumber();

		// Keep last tick's altitude while the look-at is held inside the column.
		CameraAltitude = CameraPrevAltitude;
		Camera.actualElevation = CameraAltitude;
		return true;
	}

	// Diagonal split face of the sector under probePos, measured from pos. Not found if the sector
	// has no diagonal split, or if the nearest point on the split line lies outside the sector.
	static CameraDiagonalFace GetCameraDiagonalFaceInSector(const Vector3i& pos, const Vector3i& probePos, int roomNumber)
	{
		constexpr auto FAR_SIDE_PROBE_DIST = 64;
		constexpr auto FOOT_TOLERANCE	   = 2;

		auto face = CameraDiagonalFace{};
		auto pointColl = GetPointCollision(probePos, roomNumber);

		short splitAngle = 0;
		if (pointColl.GetBottomSector().IsSurfaceSplit(true) && pointColl.IsDiagonalFloorSplit())
		{
			splitAngle = pointColl.GetBottomSector().FloorSurface.SplitAngle;
		}
		else if (pointColl.GetTopSector().IsSurfaceSplit(false) && pointColl.IsDiagonalCeilingSplit())
		{
			splitAngle = pointColl.GetTopSector().CeilingSurface.SplitAngle;
		}
		else
		{
			return face;
		}

		// The split line runs through the sector center.
		auto center = TEN::Collision::Floordata::GetNearestSectorCenter(probePos);
		short normalAngle = (short)(splitAngle + ANGLE(90.0f));
		float normalX = phd_sin(normalAngle);
		float normalZ = phd_cos(normalAngle);
		float signedDist = (normalX * (pos.x - center.x)) + (normalZ * (pos.z - center.z));

		float footX = pos.x - (signedDist * normalX);
		float footZ = pos.z - (signedDist * normalZ);
		if (std::abs(footX - center.x) > (BLOCK(0.5f) + FOOT_TOLERANCE) ||
			std::abs(footZ - center.z) > (BLOCK(0.5f) + FOOT_TOLERANCE))
		{
			return face;
		}

		face.IsFound = true;
		face.Angle = (signedDist < 0.0f) ? normalAngle : (short)(normalAngle + ANGLE(180.0f));
		face.Distance = std::abs(signedDist);

		float farDist = face.Distance + FAR_SIDE_PROBE_DIST;
		auto farPos = Vector3i(
			pos.x + (int)std::round(phd_sin(face.Angle) * farDist),
			pos.y,
			pos.z + (int)std::round(phd_cos(face.Angle) * farDist));
		face.IsFarSideBlocked = IsCameraPointBlocked(farPos, roomNumber);

		return face;
	}

	// Nearest diagonal face from the sector under pos and the four sectors probeDist away on each axis.
	// Prefers a face with solid space behind it, then the nearest one.
	static CameraDiagonalFace GetCameraDiagonalFace(const Vector3i& pos, int roomNumber, int probeDist)
	{
		const Vector3i probeOffsets[] =
		{
			Vector3i::Zero,
			Vector3i(probeDist, 0, 0), Vector3i(-probeDist, 0, 0),
			Vector3i(0, 0, probeDist), Vector3i(0, 0, -probeDist)
		};

		auto bestFace = CameraDiagonalFace{};
		for (const auto& offset : probeOffsets)
		{
			auto face = GetCameraDiagonalFaceInSector(pos, pos + offset, roomNumber);
			if (!face.IsFound)
				continue;

			bool isBetter = (!bestFace.IsFound ||
							 (face.IsFarSideBlocked && !bestFace.IsFarSideBlocked) ||
							 (face.IsFarSideBlocked == bestFace.IsFarSideBlocked && face.Distance < bestFace.Distance));
			if (isBetter)
				bestFace = face;
		}

		return bestFace;
	}

	// How far the corners of the near plane reach toward a face, from the eye along the face direction.
	static float GetCameraNearPlaneReach(const Vector3& eyePos, const Vector3& lookAtPos, short faceAngle)
	{
		// NOTE: Matches the near plane in Renderer::UpdateCameraMatrices().
		constexpr auto NEAR_PLANE	  = 32.0f;
		constexpr auto ASPECT_DEFAULT = 16.0f / 9.0f;

		auto forward = lookAtPos - eyePos;
		if (forward.LengthSquared() < 1.0f)
			return NEAR_PLANE;

		forward.Normalize();
		auto right = Vector3(forward.z, 0.0f, -forward.x);
		if (right.LengthSquared() < EPSILON)
			right = Vector3::UnitX;

		right.Normalize();
		auto up = right.Cross(forward);
		up.Normalize();

		float aspect = (g_Configuration.ScreenHeight > 0) ?
			((float)g_Configuration.ScreenWidth / (float)g_Configuration.ScreenHeight) : ASPECT_DEFAULT;
		float halfHeight = NEAR_PLANE * std::tan(Camera.Fov / 2.0f);
		float halfWidth = halfHeight * aspect;

		auto faceDir = Vector3(phd_sin(faceAngle), 0.0f, phd_cos(faceAngle));
		return ((faceDir.Dot(forward) * NEAR_PLANE) +
				(std::abs(faceDir.Dot(right)) * halfWidth) +
				(std::abs(faceDir.Dot(up)) * halfHeight));
	}

	// Moves pos straight back from a diagonal wall with solid space behind it, so the near plane
	// looking at lookAt stays on the open side. Leaves pos unchanged if the new point is not open.
	static void ApplyCameraDiagonalPush(GameVector& pos, const GameVector& lookAt)
	{
		constexpr auto STAND_OFF_MARGIN = 2.0f;
		constexpr auto STAND_OFF_MAX	= 64;

		auto fromPos = pos.ToVector3i();
		auto face = GetCameraDiagonalFace(fromPos, pos.RoomNumber, STAND_OFF_MAX);
		if (!face.IsFound || !face.IsFarSideBlocked)
			return;

		float reach = GetCameraNearPlaneReach(pos.ToVector3(), lookAt.ToVector3(), face.Angle);
		float standOff = std::clamp(reach + STAND_OFF_MARGIN, (float)(CAMERA_WALL_PUSH + 1), (float)STAND_OFF_MAX);
		if (face.Distance >= standOff)
			return;

		short pushAngle = (short)(face.Angle + ANGLE(180.0f));
		float pushDist = standOff - face.Distance;
		auto toPos = Vector3i(
			fromPos.x + (int)std::round(phd_sin(pushAngle) * pushDist),
			fromPos.y,
			fromPos.z + (int)std::round(phd_cos(pushAngle) * pushDist));

		if (IsCameraPointBlocked(toPos, pos.RoomNumber))
			return;

		pos.x = toPos.x;
		pos.z = toPos.z;
		pos.RoomNumber = GetPointCollision(toPos, pos.RoomNumber).GetRoomNumber();
	}

	// Turns the orbit azimuth toward the direction the player moves, faster as she moves faster.
	static void ApplyCameraAssist(const ItemInfo& item)
	{
		constexpr auto BASE_VEL					= BLOCK(0.1f);
		constexpr auto BASE_ANGLE				= ANGLE(90.0f);
		constexpr auto AUTO_ROT_DELTA_ANGLE_MAX = BASE_ANGLE * 1.5f;
		constexpr auto AZIMUTH_ANGLE_LERP_ALPHA = 0.075f;

		float vel = Vector2(item.Animation.Velocity.x, item.Animation.Velocity.z).Length();
		if (GetMoveAxis() == Vector2::Zero || vel == 0.0f || !DoesCameraAssistApply(item))
			return;

		const auto& player = GetLaraInfo(item);
		float alpha = std::clamp(vel / BASE_VEL, 0.0f, 1.0f);
		short deltaAngle = FROM_RAD(std::atan2(player.Control.RefMoveAxis.x, player.Control.RefMoveAxis.y));

		if (abs(deltaAngle) <= BASE_ANGLE)
		{
			CameraAzimuth = (short)(CameraAzimuth + deltaAngle * (AZIMUTH_ANGLE_LERP_ALPHA * alpha));
		}
		else if (abs(deltaAngle) <= AUTO_ROT_DELTA_ANGLE_MAX)
		{
			int sign = (int)std::copysign(1, deltaAngle);
			CameraAzimuth = (short)(CameraAzimuth + (short)(BASE_ANGLE * (AZIMUTH_ANGLE_LERP_ALPHA * alpha)) * sign);
		}
	}

	// Turns the orbit azimuth toward the heading of the vehicle the player rides, offset by the angle the vehicle sets for the camera.
	// It waits until the right stick and mouse have left the camera alone for a while, and a direction is held. The UPV is skipped,
	// because it is steered relative to the camera.
	static void ApplyVehicleCameraAssist(const ItemInfo& item, bool isCameraTurned)
	{
		constexpr auto ALIGN_DELAY		= FPS * 2;
		constexpr auto ALIGN_LERP_ALPHA = 0.075f;

		const auto& player = GetLaraInfo(item);
		if (player.Context.Vehicle == NO_VALUE)
		{
			// Boarding starts with the vehicle in charge of the camera.
			CameraIdleTicks = ALIGN_DELAY;
			return;
		}

		CameraIdleTicks = isCameraTurned ? 0 : std::min(CameraIdleTicks + 1, ALIGN_DELAY);

		if (g_Level.Items[player.Context.Vehicle].ObjectNumber == ID_UPV)
			return;

		bool isDirectionHeld = (GetHeldMoveAxis() != Vector2::Zero || IsHeld(In::Accelerate) || IsHeld(In::Reverse) || IsHeld(In::Left) || IsHeld(In::Right));
		if (CameraIdleTicks < ALIGN_DELAY || !isDirectionHeld)
			return;

		short targetAzimuth = (short)(item.Pose.Orientation.y + Camera.targetAngle);
		short deltaAngle = Geometry::GetShortestAngle(CameraAzimuth, targetAzimuth);
		CameraAzimuth = (short)(CameraAzimuth + (short)(deltaAngle * ALIGN_LERP_ALPHA));
	}

	// Turns the orbit angles with the right stick and mouse. Used in place of DoThumbstickCamera().
	static void UpdateCameraOrient()
	{
		CameraPrevAzimuth = CameraAzimuth;
		CameraPrevAltitude = CameraAltitude;

		// Remastered controls fix: the fly cheat has no idle state, so a turn the held camera could not take is kept for it only. -- divezzi, 09.11.26
		bool isTurnKept = (LaraItem->Animation.ActiveState == LS_FLY_CHEAT && IsMovePushed(*LaraItem));
		auto turn = GetCameraTurn();
		if (isTurnKept)
			turn += CameraHeldTurn;

		// The yaw wraps by design; the mouse step is rounded to int first, so a fast flick cannot overflow the cast.
		CameraAzimuth = (short)(CameraAzimuth + turn.x);

		// The pitch is summed in int and clamped before it is stored, so a fast flick cannot wrap past the limits.
		CameraAltitude = (short)std::clamp(CameraAltitude + turn.y, (int)CAMERA_ALTITUDE_MIN, (int)CAMERA_ALTITUDE_MAX);

		CameraHeldTurn = isTurnKept ?
			Vector2i(Geometry::GetShortestAngle(CameraPrevAzimuth, CameraAzimuth), CameraAltitude - CameraPrevAltitude) :
			Vector2i::Zero;

		ApplyCameraAssist(*LaraItem);
		ApplyVehicleCameraAssist(*LaraItem, (turn != Vector2i::Zero));

		Camera.actualAngle = CameraAzimuth;
		Camera.actualElevation += (CameraAltitude - Camera.actualElevation) / 2;
	}

	// Settings of the camera clip walk. A control mode passes its own values.
	struct CameraClipSetup
	{
		int StepCount		 = 0; // Steps from the look-at to the camera position.
		int SurfaceSlideDist = 0; // How far a step may pass a floor or ceiling and still slide along it.
	};

	// Walks from lookAt toward pos in equal steps and moves pos to the last step with open space, judged by the floor and
	// ceiling heights at each step. A step past a floor or ceiling by less than the slide distance slides along it.
	// The walk also stops after a step in a swamp room.
	static void ClipCameraToRoomGeometry(const GameVector& lookAt, GameVector& pos, const CameraClipSetup& setup)
	{
		auto step = (pos.ToVector3() - lookAt.ToVector3()) / (float)setup.StepCount;
		auto point = lookAt.ToVector3();
		auto clipPoint = point;
		int roomNumber = lookAt.RoomNumber;
		int clipRoomNumber = roomNumber;
		bool isOpenFound = false;

		for (int i = 0; i < setup.StepCount; i++)
		{
			if (TestEnvironment(ENV_FLAG_SWAMP, roomNumber))
				break;

			auto pointColl = GetPointCollision(Vector3i(point), roomNumber);
			roomNumber = pointColl.GetRoomNumber();

			int floorHeight = pointColl.GetFloorHeight();
			int ceilingHeight = pointColl.GetCeilingHeight();
			if (floorHeight != NO_HEIGHT && ceilingHeight != NO_HEIGHT && ceilingHeight < floorHeight)
			{
				if (point.y > floorHeight)
				{
					if ((point.y - floorHeight) >= setup.SurfaceSlideDist)
						break;

					point.y = (float)floorHeight;
				}

				if (point.y < ceilingHeight)
				{
					if ((ceilingHeight - point.y) >= setup.SurfaceSlideDist)
						break;

					point.y = (float)ceilingHeight;
				}

				isOpenFound = true;
			}
			else if (isOpenFound)
			{
				break;
			}

			clipPoint = point;
			clipRoomNumber = roomNumber;
			point += step;
		}

		auto clipPos = Vector3i(clipPoint);
		pos = GameVector(clipPos, GetPointCollision(clipPos, clipRoomNumber).GetRoomNumber());
	}

	// Settings of the lift toward the head. A control mode passes its own values.
	struct CameraHeadSetup
	{
		float FreeRatio	 = 1.0f; // Share of the camera ray left at or above which nothing is lifted.
		float TightRatio = 0.0f; // Share of the camera ray left at or below which the look-at is at the head.
		float HeadMargin = 0.0f; // How far below the top of the player's bounds the head target sits.
	};

	// Moves the look-at toward the player's head as the camera ray gets shorter, up to the head at the tightest.
	// The ideal position is built from the look-at afterwards, so the camera rises with it.
	static void LiftCameraLookAtToHead(const ItemInfo& item, GameVector& lookAt, const CameraHeadSetup& setup)
	{
		constexpr auto CEILING_BUFFER = 32;

		float alpha = 1.0f - Smoothstep(setup.TightRatio, setup.FreeRatio, CameraClipRatio);
		if (alpha <= 0.0f)
			return;

		float headHeight = item.Pose.Position.y + GameBoundingBox(&item).Y1 + setup.HeadMargin;
		if (headHeight >= lookAt.y)
			return;

		// Stay below the ceiling, so ClampCameraLookAtHeight() does not hold the pitch for it.
		int liftedHeight = (int)Lerp((float)lookAt.y, headHeight, alpha);
		int ceilingHeight = GetPointCollision(lookAt.ToVector3i(), lookAt.RoomNumber).GetCeilingHeight();
		if (ceilingHeight != NO_HEIGHT)
			liftedHeight = std::max(liftedHeight, ceilingHeight + CEILING_BUFFER);

		if (liftedHeight >= lookAt.y)
			return;

		lookAt.y = liftedHeight;
		lookAt.RoomNumber = GetPointCollision(lookAt.ToVector3i(), lookAt.RoomNumber).GetRoomNumber();
	}

	// Moves pos out of the cylinder around the player, straight back along the orbit angle.
	// Leaves pos unchanged if the new point is not open space.
	static void PushCameraOutOfPlayer(GameVector& pos, const ItemInfo& item)
	{
		constexpr auto RADIUS_MARGIN = 32;

		float radius = LARA_RADIUS + RADIUS_MARGIN;
		float offsetX = pos.x - item.Pose.Position.x;
		float offsetZ = pos.z - item.Pose.Position.z;
		if (std::sqrt((offsetX * offsetX) + (offsetZ * offsetZ)) >= radius)
			return;

		auto bounds = GameBoundingBox(&item);
		if (pos.y < (item.Pose.Position.y + bounds.Y1) || pos.y > (item.Pose.Position.y + bounds.Y2))
			return;

		auto toPos = Vector3i(
			item.Pose.Position.x - (int)std::round(phd_sin(Camera.actualAngle) * radius),
			pos.y,
			item.Pose.Position.z - (int)std::round(phd_cos(Camera.actualAngle) * radius));
		if (IsCameraPointBlocked(toPos, pos.RoomNumber))
			return;

		pos.x = toPos.x;
		pos.z = toPos.z;
		pos.RoomNumber = GetPointCollision(toPos, pos.RoomNumber).GetRoomNumber();
	}

	// Chase camera held at the player's orbit angle. Tests only that angle, then clips the ideal
	// position against room geometry and pushes it off walls.
	static void OrbitCamera(ItemInfo& item)
	{
		constexpr auto CAMERA_SPEED				  = 3;
		constexpr auto CLIP_SETUP				  = CameraClipSetup{ 64, 0 };
		constexpr auto CLIP_SETUP_LOOK_AT_CLAMPED = CameraClipSetup{ 64, 250 };
		constexpr auto HEAD_SETUP				  = CameraHeadSetup{ 0.4f, 0.1f, CLICK(0.25f) };

		// A fixed shot has just ended: start behind the player.
		bool isFixedShot = (Camera.type == CameraType::Fixed || Camera.type == CameraType::Heavy);
		if (!isFixedShot && (Camera.lastType == CameraType::Fixed || Camera.lastType == CameraType::Heavy))
			ResetCameraOrient(*LaraItem);

		IsOrbitCameraRun = true;
		Camera.speed = CAMERA_SPEED;

		if (!Camera.targetElevation)
			Camera.targetElevation = -ANGLE(10.0f);

		Camera.targetElevation += item.Pose.Orientation.x;
		UpdateCameraElevation();

		// Clamp X orientation.
		if (Camera.actualElevation > CAMERA_ALTITUDE_MAX)
			Camera.actualElevation = CAMERA_ALTITUDE_MAX;
		else if (Camera.actualElevation < CAMERA_ALTITUDE_MIN)
			Camera.actualElevation = CAMERA_ALTITUDE_MIN;

		// Force item position after exiting look mode to avoid weird movements near walls.
		if (Camera.oldType == CameraType::Look)
		{
			Camera.target.x = item.Pose.Position.x;
			Camera.target.z = item.Pose.Position.z;
		}

		auto pointColl = GetPointCollision(Vector3i(Camera.target.x, Camera.target.y + CLICK(1), Camera.target.z), Camera.target.RoomNumber);
		if (TestEnvironment(ENV_FLAG_SWAMP, pointColl.GetRoomNumber()))
			Camera.target.y = g_Level.Rooms[pointColl.GetRoomNumber()].TopHeight - CLICK(1);

		bool isMonkeySwinging = GetLaraInfo(item).Control.IsMonkeySwinging;

		// Lift the look-at toward the player's head when a wall shortens the camera ray, except while monkey swinging.
		if (!isMonkeySwinging)
			LiftCameraLookAtToHead(item, Camera.target, HEAD_SETUP);

		bool isLookAtClamped = ClampCameraLookAtHeight(Camera.target);

		// Ideal position at the orbit angle.
		// NOTE: Computed after the clamp, which can restore last tick's altitude.
		int distance = Camera.targetDistance * phd_cos(Camera.actualElevation);
		auto ideal = GameVector();
		ideal.x = Camera.target.x - (distance * phd_sin(Camera.actualAngle));
		ideal.y = Camera.target.y + (Camera.targetDistance * phd_sin(Camera.actualElevation));
		ideal.z = Camera.target.z - (distance * phd_cos(Camera.actualAngle));
		ideal.RoomNumber = Camera.target.RoomNumber;

		ClipCameraToRoomGeometry(Camera.target, ideal, isLookAtClamped ? CLIP_SETUP_LOOK_AT_CLAMPED : CLIP_SETUP);

		// While monkey swinging, the ceiling can clip the ray down to nothing, so the camera is moved out of the player.
		if (isMonkeySwinging)
			PushCameraOutOfPlayer(ideal, item);

		// The next tick lifts the look-at by how much this clip shortened the ray.
		CameraClipRatio = (Camera.targetDistance > 0) ?
			std::clamp(Vector3::Distance(Camera.target.ToVector3(), ideal.ToVector3()) / (float)Camera.targetDistance, 0.0f, 1.0f) : 1.0f;

		bool isPushBlocked = CameraCollisionBounds(&ideal, CAMERA_WALL_PUSH, true);
		ApplyCameraDiagonalPush(ideal, Camera.target);

		// Pushed position is still not in open space; keep last tick's orbit angles.
		if (isPushBlocked)
		{
			HoldCameraFrame();
		}
		else
		{
			// The camera took the turn, except a pitch the look-at clamp held back.
			CameraHeldTurn = isLookAtClamped ? Vector2i(0, CameraHeldTurn.y) : Vector2i::Zero;
		}

		MoveCamera(&ideal, Camera.speed);

		// MoveCamera() eases toward the ideal, so the drawn position gets the same diagonal push.
		ApplyCameraDiagonalPush(Camera.pos, Camera.target);

		if (isMonkeySwinging)
			PushCameraOutOfPlayer(Camera.pos, item);
	}

	// The orbit camera is used under Remastered controls, except in the title level, which keeps the stock camera.
	static bool IsOrbitCameraEnabled()
	{
		return (g_Configuration.IsUsingRemasteredControls() && CurrentLevel != 0);
	}
}

void ChaseCamera(ItemInfo* item)
{
	// Remastered controls: chase camera held at the player's orbit angle. -- divezzi, 08.10.26
	if (ModernControls::IsOrbitCameraEnabled())
	{
		ModernControls::OrbitCamera(*item);
		return;
	}

	static const unsigned int maxSwivelSteps = 5;

	if (!Camera.targetElevation)
		Camera.targetElevation = -ANGLE(10.0f);

	Camera.targetElevation += item->Pose.Orientation.x;
	UpdateCameraElevation();

	// Clamp X orientation.
	if (Camera.actualElevation > ANGLE(85.0f))
		Camera.actualElevation = ANGLE(85.0f);
	else if (Camera.actualElevation < ANGLE(-85.0f))
		Camera.actualElevation = ANGLE(-85.0f);

	// Force item position after exiting look mode to avoid weird movements near walls.
	if (Camera.oldType == CameraType::Look)
	{
		Camera.target.x = item->Pose.Position.x;
		Camera.target.z = item->Pose.Position.z;
	}

	int distance = Camera.targetDistance * phd_cos(Camera.actualElevation);

	auto pointColl = GetPointCollision(Vector3i(Camera.target.x, Camera.target.y + CLICK(1), Camera.target.z), Camera.target.RoomNumber);

	if (TestEnvironment(ENV_FLAG_SWAMP, pointColl.GetRoomNumber()))
		Camera.target.y = g_Level.Rooms[pointColl.GetRoomNumber()].TopHeight - CLICK(1);

	int y = Camera.target.y;
	pointColl = GetPointCollision(Vector3i(Camera.target.x, y, Camera.target.z), Camera.target.RoomNumber);
	if (((y < pointColl.GetCeilingHeight() || pointColl.GetFloorHeight() < y) || pointColl.GetFloorHeight() <= pointColl.GetCeilingHeight()) ||
		(pointColl.GetFloorHeight() == NO_HEIGHT || pointColl.GetCeilingHeight() == NO_HEIGHT))
	{
		TargetSnaps++;
		Camera.target = LastTarget;
	}
	else
	{
		TargetSnaps = 0;
	}

	for (int i = 0; i < maxSwivelSteps; i++)
		Ideals[i].y = Camera.target.y + (Camera.targetDistance * phd_sin(Camera.actualElevation));

	// Determine best player viewing angle.
	float farthestDist = FLT_MAX;
	int indexOfFarthestIdeal = 0;
	GameVector temp[2];
	for (int i = 0; i < maxSwivelSteps; i++)
	{
		// Incrementally swivel camera position.
		short angle = (i == 0) ? Camera.actualAngle : ((i - 1) * ANGLE(90.0f));

		// Record ideal position at default distance for given swivel.
		Ideals[i].x = Camera.target.x - (distance * phd_sin(angle));
		Ideals[i].z = Camera.target.z - (distance * phd_cos(angle));
		Ideals[i].RoomNumber = Camera.target.RoomNumber;

		// Assess LOS.
		if (LOSAndReturnTarget(&Camera.target, &Ideals[i], 200))
		{
			temp[0] = Ideals[i];
			temp[1] = Camera.pos;

			if (i == 0 || LOSAndReturnTarget(&temp[0], &temp[1], 0))
			{
				if (i == 0)
				{
					indexOfFarthestIdeal = 0;
					break;
				}

				float dx = (Camera.pos.x - Ideals[i].x) * (Camera.pos.x - Ideals[i].x);
				dx += (Camera.pos.z - Ideals[i].z) * (Camera.pos.z - Ideals[i].z);
				if (dx < farthestDist)
				{
					farthestDist = dx;
					indexOfFarthestIdeal = i;
				}
			}
		}
		else if (i == 0)
		{
			temp[0] = Ideals[i];
			temp[1] = Camera.pos;

			if (i == 0 || LOSAndReturnTarget(&temp[0], &temp[1], 0))
			{
				float dx = (Camera.target.x - Ideals[i].x) * (Camera.target.x - Ideals[i].x);
				float dz = (Camera.target.z - Ideals[i].z) * (Camera.target.z - Ideals[i].z);

				if ((dx + dz) > SQUARE(BLOCK(0.75f)))
				{
					indexOfFarthestIdeal = 0;
					break;
				}
			}
		}
	}

	auto ideal = Ideals[indexOfFarthestIdeal];
	CameraCollisionBounds(&ideal, CLICK(1.5f), true);
	MoveCamera(&ideal, Camera.speed);
}

void UpdateCameraElevation()
{
	// Remastered controls: right stick and mouse orbit replace DoThumbstickCamera(). -- divezzi, 08.10.26
	if (ModernControls::IsOrbitCameraEnabled())
	{
		ModernControls::UpdateCameraOrient();
		return;
	}

	DoThumbstickCamera();

	if (Camera.laraNode != NO_VALUE)
	{
		auto pos = GetJointPosition(LaraItem, Camera.laraNode, Vector3i::Zero);
		auto pos1 = GetJointPosition(LaraItem, Camera.laraNode, Vector3i(0, -CLICK(1), BLOCK(2)));
		pos = pos1 - pos;
		Camera.actualAngle = Camera.targetAngle + phd_atan(pos.z, pos.x);
	}
	else
		Camera.actualAngle = LaraItem->Pose.Orientation.y + Camera.targetAngle;

	Camera.actualElevation += (Camera.targetElevation - Camera.actualElevation) / 8;
}

void CombatCamera(ItemInfo* item)
{
	static const unsigned int maxSwivelSteps = 5;

	auto& player = GetLaraInfo(*item);

	Camera.target.x = item->Pose.Position.x;
	Camera.target.z = item->Pose.Position.z;

	// Remastered controls fix: without it, a blocked camera swings to a fixed side and the stick no longer matches the view. -- divezzi, 29.10.26
	if (ModernControls::IsOrbitCameraEnabled())
	{
		Camera.targetDistance = BLOCK(1.5f);
		ModernControls::OrbitCamera(*item);
		return;
	}

	if (player.TargetEntity)
	{
		Camera.targetAngle = player.TargetArmOrient.y;
		Camera.targetElevation = player.TargetArmOrient.x + item->Pose.Orientation.x;
	}
	else
	{
		Camera.targetAngle = player.ExtraHeadRot.y + player.ExtraTorsoRot.y;
		Camera.targetElevation = player.ExtraHeadRot.x + player.ExtraTorsoRot.x + item->Pose.Orientation.x - ANGLE(15.0f);
	}

	auto pointColl = GetPointCollision(Vector3i(Camera.target.x, Camera.target.y + CLICK(1), Camera.target.z), Camera.target.RoomNumber);
	if (TestEnvironment(ENV_FLAG_SWAMP, pointColl.GetRoomNumber()))
		Camera.target.y = g_Level.Rooms[pointColl.GetRoomNumber()].TopHeight - CLICK(1);

	pointColl = GetPointCollision(Camera.target.ToVector3i(), Camera.target.RoomNumber);
	Camera.target.RoomNumber = pointColl.GetRoomNumber();

	int buffer = CLICK(0.25f);
	if ((pointColl.GetCeilingHeight() + buffer) > (pointColl.GetFloorHeight() - buffer) &&
		pointColl.GetFloorHeight() != NO_HEIGHT &&
		pointColl.GetCeilingHeight() != NO_HEIGHT)
	{
		Camera.target.y = (pointColl.GetCeilingHeight() + pointColl.GetFloorHeight()) / 2;
		Camera.targetElevation = 0;
	}
	else if (Camera.target.y > (pointColl.GetFloorHeight() - buffer) &&
		pointColl.GetFloorHeight() != NO_HEIGHT)
	{
		Camera.target.y = pointColl.GetFloorHeight() - buffer;
		Camera.targetElevation = 0;
	}
	else if (Camera.target.y < (pointColl.GetCeilingHeight() + buffer) &&
		pointColl.GetCeilingHeight() != NO_HEIGHT)
	{
		Camera.target.y = pointColl.GetCeilingHeight() + buffer;
		Camera.targetElevation = 0;
	}

	int y = Camera.target.y;
	pointColl = GetPointCollision(Vector3i(Camera.target.x, y, Camera.target.z), Camera.target.RoomNumber);
	Camera.target.RoomNumber = pointColl.GetRoomNumber();

	if (y < pointColl.GetCeilingHeight() ||
		y > pointColl.GetFloorHeight() ||
		pointColl.GetCeilingHeight() >= pointColl.GetFloorHeight() ||
		pointColl.GetFloorHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() == NO_HEIGHT)
	{
		TargetSnaps++;
		Camera.target = LastTarget;
	}
	else
		TargetSnaps = 0;

	UpdateCameraElevation();

	Camera.targetDistance = BLOCK(1.5f);
	int distance = Camera.targetDistance * phd_cos(Camera.actualElevation);

	for (int i = 0; i < maxSwivelSteps; i++)
		Ideals[i].y = Camera.target.y + (Camera.targetDistance * phd_sin(Camera.actualElevation));

	// Determine best player viewing angle.
	float farthestDist = FLT_MAX;
	int indexOfFarthestIdeal = 0;
	GameVector temp[2];
	for (int i = 0; i < maxSwivelSteps; i++)
	{
		// Incrementally swivel camera position.
		short angle = (i == 0) ? Camera.actualAngle : ((i - 1) * ANGLE(90.0f));

		// Record ideal position at default distance for given swivel.
		Ideals[i].x = Camera.target.x - (distance * phd_sin(angle));
		Ideals[i].z = Camera.target.z - (distance * phd_cos(angle));
		Ideals[i].RoomNumber = Camera.target.RoomNumber;

		// Assess LOS.
		if (LOSAndReturnTarget(&Camera.target, &Ideals[i], 200))
		{
			temp[0] = Ideals[i];
			temp[1] = Camera.pos;
			if (i == 0 || LOSAndReturnTarget(&temp[0], &temp[1], 0))
			{
				if (i == 0)
				{
					indexOfFarthestIdeal = 0;
					break;
				}

				float dx = (Camera.pos.x - Ideals[i].x) * (Camera.pos.x - Ideals[i].x);
				dx += (Camera.pos.z - Ideals[i].z) * (Camera.pos.z - Ideals[i].z);
				if (dx < farthestDist)
				{
					farthestDist = dx;
					indexOfFarthestIdeal = i;
				}
			}
		}
		else if (i == 0)
		{
			temp[0] = Ideals[i];
			temp[1] = Camera.pos;
			if (i == 0 || LOSAndReturnTarget(&temp[0], &temp[1], 0))
			{
				float dx = (Camera.target.x - Ideals[i].x) * (Camera.target.x - Ideals[i].x);
				float dz = (Camera.target.z - Ideals[i].z) * (Camera.target.z - Ideals[i].z);
				if ((dx + dz) > SQUARE(BLOCK(0.75f)))
				{
					indexOfFarthestIdeal = 0;
					break;
				}
			}
		}
	}

	// Handle room collision.
	auto ideal = Ideals[indexOfFarthestIdeal];
	CameraCollisionBounds(&ideal, CLICK(1.5f), true);

	// Snap position of fixed camera type.
	if (Camera.oldType == CameraType::Fixed)
		Camera.speed = 1;

	MoveCamera(&ideal, Camera.speed);
}

bool CameraCollisionBounds(GameVector* ideal, int push, bool yFirst)
{
	int x = ideal->x;
	int y = ideal->y;
	int z = ideal->z;

	auto pointColl = GetPointCollision(Vector3i(x, y, z), ideal->RoomNumber);
	if (yFirst)
	{
		int buffer = CLICK(1) - 1;
		if ((y - buffer) < pointColl.GetCeilingHeight() &&
			(y + buffer) > pointColl.GetFloorHeight() &&
			pointColl.GetCeilingHeight() < pointColl.GetFloorHeight() &&
			pointColl.GetCeilingHeight() != NO_HEIGHT &&
			pointColl.GetFloorHeight() != NO_HEIGHT)
		{
			y = (pointColl.GetFloorHeight() + pointColl.GetCeilingHeight()) / 2;
		}
		else if ((y + buffer) > pointColl.GetFloorHeight() &&
			pointColl.GetCeilingHeight() < pointColl.GetFloorHeight() &&
			pointColl.GetCeilingHeight() != NO_HEIGHT &&
			pointColl.GetFloorHeight() != NO_HEIGHT)
		{
			y = pointColl.GetFloorHeight() - buffer;
		}
		else if ((y - buffer) < pointColl.GetCeilingHeight() &&
			pointColl.GetCeilingHeight() < pointColl.GetFloorHeight() &&
			pointColl.GetCeilingHeight() != NO_HEIGHT &&
			pointColl.GetFloorHeight() != NO_HEIGHT)
		{
			y = pointColl.GetCeilingHeight() + buffer;
		}
	}

	pointColl = GetPointCollision(Vector3i(x - push, y, z), ideal->RoomNumber);
	if (y > pointColl.GetFloorHeight() ||
		pointColl.GetFloorHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() >= pointColl.GetFloorHeight() ||
		y < pointColl.GetCeilingHeight())
	{
		x = (x & (~1023)) + push;
	}

	pointColl = GetPointCollision(Vector3i(x, y, z - push), ideal->RoomNumber);
	if (y > pointColl.GetFloorHeight() ||
		pointColl.GetFloorHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() >= pointColl.GetFloorHeight() ||
		y < pointColl.GetCeilingHeight())
	{
		z = (z & (~1023)) + push;
	}

	pointColl = GetPointCollision(Vector3i(x + push, y, z), ideal->RoomNumber);
	if (y > pointColl.GetFloorHeight() ||
		pointColl.GetFloorHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() >= pointColl.GetFloorHeight() ||
		y < pointColl.GetCeilingHeight())
	{
		x = (x | 1023) - push;
	}

	pointColl = GetPointCollision(Vector3i(x, y, z + push), ideal->RoomNumber);
	if (y > pointColl.GetFloorHeight() ||
		pointColl.GetFloorHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() >= pointColl.GetFloorHeight() ||
		y < pointColl.GetCeilingHeight())
	{
		z = (z | 1023) - push;
	}

	if (!yFirst)
	{
		pointColl = GetPointCollision(Vector3i(x, y, z), ideal->RoomNumber);

		int buffer = CLICK(1) - 1;
		if ((y - buffer) < pointColl.GetCeilingHeight() &&
			(y + buffer) > pointColl.GetFloorHeight() &&
			pointColl.GetCeilingHeight() < pointColl.GetFloorHeight() &&
			pointColl.GetCeilingHeight() != NO_HEIGHT &&
			pointColl.GetFloorHeight() != NO_HEIGHT)
		{
			y = (pointColl.GetFloorHeight() + pointColl.GetCeilingHeight()) / 2;
		}
		else if ((y + buffer) > pointColl.GetFloorHeight() &&
			pointColl.GetCeilingHeight() < pointColl.GetFloorHeight() &&
			pointColl.GetCeilingHeight() != NO_HEIGHT &&
			pointColl.GetFloorHeight() != NO_HEIGHT)
		{
			y = pointColl.GetFloorHeight() - buffer;
		}
		else if ((y - buffer) < pointColl.GetCeilingHeight() &&
			pointColl.GetCeilingHeight() < pointColl.GetFloorHeight() &&
			pointColl.GetCeilingHeight() != NO_HEIGHT &&
			pointColl.GetFloorHeight() != NO_HEIGHT)
		{
			y = pointColl.GetCeilingHeight() + buffer;
		}
	}

	pointColl = GetPointCollision(Vector3i(x, y, z), ideal->RoomNumber);
	if (y > pointColl.GetFloorHeight() ||
		y < pointColl.GetCeilingHeight() ||
		pointColl.GetFloorHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() >= pointColl.GetFloorHeight())
	{
		return true;
	}

	ideal->RoomNumber = pointColl.GetRoomNumber();
	ideal->x = x;
	ideal->y = y;
	ideal->z = z;

	return false;
}

void FixedCamera(ItemInfo* item)
{
	// Fixed cameras before TR3 had optional "movement" effect. 
	// Later for some reason it was forced to always be 1, and actual speed value
	// from camera trigger was ignored. In TEN, we move speed value out of legacy
	// floordata trigger to camera itself and make use of it again. Still, by default,
	// value is 1 for UseForcedFixedCamera hack.

	int moveSpeed = 1;

	GameVector origin, target;
	if (UseForcedFixedCamera)
		origin = ForcedFixedCamera;
	else
	{
		auto* camera = &g_Level.Cameras[Camera.number];

		origin = GameVector(camera->Position, camera->RoomNumber);

		// Multiply original speed by 8 to comply with original bitshifted speed from TR1-2.
		moveSpeed = camera->Speed * 8 + 1;
	}

	Camera.fixedCamera = true;

	MoveCamera(&origin, moveSpeed);

	if (Camera.timer > 0)
	{
		if (!--Camera.timer)
			Camera.timer = NO_VALUE;
	}
}

void BounceCamera(ItemInfo* item, short bounce, short maxDistance)
{
	float distance = Vector3i::Distance(item->Pose.Position, Camera.pos.ToVector3i());
	if (distance < maxDistance)
	{
		if (maxDistance == NO_VALUE)
			Camera.bounce = bounce;
		else
			Camera.bounce = -(bounce * (maxDistance - distance) / maxDistance);
	}
	else if (maxDistance == NO_VALUE)
		Camera.bounce = bounce;
}

void BinocularCamera(ItemInfo* item)
{
	auto& player = GetLaraInfo(*item);

	AlterFOV(7 * (ANGLE(11.5f) - player.Control.Look.OpticRange), false);

	int x = item->Pose.Position.x;
	int y = item->Pose.Position.y + GameBoundingBox(item).Y1;
	int z = item->Pose.Position.z;

	auto pointColl = GetPointCollision(Vector3i(x, y, z), item->RoomNumber);

	Camera.pos.x = x;
	Camera.pos.y = y;
	Camera.pos.z = z;
	Camera.pos.RoomNumber = pointColl.GetRoomNumber();

	float l = BLOCK(20.25f) * phd_cos(player.Control.Look.Orientation.x);
	float tx = x + l * phd_sin(item->Pose.Orientation.y + player.Control.Look.Orientation.y);
	float ty = y - BLOCK(20.25f) * phd_sin(player.Control.Look.Orientation.x);
	float tz = z + l * phd_cos(item->Pose.Orientation.y + player.Control.Look.Orientation.y);

	if (Camera.oldType == CameraType::Fixed)
	{
		Camera.target.x = tx;
		Camera.target.y = ty;
		Camera.target.z = tz;
		Camera.target.RoomNumber = item->RoomNumber;
	}
	else
	{
		Camera.target.x += (tx - Camera.target.x) / 4;
		Camera.target.y += (ty - Camera.target.y) / 4;
		Camera.target.z += (tz - Camera.target.z) / 4;
		Camera.target.RoomNumber = item->RoomNumber;
	}

	if (Camera.type == Camera.oldType)
		CalculateBounce(true);

	Camera.target.RoomNumber = GetPointCollision(Camera.pos.ToVector3i(), Camera.target.RoomNumber).GetRoomNumber();
	LookAt(&Camera, GetCurrentRoll());
	UpdateMikePos(*item);
	Camera.oldType = Camera.type;
}

void ConfirmCameraTargetPos()
{
	auto pos = Vector3i(
		LaraItem->Pose.Position.x,
		LaraItem->Pose.Position.y - (LaraCollision.Setup.Height / 2),
		LaraItem->Pose.Position.z);

	if (Camera.laraNode != NO_VALUE)
	{
		Camera.target.x = pos.x;
		Camera.target.y = pos.y;
		Camera.target.z = pos.z;
	}
	else
	{
		Camera.target.x = LaraItem->Pose.Position.x;
		Camera.target.y = (Camera.target.y + pos.y) / 2;
		Camera.target.z = LaraItem->Pose.Position.z;
	}

	int y = Camera.target.y;
	auto pointColl = GetPointCollision(Vector3i(Camera.target.x, y, Camera.target.z), Camera.target.RoomNumber);
	if (y < pointColl.GetCeilingHeight() ||
		pointColl.GetFloorHeight() < y ||
		pointColl.GetFloorHeight() <= pointColl.GetCeilingHeight() ||
		pointColl.GetFloorHeight() == NO_HEIGHT ||
		pointColl.GetCeilingHeight() == NO_HEIGHT)
	{
		Camera.target.x = pos.x;
		Camera.target.y = pos.y;
		Camera.target.z = pos.z;
	}
}

// HACK: Temporary fix for camera bouncing on slopes during player death.
static bool CalculateDeathCamera(const ItemInfo& item)
{
	// If player is alive, it's not a death camera.
	if (item.HitPoints > 0)
		return false;

	// If player is in a special death animation (from EXTRA_ANIMS slot) triggered by enemies.
	if (item.Animation.AnimObjectID == ID_LARA_EXTRA_ANIMS)
		return true;

	// Special death animations.
	if (item.Animation.AnimNumber == LA_SPIKE_DEATH ||
		item.Animation.AnimNumber == LA_TRAIN_OVERBOARD_DEATH)
	{
		return true;
	}

	return false;
}

void CalculateCamera(const CollisionInfo& coll)
{
	if (ItemCameraOn)
		return;

	if (!HandlePlayerOptics(*LaraItem))
	{
		Camera.pos = LastPosition;
		Camera.target = LastTarget;
	}

	if (Lara.Control.Look.IsUsingBinoculars)
	{
		BinocularCamera(LaraItem);
		return;
	}
	else
	{
		LastPosition = Camera.pos;
	}

	if (UseForcedFixedCamera)
	{
		Camera.type = CameraType::Fixed;
		if (Camera.oldType != CameraType::Fixed)
			Camera.speed = 1;
	}

	// Camera is in a water room, play water sound effect.
	if (TestEnvironment(ENV_FLAG_WATER, Camera.pos.RoomNumber))
	{
		SoundEffect(SFX_TR4_UNDERWATER, nullptr, SoundEnvironment::Always);
		if (Camera.underwater == false)
			Camera.underwater = true;
	}
	else
	{
		if (Camera.underwater == true)
			Camera.underwater = false;
	}

	ItemInfo* item = nullptr;
	bool isFixedCamera = false;
	if (Camera.item != nullptr &&
		(Camera.type == CameraType::Fixed || Camera.type == CameraType::Heavy))
	{
		item = Camera.item;
		isFixedCamera = true;
	}
	else
	{
		item = LaraItem;
		isFixedCamera = false;
	}

	auto bounds = GameBoundingBox(item);

	int x;
	int y = item->Pose.Position.y + bounds.Y2 + (3 * (bounds.Y1 - bounds.Y2) / 4);
	int z;

	// Releasing the Look key while a forced look target is active permanently dismisses it. Return to the
	// normal chase camera, but keep the combat camera if a weapon is drawn so aiming isn't dropped for a frame.
	if (Camera.item != nullptr && !isFixedCamera && IsReleased(In::Look))
	{
		Camera.item->LookedAt = true;
		Camera.item = nullptr;

		bool isCombatAim = (Lara.Control.HandStatus == HandStatus::WeaponReady || Lara.Control.HandStatus == HandStatus::WeaponDraw);
		Camera.type = isCombatAim ? CameraType::Combat : CameraType::Chase;
		Lara.Control.Look.Orientation = EulerAngles::Identity;
	}

	if (Camera.item)
	{
		if (!isFixedCamera)
		{
			auto deltaPos = Camera.item->Pose.Position - item->Pose.Position;
			int horizontalDistance = (int)sqrt((double)SQUARE(deltaPos.x) + (double)SQUARE(deltaPos.z));

			// Use the camera target's own vertical center as the reference height rather than the player bounds,
			// and project onto the horizontal plane so nearby but elevated targets still yield a steep enough required pitch.
			const auto& targetBounds = GameBoundingBox(Camera.item);

			// Full pitch/heading required to centre the target on the view axis.
			auto fullOrient = EulerAngles(
				phd_atan(horizontalDistance, y - (targetBounds.Y1 + targetBounds.Y2) / 2 - Camera.item->Pose.Position.y),
				phd_atan(deltaPos.z, deltaPos.x) - item->Pose.Orientation.y,
				0);

			// Split the required angle in half across the head and torso bones.
			auto lookOrient = fullOrient / 2;

			// Gate on the full angle actually applied to the camera aim so it can never swing past the hard look constraint.
			if (fullOrient.y > LOOKCAM_ORIENT_CONSTRAINT.first.y && fullOrient.y < LOOKCAM_ORIENT_CONSTRAINT.second.y &&
				fullOrient.x > LOOKCAM_ORIENT_CONSTRAINT.first.x && fullOrient.x < LOOKCAM_ORIENT_CONSTRAINT.second.x)
			{
				// Head turns the full way toward the target.
				short angleDelta = lookOrient.y - Lara.ExtraHeadRot.y;
				if (angleDelta > ANGLE(4.0f))
				{
					Lara.ExtraHeadRot.y += ANGLE(4.0f);
				}
				else if (angleDelta < ANGLE(-4.0f))
				{
					Lara.ExtraHeadRot.y -= ANGLE(4.0f);
				}
				else
				{
					Lara.ExtraHeadRot.y += angleDelta;
				}

				// Torso mirrors the head so both bones contribute equally toward the target.
				Lara.ExtraTorsoRot.y = Lara.ExtraHeadRot.y;

				// Head pitches the full way toward the target.
				angleDelta = lookOrient.x - Lara.ExtraHeadRot.x;
				if (angleDelta > ANGLE(4.0f))
				{
					Lara.ExtraHeadRot.x += ANGLE(4.0f);
				}
				else if (angleDelta < ANGLE(-4.0f))
				{
					Lara.ExtraHeadRot.x -= ANGLE(4.0f);
				}
				else
				{
					Lara.ExtraHeadRot.x += angleDelta;
				}

				Lara.ExtraTorsoRot.x = Lara.ExtraHeadRot.x;

				// Aim the camera at the full angle so the target lands on the screen centre.
				Lara.Control.Look.Orientation = fullOrient;
				Camera.type = CameraType::Look;
				Camera.item->LookedAt = true;
			}
		}
	}

	if (Camera.type == CameraType::Look ||
		Camera.type == CameraType::Combat)
	{
		if (Camera.type == CameraType::Combat)
		{
			LastTarget.x = Camera.target.x;
			LastTarget.y = Camera.target.y;
			LastTarget.z = Camera.target.z;
			LastTarget.RoomNumber = Camera.target.RoomNumber;

			y -= CLICK(1);
		}

		Camera.target.RoomNumber = item->RoomNumber;

		if (Camera.fixedCamera || Lara.Control.Look.IsUsingBinoculars)
		{
			Camera.target.y = y;
			Camera.speed = 1;
		}
		else
		{
			Camera.target.y += (y - Camera.target.y) / 4;
			Camera.speed = (Camera.type != CameraType::Look) ? 8 : 4;
		}

		Camera.fixedCamera = false;
		if (Camera.type == CameraType::Look)
		{
			LookCamera(*item, coll);
		}
		else
		{
			CombatCamera(item);
		}
	}
	else
	{
		LastTarget.x = Camera.target.x;
		LastTarget.y = Camera.target.y;
		LastTarget.z = Camera.target.z;
		LastTarget.RoomNumber = Camera.target.RoomNumber;

		Camera.target.RoomNumber = item->RoomNumber;
		Camera.target.y = y;

		x = item->Pose.Position.x;
		z = item->Pose.Position.z;

		if (Camera.flags == CF_FOLLOW_CENTER)	//Troye Aug. 7th 2022
		{
			auto shift = (bounds.Z1 + bounds.Z2) / 2;
			x += shift * phd_sin(item->Pose.Orientation.y);
			z += shift * phd_cos(item->Pose.Orientation.y);
		}

		Camera.target.x = x;
		Camera.target.z = z;

		// CF_FOLLOW_CENTER sets target on the item, ConfirmCameraTargetPos overrides this target, 
		// hence the flag check. Troye Aug. 7th 2022
		
		if (item->IsLara() && Camera.flags != CF_FOLLOW_CENTER)
			ConfirmCameraTargetPos();

		if (isFixedCamera == Camera.fixedCamera)
		{
			Camera.fixedCamera = false;

			if (Camera.speed != 1 && Camera.oldType != CameraType::Look &&
				!Lara.Control.Look.IsUsingBinoculars)
			{
				if (TargetSnaps <= 8)
				{
					x = LastTarget.x + ((x - LastTarget.x) / 4);
					y = LastTarget.y + ((y - LastTarget.y) / 4);
					z = LastTarget.z + ((z - LastTarget.z) / 4);

					Camera.target.x = x;
					Camera.target.y = y;
					Camera.target.z = z;
				}
				else
				{
					TargetSnaps = 0;
				}
			}
		}
		else
		{
			Camera.fixedCamera = true;
			Camera.speed = 1;
		}

		Camera.target.RoomNumber = GetPointCollision(Vector3i(x, y, z), Camera.target.RoomNumber).GetRoomNumber();

		if (abs(LastTarget.x - Camera.target.x) < 4 &&
			abs(LastTarget.y - Camera.target.y) < 4 &&
			abs(LastTarget.z - Camera.target.z) < 4)
		{
			Camera.target.x = LastTarget.x;
			Camera.target.y = LastTarget.y;
			Camera.target.z = LastTarget.z;
		}

		if (Camera.type != CameraType::Chase && Camera.flags != CF_CHASE_OBJECT)
		{
			FixedCamera(item);
		}
		else
		{
			ChaseCamera(item);
		}
	}

	Camera.fixedCamera = isFixedCamera;
	Camera.last = Camera.number;
	Camera.DisableInterpolation = (Camera.DisableInterpolation || Camera.lastType != Camera.type);
	Camera.lastType = Camera.type;

	if (CalculateDeathCamera(*LaraItem))
		return;

	if (Camera.type != CameraType::Heavy || Camera.timer == NO_VALUE)
	{
		Camera.type = CameraType::Chase;
		Camera.speed = 10;
		Camera.number = NO_VALUE;
		Camera.lastItem = Camera.item;
		Camera.item = nullptr;
		Camera.targetElevation = 0;
		Camera.targetAngle = 0;
		Camera.targetDistance = BLOCK(1.5f);
		Camera.flags = 0;
		Camera.laraNode = NO_VALUE;
	}
}

bool TestBoundsCollideCamera(const GameBoundingBox& bounds, const Pose& pose, short radius)
{
	auto camSphere = BoundingSphere(Camera.pos.ToVector3(), radius);
	auto boundsSphere = BoundingSphere(pose.Position.ToVector3(), bounds.GetExtents().Length());

	if (!camSphere.Intersects(boundsSphere))
		return false;

	return camSphere.Intersects(bounds.ToBoundingOrientedBox(pose));
}

bool TestLockedCamera()
{
	// Check if break condition is met.
	if (Camera.type != CameraType::Look && Camera.type != CameraType::Combat)
		return true;

	// Check if there's an active fixed camera.
	if (Camera.number == NO_VALUE)
		return true;

	// Check if locked bit is set for a given fixed camera.
	if (!(g_Level.Cameras[Camera.number].Flags & (int)LevelCameraFlags::Locked))
		return false;

	return true;
}

float GetParticleDistanceFade(const Vector3i& pos)
{
	float dist = Vector3::Distance(Camera.pos.ToVector3(), pos.ToVector3());
	if (dist <= PARTICLE_FADE_THRESHOLD)
		return 1.0f;

	return std::clamp(1.0f - ((dist - PARTICLE_FADE_THRESHOLD) / COLL_CHECK_THRESHOLD), 0.0f, 1.0f);
}

void ItemPushCamera(GameBoundingBox* bounds, Pose* pos, short radius)
{
	int dx = Camera.pos.x - pos->Position.x;
	int dz = Camera.pos.z - pos->Position.z;
	auto sinY = phd_sin(pos->Orientation.y);
	auto cosY = phd_cos(pos->Orientation.y);
	auto x = (dx * cosY) - (dz * sinY);
	auto z = (dx * sinY) + (dz * cosY);

	int xMin = bounds->X1 - radius;
	int xMax = bounds->X2 + radius;
	int zMin = bounds->Z1 - radius;
	int zMax = bounds->Z2 + radius;

	if (x <= xMin || x >= xMax || z <= zMin || z >= zMax)
		return;

	auto left = x - xMin;
	auto right = xMax - x;
	auto top = zMax - z;
	auto bottom = z - zMin;

	// Left is closest.
	if (left <= right && left <= top && left <= bottom)
		x -= left;
	// Right is closest.
	else if (right <= left && right <= top && right <= bottom)
		x += right;
	// Top is closest.
	else if (top <= left && top <= right && top <= bottom)
		z += top;
	// Bottom is closest.
	else
		z -= bottom;

	Camera.pos.x = pos->Position.x + ((x * cosY) + (z * sinY));
	Camera.pos.z = pos->Position.z + ((z * cosY) - (x * sinY));

	auto pointColl = GetPointCollision(Camera.pos.ToVector3i(), Camera.pos.RoomNumber);
	if (pointColl.GetFloorHeight() == NO_HEIGHT || Camera.pos.y > pointColl.GetFloorHeight() || Camera.pos.y < pointColl.GetCeilingHeight())
		Camera.pos = GameVector(LastPosition.ToVector3i(), pointColl.GetRoomNumber());
}

bool CheckItemCollideCamera(ItemInfo* item)
{
	bool isCloseEnough = Vector3i::Distance(item->Pose.Position, Camera.pos.ToVector3i()) <= COLL_CHECK_THRESHOLD;

	if (!isCloseEnough || !item->Collidable || item->Status == ITEM_INVISIBLE || item->IsLara() || Objects[item->ObjectNumber].Hidden)
		return false;

	// TODO: Find a better way to define objects which are collidable with camera.
	auto* object = &Objects[item->ObjectNumber];
	if (object->intelligent || object->isPickup || object->isPuzzleHole || object->collision == nullptr)
		return false;

	// Check extents; if any 2 bounds are smaller than threshold, discard.
	auto extents = GameBoundingBox(item).ToBoundingOrientedBox(item->Pose).Extents;
	if ((abs(extents.x) < COLL_DISCARD_THRESHOLD && abs(extents.y) < COLL_DISCARD_THRESHOLD) ||
		(abs(extents.x) < COLL_DISCARD_THRESHOLD && abs(extents.z) < COLL_DISCARD_THRESHOLD) ||
		(abs(extents.y) < COLL_DISCARD_THRESHOLD && abs(extents.z) < COLL_DISCARD_THRESHOLD))
	{
		return false;
	}

	return true;
}

static std::vector<int> FillCollideableItemList()
{
	auto itemList = std::vector<int>{};
	auto& roomList = g_Level.Rooms[Camera.pos.RoomNumber].NeighborRoomNumbers;

	for (short i = 0; i < g_Level.NumItems; i++)
	{
		const auto& item = g_Level.Items[i];

		if (!TEN::Utils::Contains(roomList, (int)item.RoomNumber))
			continue;

		if (!g_Level.Rooms[item.RoomNumber].Active())
			continue;

		if (!CheckItemCollideCamera(&g_Level.Items[i]))
			continue;

		itemList.push_back(i);
	}

	return itemList;
}

bool CheckStaticCollideCamera(StaticMesh* mesh)
{
	bool isCloseEnough = Vector3i::Distance(mesh->Pose.Position, Camera.pos.ToVector3i()) <= COLL_CHECK_THRESHOLD;
	if (!isCloseEnough)
		return false;

	if (!(mesh->Flags & StaticMeshFlags::SM_VISIBLE))
		return false;

	const auto& bounds = GetBoundsAccurate(*mesh, false);
	auto extents = Vector3(
		abs(bounds.X1 - bounds.X2),
		abs(bounds.Y1 - bounds.Y2),
		abs(bounds.Z1 - bounds.Z2));

	// Check extents; if any two bounds are smaller than threshold, discard.
	if ((abs(extents.x) < COLL_DISCARD_THRESHOLD && abs(extents.y) < COLL_DISCARD_THRESHOLD) ||
		(abs(extents.x) < COLL_DISCARD_THRESHOLD && abs(extents.z) < COLL_DISCARD_THRESHOLD) ||
		(abs(extents.y) < COLL_DISCARD_THRESHOLD && abs(extents.z) < COLL_DISCARD_THRESHOLD))
	{
		return false;
	}

	return true;
}

std::vector<StaticMesh*> FillCollideableStaticsList()
{
	std::vector<StaticMesh*> staticList;
	auto& roomList = g_Level.Rooms[Camera.pos.RoomNumber].NeighborRoomNumbers;

	for (int i : roomList)
	{
		auto* room = &g_Level.Rooms[i];

		if (!room->Active())
			continue;

		for (short j = 0; j < room->mesh.size(); j++)
		{
			if (!CheckStaticCollideCamera(&room->mesh[j]))
				continue;

			staticList.push_back(&room->mesh[j]);
		}
	}

	return staticList;
}

void ItemsCollideCamera()
{
	if (!g_GameFlow->GetSettings()->Camera.ObjectCollision)
		return;

	constexpr auto RADIUS = CLICK(0.5f);

	auto itemList = FillCollideableItemList();

	// Collide with items in the items list.
	for (int i = 0; i < itemList.size(); i++)
	{
		auto* item = &g_Level.Items[itemList[i]];
		if (!item)
			return;

		// Break off if camera is stuck behind an object and the player runs off.
		auto distance = Vector3i::Distance(item->Pose.Position, LaraItem->Pose.Position);
		if (distance > COLL_CANCEL_THRESHOLD)
			continue;

		auto bounds = GameBoundingBox(item);
		if (TestBoundsCollideCamera(bounds, item->Pose, CAMERA_RADIUS))
			ItemPushCamera(&bounds, &item->Pose, RADIUS);

		if (DebugMode)
		{
			DrawDebugBox(
				bounds.ToBoundingOrientedBox(item->Pose),
				Vector4(1.0f, 0.0f, 0.0f, 1.0f), RendererDebugPage::CollisionStats);
		}
	}

	// Done.
	itemList.clear();

	// Collide with static meshes.
	auto staticList = FillCollideableStaticsList();
	for (auto* mesh : staticList)
	{
		if (!mesh)
			return;

		auto distance = Vector3i::Distance(mesh->Pose.Position, LaraItem->Pose.Position);
		if (distance > COLL_CANCEL_THRESHOLD)
			continue;

		auto bounds = GetBoundsAccurate(*mesh, false);
		if (TestBoundsCollideCamera(bounds, mesh->Pose, CAMERA_RADIUS))
			ItemPushCamera(&bounds, &mesh->Pose, RADIUS);

		if (DebugMode)
		{
			DrawDebugBox(
				bounds.ToBoundingOrientedBox(mesh->Pose),
				Vector4(1.0f, 0.0f, 0.0f, 1.0f), RendererDebugPage::CollisionStats);
		}
	}

	// Done.
	staticList.clear();
}

void PrepareCamera()
{
	if (TrackCameraInit)
	{
		UseSpotCam = false;
		AlterFOV(LastFOV);
		AlterRoll(0);
		g_Renderer.RestoreDOF();
	}
}

void UpdateCamera()
{
	// HACK: Disable interpolation when switching to/from flyby camera.
	// When camera structs are converted to a class, this should go to getter/setter. -- Lwmte, 29.10.2024
	if (UseSpotCam != SpotcamSwitched)
	{
		Camera.DisableInterpolation = true;
		SpotcamSwitched = UseSpotCam;
	}

	if (UseSpotCam)
	{
		// Draw flyby cameras.
		CalculateSpotCam();
	}
	else
	{
		// Do the standard camera.
		TrackCameraInit = false;
		CalculateCamera(LaraCollision);
	}

	// Remastered controls: updates the camera frame the stick is read in, also during flybys. -- divezzi, 10.10.26
	if (LaraItem != nullptr)
		ModernControls::UpdatePlayerRefCameraOrient(*LaraItem);

	// Update cameras matrices there, after having done all the possible camera logic.
	g_Renderer.UpdateCameraMatrices(&Camera, BLOCK(g_GameFlow->GetLevel(CurrentLevel)->GetFarView()));
}

void UpdateMikePos(const ItemInfo& item)
{
	if (Camera.mikeAtLara)
	{
		Camera.mikePos = item.Pose.Position;
		Camera.actualAngle = item.Pose.Orientation.y;

		if (item.IsLara())
		{
			const auto& player = GetLaraInfo(item);
			Camera.actualAngle += player.ExtraHeadRot.y + player.ExtraTorsoRot.y;
		}
	}
	else
	{
		int phdPerspective = g_Configuration.ScreenWidth / 2 * phd_cos(CurrentFOV / 2) / phd_sin(CurrentFOV / 2);

		Camera.actualAngle = phd_atan(Camera.target.z - Camera.pos.z, Camera.target.x - Camera.pos.x);
		Camera.mikePos.x = Camera.pos.x + phdPerspective * phd_sin(Camera.actualAngle);
		Camera.mikePos.z = Camera.pos.z + phdPerspective * phd_cos(Camera.actualAngle);
		Camera.mikePos.y = Camera.pos.y;
	}
}

void RumbleScreen()
{
	if (!(GlobalCounter & 0x1FF))
		// SFX Enum Changed from TR5 and pitch shift removed. User can set this in their sound XML. Stranger1992 31st August 2024
		SoundEffect(SFX_TR4_ENVIORONMENT_RUMBLE, nullptr, SoundEnvironment::Land);

	if (RumbleTimer >= 0)
		RumbleTimer++;

	if (RumbleTimer > 450)
	{
		if (!(GetRandomControl() & 0x1FF))
		{
			RumbleCounter = 0;
			RumbleTimer = -32 - (GetRandomControl() & 0x1F);
			return;
		}
	}

	if (RumbleTimer < 0)
	{
		if (RumbleCounter >= abs(RumbleTimer))
		{
			Camera.bounce = -(GetRandomControl() % abs(RumbleTimer));
			RumbleTimer++;
		}
		else
		{
			RumbleCounter++;
			Camera.bounce = -(GetRandomControl() % RumbleCounter);
		}
	}
}

void SetScreenFadeOut(float speed, bool force)
{
	if (ScreenFading && !force)
		return;

	ScreenFading = true;
	ScreenFadeStart = 1.0f;
	ScreenFadeEnd = 0;
	ScreenFadeSpeed = speed;
	ScreenFadeCurrent = ScreenFadeStart;
}

void SetScreenFadeIn(float speed, bool force)
{
	if (ScreenFading && !force)
		return;

	ScreenFading = true;
	ScreenFadeStart = 0;
	ScreenFadeEnd = 1.0f;
	ScreenFadeSpeed = speed;
	ScreenFadeCurrent = ScreenFadeStart;
}

void SetCinematicBars(float height, float speed)
{
	CinematicBarsSpeed = std::abs(CinematicBarsHeight - height) * (speed / (float)FPS);
	CinematicBarsDestinationHeight = height;
}

void ClearCinematicBars()
{
	CinematicBarsHeight = 0;
	CinematicBarsDestinationHeight = 0;
	CinematicBarsSpeed = 0;
}

void UpdateFadeScreenAndCinematicBars()
{
	constexpr float EASEOUT_DISTANCE = 0.05f;

	float delta = CinematicBarsDestinationHeight - CinematicBarsHeight;
	float absDelta = std::abs(delta);

	if (absDelta > EPSILON)
	{
		float step = CinematicBarsSpeed;

		if (absDelta < EASEOUT_DISTANCE)
			step *= absDelta / EASEOUT_DISTANCE;

		// keep direction
		step = (delta > 0.0f ? step : -step);

		CinematicBarsHeight += step;

		// final clamp (prevents overshoot)
		if ((delta > 0.0f && CinematicBarsHeight > CinematicBarsDestinationHeight) ||
			(delta < 0.0f && CinematicBarsHeight < CinematicBarsDestinationHeight))
		{
			CinematicBarsHeight = CinematicBarsDestinationHeight;
		}
	}

	int prevScreenFadeCurrent = ScreenFadeCurrent;

	if (ScreenFadeEnd != 0 && ScreenFadeEnd >= ScreenFadeCurrent)
	{
		ScreenFadeCurrent += ScreenFadeSpeed;
		if (ScreenFadeCurrent > ScreenFadeEnd)
		{
			ScreenFadeCurrent = ScreenFadeEnd;
			if (prevScreenFadeCurrent >= ScreenFadeCurrent)
			{
				ScreenFadedOut = true;
				ScreenFading = false;
			}

		}
	}
	else if (ScreenFadeEnd < ScreenFadeCurrent)
	{
		ScreenFadeCurrent -= ScreenFadeSpeed;
		if (ScreenFadeCurrent < ScreenFadeEnd)
		{
			ScreenFadeCurrent = ScreenFadeEnd;
			ScreenFading = false;
		}
	}
}
