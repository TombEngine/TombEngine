#pragma once

#include "Game/Animation/Animation.h"
#include "Game/itemdata/itemdata.h"
#include "Game/Parenting/ParentingInfo.h"
#include "Math/Math.h"
#include "Objects/game_object_ids.h"
#include "Renderer/RendererEnums.h"
#include "Scripting/Internal/TEN/Logic/CallbackPoint.h"
#include "Scripting/Internal/TEN/Properties/PropertyMap.h"
#include "Specific/Structures/newtypes.h"
#include "Specific/Structures/BitField.h"

using namespace TEN::Animation;
using namespace TEN::Scripting::Properties;
using namespace TEN::Math;
using namespace TEN::Scripting;
using namespace TEN::Utils;
using MoveableCallbackData = std::array<std::string, (int)EntityCallbackPoint::Count>;

constexpr float VERTICAL_VELOCITY_GRAVITY_THRESHOLD = CLICK(0.5f);

constexpr int MAX_SPAWNED_ITEM_COUNT = 1024;
constexpr int ITEM_FLAG_COUNT        = 8;

constexpr int NOT_TARGETABLE = SHRT_MIN / 2;

constexpr unsigned int ALL_JOINT_BITS = UINT_MAX;
constexpr unsigned int NO_JOINT_BITS  = 0u;

enum class EffectType
{
	None,
	Fire,
	Sparks,
	Smoke,
	ElectricIgnite,
	RedIgnite,
	Custom
};

enum ItemStatus
{
	ITEM_NOT_ACTIVE	 = 0,
	ITEM_ACTIVE		 = 1,
	ITEM_DEACTIVATED = 2,
	ITEM_INVISIBLE	 = 3
};

enum ItemFlags
{
	IFLAG_TRIGGERED		  = 1 << 5,
	IFLAG_SWITCH_ONESHOT  = 1 << 6,
	IFLAG_CLEAR_BODY	  = 1 << 7,
	IFLAG_INVISIBLE		  = 1 << 8,
	IFLAG_ACTIVATION_MASK = 0x1F << 9, // Bits 9-13 (IFLAG_CODEBITS)
	IFLAG_REVERSE		  = 1 << 14,
	IFLAG_KILLED		  = 1 << 15
};

enum AIObjectType
{
	NO_AI	  = 0,
	GUARD	  = 1 << 0,
	AMBUSH	  = 1 << 1,
	PATROL1	  = 1 << 2,
	MODIFY	  = 1 << 3,
	FOLLOW	  = 1 << 4,
	PATROL2	  = 1 << 5,
	ALL_AIOBJ = GUARD | AMBUSH | PATROL1 | MODIFY | FOLLOW | PATROL2
};

enum class OffsetBlendMode
{
	Linear,
	Smooth
};

struct OffsetBlendData
{
	OffsetBlendMode Mode = OffsetBlendMode::Smooth;
	bool			IsActive = false;
	int				TimeActive = 0; // Time in game frames.
	int				TimeDelay = 0; // Time in game frames.

	Vector3		PosOffset = Vector3::Zero;
	EulerAngles OrientOffset = EulerAngles::Identity;
	float		Alpha = 0.0f; // Smooth interpolation amount.
	float		Vel = 0.0f;   // Linear position step per frame.
	short		TurnRate = 0; // Linear rotation step per frame.

	void SetLinear(const Vector3& posOffset, const EulerAngles& orientOffset, float vel, short turnRate, float delayInSec = 0.0f);
	void SetSmooth(const Vector3& posOffset, const EulerAngles& orientOffset, float alpha, float delayInSec = 0.0f);
	void Clear();

	void DrawDebug() const;
};

struct MoveableAnimBlendData
{
	int          FrameNumber = 0;
	int          FrameCount  = 0;
	BezierCurve2 Curve       = {};

	Vector3                                Velocity         = Vector3::Zero;
	Vector3                                RootPosition     = Vector3::Zero;
	std::array<Quaternion, BONE_COUNT_MAX> BoneOrientations = {};

	float GetAlpha() const;

	bool IsEnabled() const;
};

struct MoveableAnimData
{
	GAME_OBJECT_ID AnimObjectID  = GAME_OBJECT_ID::ID_NO_OBJECT;
	int            AnimNumber    = 0;
	int            FrameNumber   = 0;
	int            ActiveState   = 0;
	int            TargetState   = 0;
	int            RequiredState = NO_VALUE;

	// TODO: Have 3 velocity members:
	// ControlVelocity:		 relative velocity derived from animation.
	// ExtraControlVelocity: relative velocity set by code (used to control swimming, falling).
	// ExternalVelocity:	 absolute velocity set by environment (slippery ice, offset blending).
	Vector3 Velocity   = Vector3::Zero; // CONVENTION: +X = Right, +Y = Down, +Z = Forward.
	bool    IsAirborne = false;

	MoveableAnimBlendData Blend = {};
};

struct MoveableModelData
{
	int BaseMesh      = 0;
	int SkinObjectID  = NO_VALUE;
	int SkinSwapIndex = NO_VALUE;

	std::vector<int>		 MeshIndex = {};
	std::vector<BoneMutator> Mutators = {};

	Vector4 Color = Vector4::Zero;

	int GetSkinGlobalIndex() const;
};

