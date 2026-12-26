// Another mod in the same lists, for the tests, without this mod's rule and in a strange order. Built three times (KIND):
// 1 takes a list's table again at each reset while it is on, and goes out of it when it is off and stands first,
// 2 does the same, but puts back what it found without looking whether it still stands there,
// 3 takes everything again and again, the shared tables of lists and devices too.
// While it draws it calls on by itself: when such a call comes back to it, it takes its own things for the game's.
#include <windows.h>

#include <d3d12.h>

#include <unordered_map>

namespace {
constexpr int kUsed[] = {10, 12, 25, 28, 30, 46}, kSlots = 80;   // reset, draw, pipeline, heaps, root signature, targets
struct Own { void* was[kSlots] = {}; };
std::unordered_map<void**, Own> g_owns;
void** g_device = nullptr;
void *g_create = nullptr, *g_heaps = nullptr;
int g_resets = 0, g_seen = 0, g_back = 0;
bool g_painting = false;
void* mine(int slot);
void put(void** at, void* to) { DWORD old; VirtualProtect(at, 8, PAGE_READWRITE, &old), *at = to, VirtualProtect(at, 8, old, &old); }
template <class F> F before(void* l, int slot) { return reinterpret_cast<F>(g_owns[*static_cast<void***>(l)].was[slot]); }
void take(void** t) {
    Own& o = g_owns[t];
    for (int s : kUsed) if (t[s] != mine(s)) o.was[s] = t[s], put(t + s, mine(s));
}
HRESULT onCreate(void* d, UINT node, UINT type, void* a, void* p, const void* iid, void** out) {
    static int deep = 0;
    if (++deep > 1) ++g_back;
    const HRESULT hr = deep > 3 ? E_FAIL : reinterpret_cast<HRESULT (*)(void*, UINT, UINT, void*, void*, const void*, void**)>(g_create)(d, node, type, a, p, iid, out);
    --deep;
    if (SUCCEEDED(hr) && out && *out) take(*static_cast<void***>(*out));
    return hr;
}
void device() { if (g_device[12] != reinterpret_cast<void*>(&onCreate)) g_create = g_device[12], put(g_device + 12, reinterpret_cast<void*>(&onCreate)); }
HRESULT onReset(void* l, void* a, void* p) {
    void** const shared = *static_cast<void***>(l);
    const HRESULT hr = before<HRESULT (*)(void*, void*, void*)>(l, 10)(l, a, p);
    void** const t = *static_cast<void***>(l);
    const bool on = ++g_resets % 12 < 7;
    g_heaps = nullptr;
    if (KIND == 3 && g_resets % 5 == 0) take(shared), device();
    if (t == shared) return hr;
    if (on) return take(t), hr;
    if (KIND == 3) return hr;
    Own& o = g_owns[t];
    for (int s : kUsed) if (o.was[s] && (KIND == 2 || t[s] == mine(s))) put(t + s, o.was[s]), o.was[s] = KIND == 2 ? nullptr : o.was[s];
    if (KIND == 2) take(t);
    return hr;
}
struct Paint {   // its own drawing: nothing of it may come back
    Paint() { g_painting = true; }
    ~Paint() { g_painting = false; }
};
bool came() { g_back += g_painting, ++g_seen; return g_painting; }
void onDraw(void* l, UINT a, UINT b, UINT c, UINT d) {
    if (!came() && g_heaps) { Paint now; before<void (*)(void*, UINT, void*)>(l, 28)(l, 1, &g_heaps); }
    before<void (*)(void*, UINT, UINT, UINT, UINT)>(l, 12)(l, a, b, c, d);
}
void onPipeline(void* l, void* p) { came(), before<void (*)(void*, void*)>(l, 25)(l, p); }
void onHeaps(void* l, UINT n, void* h) {
    if (!came()) g_heaps = n == 1 ? *static_cast<void**>(h) : nullptr;
    before<void (*)(void*, UINT, void*)>(l, 28)(l, n, h);
}
void onRoot(void* l, void* r) { came(), before<void (*)(void*, void*)>(l, 30)(l, r); }
void onTargets(void* l, UINT n, void* r, BOOL one, void* z) { came(), before<void (*)(void*, UINT, void*, BOOL, void*)>(l, 46)(l, n, r, one, z); }
void* mine(int slot) {
    switch (slot) {
        case 10: return reinterpret_cast<void*>(&onReset);
        case 12: return reinterpret_cast<void*>(&onDraw);
        case 25: return reinterpret_cast<void*>(&onPipeline);
        case 28: return reinterpret_cast<void*>(&onHeaps);
        case 30: return reinterpret_cast<void*>(&onRoot);
        default: return reinterpret_cast<void*>(&onTargets);
    }
}
}  // namespace

extern "C" __declspec(dllexport) void enter(void* d, void* closed) {
    g_device = *static_cast<void***>(d);
    take(*static_cast<void***>(closed)), device();
}
extern "C" __declspec(dllexport) void says(int* seen, int* back) { *seen = g_seen, *back = g_back; }
