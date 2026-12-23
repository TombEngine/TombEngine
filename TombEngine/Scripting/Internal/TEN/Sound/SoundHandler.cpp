#include "framework.h"
#include "Scripting/Internal/TEN/Sound/SoundHandler.h"

#include "Scripting/Internal/LuaHandler.h"
#include "Scripting/Internal/ReservedScriptNames.h"
#include "Scripting/Internal/ScriptUtil.h"
#include "Scripting/Internal/TEN/Sound/SoundPlayModes.h"
#include "Scripting/Internal/TEN/Sound/SoundTrackTypes.h"
#include "Scripting/Internal/TEN/Types/Vec3/Vec3.h"
#include "Sound/sound.h"

/// Functions for sound management.
// @tentable Sound
// @pragma nostrip

namespace TEN::Scripting::Sound
{
	static constexpr char VolumeKey[]		= "volume";
	static constexpr char RadiusKey[]		= "radius";
	static constexpr char RandomnessKey[]	= "randomness";
	static constexpr char PitchKey[]		= "pitch";
	static constexpr char PlayModeKey[]		= "playMode";
	static constexpr char RandomPitchKey[]	= "randomPitch";
	static constexpr char RandomGainKey[]	= "randomGain";

	static int ClampSoundProperty(const char* key, int value, int minValue, int maxValue)
	{
		if (value < minValue || value > maxValue)
		{
			TENLog(fmt::format("Sound property '{}' must be in range [{}, {}].", key, minValue, maxValue), LogLevel::Warning);
			return std::clamp(value, minValue, maxValue);
		}

		return value;
	}

	SoundProperties ParseSoundProperties(const sol::table& table)
	{
		auto properties = SoundProperties{};

		for (const auto& [key, value] : table)
		{
			if (!key.is<std::string>())
			{
				TENLog("Sound properties table keys must be strings.", LogLevel::Warning);
				continue;
			}

			auto keyName = key.as<std::string>();
			if (keyName == RandomPitchKey || keyName == RandomGainKey)
			{
				if (value.get_type() != sol::type::boolean)
				{
					TENLog(fmt::format("Sound property '{}' must be a boolean.", keyName), LogLevel::Warning);
					continue;
				}

				bool boolValue = value.as<bool>();
				if (keyName == RandomPitchKey)
					properties.RandomPitch = boolValue;
				else
					properties.RandomGain = boolValue;

				continue;
			}

			if (keyName != VolumeKey && keyName != RadiusKey && keyName != RandomnessKey &&
				keyName != PitchKey && keyName != PlayModeKey)
			{
				TENLog(fmt::format("Unknown sound property '{}'.", keyName), LogLevel::Warning);
				continue;
			}

			if (value.get_type() != sol::type::number)
			{
				TENLog(fmt::format("Sound property '{}' must be a number.", keyName), LogLevel::Warning);
				continue;
			}

			auto number = value.as<double>();
			if (!std::isfinite(number))
			{
				TENLog(fmt::format("Sound property '{}' must be a finite number.", keyName), LogLevel::Warning);
				continue;
			}

			int intValue = (int)std::lround(number);

			if (keyName == VolumeKey)
				properties.Volume = (unsigned char)ClampSoundProperty(VolumeKey, intValue, 0, UCHAR_MAX);
			else if (keyName == RadiusKey)
				properties.Radius = (unsigned char)ClampSoundProperty(RadiusKey, intValue, 0, UCHAR_MAX);
			else if (keyName == RandomnessKey)
				properties.Randomness = (unsigned char)ClampSoundProperty(RandomnessKey, intValue, 0, UCHAR_MAX);
			else if (keyName == PitchKey)
				properties.Pitch = (signed char)ClampSoundProperty(PitchKey, intValue, -127, 127);
			else
				properties.PlayMode = (SoundPlayMode)ClampSoundProperty(PlayModeKey, intValue, 0, (int)SoundPlayMode::Looped);
		}

		return properties;
	}

