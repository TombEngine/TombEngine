#include "framework.h"
#include "Specific/level.h"

#include <lz4.h>

#include "Game/Animation/Animation.h"
#include "Game/collision/Attractor.h"
#include "Game/control/box.h"
#include "Game/control/control.h"
#include "Game/control/volume.h"
#include "Game/control/lot.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_initialise.h"
#include "Game/misc.h"
#include "Game/pickup/pickup.h"
#include "Game/savegame.h"
#include "Game/Setup.h"
#include "Game/Sink.h"
#include "Game/spotcam.h"
#include "Objects/Generic/Doors/generic_doors.h"
#include "Physics/Physics.h"
#include "Renderer/Renderer.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Scripting/Include/Objects/ScriptInterfaceObjectsHandler.h"
#include "Scripting/Include/ScriptInterfaceGame.h"
#include "Scripting/Include/ScriptInterfaceLevel.h"
#include "Sound/sound.h"
#include "Specific/EngineMain.h"
#include "Specific/Input/Input.h"
#include "Specific/trutils.h"

using namespace TEN::Physics;
using TEN::Renderer::g_Renderer;

using namespace TEN::Collision::Attractor;
using namespace TEN::Entities::Doors;
using namespace TEN::Input;
using namespace TEN::SpotCam;
using namespace TEN::Utils;

constexpr auto DUMMY_LEVEL_NAME = "dummy.ten";

const std::vector<GAME_OBJECT_ID> BRIDGE_OBJECT_IDS =
{
	ID_EXPANDING_PLATFORM,

	ID_FALLING_BLOCK,
	ID_FALLING_BLOCK2,
	ID_CRUMBLING_FLOOR,
	ID_TRAPDOOR1,
	ID_TRAPDOOR2,
	ID_TRAPDOOR3,
	ID_FLOOR_TRAPDOOR1,
	ID_FLOOR_TRAPDOOR2,
	ID_CEILING_TRAPDOOR1,
	ID_CEILING_TRAPDOOR2,
	ID_SCALING_TRAPDOOR,

	ID_ONEBLOCK_PLATFORM,
	ID_TWOBLOCK_PLATFORM,
	ID_RAISING_BLOCK1,
	ID_RAISING_BLOCK2,
	ID_RAISING_BLOCK3,
	ID_RAISING_BLOCK4,

	ID_PUSHABLE_OBJECT_CLIMBABLE1,
	ID_PUSHABLE_OBJECT_CLIMBABLE2,
	ID_PUSHABLE_OBJECT_CLIMBABLE3,
	ID_PUSHABLE_OBJECT_CLIMBABLE4,
	ID_PUSHABLE_OBJECT_CLIMBABLE5,
	ID_PUSHABLE_OBJECT_CLIMBABLE6,
	ID_PUSHABLE_OBJECT_CLIMBABLE7,
	ID_PUSHABLE_OBJECT_CLIMBABLE8,
	ID_PUSHABLE_OBJECT_CLIMBABLE9,
	ID_PUSHABLE_OBJECT_CLIMBABLE10,

	ID_BRIDGE_FLAT,
	ID_BRIDGE_TILT1,
	ID_BRIDGE_TILT2,
	ID_BRIDGE_TILT3,
	ID_BRIDGE_TILT4,
	ID_BRIDGE_CUSTOM
};

LevelData g_Level;

std::vector<int> MoveablesIds;
std::vector<int> SpriteSequencesIds;

char* DataPtr;
char* CurrentDataPtr;

bool FirstLevel = true;
int SystemNameHash = 0;
int LastLevelHash  = 0;

std::filesystem::file_time_type LastLevelTimestamp;
std::string LastLevelFilePath;

unsigned char ReadUInt8()
{
	unsigned char value = *(unsigned char*)CurrentDataPtr;
	CurrentDataPtr += 1;
	return value;
}

short ReadInt16()
{
	short value = *(short*)CurrentDataPtr;
	CurrentDataPtr += 2;
	return value;
}

unsigned short ReadUInt16()
{
	unsigned short value = *(unsigned short*)CurrentDataPtr;
	CurrentDataPtr += 2;
	return value;
}

int ReadInt32()
{
	int value = *(int*)CurrentDataPtr;
	CurrentDataPtr += 4;
	return value;
}

float ReadFloat()
{
	float value = *(float*)CurrentDataPtr;
	CurrentDataPtr += 4;
	return value;
}

Vector2 ReadVector2()
{
	Vector2 value;
	value.x = ReadFloat();
	value.y = ReadFloat();
	return value;
}

Vector3 ReadVector3()
{
	Vector3 value;
	value.x = ReadFloat();
	value.y = ReadFloat();
	value.z = ReadFloat();
	return value;
}

Vector4 ReadVector4()
{
	Vector4 value;
	value.x = ReadFloat();
	value.y = ReadFloat();
	value.z = ReadFloat();
	value.w = ReadFloat();
	return value;
}

bool ReadBool()
{
	return bool(ReadUInt8());
}

int ReadCount(int maxValue = SQUARE(1024))
{
	int count = ReadInt32();

	if (count < 0 || count > maxValue)
		throw std::runtime_error("Level data block has incorrect size. Level version is probably outdated.");

	return count;
}

void ReadBytes(void* dest, int count)
{
	memcpy(dest, CurrentDataPtr, count);
	CurrentDataPtr += count;
}

long long ReadLEB128(bool sign)
{
	long long result = 0;
	int currentShift = 0;

	unsigned char currentByte;
	do
	{
		currentByte = ReadUInt8();

		result |= (long long)(currentByte & 0x7F) << currentShift;
		currentShift += 7;
	} while ((currentByte & 0x80) != 0);

	if (sign) // Sign extend
	{
		int shift = 64 - currentShift;
		if (shift > 0)
			result = (long long)(result << shift) >> shift;
	}

	return result;
}

std::string ReadString()
{
	auto byteCount = ReadLEB128(false);

	if (byteCount <= 0)
	{
		return std::string();
	}
	else
	{
		auto newPtr = CurrentDataPtr + byteCount;
		auto result = std::string(CurrentDataPtr, newPtr);
		CurrentDataPtr = newPtr;
		return result;
	}
}

void LoadItems()
{
	g_Level.NumItems = ReadCount();
	TENLog("Moveables: " + std::to_string(g_Level.NumItems), LogLevel::Info);

	if (g_Level.NumItems == 0)
		return;

	InitializeItemArray(g_Level.NumItems + MAX_SPAWNED_ITEM_COUNT);

	for (int i = 0; i < g_Level.NumItems; i++)
	{
		auto* item = &g_Level.Items[i];

		item->Data = ItemData{};
		item->ObjectNumber = from_underlying(ReadInt16());
		item->RoomNumber = ReadInt16();
		item->Pose.Position.x = ReadInt32();
		item->Pose.Position.y = ReadInt32();
		item->Pose.Position.z = ReadInt32();
		item->Pose.Orientation.y = ReadInt16();
		item->Pose.Orientation.x = ReadInt16();
		item->Pose.Orientation.z = ReadInt16();
		item->Model.Color = ReadVector4();
		item->TriggerFlags = ReadInt16();
		item->Flags = ReadInt16();
		item->Name = ReadString();
			
		g_GameScriptEntities->AddName(item->Name, (short)i);
		g_GameScriptEntities->TryAddColliding((short)i);

		memcpy(&item->StartPose, &item->Pose, sizeof(Pose));
	}

	// Initialize items.
	for (int i = 0; i <= 1; i++)
	{
		// HACK: Initialize bridge items first. Required because other items need final floordata to init properly.
		if (i == 0)
		{
			for (int j = 0; j < g_Level.NumItems; j++)
			{
				const auto& item = g_Level.Items[j];
				if (item.IsBridge())
					InitializeItem(j);
			}
		}
		// Initialize non-bridge items second.
		else if (i == 1)
		{
			for (int j = 0; j < g_Level.NumItems; j++)
			{
				const auto& item = g_Level.Items[j];
				if (!item.IsBridge())
					InitializeItem(j);
			}
		}
	}
}

