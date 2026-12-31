#include "framework.h"
#include "Renderer/RHI/Vulkan/VulkanDevice.h"

#if __has_include(<volk/volk.h>) && __has_include(<vma/vk_mem_alloc.h>)

#define VOLK_IMPLEMENTATION
#include <volk/volk.h>

#define VMA_IMPLEMENTATION
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#include <vma/vk_mem_alloc.h>

#include <mutex>
#include <SDL3/SDL_vulkan.h>

#include "Renderer/RHI/MemoryTracker.h"

// Native Vulkan 1.3 backend: functions are loaded with Volk, memory is allocated with VMA, and rendering uses dynamic
// rendering on a single graphics, compute and present queue. Every image stays in the GENERAL layout and passes are
// separated by full memory barriers, which keeps the RHI hazard free without tracking resource states. Descriptor sets
// follow the SDL GPU SPIR-V convention, so the same shaders run on both Vulkan backends. Command buffers come from a pool
// and may be recorded on several threads; destroyed handles are retired and freed once the GPU is done with them.
// Under video memory pressure, memory priorities keep render targets and geometry resident before textures, and large
// uncompressed texture arrays keep their full resolution mip in a separate low priority allocation.

namespace TEN::Renderer::RHI::Vulkan
{
    constexpr auto COMMAND_BUFFER_POOL_SIZE = 8;          // Command buffers kept before a submitted one is waited on.
    constexpr auto SWAPCHAIN_IMAGE_COUNT    = 3;          // Minimum swapchain images; lets the CPU run a frame ahead.
    constexpr auto UNIFORM_BLOCK_SIZE       = 512 * 1024; // Host visible block that uniform pushes are suballocated from.

    // Allocations at least this large get their own memory block, so the driver can page them by priority.
    constexpr auto DEDICATED_ALLOCATION_SIZE_MIN = 1024 * 1024;

    // Uncompressed texture arrays at least this large keep their full resolution mip in a separate allocation.
    constexpr auto SPLIT_MIP_ARRAY_SIZE_MIN = 256ull * 1024 * 1024;

    // Memory priorities: the driver evicts lower priorities first when video memory runs out.
    constexpr auto MEMORY_PRIORITY_TARGET      = 1.0f;  // Render and depth targets, written every frame.
    constexpr auto MEMORY_PRIORITY_GEOMETRY    = 0.95f; // Large vertex, index and storage buffers.
    constexpr auto MEMORY_PRIORITY_COARSE_MIPS = 0.9f;  // Smaller mips of split texture arrays.
    constexpr auto MEMORY_PRIORITY_DEFAULT     = 0.5f;
    constexpr auto MEMORY_PRIORITY_DETAIL_MIP  = 0.1f;  // Full resolution mip of split texture arrays.

    // Descriptor pools are created on demand with these capacities and reset when their command buffer is reused.
    constexpr auto DESCRIPTOR_POOL_SET_COUNT           = 2048;
    constexpr auto DESCRIPTOR_POOL_SAMPLER_COUNT       = 4096;
    constexpr auto DESCRIPTOR_POOL_STORAGE_COUNT       = 2048;
    constexpr auto DESCRIPTOR_POOL_UNIFORM_COUNT       = 4096;
    constexpr auto DESCRIPTOR_POOL_STORAGE_IMAGE_COUNT = 512;

    // Binding slots of a command buffer: one per shader stage, indexed by ShaderStage, plus the read-write resources of
    // the current compute pass.
    constexpr auto READ_WRITE_BINDING_SLOT = 3;
    constexpr auto BINDING_SLOT_COUNT      = 4;
    constexpr auto DESCRIPTOR_SET_COUNT_MAX = 4;

    // Throws on any failed call; resource creation and initialization catch it and log the error.
    static void Check(VkResult result)
    {
        if (result != VK_SUCCESS)
            throw std::runtime_error(fmt::format("Vulkan error {}", (int)result));
    }

    static VkFormat ToVulkan(PixelFormat format)
    {
        switch (format)
        {
        case PixelFormat::R8Unorm:        return VK_FORMAT_R8_UNORM;
        case PixelFormat::RG8Unorm:       return VK_FORMAT_R8G8_UNORM;
        case PixelFormat::RGBA8Unorm:     return VK_FORMAT_R8G8B8A8_UNORM;
        case PixelFormat::RGBA8UnormSrgb: return VK_FORMAT_R8G8B8A8_SRGB;
        case PixelFormat::BGRA8Unorm:     return VK_FORMAT_B8G8R8A8_UNORM;
        case PixelFormat::BGRA8UnormSrgb: return VK_FORMAT_B8G8R8A8_SRGB;
        case PixelFormat::R16Float:       return VK_FORMAT_R16_SFLOAT;
        case PixelFormat::RG16Float:      return VK_FORMAT_R16G16_SFLOAT;
        case PixelFormat::RGBA16Float:    return VK_FORMAT_R16G16B16A16_SFLOAT;
        case PixelFormat::R32Float:       return VK_FORMAT_R32_SFLOAT;
        case PixelFormat::RG32Float:      return VK_FORMAT_R32G32_SFLOAT;
        case PixelFormat::RGBA32Float:    return VK_FORMAT_R32G32B32A32_SFLOAT;
        case PixelFormat::R11G11B10Float: return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        case PixelFormat::R32Uint:        return VK_FORMAT_R32_UINT;
        case PixelFormat::BC1Unorm:       return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
        case PixelFormat::BC2Unorm:       return VK_FORMAT_BC2_UNORM_BLOCK;
        case PixelFormat::BC3Unorm:       return VK_FORMAT_BC3_UNORM_BLOCK;
        case PixelFormat::BC4Unorm:       return VK_FORMAT_BC4_UNORM_BLOCK;
        case PixelFormat::BC5Unorm:       return VK_FORMAT_BC5_UNORM_BLOCK;
        case PixelFormat::BC7Unorm:       return VK_FORMAT_BC7_UNORM_BLOCK;
        case PixelFormat::D16Unorm:       return VK_FORMAT_D16_UNORM;
        case PixelFormat::D24UnormS8Uint: return VK_FORMAT_D24_UNORM_S8_UINT;
        case PixelFormat::D32Float:       return VK_FORMAT_D32_SFLOAT;
        case PixelFormat::D32FloatS8Uint: return VK_FORMAT_D32_SFLOAT_S8_UINT;
        default:                          return VK_FORMAT_UNDEFINED;
        }
    }

    // UByte4 is an integer attribute (UINT); the Norm variants are converted to float by the input assembler.
    static VkFormat ToVulkan(VertexElementFormat format)
    {
        switch (format)
        {
        case VertexElementFormat::Float:       return VK_FORMAT_R32_SFLOAT;
        case VertexElementFormat::Float2:      return VK_FORMAT_R32G32_SFLOAT;
        case VertexElementFormat::Float3:      return VK_FORMAT_R32G32B32_SFLOAT;
        case VertexElementFormat::Float4:      return VK_FORMAT_R32G32B32A32_SFLOAT;
        case VertexElementFormat::UByte4:      return VK_FORMAT_R8G8B8A8_UINT;
        case VertexElementFormat::UByte4Norm:  return VK_FORMAT_R8G8B8A8_UNORM;
        case VertexElementFormat::Byte4Norm:   return VK_FORMAT_R8G8B8A8_SNORM;
        case VertexElementFormat::Short2Norm:  return VK_FORMAT_R16G16_SNORM;
        case VertexElementFormat::UShort2Norm: return VK_FORMAT_R16G16_UNORM;
        case VertexElementFormat::Short4Norm:  return VK_FORMAT_R16G16B16A16_SNORM;
        case VertexElementFormat::Half2:       return VK_FORMAT_R16G16_SFLOAT;
        case VertexElementFormat::Half4:       return VK_FORMAT_R16G16B16A16_SFLOAT;
        case VertexElementFormat::UInt:        return VK_FORMAT_R32_UINT;
        default:                               return VK_FORMAT_UNDEFINED;
        }
    }

    static VkPrimitiveTopology ToVulkan(PrimitiveType type)
    {
        switch (type)
        {
        case PrimitiveType::TriangleStrip: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        case PrimitiveType::LineList:      return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
        case PrimitiveType::LineStrip:     return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
        case PrimitiveType::PointList:     return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
        default:                           return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        }
    }

    static VkCompareOp ToVulkan(CompareOp op)
    {
        switch (op)
        {
        case CompareOp::Never:          return VK_COMPARE_OP_NEVER;
        case CompareOp::Less:           return VK_COMPARE_OP_LESS;
        case CompareOp::Equal:          return VK_COMPARE_OP_EQUAL;
        case CompareOp::LessOrEqual:    return VK_COMPARE_OP_LESS_OR_EQUAL;
        case CompareOp::Greater:        return VK_COMPARE_OP_GREATER;
        case CompareOp::NotEqual:       return VK_COMPARE_OP_NOT_EQUAL;
        case CompareOp::GreaterOrEqual: return VK_COMPARE_OP_GREATER_OR_EQUAL;
        default:                        return VK_COMPARE_OP_ALWAYS;
        }
    }

    static VkStencilOp ToVulkan(StencilOp op)
    {
        switch (op)
        {
        case StencilOp::Zero:    return VK_STENCIL_OP_ZERO;
        case StencilOp::Replace: return VK_STENCIL_OP_REPLACE;
        default:                 return VK_STENCIL_OP_KEEP;
        }
    }

    static VkBlendFactor ToVulkan(BlendFactor factor)
    {
        switch (factor)
        {
        case BlendFactor::Zero:             return VK_BLEND_FACTOR_ZERO;
        case BlendFactor::SrcColor:         return VK_BLEND_FACTOR_SRC_COLOR;
        case BlendFactor::OneMinusSrcColor: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case BlendFactor::DstColor:         return VK_BLEND_FACTOR_DST_COLOR;
        case BlendFactor::OneMinusDstColor: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case BlendFactor::SrcAlpha:         return VK_BLEND_FACTOR_SRC_ALPHA;
        case BlendFactor::OneMinusSrcAlpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case BlendFactor::DstAlpha:         return VK_BLEND_FACTOR_DST_ALPHA;
        case BlendFactor::OneMinusDstAlpha: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        default:                            return VK_BLEND_FACTOR_ONE;
        }
    }

    static VkBlendOp ToVulkan(BlendOp op)
    {
        switch (op)
        {
        case BlendOp::Subtract:        return VK_BLEND_OP_SUBTRACT;
        case BlendOp::ReverseSubtract: return VK_BLEND_OP_REVERSE_SUBTRACT;
        case BlendOp::Min:             return VK_BLEND_OP_MIN;
        case BlendOp::Max:             return VK_BLEND_OP_MAX;
        default:                       return VK_BLEND_OP_ADD;
        }
    }

    static VkCullModeFlags ToVulkan(CullMode mode)
    {
        switch (mode)
        {
        case CullMode::Front: return VK_CULL_MODE_FRONT_BIT;
        case CullMode::Back:  return VK_CULL_MODE_BACK_BIT;
        default:              return VK_CULL_MODE_NONE;
        }
    }

    static VkFilter ToVulkan(Filter filter)
    {
        return (filter == Filter::Linear) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    }

    static VkSamplerMipmapMode ToVulkanMipmapMode(Filter filter)
    {
        return (filter == Filter::Linear) ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    }

    static VkSamplerAddressMode ToVulkan(AddressMode mode)
    {
        switch (mode)
        {
        case AddressMode::MirroredRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case AddressMode::ClampToEdge:    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        default:                          return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        }
    }

    static VkAttachmentLoadOp ToVulkan(LoadOp op)
    {
        switch (op)
        {
        case LoadOp::Clear:    return VK_ATTACHMENT_LOAD_OP_CLEAR;
        case LoadOp::DontCare: return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        default:               return VK_ATTACHMENT_LOAD_OP_LOAD;
        }
    }

    static VkAttachmentStoreOp ToVulkan(StoreOp op)
    {
        return (op == StoreOp::DontCare) ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
    }

    static VkShaderStageFlagBits ToVulkan(ShaderStage stage)
    {
        switch (stage)
        {
        case ShaderStage::Vertex: return VK_SHADER_STAGE_VERTEX_BIT;
        case ShaderStage::Pixel:  return VK_SHADER_STAGE_FRAGMENT_BIT;
        default:                  return VK_SHADER_STAGE_COMPUTE_BIT;
        }
    }

    static VkPresentModeKHR ToVulkan(PresentMode mode)
    {
        switch (mode)
        {
        case PresentMode::Immediate: return VK_PRESENT_MODE_IMMEDIATE_KHR;
        case PresentMode::Mailbox:   return VK_PRESENT_MODE_MAILBOX_KHR;
        default:                     return VK_PRESENT_MODE_FIFO_KHR;
        }
    }

