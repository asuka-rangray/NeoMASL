#pragma once
#include "../Application/core.h"

struct Frame
{
    std::size_t start, end;
    int offset;
    int parameter = 0;
};
void decodeNAK(const Bytes &, Frame, Bytes &);
