#pragma once
#include "../Application/core.h"

struct PlayOptions
{
    int volume = 100, speed = 100, zoom = 100, cacheMB = 256;
    bool mute = false, stretch = true, aspect = true, smooth = false, skip = true, debug = false, multi = true;
    bool legacyMsl = false, legacyMms = false, showIntro = false;
    std::wstring arguments;
    std::array<bool, 26 * 26> pairs{};
    bool has(std::string_view name) const;
    std::array<int, 26> values{};
    std::array<bool, 26> present{};
    bool parse(const std::wstring &text);
};
extern PlayOptions prefs;
