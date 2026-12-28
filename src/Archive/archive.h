#pragma once
#include "../Application/core.h"
#include <list>

using UInt32 = uint32_t;
using UInt64 = uint64_t;
struct Volume
{
    Path file;
    UInt32 index;
    UInt64 size;
    int sequence;
    bool ish;
    std::wstring stem;
    fs::file_time_type modified;
    bool operator==(const Volume &) const = default;
};
struct Entry
{
    Path file;
    UInt32 index;
    std::wstring name;
    UInt64 size;
    fs::file_time_type modified = fs::last_write_time(file);
    std::vector<Volume> volumes;
    UInt64 hostSize = 0;
    std::size_t ishOffset = 0, ishLength = 0;
    bool scanned = false;
};
constexpr std::size_t limit = 256ull << 20;
extern std::size_t cacheBudget;

extern std::list<std::pair<Entry, Bytes>> cache;
extern std::size_t total;
bool movie(Path p);
std::vector<Entry> entries(const Path &p);
const Bytes &readMovie(const Entry &e);
const Bytes &readPlaylistMovie(std::vector<Entry> &playlist, std::size_t index);
