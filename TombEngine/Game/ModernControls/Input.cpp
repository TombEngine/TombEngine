#include "framework.h"
#include "Game/ModernControls/Input.h"

#include "Game/ModernControls/Controls.h"
#include "Specific/configuration.h"

namespace TEN::Input::ModernControls
{
	// Remastered controls: actions cleared or pushed this frame by scripts or ClearAllActions(). -- divezzi, 09.10.26
	static auto ClearedActions = std::array<bool, (int)ActionID::Count>{};
	static auto PushedActions  = std::array<bool, (int)ActionID::Count>{};

	// General actions held in PlayerInput.
	constexpr std::pair<ActionID, bool PlayerInput::*> PLAYER_INPUT_ACTIONS[] =
	{
		{ In::Forward, &PlayerInput::Forward },
		{ In::Back, &PlayerInput::Back },
		{ In::Left, &PlayerInput::Left },
		{ In::Right, &PlayerInput::Right },
		{ In::StepLeft, &PlayerInput::StepLeft },
		{ In::StepRight, &PlayerInput::StepRight },
		{ In::Walk, &PlayerInput::Walk },
		{ In::Sprint, &PlayerInput::Sprint },
		{ In::Crouch, &PlayerInput::Crouch },
		{ In::Jump, &PlayerInput::Jump },
		{ In::Roll, &PlayerInput::Roll },
		{ In::Action, &PlayerInput::Action },
		{ In::Draw, &PlayerInput::Draw },
		{ In::Look, &PlayerInput::Look }
	};
	static_assert((int)std::size(PLAYER_INPUT_ACTIONS) == (int)In::Accelerate, "General action group size changed.");
	static_assert(sizeof(PlayerInput) == (sizeof(bool) * std::size(PLAYER_INPUT_ACTIONS)), "PlayerInput field missing from PLAYER_INPUT_ACTIONS.");

	// Raw and written values of the actions WritePlayerInput() changed this tick.
	static auto RawActions     = std::unordered_map<ActionID, Action>{};
	static auto WrittenActions = std::unordered_map<ActionID, Action>{};

	// Quick action shortcut state. Owned keys were pressed under the modifier button and stay owned until released.
	static auto PrevDownShortcutKeys = std::unordered_set<int>{};
	static auto OwnedShortcutKeys    = std::unordered_set<int>{};

	static int  ShortcutModifierKeyID      = KEY_UNASSIGNED;
	static bool IsShortcutModifierDown     = false;
	static bool IsShortcutUsed             = false;
	static bool IsShortcutModifierReleased = false;

	bool IsCleared(ActionID actionID)
	{
		return ClearedActions[(int)actionID];
	}

	bool IsPushed(ActionID actionID)
	{
		return PushedActions[(int)actionID];
	}

	void ResetActionFlags()
	{
		ClearedActions.fill(false);
		PushedActions.fill(false);
	}

	// Records a cleared action. A cleared direction also zeroes its half of the move axis,
	// which Remastered movement steers from.
	void RecordClearedAction(ActionID actionID)
	{
		if (!g_Configuration.IsUsingRemasteredControls())
			return;

		ClearedActions[(int)actionID] = true;

		auto& moveAxis = AxisMap[AxisID::Move];
		switch (actionID)
		{
		case In::Forward:
			moveAxis.y = std::min(moveAxis.y, 0.0f);
			break;

		case In::Back:
			moveAxis.y = std::max(moveAxis.y, 0.0f);
			break;

		case In::Left:
			moveAxis.x = std::max(moveAxis.x, 0.0f);
			break;

		case In::Right:
			moveAxis.x = std::min(moveAxis.x, 0.0f);
			break;

		default:
			break;
		}
	}

	void RecordPushedAction(ActionID actionID)
	{
		if (g_Configuration.IsUsingRemasteredControls())
			PushedActions[(int)actionID] = true;
	}

	void RecordAllClearedActions()
	{
		for (int i = 0; i < (int)ActionID::Count; i++)
			RecordClearedAction((ActionID)i);
	}

