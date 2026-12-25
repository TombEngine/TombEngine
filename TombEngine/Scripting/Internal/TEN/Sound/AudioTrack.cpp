#include "framework.h"
#include "Scripting/Internal/TEN/Sound/AudioTrack.h"

#include "Specific/clock.h"

#include "Scripting/Internal/ReservedScriptNames.h"
#include "Scripting/Internal/TEN/Types/Time/Time.h"
#include "Sound/sound.h"

using namespace TEN::Scripting;

/***
A named audio track that can play audio once, looped, or as a voice line.

Tracks are created and referenced by name: creating a track with a name that
already exists returns a handle to the existing track. User tracks are
independent of the engine's built-in music and ambience, so they can be played,
crossfaded, paused, and stopped individually. A track's playback behaviour is
governed by its @{Sound.SoundTrackType}.

Tracks also raise the AUDIO_TRACK_START and AUDIO_TRACK_STOP callbacks
(see @{Logic.CallbackPoint}) when they start and stop. To check whether a
track is currently playing, use `AudioTrack:IsPlaying`.

Track names are case-sensitive.

The engine provides three built-in tracks which are always present and can be
controlled by name like any other track:

- "BGM" - level background music and ambience. This is the track damped by
one-shot tracks.
- "OneShot" - one-shot music and sound tracks.
- "Voice" - voice lines. Subtitles are loaded from an `.srt` file with the same
name as the track.

The built-in tracks already have their playback type set, so do not pass a
type when creating a handle to them. For example, to change the background
music track:

	local bgm = TEN.Sound.AudioTrack("BGM")
	bgm:SetTrack("track1", Time({ 0, 0, 3 }))
	bgm:Play()

Note that user tracks created with the `LOOPED` type use the loop preset,
which is not affected by BGM damping.

@tenclass Sound.AudioTrack
@pragma nostrip
@usage
	local quiet = TEN.Sound.AudioTrack("quiet", "track1", TEN.Sound.SoundTrackType.LOOPED)
	quiet:SetVolume(0.6)
	quiet:Play()

	-- Crossfade to another track over 5 seconds.
	quiet:SetTrack("track2", Time({ 0, 0, 5 }))

	-- Stop with a 5 second fade-out.
	quiet:Stop(Time({ 0, 0, 5 }))

	-- Control the built-in background music track.
	local bgm = TEN.Sound.AudioTrack("BGM")
	bgm:SetTrack("my_music", Time({ 0, 0, 3 }))
	bgm:Play()
*/

static TrackPreset ToTrackPreset(SoundTrackType type)
{
    switch (type)
    {
    case SoundTrackType::BGM:   return TrackPreset::Loop;
    case SoundTrackType::Voice: return TrackPreset::Voice;
    default:                    return TrackPreset::OneShot;
    }
}

static SoundTrackType ToSoundTrackType(TrackPreset preset)
{
    switch (preset)
    {
    case TrackPreset::BGM:
    case TrackPreset::Loop:  return SoundTrackType::BGM;
    case TrackPreset::Voice: return SoundTrackType::Voice;
    default:                 return SoundTrackType::OneShot;
    }
}

namespace TEN::Scripting::Sound
{
    AudioTrack::AudioTrack(const std::string& name) : _trackName(name)
    {
    }

