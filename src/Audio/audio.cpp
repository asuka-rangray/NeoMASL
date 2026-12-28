#include "audio.h"
#include "player_volume.h"
#include "../Scenario/play_options.h"
#include <tuple>

using namespace std;

#pragma comment(lib, "winmm.lib")
VoiceBank sound;
// Some early PKN records store the abbreviated rate instead of Hz. These
// codes occur alongside explicit rate commands in the corpus. An explicit
// script rate always has precedence over the header.
DWORD playbackRate(DWORD rate)
{
    switch (rate)
    {
    case 5:
        return 5200;
    case 15:
        return 15600;
    case 16:
        return 16540;
    case 22:
        return 22050;
    default:
        return rate >= 4000 && rate <= 48000 ? rate : 16540;
    }
}
void Sound::resetBuffer()
{
    stagedMovie = nullptr;
    if (dev && ((hdr.dwFlags | repeatHeader.dwFlags) & WHDR_PREPARED))
    {
        waveOutReset(dev);
        for (auto *buffer : {&hdr, &repeatHeader})
            if (buffer->dwFlags & WHDR_PREPARED)
                waveOutUnprepareHeader(dev, buffer, sizeof *buffer);
    }
    hdr = {};
    repeatHeader = {};
}

void Sound::stop()
{
    if (dev)
    {
        resetBuffer();
        waveOutClose(dev);
        dev = nullptr;
        openedRate = 0;
    }
}

Sound::~Sound()
{
    stop();
}

void Sound::decode(const Bytes &b, SoundClip clip)
{
    resetBuffer();
    auto size = clip.packedBytes(b);
    media::unpack(span<const BYTE>(b).subspan(clip.pos + 22, size), b[clip.pos - 1], samples);
}

void Sound::open(DWORD rate)
{
    rate = playbackRate(rate);
    if (dev && openedRate == rate)
        return;
    stop();
    DWORD physical = MulDiv(rate, prefs.speed, 100);
    WAVEFORMATEX fmt{WAVE_FORMAT_PCM, 1, physical, physical, 1, 8, 0};
    if (waveOutOpen(&dev, WAVE_MAPPER, &fmt, 0, 0, 0) != MMSYSERR_NOERROR)
    {
        dev = nullptr;
        return;
    }
    openedRate = rate;
    if (manageVolume)
        sessionPending = updateVolume() ? 0 : 5;
}

bool Sound::prepare(const Bytes &b, SoundClip clip, DWORD rate)
{
    decode(b, clip);
    const size_t pos = clip.pos;
    open(rate ? rate : word(b, pos + 16));
    if (samples.empty() || !dev)
        return false;
    hdr = {reinterpret_cast<LPSTR>(samples.data()), DWORD(samples.size())};
    if (waveOutPrepareHeader(dev, &hdr, sizeof hdr) != MMSYSERR_NOERROR)
        return false;
    stagedMovie = &b;
    stagedPos = pos;
    stagedEnd = clip.end;
    return true;
}

void Sound::play(const Bytes &b, SoundClip clip, DWORD rate, bool loop)
{
    const size_t pos = clip.pos;
    const DWORD hz = playbackRate(rate ? rate : word(b, pos + 16));
    if ((stagedMovie != &b || stagedPos != pos || stagedEnd != clip.end || openedRate != hz) && !prepare(b, clip, hz))
        return;
    stagedMovie = nullptr;
    if (loop)
    {
        // A single driver loop has no timer-sized gap between iterations.
        hdr.dwLoops = MAXDWORD;
        hdr.dwFlags |= WHDR_BEGINLOOP | WHDR_ENDLOOP;
    }
    waveOutWrite(dev, &hdr, sizeof hdr);
}
bool VoiceBank::Voice::playing() const
{
    return dev && ((hdr.dwFlags | repeatHeader.dwFlags) & WHDR_INQUEUE);
}

bool VoiceBank::Voice::nominalEnd(uint64_t step, double hz) const
{
    return !looping() && startStep && step > startStep && hz > 0 && hz == startHz && openedRate && !samples.empty() &&
           double(step - startStep) * openedRate >= samples.size() * hz;
}