void LoadObjects()
{
	Objects.Initialize();
	Statics.Initialize();

	int meshCount = ReadCount();
	TENLog("Mesh count: " + std::to_string(meshCount), LogLevel::Info);

	g_Level.Meshes.reserve(meshCount);
	for (int i = 0; i < meshCount; i++)
	{
		auto mesh = MESH{};

		mesh.hidden = ReadBool();
		mesh.lightMode = (LightMode)ReadUInt8();

		mesh.sphere.Center.x = ReadFloat();
		mesh.sphere.Center.y = ReadFloat();
		mesh.sphere.Center.z = ReadFloat();
		mesh.sphere.Radius = ReadFloat();

		int vertexCount = ReadCount(CUBE(1024));

		mesh.positions.resize(vertexCount);
		ReadBytes(mesh.positions.data(), 12 * vertexCount);

		mesh.colors.resize(vertexCount);
		ReadBytes(mesh.colors.data(), 12 * vertexCount);

		mesh.effects.resize(vertexCount);
		ReadBytes(mesh.effects.data(), 12 * vertexCount);

		mesh.boneIndices.resize(vertexCount);
		mesh.boneWeights.resize(vertexCount);
		ReadBytes(mesh.boneIndices.data(), sizeof(unsigned char) * 4 * vertexCount);
		ReadBytes(mesh.boneWeights.data(), sizeof(unsigned char) * 4 * vertexCount);
		
		int bucketCount = ReadCount();
		mesh.buckets.reserve(bucketCount);
		for (int j = 0; j < bucketCount; j++)
		{
			auto bucket = BUCKET{};

			bucket.texture = ReadInt32();
			bucket.blendMode = (BlendMode)ReadUInt8();
			bucket.materialIndex = ReadInt32();
			bucket.animated = ReadBool();

			bucket.numQuads = 0;
			bucket.numTriangles = 0;

			int polyCount = ReadCount(CUBE(1024));
			bucket.polygons.reserve(polyCount);
			for (int k = 0; k < polyCount; k++)
			{
				auto poly = POLYGON{};

				poly.shape = ReadInt32();
				poly.animatedSequence = ReadInt32();
				poly.animatedFrame = ReadInt32();
				poly.shineStrength = ReadFloat();
				poly.normal = ReadVector3();
				int count = (poly.shape == 0 ? 4 : 3);
				poly.indices.resize(count);
				poly.textureCoordinates.resize(count);
				poly.normals.resize(count);
				poly.tangents.resize(count);
				poly.binormals.resize(count);
				
				for (int n = 0; n < count; n++)
					poly.indices[n] = ReadInt32();
				for (int n = 0; n < count; n++)
					poly.textureCoordinates[n] = ReadVector2();
				for (int n = 0; n < count; n++)
					poly.normals[n] = ReadVector3();
				for (int n = 0; n < count; n++)
					poly.tangents[n] = ReadVector3();
				for (int n = 0; n < count; n++)
					poly.binormals[n] = ReadVector3();

				bucket.polygons.push_back(poly);

				if (poly.shape == 0)
					bucket.numQuads++;
				else
					bucket.numTriangles++;
			}

			mesh.buckets.push_back(bucket);
		}

		g_Level.Meshes.push_back(mesh);
	}

	int boneCount = ReadCount();
	g_Level.Bones.resize(boneCount);
	ReadBytes(g_Level.Bones.data(), 4 * boneCount);

	int modelCount = ReadCount();
	TENLog("Model count: " + std::to_string(modelCount), LogLevel::Info);

	// Load moveables.
	for (int i = 0; i < modelCount; i++)
	{
		int objectID = ReadInt32();
		MoveablesIds.push_back(objectID);

		if (objectID >= GAME_OBJECT_ID::ID_NUMBER_OBJECTS)
			throw std::runtime_error(("Unsupported object slot " + std::to_string(objectID) + " is detected in a level. Make sure to delete unsupported objects from wads.").c_str());

		auto& object = Objects[objectID];
		object.loaded = true;
		object.skinIndex = ReadInt32();
		object.nmeshes = ReadInt32();
		object.meshIndex = ReadInt32();
		object.boneIndex = ReadInt32();

		// Load animations.
		int animCount = ReadCount();
		object.Animations.resize(animCount);
		for (int j = 0; j < object.Animations.size(); j++)
		{
			auto& anim = object.Animations[j];

			anim.StateID = ReadInt32();
			anim.EndFrameNumber = ReadInt32();
			anim.NextAnimNumber = ReadInt32();
			anim.NextFrameNumber = ReadInt32();
			anim.BlendFrameCount = ReadCount();

			auto blendCurveStart = ReadVector2();
			auto blendCurveEnd = ReadVector2();
			auto blendCurveStartHandle = ReadVector2();
			auto blendCurveEndHandle = ReadVector2();
			anim.BlendCurve = BezierCurve2(blendCurveStart, blendCurveEnd, blendCurveStartHandle, blendCurveEndHandle);

			auto fixedMotionCurveXStart = ReadVector2();
			auto fixedMotionCurveXEnd = ReadVector2();
			auto fixedMotionCurveXStartHandle = ReadVector2();
			auto fixedMotionCurveXEndHandle = ReadVector2();
			anim.FixedMotionCurveX = BezierCurve2(fixedMotionCurveXStart, fixedMotionCurveXEnd, fixedMotionCurveXStartHandle, fixedMotionCurveXEndHandle);

			auto fixedMotionCurveYStart = ReadVector2();
			auto fixedMotionCurveYEnd = ReadVector2();
			auto fixedMotionCurveYStartHandle = ReadVector2();
			auto fixedMotionCurveYEndHandle = ReadVector2();
			anim.FixedMotionCurveY = BezierCurve2(fixedMotionCurveYStart, fixedMotionCurveYEnd, fixedMotionCurveYStartHandle, fixedMotionCurveYEndHandle);

			auto fixedMotionCurveZStart = ReadVector2();
			auto fixedMotionCurveZEnd = ReadVector2();
			auto fixedMotionCurveZStartHandle = ReadVector2();
			auto fixedMotionCurveZEndHandle = ReadVector2();
			anim.FixedMotionCurveZ = BezierCurve2(fixedMotionCurveZStart, fixedMotionCurveZEnd, fixedMotionCurveZStartHandle, fixedMotionCurveZEndHandle);

			// Load keyframes.
			int frameCount = ReadCount();
			anim.Frames.resize(frameCount);
			for (auto& keyframe : anim.Frames)
			{
				auto center = ReadVector3();
				auto extents = ReadVector3();
				keyframe.LocalAabb = BoundingBox(center, extents);
				keyframe.BoundingBox = GameBoundingBox(keyframe.LocalAabb);

				keyframe.RootPosition = ReadVector3();

				int boneCount = ReadCount();
				keyframe.BoneOrientations.resize(boneCount);
				for (auto& orient : keyframe.BoneOrientations)
					orient = ReadVector4();
			}

			// Load state dispatches.
			int dispatchCount = ReadCount();
			anim.Dispatches.resize(dispatchCount);
			for (auto& dispatch : anim.Dispatches)
			{
				dispatch.StateID = ReadInt32();
				dispatch.FrameNumberLow = ReadInt32();
				dispatch.FrameNumberHigh = std::max(ReadInt32(), dispatch.FrameNumberLow);
				dispatch.NextAnimNumber = ReadInt32();
				dispatch.NextFrameNumberLow = ReadInt32();
				dispatch.NextFrameNumberHigh = std::max(ReadInt32(), dispatch.NextFrameNumberLow);
				dispatch.BlendFrameCount = ReadInt32();

				auto start = ReadVector2();
				auto end = ReadVector2();
				auto startHandle = ReadVector2();
				auto endHandle = ReadVector2();
				dispatch.BlendCurve = BezierCurve2(start, end, startHandle, endHandle);
			}

			// Load animation commands.
			int commandCount = ReadCount();
			if (commandCount != 0)
			{
				anim.Commands.reserve(commandCount);

				for (int k = 0; k < commandCount; k++)
				{
					auto type = (AnimCommandType)ReadInt32();

					// Interpret raw animation command data.
					auto command = AnimData::AnimCommandPtr{};
					switch (type)
					{
						default:
						case AnimCommandType::None:
							continue;

						case AnimCommandType::MoveRoot:
						{
							auto translation = ReadVector3();
							command = std::make_shared<MoveRootCommand>(translation);
						}
							break;

						case AnimCommandType::JumpVelocity:
						{
							auto jumpVel = ReadVector3();
							command = std::make_shared<JumpVelocityCommand>(jumpVel);
						}
							break;

						case AnimCommandType::AttackReady:
							command = std::make_shared<AttackReadyCommand>();
							break;

						case AnimCommandType::Deactivate:
							command = std::make_shared<DeactivateCommand>();
							break;

						case AnimCommandType::SoundEffect:
						{
							int soundID = ReadInt32();
							int frameNumber = ReadInt32();
							auto envCond = (SoundEffectEnvCondition)ReadInt32();
							command = std::make_shared<SoundEffectCommand>(soundID, frameNumber, envCond);
						}
							break;

						case AnimCommandType::FlipEffect:
						{
							int flipEffectID = ReadInt32();
							int frameNumber = ReadInt32();
							command = std::make_shared<FlipEffectCommand>(flipEffectID, frameNumber);
						}
							break;

						case AnimCommandType::DisableInterpolation:
						{
							int frameNumber = ReadInt32();
							command = std::make_shared<DisableInterpolationCommand>(frameNumber);
						}
							break;
					}

					anim.Commands.push_back(std::move(command));
				}
			}

			anim.Flags = ReadInt32();

			// Set root motion cycle flag if animation links to itself.
			if (anim.NextAnimNumber == j)
				anim.Flags |= (int)AnimFlags::RootMotionCycle;
		}
	}

	InitializeObjects();

	int staticCount = ReadCount();
	TENLog("Static count: " + std::to_string(staticCount), LogLevel::Info);

	for (int i = 0; i < staticCount; i++)
	{
		auto staticObj = StaticInfo{};

		staticObj.ObjectNumber = ReadInt32();
		staticObj.meshNumber = ReadInt32();

		staticObj.visibilityBox.X1 = ReadInt16();
		staticObj.visibilityBox.X2 = ReadInt16();
		staticObj.visibilityBox.Y1 = ReadInt16();
		staticObj.visibilityBox.Y2 = ReadInt16();
		staticObj.visibilityBox.Z1 = ReadInt16();
		staticObj.visibilityBox.Z2 = ReadInt16();

		staticObj.collisionBox.X1 = ReadInt16();
		staticObj.collisionBox.X2 = ReadInt16();
		staticObj.collisionBox.Y1 = ReadInt16();
		staticObj.collisionBox.Y2 = ReadInt16();
		staticObj.collisionBox.Z1 = ReadInt16();
		staticObj.collisionBox.Z2 = ReadInt16();

		staticObj.flags = ReadInt16();

		staticObj.shatterType = (ShatterType)ReadInt16();
		staticObj.shatterSound = ReadInt16();

		Statics[staticObj.ObjectNumber] = staticObj;
	}
}

