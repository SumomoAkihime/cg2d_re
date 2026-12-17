#pragma once

#include "cg/platform/MainLoop.hpp"
#include <Windows.h>
#include <cerrno>
#include <cstdint>
#include <cstdio>

namespace cg::tactical {

// UTF-8 ASCII JSON Lines，Release 中保留有界的动作阶段记录。
inline void RecordActionLatency(const char* phase, std::uint64_t lease, std::uint64_t sequence,
    std::uint64_t revision, int actor, std::int64_t detail = -1) noexcept
{
    const DWORD previousError = GetLastError();
    const int previousErrno = errno;
    CreateDirectoryW(L"Log",nullptr);
    auto* file = _wfopen(L"Log/tactical-latency.jsonl",L"ab");
    if (file) {
        if (_fseeki64(file,0,SEEK_END)==0 && _ftelli64(file)<4*1024*1024) {
            std::fprintf(file,"{\"phase\":\"%s\",\"tick_ms\":%llu,\"lease\":%llu,\"seq\":%llu,\"revision\":%llu,\"actor\":%d,\"detail\":%lld}\n",
                phase,static_cast<unsigned long long>(platform::ReadTickCount64()),
                static_cast<unsigned long long>(lease),static_cast<unsigned long long>(sequence),
                static_cast<unsigned long long>(revision),actor,static_cast<long long>(detail));
        }
        std::fclose(file);
    }
    errno = previousErrno;
    SetLastError(previousError);
}

} // namespace cg::tactical