struct MoveableEffectData
{
	EffectType Type					= EffectType::None;
	Vector3	   LightColor			= Vector3::Zero;
	Vector3	   PrimaryEffectColor	= Vector3::Zero;
	Vector3	   SecondaryEffectColor = Vector3::Zero;
	int		   Count				= NO_VALUE;
};

struct ItemInfo
{
	std::string	   Name         = {};
	int            Index        = 0;			// ID
	GAME_OBJECT_ID ObjectNumber = ID_NO_OBJECT; // SlotID

	ItemStatus Status = ITEM_NOT_ACTIVE;
	bool	   Active = false;

	ItemData             Data      = {};
	MoveableAnimData     Animation = {};
	MoveableModelData    Model     = {};
	MoveableEffectData   Effect    = {};
	MoveableCallbackData Callbacks = {};

	OffsetBlendData OffsetBlend = {};

	Pose       StartPose  = Pose::Zero;
	Pose       Pose       = Pose::Zero;
	RoomVector Location   = {}; // NOTE: Describes vertical position in room.
	short	   RoomNumber = 0; // TODO: Make int.
	int        Floor      = 0;

	int	 HitPoints            = 0;
	bool HitStatus            = false;
	bool LookedAt             = false;
	bool Collidable           = false;
	bool InDrawRoom           = false;
	bool DisableInterpolation = false;

	int BoxNumber = 0;
	int Timer     = 0;

	BitField TouchBits = BitField::Default; // TouchFlags
	BitField MeshBits  = BitField::Default; // MeshFlags

	std::array<short, ITEM_FLAG_COUNT> ItemFlags = {};
	unsigned short Flags        = 0; // ItemFlags enum
	short          TriggerFlags = 0;

	// TODO: Move to CreatureInfo?
	unsigned char AIBits      = 0; // AIObjectFlags enum.
	short         AfterDeath  = 0;
	short         CarriedItem = 0;

	ParentingInfo Parenting   = {};
	void HandleOffsetBlend();
	PropertyMap Properties = {};

	// Getters

	BoundingBox                 GetAabb() const;
	BoundingOrientedBox         GetObb() const;
	std::vector<BoundingSphere> GetSpheres() const;

	// OCB utilities

	bool TestOcb(short ocbFlags) const;
	void RemoveOcb(short ocbFlags);
	void ClearAllOcb();

	// ItemFlags utilities

	bool  TestFlags(int id, short flags) const;		// ItemFlags[id] & flags
	bool  TestFlagField(int id, short flags) const; // ItemFlags[id] == flags
	short GetFlagField(int id) const;				// ItemFlags[id]
	void  SetFlagField(int id, short flags);		// ItemFlags[id] = flags
	void  ClearFlags(int id, short flags);			// ItemFlags[id] &= ~flags

	// Model utilities

	bool TestMeshSwapFlags(unsigned int flags);
	bool TestMeshSwapFlags(const std::vector<unsigned int>& flags);
	void SetMeshSwapFlags(unsigned int flags, bool clear = false);
	void SetMeshSwapFlags(const std::vector<unsigned int>& flags, bool clear = false);
	void ResetModelToDefault();

	// Animation blending utilities

	void SetAnimBlend(int frameCount, const BezierCurve2& curve);
	void DisableAnimBlend();

	// Inquirers

	bool IsLara() const;
	bool IsCreature() const;
	bool IsBridge() const;
};

class ItemHandler
{
private:
	int _index = NO_VALUE;

public:
	ItemHandler() = default;
	ItemHandler& operator=(ItemInfo* ptr);

	ItemInfo* Get() const;

	operator ItemInfo* () const;
	ItemInfo* operator->() const;
	ItemInfo& operator*() const;
};

bool TestState(int refState, const std::vector<int>& stateList);
void ItemNewRoom(short itemNumber, short roomNumber);
bool IsItemInRoom(short itemNumber, short roomNumber);
void AddActiveItem(short itemNumber);
short CreateItem();
void RemoveAllItemsInRoom(short roomNumber, short objectNumber);
void RemoveActiveItem(short itemNumber, bool killed = true);
void RemoveDrawnItem(short itemNumber);
short CreateNewEffect(short roomNumber, GAME_OBJECT_ID objectID, const Pose& pose);
void InitializeItem(short itemNumber);
void InitializeItemArray(int totalItems);
void KillItem(short itemNumber);
bool UpdateItemRoom(short itemNumber);
void UpdateAllItems();
void UpdateItemParenting();
const std::string& GetObjectName(GAME_OBJECT_ID objectID);
std::vector<int> FindAllItems(GAME_OBJECT_ID objectID);
std::vector<int> FindCreatedItems(GAME_OBJECT_ID objectID);
ItemInfo* FindItem(GAME_OBJECT_ID objectID);
int FindItem(ItemInfo* item);
void DoDamage(ItemInfo* item, int damage, bool silent = false);
void DoItemHit(ItemInfo* target, int damage, bool isExplosive, bool allowBurn = true);
void DefaultItemHit(ItemInfo& target, ItemInfo& source, std::optional<GameVector> pos, int damage, bool isExplosive, int jointIndex);
short SpawnItem(const ItemInfo& item, GAME_OBJECT_ID objectID);

void SyncItemAnimation(ItemInfo& item0, const ItemInfo& item1);

void RemoveFromVector(std::vector<int>& vec, int value);
