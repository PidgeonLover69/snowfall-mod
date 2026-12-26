// Real drivers give each open list a table of functions of its own. The software renderer has one table for all: here it is
// made to behave like those, so that the mod's way with them can be tested without a card. "fixed": every list keeps its
// table. "moving": three tables go round from list to list. The functions of closed lists count when an open list calls them.
#pragma once
#include <d3d12.h>
#include <wrl/client.h>

#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace own_tables {
constexpr int kAll = 162;
inline void** g_shared = nullptr;
inline void* g_plain[kAll];
inline void* g_create = nullptr;
inline std::unordered_map<void*, void**> g_of;
inline void** g_pool[3];
inline int g_next = 0, g_given = 0, g_wrong = 0;
inline bool g_moving = false;
inline bool open(void* l) { return *static_cast<void***>(l) != g_shared; }
inline void closedDraw(void* l, UINT a, UINT b, UINT c, UINT d) { g_wrong += open(l), reinterpret_cast<void (*)(void*, UINT, UINT, UINT, UINT)>(g_plain[12])(l, a, b, c, d); }
inline void closedPipeline(void* l, void* p) { g_wrong += open(l), reinterpret_cast<void (*)(void*, void*)>(g_plain[25])(l, p); }
inline void closedHeaps(void* l, UINT n, void* h) { g_wrong += open(l), reinterpret_cast<void (*)(void*, UINT, void*)>(g_plain[28])(l, n, h); }
inline void closedRoot(void* l, void* r) { g_wrong += open(l), reinterpret_cast<void (*)(void*, void*)>(g_plain[30])(l, r); }
inline void closedTargets(void* l, UINT n, void* r, BOOL one, void* z) { g_wrong += open(l), reinterpret_cast<void (*)(void*, UINT, void*, BOOL, void*)>(g_plain[46])(l, n, r, one, z); }
HRESULT reset(void* l, void* a, void* p);
inline HRESULT close(void* l) {
    *static_cast<void***>(l) = g_shared;
    return reinterpret_cast<HRESULT (*)(void*)>(g_plain[9])(l);
}
inline void** filled() {
    void** const t = static_cast<void**>(malloc(kAll * sizeof(void*)));
    memcpy(t, g_plain, sizeof g_plain), t[9] = reinterpret_cast<void*>(&close), t[10] = reinterpret_cast<void*>(&reset);
    return t;
}
inline void give(void* l, bool made) {
    void**& t = g_moving ? g_pool[g_next++ % 3] : g_of[l];
    if (!t || made) t = filled();   // a new list has a new one
    *static_cast<void***>(l) = t, ++g_given;
}
inline HRESULT reset(void* l, void* a, void* p) {
    const HRESULT hr = reinterpret_cast<HRESULT (*)(void*, void*, void*)>(g_plain[10])(l, a, p);
    if (SUCCEEDED(hr)) give(l, false);
    return hr;
}
inline HRESULT create(void* d, UINT node, UINT type, void* a, void* p, const void* iid, void** out) {
    const HRESULT hr = reinterpret_cast<HRESULT (*)(void*, UINT, UINT, void*, void*, const void*, void**)>(g_create)(d, node, type, a, p, iid, out);
    if (SUCCEEDED(hr) && out && *out) give(*out, true);
    return hr;
}
inline void** g_device = nullptr;
inline void* onDisk(void** at) {   // what the imitated driver has in its two tables
    if (at == g_device + 12) return reinterpret_cast<void*>(&create);
    if (at < g_shared || at >= g_shared + kAll) return nullptr;
    switch (at - g_shared) {
        case 10: return reinterpret_cast<void*>(&reset);
        case 12: return reinterpret_cast<void*>(&closedDraw);
        case 25: return reinterpret_cast<void*>(&closedPipeline);
        case 28: return reinterpret_cast<void*>(&closedHeaps);
        case 30: return reinterpret_cast<void*>(&closedRoot);
        case 46: return reinterpret_cast<void*>(&closedTargets);
        default: return g_plain[at - g_shared];
    }
}
inline bool ours(void* f) {
    for (void* k : {reinterpret_cast<void*>(&create), reinterpret_cast<void*>(&reset), reinterpret_cast<void*>(&close), reinterpret_cast<void*>(&closedDraw), reinterpret_cast<void*>(&closedPipeline), reinterpret_cast<void*>(&closedHeaps), reinterpret_cast<void*>(&closedRoot), reinterpret_cast<void*>(&closedTargets)}) if (k == f) return true;
    return false;
}
inline void put(void** at, void* to) { DWORD old; VirtualProtect(at, 8, PAGE_READWRITE, &old), *at = to, VirtualProtect(at, 8, old, &old); }
inline void pretend(ID3D12Device* d, ID3D12GraphicsCommandList* closed, bool moving) {
    g_moving = moving;
    g_shared = *reinterpret_cast<void***>(closed);
    memcpy(g_plain, g_shared, sizeof g_plain);
    put(g_shared + 10, reinterpret_cast<void*>(&reset)), put(g_shared + 12, reinterpret_cast<void*>(&closedDraw)), put(g_shared + 25, reinterpret_cast<void*>(&closedPipeline));
    put(g_shared + 28, reinterpret_cast<void*>(&closedHeaps)), put(g_shared + 30, reinterpret_cast<void*>(&closedRoot)), put(g_shared + 46, reinterpret_cast<void*>(&closedTargets));
    void** const table = *reinterpret_cast<void***>(d);
    g_device = table, g_create = table[12], put(table + 12, reinterpret_cast<void*>(&create));
}
}  // namespace own_tables