	// General action that a vehicle direction reads while it has no key of its own.
	ActionID GetFollowActionID(ActionID actionID)
	{
		if (!g_Configuration.IsUsingRemasteredControls())
			return actionID;

		switch (actionID)
		{
		case In::Accelerate:
			return In::Forward;

		case In::Reverse:
			return In::Back;

		case In::VehicleLeft:
			return In::Left;

		case In::VehicleRight:
			return In::Right;

		default:
			return actionID;
		}
	}

	// Action whose binding an action reads. Faster reads Sprint's key and Slower reads Walk's,
	// and Left and Right read the vehicle steering keys while the player is in a vehicle.
	ActionID GetKeyActionID(ActionID actionID)
	{
		if (!g_Configuration.IsUsingRemasteredControls())
			return actionID;

		switch (actionID)
		{
		case In::Faster:
			return In::Sprint;

		case In::Slower:
			return In::Walk;

		case In::Left:
			return IsPlayerInVehicle() ? In::VehicleLeft : In::Left;

		case In::Right:
			return IsPlayerInVehicle() ? In::VehicleRight : In::Right;

		default:
			return actionID;
		}
	}

	// Action whose binding a profile reads: a vehicle direction with no key on the profile follows its general action.
	ActionID GetSourceActionID(BindingProfileID profileID, ActionID actionID)
	{
		return (g_Bindings.GetBoundKeyID(profileID, actionID) != KEY_UNASSIGNED) ?
			actionID : GetFollowActionID(actionID);
	}

	// Same as GetBoundKeyID(), but under Remastered controls skips default bindings overridden by custom ones.
	int GetBoundKeyID(BindingProfileID profileID, ActionID actionID)
	{
		bool isDefaultProfile = (profileID == BindingProfileID::Default || profileID == BindingProfileID::DefaultGamepad);
		if (g_Configuration.IsUsingRemasteredControls() && isDefaultProfile && g_Bindings.TestConflict(actionID, profileID))
			return KEY_UNASSIGNED;

		return g_Bindings.GetBoundKeyID(profileID, actionID);
	}

	// Touchpad on PS4 and PS5 pads, back button (View) on all others.
	void UpdateShortcuts(SDL_Gamepad* gamepad)
	{
		if (!g_Configuration.IsUsingRemasteredControls())
		{
			PrevDownShortcutKeys.clear();
			OwnedShortcutKeys.clear();
			ShortcutModifierKeyID = KEY_UNASSIGNED;
			IsShortcutModifierDown = false;
			IsShortcutUsed = false;
			IsShortcutModifierReleased = false;
			return;
		}

		if (gamepad != nullptr)
		{
			auto gamepadType = SDL_GetGamepadType(gamepad);
			ShortcutModifierKeyID = (gamepadType == SDL_GAMEPAD_TYPE_PS4 || gamepadType == SDL_GAMEPAD_TYPE_PS5) ?
				GK_TOUCHPAD : GK_BACK;
		}
		else
		{
			ShortcutModifierKeyID = KEY_UNASSIGNED;
		}

		bool isModifierDown = (ShortcutModifierKeyID != KEY_UNASSIGNED && KeyMap[ShortcutModifierKeyID] != 0.0f);
		if (isModifierDown && !IsShortcutModifierDown)
			IsShortcutUsed = false;

		auto downKeys = std::unordered_set<int>{};
		for (const auto& [actionID, keyID] : DEFAULT_GAMEPAD_REMASTERED_SHORTCUT_BINDING_PROFILE)
		{
			if (KeyMap[keyID] == 0.0f)
			{
				OwnedShortcutKeys.erase(keyID);
				continue;
			}

			downKeys.insert(keyID);

			// Buttons already down before the modifier keep their normal action.
			if (isModifierDown && PrevDownShortcutKeys.count(keyID) == 0)
			{
				OwnedShortcutKeys.insert(keyID);
				IsShortcutUsed = true;
			}
		}

		PrevDownShortcutKeys = downKeys;

		// The modifier button's own action fires on release, as a one-frame press, unless a shortcut was used.
		IsShortcutModifierReleased = (!isModifierDown && IsShortcutModifierDown && !IsShortcutUsed && ShortcutModifierKeyID != KEY_UNASSIGNED);
		if (IsShortcutModifierReleased)
			KeyMap[ShortcutModifierKeyID] = 1.0f;

		IsShortcutModifierDown = isModifierDown;
	}

