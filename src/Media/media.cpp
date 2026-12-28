#include "media.h"

using namespace std;

size_t SoundClip::packedBytes(const Bytes &b) const
{
    if (!pos || end > b.size() || pos > end || end - pos < 22)
        throw "PKN header";
    DWORD declared;
    memcpy(&declared, b.data() + pos + 18, sizeof declared);
    return min<size_t>(declared, end - pos - 22);
}
namespace media
{
// Fixed-point scale 100000. Quantize the ratio before applying the initial step of 16.
struct Transition
{
    int delta, row;
};
inline constexpr auto transitions = [] {
    array<array<Transition, 16>, 49> table{};
    int ratio = 100000;
    for (int level = 0; level < 49; ++level)
    {
        int w = 16 * ratio / 100000;
        ratio = ratio * 11 / 10;
        for (int n = 0; n < 16; ++n)
        {
            int change = w / 8 + (n & 1 ? w / 4 : 0) + (n & 2 ? w / 2 : 0) + (n & 4 ? w : 0);
            int next = level + (n & 4 ? 2 * ((n & 3) + 1) : -1);
            table[level][n] = {n < 8 ? change : -change, clamp(next, 0, 48)};
        }
    }
    return table;
}();
void unpack(span<const BYTE> source, BYTE format, Bytes &output)
{
    if (format != 1 && format != 3)
    {
        output.assign(source.begin(), source.end());
        for (auto &sample : output)
            sample ^= 0x80;
        return;
    }
    if (source.size() > output.max_size() / 2)
        throw "PCM length";
    output.resize(2 * source.size());
    int level = 0, centered = -1;
    for (size_t i = 0; i < output.size(); ++i)
    {
        unsigned digit = (source[i / 2] >> (4 * (i & 1))) & 15;
        auto t = transitions[level][digit];
        centered = clamp(centered + t.delta, -2048, 2047);
        level = t.row;
        output[i] = BYTE((centered + 2048) >> 4);
    }
}

// All nested records have a local upper bound independent of the enclosing file.
void readPictures(const Bytes &b, size_t start, size_t end, const function<void(Record)> &accept)
{
    Range r{b, start, end};
    if (!r.fits(2))
        return;
    unsigned comment = r.take(2);
    r.at += comment;
    while (r.fits(7))
    {
        int type = r.take(1);
        unsigned name = r.take(2);
        if (type > 3 || (type && !r.fits(10)))
            return;
        unsigned field = r.take(2);
        unsigned length = type ? field : r.take(2);
        int x = field, y = 0;
        if (type)
        {
            r.take(4);
            x = 1 + r.take(2);
            y = 1 + r.take(2);
        }
        if (!r.fits(name + length))
            return;
        r.at += name;
        int id = type && name >= 2 && b[r.at - 2] == ';' ? b[r.at - 1] : 0;
        accept(Record{r.at, r.at + length, type, x, y, id});
        r.at += length;
    }
}
void readAudio(const Bytes &b, size_t start, size_t end, vector<SoundClip> &clips)
{
    Range r{b, start, end};
    while (r.fits(23))
    {
        const size_t header = r.at;
        r.at += 19;
        const size_t length = r.take(4);
        if (!r.fits(length) && (b[header] > 3 || !r.fits(1)))
            break;
        clips.emplace_back(header + 1, end);
        r.at += min(length, end - r.at);
    }
}
void selectColors(span<DWORD> bank, int first, array<DWORD, 256> &palette)
{
    for (size_t i = 0; i < bank.size(); ++i)
    {
        DWORD &c = bank[i];
        c = (c & 65535u) | ((c >= 0xff0000u ? 254u : (c >> 16) + 1) << 16);
        size_t slot = size_t(first) + i;
        if (slot < 256)
            palette[slot] = slot == 255 ? 0xffffff : slot ? c : 0;
    }
}
} // namespace media
