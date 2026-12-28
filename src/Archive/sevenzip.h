#pragma once
#include "archive.h"
#include <memory>

// The stream and extraction callback must live until the archive closes.
struct Archive
{
    explicit Archive(const Path &file);
    explicit Archive(const Bytes &data);
    ~Archive();
    UInt32 count() const;
    std::wstring name(UInt32 index) const;
    UInt64 readableSize(UInt32 index) const;
    Bytes extract(UInt32 index, UInt64 size, const Path *fallback = nullptr);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