bool VoiceBank::Voice::playingMsl(uint64_t step, double hz) const
{
    if (!playing())
        return false;
    if (!nominalEnd(step, hz))
        return true;
    // A driver can still have the last fragment in flight when
    // the scenario reaches the first tick past the sample duration.
    // Only release the wait if the cursor agrees within one tick
    // (at most 20 ms). Leave the queued audio entirely intact.
    MMTIME pos{};
    pos.wType = TIME_SAMPLES;
    if (waveOutGetPosition(dev, &pos, sizeof pos) != MMSYSERR_NOERROR || pos.wType != TIME_SAMPLES ||
        pos.u.sample <= cursorBase)
        return playing();
    uint64_t end = cursorBase + samples.size();
    auto tolerance = uint64_t(openedRate / max(50.0, hz));
    return uint64_t(pos.u.sample) + tolerance < end;
}

bool VoiceBank::Voice::playingMms() const
{
    const bool active = playing();
    if (!active || looping())
        return active;
    MMTIME marker{};
    marker.wType = TIME_BYTES;
    auto status = waveOutGetPosition(dev, &marker, sizeof marker);
    if (status || marker.wType != TIME_BYTES)
        return playing();
    return marker.u.cb < hdr.dwBufferLength;
}
VoiceBank::Voice &VoiceBank::select(int id, int channel, DWORD targetRate, uint64_t step, double hz)
{
    Voice *choice = nullptr;
    tuple<bool, bool, uint64_t> best{};
    for (auto &v : voices)
    {
        const bool active = v.playing();
        if (active && (channel >= 0 ? v.channel == channel : (v.channel < 0 && v.id == id)) && v.playingMsl(step, hz))
            return v;
        // Reuse a matching idle device even when an older cold slot exists.
        // Opening a device on the cue can stall both audio and painting.
        // When all slots are playing, steal the oldest as before.
        const bool cold = !active && (!v.dev || v.openedRate != targetRate);
        const auto rank = tuple{active, cold, v.sequence};
        if (!choice || rank < best)
        {
            best = rank;
            choice = &v;
        }
    }
    return *choice;
}

bool VoiceBank::queueRepeat(Voice &v, uint64_t step, double hz, int rate)
{
    if (!v.playing() || !v.nominalEnd(step, hz) || (rate && v.openedRate != DWORD(rate)) ||
        v.samples.size() >= 3ull * v.openedRate)
        return false;
    auto &buffer = v.hdr.dwFlags & WHDR_INQUEUE ? v.repeatHeader : v.hdr;
    if (buffer.dwFlags & WHDR_INQUEUE)
        return false;
    if (!(buffer.dwFlags & WHDR_PREPARED))
    {
        buffer = {reinterpret_cast<LPSTR>(v.samples.data()), DWORD(v.samples.size())};
        if (waveOutPrepareHeader(v.dev, &buffer, sizeof buffer) != MMSYSERR_NOERROR)
            return false;
    }
    if (waveOutWrite(v.dev, &buffer, sizeof buffer) != MMSYSERR_NOERROR)
        return false;
    v.startStep = step;
    v.cursorBase += v.samples.size();
    v.sequence = ++sequence;
    return true;
}

VoiceBank::Voice &VoiceBank::play(const Bytes &b, SoundClip clip, int rate, int id, int channel, uint64_t step,
                                  double hz, bool loop)
{
    const size_t pos = clip.pos;
    const DWORD targetRate = playbackRate(rate ? rate : word(b, pos + 16));
    // Immediately following pwt, the previous sound may still have
    // a short tail. Prefer appending to that voice over resetting it.
    if (step && !loop)
        for (auto &same : voices)
            if (same.id == id && same.channel == channel && same.playing() && !same.playingMsl(step, hz) &&
                queueRepeat(same, step, hz, targetRate))
                return same;
    auto &v = select(id, channel, targetRate, step, hz);
    v.cursorBase = 0;
    v.sequence = ++sequence;
    v.startStep = step;
    v.startHz = hz;
    v.id = id;
    v.channel = channel;
    v.play(b, clip, targetRate, loop);
    return v;
}

bool VoiceBank::busy(int id) const
{
    for (auto &v : voices)
        if (v.playing() && (id == 255 || id == v.id))
            return true;
    return false;
}

void VoiceBank::stop(int id)
{
    for (auto &v : voices)
        if (id == 255 || v.id == id)
            v.stop();
}

void VoiceBank::pause(bool value)
{
    for (auto &v : voices)
        if (v.dev)
        {
            if (value)
                waveOutPause(v.dev);
            else
                waveOutRestart(v.dev);
        }
}
