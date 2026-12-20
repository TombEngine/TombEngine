#include "framework.h"
#include "Scripting/Internal/TEN/Debug/Debug.h"

#include "Math/Objects/EulerAngles.h"
#include "Renderer/Renderer.h"
#include "Scripting/Internal/ReservedScriptNames.h"
#include "Scripting/Internal/ScriptUtil.h"
#include "Scripting/Internal/TEN/Types/Color/Color.h"
#include "Scripting/Internal/TEN/Types/Rotation/Rotation.h"
#include "Scripting/Internal/TEN/Types/Vec3/Vec3.h"

using namespace TEN::Scripting::Types;
using TEN::Renderer::g_Renderer;

/// Functions for drawing debug geometry.
/// Geometry is drawn for a single frame, so it must be submitted every frame to remain visible.
// @tentable Debug
// @pragma nostrip

namespace TEN::Scripting::Debug
{
	/// Draw a line in the world.
	// @function Line
	// @tparam Vec3 origin Line origin.
	// @tparam Vec3 target Line target.
	// @tparam[opt=Color(255&#44; 255&#44; 255)] Color color Line color.
	// @usage
	// TEN.Debug.Line(origin, target, TEN.Color(255, 0, 0))
	static void Line(const Vec3& origin, const Vec3& target, TypeOrNil<ScriptColor> color)
	{
		auto col = ValueOr<ScriptColor>(color, ScriptColor(255, 255, 255));
		g_Renderer.AddDebugLine(origin.ToVector3(), target.ToVector3(), (Color)col, RendererDebugPage::None, true);
	}

	/// Draw an axis target in the world.
	// @function Target
	// @tparam Vec3 center Target center.
	// @tparam Rotation rotation Target rotation.
	// @tparam[opt=32] float radius Target radius in world units.
	// @tparam[opt=Color(255&#44; 255&#44; 255)] Color color Target color.
	// @usage
	// TEN.Debug.Target(Lara:GetPosition(), Lara:GetRotation(), 64, TEN.Color(255, 255, 0))
	static void Target(const Vec3& center, const Rotation& rotation, TypeOrNil<float> radius, TypeOrNil<ScriptColor> color)
	{
		constexpr auto DEFAULT_RADIUS = 32.0f;

		auto col = ValueOr<ScriptColor>(color, ScriptColor(255, 255, 255));
		g_Renderer.AddDebugTarget(
			center.ToVector3(),
			rotation.ToEulerAngles().ToQuaternion(),
			ValueOr<float>(radius, DEFAULT_RADIUS),
			(Color)col,
			RendererDebugPage::None,
			true);
	}

	/// Draw an axis-aligned box in the world.
	// @function Box
	// @tparam Vec3 min Minimum corner of the box.
	// @tparam Vec3 max Maximum corner of the box.
	// @tparam[opt=Color(255&#44; 255&#44; 255)] Color color Box color.
	// @tparam[opt=true] bool isWireframe If true, draw only box edges.
	// @usage
	// TEN.Debug.Box(TEN.Vec3(-128, 0, -128), TEN.Vec3(128, 256, 128), TEN.Color(0, 255, 0), true)
	static void Box(const Vec3& min, const Vec3& max, TypeOrNil<ScriptColor> color, TypeOrNil<bool> isWireframe)
	{
		auto col = ValueOr<ScriptColor>(color, ScriptColor(255, 255, 255));
		g_Renderer.AddDebugBox(min.ToVector3(), max.ToVector3(), (Color)col, RendererDebugPage::None, ValueOr<bool>(isWireframe, true), true);
	}

	/// Draw an oriented box in the world.
	// @function OrientedBox
	// @tparam Vec3 center Center of the box.
	// @tparam Rotation rotation Rotation of the box.
	// @tparam Vec3 extents Half-size of the box on each local axis.
	// @tparam[opt=Color(255&#44; 255&#44; 255)] Color color Box color.
	// @tparam[opt=true] bool isWireframe If true, draw only box edges.
	// @usage
	// TEN.Debug.OrientedBox(item:GetPosition(), item:GetRotation(), TEN.Vec3(128, 256, 128), TEN.Color(0, 255, 0), true)
	static void OrientedBox(const Vec3& center, const Rotation& rotation, const Vec3& extents, TypeOrNil<ScriptColor> color, TypeOrNil<bool> isWireframe)
	{
		auto col = ValueOr<ScriptColor>(color, ScriptColor(255, 255, 255));
		auto box = BoundingOrientedBox(center.ToVector3(), extents.ToVector3(), rotation.ToEulerAngles().ToQuaternion());
		g_Renderer.AddDebugBox(box, (Color)col, RendererDebugPage::None, ValueOr<bool>(isWireframe, true), true);
	}

