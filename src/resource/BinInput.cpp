#include "cg/resource/BinInput.hpp"
#include "cg/resource/HdOverlay.hpp"

#include "cg/core/m_log.hpp"
#include "cg/platform/Startup.hpp"
#include "cg/resource/ResourcePaths.hpp"
#include "cg/text/Encoding.hpp"

#include <windows.h>
#include <bcrypt.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <yaml-cpp/yaml.h>
#include <zstd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <thread>
#include <vector>

namespace cg::resource {
namespace {

static_assert(std::endian::native == std::endian::little);
constexpr std::size_t HeaderSize = 80;
constexpr std::size_t PageSize = 128 * 1024;
constexpr std::size_t PageRecordSize = 52;
constexpr std::size_t MaxPages = 1000000;
constexpr std::size_t CachePages = 128; // 含前后台在途页，每个包最多 16 MiB 解压区。
constexpr std::size_t PrefetchLimit = 32;
constexpr std::uint32_t Empty = 0xffffffffu;
constexpr const char* Roles[] = {"Graphic", "GraphicInfo", "Anime", "AnimeInfo", "Coordinate", "CoordinateInfo"};
constexpr std::string_view Sections[] = { "images", "pixels", "pixelData", "palettes", "paletteData",
    "mapNos", "palQueue", "animations", "actions", "frames", "coordinates", "manifest" };
using Bytes = std::vector<unsigned char>;
using Digest = std::array<unsigned char, 32>;
using File = std::unique_ptr<std::FILE, decltype(&std::fclose)>;
namespace fs = std::filesystem;

void Require(bool valid, const char* reason)
{
    if (!valid) throw std::runtime_error(reason);
}

void ReadAt(std::FILE* stream, std::uint64_t offset, std::span<unsigned char> bytes)
{
    Require(_fseeki64(stream, static_cast<std::int64_t>(offset), SEEK_SET) == 0
        && std::fread(bytes.data(), 1, bytes.size(), stream) == bytes.size(), "short read");
}

// 在同一个文件对象上重新打开独立游标。复制句柄会共享当前位置，按路径重开又可能读到另一版。
File OpenPrefetchStream(std::FILE* stream)
{
    const auto source = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stream)));
    Require(GetFileType(source) == FILE_TYPE_DISK, "independent prefetch stream unavailable");
    const auto handle = ReOpenFile(source, GENERIC_READ, FILE_SHARE_READ, FILE_FLAG_RANDOM_ACCESS);
    Require(handle != INVALID_HANDLE_VALUE, "prefetch stream unavailable");
    const int descriptor = _open_osfhandle(reinterpret_cast<std::intptr_t>(handle), _O_RDONLY | _O_BINARY);
    if (descriptor == -1) {
        CloseHandle(handle);
        throw std::runtime_error("prefetch descriptor unavailable");
    }
    File file(_fdopen(descriptor, "rb"), &std::fclose);
    if (!file) {
        _close(descriptor);
        throw std::runtime_error("prefetch file unavailable");
    }
    return file;
}

struct Sha256 {
    BCRYPT_ALG_HANDLE algorithm = nullptr;

    Sha256()
    {
        Require(BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM,
            nullptr, 0)), "SHA-256 unavailable");
    }
    ~Sha256() { BCryptCloseAlgorithmProvider(algorithm, 0); }
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;

    Digest Hash(std::span<unsigned char> bytes, std::span<unsigned char> tail = {}) const
    {
        BCRYPT_HASH_HANDLE handle = nullptr;
        Require(BCRYPT_SUCCESS(BCryptCreateHash(algorithm, &handle, nullptr, 0, nullptr, 0, 0)), "SHA-256 init");
        Digest digest {};
        const bool ok = (bytes.empty() || BCRYPT_SUCCESS(BCryptHashData(handle, bytes.data(),
                static_cast<ULONG>(bytes.size()), 0)))
            && (tail.empty() || BCRYPT_SUCCESS(BCryptHashData(handle, tail.data(), static_cast<ULONG>(tail.size()), 0)))
            && BCRYPT_SUCCESS(BCryptFinishHash(handle, digest.data(), static_cast<ULONG>(digest.size()), 0));
        BCryptDestroyHash(handle);
        Require(ok, "SHA-256 failed");
        return digest;
    }
};

struct Cursor {
    std::span<const unsigned char> remaining;

    template<typename T> T Take()
    {
        Require(remaining.size() >= sizeof(T), "truncated record");
        T value;
        std::memcpy(&value, remaining.data(), sizeof(value));
        remaining = remaining.subspan(sizeof(value));
        return value;
    }
};

