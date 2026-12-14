#pragma once

#include "Renderer/RHI/ShaderCache.h"

namespace TEN::Renderer
{
    // Compiles the stale shaders of the job on worker threads while a small window shows the progress. Blocks the
    // calling thread, which must own the windows, until every shader is compiled. Returns false when any failed.
    bool CompileShadersWithProgressWindow(RHI::ShaderCacheJob& job);
}
