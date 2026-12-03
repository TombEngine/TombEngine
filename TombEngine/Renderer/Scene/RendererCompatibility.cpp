#include "framework.h"
#include "Renderer/Renderer.h"

#include <execution>
#include <numeric>
#include <stack>
#include <tuple>

#include "Game/control/control.h"
#include "Game/effects/Decal.h"
#include "Game/effects/hair.h"
#include "Game/Lara/lara_struct.h"
#include "Game/savegame.h"
#include "Game/Setup.h"
#include "Objects/Generic/Object/objects.h"
#include "Renderer/Backend/SceneRenderer.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Scripting/Include/ScriptInterfaceLevel.h"
#include "Specific/clock.h"
#include "Specific/level.h"

using namespace TEN::Effects::Decal;
using namespace TEN::Effects::Hair;

// Level load: converts the level data of g_Level (rooms, moveables, statics, sprites, animated textures, lights)
// into renderer structures and packed vertex/index arrays, then hands them to the scene renderer as a
// Backend::LevelGeometry. Also fixes up player skin joints and hair vertices so they weld to the skin mesh.

namespace TEN::Renderer
{
	// Splits the polygons of a room bucket into compact chunks by recursive median splits along the longest axis of
	// their centres, so large rooms are culled per chunk instead of as a whole.
	static std::vector<std::vector<const POLYGON*>> GetPolygonChunks(const RoomData& room, const BUCKET& bucket)
	{
		constexpr auto CHUNK_POLYGONS_MAX = 1024;

		auto polygons = std::vector<const POLYGON*>{};
		auto centres = std::vector<Vector3>{};
		polygons.reserve(bucket.polygons.size());
		centres.reserve(bucket.polygons.size());
		for (const auto& polygon : bucket.polygons)
		{
			polygons.push_back(&polygon);
			centres.push_back((room.positions[polygon.indices[0]] + room.positions[polygon.indices[1]] + room.positions[polygon.indices[2]]) / 3.0f);
		}

		auto order = std::vector<int>(polygons.size());
		std::iota(order.begin(), order.end(), 0);

		auto chunks = std::vector<std::vector<const POLYGON*>>{};
		auto ranges = std::stack<std::pair<int, int>>{};
		ranges.push({ 0, (int)order.size() });
		while (!ranges.empty())
		{
			auto [start, end] = ranges.top();
			ranges.pop();

			if ((end - start) <= CHUNK_POLYGONS_MAX)
			{
				auto& chunk = chunks.emplace_back();
				chunk.reserve(end - start);
				for (int i = start; i < end; i++)
					chunk.push_back(polygons[order[i]]);

				continue;
			}

			auto boundsMin = Vector3(FLT_MAX);
			auto boundsMax = Vector3(-FLT_MAX);
			for (int i = start; i < end; i++)
			{
				boundsMin = Vector3::Min(boundsMin, centres[order[i]]);
				boundsMax = Vector3::Max(boundsMax, centres[order[i]]);
			}

			auto size = boundsMax - boundsMin;
			int axis = (size.x >= size.y && size.x >= size.z) ? 0 : ((size.y >= size.z) ? 1 : 2);
			int middle = (start + end) / 2;
			std::nth_element(order.begin() + start, order.begin() + middle, order.begin() + end, [&](int a, int b)
			{
				const auto& left = centres[a];
				const auto& right = centres[b];
				return ((axis == 0) ? (left.x < right.x) : ((axis == 1) ? (left.y < right.y) : (left.z < right.z)));
			});

			ranges.push({ middle, end });
			ranges.push({ start, middle });
		}

		return chunks;
	}