struct PathLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const
    {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

std::wstring Key(std::wstring name)
{
    std::replace(name.begin(), name.end(), L'\\', L'/');
    while (name.starts_with(L"./")) name.erase(0, 2);
    return name;
}

struct Entry {
    std::wstring name;
    std::uint64_t size;
    Digest digest;
    std::size_t firstPage = 0;
};

Entry ReadEntry(Cursor& cursor)
{
    const auto length = cursor.Take<std::uint32_t>();
    const auto size = cursor.Take<std::uint64_t>();
    const auto digest = cursor.Take<Digest>();
    Require(length > 0 && length <= 4096 && length <= cursor.remaining.size()
        && size <= MaxPages * PageSize, "invalid file record");
    const std::string_view name(reinterpret_cast<const char*>(cursor.remaining.data()), length);
    Require(name.find_first_of("\\:<>\"|?*") == name.npos && !name.starts_with('/')
        && !name.ends_with('/') && name.find("//") == name.npos && name.find("./") == name.npos
        && name.find(" /") == name.npos && name.back() != '.' && name.back() != ' '
        && std::none_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; }), "invalid file path");
    cursor.remaining = cursor.remaining.subspan(length);
    return { text::FromUtf8Wide(name), size, digest };
}

// 只从本机实际配置目录枚举依赖，目录中的字符串不能指定任意外部读取路径。
void CheckDependencies(Cursor& cursor, std::uint32_t count, const Sha256& sha, YAML::Node& config)
{
    std::map<std::wstring, fs::path, PathLess> paths;
    paths.emplace(L"cgmsv.yml", L"cgmsv.yml");
    const fs::path dbf = fs::path(platform::gDataPath) / L"CGLoadSpr.dbf";
    if (fs::exists(dbf)) paths.emplace(L"data/CGLoadSpr.dbf", dbf);
    const fs::path palettes = fs::path(gBinPath) / L"pal";
    if (fs::exists(palettes)) {
        for (const auto& item : fs::directory_iterator(palettes)) {
            if (_wcsicmp(item.path().extension().c_str(), L".cgp") == 0) {
                paths.emplace(L"bin/pal/" + item.path().filename().wstring(), item.path());
            }
        }
    }
    Require(paths.size() == count, "external dependency list changed");
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto entry = ReadEntry(cursor);
        const auto actual = paths.find(entry.name);
        Require(actual != paths.end() && (i != 0 || entry.name == L"cgmsv.yml")
            && entry.size <= 16 * 1024 * 1024 && fs::file_size(actual->second) == entry.size,
            "external dependency missing or invalid");
        const File stream(_wfopen(actual->second.c_str(), L"rb"), &std::fclose);
        Require(stream != nullptr, "external file open failed");
        Bytes data(static_cast<std::size_t>(entry.size));
        if (!data.empty()) ReadAt(stream.get(), 0, data);
        if (sha.Hash(data) != entry.digest) {
            m_log_iw(L"资源包依赖不匹配：%ls\n", entry.name.c_str());
            throw std::runtime_error("external file digest mismatch");
        }
        if (i == 0) config = YAML::Load(std::string(data.begin(), data.end()));
        paths.erase(actual);
    }
}

struct Page {
    std::uint64_t offset;
    std::uint32_t stored;
    std::uint32_t raw;
    std::uint32_t codec;
    Digest digest;
    std::uint16_t slot = CachePages;
};

struct CachedPage {
    std::unique_ptr<unsigned char[]> bytes;
    std::size_t index = MaxPages;
    std::uint64_t lastUse = 0;
    bool loading = false;
    bool prefetched = false;
    bool mapPrefetch = false;
};

struct Pack {
    struct Slot {
        std::uint32_t enabled;
        std::uint32_t count;
        std::uint32_t base;
    };
    File stream;
    Sha256 sha;
    std::string stamp;
    std::vector<Entry> files;
    std::map<std::wstring, std::uint32_t, PathLess> lookup;
    std::map<std::string_view, std::size_t, std::less<>> sections;
    std::vector<Slot> slots;
    std::uint32_t capacity = 0;
    std::vector<Page> pages;
    std::atomic_bool failed = false;

    // 同步读独占原文件、压缩区和摘要提供程序，后台线程各自持有一份。
    std::mutex mutex;
    std::condition_variable changed;
    Bytes compressed;
    std::array<CachedPage, CachePages> cache;
    std::uint64_t sequence = 0;
    bool demandBusy = false;
    std::size_t waiting = 0;
    RuntimePageCacheStats stats;

