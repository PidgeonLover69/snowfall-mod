#include "game.h"

#include "buttons.h"
#include "padkeys.h"
#include "settings.h"

#include <xinput.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>

namespace game {
bool there() { return PLAYER::PLAYER_PED_ID().valid(); }
}  // namespace game

namespace util {
double now() {
    static const double tick = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1.0 / double(f.QuadPart); }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) * tick;
}
std::string fmt(const char* f, ...) {
    char b[1024];
    va_list a;
    va_start(a, f), vsnprintf(b, sizeof b, f, a), va_end(a);
    return b;
}
void log(const char* f, ...) {
    char b[1400];
    va_list a;
    va_start(a, f), vsnprintf(b, sizeof b, f, a), va_end(a);
    logf("%s", b);
}
bool notify(const char* f, ...) {
    char b[512];
    va_list a;
    va_start(a, f), vsnprintf(b, sizeof b, f, a), va_end(a);
    logf("on screen: %s", b);
    showNotification(b);
    return true;
}
std::vector<std::string> split(const std::string& s, char by) {
    std::vector<std::string> out;
    size_t from = 0;
    for (;;) {
        const size_t to = s.find(by, from);
        out.push_back(s.substr(from, to == std::string::npos ? to : to - from));
        if (to == std::string::npos) return out;
        from = to + 1;
    }
}
}  // namespace util

namespace keys {
namespace {
// The keys come from the loader's own reading: while a menu keeps the keyboard from the game, Windows' key state is
// answered with "nothing pressed" in the whole process.
bool g_held[256], g_new[256];
int g_hits[256];
void onKey(DWORD k, WORD, BYTE, BOOL, BOOL, BOOL, BOOL isUp) {   // called by the loader between two runs of this script
    if (k >= 256) return;
    if (!isUp && !g_held[k]) ++g_hits[k];   // a key held down is one press
    g_held[k] = !isUp;
}
bool inFront() {
    const HWND w = GetForegroundWindow();
    DWORD pid = 0;
    if (w) GetWindowThreadProcessId(w, &pid);
    return w && pid == GetCurrentProcessId();
}
}  // namespace
void start() {
    keyboardHandlerUnregister(onKey);
    memset(g_held, 0, sizeof g_held), memset(g_hits, 0, sizeof g_hits);
    keyboardHandlerRegister(onKey);
}
void frame() {
    if (!inFront()) memset(g_held, 0, sizeof g_held);   // the end of a press in another window is not heard
    for (int k = 0; k < 256; ++k) g_new[k] = g_hits[k] > 0, g_hits[k] = 0;   // a tap shorter than a picture counts too
}
bool down(int vk) { return vk > 0 && vk < 256 && (g_held[vk] || g_new[vk]); }
bool pressed(int vk) { return vk > 0 && vk < 256 && g_new[vk]; }
int anyPressed() {
    if (pressed(VK_ESCAPE)) return VK_ESCAPE;
    for (int k : buttons::keys()) if (pressed(k)) return k;
    return 0;
}
bool pad(Pad* out) {
    using Hooked = BOOL (*)(void*);
    using Direct = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
    static const Hooked hooked = [] { const HMODULE m = GetModuleHandleW(L"ViceHook.dll"); return m ? reinterpret_cast<Hooked>(GetProcAddress(m, "getPadState")) : nullptr; }();
    static const Direct direct = [] { const HMODULE m = hooked ? nullptr : LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); return m ? reinterpret_cast<Direct>(GetProcAddress(m, "XInputGetState")) : nullptr; }();
    static_assert(sizeof(Pad) == sizeof(XINPUT_GAMEPAD), "the same layout");
    *out = Pad{};
    if (!inFront()) return false;   // the player is in another window
    if (hooked) return hooked(out) != FALSE;
    static DWORD missing[4] = {};
    for (DWORD i = 0; direct && i < 4; ++i) {   // an empty slot is asked every two seconds only: asking it is slow
        const DWORD t = GetTickCount();
        if (missing[i] && t - missing[i] < 2000) continue;
        XINPUT_STATE s{};
        if (direct(i, &s) != ERROR_SUCCESS) { missing[i] = t | 1; continue; }
        missing[i] = 0;
        memcpy(out, &s.Gamepad, sizeof *out);
        out->buttons |= padFromKeys(g_held);
        return true;
    }
    return false;
}
}  // namespace keys

namespace screen {
float aspect() {
    static float a = 16.f / 9.f;
    static ULONGLONG next = 0;
    if (const ULONGLONG t = GetTickCount64(); t >= next) {
        next = t + 500;
        const HWND w = GetForegroundWindow();
        DWORD pid = 0;
        RECT r{};
        if (w && GetWindowThreadProcessId(w, &pid) && pid == GetCurrentProcessId() && GetClientRect(w, &r) && r.right > 0 && r.bottom > 0) a = float(r.right) / float(r.bottom);
    }
    return a;
}
void rect(float x, float y, float w, float h, uint32_t c) { drawRect(x, y, w, h, c); }
void text(const std::string& s, float x, float middle, float size, uint32_t c, int align) {
    drawText(s.c_str(), x + 0.0008f, middle - 0.5f * size + 0.0012f, size, 0x000000A0u, align);
    drawText(s.c_str(), x, middle - 0.5f * size, size, c, align);
}
}  // namespace screen
