#pragma once

#include "Game/control/control.h"

// This might not be the exact amount of time that has passed, but giving it a
// value of 1/30 keeps it in lock-step with the rest of the game logic,
// which assumes 30 iterations per second.
constexpr auto FPS		  = 30;
constexpr auto DELTA_TIME = 1.0f / FPS;

class HighFramerateSynchronizer
{
private:
	double _controlDelay = 0.0;
	double _frameTime    = 0.0;
	bool   _locked       = false;
	unsigned int _stepCount = 0; // Logic ticks since startup.

	unsigned long long _lastCounter    = 0;
	unsigned long long _currentCounter = 0;
	unsigned long long _frequency      = 0; 

public:
	void Init();
	void Sync();
	void Step();
	bool Synced();
	bool Locked();
	float GetInterpolationFactor();
	unsigned int GetStepCount() const;
};

int	 TimeSync();
bool TimeInit();
bool TimeReset();

bool TestGlobalTimeInterval(unsigned int intervalGameFrames, unsigned int offsetGameFrames = 0);

unsigned int SecToGameFrames(float sec);
float		 GameFramesToSec(unsigned int gameFrames);

// Timing of the rendered frames. Each frame sets its interpolation factor when it starts drawing, the renderer records
// each present, and game code reads both from here: the factor to blend HUD elements and the frame rate to advance once
// per rendered frame.
class FrameClock
{
private:
	float								  _interpolationFactor = 0.0f;
	unsigned int						  _frameIndex		   = 0;	   // Incremented when a frame sets its interpolation factor.
	float								  _frameRate		   = 0.0f; // Presented frames per second, smoothed.
	float								  _frameTime		   = 0.0f; // Milliseconds between the last two presents.
	std::chrono::steady_clock::time_point _lastPresentTime	   = {};

public:
	void  SetInterpolationFactor(float factor);
	float GetInterpolationFactor(bool forceRawValue = false) const;
	unsigned int GetFrameIndex() const;

	void  RecordPresent();
	float GetFrameTime() const;
	float GetFrameRate() const;
	float GetFramerateMultiplier() const;
	int	  GetScreenRefreshRate() const;
};

extern HighFramerateSynchronizer g_Synchronizer;
extern FrameClock				g_FrameClock;

// Benchmark pixel comparison: one logic tick per rendered frame and no interpolation between ticks.
extern bool g_IsFixedStep;
