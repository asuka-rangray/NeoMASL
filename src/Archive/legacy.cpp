#include "legacy.h"
#include <fstream>

using namespace std;

// DIET data format: https://entropymine.wordpress.com/2023/08/15/how-diet-compression-works/
static unsigned lhaCRC(const BYTE *src, size_t count)
{
    unsigned crc = 0;
    while (count--)
    {
        crc ^= *src++;
        for (int i = 0; i < 8; i++)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xa001 : 0);
    }
    return crc;
}
void expandDiet(Bytes &src, size_t limit)
{
    if (src.size() < 19 || memcmp(src.data() + 6, "dlz", 3) != 0)
        return;
    auto wordAt = [&](int p) { return unsigned(src[p] + 256 * src[p + 1]); };
    size_t end = 17 + wordAt(10) + ((src[9] & 15u) << 16);
    size_t size = wordAt(15) + ((src[14] >> 2) << 16);
    if (end > src.size() || size > limit || lhaCRC(src.data() + 17, end - 17) != wordAt(12))
        throw "DIET CRC";
    size_t p = 17;
    auto byte = [&]() -> int {
        if (p >= end)
            throw "DIET EOF";
        return src[p++];
    };
    auto next = [&]() {
        int a = byte();
        return a + 256 * byte();
    };
    int bits = next(), left = 16;
    auto bit = [&]() {
        int v = bits & 1;
        bits >>= 1;
        if (!--left)
        {
            bits = next();
            left = 16;
        }
        return v;
    };
    auto read = [&](int n) {
        int v = 0;
        while (n--)
            v = 2 * v + bit();
        return v;
    };
    Bytes dst;
    dst.reserve(size);
    while (dst.size() < size)
    {
        if (bit())
        {
            dst.push_back(byte());
            continue;
        }
        bool large = bit();
        int v = byte(), dist = 0, len = 2;
        if (!large)
        {
            if (bit())
                dist = 2304 - read(3) * 256 - v;
            else if (v == 255)
            {
                if (bit())
                    continue;
                break;
            }
            else
                dist = 256 - v;
        }
        else
        {
            int h = bit(), span = 512;
            if (!bit())
            {
                span = 1024;
                if (!bit())
                {
                    span = 2048;
                    h = h * 2 + bit();
                    if (!bit())
                    {
                        span = 4096;
                        h = h * 2 + bit();
                        if (!bit())
                        {
                            span = 8192;
                            h = h * 2 + bit();
                        }
                    }
                }
            }
            dist = span - h * 256 - v;
            len = 3;
            while (len < 7 && !bit())
                ++len;
            if (len == 7)
            {
                if (bit())
                    len += bit();
                else
                    len = bit() ? 17 + byte() : 9 + read(3);
            }
        }
        if (dist < 1 || dist > dst.size() || dst.size() + len > size)
            throw "DIET distance";
        while (len--)
            dst.push_back(dst[dst.size() - dist]);
    }
    if (dst.size() != size)
        throw "DIET length";
    src.swap(dst);
}

// Level-0 LHA -lh1- fallback when the installed 7z.dll reports unsupported method.
// Adaptive Huffman tree with 314 symbols and a 4096-byte LZ history.
struct LH1
{
    static constexpr int symbols = 314, nodes = 2 * symbols - 1, root = nodes - 1;
    int weight[nodes + 1]{}, child[nodes]{}, parent[nodes + symbols]{};
    void link(int i, int node)
    {
        child[i] = node;
        parent[node] = i;
        if (node < nodes)
            parent[node + 1] = i;
    }
    LH1()
    {
        for (int i = 0; i < symbols; ++i)
        {
            weight[i] = 1;
            link(i, nodes + i);
        }
        for (int i = symbols, j = 0; i < nodes; ++i, j += 2)
        {
            weight[i] = weight[j] + weight[j + 1];
            link(i, j);
        }
        weight[nodes] = INT_MAX;
    }
    void halve()
    {
        int k = 0;
        for (int i = 0; i < nodes; ++i)
            if (child[i] >= nodes)
            {
                weight[k] = (weight[i] + 1) / 2;
                child[k++] = child[i];
            }
        for (int i = symbols, j = 0; i < nodes; ++i, j += 2)
        {
            int w = weight[j] + weight[j + 1], pos = i;
            while (pos > 0 && weight[pos - 1] > w)
            {
                weight[pos] = weight[pos - 1];
                child[pos] = child[pos - 1];
                --pos;
            }
            weight[pos] = w;
            child[pos] = j;
        }
        for (int i = 0; i < nodes; ++i)
            link(i, child[i]);
    }
    void update(int sym)
    {
        if (weight[root] >= 32768)
            halve();
        int i = parent[sym + nodes];
        for (;;)
        {
            int w = ++weight[i], j = i;
            while (weight[j + 1] < w)
                ++j;
            if (j != i)
            {
                std::swap(weight[i], weight[j]);
                int a = child[i];
                link(i, child[j]);
                link(j, a);
                i = j;
            }
            if (i == root)
                break;
            i = parent[i];
        }
    }
    void decode(std::ifstream &f, unsigned packed, Bytes &out)
    {
        int bits = 0, left = 0;
        auto read = [&](int count) {
            int x = 0;
            while (count--)
            {
                if (!left)
                {
                    if (!packed || (bits = f.get()) == EOF)
                        throw "LH1 EOF";
                    --packed;
                    left = 8;
                }
                x = 2 * x + ((bits >> --left) & 1);
            }
            return x;
        };
        size_t pos = 0;
        while (pos < out.size())
        {
            int node = child[root];
            while (node < nodes)
                node = child[node + read(1)];
            int s = node - nodes;
            update(s);
            if (s < 256)
            {
                out[pos++] = BYTE(s);
                continue;
            }
            int prefix = read(3), base = 0;
            constexpr int counts[] = {1, 3, 8, 12, 24, 16};
            for (int count : counts)
            {
                if (prefix < count)
                    break;
                prefix = (prefix - count) * 2 + read(1);
                base += count;
            }
            int distance = 1 + 64 * (base + prefix) + read(6), len = s - 253;
            if (distance > 4096 || pos + len > out.size())
                throw "LH1 match";
            while (len--)
            {
                out[pos] = pos < distance ? 32 : out[pos - distance];
                ++pos;
            }
        }
    }
};
bool extractLH1(const Path &path, unsigned index, Bytes &dst)
{
    std::ifstream f(path, std::ios::binary);
    for (unsigned i = 0; i <= index; ++i)
    {
        int len = f.get(), sum = f.get();
        if (len < 23 || sum < 0)
            return false;
        Bytes h(len);
        if (!f.read((char *)h.data(), len) || h[18] != 0)
            return false;
        BYTE check = 0;
        for (BYTE v : h)
            check += v;
        if (check != sum)
            return false;
        auto u32 = [&](int j) {
            unsigned v = 0;
            for (int k = 3; k >= 0; --k)
                v = (v << 8) | h[j + k];
            return v;
        };
        unsigned packed = u32(5);
        if (i != index)
        {
            f.seekg(packed, std::ios::cur);
            continue;
        }
        if (memcmp(h.data(), "-lh1-", 5) || u32(9) != dst.size())
            return false;
        int crc = 20 + h[19];
        if (crc + 2 > len)
            return false;
        LH1().decode(f, packed, dst);
        return lhaCRC(dst.data(), dst.size()) == h[crc] + 256 * h[crc + 1];
    }
    return false;
}
