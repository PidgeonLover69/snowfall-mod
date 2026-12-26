#include "../guarded.h"
#include "gameside.h"
#include "../log.h"
#include "host.h"
#include "slots.h"

#include <windows.h>
#include <d3d12.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace gameside {
namespace {
// Slots of the console's tables; later ones moved by two in this game's version of them.
constexpr uint32_t kBuild = 1794606036u, kDeviceImport = 0x6793C18u;
enum List : int { Reset = 10, Draw = 12, Blend = 23, Table = 36, Targets = 50, ResetX = 139, ListSlots = 160 };
enum Device : int { CreateQueue = 8, CreateList = 12, CreateConstants = 17, CreateTarget = 20, CreateListX = 73, DeviceSlots = 160 };
enum Queue : int { Present = 32, QueueSlots = 38 };
// A view as the layers write it into the game's descriptor memory: a tag, then 62 bits and a kind.
constexpr uint32_t kViewTag = 0x45495676u, kConstant = 1, kViewBytes = 32;
constexpr uint32_t kTargetTag = 0x56545276u;   // a target's record: this, a word, the picture
constexpr uint32_t kCameraEntry = 7, kCameraBytes = 480, kSnowEntry = 8, kSnowBytes = 144;
constexpr size_t kCameraAt = 192, kViewAt = 352;

slots::Tables g_lists(ListSlots), g_devices(DeviceSlots), g_queues(QueueSlots);
template <class F> F was(slots::Tables& t, void* self, int slot) { return reinterpret_cast<F>(t.original(self, slot)); }
std::atomic<Standing> g_standing{Standing::Waiting};
std::atomic<bool> g_on{false};
std::atomic<int> g_agree{0}, g_differ{0};
std::atomic<uint32_t> g_found{0}, g_badCamera{0}, g_covers{0}, g_presents{0}, g_planes{0}, g_asked{0};

bool copied(uint64_t from, void* to, size_t n) {   // memory that may go away
    return guarded::copy(from, to, n);
}
struct View { uint32_t kind = 0; uint64_t address = 0; uint32_t size = 0; };
bool viewAt(uint64_t handle, View* v) {
    uint32_t w[3];
    if (!copied(handle, w, sizeof w) || w[0] != kViewTag) return false;
    const uint64_t bits = uint64_t(w[2] & 0x3FFFFFFFu) << 32 | w[1];
    v->kind = w[2] >> 30;
    if (v->kind == kConstant) {
        const uint32_t size = uint32_t(bits >> 47);
        v->address = bits & ((1ull << 47) - 1), v->size = size >> 14 ? (size & 0x3FFF) << 8 : size;
    }
    return true;
}
uint64_t constantsAt(uint64_t table, uint32_t entry, uint32_t bytes) {
    View v;
    return table && viewAt(table + uint64_t(kViewBytes) * entry, &v) && v.kind == kConstant && v.size == bytes ? v.address : 0;
}

// ---- the camera of the very draw --------------------------------------------------------------------------------------
double dot(const double a[3], const double b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
bool eyeAt(uint64_t at, Eye* e, float proof[8][4]) {
    uint8_t raw[kCameraBytes];
    float place[3], m[4][4];
    if (!copied(at, raw, sizeof raw)) return false;
    memcpy(place, raw + kCameraAt, sizeof place), memcpy(m, raw + kViewAt, sizeof m);
    memcpy(proof[0], raw + kCameraAt, 16), memcpy(proof[1], m, sizeof m);
    double axis[4][3];
    for (int k = 0; k < 4; ++k) for (int r = 0; r < 3; ++r) { if (!std::isfinite(m[r][k])) return false; axis[k][r] = m[r][k]; }
    const double ahead = std::sqrt(dot(axis[3], axis[3]));
    if (!(ahead > 0.99 && ahead < 1.01) || !std::isfinite(m[3][2]) || m[3][2] == 0) return false;
    for (int r = 0; r < 3; ++r) {
        if (!std::isfinite(place[r]) || std::fabs(place[r]) >= 100000.f) return false;
        e->at[r] = -double(place[r]), e->back[r] = -axis[3][r] / ahead;
    }
    for (int k = 0; k < 2; ++k) {   // what leans ahead in the two side axes is the grid's offset
        const double lean = -dot(axis[k], e->back);
        double side[3];
        for (int r = 0; r < 3; ++r) side[r] = axis[k][r] + lean * e->back[r];
        const double scale = std::sqrt(dot(side, side));
        if (!(scale > 0.05 && scale < 200)) return false;
        double* const to = k ? e->up : e->right;
        for (int r = 0; r < 3; ++r) to[r] = side[r] / scale;
        (k ? e->sy : e->sx) = scale, e->jitter[k] = lean;
    }
    return true;
}

// ---- a list of the game -----------------------------------------------------------------------------------------------
struct State {
    uint32_t targets = 0;
    bool depth = false;
    uint64_t first = 0;         // the first target's handle
    uint64_t tables[32] = {};
    uint32_t changed = 0;       // tables not looked at yet
    int snow = -1;              // the one with the snow's constants
    uint64_t camera = 0;
    uint32_t begun = 0;         // the period in which its beginning was seen
    float blend[4] = {1, 1, 1, 1};
};
SRWLOCK g_stateLock = SRWLOCK_INIT;
std::unordered_map<void*, State*> g_states;
struct Near { void* list = nullptr; State* state = nullptr; };
thread_local Near t_near[4];
thread_local unsigned t_next = 0;
State* stateOf(void* list) {
    for (Near& n : t_near) if (n.list == list) return n.state;
    AcquireSRWLockExclusive(&g_stateLock);
    State*& slot = g_states[list];
    if (!slot) slot = new State;
    State* const s = slot;
    ReleaseSRWLockExclusive(&g_stateLock);
    t_near[t_next++ & 3] = {list, s};
    return s;
}
bool active() { return g_on.load(std::memory_order_relaxed); }
std::atomic<uint32_t> g_period{1};   // a new one each time the watching begins: what a list set before is not known
bool whole(const State& s) { return s.begun == g_period.load(std::memory_order_relaxed); }
void fresh(void* list) {
    State& s = *stateOf(list);
    s = State{}, s.begun = g_period.load(std::memory_order_relaxed);
}

// Pictures the game hands to the screen, and the targets that draw into them.
SRWLOCK g_shownLock = SRWLOCK_INIT;
std::unordered_map<uint64_t, void*> g_targetOf;
std::unordered_set<void*> g_shown;
bool drawsShown(uint64_t handle) {
    AcquireSRWLockShared(&g_shownLock);
    const auto t = g_targetOf.find(handle);
    const bool met = t != g_targetOf.end(), yes = met && g_shown.count(t->second);
    ReleaseSRWLockShared(&g_shownLock);
    if (met) return yes;
    struct { uint32_t tag, word; void* picture; } r{};   // made before this mod: its record tells, asked once
    if (!copied(handle, &r, sizeof r) || r.tag != kTargetTag) r.picture = nullptr;
    AcquireSRWLockExclusive(&g_shownLock);
    const bool shows = g_shown.count(g_targetOf.emplace(handle, r.picture).first->second) != 0;
    ReleaseSRWLockExclusive(&g_shownLock);
    return shows;
}

using BlendF = void (*)(void*, const float*);
using DrawF = void (*)(void*, uint32_t, uint32_t, uint32_t, uint32_t);
// The mark is what the draw itself has set, and the game's factor comes back after it: a layer may keep such calls until the next
// draw and then pass on the last one only. The mark says which factor is the game's, and the PC side sets that for the draw.
template <class DrawIt> void marked(void* list, const State& s, host::Mark kind, uint32_t number, DrawIt draw) {
    float m[4];
    host::marker(kind, number, s.blend, m);
    const BlendF set = was<BlendF>(g_lists, list, Blend);
    set(list, m);
    draw();
    set(list, s.blend);
}
bool snowDraw(State& s) {   // looks only at tables that were set since the last draw with four targets
    // Behind the end of another table may lie what an earlier picture left there, and it looks right. The proof on the card says
    // which table is the one, and from then on only that one counts.
    const int one = host::provenTable();
    if (one < 0) {
        s.changed &= ~host::otherTables();
        if (s.snow >= 0 && (host::otherTables() >> s.snow & 1)) s.snow = -1;
    } else {
        s.changed &= 1u << one;
        if (s.snow != one) s.snow = -1;
    }
    for (unsigned long i; _BitScanForward(&i, s.changed); s.changed &= s.changed - 1) {
        const uint64_t at = constantsAt(s.tables[i], kSnowEntry, kSnowBytes) ? constantsAt(s.tables[i], kCameraEntry, kCameraBytes) : 0;
        if (at) s.snow = int(i), s.camera = at;
        else if (s.snow == int(i)) s.snow = -1;
    }
    return s.snow >= 0;
}
void onDraw(void* l, uint32_t n, uint32_t instances, uint32_t from, uint32_t first) {
    const DrawF draw = was<DrawF>(g_lists, l, Draw);
    if (active()) {
        State& s = *stateOf(l);
        if (!whole(s)) return draw(l, n, instances, from, first);
        if (s.targets == 4 && snowDraw(s)) {
            Seen seen;
            uint32_t number = 0;
            if (eyeAt(s.camera, &seen.eye, seen.proof)) {
                g_found.fetch_add(1, std::memory_order_relaxed);
                seen.falls = snow::falls(&seen.fall);
                seen.table = s.snow;
                number = host::offer(seen);
            } else {
                g_badCamera.fetch_add(1, std::memory_order_relaxed);
            }
            return marked(l, s, host::Mark::Snow, number, [&] { draw(l, n, instances, from, first); });
        }
        if (s.targets == 1 && !s.depth && n == 3 && g_planes.load(std::memory_order_relaxed) == 1 && drawsShown(s.first)) {
            g_covers.fetch_add(1, std::memory_order_relaxed);
            return marked(l, s, host::Mark::Cover, 0, [&] { draw(l, n, instances, from, first); });
        }
        if (!host::heard()) {
            g_asked.fetch_add(1, std::memory_order_relaxed);
            return marked(l, s, host::Mark::Ask, 0, [&] { draw(l, n, instances, from, first); });
        }
    }
    draw(l, n, instances, from, first);
}

// ---- the methods watched -------------------------------------------------------------------------------------------------
long onReset(void* l, void* a, void* p) {
    const long hr = was<decltype(&onReset)>(g_lists, l, Reset)(l, a, p);
    if (active()) fresh(l);
    return hr;
}
long onResetX(void* l, void* a, void* p, uint32_t f) {
    const long hr = was<decltype(&onResetX)>(g_lists, l, ResetX)(l, a, p, f);
    if (active()) fresh(l);
    return hr;
}
void onBlend(void* l, const float* f) {
    was<BlendF>(g_lists, l, Blend)(l, f);
    if (!active()) return;
    State& s = *stateOf(l);
    for (int i = 0; i < 4; ++i) s.blend[i] = f ? f[i] : 1.f;
}
void onTable(void* l, uint32_t i, uint64_t handle) {
    was<decltype(&onTable)>(g_lists, l, Table)(l, i, handle);
    if (!active() || i >= 32) return;
    State& s = *stateOf(l);
    s.tables[i] = handle, s.changed |= 1u << i;
}
void onTargets(void* l, uint32_t n, const uint64_t* rtv, int range, const uint64_t* dsv) {
    was<decltype(&onTargets)>(g_lists, l, Targets)(l, n, rtv, range, dsv);
    if (!active()) return;
    State& s = *stateOf(l);
    s.targets = n, s.depth = dsv && *dsv, s.first = n && rtv ? rtv[0] : 0;
}
const slots::Hook kListHooks[] = {{Reset, (void*)&onReset}, {ResetX, (void*)&onResetX}, {Draw, (void*)&onDraw}, {Blend, (void*)&onBlend}, {Table, (void*)&onTable}, {Targets, (void*)&onTargets}};

struct Plane { uint64_t token; uint32_t count; void* const* pictures; const void* source; const void* place; uint32_t colours; uint32_t rest[7]; };
static_assert(sizeof(Plane) == 72, "as the game fills it");
long onPresent(void* q, uint32_t n, const Plane* planes, const void* how) {
    if (n && n <= 4 && planes) {
        g_presents.fetch_add(1, std::memory_order_relaxed), g_planes = n;
        for (uint32_t i = 0; i < n; ++i) {
            Plane p;
            void* picture = nullptr;
            if (!copied(reinterpret_cast<uint64_t>(planes + i), &p, sizeof p) || !p.count || !copied(reinterpret_cast<uint64_t>(p.pictures), &picture, 8) || !picture) continue;
            AcquireSRWLockShared(&g_shownLock);
            const bool known = g_shown.count(picture) != 0;
            ReleaseSRWLockShared(&g_shownLock);
            if (known) continue;
            AcquireSRWLockExclusive(&g_shownLock);
            if (g_shown.size() > 24) g_shown.clear();
            g_shown.insert(picture);
            ReleaseSRWLockExclusive(&g_shownLock);
        }
    }
    return was<decltype(&onPresent)>(g_queues, q, Present)(q, n, planes, how);
}
const slots::Hook kQueueHooks[] = {{Present, (void*)&onPresent}};

long onCreateQueue(void* d, const void* desc, const void* iid, void** out) {
    const long hr = was<decltype(&onCreateQueue)>(g_devices, d, CreateQueue)(d, desc, iid, out);
    if (hr >= 0 && out && *out) g_queues.take(*out, kQueueHooks, int(std::size(kQueueHooks)));
    return hr;
}
long onCreateList(void* d, uint32_t node, uint32_t type, void* a, void* p, const void* iid, void** out) {
    const long hr = was<decltype(&onCreateList)>(g_devices, d, CreateList)(d, node, type, a, p, iid, out);
    if (hr >= 0 && out && *out && type == 0) {
        g_lists.take(*out, kListHooks, int(std::size(kListHooks)));
        if (active()) fresh(*out);
    }
    return hr;
}
long onCreateListX(void* d, const uint32_t* desc, void* a, void* p, const void* iid, void** out) {
    const long hr = was<decltype(&onCreateListX)>(g_devices, d, CreateListX)(d, desc, a, p, iid, out);
    if (hr >= 0 && out && *out && desc && *desc == 0) {
        g_lists.take(*out, kListHooks, int(std::size(kListHooks)));
        if (active()) fresh(*out);
    }
    return hr;
}
void onCreateTarget(void* d, void* picture, const void* desc, uint64_t handle) {
    was<decltype(&onCreateTarget)>(g_devices, d, CreateTarget)(d, picture, desc, handle);
    AcquireSRWLockExclusive(&g_shownLock);
    g_targetOf[handle] = picture;
    ReleaseSRWLockExclusive(&g_shownLock);
}
void onCreateConstants(void* d, const uint64_t* desc, uint64_t handle) {
    was<decltype(&onCreateConstants)>(g_devices, d, CreateConstants)(d, desc, handle);
    if (g_agree.load(std::memory_order_relaxed) >= 64 || !desc || !handle) return;   // the record is read back, to know it is written as expected
    uint64_t words[2];
    if (!copied(reinterpret_cast<uint64_t>(desc), words, sizeof words)) return;
    const uint32_t size = uint32_t(words[1]);
    if (!words[0] || words[0] >> 47 || !size || size >= 1u << 14) return;
    View v;
    const bool same = viewAt(handle, &v) && v.kind == kConstant && v.address == words[0] && v.size == size;
    (same ? g_agree : g_differ).fetch_add(1, std::memory_order_relaxed);
}
const slots::Hook kDeviceHooks[] = {{CreateQueue, (void*)&onCreateQueue}, {CreateList, (void*)&onCreateList}, {CreateListX, (void*)&onCreateListX}, {CreateTarget, (void*)&onCreateTarget}, {CreateConstants, (void*)&onCreateConstants}};

using CreateDeviceF = long (*)(void*, void*, const void*, void**);
CreateDeviceF g_createDevice = nullptr;
void** g_slot = nullptr;
long onCreateDevice(void* adapter, void* params, const void* iid, void** out) {
    const long hr = g_createDevice(adapter, params, iid, out);
    if (hr >= 0 && out && *out) adopt(*out);
    return hr;
}
}  // namespace

void adopt(void* device) {
    if (g_devices.take(device, kDeviceHooks, int(std::size(kDeviceHooks)))) g_standing = Standing::Watching;
}
bool supported(const uint8_t* image, uint32_t build) { return image && build == kBuild; }
void watch(uint8_t* image, uint32_t build) {
    if (g_createDevice || g_standing != Standing::Waiting) return;
    if (!supported(image, build)) { g_standing = Standing::Unknown; return; }
    void** const slot = reinterpret_cast<void**>(image + kDeviceImport);
    uint64_t to = 0;
    if (!copied(reinterpret_cast<uint64_t>(slot), &to, 8)) { g_standing = Standing::Unknown; return; }
    HMODULE in = nullptr;   // filled by the layer, whose code is in the program itself, or by another mod in between
    if (!to || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(to), &in)) return;
    if (reinterpret_cast<uint8_t*>(in) == image) { g_standing = Standing::Unknown; return; }
    g_createDevice = reinterpret_cast<CreateDeviceF>(to), g_slot = slot;
    slots::write(slot, reinterpret_cast<void*>(&onCreateDevice));
    logf("drawing: waiting for the game's graphics device");
}
// The layer has one device for the whole program and hands out the same one to whoever asks for it again. It is asked twice, so
// that a layer which makes a new one each time is found out.
void lookForDevice() {
    if (g_standing != Standing::Waiting) return;
    HMODULE in = nullptr;
    void *device = nullptr, *again = nullptr, *allocator = nullptr, *list = nullptr, *queue = nullptr;
    const bool known = g_createDevice && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(g_createDevice), &in) &&
                       (in == GetModuleHandleW(nullptr) || GetProcAddress(in, "TableOwn"));   // the layer's own, or that of a mod with the same rule, which leads on to it
    if (known) {
        alignas(16) uint32_t params[64] = {0x00020004};   // the version of the interface; the layer reads no more
        const auto release = [](void* o) { if (o) (*reinterpret_cast<unsigned long (***)(void*)>(o))[2](o); };
        const bool one = g_createDevice(nullptr, params, &__uuidof(ID3D12Device), &device) >= 0 && device && g_createDevice(nullptr, params, &__uuidof(ID3D12Device), &again) >= 0 && again == device;
        if (one) {
            adopt(device);
            // The game's lists and queues are older too. Each kind shares one table, and an empty one of its kind leads to it.
            void** const table = *static_cast<void***>(device);
            const auto makeAllocator = reinterpret_cast<long (*)(void*, uint32_t, const void*, void**)>(table[9]);
            const auto makeList = reinterpret_cast<decltype(&onCreateList)>(table[CreateList]);
            const auto makeQueue = reinterpret_cast<decltype(&onCreateQueue)>(table[CreateQueue]);
            if (makeAllocator(device, 0, &__uuidof(ID3D12CommandAllocator), &allocator) >= 0 && allocator && makeList(device, 0, 0, allocator, nullptr, &__uuidof(ID3D12GraphicsCommandList), &list) >= 0 && list)
                (*reinterpret_cast<long (***)(void*)>(list))[9](list);   // closed
            const D3D12_COMMAND_QUEUE_DESC plain{};
            if (makeQueue(device, &plain, &__uuidof(ID3D12CommandQueue), &queue) < 0) queue = nullptr;   // kept: the layer waits for the card when one goes
        }
        release(list), release(allocator), release(again), release(device);
    }
    void* const now = g_slot ? *g_slot : nullptr;
    logf("drawing: the game's device was made before this mod could see it (%s). Asked for again: %s", !g_createDevice ? "its call was never found" : now == reinterpret_cast<void*>(&onCreateDevice) ? "loaded late" : "the call was taken over by another mod or the layer",
         !known ? "not possible here" : g_standing != Standing::Watching ? "not found" : !list ? "found, without its lists" : queue ? "found, with its lists and queues" : "found, with its lists");
    if (g_standing != Standing::Watching || !list) g_standing = Standing::Late;
}
Standing standing() { return g_standing; }
bool understood() { return g_agree >= 16 && g_differ == 0; }
void set(bool on) {
    if (on && !g_on.load(std::memory_order_relaxed)) g_period.fetch_add(1, std::memory_order_relaxed);
    g_on.store(on, std::memory_order_release);
}
uint32_t asked() { return g_asked.load(std::memory_order_relaxed); }
uint32_t found() { return g_found.load(std::memory_order_relaxed); }
uint32_t planes() { return g_planes.load(std::memory_order_relaxed); }
std::string report() {
    char b[240];
    snprintf(b, sizeof b, "views as expected %d, other %d, snow draws %u, without a camera %u, questions asked %u, draws onto the picture shown %u, pictures handed over %u in %u planes", g_agree.load(), g_differ.load(), g_found.load(), g_badCamera.load(), g_asked.load(), g_covers.load(), g_presents.load(), g_planes.load());
    return b;
}
}  // namespace gameside
