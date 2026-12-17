#include "cg/platform/SdlAudioBackend.hpp"
#include "cg/platform/LegacyWavesReverb.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <new>
#include <string>
#include <utility>

namespace cg::platform {

struct SdlAudioBackend::Impl {
    struct Sample {
        SDL_AudioSpec spec {};
        Uint32 length = 0;
        SDL_AudioSpec mixSpec {};
        Uint8* pcmStereo = nullptr;
        std::size_t frames = 0;
    };

    // RMO01：固定64项；PCM只由此项拥有，references仅由业务线程在流锁外/内安全点更新。
    struct CachedSample {
        std::wstring path;
        Sample sample {};
        std::uint64_t lastUse = 0;
        std::size_t references = 0;
    };

    struct Channel {
        SDL_AudioStream* stream = nullptr;
        Sample* sample = nullptr;
        SDL_Semaphore* failureSignal = nullptr;
        std::size_t cursor = 0;
        std::size_t loopStart = 0;
        std::size_t loopEnd = 0;
        float panLeft {1.0f};
        float panRight {1.0f};
        bool loop = false;
        std::uint32_t remainingRepeats = 0; // 固定WAV的有限重复次数；普通音效/BGM仍由loop控制。
        bool playing = false;
        bool feedFailed = false;
        LegacyWavesReverb* reverb = nullptr; // 仅固定WAV借所属播放对象的效果owner，普通BGM/音效为空。
        std::uint64_t outputFrames = 0; // 固定效果连续时点，样本游标回环时不重置。
        bool reverbHasTail = false; // 当前效果返回S_FALSE，尚有尾音。
        bool drainingReverb = false; // 最后一遍已结束，后续只给效果零输入。
        std::size_t sampleIndex = kSampleSlots; // 普通音效槽；BGM/固定音乐保持无槽值。
        CachedSample* cachedSample = nullptr; // 仅普通音效的播放引用；回调不管理缓存。
    };

    bool audioInitialized = false;
    SDL_AudioDeviceID device = 0;
    std::array<Sample, kSampleSlots> samples {};
    std::array<std::wstring, kSampleSlots> samplePaths;
    std::array<CachedSample, kPcmCacheCapacity> sampleCache;
    std::uint64_t sampleUseSequence = 0;
    std::array<Channel, kChannelCount> channels {};
    Sample fixedMusicSample;

    static void FreeSample(Sample& sample)
    {
        SDL_free(std::exchange(sample.pcmStereo, nullptr));
        sample = {};
    }

    static bool LoadSample(Sample& sample, SDL_IOStream* const input)
    {
        SDL_AudioSpec spec {};
        Uint8* data = nullptr;
        Uint32 length = 0;
        if (input == nullptr || !SDL_LoadWAV_IO(input, true, &spec, &data, &length)) {
            return false;
        }

        SDL_AudioSpec mixSpec {SDL_AUDIO_F32, 2, spec.freq};
        Uint8* pcmStereo = nullptr;
        int pcmLength = 0;
        constexpr int kFrameBytes = 2 * sizeof(float);
        if (length > static_cast<Uint32>((std::numeric_limits<int>::max)())
            || !SDL_ConvertAudioSamples(
                &spec, data, static_cast<int>(length),
                &mixSpec, &pcmStereo, &pcmLength)
            || pcmLength <= 0 || pcmLength % kFrameBytes != 0) {
            SDL_free(pcmStereo);
            SDL_free(data);
            return false;
        }

        FreeSample(sample);
        SDL_free(data); // 转换完成后只保留F32；原格式和length仍保留供业务查询。
        sample.spec = spec;
        sample.length = length;
        sample.mixSpec = mixSpec;
        sample.pcmStereo = pcmStereo;
        sample.frames = static_cast<std::size_t>(pcmLength / kFrameBytes);
        return true;
    }

    static bool LoadSample(Sample& sample, const wchar_t* const path)
    {
        // SDL文件API只接收UTF-8；转换缓冲不离开此边界。
        char* const encodedPath = SDL_iconv_wchar_utf8(path);
        if (encodedPath == nullptr) {
            return false;
        }
        SDL_IOStream* const input = SDL_IOFromFile(encodedPath, "rb");
        SDL_free(encodedPath);
        return LoadSample(sample, input);
    }

    // 业务线程持有流锁，或已销毁该流；回调退出后才解除PCM引用。
    void DropChannelSample(Channel& channel) noexcept
    {
        if (channel.cachedSample == nullptr) { return; }
        --channel.cachedSample->references;
        channel.cachedSample = nullptr;
        channel.sample = &samples[channel.sampleIndex];
    }