void LoadCameras()
{
	int cameraCount = ReadCount();
	TENLog("Camera count: " + std::to_string(cameraCount), LogLevel::Info);

	g_Level.Cameras.reserve(cameraCount);
	for (int i = 0; i < cameraCount; i++)
	{
		auto& camera = g_Level.Cameras.emplace_back();
		camera.Index = i;
		camera.Position.x = ReadInt32();
		camera.Position.y = ReadInt32();
		camera.Position.z = ReadInt32();
		camera.RoomNumber = ReadInt32();
		camera.Flags = ReadInt32();
		camera.Speed = ReadInt32();
		camera.Name = ReadString();

		g_GameScriptEntities->AddName(camera.Name, camera);
	}

	int numSpotcams = ReadCount();
	TENLog("Flyby camera count: " + std::to_string(numSpotcams), LogLevel::Info);

	g_Level.SpotCams.resize(numSpotcams);
	for (int i = 0; i < numSpotcams; i++)
	{
		auto& cam = g_Level.SpotCams[i];
		cam.Position.x = ReadInt32();
		cam.Position.y = ReadInt32();
		cam.Position.z = ReadInt32();
		cam.Target.x   = ReadInt32();
		cam.Target.y   = ReadInt32();
		cam.Target.z   = ReadInt32();

		cam.Sequence   = ReadInt32();
		cam.Camera     = ReadInt32();

		cam.FOV        = ReadInt16();
		cam.Roll       = ReadInt16();
		cam.Timer      = ReadInt16();
		cam.Speed      = ReadInt16();
		cam.Flags      = ReadInt16();
		cam.RoomNumber = ReadInt32();

		cam.DOF.Mode     = (DOFMode)ReadInt32();
		cam.DOF.Distance = ReadFloat();
		cam.DOF.Range    = ReadFloat();
		cam.DOF.Strength = ReadFloat();
	}

	int sinkCount = ReadCount();
	TENLog("Sink count: " + std::to_string(sinkCount), LogLevel::Info);

	g_Level.Sinks.reserve(sinkCount);
	for (int i = 0; i < sinkCount; i++)
	{
		auto& sink = g_Level.Sinks.emplace_back();
		sink.Position.x = ReadInt32();
		sink.Position.y = ReadInt32();
		sink.Position.z = ReadInt32();
		sink.Strength = ReadInt32();
		sink.BoxIndex = ReadInt32();
		sink.Name = ReadString();

		g_GameScriptEntities->AddName(sink.Name, sink);
	}
}

void LoadTextures()
{
	TENLog("Loading textures... ", LogLevel::Info);

	int size;

	int textureCount = ReadCount();
	TENLog("Room texture count: " + std::to_string(textureCount), LogLevel::Info);

	g_Level.RoomTextures.reserve(textureCount);
	for (int i = 0; i < textureCount; i++)
	{
		auto texture = TEXTURE{};

		texture.width = ReadInt32();
		texture.height = ReadInt32();

		size = ReadInt32();
		texture.colorMapData.resize(size);
		ReadBytes(texture.colorMapData.data(), size);
		
		bool hasNormalMap = ReadBool();
		if (hasNormalMap)
		{
			size = ReadInt32();
			texture.normalMapData.resize(size);
			ReadBytes(texture.normalMapData.data(), size);
		}

		bool hasORSHMap = ReadBool();
		if (hasORSHMap)
		{
			size = ReadInt32();
			texture.ORSHMapData.resize(size);
			ReadBytes(texture.ORSHMapData.data(), size);
		}

		bool hasEmissiveMap = ReadBool();
		if (hasEmissiveMap)
		{
			size = ReadInt32();
			texture.emissiveMapData.resize(size);
			ReadBytes(texture.emissiveMapData.data(), size);
		}

		g_Level.RoomTextures.push_back(texture);
	}

	textureCount = ReadCount();
	TENLog("Object texture count: " + std::to_string(textureCount), LogLevel::Info);

	g_Level.MoveablesTextures.reserve(textureCount);
	for (int i = 0; i < textureCount; i++)
	{
		auto texture = TEXTURE{};

		texture.width = ReadInt32();
		texture.height = ReadInt32();

		size = ReadInt32();
		texture.colorMapData.resize(size);
		ReadBytes(texture.colorMapData.data(), size);

		bool hasNormalMap = ReadBool();
		if (hasNormalMap)
		{
			size = ReadInt32();
			texture.normalMapData.resize(size);
			ReadBytes(texture.normalMapData.data(), size);
		}

		bool hasORSHMap = ReadBool();
		if (hasORSHMap)
		{
			size = ReadInt32();
			texture.ORSHMapData.resize(size);
			ReadBytes(texture.ORSHMapData.data(), size);
		}

		bool hasEmissiveMap = ReadBool();
		if (hasEmissiveMap)
		{
			size = ReadInt32();
			texture.emissiveMapData.resize(size);
			ReadBytes(texture.emissiveMapData.data(), size);
		}

		g_Level.MoveablesTextures.push_back(texture);
	}

	textureCount = ReadCount();
	TENLog("Static texture count: " + std::to_string(textureCount), LogLevel::Info);

	g_Level.StaticsTextures.reserve(textureCount);
	for (int i = 0; i < textureCount; i++)
	{
		auto texture = TEXTURE{};

		texture.width = ReadInt32();
		texture.height = ReadInt32();

		size = ReadInt32();
		texture.colorMapData.resize(size);
		ReadBytes(texture.colorMapData.data(), size);

		bool hasNormalMap = ReadBool();
		if (hasNormalMap)
		{
			size = ReadInt32();
			texture.normalMapData.resize(size);
			ReadBytes(texture.normalMapData.data(), size);
		}

		bool hasORSHMap = ReadBool();
		if (hasORSHMap)
		{
			size = ReadInt32();
			texture.ORSHMapData.resize(size);
			ReadBytes(texture.ORSHMapData.data(), size);
		}

		bool hasEmissiveMap = ReadBool();
		if (hasEmissiveMap)
		{
			size = ReadInt32();
			texture.emissiveMapData.resize(size);
			ReadBytes(texture.emissiveMapData.data(), size);
		}

		g_Level.StaticsTextures.push_back(texture);
	}

	textureCount = ReadCount();
	TENLog("Anim texture count: " + std::to_string(textureCount), LogLevel::Info);

	g_Level.AnimatedTextures.reserve(textureCount);
	for (int i = 0; i < textureCount; i++)
	{
		auto texture = TEXTURE{};

		texture.width = ReadInt32();
		texture.height = ReadInt32();

		size = ReadInt32();
		texture.colorMapData.resize(size);
		ReadBytes(texture.colorMapData.data(), size);

		bool hasNormalMap = ReadBool();
		if (hasNormalMap)
		{
			size = ReadInt32();
			texture.normalMapData.resize(size);
			ReadBytes(texture.normalMapData.data(), size);
		}

		bool hasORSHMap = ReadBool();
		if (hasORSHMap)
		{
			size = ReadInt32();
			texture.ORSHMapData.resize(size);
			ReadBytes(texture.ORSHMapData.data(), size);
		}

		bool hasEmissiveMap = ReadBool();
		if (hasEmissiveMap)
		{
			size = ReadInt32();
			texture.emissiveMapData.resize(size);
			ReadBytes(texture.emissiveMapData.data(), size);
		}

		g_Level.AnimatedTextures.push_back(texture);
	}

	textureCount = ReadCount();
	TENLog("Sprite texture count: " + std::to_string(textureCount), LogLevel::Info);

	g_Level.SpritesTextures.reserve(textureCount);
	for (int i = 0; i < textureCount; i++)
	{
		auto texture = TEXTURE{};

		texture.width = ReadInt32();
		texture.height = ReadInt32();

		size = ReadInt32();
		texture.colorMapData.resize(size);
		ReadBytes(texture.colorMapData.data(), size);

		g_Level.SpritesTextures.push_back(texture);
	}

	g_Level.SkyTexture.width = ReadInt32();
	g_Level.SkyTexture.height = ReadInt32();
	size = ReadInt32();
	g_Level.SkyTexture.colorMapData.resize(size);
	ReadBytes(g_Level.SkyTexture.colorMapData.data(), size);
}