	// A key action, after shortcut hiding and the D-pad and shortcut fallbacks.
	int ResolveKeyID(ActionID actionID, int keyID)
	{
		if (!g_Configuration.IsUsingRemasteredControls())
			return keyID;

		// Owned shortcut buttons and the modifier button are hidden from their normal actions. Raw events are not.
		bool isRawEvent = ((int)actionID >= (int)In::MenuUp && actionID != In::VehicleFire);
		if (!isRawEvent && keyID != KEY_UNASSIGNED)
		{
			bool isHidden = (keyID == ShortcutModifierKeyID) ?
				!IsShortcutModifierReleased : (OwnedShortcutKeys.count(keyID) != 0);
			if (isHidden)
				keyID = KEY_UNASSIGNED;
		}

		// The D-pad moves Lara like the movement keys.
		if (keyID == KEY_UNASSIGNED)
		{
			int dpadKeyID = KEY_UNASSIGNED;
			switch (actionID)
			{
			case In::Forward:
				dpadKeyID = GK_DPAD_UP;
				break;

			case In::Back:
				dpadKeyID = GK_DPAD_DOWN;
				break;

			case In::Left:
			case In::VehicleLeft:
				dpadKeyID = GK_DPAD_LEFT;
				break;

			case In::Right:
			case In::VehicleRight:
				dpadKeyID = GK_DPAD_RIGHT;
				break;

			default:
				break;
			}

			if (dpadKeyID != KEY_UNASSIGNED && KeyMap[dpadKeyID] != 0.0f && !IsKeyBound(dpadKeyID))
				keyID = dpadKeyID;
		}

		// Modifier button plus shortcut button triggers a quick action.
		if (keyID == KEY_UNASSIGNED)
		{
			auto it = DEFAULT_GAMEPAD_REMASTERED_SHORTCUT_BINDING_PROFILE.find(actionID);
			if (it != DEFAULT_GAMEPAD_REMASTERED_SHORTCUT_BINDING_PROFILE.end() && OwnedShortcutKeys.count(it->second) != 0)
				keyID = it->second;
		}

		return keyID;
	}

	// Without it, Right Ctrl no longer confirms in menus, since Action is on E.
	float ResolveActionValue(ActionID actionID, float value)
	{
		if (actionID == In::Select && g_Configuration.IsUsingRemasteredControls())
			value = std::max(value, KeyMap[SDL_SCANCODE_RCTRL]);

		return value;
	}

	// True if the key is bound to any user action on any profile. A D-pad button bound to an action stops moving Lara.
	bool IsKeyBound(int keyID)
	{
		const BindingProfileID profileIDs[] =
		{
			BindingProfileID::Default,
			BindingProfileID::Custom,
			BindingProfileID::CustomGamepad,
			BindingProfileID::DefaultGamepad
		};

		for (auto profileID : profileIDs)
		{
			for (int j = 0; j < (int)ActionID::Count; j++)
			{
				if (g_Bindings.GetBoundKeyID(profileID, (ActionID)j) == keyID)
					return true;
			}
		}

		return false;
	}

	BindingProfileID GetStickProfileID()
	{
		return g_Configuration.IsUsingRemasteredControls() ? BindingProfileID::CustomGamepad : BindingProfileID::Custom;
	}

	void SetDPadAxisValues(int keyID)
	{
		if (!g_Configuration.IsUsingRemasteredControls() || IsKeyBound(keyID))
			return;

		switch (keyID)
		{
		case GK_DPAD_UP:
			AxisMap[AxisID::Move].y = 1.0f;
			break;

		case GK_DPAD_DOWN:
			AxisMap[AxisID::Move].y = -1.0f;
			break;

		case GK_DPAD_LEFT:
			AxisMap[AxisID::Move].x = -1.0f;
			break;

		case GK_DPAD_RIGHT:
			AxisMap[AxisID::Move].x = 1.0f;
			break;

		default:
			break;
		}
	}