	// Builds all renderer data of the loaded level and uploads it through Backend::g_SceneRenderer.LoadLevel().
	bool Renderer::PrepareDataForTheRenderer()
	{
		TENLog("Preparing renderer...", LogLevel::Info);

		// Reset per-level state and allocate item and effect pools.
		_skinVertexBackups.clear();

		_moveableObjects.resize(ID_NUMBER_OBJECTS);
		_rooms.resize(g_Level.Rooms.size());

		_meshes.clear();

		_dynamicLightList = 0;
		for (auto& dynamicLightList : _dynamicLights)
			dynamicLightList.clear();

		// Pools are indexed by item number and sized for the items spawned at runtime too, so they never reallocate during play
		// (pointers to their elements are kept in room draw lists).
		int allocatedItemSize = (int)g_Level.Items.size() + MAX_SPAWNED_ITEM_COUNT;

		auto item = RendererItem();
		_items = std::vector<RendererItem>(allocatedItemSize, item);
		_effects = std::vector<RendererEffect>(allocatedItemSize, RendererEffect());

		TENLog("Allocated renderer object memory.", LogLevel::Info);

		// Animated texture sets; NormalizedUV maps each frame corner to 0 or 1 within the frame bounds.
		std::transform(g_Level.AnimatedTexturesSequences.begin(), g_Level.AnimatedTexturesSequences.end(), std::back_inserter(_animatedTextureSets), [](ANIMATED_TEXTURES_SEQUENCE& sequence)
		{  
			RendererAnimatedTextureSet set{};

			set.Type = (AnimatedTextureType)sequence.Type;
			set.Fps = sequence.Fps;
			set.UVRotateSpeed = sequence.UVRotateSpeed;
			set.UVRotateDirection = sequence.UVRotateDirection;

			std::transform(sequence.Frames.begin(), sequence.Frames.end(), std::back_inserter(set.Textures), [](ANIMATED_TEXTURES_FRAME& frm)
			{
				RendererAnimatedTexture tex{};

				tex.UV[0].x = frm.x1;
				tex.UV[0].y = frm.y1;
				tex.UV[1].x = frm.x2;
				tex.UV[1].y = frm.y2;
				tex.UV[2].x = frm.x3;
				tex.UV[2].y = frm.y3;
				tex.UV[3].x = frm.x4;
				tex.UV[3].y = frm.y4;

				float UMin = std::min({ tex.UV[0].x, tex.UV[1].x, tex.UV[2].x, tex.UV[3].x });
				float VMin = std::min({ tex.UV[0].y, tex.UV[1].y, tex.UV[2].y, tex.UV[3].y });
				float UMax = std::max({ tex.UV[0].x, tex.UV[1].x, tex.UV[2].x, tex.UV[3].x });
				float VMax = std::max({ tex.UV[0].y, tex.UV[1].y, tex.UV[2].y, tex.UV[3].y });

				for (int i = 0; i < 4; ++i)
				{
					tex.NormalizedUV[i].x = round((tex.UV[i].x - UMin) / (UMax - UMin));
					tex.NormalizedUV[i].y = round((tex.UV[i].y - VMin) / (VMax - VMin));
				}

				return tex;
			});

			return set;
		});

		if (_animatedTextureSets.size() > 0)
			TENLog("Generated " + std::to_string(_animatedTextureSets.size()) + " animated texture sets.", LogLevel::Info);

		// Rooms: count geometry first so the room vertex and index arrays are allocated once.
		int totalVertices = 0;
		int totalIndices = 0;
		for (auto& room : g_Level.Rooms)
			for (auto& bucket : room.buckets)
			{ 
				totalVertices += bucket.numQuads * 4 + bucket.numTriangles * 3;
				totalIndices += bucket.numQuads * 6 + bucket.numTriangles * 3;
			}

		if (!totalVertices || !totalIndices)
			throw std::runtime_error("Level has no textured room geometry.");

		_roomsVertices.resize(totalVertices);
		_roomsIndices.resize(totalIndices);

		TENLog("Loaded total " + std::to_string(totalVertices) + " room vertices.", LogLevel::Info);

		int lastVertex = 0;
		int lastIndex = 0;

		TENLog("Preparing room data...", LogLevel::Info);

		for (int i = 0; i < g_Level.Rooms.size(); i++)
		{
			auto& room = g_Level.Rooms[i];
			auto& rendererRoom = _rooms[i];

			rendererRoom.RoomNumber = i;
			rendererRoom.AmbientLight = Vector4(room.ambient.x, room.ambient.y, room.ambient.z, 1.0f);
			rendererRoom.ItemsToDraw.reserve(MAX_ITEMS_DRAW);
			rendererRoom.Decals.reserve(Decal::COUNT_MAX);

			// Bounds exclude the outer wall sectors and are padded by one click vertically.
			auto boxMin = Vector3(room.Position.x + BLOCK(1), room.TopHeight - CLICK(1), room.Position.z + BLOCK(1));
			auto boxMax = Vector3(room.Position.x + (room.XSize - 1) * BLOCK(1), room.BottomHeight + CLICK(1), room.Position.z + (room.ZSize - 1) * BLOCK(1));
			auto center = (boxMin + boxMax) / 2.0f;
			auto extents = boxMax - center;
			rendererRoom.BoundingBox = BoundingBox(center, extents);

			rendererRoom.Neighbors.clear();
			for (int j : room.NeighborRoomNumbers)
			{
				if (g_Level.Rooms[j].Active())
					rendererRoom.Neighbors.push_back(j);
			}

			// Portals in world space, used by CheckPortal during room culling.
			if (!room.Portals.empty())
			{
				rendererRoom.Doors.resize((int)room.Portals.size());

				for (int j = 0; j < room.Portals.size(); j++)
				{
					const auto& portal = room.Portals[j];
					auto& rendererDoor = rendererRoom.Doors[j];

					rendererDoor.RoomNumber = portal.RoomNumber;
					rendererDoor.Normal = portal.Normal;

					for (int k = 0; k < 4; k++)
					{
						rendererDoor.AbsoluteVertices[k] = Vector4(
							room.Position.x + portal.Vertices[k].x,
							room.Position.y + portal.Vertices[k].y,
							room.Position.z + portal.Vertices[k].z,
							1.0f);
					}
				}
			}

			if (room.mesh.size() != 0)
			{
				rendererRoom.Statics.resize(room.mesh.size());

				for (int l = 0; l < (int)room.mesh.size(); l++)
				{
					auto& rendererStatic = rendererRoom.Statics[l];
					auto& nativeStatic = room.mesh[l];

					rendererStatic.IsUpdatePending = true;

					rendererStatic.ObjectNumber = nativeStatic.Slot;
					rendererStatic.RoomNumber = nativeStatic.RoomNumber;
					rendererStatic.Color = nativeStatic.Color;
					rendererStatic.AmbientLight = rendererRoom.AmbientLight;
					// Previous pose starts equal to the current one, so a static does not interpolate on its first frame.
					rendererStatic.Pose =
					rendererStatic.PrevPose = nativeStatic.Pose;
					rendererStatic.OriginalSphere = Statics[rendererStatic.ObjectNumber].visibilityBox.ToLocalBoundingSphere();

					rendererStatic.Update(g_FrameClock.GetInterpolationFactor());
				}
			}

			if (room.positions.empty())
				continue;

			// Room geometry: vertices are stored in world space, quads are split into two triangles.
			for (auto& levelBucket : room.buckets)
			{
				for (const auto& chunk : GetPolygonChunks(room, levelBucket))
				{
					RendererBucket bucket{};

					bucket.Animated = levelBucket.animated;
					bucket.BlendMode = (BlendMode)levelBucket.blendMode;
					bucket.MaterialIndex = levelBucket.materialIndex;
					bucket.Texture = levelBucket.texture;
					bucket.StartVertex = lastVertex;
					bucket.StartIndex = lastIndex;
					bucket.BoundsMin = Vector3(FLT_MAX);
					bucket.BoundsMax = Vector3(-FLT_MAX);

					for (const auto* polyPtr : chunk)
					{
						const auto& poly = *polyPtr;
						bucket.NumVertices += (int)poly.indices.size();
						bucket.NumIndices += (poly.shape == 0) ? 6 : 3;

						RendererPolygon newPoly;

						newPoly.Shape = poly.shape;

						newPoly.Centre = (
							room.positions[poly.indices[0]] +
							room.positions[poly.indices[1]] +
							room.positions[poly.indices[2]]) / 3.0f;

						newPoly.Centre += room.Position.ToVector3();

						int baseVertices = lastVertex;
						for (int k = 0; k < poly.indices.size(); k++)
						{
							Vertex* vertex = &_roomsVertices[lastVertex];
							int index = poly.indices[k];

							vertex->Position.x = room.Position.x + room.positions[index].x;
							vertex->Position.y = room.Position.y + room.positions[index].y;
							vertex->Position.z = room.Position.z + room.positions[index].z;

							bucket.BoundsMin = Vector3::Min(bucket.BoundsMin, vertex->Position);
							bucket.BoundsMax = Vector3::Max(bucket.BoundsMax, vertex->Position);

							vertex->Normal = PackVector3(poly.normals[k]);
							vertex->UV = poly.textureCoordinates[k];
							vertex->Color = VectorColorToRGBA(Vector4(room.colors[index].x, room.colors[index].y, room.colors[index].z, 1.0f));
							vertex->Tangent = PackVector3(poly.tangents[k]);
							vertex->FaceNormal = PackVector3(poly.normal);

							// Per vertex hash from the position, packed with the animation frame offset and the original vertex index.
							const unsigned long long primes[]{ 73856093ULL, 19349663ULL, 83492791ULL };
							unsigned int hash = (unsigned int)std::hash<float>{}
							((vertex->Position.x) * primes[0]) ^
								((unsigned int)std::hash<float>{}(vertex->Position.y)* primes[1]) ^
								(unsigned int)std::hash<float>{}(vertex->Position.z)* primes[2];

							vertex->AnimationFrameOffsetIndexHash = PackAnimationFrameOffsetIndexHash(poly.animatedFrame, index, hash);
							vertex->Effects = PackEffectsAndIndexInPoly(room.effects[index], poly.shineStrength, k);

							lastVertex++;
						}

						// Quads (shape 0) become two triangles, (0, 1, 3) and (2, 3, 1); triangles keep their three vertices.
						if (poly.shape == 0)
						{
							newPoly.BaseIndex = lastIndex;

							_roomsIndices[lastIndex + 0] = baseVertices + 0;
							_roomsIndices[lastIndex + 1] = baseVertices + 1;
							_roomsIndices[lastIndex + 2] = baseVertices + 3;
							_roomsIndices[lastIndex + 3] = baseVertices + 2;
							_roomsIndices[lastIndex + 4] = baseVertices + 3;
							_roomsIndices[lastIndex + 5] = baseVertices + 1;

							lastIndex += 6;
						}
						else
						{
							newPoly.BaseIndex = lastIndex;

							_roomsIndices[lastIndex + 0] = baseVertices + 0;
							_roomsIndices[lastIndex + 1] = baseVertices + 1;
							_roomsIndices[lastIndex + 2] = baseVertices + 2;

							lastIndex += 3;
						}

						bucket.Polygons.push_back(newPoly);
					}

					rendererRoom.Buckets.push_back(bucket);
				}
			}

			// Room lights; level light types are 0 = sun, 1 = point, 2 = spot, 3 = shadow, 4 = fog bulb.
			if (room.lights.size() != 0)
			{
				rendererRoom.Lights.resize(room.lights.size());

				for (int l = 0; l < room.lights.size(); l++)
				{
					RendererLight* light = &rendererRoom.Lights[l];
					RoomLightData* oldLight = &room.lights[l];

					if (oldLight->type == 0)
					{
						light->Color = Vector3(oldLight->r, oldLight->g, oldLight->b) * oldLight->intensity;
						light->Intensity = oldLight->intensity;
						light->Direction = Vector3(oldLight->dx, oldLight->dy, oldLight->dz);
						light->CastShadows = oldLight->castShadows;
						light->Type = LightType::Sun;
						light->Luma = Luma(light->Color);
					}
					else if (oldLight->type == 1)
					{
						light->Position = Vector3(oldLight->x, oldLight->y, oldLight->z);
						light->Color = Vector3(oldLight->r, oldLight->g, oldLight->b) * oldLight->intensity;
						light->Intensity = oldLight->intensity;
						light->In = oldLight->in;
						light->Out = oldLight->out;
						light->CastShadows = oldLight->castShadows;
						light->Type = LightType::Point;
						light->Luma = Luma(light->Color);
					}
					else if (oldLight->type == 3)
					{
						light->Position = Vector3(oldLight->x, oldLight->y, oldLight->z);
						light->Color = Vector3(oldLight->r, oldLight->g, oldLight->b) * oldLight->intensity;
						light->Intensity = oldLight->intensity;
						light->In = oldLight->in;
						light->Out = oldLight->out;
						light->CastShadows = false;
						light->Type = LightType::Shadow;
						light->Luma = Luma(light->Color);
					}
					else if (oldLight->type == 2)
					{
						light->Position = Vector3(oldLight->x, oldLight->y, oldLight->z);
						light->Color = Vector3(oldLight->r, oldLight->g, oldLight->b) * oldLight->intensity;
						light->Intensity = oldLight->intensity;
						light->Direction = Vector3(oldLight->dx, oldLight->dy, oldLight->dz);
						light->In = oldLight->length;     
						light->Out = oldLight->cutoff;
						light->InRange = oldLight->in;
						light->OutRange = oldLight->out;
						light->CastShadows = oldLight->castShadows;
						light->Type = LightType::Spot;
						light->Luma = Luma(light->Color);
					}
					else if (oldLight->type == 4)
					{  
						light->Position = Vector3(oldLight->x, oldLight->y, oldLight->z);
						light->Color = Vector3(oldLight->r, oldLight->g, oldLight->b);
						light->Intensity = oldLight->intensity;
						light->In = oldLight->in;
						light->Out = oldLight->out;
						light->Type = LightType::FogBulb;
						light->Luma = Luma(light->Color);
					} 

					light->RoomNumber = i;
					light->AffectNeighbourRooms = light->Type != LightType::Sun;

					oldLight++;
				}
			}
		}

		// Each room is independent, so the buckets are sorted in parallel. Sorting only affects the draw order of the buckets,
		// the vertex and index ranges stay valid.
		// Sort room buckets by blend mode, then texture.
		std::for_each(std::execution::par_unseq,
			_rooms.begin(),
			_rooms.end(),
			[](RendererRoom& room)
			{
				std::sort(
					room.Buckets.begin(),
					room.Buckets.end(),
					[](RendererBucket& a, RendererBucket& b)
					{
						if (a.BlendMode == b.BlendMode)
							return (a.Texture < b.Texture);
						else
							return (a.BlendMode < b.BlendMode);
					}
				);
			}
		);

		TENLog("Preparing object data...", LogLevel::Info);

		bool isSkinPresent = false;

		// Moveables: count geometry of all meshes, including skin meshes.
		totalVertices = 0;
		totalIndices = 0;
		for (int i = 0; i < MoveablesIds.size(); i++)
		{
			int objNum = MoveablesIds[i];
			ObjectInfo* obj = &Objects[objNum];

			// The skin mesh, if any, is stored after the regular meshes of the object.
			int meshCount = (obj->skinIndex == NO_VALUE) ? obj->nmeshes : obj->nmeshes + 1;
			for (int j = 0; j < meshCount; j++)
			{
				MESH* mesh = &g_Level.Meshes[obj->meshIndex + j];

				for (auto& bucket : mesh->buckets)
				{
					totalVertices += bucket.numQuads * 4 + bucket.numTriangles * 3;
					totalIndices += bucket.numQuads * 6 + bucket.numTriangles * 3;
				}
			}
		}
		_moveablesVertices.resize(totalVertices);
		_moveablesIndices.resize(totalIndices);

		// Convert moveable meshes and build their skeletons.
		lastVertex = 0;
		lastIndex = 0;
		for (int i = 0; i < MoveablesIds.size(); i++)
		{
			int objNum = MoveablesIds[i];
			ObjectInfo *obj = &Objects[objNum];

			if (obj->nmeshes > 0)
			{
				_moveableObjects[MoveablesIds[i]] = RendererObject();
				RendererObject& moveable = *_moveableObjects[MoveablesIds[i]];
				moveable.Id = MoveablesIds[i];
				moveable.Hidden = obj->Hidden;
				moveable.ShadowType = obj->shadowType;

				for (int j = 0; j < obj->nmeshes; j++)
				{
					// HACK: mesh pointer 0 is the placeholder for Lara's body parts and is right hand with pistols
					// We need to override the bone index because the engine will take mesh 0 while drawing pistols anim,
					// and vertices have bone index 0 and not 10.
					auto* mesh = GetRendererMeshFromTrMesh(
						&moveable,
						&g_Level.Meshes[obj->meshIndex + j],
						j, MoveablesIds[i] == ID_LARA_SKIN_JOINTS,
						MoveablesIds[i] == ID_HAIR_PRIMARY || MoveablesIds[i] == ID_HAIR_SECONDARY, &lastVertex, &lastIndex);

					moveable.ObjectMeshes.push_back(mesh);
					_meshes.push_back(mesh);
				}

				if (obj->skinIndex != NO_VALUE)
				{
					// The skin mesh is not part of ObjectMeshes: it is reached through the skin index of the object.
					auto* mesh = GetRendererMeshFromTrMesh(&moveable, &g_Level.Meshes[obj->skinIndex], 0, false, false, &lastVertex, &lastIndex);
					_meshes.push_back(mesh);
				}

				for (int j = 0; j < obj->nmeshes; j++)
				{
					moveable.LinearizedBones.push_back(new RendererBone(j));
					moveable.AnimationTransforms.push_back(Matrix::Identity);
					moveable.BindPoseTransforms.push_back(Matrix::Identity);
				}

				// Build the bone tree from the level bone list: each entry holds an opcode and a link offset.
				// Opcode bits 0-1: 0 = link to the previous bone, 1 = pop parent, 2 = push parent, 3 = read parent from the
				// stack without popping it. Bits 2-4 are the extra rotation flags.
				if (obj->nmeshes > 1)
				{
					int* bone = &g_Level.Bones[obj->boneIndex];

					std::stack<RendererBone*> stack;

					RendererBone* currentBone = moveable.LinearizedBones[0];
					RendererBone* stackBone = moveable.LinearizedBones[0];

					for (int mi = 0; mi < obj->nmeshes - 1; mi++)
					{
						int j = mi + 1;

						int opcode = *(bone++);
						int linkX = *(bone++);
						int linkY = *(bone++);
						int linkZ = *(bone++);

						unsigned char flags = opcode & 0x1C;

						moveable.LinearizedBones[j]->ExtraRotationFlags = flags;

						switch (opcode & 0x03)
						{
						case 0:
							moveable.LinearizedBones[j]->Parent = currentBone;
							moveable.LinearizedBones[j]->Translation = Vector3(linkX, linkY, linkZ);
							currentBone->Children.push_back(moveable.LinearizedBones[j]);
							currentBone = moveable.LinearizedBones[j];
							break;

						case 1:
							if (stack.empty())
								continue;

							currentBone = stack.top();
							stack.pop();

							moveable.LinearizedBones[j]->Parent = currentBone;
							moveable.LinearizedBones[j]->Translation = Vector3(linkX, linkY, linkZ);
							currentBone->Children.push_back(moveable.LinearizedBones[j]);
							currentBone = moveable.LinearizedBones[j];
							break;

						case 2:
							stack.push(currentBone);

							moveable.LinearizedBones[j]->Translation = Vector3(linkX, linkY, linkZ);
							moveable.LinearizedBones[j]->Parent = currentBone;
							currentBone->Children.push_back(moveable.LinearizedBones[j]);
							currentBone = moveable.LinearizedBones[j];
							break;

						case 3:
							if (stack.empty())
								continue;

							RendererBone* theBone = stack.top();
							stack.pop();

							moveable.LinearizedBones[j]->Translation = Vector3(linkX, linkY, linkZ);
							moveable.LinearizedBones[j]->Parent = theBone;
							theBone->Children.push_back(moveable.LinearizedBones[j]);
							currentBone = moveable.LinearizedBones[j];
							stack.push(theBone);
							break;
						}
					}
				}

				for (int n = 0; n < obj->nmeshes; n++)
				{
					moveable.LinearizedBones[n]->Transform = Matrix::CreateTranslation(
						moveable.LinearizedBones[n]->Translation.x,
						moveable.LinearizedBones[n]->Translation.y,
						moveable.LinearizedBones[n]->Translation.z);
				}

				// The root is always bone 0; BuildHierarchy then fills the global transforms and the bind pose.
				moveable.Skeleton = moveable.LinearizedBones[0];
				BuildHierarchy(&moveable);

				// Fix player skin joints and hair units.
				if (MoveablesIds[i] == ID_LARA_SKIN_JOINTS)
				{
					BackupObjectVertices(ID_LARA_SKIN_JOINTS);
					isSkinPresent = true;

					auto& jointsMoveable = moveable;
					auto& skinMoveable = GetRendererObject(GAME_OBJECT_ID::ID_LARA_SKIN);
					ProcessSkinJoints(jointsMoveable, const_cast<RendererObject&>(skinMoveable), *obj);
				}
				else if ((MoveablesIds[i] == ID_HAIR_PRIMARY || MoveablesIds[i] == ID_HAIR_SECONDARY) && isSkinPresent)
				{
					BackupObjectVertices((GAME_OBJECT_ID)MoveablesIds[i]);
					bool isYoung = (g_GameFlow->GetLevel(CurrentLevel)->GetLaraType() == LaraType::Young);
					bool isSecond = isYoung && MoveablesIds[i] == ID_HAIR_SECONDARY;
					auto& skinMoveable = GetRendererObject(GAME_OBJECT_ID::ID_LARA_SKIN);
					ProcessHair((GAME_OBJECT_ID)MoveablesIds[i], const_cast<RendererObject&>(skinMoveable), isSecond);
				}
			}
		}

		// ID_BODY_PART is a virtual object with no meshes of its own: each instance borrows a single
		// mesh from the entity that spawned it (set per-instance in ItemInfo::Model.MeshIndex). It still
		// needs a renderer object, otherwise the item pipeline skips it entirely and no parts are drawn.
		// A single identity bone is enough since body parts have no animation.
		if (!_moveableObjects[ID_BODY_PART].has_value())
		{
			_moveableObjects[ID_BODY_PART] = RendererObject();
			auto& bodyPart = *_moveableObjects[ID_BODY_PART];
			bodyPart.Id = ID_BODY_PART;
			bodyPart.Hidden = false;
			bodyPart.ShadowType = ShadowMode::None;
			bodyPart.Skeleton = nullptr;
			bodyPart.AnimationTransforms.push_back(Matrix::Identity);
			bodyPart.BindPoseTransforms.push_back(Matrix::Identity);
		}


		TENLog("Preparing static mesh data...", LogLevel::Info);

		// Statics: one renderer object with a single mesh per static slot.
		totalVertices = 0;
		totalIndices = 0;
		for (const auto& staticObj : Statics)
		{
			const auto& mesh = g_Level.Meshes[staticObj.meshNumber];
			for (const auto& bucket : mesh.buckets)
			{
				totalVertices += (bucket.numQuads * 4) + (bucket.numTriangles * 3);
				totalIndices += (bucket.numQuads * 6) + (bucket.numTriangles * 3);
			}
		}

		_staticsVertices.resize(totalVertices);
		_staticsIndices.resize(totalIndices);

		lastVertex = 0;
		lastIndex = 0;
		for (const auto& staticObj : Statics)
		{
			auto newStaticObj = RendererObject();
			// Type 1 makes GetRendererMeshFromTrMesh write the mesh to the statics vertex and index arrays.
			newStaticObj.Type = 1;
			newStaticObj.Id = staticObj.ObjectNumber;

			auto& mesh = *GetRendererMeshFromTrMesh(&newStaticObj, &g_Level.Meshes[staticObj.meshNumber], 0, false, false, &lastVertex, &lastIndex);

			newStaticObj.ObjectMeshes.push_back(&mesh);
			_meshes.push_back(&mesh);

			_staticObjects.push_back(newStaticObj);
		}


		TENLog("Preparing sprite data...", LogLevel::Info);

		// Sprites: UVs and pixel size within their sprite page.
		_sprites.resize(g_Level.Sprites.size());

		for (int i = 0; i < g_Level.Sprites.size(); i++)
		{
			SPRITE *oldSprite = &g_Level.Sprites[i];
			_sprites[i] = RendererSprite();
			RendererSprite &sprite = _sprites[i];

			sprite.UV[0] = Vector2(oldSprite->x1, oldSprite->y1);
			sprite.UV[1] = Vector2(oldSprite->x2, oldSprite->y2);
			sprite.UV[2] = Vector2(oldSprite->x3, oldSprite->y3);
			sprite.UV[3] = Vector2(oldSprite->x4, oldSprite->y4);
			const auto& page = g_Level.SpritesTextures[oldSprite->tile];
			sprite.Width = round((oldSprite->x2 - oldSprite->x1) * (float)page.width + 1.0f);
			sprite.Height = round((oldSprite->y3 - oldSprite->y2) * (float)page.height + 1.0f);
		}

		// Hand the converted data to the scene renderer, which creates the GPU resources of the level.
		auto geometry = Backend::LevelGeometry{};
		geometry.RoomVertices = &_roomsVertices;
		geometry.RoomIndices = &_roomsIndices;
		geometry.Rooms = &_rooms;
		geometry.AnimatedTextureSets = &_animatedTextureSets;
		geometry.StaticVertices = &_staticsVertices;
		geometry.StaticIndices = &_staticsIndices;
		geometry.MoveableVertices = &_moveablesVertices;
		geometry.MoveableIndices = &_moveablesIndices;
		geometry.StaticObjects = &_staticObjects;
		geometry.MoveableObjects = &_moveableObjects;
		geometry.Meshes = &_meshes;
		geometry.Items = &_items;
		geometry.Sprites = &_sprites;
		Backend::g_SceneRenderer.LoadLevel(geometry);

		return true;
	}

