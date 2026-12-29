#pragma once

#include "Game/Lara/lara_struct.h"

namespace TEN::Scripting
{
	/// Constants for climb finish modes.
	// To be used in @{Flow.Settings.Animations.finishClimbAnimation} setting.
	// @enum Flow.ClimbFinishMode
	// @pragma nostrip

	static const auto CLIMB_FINISH_MODES = std::unordered_map<std::string, ClimbFinishMode>
	{
		/// Player can run off early after any climb, and slides at once on steep slopes.
		// @mem NEVER
		{ "NEVER", ClimbFinishMode::Never },

		/// Player can run off early after any climb, but straightens up before sliding.
		// @mem BEFORE_SLIDING
		{ "BEFORE_SLIDING", ClimbFinishMode::BeforeSliding },

		/// Player always straightens up first, except after a two-click climb onto flat ground, as in Tomb Raider 4.
		// @mem CLASSIC
		{ "CLASSIC", ClimbFinishMode::Classic }
	};
}
