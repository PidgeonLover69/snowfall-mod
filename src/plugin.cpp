// Snowfall: loaded by the script loader beside it. Starts the drawing part at once and the rest with the game's scripts.
#include "buttons.h"
#include "drawing.h"
#include "early.h"
#include "game.h"
#include "menu.h"
#include "settings.h"
#include "snow.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

HMODULE g_module = nullptr;

void logf(const char* f, ...) {
    static SRWLOCK lock = SRWLOCK_INIT;
    static FILE* file = nullptr;
    static long written = 0;
    char b[2500];
    va_list a;
    va_start(a, f), vsnprintf(b, sizeof b, f, a), va_end(a);
    SYSTEMTIME t;
    GetLocalTime(&t);
    AcquireSRWLockExclusive(&lock);
    if (!file) CreateDirectoryW(settings::folder().c_str(), nullptr), file = _wfsopen((settings::folder() + L"Snowfall.log").c_str(), L"w", _SH_DENYWR);
    if (file && written < 4 << 20) written += fprintf(file, "[%02d:%02d:%02d.%03d] %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, b), fflush(file);
    ReleaseSRWLockExclusive(&lock);
}

namespace {
// The functions of the controller and keyboard in the game, by their numbers.
constexpr uint32_t kMap[] = {0xE31C6A41u, 0x171910DCu, 0xC8722109u};
constexpr uint32_t kWheel[] = {0xAC4BD4F1u, 0x972F8D1Eu, 0xCE303F91u};
constexpr uint32_t kPlaying[] = {0xD82E0BD2u, 0x4A903C11u, 0x4F444B42u, 0xD9D0E1C0u, 0xCEFD9220u, 0xDB096B85u, 0xDE794E3Eu, 0xB73BCA77u, 0xE6360A8Eu, 0xE30CD707u,
                                 0xB2F377E8u, 0x07CE1E61u, 0xF84FA74Fu, 0xAC4BD4F1u, 0x9959A6F0u, 0x4CF871D0u, 0xD2EE3B1Eu, 0x972F8D1Eu, 0xCEE12B50u};
constexpr int kView = 0x0020, kLB = 0x0100;
// The dragon mod beside this one, with View for its own menu: then it alone looks after the map.
bool otherHasView(double now) {
    static double next = 0;
    static bool has = false;
    if (now < next) return has;
    next = now + 5.0, has = false;
    if (!GetModuleHandleW(L"DragonMode.asi")) return false;
    FILE* const f = _wfsopen((settings::folder() + L"..\\DragonMode\\DragonMode.ini").c_str(), L"r", _SH_DENYNO);
    char line[300];
    while (f && fgets(line, sizeof line, f)) {
        const char* const is = strchr(line, '=');
        if (is && !strncmp(line, "menu_pad", 8)) {
            std::string pad(is + 1, strcspn(is + 1, ";\r\n"));
            has = (std::max(0, buttons::padFrom(pad)) & kView) != 0;
        }
    }
    if (f) fclose(f);
    return has;
}
// View opens the map as soon as it is pressed, and then every script stands still. So while View belongs to this mod, a short
// press of it alone sets it free for the next press.
void mapWaits(double now, const keys::Pad& p, bool wanted) {
    static double since = 0, freeUntil = 0;
    static bool plain = false;
    if (!wanted) { since = freeUntil = 0; return; }
    if (now < freeUntil) return;
    if (p.buttons & kView) {
        if (since <= 0) since = now, plain = true;
        plain = plain && p.buttons == kView && p.leftTrigger < 60 && p.rightTrigger < 60;
    } else if (since > 0) {
        if (plain && now - since < 0.35) freeUntil = now + 2.5, util::notify("View once more: the map");
        since = 0;
    }
    for (uint32_t c : kMap) for (int group : {0, 2}) PAD::DISABLE_CONTROL_ACTION(group, c, TRUE);
}
// LB opens the weapon wheel while it is held: it comes a moment later, so that a quick LB and D-pad does not flash it up.
void wheelWaits(double now, const keys::Pad& p, int held) {
    static double since = 0;
    if (!(p.buttons & kLB)) { since = 0; return; }
    if (since <= 0) since = now;
    if (now - since < 0.22 || (held & kLB)) for (uint32_t c : kWheel) PAD::DISABLE_CONTROL_ACTION(0, c, TRUE);
}
void quiet() {   // while a new button is asked for, the buttons do nothing in the game
    for (uint32_t c : kPlaying) for (int group : {0, 2}) PAD::DISABLE_CONTROL_ACTION(group, c, TRUE);
}
std::string program() {   // its name without the folder, and its version
    wchar_t path[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, path, MAX_PATH - 1);
    const wchar_t* const slash = wcsrchr(path, L'\\');
    char name[300] = "";
    WideCharToMultiByte(CP_UTF8, 0, slash ? slash + 1 : path, -1, name, sizeof name - 1, nullptr, nullptr);
    std::string s = name;
    const HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16));
    const HGLOBAL h = r ? LoadResource(nullptr, r) : nullptr;
    const uint32_t* const w = h ? static_cast<const uint32_t*>(LockResource(h)) : nullptr;
    for (DWORD i = 0; w && i + 4 <= SizeofResource(nullptr, r) / 4; ++i)
        if (w[i] == 0xFEEF04BDu) { s += " " + std::to_string(w[i + 2] >> 16) + "." + std::to_string(w[i + 2] & 0xFFFF) + "." + std::to_string(w[i + 3] >> 16) + "." + std::to_string(w[i + 3] & 0xFFFF); break; }
    return s;
}
std::string opens() {
    const settings::Values& v = settings::now;
    const std::string k = v.menuKey ? buttons::keyName(v.menuKey) : "", p = v.menuPad ? buttons::padName(v.menuPad) : "";
    return k + (k.empty() || p.empty() ? "" : " or ") + p;
}
const char* g_off = nullptr;   // why the snow stays off
bool begun() {                 // once: the game's code is compared, then the hooks are placed
    static bool asked = false;
    if (asked) return !g_off;
    asked = true;
    switch (snow::check(static_cast<uint8_t*>(getGameBase()), getGameVersion())) {
        case snow::Standing::Fine: break;
        case snow::Standing::OtherGame: g_off = "Snowfall: this version of the game is not supported, so the mod stays off."; return false;
        default: g_off = "Snowfall: this build already has snow of its own or was changed in the same place, so the mod stays off."; return false;
    }
    if (!snow::start()) g_off = "Snowfall: it could not hook into the game here, so the mod stays off.";
    return !g_off;
}
const char* whyOff() { return g_off ? g_off : drawing::why(); }

