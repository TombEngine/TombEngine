#include "framework.h"
#include "Game/collision/Interaction.h"

#include "Game/collision/collide_item.h"
#include "Game/collision/collide_room.h"
#include "Game/control/control.h"
#include "Game/items.h"
#include "Game/Lara/lara.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/Setup.h"
#include "Math/Math.h"
#include "Renderer/Renderer.h"

using namespace TEN::Math;

namespace TEN::Collision::Interaction
{
	InteractionBasis::InteractionBasis(const Vector3i& posOffset, const std::optional<EulerAngles>& orientOffset, const BoundingOrientedBox& box, const OrientConstraintPair& orientConstraint)
	{
		PosOffset = posOffset;
		OrientOffset = orientOffset;
		Box = box;
		OrientConstraint = orientConstraint;
	}

	InteractionBasis::InteractionBasis(const Vector3i& posOffset, const BoundingOrientedBox& box, const OrientConstraintPair& orientConstraint)
	{
		PosOffset = posOffset;
		Box = box;
		OrientConstraint = orientConstraint;
	}

	InteractionBasis::InteractionBasis(const std::optional<EulerAngles>& orientOffset, const BoundingOrientedBox& box, const OrientConstraintPair& orientConstraint)
	{
		OrientOffset = orientOffset;
		Box = box;
		OrientConstraint = orientConstraint;
	}

	InteractionBasis::InteractionBasis(const BoundingOrientedBox& box, const OrientConstraintPair& orientConstraint)
	{
		Box = box;
		OrientConstraint = orientConstraint;
	};

	Pose GetInteractionTargetPose(const ItemInfo& interactable, const InteractionBasis& basis)
	{
		auto pos = Geometry::TranslatePoint(interactable.Pose.Position, interactable.Pose.Orientation, basis.PosOffset);
		auto orient = basis.OrientOffset.has_value() ? (interactable.Pose.Orientation + *basis.OrientOffset) : interactable.Pose.Orientation;
		return Pose(pos, orient);
	}

	// Test whether an angle falls within a constraint range.
	static bool TestOrientConstraint(short delta, short min, short max)
	{
		// Treat the range as going from min to max in the positive direction (wrap-safe).
		// Unsigned 16-bit arithmetic handles wraparound naturally.
		auto span = (unsigned short)(max - min);
		auto offset = (unsigned short)(delta - min);
		return offset <= span;
	}

	bool TestInteraction(const ItemInfo& interactor, const ItemInfo& interactable, const InteractionBasis& basis, std::optional<BoundingOrientedBox> expansionBox)
	{
		DrawDebug(interactable, basis, expansionBox);

		// 1) Avoid overriding active offset blend.
		if (interactor.OffsetBlend.IsActive)
			return false;

		// 2) Test if interactor's orientation is within interaction constraint.
		auto deltaOrient = interactor.Pose.Orientation - interactable.Pose.Orientation;
		if (!TestOrientConstraint(deltaOrient.x, basis.OrientConstraint.first.x, basis.OrientConstraint.second.x) ||
			!TestOrientConstraint(deltaOrient.y, basis.OrientConstraint.first.y, basis.OrientConstraint.second.y) ||
			!TestOrientConstraint(deltaOrient.z, basis.OrientConstraint.first.z, basis.OrientConstraint.second.z))
		{
			return false;
		}

		// Calculate box-relative position.
		auto deltaPos = (interactor.Pose.Position - interactable.Pose.Position).ToVector3();
		auto invRotMatrix = interactable.Pose.Orientation.ToRotationMatrix().Invert();
		auto relPos = Vector3::Transform(deltaPos, invRotMatrix);

		// Calculate box min and max.
		auto box = expansionBox.has_value() ? Geometry::GetExpandedBoundingOrientedBox(basis.Box, *expansionBox) : basis.Box;
		auto max = box.Center + box.Extents;
		auto min = box.Center - box.Extents;

		// 3) Test if interactor is inside interaction box.
		if (relPos.x < min.x || relPos.x > max.x ||
			relPos.y < min.y || relPos.y > max.y ||
			relPos.z < min.z || relPos.z > max.z)
		{
			return false;
		}

		return true;
	}

