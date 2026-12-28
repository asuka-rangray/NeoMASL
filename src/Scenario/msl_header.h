#pragma once
#include "../Application/core.h"

struct MslHeader
{
    std::vector<bool> images, audio;
    std::size_t imageIndex = 0, audioIndex = 0;
    double seconds = 0;
    std::wstring comment;
    std::array<bool, 24> functionKeys{};

    static std::string_view trim(std::string_view s);
    void resource(std::string_view line);
    bool includeBlock(std::string_view kind);
    void read(std::string_view source, std::string_view lower, double &frequency, std::size_t &entry);
};
