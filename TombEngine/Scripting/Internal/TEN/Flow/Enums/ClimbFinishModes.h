#pragma once

#include "Game/Lara/lara_struct.h"

namespace TEN::Scripting
{
	/// Constants for climb finish modes. To be used in @{Flow.Settings.Animations.finishClimbAnimation} setting.
	// They decide if Lara must straighten up at the end of a climb before she moves on.
	// @enum Flow.ClimbFinishMode
	// @pragma nostrip

	static const auto CLIMB_FINISH_MODES = std::unordered_map<std::string, ClimbFinishMode>
	{
		/// Lara can run off early, and starts to slide at once on a steep slope (default).
		// @mem NEVER
		{ "NEVER", ClimbFinishMode::Never },

		/// Lara can run off early, but straightens up before sliding down a steep slope.
		// @mem BEFORE_SLIDING
		{ "BEFORE_SLIDING", ClimbFinishMode::BeforeSliding },

		/// Lara always straightens up first, as in Tomb Raider 4. Only after a climb of 2 clicks, she can run off early.
		// @mem CLASSIC
		{ "CLASSIC", ClimbFinishMode::Classic }
	};
}