	// Converts a level mesh into a RendererMesh, appending its vertices and indices to the moveable arrays
	// (obj->Type == 0) or the static arrays, and advancing lastVertex and lastIndex.
	RendererMesh* Renderer::GetRendererMeshFromTrMesh(RendererObject* obj, MESH* meshPtr, short boneIndex, int isJoints, int isHairs, int* lastVertex, int* lastIndex)
	{
		RendererMesh* mesh = new RendererMesh();

		mesh->Sphere = meshPtr->sphere;
		mesh->LightMode = meshPtr->lightMode;

		if (meshPtr->positions.empty())
			return mesh;

		mesh->Positions.resize(meshPtr->positions.size());
		for (int i = 0; i < meshPtr->positions.size(); i++)
			mesh->Positions[i] = meshPtr->positions[i];

		for (int n = 0; n < meshPtr->buckets.size(); n++)
		{
			BUCKET* levelBucket = &meshPtr->buckets[n];
			RendererBucket bucket{};
			bucket.Animated = levelBucket->animated;
			bucket.Texture = levelBucket->texture;
			bucket.BlendMode = (BlendMode)levelBucket->blendMode;
			bucket.MaterialIndex = levelBucket->materialIndex;
			bucket.StartVertex = *lastVertex;
			bucket.StartIndex = *lastIndex;
			bucket.NumVertices = levelBucket->numQuads * 4 + levelBucket->numTriangles * 3;
			bucket.NumIndices = levelBucket->numQuads * 6 + levelBucket->numTriangles * 3;
			bucket.BoundsMin = Vector3(FLT_MAX);
			bucket.BoundsMax = Vector3(-FLT_MAX);

			for (int p = 0; p < (int)levelBucket->polygons.size(); p++)
			{
				POLYGON* poly = &levelBucket->polygons[p];
				RendererPolygon newPoly;

				newPoly.Shape = poly->shape;
				newPoly.Centre = (
					meshPtr->positions[poly->indices[0]] +
					meshPtr->positions[poly->indices[1]] +
					meshPtr->positions[poly->indices[2]]) / 3.0f;

				int baseVertices = *lastVertex;

				for (int k = 0; k < (int)poly->indices.size(); k++)
				{
					Vertex vertex;
					int v = poly->indices[k];

					vertex.Position.x = meshPtr->positions[v].x;
					vertex.Position.y = meshPtr->positions[v].y;
					vertex.Position.z = meshPtr->positions[v].z;
					bucket.BoundsMin = Vector3::Min(bucket.BoundsMin, vertex.Position);
					bucket.BoundsMax = Vector3::Max(bucket.BoundsMax, vertex.Position);

					vertex.Normal = PackVector3(Vector3(poly->normals[k].x, poly->normals[k].y, poly->normals[k].z));
					vertex.Tangent = PackVector3(Vector3(poly->tangents[k].x, poly->tangents[k].y, poly->tangents[k].z));

					vertex.FaceNormal = PackVector3(poly->normal);

					vertex.UV.x = poly->textureCoordinates[k].x;
					vertex.UV.y = poly->textureCoordinates[k].y;

					vertex.Color = VectorColorToRGBA(Vector4(meshPtr->colors[v].x, meshPtr->colors[v].y, meshPtr->colors[v].z, 1.0f));

					vertex.BoneIndex  = meshPtr->boneIndices[v];
					vertex.BoneWeight = meshPtr->boneWeights[v];

					unsigned int hash = (unsigned int)std::hash<float>{}
						(vertex.Position.x) ^
						(unsigned int)std::hash<float>{}(vertex.Position.y) ^
						(unsigned int)std::hash<float>{}(vertex.Position.z);

					vertex.AnimationFrameOffsetIndexHash = PackAnimationFrameOffsetIndexHash(poly->animatedFrame, v, hash);	
					vertex.Effects = PackEffectsAndIndexInPoly(meshPtr->effects[v], poly->shineStrength, k);

					if (obj->Type == 0)
						_moveablesVertices[*lastVertex] = vertex;
					else
						_staticsVertices[*lastVertex] = vertex;

					*lastVertex = *lastVertex + 1;
				}

				if (poly->shape == 0)
				{
					newPoly.BaseIndex = *lastIndex;

					if (obj->Type == 0)
					{
						_moveablesIndices[newPoly.BaseIndex + 0] = baseVertices + 0;
						_moveablesIndices[newPoly.BaseIndex + 1] = baseVertices + 1;
						_moveablesIndices[newPoly.BaseIndex + 2] = baseVertices + 3;
						_moveablesIndices[newPoly.BaseIndex + 3] = baseVertices + 2;
						_moveablesIndices[newPoly.BaseIndex + 4] = baseVertices + 3;
						_moveablesIndices[newPoly.BaseIndex + 5] = baseVertices + 1;
					}
					else
					{
						_staticsIndices[newPoly.BaseIndex + 0] = baseVertices + 0;
						_staticsIndices[newPoly.BaseIndex + 1] = baseVertices + 1;
						_staticsIndices[newPoly.BaseIndex + 2] = baseVertices + 3;
						_staticsIndices[newPoly.BaseIndex + 3] = baseVertices + 2;
						_staticsIndices[newPoly.BaseIndex + 4] = baseVertices + 3;
						_staticsIndices[newPoly.BaseIndex + 5] = baseVertices + 1;
					}

					*lastIndex = *lastIndex + 6;
				}
				else
				{
					newPoly.BaseIndex = *lastIndex;

					if (obj->Type == 0)
					{
						_moveablesIndices[newPoly.BaseIndex + 0] = baseVertices + 0;
						_moveablesIndices[newPoly.BaseIndex + 1] = baseVertices + 1;
						_moveablesIndices[newPoly.BaseIndex + 2] = baseVertices + 2;
					}
					else
					{
						_staticsIndices[newPoly.BaseIndex + 0] = baseVertices + 0;
						_staticsIndices[newPoly.BaseIndex + 1] = baseVertices + 1;
						_staticsIndices[newPoly.BaseIndex + 2] = baseVertices + 2;
					}

					*lastIndex = *lastIndex + 3;
				}

				bucket.Polygons.push_back(newPoly);
			}

			mesh->Buckets.push_back(bucket);
		}

		return mesh;
	}

