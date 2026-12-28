#pragma once
#include "archive.h"

struct Archive;
namespace volumes
{
bool validMovie(const Bytes &data);
Bytes readAttachment(const Bytes &host, const Entry &entry);
std::vector<Entry> embeddedMovies(const Bytes &host, const Entry &source);
Bytes join(const std::vector<Volume> &volumes);
std::vector<Entry> listArchive(Archive &a, const Path &file, std::vector<Volume> *parts = nullptr);
std::vector<Volume> findParts(const Volume &target);
std::vector<Entry> splitEntries(const Volume &part);
bool same(const Entry &l, const Entry &r);
} // namespace volumes
