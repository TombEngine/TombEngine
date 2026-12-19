#include "framework.h"
#include "Renderer/UI/ShaderCompileWindow.h"

// The window draws with the 2D renderer of SDL and its built-in debug font, so it needs no shader of its own.

namespace TEN::Renderer
{
    constexpr auto WINDOW_WIDTH  = 480;
    constexpr auto WINDOW_HEIGHT = 112;
    constexpr auto WINDOW_SCALE  = 2.0f;
    constexpr auto REDRAW_DELAY  = std::chrono::milliseconds(33);

    static void DrawProgress(SDL_Renderer& renderer, int completed, int total)
    {
        constexpr auto MARGIN     = 8.0f;
        constexpr auto BAR_TOP    = 30.0f;
        constexpr auto BAR_HEIGHT = 10.0f;

        float width = WINDOW_WIDTH / WINDOW_SCALE;
        float progress = (total > 0) ? std::clamp((float)completed / (float)total, 0.0f, 1.0f) : 1.0f;

        SDL_SetRenderDrawColor(&renderer, 24, 24, 24, 255);
        SDL_RenderClear(&renderer);

        SDL_SetRenderDrawColor(&renderer, 220, 220, 220, 255);
        SDL_RenderDebugText(&renderer, MARGIN, MARGIN, "Compiling shaders...");
        SDL_RenderDebugText(&renderer, MARGIN, MARGIN + 10.0f, fmt::format("{} / {}", completed, total).c_str());

        auto frame = SDL_FRect{ MARGIN, BAR_TOP, width - MARGIN * 2.0f, BAR_HEIGHT };
        SDL_RenderRect(&renderer, &frame);

        SDL_SetRenderDrawColor(&renderer, 200, 150, 60, 255);
        auto bar = SDL_FRect{ frame.x + 2.0f, frame.y + 2.0f, (frame.w - 4.0f) * progress, frame.h - 4.0f };
        SDL_RenderFillRect(&renderer, &bar);

        SDL_RenderPresent(&renderer);
    }

    bool CompileShadersWithProgressWindow(RHI::ShaderCacheJob& job)
    {
        int threadCount = std::max(1, (int)std::thread::hardware_concurrency());
        auto task = std::async(std::launch::async, [&job, threadCount]() { return RHI::CompileStaleShaders(job, threadCount); });

        // Without a window or renderer the compilation still runs, only unseen.
        auto* window = SDL_CreateWindow("Tomb Engine", WINDOW_WIDTH, WINDOW_HEIGHT, 0);
        auto* renderer = (window != nullptr) ? SDL_CreateRenderer(window, nullptr) : nullptr;
        if (renderer != nullptr)
            SDL_SetRenderScale(renderer, WINDOW_SCALE, WINDOW_SCALE);

        // Events are only pumped, so the system sees a responsive window; the game loop handles the queue later.
        while (task.wait_for(REDRAW_DELAY) != std::future_status::ready)
        {
            SDL_PumpEvents();
            if (renderer != nullptr)
                DrawProgress(*renderer, job.Completed, (int)job.Variants.size());
        }

        if (renderer != nullptr)
            SDL_DestroyRenderer(renderer);

        if (window != nullptr)
            SDL_DestroyWindow(window);

        return task.get();
    }
}
