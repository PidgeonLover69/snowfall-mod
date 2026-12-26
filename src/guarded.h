// Reads memory that may go away: looked up first, so that no guard page of another thread is touched, then read under watch.
#pragma once
#include <windows.h>

#include <cstdint>
#include <cstring>

namespace guarded {
inline bool readable(uint64_t from, size_t n) {
    static thread_local uint64_t first = 1, end = 0;   // the stretch found last
    if (from >= first && from + n <= end) return true;
    if (from < 0x10000 || from >= 0x800000000000ull) return false;
    constexpr DWORD kRead = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    for (uint64_t at = from; at < from + n;) {
        MEMORY_BASIC_INFORMATION m{};
        if (!VirtualQuery(reinterpret_cast<const void*>(at), &m, sizeof m) || m.State != MEM_COMMIT || (m.Protect & PAGE_GUARD) || !(m.Protect & kRead)) return false;
        at = reinterpret_cast<uint64_t>(m.BaseAddress) + m.RegionSize;
        if (from >= reinterpret_cast<uint64_t>(m.BaseAddress)) first = reinterpret_cast<uint64_t>(m.BaseAddress), end = at;
    }
    return true;
}
inline int onlyMissing(DWORD code) { return code == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH; }
inline bool copy(uint64_t from, void* to, size_t n) {
    if (!readable(from, n)) return false;
    __try {
        memcpy(to, reinterpret_cast<const void*>(from), n);
        return true;
    } __except (onlyMissing(GetExceptionCode())) {
        return false;
    }
}
}  // namespace guarded
