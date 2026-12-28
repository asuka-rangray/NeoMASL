#include "../Scenario/movie.h"
#include <tuple>

using namespace std;

void Movie::applyPalette(int n, int bank)
{
    pal = n;
    overrides.fill(-1);
    if (!mms || unsigned(n) >= nakColors.size())
        return;
    if (mm11)
    {
        if (unsigned(bank) > 1)
            return;
        auto &dest = colorBanks[bank];
        size_t offset = origins[n];
        if (offset < dest.size())
            copy_n(nakColors[n].begin(), min(dest.size() - offset, nakColors[n].size()), dest.begin() + offset);
        mixPalette();
    }
    else
        media::selectColors(nakColors[n], origins[n], activeColors);
}

void Movie::draw(int n, int offset)
{
    if (n >= images.size())
        return;
    if (mms)
    {
        auto f = images[n];
        lastParameter = f.parameter;
        f.offset = offset;
        if (offset < 0 && offset > -320000)
        {
            // Preserve the visible tail of sprites entering from above.
            const size_t prefix = size_t(-offset);
            Bytes scratch(prefix + indexed.size());
            copy(indexed.begin(), indexed.end(), scratch.begin() + prefix);
            f.offset = 0;
            decodeNAK(b, f, scratch);
            copy(scratch.begin() + prefix, scratch.end(), indexed.begin());
        }
        else if (offset >= 0 && size_t(offset) < indexed.size())
        {
            // A sprite may start below the visible area and run past the
            // final scanline. Keep its back-references in bounded scratch.
            const auto size = indexed.size();
            if (size_t(offset) + 320000 > size)
                indexed.resize(size_t(offset) + 320000);
            try
            {
                decodeNAK(b, f, indexed);
            }
            catch (...)
            {
                indexed.resize(size);
                throw;
            }
            indexed.resize(size);
        }
        return;
    }
    // Decode to a scratch page so an incomplete record cannot damage the displayed page.
    auto saved = pages[write];
    try
    {
        auto frame = images[n];
        frame.offset = (frame.offset + offset) & 32767;
        drawAK5(frame);
    }
    catch (const char *)
    {
        pages[write] = saved;
        ++skipped;
    }
}

void Movie::drawAK5(Frame frame)
{
    media::Range commands{b, frame.start, frame.end};
    unsigned cursor = unsigned(frame.offset) & 0x7fff;
    array<BYTE, 4> latch{};
    bool interleaved = false;
    while (commands.fits(1))
    {
        unsigned tag = commands.take(1);
        if (tag == 15 && commands.at == commands.end)
            return;
        if (tag == 15)
            throw "AK5 early end";
        if (tag == 31)
        {
            interleaved = !interleaved;
            continue;
        }
        if ((tag & 1) == 0)
        {
            cursor = (cursor + 128 * tag + commands.take(1)) % 32768;
            continue;
        }
        unsigned mask = 0, cells = 1, rows = tag / 4;
        if (tag == 47)
        {
            unsigned scale = 4 + interleaved, encoded = commands.take(1);
            if (encoded % scale)
                throw "AK5 run";
            rows = encoded / scale;
            cells = 2;
        }
        else if (tag & 2)
        {
            mask = tag >> 4;
            constexpr unsigned lines[] = {1, 0, 2, 3};
            rows = lines[(tag >> 2) & 3];
            if (!rows)
                rows = 2 + commands.take(1);
        }
        while (rows--)
        {
            for (unsigned bits = mask, lane = 0; bits; bits >>= 1, ++lane)
                if (bits & 1)
                    latch[lane] = BYTE(commands.take(1));
            for (unsigned k = 0; k < cells; ++k)
                copy(latch.begin(), latch.end(), pages[write].begin() + 4 * ((cursor + k) % 32768));
            cursor = (cursor + (interleaved ? 160 : 80)) % 32768;
        }
    }
    throw "AK5 terminator";
}

void Movie::render(vector<DWORD> &pixels)
{
    if (mms)
        return renderMms(pixels);
    DWORD colors[256]{};
    for (int i = 0; i < (color256 ? 256 : 16); i++)
    {
        if (i < 16 && pal < palettes.size())
        {
            auto p = palettes[pal] + 3 * i;
            colors[i] = 17 * ((b[p] << 16) | (b[p + 1] << 8) | b[p + 2]);
        }
        else
            colors[i] = i < 16 ? i * 0x111111 : 0;
        if (overrides[i] >= 0)
            colors[i] = overrides[i];
        if (tone != 100)
        {
            auto v = colors[i];
            auto scale = [&](int shift) { return min<DWORD>(255, ((v >> shift) & 255) * tone / 100); };
            colors[i] = (scale(16) << 16) | (scale(8) << 8) | scale(0);
        }
    }
    for (int i = 0; i < 32000; i++)
    {
        int y = i / 80;
        int group = doubleScan ? (y / 2) * 80 + i % 80 : i;
        int a = displayStart + group;
        if (a >= displaySpan)
            a -= displaySpan;
        const int address = 4 * a;
        for (int j = 0; j < 8; j++)
        {
            int index = 0;
            for (int k = 0; k < (color256 ? 8 : 4); ++k)
            {
                int page = color256 ? k / 4 : show;
                index |= ((pages[page][address + k % 4] >> (7 - j)) & 1) << k;
            }
            int x = i % 80 * 8 + j;
            pixels[i * 8 + j] =
                visible && x >= clip.left && x <= clip.right && y >= clip.top && y <= clip.bottom ? colors[index] : 0;
        }
    }
}

void Movie::rectangle(bool move, int x, int y)
{
    int right = argument(), bottom = argument();
    int a = argument(), b = argument();
    array<int, 4> fillBytes{a, b, 0, 0};
    if (!move)
    {
        fillBytes[2] = argument();
        fillBytes[3] = argument();
    }
    // MASMAKE2 distinguishes pixel bounds for box from byte columns for move.
    if (kit && !move)
    {
        int left = max(0, x), last = min(639, right);
        if (left > last)
            return;
        for (int line = max(0, y); line <= min(399, bottom); ++line)
            for (int col = left / 8; col <= last / 8; ++col)
            {
                unsigned bits = 255;
                if (col == left / 8)
                    bits &= 255u >> (left & 7);
                if (col == last / 8)
                    bits &= 255u << (7 - (last & 7));
                for (int plane = 0; plane < 4; ++plane)
                {
                    auto &v = pages[write][(line * 80 + col) * 4 + plane];
                    v = BYTE((v & ~bits) | (fillBytes[plane] & bits));
                }
            }
        return;
    }
    // Coordinates on a PC-98 plane use byte columns and scan lines.
    auto &page = pages[write];
    const int first = clamp(x, 0, 80), last = min(79, right);
    int row = max(0, y), end = min(399, bottom);
    if (first > last || row > end)
        return;
    int dir = 1;
    if (move && b > y)
    {
        swap(row, end);
        dir = -1;
    }
    for (;; row += dir)
    {
        if (move)
        {
            int dstY = b + row - y, lo = max(first, x - a), hi = min(last, x + 79 - a);
            if (dstY >= 0 && dstY < 400 && hi >= lo)
                memmove(&page[4 * (80 * dstY + a + lo - x)], &page[4 * (80 * row + lo)], 4 * (hi - lo + 1));
        }
        else
            for (int col = first; col <= last; ++col)
                for (int k = 0; k < 4; ++k)
                    page[(row * 80 + col) * 4 + k] = BYTE(fillBytes[k]);
        if (row == end)
            break;
    }
}
