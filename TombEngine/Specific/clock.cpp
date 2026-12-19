#include "framework.h"
#include "Specific/clock.h"

#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Specific/configuration.h"
#include "Specific/EngineMain.h"

constexpr auto CONTROL_FRAME_TIME = 1000.0f / 30.0f;
constexpr auto DEBUG_SKIP_FRAME_TIME = 10 * CONTROL_FRAME_TIME;

// Globals
double LdFreq = 0.0;
double LdSync = 0.0;

HighFramerateSynchronizer g_Synchronizer;
FrameClock g_FrameClock;
bool g_IsFixedStep = false;

void HighFramerateSynchronizer::Init()
{
	_controlDelay = 0.0;
	_frameTime = 0.0;
	_locked = false;

	_frequency = SDL_GetPerformanceFrequency();
	_lastCounter = SDL_GetPerformanceCounter();
	_currentCounter = _lastCounter;
}

void HighFramerateSynchronizer::Sync()
{
	WaitIfGamePaused();

	if (ResetClock)
	{
		ResetClock = false;
		_lastCounter = SDL_GetPerformanceCounter();
		_currentCounter = _lastCounter;
		_controlDelay = 0.0;
		_frameTime = 0.0;
	}
	else
	{
		_currentCounter = SDL_GetPerformanceCounter();
		auto diff = _currentCounter - _lastCounter;
		_lastCounter = _currentCounter;

		_frameTime = (double)diff * 1000.0 / (double)_frequency;

		if (g_IsFixedStep)
			_frameTime = CONTROL_FRAME_TIME;

		_controlDelay += _frameTime;
	}

	_locked = true;
}

bool HighFramerateSynchronizer::Locked()
{
	return _locked;
}

bool HighFramerateSynchronizer::Synced()
{
#if _DEBUG
	if (_controlDelay >= DEBUG_SKIP_FRAME_TIME)
	{
		TENLog("Game loop is running too slow.", LogLevel::Warning);
		ResetClock = true;
		return false;
	}
#endif

	if (_controlDelay > CONTROL_FRAME_TIME &&
		_controlDelay <= CONTROL_FRAME_TIME * 2.0)
	{
		_locked = false;
	}

	return (_controlDelay >= CONTROL_FRAME_TIME);
}

void HighFramerateSynchronizer::Step()
{
	_controlDelay -= CONTROL_FRAME_TIME;
	_stepCount++;
}

unsigned int HighFramerateSynchronizer::GetStepCount() const
{
	return _stepCount;
}

float HighFramerateSynchronizer::GetInterpolationFactor()
{
	return std::min((float)(_controlDelay / CONTROL_FRAME_TIME), 1.0f);
}

int TimeSync()
{
	auto counter = SDL_GetPerformanceCounter();
	double dCounter = (double)counter / LdFreq;

	int gameFrames = (int)dCounter - (int)LdSync;
	LdSync = dCounter;

	return gameFrames;
}

bool TimeReset()
{
	auto counter = SDL_GetPerformanceCounter();
	LdSync = (double)counter / LdFreq;
	return true;
}

bool TimeInit()
{
	auto freq = SDL_GetPerformanceFrequency();
	if (!freq)
		return false;

	LdFreq = (double)freq / (double)(FPS * 2);
	TimeReset();
	return true;
}


bool TestGlobalTimeInterval(unsigned int intervalGameFrames, unsigned int offsetGameFrames)
{
	if (offsetGameFrames >= intervalGameFrames)
	{
		TENLog("TestGlobalTimeInterval(): interval must be greater than offset.", LogLevel::Warning);
		return false;
	}

	return ((GlobalCounter % intervalGameFrames) == offsetGameFrames);
}

unsigned int SecToGameFrames(float sec)
{
	return ((unsigned int)round(sec * (float)FPS));
}

float GameFramesToSec(unsigned int gameFrames)
{
	return ((float)gameFrames / (float)FPS);
}

// Interpolation between the previous and current game frame; zero while the game is frozen unless forced.
void FrameClock::SetInterpolationFactor(float factor)
{
	_interpolationFactor = factor;
	_frameIndex++;
}

float FrameClock::GetInterpolationFactor(bool forceRawValue) const
{
	return (forceRawValue || g_GameFlow->CurrentFreezeMode == FreezeMode::None) ? _interpolationFactor : 0.0f;
}

unsigned int FrameClock::GetFrameIndex() const
{
	return _frameIndex;
}

// Smoothed rate of presented frames, measured between consecutive presents. Intervals are clamped so a stall or a
// duplicate present does not skew the average.
void FrameClock::RecordPresent()
{
	constexpr auto SMOOTHING	= 0.1f;
	constexpr auto INTERVAL_MIN = 1.0f / 1000.0f;
	constexpr auto INTERVAL_MAX = 0.25f;

	auto now = std::chrono::steady_clock::now();
	if (_lastPresentTime.time_since_epoch().count() != 0)
	{
		float rawInterval = std::chrono::duration<float>(now - _lastPresentTime).count();
		_frameTime = rawInterval * 1000.0f;

		float interval = std::clamp(rawInterval, INTERVAL_MIN, INTERVAL_MAX);
		_frameRate = (_frameRate <= 0.0f) ? (1.0f / interval) : Lerp(_frameRate, 1.0f / interval, SMOOTHING);
	}

	_lastPresentTime = now;
}

// Time between the last two presented frames of any kind, gameplay or menu, so a pause does not count as one frame.
float FrameClock::GetFrameTime() const
{
	return _frameTime;
}

// Measured rate of presented frames, which differs from the display refresh rate when the frames take longer than a
// refresh, or when the renderer presents without waiting for vertical sync.
float FrameClock::GetFrameRate() const
{
	if (!g_Configuration.EnableHighFramerate || _frameRate <= 0.0f)
		return (float)FPS;

	return std::clamp(_frameRate, (float)FPS, (float)GetScreenRefreshRate());
}

// Rendered frames per game frame. Code advancing once per rendered frame divides its game frame step by it.
float FrameClock::GetFramerateMultiplier() const
{
	return (GetFrameRate() / (float)FPS);
}

// Game logic runs at 30 frames per second; with high framerate, frames follow the display refresh rate.
int FrameClock::GetScreenRefreshRate() const
{
	constexpr auto REFRESH_RATE_DEFAULT = 60;

	if (!g_Configuration.EnableHighFramerate)
		return FPS;

	const auto* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_Platform->GetSDL3Window()));
	return ((mode != nullptr && mode->refresh_rate > 0.0f) ? (int)std::round(mode->refresh_rate) : REFRESH_RATE_DEFAULT);
}
