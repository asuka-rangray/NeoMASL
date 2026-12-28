#pragma once
#include "../Media/media.h"

#include <mmsystem.h>
DWORD playbackRate(DWORD rate);
struct Sound
{
    HWAVEOUT dev{};
    WAVEHDR hdr{}, repeatHeader{};
    Bytes samples;
    DWORD openedRate = 0;
    // A single, immutable movie can be staged before its clock starts.
    // Clear the identity when queued, stopped, or replaced.
    const Bytes *stagedMovie = nullptr;
    std::size_t stagedPos = 0, stagedEnd = 0;
    void resetBuffer();
    void stop();
    ~Sound();
    void decode(const Bytes &b, SoundClip clip);
    void open(DWORD rate);
    bool prepare(const Bytes &b, SoundClip clip, DWORD rate);
    void play(const Bytes &b, SoundClip clip, DWORD rate, bool loop = false);
};
// Each voice owns its WAVEHDR and PCM storage until the shared Windows mixer finishes.
struct VoiceBank
{
    struct Voice : Sound
    {
        int id = -1, channel = -1;
        uint64_t sequence = 0, startStep = 0, cursorBase = 0;
        double startHz = 0;
        bool playing() const;
        bool looping() const
        {
            return (hdr.dwFlags & WHDR_BEGINLOOP) != 0;
        }
        bool nominalEnd(uint64_t step, double hz) const;
        bool playingMsl(uint64_t step, double hz) const;
        bool playingMms() const;
    };
    std::array<Voice, 8> voices;
    uint64_t sequence = 0;
    Voice &select(int id, int channel, DWORD targetRate, uint64_t step = 0, double hz = 0);
    // Timed drawing loops can request a short effect every other frame.
    // Once its sample duration has elapsed, a delayed driver completion
    // must not lose the next cue. Keep the original buffer intact and
    // enqueue the same immutable samples behind it. Never build a backlog.
    bool queueRepeat(Voice &v, uint64_t step, double hz, int rate);
    Voice &play(const Bytes &b, SoundClip clip, int rate, int id, int channel, uint64_t step = 0, double hz = 0,
                bool loop = false);
    bool busy(int id) const;
    void stop(int id = 255);
    void pause(bool value);
};

extern VoiceBank sound;
