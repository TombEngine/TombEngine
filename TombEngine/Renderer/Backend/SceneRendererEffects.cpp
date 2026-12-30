// Mesh effects and gun flashes (not a frame pass of their own). During CollectObjects, effect meshes, gun shells,
// creature swarms and particle group meshes are queued and merged into instanced object draws, which the regular
// object passes then draw; muzzle flashes are collected separately and drawn additively near the end of the scene pass,
// after the sorted faces.

#include "framework.h"
#include "Renderer/Backend/SceneRenderer.h"

#include "Game/control/control.h"
#include "Game/effects/effects.h"
#include "Game/effects/ParticleGroup.h"
#include "Game/effects/tomb4fx.h"
#include "Game/itemdata/creature_info.h"
#include "Game/Lara/lara.h"
#include "Game/misc.h"
#include "Game/Setup.h"
#include "Objects/TR3/Entity/FishSwarm.h"
#include "Objects/TR4/Entity/Locust.h"
#include "Objects/TR4/Entity/tr4_beetle_swarm.h"
#include "Objects/TR5/Emitter/tr5_bats_emitter.h"
#include "Objects/TR5/Emitter/tr5_rats_emitter.h"
#include "Renderer/Backend/GpuTypes.h"
#include "Renderer/Scene/RenderView.h"
#include "Renderer/Structures/RendererEffect.h"
#include "Renderer/Structures/RendererItem.h"
#include "Renderer/Structures/RendererMesh.h"
#include "Renderer/Structures/RendererObject.h"
#include "Renderer/Structures/RendererPosedMesh.h"
#include "Renderer/Structures/RendererRoom.h"
#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"

using namespace TEN::Effects::ParticleGroups;
using namespace TEN::Entities::Creatures::TR3;
using namespace TEN::Renderer::RHI;
using namespace TEN::Renderer::Structures;

namespace TEN::Renderer::Backend
{
    // Light slice of a room's light list, built once per frame and shared by every instance in the room.
    void SceneRenderer::GetRoomLightSlice(int roomNumber, float interpolationFactor, int& lightOffset, int& lightCount)
    {
        if (roomNumber < 0 || roomNumber >= (int)_levelGeometry.Rooms->size())
        {
            lightOffset = lightCount = 0;
            return;
        }

        if ((int)_roomLightSlices.size() != (int)_levelGeometry.Rooms->size())
            _roomLightSlices.assign(_levelGeometry.Rooms->size(), std::pair<int, int>(NO_VALUE, 0));

        auto& slice = _roomLightSlices[roomNumber];
        if (slice.first == NO_VALUE)
        {
            // AddLights returns the count and writes the offset into the slice; the room is remembered to be invalidated
            // next frame.
            slice.second = AddLights((*_levelGeometry.Rooms)[roomNumber].LightsToDraw, interpolationFactor, NO_VALUE, NO_VALUE, 1.0f, slice.first);
            _roomLightSliceList.push_back(roomNumber);
        }

        lightOffset = slice.first;
        lightCount = slice.second;
    }

    // Defers one mesh instance until FlushMeshInstances, so instances of the same mesh can share a draw.
    void SceneRenderer::QueueMeshInstance(const RendererMesh& mesh, const Matrix& world, const Vector4& color, const Vector4& ambientLight,
                                         LightMode lightMode, int lightOffset, int lightCount, int roomNumber, bool isReflectable)
    {
        auto queued = QueuedMeshInstance{};
        queued.Mesh = &mesh;
        queued.RoomNumber = roomNumber;
        queued.IsReflectable = isReflectable;
        queued.Instance.World = world;
        queued.Instance.Color = color;
        queued.Instance.AmbientLight = ambientLight;
        queued.Instance.LightMode = (unsigned int)lightMode;
        queued.Instance.LightOffset = (unsigned int)lightOffset;
        queued.Instance.LightCount = (unsigned int)lightCount;
        _queuedMeshInstances.push_back(queued);
    }

