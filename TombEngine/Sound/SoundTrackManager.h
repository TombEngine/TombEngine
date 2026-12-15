#pragma once

constexpr auto SOUND_TRACK_CHANNEL_BGM     = "BGM";
constexpr auto SOUND_TRACK_CHANNEL_ONESHOT = "OneShot";
constexpr auto SOUND_TRACK_CHANNEL_VOICE   = "Voice";

constexpr auto SOUND_TRACK_CHANNEL_LIMIT   = 32;

inline const std::string SOUND_TRACK_CHANNEL_NAMES[] =
{
    SOUND_TRACK_CHANNEL_ONESHOT,
    SOUND_TRACK_CHANNEL_BGM,
    SOUND_TRACK_CHANNEL_VOICE
};

enum class TrackFlags : int
{
    None         = 0,
    Loop         = 1 << 0,
    Crossfade    = 1 << 1,
    AutoFree     = 1 << 2,
    ShuffleStart = 1 << 3,
    DampBGM      = 1 << 4
};

inline TrackFlags  operator| (TrackFlags a, TrackFlags b) { return (TrackFlags)((int)a | (int)b); }
inline TrackFlags& operator|=(TrackFlags& a, TrackFlags b) { return a = a | b; }
inline TrackFlags  operator& (TrackFlags a, TrackFlags b) { return (TrackFlags)((int)a & (int)b); }
inline TrackFlags  operator~ (TrackFlags a)               { return (TrackFlags)~(int)a; }

inline bool HasTrackFlag(TrackFlags flags, TrackFlags flag)
{
    return ((int)(flags & flag)) != 0;
}

enum class TrackPreset
{
    OneShot,
    Voice,
    BGM,
    Loop
};

enum class TrackStatus
{
    Inactive,
    Playing,
    Paused
};

struct TrackChannel
{
    HSTREAM     Stream         = 0;
    QWORD       SavedPosition  = 0;
    std::string Name           = {};
    std::string Track          = {};
    TrackPreset Preset         = TrackPreset::OneShot;
    TrackFlags  Flags          = TrackFlags::None;
    int         FadeInTime     = 0;
    int         FadeOutTime    = 200;
    int         CrossfadeTime  = 0;
    float       Volume         = 1.0f;
    float       DampVolume     = 0.5f;
    TrackStatus Status         = TrackStatus::Inactive;
};

class SoundTrackManager
{
private:
    enum class ChannelEventType
    {
        Started,
        Stopped
    };

    struct ChannelEvent
    {
        ChannelEventType Type;
        std::string      Name;
    };

    // Keyed by channel name (case-sensitive).
    std::unordered_map<std::string, TrackChannel> _channels = {};
    std::vector<ChannelEvent> _pendingEvents = {};
    int         _globalVolume   = 100;
    std::string _audioDirectory = {};

    static bool         IsBuiltinName(const std::string& name);
    TrackChannel*       FindChannel(const std::string& name);
    const TrackChannel* FindChannel(const std::string& name) const;
    std::string         ResolveTrackPath(const std::string& track) const;
    void                AddBuiltin(const std::string& name, TrackPreset preset);
    void                ConfigureFromPreset(TrackChannel& channel, TrackPreset preset);
    float               GetDampFactor() const;
    void                ApplyBGMVolumes();
    void                QueueEvent(ChannelEventType type, const std::string& channelName);
    void                DispatchEvents();

public:
    SoundTrackManager(const std::string& audioDirectory);

    bool EnsureChannelExists(const std::string& name);

    bool Play(
        const std::string& channelName,
        std::optional<std::string> track    = std::nullopt,
        std::optional<TrackPreset> preset   = std::nullopt,
        std::optional<QWORD> startPos       = std::nullopt,
        int forceFadeIn                     = 0,
        bool fireCallbacks                  = true);

    void SetTrack(const std::string& channelName, const std::string& track, int crossfadeTimeMs);

    void Stop(const std::string& channelName, std::optional<int> fadeOutTime = std::nullopt);
    void StopAll(std::optional<int> fadeOutTime = std::nullopt);
    void Pause(const std::string& channelName);
    void PauseAll(bool onlyVoice = false);
    void Resume(const std::string& channelName);
    void ResumeAll();

    void  SetGlobalVolume(int volume);
    int   GetGlobalVolume() const;
    void  SetChannelVolume(const std::string& channelName, float volume);
    float GetChannelVolume(const std::string& channelName) const;
    void  SetShuffleStart(const std::string& channelName, bool enable);
    void  SetDampBGM(const std::string& channelName, float volume);
    float GetDampBGM(const std::string& channelName) const;
    void       SetChannelFlags(const std::string& channelName, TrackFlags flags);
    TrackFlags  GetChannelFlags(const std::string& channelName) const;
    void        SetChannelPreset(const std::string& channelName, TrackPreset preset);
    TrackPreset GetChannelPreset(const std::string& channelName) const;
    void        SetCrossfadeTime(const std::string& channelName, int ms);

    bool   SetPositionSeconds(const std::string& channelName, double seconds);
    double GetPositionSeconds(const std::string& channelName) const;
    QWORD  GetPositionBytes(const std::string& channelName) const;
    float  GetNormalizedPosition(const std::string& channelName) const;

    bool        IsPlaying(const std::string& channelName) const;
    bool        IsActive(const std::string& channelName) const;
    bool        IsPlayingTrack(const std::string& trackName) const;
    bool        IsPlayingTrack(const std::string& trackName, const std::string& channelName) const;
    std::string GetTrackName(const std::string& channelName) const;
    float       GetLoudness(const std::string& channelName) const;

    void Clear(const std::string& channelName);
    void ClearUserChannels();
    void ClearAll();
    void Update();

    std::vector<HSTREAM>      GetActiveStreams() const;
    std::vector<TrackChannel> GetAllChannelStates() const;
    void                      RestoreFromSave(const std::vector<TrackChannel>& states);
};

extern SoundTrackManager* g_SoundTrackManager;