void scriptMain() {
    static unsigned runs = 0;
    const unsigned mine = ++runs;
    const uint32_t loader = getHookVersion();
    logf("Snowfall 1.0.3: scripts run%s, game build %u, loader %u.%u.%u, program %s", mine > 1 ? " again" : "", getGameVersion(), loader >> 16, loader >> 8 & 255, loader & 255, program().c_str());
    keys::start();
    if (mine > 1) menu::shut();
    double hello = 0, report = 0, silent = 0, lost = 0, together = 0;
    int heldBefore = 0;
    unsigned drawnAt = 0, foundAt = 0, askedAt = 0;
    drawing::Arrived since{};
    bool told = false, on = false;
    const char* spoken = nullptr;
    while (mine == runs) {   // a newer one takes over
        const double now = util::now();
        settings::look(now);
        keys::frame();
        if (hello <= 0 && game::there()) hello = now, begun(), drawing::want();
        const char* const why = whyOff();
        if (hello > 0 && !told && now - hello > 4.0) {
            told = true;
            if (!why && settings::firstStart) menu::hint(opens() + " opens the Snowfall menu. You can change this there under Buttons.", 14.0);
            else if (!why) util::notify("Snowfall: %s opens the menu", opens().c_str());
        }
        if (told && why && why != spoken) spoken = why, util::notify("%s", why), logf("stays off: %s", drawing::said().c_str());
        if (told) if (const std::string t = settings::trouble(); !t.empty()) util::notify("%s", t.c_str());

        // what is wanted, told to the game's thread
        const settings::Values& v = settings::now;
        const bool may = hello > 0 && !why && !drawing::loading();
        snow::Wish w;
        // The game's own snow is switched on only when the PC side hears the marks around it, and so can take its place.
        const bool asks = may && v.snow, hears = drawing::heard();
        w.on = asks && hears, w.waits = drawing::drawn() == 0, w.amount = v.amount * 0.01f, w.seconds = v.seconds;
        w.flakes = snow::Flakes(v.flakes), w.rate = v.rate * 0.01f, w.size = v.size * 0.01f, w.sky = v.sky;
        snow::want(w);
        const bool active = asks || snow::lies();
        drawing::set(active);
        if (active != on) on = active, silent = lost = 0, logf("snow: %s", on ? "begins" : "is gone");
        if (why && told && snow::lies()) snow::stop();
        // never a half thing: when the snow cannot be drawn in place of the game's, it goes again
        bool gone = false;
        if (asks && !hears) {
            const unsigned n = drawing::asked();
            if (silent <= 0) silent = now, askedAt = n;
            else if ((now - silent > 6.0 && n - askedAt > 600) || now - silent > 40.0) gone = true;
        }
        // No clock decides whether it works, but what arrives: while the layer leaves the draw out, its program is still being
        // made, and that takes as long as it takes. Until then there is only a breath of snow.
        if (asks && hears && snow::lies()) {
            const unsigned n = drawing::found(), d = drawing::drawn();
            const drawing::Arrived a = drawing::arrived();
            if (lost <= 0 || d != drawnAt || drawing::making()) lost = now, drawnAt = d, foundAt = n, since = a;
            else if (a.left - since.left > 60) gone = true;                                   // drawn in a way this mod does not know
            else if (n - foundAt > 300 && a.marks - since.marks < 30 && now - lost > 10) gone = true;   // the marks get lost
            else if (now - lost > 120) gone = true;
        } else {
            lost = 0;
        }
        if (gone && !g_off) {
            logf("not drawn: %s; %s", drawing::said().c_str(), snow::report().c_str());
            snow::stop();
            g_off = "Snowfall: snow cannot be drawn on this setup, so the mod stays off.";
            spoken = g_off, util::notify("%s", g_off);
        }
        if (on && now >= report) report = now + 20.0, logf("%s; %s", snow::report().c_str(), drawing::said().c_str());

        keys::Pad p;
        keys::pad(&p);
        const int pad = v.menuPad;
        const bool view = ((pad & kView) || menu::catching()) && !otherHasView(now);
        mapWaits(now, p, !why && view);
        // Pressed together, not one long after the other: the D-pad has its own work in the weapon wheel.
        if (!(p.buttons & pad)) together = 0;
        else if (together <= 0) together = now;
        const bool quick = together > 0 && now - together < 0.7;
        const int held = pad && (p.buttons & pad) == pad && (heldBefore || quick) ? pad : 0;
        if (pad & kLB) wheelWaits(now, p, held);
        if ((view && (p.buttons & kView)) || held || quick) blockGameInput(VH_BLOCK_PAD_NAV);
        if (menu::catching()) quiet();
        else if (keys::pressed(v.menuKey) || (held && !heldBefore)) menu::toggle();
        heldBefore = held;
        if (menu::open()) blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
        menu::tick(now, p);
        menu::draw(now);
        WAIT(0);
    }
}
}  // namespace