    // Queued instances are grouped by mesh, so every mesh bucket becomes a single instanced draw: effects, swarms and
    // the rigid meshes of items, so identical items share their draws.
    void SceneRenderer::FlushMeshInstances()
    {
        // Only the grouping of equal meshes matters, not the order between different meshes.
        std::sort(_queuedMeshInstances.begin(), _queuedMeshInstances.end(),
            [](const QueuedMeshInstance& first, const QueuedMeshInstance& second) { return first.Mesh < second.Mesh; });

        int index = 0;
        int count = (int)_queuedMeshInstances.size();
        while (index < count)
        {
            const auto* mesh = _queuedMeshInstances[index].Mesh;
            int firstInstance = (int)(_instanceData.size() / sizeof(GpuObjectInstance));

            int runEnd = index;
            while (runEnd < count && _queuedMeshInstances[runEnd].Mesh == mesh)
            {
                const auto& queued = _queuedMeshInstances[runEnd];
                // Mirrors reflect these instances with the moveables of the mirror room.
                AppendInstance(queued.Instance, InstanceOrigin{ queued.RoomNumber, queued.IsReflectable ? InstanceCategory::Moveable : InstanceCategory::None });
                runEnd++;
            }

            AddMeshDraws(*mesh, firstInstance, runEnd - index);
            index = runEnd;
        }

        _queuedMeshInstances.clear();
    }

