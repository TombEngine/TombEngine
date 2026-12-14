#pragma once

#include "Game/collision/Interaction.h"

using namespace TEN::Collision::Interaction;

namespace TEN::Scripting
{
	/// Constants for interaction basis type.
	// To be used with @{Objects.LaraObject.Interact} function.
	// @enum Objects.InteractionBasisType
	// @pragma nostrip

	static const auto INTERACTION_BASIS_TYPES = std::unordered_map<std::string, InteractionBasisType>
	{
		/// Snap the player onto the interaction position, blending the offset over a short time.
		// @mem LATCH
		{ "LATCH", InteractionBasisType::Latch },

		/// Walk the player to the interaction position before executing the interaction.
		// @mem WALK
		{ "WALK", InteractionBasisType::Walk }
	};
}
