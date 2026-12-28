#include "nak.h"

using namespace std;

// A NAK stream edits a persistent indexed canvas. Each pair recipe names
// its two pixel sources: previous A/B, new V, or an untouched slot (-).
void decodeNAK(const Bytes &data, Frame f, Bytes &page)
{
    if (f.end > data.size() || f.start > f.end || f.end - f.start < 32 || f.offset < 0)
        throw "NAK header";
    const BYTE *colors = data.data() + f.start;
    size_t cursor = f.start + 32;
    auto fetch = [&](unsigned bytes = 1) -> unsigned {
        if (bytes > f.end - cursor)
            throw "NAK input";
        cursor += bytes;
        return bytes == 1 ? data[cursor - 1] : word(data, cursor - 2);
    };
    constexpr unsigned gaps[] = {2, 4, 8, 16, 638, 639, 640, 641, 642, 1278, 1279, 1280, 1281, 1282, 2560, 5120};
    constexpr string_view pairs[] = {"AA", "BB", "BA", "AV", "BV", "VB", "VA", "V-", "-V", "VV"};
    for (unsigned band = 0; band != 5; ++band)
    {
        size_t pos = size_t(f.offset) + band * 64000;
        int pending = -1;
        auto nibble = [&]() -> unsigned {
            if (pending >= 0)
                return exchange(pending, -1);
            unsigned packed = fetch();
            pending = packed / 16;
            return packed & 15;
        };
        auto paint = [&](size_t index, BYTE color) {
            if (index >= page.size())
                throw "NAK output";
            page[index] = color;
        };
        for (unsigned tag = fetch(); tag != 255; tag = fetch())
        {
            if (tag < 208)
            {
                const unsigned gap = gaps[tag / 13], form = tag % 13;
                unsigned units = form + 1;
                if (form == 12)
                    units = fetch(2);
                else if (form >= 10)
                    units = 41 + (form & 1) + 2 * fetch();
                else if (form >= 8)
                    units += 2 * nibble();
                if (pos < gap || pos > page.size() || units * 2 > page.size() - pos)
                    throw "NAK history";
                // The initial period alone defines the full expansion, including overlaps.
                for (unsigned i = 0; i < units * 2; ++i)
                    page[pos + i] = page[pos - gap + i % gap];
                pos += units * 2;
                continue;
            }
            if (tag == 254)
                continue;
            if (tag == 243 || tag == 244)
            {
                pos += tag == 243 ? 2 * fetch() : fetch(2);
                continue;
            }
            if (tag >= 238 && tag <= 242)
            {
                unsigned raw = fetch(tag == 242 ? 2 : 1);
                for (unsigned lane = 0; lane != 2; ++lane)
                {
                    unsigned bank = ((tag - 238) >> lane) & 1;
                    paint(pos++, tag == 242 ? BYTE(raw >> (8 * lane)) : colors[16 * bank + ((raw >> (4 * lane)) & 15)]);
                }
                continue;
            }
            unsigned group = tag >= 245 ? 15 + tag - 245 : (tag - 208) % 15;
            unsigned recipe = group < 3 ? group : group / 3 + 2;
            BYTE a = 0, b = 0, value = 0;
            if (recipe < 7)
            {
                unsigned distance = tag >= 223 ? 640 : 2;
                if (pos < distance || pos > page.size())
                    throw "NAK pair";
                a = page[pos - distance];
                b = page[pos - distance + 1];
            }
            if (recipe >= 3)
                value = group % 3 == 2 ? BYTE(fetch()) : colors[(group % 3) * 16 + nibble()];
            for (char source : pairs[recipe])
            {
                if (source != '-')
                    paint(pos, source == 'A' ? a : source == 'B' ? b : value);
                ++pos;
            }
        }
    }
}