// The way floordata "planes" were previously stored was non-standard.
// Instead of a Plane object with a normal + distance,
// they used a Vector3 object with data laid out as follows:
// x: X tilt grade (0.25f = 1/4 block).
// y: Z tilt grade (0.25f = 1/4 block).
// z: Plane's absolute height at the sector's center (i.e. distance in regular plane terms).
static Plane ConvertFakePlaneToPlane(const Vector3& fakePlane, bool isFloor)
{
	// Calculate normal from tilt grades.
	int sign = isFloor ? -1 : 1;
	auto normal = Vector3(-fakePlane.x, 1.0f, -fakePlane.y) * sign;
	normal.Normalize();

	// Determine distance.
	float dist = fakePlane.z;

	// Return plane.
	return Plane(normal, dist);
}

void LoadDynamicRoomData()
{
	int roomCount = ReadCount();

	if (g_Level.Rooms.size() != roomCount)
		throw std::runtime_error("Dynamic room data count is inconsistent with room count.");

	for (int i = 0; i < roomCount; i++)
	{
		auto& room = g_Level.Rooms[i];

		room.Name = ReadString();

		int tagCount = ReadCount();
		room.Tags.resize(0);
		room.Tags.reserve(tagCount);

		for (int j = 0; j < tagCount; j++)
			room.Tags.push_back(ReadString());

		room.ambient = ReadVector3();

		room.flippedRoom = ReadInt32();
		room.flags = ReadInt32();
		room.meshEffect = ReadInt32();
		room.reverbType = (ReverbType)ReadInt32();
		room.flipNumber = ReadInt32();

		int staticCount = ReadCount();
		room.mesh.resize(0);
		room.mesh.reserve(staticCount);

		for (int j = 0; j < staticCount; j++)
		{
			auto& mesh = room.mesh.emplace_back();

			mesh.RoomNumber = i;
			mesh.Pose.Position.x = ReadInt32();
			mesh.Pose.Position.y = ReadInt32();
			mesh.Pose.Position.z = ReadInt32();
			mesh.Pose.Orientation.y = ReadUInt16();
			mesh.Pose.Orientation.x = ReadUInt16();
			mesh.Pose.Orientation.z = ReadUInt16();
			mesh.Pose.Scale = Vector3(ReadFloat()); // TODO: Write Vector3 scale to level.
			mesh.Flags = ReadUInt16();
			mesh.Color = ReadVector4();
			mesh.Slot = ReadUInt16();
			mesh.HitPoints = ReadInt16();
			mesh.Name = ReadString();

			g_GameScriptEntities->AddName(mesh.Name, mesh);
		}

		int triggerVolumeCount = ReadCount();
		room.TriggerVolumes.resize(0);
		room.TriggerVolumes.reserve(triggerVolumeCount);

		for (int j = 0; j < triggerVolumeCount; j++)
		{
			auto& volume = room.TriggerVolumes.emplace_back();

			volume.Type = (VolumeType)ReadInt32();

			auto pos = ReadVector3();
			auto orient = ReadVector4();
			auto scale = ReadVector3();

			volume.Enabled = ReadBool();
			volume.DetectInAdjacentRooms = ReadBool();

			volume.Name = ReadString();
			volume.EventSetIndex = ReadInt32();

			volume.Box = BoundingOrientedBox(pos, scale, orient);
			volume.Sphere = BoundingSphere(pos, scale.x);

			volume.StateQueue.reserve(VOLUME_STATE_QUEUE_SIZE);

			g_GameScriptEntities->AddName(volume.Name, volume);
		}

		auto attracIds = std::vector<int>{};
		auto attracAabbs = std::vector<BoundingBox>{};

		// Load attractors.
		int attracCount = ReadInt32();
        // Partial level reloads reuse rooms. BVH indices start at zero each time.
        room.Attractors.clear();
		room.Attractors.reserve(attracCount);
		for (int j = 0; j < attracCount; j++)
		{
			auto type = (AttractorType)ReadInt32();

			int pointCount = ReadInt32();
			auto points = std::vector<Vector3>{};
			points.reserve(pointCount);
			for (int k = 0; k < pointCount; k++)
			{
				auto point = ReadVector3();
				points.push_back(point);
			}

            room.Attractors.emplace_back(type, Vector3::Zero, i, Quaternion::Identity, points);
			attracIds.push_back(j);
			attracAabbs.push_back(room.Attractors.back().GetAabb());
		}
		room.AttractorTree = Bvh(attracIds, attracAabbs);

		g_GameScriptEntities->AddName(room.Name, room);
	}
}