    // Every image can be copied from and to, since blits, captures and mip generation work on any texture.
    static VkImageUsageFlags ToVulkanImageUsage(unsigned int usage)
    {
        VkImageUsageFlags flags = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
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

    // Layout change of a whole image; earlier writes are made visible to any later access.
    static VkImageMemoryBarrier GetLayoutTransition(VkImage image, VkImageAspectFlags aspect, VkImageLayout oldLayout, VkImageLayout newLayout)
    {
        auto barrier = VkImageMemoryBarrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        barrier.image = image;
        barrier.oldLayout = oldLayout;
        barrier.newLayout = newLayout;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.srcAccessMask = (oldLayout == VK_IMAGE_LAYOUT_UNDEFINED) ? 0 : VK_ACCESS_MEMORY_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        barrier.subresourceRange = { aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS };
        return barrier;
    }

    static bool HasExtension(const std::vector<VkExtensionProperties>& extensions, const char* name)
    {
        for (const auto& extension : extensions)
        {
            if (strcmp(extension.extensionName, name) == 0)
                return true;
        }

        return false;
    }

    // The preferred device type scores highest: discrete GPUs, or integrated ones when low power is requested.
    static int GetDeviceScore(VkPhysicalDeviceType type, bool preferLowPower)
    {
        auto preferredType = preferLowPower ? VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU : VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        if (type == preferredType)
            return 3;

        return (type == VK_PHYSICAL_DEVICE_TYPE_CPU) ? 1 : 2;
    }

    // Instance, device, queue and allocator shared by every object of the backend. Lock guards the queue, the retired
    // handles and the pending image transitions, which are used by every recording thread.
    class VulkanContext
    {
    public:
        SDL_Window*                Window            = nullptr;
        VkInstance                 Instance          = VK_NULL_HANDLE;
        VkSurfaceKHR               Surface           = VK_NULL_HANDLE;
        VkPhysicalDevice           PhysicalDevice    = VK_NULL_HANDLE;
        VkPhysicalDeviceProperties Properties        = {};
        VkDevice                   Device            = VK_NULL_HANDLE;
        VkQueue                    Queue             = VK_NULL_HANDLE;
        unsigned int               QueueFamily       = 0;
        VmaAllocator               Allocator         = VK_NULL_HANDLE;
        bool                       HasMemoryBudget   = false;
        bool                       HasMemoryPriority = false;
        bool                       HasPageableMemory = false;
        bool                       UsesSplitMips     = false; // Sparse binding of split texture arrays is available.

        std::mutex                         Lock               = {};
        std::vector<std::function<void()>> RetiredHandles     = {}; // Destroyed once the next submission completes.
        std::vector<VkImageMemoryBarrier>  PendingTransitions = {}; // Initial layouts of new images, run before the next submission.

        ~VulkanContext()
        {
            for (auto& destroy : RetiredHandles)
                destroy();

            if (Allocator != VK_NULL_HANDLE)
                vmaDestroyAllocator(Allocator);

            if (Device != VK_NULL_HANDLE)
                vkDestroyDevice(Device, nullptr);

            if (Surface != VK_NULL_HANDLE)
                SDL_Vulkan_DestroySurface(Instance, Surface, nullptr);

            if (Instance != VK_NULL_HANDLE)
                vkDestroyInstance(Instance, nullptr);
        }

        void Initialize(SDL_Window* window, bool preferLowPower)
        {
            Window = window;
            CreateInstance();
            SelectPhysicalDevice(preferLowPower);
            CreateDevice();
            CreateAllocator();

            TENLog(fmt::format("Native Vulkan 1.3: {}, VMA budget {}, priority {}, pageable {}.",
                Properties.deviceName, HasMemoryBudget, HasMemoryPriority, HasPageableMemory), LogLevel::Info);
        }

        void Retire(std::function<void()> destroy)
        {
            std::lock_guard guard(Lock);
            RetiredHandles.emplace_back(std::move(destroy));
        }

    private:
        void CreateInstance()
        {
            Check(volkInitialize());

            unsigned int extensionCount = 0;
            const auto* extensions = SDL_Vulkan_GetInstanceExtensions(&extensionCount);
            if (extensions == nullptr)
                throw std::runtime_error(SDL_GetError());

            auto app = VkApplicationInfo{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
            app.pApplicationName = "TombEngine";
            app.apiVersion = VK_API_VERSION_1_3;

            auto info = VkInstanceCreateInfo{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
            info.pApplicationInfo = &app;
            info.enabledExtensionCount = extensionCount;
            info.ppEnabledExtensionNames = extensions;
            Check(vkCreateInstance(&info, nullptr, &Instance));
            volkLoadInstance(Instance);

            if (!SDL_Vulkan_CreateSurface(Window, Instance, nullptr, &Surface))
                throw std::runtime_error(SDL_GetError());
        }

        // Picks the best scoring Vulkan 1.3 device with a queue family that does graphics, compute and presentation.
        void SelectPhysicalDevice(bool preferLowPower)
        {
            constexpr auto REQUIRED_QUEUE_FLAGS = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;

            unsigned int deviceCount = 0;
            Check(vkEnumeratePhysicalDevices(Instance, &deviceCount, nullptr));
            auto devices = std::vector<VkPhysicalDevice>(deviceCount);
            Check(vkEnumeratePhysicalDevices(Instance, &deviceCount, devices.data()));

            int bestScore = 0;
            for (auto device : devices)
            {
                auto props = VkPhysicalDeviceProperties{};
                vkGetPhysicalDeviceProperties(device, &props);
                if (props.apiVersion < VK_API_VERSION_1_3)
                    continue;

                unsigned int familyCount = 0;
                vkGetPhysicalDeviceQueueFamilyProperties(device, &familyCount, nullptr);
                auto families = std::vector<VkQueueFamilyProperties>(familyCount);
                vkGetPhysicalDeviceQueueFamilyProperties(device, &familyCount, families.data());

                for (unsigned int family = 0; family < familyCount; family++)
                {
                    auto canPresent = VkBool32{};
                    Check(vkGetPhysicalDeviceSurfaceSupportKHR(device, family, Surface, &canPresent));
                    if (!canPresent || (families[family].queueFlags & REQUIRED_QUEUE_FLAGS) != REQUIRED_QUEUE_FLAGS)
                        continue;

                    int score = GetDeviceScore(props.deviceType, preferLowPower);
                    if (score <= bestScore)
                        continue;

                    bestScore = score;
                    PhysicalDevice = device;
                    QueueFamily = family;
                    UsesSplitMips = (families[family].queueFlags & VK_QUEUE_SPARSE_BINDING_BIT) != 0;
                    Properties = props;
                }
            }

            if (PhysicalDevice == VK_NULL_HANDLE)
                throw std::runtime_error("No Vulkan 1.3 graphics and present queue.");
        }

        // Enables every supported core feature, dynamic rendering, and the memory budget, priority and pageable memory
        // extensions when available. Split mips also need sparse residency and a discrete GPU; TEN_VK_NO_SPARSE turns them off.
        void CreateDevice()
        {
            unsigned int extensionCount = 0;
            Check(vkEnumerateDeviceExtensionProperties(PhysicalDevice, nullptr, &extensionCount, nullptr));
            auto available = std::vector<VkExtensionProperties>(extensionCount);
            Check(vkEnumerateDeviceExtensionProperties(PhysicalDevice, nullptr, &extensionCount, available.data()));

            auto priorityFeatures = VkPhysicalDeviceMemoryPriorityFeaturesEXT{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PRIORITY_FEATURES_EXT };
            auto pageableFeatures = VkPhysicalDevicePageableDeviceLocalMemoryFeaturesEXT{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PAGEABLE_DEVICE_LOCAL_MEMORY_FEATURES_EXT };
            auto vulkan13Features = VkPhysicalDeviceVulkan13Features{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
            auto features = VkPhysicalDeviceFeatures2{ VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
            features.pNext = &vulkan13Features;
            vulkan13Features.pNext = &priorityFeatures;
            priorityFeatures.pNext = &pageableFeatures;
            vkGetPhysicalDeviceFeatures2(PhysicalDevice, &features);

            const auto& core = features.features;
            if (!vulkan13Features.dynamicRendering || !core.samplerAnisotropy || !core.depthClamp || !core.independentBlend ||
                !core.fillModeNonSolid || !core.textureCompressionBC)
            {
                throw std::runtime_error("Required Vulkan rendering features unavailable.");
            }

            HasMemoryBudget = HasExtension(available, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
            HasMemoryPriority = priorityFeatures.memoryPriority && HasExtension(available, VK_EXT_MEMORY_PRIORITY_EXTENSION_NAME);
            HasPageableMemory = HasMemoryPriority && pageableFeatures.pageableDeviceLocalMemory &&
                                HasExtension(available, VK_EXT_PAGEABLE_DEVICE_LOCAL_MEMORY_EXTENSION_NAME);
            UsesSplitMips = UsesSplitMips && HasMemoryPriority && core.sparseBinding && core.sparseResidencyImage2D &&
                            Properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU && SDL_getenv("TEN_VK_NO_SPARSE") == nullptr;

            auto extensions = std::vector<const char*>{ VK_KHR_SWAPCHAIN_EXTENSION_NAME };
            if (HasMemoryBudget)
                extensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

            if (HasMemoryPriority)
                extensions.push_back(VK_EXT_MEMORY_PRIORITY_EXTENSION_NAME);

            if (HasPageableMemory)
                extensions.push_back(VK_EXT_PAGEABLE_DEVICE_LOCAL_MEMORY_EXTENSION_NAME);

            // Of the Vulkan 1.3 features only dynamic rendering is enabled; extension features join the chain only if used.
            vulkan13Features = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
            vulkan13Features.dynamicRendering = true;
            vulkan13Features.pNext = HasMemoryPriority ? &priorityFeatures : nullptr;
            priorityFeatures.pNext = HasPageableMemory ? &pageableFeatures : nullptr;

            float queuePriority = 1.0f;
            auto queueInfo = VkDeviceQueueCreateInfo{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
            queueInfo.queueFamilyIndex = QueueFamily;
            queueInfo.queueCount = 1;
            queueInfo.pQueuePriorities = &queuePriority;

            auto info = VkDeviceCreateInfo{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
            info.pNext = &features;
            info.queueCreateInfoCount = 1;
            info.pQueueCreateInfos = &queueInfo;
            info.enabledExtensionCount = (unsigned int)extensions.size();
            info.ppEnabledExtensionNames = extensions.data();
            Check(vkCreateDevice(PhysicalDevice, &info, nullptr, &Device));

            volkLoadDevice(Device);
            vkGetDeviceQueue(Device, QueueFamily, 0, &Queue);
        }

        void CreateAllocator()
        {
            auto functions = VmaVulkanFunctions{};
            functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
            functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;

            auto info = VmaAllocatorCreateInfo{};
            info.instance = Instance;
            info.device = Device;
            info.physicalDevice = PhysicalDevice;
            info.vulkanApiVersion = VK_API_VERSION_1_3;
            info.pVulkanFunctions = &functions;

            if (HasMemoryBudget)
                info.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;

            if (HasMemoryPriority)
                info.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_PRIORITY_BIT;

            Check(vmaCreateAllocator(&info, &Allocator));
        }
    };

    // Large level texture arrays can exceed video memory. Their full resolution mip is bound to a low priority allocation
    // and the smaller mips to a high priority one, so under pressure the driver pages out detail first, without changing
    // sampling or dropping mips. Only for sparse resident 2D arrays whose mip tail is the coarse part.
    class VulkanSplitMipMemory
    {
    public:
        VmaAllocation Detail = VK_NULL_HANDLE; // Mip 0 of every layer.
        VmaAllocation Coarse = VK_NULL_HANDLE; // Every smaller mip and the mip tail.

        bool IsAllocated() const
        {
            return (Detail != VK_NULL_HANDLE);
        }

        void Release(VmaAllocator allocator) const
        {
            if (Detail != VK_NULL_HANDLE)
                vmaFreeMemory(allocator, Detail);

            if (Coarse != VK_NULL_HANDLE)
                vmaFreeMemory(allocator, Coarse);
        }

        // Creates a sparse image and binds its memory; false leaves nothing allocated, and the caller falls back to a regular image.
        bool Create(VulkanContext& context, VkImageCreateInfo info, VkImage& image)
        {
            info.flags |= VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT;

            auto props = VkImageFormatProperties{};
            if (vkGetPhysicalDeviceImageFormatProperties(context.PhysicalDevice, info.format, info.imageType, info.tiling,
                info.usage, info.flags, &props) != VK_SUCCESS || info.arrayLayers > props.maxArrayLayers)
            {
                return false;
            }

            unsigned int sparseFormatCount = 0;
            vkGetPhysicalDeviceSparseImageFormatProperties(context.PhysicalDevice, info.format, info.imageType,
                info.samples, info.usage, info.tiling, &sparseFormatCount, nullptr);
            if (sparseFormatCount == 0 || vkCreateImage(context.Device, &info, nullptr, &image) != VK_SUCCESS)
                return false;

            if (Bind(context, image, info))
                return true;

            vkDestroyImage(context.Device, image, nullptr);
            image = VK_NULL_HANDLE;
            Release(context.Allocator);
            *this = {};
            return false;
        }

    private:
        // Lists the tile binds of each mip before the tail and the opaque binds of the tail, with offsets relative to
        // their allocation, and returns the detail and coarse sizes. Zero coarse size means the image cannot be split.
        static void GetBinds(const VkSparseImageMemoryRequirements& sparse, const VkImageCreateInfo& info, VkDeviceSize tileSize,
                             std::vector<VkSparseImageMemoryBind>& tiles, std::vector<VkSparseMemoryBind>& tails, VkDeviceSize sizes[2])
        {
            const auto& format = sparse.formatProperties;
            const auto& granularity = format.imageGranularity;

            unsigned int tiledMipCount = std::min(info.mipLevels, sparse.imageMipTailFirstLod);
            for (unsigned int mip = 0; mip < tiledMipCount; mip++)
            {
                auto& size = sizes[(mip == 0) ? 0 : 1];
                unsigned int width = std::max(1u, info.extent.width >> mip);
                unsigned int height = std::max(1u, info.extent.height >> mip);
                auto layerSize = ((width + granularity.width - 1) / granularity.width) *
                                 ((height + granularity.height - 1) / granularity.height) * tileSize;

                for (unsigned int layer = 0; layer < info.arrayLayers; layer++)
                {
                    auto bind = VkSparseImageMemoryBind{};
                    bind.subresource = { VK_IMAGE_ASPECT_COLOR_BIT, mip, layer };
                    bind.extent = { width, height, 1 };
                    bind.memoryOffset = size;
                    tiles.push_back(bind);
                    size += layerSize;
                }
            }

            if (sparse.imageMipTailFirstLod >= info.mipLevels || sparse.imageMipTailSize == 0)
                return;

            unsigned int tailCount = (format.flags & VK_SPARSE_IMAGE_FORMAT_SINGLE_MIPTAIL_BIT) ? 1u : info.arrayLayers;
            for (unsigned int layer = 0; layer < tailCount; layer++)
            {
                auto bind = VkSparseMemoryBind{};
                bind.resourceOffset = sparse.imageMipTailOffset + (layer * sparse.imageMipTailStride);
                bind.size = sparse.imageMipTailSize;
                bind.memoryOffset = sizes[1];
                tails.push_back(bind);
                sizes[1] += bind.size;
            }
        }

        bool Bind(VulkanContext& context, VkImage image, const VkImageCreateInfo& info)
        {
            unsigned int requirementCount = 0;
            vkGetImageSparseMemoryRequirements(context.Device, image, &requirementCount, nullptr);
            if (requirementCount != 1)
                return false;

            auto sparse = VkSparseImageMemoryRequirements{};
            vkGetImageSparseMemoryRequirements(context.Device, image, &requirementCount, &sparse);

            const auto& format = sparse.formatProperties;
            const auto& granularity = format.imageGranularity;
            if (format.aspectMask != VK_IMAGE_ASPECT_COLOR_BIT || sparse.imageMipTailFirstLod == 0 ||
                granularity.width == 0 || granularity.height == 0 || granularity.depth != 1)
            {
                return false;
            }

            // Sparse tiles are as large as the alignment of the image memory.
            auto requirements = VkMemoryRequirements{};
            vkGetImageMemoryRequirements(context.Device, image, &requirements);

            auto tiles = std::vector<VkSparseImageMemoryBind>{};
            auto tails = std::vector<VkSparseMemoryBind>{};
            VkDeviceSize sizes[2] = {};
            GetBinds(sparse, info, requirements.alignment, tiles, tails, sizes);
            if (sizes[1] == 0)
                return false;

            VmaAllocationInfo memory[2] = {};
            if (!Allocate(context, requirements, sizes, memory))
                return false;

            for (auto& bind : tiles)
            {
                const auto& block = memory[(bind.subresource.mipLevel == 0) ? 0 : 1];
                bind.memory = block.deviceMemory;
                bind.memoryOffset += block.offset;
            }

            for (auto& bind : tails)
            {
                bind.memory = memory[1].deviceMemory;
                bind.memoryOffset += memory[1].offset;
            }

            return Submit(context, image, tiles, tails);
        }

        bool Allocate(VulkanContext& context, VkMemoryRequirements requirements, const VkDeviceSize sizes[2], VmaAllocationInfo memory[2])
        {
            for (int part = 0; part < 2; part++)
            {
                auto info = VmaAllocationCreateInfo{};
                info.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
                info.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
                info.priority = (part == 0) ? MEMORY_PRIORITY_DETAIL_MIP : MEMORY_PRIORITY_COARSE_MIPS;

                requirements.size = sizes[part];
                auto& allocation = (part == 0) ? Detail : Coarse;
                if (vmaAllocateMemory(context.Allocator, &requirements, &info, &allocation, &memory[part]) != VK_SUCCESS)
                    return false;
            }

            return true;
        }

        // Sparse binds are not ordered with regular submissions, so the bind is waited on before the image is used.
        static bool Submit(VulkanContext& context, VkImage image, const std::vector<VkSparseImageMemoryBind>& tiles,
                           const std::vector<VkSparseMemoryBind>& tails)
        {
            auto tileInfo = VkSparseImageMemoryBindInfo{ image, (unsigned int)tiles.size(), tiles.data() };
            auto tailInfo = VkSparseImageOpaqueMemoryBindInfo{ image, (unsigned int)tails.size(), tails.data() };

            auto info = VkBindSparseInfo{ VK_STRUCTURE_TYPE_BIND_SPARSE_INFO };
            info.imageBindCount = 1;
            info.pImageBinds = &tileInfo;
            info.imageOpaqueBindCount = tails.empty() ? 0 : 1;
            info.pImageOpaqueBinds = &tailInfo;

            auto fenceInfo = VkFenceCreateInfo{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
            auto fence = VkFence{};
            if (vkCreateFence(context.Device, &fenceInfo, nullptr, &fence) != VK_SUCCESS)
                return false;

            auto result = VK_SUCCESS;
            {
                std::lock_guard guard(context.Lock);
                result = vkQueueBindSparse(context.Queue, 1, &info, fence);
            }

            if (result == VK_SUCCESS)
                result = vkWaitForFences(context.Device, 1, &fence, true, UINT64_MAX);

            vkDestroyFence(context.Device, fence, nullptr);
            return (result == VK_SUCCESS);
        }
    };

    // Image of any dimension with a view of all its mips and layers. Target views of single mips and layers are
    // created on first use. Swapchain textures wrap images they do not own and have no allocation.
    class VulkanTexture : public ITexture
    {
    public:
        VulkanContext&             Context;
        TextureDesc                Desc       = {};
        VkImage                    Image      = VK_NULL_HANDLE;
        VmaAllocation              Allocation = VK_NULL_HANDLE;
        VulkanSplitMipMemory       SplitMips  = {};
        VkImageView                View       = VK_NULL_HANDLE;
        VkImageAspectFlags         Aspect     = VK_IMAGE_ASPECT_COLOR_BIT;
        MemoryAllocation           Tracked    = {};
        std::vector<VkImageView>   Targets    = {}; // Indexed by layer * MipLevels + mip.
        std::mutex                 Lock       = {};

        VulkanTexture(VulkanContext& context, const TextureDesc& desc) :
            Context(context),
            Desc(desc)
        {
        }

        ~VulkanTexture()
        {
            if (Allocation == VK_NULL_HANDLE && View == VK_NULL_HANDLE && !SplitMips.IsAllocated())
                return;

            Context.Retire([device = Context.Device, allocator = Context.Allocator, image = Image, allocation = Allocation,
                            view = View, splitMips = SplitMips, targets = std::move(Targets)]()
            {
                for (auto target : targets)
                {
                    if (target != VK_NULL_HANDLE)
                        vkDestroyImageView(device, target, nullptr);
                }

                vkDestroyImageView(device, view, nullptr);

                if (allocation != VK_NULL_HANDLE)
                {
                    vmaDestroyImage(allocator, image, allocation);
                }
                else if (splitMips.IsAllocated())
                {
                    vkDestroyImage(device, image, nullptr);
                    splitMips.Release(allocator);
                }
            });
        }

        const TextureDesc& GetDesc() const override { return Desc; }

        void Create()
        {
            bool isVolume = (Desc.Type == TextureType::Texture3D);
            bool isCube = (Desc.Type == TextureType::TextureCube);
            if (IsDepthFormat(Desc.Format))
                Aspect = VK_IMAGE_ASPECT_DEPTH_BIT | (HasStencil(Desc.Format) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);

            auto info = VkImageCreateInfo{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
            info.flags = isCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : (isVolume ? VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT : 0);
            info.imageType = isVolume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
            info.format = ToVulkan(Desc.Format);
            info.extent = { (unsigned int)Desc.Width, (unsigned int)Desc.Height, isVolume ? (unsigned int)Desc.DepthOrLayers : 1u };
            info.arrayLayers = isVolume ? 1 : Desc.DepthOrLayers;
            info.mipLevels = Desc.MipLevels;
            info.samples = (VkSampleCountFlagBits)Desc.SampleCount;
            info.usage = ToVulkanImageUsage(Desc.Usage);

            if (IsSplitMipCandidate() && SplitMips.Create(Context, info, Image))
            {
                TENLog("Native Vulkan: separate mip residency for " + Desc.Name + ".", LogLevel::Info);
            }
            else
            {
                auto allocationInfo = GetAllocationInfo();
                Check(vmaCreateImage(Context.Allocator, &info, &allocationInfo, &Image, &Allocation, nullptr));
            }

            Tracked = MemoryAllocation(GetTextureMemoryCategory(Desc), GetTextureMemorySize(Desc));
            Targets.resize(Desc.DepthOrLayers * Desc.MipLevels);
            View = CreateView(GetViewType(), Aspect & ~VK_IMAGE_ASPECT_STENCIL_BIT, 0, Desc.MipLevels, 0, info.arrayLayers);

            std::lock_guard guard(Context.Lock);
            Context.PendingTransitions.push_back(GetLayoutTransition(Image, Aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL));
        }

        VkImageView CreateView(VkImageViewType type, VkImageAspectFlags aspect, unsigned int firstMip, unsigned int mipCount,
                               unsigned int firstLayer, unsigned int layerCount)
        {
            auto info = VkImageViewCreateInfo{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
            info.image = Image;
            info.viewType = type;
            info.format = ToVulkan(Desc.Format);
            info.subresourceRange = { aspect, firstMip, mipCount, firstLayer, layerCount };

            auto view = VkImageView{};
            Check(vkCreateImageView(Context.Device, &info, nullptr, &view));
            return view;
        }

        // View of one mip and layer for rendering or compute writes. Single-mip 2D textures without stencil use the main view.
        VkImageView GetTargetView(int mip, int layer)
        {
            if (Desc.Type == TextureType::Texture2D && Desc.MipLevels == 1 && !HasStencil(Desc.Format))
                return View;

            std::lock_guard guard(Lock);
            auto& target = Targets[(layer * Desc.MipLevels) + mip];
            if (target == VK_NULL_HANDLE)
                target = CreateView(VK_IMAGE_VIEW_TYPE_2D, Aspect, mip, 1, layer, 1);

            return target;
        }

    private:
        VkImageViewType GetViewType() const
        {
            switch (Desc.Type)
            {
            case TextureType::Texture3D:      return VK_IMAGE_VIEW_TYPE_3D;
            case TextureType::TextureCube:    return VK_IMAGE_VIEW_TYPE_CUBE;
            case TextureType::Texture2DArray: return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            default:                          return VK_IMAGE_VIEW_TYPE_2D;
            }
        }

        // Large render and depth targets get dedicated top priority memory, so they stay resident before textures.
        VmaAllocationCreateInfo GetAllocationInfo() const
        {
            bool isTarget = IsDepthFormat(Desc.Format) || ((Desc.Usage & TextureUsage::ColorTarget) && Desc.MipLevels == 1);

            auto info = VmaAllocationCreateInfo{};
            info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
            info.priority = MEMORY_PRIORITY_DEFAULT;

            if (Context.HasMemoryPriority && isTarget && GetTextureMemorySize(Desc) >= DEDICATED_ALLOCATION_SIZE_MIN)
            {
                info.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
                info.priority = MEMORY_PRIORITY_TARGET;
            }

            return info;
        }

        // Only large uncompressed level texture arrays with mips are split; compressed levels are small enough.
        bool IsSplitMipCandidate() const
        {
            return (Context.UsesSplitMips && Desc.Type == TextureType::Texture2DArray && Desc.SampleCount == 1 &&
                    Desc.MipLevels > 1 && Desc.Format == PixelFormat::RGBA8Unorm && GetTextureMemorySize(Desc) >= SPLIT_MIP_ARRAY_SIZE_MIN);
        }
    };

    // Device buffers and transfer buffers share one type. Transfer buffers and the uniform blocks are persistently mapped.
    class VulkanBuffer : public IBuffer, public ITransferBuffer
    {
    public:
        VulkanContext&   Context;
        int              Size       = 0;
        unsigned int     Usage      = 0;
        VkBuffer         Handle     = VK_NULL_HANDLE;
        VmaAllocation    Allocation = VK_NULL_HANDLE;
        void*            Mapped     = nullptr;
        MemoryAllocation Tracked    = {};

        VulkanBuffer(VulkanContext& context, int size, unsigned int usage) :
            Context(context),
            Size(size),
            Usage(usage)
        {
        }

        ~VulkanBuffer()
        {
            Release();
        }

        int          GetSize() const override { return Size; }
        unsigned int GetUsage() const override { return Usage; }

        // Host buffers are mapped for sequential writes, or random reads when downloading. Uniform blocks prefer
        // device-local host visible memory; large device buffers get dedicated memory with geometry priority.
        void Create(VkBufferUsageFlags flags, bool isHost, bool isReadback = false)
        {
            auto info = VkBufferCreateInfo{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
            info.size = Size;
            info.usage = flags;

            auto allocationInfo = VmaAllocationCreateInfo{};
            allocationInfo.usage = isHost ? VMA_MEMORY_USAGE_AUTO_PREFER_HOST : VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
            allocationInfo.priority = MEMORY_PRIORITY_DEFAULT;

            if (!isHost && Context.HasMemoryPriority && Size >= DEDICATED_ALLOCATION_SIZE_MIN)
            {
                allocationInfo.flags = VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
                allocationInfo.priority = MEMORY_PRIORITY_GEOMETRY;
            }

            if (isHost)
            {
                if (flags & VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)
                    allocationInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

                allocationInfo.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
                    (isReadback ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
            }

            auto result = VmaAllocationInfo{};
            Check(vmaCreateBuffer(Context.Allocator, &info, &allocationInfo, &Handle, &Allocation, &result));
            Mapped = result.pMappedData;
            Tracked = MemoryAllocation(isHost ? MemoryCategory::TransferBuffer : MemoryCategory::Buffer, Size);
        }

        void Release()
        {
            if (Handle != VK_NULL_HANDLE)
            {
                Context.Retire([allocator = Context.Allocator, handle = Handle, allocation = Allocation]()
                {
                    vmaDestroyBuffer(allocator, handle, allocation);
                });
            }

            Handle = VK_NULL_HANDLE;
            Allocation = VK_NULL_HANDLE;
            Mapped = nullptr;
        }
    };

    class VulkanSampler : public ISampler
    {
    public:
        VulkanContext& Context;
        VkSampler      Handle = VK_NULL_HANDLE;

        VulkanSampler(VulkanContext& context) :
            Context(context)
        {
        }

        ~VulkanSampler()
        {
            Context.Retire([device = Context.Device, handle = Handle]() { vkDestroySampler(device, handle, nullptr); });
        }
    };

    // The SPIR-V code is not kept after the module is created.
    class VulkanShader : public IShader
    {
    public:
        VulkanContext& Context;
        ShaderDesc     Desc   = {};
        VkShaderModule Handle = VK_NULL_HANDLE;

        VulkanShader(VulkanContext& context, const ShaderDesc& desc) :
            Context(context),
            Desc(desc)
        {
            Desc.Code = nullptr;
        }

        ~VulkanShader()
        {
            vkDestroyShaderModule(Context.Device, Handle, nullptr);
        }

        const ShaderDesc& GetDesc() const override { return Desc; }

        VkPipelineShaderStageCreateInfo GetStageInfo() const
        {
            auto info = VkPipelineShaderStageCreateInfo{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
            info.stage = ToVulkan(Desc.Stage);
            info.module = Handle;
            info.pName = Desc.EntryPoint.c_str();
            return info;
        }
    };

    // Descriptor groups of the SDL GPU SPIR-V convention. Graphics pipelines use set 0 for the vertex resources, set 1
    // for the vertex uniforms, and sets 2 and 3 for the pixel resources and uniforms. Compute pipelines use set 0 for
    // read-only resources, set 1 for read-write resources and set 2 for uniforms.
    enum class DescriptorGroup
    {
        Resources, // Sampled textures, then read-only storage buffers.
        Uniforms,
        ReadWrite  // Storage images, then read-write storage buffers.
    };

    // Layout of one descriptor set. Bindings are numbered in the order of the counts below.
    class VulkanSetLayout
    {
    public:
        VkDescriptorSetLayout Handle              = VK_NULL_HANDLE;
        int                   Stage               = 0; // ShaderStage of the bindings, which selects the binding slot.
        int                   SamplerCount        = 0;
        int                   StorageBufferCount  = 0;
        int                   UniformCount        = 0;
        int                   StorageImageCount   = 0;
        int                   ReadWriteBufferCount = 0;

        int GetBindingCount() const
        {
            return (SamplerCount + StorageBufferCount + UniformCount + StorageImageCount + ReadWriteBufferCount);
        }

        bool IsReadWrite() const
        {
            return (StorageImageCount > 0 || ReadWriteBufferCount > 0);
        }

        void Create(VulkanContext& context, const VulkanShader& shader, DescriptorGroup group)
        {
            const auto& desc = shader.Desc;
            Stage = (int)desc.Stage;

            switch (group)
            {
            case DescriptorGroup::Resources:
                SamplerCount = desc.NumSamplers;
                StorageBufferCount = desc.NumStorageBuffers;
                break;

            case DescriptorGroup::Uniforms:
                UniformCount = desc.NumUniformBuffers;
                break;

            default:
                StorageImageCount = desc.NumRWStorageTextures;
                ReadWriteBufferCount = desc.NumRWStorageBuffers;
                break;
            }

            auto stageFlags = (VkShaderStageFlags)ToVulkan(desc.Stage);
            auto bindings = std::vector<VkDescriptorSetLayoutBinding>{};
            auto addBindings = [&](int count, VkDescriptorType type)
            {
                for (int i = 0; i < count; i++)
                    bindings.push_back({ (unsigned int)bindings.size(), type, 1, stageFlags, nullptr });
            };

            addBindings(SamplerCount, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
            addBindings(StorageBufferCount, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
            addBindings(UniformCount, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
            addBindings(StorageImageCount, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
            addBindings(ReadWriteBufferCount, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);

            auto info = VkDescriptorSetLayoutCreateInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
            info.bindingCount = (unsigned int)bindings.size();
            info.pBindings = bindings.data();
            Check(vkCreateDescriptorSetLayout(context.Device, &info, nullptr, &Handle));
        }
    };

    // Graphics and compute pipelines share one type: both are a pipeline, its layout and its descriptor set layouts.
    // Viewport and scissor are dynamic; attachment formats are given at creation for dynamic rendering.
    class VulkanPipeline : public IGraphicsPipeline, public IComputePipeline
    {
    public:
        VulkanContext&                                       Context;
        VkPipeline                                           Handle    = VK_NULL_HANDLE;
        VkPipelineLayout                                     Layout    = VK_NULL_HANDLE;
        std::array<VulkanSetLayout, DESCRIPTOR_SET_COUNT_MAX> Sets     = {};
        unsigned int                                         SetCount  = 0;
        PrimitiveType                                        Primitive = PrimitiveType::TriangleList;

        VulkanPipeline(VulkanContext& context) :
            Context(context)
        {
        }

        ~VulkanPipeline()
        {
            Context.Retire([device = Context.Device, handle = Handle, layout = Layout, sets = Sets]()
            {
                vkDestroyPipeline(device, handle, nullptr);
                vkDestroyPipelineLayout(device, layout, nullptr);

                for (const auto& set : sets)
                    vkDestroyDescriptorSetLayout(device, set.Handle, nullptr);
            });
        }

        void CreateLayout(const VulkanShader& firstShader, const VulkanShader* pixelShader)
        {
            if (firstShader.Desc.Stage == ShaderStage::Compute)
            {
                Sets[0].Create(Context, firstShader, DescriptorGroup::Resources);
                Sets[1].Create(Context, firstShader, DescriptorGroup::ReadWrite);
                Sets[2].Create(Context, firstShader, DescriptorGroup::Uniforms);
                SetCount = 3;
            }
            else
            {
                Sets[0].Create(Context, firstShader, DescriptorGroup::Resources);
                Sets[1].Create(Context, firstShader, DescriptorGroup::Uniforms);
                SetCount = 2;

                if (pixelShader != nullptr)
                {
                    Sets[2].Create(Context, *pixelShader, DescriptorGroup::Resources);
                    Sets[3].Create(Context, *pixelShader, DescriptorGroup::Uniforms);
                    SetCount = 4;
                }
            }

            VkDescriptorSetLayout handles[DESCRIPTOR_SET_COUNT_MAX] = {};
            for (unsigned int i = 0; i < SetCount; i++)
                handles[i] = Sets[i].Handle;

            auto info = VkPipelineLayoutCreateInfo{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
            info.setLayoutCount = SetCount;
            info.pSetLayouts = handles;
            Check(vkCreatePipelineLayout(Context.Device, &info, nullptr, &Layout));
        }

        void CreateGraphics(const GraphicsPipelineDesc& desc)
        {
            const auto& vertexShader = *(VulkanShader*)desc.VertexShader;
            const auto* pixelShader = (VulkanShader*)desc.PixelShader;
            CreateLayout(vertexShader, pixelShader);

            VkPipelineShaderStageCreateInfo stages[2] = { vertexShader.GetStageInfo() };
            if (pixelShader != nullptr)
                stages[1] = pixelShader->GetStageInfo();

            VkVertexInputBindingDescription bindings[MAX_VERTEX_BUFFERS] = {};
            VkVertexInputAttributeDescription attributes[MAX_VERTEX_ATTRIBUTES] = {};
            auto input = GetVertexInputState(desc.Layout, bindings, attributes);

            Primitive = desc.Primitive;
            auto assembly = VkPipelineInputAssemblyStateCreateInfo{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
            assembly.topology = ToVulkan(Primitive);

            auto viewport = VkPipelineViewportStateCreateInfo{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
            viewport.viewportCount = 1;
            viewport.scissorCount = 1;

            auto rasterizer = GetRasterizationState(desc.Rasterizer);
            auto depthStencil = GetDepthStencilState(desc.DepthStencil);

            auto multisample = VkPipelineMultisampleStateCreateInfo{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
            multisample.rasterizationSamples = (VkSampleCountFlagBits)desc.SampleCount;

            VkFormat colorFormats[MAX_COLOR_TARGETS] = {};
            VkPipelineColorBlendAttachmentState blends[MAX_COLOR_TARGETS] = {};
            for (int i = 0; i < desc.NumColorTargets; i++)
            {
                colorFormats[i] = ToVulkan(desc.ColorTargets[i].Format);
                blends[i] = GetBlendAttachmentState(desc.ColorTargets[i].Blend);
            }

            auto blend = VkPipelineColorBlendStateCreateInfo{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
            blend.attachmentCount = desc.NumColorTargets;
            blend.pAttachments = blends;

            VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
            auto dynamic = VkPipelineDynamicStateCreateInfo{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
            dynamic.dynamicStateCount = 2;
            dynamic.pDynamicStates = dynamicStates;

            auto rendering = VkPipelineRenderingCreateInfo{ VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
            rendering.colorAttachmentCount = desc.NumColorTargets;
            rendering.pColorAttachmentFormats = colorFormats;
            rendering.depthAttachmentFormat = ToVulkan(desc.DepthFormat);
            if (HasStencil(desc.DepthFormat))
                rendering.stencilAttachmentFormat = rendering.depthAttachmentFormat;

            auto info = VkGraphicsPipelineCreateInfo{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
            info.pNext = &rendering;
            info.layout = Layout;
            info.stageCount = (pixelShader != nullptr) ? 2 : 1;
            info.pStages = stages;
            info.pVertexInputState = &input;
            info.pInputAssemblyState = &assembly;
            info.pViewportState = &viewport;
            info.pRasterizationState = &rasterizer;
            info.pMultisampleState = &multisample;
            info.pDepthStencilState = &depthStencil;
            info.pColorBlendState = &blend;
            info.pDynamicState = &dynamic;
            Check(vkCreateGraphicsPipelines(Context.Device, VK_NULL_HANDLE, 1, &info, nullptr, &Handle));
        }

        void CreateCompute(const ComputePipelineDesc& desc)
        {
            const auto& shader = *(VulkanShader*)desc.Shader;
            CreateLayout(shader, nullptr);

            auto info = VkComputePipelineCreateInfo{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
            info.layout = Layout;
            info.stage = shader.GetStageInfo();
            Check(vkCreateComputePipelines(Context.Device, VK_NULL_HANDLE, 1, &info, nullptr, &Handle));
        }

    private:
        static VkPipelineVertexInputStateCreateInfo GetVertexInputState(const VertexLayout& layout, VkVertexInputBindingDescription* bindings,
                                                                        VkVertexInputAttributeDescription* attributes)
        {
            for (int i = 0; i < layout.NumBuffers; i++)
            {
                const auto& buffer = layout.Buffers[i];
                auto rate = (buffer.Rate == VertexInputRate::Instance) ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX;
                bindings[i] = { (unsigned int)buffer.Slot, (unsigned int)buffer.Stride, rate };
            }

            for (int i = 0; i < layout.NumAttributes; i++)
            {
                const auto& attribute = layout.Attributes[i];
                attributes[i] = { (unsigned int)attribute.Location, (unsigned int)attribute.BufferSlot, ToVulkan(attribute.Format), (unsigned int)attribute.Offset };
            }

            auto info = VkPipelineVertexInputStateCreateInfo{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
            info.vertexBindingDescriptionCount = layout.NumBuffers;
            info.pVertexBindingDescriptions = bindings;
            info.vertexAttributeDescriptionCount = layout.NumAttributes;
            info.pVertexAttributeDescriptions = attributes;
            return info;
        }

        // Depth clip off is depth clamp on.
        static VkPipelineRasterizationStateCreateInfo GetRasterizationState(const RasterizerState& state)
        {
            auto info = VkPipelineRasterizationStateCreateInfo{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
            info.lineWidth = 1.0f;
            info.depthClampEnable = !state.EnableDepthClip;
            info.polygonMode = (state.Fill == FillMode::Wireframe) ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
            info.cullMode = ToVulkan(state.Cull);
            info.frontFace = (state.Front == FrontFace::Clockwise) ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
            info.depthBiasEnable = state.EnableDepthBias;
            info.depthBiasConstantFactor = state.DepthBiasConstant;
            info.depthBiasSlopeFactor = state.DepthBiasSlope;
            info.depthBiasClamp = state.DepthBiasClamp;
            return info;
        }

        // The RHI has one stencil state for both faces, with full compare and write masks.
        static VkPipelineDepthStencilStateCreateInfo GetDepthStencilState(const DepthStencilState& state)
        {
            auto info = VkPipelineDepthStencilStateCreateInfo{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
            info.depthTestEnable = state.EnableDepthTest;
            info.depthWriteEnable = state.EnableDepthWrite;
            info.depthCompareOp = ToVulkan(state.DepthCompare);
            info.stencilTestEnable = state.EnableStencilTest;
            info.front.passOp = ToVulkan(state.StencilPassOp);
            info.front.compareOp = ToVulkan(state.StencilCompare);
            info.front.compareMask = 0xFF;
            info.front.writeMask = 0xFF;
            info.front.reference = state.StencilReference;
            info.back = info.front;
            return info;
        }

        // ColorWriteMask flags match the Vulkan color component bits.
        static VkPipelineColorBlendAttachmentState GetBlendAttachmentState(const BlendState& state)
        {
            auto attachment = VkPipelineColorBlendAttachmentState{};
            attachment.blendEnable = state.EnableBlend;
            attachment.srcColorBlendFactor = ToVulkan(state.SrcColor);
            attachment.dstColorBlendFactor = ToVulkan(state.DstColor);
            attachment.colorBlendOp = ToVulkan(state.ColorOp);
            attachment.srcAlphaBlendFactor = ToVulkan(state.SrcAlpha);
            attachment.dstAlphaBlendFactor = ToVulkan(state.DstAlpha);
            attachment.alphaBlendOp = ToVulkan(state.AlphaOp);
            attachment.colorWriteMask = state.WriteMask;
            return attachment;
        }
    };

    // Surface formats, present modes and images of the window swapchain. It is rebuilt lazily when marked dirty by a
    // resize, a present mode change or an out of date result.
    class VulkanSwapchain
    {
    public:
        VulkanContext&                              Context;
        VkSwapchainKHR                              Handle        = VK_NULL_HANDLE;
        VkSurfaceFormatKHR                          SurfaceFormat = {};
        PixelFormat                                 Format        = PixelFormat::Unknown;
        VkPresentModeKHR                            Mode          = VK_PRESENT_MODE_FIFO_KHR;
        std::vector<VkPresentModeKHR>               Modes         = {};
        std::vector<std::unique_ptr<VulkanTexture>> Images        = {};
        std::vector<VkSemaphore>                    Rendered      = {}; // Signaled by the submission, waited on by the present.
        bool                                        IsDirty       = true;

        VulkanSwapchain(VulkanContext& context) :
            Context(context)
        {
        }

        ~VulkanSwapchain()
        {
            if (Handle != VK_NULL_HANDLE)
                Clear();
        }

        // Chooses an 8-bit UNORM surface format and lists the present modes.
        void Initialize()
        {
            unsigned int formatCount = 0;
            Check(vkGetPhysicalDeviceSurfaceFormatsKHR(Context.PhysicalDevice, Context.Surface, &formatCount, nullptr));
            auto formats = std::vector<VkSurfaceFormatKHR>(formatCount);
            Check(vkGetPhysicalDeviceSurfaceFormatsKHR(Context.PhysicalDevice, Context.Surface, &formatCount, formats.data()));

            for (auto format : formats)
            {
                if (format.format != VK_FORMAT_B8G8R8A8_UNORM && format.format != VK_FORMAT_R8G8B8A8_UNORM)
                    continue;

                SurfaceFormat = format;
                Format = (format.format == VK_FORMAT_B8G8R8A8_UNORM) ? PixelFormat::BGRA8Unorm : PixelFormat::RGBA8Unorm;
                break;
            }

            if (Format == PixelFormat::Unknown)
                throw std::runtime_error("No UNORM swapchain format.");

            unsigned int modeCount = 0;
            Check(vkGetPhysicalDeviceSurfacePresentModesKHR(Context.PhysicalDevice, Context.Surface, &modeCount, nullptr));
            Modes.resize(modeCount);
            Check(vkGetPhysicalDeviceSurfacePresentModesKHR(Context.PhysicalDevice, Context.Surface, &modeCount, Modes.data()));
        }

        // Waits for the device, then rebuilds the swapchain at the window size. False while the window is minimized.
        bool Recreate()
        {
            auto caps = VkSurfaceCapabilitiesKHR{};
            Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(Context.PhysicalDevice, Context.Surface, &caps));

            auto extent = GetExtent(caps);
            if (extent.width == 0 || extent.height == 0)
                return false;

            {
                std::lock_guard guard(Context.Lock);
                Check(vkDeviceWaitIdle(Context.Device));
            }

            Clear();

            auto info = VkSwapchainCreateInfoKHR{ VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
            info.surface = Context.Surface;
            info.minImageCount = std::max((unsigned int)SWAPCHAIN_IMAGE_COUNT, caps.minImageCount);
            if (caps.maxImageCount > 0)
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
            Check(vkCreateSwapchainKHR(Context.Device, &info, nullptr, &Handle));

            CreateImages(extent);
            IsDirty = false;
            return true;
        }

    private:
        // The surface extent, or the window size in pixels when the surface leaves it to the swapchain.
        VkExtent2D GetExtent(const VkSurfaceCapabilitiesKHR& caps) const
        {
            auto extent = caps.currentExtent;
            if (extent.width != UINT_MAX)
                return extent;

            int width = 0;
            int height = 0;
            SDL_GetWindowSizeInPixels(Context.Window, &width, &height);
            extent.width = std::clamp((unsigned int)width, caps.minImageExtent.width, caps.maxImageExtent.width);
            extent.height = std::clamp((unsigned int)height, caps.minImageExtent.height, caps.maxImageExtent.height);
            return extent;
        }

        void CreateImages(VkExtent2D extent)
        {
            unsigned int imageCount = 0;
            Check(vkGetSwapchainImagesKHR(Context.Device, Handle, &imageCount, nullptr));
            auto images = std::vector<VkImage>(imageCount);
            Check(vkGetSwapchainImagesKHR(Context.Device, Handle, &imageCount, images.data()));

            auto desc = TextureDesc{};
            desc.Width = extent.width;
            desc.Height = extent.height;
            desc.Format = Format;
            desc.Usage = TextureUsage::ColorTarget;

            auto semaphoreInfo = VkSemaphoreCreateInfo{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            Rendered.resize(imageCount);
            for (unsigned int i = 0; i < imageCount; i++)
            {
                auto texture = std::make_unique<VulkanTexture>(Context, desc);
                texture->Image = images[i];
                texture->View = texture->CreateView(VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1);
                Images.push_back(std::move(texture));

                Check(vkCreateSemaphore(Context.Device, &semaphoreInfo, nullptr, &Rendered[i]));
            }
        }

        // Image views are destroyed here, so the texture destructors have nothing left to retire.
        void Clear()
        {
            for (auto& image : Images)
            {
                vkDestroyImageView(Context.Device, image->View, nullptr);
                image->View = VK_NULL_HANDLE;
            }

            Images.clear();

            for (auto semaphore : Rendered)
                vkDestroySemaphore(Context.Device, semaphore, nullptr);

            Rendered.clear();

            vkDestroySwapchainKHR(Context.Device, Handle, nullptr);
            Handle = VK_NULL_HANDLE;
        }
    };

    // Fence signaled by one submission. A command buffer reuses its fence once no ticket references it anymore.
    class VulkanSubmitFence
    {
    public:
        VkDevice Device = VK_NULL_HANDLE;
        VkFence  Handle = VK_NULL_HANDLE;

        VulkanSubmitFence(VkDevice device) :
            Device(device)
        {
            auto info = VkFenceCreateInfo{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
            Check(vkCreateFence(device, &info, nullptr, &Handle));
        }

        ~VulkanSubmitFence()
        {
            vkDestroyFence(Device, Handle, nullptr);
        }

        void Wait()
        {
            Check(vkWaitForFences(Device, 1, &Handle, true, UINT64_MAX));
        }

        bool IsSignaled()
        {
            return (vkGetFenceStatus(Device, Handle) == VK_SUCCESS);
        }
    };

    // RHI fence returned by SubmitWithFence; shares the submission fence with its command buffer.
    class VulkanFence : public IFence
    {
    public:
        std::shared_ptr<VulkanSubmitFence> Completion = nullptr;
    };

    // Resources bound to one binding slot. Descriptor sets are written again only for the groups that changed.
    struct VulkanBindings
    {
        VkDescriptorImageInfo  Images[MAX_SAMPLER_SLOTS]   = {};
        VkDescriptorBufferInfo Buffers[MAX_STORAGE_SLOTS]  = {};
        VkDescriptorBufferInfo Uniforms[MAX_UNIFORM_SLOTS] = {};
        bool                   IsDirty        = true;
        bool                   IsUniformDirty = true;
    };

    // Command buffer and its passes. Descriptor sets come from pools owned by the command buffer, and uniform pushes are
    // suballocated from its host visible blocks; both are reset when the command buffer is recorded again. A small setup
    // command buffer runs the initial layout transitions of new images before the first submission that may use them.
    class VulkanCommandBuffer : public ICommandBuffer, public IRenderPass, public ICopyPass, public IComputePass
    {
    public:
        VulkanContext&                             Context;
        VulkanSwapchain&                           Swapchain;
        VkCommandPool                              Pool              = VK_NULL_HANDLE;
        VkCommandBuffer                            Handle            = VK_NULL_HANDLE;
        VkCommandBuffer                            Setup             = VK_NULL_HANDLE;
        std::vector<VkDescriptorPool>              DescriptorPools   = {};
        int                                        DescriptorPoolIndex = 0;
        std::vector<std::unique_ptr<VulkanBuffer>> UniformBlocks     = {};
        int                                        UniformBlockIndex = 0;
        int                                        UniformOffset     = 0;
        VulkanBindings                             Slots[BINDING_SLOT_COUNT] = {};
        VulkanPipeline*                            CurrentPipeline   = nullptr;
        VkSemaphore                                Acquired          = VK_NULL_HANDLE; // Signaled when the swapchain image is ready.
        unsigned int                               ImageIndex        = 0;
        bool                                       IsPresenting      = false;
        std::atomic<bool>                          IsRecording       = false;
        std::shared_ptr<VulkanSubmitFence>         Completion        = nullptr;
        std::vector<std::function<void()>>         RetiredHandles    = {}; // Handles retired before the last submission.

        VulkanCommandBuffer(VulkanContext& context, VulkanSwapchain& swapchain) :
            Context(context),
            Swapchain(swapchain)
        {
            auto poolInfo = VkCommandPoolCreateInfo{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
            poolInfo.queueFamilyIndex = Context.QueueFamily;
            Check(vkCreateCommandPool(Context.Device, &poolInfo, nullptr, &Pool));

            auto allocateInfo = VkCommandBufferAllocateInfo{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
            allocateInfo.commandPool = Pool;
            allocateInfo.commandBufferCount = 1;
            Check(vkAllocateCommandBuffers(Context.Device, &allocateInfo, &Handle));
            Check(vkAllocateCommandBuffers(Context.Device, &allocateInfo, &Setup));

            auto semaphoreInfo = VkSemaphoreCreateInfo{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            Check(vkCreateSemaphore(Context.Device, &semaphoreInfo, nullptr, &Acquired));
        }

        ~VulkanCommandBuffer()
        {
            DestroyRetiredHandles();

            for (auto pool : DescriptorPools)
                vkDestroyDescriptorPool(Context.Device, pool, nullptr);

            vkDestroySemaphore(Context.Device, Acquired, nullptr);
            vkDestroyCommandPool(Context.Device, Pool, nullptr);
        }

        // Called only once the previous submission of this command buffer completed.
        void Begin()
        {
            IsRecording = true;
            ResetCounters();
            DestroyRetiredHandles();

            Check(vkResetCommandPool(Context.Device, Pool, 0));
            for (auto pool : DescriptorPools)
                Check(vkResetDescriptorPool(Context.Device, pool, 0));

            DescriptorPoolIndex = 0;
            UniformBlockIndex = 0;
            UniformOffset = 0;
            CurrentPipeline = nullptr;
            IsPresenting = false;

            for (auto& slot : Slots)
                slot = VulkanBindings{};

            auto info = VkCommandBufferBeginInfo{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
            info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            Check(vkBeginCommandBuffer(Handle, &info));
            InsertMemoryBarrier();
        }

        void DestroyRetiredHandles()
        {
            for (auto& destroy : RetiredHandles)
                destroy();

            RetiredHandles.clear();
        }

        // Command buffer.

        ITexture* AcquireSwapchainTexture() override
        {
            if (Swapchain.IsDirty && !Swapchain.Recreate())
                return nullptr;

            auto result = vkAcquireNextImageKHR(Context.Device, Swapchain.Handle, UINT64_MAX, Acquired, VK_NULL_HANDLE, &ImageIndex);
            if (result == VK_ERROR_OUT_OF_DATE_KHR)
            {
                Swapchain.IsDirty = true;
                return nullptr;
            }

            if (result == VK_SUBOPTIMAL_KHR)
            {
                Swapchain.IsDirty = true;
            }
            else
            {
                Check(result);
            }

            IsPresenting = true;
            TransitionSwapchainImage(VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
            return Swapchain.Images[ImageIndex].get();
        }

        void Submit() override
        {
            SubmitCommands(nullptr);
        }

        std::unique_ptr<IFence> SubmitWithFence() override
        {
            auto fence = std::make_unique<VulkanFence>();
            SubmitCommands(fence.get());
            return fence;
        }

        void PushDebugGroup(const char*) override {}
        void PopDebugGroup() override {}
        void InsertDebugLabel(const char*) override {}

        void PushUniforms(ShaderStage stage, int slot, const void* data, int size) override
        {
            if (size <= 0 || size > UNIFORM_BLOCK_SIZE || (unsigned int)size > Context.Properties.limits.maxUniformBufferRange)
                throw std::runtime_error("Invalid Vulkan uniform block size.");

            auto& block = GetUniformSpace(size);
            memcpy((char*)block.Mapped + UniformOffset, data, size);

            auto& bindings = Slots[(int)stage];
            bindings.Uniforms[slot] = { block.Handle, (VkDeviceSize)UniformOffset, (VkDeviceSize)size };
            bindings.IsUniformDirty = true;

            UniformOffset += size;
            Counters.UniformPushes++;
            Counters.UniformBytes += size;
        }

        IRenderPass* BeginRenderPass(const ColorTargetInfo* colors, int count, const DepthTargetInfo* depth) override
        {
            Counters.RenderPasses++;

            auto info = VkRenderingInfo{ VK_STRUCTURE_TYPE_RENDERING_INFO };
            info.layerCount = 1;

            VkRenderingAttachmentInfo colorAttachments[MAX_COLOR_TARGETS] = {};
            for (int i = 0; i < count; i++)
            {
                const auto& color = colors[i];
                SetAttachment(colorAttachments[i], info.renderArea.extent, *(VulkanTexture*)color.Texture, color.MipLevel, color.Layer, color.Load, color.Store);
                memcpy(colorAttachments[i].clearValue.color.float32, color.ClearColor, sizeof(color.ClearColor));
            }

            info.colorAttachmentCount = count;
            info.pColorAttachments = colorAttachments;

            auto depthAttachment = VkRenderingAttachmentInfo{};
            if (depth != nullptr)
            {
                SetAttachment(depthAttachment, info.renderArea.extent, *(VulkanTexture*)depth->Texture, 0, depth->Layer, depth->Load, depth->Store);
                depthAttachment.clearValue.depthStencil = { depth->ClearDepth, depth->ClearStencil };
                info.pDepthAttachment = &depthAttachment;

                if (HasStencil(depth->Texture->GetDesc().Format))
                    info.pStencilAttachment = &depthAttachment;
            }

            vkCmdBeginRendering(Handle, &info);
            SetViewport({ 0.0f, 0.0f, (float)info.renderArea.extent.width, (float)info.renderArea.extent.height });
            vkCmdSetScissor(Handle, 0, 1, &info.renderArea);
            return this;
        }

        ICopyPass* BeginCopyPass() override
        {
            Counters.CopyPasses++;
            return this;
        }

        IComputePass* BeginComputePass(const ComputePassDesc& desc) override
        {
            Counters.ComputePasses++;
            SetStorageBuffers(READ_WRITE_BINDING_SLOT, 0, desc.RWBuffers, desc.NumRWBuffers);

            auto& slot = Slots[READ_WRITE_BINDING_SLOT];
            for (int i = 0; i < desc.NumRWTextures; i++)
                slot.Images[i] = { VK_NULL_HANDLE, ((VulkanTexture*)desc.RWTextures[i])->GetTargetView(0, 0), VK_IMAGE_LAYOUT_GENERAL };

            return this;
        }

        // Render pass.

        void EndRenderPass() override
        {
            vkCmdEndRendering(Handle);
            InsertMemoryBarrier();
        }

        void BindPipeline(IGraphicsPipeline* pipeline) override
        {
            BindPipeline((VulkanPipeline*)pipeline, VK_PIPELINE_BIND_POINT_GRAPHICS);
        }

        void BindVertexBuffers(int first, const BufferBinding* bindings, int count) override
        {
            VkBuffer buffers[MAX_VERTEX_BUFFERS] = {};
            VkDeviceSize offsets[MAX_VERTEX_BUFFERS] = {};
            for (int i = 0; i < count; i++)
            {
                buffers[i] = ((VulkanBuffer*)bindings[i].Buffer)->Handle;
                offsets[i] = bindings[i].Offset;
            }

            vkCmdBindVertexBuffers(Handle, first, count, buffers, offsets);
            Counters.VertexBufferBinds += count;
        }

        void BindIndexBuffer(const BufferBinding& binding, IndexSize size) override
        {
            auto indexType = (size == IndexSize::Bits32) ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
            vkCmdBindIndexBuffer(Handle, ((VulkanBuffer*)binding.Buffer)->Handle, binding.Offset, indexType);
            Counters.IndexBufferBinds++;
        }

        void BindVertexSamplers(int first, const TextureSamplerBinding* bindings, int count) override
        {
            SetSamplers((int)ShaderStage::Vertex, first, bindings, count);
        }

        void BindPixelSamplers(int first, const TextureSamplerBinding* bindings, int count) override
        {
            SetSamplers((int)ShaderStage::Pixel, first, bindings, count);
        }

        void BindVertexStorageBuffers(int first, IBuffer* const* buffers, int count) override
        {
            SetStorageBuffers((int)ShaderStage::Vertex, first, buffers, count);
        }

        void BindPixelStorageBuffers(int first, IBuffer* const* buffers, int count) override
        {
            SetStorageBuffers((int)ShaderStage::Pixel, first, buffers, count);
        }

        // The viewport is flipped vertically (negative height), so clip space matches the other backends.
        void SetViewport(const Viewport& viewport) override
        {
            auto flipped = VkViewport{ viewport.X, viewport.Y + viewport.Height, viewport.Width, -viewport.Height, viewport.MinDepth, viewport.MaxDepth };
            vkCmdSetViewport(Handle, 0, 1, &flipped);
        }

        void SetScissor(const ScissorRect& rect) override
        {
            auto scissor = VkRect2D{ { rect.X, rect.Y }, { (unsigned int)rect.Width, (unsigned int)rect.Height } };
            vkCmdSetScissor(Handle, 0, 1, &scissor);
        }

        void Draw(int vertexCount, int instanceCount, int firstVertex, int firstInstance) override
        {
            FlushDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS);
            vkCmdDraw(Handle, vertexCount, instanceCount, firstVertex, firstInstance);
            Counters.AddDraw(CurrentPipeline->Primitive, vertexCount, instanceCount, false);
        }

        void DrawIndexed(int indexCount, int instanceCount, int firstIndex, int vertexOffset, int firstInstance) override
        {
            FlushDescriptorSets(VK_PIPELINE_BIND_POINT_GRAPHICS);
            vkCmdDrawIndexed(Handle, indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
            Counters.AddDraw(CurrentPipeline->Primitive, indexCount, instanceCount, true);
        }

        // Copy pass.

        void EndCopyPass() override
        {
            InsertMemoryBarrier();
        }

        void UploadToBuffer(ITransferBuffer* source, int sourceOffset, IBuffer* dest, int destOffset, int size, bool) override
        {
            auto copy = VkBufferCopy{ (VkDeviceSize)sourceOffset, (VkDeviceSize)destOffset, (VkDeviceSize)size };
            vkCmdCopyBuffer(Handle, ((VulkanBuffer*)source)->Handle, ((VulkanBuffer*)dest)->Handle, 1, &copy);
            Counters.Uploads++;
            Counters.UploadBytes += size;
        }

        void UploadToTexture(const TextureTransferInfo& source, const TextureRegion& dest, bool) override
        {
            auto copy = GetBufferImageCopy(source, dest);
            vkCmdCopyBufferToImage(Handle, ((VulkanBuffer*)source.TransferBuffer)->Handle, ((VulkanTexture*)dest.Texture)->Image,
                VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
            Counters.Uploads++;
            Counters.UploadBytes += GetTextureDataSize(dest.Texture->GetDesc().Format, dest.Width, dest.Height, dest.Depth);
        }

        void DownloadFromTexture(const TextureRegion& source, const TextureTransferInfo& dest) override
        {
            auto copy = GetBufferImageCopy(dest, source);
            vkCmdCopyImageToBuffer(Handle, ((VulkanTexture*)source.Texture)->Image, VK_IMAGE_LAYOUT_GENERAL,
                ((VulkanBuffer*)dest.TransferBuffer)->Handle, 1, &copy);
        }

        void CopyTexture(const TextureRegion& source, const TextureRegion& dest) override
        {
            auto copy = VkImageCopy
            {
                GetSubresourceLayers(source), { source.X, source.Y, source.Z },
                GetSubresourceLayers(dest), { dest.X, dest.Y, dest.Z },
                { (unsigned int)source.Width, (unsigned int)source.Height, (unsigned int)source.Depth }
            };
            vkCmdCopyImage(Handle, ((VulkanTexture*)source.Texture)->Image, VK_IMAGE_LAYOUT_GENERAL,
                ((VulkanTexture*)dest.Texture)->Image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        }

        void BlitTexture(ITexture* source, ITexture* dest) override
        {
            Blit(*(VulkanTexture*)source, *(VulkanTexture*)dest, 0, 0, 1);
            Counters.Blits++;
        }

        // Compute pass.

        void EndComputePass() override
        {
            InsertMemoryBarrier();
        }

        void BindPipeline(IComputePipeline* pipeline) override
        {
            BindPipeline((VulkanPipeline*)pipeline, VK_PIPELINE_BIND_POINT_COMPUTE);
        }

        void BindSamplers(int first, const TextureSamplerBinding* bindings, int count) override
        {
            SetSamplers((int)ShaderStage::Compute, first, bindings, count);
        }

        void BindStorageBuffers(int first, IBuffer* const* buffers, int count) override
        {
            SetStorageBuffers((int)ShaderStage::Compute, first, buffers, count);
        }

        void Dispatch(int groupCountX, int groupCountY, int groupCountZ) override
        {
            FlushDescriptorSets(VK_PIPELINE_BIND_POINT_COMPUTE);
            vkCmdDispatch(Handle, groupCountX, groupCountY, groupCountZ);
            Counters.Dispatches++;
        }

        // Linear blit between mips of the same or another texture, also used for mip generation.
        void Blit(VulkanTexture& source, VulkanTexture& dest, unsigned int sourceMip, unsigned int destMip, unsigned int layerCount)
        {
            auto blit = VkImageBlit
            {
                { source.Aspect, sourceMip, 0, layerCount }, { {}, GetMipExtent(source.Desc, sourceMip) },
                { dest.Aspect, destMip, 0, layerCount }, { {}, GetMipExtent(dest.Desc, destMip) }
            };
            vkCmdBlitImage(Handle, source.Image, VK_IMAGE_LAYOUT_GENERAL, dest.Image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
            InsertMemoryBarrier();
        }

    private:
        static VkOffset3D GetMipExtent(const TextureDesc& desc, unsigned int mip)
        {
            int depth = (desc.Type == TextureType::Texture3D) ? std::max(1, desc.DepthOrLayers >> mip) : 1;
            return VkOffset3D{ std::max(1, desc.Width >> mip), std::max(1, desc.Height >> mip), depth };
        }

        static VkImageSubresourceLayers GetSubresourceLayers(const TextureRegion& region)
        {
            auto aspect = ((VulkanTexture*)region.Texture)->Aspect & ~VK_IMAGE_ASPECT_STENCIL_BIT;
            return { aspect, (unsigned int)region.MipLevel, (unsigned int)region.Layer, 1 };
        }

        static VkBufferImageCopy GetBufferImageCopy(const TextureTransferInfo& buffer, const TextureRegion& region)
        {
            return
            {
                (VkDeviceSize)buffer.Offset, (unsigned int)buffer.PixelsPerRow, (unsigned int)buffer.RowsPerLayer,
                GetSubresourceLayers(region), { region.X, region.Y, region.Z },
                { (unsigned int)region.Width, (unsigned int)region.Height, (unsigned int)region.Depth }
            };
        }

        // Images stay in GENERAL between passes, so a full memory barrier makes the writes of a pass visible to the next.
        void InsertMemoryBarrier()
        {
            auto barrier = VkMemoryBarrier{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
            barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            vkCmdPipelineBarrier(Handle, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
        }

        void TransitionSwapchainImage(VkImageLayout oldLayout, VkImageLayout newLayout)
        {
            auto barrier = GetLayoutTransition(Swapchain.Images[ImageIndex]->Image, VK_IMAGE_ASPECT_COLOR_BIT, oldLayout, newLayout);
            vkCmdPipelineBarrier(Handle, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        }

        // Records the pending image transitions into the setup command buffer; false when there are none.
        bool RecordPendingTransitions()
        {
            if (Context.PendingTransitions.empty())
                return false;

            auto info = VkCommandBufferBeginInfo{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
            Check(vkBeginCommandBuffer(Setup, &info));
            vkCmdPipelineBarrier(Setup, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr,
                (unsigned int)Context.PendingTransitions.size(), Context.PendingTransitions.data());
            Check(vkEndCommandBuffer(Setup));

            Context.PendingTransitions.clear();
            return true;
        }

        // Ends recording, flushes the uniform blocks and submits, then presents when a swapchain image was acquired. Images
        // created by any thread get their initial layout first, in queue order. Handles retired so far are destroyed when
        // this command buffer is recorded again, after this submission and all earlier work completed.
        void SubmitCommands(VulkanFence* fence)
        {
            if (IsPresenting)
                TransitionSwapchainImage(VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);

            Check(vkEndCommandBuffer(Handle));

            for (int i = 0; i <= UniformBlockIndex && i < (int)UniformBlocks.size(); i++)
                Check(vmaFlushAllocation(Context.Allocator, UniformBlocks[i]->Allocation, 0, VK_WHOLE_SIZE));

            if (Completion != nullptr && Completion.use_count() == 1)
            {
                Check(vkResetFences(Context.Device, 1, &Completion->Handle));
            }
            else
            {
                Completion = std::make_shared<VulkanSubmitFence>(Context.Device);
            }

            if (fence != nullptr)
                fence->Completion = Completion;

            std::lock_guard guard(Context.Lock);

            VkCommandBuffer commandBuffers[] = { Setup, Handle };
            bool hasSetup = RecordPendingTransitions();

            auto waitStage = (VkPipelineStageFlags)VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
            auto info = VkSubmitInfo{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
            info.commandBufferCount = hasSetup ? 2 : 1;
            info.pCommandBuffers = hasSetup ? &commandBuffers[0] : &commandBuffers[1];

            if (IsPresenting)
            {
                info.waitSemaphoreCount = 1;
                info.pWaitSemaphores = &Acquired;
                info.pWaitDstStageMask = &waitStage;
                info.signalSemaphoreCount = 1;
                info.pSignalSemaphores = &Swapchain.Rendered[ImageIndex];
            }

            Check(vkQueueSubmit(Context.Queue, 1, &info, Completion->Handle));
            RetiredHandles.swap(Context.RetiredHandles);

            if (IsPresenting)
                Present();

            IsRecording = false;
        }

        void Present()
        {
            auto info = VkPresentInfoKHR{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
            info.waitSemaphoreCount = 1;
            info.pWaitSemaphores = &Swapchain.Rendered[ImageIndex];
            info.swapchainCount = 1;
            info.pSwapchains = &Swapchain.Handle;
            info.pImageIndices = &ImageIndex;

            auto result = vkQueuePresentKHR(Context.Queue, &info);
            if (result == VK_SUBOPTIMAL_KHR || result == VK_ERROR_OUT_OF_DATE_KHR)
            {
                Swapchain.IsDirty = true;
            }
            else
            {
                Check(result);
            }
        }

        // Aligned space for one uniform push, in the current block or the next one, created when needed.
        VulkanBuffer& GetUniformSpace(int size)
        {
            int alignment = (int)Context.Properties.limits.minUniformBufferOffsetAlignment;
            UniformOffset = (UniformOffset + alignment - 1) & ~(alignment - 1);
            if (UniformOffset + size > UNIFORM_BLOCK_SIZE)
            {
                UniformBlockIndex++;
                UniformOffset = 0;
            }

            if (UniformBlockIndex >= (int)UniformBlocks.size())
            {
                auto block = std::make_unique<VulkanBuffer>(Context, UNIFORM_BLOCK_SIZE, 0);
                block->Create(VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
                UniformBlocks.push_back(std::move(block));
            }

            return *UniformBlocks[UniformBlockIndex];
        }

        // Binding a new pipeline invalidates every descriptor set, since the layouts may differ.
        void BindPipeline(VulkanPipeline* pipeline, VkPipelineBindPoint bindPoint)
        {
            if (CurrentPipeline == pipeline)
                return;

            CurrentPipeline = pipeline;
            vkCmdBindPipeline(Handle, bindPoint, pipeline->Handle);

            for (auto& slot : Slots)
            {
                slot.IsDirty = true;
                slot.IsUniformDirty = true;
            }

            Counters.PipelineBinds++;
        }

        void SetSamplers(int slotIndex, int first, const TextureSamplerBinding* bindings, int count)
        {
            auto& slot = Slots[slotIndex];
            slot.IsDirty = true;

            for (int i = 0; i < count; i++)
            {
                const auto* texture = (VulkanTexture*)bindings[i].Texture;
                const auto* sampler = (VulkanSampler*)bindings[i].Sampler;
                slot.Images[first + i] =
                {
                    (sampler != nullptr) ? sampler->Handle : VK_NULL_HANDLE,
                    (texture != nullptr) ? texture->View : VK_NULL_HANDLE,
                    VK_IMAGE_LAYOUT_GENERAL
                };
            }

            Counters.TextureBinds += count;
        }

        void SetStorageBuffers(int slotIndex, int first, IBuffer* const* buffers, int count)
        {
            auto& slot = Slots[slotIndex];
            slot.IsDirty = true;

            for (int i = 0; i < count; i++)
            {
                auto handle = (buffers[i] != nullptr) ? ((VulkanBuffer*)buffers[i])->Handle : VK_NULL_HANDLE;
                slot.Buffers[first + i] = { handle, 0, VK_WHOLE_SIZE };
            }

            Counters.StorageBufferBinds += count;
        }

        // Allocates from the current descriptor pool, moving to the next one, created when needed, once it is full.
        VkDescriptorSet AllocateDescriptorSet(VkDescriptorSetLayout layout)
        {
            while (true)
            {
                if (DescriptorPoolIndex == (int)DescriptorPools.size())
                    DescriptorPools.push_back(CreateDescriptorPool());

                auto info = VkDescriptorSetAllocateInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
                info.descriptorPool = DescriptorPools[DescriptorPoolIndex];
                info.descriptorSetCount = 1;
                info.pSetLayouts = &layout;

                auto set = VkDescriptorSet{};
                auto result = vkAllocateDescriptorSets(Context.Device, &info, &set);
                if (result == VK_ERROR_OUT_OF_POOL_MEMORY || result == VK_ERROR_FRAGMENTED_POOL)
                {
                    DescriptorPoolIndex++;
                    continue;
                }

                Check(result);
                return set;
            }
        }

        VkDescriptorPool CreateDescriptorPool()
        {
            VkDescriptorPoolSize sizes[] =
            {
                { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, DESCRIPTOR_POOL_SAMPLER_COUNT },
                { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, DESCRIPTOR_POOL_STORAGE_COUNT },
                { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, DESCRIPTOR_POOL_UNIFORM_COUNT },
                { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, DESCRIPTOR_POOL_STORAGE_IMAGE_COUNT }
            };

            auto info = VkDescriptorPoolCreateInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
            info.maxSets = DESCRIPTOR_POOL_SET_COUNT;
            info.poolSizeCount = (unsigned int)std::size(sizes);
            info.pPoolSizes = sizes;

            auto pool = VkDescriptorPool{};
            Check(vkCreateDescriptorPool(Context.Device, &info, nullptr, &pool));
            return pool;
        }

        // Writes and binds a new descriptor set for every set of the current pipeline whose bindings changed. Unbound
        // slots are left unwritten. Uniform sets and resource sets are tracked separately.
        void FlushDescriptorSets(VkPipelineBindPoint bindPoint)
        {
            for (unsigned int setIndex = 0; setIndex < CurrentPipeline->SetCount; setIndex++)
            {
                const auto& layout = CurrentPipeline->Sets[setIndex];
                if (layout.GetBindingCount() == 0)
                    continue;

                auto& bindings = Slots[layout.IsReadWrite() ? READ_WRITE_BINDING_SLOT : layout.Stage];
                auto& isDirty = (layout.UniformCount > 0) ? bindings.IsUniformDirty : bindings.IsDirty;
                if (!isDirty)
                    continue;

                isDirty = false;
                auto set = AllocateDescriptorSet(layout.Handle);
                WriteDescriptorSet(set, layout, bindings);
                vkCmdBindDescriptorSets(Handle, bindPoint, CurrentPipeline->Layout, setIndex, 1, &set, 0, nullptr);
            }
        }

        void WriteDescriptorSet(VkDescriptorSet set, const VulkanSetLayout& layout, const VulkanBindings& bindings)
        {
            VkWriteDescriptorSet writes[MAX_SAMPLER_SLOTS + MAX_STORAGE_SLOTS] = {};
            unsigned int writeCount = 0;
            auto addWrite = [&](unsigned int binding, VkDescriptorType type, const VkDescriptorImageInfo* image, const VkDescriptorBufferInfo* buffer)
            {
                auto& write = writes[writeCount++];
                write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                write.dstSet = set;
                write.dstBinding = binding;
                write.descriptorCount = 1;
                write.descriptorType = type;
                write.pImageInfo = image;
                write.pBufferInfo = buffer;
            };

            auto imageType = layout.IsReadWrite() ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            int imageCount = layout.SamplerCount + layout.StorageImageCount;
            for (int i = 0; i < imageCount; i++)
            {
                if (bindings.Images[i].imageView != VK_NULL_HANDLE)
                    addWrite(i, imageType, &bindings.Images[i], nullptr);
            }

            for (int i = 0; i < (layout.StorageBufferCount + layout.ReadWriteBufferCount); i++)
            {
                if (bindings.Buffers[i].buffer != VK_NULL_HANDLE)
                    addWrite(imageCount + i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &bindings.Buffers[i]);
            }

            for (int i = 0; i < layout.UniformCount; i++)
            {
                if (bindings.Uniforms[i].buffer != VK_NULL_HANDLE)
                    addWrite(i, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &bindings.Uniforms[i]);
            }

            vkUpdateDescriptorSets(Context.Device, writeCount, writes, 0, nullptr);
        }

        // Fills one attachment of a pass; the render area is the size of the attachment mip.
        void SetAttachment(VkRenderingAttachmentInfo& attachment, VkExtent2D& renderArea, VulkanTexture& texture, int mip, int layer, LoadOp load, StoreOp store)
        {
            attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            attachment.imageView = texture.GetTargetView(mip, layer);
            attachment.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            attachment.loadOp = ToVulkan(load);
            attachment.storeOp = ToVulkan(store);

            renderArea = { (unsigned int)std::max(1, texture.Desc.Width >> mip), (unsigned int)std::max(1, texture.Desc.Height >> mip) };
        }
    };

    // Owns the context, the swapchain and the command buffer pool. Presentation must run on the window thread.
    class VulkanDevice : public IDevice
    {
    public:
        VulkanContext                                     Context   = {};
        VulkanSwapchain                                   Swapchain = VulkanSwapchain(Context);
        std::mutex                                        Lock      = {}; // Guards the command buffer pool.
        std::vector<std::unique_ptr<VulkanCommandBuffer>> CommandBuffers = {};

        ~VulkanDevice()
        {
            if (Context.Device != VK_NULL_HANDLE)
                vkDeviceWaitIdle(Context.Device);
        }

        GraphicsApi  GetBackend() const override { return GraphicsApi::VulkanNative; }
        ShaderFormat GetShaderFormat() const override { return ShaderFormat::Spirv; }
        std::string  GetDeviceName() const override { return std::string(Context.Properties.deviceName) + " (vulkan_native)"; }
        PixelFormat  GetSwapchainFormat() const override { return Swapchain.Format; }
        bool         RequiresWindowThreadPresent() const override { return true; }

        std::unique_ptr<IBuffer> CreateBuffer(const BufferDesc& desc) override
        {
            constexpr auto BUFFER_USAGE = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                          VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                                          VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

            return TryCreate([&]()
            {
                auto buffer = std::make_unique<VulkanBuffer>(Context, desc.Size, desc.Usage);
                buffer->Create(BUFFER_USAGE, false);
                return buffer;
            });
        }

        std::unique_ptr<ITransferBuffer> CreateTransferBuffer(TransferBufferUsage usage, int size) override
        {
            return TryCreate([&]()
            {
                bool isDownload = (usage == TransferBufferUsage::Download);
                auto buffer = std::make_unique<VulkanBuffer>(Context, size, (unsigned int)usage);
                buffer->Create(isDownload ? VK_BUFFER_USAGE_TRANSFER_DST_BIT : VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, isDownload);
                return buffer;
            });
        }

        // Downloads are invalidated before reading. Cycling an upload buffer replaces its memory, so data still in flight
        // is not overwritten; the old buffer is retired.
        void* MapTransferBuffer(ITransferBuffer* transferBuffer, bool cycle) override
        {
            auto& buffer = *(VulkanBuffer*)transferBuffer;
            if (buffer.Usage == (unsigned int)TransferBufferUsage::Download)
            {
                Check(vmaInvalidateAllocation(Context.Allocator, buffer.Allocation, 0, VK_WHOLE_SIZE));
            }
            else if (cycle)
            {
                buffer.Release();
                buffer.Create(VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
            }

            return buffer.Mapped;
        }

        void UnmapTransferBuffer(ITransferBuffer* transferBuffer) override
        {
            auto& buffer = *(VulkanBuffer*)transferBuffer;
            if (buffer.Usage == (unsigned int)TransferBufferUsage::Upload)
                Check(vmaFlushAllocation(Context.Allocator, buffer.Allocation, 0, VK_WHOLE_SIZE));
        }

        std::unique_ptr<ITexture> CreateTexture(const TextureDesc& desc) override
        {
            return TryCreate([&]()
            {
                auto texture = std::make_unique<VulkanTexture>(Context, desc);
                texture->Create();
                return texture;
            });
        }

        std::unique_ptr<ISampler> CreateSampler(const SamplerDesc& desc) override
        {
            return TryCreate([&]()
            {
                auto info = VkSamplerCreateInfo{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
                info.magFilter = ToVulkan(desc.MagFilter);
                info.minFilter = ToVulkan(desc.MinFilter);
                info.mipmapMode = ToVulkanMipmapMode(desc.MipFilter);
                info.addressModeU = ToVulkan(desc.AddressU);
                info.addressModeV = ToVulkan(desc.AddressV);
                info.addressModeW = ToVulkan(desc.AddressW);
                info.mipLodBias = desc.MipLodBias;
                info.minLod = desc.MinLod;
                info.maxLod = desc.MaxLod;
                info.compareEnable = desc.EnableCompare;
                info.compareOp = ToVulkan(desc.Compare);
                info.anisotropyEnable = (desc.MaxAnisotropy > 1);
                info.maxAnisotropy = std::min((float)desc.MaxAnisotropy, Context.Properties.limits.maxSamplerAnisotropy);

                auto sampler = std::make_unique<VulkanSampler>(Context);
                Check(vkCreateSampler(Context.Device, &info, nullptr, &sampler->Handle));
                return sampler;
            });
        }

        std::unique_ptr<IShader> CreateShader(const ShaderDesc& desc) override
        {
            return TryCreate([&]()
            {
                auto info = VkShaderModuleCreateInfo{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
                info.codeSize = desc.CodeSize;
                info.pCode = (const unsigned int*)desc.Code;

                auto shader = std::make_unique<VulkanShader>(Context, desc);
                Check(vkCreateShaderModule(Context.Device, &info, nullptr, &shader->Handle));
                return shader;
            });
        }

        std::unique_ptr<IGraphicsPipeline> CreateGraphicsPipeline(const GraphicsPipelineDesc& desc) override
        {
            return TryCreate([&]()
            {
                auto pipeline = std::make_unique<VulkanPipeline>(Context);
                pipeline->CreateGraphics(desc);
                return pipeline;
            });
        }

        std::unique_ptr<IComputePipeline> CreateComputePipeline(const ComputePipelineDesc& desc) override
        {
            return TryCreate([&]()
            {
                auto pipeline = std::make_unique<VulkanPipeline>(Context);
                pipeline->CreateCompute(desc);
                return pipeline;
            });
        }

        // Each mip is blitted from the previous one, for all layers at once.
        void GenerateMipmaps(ICommandBuffer* commandBuffer, ITexture* texture) override
        {
            auto& vulkanTexture = *(VulkanTexture*)texture;
            const auto& desc = vulkanTexture.Desc;
            unsigned int layerCount = (desc.Type == TextureType::Texture3D) ? 1 : desc.DepthOrLayers;

            for (unsigned int mip = 1; mip < (unsigned int)desc.MipLevels; mip++)
                ((VulkanCommandBuffer*)commandBuffer)->Blit(vulkanTexture, vulkanTexture, mip - 1, mip, layerCount);
        }

        // Reuses a command buffer whose last submission completed. Once the pool is full, waits for the first one still
        // in flight; a new one is created otherwise.
        ICommandBuffer* AcquireCommandBuffer() override
        {
            std::lock_guard guard(Lock);

            VulkanCommandBuffer* pending = nullptr;
            for (auto& commandBuffer : CommandBuffers)
            {
                if (commandBuffer->IsRecording)
                    continue;

                if (commandBuffer->Completion == nullptr || commandBuffer->Completion->IsSignaled())
                {
                    commandBuffer->Begin();
                    return commandBuffer.get();
                }

                if (pending == nullptr)
                    pending = commandBuffer.get();
            }

            if (CommandBuffers.size() >= COMMAND_BUFFER_POOL_SIZE && pending != nullptr)
            {
                pending->Completion->Wait();
                pending->Begin();
                return pending;
            }

            auto& commandBuffer = CommandBuffers.emplace_back(std::make_unique<VulkanCommandBuffer>(Context, Swapchain));
            commandBuffer->Begin();
            return commandBuffer.get();
        }

        bool SupportsPresentMode(PresentMode mode) const override
        {
            return (std::find(Swapchain.Modes.begin(), Swapchain.Modes.end(), ToVulkan(mode)) != Swapchain.Modes.end());
        }

        // Unsupported modes fall back to vertical sync; the swapchain is rebuilt on the next acquire.
        void SetPresentMode(PresentMode mode) override
        {
            auto newMode = SupportsPresentMode(mode) ? ToVulkan(mode) : VK_PRESENT_MODE_FIFO_KHR;
            if (Swapchain.Mode == newMode)
                return;

            Swapchain.Mode = newMode;
            Swapchain.IsDirty = true;
        }

        void ResizeSwapchain(int, int) override
        {
            Swapchain.IsDirty = true;
        }

        void WaitIdle() override
        {
            std::lock_guard guard(Lock);
            std::lock_guard queueGuard(Context.Lock);
            Check(vkDeviceWaitIdle(Context.Device));

            for (auto& commandBuffer : CommandBuffers)
            {
                if (!commandBuffer->IsRecording)
                    commandBuffer->DestroyRetiredHandles();
            }
        }

        bool IsFenceSignaled(IFence* fence) override
        {
            return ((VulkanFence*)fence)->Completion->IsSignaled();
        }

        void WaitForFence(IFence* fence) override
        {
            ((VulkanFence*)fence)->Completion->Wait();
        }

        bool SupportsTextureFormat(PixelFormat format, TextureType type, unsigned int usage) const override
        {
            auto imageType = (type == TextureType::Texture3D) ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
            auto flags = (type == TextureType::TextureCube) ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;

            auto props = VkImageFormatProperties{};
            return (vkGetPhysicalDeviceImageFormatProperties(Context.PhysicalDevice, ToVulkan(format), imageType, VK_IMAGE_TILING_OPTIMAL,
                ToVulkanImageUsage(usage), flags, &props) == VK_SUCCESS);
        }

    private:
        // Creation failures throw from Check; they are logged and reported to the caller as a null resource.
        template <typename TFactory>
        auto TryCreate(TFactory create) -> decltype(create())
        {
            try
            {
                return create();
            }
            catch (const std::exception& ex)
            {
                TENLog(std::string("Native Vulkan resource creation failed: ") + ex.what(), LogLevel::Error);
                return nullptr;
            }
        }
    };

    unsigned int WindowFlags()
    {
        return SDL_WINDOW_VULKAN;
    }

    std::unique_ptr<IDevice> CreateDevice(SDL_Window* window, bool debug, bool preferLowPower)
    {
        try
        {
            auto device = std::make_unique<VulkanDevice>();
            device->Context.Initialize(window, preferLowPower);
            device->Swapchain.Initialize();
            return device;
        }
        catch (const std::exception& ex)
        {
            TENLog(std::string("Native Vulkan initialization failed: ") + ex.what(), LogLevel::Warning);
            return nullptr;
        }
    }
}

#else

// Without the Volk and VMA headers of the Vulkan SDK the native backend is not built, and SDL GPU is used instead.
namespace TEN::Renderer::RHI::Vulkan
{
    unsigned int WindowFlags()
    {
        return 0;
    }

    std::unique_ptr<IDevice> CreateDevice(SDL_Window* window, bool debug, bool preferLowPower)
    {
        TENLog("Native Vulkan requires the Vulkan SDK with Volk and VMA.", LogLevel::Warning);
        return nullptr;
    }
}

#endif
