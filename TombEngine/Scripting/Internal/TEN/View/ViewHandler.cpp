#include "framework.h"
#include "Scripting/Internal/TEN/View/ViewHandler.h"

#include "Game/camera.h"
#include "Game/effects/ViewEffects.h"
#include "Game/effects/weather.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/Optics.h"
#include "Game/spotcam.h"
#include "Renderer/Renderer.h"
#include "Scripting/Internal/LuaHandler.h"
#include "Scripting/Internal/ReservedScriptNames.h"
#include "Scripting/Internal/ScriptUtil.h"
#include "Scripting/Internal/TEN/Objects/Room/RoomObject.h"
#include "Scripting/Internal/TEN/Types/Color/Color.h"
#include "Scripting/Internal/TEN/Types/Rotation/Rotation.h"
#include "Scripting/Internal/TEN/Types/Time/Time.h"
#include "Scripting/Internal/TEN/Types/Vec3/Vec3.h"
#include "Scripting/Internal/TEN/View/AlignModes.h"
#include "Scripting/Internal/TEN/View/CameraTypes.h"
#include "Scripting/Internal/TEN/View/DisplayItem/ScriptDisplayItem.h"
#include "Scripting/Internal/TEN/View/DisplaySprite/ScriptDisplaySprite.h"
#include "Scripting/Internal/TEN/View/ScaleModes.h"
#include "Scripting/Internal/TEN/View/PostProcessEffects.h"
#include "Scripting/Internal/TEN/View/DOFModes.h"
#include "Specific/clock.h"
#include "Specific/configuration.h"
#include "Specific/Screenshot.h"
#include "Specific/Video/Video.h"
#include "Specific/trutils.h"

using namespace TEN::Effects::Environment;
using namespace TEN::Scripting::DisplaySprite;
using namespace TEN::Scripting::DisplayItem;
using namespace TEN::Scripting::View;
using namespace TEN::SpotCam;
using namespace TEN::Utils;
using namespace TEN::Video;

using TEN::Renderer::g_Renderer;

/***
Functions to manage camera and game view.
@tentable View
@pragma nostrip
*/

namespace TEN::Scripting::View
{
	static void FadeOut(TypeOrNil<float> speed)
	{
		SetScreenFadeOut(ValueOr<float>(speed, 1.0f) / (float)FPS);
	}

	static void FadeIn(TypeOrNil<float> speed)
	{
		SetScreenFadeIn(ValueOr<float>(speed, 1.0f) / (float)FPS);
	}

	static bool FadeOutComplete()
	{
		return ScreenFadeCurrent == 0.0f;
	}

	static void SetCineBars(TypeOrNil<float> height, TypeOrNil<float> speed)
	{
		// Divide by 200 so that a percentage of 100 means that each bar takes up half the screen.
		float heightProportion = ValueOr<float>(height, 30) / 200.0f;
		float speedProportion = ValueOr<float>(speed, 1);
		SetCinematicBars(heightProportion, speedProportion);
	}

	static void SetFOV(float angle)
	{
		AlterFOV(ANGLE(std::clamp(abs(angle), 10.0f, 170.0f)));
	}

	static float GetFOV()
	{
		return TO_DEGREES(GetCurrentFOV());
	}

	static void SetRoll(float degrees)
	{
		AlterRoll(ANGLE(degrees));
	}

	static float GetRoll()
	{
		return TO_DEGREES(GetCurrentRoll());
	}

	static ScriptCameraType GetCameraType()
	{
		if (UseSpotCam)
			return ScriptCameraType::Flyby;

		if (Lara.Control.Look.IsUsingLasersight)
			return ScriptCameraType::Lasersight;

		if (Lara.Control.Look.IsUsingBinoculars)
			return ScriptCameraType::Binoculars;

		if (Camera.oldType == CameraType::Heavy)
			return ScriptCameraType::Fixed;

		return (ScriptCameraType)Camera.oldType;
	}
	
	static Vec3 GetCameraPosition()
	{
		return Vec3(Camera.pos.ToVector3());
	}

