#include "play_options.h"

#include <charconv>
#include <cwctype>

using namespace std;

PlayOptions prefs;
bool PlayOptions::has(string_view name) const
{
    if (name.empty() || name.size() > 2 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != name.npos)
        return false;
    unsigned first = name[0] - 'a';
    return name.size() == 1 ? present[first] : pairs[first * 26 + name[1] - 'a'];
}

bool PlayOptions::parse(const wstring &text)
{
    array<bool, 26 * 26> two{};
    auto numbers = values;
    numbers.fill(0);
    auto flags = present;
    flags.fill(false);
    size_t i = 0;
    while (i < text.size())
    {
        if (iswspace(text[i]))
        {
            ++i;
            continue;
        }
        if (text[i] != '-' && text[i] != '/')
            return false;
        ++i;
        if (i >= text.size())
            return false;
        int k = int(towlower(text[i++])) - 'a';
        if (k < 0 || k >= 26)
            return false;
        flags[k] = true;
        if (i < text.size() && iswalpha(text[i]))
        {
            int second = int(towlower(text[i++])) - 'a';
            if (second < 0 || second >= 26 || (i < text.size() && !iswspace(text[i])))
                return false;
            two[k * 26 + second] = true;
            continue;
        }
        int n = 0;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9')
        {
            n = n * 10 + text[i++] - '0';
            if (n > 32767)
                return false;
        }
        numbers[k] = n;
        if (i < text.size() && !iswspace(text[i]))
            return false;
    }
    pairs = two;
    arguments = text;
    values = numbers;
    present = flags;
    return true;
}
