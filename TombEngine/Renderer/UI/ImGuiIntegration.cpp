#include "framework.h"
#include "Renderer/UI/ImGuiIntegration.h"

#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>
#include <mutex>

// ImGui bridge: SDL3 handles input and the window, and the scene renderer draws the draw data through the RHI, so
// ImGui has no rendering backend of its own.

namespace TEN::Renderer
{
	static bool              s_Initialized    = false;
	static std::atomic<bool> s_OverlayVisible = false;
	static float             s_UiScale        = 0.0f;
	static int               s_FontGeneration = 0;
	static ImGuiStyle        s_BaseStyle      = {};

	// SDL events arrive on the window thread, while ImGui runs on the game thread: events are queued here and fed
	// to ImGui by ImGuiNewFrame, and the capture flags of the last frame are published for the window thread.
	struct QueuedEvent
	{
		SDL_Event   Event = {};
		std::string Text  = {}; // Copy of the text of text input events, which SDL frees after the poll.
	};

	constexpr auto EVENT_QUEUE_SIZE_MAX = 1024;

	static std::mutex               s_EventMutex          = {};
	static std::vector<QueuedEvent> s_EventQueue          = {};
	static std::vector<QueuedEvent> s_EventBatch          = {};
	static std::atomic<bool>        s_WantCaptureMouse    = false;
	static std::atomic<bool>        s_WantCaptureKeyboard = false;

	// Replays the queued events on the game thread. While the overlay is hidden they are dropped, so the ImGui input
	// queue does not grow without frames.
	static void FlushEventQueue(bool isOverlayVisible)
	{
		{
			auto lock = std::lock_guard<std::mutex>(s_EventMutex);
			s_EventBatch.swap(s_EventQueue);
			s_EventQueue.clear();
		}

		if (isOverlayVisible)
		{
			for (auto& queued : s_EventBatch)
			{
				if (queued.Event.type == SDL_EVENT_TEXT_INPUT)
					queued.Event.text.text = queued.Text.c_str();

				ImGui_ImplSDL3_ProcessEvent(&queued.Event);
			}
		}

		s_EventBatch.clear();
	}

	// The font is rebuilt at the size of the scale, in steps of 0.5 from 1080 lines up, so text stays readable at high
	// resolutions; the renderer uploads the font atlas again when the generation changes.
	static void UpdateUiScale(float displayHeight)
	{
		constexpr auto REFERENCE_HEIGHT = 1080.0f;
		constexpr auto FONT_SIZE        = 13.0f;

		float scale = std::max(1.0f, std::round(displayHeight / REFERENCE_HEIGHT * 2.0f) / 2.0f);
		if (scale == s_UiScale)
			return;

		s_UiScale = scale;

		auto& io = ImGui::GetIO();
		io.Fonts->Clear();
		auto config = ImFontConfig{};
		config.SizePixels = FONT_SIZE * scale;
		io.Fonts->AddFontDefault(&config);
		io.Fonts->Build();

		auto& style = ImGui::GetStyle();
		style = s_BaseStyle;
		style.ScaleAllSizes(scale);
		s_FontGeneration++;
	}

	void ImGuiInit(SDL_Window* window)
	{
		if (s_Initialized)
			return;

		if (window == nullptr)
		{
			TENLog("ImGui init skipped: missing SDL window.", LogLevel::Warning);
			return;
		}

		IMGUI_CHECKVERSION();
		ImGui::CreateContext();

		auto& io = ImGui::GetIO();
		io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
		io.IniFilename = nullptr; // No imgui.ini persistence.

		// The scene renderer draws each command with its vertex offset and builds the font texture from the atlas.
		io.BackendRendererName = "TombEngine RHI";
		io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
		io.Fonts->Build();

		ImGui::StyleColorsDark();
		auto& style = ImGui::GetStyle();
		style.WindowRounding = 4.0f;
		style.FrameRounding  = 2.0f;
		style.GrabRounding   = 2.0f;
		style.ScrollbarSize  = 14.0f;
		style.Alpha          = 1.0f;
		s_BaseStyle = style;

		if (!ImGui_ImplSDL3_InitForOther(window))
		{
			TENLog("ImGui_ImplSDL3_InitForOther failed.", LogLevel::Error);
			ImGui::DestroyContext();
			return;
		}

		s_Initialized = true;
	}

	void ImGuiShutdown()
	{
		if (!s_Initialized)
			return;

		ImGui_ImplSDL3_Shutdown();
		ImGui::GetIO().BackendRendererName = nullptr;
		ImGui::DestroyContext();
		s_Initialized = false;
	}

	void ImGuiNewFrame()
	{
		if (!s_Initialized)
			return;

		bool isOverlayVisible = s_OverlayVisible;
		FlushEventQueue(isOverlayVisible);
		if (!isOverlayVisible)
		{
			s_WantCaptureMouse = false;
			s_WantCaptureKeyboard = false;
			return;
		}

		ImGui_ImplSDL3_NewFrame();
		UpdateUiScale(ImGui::GetIO().DisplaySize.y);
		ImGui::NewFrame();

		const auto& io = ImGui::GetIO();
		s_WantCaptureMouse = io.WantCaptureMouse;
		s_WantCaptureKeyboard = io.WantCaptureKeyboard;
	}

	void ImGuiRenderFrame()
	{
		if (!s_Initialized || !s_OverlayVisible)
			return;

		ImGui::Render();
	}

	bool ImGuiProcessEvent(const SDL_Event& event)
	{
		if (!s_Initialized)
			return false;

		// Called on the window thread: the event is queued for the game thread, which owns the ImGui context.
		{
			auto lock = std::lock_guard<std::mutex>(s_EventMutex);
			if (s_EventQueue.size() < EVENT_QUEUE_SIZE_MAX)
			{
				auto queued = QueuedEvent{ event, {} };
				if (event.type == SDL_EVENT_TEXT_INPUT && event.text.text != nullptr)
					queued.Text = event.text.text;

				s_EventQueue.push_back(std::move(queued));
			}
		}

		// Only consume the event when the overlay has focus, otherwise gameplay keeps receiving it. The capture flags
		// come from the last ImGui frame.
		if (!s_OverlayVisible)
			return false;

		switch (event.type)
		{
		case SDL_EVENT_MOUSE_MOTION:
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_UP:
		case SDL_EVENT_MOUSE_WHEEL:
			return s_WantCaptureMouse;

		case SDL_EVENT_KEY_DOWN:
		case SDL_EVENT_KEY_UP:
		case SDL_EVENT_TEXT_INPUT:
			return s_WantCaptureKeyboard;

		default:
			return false;
		}
	}

	void ImGuiSetOverlayVisible(bool isVisible) { s_OverlayVisible = isVisible; }
	bool ImGuiIsOverlayVisible() { return s_OverlayVisible; }
	float ImGuiGetUiScale() { return std::max(s_UiScale, 1.0f); }
	int ImGuiGetFontGeneration() { return s_FontGeneration; }

	const ImDrawData* ImGuiGetDrawData()
	{
		if (!s_Initialized || !s_OverlayVisible)
			return nullptr;

		const auto* drawData = ImGui::GetDrawData();
		return (drawData != nullptr && drawData->Valid) ? drawData : nullptr;
	}
}
