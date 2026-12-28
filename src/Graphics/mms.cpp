#include "../Scenario/movie.h"
#include "../Audio/audio.h"
#include "../Scenario/play_options.h"
#include <tuple>

using namespace std;

void Movie::mixPalette()
{
    for (size_t i = 0; i < 256; ++i)
    {
        DWORD result = 0;
        for (unsigned shift : {0u, 8u, 16u})
        {
            unsigned a = (colorBanks[0][i] >> shift) & 255;
            unsigned b = (colorBanks[1][i] >> shift) & 255;
            result |= (((a * (256 - blend) + b * blend) * gain) >> 16) << shift;
        }
        activeColors[i] = result;
    }
    if (!composed.empty() && shownColors != activeColors)
    {
        shownColors = activeColors;
        ++paletteUpdates;
    }
}

int Movie::chooseMmsChannel(int requested) const
{
    if (requested > 0)
        return requested <= 4 ? requested - 1 : -1;
    unsigned busy = 0;
    int choice = -1;
    pair<bool, uint64_t> best{true, UINT64_MAX};
    for (auto &v : sound.voices)
        if (v.playingMms() && unsigned(v.channel) < 4)
        {
            busy |= 1u << v.channel;
            auto score = pair{v.looping(), v.sequence};
            if (score < best)
            {
                choice = v.channel;
                best = score;
            }
        }
    for (int i = 0; i < 4; ++i)
        if (!(busy & (1u << i)))
            return i;
    return choice;
}

void Movie::compositeWindow(const Window &view)
{
    const int x0 = max(0, -view.x);
    const int x1 = min(view.w, destWidth - view.x);
    int y = max(0, -view.y);
    const int stop = min(view.h, destHeight - view.y);
    for (; y < stop; ++y)
    {
        int base = 640 * (view.srcY + y) + view.srcX;
        int left = max(x0, -base);
        int right = min(x1, int(indexed.size()) - base);
        if (left >= right)
            continue;
        size_t output = (view.y + y) * destWidth + view.x + left;
        memcpy(composed.data() + output, indexed.data() + (base + left), right - left);
    }
}

void Movie::presentMms()
{
    constexpr array<pair<int, int>, 6> sizes = {
        {{320, 200}, {640, 400}, {320, 240}, {640, 480}, {320, 300}, {640, 600}}};
    const auto [columns, rows] = sizes[clamp(mode, 0, 5)];
    if (columns != destWidth || rows != destHeight)
    {
        composed = Bytes(size_t(rows) * columns);
        destWidth = columns;
        destHeight = rows;
    }
    for (const Window &view : windows)
        compositeWindow(view);
    shownColors = activeColors;
    presented = indexed;
    ++presentations;
}

void Movie::renderMms(vector<DWORD> &pixels) const
{
    if (!visible || (mm11 && composed.empty()))
    {
        fill(pixels.begin(), pixels.end(), 0);
        return;
    }
    const bool snapshot = !composed.empty();
    auto &surface = snapshot ? composed : indexed;
    auto &colors = snapshot ? shownColors : activeColors;
    int pitch = snapshot ? destWidth : 640;
    int across = snapshot ? destWidth : width;
    int down = snapshot ? destHeight : height;
    for (int row = 0; row < 400; ++row)
    {
        auto src = surface.data() + pitch * (down * row / 400);
        auto dst = pixels.data() + 640 * row;
        for (int column = 0; column < 640; ++column)
            dst[column] = colors[src[column * across / 640]];
    }
}