	// Welds the player skin joint vertices to the skin: a joint vertex matching a skin vertex of its bone or parent bone
	// takes its position, normal and bone; unmatched vertices are skinned half to the bone and half to its parent.
	void Renderer::ProcessSkinJoints(RendererObject& jointsMoveable, RendererObject& skinMoveable, ObjectInfo& jointsObj)
	{
		for (int j = 1; j < jointsObj.nmeshes; j++)
		{
			const auto* jointMesh = jointsMoveable.ObjectMeshes[j];
			const auto* jointBone = jointsMoveable.LinearizedBones[j];

			int bonesToCheck[2] = { jointBone->Parent->Index, j };

			for (int b1 = 0; b1 < jointMesh->Buckets.size(); b1++)
			{
				const auto* jointBucket = &jointMesh->Buckets[b1];

				for (int v1 = 0; v1 < jointBucket->NumVertices; v1++)
				{
					auto* jointVertex = &_moveablesVertices[jointBucket->StartVertex + v1];
					// A joint vertex is welded to the first skin vertex found within 1 unit, in world space of the bind pose, on its bone or
					// on the parent bone.
					bool isDone = false;

					for (int k = 0; k < 2; k++)
					{
						const auto* skinMesh = skinMoveable.ObjectMeshes[bonesToCheck[k]];
						const auto* skinBone = skinMoveable.LinearizedBones[bonesToCheck[k]];

						for (int b2 = 0; b2 < skinMesh->Buckets.size(); b2++)
						{
							const auto* skinBucket = &skinMesh->Buckets[b2];
							for (int v2 = 0; v2 < skinBucket->NumVertices; v2++)
							{
								auto* skinVertex = &_moveablesVertices[skinBucket->StartVertex + v2];

								int x1 = _moveablesVertices[jointBucket->StartVertex + v1].Position.x + jointBone->GlobalTranslation.x;
								int y1 = _moveablesVertices[jointBucket->StartVertex + v1].Position.y + jointBone->GlobalTranslation.y;
								int z1 = _moveablesVertices[jointBucket->StartVertex + v1].Position.z + jointBone->GlobalTranslation.z;

								int x2 = _moveablesVertices[skinBucket->StartVertex + v2].Position.x + skinBone->GlobalTranslation.x;
								int y2 = _moveablesVertices[skinBucket->StartVertex + v2].Position.y + skinBone->GlobalTranslation.y;
								int z2 = _moveablesVertices[skinBucket->StartVertex + v2].Position.z + skinBone->GlobalTranslation.z;

								if (abs(x1 - x2) < 2 && abs(y1 - y2) < 2 && abs(z1 - z2) < 2)
								{
									jointVertex->BoneIndex[0] = bonesToCheck[k];
									jointVertex->Position = skinVertex->Position;
									jointVertex->Normal = skinVertex->Normal;

									isDone = true;
									break;
								}
							}

							if (isDone) break;
						}

						if (isDone) break;
					}

					if (!isDone)
					{
						jointVertex->BoneIndex[0] = j;
						jointVertex->BoneWeight[0] = 0.5f * UCHAR_MAX;
						jointVertex->BoneIndex[1] = jointBone->Parent->Index;
						jointVertex->BoneWeight[1] = 0.5f * UCHAR_MAX;
					}
				}
			}
		}
	}