    // Mesh effects, gun shells, creature swarms and particle group meshes. Their sorted buckets are already in the
    // sorted list of the frontend.
    void SceneRenderer::CollectEffectMeshes(const RenderView& view, const FrameEnvironment& environment)
    {
        float interpolationFactor = environment.InterpolationFactor;

        // Invalidate the room light slices of the previous frame.
        for (int roomNumber : _roomLightSliceList)
            _roomLightSlices[roomNumber].first = NO_VALUE;

        _roomLightSliceList.clear();

        const auto& rooms = *_levelGeometry.Rooms;
        const auto& meshes = *_levelGeometry.Meshes;
        int lightOffset = 0;
        int lightCount = 0;

        // Projectile and debris-like effects owned by rooms.
        for (const auto* room : view.RoomsToDraw)
        {
            for (const auto* effect : room->EffectsToDraw)
            {
                const auto& object = Objects[effect->ObjectID];
                if (object.Hidden || !object.loaded || effect->Mesh == nullptr)
                    continue;

                lightCount = AddLights(effect->LightsToDraw, interpolationFactor, NO_VALUE, NO_VALUE, 1.0f, lightOffset);
                QueueMeshInstance(*effect->Mesh, effect->InterpolatedWorld, effect->Color, effect->AmbientLight, LightMode::Dynamic, lightOffset, lightCount,
                                  effect->RoomNumber);
            }
        }

        // Gun shells use the player's room ambient and light list.
        if (LaraItem != nullptr && _levelGeometry.Items != nullptr)
        {
            const auto& player = (*_levelGeometry.Items)[LaraItem->Index];
            const auto& playerRoom = rooms[LaraItem->RoomNumber];
            bool hasPlayerLights = false;

            for (const auto& shell : Gunshells)
            {
                if (shell.counter <= 0 || !(*_levelGeometry.MoveableObjects)[shell.objectNumber].has_value())
                    continue;

                if (!hasPlayerLights)
                {
                    lightCount = AddLights(player.LightsToDraw, interpolationFactor, NO_VALUE, NO_VALUE, 1.0f, lightOffset);
                    hasPlayerLights = true;
                }

                // Shell transforms are interpolated between the previous and the current pose.
                auto world = shell.pos.Orientation.ToRotationMatrix() * Matrix::CreateTranslation(shell.pos.Position.ToVector3());
                auto prevWorld = shell.PrevPose.Orientation.ToRotationMatrix() * Matrix::CreateTranslation(shell.PrevPose.Position.ToVector3());
                const auto& mesh = *(*_levelGeometry.MoveableObjects)[shell.objectNumber]->ObjectMeshes[0];
                QueueMeshInstance(mesh, Matrix::Lerp(prevWorld, world, interpolationFactor), playerRoom.AmbientLight, playerRoom.AmbientLight,
                                  LightMode::Dynamic, lightOffset, lightCount, shell.roomNumber);
            }
        }

        // Swarm creature of a room, drawn with neutral color and the room's ambient and lights.
        auto queueCreature = [&](const RendererMesh& mesh, const Matrix& world, int roomNumber, LightMode lightMode)
        {
            GetRoomLightSlice(roomNumber, interpolationFactor, lightOffset, lightCount);
            QueueMeshInstance(mesh, world, NEUTRAL_COLOR, rooms[roomNumber].AmbientLight, lightMode, lightOffset, lightCount, roomNumber);
        };

        // Swarm creatures animate by cycling through their meshes, picked from frame counters.
        if (Objects[ID_RATS_EMITTER].loaded)
        {
            auto lightMode = meshes[Objects[ID_RATS_EMITTER].meshIndex]->LightMode;
            for (int i = 0; i < NUM_RATS; i++)
            {
                if (Rats[i].On)
                {
                    const auto& mesh = *meshes[Objects[ID_RATS_EMITTER].meshIndex + (GlobalCounter + i) % Objects[ID_RATS_EMITTER].nmeshes];
                    queueCreature(mesh, Rats[i].Transform, Rats[i].RoomNumber, lightMode);
                }
            }
        }

        if (Objects[ID_BATS_EMITTER].loaded)
        {
            const auto& mesh = *meshes[Objects[ID_BATS_EMITTER].meshIndex + (GlobalCounter & 3)];
            for (const auto& bat : Bats)
            {
                if (bat.On)
                    queueCreature(mesh, Matrix::Lerp(bat.PrevTransform, bat.Transform, interpolationFactor), bat.RoomNumber, mesh.LightMode);
            }
        }

        if (Objects[ID_LITTLE_BEETLE].loaded)
        {
            const auto& mesh = *meshes[Objects[ID_LITTLE_BEETLE].meshIndex + ((Wibble >> 2) % 2)];
            for (const auto& beetle : TEN::Entities::TR4::BeetleSwarm)
            {
                if (beetle.On)
                    queueCreature(mesh, Matrix::Lerp(beetle.PrevTransform, beetle.Transform, interpolationFactor), beetle.RoomNumber, mesh.LightMode);
            }
        }

        if (Objects[ID_LOCUSTS].loaded)
        {
            auto lightMode = meshes[Objects[ID_LOCUSTS].meshIndex]->LightMode;
            for (const auto& locust : TEN::Entities::TR4::Locusts)
            {
                if (locust.On)
                {
                    const auto& mesh = *meshes[Objects[ID_LOCUSTS].meshIndex + (-locust.Counter & 3)];
                    queueCreature(mesh, Matrix::Lerp(locust.PrevTransform, locust.Transform, interpolationFactor), locust.RoomNumber, lightMode);
                }
            }
        }

        if (Objects[ID_FISH_EMITTER].loaded)
        {
            auto lightMode = meshes[Objects[ID_FISH_EMITTER].meshIndex]->LightMode;
            for (const auto& fish : FishSwarm)
            {
                if (fish.Life > 0.0f)
                {
                    const auto& mesh = *meshes[Objects[ID_FISH_EMITTER].meshIndex + fish.MeshIndex];
                    queueCreature(mesh, Matrix::Lerp(fish.PrevTransform, fish.Transform, interpolationFactor), fish.RoomNumber, lightMode);
                }
            }
        }

        // Rigid creature meshes posed by the frontend (TR3 bats).
        if (environment.PosedMeshes != nullptr)
        {
            for (const auto& posedMesh : *environment.PosedMeshes)
                queueCreature(*posedMesh.Mesh, posedMesh.World, posedMesh.RoomNumber, posedMesh.Mesh->LightMode);
        }

        // Particle group meshes keep their own color.
        for (const auto& group : ParticleGroupList)
        {
            if (!group.Active || !group.IsMeshGroup())
                continue;

            for (const auto& particle : group.Particles)
            {
                if (!particle.Active || !Objects[particle.ObjectID].loaded || Objects[particle.ObjectID].nmeshes <= 0 ||
                    Vector3::Distance(particle.Position, view.Camera.WorldPosition) > DEFAULT_RENDER_DISTANCE)
                {
                    continue;
                }

                int meshIndex = std::clamp(particle.SubIndex, 0, Objects[particle.ObjectID].nmeshes - 1);
                const auto& mesh = *meshes[Objects[particle.ObjectID].meshIndex + meshIndex];
                auto color = Vector4(particle.ParticleColor.R(), particle.ParticleColor.G(), particle.ParticleColor.B(), particle.ParticleColor.A());

                GetRoomLightSlice(particle.RoomNumber, interpolationFactor, lightOffset, lightCount);
                QueueMeshInstance(mesh, Matrix::Lerp(particle.PrevTransform, particle.Transform, interpolationFactor), color,
                                  rooms[particle.RoomNumber].AmbientLight, mesh.LightMode, lightOffset, lightCount, particle.RoomNumber);
            }
        }

        FlushMeshInstances();
    }