void Movie::mmsBlock(int x, int y, bool clear, bool combine)
{
    int left = x, top = y;
    if (!clear)
    {
        left = argument();
        top = argument();
    }
    int columns = argument();
    int rows = argument();
    BYTE ink = clear ? BYTE(argument()) : 0;
    int shift = combine ? clamp(argument(), 0, 7) : 0;
    if (mm11)
    {
        // The VRAM is linear: a span past column 639 continues on the next row.
        if (clear)
        {
            columns -= x - 1;
            rows -= y - 1;
        }
        if (columns <= 0 || rows <= 0)
            return;
        int64_t first = int64_t(top) * 640 + left;
        int64_t delta = (int64_t(y) - top) * 640 + x - left;
        for (int row = 0; row < min(rows, 600); ++row)
        {
            auto base = first + 640LL * row;
            int64_t start = max<int64_t>(base, 0);
            int64_t limit = min<int64_t>(base + min(columns, 640), indexed.size());
            if (start >= limit)
                continue;
            if (clear)
                fill(indexed.begin() + start, indexed.begin() + limit, ink);
            else
                for (auto pos = start; pos < limit; ++pos)
                {
                    auto ref = pos + delta;
                    BYTE src = uint64_t(ref) < indexed.size() ? indexed[ref] : 0;
                    indexed[pos] = combine ? BYTE(indexed[pos] | (src << shift)) : src;
                }
        }
        return;
    }
    const int begin = max(0, -left), end = min(columns, 640 - left);
    if (end <= begin)
        return;
    for (int row = max(0, -top); row < min(rows, 600 - top); ++row)
    {
        size_t output = 640 * (top + row) + left + begin;
        if (clear)
            fill_n(indexed.data() + output, end - begin, ink);
        else
            for (int col = begin; col < end; ++col)
            {
                // Read after each write, including when the rectangles overlap.
                size_t input = size_t((int64_t(y) + row) * 640 + x + col);
                BYTE sample = input < indexed.size() ? indexed[input] : 0;
                indexed[output] = combine ? BYTE(indexed[output] | sample) : sample;
                ++output;
            }
    }
}

int Movie::countRate() const
{
    return max(1, int(hz * 100 + 0.5));
}

void Movie::resetMmsClock(int deadline)
{
    wait = deadline;
    tick = 0;
    if (timedMms)
        originMs = nowMs;
}

void Movie::stepAt(uint64_t ms, bool audio, uint64_t lag)
{
    delayedMs = lag;
    nowMs = ms;
    timedMms = true;
    const uint64_t rate = countRate();
    const uint64_t elapsed = ms > originMs ? ms - originMs : 0;
    const uint64_t maxTick = INT_MAX - 1;
    // Bound the product before scaling from milliseconds to hundredths of Hz.
    const uint64_t bounded = min(elapsed, maxTick * clockUnits / rate + 1);
    entryTick = int(min(maxTick, bounded * rate / clockUnits));
    tick = entryTick - 1;
    step(audio);
}

uint64_t Movie::nextMmsDelay() const
{
    const uint64_t poll = waitingKey ? 10 : 1;
    if (wait <= max(0, tick))
        return poll;
    const uint64_t deadline = 1 + (clockUnits * wait - 1) / countRate();
    const uint64_t elapsed = nowMs > originMs ? nowMs - originMs : 0;
    return deadline > elapsed ? deadline - elapsed : poll;
}

void Movie::configureView(bool moveOrigin, int x)
{
    int y = clamp(argument(), -600, 600);
    x = clamp(x, -640, 640);
    int w = 0, h = 0;
    if (!moveOrigin)
    {
        w = clamp(argument(640), 0, 640);
        h = clamp(argument(400), 0, 600);
    }
    unsigned id = argument();
    if (!mms || id >= windows.size())
        return;
    Window &window = windows[id];
    if (!moveOrigin)
    {
        window.x = x;
        window.y = y;
        window.w = w;
        window.h = h;
        if (id == 0)
        {
            viewportW = w;
            viewportH = h;
        }
        return;
    }
    window.srcX = x;
    window.srcY = y;
    if (id == 0)
    {
        viewX = x;
        viewY = y;
    }
    if (!mm11)
        presentMms();
}

bool Movie::overdue(int deadline) const
{
    if (!deadline)
        return false;
    if (tick > deadline)
        return true;
    if (!timedMms || !delayedMs)
        return false;
    return (nowMs - originMs + delayedMs) * countRate() / clockUnits > uint64_t(deadline);
}

void Movie::deliverDisplay(int due, bool showFrame, bool reset, bool dropLate)
{
    if (showFrame && !(dropLate && overdue(due)))
        presentMms();
    if (reset)
        resetMmsClock(0);
}

void Movie::completeDisplay()
{
    const bool showFrame = pendingDisplay, reset = clearTimer;
    pendingDisplay = clearTimer = false;
    deliverDisplay(wait, showFrame, reset, skipLate);
}

bool Movie::scheduleDisplay(int deadline, bool display, bool restart, bool conditional)
{
    if (deadline <= tick)
    {
        deliverDisplay(deadline, display, restart, conditional);
        return false;
    }
    wait = deadline;
    clearTimer = restart;
    pendingDisplay = display;
    skipLate = conditional;
    return true;
}
