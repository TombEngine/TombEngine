#pragma once

#include "Game/Hud/InteractionHighlighter.h"
using namespace TEN::Hud;

/// Constants for interaction icon.
// To be used with @{Objects.Moveable.ShowInteractionHighlight} and @{Objects.LaraObject.Interact} functions.
// @enum Objects.InteractionIcon
// @pragma nostrip

static const auto INTERACTION_ICON = std::unordered_map<std::string, InteractionIcon>
{
	/// Show PICKUP interaction icon.
	// @mem PICKUP
	{ "PICKUP", InteractionIcon::Pickup },

	/// Show USE interaction icon.
	// @mem USE
	{ "USE", InteractionIcon::Use },

	/// Show TALK interaction icon.
	// @mem TALK
	{ "TALK", InteractionIcon::Talk}
};