    // Non-opaque buckets of a gun flash mesh, drawn additively with a forced alpha test after the sorted faces.
    void SceneRenderer::AddGunFlash(GAME_OBJECT_ID flashObjectID, const Matrix& world, const Vector4& color, const Vector4& ambientLight)
    {
        const auto& flashObject = (*_levelGeometry.MoveableObjects)[flashObjectID];
        if (!Objects[flashObjectID].loaded || !flashObject.has_value() || flashObject->ObjectMeshes.empty())
            return;

        // Flashes are lit by the ambient color only; opaque buckets of the flash mesh are not drawn.
        int instance = AddInstance(world, color, ambientLight, LightMode::Static, 0, 0, 0, SKINNING_NONE);
        for (const auto& bucket : flashObject->ObjectMeshes[0]->Buckets)
        {
            if (bucket.BlendMode != BlendMode::Opaque && !bucket.Polygons.empty() && bucket.NumIndices > 0)
                _gunFlashDraws.push_back(ObjectDraw{ MeshSource::Moveables, &bucket, instance, 1 });
        }
    }

    // Player and creature muzzle flashes. Player flashes are hidden while aiming through optics.
    void SceneRenderer::CollectGunFlashes(const RenderView& view)
    {
        _gunFlashDraws.clear();

        const auto& rooms = *_levelGeometry.Rooms;

        if (LaraItem != nullptr && _levelGeometry.Items != nullptr && Lara.Control.Look.OpticRange <= 0)
        {
            const auto& player = (*_levelGeometry.Items)[LaraItem->Index];
            const auto& playerRoom = rooms[LaraItem->RoomNumber];

            auto addArmFlash = [&](const ArmInfo& arm, bool isLeft)
            {
                if (!arm.GunFlash || arm.GunFlashType == LaraWeaponType::None || arm.GunFlashType == LaraWeaponType::Flare)
                    return;

                const auto& settings = g_GameFlow->GetSettings()->Weapons[(int)arm.GunFlashType - 1];
                if (!settings.MuzzleFlash)
                    return;

                auto flashObjectID = (arm.GunFlashType == LaraWeaponType::HK && Objects[ID_GUN_FLASH2].loaded) ? ID_GUN_FLASH2 : ID_GUN_FLASH;
                if (!Objects[flashObjectID].loaded)
                    return;

                auto rootOffset = Objects[flashObjectID].Animations.front().Frames.front().RootPosition;
                auto offset = settings.MuzzleOffset + Vector3(rootOffset.x, rootOffset.z, rootOffset.y); // Bone orientation swaps axes.
                offset.x = isLeft ? -offset.x : offset.x;

                // Random roll derived from the frame counter, so the flash flickers; the second flash mesh is not rolled.
                float zRotation = (flashObjectID == ID_GUN_FLASH2) ? 0.0f : TO_RAD((short)std::hash<int>()(GlobalCounter));
                auto xRotation = Matrix::CreateRotationX(TO_RAD(arm.GunFlashType == LaraWeaponType::Pistol ? ANGLE(268) : ANGLE(280)));
                auto world = player.InterpolatedAnimationTransforms[isLeft ? LM_LHAND : LM_RHAND] * player.InterpolatedWorld;
                world = Matrix::CreateRotationZ(zRotation) * xRotation * Matrix::CreateTranslation(offset) * world;

                AddGunFlash(flashObjectID, world, settings.ColorizeMuzzleFlash ? (Vector4)settings.FlashColor : NEUTRAL_COLOR, playerRoom.AmbientLight);
            };

            addArmFlash(Lara.LeftArm, true);
            addArmFlash(Lara.RightArm, false);
        }

        // Creature muzzle flashes, attached to the bite bone of each visible creature.
        for (const auto* room : view.RoomsToDraw)
        {
            for (const auto* item : room->ItemsToDraw)
            {
                auto& nativeItem = g_Level.Items[item->ItemNumber];
                if (!nativeItem.IsCreature())
                    continue;

                const auto& creature = *GetCreatureInfo(&nativeItem);
                for (const auto& flash : creature.MuzzleFlash)
                {
                    if (flash.Delay == 0 || flash.Bite.BoneID == NO_VALUE)
                        continue;

                    auto flashObjectID = (flash.SwitchToMuzzle2 && (*_levelGeometry.MoveableObjects)[ID_GUN_FLASH2].has_value()) ? ID_GUN_FLASH2 : ID_GUN_FLASH;
                    // Same random roll as the player flashes.
                    float zRotation = flash.SwitchToMuzzle2 ? 0.0f : TO_RAD((short)std::hash<int>()(GlobalCounter));

                    auto world = Matrix::CreateTranslation(flash.Bite.Position) * item->InterpolatedAnimationTransforms[flash.Bite.BoneID] * item->InterpolatedWorld;
                    if (flash.ApplyXRotation)
                        world = Matrix::CreateRotationX(TO_RAD(ANGLE(270.0f))) * world;

                    if (flash.ApplyZRotation)
                        world = Matrix::CreateRotationZ(zRotation) * world;

                    AddGunFlash(flashObjectID, world, CREATURE_GUNFLASH_COLOR, rooms[nativeItem.RoomNumber].AmbientLight);
                }
            }
        }
    }

