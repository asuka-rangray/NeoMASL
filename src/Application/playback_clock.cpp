#include "playback_clock.h"
#include "../Scenario/play_options.h"
#include "playback.h"
#include "../Window/player_menu.h"

using namespace std;

PlaybackEvent takePlaybackMessage(MSG &msg)
{
    // A QS_ALLINPUT wakeup can be a sent message or a system event. In this
    // case GetMessage blocks past our deadline until a fallback WM_TIMER.
    if (!PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        return PlaybackEvent::Retry;
    return msg.message == WM_QUIT ? PlaybackEvent::Quit : PlaybackEvent::Message;
}

PlaybackEvent nextPlaybackEvent(HANDLE deadline, MSG &msg)
{
    if (deadline && current && !current->intro && !paused && !ui::inactive && !current->finished && current->hz > 0)
    {
        double elapsed = chrono::duration<double>(PlaybackClock::now() - lastTick).count();
        LARGE_INTEGER due{};
        double delay =
            current->mms ? (current->nextMmsDelay() - fractionalTicks) / 1000.0 : (1 - fractionalTicks) / current->hz;
        delay *= 100.0 / prefs.speed;
        due.QuadPart = -max<LONGLONG>(1, LONGLONG((delay - elapsed) * 10000000));
        if (SetWaitableTimer(deadline, &due, 0, nullptr, nullptr, FALSE))
        {
            DWORD event = MsgWaitForMultipleObjectsEx(1, &deadline, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (event == WAIT_OBJECT_0)
                return PlaybackEvent::Due;
            if (event == WAIT_OBJECT_0 + 1)
                return takePlaybackMessage(msg);
        }
    }
    // Idle or paused, unsupported high resolution timer, or wait failed.
    return GetMessageW(&msg, nullptr, 0, 0) > 0 ? PlaybackEvent::Message : PlaybackEvent::Quit;
}