    /*** Create a new audio track.
    If a track with the given name already exists, a handle to that track is returned instead.

    @function AudioTrack
    @tparam string name Unique name of the track. This name is passed to the audio track callbacks and is used to reference the track.
    @tparam[opt] string track Filename of the track to assign, without extension.
    @tparam[opt] Sound.SoundTrackType type Playback type. Defaults to `ONESHOT` if omitted.
    @treturn Sound.AudioTrack A new audio track.
    @usage
        -- A looping background track.
        local quiet = TEN.Sound.AudioTrack("quiet", "track1", TEN.Sound.SoundTrackType.LOOPED)
        quiet:SetVolume(0.6)
        quiet:Play()

        -- A one-shot voice line, played on demand via Play.
        local voice = TEN.Sound.AudioTrack("voice", "my_voice_line", TEN.Sound.SoundTrackType.VOICE)
        voice:Play()
    */
    std::unique_ptr<AudioTrack> AudioTrack::Create(
        const std::string& name,
        sol::optional<std::string> track,
        sol::optional<SoundTrackType> type)
    {
        if (name.empty())
        {
            TENLog("AudioTrack: name must not be empty.", LogLevel::Warning);
            return nullptr;
        }

        if (!g_SoundTrackManager)
            return nullptr;

        if (!g_SoundTrackManager->EnsureChannelExists(name))
            return nullptr;

        if (type.has_value())
            g_SoundTrackManager->SetChannelPreset(name, ToTrackPreset(type.value()));

        if (track.has_value())
            g_SoundTrackManager->SetTrack(name, track.value(), 0);

        return std::make_unique<AudioTrack>(name);
    }

    void AudioTrack::Play()
    {
        if (!g_SoundTrackManager)
            return;

        g_SoundTrackManager->Play(_trackName);
    }

    void AudioTrack::SetTrack(const std::string& track, sol::optional<Time> crossfadeTime)
    {
        if (!g_SoundTrackManager)
            return;

        int ms = crossfadeTime.has_value()
            ? crossfadeTime.value().GetMilliseconds()
            : 0;
        g_SoundTrackManager->SetTrack(_trackName, track, ms);
    }

    void AudioTrack::Stop(sol::optional<Time> fadeOutTime)
    {
        if (!g_SoundTrackManager)
            return;

        auto ms = fadeOutTime.has_value()
            ? std::optional<int>(fadeOutTime.value().GetMilliseconds())
            : std::nullopt;
        g_SoundTrackManager->Stop(_trackName, ms);
    }

    void AudioTrack::Pause()
    {
        if (!g_SoundTrackManager)
            return;

        g_SoundTrackManager->Pause(_trackName);
    }

    void AudioTrack::Resume()
    {
        if (!g_SoundTrackManager)
            return;

        g_SoundTrackManager->Resume(_trackName);
    }

    void AudioTrack::Clear()
    {
        if (!g_SoundTrackManager)
            return;

        g_SoundTrackManager->Clear(_trackName);
    }

    void AudioTrack::SetVolume(float volume)
    {
        if (!g_SoundTrackManager)
            return;

        g_SoundTrackManager->SetChannelVolume(_trackName, volume);
    }

    float AudioTrack::GetVolume() const
    {
        if (!g_SoundTrackManager)
            return 0.0f;

        return g_SoundTrackManager->GetChannelVolume(_trackName);
    }

    void AudioTrack::SetShuffleStart(bool enable)
    {
        if (!g_SoundTrackManager)
            return;

        g_SoundTrackManager->SetShuffleStart(_trackName, enable);
    }

    void AudioTrack::SetDampBGM(float volume)
    {
        if (!g_SoundTrackManager)
            return;

        g_SoundTrackManager->SetDampBGM(_trackName, volume);
    }

    float AudioTrack::GetDampBGM() const
    {
        if (!g_SoundTrackManager)
            return 1.0f;

        return g_SoundTrackManager->GetDampBGM(_trackName);
    }

    void AudioTrack::SetPosition(const Time& time)
    {
        if (!g_SoundTrackManager)
            return;

        double seconds = time.GetFrameCount() / (double)FPS;
        g_SoundTrackManager->SetPositionSeconds(_trackName, seconds);
    }

    Time AudioTrack::GetPosition() const
    {
        if (!g_SoundTrackManager)
            return Time(0.0f);

        double seconds = g_SoundTrackManager->GetPositionSeconds(_trackName);
        return Time((float)(seconds * FPS));
    }

    float AudioTrack::GetNormalizedPosition() const
    {
        if (!g_SoundTrackManager)
            return 0.0f;

        return g_SoundTrackManager->GetNormalizedPosition(_trackName);
    }

    bool AudioTrack::IsPlaying() const
    {
        if (!g_SoundTrackManager)
            return false;

        return g_SoundTrackManager->IsPlaying(_trackName);
    }