void LoadStaticRoomData()
{
	constexpr auto SECTOR_AABB_CENTER_OFFSET = Vector3(BLOCK(0.5f), 0.0f, BLOCK(0.5f));
	constexpr auto SECTOR_AABB_EXTENTS_BASE	= Vector3(BLOCK(0.5f), 0.0f, BLOCK(0.5f));

	int roomCount = ReadCount();
	TENLog("Room count: " + std::to_string(roomCount), LogLevel::Info);

	g_Level.Rooms.reserve(roomCount);
	for (int i = 0; i < roomCount; i++)
	{
		auto& room = g_Level.Rooms.emplace_back();
		
		room.Position.x = ReadInt32();
		room.Position.y = 0;
		room.Position.z = ReadInt32();
		room.BottomHeight = ReadInt32();
		room.TopHeight = ReadInt32();

		int vertexCount = ReadCount(CUBE(1024));

		room.positions.reserve(vertexCount);
		for (int j = 0; j < vertexCount; j++)
			room.positions.push_back(ReadVector3());

		room.colors.reserve(vertexCount);
		for (int j = 0; j < vertexCount; j++)
			room.colors.push_back(ReadVector3());

		room.effects.reserve(vertexCount);
		for (int j = 0; j < vertexCount; j++)
			room.effects.push_back(ReadVector3());

		int bucketCount = ReadCount();
		room.buckets.reserve(bucketCount);
		for (int j = 0; j < bucketCount; j++)
		{
			auto bucket = BUCKET{};

			bucket.texture = ReadInt32();
			bucket.blendMode = (BlendMode)ReadUInt8();
			bucket.materialIndex = ReadInt32();
			bucket.animated = ReadBool();

			bucket.numQuads = 0;
			bucket.numTriangles = 0;

			int polyCount = ReadCount(CUBE(1024));
			bucket.polygons.reserve(polyCount);
			for (int k = 0; k < polyCount; k++)
			{
				auto poly = POLYGON{};
				
				poly.shape = ReadInt32();
				poly.animatedSequence = ReadInt32();
				poly.animatedFrame = ReadInt32();
				poly.normal = ReadVector3();

				int count = (poly.shape == 0 ? 4 : 3);
				poly.indices.resize(count);
				poly.textureCoordinates.resize(count);
				poly.normals.resize(count);
				poly.tangents.resize(count);
				poly.binormals.resize(count);

				for (int l = 0; l < count; l++)
					poly.indices[l] = ReadInt32();

				for (int n = 0; n < count; n++)
					poly.textureCoordinates[n] = ReadVector2();

				for (int n = 0; n < count; n++)
					poly.normals[n] = ReadVector3();

				for (int n = 0; n < count; n++)
					poly.tangents[n] = ReadVector3();

				for (int n = 0; n < count; n++)
					poly.binormals[n] = ReadVector3();

				bucket.polygons.push_back(poly);

				(poly.shape == 0) ? bucket.numQuads++ : bucket.numTriangles++;
			}

			room.buckets.push_back(bucket);
		}

		int portalCount = ReadCount();
		for (int j = 0; j < portalCount; j++)
		{
			auto portal = PortalData{};

			portal.RoomNumber = ReadInt16();
			portal.Normal.x = ReadInt32();
			portal.Normal.y = ReadInt32();
			portal.Normal.z = ReadInt32();

			for (auto& vertex : portal.Vertices)
			{
				vertex.x = ReadInt32();
				vertex.y = ReadInt32();
				vertex.z = ReadInt32();
			}

			// HACK: To derive correct normal from collision mesh triangle vertices, they must be in the correct clockwise or counter-clockwise order.
			// This hack differentiates between wall and floor/ceiling portals to account for improperly written level data. -- Sezz 2024.11.04
			auto desc = CollisionMeshDesc();
			bool isWallPortal = (portal.Normal.y != 0.0f);
			if (isWallPortal)
			{
				desc.InsertTriangle(portal.Vertices[0], portal.Vertices[1], portal.Vertices[2]);
				desc.InsertTriangle(portal.Vertices[0], portal.Vertices[2], portal.Vertices[3]);
			}
			else
			{
				desc.InsertTriangle(portal.Vertices[2], portal.Vertices[1], portal.Vertices[0]);
				desc.InsertTriangle(portal.Vertices[3], portal.Vertices[2], portal.Vertices[0]);
			}
			portal.CollisionMesh = CollisionMesh(room.Position.ToVector3(), Quaternion::Identity, desc);

			room.Portals.push_back(portal);
		}

		room.ZSize = ReadInt32();
		room.XSize = ReadInt32();
		auto roomPos = Vector2i(room.Position.x, room.Position.z);

		auto center = Vector3(
			room.Position.x + (BLOCK(room.XSize) / 2),
			room.BottomHeight + (room.TopHeight - room.BottomHeight) / 2,
			room.Position.z + (BLOCK(room.ZSize) / 2));
		auto extents = Vector3((BLOCK(room.XSize) / 2) - BLOCK(1), (room.BottomHeight - room.TopHeight) / 2, (BLOCK(room.ZSize) / 2) - BLOCK(1));
		room.Aabb = BoundingBox(center, extents);

		room.Sectors.reserve(room.XSize * room.ZSize);
		for (int x = 0; x < room.XSize; x++)
		{
			for (int z = 0; z < room.ZSize; z++)
			{
				auto sector = FloorInfo{};

				sector.ID = (x * room.ZSize) + z;
				sector.Position = roomPos + Vector2i(BLOCK(x), BLOCK(z));
				sector.RoomNumber = i;

				auto center = Vector3(sector.Position.x, room.Aabb.Center.y, sector.Position.y) + SECTOR_AABB_CENTER_OFFSET;
				auto extents = Vector3(SECTOR_AABB_EXTENTS_BASE.x, room.Aabb.Extents.y, SECTOR_AABB_EXTENTS_BASE.z);
				sector.Aabb = BoundingBox(center, extents);

				sector.TriggerIndex = ReadInt32();
				sector.PathfindingBoxID = ReadInt32();

				sector.FloorSurface.Triangles[0].Material =
				sector.FloorSurface.Triangles[1].Material =
				sector.CeilingSurface.Triangles[0].Material =
				sector.CeilingSurface.Triangles[1].Material = (MaterialType)ReadInt32();

				sector.Stopper = (bool)ReadInt32();

				sector.FloorSurface.SplitAngle = FROM_RAD(ReadFloat());
				sector.FloorSurface.Triangles[0].SteepSlopeAngle = DEFAULT_STEEP_FLOOR_SLOPE_ANGLE;
				sector.FloorSurface.Triangles[1].SteepSlopeAngle = DEFAULT_STEEP_FLOOR_SLOPE_ANGLE;
				sector.FloorSurface.Triangles[0].PortalRoomNumber = ReadInt32();
				sector.FloorSurface.Triangles[1].PortalRoomNumber = ReadInt32();
				sector.FloorSurface.Triangles[0].Plane = ConvertFakePlaneToPlane(ReadVector3(), true);
				sector.FloorSurface.Triangles[1].Plane = ConvertFakePlaneToPlane(ReadVector3(), true);

				sector.CeilingSurface.SplitAngle = FROM_RAD(ReadFloat());
				sector.CeilingSurface.Triangles[0].SteepSlopeAngle = DEFAULT_STEEP_CEILING_SLOPE_ANGLE;
				sector.CeilingSurface.Triangles[1].SteepSlopeAngle = DEFAULT_STEEP_CEILING_SLOPE_ANGLE;
				sector.CeilingSurface.Triangles[0].PortalRoomNumber = ReadInt32();
				sector.CeilingSurface.Triangles[1].PortalRoomNumber = ReadInt32();
				sector.CeilingSurface.Triangles[0].Plane = ConvertFakePlaneToPlane(ReadVector3(), false);
				sector.CeilingSurface.Triangles[1].Plane = ConvertFakePlaneToPlane(ReadVector3(), false);

				sector.SidePortalRoomNumber = ReadInt32();
				sector.Flags.Death = ReadBool();
				sector.Flags.Monkeyswing = ReadBool();
				sector.Flags.ClimbNorth = ReadBool();
				sector.Flags.ClimbSouth = ReadBool();
				sector.Flags.ClimbEast = ReadBool();
				sector.Flags.ClimbWest = ReadBool();
				sector.Flags.MarkTriggerer = ReadBool();
				sector.Flags.MarkTriggererActive = 0; // TODO: Needs to be written to and read from savegames.
				sector.Flags.MarkBeetle = ReadBool();

				room.Sectors.push_back(sector);
			}
		}

		int lightCount = ReadCount();
		room.lights.reserve(lightCount);
		for (int j = 0; j < lightCount; j++)
		{
			auto light = RoomLightData{};

			light.x = ReadInt32();
			light.y = ReadInt32();
			light.z = ReadInt32();
			light.dx = ReadFloat();
			light.dy = ReadFloat();
			light.dz = ReadFloat();
			light.r = ReadFloat();
			light.g = ReadFloat();
			light.b = ReadFloat();
			light.intensity = ReadFloat();
			light.in = ReadFloat();
			light.out = ReadFloat();
			light.length = ReadFloat();
			light.cutoff = ReadFloat();
			light.type = ReadUInt8();
			light.castShadows = ReadBool();

			room.lights.push_back(light);
		}

		room.originalRoom = i;
	}

	// Generate room collision meshes.
	for (auto& room : g_Level.Rooms)
		room.GenerateCollisionMesh();
}

void LoadRooms()
{
	TENLog("Loading rooms... ", LogLevel::Info);
	
	Wibble = 0;

	LoadStaticRoomData();
	BuildOutsideRoomsTable();

	int floordataCount = ReadInt32(); 
	g_Level.FloorData.resize(floordataCount);
	ReadBytes(g_Level.FloorData.data(), floordataCount * sizeof(short));

	InitializeNeighborRoomList();
}

void FreeLevel(bool partial)
{
	if (FirstLevel)
	{
		FirstLevel = false;
		return;
	}

	// Should happen before resetting items.
	if (partial)
		ResetRoomData();

	g_Level.Items.resize(0);
	g_Level.AIObjects.resize(0);
	g_Level.Cameras.resize(0);
	g_Level.Sinks.resize(0);
	g_Level.SoundSources.resize(0);
	g_Level.Materials.resize(0);
	g_Level.VolumeEventSets.resize(0);
	g_Level.GlobalEventSets.resize(0);
	g_Level.LoopedEventSetIndices.resize(0);

	g_GameScript->FreeLevelScripts();
	g_GameScriptEntities->FreeEntities();

	if (g_SoundTrackManager)
		g_SoundTrackManager->ClearUserChannels();

	if (partial)
		return;

	g_Renderer.FreeRendererData();

	MoveablesIds.resize(0);
	SpriteSequencesIds.resize(0);

	g_Level.RoomTextures.resize(0);
	g_Level.MoveablesTextures.resize(0);
	g_Level.StaticsTextures.resize(0);
	g_Level.AnimatedTextures.resize(0);
	g_Level.SpritesTextures.resize(0);
	g_Level.AnimatedTexturesSequences.resize(0);
	g_Level.Rooms.resize(0);
	g_Level.Bones.resize(0);
	g_Level.Meshes.resize(0);
	g_Level.PathfindingBoxes.resize(0);
	g_Level.Overlaps.resize(0);
	g_Level.Sprites.resize(0);
	g_Level.Mirrors.resize(0);
	g_Level.SoundDetails.resize(0);
	g_Level.SoundMap.resize(0);
	g_Level.FloorData.resize(0);

	for (int i = 0; i < 2; i++)
	{
		for (int j = 0; j < (int)ZoneType::MaxZone; j++)
			g_Level.Zones[j][i].clear();
	}

	FreeSamples();
}

