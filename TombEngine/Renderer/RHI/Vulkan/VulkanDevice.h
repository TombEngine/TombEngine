#pragma once

#include "Renderer/RHI/RHIDevice.h"

namespace TEN::Renderer::RHI::Vulkan
{
    unsigned int WindowFlags();
    std::unique_ptr<IDevice> CreateDevice(SDL_Window* window, bool debug, bool lowPower);
}
