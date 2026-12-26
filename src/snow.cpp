#include "guarded.h"
#include "snow.h"

#include "log.h"

#include <windows.h>

#include <intrin.h>

#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace snow {
namespace {
constexpr uint32_t kBuild = 1794606036u;
// ---- where things are in this version of the game --------------------------------------------------------------------
// Code is known by a checksum of its first bytes (FNV-1a, 64 bits); nothing of it stands here.
struct Code { uint32_t at, bytes; uint64_t sum; };
const Code kUpdate = {0x00F6D270, 7, 0xE38BE9E43FE7B282ull}, kPrepare = {0x03A07860, 12, 0xFB9879C75EE94903ull}, kSetFall = {0x00E5FBD0, 14, 0x9156BCA328BB207Dull};
const Code kApply = {0x03A07550, 32, 0x3666CC5BC7751747ull}, kBind = {0x050983A0, 15, 0x7F27053FC19C1F81ull}, kFindSky = {0x01CD5210, 11, 0x42993DDA8A4089CAull},
           kPictureOf = {0x00134770, 15, 0xE884D9DE6BF13306ull};
const Code kReaders[] = {   // the code that reads and writes the values below: when it is as expected, so are they
    {0x00F6C919, 12, 0xDA56AB495E03DFD9ull}, {0x05780FF0, 23, 0x9F447DD0A1F9C63Full}, {0x04E03060, 10, 0x2BFDE6C1026F793Full}, {0x01F6D024, 8, 0xF73FD25DE49CBB2Dull},
    {0x01F6D094, 8, 0x117E6F5E2BFC15E2ull}, {0x03A07962, 9, 0x1BA77B5F71E4B874ull}, {0x03A079AB, 8, 0xAD2A9EED6131895Full}, {0x011A9430, 8, 0x45EF2B493A8E608Eull},
    {0x00206ECE, 16, 0x724682B24D90F9CEull}, {0x002076C0, 12, 0xA5EA208BCC248404ull}, {0x011A9089, 7, 0x12314C40094A5672ull}, {0x03A07D10, 35, 0x8C0D1C6D8EFA2453ull},
    {0x02370EC5, 32, 0x79BB6A0051566DEDull}, {0x02371BA6, 16, 0xFB2EA9499C059E17ull}, {0x0022F09D, 7, 0x47C019A223DD4DA9ull}, {0x0022F499, 7, 0x9157BC32A0F09149ull},
    {0x00E5F9BC, 6, 0x1720AA0A2A46BB9Full}, {0x00E5FA33, 5, 0x2C588CA3C5921F94ull}, {0x00E5FA66, 5, 0x20F00186F06D77FDull},
    {0x057827D1, 8, 0xBEAF5251DF5AB300ull}};
const Code kBlend = {0x06176200, 8, 0xAF045BB4DEBD3303ull};   // a table another snow would have changed
constexpr uint32_t kLevelWanted = 0x0AB46408, kLevel = 0x0AB46208, kRows = 0x091651B8 + 0x40, kSpeckle = 0x091650B0 + 12, kRoofView = 0x08527BC0, kRoofsDrawn = 0x06BA7CD0, kRoofs = 0x08FDC520, kFrame = 0x0A210D14;
constexpr uint32_t kSkyKind = 0x0AB461B0, kSkyWhole = 0x0AB461B4, kSkyLeft = 0x0AB461B8, kSkyShare = 0x0AB461BC;
constexpr uint32_t kFallCount = 0x09E6FC5C, kFallKinds = 0x09E6FC60, kFallForced = 0x09E6FFE8, kAfterRain = 0x00E5FA38, kAfterHail = 0x00E5FA6B, kHailAsked = 0x00E5FB02, kFallSearch = 0x00E5FB90;
constexpr size_t kModeAt = 0x220, kAllAt = 0x810, kFarSlotAt = 0x2C8, kFallBytes = 0x240, kTargetPicture = 8, kPictureResource = 0x20, kViewScale = 0xEF0, kViewOffset = 0xF10;
constexpr uint32_t kModeOff = 0, kModeSnow = 3, kNone = 0xFFFFFFFFu, kOvercast = 0x5EBC0DF0u;   // the last: the number of the game's grey sky

uint8_t* g_image = nullptr;
template <class T> T& cell(uint32_t at) { return *reinterpret_cast<T*>(g_image + at); }
template <class F> F code(const Code& c) { return reinterpret_cast<F>(g_image + c.at); }

bool summed(const uint8_t* from, size_t n, uint64_t* sum) {
    if (!guarded::readable(reinterpret_cast<uint64_t>(from), n)) return false;
    __try {
        uint64_t h = 0xCBF29CE484222325ull;
        for (size_t i = 0; i < n; ++i) h = (h ^ from[i]) * 0x100000001B3ull;
        *sum = h;
        return true;
    } __except (guarded::onlyMissing(GetExceptionCode())) {
        return false;
    }
}
bool same(const Code& c) {
    uint64_t h = 0;
    return summed(g_image + c.at, c.bytes, &h) && h == c.sum;
}

// ---- what is wanted ---------------------------------------------------------------------------------------------------
SRWLOCK g_lock = SRWLOCK_INIT;
Wish g_wish;
Fall g_fall;
ULONGLONG g_fallAt = 0;
std::atomic<bool> g_started{false}, g_holding{false}, g_over{false};
std::atomic<float> g_cover{0.f};
std::atomic<uint32_t> g_prepared{0}, g_ticks{0}, g_rows{0}, g_noRoofs{0}, g_quietFall{0};
Wish wish() {
    AcquireSRWLockShared(&g_lock);
    Wish w = g_wish;
    ReleaseSRWLockShared(&g_lock);
    if (g_over) w.on = false, w.seconds = 0;
    return w;
}
float clamped(float v) { return v > 0 ? std::min(1.f, v) : 0.f; }

using Step = void (*)(uint8_t*);
using SetFall = void (*)(float, uint32_t, uint8_t, float, float, float, void*);
Step g_update = nullptr, g_prepare = nullptr;
SetFall g_setFall = nullptr;

// ---- the sky: the grey one is laid over the game's weather at up to 98 percent, never as the weather itself ----------
constexpr float kSkyMost = 0.98f, kSkyStep = 1.f / 240.f, kSkyFullFrom = 0.3f, kSkyMs = 1.0e6f;
float g_skyShare = 0;
void skyTick(float level, bool wanted) {
    const float want = wanted && level > 0 ? kSkyMost * std::min(1.f, level / kSkyFullFrom) : 0.f;
    if (want <= 0 && g_skyShare <= 0) return;
    static uint32_t kind = kNone;
    if (kind == kNone) kind = code<uint32_t (*)(uint32_t)>(kFindSky)(kOvercast);
    uint32_t& set = cell<uint32_t>(kSkyKind);
    if (kind == kNone || (set != kNone && set != kind) || (set == kNone && want <= 0)) { g_skyShare = 0; return; }   // the game has put something there itself
    const float from = set == kNone ? 0.f : g_skyShare, share = from + std::max(-kSkyStep, std::min(kSkyStep, want - from));
    if (share <= 0) {
        g_skyShare = 0, set = kNone, cell<float>(kSkyShare) = 0;
        return;
    }
    g_skyShare = share;
    cell<float>(kSkyLeft) = kSkyMs * (1.f - share), cell<float>(kSkyWhole) = kSkyMs;
    set = kind;
}

// ---- the game's picture from above --------------------------------------------------------------------------------------
void* roofs() {   // its target, when it is drawn and has a picture
    uint8_t* const t = cell<uint8_t*>(kRoofs);
    return cell<uint8_t>(kRoofsDrawn) && t && *reinterpret_cast<void**>(t + kTargetPicture) ? t : nullptr;
}
bool roofView(float scale[3], float offset[3]) {
    const uint8_t* const view = cell<uint8_t*>(kRoofView);
    const int frame = cell<int>(kFrame);
    if (!view || frame < 0 || frame > 1) return false;
    memcpy(scale, view + kViewScale + 16 * frame, 12), memcpy(offset, view + kViewOffset + 16 * frame, 12);
    for (int i = 0; i < 3; ++i) if (!std::isfinite(scale[i]) || scale[i] == 0 || !std::isfinite(offset[i])) return false;
    scale[1] = -scale[1], offset[1] = 1.f - offset[1];
    return true;
}

// ---- what falls ---------------------------------------------------------------------------------------------------------
struct Look { float speed[2], metres[2], share, wind[2]; };
const Look kLight = {{0.7f, 1.2f}, {0.008f, 0.022f}, 0.4f, {0.2f, -0.12f}}, kHeavy = {{0.9f, 1.6f}, {0.010f, 0.032f}, 1.0f, {0.35f, -0.2f}}, kBlizzard = {{2.0f, 3.2f}, {0.010f, 0.032f}, 1.6f, {4.0f, -2.3f}};
void publish(const Wish& w, float level, const float scale[3], const float offset[3], bool under) {
    Fall f;
    if (w.flakes != Flakes::None && level > 0) {
        const bool light = w.flakes == Flakes::Light || (w.flakes == Flakes::ByAmount && level < 0.5f);
        const Look& l = light ? kLight : w.flakes == Flakes::Blizzard ? kBlizzard : kHeavy;
        f.share = l.share * (light ? std::min(1.f, level / 0.5f) : level) * w.rate;
        for (int i = 0; i < 2; ++i) f.metres[i] = l.metres[i] * w.size, f.speed[i] = l.speed[i], f.wind[i] = l.wind[i];
        f.roofs = under;
        if (under) memcpy(f.scale, scale, 12), memcpy(f.offset, offset, 12);
    }
    AcquireSRWLockExclusive(&g_lock);
    g_fall = f, g_fallAt = GetTickCount64();
    ReleaseSRWLockExclusive(&g_lock);
}
// The game draws its picture from above only while something falls. So its hail is on while snow lies, with no hail in it, and
// its rain is off. Which entry of its list is the hail's is asked for as the game asks for it, with the number in its own code.
uint32_t hail() {
    static const uint32_t wanted = [] {
        const uint8_t* const at = g_image + kHailAsked;   // load a number, call the search
        int32_t to = 0;
        uint32_t n = 0;
        memcpy(&n, at + 1, 4), memcpy(&to, at + 6, 4);
        const bool known = at[0] == 0xB9 && at[5] == 0xE8 && kHailAsked + 10 + to == kFallSearch;
        if (!known) logf("snow: the game's hail is not where it was expected: no roofs");
        return known ? n : 0u;
    }();
    const uint8_t* const kinds = cell<uint8_t*>(kFallKinds);
    if (!wanted || !kinds) return kNone;
    for (uint32_t i = 0, n = std::min<uint32_t>(64, cell<uint32_t>(kFallCount)); i < n; ++i) if (*reinterpret_cast<const uint32_t*>(kinds + i * kFallBytes) == wanted) return i;
    return kNone;
}
bool mayFall(uint32_t kind) {
    const uint8_t* const kinds = cell<uint8_t*>(kFallKinds);
    if (!g_holding || cell<int>(kFallForced) >= 0 || !kinds || kind >= std::min<uint32_t>(64, cell<uint32_t>(kFallCount))) return false;
    const auto picture = code<void* (*)(uint64_t, void*)>(kPictureOf);
    for (size_t at : {0x08, 0x10, 0x18, 0x20}) {
        uint64_t name = 0;
        memcpy(&name, kinds + kind * kFallBytes + at, 8);
        if (name && !picture(name, nullptr)) return false;
    }
    return true;
}
void onSetFall(float dt, uint32_t kind, uint8_t fresh, float amount, float size, float rate, void* slot) {
    static std::atomic<bool> ready{false};
    const uint32_t from = uint32_t(static_cast<uint8_t*>(_ReturnAddress()) - g_image);
    if (from == kAfterHail) {
        const uint32_t its = g_holding ? hail() : kNone;
        const bool may = mayFall(its);
        ready.store(may, std::memory_order_relaxed);
        if (may) {
            const float level = clamped(cell<float>(kLevel));
            g_quietFall.fetch_add(1, std::memory_order_relaxed);
            return g_setFall(dt, its, fresh, level, level, 0.f, slot);
        }
    } else if (from == kAfterRain && g_holding && ready.load(std::memory_order_relaxed)) {
        kind = kNone;
    }
    g_setFall(dt, kind, fresh, amount, size, rate, slot);
}

// ---- once a frame ---------------------------------------------------------------------------------------------------------
void onUpdate(uint8_t* manager) {
    static float before = -0.01f;
    static LARGE_INTEGER last{}, per{};
    static uint8_t* appliedTo = nullptr;
    static uint32_t applied = kNone;
    if (manager) {
        g_ticks.fetch_add(1, std::memory_order_relaxed);
        const Wish w = wish();
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        if (!per.QuadPart) QueryPerformanceFrequency(&per), last = now;
        const float dt = std::min(0.1f, float(double(now.QuadPart - last.QuadPart) / double(per.QuadPart)));
        last = now;
        const float goal = w.on ? std::min(clamped(w.amount), w.waits ? 0.01f : 1.f) : 0.f, step = w.seconds > 0.05f ? dt / w.seconds : 1.f;
        float cover = g_cover.load(std::memory_order_relaxed);
        cover += std::max(-step, std::min(step, goal - cover));
        g_cover.store(cover, std::memory_order_relaxed);
        float& wanted = cell<float>(kLevelWanted);
        if (cover > 0) {
            if (!g_holding) before = wanted, g_holding = true;
            wanted = cover;
        } else if (g_holding) {
            wanted = before, g_holding = false;
            publish(Wish{}, 0, nullptr, nullptr, false);
        }
        const float level = g_holding ? cell<float>(kLevel) : 0.f;
        skyTick(level, w.sky);
        uint32_t& mode = *reinterpret_cast<uint32_t*>(manager + kModeAt);
        const uint32_t want = level > 0 ? kModeSnow : kModeOff;
        if (level <= 0 && applied != kNone && (appliedTo != manager || (applied == want && mode == want))) {   // the snow is gone: the game's again
            if (appliedTo == manager) manager[kAllAt] = 0;
            applied = kNone, appliedTo = nullptr;
        }
        const bool ours = applied != kNone;   // never touched while no snow was asked for
        if (mode != want && (ours || want != kModeOff) && !(appliedTo == manager && applied == want)) {
            const uint32_t was = mode;
            mode = want;
            code<Step>(kApply)(manager);
            appliedTo = manager, applied = want;
            logf("snow: the game's snow draw %u -> %u at level %.3f", was, want, double(level));
        }
        if (ours) manager[kAllAt] = (mode & ~1u) == 2 ? 1 : 0;
    }
    g_update(manager);
}

// ---- before the snow draw is written down -------------------------------------------------------------------------------------
void onPrepare(uint8_t* manager) {
    g_prepared.fetch_add(1, std::memory_order_relaxed);
    if (!manager || !g_holding) return g_prepare(manager);
    const Wish w = wish();
    const float level = clamped(cell<float>(kLevel));
    float scale[3] = {}, offset[3] = {};
    void* const above = roofs();
    const bool under = roofView(scale, offset) && above;
    constexpr float kFrom = 1.2f, kTo = 2.2f;   // metres above the ground where a cover begins and is whole
    float speckle[2];   // the sizes the game's own snow table gives its speckle, in turns of the picture for 512 metres
    for (int i = 0; i < 2; ++i) { const float v = cell<float>(kSpeckle + 4 * i); speckle[i] = v >= 1 && v <= 2000 ? v / 512.f : i ? 0.025f : 0.3f; }
    const float rows[12] = {scale[0], scale[1], scale[2], under ? 1.f : 0.f, offset[0], offset[1], offset[2], level, kFrom, 1.f / (kTo - kFrom), speckle[0], speckle[1]};
    for (int i = 0; i < 12; ++i) cell<float>(kRows + 4 * i) = under || i > 6 ? rows[i] : 0.f;
    g_rows.fetch_add(1, std::memory_order_relaxed);
    if (!under) g_noRoofs.fetch_add(1, std::memory_order_relaxed);
    g_prepare(manager);
    if (above) code<void (*)(uint32_t, void*)>(kBind)(*reinterpret_cast<uint16_t*>(manager + kFarSlotAt), above);
    publish(w, level, scale, offset, under);
}
}  // namespace

