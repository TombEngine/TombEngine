#pragma once

namespace sol { class state; };

namespace TEN::Scripting::Debug
{
	void Register(sol::state* lua, sol::table& parent);
};
