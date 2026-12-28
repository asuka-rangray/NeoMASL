#pragma once
#include "../Application/core.h"

struct MmsState
{
    std::array<std::array<DWORD, 256>, 2> colorBanks{};
    int gain = 256, blend = 0, lastParameter = 0;
    bool skipLate = false;
    uint64_t delayedMs = 0;
    uint64_t paletteUpdates = 0;
    struct Window
    {
        int x = 0, y = 0, w = 0, h = 0, srcX = 0, srcY = 0;
    };
    std::array<Window, 8> windows{};
    Bytes composed;
    std::array<DWORD, 256> shownColors{};
    int destWidth = 0, destHeight = 0;
    uint64_t presentations = 0;

    uint64_t nowMs = 0, originMs = 0, autoSinceMs = UINT64_MAX;
    bool timedMms = false;
    int entryTick = 0;
    static constexpr uint64_t clockUnits = 100000;
};