static DWORD WINAPI startWhenKnown(void*) {
    early::wait([] { return getGameBase(); }, [] { return getGameVersion(); },
                [](void* image, unsigned build) { logf("Snowfall was loaded before the loader knew the game: starting now, build %u", build), drawing::start(image, build); }, [] { Sleep(5); });
    return 0;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(module);
    // The loader can load all mods again while the game runs. The first copy stays with its entries and its snow,
    // so a later copy only lends its name to the script of the first.
    const HANDLE shared = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 64, (L"Local\\snowfall-" + std::to_wstring(GetCurrentProcessId())).c_str());
    const bool later = shared && GetLastError() == ERROR_ALREADY_EXISTS;
    using Script = void (*)();
    Script* const first = shared ? static_cast<Script*>(MapViewOfFile(shared, FILE_MAP_WRITE, 0, 0, 64)) : nullptr;
    if (later && first && *first) {
        scriptRegister(module, *first);
        UnmapViewOfFile(first), CloseHandle(shared);
        return TRUE;
    }
    if (first) *first = scriptMain;
    g_module = module;
    HMODULE self = nullptr;   // entries of other tables lead here: it stays until the program ends
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&DllMain), &self);
    if (getGameBase() && getGameVersion()) drawing::start(getGameBase(), getGameVersion());
    else if (const HANDLE t = CreateThread(nullptr, 0, startWhenKnown, nullptr, 0, nullptr)) CloseHandle(t);   // the loader does not know the game yet
    scriptRegister(module, scriptMain);
    return TRUE;
}