// Other mods beside this one, from the environment: TEST_TABLES = fixed or moving, TEST_BEFORE and TEST_AFTER = files with
// commas between them. Each has enter(device, closed list) and says how often its own calls came back to it.
namespace company {
inline std::vector<HMODULE> g_all;
inline Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> g_closed;
inline Microsoft::WRL::ComPtr<ID3D12CommandAllocator> g_memory;
inline std::string said(const char* name) { const char* const v = getenv(name); return v ? v : ""; }
inline void tables(ID3D12Device* d) {
    const std::string how = said("TEST_TABLES");
    d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_memory));
    d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_memory.Get(), nullptr, IID_PPV_ARGS(&g_closed)), g_closed->Close();
    if (!how.empty()) own_tables::pretend(d, g_closed.Get(), how == "moving");
}
inline void enter(ID3D12Device* d, const char* when) {
    std::string all = said(when);
    while (!all.empty()) {
        const size_t cut = all.find(',');
        const std::string one = all.substr(0, cut);
        all = cut == std::string::npos ? "" : all.substr(cut + 1);
        const HMODULE m = LoadLibraryA(one.c_str());
        const auto f = m ? reinterpret_cast<void (*)(void*, void*)>(GetProcAddress(m, "enter")) : nullptr;
        if (!f) { printf("FAILED: %s is not there (%lu)\n", one.c_str(), GetLastError()), exit(3); }
        if (const auto disk = reinterpret_cast<void (*)(void* (*)(void**), bool (*)(void*))>(GetProcAddress(m, "driver")); disk && own_tables::g_shared) disk(&own_tables::onDisk, &own_tables::ours);
        f(d, g_closed.Get()), g_all.push_back(m);
    }
}
inline bool good() {   // at the end
    bool fine = own_tables::g_wrong == 0;
    printf("     tables given %d, functions of closed lists called for open ones %d\n", own_tables::g_given, own_tables::g_wrong);
    if (!said("TEST_TABLES").empty() && own_tables::g_given < 20) fine = false;
    for (HMODULE m : g_all) {
        char name[MAX_PATH] = {};
        GetModuleFileNameA(m, name, MAX_PATH - 1);
        int seen = 0, back = 0;
        reinterpret_cast<void (*)(int*, int*)>(GetProcAddress(m, "says"))(&seen, &back);
        printf("     %s: %d calls seen, came back to it %d\n", strrchr(name, '\\') + 1, seen, back);
        fine = fine && seen > 20 && back == 0;
    }
    return fine;
}
}  // namespace company