    // 自然播放结束仍可保留SDL流；闲置流不能永久占用缓存引用。
    void ReclaimInactiveSamples() noexcept
    {
        for (Channel& channel : channels) {
            if (channel.stream == nullptr || channel.cachedSample == nullptr) { continue; }
            if (!SDL_LockAudioStream(channel.stream)) { continue; }
            if (!channel.playing) { DropChannelSample(channel); }
            SDL_UnlockAudioStream(channel.stream);
        }
    }

    // 仅业务线程调用。缓存命中不重新解码；未命中只淘汰无引用的最旧项。
    CachedSample* FindOrLoadSample(const std::wstring& path) noexcept
    {
        for (CachedSample& entry : sampleCache) {
            if (entry.sample.pcmStereo != nullptr && entry.path == path) {
                entry.lastUse = ++sampleUseSequence;
                return &entry;
            }
        }
        ReclaimInactiveSamples(); // 只在未命中、需要淘汰时锁流回收，命中路径不扫描64条流。
        CachedSample* victim = nullptr;
        for (CachedSample& entry : sampleCache) {
            if (entry.references != 0) { continue; }
            if (victim == nullptr || entry.sample.pcmStereo == nullptr || entry.lastUse < victim->lastUse) {
                victim = &entry;
                if (entry.sample.pcmStereo == nullptr) { break; }
            }
        }
        if (victim == nullptr) {
            SDL_SetError("All sound PCM cache entries are in use");
            return nullptr;
        }
        FreeSample(victim->sample);
        victim->path.clear();
        try {
            victim->path = path;
        } catch (const std::bad_alloc&) {
            SDL_OutOfMemory();
            return nullptr;
        }
        if (!LoadSample(victim->sample, path.c_str())) {
            victim->path.clear();
            return nullptr;
        }
        victim->lastUse = ++sampleUseSequence;
        return victim;
    }

    // 同音效重播也经此入口；读取/转换在流锁之外，回调只会读取已固定的PCM。
    bool AcquireChannelSample(Channel& channel) noexcept
    {
        if (!SDL_LockAudioStream(channel.stream)) { return false; }
        if (channel.cachedSample != nullptr) {
            channel.cachedSample->lastUse = ++sampleUseSequence;
            SDL_UnlockAudioStream(channel.stream);
            return true;
        }
        SDL_UnlockAudioStream(channel.stream);
        CachedSample* const entry = FindOrLoadSample(samplePaths[channel.sampleIndex]);
        if (entry == nullptr || !SDL_LockAudioStream(channel.stream)) { return false; }
        if (!SDL_SetAudioStreamFormat(channel.stream, &entry->sample.mixSpec, nullptr)) {
            SDL_UnlockAudioStream(channel.stream);
            return false;
        }
        ++entry->references;
        channel.cachedSample = entry;
        channel.sample = &entry->sample;
        channel.loopEnd = entry->sample.frames;
        SDL_UnlockAudioStream(channel.stream);
        return true;
    }

    static void SDLCALL FeedChannel(
        void* userdata, SDL_AudioStream* stream, int additionalAmount, int)
    {
        auto& channel = *static_cast<Channel*>(userdata);
        if (!channel.playing || additionalAmount <= 0) {
            return;
        }

        constexpr std::size_t kBatchFrames = 512;
        constexpr int kFrameBytes = 2 * sizeof(float);
        std::array<float, kBatchFrames * 2> buffer {};
        const Sample& sample = *channel.sample;
        const auto* source = reinterpret_cast<const float*>(sample.pcmStereo);
        const std::size_t end = channel.loopEnd;

        std::size_t remainingFrames = static_cast<std::size_t>(
            additionalAmount / kFrameBytes
            + (additionalAmount % kFrameBytes != 0));
        if (channel.sampleIndex < kSampleSlots) {
            // ASN01：本地SDL 3.4.8重采样最多保留7个源帧，另留1帧取整余量。
            // 普通音效从空队列起播，按请求量恰好供数会短读并留下静音间隙；
            // 追加真实采样，到尾部仍沿原Flush，不逐块Flush或补零。
            constexpr std::size_t kResampleLookaheadFrames = 8;
            remainingFrames += kResampleLookaheadFrames;
        }
        while (remainingFrames > 0 && channel.playing) {
            const std::size_t limit = (std::min)(remainingFrames, kBatchFrames);
            std::size_t count = 0;
            for (; !channel.drainingReverb && count < limit; ++count) {
                if (channel.cursor == end) {
                    if (!channel.loop) {
                        if (channel.remainingRepeats == 0) { break; }
                        --channel.remainingRepeats;
                    }
                    channel.cursor = channel.loopStart;
                }
                const std::size_t offset = channel.cursor++ * 2;
                buffer[count * 2] =
                    source[offset] * channel.panLeft;
                buffer[count * 2 + 1] =
                    source[offset + 1] * channel.panRight;
            }

            if (channel.drainingReverb) {
                buffer.fill(0.0f);
                count = limit;
            }
            if (channel.reverb != nullptr && count != 0) {
                if (!channel.reverb->Process({buffer.data(), count * 2}, channel.outputFrames,
                        channel.drainingReverb, channel.reverbHasTail)) {
                    channel.playing = false;
                    channel.feedFailed = true;
                    return;
                }
                channel.outputFrames += count;
            }
            if (count != 0 && !SDL_PutAudioStreamData(
                    stream, buffer.data(), static_cast<int>(count) * kFrameBytes)) {
                channel.playing = false;
                channel.feedFailed = true;
                if (channel.failureSignal != nullptr) {
                    SDL_SignalSemaphore(channel.failureSignal);
                }
                return;
            }
            remainingFrames -= count;
            if (channel.drainingReverb) {
                if (!channel.reverbHasTail) {
                    channel.playing = false;
                    static_cast<void>(SDL_FlushAudioStream(stream));
                }
            } else if (count < limit || (!channel.loop && channel.remainingRepeats == 0 && channel.cursor == end)) {
                if (channel.reverb != nullptr && channel.reverbHasTail) {
                    channel.drainingReverb = true;
                } else {
                    channel.playing = false;
                    static_cast<void>(SDL_FlushAudioStream(stream));
                }
            }
        }
    }