	/// Draw a sphere in the world.
	// @function Sphere
	// @tparam Vec3 center Sphere center.
	// @tparam float radius Sphere radius in world units.
	// @tparam[opt=Color(255&#44; 255&#44; 255)] Color color Sphere color.
	// @tparam[opt=true] bool isWireframe If true, draw only sphere wireframe.
	// @usage
	// TEN.Debug.Sphere(Lara:GetPosition(), 256, TEN.Color(255, 0, 0), true)
	static void Sphere(const Vec3& center, float radius, TypeOrNil<ScriptColor> color, TypeOrNil<bool> isWireframe)
	{
		auto col = ValueOr<ScriptColor>(color, ScriptColor(255, 255, 255));
		g_Renderer.AddDebugSphere(center.ToVector3(), radius, (Color)col, RendererDebugPage::None, ValueOr<bool>(isWireframe, true), true);
	}

	/// Draw a cylinder in the world.
	// @function Cylinder
	// @tparam Vec3 center Center of the cylinder base.
	// @tparam Rotation rotation Cylinder orientation.
	// @tparam float radius Cylinder radius in world units.
	// @tparam float length Cylinder length in world units.
	// @tparam[opt=Color(255&#44; 255&#44; 255)] Color color Cylinder color.
	// @tparam[opt=true] bool isWireframe If true, draw only cylinder wireframe.
	// @usage
	// TEN.Debug.Cylinder(item:GetPosition(), item:GetRotation(), 128, 256, TEN.Color(0, 0, 255), true)
	static void Cylinder(const Vec3& center, const Rotation& rotation, float radius, float length, TypeOrNil<ScriptColor> color, TypeOrNil<bool> isWireframe)
	{
		auto col = ValueOr<ScriptColor>(color, ScriptColor(255, 255, 255));
		g_Renderer.AddDebugCylinder(
			center.ToVector3(),
			rotation.ToEulerAngles().ToQuaternion(),
			radius,
			length,
			(Color)col,
			RendererDebugPage::None,
			ValueOr<bool>(isWireframe, true),
			true);
	}

	/// Draw a cone in the world.
	// @function Cone
	// @tparam Vec3 center Center of the cone base.
	// @tparam Rotation rotation Cone orientation.
	// @tparam float radius Cone base radius in world units.
	// @tparam float length Cone length in world units.
	// @tparam[opt=Color(255&#44; 255&#44; 255)] Color color Cone color.
	// @tparam[opt=true] bool isWireframe If true, draw only cone wireframe.
	// @usage
	// TEN.Debug.Cone(item:GetPosition(), item:GetRotation(), 128, 256, TEN.Color(255, 0, 255), true)
	static void Cone(const Vec3& center, const Rotation& rotation, float radius, float length, TypeOrNil<ScriptColor> color, TypeOrNil<bool> isWireframe)
	{
		auto col = ValueOr<ScriptColor>(color, ScriptColor(255, 255, 255));
		g_Renderer.AddDebugCone(
			center.ToVector3(),
			rotation.ToEulerAngles().ToQuaternion(),
			radius,
			length,
			(Vector4)col,
			RendererDebugPage::None,
			ValueOr<bool>(isWireframe, true),
			true);
	}

	void Register(sol::state* state, sol::table& parent)
	{
		auto tableDebug = sol::table(state->lua_state(), sol::create);
		parent.set(ScriptReserved_Debug, tableDebug);

		tableDebug.set_function(ScriptReserved_DebugLine, &Line);
		tableDebug.set_function(ScriptReserved_DebugTarget, &Target);
		tableDebug.set_function(ScriptReserved_DebugBox, &Box);
		tableDebug.set_function(ScriptReserved_DebugOrientedBox, &OrientedBox);
		tableDebug.set_function(ScriptReserved_DebugSphere, &Sphere);
		tableDebug.set_function(ScriptReserved_DebugCylinder, &Cylinder);
		tableDebug.set_function(ScriptReserved_DebugCone, &Cone);
	}
}