	// Welds hair unit vertices: the first segment attaches to the vertices of the skin root mesh listed in the hair
	// settings, the other segments to coincident vertices of the previous segment.
	void Renderer::ProcessHair(GAME_OBJECT_ID hairID, RendererObject& skinMoveable,	bool isSecond)
	{
		if (!_moveableObjects[hairID].has_value())
			return;

		auto* hairObj = &Objects[hairID];
		if (!hairObj->loaded)
			return;

		auto& hairMoveable = _moveableObjects[hairID].value();
		const auto& settings = g_GameFlow->GetSettings()->Hair;

		// Flatten skinned hairmesh vertices.
		if (hairObj->skinIndex != NO_VALUE)
		{
			const auto* hairMesh = GetMesh(hairObj->skinIndex);

			for (const auto& bucket : hairMesh->Buckets)
			{
				for (int v = 0; v < bucket.NumVertices; v++)
				{
					auto& vertex = _moveablesVertices[bucket.StartVertex + v];

					for (int w = 0; w < 4; w++)
					{
						if (vertex.BoneWeight[w] == 0)
							continue;

						auto offset = Vector3::Zero;

						for (int b = 1; b < vertex.BoneIndex[w]; b++)
							offset += GetJointOffset(hairID, b, true);

						vertex.Position += offset * (vertex.BoneWeight[w] / (float)UCHAR_MAX);
					}
				}
			}
		}

		bool isYoung = (g_GameFlow->GetLevel(CurrentLevel)->GetLaraType() == LaraType::Young);

		for (int j = 0; j < hairObj->nmeshes; j++)
		{
			const auto* currentMesh = hairMoveable.ObjectMeshes[j];
			const auto* currentBone = hairMoveable.LinearizedBones[j];

			for (const auto& currentBucket : currentMesh->Buckets)
			{
				for (int v1 = 0; v1 < currentBucket.NumVertices; v1++)
				{
					auto* currentVertex = &_moveablesVertices[currentBucket.StartVertex + v1];
					currentVertex->BoneIndex[0] = j + 1;

					if (j == 0)
					{
						const auto& vertices0 = isYoung ? settings[(int)PlayerHairType::YoungLeft].Indices :
							settings[(int)PlayerHairType::Normal].Indices;
						const auto& vertices1 = isYoung ? settings[(int)PlayerHairType::YoungRight].Indices :
							settings[(int)PlayerHairType::Normal].Indices;

						int rootMesh = HairUnit::GetRootMeshID(isSecond ? 1 : 0);
						const auto* parentMesh = skinMoveable.ObjectMeshes[rootMesh];

						int currentOriginalIndex = GetOriginalIndex(currentVertex->AnimationFrameOffsetIndexHash);

						if ((!isSecond && currentOriginalIndex >= vertices0.size()) ||
							(isSecond && currentOriginalIndex >= vertices1.size()))
						{
							continue;
						}

						for (int b2 = 0; b2 < parentMesh->Buckets.size(); b2++)
						{
							const auto* parentBucket = &parentMesh->Buckets[b2];
							for (int v2 = 0; v2 < parentBucket->NumVertices; v2++)
							{
								const auto* parentVertex = &_moveablesVertices[parentBucket->StartVertex + v2];
								int parentOriginalIndex = GetOriginalIndex(parentVertex->AnimationFrameOffsetIndexHash);

								if ((parentOriginalIndex == vertices1[currentOriginalIndex] && isSecond) ||
									(parentOriginalIndex == vertices0[currentOriginalIndex] && !isSecond))
								{
									currentVertex->BoneIndex[0] = 0;
									currentVertex->Position = parentVertex->Position;
									currentVertex->Normal = parentVertex->Normal;
								}
							}
						}
					}
					else
					{
						const auto* parentMesh = hairMoveable.ObjectMeshes[j - 1];
						const auto* parentBone = hairMoveable.LinearizedBones[j - 1];

						for (int b2 = 0; b2 < parentMesh->Buckets.size(); b2++)
						{
							const auto* parentBucket = &parentMesh->Buckets[b2];
							for (int v2 = 0; v2 < parentBucket->NumVertices; v2++)
							{
								auto* parentVertex = &_moveablesVertices[parentBucket->StartVertex + v2];

								int x1 = _moveablesVertices[currentBucket.StartVertex + v1].Position.x + currentBone->GlobalTranslation.x;
								int y1 = _moveablesVertices[currentBucket.StartVertex + v1].Position.y + currentBone->GlobalTranslation.y;
								int z1 = _moveablesVertices[currentBucket.StartVertex + v1].Position.z + currentBone->GlobalTranslation.z;

								int x2 = _moveablesVertices[parentBucket->StartVertex + v2].Position.x + parentBone->GlobalTranslation.x;
								int y2 = _moveablesVertices[parentBucket->StartVertex + v2].Position.y + parentBone->GlobalTranslation.y;
								int z2 = _moveablesVertices[parentBucket->StartVertex + v2].Position.z + parentBone->GlobalTranslation.z;

								if (abs(x1 - x2) == 0 && abs(y1 - y2) == 0 && abs(z1 - z2) == 0)
								{
									currentVertex->BoneIndex[0] = j;
									currentVertex->Position = parentVertex->Position;
									currentVertex->Normal = parentVertex->Normal;
									break;
								}
							}
						}
					}
				}
			}
		}
	}