static void ReadBytes(std::ifstream& stream, void* dest, std::streamsize byteCount)
{
	stream.read(reinterpret_cast<char*>(dest), byteCount);
	if (!stream)
		throw std::runtime_error("Unexpected end of level file or read error.");
}

void LoadSoundSources()
{
	int soundSourceCount = ReadCount();
	TENLog("Sound source count: " + std::to_string(soundSourceCount), LogLevel::Info);

	g_Level.SoundSources.reserve(soundSourceCount);
	for (int i = 0; i < soundSourceCount; i++)
	{
		auto& source = g_Level.SoundSources.emplace_back(SoundSourceInfo{});

		source.Position.x = ReadInt32();
		source.Position.y = ReadInt32();
		source.Position.z = ReadInt32();
		source.SoundID = ReadInt32();
		source.Flags = ReadInt32();
		source.Name = ReadString();

		g_GameScriptEntities->AddName(source.Name, source);
	}
}

void LoadAnimatedTextures()
{
	int animatedTextureCount = ReadCount();
	TENLog("Anim texture count: " + std::to_string(animatedTextureCount), LogLevel::Info);

	for (int i = 0; i < animatedTextureCount; i++)
	{
		auto sequence = ANIMATED_TEXTURES_SEQUENCE{};
		sequence.Atlas = ReadInt32();
		sequence.Fps   = ReadUInt8();
		sequence.Type  = ReadUInt8();
		sequence.UVRotateDirection = ReadFloat();
		sequence.UVRotateSpeed = ReadFloat();
		sequence.NumFrames = ReadCount();

		for (int j = 0; j < sequence.NumFrames; j++)
		{
			auto frame = ANIMATED_TEXTURES_FRAME{};
			frame.x1 = ReadFloat();
			frame.y1 = ReadFloat();
			frame.x2 = ReadFloat();
			frame.y2 = ReadFloat();
			frame.x3 = ReadFloat();
			frame.y3 = ReadFloat();
			frame.x4 = ReadFloat();
			frame.y4 = ReadFloat();
			sequence.Frames.push_back(frame);
		}

		g_Level.AnimatedTexturesSequences.push_back(sequence);
	}
}

void LoadAIObjects()
{
	int aiObjectCount = ReadCount();
	TENLog("AI object count: " + std::to_string(aiObjectCount), LogLevel::Info);

	g_Level.AIObjects.reserve(aiObjectCount);
	for (int i = 0; i < aiObjectCount; i++)
	{
		auto& obj = g_Level.AIObjects.emplace_back();

		obj.objectNumber = (GAME_OBJECT_ID)ReadInt16();
		obj.roomNumber = ReadInt16();
		obj.pos.Position.x = ReadInt32();
		obj.pos.Position.y = ReadInt32();
		obj.pos.Position.z = ReadInt32();
		obj.pos.Orientation.y = ReadInt16();
		obj.pos.Orientation.x = ReadInt16();
		obj.pos.Orientation.z = ReadInt16();
		obj.triggerFlags = ReadInt16();
		obj.flags = ReadInt16();
		obj.boxNumber = ReadInt32();
		obj.Name = ReadString();

		g_GameScriptEntities->AddName(obj.Name, obj);
	}
}

void LoadEvent(EventSet& eventSet)
{
	int eventType = ReadInt32();

	if (eventType >= (int)EventType::Count)
	{
		TENLog("Unknown event type detected for event set " + eventSet.Name + ". Fall back to default.", LogLevel::Warning);
		eventType = (int)EventType::VolumeEnter;
	}

	auto& evt = eventSet.Events[eventType];

	evt.Mode = (EventMode)ReadInt32();
	evt.Function = ReadString();
	evt.Data = ReadString();
	evt.CallCounter = ReadInt32();
	evt.Enabled = ReadBool();
}

void LoadEventSets()
{
	int eventSetCount = ReadCount();
	if (eventSetCount == 0)
		return;

	int globalEventSetCount = ReadCount();
	TENLog("Global event set count: " + std::to_string(globalEventSetCount), LogLevel::Info);

	for (int i = 0; i < globalEventSetCount; i++)
	{
		auto eventSet = EventSet();

		eventSet.Name = ReadString();

		int eventCount = ReadCount();
		for (int j = 0; j < eventCount; j++)
			LoadEvent(eventSet);

		g_Level.GlobalEventSets.push_back(eventSet);

		if (!eventSet.Events[(int)EventType::Loop].Function.empty())
			g_Level.LoopedEventSetIndices.push_back(i);
	}

	int volumeEventSetCount = ReadCount();
	TENLog("Volume event set count: " + std::to_string(volumeEventSetCount), LogLevel::Info);

	for (int i = 0; i < volumeEventSetCount; i++)
	{
		auto eventSet = EventSet();

		eventSet.Name = ReadString();
		eventSet.Activators = (ActivatorFlags)ReadInt32();

		int eventCount = ReadCount();
		for (int j = 0; j < eventCount; j++)
			LoadEvent(eventSet);

		g_Level.VolumeEventSets.push_back(eventSet);
	}
}

void LoadProperties()
{
	int propertyCount = ReadCount();
	TENLog("Property count: " + std::to_string(propertyCount), LogLevel::Info);

	if (propertyCount > 0)
		g_Level.PropertyBlob = ReadString();
	else
		g_Level.PropertyBlob = {};
}

static bool Decompress(char* dest, char* compressedRegion, unsigned int totalUncompressedSize)
{
	char* regionPtr = compressedRegion;

	unsigned int numChunks = *(unsigned int*)regionPtr;
	regionPtr += sizeof(unsigned int);

	char* destPtr = dest;
	unsigned int totalDecompressed = 0;

	for (unsigned int i = 0; i < numChunks; i++)
	{
		unsigned int chunkUncompressed = *(unsigned int*)regionPtr;
		regionPtr += sizeof(unsigned int);
		unsigned int chunkCompressed = *(unsigned int*)regionPtr;
		regionPtr += sizeof(unsigned int);

		int result = LZ4_decompress_safe(regionPtr, destPtr, chunkCompressed, chunkUncompressed);

		if (result != (int)chunkUncompressed)
			return false;

		regionPtr += chunkCompressed;
		destPtr += chunkUncompressed;
		totalDecompressed += chunkUncompressed;
	}

	return totalDecompressed == totalUncompressedSize;
}

static std::streamoff GetRemainingSize(std::ifstream& stream)
{
	auto current = stream.tellg();
	if (current < 0)
		return NO_VALUE;

	stream.seekg(0, std::ios::end);
	auto end = stream.tellg();

	stream.seekg(current, std::ios::beg);
	if (!stream)
		return NO_VALUE;

	return static_cast<std::streamoff>(end - current);
}

static bool ReadCompressedBlock(std::ifstream& stream, bool skip)
{
	long long compressedSize = 0;
	long long uncompressedSize = 0;

	ReadBytes(stream, &uncompressedSize, sizeof(long long));
	ReadBytes(stream, &compressedSize, sizeof(long long));

#ifndef PLATFORM_64BIT
	// Safeguard against incompatible block size.
	if (uncompressedSize > INT_MAX || compressedSize > INT_MAX)
		throw std::runtime_error("Level data block exceeds 2 GB and can't be loaded by a 32-bit version of the engine.");
#endif

	// Safeguard against changed file format.
	auto remainingSize = GetRemainingSize(stream);
	if (uncompressedSize <= 0 || compressedSize <= 0 || compressedSize > remainingSize)
		throw std::runtime_error("Data block size is incorrect. Probably old level version?");

	if (skip)
	{
		stream.seekg(compressedSize, std::ios::cur);
		return false;
	}

	auto compressedBuffer = (char*)malloc(compressedSize);
	ReadBytes(stream, compressedBuffer, compressedSize);
	DataPtr = (char*)malloc(uncompressedSize);

	if (!Decompress(DataPtr, compressedBuffer, uncompressedSize))
	{
		free(compressedBuffer);
		free(DataPtr);
		DataPtr = nullptr;
		throw std::runtime_error("LZ4 decompression failed.");
	}

	free(compressedBuffer);

	CurrentDataPtr = DataPtr;

	return true;
}

void FinalizeBlock()
{
	if (DataPtr == nullptr)
		return;

	free(DataPtr);
	DataPtr = nullptr;
	CurrentDataPtr = nullptr;
}

void UpdateProgress(float progress, bool skip = false)
{
	if (skip)
		return;

	g_Renderer.UpdateProgress(progress);
}

