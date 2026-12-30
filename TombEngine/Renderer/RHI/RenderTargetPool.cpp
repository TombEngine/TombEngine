#include "framework.h"
#include "Renderer/RHI/RenderTargetPool.h"

namespace TEN::Renderer::RHI
{
    // Compares every field except the name.
    static bool IsSameTarget(const TextureDesc& first, const TextureDesc& second)
    {
        return (first.Type == second.Type && first.Format == second.Format && first.Width == second.Width && first.Height == second.Height &&
                first.DepthOrLayers == second.DepthOrLayers && first.MipLevels == second.MipLevels && first.SampleCount == second.SampleCount &&
                first.Usage == second.Usage);
    }

    void RenderTargetPool::Initialize(IDevice& device)
    {
        _device = &device;
    }

    // Destroys every pooled target, in use or not, so no acquired pointer may be used afterwards.
    void RenderTargetPool::Clear()
    {
        _entries.clear();
    }

    // Linear search is fine: the pool holds a handful of targets. Returns nullptr when creation fails.
    ITexture* RenderTargetPool::Acquire(const TextureDesc& desc)
    {
        for (auto& entry : _entries)
        {
            if (!entry.IsInUse && IsSameTarget(entry.Texture->GetDesc(), desc))
            {
                entry.IsInUse = true;
                entry.UnusedFrames = 0;
                return entry.Texture.get();
            }
        }

        auto poolDesc = desc;
        poolDesc.Name = "Transient[" + std::to_string(_entries.size()) + "]";

        auto texture = _device->CreateTexture(poolDesc);
        if (texture == nullptr)
            return nullptr;

        _entries.push_back(Entry{ std::move(texture), true });
        return _entries.back().Texture.get();
    }

    // Acquire and release in one step, so the target exists beforehand and no creation hitch happens mid-frame.
    void RenderTargetPool::Reserve(const TextureDesc& desc)
    {
        auto* texture = Acquire(desc);
        if (texture != nullptr)
            Release(texture);
    }

    // Called once per frame: destroys targets left unused for MAX_UNUSED_FRAMES frames.
    void RenderTargetPool::CollectUnused()
    {
        constexpr auto MAX_UNUSED_FRAMES = 300;

        for (auto entry = _entries.begin(); entry != _entries.end();)
        {
            if (entry->IsInUse || ++entry->UnusedFrames < MAX_UNUSED_FRAMES)
            {
                ++entry;
                continue;
            }

            entry = _entries.erase(entry);
        }
    }

    // Moves an acquired pool texture into target and puts the former target in the pool, free for reuse.
    // Does nothing if replacement is not an acquired pool texture.
    void RenderTargetPool::Exchange(ITexture* replacement, std::unique_ptr<ITexture>& target)
    {
        for (auto& entry : _entries)
        {
            if (entry.Texture.get() == replacement && entry.IsInUse)
            {
                entry.Texture.swap(target);
                entry.IsInUse = false;
                return;
            }
        }
    }

    // Unknown pointers are ignored.
    void RenderTargetPool::Release(ITexture* texture)
    {
        for (auto& entry : _entries)
        {
            if (entry.Texture.get() == texture)
            {
                entry.IsInUse = false;
                return;
            }
        }
    }
}