	static void SetLatchInteraction(ItemInfo& interactor, ItemInfo& interactable, const InteractionBasis& basis, const InteractionRoutine& routine)
	{
		constexpr auto OFFSET_BLEND_ALPHA = 0.2f;

		// Calculate targets.
		auto targetPose = GetInteractionTargetPose(interactable, basis);

		// Calculate absolute offsets.
		auto absPosOffset = (targetPose.Position - interactor.Pose.Position).ToVector3();
		auto absOrientOffset = targetPose.Orientation - interactor.Pose.Orientation;

		// Set interactor parameters.
		interactor.Animation.Velocity = Vector3::Zero;
		interactor.OffsetBlend.SetSmooth(absPosOffset, absOrientOffset, OFFSET_BLEND_ALPHA);

		// Set player parameters.
		if (interactor.IsLara())
		{
			auto& player = GetLaraInfo(interactor);

			player.Control.TurnRate = 0;
			player.Control.HandStatus = HandStatus::Busy;
			player.Context.InteractedItem = interactable.Index;
		}

		// Call interaction routine.
		routine(interactor, interactable);
	}

	static void SetPlayerInteraction(ItemInfo& interactor, ItemInfo& interactable, const InteractionBasis& basis, const InteractionRoutine& routine)
	{
		// Set player parameters.
		if (interactor.IsLara())
		{
			auto& player = GetLaraInfo(interactor);

			// FAILSAFE. Smooth interactions resolve to walking on land or drifting underwater.
			bool isUnderwater = (player.Control.WaterStatus == WaterStatus::Underwater);
			bool isGrounded = (player.Control.WaterStatus == WaterStatus::Dry ||
				player.Control.WaterStatus == WaterStatus::Wade);

			if (!isUnderwater && !isGrounded)
			{
				SetLatchInteraction(interactor, interactable, basis, routine);
				TENLog("SetPlayerInteraction(): Player cannot smooth-interact from current water status. Setting latch interaction instead.", LogLevel::Warning);
				return;
			}

			player.Control.TurnRate = 0;
			player.Control.HandStatus = HandStatus::Busy;
			player.Context.InteractedItem = interactable.Index;
			player.Context.Interaction.IsComplete = false;
			player.Context.Interaction.TimeActive = 1;
			player.Context.Interaction.Basis = basis;
			player.Context.Interaction.Routine = routine;
			return;
		}

		// FAILSAFE.
		SetLatchInteraction(interactor, interactable, basis, routine);
		TENLog("SetPlayerInteraction(): Non-player passed as interactor. Setting latch interaction instead.", LogLevel::Warning);
	}

	void SetInteraction(ItemInfo& interactor, ItemInfo& interactable, const InteractionBasis& basis, const InteractionRoutine& routine, InteractionType type, const Vector3i& extraPosOffset, const EulerAngles& extraOrientOffset)
	{
		constexpr auto SMOOTH_DIST_MIN = BLOCK(0.05f);

		// Calculate relative offsets.
		auto relPosOffset = basis.PosOffset + extraPosOffset;

		std::optional<EulerAngles> relOrientOffset = basis.OrientOffset;
		if (extraOrientOffset != EulerAngles::Identity)
			relOrientOffset = relOrientOffset.value_or(EulerAngles::Identity) + extraOrientOffset;

		// Resolve interaction basis with relative offsets applied.
		auto resolvedBasis = basis;
		resolvedBasis.PosOffset = relPosOffset;
		resolvedBasis.OrientOffset = relOrientOffset;

		switch (type)
		{
		default:
		case InteractionType::Latch:
			SetLatchInteraction(interactor, interactable, resolvedBasis, routine);
			break;

		case InteractionType::Smooth:
		{
			auto targetPos = Geometry::TranslatePoint(interactable.Pose.Position, interactable.Pose.Orientation, resolvedBasis.PosOffset);
			float dist = Vector3i::Distance(interactor.Pose.Position, targetPos);
			if (dist > SMOOTH_DIST_MIN)
			{
				SetPlayerInteraction(interactor, interactable, resolvedBasis, routine);
			}
			else
			{
				SetLatchInteraction(interactor, interactable, resolvedBasis, routine);
			}

			break;
		}
		}
	}

	void DrawDebug(const ItemInfo& interactable, const InteractionBasis& basis, std::optional<BoundingOrientedBox> expansionBox)
	{
		constexpr auto INTERACT_BOX_COLOR = Color(0.0f, 1.0f, 1.0f, 1.0f);

		if (g_Renderer.GetDebugPage() != RendererDebugPage::CollisionStats)
			return;

		// Resolve interaction box in interactable space.
		auto box = expansionBox.has_value() ? Geometry::GetExpandedBoundingOrientedBox(basis.Box, *expansionBox) : basis.Box;

		// Move it into world space
		auto rotMatrix = interactable.Pose.Orientation.ToRotationMatrix();
		auto center = interactable.Pose.Position.ToVector3() + Vector3::Transform(box.Center, rotMatrix);
		auto interactBox = BoundingOrientedBox(center, box.Extents, interactable.Pose.Orientation.ToQuaternion());

		DrawDebugBox(interactBox, INTERACT_BOX_COLOR);
	}
}
