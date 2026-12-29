#pragma once

#include "Game/Lara/lara_struct.h"

namespace TEN::Scripting
{
	/// Constants for the end of a climb, where the player straightens up. To be used in @{Flow.Settings.Animations.finishClimbAnimation} setting.
	// Applies to climbs of 2 and 3 clicks, to pulling up from a ledge, and to climbing off the top of a climbable wall.
	// @enum Flow.ClimbFinishMode
	// @pragma nostrip

	static const auto CLIMB_FINISH_MODES = std::unordered_map<std::string, ClimbFinishMode>
	{
		/// The player can run off before they have straightened up, and slides down a steep slope at once (default).
		// @mem NEVER
		{ "NEVER", ClimbFinishMode::Never },

		/// On a steep slope, the player straightens up first and then slides down. On any other floor, they can run off before that.
		// @mem BEFORE_SLIDING
		{ "BEFORE_SLIDING", ClimbFinishMode::BeforeSliding },

		/// As in the original games: after a climb of 3 clicks, after pulling up from a ledge and after climbing off a climbable wall, the player always straightens up first, before they slide, walk, run, jump or roll.
		// After a climb of 2 clicks, they can still run off early. On a steep slope, they straighten up first after every climb.
		// They can take a pole, zip line, ladder object or vehicle within reach before they have straightened up.
		// @mem CLASSIC
		{ "CLASSIC", ClimbFinishMode::Classic }
	};
}