bool LoadLevel(const std::string& path, bool partial)
{
	auto fsPath = std::filesystem::path(path);
	auto stream = std::ifstream(fsPath, std::ios::binary);
	bool loadedSuccessfully = false;

	try
	{
		if (!stream)
			throw std::runtime_error("Unable to read level file: " + path);

		char header[4];
		unsigned char version[4];
		int systemHash = 0;
		int levelHash = 0;

		// Read file header
		ReadBytes(stream, &header, 4);
		ReadBytes(stream, &version, 4);
		ReadBytes(stream, &systemHash, 4);
		ReadBytes(stream, &levelHash, 4);

		// Check file header.
		if (std::string(header, 3) != "TEN")
			throw std::invalid_argument("Level file header is not valid! Must be TEN. Probably old level version?");

		// Check level file integrity to allow or disallow fast reload.
		if (partial && levelHash != LastLevelHash)
		{
			TENLog("Level file has changed since the last load; fast reload is not possible.", LogLevel::Warning);
			partial = false;
			FreeLevel(false); // Erase all precached data.
		}

		// Store information about last loaded level file.
		LastLevelFilePath = path;
		LastLevelHash = levelHash;
		LastLevelTimestamp = std::filesystem::last_write_time(fsPath);

		// Only check version if this is not a dummy level, because dummy level is rarely updated.
		if (path.find(DUMMY_LEVEL_NAME) == std::string_view::npos)
		{
			TENLog("Level compiler version: " + std::to_string(version[0]) + "." + std::to_string(version[1]) + "." + std::to_string(version[2]), LogLevel::Info);

			// Check if level version is higher than engine version
			auto assemblyVersion = g_Platform->GetProductOrFileVersion(true);
			for (int i = 0; i < assemblyVersion.size(); i++)
			{
				if (i >= 3)
					break; // Don't compare revision number.

				if (assemblyVersion[i] != version[i])
				{
					TENLog("Level version is different from TEN version.", LogLevel::Warning);
					break;
				}
			}
		}

		// Check system name hash and reset it if it's valid (because we use build & play feature only once)
		if (SystemNameHash != 0) 
		{
			if (SystemNameHash != systemHash)
				throw std::runtime_error("An attempt was made to use level debug feature on a different system.");

			InitializeGame = true;
			SystemNameHash = 0;
		}

		if (partial)
		{
			TENLog("Loading same level. Skipping media and geometry data.", LogLevel::Info);
			SetScreenFadeOut(FADE_SCREEN_SPEED * 2, true);
		}
		else
		{
			SetScreenFadeIn(FADE_SCREEN_SPEED, true);
		}

		UpdateProgress(0);

		// Media block
		if (ReadCompressedBlock(stream, partial))
		{
			LoadTextures();
			UpdateProgress(30);

			LoadSamples();
			UpdateProgress(40);

			FinalizeBlock();
		}

		// Geometry block
		if (ReadCompressedBlock(stream, partial))
		{
			LoadRooms();
			UpdateProgress(50);

			LoadObjects();
			UpdateProgress(60);

			LoadSprites();
			LoadBoxes();
			LoadMirrors();
			LoadAnimatedTextures();
			LoadMaterialDefinitions();

			UpdateProgress(70);

			FinalizeBlock();
		}

		// Dynamic data block
		if (ReadCompressedBlock(stream, false))
		{
			LoadDynamicRoomData();
			LoadItems();
			LoadAIObjects();
			LoadCameras();
			LoadSoundSources();
			LoadMaterials();
			LoadEventSets();
			LoadProperties();
			UpdateProgress(80, partial);

			FinalizeBlock();
		}

		TENLog("Initializing level...", LogLevel::Info);

		// Initialize game.
		InitializeGameFlags();
		InitializeLara(!InitializeGame && CurrentLevel > 0);
		GetCarriedItems();
		GetAIPickups();
		g_GameScriptEntities->AssignPlayer();
		UpdateProgress(90, partial);

		if (!partial)
		{
			g_Renderer.PrepareDataForTheRenderer();
			SetScreenFadeOut(FADE_SCREEN_SPEED, true);
			StopSoundTracks(SOUND_XFADETIME_BGM_START);
		}
		else
		{
			SetScreenFadeIn(FADE_SCREEN_SPEED, true);
			StopSoundTracks(SOUND_XFADETIME_LEVELJUMP);
		}

		UpdateProgress(100, partial);

		TENLog("Level loading complete.", LogLevel::Info);

		loadedSuccessfully = true;
	}
	catch (std::exception& ex)
	{
		FinalizeBlock();
		StopSoundTracks(SOUND_XFADETIME_LEVELJUMP);

		TENLog("Error while loading level: " + std::string(ex.what()), LogLevel::Error);
		loadedSuccessfully = false;
		SystemNameHash = 0;
	}

	// std::ifstream closes automatically on scope exit.
	return loadedSuccessfully;
}

void LoadSamples()
{
	TENLog("Loading samples... ", LogLevel::Info);

	int soundMapSize = ReadInt16();
	TENLog("Sound map size: " + std::to_string(soundMapSize), LogLevel::Info);

	g_Level.SoundMap.resize(soundMapSize);
	ReadBytes(g_Level.SoundMap.data(), soundMapSize * sizeof(short));

	int sampleInfoCount = ReadCount();
	if (!sampleInfoCount)
	{
		TENLog("No samples were found or loaded.", LogLevel::Warning);
		return;
	}

	TENLog("Sample info count: " + std::to_string(sampleInfoCount), LogLevel::Info);

	g_Level.SoundDetails.resize(sampleInfoCount);
	ReadBytes(g_Level.SoundDetails.data(), sampleInfoCount * sizeof(SampleInfo));

	int sampleCount = ReadCount();
	if (sampleCount <= 0)
		return;

	TENLog("Sample count: " + std::to_string(sampleCount), LogLevel::Info);

	std::vector<char> buffer;
	buffer.reserve(2 * 1024 * 1024);

	for (int i = 0; i < sampleCount; i++)
	{
		int uncompressedSize = ReadInt32();
		int compressedSize = ReadInt32();

		buffer.resize(compressedSize);

		ReadBytes(buffer.data(), compressedSize);
		LoadSample(buffer.data(), compressedSize, uncompressedSize, i);
	}
}

void LoadBoxes()
{
	// Read boxes
	int boxCount = ReadCount(CUBE(1024));
	TENLog("Box count: " + std::to_string(boxCount), LogLevel::Info);
	g_Level.PathfindingBoxes.resize(boxCount);
	ReadBytes(g_Level.PathfindingBoxes.data(), boxCount * sizeof(BOX_INFO));

	// Read overlaps
	int overlapCount = ReadCount(CUBE(1024));
	TENLog("Overlap count: " + std::to_string(overlapCount), LogLevel::Info);
	g_Level.Overlaps.resize(overlapCount);
	ReadBytes(g_Level.Overlaps.data(), overlapCount * sizeof(OVERLAP));

	// Read zones
	int zoneGroupCount = ReadCount(CUBE(1024));
	TENLog("Zone group count: " + std::to_string(zoneGroupCount), LogLevel::Info);

	for (int i = 0; i < 2; i++)
	{
		for (int j = 0; j < zoneGroupCount; j++)
		{
			if (j >= (int)ZoneType::MaxZone)
			{
				int excessiveZoneGroups = zoneGroupCount - j + 1;
				TENLog("Level file contains extra pathfinding data, number of excessive zone groups is " + 
					std::to_string(excessiveZoneGroups) + ". These zone groups will be ignored.", LogLevel::Warning);
				CurrentDataPtr += boxCount * sizeof(int);
			}
			else
			{
				g_Level.Zones[j][i].resize(boxCount);
				ReadBytes(g_Level.Zones[j][i].data(), boxCount * sizeof(int));
			}
		}
	}

	// By default all blockable boxes are blocked
	for (int i = 0; i < boxCount; i++)
	{
		if (g_Level.PathfindingBoxes[i].flags & BLOCKABLE)
			g_Level.PathfindingBoxes[i].flags |= BLOCKED;
	}
}

void LoadMirrors()
{
	int mirrorCount = ReadCount();
	TENLog("Mirror count: " + std::to_string(mirrorCount), LogLevel::Info);
	g_Level.Mirrors.reserve(mirrorCount);

	for (int i = 0; i < mirrorCount; i++)
	{
		auto& mirror = g_Level.Mirrors.emplace_back();

		mirror.RoomNumber = ReadInt16(); // TODO: Write Int32 to level instead. Short isn't used for room numbers anymore.
		mirror.Plane.x = ReadFloat();
		mirror.Plane.y = ReadFloat();
		mirror.Plane.z = ReadFloat();
		mirror.Plane.w = ReadFloat();

		mirror.ReflectPlayer = ReadBool();
		mirror.ReflectMoveables = ReadBool();
		mirror.ReflectStatics = ReadBool();
		mirror.ReflectSprites = ReadBool();
		mirror.ReflectLights = ReadBool();
		mirror.Enabled = true;

		mirror.ReflectionMatrix = Matrix::CreateReflection(mirror.Plane);
	}
}

