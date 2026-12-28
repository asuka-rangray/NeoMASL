#pragma once
#include "../Application/core.h"

#include <span>
#include <functional>
struct SoundClip
{
    std::size_t pos;
    std::size_t end;
    std::size_t packedBytes(const Bytes &b) const;
};

namespace media
{
struct Range
{
    const Bytes &bytes;
    std::size_t at, end;
    bool fits(std::size_t n) const
    {
        return at <= end && end <= bytes.size() && n <= end - at;
    }
    unsigned take(unsigned n)
    {
        if (!fits(n))
            throw "resource boundary";
        unsigned v = 0;
        for (unsigned shift = 0; n; --n, shift += 8)
            v |= unsigned(bytes[at++]) << shift;
        return v;
    }
};
struct Record
{
    std::size_t start, end;
    int type, first, second, parameter;
};

void unpack(std::span<const BYTE> source, BYTE format, Bytes &output);
void readAudio(const Bytes &b, std::size_t start, std::size_t end, std::vector<SoundClip> &clips);
void selectColors(std::span<DWORD> bank, int first, std::array<DWORD, 256> &palette);
void readPictures(const Bytes &, std::size_t, std::size_t, const std::function<void(Record)> &);
} // namespace media
