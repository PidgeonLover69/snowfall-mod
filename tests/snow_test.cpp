// The game-thread part of the snow against an empty stretch of memory in place of the game: the snow draw is switched on and
// off, the game's own settings are left alone before and after, and the hail's entry is found as the game finds it.
#include <windows.h>

#include <cstdarg>
#include <cstdio>

void logf(const char* f, ...) { va_list a; va_start(a, f), printf("  "), vprintf(f, a), va_end(a), puts(""); }

#include "../src/snow.cpp"

static int g_bad = 0;
static void check(bool ok, const char* what) { printf("%s: %s\n", ok ? "ok" : "FAILED", what), g_bad += !ok; }
static void nothing(uint8_t*) {}

int main() {
    using namespace snow;
    uint8_t* const image = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x0AC00000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (!image) return puts("FAILED: no memory"), 2;
    image[kApply.at] = 0xC3;                                         // returns at once
    const uint8_t number[] = {0xB8, 0x34, 0x12, 0, 0, 0xC3};         // returns a number
    memcpy(image + kFindSky.at, number, sizeof number);
    g_image = image, g_update = &nothing;

    static uint8_t first[0x1000], second[0x1000];
    const auto mode = [](uint8_t* m) -> uint32_t& { return *reinterpret_cast<uint32_t*>(m + kModeAt); };
    const auto run = [&](uint8_t* m, float level, bool on) {
        Wish w;
        w.on = on, w.amount = 1, w.seconds = 0, w.sky = false, want(w);
        for (int i = 0; i < 4; ++i) cell<float>(kLevel) = level, onUpdate(m), Sleep(2);
    };
    mode(first) = 2, first[kAllAt] = 7;
    run(first, 0, false), check(mode(first) == 2 && first[kAllAt] == 7, "before any snow nothing is touched");
    mode(first) = 0;
    run(first, 1, true), check(mode(first) == kModeSnow && first[kAllAt] == 1 && lies(), "the snow draw is on");
    run(first, 0, false), check(mode(first) == kModeOff && !lies(), "and off again");
    mode(first) = 2, first[kAllAt] = 7;
    run(first, 0, false), check(mode(first) == 2 && first[kAllAt] == 7, "afterwards the game's own choice stays");
    run(first, 1, true), mode(second) = 2, second[kAllAt] = 7;
    run(second, 0, false), check(mode(second) == 2 && second[kAllAt] == 7, "a new manager after the snow is not touched");
    run(second, 1, true), check(mode(second) == kModeSnow, "snow again");
    run(second, 0, false);

    static uint32_t kinds[5 * kFallBytes / 4];
    for (uint32_t i = 0; i < 5; ++i) kinds[i * kFallBytes / 4] = 1000 + i;
    cell<void*>(kFallKinds) = kinds, cell<uint32_t>(kFallCount) = 5;
    uint8_t* const at = image + kHailAsked;
    const uint32_t wanted = 1003;
    const int32_t to = int32_t(kFallSearch) - int32_t(kHailAsked) - 10;
    at[0] = 0xB9, memcpy(at + 1, &wanted, 4), at[5] = 0xE8, memcpy(at + 6, &to, 4);
    check(hail() == 3, "the hail's entry is found with the game's own number");
    kinds[3 * kFallBytes / 4] = 0, check(hail() == kNone, "and none when it is not in the list");
    puts(g_bad ? "FAILED" : "ALL GOOD");
    return g_bad ? 1 : 0;
}
