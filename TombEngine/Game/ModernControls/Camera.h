#pragma once

#include "Math/Math.h"

struct ItemInfo;

namespace TEN::Input::ModernControls
{
	void ResetCameraOrient(const ItemInfo& item);
	void UpdatePlayerRefCameraOrient(ItemInfo& item);
	bool GetViewFrameTurn(TEN::Math::Vector2i& turn);
	void UpdateCameraOrient();
	void OrbitCamera(ItemInfo& item);
	bool IsOrbitCameraEnabled();
}