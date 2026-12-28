#pragma once
#include "../Application/core.h"

using Screen = std::array<BYTE, 32768 * 4>;
struct GraphicsState
{
    int skipped = 0;
    Bytes indexed, presented;
    int viewportW = 0, viewportH = 0, viewX = 0, viewY = 0, mode = 0;
    bool pendingDisplay = false, paletteOnly = false;
    std::array<int, 256> overrides;
    // The display origin belongs to the graphics controller. A page change
    // selects different memory without changing the active scroll address.
    int displayStart = 0, displaySpan = 32000;
    bool doubleScan = false;
    int width = 640, height = 400;
    std::vector<int> origins;
    std::vector<std::vector<DWORD>> nakColors;
    std::array<DWORD, 256> activeColors{};
    Screen pages[2]{};
    int write = 0, show = 0, pal = 0;
};