Standing check(uint8_t* image, uint32_t build) {
    g_image = image;
    if (!image || build != kBuild) return Standing::OtherGame;
    if (!same(kBlend)) return Standing::OtherSnow;
    for (const Code* c : {&kUpdate, &kPrepare, &kSetFall, &kApply, &kBind, &kFindSky, &kPictureOf}) if (!same(*c)) { logf("snow: the code at +%X is another one", c->at); return Standing::OtherSnow; }
    for (const Code& c : kReaders) if (!same(c)) { logf("snow: the code at +%X is another one", c.at); return Standing::OtherSnow; }
    return Standing::Fine;
}
bool start() {
    if (g_started) return true;
    struct Hook { const Code* at; void* to; void** was; };
    const Hook hooks[] = {{&kUpdate, reinterpret_cast<void*>(&onUpdate), reinterpret_cast<void**>(&g_update)}, {&kPrepare, reinterpret_cast<void*>(&onPrepare), reinterpret_cast<void**>(&g_prepare)},
                          {&kSetFall, reinterpret_cast<void*>(&onSetFall), reinterpret_cast<void**>(&g_setFall)}};
    MH_STATUS s = MH_Initialize();
    if (s != MH_OK) { logf("snow: hooks cannot be made (%s)", MH_StatusToString(s)); return false; }
    for (const Hook& h : hooks) if (s == MH_OK) s = MH_CreateHook(g_image + h.at->at, h.to, h.was);
    if (s == MH_OK) s = MH_EnableHook(MH_ALL_HOOKS);
    if (s != MH_OK) { logf("snow: a hook was refused (%s)", MH_StatusToString(s)); MH_Uninitialize(); return false; }
    g_started = true;
    logf("snow: ready");
    return true;
}
void want(const Wish& w) {
    AcquireSRWLockExclusive(&g_lock);
    g_wish = w;
    ReleaseSRWLockExclusive(&g_lock);
}
void stop() { g_over = true; }
float cover() { return g_cover.load(std::memory_order_relaxed); }
bool lies() { return g_holding; }
bool falls(Fall* out) {
    AcquireSRWLockShared(&g_lock);
    const bool fresh = g_fallAt && GetTickCount64() - g_fallAt < 250 && g_fall.share > 0;
    if (fresh) *out = g_fall;
    ReleaseSRWLockShared(&g_lock);
    return fresh;
}
std::string report() {
    char b[200];
    snprintf(b, sizeof b, "snow lies %.2f, ticks %u, draws prepared %u, with our rows %u, without the picture from above %u, quiet hail %u, sky %.2f", double(cover()), g_ticks.load(), g_prepared.load(), g_rows.load(), g_noRoofs.load(), g_quietFall.load(), double(g_skyShare));
    return b;
}
}  // namespace snow
