#pragma once

#include "Game/collision/Interaction.h"

using namespace TEN::Collision::Interaction;

namespace TEN::Scripting
{
	/// Constants for interaction type.
	// To be used with @{Objects.LaraObject.Interact} function.
	// @enum Objects.InteractionType
	// @pragma nostrip

	static const auto INTERACTION_TYPES = std::unordered_map<std::string, InteractionType>
	{
		/// Snap the player onto the interaction position, blending the offset over a short time.
		// @mem LATCH
		{ "LATCH", InteractionType::Latch },

		/// Walk the player to the interaction position before executing the interaction.
		// @mem WALK
		{ "WALK", InteractionType::Walk },

		/// Drift the player to the interaction position, as with underwater switches and doors.
		// @mem UNDERWATER
		{ "UNDERWATER", InteractionType::Underwater }
	};
}