	static Vec3 GetCameraTarget()
	{
		return Vec3(Camera.target.ToVector3());
	}

	static std::unique_ptr<Room> GetCameraRoom()
	{
		return std::make_unique<Room>(g_Level.Rooms[Camera.pos.RoomNumber]);
	}

	static void ResetObjCamera()
	{
		ObjCamera(LaraItem, 0, LaraItem, 0, false);
	}

	static void PlayFlyby(int seqID)
	{
		InitializeSpotCam(seqID);
	}

	static void PlayVideo(const std::string& fileName, TypeOrNil<bool> background, TypeOrNil<bool> silent, TypeOrNil<bool> loop)
	{
		auto mode = ValueOr<bool>(background, false) ? VideoPlaybackMode::Background : VideoPlaybackMode::Exclusive;
		g_VideoPlayer.Play(fileName, mode, ValueOr<bool>(silent, false), ValueOr<bool>(loop, false));
	}

	static void StopVideo()
	{
		g_VideoPlayer.Stop();
	}

	static Time GetVideoPosition()
	{
		if (!g_VideoPlayer.IsPlaying())
		{
			TENLog("Attempted to get video position while video is not playing.", LogLevel::Warning);
			return 0;
		}

		return g_VideoPlayer.GetPosition();
	}

	static void SetVideoPosition(Time frameCount)
	{
		if (!g_VideoPlayer.IsPlaying())
		{
			TENLog("Attempted to set video position while video is not playing.", LogLevel::Warning);
			return;
		}

		g_VideoPlayer.SetPosition(frameCount);
		return;
	}

	static ScriptColor GetVideoDominantColor()
	{
		return ScriptColor((Vector4)g_VideoPlayer.GetDominantColor());
	}

	static bool IsVideoPlaying(sol::optional<std::string> name)
	{
		bool isPlaying = g_VideoPlayer.IsPlaying();

		if (!isPlaying || !name.has_value())
			return isPlaying;

		// Get the current playing video filename from the full path.
		auto filePath = std::filesystem::path(g_VideoPlayer.GetFileName());
		auto currentVideoName = ToLower(filePath.filename().string());

		return (currentVideoName == ToLower(name.value()));
	}

	static Vec3 GetFlybyPosition(int seqID, float progress, TypeOrNil<bool> loop)
	{
		constexpr auto PROGRESS_MAX = 100.0f;

		return Vec3(GetSpotCamSequenceTransform(seqID, progress / PROGRESS_MAX, ValueOr<bool>(loop, false)).Position);
	}

	static Rotation GetFlybyRotation(int seqID, float progress, TypeOrNil<bool> loop)
	{
		constexpr auto PROGRESS_MAX = 100.0f;

		return Rotation(GetSpotCamSequenceTransform(seqID, progress / PROGRESS_MAX, ValueOr<bool>(loop, false)).Orientation);
	}

	static void FlashScreen(TypeOrNil<ScriptColor> col, TypeOrNil<float> speed)
	{
		auto color = ValueOr<ScriptColor>(col, ScriptColor(255, 255, 255));
		Weather.Flash(color.GetR(), color.GetG(), color.GetB(), (ValueOr<float>(speed, 1.0)) / (float)FPS);
	}

	static TypeOrNil<std::string> SaveScreenshot()
	{
		auto fileName = ::SaveScreenshot();
		if (!fileName.has_value())
			return sol::nil;

		return *fileName;
	}

	static float GetAspectRatio()
	{
		auto screenRes = GetConfiguredScreenResolution().ToVector2();
		return (screenRes.x / screenRes.y);
	}

	static std::pair<PostProcessMode, float> GetPostProcess()
	{
		return std::pair(TEN::Effects::ViewEffects::GetPostProcessMode(), TEN::Effects::ViewEffects::GetPostProcessStrength());
	}

	static void SetPostProcess(PostProcessMode mode, TypeOrNil<float> strength)
	{
		TEN::Effects::ViewEffects::SetPostProcessMode(mode);
		TEN::Effects::ViewEffects::SetPostProcessStrength(std::clamp((float)ValueOr<float>(strength, 1.0), 0.0f, 1.0f));
	}