    struct Hint {
        std::size_t index;
        PrefetchPriority priority;
    };
    std::array<Hint, PrefetchLimit> queue{};
    std::size_t mapAdmissions = 0;
    std::size_t prefetchInFlight = MaxPages;
    PrefetchPriority inFlightPriority{};
    bool cancelInFlight = false;
    bool demandJoined = false;
    bool stopping = false;
    bool retired = false;
    bool unavailable = false;
    std::mutex stopMutex;
    std::thread worker;

    explicit Pack(File input) : stream(std::move(input)) {}
    ~Pack() { StopPrefetch(true); }

    void ReadRuntimeSlots(Cursor& cursor, std::uint32_t slotCount, bool withBindings)
    {
        Require(files.size() == std::size(Sections) + (withBindings ? 1u : 0u), "invalid section count");
        for (const auto name : Sections) {
            const auto found = lookup.find(text::FromUtf8Wide(name));
            Require(found != lookup.end(), "missing runtime section");
            sections.emplace(name, found->second);
        }
        std::uint64_t privateCount = 0;
        if (withBindings) {
            const auto found = lookup.find(L"bindings");
            Require(found != lookup.end(), "missing animation bindings");
            const auto bytes = files[found->second].size;
            Require(bytes && bytes % 16 == 0, "invalid animation binding size");
            privateCount = bytes / 16;
            sections.emplace("bindings", found->second);
        }
        const auto manifestSize = files[sections.at("manifest")].size;
        Require(manifestSize > 0 && manifestSize <= 1024 * 1024, "invalid build manifest");
        std::uint64_t base = 0;
        for (std::uint32_t slot = 0; slot < slotCount; ++slot) {
            const auto row = cursor.Take<Slot>();
            const auto bound = cursor.Take<std::uint32_t>();
            Require(cursor.Take<std::uint64_t>() == 0 && row.enabled <= 1 && (row.enabled || !row.count)
                && row.base == base && bound <= 16777216 && (!slot || capacity == bound), "invalid runtime slot");
            slots.push_back(row);
            capacity = bound;
            base += static_cast<std::uint64_t>(row.count) + 1;
        }
        Require(base + std::max(10u, slotCount) - slotCount + privateCount <= capacity, "invalid graphic capacity");
    }