	SoundProperties GetEffectiveSoundProperties(const SoundSourceInfo& soundSource)
	{
		auto properties = soundSource.Properties;
		auto effectiveSample = Sound_GetEffectiveSample(soundSource.SoundID, properties);
		if (!effectiveSample.has_value())
			return properties;

		const auto& sample = effectiveSample.value();

		properties.Volume = sample.Volume;
		properties.Radius = sample.Radius;
		properties.Randomness = sample.Randomness;
		properties.Pitch = sample.Pitch;
		properties.PlayMode = (SoundPlayMode)(sample.Flags & SOUND_FLAG_PLAY_MODE_MASK);
		properties.RandomPitch = (sample.Flags & SOUND_FLAG_RND_PITCH) != 0;
		properties.RandomGain = (sample.Flags & SOUND_FLAG_RND_GAIN) != 0;

		return properties;
	}

	sol::table MakeSoundPropertiesTable(sol::this_state state, const SoundProperties& properties)
	{
		auto table = sol::state_view(state).create_table();

		if (properties.Volume.has_value())
			table[VolumeKey] = (int)properties.Volume.value();

		if (properties.Radius.has_value())
			table[RadiusKey] = (int)properties.Radius.value();

		if (properties.Randomness.has_value())
			table[RandomnessKey] = (int)properties.Randomness.value();

		if (properties.Pitch.has_value())
			table[PitchKey] = (int)properties.Pitch.value();

		if (properties.PlayMode.has_value())
			table[PlayModeKey] = (int)properties.PlayMode.value();

		if (properties.RandomPitch.has_value())
			table[RandomPitchKey] = properties.RandomPitch.value();

		if (properties.RandomGain.has_value())
			table[RandomGainKey] = properties.RandomGain.value();

		return table;
	}

	/// Play an audio track. Should be placed in the `Audio` folder. Supported formats are wav, mp3 and ogg.
	// @function PlayAudioTrack
	// @tparam string filename Filename of a track (without file extension) to play.
	// @tparam Sound.SoundTrackType type Type of the audio track to play.
	static void PlayAudioTrack(const std::string& trackName, TypeOrNil<SoundTrackType> mode)
	{
		auto playMode = ValueOr<SoundTrackType>(mode, SoundTrackType::OneShot);
		PlaySoundTrack(trackName, playMode);
	}

	/// Set and play an ambient track.
	// @function SetAmbientTrack
	// @tparam string name Name of track (without file extension) to play.
	// @tparam bool fromStart Specifies whether ambient track should play from the start, or crossfade at a random position.
	static void SetAmbientTrack(const std::string& trackName, TypeOrNil<bool> fromTheBeginning)
	{
		auto pos = ValueOr<bool>(fromTheBeginning, false) ? std::optional<QWORD>(0) : std::optional<QWORD>();
		PlaySoundTrack(trackName, SoundTrackType::BGM, pos, pos.has_value() ? SOUND_XFADETIME_ONESHOT : SOUND_XFADETIME_BGM);
	}

	/// Stop any audio tracks currently playing.
	// @function StopAudioTracks
	static void StopAudioTracks()
	{
		StopSoundTracks();
	}

	/// Stop audio track that is currently playing.
	// @function StopAudioTrack
	// @tparam Sound.SoundTrackType type Type of the audio track.
	static void StopAudioTrack(TypeOrNil<SoundTrackType> mode)
	{
		auto playMode = ValueOr<SoundTrackType>(mode, SoundTrackType::OneShot);
		StopSoundTrack(playMode, SOUND_XFADETIME_ONESHOT);
	}

	/// Get current loudness level for specified track type.
	// @function GetAudioTrackLoudness
	// @tparam Sound.SoundTrackType type Type of the audio track.
	// @treturn float Current loudness of a specified audio track.
	static float GetAudioTrackLoudness(TypeOrNil<SoundTrackType> mode)
	{
		auto playMode = ValueOr<SoundTrackType>(mode, SoundTrackType::OneShot);
		return GetSoundTrackLoudness(playMode);
	}