	static void SetPostProcessMode(PostProcessMode mode)
	{
		TEN::Effects::ViewEffects::SetPostProcessMode(mode);
	}

	static void SetPostProcessStrength(TypeOrNil<float> strength)
	{
		TEN::Effects::ViewEffects::SetPostProcessStrength(std::clamp((float)ValueOr<float>(strength, 1.0), 0.0f, 1.0f));
	}

	static ScriptColor GetPostProcessTint()
	{
		return (ScriptColor)TEN::Effects::ViewEffects::GetPostProcessTint();
	}

	static void SetPostProcessTint(const ScriptColor& color)
	{
		// Tint value must be normalized, because overbright color values cause postprocessing to fail and
		// flood the screen with a single color channel that is overflown.

		auto vec = (Vector3)color;
		vec.x = std::clamp(vec.x, 0.0f, 1.0f);
		vec.y = std::clamp(vec.y, 0.0f, 1.0f);
		vec.z = std::clamp(vec.z, 0.0f, 1.0f);
		TEN::Effects::ViewEffects::SetPostProcessTint(vec);
	}

	static std::tuple<DOFMode, float, float, float> GetDOF()
	{
		auto state = TEN::Effects::ViewEffects::GetDOF();
		return std::make_tuple(state.Mode, state.Distance, state.Range, state.Strength);
	}

	static void SetDOF(DOFMode mode, TypeOrNil<float> distance, TypeOrNil<float> range, TypeOrNil<float> strength)
	{
		auto state = DOFState{};
		state.Distance = ValueOr<float>(distance, BLOCK(1.5f));
		state.Range    = ValueOr<float>(range, BLOCK(2));
		state.Strength = ValueOr<float>(strength, 0.2f);
		state.Mode     = mode;
		TEN::Effects::ViewEffects::SetDOF(state);
	}