    void Load(YAML::Node& config, bool runtime)
    {
        std::array<unsigned char, HeaderSize> header {};
        ReadAt(stream.get(), 0, header);
        Cursor h { header };
        const auto magic = h.Take<std::array<char, 8>>();
        const std::string_view signature(magic.data(), magic.size());
        const bool withBindings = runtime && signature == "CGRUNP02";
        Require((withBindings || signature == (runtime ? "CGRUNP01" : "CGBINP01"))
            && h.Take<std::uint32_t>() == (withBindings ? 2u : 1u)
            && h.Take<std::uint32_t>() == PageSize, "unknown pack version");
        const auto offset = h.Take<std::uint64_t>();
        const auto size = h.Take<std::uint64_t>();
        const auto fileCount = h.Take<std::uint32_t>();
        const auto depCount = h.Take<std::uint32_t>();
        const auto slotCount = h.Take<std::uint32_t>();
        const auto pageCount = h.Take<std::uint32_t>();
        const auto digest = h.Take<Digest>();
        Require(_fseeki64(stream.get(), 0, SEEK_END) == 0 && _ftelli64(stream.get()) >= 0
            && static_cast<std::uint64_t>(_ftelli64(stream.get())) == size && offset >= HeaderSize
            && offset < size && size - offset <= 64 * 1024 * 1024 && fileCount && fileCount <= 192
            && depCount && depCount <= 1024 && slotCount && slotCount <= BinLoaderMaxGroups
            && pageCount <= MaxPages, "invalid pack size or count");
        Bytes directory(static_cast<std::size_t>(size - offset));
        ReadAt(stream.get(), offset, directory);
        Require(sha.Hash(std::span(header).first(48), directory) == digest, "directory digest mismatch");
        for (const auto byte : digest) stamp += std::format("{:02x}", byte);
        Cursor cursor { directory };
        for (std::uint32_t i = 0; i < fileCount; ++i) {
            auto entry = ReadEntry(cursor);
            Require((runtime || _wcsicmp(fs::path(entry.name).extension().c_str(), L".bin") == 0)
                && lookup.emplace(entry.name, i).second, "duplicate or invalid resource name");
            files.push_back(std::move(entry));
        }
        CheckDependencies(cursor, depCount, sha, config);
        const YAML::Node sets = config["BinLoader"];
        Require(sets.IsSequence() && sets.size() == slotCount
            && cursor.remaining.size() == slotCount * 24 + pageCount * PageRecordSize, "invalid slot table");
        if (runtime) ReadRuntimeSlots(cursor, slotCount, withBindings);
        std::vector<bool> used(fileCount, runtime);
        for (std::size_t slot = 0; !runtime && slot < slotCount; ++slot) {
            const YAML::Node group = sets[slot];
            bool data = false;
            for (std::size_t role = 0; role < std::size(Roles); ++role) {
                const auto id = cursor.Take<std::uint32_t>();
                const auto path = Key(text::FromUtf8Wide(group[Roles[role]].as<std::string>("")));
                if (role % 2 == 0) data = id != Empty;
                Require(data == (id != Empty), "unpaired Bin role");
                if (id == Empty) {
                    Require(path.empty(), "missing Bin role");
                } else {
                    const auto found = lookup.find(path);
                    Require(found != lookup.end() && found->second == id, "slot path mismatch");
                    used[id] = true;
                }
            }
        }
        Require(std::find(used.begin(), used.end(), false) == used.end(), "unbound file");
        pages.reserve(pageCount);
        std::uint64_t next = HeaderSize;
        for (auto& entry : files) {
            entry.firstPage = pages.size();
            for (std::uint64_t pos = 0; pos < entry.size; pos += PageSize) {
                Page page { cursor.Take<std::uint64_t>(), cursor.Take<std::uint32_t>(),
                    cursor.Take<std::uint32_t>(), cursor.Take<std::uint32_t>(), cursor.Take<Digest>() };
                Require((runtime || page.offset == next) && page.raw == std::min<std::uint64_t>(PageSize, entry.size - pos)
                    && page.stored && page.codec <= 1
                    && (page.codec == 0 ? page.stored == page.raw : page.stored < page.raw)
                    && page.offset >= HeaderSize && page.offset <= offset && page.stored <= offset - page.offset,
                    "invalid page range");
                next += page.stored;
                pages.push_back(page);
            }
        }
        Require(cursor.remaining.empty() && next == offset, "incomplete page table");
        if (runtime) {
            // 不同逻辑段边编译边落盘，按物理地址核对覆盖范围，不改变段内页序。
            std::vector<const Page*> order;
            order.reserve(pages.size());
            for (const auto& page : pages) order.push_back(&page);
            std::sort(order.begin(), order.end(), [](const Page* a, const Page* b) { return a->offset < b->offset; });
            next = HeaderSize;
            for (const auto* page : order) {
                Require(page->offset == next, "overlapping or missing runtime page");
                next += page->stored;
            }
        }
    }

    // 以下槽位操作均在 mutex 内。先从空闲或最久未使用的槽中预留一页，加载期间禁止逐出。
    CachedPage& Reserve(std::size_t index)
    {
        CachedPage* selected = nullptr;
        for (auto& candidate : cache) {
            if (candidate.loading) continue;
            if (!selected || candidate.lastUse < selected->lastUse) selected = &candidate;
            if (candidate.index == MaxPages) break;
        }
        // 仅一个同步读和一个后台读可在途，始终有可选槽位。
        if (selected->index != MaxPages) {
            pages[selected->index].slot = CachePages;
            --stats.cachedPages;
        }
        selected->index = index;
        selected->loading = true;
        pages[index].slot = static_cast<std::uint16_t>(selected - cache.data());
        ++stats.inFlightPages;
        stats.peakPages = std::max(stats.peakPages, stats.inFlightPages + stats.cachedPages);
        return *selected;
    }

    void Finish(CachedPage& slot, bool valid, bool prefetched)
    {
        --stats.inFlightPages;
        slot.loading = false;
        slot.prefetched = prefetched && valid;
        if (valid) {
            ++stats.cachedPages;
            slot.lastUse = ++sequence;
        } else {
            pages[slot.index].slot = CachePages;
            slot.index = MaxPages;
            slot.lastUse = 0;
        }
        changed.notify_all();
    }

    // 仅在调用方已独占该槽时使用。磁盘读取、校验、分配及解压都不持有缓存锁。
    void Decode(CachedPage& slot, std::FILE* input, Bytes& source, const Sha256& verifier)
    {
        const auto& page = pages[slot.index];
        source.resize(page.stored);
        ReadAt(input, page.offset, source);
        Require(verifier.Hash(source) == page.digest, "page digest mismatch");
        if (!slot.bytes) slot.bytes = std::make_unique_for_overwrite<unsigned char[]>(PageSize);
        if (page.codec == 0) {
            std::memcpy(slot.bytes.get(), source.data(), page.raw);
        } else {
            const auto length = ZSTD_decompress(slot.bytes.get(), page.raw, source.data(), page.stored);
            Require(!ZSTD_isError(length) && length == page.raw, "Zstd page decode failed");
        }
    }

