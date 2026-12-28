#include "archive.h"
#include "legacy.h"
#include "sevenzip.h"
#include "volumes.h"
#include <fstream>

using namespace std;

std::list<std::pair<Entry, Bytes>> cache;
size_t total = 0;
size_t cacheBudget = limit;
bool movie(Path p)
{
    auto e = p.extension().wstring();
    return !_wcsicmp(e.c_str(), L".msl") || !_wcsicmp(e.c_str(), L".mms");
}

std::vector<Entry> entries(const Path &p)
{
    if (movie(p))
        return {{p, UINT_MAX, p.filename(), fs::file_size(p)}};
    Archive a(p);
    std::vector<Volume> parts;
    auto result = volumes::listArchive(a, p, &parts);
    if (!parts.empty())
    {
        std::exception_ptr splitError;
        for (size_t j = 0; j < parts.size(); ++j)
        {
            auto &v = parts[j];
            if (std::any_of(parts.begin(), parts.begin() + j,
                            [&](auto &q) { return q.ish == v.ish && !_wcsicmp(q.stem.c_str(), v.stem.c_str()); }))
                continue;
            try
            {
                auto joined = volumes::splitEntries(v);
                result.insert(result.end(), joined.begin(), joined.end());
            }
            catch (const char *)
            {
                splitError = std::current_exception();
            }
            catch (const fs::filesystem_error &)
            {
                splitError = std::current_exception();
            }
        }
        // A missing sibling must not hide a standalone bonus movie in the same archive.
        if (result.empty() && splitError)
            std::rethrow_exception(splitError);
    }
    return result;
}
const Bytes &readMovie(const Entry &e)
{
    if (e.size > limit || !e.size)
        throw "size";
    for (auto i = cache.begin(); i != cache.end(); ++i)
        if (volumes::same(i->first, e))
        {
            cache.splice(cache.begin(), cache, i);
            return cache.front().second;
        }
    while (!cache.empty() && total + e.size > cacheBudget)
    {
        total -= cache.back().second.size();
        cache.pop_back();
    }
    Bytes data;
    if (e.hostSize)
    {
        Entry host = e;
        host.size = e.hostSize;
        host.hostSize = host.ishOffset = host.ishLength = 0;
        host.name.resize(e.name.rfind(L"!/"));
        data = volumes::readAttachment(readMovie(host), e);
        if (data.size() != e.size)
            throw "ISH attachment size";
    }
    else if (!e.volumes.empty())
    {
        data = volumes::join(e.volumes);
        if (e.index != UINT_MAX)
        {
            if (e.size > limit - data.size())
                throw "split workspace";
            Bytes nested;
            {
                Archive inner(data);
                nested = inner.extract(e.index, e.size);
            }
            data.swap(nested);
        }
        if (data.size() != e.size || !volumes::validMovie(data))
            throw "split movie";
        if (data.capacity() != data.size())
            data.shrink_to_fit();
    }
    else if (e.index == UINT_MAX)
    {
        data.resize(e.size);
        if (!std::ifstream(e.file, std::ios::binary).read((char *)data.data(), e.size))
            throw "read";
    }
    else
    {
        Archive a(e.file);
        data = a.extract(e.index, e.size, &e.file);
    }
    expandDiet(data, limit);
    while (!cache.empty() && total + data.size() > cacheBudget)
    {
        total -= cache.back().second.size();
        cache.pop_back();
    }
    total += data.size();
    cache.emplace_front(e, std::move(data));

    return cache.front().second;
}

// Discover trailing attachments only on first use. Listing a folder does not
// need to decode every member, and the cache owns all bytes used by Movie.
const Bytes &readPlaylistMovie(std::vector<Entry> &playlist, size_t index)
{
    Entry &entry = playlist.at(index);
    const Bytes &data = readMovie(entry);
    if (!entry.scanned)
    {
        auto extra = volumes::embeddedMovies(data, entry);
        entry.scanned = true;
        if (!extra.empty())
            playlist.insert(playlist.begin() + index + 1, extra.begin(), extra.end());
    }
    return data;
}