    // Called by the scene pass after the sorted faces: additive object pipeline with alpha test forced on.
    void SceneRenderer::DrawGunFlashes(ICommandBuffer& commandBuffer, IRenderPass& renderPass)
    {
        if (_gunFlashDraws.empty())
            return;

        commandBuffer.PushDebugGroup("Gun flashes");
        renderPass.BindPipeline(GetScenePipeline(SceneShader::Objects, BlendMode::Additive));

        IBuffer* storageBuffers[4] = { _animatedFramesBuffer.get(), _animatedSetsBuffer.get(), _instanceBuffer.Buffer.get(), _boneBuffer.Buffer.get() };
        renderPass.BindVertexStorageBuffers(0, storageBuffers, 4);
        BindScenePixelStorage(renderPass);

        BindLevelGeometry(renderPass, MeshSource::Moveables, true);

        auto state = BucketBindState{};
        auto drawInfo = BucketDrawInfo{};
        drawInfo.IsForcedAlphaTest = true;
        for (const auto& draw : _gunFlashDraws)
        {
            BindBucket(commandBuffer, renderPass, *draw.Bucket, _moveableTextures, BlendMode::Additive, 0, drawInfo, state);
            DrawBucket(renderPass, MeshSource::Moveables, *draw.Bucket, 1, draw.FirstInstance);
        }

        commandBuffer.PopDebugGroup();
    }
}