    auto FindQueued(std::size_t index)
    {
        const auto end = queue.begin() + stats.queuedPages;
        return std::find_if(queue.begin(), end, [index](const Hint& hint) { return hint.index == index; });
    }

    void RemoveQueued(std::size_t index)
    {
        const auto end = queue.begin() + stats.queuedPages;
        const auto found = FindQueued(index);
        if (found == end) return;
        std::move(found + 1, end, found);
        --stats.queuedPages;
    }

    // 同级按提交顺序。动作可接管地图候选，队列满时优先保留高优先级页。
    void Enqueue(Hint hint)
    {
        const auto found = FindQueued(hint.index);
        if (found != queue.begin() + stats.queuedPages) {
            if (found->priority <= hint.priority) {
                ++stats.skipped;
                return;
            }
            RemoveQueued(hint.index);
        } else {
            const bool map = hint.priority != PrefetchPriority::Animation;
            if ((map && mapAdmissions == PrefetchLimit)
                || (stats.queuedPages == PrefetchLimit && queue.back().priority <= hint.priority)) {
                ++stats.skipped;
                return;
            }
            if (stats.queuedPages == PrefetchLimit) {
                --stats.queuedPages;
                ++stats.cancelled;
            }
            // 即使工作线程提前消费了队列，每个地图窗口也最多接收 32 个新页。
            if (map) ++mapAdmissions;
        }
        const auto end = queue.begin() + stats.queuedPages;
        const auto position = std::find_if(queue.begin(), end,
            [hint](const Hint& other) { return other.priority > hint.priority; });
        std::move_backward(position, end, end + 1);
        *position = hint;
        ++stats.queuedPages;
    }

    void ReadPage(std::size_t index, std::size_t within, std::span<unsigned char> output)
    {
        std::unique_lock lock(mutex);
        const auto& page = pages.at(index);
        Require(within <= page.raw && output.size() <= page.raw - within, "page read out of bounds");
        bool joined = false;
        for (;;) {
            Require(!retired && !failed, "pack closed or unreadable");
            if (page.slot != CachePages) {
                auto& hit = cache[page.slot];
                if (!hit.loading) {
                    ++stats.hits;
                    if (hit.prefetched) {
                        ++stats.prefetchHits;
                        if (hit.mapPrefetch) ++stats.mapPrefetchHits;
                        hit.prefetched = false;
                    }
                    hit.lastUse = ++sequence;
                    std::memcpy(output.data(), hit.bytes.get() + within, output.size());
                    return;
                }
                if (!joined) {
                    ++stats.joined;
                    joined = true;
                }
                if (index == prefetchInFlight) {
                    demandJoined = true;
                    cancelInFlight = false;
                }
            } else if (!demandBusy) {
                RemoveQueued(index);
                auto& slot = Reserve(index);
                demandBusy = true;
                ++stats.demandReads;
                lock.unlock();
                try {
                    Decode(slot, stream.get(), compressed, sha);
                } catch (...) {
                    lock.lock();
                    failed = true;
                    demandBusy = false;
                    Finish(slot, false, false);
                    throw;
                }
                lock.lock();
                demandBusy = false;
                Finish(slot, !retired, false);
                Require(!retired, "pack closed");
                std::memcpy(output.data(), slot.bytes.get() + within, output.size());
                return;
            }
            ++waiting;
            changed.wait(lock);
            --waiting;
            if (!waiting) changed.notify_all();
        }
    }

    void ClearQueue(bool mapOnly = false)
    {
        if (!demandJoined && (!mapOnly || inFlightPriority != PrefetchPriority::Animation)) {
            cancelInFlight = true;
        }
        mapAdmissions = 0;
        while (stats.queuedPages && (!mapOnly || queue[stats.queuedPages - 1].priority != PrefetchPriority::Animation)) {
            --stats.queuedPages;
            ++stats.cancelled;
        }
        changed.notify_all();
    }