	void Register(sol::state* state, sol::table& parent)
	{
		auto tableView = sol::table(state->lua_state(), sol::create);
		parent.set(ScriptReserved_View, tableView);

		///Do a full-screen fade-in from black.
		//@function FadeIn
		//@tparam[opt=1] float speed Speed in units per second. A value of 1 will make the fade take one second.
		tableView.set_function(ScriptReserved_FadeIn, &FadeIn);

		///Do a full-screen fade-to-black. The screen will remain black until a call to FadeIn.
		//@function FadeOut
		//@tparam[opt=1] float speed Speed in units per second. A value of 1 will make the fade take one second.
		tableView.set_function(ScriptReserved_FadeOut, &FadeOut);

		///Check if fade out is complete and screen is completely black.
		//@treturn bool State of the fade out.
		tableView.set_function(ScriptReserved_FadeOutComplete, &FadeOutComplete);

		///Animate black cinematic bars in from the top and bottom of the game window.
		//@function SetCineBars
		//@tparam[opt=30] float height Percentage of the screen to be covered.
		//@tparam[opt=1] float speed Speed in units per second. A value of 1 will make the animation take one second.
		tableView.set_function(ScriptReserved_SetCineBars, &SetCineBars);

		///Get field of view.
		//@function GetFOV
		//@treturn float Current FOV angle in degrees.
		tableView.set_function(ScriptReserved_GetFOV, &GetFOV);

		///Set field of view.
		//@function SetFOV
		//@tparam float angle Angle in degrees (clamped to [10, 170]).
		tableView.set_function(ScriptReserved_SetFOV, &SetFOV);

		///Get a set of 4 depth of field parameters.
		//@function GetDOF
		//@treturn View.DOFMode Current depth of field mode.
		//@treturn float Current focus distance in world units.
		//@treturn float Current sharp focus width in world units.
		//@treturn float Current maximum bokeh radius.
		//@usage local mode, distance, range, strength = View.GetDOF()
		tableView.set_function(ScriptReserved_GetDOF, &GetDOF);

		///Set depth of field parameters.
		//@function SetDOF
		//@tparam View.DOFMode mode Specifies depth of field mode to use. Set to @{View.DOFMode.NONE} to disable depth of field.
		//@tparam[opt=1536] float distance Focus distance in world units.
		//@tparam[opt=2048] float range Width of the sharp focus region in world units.
		//@tparam[opt=0.2] float strength Maximum bokeh radius (clamped to [0, 1]).
		tableView.set_function(ScriptReserved_SetDOF, &SetDOF);

		///Set the camera roll.
		//@function SetRoll
		//@tparam float angle Angle in degrees.
		tableView.set_function(ScriptReserved_SetCameraRoll, &SetRoll);

		///Get the current roll of camera.
		//@function GetRoll
		//@treturn float Current roll angle in degrees.
		tableView.set_function(ScriptReserved_GetCameraRoll, &GetRoll);

		///Shows the mode of the game camera.
		//@function GetCameraType
		//@treturn View.CameraType Value used by the game camera.
		//@usage
		//LevelFuncs.OnLoop = function() 
		//	if (View.GetCameraType() == CameraType.COMBAT) then
		//		--Do your Actions here.
		//	end
		//end
		tableView.set_function(ScriptReserved_GetCameraType, &GetCameraType);

		///Gets current camera position.
		//@function GetCameraPosition
		//@treturn Vec3 Current camera position.
		tableView.set_function(ScriptReserved_GetCameraPosition, &GetCameraPosition);

		///Gets current camera target.
		//@function GetCameraTarget
		//@treturn Vec3 Current camera target.
		tableView.set_function(ScriptReserved_GetCameraTarget, &GetCameraTarget);

		///Gets current room where camera is positioned.
		//@function GetCameraRoom
		//@treturn Objects.Room Current room of the camera.
		tableView.set_function(ScriptReserved_GetCameraRoom, &GetCameraRoom);

		///Gets the post-process effect mode and strength.
		//@function GetPostProcess
		//@treturn View.PostProcessMode Current post process mode.
		//@treturn float strength How strong the current effect is.
		tableView.set_function(ScriptReserved_GetPostProcess, &GetPostProcess);

		///Sets the post-process effect, like negative or monochrome.
		//@function SetPostProcess
		//@tparam View.PostProcessMode effect Effect type to set.
		//@tparam[opt=1] float strength How strong the effect is.
		tableView.set_function(ScriptReserved_SetPostProcess, &SetPostProcess);
	
		///Gets the post-process tint.
		//@function GetPostProcessTint
		//@treturn Color Current tint value.
		tableView.set_function(ScriptReserved_GetPostProcessTint, &GetPostProcessTint);

		///Sets the post-process tint.
		//@function SetPostProcessTint
		//@tparam Color tint Tint value to use.
		tableView.set_function(ScriptReserved_SetPostProcessTint, &SetPostProcessTint);

		/// Play a video file. File should be placed in the `FMV` folder.
		// @function PlayVideo
		// @tparam string fileName Video file name.  Can be provided without extension, if type is mp4, mkv, mov or avi.
		// @tparam[opt=false] bool background Play video in the background mode.
		// In such case, video won't play in fullscreen, but must be shown using special animated texture type in Tomb Editor, or using @{View.DisplaySprite}.
		// @tparam[opt=false] bool silent Play video without sound.
		// @tparam[opt=false] bool loop Play video in a loop.
		tableView.set_function(ScriptReserved_PlayVideo, &PlayVideo);

		/// Stop the currently playing video. Only possible if video is playing in the background mode.
		// @function StopVideo
		tableView.set_function(ScriptReserved_StopVideo, &StopVideo);

		/// Gets the currently playing video position.
		// @function GetVideoPosition
		// @treturn Time Current video position.
		tableView.set_function(ScriptReserved_GetVideoPosition, &GetVideoPosition);

		/// Sets the currently playing video position.
		// @function SetVideoPosition
		// @tparam Time position New video position.
		tableView.set_function(ScriptReserved_SetVideoPosition, &SetVideoPosition);

		/// Gets the dominant color for the current video frame. If no video is playing, returns black.
		// @function GetVideoDominantColor
		// @treturn Color Dominant video color.
		tableView.set_function(ScriptReserved_GetVideoDominantColor, &GetVideoDominantColor);

		/// Checks if video is currently playing.
		// @function IsVideoPlaying
		// @tparam[opt] string name Video file name. If provided, checks if the currently playing video file name is the same as the provided one.
		// @treturn bool True if video is currently playing.
		tableView.set_function(ScriptReserved_IsVideoPlaying, &IsVideoPlaying);

		/// Play a flyby sequence.
		// @function PlayFlyby
		// @tparam int seqID Flyby sequence ID.
		tableView.set_function(ScriptReserved_PlayFlyby, &PlayFlyby);

		/// Get a flyby sequence's position at a specified progress point in percent.
		// @function GetFlybyPosition
		// @tparam int seqID Flyby sequence ID.
		// @tparam float progress Progress point in percent. Clamped to [0, 100].
		// @tparam[opt] bool loop Smooth the position near start and end points, as if the sequence is looped.
		// @treturn Vec3 Position at the given progress point.
		tableView.set_function(ScriptReserved_GetFlybyPosition, &GetFlybyPosition);

		/// Get a flyby sequence's rotation at a specified progress point in percent.
		// @function GetFlybyRotation
		// @tparam int seqID Flyby sequence ID.
		// @tparam float progress Progress point in percent. Clamped to [0, 100].
		// @tparam[opt] bool loop Smooth the position near start and end points, as if the sequence is looped.
		// @treturn Rotation Rotation at the given progress point.
		tableView.set_function(ScriptReserved_GetFlybyRotation, &GetFlybyRotation);

		/// Reset object camera back to Lara and deactivate object camera. Can be used after @{Objects.Moveable.AttachObjCamera}.
		//@function ResetObjCamera
		tableView.set_function(ScriptReserved_ResetObjCamera, &ResetObjCamera);

		/// Flash screen.
		//@function FlashScreen
		//@tparam[opt=Color(255&#44; 255&#44; 255)] Color color Color.
		//@tparam[opt=1] float speed Speed in units per second. Value of 1 will make flash take one second. Clamped to [0.005, 1.0].
		tableView.set_function(ScriptReserved_FlashScreen, &FlashScreen);

		/// Save a screenshot to the Screenshots folder.
		// Name of the screenshot is generated automatically based on the current date and time.
		// @function SaveScreenshot
		// @treturn string Path to the saved screenshot file. `nil` if saving failed.
		tableView.set_function(ScriptReserved_SaveScreenshot, &SaveScreenshot);

		/// Get the display resolution's aspect ratio.
		// @function GetAspectRatio
		// @treturn float Display resolution's aspect ratio.
		tableView.set_function(ScriptReserved_GetAspectRatio, &GetAspectRatio);

		// COMPATIBILITY
		tableView.set_function("SetPostProcessMode", &SetPostProcessMode);
		tableView.set_function("SetPostProcessStrength", &SetPostProcessStrength);
		tableView.set_function("PlayFlyBy", &PlayFlyby);

		// Register types.
		ScriptDisplaySprite::Register(*state, tableView);
		ScriptDisplayItem::Register(*state, tableView);
		ScriptDisplayAnchors::Register(tableView);

		// Register types COMPATIBILITY
		ScriptDisplaySprite::Register(*state, parent);

		// Register enums.
		auto handler = LuaHandler(state);
		handler.MakeReadOnlyTable(tableView, ScriptReserved_CameraType, CAMERA_TYPE);
		handler.MakeReadOnlyTable(tableView, ScriptReserved_AlignMode, ALIGN_MODES);
		handler.MakeReadOnlyTable(tableView, ScriptReserved_ScaleMode, SCALE_MODES);
		handler.MakeReadOnlyTable(tableView, ScriptReserved_PostProcessMode, POSTPROCESS_MODES);
		handler.MakeReadOnlyTable(tableView, ScriptReserved_DOFMode, DOF_MODES);
	}
};