    // 音效与固定WAV共用绑定流程；采样资源由各自owner持有，回调不借临时对象。
    static bool PrepareChannel(Channel& channel, Sample& sample, SDL_AudioDeviceID device)
    {
        if (channel.stream != nullptr || sample.frames == 0) { return false; }
        SDL_AudioStream* const stream = SDL_CreateAudioStream(&sample.mixSpec, nullptr);
        if (stream == nullptr) { return false; }
        channel.sample = &sample;
        channel.stream = stream;
        channel.loopEnd = sample.frames;
        if (!SDL_SetAudioStreamGetCallback(stream, &Impl::FeedChannel, &channel)
            || !SDL_BindAudioStream(device, stream)) {
            SDL_DestroyAudioStream(stream);
            channel = {};
            return false;
        }
        return true;
    }

    ~Impl()
    {
        FreeSample(fixedMusicSample);
        for (Channel& channel : channels) {
            if (channel.stream != nullptr) {
                SDL_DestroyAudioStream(std::exchange(channel.stream, nullptr));
            }
        }
        for (Sample& sample : samples) {
            FreeSample(sample);
        }
        for (CachedSample& entry : sampleCache) {
            FreeSample(entry.sample);
        }
        if (device != 0) {
            SDL_CloseAudioDevice(device);
        }
        if (audioInitialized) {
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
    }
};

struct SdlAudioBackend::FixedMusicPlayback::Impl {
    SdlAudioBackend::Impl::Channel fixedMusic {};
    bool fixedMusicPrepared = false;
    LegacyWavesReverb fixedMusicReverb; // 流退出回调后Close，仅本播放对象借用。
    float fixedMusicGain {1.0f};
    bool fixedMusicOutputEnabled = false;

    void Release() noexcept
    {
        if (fixedMusic.stream != nullptr) { SDL_DestroyAudioStream(std::exchange(fixedMusic.stream, nullptr)); }
        fixedMusicReverb.Close();
        fixedMusic = {};
        fixedMusicPrepared = false;
        fixedMusicGain = 1.0f;
        fixedMusicOutputEnabled = false;
    }

    ~Impl() { Release(); }
};

struct SdlAudioBackend::BgmPlayback::Impl {
    using Sample = SdlAudioBackend::Impl::Sample;
    using Channel = SdlAudioBackend::Impl::Channel;

    Sample bgmSample {};
    Channel bgm {};
    SDL_Semaphore* bgmStopRequest = nullptr;
    SDL_Thread* bgmWorker = nullptr;
    std::atomic<std::uint8_t>* bgmStopNotice = nullptr;
    std::atomic<std::uint32_t>* bgmReady = nullptr;
    std::atomic<bool> bgmAbort {false};
    bool bgmBound = false;
    float bgmGain {1.0f}; // 原音量/淡出的目标增益，独立于文件音乐的前台抑制。
    bool bgmSuppressed = false;
    bool bgmOutputEnabled = false; // 新播放在明确选择输出前保持静音。

