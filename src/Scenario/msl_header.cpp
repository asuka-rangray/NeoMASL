#include "msl_header.h"
#include "play_options.h"

#include <charconv>
#include <cwctype>

using namespace std;

string_view MslHeader::trim(string_view s)
{
    auto first = s.find_first_not_of(" \t\r\n");
    if (first == s.npos)
        return {};
    return s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

void MslHeader::resource(string_view line)
{
    line = trim(line.substr(0, line.find(';')));
    bool enable = true;
    while (line.starts_with('=') || line.starts_with('|'))
    {
        bool wanted = line.front() == '=';
        line.remove_prefix(1);
        auto n = line.find_first_of("=|:");
        if (n == line.npos || n == 0 || n > 2)
            return;
        enable &= prefs.has(line.substr(0, n)) == wanted;
        line.remove_prefix(n);
        if (line.front() == ':')
        {
            line = trim(line.substr(1));
            break;
        }
    }
    if (line.ends_with(".ak5") || line.ends_with(".nak"))
        images.push_back(enable);
    if (line.ends_with(".pkn"))
        audio.push_back(enable);
}

bool MslHeader::includeBlock(string_view kind)
{
    if ((kind == "AK5" || kind == "NAK") && imageIndex < images.size())
        return images[imageIndex++];
    if (kind == "PKN" && audioIndex < audio.size())
        return audio[audioIndex++];
    return true;
}

void MslHeader::read(string_view source, string_view lower, double &frequency, size_t &entry)
{
    auto first = lower.find('\n');
    if (first == lower.npos)
        return;
    auto line = lower.substr(0, first);
    // Both the version and frequency are decimal numbers. Units are optional.
    auto version = line.find_first_of("0123456789");
    if (!line.starts_with("mmasl") && version != line.npos)
    {
        auto end = line.find_first_not_of("0123456789.", version);
        auto at = line.find_first_of("0123456789", end);
        double f = 0;
        if (at != line.npos &&
            from_chars(line.data() + at, line.data() + line.size(), f, chars_format::fixed).ec == errc{} && f >= 10 &&
            f <= 1000)
            frequency = f;
    }
    int section = 0;
    for (size_t start = first + 1; start < lower.size() && section < 3;)
    {
        size_t next = lower.find('\n', start);
        auto field = trim(lower.substr(start, next - start));
        if ((!section && field.starts_with('.')) || (section && field == "."))
        {
            if (!section)
            {
                auto duration = trim(field.substr(1));
                int n = 0;
                if (duration.empty())
                    seconds = -1;
                else if (from_chars(duration.data(), duration.data() + duration.size(), n).ec == errc{})
                    seconds = clamp(n, 0, 86400);
                auto text = trim(source.substr(first + 1, start - first - 1));
                if (!text.empty())
                {
                    int count = MultiByteToWideChar(932, 0, text.data(), int(text.size()), nullptr, 0);
                    comment.resize(count);
                    MultiByteToWideChar(932, 0, text.data(), int(text.size()), comment.data(), count);
                }
            }
            ++section;
            if (section == 3 && next != lower.npos)
                entry = next + 1;
        }
        else if (section == 1)
            resource(field);
        if (next == lower.npos)
            break;
        start = next + 1;
    }
    if (section != 3)
        seconds = 0;
    for (size_t i = entry; i + 1 < source.size(); ++i)
    {
        if (source[i] != 'F' || !isdigit((unsigned char)source[i + 1]))
            continue;
        // F0..F6 are MMS status parameters; only a K expression captures a function key.
        if (line.starts_with("mmasl"))
        {
            size_t start = i;
            while (start > entry && isalnum((unsigned char)source[start - 1]) && source[start - 1] != 'K')
                --start;
            if (start == entry || source[start - 1] != 'K')
                continue;
        }
        int n = 0;
        from_chars(source.data() + i + 1, source.data() + source.size(), n);
        if (n >= 1 && n <= 24)
            functionKeys[n - 1] = true;
    }
}
