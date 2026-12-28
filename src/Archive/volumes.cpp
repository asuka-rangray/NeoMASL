#include "volumes.h"
#include "sevenzip.h"
#include <tuple>

using namespace std;

// Read contiguous MASL volumes only from physical siblings of the chosen archive.
// Archive names are used for comparison/display and are never opened as paths.
namespace volumes
{
using namespace std;

unsigned read16(const Bytes &data, size_t pos)
{
    return data.at(pos) | (unsigned(data.at(pos + 1)) << 8);
}
unsigned read32(const Bytes &data, size_t pos)
{
    return read16(data, pos) | (read16(data, pos + 2) << 16);
}
bool validMovie(const Bytes &data)
{
    if (data.size() < 16)
        return false;
    const bool mms = !memcmp(data.data(), "MMS", 4) && !memcmp(data.data() + 10, "MMASL", 5);
    const bool msl = !memcmp(data.data(), "MSL", 4) && !memcmp(data.data() + 10, "MASL", 4);
    if (!mms && !msl)
        return false;
    size_t p = 10 + read16(data, 8);
    bool image = false;
    while (p + 4 <= data.size())
    {
        unsigned n = read32(data, p);
        p += 4;
        if (n < 40 || n > data.size() - p)
            return false;
        if (!memcmp(data.data() + p, mms ? "NAK" : "AK5", 3))
            image = true;
        p += n;
    }
    return image && p == data.size();
}

// ISH 1.11, JIS7, JIS8 and SJIS. Accept intact lines and volumes only.
// See https://cdn.netbsd.org/pub/pkgsrc/distfiles/ish-1.11.tar.gz
uint16_t crc(const BYTE *p, size_t n)
{
    unsigned v = 0xffff;
    while (n--)
    {
        v ^= unsigned(*p++) << 8;
        for (int i = 0; i < 8; i++)
            v = ((v << 1) ^ ((v & 0x8000) ? 0x1021 : 0)) & 0xffff;
    }
    return uint16_t(v);
}
struct Ish
{
    array<int, 256> main{}, tail{}, ascii{}, kana{};
    size_t length = 0;
    unsigned fileCrc = 0;
    Ish()
    {
        main.fill(-1);
        tail.fill(-1);
        ascii.fill(-1);
        kana.fill(-1);
        constexpr string_view prefix = "#%&')+,?/2456789:;<=>ABCDEFGHIKLNORTUVWXYZ[\\]^abcdefghijklmnpqrstuvxyz|";
        int k = 0;
        for (BYTE c : prefix)
            kana[c] = k++;
        for (int c = 0xa1; c <= 0xde; ++c)
            if (c != 0xad && c != 0xb3 && c != 0xbf && c != 0xcd && c != 0xd3)
                kana[c] = k++;
        int a = 0, b = 0, c = 0;
        for (int i = 33; i < 127; ++i)
            if (i != 35 && i != 46 && i != 96)
                ascii[i] = a++;
        auto extend = [](auto &map, int &n, int lo, int hi) {
            for (int k = lo; k <= hi; ++k)
                map[k] = n++;
        };
        extend(main, b, 64, 95);
        extend(main, b, 97, 126);
        extend(main, b, 39, 47);
        extend(main, b, 137, 151);
        extend(main, b, 48, 48);
        extend(main, b, 153, 159);
        extend(main, b, 161, 233);
        extend(main, b, 49, 63);
        extend(tail, c, 64, 95);
        extend(tail, c, 97, 126);
        extend(tail, c, 128, 159);
        extend(tail, c, 161, 248);
    }

