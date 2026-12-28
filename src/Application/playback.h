#pragma once
#include "../Archive/archive.h"
#include "../Scenario/movie.h"
#include <memory>
#include <chrono>

extern std::vector<Entry> items;
extern std::unique_ptr<Movie> current;
extern std::vector<DWORD> pixels;
extern std::size_t selected;
extern bool paused, autoLoop;
using PlaybackClock = std::chrono::steady_clock;
extern PlaybackClock::time_point lastTick;
extern double fractionalTicks;
extern Path folder;
void load(HWND, std::size_t);
void openPath(HWND, const Path &);
void openFile(HWND);
