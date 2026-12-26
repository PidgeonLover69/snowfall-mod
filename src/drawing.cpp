#include "drawing.h"

#include "log.h"
#include "render/flakes.h"
#include "render/gameside.h"
#include "render/host.h"
#include "settings.h"

#include <windows.h>

#include <atomic>

namespace drawing {
namespace {
std::atomic<bool> g_want{false}, g_loaded{false};
std::atomic<const char*> g_failed{nullptr};
uint8_t* g_image = nullptr;
unsigned g_build = 0;

DWORD WINAPI worker(void*) {
    flakes::watchSwaps();
    // Other mods may put themselves before the same two calls: looked at again until both devices are there.
    using gameside::Standing;
    int late = 0;
    for (int i = 0; !g_want; ++i) {
        const bool waits = gameside::standing() == Standing::Waiting;
        if (!waits && (host::seen() || gameside::standing() != Standing::Watching)) break;
        gameside::watch(g_image, g_build);
        if (!host::seen()) host::watchDevices();
        if (!host::seen() && !waits && ++late == 50) host::lookForDevice();   // the game has its device already, so the layer has one too
        Sleep(i > 2000 ? 20 : 1);
    }
    if (gameside::standing() == Standing::Waiting) gameside::lookForDevice();   // the scripts run, so the game has its device
    if (gameside::standing() == Standing::Watching) {
        if (!host::seen()) host::lookForDevice();
        logf("drawing: %s", host::card().c_str());
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (!g_want) Sleep(100);
    for (int i = 0; i < 100 && gameside::standing() == Standing::Watching && !gameside::understood(); ++i) Sleep(20);   // its first views are read back
    if (const char* const off = why()) { g_failed = off; return 0; }
    std::string said;
    if (!host::load(&said)) {
        logf("drawing: not loaded: %s", said.c_str());
        g_failed = "Snowfall: the snow could not be prepared on this graphics card, so the mod stays off.";
        return 0;
    }
    logf("drawing: ready");
    g_loaded = true;
    for (;;) host::work(), Sleep(15);
}
}  // namespace

void start(void* image, unsigned build) {
    g_image = static_cast<uint8_t*>(image), g_build = build;
    if (!gameside::supported(g_image, build)) { gameside::watch(g_image, build); return; }   // says so, and nothing is hooked
    host::watchDevices();
    gameside::watch(g_image, g_build);
    if (const HANDLE t = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr)) CloseHandle(t);
}
void want() { g_want = true; }
const char* why() {
    if (g_failed) return g_failed;
    switch (gameside::standing()) {
        case gameside::Standing::Unknown: return "Snowfall: this version of the game is not supported, so the mod stays off.";
        case gameside::Standing::Late: return "Snowfall was loaded too late. Close the game and start it again.";
        case gameside::Standing::Waiting: return "Snowfall: not ready yet. Try again in a moment.";
        case gameside::Standing::Watching: break;
    }
    if (!host::seen() || !gameside::understood() || host::refused()) return "Snowfall: snow cannot be drawn on this setup, so the mod stays off.";
    return nullptr;
}
const char* whyNoFlakes() { return flakes::refused(); }
bool loading() { return !why() && !g_loaded; }
void set(bool on) {
    host::timing(settings::now.measure), flakes::timing(settings::now.measure);
    host::track(on), gameside::set(on);
}
unsigned drawn() { return host::drawn(); }
unsigned found() { return gameside::found(); }
unsigned asked() { return gameside::asked(); }
bool heard() { return host::heard(); }
bool making() { return host::making(); }
Arrived arrived() { const host::Arrived a = host::arrived(); return {a.marks, a.empty, a.left}; }
std::string said() { return host::report() + "; " + flakes::report() + "; " + gameside::report() + (host::refused() ? std::string("; refused: ") + host::refused() : ""); }
}  // namespace drawing