	// Re-run vertex matching for player skin joints and hair objects at runtime, then re-upload the vertex buffer.
	void Renderer::UpdatePlayerSkinVertices(GAME_OBJECT_ID skinID, GAME_OBJECT_ID skinJointsID, GAME_OBJECT_ID hairPrimaryID, GAME_OBJECT_ID hairSecondaryID)
	{
		if (!_moveableObjects[skinID].has_value() || !_moveableObjects[skinJointsID].has_value())
			return;

		// Restore original vertex data for objects that were previously processed.
		RestoreObjectVertices(skinJointsID);
		RestoreObjectVertices(hairPrimaryID);
		RestoreObjectVertices(hairSecondaryID);

		// Backup original vertex data for objects being processed for the first time.
		BackupObjectVertices(skinJointsID);
		BackupObjectVertices(hairPrimaryID);
		BackupObjectVertices(hairSecondaryID);

		auto& jointsMoveable = _moveableObjects[skinJointsID].value();
		auto& skinMoveable = _moveableObjects[skinID].value();
		auto* jointsObj = &Objects[skinJointsID];

		ProcessSkinJoints(jointsMoveable, skinMoveable, *jointsObj);

		bool isYoung = (g_GameFlow->GetLevel(CurrentLevel)->GetLaraType() == LaraType::Young);
		ProcessHair(hairPrimaryID, skinMoveable, false);
		ProcessHair(hairSecondaryID, skinMoveable, isYoung);

		// Re-upload modified vertex data to the GPU.
		Backend::g_SceneRenderer.UpdateMoveableVertices(_moveablesVertices);
	}

