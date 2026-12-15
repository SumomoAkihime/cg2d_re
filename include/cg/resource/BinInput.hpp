#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace YAML { class Node; }

namespace cg::resource {

struct BinInput;

// 仅初始化阶段挂载。缺包时整套使用散档，已选包的读错不能落回散档。
bool MountBinPack(YAML::Node& config);
const std::string& BinPackStamp();
bool BinPackFailed();
bool RuntimePackMounted();
bool RuntimeSlotEnabled(std::size_t slot);
std::uint32_t RuntimeSlotCount(std::size_t slot);
std::uint32_t RuntimeSlotBase(std::size_t slot);
std::uint32_t RuntimeGraphicCapacity();
std::uint64_t RuntimeSectionSize(std::string_view name);
bool ReadRuntimeSection(std::string_view name, std::uint64_t offset, void* dest, std::size_t length);
// 预上传专用。只借用已完成的页，失败时丢弃整个输出区，不等待或发起读取。
bool TryCopyCachedRuntimeSection(std::string_view name, std::uint64_t offset,
    void* dest, std::size_t length) noexcept;

// 统计按包、按 128 KiB 页计数。peakPages 包括尚在读入的页，prefetchHits 只计首次实际使用。
struct RuntimePageCacheStats {
    std::uint64_t hits{}, demandReads{}, prefetchReads{}, prefetchHits{};
    std::uint64_t mapPrefetchReads{}, mapPrefetchHits{};
    std::uint64_t joined{}, skipped{}, cancelled{}, prefetchFailures{};
    std::size_t cachedPages{}, inFlightPages{}, queuedPages{}, peakPages{};
};

enum class PrefetchPriority : std::uint8_t { Animation, MapVisible, MapNearby };
void PrefetchRuntimeSection(std::string_view name, std::uint64_t offset, std::size_t length,
    PrefetchPriority priority = PrefetchPriority::Animation) noexcept;
RuntimePageCacheStats GetRuntimePageCacheStats() noexcept;
void ClearRuntimeMapPrefetch() noexcept;
void ClearRuntimePrefetch() noexcept; // 丢弃排队和在途的预取结果，保留已校验的缓存页。
void StopRuntimePrefetch() noexcept; // 关闭资源时收回线程，下次提交可重新启动。

BinInput* OpenBin(const wchar_t* path);
void CloseBin(BinInput* file);
int SeekBin(BinInput* file, std::int64_t offset, int origin);
std::int64_t TellBin(BinInput* file);
std::size_t ReadBin(void* dest, std::size_t size, std::size_t count, BinInput* file);

} // namespace cg::resource