    void PrefetchLoop() noexcept
    {
        try {
            auto background = OpenPrefetchStream(stream.get());
            Sha256 verifier;
            Bytes source;
            std::unique_lock lock(mutex);
            while (!stopping) {
                changed.wait(lock, [&] {
                    return stopping || (!failed && !demandBusy && !waiting && stats.queuedPages);
                });
                if (stopping) break;
                const auto [index, priority] = queue.front();
                RemoveQueued(index);
                prefetchInFlight = index;
                inFlightPriority = priority;
                cancelInFlight = false;
                demandJoined = false;
                auto& slot = Reserve(index);
                slot.mapPrefetch = priority != PrefetchPriority::Animation;
                if (slot.mapPrefetch) ++stats.mapPrefetchReads;
                ++stats.prefetchReads;
                lock.unlock();
                bool ok = true;
                try {
                    Decode(slot, background.get(), source, verifier);
                } catch (...) {
                    // 只放弃本次候选。若前台需要这页，将从原句柄重新读取并独立判错。
                    ok = false;
                }
                lock.lock();
                if (!ok) ++stats.prefetchFailures;
                if (cancelInFlight || retired) ++stats.cancelled;
                prefetchInFlight = MaxPages;
                Finish(slot, ok && !cancelInFlight && !retired && !failed, true);
            }
        } catch (...) {
            std::lock_guard lock(mutex);
            ++stats.prefetchFailures;
            unavailable = true;
            ClearQueue();
        }
    }

    void Prefetch(std::size_t first, std::size_t count, PrefetchPriority priority) noexcept
    {
        std::lock_guard lock(mutex);
        if (retired || stopping || unavailable || failed) return;
        const auto candidates = std::min(count, PrefetchLimit);
        stats.skipped += count - candidates;
        for (std::size_t i = 0; i < candidates; ++i) {
            const auto index = first + i;
            const auto slot = pages[index].slot;
            if (slot != CachePages && cache[slot].loading) {
                // 新场景仍需要这个包中的同一页，可接管尚未完成的旧候选。
                if (index == prefetchInFlight) {
                    inFlightPriority = cancelInFlight ? priority : std::min(inFlightPriority, priority);
                    cancelInFlight = false;
                }
                ++stats.joined;
            } else if (slot != CachePages) {
                ++stats.skipped;
            } else {
                Enqueue({ index, priority });
            }
        }
        if (!stats.queuedPages) return;
        if (!worker.joinable()) {
            try {
                worker = std::thread(&Pack::PrefetchLoop, this);
            } catch (...) {
                ++stats.prefetchFailures;
                unavailable = true;
                ClearQueue();
                return;
            }
        }
        changed.notify_all();
    }

    void StopPrefetch(bool retire) noexcept
    {
        // join 不持有缓存锁。停止期间提交者直接丢弃候选，无需等待 I/O。
        std::lock_guard control(stopMutex);
        {
            std::lock_guard lock(mutex);
            if (retire) retired = true;
            stopping = true;
            ClearQueue();
        }
        if (worker.joinable()) worker.join();
        std::lock_guard lock(mutex);
        stopping = false;
        unavailable = false;
    }
};

std::atomic<std::shared_ptr<Pack>> mounted;
std::atomic_bool mountFailed = false;

} // namespace

struct BinInput {
    File loose { nullptr, &std::fclose };
    std::shared_ptr<Pack> pack;
    const Entry* entry = nullptr;
    std::int64_t position = 0;
};

bool MountBinPack(YAML::Node& config)
{
    static std::mutex mounting;
    std::lock_guard lock(mounting);
    mountFailed = true;
    if (auto old = mounted.exchange(nullptr); old && !old->slots.empty()) old->StopPrefetch(true);
    const auto runtimeAttributes = GetFileAttributesW(L"base.cgrun");
    const bool runtime = runtimeAttributes != INVALID_FILE_ATTRIBUTES || GetLastError() != ERROR_FILE_NOT_FOUND;
    const auto* name = runtime ? L"base.cgrun" : L"base.cgpack";
    try {
        if (!runtime && GetFileAttributesW(name) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) {
            mountFailed = false;
            return true;
        }
        File stream(_wfsopen(name, L"rb", _SH_DENYWR), &std::fclose);
        Require(stream != nullptr, "open failed");
        auto pack = std::make_shared<Pack>(std::move(stream));
        pack->Load(config, runtime);
        mounted.store(std::move(pack));
        mountFailed = false;
        return true;
    } catch (const std::exception& error) {
        m_log_iw(L"%ls 加载失败：%hs\n", name, error.what());
        return false;
    }
}

bool BinPackFailed()
{
    const auto pack = mounted.load();
    return pack ? pack->failed.load() : mountFailed.load();
}

bool RuntimePackMounted()
{
    const auto pack = mounted.load();
    return pack && !pack->slots.empty();
}

bool RuntimeSlotEnabled(std::size_t slot)
{
    const auto pack = mounted.load();
    return pack && pack->slots.at(slot).enabled != 0;
}

