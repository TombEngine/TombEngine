#include "framework.h"
#include "Specific/Platform/LinuxSubsystem.h"

#include "Specific/Platform/PlatformUtils.h"

#ifdef SDL_PLATFORM_LINUX

#include <dlfcn.h>
#include <mutex>
#include <unistd.h>

#if __has_include(<vulkan/vulkan_core.h>)
#include <vulkan/vulkan_core.h>
#define TEN_HAS_VULKAN_HEADERS
#endif

namespace TEN::Platform
{
	void LinuxSubsystem::Initialize()
	{
		// Inherit UTF-8 locale from the environment (standard on modern Linux).
		setlocale(LC_ALL, "");

		// Force C numeric locale so printf-family functions, ImGui sliders and Lua always use '.' as the decimal
		// separator regardless of system locale.
		setlocale(LC_NUMERIC, "C");
	}

	void LinuxSubsystem::Tick()
	{
		// No periodic Linux-specific work required.
	}

	void LinuxSubsystem::Shutdown()
	{
		// No Linux-specific shutdown required.
	}

	SDL_Window* LinuxSubsystem::GetSDL3Window()
	{
		return _window;
	}

	void LinuxSubsystem::SetSDL3Window(SDL_Window* window)
	{
		_window = window;
	}

	std::string LinuxSubsystem::GetBinaryPath(bool includeExeName)
	{
		static const int MAX_PATH_LENGTH = 1024;
		char buffer[MAX_PATH_LENGTH] = {};

		ssize_t len = readlink("/proc/self/exe", buffer, MAX_PATH_LENGTH - 1);
		if (len <= 0)
		{
			TENLog("Can't get current assembly path", LogLevel::Error);
			return std::string();
		}

		buffer[len] = '\0';

		auto result = std::string(buffer, len);
		std::replace(result.begin(), result.end(), '\\', '/');

		if (includeExeName)
			return result;

		size_t pos = result.find_last_of("/");
		return (pos != std::string::npos) ? result.substr(0, pos + 1) : std::string();
	}

#ifdef TEN_HAS_VULKAN_HEADERS
	// Size of the largest device local heap of a discrete GPU, or zero for integrated ones, which share system memory.
	static unsigned long long GetDedicatedHeapSize(VkPhysicalDevice device, PFN_vkGetPhysicalDeviceProperties getProperties,
												   PFN_vkGetPhysicalDeviceMemoryProperties getMemoryProperties, std::string& name)
	{
		auto properties = VkPhysicalDeviceProperties{};
		getProperties(device, &properties);
		name = properties.deviceName;

		if (properties.deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
			return 0;

		auto memory = VkPhysicalDeviceMemoryProperties{};
		getMemoryProperties(device, &memory);

		unsigned long long size = 0;
		for (unsigned int i = 0; i < memory.memoryHeapCount; i++)
		{
			if ((memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0)
				size = std::max(size, (unsigned long long)memory.memoryHeaps[i].size);
		}

		return size;
	}

	// The renderer creates its Vulkan device through SDL, which keeps it private, so the heap sizes come from a short-lived
	// instance of its own. The adapter is matched by name, which OpenGL reports differently, so without a match the only
	// discrete GPU is used.
	static unsigned long long QueryDedicatedVideoMemory(const std::string& adapterName)
	{
		// The loader stays loaded: unloading Vulkan drivers is not reliable on every driver.
		auto* library = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
		if (library == nullptr)
			return 0;

		auto getInstanceProcAddr = (PFN_vkGetInstanceProcAddr)dlsym(library, "vkGetInstanceProcAddr");
		auto createInstance = (getInstanceProcAddr != nullptr) ? (PFN_vkCreateInstance)getInstanceProcAddr(nullptr, "vkCreateInstance") : nullptr;
		if (createInstance == nullptr)
			return 0;

		auto appInfo = VkApplicationInfo{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
		appInfo.apiVersion = VK_API_VERSION_1_0;

		auto createInfo = VkInstanceCreateInfo{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
		createInfo.pApplicationInfo = &appInfo;

		auto instance = VkInstance{};
		if (createInstance(&createInfo, nullptr, &instance) != VK_SUCCESS)
			return 0;

		auto destroyInstance = (PFN_vkDestroyInstance)getInstanceProcAddr(instance, "vkDestroyInstance");
		auto enumerateDevices = (PFN_vkEnumeratePhysicalDevices)getInstanceProcAddr(instance, "vkEnumeratePhysicalDevices");
		auto getProperties = (PFN_vkGetPhysicalDeviceProperties)getInstanceProcAddr(instance, "vkGetPhysicalDeviceProperties");
		auto getMemoryProperties = (PFN_vkGetPhysicalDeviceMemoryProperties)getInstanceProcAddr(instance, "vkGetPhysicalDeviceMemoryProperties");

		unsigned long long matchedSize = 0;
		unsigned long long discreteSize = 0;
		int discreteCount = 0;
		bool isMatched = false;

		unsigned int count = 0;
		if (enumerateDevices != nullptr && getProperties != nullptr && getMemoryProperties != nullptr &&
			enumerateDevices(instance, &count, nullptr) == VK_SUCCESS)
		{
			auto devices = std::vector<VkPhysicalDevice>(count);
			enumerateDevices(instance, &count, devices.data());

			for (auto device : devices)
			{
				auto name = std::string{};
				auto size = GetDedicatedHeapSize(device, getProperties, getMemoryProperties, name);
				if (size > 0)
				{
					discreteSize = size;
					discreteCount++;
				}

				if (!adapterName.empty() && (adapterName.find(name) != std::string::npos || name.find(adapterName) != std::string::npos))
				{
					matchedSize = size;
					isMatched = true;
					break;
				}
			}
		}

		if (destroyInstance != nullptr)
			destroyInstance(instance, nullptr);

		if (isMatched)
			return matchedSize;

		return (discreteCount == 1) ? discreteSize : 0;
	}
#endif

	VideoMemoryInfo LinuxSubsystem::GetVideoMemoryInfo(const std::string& adapterName)
	{
		// Only the size of the dedicated memory is reported, which the texture budget needs. The heap sizes do not change,
		// so each adapter is queried once.
		static auto mutex = std::mutex{};
		static auto dedicatedSizes = std::unordered_map<std::string, unsigned long long>{};

		auto memory = VideoMemoryInfo{};
#ifdef TEN_HAS_VULKAN_HEADERS
		auto lock = std::lock_guard<std::mutex>(mutex);
		auto it = dedicatedSizes.find(adapterName);
		if (it == dedicatedSizes.end())
			it = dedicatedSizes.emplace(adapterName, QueryDedicatedVideoMemory(adapterName)).first;

		memory.DedicatedVideoMemory = it->second;
#endif
		return memory;
	}

	void LinuxSubsystem::InstallCrashHandler()
	{
		InstallSignalHandlers();
	}

	void LinuxSubsystem::CheckPrerequisites()
	{
		// No Linux-specific prerequisites to check.
	}

	void LinuxSubsystem::ConfigureConsole()
	{
		// No Linux-specific console things to configure.
	}

	void LinuxSubsystem::HideConsole()
	{
		// No-op on Linux; console hiding is not applicable.
	}

	void LinuxSubsystem::ShowErrorMessage(const std::string& msg)
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Tomb Engine", msg.c_str(), _window);
	}

	void LinuxSubsystem::InitialiseAudioCodecs()
	{
		// No-op: BASS handles MSADPCM internally on Linux.
	}

	void LinuxSubsystem::ReleaseAudioCodecs()
	{
		// No-op: BASS handles MSADPCM internally on Linux.
	}

	bool LinuxSubsystem::CreateDummyTitleLevel(const std::string& levelPath)
	{
		return WriteTitleLevel(levelPath, TITLE_LEVEL_DATA, TITLE_LEVEL_SIZE);
	}

	std::unique_ptr<ISubsystem> CreatePlatformSubsystem()
	{
		return std::make_unique<LinuxSubsystem>();
	}
}

#endif