    std::string AudioTrack::GetName() const
    {
        return _trackName;
    }

    std::string AudioTrack::GetTrack() const
    {
        if (!g_SoundTrackManager)
            return {};

        return g_SoundTrackManager->GetTrackName(_trackName);
    }

    float AudioTrack::GetLoudness() const
    {
        if (!g_SoundTrackManager)
            return 0.0f;

        return g_SoundTrackManager->GetLoudness(_trackName);
    }

    SoundTrackType AudioTrack::GetType() const
    {
        if (!g_SoundTrackManager)
            return SoundTrackType::OneShot;

        return ToSoundTrackType(g_SoundTrackManager->GetChannelPreset(_trackName));
    }

    void AudioTrack::SetType(SoundTrackType type)
    {
        if (!g_SoundTrackManager)
            return;

        g_SoundTrackManager->SetChannelPreset(_trackName, ToTrackPreset(type));
    }

    void AudioTrack::SetCrossFadeLength(const Time& time)
    {
        if (!g_SoundTrackManager)
            return;

        g_SoundTrackManager->SetCrossfadeTime(_trackName, time.GetMilliseconds());
    }

    void AudioTrack::Register(sol::state& state, sol::table& parent)
    {
        parent.new_usertype<AudioTrack>(
            ScriptReserved_AudioTrack,
            sol::call_constructor, &AudioTrack::Create,

            /// Play this track using the filename assigned in the constructor or with SetTrack.
            // @function AudioTrack:Play
            // @usage
            // quiet:Play()
            ScriptReserved_AudioTrackPlayTrack, &AudioTrack::Play,

            /// Stop this track. A fade-out is applied using the track's default fade time unless one is given.
            // @function AudioTrack:Stop
            // @tparam[opt] Time fadeOutTime Fade-out duration.
            // @usage
            // quiet:Stop()
            // quiet:Stop(Time({ 0, 0, 5 }))
            ScriptReserved_AudioTrackStopTrack, &AudioTrack::Stop,

            /// Pause this track.
            // @function AudioTrack:Pause
            // @usage
            // quiet:Pause()
            ScriptReserved_AudioTrackPause, &AudioTrack::Pause,

            /// Resume this track.
            // @function AudioTrack:Resume
            // @usage
            // quiet:Resume()
            ScriptReserved_AudioTrackResume, &AudioTrack::Resume,

            /// Clear this track (stop and remove filename assignment).
            // @function AudioTrack:Clear
            // @usage
            // quiet:Clear()
            ScriptReserved_AudioTrackClear, &AudioTrack::Clear,

            /// Set the filename to play on this track. If the track is already playing, it will crossfade to the new file immediately; otherwise the filename is stored and played on the next Play call.
            // @function AudioTrack:SetTrack
            // @tparam string track Filename (without extension).
            // @tparam[opt] Time crossfadeTime Crossfade duration.
            // @usage
            // -- Crossfade to a new track over 5 seconds while the track is already playing.
            // quiet:SetTrack("track2", Time({ 0, 0, 5 }))
            ScriptReserved_AudioTrackSetTrack, &AudioTrack::SetTrack,

            /// Check if the track is currently playing.
            // @function AudioTrack:IsPlaying
            // @treturn bool True if playing.
            // @usage
            // if quiet:IsPlaying() then
            //     print("quiet is playing")
            // end
            ScriptReserved_AudioTrackIsPlaying, &AudioTrack::IsPlaying,

            /// Get the name of this track.
            // @function AudioTrack:GetName
            // @treturn string Track name.
            // @usage
            // local name = quiet:GetName()
            ScriptReserved_GetName, &AudioTrack::GetName,

            /// Get the current filename.
            // @function AudioTrack:GetTrack
            // @treturn string Filename.
            // @usage
            // local track = quiet:GetTrack()
            ScriptReserved_AudioTrackGetTrack, &AudioTrack::GetTrack,

            /// Get the current loudness.
            // @function AudioTrack:GetLoudness
            // @treturn float Loudness value.
            // @usage
            // local loudness = quiet:GetLoudness()
            ScriptReserved_AudioTrackGetLoudness, &AudioTrack::GetLoudness,

            /// Set the track volume.
            // @function AudioTrack:SetVolume
            // @tparam float volume Volume (0.0 to 1.0).
            // @usage
            // quiet:SetVolume(0.5)
            ScriptReserved_AudioTrackSetVolume, &AudioTrack::SetVolume,

            /// Get the track volume.
            // @function AudioTrack:GetVolume
            // @treturn float Volume.
            // @usage
            // local volume = quiet:GetVolume()
            ScriptReserved_AudioTrackGetVolume, &AudioTrack::GetVolume,

            /// Get the playback type of this track.
            // @function AudioTrack:GetType
            // @treturn Sound.SoundTrackType Current track type.
            // @usage
            // local trackType = quiet:GetType()
            ScriptReserved_AudioTrackGetType, &AudioTrack::GetType,

            /// Set the playback type, re-applying its preset defaults (loop, fade, crossfade).
            // If the track is currently playing, the new type is applied to the playing stream immediately.
            // @function AudioTrack:SetType
            // @tparam Sound.SoundTrackType type New track type.
            // @usage
            // quiet:SetType(TEN.Sound.SoundTrackType.LOOPED)
            ScriptReserved_AudioTrackSetType, &AudioTrack::SetType,

            /// Set the crossfade duration for looped (LOOPED) tracks.
            // @function AudioTrack:SetCrossFadeLength
            // @tparam Time time Crossfade duration.
            // @usage
            // quiet:SetCrossFadeLength(Time({ 0, 0, 3 }))
            ScriptReserved_AudioTrackSetCrossFadeLength, &AudioTrack::SetCrossFadeLength,

            /// Enable or disable shuffle start.
            // @function AudioTrack:SetShuffleStart
            // @tparam bool enable True to start at a random position.
            // @usage
            // quiet:SetShuffleStart(true)
            ScriptReserved_AudioTrackShuffleStart, &AudioTrack::SetShuffleStart,

            /// Set the volume the background music is lowered to while this track plays. Set to 1.0 to disable damping.
            // @function AudioTrack:SetDampBGM
            // @tparam float volume BGM volume multiplier while this track is active (0.0 to 1.0). 0.0 mutes the BGM, 1.0 disables damping.
            // @usage
            // -- Halve the BGM volume while this track plays.
            // quiet:SetDampBGM(0.5)
            // -- Mute the BGM while this track plays.
            // quiet:SetDampBGM(0.0)
            // -- Disable BGM damping.
            // quiet:SetDampBGM(1.0)
            ScriptReserved_AudioTrackSetDampBGM, &AudioTrack::SetDampBGM,

            /// Get the BGM damp volume for this track. Returns 1.0 if damping is disabled.
            // @function AudioTrack:GetDampBGM
            // @treturn float Current BGM volume multiplier (0.0 to 1.0). Returns 1.0 if damping is disabled.
            // @usage
            // local dampVolume = quiet:GetDampBGM()
            ScriptReserved_AudioTrackGetDampBGM, &AudioTrack::GetDampBGM,

            /// Set the playback position.
            // @function AudioTrack:SetPosition
            // @tparam Time time Playback position as a Time value.
            // @usage
            // quiet:SetPosition(Time({ 0, 0, 30 }))
            ScriptReserved_AudioTrackSetPosition, &AudioTrack::SetPosition,

            /// Get the current playback position.
            // @function AudioTrack:GetPosition
            // @treturn Time Playback position.
            // @usage
            // local position = quiet:GetPosition()
            ScriptReserved_AudioTrackGetPosition, &AudioTrack::GetPosition,

            /// Get the normalized playback position (0.0 to 1.0).
            // @function AudioTrack:GetNormalizedPosition
            // @treturn float Normalized position.
            // @usage
            // local progress = quiet:GetNormalizedPosition()
            ScriptReserved_AudioTrackGetNormPos, &AudioTrack::GetNormalizedPosition
        );
    }
}
