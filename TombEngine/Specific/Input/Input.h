#pragma once

#include "Math/Math.h"
#include "Specific/Input/Bindings.h"
#include "Specific/Input/InputAction.h"
#include "Specific/Input/Keys.h"

using namespace TEN::Math;

struct ItemInfo;

namespace TEN::Input
{
	enum class InputDevice
	{
		Keyboard,
		Mouse,
		Gamepad
	};

	enum class GamepadType
	{
		Xbox,
		PlayStation,
		Switch,
		Count
	};

	enum class DefaultBindingType
	{
		KeyboardMouse,
		Gamepad
	};

	enum class AxisID
	{
		Move,
		Camera,

		Mouse,
		StickLeft,
		StickRight,

		Count
	};

	enum class ActionQueueState
	{
		None,
		Update,
		Clear
	};

	enum class RumbleMode
	{
		None,
		Left,
		Right,
		Both
	};

	struct RumbleData
	{
		float	   Power	 = 0.0f;
		RumbleMode Mode		 = RumbleMode::None;
		float	   LastPower = 0.0f;
		float	   FadeSpeed = 0.0f;
	};

	// Held state of the general actions, Forward to Look, for one tick. Clicks, pushes, clears and axes are not included.
	struct PlayerInput
	{
		bool Forward   = false;
		bool Back	   = false;
		bool Left	   = false;
		bool Right	   = false;
		bool StepLeft  = false;
		bool StepRight = false;
		bool Walk	   = false;
		bool Sprint	   = false;
		bool Crouch	   = false;
		bool Jump	   = false;
		bool Roll	   = false;
		bool Action	   = false;
		bool Draw	   = false;
		bool Look	   = false;
	};

	// NOTE: PlayerInput holds the general actions. Update PLAYER_INPUT_ACTIONS in Input.cpp when this group changes.

	extern std::unordered_map<int, float>				  KeyMap;
	extern std::unordered_map<ActionID, Action>			  ActionMap;
	extern std::unordered_map<ActionID, ActionQueueState> ActionQueueMap;
	extern std::unordered_map<AxisID, Vector2>			  AxisMap;

	void InitializeInput();
	void DeinitializeInput();
	void HandleSDLEvent(const SDL_Event& event);
	void SetInputLockState(bool locked);
	void SetRelativeMouseMode(bool relative);
	void DefaultConflict();
	void UpdateInputActions(bool allowAsyncUpdate = false, bool applyQueue = false);
	void ApplyActionQueue();
	void ClearAllActions();
	void Rumble(float power, float delaySec = 0.3f, RumbleMode mode = RumbleMode::Both);
	void StopRumble();
	void ApplyDefaultBindings();
	bool RestoreDefaultBindings(DefaultBindingType bindingType);
	void RefreshBindingsForControlMode();
	GamepadType GetGamepadType();
	InputDevice GetLastInputDevice();

	Vector2 GetMouse2DPosition();

	void		 ClearAction(ActionID actionID);
	bool		 NoAction();
	bool		 IsClicked(ActionID actionID);
	bool		 IsHeld(ActionID actionID, float delaySec = 0.0f);
	bool		 IsPulsed(ActionID actionID, float delaySec, float initialDelaySec = 0.0f);
	bool		 IsReleased(ActionID actionID, float maxDelaySec = FLT_MAX);
	float		 GetActionValue(ActionID actionID);
	unsigned int GetActionTimeActive(ActionID actionID);
	unsigned int GetActionTimeInactive(ActionID actionID);
	bool		 IsCleared(ActionID actionID);
	bool		 IsPushed(ActionID actionID);
	ActionID	 GetRemasteredKeyActionID(ActionID actionID);
	ActionID	 GetRemasteredFollowActionID(ActionID actionID);
	void		 NormalizeRemasteredVehicleBindings();

	PlayerInput ReadPlayerInput();
	void		ApplyClearedActions(PlayerInput& input);
	void		WritePlayerInput(const PlayerInput& input, const PlayerInput& heldWithoutClickInput = PlayerInput{});
	void		RestorePlayerInput();
	bool		IsRawActionHeld(ActionID actionID);

	bool IsDirectionalActionHeld();
	bool IsWakeActionHeld();
	bool IsOpticActionHeld();

	const Vector2& GetMoveAxis();
	const Vector2& GetCameraAxis();
	const Vector2& GetMouseAxis();
}
