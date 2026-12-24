#include "framework.h"
#include "Renderer/RHI/Vulkan/VulkanDevice.h"

#if __has_include(<volk/volk.h>) && __has_include(<vma/vk_mem_alloc.h>)
#define VOLK_IMPLEMENTATION
#include <volk/volk.h>
#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#include <vma/vk_mem_alloc.h>

#include <SDL3/SDL_vulkan.h>
#include <mutex>

#include "Renderer/RHI/MemoryTracker.h"

namespace TEN::Renderer::RHI::Vulkan
{

    static void Check(VkResult result)
    {
        if (result != VK_SUCCESS)
            throw std::runtime_error(fmt::format("Vulkan error {}", (int)result));
    }

    static VkFormat Format(PixelFormat format)
    {
        constexpr VkFormat formats[] = {VK_FORMAT_UNDEFINED,
                                        VK_FORMAT_R8_UNORM,
                                        VK_FORMAT_R8G8_UNORM,
                                        VK_FORMAT_R8G8B8A8_UNORM,
                                        VK_FORMAT_R8G8B8A8_SRGB,
                                        VK_FORMAT_B8G8R8A8_UNORM,
                                        VK_FORMAT_B8G8R8A8_SRGB,
                                        VK_FORMAT_R16_SFLOAT,
                                        VK_FORMAT_R16G16_SFLOAT,
                                        VK_FORMAT_R16G16B16A16_SFLOAT,
                                        VK_FORMAT_R32_SFLOAT,
                                        VK_FORMAT_R32G32_SFLOAT,
                                        VK_FORMAT_R32G32B32A32_SFLOAT,
                                        VK_FORMAT_B10G11R11_UFLOAT_PACK32,
                                        VK_FORMAT_R32_UINT,
                                        VK_FORMAT_BC1_RGBA_UNORM_BLOCK,
                                        VK_FORMAT_BC2_UNORM_BLOCK,
                                        VK_FORMAT_BC3_UNORM_BLOCK,
                                        VK_FORMAT_BC4_UNORM_BLOCK,
                                        VK_FORMAT_BC5_UNORM_BLOCK,
                                        VK_FORMAT_BC7_UNORM_BLOCK,
                                        VK_FORMAT_D16_UNORM,
                                        VK_FORMAT_D24_UNORM_S8_UINT,
                                        VK_FORMAT_D32_SFLOAT,
                                        VK_FORMAT_D32_SFLOAT_S8_UINT};
        return formats[(int)format];
    }

    static VkImageUsageFlags ImageUsage(unsigned int usage)
    {
        unsigned int flags = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (usage & TextureUsage::Sampler)
            flags |= VK_IMAGE_USAGE_SAMPLED_BIT;
        if (usage & TextureUsage::ColorTarget)
            flags |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (usage & TextureUsage::DepthStencilTarget)
            flags |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        if (usage & (TextureUsage::ComputeStorageRead | TextureUsage::ComputeStorageWrite))
            flags |= VK_IMAGE_USAGE_STORAGE_BIT;
        return flags;
    }

    struct Context
    {
        SDL_Window* Window = {};
        VkInstance Instance = {};
        VkSurfaceKHR Surface = {};
        VkPhysicalDevice GPU = {};
        VkPhysicalDeviceProperties Properties = {};
        VkDevice Handle = {};
        VkQueue Queue = {};
        unsigned int Family = 0;
        VmaAllocator Allocator = {};
        bool Priority = false;
        bool Sparse = false;
        std::mutex Lock;
        std::vector<std::function<void()>> Retired;
        std::vector<VkImageMemoryBarrier> Initial;
        void Retire(std::function<void()> destroy)
        {
            std::lock_guard guard(Lock);
            Retired.emplace_back(std::move(destroy));
        }

        void Initialize(SDL_Window* window, bool lowPower)
        {
            Window = window;
            Check(volkInitialize());
            unsigned int count = 0;
            auto* extensions = SDL_Vulkan_GetInstanceExtensions(&count);
            if (!extensions)
                throw std::runtime_error(SDL_GetError());
            VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
            app.pApplicationName = "TombEngine";
            app.apiVersion = VK_API_VERSION_1_3;
            VkInstanceCreateInfo info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
            info.pApplicationInfo = &app;
            info.enabledExtensionCount = count;
            info.ppEnabledExtensionNames = extensions;
            Check(vkCreateInstance(&info, nullptr, &Instance));
            volkLoadInstance(Instance);
            if (!SDL_Vulkan_CreateSurface(window, Instance, nullptr, &Surface))
                throw std::runtime_error(SDL_GetError());
            Check(vkEnumeratePhysicalDevices(Instance, &count, nullptr));
            std::vector<VkPhysicalDevice> devices(count);
            Check(vkEnumeratePhysicalDevices(Instance, &count, devices.data()));
            int best = 0;
            for (auto adapter : devices)
            {
                VkPhysicalDeviceProperties props = {};
                vkGetPhysicalDeviceProperties(adapter, &props);
                if (props.apiVersion < VK_API_VERSION_1_3)
                    continue;
                vkGetPhysicalDeviceQueueFamilyProperties(adapter, &count, nullptr);
                std::vector<VkQueueFamilyProperties> families(count);
                vkGetPhysicalDeviceQueueFamilyProperties(adapter, &count, families.data());
                for (unsigned int index = 0; index < count; index++)
                {
                    VkBool32 supported = 0;
                    Check(vkGetPhysicalDeviceSurfaceSupportKHR(adapter, index, Surface, &supported));
                    constexpr auto REQUIRED = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
                    if (!supported || (families[index].queueFlags & REQUIRED) != REQUIRED)
                        continue;
                    int score = (props.deviceType ==
                                 (lowPower ? VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU : VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU))
                                    ? 3
                                : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 1
                                                                                  : 2;
                    if (score > best)
                    {
                        best = score;
                        GPU = adapter;
                        Family = index;
                        Sparse = (families[index].queueFlags & VK_QUEUE_SPARSE_BINDING_BIT) != 0;
                        Properties = props;
                    }
                }
            }
            if (!GPU)
                throw std::runtime_error("No Vulkan 1.3 graphics and present queue.");
            Check(vkEnumerateDeviceExtensionProperties(GPU, nullptr, &count, nullptr));
            std::vector<VkExtensionProperties> available(count);
            Check(vkEnumerateDeviceExtensionProperties(GPU, nullptr, &count, available.data()));
            auto supports = [&](const char* name) {
                for (const auto& item : available)
                    if (!strcmp(item.extensionName, name))
                        return true;
                return false;
            };
            std::vector<const char*> names = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
            bool budget = supports(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
            if (budget)
                names.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
            VkPhysicalDeviceMemoryPriorityFeaturesEXT priority = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PRIORITY_FEATURES_EXT};
            VkPhysicalDevicePageableDeviceLocalMemoryFeaturesEXT paging = {
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PAGEABLE_DEVICE_LOCAL_MEMORY_FEATURES_EXT};
            VkPhysicalDeviceVulkan13Features modern = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
            VkPhysicalDeviceFeatures2 features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            features.pNext = &modern;
            modern.pNext = &priority;
            priority.pNext = &paging;
            vkGetPhysicalDeviceFeatures2(GPU, &features);
            const auto& core = features.features;
            if (!modern.dynamicRendering || !core.samplerAnisotropy || !core.depthClamp || !core.independentBlend ||
                !core.fillModeNonSolid || !core.textureCompressionBC)
                throw std::runtime_error("Required Vulkan rendering features unavailable.");
            Priority = priority.memoryPriority && supports(VK_EXT_MEMORY_PRIORITY_EXTENSION_NAME);
            Sparse = Sparse && Priority && core.sparseBinding && core.sparseResidencyImage2D &&
                     Properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU && !SDL_getenv("TEN_VK_NO_SPARSE");
            bool pageable =
                Priority && paging.pageableDeviceLocalMemory && supports(VK_EXT_PAGEABLE_DEVICE_LOCAL_MEMORY_EXTENSION_NAME);
            if (Priority)
                names.push_back(VK_EXT_MEMORY_PRIORITY_EXTENSION_NAME);
            if (pageable)
                names.push_back(VK_EXT_PAGEABLE_DEVICE_LOCAL_MEMORY_EXTENSION_NAME);
            modern = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
            modern.dynamicRendering = true;
            modern.pNext = Priority ? &priority : nullptr;
            priority.pNext = pageable ? &paging : nullptr;
            float weight = 1.0f;
            VkDeviceQueueCreateInfo queueInfo = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queueInfo.queueFamilyIndex = Family;
            queueInfo.queueCount = 1;
            queueInfo.pQueuePriorities = &weight;
            VkDeviceCreateInfo device = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
            device.pNext = &features;
            device.queueCreateInfoCount = 1;
            device.pQueueCreateInfos = &queueInfo;
            device.enabledExtensionCount = (unsigned int)names.size();
            device.ppEnabledExtensionNames = names.data();
            Check(vkCreateDevice(GPU, &device, nullptr, &Handle));
            volkLoadDevice(Handle);
            vkGetDeviceQueue(Handle, Family, 0, &Queue);
            VmaVulkanFunctions functions = {};
            functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
            functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
            VmaAllocatorCreateInfo allocator = {};
            allocator.instance = Instance;
            allocator.device = Handle;
            allocator.physicalDevice = GPU;
            allocator.vulkanApiVersion = VK_API_VERSION_1_3;
            allocator.pVulkanFunctions = &functions;
            if (budget)
                allocator.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
            if (Priority)
                allocator.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_PRIORITY_BIT;
            Check(vmaCreateAllocator(&allocator, &Allocator));
            TENLog(fmt::format("Native Vulkan 1.3: {}, VMA budget {}, priority {}, pageable {}.", Properties.deviceName, budget,
                               Priority, pageable),
                   LogLevel::Info);
        }

