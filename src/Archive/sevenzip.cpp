#include "sevenzip.h"
#include "legacy.h"
constexpr GUID MakeIID(uint8_t group, uint8_t sub)
{
    return GUID{0x23170F69, 0x40C1, 0x278A, {0x00, 0x00, 0x00, group, 0x00, sub, 0x00, 0x00}};
}
const GUID IID_ISequentialInStream = MakeIID(0x03, 0x01);
const GUID IID_ISequentialOutStream = MakeIID(0x03, 0x02);
const GUID IID_IInStream = MakeIID(0x03, 0x03);
const GUID IID_IProgress = MakeIID(0x00, 0x05);
const GUID IID_IArchiveOpenCallback = MakeIID(0x06, 0x10);
const GUID IID_IArchiveExtractCallback = MakeIID(0x06, 0x20);
const GUID IID_IInArchive = MakeIID(0x06, 0x60);
const GUID IID_ICryptoGetTextPassword = MakeIID(0x05, 0x10);
#include <fstream>

struct ICryptoGetTextPassword : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE CryptoGetTextPassword(BSTR *password) = 0;
};

using Int32 = int32_t;
using Int64 = int64_t;

struct ISequentialInStream : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Read(void *data, UInt32 size, UInt32 *processed) = 0;
};
struct IInStream : ISequentialInStream
{
    virtual HRESULT STDMETHODCALLTYPE Seek(Int64 offset, UInt32 origin, UInt64 *newPos) = 0;
};
struct ISequentialOutStream : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Write(const void *data, UInt32 size, UInt32 *processed) = 0;
};
struct IProgress : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE SetTotal(UInt64 total) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64 *completeValue) = 0;
};
struct IArchiveOpenCallback : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE SetTotal(const UInt64 *files, const UInt64 *bytes) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64 *files, const UInt64 *bytes) = 0;
};
struct IArchiveExtractCallback : IProgress
{
    virtual HRESULT STDMETHODCALLTYPE GetStream(UInt32 index, ISequentialOutStream **outStream,
                                                Int32 askExtractMode) = 0;
    virtual HRESULT STDMETHODCALLTYPE PrepareOperation(Int32 askExtractMode) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetOperationResult(Int32 opRes) = 0;
};
struct IInArchive : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Open(IInStream *stream, const UInt64 *maxCheckStartPosition,
                                           IArchiveOpenCallback *cb) = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfItems(UInt32 *numItems) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProperty(UInt32 index, PROPID propID, PROPVARIANT *value) = 0;
    virtual HRESULT STDMETHODCALLTYPE Extract(const UInt32 *indices, UInt32 numItems, Int32 testMode,
                                              IArchiveExtractCallback *cb) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetArchiveProperty(PROPID propID, PROPVARIANT *value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfProperties(UInt32 *numProps) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyInfo(UInt32 index, BSTR *name, PROPID *propID, VARTYPE *varType) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetNumberOfArchiveProperties(UInt32 *numProps) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetArchivePropertyInfo(UInt32 index, BSTR *name, PROPID *propID,
                                                             VARTYPE *varType) = 0;
};

// アイテムのプロパティ ID
enum : PROPID
{
    kpidPath = 3,
    kpidIsDir = 6,
    kpidSize = 7,
    kpidMTime = 12,
    kpidSolid = 13,
    kpidEncrypted = 15
};
// ハンドラ(形式)のプロパティ ID
enum : PROPID
{
    kHName = 0,
    kHClassID = 1,
    kHExtension = 2
};
enum : Int32
{
    kExtract = 0
};

using CreateObjectFn = HRESULT(WINAPI *)(const GUID *clsid, const GUID *iid, void **out);
using GetNumberOfFormatsFn = HRESULT(WINAPI *)(UInt32 *num);
using GetHandlerProperty2Fn = HRESULT(WINAPI *)(UInt32 index, PROPID propID, PROPVARIANT *value);

// Synchronous COM adapters. The caller owns them through Close and Release.
#define ADAPTER(id, base, extra)                                                                                       \
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID ri, void **p) override                                             \
    {                                                                                                                  \
        *p = nullptr;                                                                                                  \
        if (ri != IID_IUnknown && ri != id && ri != extra)                                                             \
            return E_NOINTERFACE;                                                                                      \
        *p = static_cast<base *>(this);                                                                                \
        AddRef();                                                                                                      \
        return S_OK;                                                                                                   \
    }                                                                                                                  \
    ULONG STDMETHODCALLTYPE AddRef() override                                                                          \
    {                                                                                                                  \
        return 2;                                                                                                      \
    }                                                                                                                  \
    ULONG STDMETHODCALLTYPE Release() override                                                                         \
    {                                                                                                                  \
        return 1;                                                                                                      \
    }