    static int SDLCALL RunBgmStopWorker(void* const userdata)
    {
        auto& self = *static_cast<Impl*>(userdata);
        if (SDL_LockAudioStream(self.bgm.stream)) {
            Channel& channel = self.bgm;
            channel.loop = true;
            channel.playing = true;
            constexpr int kFrameBytes = 2 * sizeof(float);
            const int initialFrames = (std::min)(
                channel.sample->mixSpec.freq,
                (std::numeric_limits<int>::max)() / kFrameBytes);
            SdlAudioBackend::Impl::FeedChannel(&channel, channel.stream, initialFrames * kFrameBytes, 0);
            self.bgmReady->store(1, std::memory_order_release);
            if (channel.feedFailed) {
                SDL_SignalSemaphore(self.bgmStopRequest);
            }
            static_cast<void>(SDL_UnlockAudioStream(channel.stream));
        } else {
            self.bgmReady->store(2, std::memory_order_release);
        }
        SDL_WaitSemaphore(self.bgmStopRequest);
        if (self.bgmAbort.load(std::memory_order_acquire)) {
            return 0;
        }
        if (!SDL_LockAudioStream(self.bgm.stream)) {
            return 0;
        }
        if (!self.bgmAbort.load(std::memory_order_acquire)) {
            self.bgmStopNotice->store(1, std::memory_order_release);
        }
        static_cast<void>(SDL_UnlockAudioStream(self.bgm.stream));
        return 0;
    }

    void StopBgmWorker()
    {
        if (bgmWorker != nullptr) {
            bgmAbort.store(true, std::memory_order_release);
            SDL_SignalSemaphore(bgmStopRequest);
            SDL_WaitThread(std::exchange(bgmWorker, nullptr), nullptr);
        }
        bgmStopNotice = nullptr;
        bgmReady = nullptr;
    }

    void Release() noexcept
    {
        StopBgmWorker();
        if (bgm.stream != nullptr) {
            SDL_DestroyAudioStream(bgm.stream);
        }
        if (bgmStopRequest != nullptr) {
            SDL_DestroySemaphore(std::exchange(bgmStopRequest, nullptr));
        }
        bgm = {};
        bgmBound = false;
        SdlAudioBackend::Impl::FreeSample(bgmSample);
    }