    template <size_t N> static void put(array<BYTE, N> &dst, int start, unsigned v, int bits)
    {
        if (start + bits > 8 * N || v >= (1u << bits))
            throw "ISH bits";
        for (int j = 0; j < bits; ++j)
            dst[(start + j) / 8] |= BYTE(((v >> j) & 1) << ((start + j) % 8));
    }
    array<BYTE, 63> read7(string_view header) const
    {
        if (header.size() != 78)
            throw "ISH7 width";
        array<BYTE, 63> meta{};
        auto value = [&](int i) {
            int v = ascii[BYTE(header[i])];
            if (v < 0)
                throw "ISH character";
            return v;
        };
        for (int i = 0; i < 4; i++)
            put(meta, i * 6, value(i), 6);
        for (int i = 4; i < 78; i += 2)
            put(meta, 24 + (i - 4) / 2 * 13, 91 * value(i) + value(i + 1), min(13, 504 - 24 - (i - 4) / 2 * 13));
        return meta;
    }
    array<BYTE, 73> readRow(string_view s, int width) const
    {
        array<BYTE, 73> block{};
        if (width == 63)
        {
            auto data = read7(s);
            copy(data.begin(), data.end(), block.begin());
            return block;
        }
        if (width == 69)
        {
            if (s.size() != 79)
                throw "ISH8 width";
            for (int i = 0; i < 79; ++i)
            {
                int v = kana[BYTE(s[i])];
                if (v < 0)
                    throw "ISH8 character";
                // The final group has six significant bits.
                put(block, i * 7, i == 78 ? v & 63 : v, i == 78 ? 6 : 7);
            }
            return block;
        }
        if (s.size() != 78 || kana[BYTE(s[0])] < 0)
            throw "ISH line";
        block[0] = BYTE(kana[BYTE(s[0])]);
        bool trail = false;
        int previous = 0;
        for (int i = 1; i < 78; ++i)
        {
            unsigned c = BYTE(s[i]);
            if (i == 77 && !trail && 201 <= c && c <= 223)
                c -= 64;
            int v = (trail ? tail : main)[c];
            if (v < 0)
                throw "ISH invalid character";
            trail = !trail && ((c >= 128 && c <= 159) || (c >= 224 && c <= 233));
            if (i == 77)
                put(block, 577, v, 7);
            else if (i % 2)
                previous = v;
            else
                put(block, 7 + (i / 2 - 1) * 15, 182 * previous + v, 15);
        }
        return block;
    }

    void appendText(Bytes &out, string_view text, size_t index, size_t parts, size_t maxSize)
    {
        auto line = [&]() {
            auto end = text.find("\r\n");
            auto result = text.substr(0, end);
            text.remove_prefix(end == string_view::npos ? text.size() : end + 2);
            return result;
        };
        line();
        if (parts && line().find("<part " + to_string(index + 1) + "/" + to_string(parts) + ">") == string_view::npos)
            throw "ISH part";
        auto header = line();
        if (header.size() != 78 || line() != header || line() != header)
            throw "ISH header";
        const auto meta = read7(header);
        const unsigned width = meta[6];
        const bool validFormat =
            (width == 73 && meta[11] == 15) || (width == 69 && meta[11] == 8) || (width == 63 && meta[11] == 13);
        if (crc(meta.data(), meta.size()) != 0x1d0f || meta[0] || meta[1] != (parts ? index + 1 : 0) || meta[7] ||
            !validFormat)
            throw "ISH header CRC";
        size_t size = 0;
        for (int j = 3; j >= 0; --j)
            size = size * 256 + meta[j + 2];
        unsigned expected = (meta[34] << 8) + meta[35];
        if (!index)
        {
            length = size;
            fileCrc = expected;
        }
        if (!size || size != length || size > maxSize || expected != fileCrc)
            throw "ISH size";
        size_t start = out.size(), next = 1;
        while (!text.empty())
        {
            auto s = line();
            if (s.empty() || s.starts_with("--- "))
                continue;
            auto block = readRow(s, width);
            unsigned row = block[0];
            if (!row || row > width || row == width - 1 || crc(block.data(), width) != 0x1d0f)
                throw "ISH row CRC";
            if (row == width)
                next = 1;
            if (row <= width - 3)
            {
                if (row != next++ || out.size() >= length + 2)
                    throw "ISH sequence";
                size_t n = min<size_t>(width - 3, length + 2 - out.size());
                out.insert(out.end(), block.begin() + 1, block.begin() + 1 + n);
            }
        }
        size_t end = out.size();
        const size_t checksum = parts ? 44 : 34;
        if (end < start + 2 || out[end - 2] != meta[checksum] || out[end - 1] != meta[checksum + 1] ||
            crc(out.data() + start, end - start) != 0x1d0f)
            throw "ISH volume CRC";
        out.resize(end - 2);
    }
    void append(Bytes &out, const Bytes &source, int index, size_t parts, size_t maxSize)
    {
        appendText(out, string_view(reinterpret_cast<const char *>(source.data()), source.size()), index, parts,
                   maxSize);
    }
    bool valid(const Bytes &data) const
    {
        return data.size() == length && (crc(data.data(), data.size()) ^ 0xffff) == fileCrc;
    }
};

// ISH data may follow the last resource of an MSL. Read only complete
// attachments, never interpreting their names as filesystem paths.
Bytes readAttachment(const Bytes &host, const Entry &entry)
{
    if (entry.ishOffset > host.size() || entry.ishLength > host.size() - entry.ishOffset || host.size() >= limit)
        throw "attachment bounds";
    auto text = string_view(reinterpret_cast<const char *>(host.data() + entry.ishOffset), entry.ishLength);
    Bytes data;
    Ish decoder;
    decoder.appendText(data, text, 0, 0, min(text.size(), limit - host.size()));
    if (!decoder.valid(data) || !validMovie(data))
        throw "ISH attachment";
    return data;
}

vector<Entry> embeddedMovies(const Bytes &host, const Entry &source)
{
    vector<Entry> extra;
    if (source.hostSize || host.size() < 16)
        return extra;
    size_t pos = 10 + read16(host, 8);
    while (pos + 44 <= host.size())
    {
        const size_t n = read32(host, pos);
        if (n < 40 || n > host.size() - pos - 4)
            break;
        pos += 4 + n;
    }
    string_view text(reinterpret_cast<const char *>(host.data()), host.size());
    while (pos < text.size())
    {
        pos = text.find_first_not_of("\r\n ", pos);
        if (pos == string_view::npos || !text.substr(pos).starts_with("<<< "))
            break;
        auto end = text.find("\r\n", pos);
        if (end == string_view::npos || end - pos > 160)
            break;
        const auto heading = text.substr(pos, end - pos);
        const auto nameEnd = heading.find(" for MS-DOS ( use ish");
        const auto countStart = heading.find("[ ");
        if (nameEnd == string_view::npos || nameEnd <= 4 || nameEnd > 84 || countStart == string_view::npos ||
            !heading.ends_with(" lines ] >>>"))
            break;
        const string name(heading.substr(4, nameEnd - 4));
        size_t lines = 0;
        size_t digit = countStart + 2;
        for (; digit < heading.size() && heading[digit] >= '0' && heading[digit] <= '9'; ++digit)
        {
            if (lines > host.size())
                break;
            lines = lines * 10 + heading[digit] - '0';
        }
        if (heading.substr(digit) != " lines ] >>>" || lines < 8 || lines > (host.size() - pos) / 16)
            break;
        const size_t start = pos;
        size_t last = pos;
        for (size_t i = 0; i < lines; ++i)
        {
            last = pos;
            end = text.find("\r\n", pos);
            if (end == string_view::npos)
                return extra;
            pos = end + 2;
        }
        const auto count = to_string(lines);
        if (text.substr(last, end - last) != "--- " + name + " (" + count + "/" + count + ") ---")
            break;
        wstring title(name.size(), L'\0');
        int n = MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, name.data(), int(name.size()), title.data(),
                                    int(title.size()));
        title.resize(n);
        if (!n || title.find_first_of(L"\\/:|") != wstring::npos || title.find(L'\0') != wstring::npos || !movie(title))
            continue;
        Entry e = source;
        e.name += L"!/" + title;
        e.hostSize = source.size;
        e.ishOffset = start;
        e.ishLength = pos - start;
        try
        {
            e.size = readAttachment(host, e).size();
            extra.push_back(move(e));
        }
        catch (const char *)
        {
            // Bad optional data must never prevent opening the host.
        }
    }
    return extra;
}

