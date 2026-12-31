#include "framework.h"
#include "Specific/Discord.h"

#include "Scripting/Internal/LanguageScript.h"
#include "Scripting/Internal/TEN/Flow/FlowHandler.h"

using namespace TEN::Scripting;

namespace TEN::Utils::Discord
{
    static constexpr auto APPLICATION_ID   = "1521229664541081730";
    static constexpr auto STRING_MAX_BYTES = 128;

    static constexpr auto FALLBACK_DETAILS = "TombEngine";
    static constexpr auto FALLBACK_STATE   = "In Game";

#if defined(SDL_PLATFORM_WIN32)
    static constexpr auto LIBRARY_NAME = "discord-rpc.dll";
#elif defined(SDL_PLATFORM_APPLE)
    static constexpr auto LIBRARY_NAME = "libdiscord-rpc.dylib";
#else
    static constexpr auto LIBRARY_NAME = "libdiscord-rpc.so";
#endif

    // discord-rpc is loaded at run time from the executable folder, so the engine builds and runs on platforms
    // without the library, only without the Discord status.
    struct DiscordLibrary
    {
        SDL_SharedObject*                 Handle         = nullptr;
        decltype(&Discord_Initialize)     Initialize     = nullptr;
        decltype(&Discord_Shutdown)       Shutdown       = nullptr;
        decltype(&Discord_UpdatePresence) UpdatePresence = nullptr;
        decltype(&Discord_ClearPresence)  ClearPresence  = nullptr;
    };

    static DiscordLibrary Library = {};

    static bool DiscordInitialized  = false;
    static long long StartTimestamp = 0;

    static std::string PresenceDetails;
    static std::string PresenceState;

    // Truncates UTF-8 text to a byte count without splitting a multibyte code point.
    static std::string TruncateUtf8(const char* text, int maxBytes)
    {
        if (!text)
            return std::string();

        auto result = std::string(text);
        if ((int)result.size() <= maxBytes)
            return result;

        int length = maxBytes;

        // Step back over continuation bytes so the last code point stays intact.
        while (length > 0 && ((unsigned char)result[length] & 0xC0) == 0x80)
            length--;

        result.resize(length);
        return result;
    }

    static std::string GetLevelName(int levelIndex)
    {
        auto* level = g_GameFlow->GetLevel(levelIndex);
        if (!level || level->NameStringKey.empty())
            return std::string();

        const char* name = g_GameFlow->GetString(level->NameStringKey.c_str());
        return name ? std::string(name) : std::string();
    }

    static bool LoadDiscordLibrary()
    {
        if (Library.Handle != nullptr)
            return true;

        const char* basePath = SDL_GetBasePath();
        auto path = std::string((basePath != nullptr) ? basePath : "") + LIBRARY_NAME;

        auto library = DiscordLibrary{};
        library.Handle = SDL_LoadObject(path.c_str());
        if (library.Handle == nullptr)
        {
            TENLog("Discord library " + path + " not available, Discord status disabled.", LogLevel::Warning);
            return false;
        }

        library.Initialize     = (decltype(library.Initialize))SDL_LoadFunction(library.Handle, "Discord_Initialize");
        library.Shutdown       = (decltype(library.Shutdown))SDL_LoadFunction(library.Handle, "Discord_Shutdown");
        library.UpdatePresence = (decltype(library.UpdatePresence))SDL_LoadFunction(library.Handle, "Discord_UpdatePresence");
        library.ClearPresence  = (decltype(library.ClearPresence))SDL_LoadFunction(library.Handle, "Discord_ClearPresence");
        if (library.Initialize == nullptr || library.Shutdown == nullptr ||
            library.UpdatePresence == nullptr || library.ClearPresence == nullptr)
        {
            TENLog("Discord library " + path + " is incomplete, Discord status disabled.", LogLevel::Warning);
            SDL_UnloadObject(library.Handle);
            return false;
        }

        Library = library;
        return true;
    }

    void InitializeDiscord()
    {
        if (DiscordInitialized || !LoadDiscordLibrary())
            return;

        // Anchor the elapsed timer to the app session start so it never resets.
        StartTimestamp = (long long)time(nullptr);

        Library.Initialize(APPLICATION_ID, nullptr, 1, nullptr);
        DiscordInitialized = true;
    }

    void DeInitializeDiscord()
    {
        if (!DiscordInitialized)
            return;

        Library.ClearPresence();
        Library.Shutdown();
        SDL_UnloadObject(Library.Handle);
        Library = {};
        DiscordInitialized = false;
        PresenceDetails.clear();
        PresenceState.clear();
    }

    void UpdateDiscordPresence(int levelIndex)
    {
        if (!DiscordInitialized || DebugMode || !g_GameFlow->GetSettings()->System.DiscordIntegration)
            return;

        auto levelName = GetLevelName(levelIndex);
        auto details   = TruncateUtf8(g_GameFlow->GetString(STRING_WINDOW_TITLE), STRING_MAX_BYTES);
        auto state     = TruncateUtf8(levelName.c_str(), STRING_MAX_BYTES);

        if (details.empty())
            details = FALLBACK_DETAILS;
        if (state.empty())
            state = FALLBACK_STATE;

        // Skip redundant IPC traffic when the published presence wouldn't change.
        if (details == PresenceDetails && state == PresenceState)
            return;

        PresenceDetails = details;
        PresenceState   = state;

        DiscordRichPresence presence = {};
        presence.details        = PresenceDetails.c_str();
        presence.state          = PresenceState.c_str();
        presence.startTimestamp = StartTimestamp;

        // The stable start timestamp keeps Discord's elapsed timer counting on its own between updates.
        Library.UpdatePresence(&presence);
    }
}
