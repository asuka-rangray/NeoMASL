#pragma once
#include "core.h"

enum class PlaybackEvent
{
    Due,
    Message,
    Retry,
    Quit
};

PlaybackEvent takePlaybackMessage(MSG &);
PlaybackEvent nextPlaybackEvent(HANDLE, MSG &);