void LoadMaterialDefinitions()
{
	int materialDefinitionCount = ReadCount();
	TENLog("Material definition count: " + std::to_string(materialDefinitionCount), LogLevel::Info);

	ResetMaterialPropertyDefinitions();

	for (int i = 0; i < materialDefinitionCount; i++)
	{
		auto materialType = (TextureMaterialType)ReadInt32();
		MaterialPropertyDefinitions definitions = {};

		for (int j = 0; j < MaterialData::PropertyCount; j++)
		{
			auto& definition = definitions[j];
			definition.SetName(ReadString());
			definition.Type = (MaterialPropertyType)ReadInt32();
		}

		SetMaterialPropertyDefinitions(materialType, definitions);
	}
}

void LoadMaterials()
{
	int materialCount = ReadCount();
	TENLog("Material count: " + std::to_string(materialCount), LogLevel::Info);
	g_Level.Materials.reserve(materialCount);

	for (int i = 0; i < materialCount; i++)
	{
		auto& material = g_Level.Materials.emplace_back();

		material.SetName(ReadString());
		material.Type = (TextureMaterialType)ReadInt32();
		material.ResetProperties();
		g_GameScriptEntities->AddName(material.Name, material);

		material.HasNormalMap = ReadBool();
		material.HasHeightMap = ReadBool();
		material.HasAmbientOcclusionMap = ReadBool();
		material.HasRoughnessMap = ReadBool();
		material.HasSpecularMap = ReadBool();
		material.HasEmissiveMap = ReadBool();
	}
}

bool LoadLevelFile(int levelIndex)
{
	const auto& level = *g_GameFlow->GetLevel(levelIndex);

	auto assetDir = g_GameFlow->GetGameDir();
	auto levelPath = assetDir + level.FileName;

	bool isDummyLevel = false;

	if (!std::filesystem::is_regular_file(levelPath))
	{
		if (levelIndex == 0)
		{
			levelPath = assetDir + DUMMY_LEVEL_NAME;
			g_Platform->CreateDummyTitleLevel(levelPath);
			TENLog("Title level file not found, using dummy level.", LogLevel::Info);
			isDummyLevel = true;
		}
		else
		{
			TENLog("Level file not found: " + levelPath, LogLevel::Error);
			return false;
		}
	}

	if (!isDummyLevel)
		TENLog("Loading level file: " + levelPath, LogLevel::Info);

	auto timestamp  = std::filesystem::last_write_time(levelPath);
	bool fastReload = (g_GameFlow->GetSettings()->System.FastReload &&
						levelIndex == CurrentLevel && timestamp == LastLevelTimestamp && levelPath == LastLevelFilePath);

	// If fast reload is in action, draw last game frame instead of loading screen.
	auto loadingScreenPath = assetDir + level.LoadScreenFileName;
	g_Renderer.SetLoadingScreen(fastReload ? std::string{} : loadingScreenPath);

	BackupLara();
	StopAllSounds();
	CleanUp();
	FreeLevel(fastReload);
	
	LevelLoadTask = std::async(std::launch::async, LoadLevel, levelPath, fastReload);
	bool loadSuccess = LevelLoadTask.get();

	if (loadSuccess && isDummyLevel)
		std::filesystem::remove(levelPath);

	return loadSuccess;
}

void LoadSprites()
{
	int spriteCount = ReadCount();
	g_Level.Sprites.resize(spriteCount);

	TENLog("Sprite count: " + std::to_string(spriteCount), LogLevel::Info);

	for (int i = 0; i < spriteCount; i++)
	{
		auto* spr = &g_Level.Sprites[i];
		spr->tile = ReadInt32();
		spr->x1 = ReadFloat();
		spr->y1 = ReadFloat();
		spr->x2 = ReadFloat();
		spr->y2 = ReadFloat();
		spr->x3 = ReadFloat();
		spr->y3 = ReadFloat();
		spr->x4 = ReadFloat();
		spr->y4 = ReadFloat();
	}

	int spriteSeqCount = ReadCount();

	TENLog("Sprite sequence count: " + std::to_string(spriteSeqCount), LogLevel::Info);

	for (int i = 0; i < spriteSeqCount; i++)
	{
		int spriteID = ReadInt32();
		short negLength = ReadInt16();
		short offset = ReadInt16();
		if (spriteID >= ID_NUMBER_OBJECTS)
		{
			Statics[spriteID - ID_NUMBER_OBJECTS].meshNumber = offset;
		}
		else
		{
			Objects[spriteID].nmeshes = negLength;
			Objects[spriteID].meshIndex = offset;
			Objects[spriteID].loaded = true;

			SpriteSequencesIds.push_back(spriteID);
		}
	}
}

void GetCarriedItems()
{
	for (int i = 0; i < g_Level.NumItems; ++i)
		g_Level.Items[i].CarriedItem = NO_VALUE;

	for (int i = 0; i < g_Level.NumItems; ++i)
	{
		auto& item = g_Level.Items[i];
		const auto& object = Objects[item.ObjectNumber];

		if (object.intelligent ||
			(item.ObjectNumber >= ID_SEARCH_OBJECT1 && item.ObjectNumber <= ID_SEARCH_OBJECT4) ||
			(item.ObjectNumber == ID_SARCOPHAGUS))
		{
			for (int linkNumber : g_Level.Rooms[item.RoomNumber].itemNumbers)
			{
				auto& item2 = g_Level.Items[linkNumber];

				// Skip items already claimed by a carrier (or duplicate list entries).
				if (item2.RoomNumber == NO_VALUE)
					continue;

				if (abs(item2.Pose.Position.x - item.Pose.Position.x) < CLICK(2) &&
					abs(item2.Pose.Position.z - item.Pose.Position.z) < CLICK(2) &&
					abs(item2.Pose.Position.y - item.Pose.Position.y) < CLICK(1))
				{
					bool isSearchObjectWithExplosion = !object.intelligent && (item2.ObjectNumber == ID_EXPLOSION || item2.ObjectNumber == ID_GRENADE);

					if (Objects[item2.ObjectNumber].isPickup || isSearchObjectWithExplosion)
					{
						item2.CarriedItem = item.CarriedItem;
						item.CarriedItem = linkNumber;
						RemoveDrawnItem(linkNumber);

						if (!isSearchObjectWithExplosion)
							item2.RoomNumber = NO_VALUE;
					}
				}
			}
		}
	}
}

// Customize the AI behaviur of enemies placing AI objects on the same square
void GetAIPickups()
{
	for (int i = 0; i < g_Level.NumItems; ++i)
	{
		auto* item = &g_Level.Items[i];
		if (Objects[item->ObjectNumber].intelligent)
		{
			item->AIBits = 0;

			for (int number = 0; number < g_Level.AIObjects.size(); ++number)
			{
				auto* object = &g_Level.AIObjects[number];

				if (abs(object->pos.Position.x - item->Pose.Position.x) < CLICK(2) &&
					abs(object->pos.Position.z - item->Pose.Position.z) < CLICK(2) &&
					object->roomNumber == item->RoomNumber &&
					object->objectNumber < ID_AI_PATROL2)
				{
					item->AIBits |= (1 << (object->objectNumber - ID_AI_GUARD)) & 0x1F;
					item->ItemFlags[3] = object->triggerFlags;

					if (object->objectNumber != ID_AI_PATROL1)
						object->roomNumber = NO_VALUE;
				}
			}

			if (item->Data.is<CreatureInfo>())
			{
				auto* creature = GetCreatureInfo(item);
				creature->Tosspad |= item->AIBits << 8 | (char)item->ItemFlags[3];
			}
		}
	}
}

void BuildOutsideRoomsTable()
{
	for (int x = 0; x < OUTSIDE_SIZE; x++)
	{
		for (int z = 0; z < OUTSIDE_SIZE; z++)
			OutsideRoomTable[x][z].clear();
	}

	for (int i = 0; i < g_Level.Rooms.size(); i++)
	{
		auto* room = &g_Level.Rooms[i];

		int rx = (room->Position.x / BLOCK(1));
		int rz = (room->Position.z / BLOCK(1));

		for (int x = 0; x < OUTSIDE_SIZE; x++)
		{
			if (x < (rx + 1) || x > (rx + room->XSize - 2))
				continue;

			for (int z = 0; z < OUTSIDE_SIZE; z++)
			{
				if (z < (rz + 1) || z > (rz + room->ZSize - 2))
					continue;

				OutsideRoomTable[x][z].push_back(i);
			}
		}
	}
}
