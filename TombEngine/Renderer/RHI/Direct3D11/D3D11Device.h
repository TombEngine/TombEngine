#pragma once

#include "Renderer/RHI/RHIDevice.h"

namespace TEN::Renderer::RHI::Direct3D11
{
    // Creates a Direct3D 11 device implementing the RHI on top of the immediate context.
    // Returns nullptr on failure or on platforms without Direct3D 11.
    std::unique_ptr<IDevice> CreateD3D11Device(SDL_Window* window, bool debugMode, bool preferLowPower);
}
