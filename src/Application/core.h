#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <utility>

#include <algorithm>
#include <array>
#include <filesystem>
#include <string_view>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Path = fs::path;
using Bytes = std::vector<BYTE>;

extern Path root;
inline int word(const Bytes &b, std::size_t p)
{
    return b.at(p) + 256 * b.at(p + 1);
}