        ~Context()
        {
            for (auto& destroy : Retired)
                destroy();
            if (Allocator)
                vmaDestroyAllocator(Allocator);
            if (Handle)
                vkDestroyDevice(Handle, nullptr);
            if (Surface)
                SDL_Vulkan_DestroySurface(Instance, Surface, nullptr);
            if (Instance)
                vkDestroyInstance(Instance, nullptr);
        }
    };

    static VkImageMemoryBarrier Transition(VkImage image, unsigned int aspect, VkImageLayout from, VkImageLayout to)
    {
        VkImageMemoryBarrier barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.image = image;
        barrier.oldLayout = from;
        barrier.newLayout = to;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_MEMORY_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        barrier.subresourceRange = {aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
        return barrier;
    }

    // Large level arrays can exceed local memory. Bind the full-resolution tiles separately
    // so the smaller mips can stay resident without changing sampling or discarding detail.
    struct MipMemory
    {
        VmaAllocation Detail = {};
        VmaAllocation Coarse = {};

        void Release(VmaAllocator allocator) const
        {
            if (Detail)
                vmaFreeMemory(allocator, Detail);
            if (Coarse)
                vmaFreeMemory(allocator, Coarse);
        }

        bool Bind(Context& owner, VkImage image, const VkImageCreateInfo& info)
        {
            unsigned int count = 0;
            vkGetImageSparseMemoryRequirements(owner.Handle, image, &count, nullptr);
            if (count != 1)
                return false;

            VkSparseImageMemoryRequirements sparse = {};
            vkGetImageSparseMemoryRequirements(owner.Handle, image, &count, &sparse);
            const auto& format = sparse.formatProperties;
            const auto& tile = format.imageGranularity;
            if (format.aspectMask != VK_IMAGE_ASPECT_COLOR_BIT || !sparse.imageMipTailFirstLod ||
                !tile.width || !tile.height || tile.depth != 1)
                return false;

            VkMemoryRequirements requirements = {};
            vkGetImageMemoryRequirements(owner.Handle, image, &requirements);
            std::vector<VkSparseImageMemoryBind> tiles;
            std::vector<VkSparseMemoryBind> tails;
            VkDeviceSize sizes[2] = {};
            for (unsigned int mip = 0; mip < std::min(info.mipLevels, sparse.imageMipTailFirstLod); mip++)
            {
                auto& size = sizes[mip != 0];
                unsigned int width = std::max(1u, info.extent.width >> mip);
                unsigned int height = std::max(1u, info.extent.height >> mip);
                auto bytes = ((width + tile.width - 1) / tile.width) * ((height + tile.height - 1) / tile.height) * requirements.alignment;
                for (unsigned int layer = 0; layer < info.arrayLayers; layer++)
                {
                    VkSparseImageMemoryBind bind = {};
                    bind.subresource = { VK_IMAGE_ASPECT_COLOR_BIT, mip, layer };
                    bind.extent = { width, height, 1 };
                    bind.memoryOffset = size;
                    tiles.push_back(bind);
                    size += bytes;
                }
            }

            if (sparse.imageMipTailFirstLod < info.mipLevels && sparse.imageMipTailSize)
            {
                auto layers = (format.flags & VK_SPARSE_IMAGE_FORMAT_SINGLE_MIPTAIL_BIT) ? 1u : info.arrayLayers;
                for (unsigned int layer = 0; layer < layers; layer++)
                {
                    VkSparseMemoryBind bind = {};
                    bind.resourceOffset = sparse.imageMipTailOffset + layer * sparse.imageMipTailStride;
                    bind.size = sparse.imageMipTailSize;
                    bind.memoryOffset = sizes[1];
                    tails.push_back(bind);
                    sizes[1] += bind.size;
                }
            }

            if (!sizes[1])
                return false;

            VmaAllocationInfo memory[2] = {};
            for (int i = 0; i < 2; i++)
            {
                VmaAllocationCreateInfo alloc = {};
                alloc.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
                alloc.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
                alloc.priority = i ? 0.9f : 0.1f;
                requirements.size = sizes[i];
                if (vmaAllocateMemory(owner.Allocator, &requirements, &alloc, i ? &Coarse : &Detail, &memory[i]) != VK_SUCCESS)
                    return false;
            }

            for (auto& bind : tiles)
            {
                const auto& block = memory[bind.subresource.mipLevel != 0];
                bind.memory = block.deviceMemory;
                bind.memoryOffset += block.offset;
            }
            for (auto& bind : tails)
            {
                bind.memory = memory[1].deviceMemory;
                bind.memoryOffset += memory[1].offset;
            }

            VkSparseImageMemoryBindInfo tiled = { image, (unsigned int)tiles.size(), tiles.data() };
            VkSparseImageOpaqueMemoryBindInfo opaque = { image, (unsigned int)tails.size(), tails.data() };
            VkBindSparseInfo submit = { VK_STRUCTURE_TYPE_BIND_SPARSE_INFO };
            submit.imageBindCount = 1;
            submit.pImageBinds = &tiled;
            submit.imageOpaqueBindCount = tails.empty() ? 0 : 1;
            submit.pImageOpaqueBinds = &opaque;

            // Sparse bindings are not implicitly ordered with regular queue submissions.
            VkFenceCreateInfo fenceInfo = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
            VkFence fence = {};
            if (vkCreateFence(owner.Handle, &fenceInfo, nullptr, &fence) != VK_SUCCESS)
                return false;

            VkResult result;
            {
                std::lock_guard guard(owner.Lock);
                result = vkQueueBindSparse(owner.Queue, 1, &submit, fence);
            }
            if (result == VK_SUCCESS)
                result = vkWaitForFences(owner.Handle, 1, &fence, true, UINT64_MAX);
            vkDestroyFence(owner.Handle, fence, nullptr);
            return result == VK_SUCCESS;
        }

        bool Create(Context& owner, VkImageCreateInfo info, VkImage& image)
        {
            info.flags |= VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT;
            VkImageFormatProperties props = {};
            if (vkGetPhysicalDeviceImageFormatProperties(owner.GPU, info.format, info.imageType, info.tiling,
                info.usage, info.flags, &props) != VK_SUCCESS || info.arrayLayers > props.maxArrayLayers)
                return false;

            unsigned int count = 0;
            vkGetPhysicalDeviceSparseImageFormatProperties(owner.GPU, info.format, info.imageType,
                info.samples, info.usage, info.tiling, &count, nullptr);
            if (!count || vkCreateImage(owner.Handle, &info, nullptr, &image) != VK_SUCCESS)
                return false;

            if (Bind(owner, image, info))
                return true;

            vkDestroyImage(owner.Handle, image, nullptr);
            image = {};
            Release(owner.Allocator);
            *this = {};
            return false;
        }
    };

    struct Texture final : ITexture
    {
        Context& Owner;
        TextureDesc Desc;
        MipMemory Mips;
        VkImage Image = {};
        VmaAllocation Allocation = {};
        VkImageView View = {};
        unsigned int Aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        MemoryAllocation Tracked;
        std::vector<VkImageView> Targets;
        std::mutex Lock;
        Texture(Context& owner, const TextureDesc& desc) : Owner(owner), Desc(desc) {}
        const TextureDesc& GetDesc() const override
        {
            return Desc;
        }

        VkImageView MakeView(VkImageViewType type, unsigned int aspect, unsigned int mip, unsigned int levels, unsigned int layer,
                             unsigned int layers)
        {
            VkImageViewCreateInfo info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            info.image = Image;
            info.viewType = type;
            info.format = Format(Desc.Format);
            info.subresourceRange = {aspect, mip, levels, layer, layers};
            VkImageView view = {};
            Check(vkCreateImageView(Owner.Handle, &info, nullptr, &view));
            return view;
        }

        VkImageView Target(int mip, int layer)
        {
            if (Desc.Type == TextureType::Texture2D && Desc.MipLevels == 1 && !HasStencil(Desc.Format))
                return View;
            std::lock_guard guard(Lock);
            auto& target = Targets[layer * Desc.MipLevels + mip];
            if (!target)
                target = MakeView(VK_IMAGE_VIEW_TYPE_2D, Aspect, mip, 1, layer, 1);
            return target;
        }

        void Create()
        {
            bool volume = Desc.Type == TextureType::Texture3D;
            bool cube = Desc.Type == TextureType::TextureCube;
            if (IsDepthFormat(Desc.Format))
                Aspect = VK_IMAGE_ASPECT_DEPTH_BIT | (HasStencil(Desc.Format) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
            VkImageCreateInfo image = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            image.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : volume ? VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT : 0;
            image.imageType = volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
            image.format = Format(Desc.Format);
            image.extent = {(unsigned int)Desc.Width, (unsigned int)Desc.Height, volume ? (unsigned int)Desc.DepthOrLayers : 1u};
            image.arrayLayers = volume ? 1 : Desc.DepthOrLayers;
            image.mipLevels = Desc.MipLevels;
            image.samples = (VkSampleCountFlagBits)Desc.SampleCount;
            image.usage = ImageUsage(Desc.Usage);
            VmaAllocationCreateInfo alloc = {};
            alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
            bool critical = IsDepthFormat(Desc.Format) || ((Desc.Usage & TextureUsage::ColorTarget) && Desc.MipLevels == 1);
            if (Owner.Priority && critical && GetTextureMemorySize(Desc) >= 1024 * 1024)
            {
                alloc.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
                alloc.priority = 1.0f;
            }
            else
            {
                alloc.priority = 0.5f;
            }
            bool split = Owner.Sparse && Desc.Type == TextureType::Texture2DArray && Desc.SampleCount == 1 &&
                         Desc.MipLevels > 1 && Desc.Format == PixelFormat::RGBA8Unorm && GetTextureMemorySize(Desc) >= 256ull * 1024 * 1024;
            if (split && Mips.Create(Owner, image, Image))
            {
                TENLog("Native Vulkan: separate mip residency for " + Desc.Name + ".", LogLevel::Info);
            }
            else
            {
                Check(vmaCreateImage(Owner.Allocator, &image, &alloc, &Image, &Allocation, nullptr));
            }
            Tracked = MemoryAllocation(GetTextureMemoryCategory(Desc), GetTextureMemorySize(Desc));
            Targets.resize(Desc.DepthOrLayers * Desc.MipLevels);
            View = MakeView(volume                                     ? VK_IMAGE_VIEW_TYPE_3D
                            : cube                                     ? VK_IMAGE_VIEW_TYPE_CUBE
                            : Desc.Type == TextureType::Texture2DArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
                                                                       : VK_IMAGE_VIEW_TYPE_2D,
                            Aspect & ~VK_IMAGE_ASPECT_STENCIL_BIT, 0, Desc.MipLevels, 0, image.arrayLayers);
            std::lock_guard guard(Owner.Lock);
            Owner.Initial.push_back(Transition(Image, Aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL));
        }

        ~Texture()
        {
            if (!Allocation && !View && !Mips.Detail)
                return;

            Owner.Retire([device = Owner.Handle, allocator = Owner.Allocator, image = Image, allocation = Allocation, view = View,
                          mips = Mips, targets = std::move(Targets)]() {
                for (auto target : targets)
                    if (target)
                        vkDestroyImageView(device, target, nullptr);
                vkDestroyImageView(device, view, nullptr);
                if (allocation)
                {
                    vmaDestroyImage(allocator, image, allocation);
                }
                else if (mips.Detail)
                {
                    vkDestroyImage(device, image, nullptr);
                    mips.Release(allocator);
                }
            });
        }
    };

    struct Buffer final : IBuffer, ITransferBuffer
    {
        Context& Owner;
        int Size;
        unsigned int Usage;
        VkBuffer Handle = {};
        VmaAllocation Allocation = {};
        void* Mapped = {};
        MemoryAllocation Tracked;
        Buffer(Context& owner, int size, unsigned int usage) : Owner(owner), Size(size), Usage(usage) {}
        int GetSize() const override
        {
            return Size;
        }

        unsigned int GetUsage() const override
        {
            return Usage;
        }

        void Create(unsigned int flags, bool host, bool read = false)
        {
            VkBufferCreateInfo info = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            info.size = Size;
            info.usage = flags;
            VmaAllocationCreateInfo alloc = {};
            alloc.usage = host ? VMA_MEMORY_USAGE_AUTO_PREFER_HOST : VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
            alloc.priority = 0.5f;
            if (!host && Owner.Priority && Size >= 1024 * 1024)
            {
                alloc.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
                alloc.priority = 0.95f;
            }
            if (host && (flags & VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT))
                alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

            if (host)
                alloc.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT | (read ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                                                                       : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
            VmaAllocationInfo result = {};
            Check(vmaCreateBuffer(Owner.Allocator, &info, &alloc, &Handle, &Allocation, &result));
            Mapped = result.pMappedData;
            Tracked = MemoryAllocation(host ? MemoryCategory::TransferBuffer : MemoryCategory::Buffer, Size);
        }

        void Release()
        {
            if (Handle)
                Owner.Retire([allocator = Owner.Allocator, handle = Handle, allocation = Allocation]() {
                    vmaDestroyBuffer(allocator, handle, allocation);
                });
            Handle = {};
            Allocation = {};
            Mapped = nullptr;
        }

        ~Buffer()
        {
            Release();
        }
    };

    struct Sampler final : ISampler
    {
        Context& Owner;
        VkSampler Handle = {};
        Sampler(Context& owner) : Owner(owner) {}
        ~Sampler()
        {
            Owner.Retire([device = Owner.Handle, handle = Handle]() { vkDestroySampler(device, handle, nullptr); });
        }
    };

    struct Shader final : IShader
    {
        Context& Owner;
        ShaderDesc Desc;
        VkShaderModule Handle = {};
        Shader(Context& owner, const ShaderDesc& desc) : Owner(owner), Desc(desc)
        {
            Desc.Code = nullptr;
        }

        const ShaderDesc& GetDesc() const override
        {
            return Desc;
        }

        ~Shader()
        {
            vkDestroyShaderModule(Owner.Handle, Handle, nullptr);
        }

        VkPipelineShaderStageCreateInfo Stage() const
        {
            VkPipelineShaderStageCreateInfo stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
            stage.stage = Desc.Stage == ShaderStage::Vertex  ? VK_SHADER_STAGE_VERTEX_BIT
                          : Desc.Stage == ShaderStage::Pixel ? VK_SHADER_STAGE_FRAGMENT_BIT
                                                             : VK_SHADER_STAGE_COMPUTE_BIT;
            stage.module = Handle;
            stage.pName = Desc.EntryPoint.c_str();
            return stage;
        }
    };

    struct SetLayout
    {
        VkDescriptorSetLayout Handle = {};
        int Stage = 0;
        int Samplers = 0, Storage = 0, Uniforms = 0, Images = 0, Outputs = 0;
        int Count() const
        {
            return Samplers + Storage + Uniforms + Images + Outputs;
        }

        void Create(Context& owner, const Shader& shader, int group)
        {
            const auto& desc = shader.Desc;
            Stage = (int)desc.Stage;
            if (group == 0)
            {
                Samplers = desc.NumSamplers;
                Storage = desc.NumStorageBuffers;
            }
            else if (group == 1)
            {
                Uniforms = desc.NumUniformBuffers;
            }
            else
            {
                Images = desc.NumRWStorageTextures;
                Outputs = desc.NumRWStorageBuffers;
            }
            std::vector<VkDescriptorSetLayoutBinding> bindings;
            auto add = [&](int count, VkDescriptorType type) {
                for (int i = 0; i < count; i++)
                    bindings.push_back({(unsigned int)bindings.size(), type, 1, (unsigned int)shader.Stage().stage, nullptr});
            };
            add(Samplers, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
            add(Storage, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
            add(Uniforms, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
            add(Images, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
            add(Outputs, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
            VkDescriptorSetLayoutCreateInfo info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
            info.bindingCount = (unsigned int)bindings.size();
            info.pBindings = bindings.data();
            Check(vkCreateDescriptorSetLayout(owner.Handle, &info, nullptr, &Handle));
        }
    };

    struct Pipeline final : IGraphicsPipeline, IComputePipeline
    {
        Context& Owner;
        VkPipeline Handle = {};
        VkPipelineLayout Layout = {};
        std::array<SetLayout, 4> Sets = {};
        unsigned int Count = 0;
        PrimitiveType Primitive = {};
        Pipeline(Context& owner) : Owner(owner) {}
        ~Pipeline()
        {
            Owner.Retire([device = Owner.Handle, handle = Handle, layout = Layout, sets = Sets]() {
                vkDestroyPipeline(device, handle, nullptr);
                vkDestroyPipelineLayout(device, layout, nullptr);
                for (const auto& set : sets)
                    vkDestroyDescriptorSetLayout(device, set.Handle, nullptr);
            });
        }

        void CreateLayout(Shader& first, Shader* pixel)
        {
            Sets[0].Create(Owner, first, 0);
            bool compute = first.Desc.Stage == ShaderStage::Compute;
            if (compute)
            {
                Sets[1].Create(Owner, first, 2);
                Sets[2].Create(Owner, first, 1);
                Count = 3;
            }
            else
            {
                Sets[1].Create(Owner, first, 1);
                Count = 2;
                if (pixel)
                {
                    Sets[2].Create(Owner, *pixel, 0);
                    Sets[3].Create(Owner, *pixel, 1);
                    Count = 4;
                }
            }
            VkDescriptorSetLayout handles[4] = {};
            for (unsigned int i = 0; i < Count; i++)
                handles[i] = Sets[i].Handle;
            VkPipelineLayoutCreateInfo info = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            info.setLayoutCount = Count;
            info.pSetLayouts = handles;
            Check(vkCreatePipelineLayout(Owner.Handle, &info, nullptr, &Layout));
        }

        void Create(const GraphicsPipelineDesc& desc)
        {
            auto& vertex = *(Shader*)desc.VertexShader;
            auto* pixel = (Shader*)desc.PixelShader;
            CreateLayout(vertex, pixel);
            VkPipelineShaderStageCreateInfo stages[2] = {vertex.Stage()};
            if (pixel)
                stages[1] = pixel->Stage();
            VkVertexInputBindingDescription bindings[MAX_VERTEX_BUFFERS] = {};
            VkVertexInputAttributeDescription attributes[MAX_VERTEX_ATTRIBUTES] = {};
            const auto& layout = desc.Layout;
            for (int i = 0; i < layout.NumBuffers; i++)
            {
                const auto& buffer = layout.Buffers[i];
                bindings[i] = {(unsigned int)buffer.Slot, (unsigned int)buffer.Stride, (VkVertexInputRate)buffer.Rate};
            }
            constexpr VkFormat FORMATS[] = {
                VK_FORMAT_R32_SFLOAT,    VK_FORMAT_R32G32_SFLOAT,      VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
                VK_FORMAT_R8G8B8A8_UINT, VK_FORMAT_R8G8B8A8_UNORM,     VK_FORMAT_R8G8B8A8_SNORM,   VK_FORMAT_R16G16_SNORM,
                VK_FORMAT_R16G16_UNORM,  VK_FORMAT_R16G16B16A16_SNORM, VK_FORMAT_R16G16_SFLOAT,    VK_FORMAT_R16G16B16A16_SFLOAT,
                VK_FORMAT_R32_UINT};
            for (int i = 0; i < layout.NumAttributes; i++)
            {
                const auto& attribute = layout.Attributes[i];
                attributes[i] = {(unsigned int)attribute.Location, (unsigned int)attribute.BufferSlot, FORMATS[(int)attribute.Format],
                                 (unsigned int)attribute.Offset};
            }
            VkPipelineVertexInputStateCreateInfo input = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            input.vertexBindingDescriptionCount = layout.NumBuffers;
            input.pVertexBindingDescriptions = bindings;
            input.vertexAttributeDescriptionCount = layout.NumAttributes;
            input.pVertexAttributeDescriptions = attributes;
            VkPipelineInputAssemblyStateCreateInfo assembly = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            constexpr VkPrimitiveTopology TOPOLOGY[] = {VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
                                                        VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,
                                                        VK_PRIMITIVE_TOPOLOGY_POINT_LIST};
            Primitive = desc.Primitive;
            assembly.topology = TOPOLOGY[(int)Primitive];
            VkPipelineViewportStateCreateInfo viewport = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            viewport.viewportCount = viewport.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo raster = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            const auto& state = desc.Rasterizer;
            raster.lineWidth = 1.0f;
            raster.depthClampEnable = !state.EnableDepthClip;
            raster.polygonMode = (VkPolygonMode)state.Fill;
            raster.cullMode = (unsigned int)state.Cull;
            raster.frontFace = (VkFrontFace)state.Front;
            raster.depthBiasEnable = state.EnableDepthBias;
            raster.depthBiasConstantFactor = state.DepthBiasConstant;
            raster.depthBiasSlopeFactor = state.DepthBiasSlope;
            raster.depthBiasClamp = state.DepthBiasClamp;
            VkPipelineMultisampleStateCreateInfo samples = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            samples.rasterizationSamples = (VkSampleCountFlagBits)desc.SampleCount;
            VkPipelineDepthStencilStateCreateInfo depth = {VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
            const auto& stencil = desc.DepthStencil;
            depth.depthTestEnable = stencil.EnableDepthTest;
            depth.depthWriteEnable = stencil.EnableDepthWrite;
            depth.depthCompareOp = (VkCompareOp)stencil.DepthCompare;
            depth.stencilTestEnable = stencil.EnableStencilTest;
            depth.front.passOp = (VkStencilOp)stencil.StencilPassOp;
            depth.front.compareOp = (VkCompareOp)stencil.StencilCompare;
            depth.front.compareMask = depth.front.writeMask = 255;
            depth.front.reference = stencil.StencilReference;
            depth.back = depth.front;
            VkFormat formats[MAX_COLOR_TARGETS] = {};
            VkPipelineColorBlendAttachmentState blends[MAX_COLOR_TARGETS] = {};
            for (int i = 0; i < desc.NumColorTargets; i++)
            {
                const auto& target = desc.ColorTargets[i];
                formats[i] = Format(target.Format);
                const auto& blend = target.Blend;
                blends[i] = {blend.EnableBlend,
                             (VkBlendFactor)blend.SrcColor,
                             (VkBlendFactor)blend.DstColor,
                             (VkBlendOp)blend.ColorOp,
                             (VkBlendFactor)blend.SrcAlpha,
                             (VkBlendFactor)blend.DstAlpha,
                             (VkBlendOp)blend.AlphaOp,
                             blend.WriteMask};
            }
            VkPipelineColorBlendStateCreateInfo color = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            color.attachmentCount = desc.NumColorTargets;
            color.pAttachments = blends;
            VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dynamic.dynamicStateCount = 2;
            dynamic.pDynamicStates = states;
            VkPipelineRenderingCreateInfo rendering = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
            rendering.colorAttachmentCount = desc.NumColorTargets;
            rendering.pColorAttachmentFormats = formats;
            rendering.depthAttachmentFormat = Format(desc.DepthFormat);
            if (HasStencil(desc.DepthFormat))
                rendering.stencilAttachmentFormat = rendering.depthAttachmentFormat;
            VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            info.pNext = &rendering;
            info.layout = Layout;
            info.stageCount = pixel ? 2 : 1;
            info.pStages = stages;
            info.pVertexInputState = &input;
            info.pInputAssemblyState = &assembly;
            info.pViewportState = &viewport;
            info.pRasterizationState = &raster;
            info.pMultisampleState = &samples;
            info.pDepthStencilState = &depth;
            info.pColorBlendState = &color;
            info.pDynamicState = &dynamic;
            Check(vkCreateGraphicsPipelines(Owner.Handle, VK_NULL_HANDLE, 1, &info, nullptr, &Handle));
        }
    };

    struct Swapchain
    {
        Context& Owner;
        VkSwapchainKHR Handle = {};
        VkSurfaceFormatKHR SurfaceFormat = {};
        PixelFormat FormatId = {};
        VkPresentModeKHR Mode = VK_PRESENT_MODE_FIFO_KHR;
        std::vector<VkPresentModeKHR> Modes;
        std::vector<std::unique_ptr<Texture>> Images;
        std::vector<VkSemaphore> Ready;
        bool Dirty = true;
        Swapchain(Context& owner) : Owner(owner) {}
        void Initialize()
        {
            unsigned int count = 0;
            Check(vkGetPhysicalDeviceSurfaceFormatsKHR(Owner.GPU, Owner.Surface, &count, nullptr));
            std::vector<VkSurfaceFormatKHR> formats(count);
            Check(vkGetPhysicalDeviceSurfaceFormatsKHR(Owner.GPU, Owner.Surface, &count, formats.data()));
            for (auto format : formats)
            {
                if (format.format == VK_FORMAT_B8G8R8A8_UNORM || format.format == VK_FORMAT_R8G8B8A8_UNORM)
                {
                    SurfaceFormat = format;
                    FormatId = format.format == VK_FORMAT_B8G8R8A8_UNORM ? PixelFormat::BGRA8Unorm : PixelFormat::RGBA8Unorm;
                    break;
                }
            }
            if (FormatId == PixelFormat::Unknown)
                throw std::runtime_error("No UNORM swapchain format.");
            Check(vkGetPhysicalDeviceSurfacePresentModesKHR(Owner.GPU, Owner.Surface, &count, nullptr));
            Modes.resize(count);
            Check(vkGetPhysicalDeviceSurfacePresentModesKHR(Owner.GPU, Owner.Surface, &count, Modes.data()));
        }

        void Clear()
        {
            for (auto& image : Images)
            {
                vkDestroyImageView(Owner.Handle, image->View, nullptr);
                image->View = {};
            }
            Images.clear();
            for (auto semaphore : Ready)
                vkDestroySemaphore(Owner.Handle, semaphore, nullptr);
            Ready.clear();
            vkDestroySwapchainKHR(Owner.Handle, Handle, nullptr);
            Handle = {};
        }

        ~Swapchain()
        {
            if (Handle)
                Clear();
        }

        bool Recreate()
        {
            VkSurfaceCapabilitiesKHR caps = {};
            Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(Owner.GPU, Owner.Surface, &caps));
            auto extent = caps.currentExtent;
            if (extent.width == ~0u)
            {
                int width = 0, height = 0;
                SDL_GetWindowSizeInPixels(Owner.Window, &width, &height);
                extent.width = std::clamp((unsigned int)width, caps.minImageExtent.width, caps.maxImageExtent.width);
                extent.height = std::clamp((unsigned int)height, caps.minImageExtent.height, caps.maxImageExtent.height);
            }
            if (!extent.width || !extent.height)
                return false;
            {
                std::lock_guard guard(Owner.Lock);
                Check(vkDeviceWaitIdle(Owner.Handle));
            }
            Clear();
            VkSwapchainCreateInfoKHR info = {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
            info.surface = Owner.Surface;
            info.minImageCount = std::max(3u, caps.minImageCount);
            if (caps.maxImageCount)
                info.minImageCount = std::min(info.minImageCount, caps.maxImageCount);
            info.imageFormat = SurfaceFormat.format;
            info.imageColorSpace = SurfaceFormat.colorSpace;
            info.imageExtent = extent;
            info.imageArrayLayers = 1;
            info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            info.preTransform = caps.currentTransform;
            info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
            info.presentMode = Mode;
            info.clipped = true;
            Check(vkCreateSwapchainKHR(Owner.Handle, &info, nullptr, &Handle));
            unsigned int count = 0;
            Check(vkGetSwapchainImagesKHR(Owner.Handle, Handle, &count, nullptr));
            std::vector<VkImage> images(count);
            Check(vkGetSwapchainImagesKHR(Owner.Handle, Handle, &count, images.data()));
            Ready.resize(count);
            TextureDesc desc = {};
            desc.Width = extent.width;
            desc.Height = extent.height;
            desc.Format = FormatId;
            desc.Usage = TextureUsage::ColorTarget;
            VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            for (unsigned int i = 0; i < count; i++)
            {
                auto texture = std::make_unique<Texture>(Owner, desc);
                texture->Image = images[i];
                texture->View = texture->MakeView(VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
                Images.push_back(std::move(texture));
                Check(vkCreateSemaphore(Owner.Handle, &semaphore, nullptr, &Ready[i]));
            }
            Dirty = false;
            return true;
        }
    };

    struct Fence final : IFence
    {
        VkDevice Device = {};
        VkFence Handle = {};
        Fence(VkDevice device) : Device(device)
        {
            VkFenceCreateInfo info = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            Check(vkCreateFence(device, &info, nullptr, &Handle));
        }

        ~Fence()
        {
            vkDestroyFence(Device, Handle, nullptr);
        }

        void Wait()
        {
            Check(vkWaitForFences(Device, 1, &Handle, true, UINT64_MAX));
        }

        bool Ready()
        {
            return vkGetFenceStatus(Device, Handle) == VK_SUCCESS;
        }
    };

    struct Ticket final : IFence
    {
        std::shared_ptr<Fence> Completion;
    };

    struct Bindings
    {
        VkDescriptorImageInfo Images[MAX_SAMPLER_SLOTS] = {};
        VkDescriptorBufferInfo Buffers[MAX_STORAGE_SLOTS] = {};
        VkDescriptorBufferInfo Uniforms[MAX_UNIFORM_SLOTS] = {};
        bool Dirty = true, UniformDirty = true;
    };

    struct Command final : ICommandBuffer, IRenderPass, ICopyPass, IComputePass
    {
        Context& Owner;
        Swapchain& Swap;
        VkCommandPool Pool = {};
        VkCommandBuffer Handle = {}, Setup = {};
        std::vector<VkDescriptorPool> Pools;
        int PoolIndex = 0;
        std::vector<std::unique_ptr<Buffer>> Blocks;
        int BlockIndex = 0, Offset = 0;
        Bindings Slots[4] = {};
        Pipeline* Current = {};
        VkSemaphore Acquired = {};
        unsigned int ImageIndex = 0;
        bool Present = false;
        std::atomic<bool> Recording = false;
        std::shared_ptr<Fence> Completion;
        std::vector<std::function<void()>> Garbage;
        Command(Context& owner, Swapchain& swap) : Owner(owner), Swap(swap)
        {
            VkCommandPoolCreateInfo pool = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
            pool.queueFamilyIndex = Owner.Family;
            Check(vkCreateCommandPool(Owner.Handle, &pool, nullptr, &Pool));
            VkCommandBufferAllocateInfo info = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            info.commandPool = Pool;
            info.commandBufferCount = 1;
            Check(vkAllocateCommandBuffers(Owner.Handle, &info, &Handle));
            Check(vkAllocateCommandBuffers(Owner.Handle, &info, &Setup));
            VkSemaphoreCreateInfo semaphore = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            Check(vkCreateSemaphore(Owner.Handle, &semaphore, nullptr, &Acquired));
        }

        void Collect()
        {
            for (auto& destroy : Garbage)
                destroy();
            Garbage.clear();
        }

        ~Command()
        {
            Collect();
            for (auto pool : Pools)
                vkDestroyDescriptorPool(Owner.Handle, pool, nullptr);
            vkDestroySemaphore(Owner.Handle, Acquired, nullptr);
            vkDestroyCommandPool(Owner.Handle, Pool, nullptr);
        }

        void Begin()
        {
            Recording = true;
            ResetCounters();
            Collect();
            Check(vkResetCommandPool(Owner.Handle, Pool, 0));
            for (auto pool : Pools)
                Check(vkResetDescriptorPool(Owner.Handle, pool, 0));
            PoolIndex = BlockIndex = Offset = 0;
            Current = nullptr;
            Present = false;
            for (auto& slot : Slots)
                slot = Bindings{};
            VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            Check(vkBeginCommandBuffer(Handle, &begin));
            Barrier();
        }

        // Images stay in GENERAL between passes. Make writes visible to later passes on the single queue.
        void Barrier()
        {
            VkMemoryBarrier memory = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            memory.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            memory.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            vkCmdPipelineBarrier(Handle, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &memory, 0,
                                 nullptr, 0, nullptr);
        }

        void Change(VkImageLayout from, VkImageLayout to)
        {
            auto barrier = Transition(Swap.Images[ImageIndex]->Image, VK_IMAGE_ASPECT_COLOR_BIT, from, to);
            vkCmdPipelineBarrier(Handle, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                                 nullptr, 1, &barrier);
        }

        ITexture* AcquireSwapchainTexture() override
        {
            if (Swap.Dirty && !Swap.Recreate())
                return nullptr;
            auto result = vkAcquireNextImageKHR(Owner.Handle, Swap.Handle, UINT64_MAX, Acquired, VK_NULL_HANDLE, &ImageIndex);
            if (result == VK_ERROR_OUT_OF_DATE_KHR)
            {
                Swap.Dirty = true;
                return nullptr;
            }
            if (result == VK_SUBOPTIMAL_KHR)
            {
                Swap.Dirty = true;
            }
            else
            {
                Check(result);
            }
            Present = true;
            Change(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            return Swap.Images[ImageIndex].get();
        }

        void SubmitCommands(Ticket* ticket)
        {
            if (Present)
                Change(VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
            Check(vkEndCommandBuffer(Handle));
            for (int i = 0; i <= BlockIndex && i < (int)Blocks.size(); i++)
                Check(vmaFlushAllocation(Owner.Allocator, Blocks[i]->Allocation, 0, VK_WHOLE_SIZE));
            if (Completion && Completion.use_count() == 1)
            {
                Check(vkResetFences(Owner.Handle, 1, &Completion->Handle));
            }
            else
            {
                Completion = std::make_shared<Fence>(Owner.Handle);
            }
            if (ticket)
                ticket->Completion = Completion;

            std::lock_guard guard(Owner.Lock);
            VkCommandBuffer commands[] = {Setup, Handle};
            VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &commands[1];
            // Initialize new images once, in queue order, even when uploads were recorded by different threads.
            if (!Owner.Initial.empty())
            {
                VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
                Check(vkBeginCommandBuffer(Setup, &begin));
                vkCmdPipelineBarrier(Setup, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                                     nullptr, (unsigned int)Owner.Initial.size(), Owner.Initial.data());
                Check(vkEndCommandBuffer(Setup));
                Owner.Initial.clear();
                submit.commandBufferCount = 2;
                submit.pCommandBuffers = commands;
            }
            VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
            if (Present)
            {
                submit.waitSemaphoreCount = submit.signalSemaphoreCount = 1;
                submit.pWaitSemaphores = &Acquired;
                submit.pWaitDstStageMask = &stage;
                submit.pSignalSemaphores = &Swap.Ready[ImageIndex];
            }
            Check(vkQueueSubmit(Owner.Queue, 1, &submit, Completion->Handle));
            // Reclaim retired handles only after this submission and all preceding work complete.
            Garbage.swap(Owner.Retired);
            if (Present)
            {
                VkPresentInfoKHR info = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
                info.waitSemaphoreCount = 1;
                info.pWaitSemaphores = submit.pSignalSemaphores;
                info.swapchainCount = 1;
                info.pSwapchains = &Swap.Handle;
                info.pImageIndices = &ImageIndex;
                auto result = vkQueuePresentKHR(Owner.Queue, &info);
                if (result == VK_SUBOPTIMAL_KHR || result == VK_ERROR_OUT_OF_DATE_KHR)
                {
                    Swap.Dirty = true;
                }
                else
                {
                    Check(result);
                }
            }
            Recording = false;
        }

        std::unique_ptr<IFence> SubmitWithFence() override
        {
            auto ticket = std::make_unique<Ticket>();
            SubmitCommands(ticket.get());
            return ticket;
        }

        void Submit() override
        {
            SubmitCommands(nullptr);
        }

        void PushDebugGroup(const char*) override {}
        void PopDebugGroup() override {}
        void InsertDebugLabel(const char*) override {}
        VkDescriptorSet Allocate(VkDescriptorSetLayout layout)
        {
            for (;;)
            {
                if (PoolIndex == (int)Pools.size())
                {
                    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096},
                                                    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2048},
                                                    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4096},
                                                    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 512}};
                    VkDescriptorPoolCreateInfo info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
                    info.maxSets = 2048;
                    info.poolSizeCount = 4;
                    info.pPoolSizes = sizes;
                    VkDescriptorPool pool = {};
                    Check(vkCreateDescriptorPool(Owner.Handle, &info, nullptr, &pool));
                    Pools.push_back(pool);
                }
                VkDescriptorSetAllocateInfo alloc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
                alloc.descriptorPool = Pools[PoolIndex];
                alloc.descriptorSetCount = 1;
                alloc.pSetLayouts = &layout;
                VkDescriptorSet set = {};
                auto result = vkAllocateDescriptorSets(Owner.Handle, &alloc, &set);
                if (result == VK_ERROR_OUT_OF_POOL_MEMORY || result == VK_ERROR_FRAGMENTED_POOL)
                {
                    PoolIndex++;
                    continue;
                }
                Check(result);
                return set;
            }
        }

        void BindSets(VkPipelineBindPoint point)
        {
            for (unsigned int index = 0; index < Current->Count; index++)
            {
                const auto& layout = Current->Sets[index];
                if (!layout.Count())
                    continue;
                auto& bindings = Slots[(layout.Images || layout.Outputs) ? 3 : layout.Stage];
                auto& dirty = layout.Uniforms ? bindings.UniformDirty : bindings.Dirty;
                if (!dirty)
                    continue;
                dirty = false;
                auto set = Allocate(layout.Handle);
                VkWriteDescriptorSet writes[MAX_SAMPLER_SLOTS + MAX_STORAGE_SLOTS] = {};
                unsigned int count = 0;
                auto add = [&](unsigned int binding, VkDescriptorType type, const VkDescriptorImageInfo* image,
                               const VkDescriptorBufferInfo* buffer) {
                    auto& write = writes[count++];
                    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                    write.dstSet = set;
                    write.dstBinding = binding;
                    write.descriptorCount = 1;
                    write.descriptorType = type;
                    write.pImageInfo = image;
                    write.pBufferInfo = buffer;
                };
                for (int i = 0; i < layout.Samplers + layout.Images; i++)
                    if (bindings.Images[i].imageView)
                        add(i, layout.Images ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                            &bindings.Images[i], nullptr);
                for (int i = 0; i < layout.Storage + layout.Outputs; i++)
                    if (bindings.Buffers[i].buffer)
                        add(layout.Samplers + layout.Images + i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bindings.Buffers[i]);
                for (int i = 0; i < layout.Uniforms; i++)
                    if (bindings.Uniforms[i].buffer)
                        add(i, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bindings.Uniforms[i]);
                vkUpdateDescriptorSets(Owner.Handle, count, writes, 0, nullptr);
                vkCmdBindDescriptorSets(Handle, point, Current->Layout, index, 1, &set, 0, nullptr);
            }
        }

        void PushUniforms(ShaderStage stage, int slot, const void* data, int size) override
        {
            constexpr auto CAPACITY = 512 * 1024;
            if (size <= 0 || size > CAPACITY || (unsigned int)size > Owner.Properties.limits.maxUniformBufferRange)
                throw std::runtime_error("Invalid Vulkan uniform block size.");

            int alignment = (int)Owner.Properties.limits.minUniformBufferOffsetAlignment;
            Offset = (Offset + alignment - 1) & ~(alignment - 1);
            if (Offset + size > CAPACITY)
            {
                BlockIndex++;
                Offset = 0;
            }
            if (BlockIndex >= (int)Blocks.size())
            {
                auto block = std::make_unique<Buffer>(Owner, CAPACITY, 0);
                block->Create(VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
                Blocks.push_back(std::move(block));
            }
            auto& block = *Blocks[BlockIndex];
            memcpy((char*)block.Mapped + Offset, data, size);
            auto& bindings = Slots[(int)stage];
            bindings.Uniforms[slot] = {block.Handle, (VkDeviceSize)Offset, (VkDeviceSize)size};
            bindings.UniformDirty = true;
            Offset += size;
            Counters.UniformPushes++;
            Counters.UniformBytes += size;
        }

        void Bind(Pipeline* pipeline, VkPipelineBindPoint point)
        {
            if (Current == pipeline)
                return;
            Current = pipeline;
            vkCmdBindPipeline(Handle, point, pipeline->Handle);
            for (auto& slot : Slots)
                slot.Dirty = slot.UniformDirty = true;
            Counters.PipelineBinds++;
        }

        void BindPipeline(IGraphicsPipeline* pipeline) override
        {
            Bind((Pipeline*)pipeline, VK_PIPELINE_BIND_POINT_GRAPHICS);
        }

        void BindPipeline(IComputePipeline* pipeline) override
        {
            Bind((Pipeline*)pipeline, VK_PIPELINE_BIND_POINT_COMPUTE);
        }

        void Samplers(int stage, int first, const TextureSamplerBinding* bindings, int count)
        {
            auto& slot = Slots[stage];
            slot.Dirty = true;
            for (int i = 0; i < count; i++)
            {
                auto* texture = (Texture*)bindings[i].Texture;
                auto* sampler = (Sampler*)bindings[i].Sampler;
                slot.Images[first + i] = {sampler ? sampler->Handle : VK_NULL_HANDLE, texture ? texture->View : VK_NULL_HANDLE,
                                          VK_IMAGE_LAYOUT_GENERAL};
            }
            Counters.TextureBinds += count;
        }

        void Storage(int stage, int first, IBuffer* const* buffers, int count)
        {
            auto& slot = Slots[stage];
            slot.Dirty = true;
            for (int i = 0; i < count; i++)
                slot.Buffers[first + i] = {buffers[i] ? ((Buffer*)buffers[i])->Handle : VK_NULL_HANDLE, 0, VK_WHOLE_SIZE};
            Counters.StorageBufferBinds += count;
        }

        void BindVertexSamplers(int first, const TextureSamplerBinding* bindings, int count) override
        {
            Samplers(0, first, bindings, count);
        }

        void BindPixelSamplers(int first, const TextureSamplerBinding* bindings, int count) override
        {
            Samplers(1, first, bindings, count);
        }

        void BindSamplers(int first, const TextureSamplerBinding* bindings, int count) override
        {
            Samplers(2, first, bindings, count);
        }

        void BindVertexStorageBuffers(int first, IBuffer* const* buffers, int count) override
        {
            Storage(0, first, buffers, count);
        }

        void BindPixelStorageBuffers(int first, IBuffer* const* buffers, int count) override
        {
            Storage(1, first, buffers, count);
        }

        void BindStorageBuffers(int first, IBuffer* const* buffers, int count) override
        {
            Storage(2, first, buffers, count);
        }

        void BindVertexBuffers(int first, const BufferBinding* bindings, int count) override
        {
            VkBuffer buffers[MAX_VERTEX_BUFFERS] = {};
            VkDeviceSize offsets[MAX_VERTEX_BUFFERS] = {};
            for (int i = 0; i < count; i++)
            {
                buffers[i] = ((Buffer*)bindings[i].Buffer)->Handle;
                offsets[i] = bindings[i].Offset;
            }
            vkCmdBindVertexBuffers(Handle, first, count, buffers, offsets);
            Counters.VertexBufferBinds += count;
        }

        void BindIndexBuffer(const BufferBinding& binding, IndexSize size) override
        {
            vkCmdBindIndexBuffer(Handle, ((Buffer*)binding.Buffer)->Handle, binding.Offset, (VkIndexType)size);
            Counters.IndexBufferBinds++;
        }

        void Draw(int count, int instances, int first, int start) override
        {
            BindSets(VK_PIPELINE_BIND_POINT_GRAPHICS);
            vkCmdDraw(Handle, count, instances, first, start);
            Counters.AddDraw(Current->Primitive, count, instances, false);
        }

        void DrawIndexed(int count, int instances, int first, int offset, int start) override
        {
            BindSets(VK_PIPELINE_BIND_POINT_GRAPHICS);
            vkCmdDrawIndexed(Handle, count, instances, first, offset, start);
            Counters.AddDraw(Current->Primitive, count, instances, true);
        }

        void Dispatch(int x, int y, int z) override
        {
            BindSets(VK_PIPELINE_BIND_POINT_COMPUTE);
            vkCmdDispatch(Handle, x, y, z);
            Counters.Dispatches++;
        }

        IComputePass* BeginComputePass(const ComputePassDesc& desc) override
        {
            Counters.ComputePasses++;
            Storage(3, 0, desc.RWBuffers, desc.NumRWBuffers);
            for (int i = 0; i < desc.NumRWTextures; i++)
                Slots[3].Images[i] = {VK_NULL_HANDLE, ((Texture*)desc.RWTextures[i])->Target(0, 0), VK_IMAGE_LAYOUT_GENERAL};
            return this;
        }

        void EndComputePass() override
        {
            Barrier();
        }

        void SetViewport(const Viewport& v) override
        {
            VkViewport viewport = {v.X, v.Y + v.Height, v.Width, -v.Height, v.MinDepth, v.MaxDepth};
            vkCmdSetViewport(Handle, 0, 1, &viewport);
        }

        void SetScissor(const ScissorRect& rect) override
        {
            VkRect2D scissor = {{rect.X, rect.Y}, {(unsigned int)rect.Width, (unsigned int)rect.Height}};
            vkCmdSetScissor(Handle, 0, 1, &scissor);
        }

        IRenderPass* BeginRenderPass(const ColorTargetInfo* colors, int count, const DepthTargetInfo* depth) override
        {
            Counters.RenderPasses++;
            VkRenderingInfo info = {VK_STRUCTURE_TYPE_RENDERING_INFO};
            info.layerCount = 1;
            VkRenderingAttachmentInfo targets[MAX_COLOR_TARGETS] = {}, depthInfo = {};
            auto attach = [&](VkRenderingAttachmentInfo& attachment, ITexture* image, int mip, int layer, LoadOp load, StoreOp store) {
                auto& texture = *(Texture*)image;
                attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                attachment.imageView = texture.Target(mip, layer);
                attachment.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
                attachment.loadOp = (VkAttachmentLoadOp)load;
                attachment.storeOp = (VkAttachmentStoreOp)store;
                info.renderArea.extent = {(unsigned int)std::max(1, texture.Desc.Width >> mip),
                                          (unsigned int)std::max(1, texture.Desc.Height >> mip)};
            };
            for (int i = 0; i < count; i++)
            {
                const auto& color = colors[i];
                attach(targets[i], color.Texture, color.MipLevel, color.Layer, color.Load, color.Store);
                memcpy(targets[i].clearValue.color.float32, color.ClearColor, sizeof(color.ClearColor));
            }
            info.colorAttachmentCount = count;
            info.pColorAttachments = targets;
            if (depth)
            {
                attach(depthInfo, depth->Texture, 0, depth->Layer, depth->Load, depth->Store);
                depthInfo.clearValue.depthStencil = {depth->ClearDepth, depth->ClearStencil};
                info.pDepthAttachment = &depthInfo;
                if (HasStencil(depth->Texture->GetDesc().Format))
                    info.pStencilAttachment = &depthInfo;
            }
            vkCmdBeginRendering(Handle, &info);
            SetViewport({0.0f, 0.0f, (float)info.renderArea.extent.width, (float)info.renderArea.extent.height});
            vkCmdSetScissor(Handle, 0, 1, &info.renderArea);
            return this;
        }

        void EndRenderPass() override
        {
            vkCmdEndRendering(Handle);
            Barrier();
        }

        ICopyPass* BeginCopyPass() override
        {
            Counters.CopyPasses++;
            return this;
        }

        void EndCopyPass() override
        {
            Barrier();
        }

        void UploadToBuffer(ITransferBuffer* source, int start, IBuffer* dest, int offset, int size, bool) override
        {
            VkBufferCopy copy = {(VkDeviceSize)start, (VkDeviceSize)offset, (VkDeviceSize)size};
            vkCmdCopyBuffer(Handle, ((Buffer*)source)->Handle, ((Buffer*)dest)->Handle, 1, &copy);
            Counters.Uploads++;
            Counters.UploadBytes += size;
        }

        static VkImageSubresourceLayers Layers(const TextureRegion& region)
        {
            return {((Texture*)region.Texture)->Aspect & ~VK_IMAGE_ASPECT_STENCIL_BIT, (unsigned int)region.MipLevel,
                    (unsigned int)region.Layer, 1};
        }

        static VkBufferImageCopy Region(const TextureTransferInfo& buffer, const TextureRegion& region)
        {
            return {(VkDeviceSize)buffer.Offset,
                    (unsigned int)buffer.PixelsPerRow,
                    (unsigned int)buffer.RowsPerLayer,
                    Layers(region),
                    {region.X, region.Y, region.Z},
                    {(unsigned int)region.Width, (unsigned int)region.Height, (unsigned int)region.Depth}};
        }

        void UploadToTexture(const TextureTransferInfo& source, const TextureRegion& dest, bool) override
        {
            auto copy = Region(source, dest);
            vkCmdCopyBufferToImage(Handle, ((Buffer*)source.TransferBuffer)->Handle, ((Texture*)dest.Texture)->Image,
                                   VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
            Counters.Uploads++;
            Counters.UploadBytes += GetTextureDataSize(dest.Texture->GetDesc().Format, dest.Width, dest.Height, dest.Depth);
        }

        void DownloadFromTexture(const TextureRegion& source, const TextureTransferInfo& dest) override
        {
            auto copy = Region(dest, source);
            vkCmdCopyImageToBuffer(Handle, ((Texture*)source.Texture)->Image, VK_IMAGE_LAYOUT_GENERAL,
                                   ((Buffer*)dest.TransferBuffer)->Handle, 1, &copy);
        }

        void CopyTexture(const TextureRegion& source, const TextureRegion& dest) override
        {
            VkImageCopy copy = {Layers(source),
                                {source.X, source.Y, source.Z},
                                Layers(dest),
                                {dest.X, dest.Y, dest.Z},
                                {(unsigned int)source.Width, (unsigned int)source.Height, (unsigned int)source.Depth}};
            vkCmdCopyImage(Handle, ((Texture*)source.Texture)->Image, VK_IMAGE_LAYOUT_GENERAL, ((Texture*)dest.Texture)->Image,
                           VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        }

        void Blit(Texture& source, Texture& dest, unsigned int from, unsigned int to, unsigned int layers)
        {
            auto extent = [](const TextureDesc& desc, unsigned int mip) {
                return VkOffset3D{std::max(1, desc.Width >> mip), std::max(1, desc.Height >> mip),
                                  desc.Type == TextureType::Texture3D ? std::max(1, desc.DepthOrLayers >> mip) : 1};
            };
            VkImageBlit blit = {{source.Aspect, from, 0, layers},
                                {{}, extent(source.Desc, from)},
                                {dest.Aspect, to, 0, layers},
                                {{}, extent(dest.Desc, to)}};
            vkCmdBlitImage(Handle, source.Image, VK_IMAGE_LAYOUT_GENERAL, dest.Image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
                           VK_FILTER_LINEAR);
            Barrier();
        }

        void BlitTexture(ITexture* source, ITexture* dest) override
        {
            Blit(*(Texture*)source, *(Texture*)dest, 0, 0, 1);
            Counters.Blits++;
        }
    };

    struct Device final : IDevice
    {
        Context Owner;
        Swapchain Swap{Owner};
        std::mutex Lock;
        std::vector<std::unique_ptr<Command>> Commands;
        ~Device()
        {
            if (Owner.Handle)
                vkDeviceWaitIdle(Owner.Handle);
        }

        GraphicsApi GetBackend() const override
        {
            return GraphicsApi::VulkanNative;
        }

        ShaderFormat GetShaderFormat() const override
        {
            return ShaderFormat::Spirv;
        }

        std::string GetDeviceName() const override
        {
            return std::string(Owner.Properties.deviceName) + " (vulkan_native)";
        }

        template <class Factory> auto CreateResource(Factory create) -> decltype(create())
        {
            try
            {
                return create();
            }
            catch (const std::exception& error)
            {
                TENLog(std::string("Native Vulkan resource creation failed: ") + error.what(), LogLevel::Error);
                return nullptr;
            }
        }

        std::unique_ptr<IBuffer> CreateBuffer(const BufferDesc& desc) override
        {
            return CreateResource([&]() {
                auto buffer = std::make_unique<Buffer>(Owner, desc.Size, desc.Usage);
                buffer->Create(VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                   VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                                   VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               false);
                return buffer;
            });
        }

        std::unique_ptr<ITransferBuffer> CreateTransferBuffer(TransferBufferUsage usage, int size) override
        {
            return CreateResource([&]() {
                auto buffer = std::make_unique<Buffer>(Owner, size, (unsigned int)usage);
                bool read = usage == TransferBufferUsage::Download;
                buffer->Create(read ? VK_BUFFER_USAGE_TRANSFER_DST_BIT : VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, read);
                return buffer;
            });
        }

        void* MapTransferBuffer(ITransferBuffer* transfer, bool cycle) override
        {
            auto& buffer = *(Buffer*)transfer;
            if (buffer.Usage == (unsigned int)TransferBufferUsage::Download)
            {
                Check(vmaInvalidateAllocation(Owner.Allocator, buffer.Allocation, 0, VK_WHOLE_SIZE));
            }
            else if (cycle)
            {
                buffer.Release();
                buffer.Create(VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
            }
            return buffer.Mapped;
        }

        void UnmapTransferBuffer(ITransferBuffer* transfer) override
        {
            auto& buffer = *(Buffer*)transfer;
            if (buffer.Usage == (unsigned int)TransferBufferUsage::Upload)
                Check(vmaFlushAllocation(Owner.Allocator, buffer.Allocation, 0, VK_WHOLE_SIZE));
        }

        std::unique_ptr<ITexture> CreateTexture(const TextureDesc& desc) override
        {
            return CreateResource([&]() {
                auto texture = std::make_unique<Texture>(Owner, desc);
                texture->Create();
                return texture;
            });
        }

        std::unique_ptr<ISampler> CreateSampler(const SamplerDesc& desc) override
        {
            return CreateResource([&]() {
                auto sampler = std::make_unique<Sampler>(Owner);
                VkSamplerCreateInfo info = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
                info.magFilter = (VkFilter)desc.MagFilter;
                info.minFilter = (VkFilter)desc.MinFilter;
                info.mipmapMode = (VkSamplerMipmapMode)desc.MipFilter;
                info.addressModeU = (VkSamplerAddressMode)desc.AddressU;
                info.addressModeV = (VkSamplerAddressMode)desc.AddressV;
                info.addressModeW = (VkSamplerAddressMode)desc.AddressW;
                info.mipLodBias = desc.MipLodBias;
                info.minLod = desc.MinLod;
                info.maxLod = desc.MaxLod;
                info.compareEnable = desc.EnableCompare;
                info.compareOp = (VkCompareOp)desc.Compare;
                info.anisotropyEnable = desc.MaxAnisotropy > 1;
                info.maxAnisotropy = std::min((float)desc.MaxAnisotropy, Owner.Properties.limits.maxSamplerAnisotropy);
                Check(vkCreateSampler(Owner.Handle, &info, nullptr, &sampler->Handle));
                return sampler;
            });
        }

        std::unique_ptr<IShader> CreateShader(const ShaderDesc& desc) override
        {
            return CreateResource([&]() {
                auto shader = std::make_unique<Shader>(Owner, desc);
                VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
                info.codeSize = desc.CodeSize;
                info.pCode = (const unsigned int*)desc.Code;
                Check(vkCreateShaderModule(Owner.Handle, &info, nullptr, &shader->Handle));
                return shader;
            });
        }

        std::unique_ptr<IGraphicsPipeline> CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) override
        {
            return CreateResource([&]() {
                auto pipeline = std::make_unique<Pipeline>(Owner);
                pipeline->Create(desc);
                return pipeline;
            });
        }

        std::unique_ptr<IComputePipeline> CreateComputePipeline(const ComputePipelineDesc& desc) override
        {
            return CreateResource([&]() {
                auto pipeline = std::make_unique<Pipeline>(Owner);
                auto& shader = *(Shader*)desc.Shader;
                pipeline->CreateLayout(shader, nullptr);
                VkComputePipelineCreateInfo info = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
                info.layout = pipeline->Layout;
                info.stage = shader.Stage();
                Check(vkCreateComputePipelines(Owner.Handle, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline->Handle));
                return pipeline;
            });
        }

        void GenerateMipmaps(ICommandBuffer* command, ITexture* image) override
        {
            auto& texture = *(Texture*)image;
            for (unsigned int mip = 1; mip < (unsigned int)texture.Desc.MipLevels; mip++)
                ((Command*)command)
                    ->Blit(texture, texture, mip - 1, mip,
                           texture.Desc.Type == TextureType::Texture3D ? 1 : texture.Desc.DepthOrLayers);
        }

        ICommandBuffer* AcquireCommandBuffer() override
        {
            std::lock_guard guard(Lock);
            Command* pending = nullptr;
            for (auto& command : Commands)
            {
                if (command->Recording)
                    continue;
                if (!command->Completion || command->Completion->Ready())
                {
                    command->Begin();
                    return command.get();
                }
                if (!pending)
                    pending = command.get();
            }
            if (Commands.size() >= 8 && pending)
            {
                pending->Completion->Wait();
                pending->Begin();
                return pending;
            }
            auto& command = Commands.emplace_back(std::make_unique<Command>(Owner, Swap));
            command->Begin();
            return command.get();
        }

        PixelFormat GetSwapchainFormat() const override
        {
            return Swap.FormatId;
        }

        static VkPresentModeKHR Mode(PresentMode mode)
        {
            return mode == PresentMode::Immediate ? VK_PRESENT_MODE_IMMEDIATE_KHR
                   : mode == PresentMode::Mailbox ? VK_PRESENT_MODE_MAILBOX_KHR
                                                  : VK_PRESENT_MODE_FIFO_KHR;
        }

        bool SupportsPresentMode(PresentMode mode) const override
        {
            return std::find(Swap.Modes.begin(), Swap.Modes.end(), Mode(mode)) != Swap.Modes.end();
        }

        void SetPresentMode(PresentMode mode) override
        {
            auto desired = SupportsPresentMode(mode) ? Mode(mode) : VK_PRESENT_MODE_FIFO_KHR;
            if (Swap.Mode != desired)
            {
                Swap.Mode = desired;
                Swap.Dirty = true;
            }
        }

        void ResizeSwapchain(int, int) override
        {
            Swap.Dirty = true;
        }

        void WaitIdle() override
        {
            std::lock_guard guard(Lock);
            std::lock_guard queueGuard(Owner.Lock);
            Check(vkDeviceWaitIdle(Owner.Handle));
            for (auto& command : Commands)
                if (!command->Recording)
                    command->Collect();
        }

        bool IsFenceSignaled(IFence* fence) override
        {
            return ((Ticket*)fence)->Completion->Ready();
        }

        void WaitForFence(IFence* fence) override
        {
            ((Ticket*)fence)->Completion->Wait();
        }

        bool SupportsTextureFormat(PixelFormat format, TextureType type, unsigned int usage) const override
        {
            VkImageFormatProperties props = {};
            return vkGetPhysicalDeviceImageFormatProperties(
                       Owner.GPU, Format(format), type == TextureType::Texture3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D,
                       VK_IMAGE_TILING_OPTIMAL, ImageUsage(usage),
                       type == TextureType::TextureCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0, &props) == VK_SUCCESS;
        }

        bool RequiresWindowThreadPresent() const override
        {
            return true;
        }
    };

    unsigned int WindowFlags()
    {
        return SDL_WINDOW_VULKAN;
    }

    std::unique_ptr<IDevice> CreateDevice(SDL_Window* window, bool, bool lowPower)
    {
        try
        {
            auto device = std::make_unique<Device>();
            device->Owner.Initialize(window, lowPower);
            device->Swap.Initialize();
            return device;
        }

        catch (const std::exception& error)
        {
            TENLog(std::string("Native Vulkan initialization failed: ") + error.what(), LogLevel::Warning);
            return nullptr;
        }
    }
} // namespace TEN::Renderer::RHI::Vulkan
#else
namespace TEN::Renderer::RHI::Vulkan
{

    unsigned int WindowFlags()
    {
        return 0;
    }

    std::unique_ptr<IDevice> CreateDevice(SDL_Window*, bool, bool)
    {
        TENLog("Native Vulkan requires the Vulkan SDK with Volk and VMA.", LogLevel::Warning);
        return nullptr;
    }
} // namespace TEN::Renderer::RHI::Vulkan
#endif