	// Mark default bindings overridden by custom ones on the same device, so only the key on the Controls page works.
	static void UpdateConflict(BindingProfileID defaultProfileID, BindingProfileID customProfileID)
	{
		for (const auto& actionIDGroup : ACTION_ID_GROUPS)
		{
			for (auto actionID : actionIDGroup)
			{
				if (g_Bindings.GetBoundKeyID(customProfileID, actionID) != KEY_UNASSIGNED)
					g_Bindings.SetConflict(actionID, true, defaultProfileID);
			}
		}

		// A gamepad default key still works after its vehicle row goes back to following.
		for (auto actionID : { In::Accelerate, In::Reverse })
		{
			if (g_Bindings.GetBoundKeyID(customProfileID, actionID) == KEY_UNASSIGNED)
				g_Bindings.SetConflict(actionID, true, defaultProfileID);
		}

		// The vehicle gun action is in no group, so it is marked here.
		bool isVehicleFireRebound = (g_Bindings.GetBoundKeyID(customProfileID, In::VehicleFire) != KEY_UNASSIGNED);
		g_Bindings.SetConflict(In::VehicleFire, isVehicleFireRebound, defaultProfileID);
	}

	void UpdateBindingConflicts()
	{
		if (!g_Configuration.IsUsingRemasteredControls())
			return;

		for (const auto& actionIDGroup : ACTION_ID_GROUPS)
		{
			for (auto actionID : actionIDGroup)
			{
				g_Bindings.SetConflict(actionID, false, BindingProfileID::DefaultGamepad);

				int key = g_Bindings.GetBoundKeyID(BindingProfileID::DefaultGamepad, actionID);
				if (key == KEY_UNASSIGNED)
					continue;

				for (auto conflictActionID : actionIDGroup)
				{
					if (key != g_Bindings.GetBoundKeyID(BindingProfileID::CustomGamepad, conflictActionID))
						continue;

					g_Bindings.SetConflict(actionID, true, BindingProfileID::DefaultGamepad);
					break;
				}
			}
		}

		UpdateConflict(BindingProfileID::Default, BindingProfileID::Custom);
		UpdateConflict(BindingProfileID::DefaultGamepad, BindingProfileID::CustomGamepad);
	}

	// A vehicle binding equal to its general action's binding goes back to following it.
	void NormalizeVehicleBindings()
	{
		if (!g_Configuration.IsUsingRemasteredControls())
			return;

		for (auto profileID : { BindingProfileID::Custom, BindingProfileID::CustomGamepad })
		{
			for (auto actionID : { In::Accelerate, In::Reverse, In::VehicleLeft, In::VehicleRight })
			{
				int keyID = g_Bindings.GetBoundKeyID(profileID, actionID);
				if (keyID != KEY_UNASSIGNED && keyID == g_Bindings.GetBoundKeyID(profileID, GetFollowActionID(actionID)))
					g_Bindings.SetKeyBinding(profileID, actionID, KEY_UNASSIGNED);
			}
		}
	}

	// Restores both Remastered profiles instead of swapping one profile per device.
	bool RestoreDefaultBindings(DefaultBindingType bindingType, bool force, bool hasGamepad, bool gamepadHasRumble)
	{
		bool isGamepad = (bindingType == DefaultBindingType::Gamepad);
		if (isGamepad && !hasGamepad)
			return false;

		if (!isGamepad && !force && hasGamepad)
			return false;

		// Both devices stay live, so connecting or disconnecting a gamepad only updates the gamepad options,
		// and only while they still hold the other device's defaults.
		if (!force)
		{
			bool hasKeyboardMouseOptions = !g_Configuration.EnableRumble && !g_Configuration.EnableThumbstickCamera;
			if (isGamepad != hasKeyboardMouseOptions)
				return false;
		}
		else
		{
			g_Configuration.RemasteredBindings = DEFAULT_KEYBOARD_MOUSE_REMASTERED_BINDING_PROFILE;
			g_Configuration.RemasteredGamepadBindings = DEFAULT_GAMEPAD_REMASTERED_BINDING_PROFILE;
			g_Bindings.SetBindingProfile(BindingProfileID::Custom, g_Configuration.RemasteredBindings);
			g_Bindings.SetBindingProfile(BindingProfileID::CustomGamepad, g_Configuration.RemasteredGamepadBindings);
		}

		g_Configuration.EnableRumble = isGamepad && gamepadHasRumble;
		g_Configuration.EnableThumbstickCamera = isGamepad;
		return true;
	}