	/// Play sound effect.
	// @function PlaySound
	// @tparam int soundID Sound ID to play. Corresponds to the value in the sound XML file or Tomb Editor's "Sound Infos" window.
	// @tparam[opt] Vec3 position The 3D position of the sound, i.e. where the sound "comes from". If not given, the sound will not be positional.
	// @tparam[opt] table properties Table of sound properties to override the catalogue values. Supported fields are `volume` (0-255), `radius` (0-255 sectors), `randomness` (0-255), `pitch` (-127-127), `playMode` (a @{Sound.SoundPlayMode} value), `randomPitch` (bool) and `randomGain` (bool).
	static void PlaySoundEffect(int soundID, sol::optional<Vec3> pos, sol::optional<sol::table> properties)
	{
		auto soundProperties = SoundProperties{};
		if (properties.has_value())
			soundProperties = ParseSoundProperties(properties.value());

		auto* soundPropertiesPtr = soundProperties.IsEmpty() ? nullptr : &soundProperties;

		if (pos.has_value())
		{
			auto soundPose = Pose(pos->ToVector3i());
			SoundEffect(soundID, &soundPose, SoundEnvironment::Always, 1.0f, 1.0f, soundPropertiesPtr);
		}
		else
		{
			SoundEffect(soundID, nullptr, SoundEnvironment::Always, 1.0f, 1.0f, soundPropertiesPtr);
		}
	}

	/// Stop sound effect.
	// @function StopSound
	// @tparam int soundID Sound ID to play. Corresponds to the value in the sound XML file or Tomb Editor's "Sound Infos" window.
	static void StopSound(int id)
	{
		StopSoundEffect(id);
	}

	/// Check if the sound effect is playing.
	// @function IsSoundPlaying
	// @tparam int soundID Sound ID to check. Corresponds to the value in the sound XML file or Tomb Editor's "Sound Infos" window.
	static bool IsSoundPlaying(int effectID)
	{
		return (Sound_EffectIsPlaying(effectID, nullptr) != SOUND_NO_CHANNEL);
	}

	/// Check if the audio track is playing.
	// @function IsAudioTrackPlaying
	// @tparam string track Filename to check. Should be without extension and without full directory path.
	// @tparam[opt] Sound.SoundTrackType type Type of the audio track to check. If omitted, all types will be checked.
	static bool IsAudioTrackPlaying(const std::string& trackName, sol::optional<SoundTrackType> type)
	{
		return Sound_TrackIsPlaying(trackName, type ? std::optional<SoundTrackType>(*type) : std::nullopt);
	}

	/// Get current subtitle string for a voice track currently playing.
	// Subtitle file must be in .srt format, have same filename as voice track, and be placed in same directory as voice track.
	// Returns nil if no voice track is playing or no subtitle present.
	// @function GetCurrentSubtitle
	// @treturn string Current subtitle string.
	static TypeOrNil<std::string> GetCurrentVoiceTrackSubtitle()
	{
		auto& result = GetCurrentSubtitle();

		if (result.has_value())
		{
			return result.value();
		}
		else
		{
			return sol::nil;
		}
	}

	void Register(sol::state* state, sol::table& parent)
	{
		sol::table tableSound{ state->lua_state(), sol::create };
		parent.set(ScriptReserved_Sound, tableSound);

		tableSound.set_function(ScriptReserved_PlayAudioTrack, &PlayAudioTrack);
		tableSound.set_function(ScriptReserved_SetAmbientTrack, &SetAmbientTrack);
		tableSound.set_function(ScriptReserved_StopAudioTracks, &StopAudioTracks);
		tableSound.set_function(ScriptReserved_StopAudioTrack, &StopAudioTrack);
		tableSound.set_function(ScriptReserved_GetAudioTrackLoudness, &GetAudioTrackLoudness);
		tableSound.set_function(ScriptReserved_PlaySound, &PlaySoundEffect);
		tableSound.set_function(ScriptReserved_StopSound, &StopSound);
		tableSound.set_function(ScriptReserved_IsSoundPlaying, &IsSoundPlaying);
		tableSound.set_function(ScriptReserved_IsAudioTrackPlaying, &IsAudioTrackPlaying);
		tableSound.set_function(ScriptReserved_GetCurrentSubtitle, &GetCurrentVoiceTrackSubtitle);

		LuaHandler handler{ state };
		handler.MakeReadOnlyTable(tableSound, ScriptReserved_SoundTrackType, SOUNDTRACK_TYPE);
		handler.MakeReadOnlyTable(tableSound, ScriptReserved_SoundPlayMode, SOUND_PLAY_MODES);
	}
};