Bytes join(const vector<Volume> &volumes)
{
    if (volumes.size() < 2 || volumes.front().sequence > 1)
        throw "split prefix";
    size_t size = 0, largest = 0;
    for (size_t i = 0; i < volumes.size(); ++i)
    {
        const auto &part = volumes[i];
        if (part.sequence != int(i) + volumes[0].sequence || part.size > limit - size || !part.size ||
            part.ish != volumes[0].ish || part.modified != fs::last_write_time(part.file))
            throw "split sequence";
        size += part.size;
        largest = max<size_t>(largest, part.size);
    }
    if (largest > limit - size)
        throw "split workspace";
    Bytes result;
    result.reserve(size);
    Ish ish;
    bool dv = false;
    size_t dvLength = 0;
    Bytes info;
    for (size_t i = 0; i < volumes.size(); ++i)
    {
        const auto &v = volumes[i];
        Archive ar(v.file);
        auto bytes = ar.extract(v.index, v.size, &v.file);
        if (v.ish)
        {
            ish.append(result, bytes, int(i), volumes.size(), size);
            continue;
        }
        if (!i)
            dv = bytes.size() >= 2 && bytes[0] == 'D' && bytes[1] == 'V';
        size_t start = 0;
        if (dv)
        {
            if (bytes.size() < 12 || read16(bytes, 2) != volumes.size() || read16(bytes, 4) != i)
                throw "DV index";
            start = 12 + read16(bytes, 10);
            if (start > bytes.size())
                throw "DV header";
            if (!i)
            {
                info.assign(bytes.begin() + 6, bytes.begin() + start);
                dvLength = read32(bytes, 6);
            }
            if (start - 6 != info.size() || !equal(info.begin(), info.end(), bytes.begin() + 6))
                throw "DV header";
        }
        result.insert(result.end(), bytes.begin() + start, bytes.end());
    }
    if ((volumes.front().ish && !ish.valid(result)) || (dv && result.size() != dvLength))
        throw "split length";
    return result;
}