std::uint32_t RuntimeSlotCount(std::size_t slot)
{
    const auto pack = mounted.load();
    return pack ? pack->slots.at(slot).count : 0;
}

std::uint32_t RuntimeSlotBase(std::size_t slot)
{
    const auto pack = mounted.load();
    return pack ? pack->slots.at(slot).base : 0;
}

std::uint32_t RuntimeGraphicCapacity()
{
    const auto pack = mounted.load();
    return pack ? pack->capacity : 0;
}

static const Entry* RuntimeEntry(const std::shared_ptr<Pack>& pack, std::string_view name)
{
    if (!pack) return nullptr;
    const auto it = pack->sections.find(name);
    return it != pack->sections.end() ? &pack->files[it->second] : nullptr;
}

std::uint64_t RuntimeSectionSize(std::string_view name)
{
    const auto pack = mounted.load();
    const auto* entry = RuntimeEntry(pack, name);
    return entry ? entry->size : UINT64_MAX;
}

bool ReadRuntimeSection(std::string_view name, std::uint64_t offset, void* dest, std::size_t length)
{
    const auto pack = mounted.load();
    const auto* entry = RuntimeEntry(pack, name);
    if (!entry || offset > entry->size || length > entry->size - offset || (length && !dest)) {
        if (pack) pack->failed = true;
        else mountFailed = true;
        m_log_iw(L"运行包读取越界，偏移 %llu，长度 %zu\n", offset, length);
        return false;
    }
    BinInput input;
    input.pack = pack;
    input.entry = entry;
    input.position = static_cast<std::int64_t>(offset);
    return !pack->failed && (!length || ReadBin(dest, 1, length, &input) == length);
}

bool TryCopyCachedRuntimeSection(std::string_view name, std::uint64_t offset,
    void* dest, std::size_t length) noexcept
{
    const auto pack = mounted.load();
    const auto* entry = RuntimeEntry(pack, name);
    if (!entry || offset > entry->size || length > entry->size - offset || (length && !dest)) return false;
    std::unique_lock lock(pack->mutex, std::try_to_lock);
    if (!lock || pack->retired || pack->failed) return false;
    auto* output = static_cast<unsigned char*>(dest);
    while (length) {
        const auto& page = pack->pages[entry->firstPage + offset / PageSize];
        if (page.slot == CachePages) return false;
        const auto& slot = pack->cache[page.slot];
        const auto within = static_cast<std::size_t>(offset % PageSize);
        if (slot.loading || within >= page.raw) return false;
        const auto size = std::min(length, page.raw - within);
        std::memcpy(output, slot.bytes.get() + within, size);
        offset += size;
        output += size;
        length -= size;
    }
    // 正式读图仍按实际命中更新 LRU 和预取命中计数。
    return true;
}

void PrefetchRuntimeSection(std::string_view name, std::uint64_t offset, std::size_t length,
    PrefetchPriority priority) noexcept
{
    const auto pack = mounted.load();
    const auto* entry = RuntimeEntry(pack, name);
    if (!entry || !length || offset > entry->size || length > entry->size - offset) return;
    const auto first = static_cast<std::size_t>(offset / PageSize);
    const auto last = static_cast<std::size_t>((offset + length - 1) / PageSize);
    pack->Prefetch(entry->firstPage + first, last - first + 1, priority);
}

RuntimePageCacheStats GetRuntimePageCacheStats() noexcept
{
    const auto pack = mounted.load();
    if (!pack || pack->slots.empty()) return {};
    std::lock_guard lock(pack->mutex);
    return pack->stats;
}

void ClearRuntimeMapPrefetch() noexcept
{
    const auto pack = mounted.load();
    if (!pack || pack->slots.empty()) return;
    std::lock_guard lock(pack->mutex);
    pack->ClearQueue(true);
}

void ClearRuntimePrefetch() noexcept
{
    const auto pack = mounted.load();
    if (!pack || pack->slots.empty()) return;
    std::lock_guard lock(pack->mutex);
    pack->ClearQueue();
}

void StopRuntimePrefetch() noexcept
{
    const auto pack = mounted.load();
    if (pack && !pack->slots.empty()) pack->StopPrefetch(false);
}

const std::string& BinPackStamp()
{
    // 返回引用不能借用正在被另一线程卸载的包，也不能用线程本地持有整个旧缓存。
    static thread_local std::string stamp;
    const auto pack = mounted.load();
    if (pack) stamp = pack->stamp;
    else stamp.clear();
    return stamp;
}