struct Input : IInStream
{
    std::ifstream f;
    Int64 prefix = 0;
    const Bytes *memory = nullptr;
    UInt64 cursor = 0;
    explicit Input(const Bytes &data) : memory(&data)
    {
        if (data.size() >= 8 && data[0] == 0x1a && !memcmp(data.data() + 3, "-lh", 3) && data[7] == '-')
            prefix = 1;
        cursor = prefix;
    }
    Input(const Path &path) : f(path, std::ios::binary)
    {
        // Some DOS distributions have a single text EOF before the LHA header.
        char head[8]{};
        if (f.read(head, sizeof head) && head[0] == 0x1a && !memcmp(head + 3, "-lh", 3) && head[7] == '-')
            prefix = 1;
        Seek(0, 0, nullptr);
    }
    ADAPTER(IID_IInStream, IInStream, IID_ISequentialInStream)
    HRESULT Read(void *p, UInt32 n, UInt32 *got) override
    {
        if (memory)
        {
            std::size_t count = cursor < memory->size() ? std::min<std::size_t>(n, memory->size() - cursor) : 0;
            if (count)
                memcpy(p, memory->data() + cursor, count);
            if (got)
                *got = UInt32(count);
            cursor += count;
            return S_OK;
        }
        f.read((char *)p, n);
        if (got)
            *got = (UInt32)f.gcount();
        return f.bad() ? E_FAIL : S_OK;
    }
    HRESULT Seek(Int64 off, UInt32 origin, UInt64 *pos) override
    {
        if (origin > 2)
            return E_INVALIDARG;
        if (memory)
        {
            Int64 base = origin == 0 ? prefix : origin == 1 ? Int64(cursor) : Int64(memory->size());
            if (off < prefix - base || off > INT64_MAX - base)
                return E_INVALIDARG;
            cursor = UInt64(base + off);
            if (pos)
                *pos = cursor - prefix;
            return S_OK;
        }
        f.clear();
        if (origin == 0)
        {
            if (off < 0 || off > INT64_MAX - prefix)
                return E_INVALIDARG;
            off += prefix;
        }
        f.seekg(off, origin == 0 ? std::ios::beg : origin == 1 ? std::ios::cur : std::ios::end);
        if (!f || Int64(f.tellg()) < prefix)
            return E_FAIL;
        if (pos)
            *pos = Int64(f.tellg()) - prefix;
        return S_OK;
    }
};
struct Output : ISequentialOutStream
{
    Bytes data;
    std::size_t used = 0;
    ADAPTER(IID_ISequentialOutStream, ISequentialOutStream, IID_ISequentialOutStream)
    HRESULT Write(const void *p, UInt32 n, UInt32 *done) override
    {
        if (n > data.size() - used)
            return E_FAIL;
        memcpy(data.data() + used, p, n);
        used += n;
        if (done)
            *done = n;
        return S_OK;
    }
};
struct Callback : IArchiveExtractCallback
{
    Output out;
    int result = -1;
    ADAPTER(IID_IArchiveExtractCallback, IArchiveExtractCallback, IID_IProgress)
    HRESULT SetTotal(UInt64) override
    {
        return S_OK;
    }
    HRESULT SetCompleted(const UInt64 *) override
    {
        return S_OK;
    }
    HRESULT GetStream(UInt32, ISequentialOutStream **p, Int32 mode) override
    {
        *p = mode ? nullptr : &out;
        return S_OK;
    }
    HRESULT PrepareOperation(Int32) override
    {
        return S_OK;
    }
    HRESULT SetOperationResult(Int32 r) override
    {
        result = r;
        return S_OK;
    }
};
#undef ADAPTER
struct Archive::Impl
{
    Input input;
    Callback cb;
    IInArchive *ar = nullptr;
    Impl(const Path &p) : input(p)
    {
        open();
    }
    Impl(const Bytes &data) : input(data)
    {
        open();
    }
    void open()
    {
        static HMODULE dll = [] {
            auto h = LoadLibraryExW((root / L"7z.dll").c_str(), nullptr,
                                    LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!h)
                h = LoadLibraryW(L"C:/Program Files/7-Zip/7z.dll");
            return h;
        }();
        if (!dll)
            throw "7z.dll";
        auto create = (CreateObjectFn)GetProcAddress(dll, "CreateObject");
        if (!create)
            throw "7z.dll";
        for (BYTE fmt : {6, 1, 7})
        {
            GUID cls = {0x23170F69, 0x40C1, 0x278A, {0x10, 0, 0, 1, 0x10, fmt, 0, 0}};
            input.Seek(0, 0, nullptr);
            if (create(&cls, &IID_IInArchive, (void **)&ar) != S_OK)
                continue;
            if (ar->Open(&input, nullptr, nullptr) == S_OK)
                return;
            ar->Release();
            ar = nullptr;
        }
        throw "archive";
    }
    ~Impl()
    {
        ar->Close();
        ar->Release();
    }
};

Archive::Archive(const Path &file) : impl(std::make_unique<Impl>(file))
{
}
Archive::Archive(const Bytes &data) : impl(std::make_unique<Impl>(data))
{
}
Archive::~Archive() = default;

UInt32 Archive::count() const
{
    UInt32 count = 0;
    if (impl->ar->GetNumberOfItems(&count) != S_OK || count > 100000)
        throw "archive items";
    return count;
}
std::wstring Archive::name(UInt32 i) const
{
    PROPVARIANT prop{};
    impl->ar->GetProperty(i, kpidPath, &prop);
    std::wstring name = prop.vt == VT_BSTR && prop.bstrVal ? prop.bstrVal : L"";
    PropVariantClear(&prop);
    return name;
}
UInt64 Archive::readableSize(UInt32 i) const
{
    PROPVARIANT prop{};
    impl->ar->GetProperty(i, kpidEncrypted, &prop);
    bool encrypted = prop.vt == VT_BOOL && prop.boolVal;
    PropVariantClear(&prop);
    if (encrypted)
        return 0;
    impl->ar->GetProperty(i, kpidSize, &prop);
    UInt64 size = prop.vt == VT_UI8 ? prop.uhVal.QuadPart : 0;
    PropVariantClear(&prop);
    return size;
}
Bytes Archive::extract(UInt32 index, UInt64 size, const Path *fallback)
{
    if (!size || size > limit)
        throw "entry size";
    impl->cb.out.data.resize(size);
    impl->cb.out.used = 0;
    impl->cb.result = -1;
    if (impl->ar->Extract(&index, 1, 0, &impl->cb) != S_OK || impl->cb.result || impl->cb.out.used != size)
        if (!fallback || !extractLH1(*fallback, index, impl->cb.out.data))
            throw "extract";
    return std::move(impl->cb.out.data);
}
