#include "movie.h"
#include "../Audio/audio.h"
#include "play_options.h"
#include <tuple>

using namespace std;

void Movie::beginPlayback()
{
    intro = false;
    if (mms)
        stepAt(0, true);
    else
        step(true);
}

wstring_view Movie::titlePrefix() const
{
    if (intro)
        return L"NeoMASL   |   Space キーで開始   |   ";
    if (waitingKey)
        return lastKeySet.find_first_of("AS") != string::npos ? L"NeoMASL   |   Space キーで再生   |   "
                                                              : L"NeoMASL   |   キー入力待ち   |   ";
    if (waitingAudio && !visible)
        return L"NeoMASL   |   音声終了後に映像開始   |   ";
    return L"NeoMASL   |   ";
}

void Movie::prepareAudio() const
{
    if (sounds.empty())
        return;
    int hz = mm11 ? 16540 : word(b, sounds.front().pos + 16);
    auto at = script.find("rate", pc);
    if (at != string::npos)
    {
        auto first = script.find_first_not_of(" (\t", at + 4);
        if (first != string::npos)
        {
            int value = atoi(script.c_str() + first);
            if (value >= 4000 && value <= 48000)
                hz = value;
        }
    }
    if (sounds.size() == 1)
    {
        sound.voices[0].prepare(b, sounds.front(), hz);
        return;
    }
    // A following cue can arrive while the previous buffer drains.
    // Open a small set of idle mixer voices before starting the clock.
    // Additional channels and rate changes remain available on demand.
    const size_t count = mms ? 1 : min<size_t>(sounds.size(), 4);
    for (size_t i = 0; i < count; ++i)
        sound.voices[i].open(hz);
}

Movie::Movie(const Bytes &data) : b(data)
{
    overrides.fill(-1);
    media::Range prefix{b, 0, b.size()};
    if (!prefix.fits(16))
        throw "header";
    string_view file(reinterpret_cast<const char *>(b.data()), b.size());
    mms = file.starts_with("MMS");
    if ((!mms && !file.starts_with("MSL")) || b[3] || file.compare(10, mms ? 5 : 4, mms ? "MMASL" : "MASL"))
        throw "header";
    prefix.at = 8;
    const size_t scriptLength = prefix.take(2);
    if (!prefix.fits(scriptLength))
        throw "length";
    size_t off = prefix.at + scriptLength;
    script.assign(file.substr(prefix.at, scriptLength));
    for (auto &c : script)
        if (c >= 'A' && c <= 'Z')
            c += 32;
    auto hzpos = script.find("hz");
    if (hzpos != string::npos)
    {
        auto first = script.find_last_not_of("0123456789.", hzpos - 1);
        double f = atof(script.c_str() + (first + 1));
        if (f >= 10 && f <= 1000)
            hz = f;
    }
    if (mms)
    {
        indexed.resize(640 * 600);
        hz = 60;
    }
    auto start = script.rfind("\n.\r\n");
    pc = start == string::npos ? script.find("\n[") : start + 4;
    if (pc == string::npos)
        pc = 0;
    kit = !mms && !prefs.legacyMsl;
    mm11 = mms && !prefs.legacyMms;
    if (mm11)
        rate = 16540;
    if (kit || mm11)
        header.read(file.substr(10, scriptLength), script, hz, pc);
    scriptEntry = pc;
    // Ignore double-byte annotations, including any trail byte that
    // resembles an ASCII command or terminator. Preserve all offsets.
    if (!mms)
        for (size_t i = pc; i + 1 < script.size(); ++i)
        {
            BYTE high = b[10 + i], low = b[11 + i];
            if (((high >= 0x81 && high <= 0x9f) || (high >= 0xe0 && high <= 0xfc)) && low >= 0x40 && low <= 0xfc &&
                low != 0x7f)
            {
                script[i] = script[i + 1] = ' ';
                ++i;
            }
        }
    // A non-numeric # comment can contain Shift-JIS trail byte 5Ch (e.g. 表).
    // Mark the line before interpreting operands or testing for the end marker.
    for (size_t line = pc; line < script.size();)
    {
        const size_t e = script.find('\n', line);
        size_t at = script.find_first_not_of(" \t", line);
        if (!mms && at < e && at < script.size() && script[at] == ':')
            script[at] = ';';
        if (at < e && at + 1 < script.size() && script[at] == '#' && (script[at + 1] == ' ' || script[at + 1] == '\t'))
        {
            size_t next = script.find_first_not_of(" \t", at + 1);
            if (next >= e || !isdigit((unsigned char)script[next]))
                script[at] = ';';
        }
        // MMS comments can mention labels and contain bracket-like trail bytes.
        // Keep byte offsets stable for the script cursor and key masks.
        if (mms)
        {
            auto note = script.find(';', line);
            if (note < e)
                fill(script.begin() + note, script.begin() + min(e, script.size()), ' ');
        }
        if (e == string::npos)
            break;
        line = e + 1;
    }
    if (mms)
    {
        // Comments have already been replaced with spaces, preserving byte offsets.
        size_t token = script.find_first_not_of(" \r\n\t:", pc);
        if (token != string::npos && script.compare(token, 5, "count") == 0)
        {
            auto units = strtol(script.data() + token + 5, nullptr, 10);
            if (units >= 1000 && units <= 12000)
                hz = units / 100.0;
        }
    }
    media::Range assets{b, off, b.size()};
    while (assets.fits(44))
    {
        unsigned length = assets.take(4);
        if (!length || !assets.fits(length))
            break;
        auto kind = file.substr(assets.at, 3);
        size_t p = assets.at + 40;
        assets.at += length;
        const size_t end = assets.at;
        if (length < 40 || ((kit || mm11) && !header.includeBlock(kind)))
            continue;
        if (kind == "AK5")
        {
            media::Range item{b, p, end};
            while (item.fits(1))
            {
                unsigned type = item.take(1);
                if (type > 4)
                    break;
                if (!type)
                {
                    if (!item.fits(64))
                        break;
                    palettes.push_back(item.at + 16);
                    item.at += 64;
                    continue;
                }
                // Placement is encoded by the stream, independently of the bounding box.
                size_t attributes = (type & 1 ? 16 : 32) + 8;
                if (!item.fits(attributes + 2))
                    break;
                item.at += attributes;
                unsigned payload = item.take(2);
                if (!payload || !item.fits(payload))
                    break;
                images.push_back({item.at, item.at + payload, 0});
                item.at += payload;
            }
        }
        else if (kind == "NAK")
        {
            media::readPictures(b, p, end, [&](media::Record record) {
                if (record.type)
                {
                    width = min(record.first, 640);
                    height = min(record.second, 480);
                    images.push_back({record.start, record.end, 0, record.parameter});
                    return;
                }
                size_t count = (record.end - record.start) / 3;
                if (!count)
                    return;
                palettes.push_back(record.start);
                origins.push_back(record.first / 3);
                auto &bank = nakColors.emplace_back(count);
                size_t at = record.start;
                for (auto &color : bank)
                {
                    color = RGB(b[at + 2], b[at + 1], b[at]);
                    at += 3;
                }
            });
        }
        else if (kind == "PKN")
            media::readAudio(b, p, end, sounds);
    }
    paletteOnly = images.empty() && !mms && script.find("pal_") != string::npos;
    if (images.empty() && !paletteOnly)
        throw "AK5";
}