bool parseVolume(const Path &member, Volume &part)
{
    auto suffix = member.extension().wstring();
    if (suffix.size() != 4)
        return false;
    part.ish = suffix[1] == 'i' || suffix[1] == 'I';
    part.sequence = 0;
    for (size_t j = part.ish ? 2 : 1; j < 4; ++j)
    {
        if (suffix[j] < '0' || suffix[j] > '9')
            return false;
        part.sequence = part.sequence * 10 + suffix[j] - L'0';
    }
    part.stem = member.stem();
    return !part.stem.empty();
}
vector<Entry> listArchive(Archive &a, const Path &file, vector<Volume> *parts)
{
    const UInt32 count = a.count();
    vector<Entry> results;
    for (UInt32 i = 0; i < count; ++i)
    {
        auto name = a.name(i);
        bool isMovie = movie(name);
        Volume part{};
        if (!isMovie && (!parts || !parseVolume(name, part)))
            continue;
        auto size = a.readableSize(i);
        if (!size || size > limit)
            continue;
        if (isMovie)
            results.push_back({file, i, name, size});
        else
        {
            part.file = file;
            part.index = i;
            part.size = size;
            part.modified = fs::last_write_time(file);
            parts->push_back(move(part));
        }
    }
    return results;
}
vector<Volume> findParts(const Volume &target)
{
    // Keep one directory's metadata. A changed volume, removal or a newly arrived
    // archive invalidates the entry list; data itself is only in the movie LRU.
    using Stamp = tuple<Path, fs::file_time_type, uintmax_t>;
    static vector<Stamp> saved;
    static vector<Volume> all;
    vector<Stamp> stamps;
    auto folder = target.file.parent_path();
    if (folder.empty())
        folder = L".";
    for (auto &it : fs::directory_iterator(folder, fs::directory_options::skip_permission_denied))
    {
        error_code ec;
        auto ext = it.path().extension().wstring();
        if (_wcsicmp(ext.c_str(), L".lzh") && _wcsicmp(ext.c_str(), L".zip") && _wcsicmp(ext.c_str(), L".7z"))
            continue;
        if (!it.is_regular_file(ec) || ec || it.is_symlink(ec) || ec)
            continue;
        auto time = it.last_write_time(ec);
        if (ec)
            continue;
        auto size = it.file_size(ec);
        if (!ec)
            stamps.emplace_back(it.path(), time, size);
    }
    sort(stamps.begin(), stamps.end());
    if (saved != stamps)
    {
        vector<Volume> parts;
        for (auto &[path, time, size] : stamps)
        {
            try
            {
                Archive ar(path);
                listArchive(ar, path, &parts);
            }
            catch (const char *)
            {
                continue;
            }
            catch (const fs::filesystem_error &)
            {
                continue;
            }
        }
        all = move(parts);
        saved = move(stamps);
    }
    vector<Volume> sorted;
    for (auto &part : all)
        if (target.ish == part.ish && !_wcsicmp(target.stem.c_str(), part.stem.c_str()))
            sorted.push_back(part);
    sort(sorted.begin(), sorted.end(), [](auto &a, auto &b) { return a.sequence < b.sequence; });
    return sorted;
}
vector<Entry> splitEntries(const Volume &part)
{
    auto parts = findParts(part);
    if (parts.size() < 2)
        return {};
    static vector<Volume> previous;
    static vector<Entry> known;
    if (parts == previous)
        return known;
    auto data = join(parts);
    vector<Entry> result;
    auto &v = parts.front();
    if (validMovie(data))
    {
        result.push_back({v.file, UINT_MAX, v.stem + (data[2] == 'S' ? L".MMS" : L".MSL"), data.size()});
    }
    else if (data.size() >= 8 && (!memcmp(data.data(), "PK\x03\x04", 4) || !memcmp(data.data() + 2, "-lh", 3) ||
                                  !memcmp(data.data(), "7z\xbc\xaf\x27\x1c", 6)))
    {
        Archive inner(data);
        result = listArchive(inner, v.file);
    }
    for (auto &e : result)
        e.volumes = parts;
    known = result;
    previous = move(parts);
    return result;
}
bool same(const Entry &l, const Entry &r)
{
    return l.file == r.file && l.index == r.index && l.size == r.size && l.modified == r.modified &&
           l.volumes == r.volumes && l.hostSize == r.hostSize && l.ishOffset == r.ishOffset &&
           l.ishLength == r.ishLength;
}
} // namespace volumes
