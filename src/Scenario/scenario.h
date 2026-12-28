#pragma once
#include "../Application/core.h"

struct ScenarioState
{
    std::vector<std::pair<std::size_t, std::size_t>> calls;
    bool clearTimer = false, spaceDown = false, backDown = false, returnDown = false;
    int tone = 100;
    int paletteRegister = 0;
    bool color256 = false, anyKey = false, waitingKey = false, audioEnabled = false;
    bool waitingAudio = false;
    int pcmStarts = 0;
    bool frameYield = false, autoLoop = false, replaySpace = false;
    int keyWaitTicks = 0;
    uint64_t syncSequence = 0;
    int elapsedAudioTicks = 0;
    DWORD lastPosition = 0;
    uint32_t randomState = 0x3417;
    RECT clip{0, 0, 639, 399};
    bool pollingReplay = false;
    uint64_t jumpWaitStart = 0;
    int pendingJumpKey = 0;
    bool drawLimitLastStep = false, deferredPage = false;
    // Some MSL programs use @@n for a table of up to 4000 cells.
    std::array<int, 4096> vars{};
    std::array<bool, 256> heldKeys{};
    uint64_t stepNumber = 0, keyReads = 0, clockReads = 0, audioReads = 0;
    std::string lastKeySet;
    struct Loop
    {
        std::size_t start;
        int remaining;
        bool conditional = false, timed = false;
        uint64_t pass = 0, firstKeyRead = 0;
        bool keyboard = false;
        uint64_t firstClockRead = 0;
        int drawsAtStart = 0, cuesAtStart = 0;
        std::size_t opening = std::string::npos;
    };
    std::vector<Loop> loops;
};
