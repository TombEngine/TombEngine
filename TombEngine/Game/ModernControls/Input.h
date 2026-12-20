#pragma once

#include "Specific/Input/Input.h"

namespace TEN::Input::ModernControls
{
	// Held state of the general actions, Forward to Look, for one tick. Clicks, pushes, clears and axes are not included.
	struct PlayerInput
	{
		bool Forward   = false;
		bool Back      = false;
		bool Left      = false;
		bool Right     = false;
		bool StepLeft  = false;
		bool StepRight = false;
		bool Walk      = false;
		bool Sprint    = false;
		bool Crouch    = false;
		bool Jump      = false;
		bool Roll      = false;
		bool Action    = false;
		bool Draw      = false;
		bool Look      = false;
	};

	// Bindings.
	void     RefreshBindingsForControlMode();
	void     NormalizeVehicleBindings();
	ActionID GetKeyActionID(ActionID actionID);
	ActionID GetFollowActionID(ActionID actionID);

	// Cleared and pushed action flags.
	bool IsCleared(ActionID actionID);
	bool IsPushed(ActionID actionID);
	void ResetActionFlags();
	void RecordClearedAction(ActionID actionID);
	void RecordPushedAction(ActionID actionID);
	void RecordAllClearedActions();

	// Player input rewrite.
	PlayerInput ReadPlayerInput();
	void        ApplyClearedActions(PlayerInput& input);
	void        WritePlayerInput(const PlayerInput& input, const PlayerInput& heldWithoutClickInput = PlayerInput{});
	void        RestorePlayerInput();
	bool        IsRawActionHeld(ActionID actionID);

	// Hooks called by the input backend.
	bool             RestoreDefaultBindings(DefaultBindingType bindingType, bool force, bool hasGamepad, bool gamepadHasRumble);
	void             UpdateBindingConflicts();
	bool             IsKeyBound(int keyID);
	BindingProfileID GetStickProfileID();
	void             SetDPadAxisValues(int keyID);
	void             UpdateShortcuts(SDL_Gamepad* gamepad);
	ActionID         GetSourceActionID(BindingProfileID profileID, ActionID actionID);
	int              GetBoundKeyID(BindingProfileID profileID, ActionID actionID);
	int              ResolveKeyID(ActionID actionID, int keyID);
	float            ResolveActionValue(ActionID actionID, float value);
}