	void RefreshBindingsForControlMode()
	{
		if (g_Configuration.IsUsingRemasteredControls())
		{
			const auto& bindings = g_Configuration.RemasteredBindings.empty() ?
				DEFAULT_KEYBOARD_MOUSE_REMASTERED_BINDING_PROFILE : g_Configuration.RemasteredBindings;
			const auto& gamepadBindings = g_Configuration.RemasteredGamepadBindings.empty() ?
				DEFAULT_GAMEPAD_REMASTERED_BINDING_PROFILE : g_Configuration.RemasteredGamepadBindings;

			g_Bindings.SetBindingProfile(BindingProfileID::Default, DEFAULT_KEYBOARD_MOUSE_REMASTERED_BINDING_PROFILE);
			g_Bindings.SetBindingProfile(BindingProfileID::Custom, bindings);
			g_Bindings.SetBindingProfile(BindingProfileID::DefaultGamepad, DEFAULT_GAMEPAD_REMASTERED_BINDING_PROFILE);
			g_Bindings.SetBindingProfile(BindingProfileID::CustomGamepad, gamepadBindings);
			NormalizeVehicleBindings();
		}
		else
		{
			g_Bindings.SetDefaultBindingProfile(BindingProfileID::Default);
			g_Bindings.SetBindingProfile(BindingProfileID::Custom, g_Configuration.Bindings);
			g_Bindings.SetBindingProfile(BindingProfileID::DefaultGamepad, {});
			g_Bindings.SetBindingProfile(BindingProfileID::CustomGamepad, {});
		}
	}

	PlayerInput ReadPlayerInput()
	{
		auto input = PlayerInput{};
		for (const auto& [actionID, field] : PLAYER_INPUT_ACTIONS)
			input.*field = IsHeld(actionID);

		return input;
	}

	// An action a level script cleared this tick is switched back off, even where a control mode rewrite turned it on.
	void ApplyClearedActions(PlayerInput& input)
	{
		for (const auto& [actionID, field] : PLAYER_INPUT_ACTIONS)
		{
			if (IsCleared(actionID))
				input.*field = false;
		}
	}

	// Writes a rewritten PlayerInput to the action map for the player's tick, until RestorePlayerInput().
	// An action set in heldWithoutClickInput is written as held but not clicked.
	void WritePlayerInput(const PlayerInput& input, const PlayerInput& heldWithoutClickInput)
	{
		for (const auto& [actionID, field] : PLAYER_INPUT_ACTIONS)
		{
			auto& action = ActionMap[actionID];
			bool isHeld = input.*field;
			if (action.IsHeld() == isHeld)
				continue;

			RawActions.insert_or_assign(actionID, action);
			action.Update(isHeld);

			if (isHeld && heldWithoutClickInput.*field)
				action.Update(isHeld);

			WrittenActions.insert_or_assign(actionID, action);
		}
	}

	// Puts the raw actions back after the player's tick.
	void RestorePlayerInput()
	{
		for (const auto& [actionID, writtenAction] : WrittenActions)
		{
			// An action changed by player code during the tick, such as a look-around clear, keeps that change.
			const auto& action = ActionMap[actionID];
			if (action.GetValue() != writtenAction.GetValue() ||
				action.GetTimeActive() != writtenAction.GetTimeActive() ||
				action.GetTimeInactive() != writtenAction.GetTimeInactive())
			{
				continue;
			}

			ActionMap[actionID] = RawActions[actionID];
		}

		RawActions.clear();
		WrittenActions.clear();
	}

	// Held state of an action as pressed, before WritePlayerInput().
	bool IsRawActionHeld(ActionID actionID)
	{
		auto it = RawActions.find(actionID);
		if (it == RawActions.end())
			return IsHeld(actionID);

		return it->second.IsHeld();
	}
}