	// Saves the original moveable vertices of an object once, so the skin and hair welding can be redone.
	void Renderer::BackupObjectVertices(GAME_OBJECT_ID objectID)
	{
		if (_skinVertexBackups.count((int)objectID))
			return;

		if (!_moveableObjects[objectID].has_value())
			return;

		auto& moveable = _moveableObjects[objectID].value();
		auto& backup = _skinVertexBackups[(int)objectID];

		for (auto* mesh : moveable.ObjectMeshes)
		{
			for (auto& bucket : mesh->Buckets)
			{
				for (int v = 0; v < bucket.NumVertices; v++)
					backup.push_back(_moveablesVertices[bucket.StartVertex + v]);
			}
		}

		auto* obj = &Objects[objectID];
		if (obj->skinIndex != NO_VALUE)
		{
			auto* skinMesh = GetMesh(obj->skinIndex);
			for (auto& bucket : skinMesh->Buckets)
			{
				for (int v = 0; v < bucket.NumVertices; v++)
					backup.push_back(_moveablesVertices[bucket.StartVertex + v]);
			}
		}
	}

	// Restores the vertices saved by BackupObjectVertices.
	void Renderer::RestoreObjectVertices(GAME_OBJECT_ID objectID)
	{
		auto it = _skinVertexBackups.find((int)objectID);
		if (it == _skinVertexBackups.end())
			return;

		if (!_moveableObjects[objectID].has_value())
			return;

		auto& moveable = _moveableObjects[objectID].value();
		auto& backup = it->second;
		int idx = 0;

		for (auto* mesh : moveable.ObjectMeshes)
		{
			for (auto& bucket : mesh->Buckets)
			{
				for (int v = 0; v < bucket.NumVertices; v++)
					_moveablesVertices[bucket.StartVertex + v] = backup[idx++];
			}
		}

		auto* obj = &Objects[objectID];
		if (obj->skinIndex != NO_VALUE)
		{
			auto* skinMesh = GetMesh(obj->skinIndex);
			for (auto& bucket : skinMesh->Buckets)
			{
				for (int v = 0; v < bucket.NumVertices; v++)
					_moveablesVertices[bucket.StartVertex + v] = backup[idx++];
			}
		}
	}
}