    ~Impl() { Release(); }
};

SdlAudioBackend::BgmPlayback::BgmPlayback()
    : impl_(std::make_unique<Impl>()) {}

SdlAudioBackend::BgmPlayback::~BgmPlayback() = default;

SdlAudioBackend::FixedMusicPlayback::FixedMusicPlayback()
    : impl_(std::make_unique<Impl>()) {}

SdlAudioBackend::FixedMusicPlayback::~FixedMusicPlayback() = default;

SdlAudioBackend::SdlAudioBackend() noexcept = default;

SdlAudioBackend::~SdlAudioBackend() = default;

bool SdlAudioBackend::Open() noexcept
{
    if (impl_ != nullptr) {
        return false;
    }

    std::unique_ptr<Impl> pending(new (std::nothrow) Impl);
    if (pending == nullptr || !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        return false;
    }
    pending->audioInitialized = true;
    pending->device =
        SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
    if (pending->device == 0) {
        return false;
    }

    impl_ = std::move(pending);
    return true;
}

bool SdlAudioBackend::IsOpen() const noexcept
{
    return impl_ != nullptr;
}

bool SdlAudioBackend::LoadWav(
    const std::size_t slot, const wchar_t* const path) noexcept
{
    if (impl_ == nullptr || slot >= kSampleSlots || path == nullptr) {
        return false;
    }
    for (const Impl::Channel& channel : impl_->channels) {
        if (channel.stream != nullptr && channel.sampleIndex == slot) {
            return false;
        }
    }
    try {
        std::wstring resourcePath(path);
        Impl::CachedSample* const entry = impl_->FindOrLoadSample(resourcePath);
        if (entry == nullptr) { return false; }
        impl_->samplePaths[slot] = std::move(resourcePath);
        impl_->samples[slot] = entry->sample;
        impl_->samples[slot].pcmStereo = nullptr; // 槽只保存元数据，不能重复拥有缓存PCM。
        return true;
    } catch (const std::bad_alloc&) {
        SDL_OutOfMemory();
        return false;
    }
}

bool SdlAudioBackend::HasSample(const std::size_t slot) const noexcept
{
    return impl_ != nullptr && slot < kSampleSlots
        && impl_->samples[slot].frames != 0;
}

bool SdlAudioBackend::PrepareChannel(
    const std::size_t channelIndex, const std::size_t sampleIndex) noexcept
{
    if (impl_ == nullptr || channelIndex >= kChannelCount
        || sampleIndex >= kSampleSlots) {
        return false;
    }
    Impl::Channel& channel = impl_->channels[channelIndex];
    Impl::Sample& sample = impl_->samples[sampleIndex];
    if (!Impl::PrepareChannel(channel, sample, impl_->device)) { return false; }
    channel.sampleIndex = sampleIndex;
    return true;
}

bool SdlAudioBackend::HasChannel(const std::size_t index) const noexcept
{
    return impl_ != nullptr && index < kChannelCount
        && impl_->channels[index].stream != nullptr;
}

bool SdlAudioBackend::StopChannel(const std::size_t index) noexcept
{
    if (!HasChannel(index)) {
        return false;
    }
    Impl::Channel& channel = impl_->channels[index];
    if (!SDL_LockAudioStream(channel.stream)) {
        return false;
    }
    channel.playing = false;
    const bool cleared = SDL_ClearAudioStream(channel.stream);
    impl_->DropChannelSample(channel);
    static_cast<void>(SDL_UnlockAudioStream(channel.stream));
    return cleared;
}

bool SdlAudioBackend::RewindChannel(const std::size_t index) noexcept
{
    if (!HasChannel(index)) {
        return false;
    }
    Impl::Channel& channel = impl_->channels[index];
    if (!impl_->AcquireChannelSample(channel)) { return false; }
    if (!SDL_LockAudioStream(channel.stream)) {
        return false;
    }
    const bool cleared = SDL_ClearAudioStream(channel.stream);
    if (cleared) {
        channel.cursor = 0;
        channel.playing = false;
    }
    static_cast<void>(SDL_UnlockAudioStream(channel.stream));
    return cleared;
}

void SdlAudioBackend::ReleaseChannel(const std::size_t index) noexcept
{
    if (!HasChannel(index)) {
        return;
    }
    Impl::Channel& channel = impl_->channels[index];
    SDL_DestroyAudioStream(channel.stream);
    impl_->DropChannelSample(channel);
    channel = {};
}

bool SdlAudioBackend::SetChannelVolume(
    const std::size_t index, const std::int32_t hundredthDb) noexcept
{
    if (!HasChannel(index) || hundredthDb < -10000 || hundredthDb > 0) {
        return false;
    }
    // 增益在SDL取出数据时应用，音量变化也覆盖尚未消费的已排队PCM。
    return SDL_SetAudioStreamGain(
        impl_->channels[index].stream, static_cast<float>(
            std::pow(10.0, hundredthDb / 2000.0)));
}

bool SdlAudioBackend::SetChannelPan(
    const std::size_t index, const std::int32_t hundredthDb) noexcept
{
    if (!HasChannel(index) || hundredthDb < -10000 || hundredthDb > 10000) {
        return false;
    }
    Impl::Channel& channel = impl_->channels[index];
    if (!SDL_LockAudioStream(channel.stream)) {
        return false;
    }
    channel.panLeft = hundredthDb <= 0 ? 1.0f
        : static_cast<float>(std::pow(10.0, -static_cast<double>(hundredthDb) / 2000.0));
    channel.panRight = hundredthDb >= 0 ? 1.0f
        : static_cast<float>(std::pow(10.0, hundredthDb / 2000.0));
    static_cast<void>(SDL_UnlockAudioStream(channel.stream));
    return true;
}

bool SdlAudioBackend::SetChannelFrequency(
    const std::size_t index, const std::uint32_t hz) noexcept
{
    if (!HasChannel(index)) {
        return false;
    }
    Impl::Channel& channel = impl_->channels[index];
    const float ratio = static_cast<float>(hz)
        / static_cast<float>(channel.sample->mixSpec.freq);
    return SDL_SetAudioStreamFrequencyRatio(channel.stream, ratio);
}

bool SdlAudioBackend::PlayChannel(
    const std::size_t index, const bool loop) noexcept
{
    if (!HasChannel(index)) {
        return false;
    }
    Impl::Channel& channel = impl_->channels[index];
    if (!impl_->AcquireChannelSample(channel)) { return false; }
    if (!SDL_LockAudioStream(channel.stream)) {
        return false;
    }
    channel.loop = loop;
    channel.playing = true;
    static_cast<void>(SDL_UnlockAudioStream(channel.stream));
    return SDL_ResumeAudioDevice(impl_->device);
}

bool SdlAudioBackend::LoadBgmWav(
    BgmPlayback& playback,
    const wchar_t* const path,
    const std::size_t startFrame,
    const std::size_t endFrame) noexcept
{
    auto& state = *playback.impl_;
    if (impl_ == nullptr || path == nullptr || state.bgmWorker != nullptr) {
        return false;
    }
    Impl::Sample pending {};
    if (!Impl::LoadSample(pending, path)) {
        return false;
    }
    const std::size_t end = endFrame == 0 ? pending.frames : endFrame;
    if (startFrame >= end || end > pending.frames) {
        Impl::FreeSample(pending);
        return false;
    }

    SDL_AudioStream* const stream = SDL_CreateAudioStream(&pending.mixSpec, nullptr);
    if (stream == nullptr) {
        Impl::FreeSample(pending);
        return false;
    }
    if (!SDL_SetAudioStreamGain(stream, !state.bgmOutputEnabled || state.bgmSuppressed ? 0.0f : 1.0f)
        || !SDL_SetAudioStreamGetCallback(
            stream, &Impl::FeedChannel, &state.bgm)) {
        SDL_DestroyAudioStream(stream);
        Impl::FreeSample(pending);
        return false;
    }

    ReleaseBgm(playback);
    state.bgmGain = 1.0f;
    state.bgmSample = pending;
    Impl::Channel& channel = state.bgm;
    channel.stream = stream;
    channel.sample = &state.bgmSample;
    channel.loopStart = startFrame;
    channel.loopEnd = end;
    return true;
}

bool SdlAudioBackend::SetBgmLoopEnd(BgmPlayback& playback, const std::size_t endFrame) noexcept
{
    auto& state = *playback.impl_;
    if (!HasBgm(playback) || !SDL_LockAudioStream(state.bgm.stream)) {
        return false;
    }
    // 原创建入口先按完整PCM预填；调用父在ready后才发布当前循环终点。
    state.bgm.loopEnd = endFrame;
    static_cast<void>(SDL_UnlockAudioStream(state.bgm.stream));
    return true;
}

std::uint32_t SdlAudioBackend::ReadBgmDataLength(const BgmPlayback& playback) const noexcept
{
    return HasBgm(playback) ? playback.impl_->bgmSample.length : 0;
}

bool SdlAudioBackend::HasBgm(const BgmPlayback& playback) const noexcept
{
    return impl_ != nullptr && playback.impl_->bgm.stream != nullptr;
}

bool SdlAudioBackend::SetBgmVolume(
    BgmPlayback& playback, const std::int32_t hundredthDb) noexcept
{
    auto& state = *playback.impl_;
    if (!HasBgm(playback) || hundredthDb < -10000 || hundredthDb > 0) {
        return false;
    }
    // 流式首段已在设置音量前预填；不将旧音量烘焙进PCM或重复衰减。
    const auto gain = static_cast<float>(std::pow(10.0, hundredthDb / 2000.0));
    if (!SDL_SetAudioStreamGain(state.bgm.stream, !state.bgmOutputEnabled || state.bgmSuppressed ? 0.0f : gain)) return false;
    state.bgmGain = gain;
    return true;
}

bool SdlAudioBackend::SetBgmSuppressed(BgmPlayback& playback, const bool suppressed) noexcept
{
    if (!impl_) return !suppressed;
    auto& state = *playback.impl_;
    if (HasBgm(playback) && !SDL_SetAudioStreamGain(state.bgm.stream,
            !state.bgmOutputEnabled || suppressed ? 0.0f : state.bgmGain))
        return false;
    state.bgmSuppressed = suppressed;
    return true;
}

bool SdlAudioBackend::SetBgmOutputEnabled(BgmPlayback& playback, const bool enabled) noexcept
{
    auto& state = *playback.impl_;
    if (HasBgm(playback) && !SDL_SetAudioStreamGain(state.bgm.stream,
            !enabled || state.bgmSuppressed ? 0.0f : state.bgmGain))
        return false;
    state.bgmOutputEnabled = enabled;
    return true;
}

bool SdlAudioBackend::SetBgmFrequency(BgmPlayback& playback, const std::uint32_t hz) noexcept
{
    if (!HasBgm(playback)) {
        return false;
    }
    const Impl::Channel& channel = playback.impl_->bgm;
    const float ratio = static_cast<float>(hz)
        / static_cast<float>(channel.sample->mixSpec.freq);
    return SDL_SetAudioStreamFrequencyRatio(channel.stream, ratio);
}

bool SdlAudioBackend::PlayBgm(BgmPlayback& playback, const bool loop) noexcept
{
    auto& state = *playback.impl_;
    if (!HasBgm(playback)) {
        return false;
    }
    Impl::Channel& channel = state.bgm;
    if (!SDL_LockAudioStream(channel.stream)) {
        return false;
    }
    if (state.bgmWorker == nullptr) {
        channel.cursor = 0;
    }
    channel.loop = loop;
    channel.playing = true;
    static_cast<void>(SDL_UnlockAudioStream(channel.stream));
    if (!state.bgmBound) {
        if (!SDL_BindAudioStream(impl_->device, channel.stream)) {
            return false;
        }
        state.bgmBound = true;
    }
    return SDL_ResumeAudioDevice(impl_->device);
}

bool SdlAudioBackend::StopBgm(BgmPlayback& playback) noexcept
{
    if (!HasBgm(playback)) {
        return false;
    }
    Impl::Channel& channel = playback.impl_->bgm;
    if (!SDL_LockAudioStream(channel.stream)) {
        return false;
    }
    channel.playing = false;
    const bool cleared = SDL_ClearAudioStream(channel.stream);
    static_cast<void>(SDL_UnlockAudioStream(channel.stream));
    return cleared;
}

bool SdlAudioBackend::StartBgmStopWorker(
    BgmPlayback& playback, std::atomic<std::uint8_t>& notice,
    std::atomic<std::uint32_t>& ready) noexcept
{
    auto& state = *playback.impl_;
    if (!HasBgm(playback) || state.bgmWorker != nullptr) {
        return false;
    }
    state.bgmStopRequest = SDL_CreateSemaphore(0);
    if (state.bgmStopRequest == nullptr) {
        return false;
    }
    state.bgmAbort.store(false, std::memory_order_release);
    state.bgmStopNotice = &notice;
    state.bgmReady = &ready;
    ready.store(0, std::memory_order_release);
    state.bgm.failureSignal = state.bgmStopRequest;
    state.bgmWorker =
        SDL_CreateThread(&BgmPlayback::Impl::RunBgmStopWorker, "cg2d-bgm-stop", &state);
    if (state.bgmWorker == nullptr) {
        state.bgmStopNotice = nullptr;
        state.bgmReady = nullptr;
        state.bgm.failureSignal = nullptr;
        SDL_DestroySemaphore(std::exchange(state.bgmStopRequest, nullptr));
        return false;
    }
    return true;
}

bool SdlAudioBackend::RequestBgmStop(BgmPlayback& playback) noexcept
{
    if (!HasBgm(playback) || playback.impl_->bgmWorker == nullptr) {
        return false;
    }
    SDL_SignalSemaphore(playback.impl_->bgmStopRequest);
    return true;
}

void SdlAudioBackend::ReleaseBgm(BgmPlayback& playback) noexcept
{
    playback.impl_->Release();
}

void SdlAudioBackend::Close() noexcept
{
    impl_.reset();
}

// 关联原入口：0x00454FE0／0x00455100，固定WAV预载承接旧音色库装载／下载职责。
bool SdlAudioBackend::InitializeFixedMusic(std::span<const std::uint8_t> wav) noexcept
{
    if (impl_ == nullptr) { return false; }
    ShutdownFixedMusic();
    return Impl::LoadSample(impl_->fixedMusicSample, SDL_IOFromConstMem(wav.data(), wav.size()));
}

bool SdlAudioBackend::InitializeFixedMusicPlayback(FixedMusicPlayback& playback) noexcept
{
    auto& state = *playback.impl_;
    state.Release();
    if (impl_ == nullptr || !Impl::PrepareChannel(state.fixedMusic, impl_->fixedMusicSample, impl_->device)
        || !SDL_SetAudioStreamGain(state.fixedMusic.stream, 0.0f)) {
        state.Release();
        return false;
    }
    // 原455030属性失败不使音乐初始化失败；真实配置成功后才接入PCM效果。
    static_cast<void>(state.fixedMusicReverb.Open(impl_->fixedMusicSample.mixSpec.freq));
    return true;
}

bool SdlAudioBackend::HasFixedMusic(const FixedMusicPlayback& playback) const noexcept
{
    return impl_ != nullptr && playback.impl_->fixedMusic.stream != nullptr;
}

bool SdlAudioBackend::PrepareFixedMusic(FixedMusicPlayback& playback) noexcept
{
    if (!HasFixedMusic(playback) || !SDL_LockAudioStream(playback.impl_->fixedMusic.stream)) { return false; }
    auto& channel = playback.impl_->fixedMusic;
    channel.playing = false;
    const bool cleared = SDL_ClearAudioStream(channel.stream);
    channel.cursor = 0;
    channel.loop = false;
    channel.remainingRepeats = 0;
    channel.feedFailed = false;
    channel.outputFrames = 0;
    channel.reverbHasTail = false;
    channel.drainingReverb = false;
    if (channel.reverb != nullptr) { static_cast<void>(channel.reverb->Reset()); }
    playback.impl_->fixedMusicPrepared = cleared;
    static_cast<void>(SDL_UnlockAudioStream(channel.stream));
    return cleared;
}

bool SdlAudioBackend::HasFixedMusicPlayback(const FixedMusicPlayback& playback) const noexcept
{
    return HasFixedMusic(playback) && playback.impl_->fixedMusicPrepared;
}

bool SdlAudioBackend::SetFixedMusicRepeats(FixedMusicPlayback& playback, const std::uint32_t repeats) noexcept
{
    if (!HasFixedMusic(playback) || !SDL_LockAudioStream(playback.impl_->fixedMusic.stream)) { return false; }
    auto& channel = playback.impl_->fixedMusic;
    const bool prepared = playback.impl_->fixedMusicPrepared;
    if (prepared) {
        channel.loop = repeats == 0xFFFFFFFFu;
        channel.remainingRepeats = repeats;
    }
    static_cast<void>(SDL_UnlockAudioStream(channel.stream));
    return prepared;
}

bool SdlAudioBackend::PlayFixedMusic(FixedMusicPlayback& playback) noexcept
{
    if (!HasFixedMusic(playback) || !SDL_LockAudioStream(playback.impl_->fixedMusic.stream)) { return false; }
    auto& channel = playback.impl_->fixedMusic;
    const bool prepared = playback.impl_->fixedMusicPrepared;
    if (prepared) {
        channel.playing = true;
    }
    static_cast<void>(SDL_UnlockAudioStream(channel.stream));
    return prepared && SDL_ResumeAudioDevice(impl_->device);
}

bool SdlAudioBackend::SetFixedMusicVolume(FixedMusicPlayback& playback, std::int32_t hundredthDb) noexcept
{
    if (!HasFixedMusic(playback) || hundredthDb < -10000 || hundredthDb > 0) { return false; }
    auto& state = *playback.impl_;
    const float gain = static_cast<float>(std::pow(10.0, hundredthDb / 2000.0));
    if (!SDL_SetAudioStreamGain(state.fixedMusic.stream, state.fixedMusicOutputEnabled ? gain : 0.0f)) { return false; }
    state.fixedMusicGain = gain;
    return true;
}

bool SdlAudioBackend::SetFixedMusicOutputEnabled(FixedMusicPlayback& playback, const bool enabled) noexcept
{
    auto& state = *playback.impl_;
    if (HasFixedMusic(playback) && !SDL_SetAudioStreamGain(
            state.fixedMusic.stream, enabled ? state.fixedMusicGain : 0.0f)) { return false; }
    state.fixedMusicOutputEnabled = enabled;
    return true;
}

bool SdlAudioBackend::SetFixedMusicReverb(
    FixedMusicPlayback& playback, const std::int32_t decay, const std::int32_t mix) noexcept
{
    if (!HasFixedMusic(playback) || !SDL_LockAudioStream(playback.impl_->fixedMusic.stream)) { return false; }
    const bool configured = playback.impl_->fixedMusicReverb.Configure(decay, mix);
    if (configured) { playback.impl_->fixedMusic.reverb = &playback.impl_->fixedMusicReverb; }
    static_cast<void>(SDL_UnlockAudioStream(playback.impl_->fixedMusic.stream));
    return configured;
}

void SdlAudioBackend::StopFixedMusic(FixedMusicPlayback& playback) noexcept
{
    if (HasFixedMusic(playback) && SDL_LockAudioStream(playback.impl_->fixedMusic.stream)) {
        playback.impl_->fixedMusic.playing = false;
        static_cast<void>(SDL_ClearAudioStream(playback.impl_->fixedMusic.stream));
        playback.impl_->fixedMusic.outputFrames = 0;
        playback.impl_->fixedMusic.reverbHasTail = false;
        playback.impl_->fixedMusic.drainingReverb = false;
        if (playback.impl_->fixedMusic.reverb != nullptr) { static_cast<void>(playback.impl_->fixedMusic.reverb->Reset()); }
        static_cast<void>(SDL_UnlockAudioStream(playback.impl_->fixedMusic.stream));
    }
}

void SdlAudioBackend::ReleaseFixedMusicPlayback(FixedMusicPlayback& playback) noexcept
{
    if (HasFixedMusic(playback) && SDL_LockAudioStream(playback.impl_->fixedMusic.stream)) {
        playback.impl_->fixedMusic.playing = false;
        playback.impl_->fixedMusic.cursor = 0;
        playback.impl_->fixedMusicPrepared = false;
        static_cast<void>(SDL_ClearAudioStream(playback.impl_->fixedMusic.stream));
        static_cast<void>(SDL_UnlockAudioStream(playback.impl_->fixedMusic.stream));
    }
}

void SdlAudioBackend::ShutdownFixedMusicPlayback(FixedMusicPlayback& playback) noexcept
{
    playback.impl_->Release();
}

// 关联原入口：0x00455260，旧装载器释放职责归并到固定WAV清理。
void SdlAudioBackend::ShutdownFixedMusic() noexcept
{
    if (impl_ == nullptr) { return; }
    Impl::FreeSample(impl_->fixedMusicSample);
}

} // namespace cg::platform