std::vector<std::uint8_t> ReadHdPayload()
{
    if (GetFileAttributesW(L"hd2x.cghd") == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) {
        return {};
    }
    File stream(_wfsopen(L"hd2x.cghd", L"rb", _SH_DENYWR), &std::fclose);
    Require(stream != nullptr, "cannot open hd2x.cghd");
    std::array<unsigned char, 80> header;
    ReadAt(stream.get(), 0, header);
    Cursor cursor{header};
    const auto magic = cursor.Take<std::array<char, 8>>();
    Require(std::string_view(magic.data(), magic.size()) == "CGHD2X01", "invalid overlay magic");
    std::string stamp;
    for (const auto byte : cursor.Take<Digest>()) stamp += std::format("{:02x}", byte);
    Require(RuntimePackMounted() && stamp == BinPackStamp(), "different base.cgrun");
    const auto raw = cursor.Take<std::uint32_t>();
    const auto stored = cursor.Take<std::uint32_t>();
    const auto digest = cursor.Take<Digest>();
    constexpr std::size_t maxRaw = 16 * 1024 * 1024 + 128 * 1024;
    Require(raw >= 28 && raw <= maxRaw && stored && stored <= 17 * 1024 * 1024
        && _fseeki64(stream.get(), 0, SEEK_END) == 0
        && _ftelli64(stream.get()) == static_cast<std::int64_t>(header.size() + stored),
        "invalid overlay size");
    Bytes compressed(stored);
    ReadAt(stream.get(), header.size(), compressed);
    Require(Sha256{}.Hash(std::span(header).first(48), compressed) == digest, "overlay digest mismatch");
    Bytes payload(raw);
    Require(ZSTD_decompress(payload.data(), raw, compressed.data(), stored) == raw, "overlay decode failed");
    return payload;
}

BinInput* OpenBin(const wchar_t* path)
{
    const auto pack = mounted.load();
    if (pack && !pack->slots.empty()) {
        pack->failed = true;
        m_log_iw(L"运行包模式禁止打开旧图档：%ls\n", path ? path : L"");
        return nullptr;
    }
    if (!path || !*path || (pack ? pack->failed.load() : mountFailed.load())) return nullptr;
    auto file = std::make_unique<BinInput>();
    if (pack) {
        const auto found = pack->lookup.find(Key(path));
        if (found == pack->lookup.end()) {
            pack->failed = true;
            m_log_iw(L"原画包缺少资源：%ls\n", path);
            return nullptr;
        }
        file->pack = pack;
        file->entry = &pack->files[found->second];
    } else {
        file->loose.reset(_wfopen(path, L"rb"));
        if (!file->loose) return nullptr;
    }
    return file.release();
}

void CloseBin(BinInput* file) { delete file; }

int SeekBin(BinInput* file, std::int64_t offset, int origin)
{
    if (!file) return -1;
    if (file->loose) return _fseeki64(file->loose.get(), offset, origin);
    const auto size = static_cast<std::int64_t>(file->entry->size);
    std::int64_t base = 0;
    if (origin == SEEK_CUR) base = file->position;
    else if (origin == SEEK_END) base = size;
    else if (origin != SEEK_SET) return -1;
    if (offset < -base || offset > size - base) return -1;
    file->position = base + offset;
    return 0;
}

std::int64_t TellBin(BinInput* file)
{
    if (!file) return -1;
    return file->loose ? _ftelli64(file->loose.get()) : file->position;
}

std::size_t ReadBin(void* dest, std::size_t size, std::size_t count, BinInput* file)
{
    if (!file || !dest || !size || !count || count > std::numeric_limits<std::size_t>::max() / size) return 0;
    if (file->loose) return std::fread(dest, size, count, file->loose.get());
    if (file->pack->failed) return 0;
    auto* output = static_cast<unsigned char*>(dest);
    const auto& entry = *file->entry;
    const auto start = static_cast<std::size_t>(file->position);
    const auto length = std::min<std::size_t>(size * count, entry.size - start);
    try {
        for (std::size_t done = 0; done < length; ) {
            const auto position = start + done;
            const auto within = position % PageSize;
            const auto amount = std::min(length - done, PageSize - within);
            file->pack->ReadPage(entry.firstPage + position / PageSize, within, {output + done, amount});
            done += amount;
        }
        file->position += static_cast<std::int64_t>(length);
        return length / size;
    } catch (const std::exception& error) {
        m_log_iw(L"资源包读取失败：%ls，偏移 %zu，%hs\n", entry.name.c_str(), start, error.what());
        file->pack->failed = true;
        return 0;
    }
}

} // namespace cg::resource
