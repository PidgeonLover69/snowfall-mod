#include "host.h"
#include "../log.h"
#include "flakes.h"
#include "gameside.h"
#include "slots.h"

#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "distance_kept.h"
#include "distance_kept_bound.h"
#include "lie.h"
#include "lie_bound.h"
#include "proof.h"
#include "proof_bound.h"
#include "roofs_kept.h"
#include "roofs_kept_bound.h"
#include "whole.h"

using Microsoft::WRL::ComPtr;

namespace host {
namespace {
constexpr float kMarkA = 52817.75f, kMarkB = -9161.25f;
constexpr uint32_t kSlots = 64, kRoofsWide = 1024, kRoofsHigh = 1025, kProofs = 4, kProofTexels = 8, kProofPitch = 256;
constexpr float kHeapScale = 4194304.f;   // as in ground.hlsl
constexpr int kWordFirst = 8;             // where the two tables of the snow draw stand among the words of a program

// ---- slots of the PC tables ---------------------------------------------------------------------------------------
enum List : int { Reset = 10, ClearState = 11, DrawInstanced = 12, DrawIndexed = 13, Topology = 20, Viewports = 21, Scissors = 22, Blend = 23, Pipeline = 25, Bundle = 27, Heaps = 28,
                  RootC = 29, RootG = 30, TableC = 31, TableG = 32, ConstC = 33, ConstG = 34, ConstsC = 35, ConstsG = 36, CbvC = 37, CbvG = 38, SrvC = 39, SrvG = 40, UavC = 41, UavG = 42,
                  Targets = 46, Indirect = 59, Pipeline1 = 75, Mesh = 79, ListSlots = 80 };
enum Device : int { CreateQueue = 8, CreatePipeline = 10, CreateList = 12, CreateRtv = 20, CreateDsv = 21, CreatePipeline2 = 47, CreateList1 = 51, DeviceSlots = 52 };
enum Queue : int { Execute = 10, QueueSlots = 19 };
// Closed lists share one table of functions. With a real driver an open list has a table of its own inside the list, with other
// functions. So the shared one is watched for resets, and at a reset the list's own table is taken, only while snow lies. The
// software renderer has the shared table alone. slots.h says how that goes together with other mods.
slots::Tables g_lists(ListSlots);
template <class F> slots::Next<F> wasOf(void* list, int slot) { return slots::next<F>(g_lists, list, slot); }
slots::Tables g_devices(DeviceSlots), g_queues(QueueSlots);
template <class F> F was(const slots::Tables& t, void* self, int slot) { return reinterpret_cast<F>(t.original(self, slot)); }

// ---- targets by handle ---------------------------------------------------------------------------------------------
struct Target { DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; uint32_t width = 0, height = 0; };
SRWLOCK g_viewLock = SRWLOCK_INIT;
std::unordered_map<SIZE_T, Target> g_views;
struct Look { D3D12_BLEND_DESC blend; D3D12_DEPTH_STENCIL_DESC depth; D3D12_RASTERIZER_DESC raster; };   // how a pipeline with four targets lays them
std::unordered_map<void*, Look> g_looks;
std::unordered_set<void*> g_overlays;   // pipelines that lay one picture over another by its alpha
void note(SIZE_T handle, const Target& t) {
    AcquireSRWLockExclusive(&g_viewLock);
    g_views[handle] = t;
    ReleaseSRWLockExclusive(&g_viewLock);
}
Target target(SIZE_T handle) {
    Target t;
    AcquireSRWLockShared(&g_viewLock);
    const auto it = g_views.find(handle);
    if (it != g_views.end()) t = it->second;
    ReleaseSRWLockShared(&g_viewLock);
    return t;
}

// ---- what a list has set --------------------------------------------------------------------------------------------
struct Argument { uint8_t kind = 0; uint8_t block = 0; uint64_t value = 0; };   // 1 table, 2 constants view, 3 shader view, 4 unordered view, 5 constants
struct Side {
    ID3D12RootSignature* root = nullptr;
    Argument args[64];
    uint32_t words[8][64];
    uint64_t have[8];
    uint8_t blocks = 0;
    uint8_t top = 0;
    void clear() {
        for (int i = 0; i < top; ++i) args[i] = Argument{};
        blocks = 0, top = 0;
    }
};
struct State {
    bool good = false;
    Mark due = Mark::End;
    uint32_t number = 0;       // of the snow draw that comes next
    uint32_t kept = 0;         // of the snow draw this list holds
    bool laid = false;         // the interface was laid over the picture in it
    Side side[2];              // 0 graphics, 1 compute
    ID3D12DescriptorHeap* heaps[2] = {};
    uint32_t heapCount = 0;
    ID3D12PipelineState* pipeline = nullptr;
    ID3D12StateObject* object = nullptr;
    D3D12_PRIMITIVE_TOPOLOGY topology = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
    D3D12_VIEWPORT views[8];
    D3D12_RECT cuts[8];
    uint32_t viewCount = 0, cutCount = 0, targets = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv[8], dsv{};
    Target target[8], depth;
    void begin(bool follow, ID3D12PipelineState* p) {
        good = follow, laid = false, due = Mark::End, number = kept = 0;
        side[0].clear(), side[1].clear();
        side[0].root = side[1].root = nullptr;
        heapCount = 0, pipeline = p, object = nullptr;
        topology = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED, viewCount = cutCount = targets = 0, dsv = {}, depth = Target{};
    }
};
std::atomic<bool> g_track{false};
std::atomic<uint32_t> g_begun{0}, g_strange{0}, g_heard{0}, g_marked{0}, g_empty{0}, g_unlike{0};
SRWLOCK g_stateLock = SRWLOCK_INIT;
std::unordered_map<void*, State*> g_states;
struct Near { void* list = nullptr; State* state = nullptr; };
thread_local Near t_near[4];
thread_local unsigned t_next = 0;
State* find(void* list, bool make = false) {
    for (Near& n : t_near) if (n.list == list) return n.state;
    State* s = nullptr;
    AcquireSRWLockShared(&g_stateLock);
    const auto it = g_states.find(list);
    if (it != g_states.end()) s = it->second;
    ReleaseSRWLockShared(&g_stateLock);
    if (!s && make) {
        AcquireSRWLockExclusive(&g_stateLock);
        State*& slot = g_states[list];
        if (!slot) slot = new State;
        s = slot;
        ReleaseSRWLockExclusive(&g_stateLock);
    }
    if (s) t_near[t_next++ & 3] = {list, s};
    return s;
}
extern const slots::Hook kListHooks[];
extern const int kListHookCount;
State* follow(void* list) {
    if (!g_track.load(std::memory_order_relaxed)) return nullptr;
    State* s = find(list);
    return s && s->good ? s : nullptr;
}
void begun(ID3D12GraphicsCommandList* list, ID3D12PipelineState* p, bool made = false) {
    const bool on = g_track.load(std::memory_order_relaxed) && list->GetType() == D3D12_COMMAND_LIST_TYPE_DIRECT;
    State* const s = find(list, on);
    if (!s) return;
    const bool follows = on && g_lists.take(list, kListHooks, kListHookCount, made);
    if (on && !follows) ++g_strange;
    if (follows) ++g_begun;
    s->begin(follows, p);
}

// ---- the card -------------------------------------------------------------------------------------------------------
struct Key {
    ID3D12RootSignature* root = nullptr;
    DXGI_FORMAT targets[4] = {}, depth = DXGI_FORMAT_UNKNOWN;
    bool operator==(const Key& o) const { return root == o.root && depth == o.depth && !memcmp(targets, o.targets, sizeof targets); }
};
struct Program {
    Key key;
    Look look{};
    bool known = false;                  // the look was seen, not guessed
    std::atomic<int> state{0};           // 0 asked, 1 made, -1 refused
    std::atomic<int> proven{0};          // 0 not yet, 1 it reads what it should, -1 it does not
    std::atomic<int> proofs{0};
    ComPtr<ID3D12RootSignature> hold;
    ComPtr<ID3D12PipelineState> lie, distances, roofs, proof;
};
struct Order { std::atomic<uint32_t> number{0}; Seen seen; };
struct Proof { ComPtr<ID3D12Resource> picture, back; const uint8_t* at = nullptr; float expected[kProofTexels][4] = {}; int table = -1; Program* of = nullptr; std::atomic<int> state{0}; ULONGLONG since = 0; };
ComPtr<ID3D12Device> g_device;
std::atomic<bool> g_seen{false}, g_ready{false}, g_timing{false};
struct Ring { ComPtr<ID3D12Resource> distances, roofs; uint32_t width = 0, height = 0; };
struct Card {
    ComPtr<ID3D12DescriptorHeap> rtvs;   // kept distances and roofs, proofs, two covers
    UINT step = 0;
    Ring ring[flakes::kKept];
    ComPtr<ID3D12Resource> white, black;
    Target cover;
    ComPtr<ID3D12QueryHeap> clocks;
    ComPtr<ID3D12Resource> times;
    const uint64_t* ticks = nullptr;
    double tick = 0;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(int i) const { return {rtvs->GetCPUDescriptorHandleForHeapStart().ptr + SIZE_T(i) * step}; }
} g_card;
enum Place : int { KeptAt = 0, ProofAt = 2 * flakes::kKept, WhiteAt = ProofAt + int(kProofs), BlackAt = WhiteAt + 1, Places = BlackAt + 1 };
Proof g_proofs[kProofs];
std::atomic<int> g_table{-1};
std::atomic<uint32_t> g_otherTables{0};
std::atomic<ULONGLONG> g_otherSince{0};
constexpr ULONGLONG kNoOtherTable = 20000;   // so long after the last table that was not the one, there is no better one
Order g_orders[kSlots];
constexpr int kPrograms = 8;
Program g_programs[kPrograms];
std::atomic<int> g_programCount{0};
std::mutex g_programLock, g_madeLock;
std::atomic<uint32_t> g_number{0}, g_drawn{0}, g_left{0}, g_why[8], g_coversDrawn{0}, g_clock{0}, g_keptCount{0};
std::atomic<const char*> g_refused{nullptr};

D3D12_RESOURCE_DESC bufferOf(uint64_t bytes) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, d.Width = bytes, d.Height = 1, d.DepthOrArraySize = 1, d.MipLevels = 1, d.SampleDesc.Count = 1, d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return d;
}
HRESULT make(D3D12_HEAP_TYPE type, const D3D12_RESOURCE_DESC& d, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear, ComPtr<ID3D12Resource>* out) {
    D3D12_HEAP_PROPERTIES h{};
    h.Type = type;
    return g_device->CreateCommittedResource(&h, D3D12_HEAP_FLAG_NONE, &d, state, clear, IID_PPV_ARGS(out->ReleaseAndGetAddressOf()));
}
constexpr D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATES(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
bool picture(DXGI_FORMAT f, uint32_t w, uint32_t h, D3D12_RESOURCE_STATES state, int place, ComPtr<ID3D12Resource>* out, float clear = 0) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D, d.Width = w, d.Height = h, d.DepthOrArraySize = 1, d.MipLevels = 1, d.Format = f, d.SampleDesc.Count = 1, d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    const D3D12_CLEAR_VALUE v{f, {clear, clear, clear, clear}};
    if (FAILED(make(D3D12_HEAP_TYPE_DEFAULT, d, state, &v, out))) return false;
    g_device->CreateRenderTargetView(out->Get(), nullptr, g_card.rtv(place));
    return true;
}
// What was replaced: every list that names it is handed over within four seconds, and then the card is asked whether it is
// through with them. Under g_madeLock.
struct Old { ULONGLONG since; uint64_t until; ComPtr<ID3D12Resource> what; };
std::vector<Old> g_old;
ComPtr<ID3D12Fence> g_fence;
ComPtr<ID3D12CommandQueue> g_fenceOf;
uint64_t g_sent = 0;
void clearOld() {
    const ULONGLONG t = GetTickCount64();
    for (Old& o : g_old) if (!o.until && t - o.since > 4000) o.until = g_sent + 1;
    const uint64_t done = g_fence ? g_fence->GetCompletedValue() : 0;
    g_old.erase(std::remove_if(g_old.begin(), g_old.end(), [&](const Old& o) { return o.until && o.until <= done; }), g_old.end());
}
void handedOver(ID3D12CommandQueue* q) {   // a list with a snow draw is on its way
    if (g_fenceOf.Get() != q) {
        if (g_fence && g_fence->GetCompletedValue() < g_sent) return;   // the other queue comes first
        if (FAILED(g_device->CreateFence(g_sent, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(g_fence.ReleaseAndGetAddressOf())))) return;
        g_fenceOf = q;
    }
    if (g_old.empty()) return;
    clearOld();
    q->Signal(g_fence.Get(), ++g_sent);
}
void retire(ComPtr<ID3D12Resource>& r) {
    if (r) g_old.push_back({GetTickCount64(), 0, std::move(r)});
}
D3D12_RESOURCE_BARRIER turn(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER b{};
    b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
    return b;
}

Program* program(const Key& key, void* pipeline) {
    const auto look = [&](int n) -> Program* { for (int i = 0; i < n; ++i) if (g_programs[i].key == key) return &g_programs[i]; return nullptr; };
    if (Program* p = look(g_programCount.load(std::memory_order_acquire))) return p;
    std::lock_guard<std::mutex> hold(g_programLock);
    const int n = g_programCount.load(std::memory_order_relaxed);
    if (Program* p = look(n)) return p;
    if (n >= kPrograms) return nullptr;
    Program& p = g_programs[n];
    p.key = key, p.hold = key.root;
    AcquireSRWLockShared(&g_viewLock);
    const auto it = g_looks.find(pipeline);
    if (it != g_looks.end()) p.look = it->second, p.known = true;
    ReleaseSRWLockShared(&g_viewLock);
    g_programCount.store(n + 1, std::memory_order_release);
    return &p;
}

// ---- our draws inside the layer's list ----------------------------------------------------------------------------------
using RawTargets = void(STDMETHODCALLTYPE*)(void*, UINT, const D3D12_CPU_DESCRIPTOR_HANDLE*, BOOL, const D3D12_CPU_DESCRIPTOR_HANDLE*);
using RawPipeline = void(STDMETHODCALLTYPE*)(void*, ID3D12PipelineState*);
using RawObject = void(STDMETHODCALLTYPE*)(void*, ID3D12StateObject*);
using RawViews = void(STDMETHODCALLTYPE*)(void*, UINT, const D3D12_VIEWPORT*);
using RawCuts = void(STDMETHODCALLTYPE*)(void*, UINT, const D3D12_RECT*);
using RawTopology = void(STDMETHODCALLTYPE*)(void*, D3D12_PRIMITIVE_TOPOLOGY);
using RawDraw = void(STDMETHODCALLTYPE*)(void*, UINT, UINT, UINT, UINT);
void setTargets(ID3D12GraphicsCommandList* l, const State& s) { wasOf<RawTargets>(l, Targets)(l, s.targets, s.targets ? s.rtv : nullptr, FALSE, s.dsv.ptr ? &s.dsv : nullptr); }
void into(ID3D12GraphicsCommandList* l, D3D12_CPU_DESCRIPTOR_HANDLE rtv, uint32_t w, uint32_t h, float depth) {
    const D3D12_VIEWPORT v{0, 0, float(w), float(h), depth, depth};
    const D3D12_RECT r{0, 0, LONG(w), LONG(h)};
    wasOf<RawTargets>(l, Targets)(l, 1, &rtv, FALSE, nullptr);
    wasOf<RawViews>(l, Viewports)(l, 1, &v);
    wasOf<RawCuts>(l, Scissors)(l, 1, &r);
}
void setBack(ID3D12GraphicsCommandList* l, const State& s) {
    setTargets(l, s);
    if (s.viewCount) wasOf<RawViews>(l, Viewports)(l, s.viewCount, s.views);
    if (s.cutCount) wasOf<RawCuts>(l, Scissors)(l, s.cutCount, s.cuts);
}
bool left(int why) { ++g_why[why], ++g_left; return false; }

void prove(ID3D12GraphicsCommandList* l, const State& s, Program& p, const Seen& seen, float depth) {
    if (p.proofs.load() >= 3) return;
    for (uint32_t i = 0; i < kProofs; ++i) {
        Proof& q = g_proofs[i];
        int free = 0;
        if (!q.state.compare_exchange_strong(free, 1)) continue;
        ++p.proofs;
        q.of = &p, q.since = GetTickCount64();
        memcpy(q.expected, seen.proof, sizeof q.expected), q.table = seen.table;
        wasOf<RawPipeline>(l, Pipeline)(l, p.proof.Get());
        into(l, g_card.rtv(ProofAt + int(i)), kProofTexels, 1, depth);
        wasOf<RawDraw>(l, DrawInstanced)(l, 3, 1, 0, 0);
        const D3D12_RESOURCE_BARRIER on = turn(q.picture.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE), off = turn(q.picture.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        l->ResourceBarrier(1, &on);
        D3D12_TEXTURE_COPY_LOCATION to{}, from{};
        to.pResource = q.back.Get(), to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, to.PlacedFootprint.Footprint = {DXGI_FORMAT_R32G32B32A32_FLOAT, kProofTexels, 1, 1, kProofPitch};
        from.pResource = q.picture.Get(), from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        l->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        l->ResourceBarrier(1, &off);
        q.state.store(2, std::memory_order_release);
        setBack(l, s);
        return;
    }
}

bool keep(ID3D12GraphicsCommandList* l, const State& s, const Program& p, uint32_t number, bool roofs, float depth) {
    const int at = int(number % flakes::kKept);
    Ring& r = g_card.ring[at];
    const uint32_t w = uint32_t(s.views[0].Width), h = uint32_t(s.views[0].Height);
    {
        std::lock_guard<std::mutex> hold(g_madeLock);
        if (r.width != w || r.height != h) {
            retire(r.distances);
            r.width = r.height = 0;
            if (!picture(DXGI_FORMAT_R16_FLOAT, w, h, kRead, KeptAt + 2 * at, &r.distances)) return false;
            r.width = w, r.height = h;
        }
    }
    const D3D12_RESOURCE_BARRIER on[2] = {turn(r.distances.Get(), kRead, D3D12_RESOURCE_STATE_RENDER_TARGET), turn(r.roofs.Get(), kRead, D3D12_RESOURCE_STATE_RENDER_TARGET)},
                                 off[2] = {turn(r.distances.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, kRead), turn(r.roofs.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, kRead)};
    const UINT n = roofs ? 2 : 1;
    l->ResourceBarrier(n, on);
    wasOf<RawPipeline>(l, Pipeline)(l, p.distances.Get());
    into(l, g_card.rtv(KeptAt + 2 * at), w, h, depth);
    wasOf<RawDraw>(l, DrawInstanced)(l, 3, 1, 0, 0);
    if (roofs) {
        wasOf<RawPipeline>(l, Pipeline)(l, p.roofs.Get());
        into(l, g_card.rtv(KeptAt + 2 * at + 1), kRoofsWide, kRoofsHigh, depth);
        wasOf<RawDraw>(l, DrawInstanced)(l, 3, 1, 0, 0);
    }
    l->ResourceBarrier(n, off);
    setBack(l, s);
    ++g_keptCount;
    return true;
}

// The snow draw itself: true when the layer's own draw must not run any more, which is always so once it was found.
bool snowDraw(ID3D12GraphicsCommandList* l, State& s) {
    const uint32_t number = s.number;
    if (!number || !g_ready.load(std::memory_order_acquire) || g_refused.load()) return left(0);
    Order& o = g_orders[number % kSlots];
    if (o.number.load(std::memory_order_acquire) != number) return left(1);
    if (!s.side[0].root || !s.viewCount || s.targets != 4) return left(2);
    uint32_t places = 0;
    for (uint32_t i = 0; i < s.heapCount; ++i) if (const D3D12_DESCRIPTOR_HEAP_DESC d = s.heaps[i]->GetDesc(); d.Type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) places = d.NumDescriptors;
    if (places < 400000 || places >= uint32_t(kHeapScale)) return left(3);
    bool words = false;
    for (int i = 0; i < s.side[0].top; ++i) if (const Argument& a = s.side[0].args[i]; a.kind == 5 && (s.side[0].have[a.block] >> kWordFirst & 3) == 3) words = true;
    if (!words) return left(4);
    Key key;
    key.root = s.side[0].root, key.depth = s.depth.format;
    for (int i = 0; i < 4; ++i) if ((key.targets[i] = s.target[i].format) == DXGI_FORMAT_UNKNOWN) return left(5);
    Program* const p = program(key, s.pipeline);
    if (!p || p->state.load(std::memory_order_acquire) != 1) return left(6);
    ComPtr<ID3D12Device> d;
    if (FAILED(l->GetDevice(IID_PPV_ARGS(&d))) || d.Get() != g_device.Get()) return left(7);
    const float depth = float(places) / kHeapScale;
    int clock = -1;
    if (g_timing.load(std::memory_order_relaxed) && g_card.clocks) clock = int(g_clock.fetch_add(1) % 64) * 2, l->EndQuery(g_card.clocks.Get(), D3D12_QUERY_TYPE_TIMESTAMP, UINT(clock));
    wasOf<RawTopology>(l, Topology)(l, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    if (p->proven.load(std::memory_order_acquire) != 1) {
        prove(l, s, *p, o.seen, depth);
    } else {
        if (o.seen.falls && keep(l, s, *p, number, o.seen.fall.roofs, depth)) s.kept = number;
        D3D12_VIEWPORT v[8];
        for (uint32_t i = 0; i < s.viewCount; ++i) v[i] = s.views[i], v[i].MinDepth = v[i].MaxDepth = depth;
        wasOf<RawViews>(l, Viewports)(l, s.viewCount, v);
        wasOf<RawPipeline>(l, Pipeline)(l, p->lie.Get());
        wasOf<RawDraw>(l, DrawInstanced)(l, 3, 1, 0, 0);
        wasOf<RawViews>(l, Viewports)(l, s.viewCount, s.views);
        ++g_drawn;
    }
    if (s.object) {
        ComPtr<ID3D12GraphicsCommandList4> l4;
        if (SUCCEEDED(l->QueryInterface(IID_PPV_ARGS(&l4)))) wasOf<RawObject>(l4.Get(), Pipeline1)(l4.Get(), s.object);
    } else if (s.pipeline) {
        wasOf<RawPipeline>(l, Pipeline)(l, s.pipeline);
    }
    wasOf<RawTopology>(l, Topology)(l, s.topology);
    if (clock >= 0) {
        l->EndQuery(g_card.clocks.Get(), D3D12_QUERY_TYPE_TIMESTAMP, UINT(clock) + 1);
        l->ResolveQueryData(g_card.clocks.Get(), D3D12_QUERY_TYPE_TIMESTAMP, UINT(clock), 2, g_card.times.Get(), uint64_t(clock) * 8);
    }
    return true;
}

// The game lays its interface over the finished picture with one draw. The same draw again, once over white and once over
// black: the difference says how much of the picture still shows, whatever the interface looks like.
template <class Again> void cover(ID3D12GraphicsCommandList* l, const State& s, Again again) {
    if (s.targets != 1 || s.dsv.ptr || s.target[0].format == DXGI_FORMAT_UNKNOWN || !g_ready) return;
    const Target& t = s.target[0];
    Card& c = g_card;
    {
        std::lock_guard<std::mutex> hold(g_madeLock);
        if (c.cover.format != t.format || c.cover.width != t.width || c.cover.height != t.height) {
            retire(c.white), retire(c.black);
            c.cover = Target{};
            if (!picture(t.format, t.width, t.height, kRead, WhiteAt, &c.white, 1) || !picture(t.format, t.width, t.height, kRead, BlackAt, &c.black, 0)) return;
            c.cover = t;
        }
    }
    const D3D12_RESOURCE_BARRIER on[2] = {turn(c.white.Get(), kRead, D3D12_RESOURCE_STATE_RENDER_TARGET), turn(c.black.Get(), kRead, D3D12_RESOURCE_STATE_RENDER_TARGET)},
                                 off[2] = {turn(c.white.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, kRead), turn(c.black.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, kRead)};
    l->ResourceBarrier(2, on);
    for (int i = 0; i < 2; ++i) {
        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = c.rtv(WhiteAt + i);
        const float v = i ? 0.f : 1.f, colour[4] = {v, v, v, v};
        l->ClearRenderTargetView(rtv, colour, 0, nullptr);
        wasOf<RawTargets>(l, Targets)(l, 1, &rtv, FALSE, nullptr);
        again();
    }
    l->ResourceBarrier(2, off);
    setTargets(l, s);
    flakes::cover(c.white.Get(), c.black.Get(), t.format);
    ++g_coversDrawn;
}

// With some settings the game hands its interface over as a picture of its own, and the layer lays it over the finished picture.
bool interfacePicture(const State& s) {
    if (s.laid || s.targets != 1 || s.dsv.ptr || gameside::planes() < 2 || !flakes::shownAs(s.target[0].format, s.target[0].width, s.target[0].height)) return false;
    for (int i = 0, n = g_programCount.load(std::memory_order_acquire); i < n; ++i) if (g_programs[i].key.root == s.side[0].root) return false;   // the game's own draws
    AcquireSRWLockShared(&g_viewLock);
    const bool yes = g_overlays.count(s.pipeline) != 0;
    ReleaseSRWLockShared(&g_viewLock);
    return yes;
}

constexpr uint32_t kFactors = 4096;
SRWLOCK g_factorLock = SRWLOCK_INIT;
float g_factors[kFactors][4];
std::atomic<uint32_t> g_factorNext{0};
bool marked(ID3D12GraphicsCommandList* l, const float* f, float own[4]) {   // own: the game's factor for the draw
    if (!f || f[0] != kMarkA || f[2] != kMarkB) return false;
    const uint32_t said = uint32_t(f[3]);
    AcquireSRWLockShared(&g_factorLock);
    memcpy(own, g_factors[said / 4 % kFactors], 16);
    ReleaseSRWLockShared(&g_factorLock);
    const Mark kind = Mark(said & 3);
    if (State* s = follow(l)) {
        if (kind == Mark::Ask) ++g_heard;
        if (kind == Mark::Snow) ++g_marked;
        s->due = kind == Mark::Ask ? Mark::End : kind, s->number = uint32_t(f[1]);
    }
    return true;
}
void unmarked(ID3D12GraphicsCommandList* l) {   // the game's own factor again: the marked draw is over
    State* s = follow(l);
    if (!s) return;
    if (s->due == Mark::Snow) ++g_empty;   // the layer left the draw out, its program is not there yet
    s->due = Mark::End;
}

// ---- the methods watched on a list ---------------------------------------------------------------------------------
HRESULT STDMETHODCALLTYPE onReset(ID3D12GraphicsCommandList* l, ID3D12CommandAllocator* a, ID3D12PipelineState* p) {
    const HRESULT hr = wasOf<HRESULT(STDMETHODCALLTYPE*)(void*, ID3D12CommandAllocator*, ID3D12PipelineState*)>(l, Reset)(l, a, p);
    if (SUCCEEDED(hr)) begun(l, p);
    return hr;
}
void STDMETHODCALLTYPE onClearState(ID3D12GraphicsCommandList* l, ID3D12PipelineState* p) {
    wasOf<void(STDMETHODCALLTYPE*)(void*, ID3D12PipelineState*)>(l, ClearState)(l, p);
    if (State* s = follow(l)) s->begin(true, p);
}
void STDMETHODCALLTYPE onDraw(ID3D12GraphicsCommandList* l, UINT a, UINT b, UINT c, UINT d) {
    const auto draw = wasOf<RawDraw>(l, DrawInstanced);
    State* s = follow(l);
    if (!s) return draw(l, a, b, c, d);
    if (s->due == Mark::End) {
        draw(l, a, b, c, d);
        if (a == 3 && b == 1 && interfacePicture(*s)) s->laid = true, cover(l, *s, [&] { draw(l, a, b, c, d); });
        return;
    }
    const Mark due = s->due;
    s->due = Mark::End;
    if (due == Mark::Snow) { snowDraw(l, *s); return; }   // never the game's own program: it knows no roofs and no amount
    draw(l, a, b, c, d);
    cover(l, *s, [&] { draw(l, a, b, c, d); });
}
void STDMETHODCALLTYPE onDrawIndexed(ID3D12GraphicsCommandList* l, UINT a, UINT b, UINT c, INT d, UINT e) {
    State* s = follow(l);
    if (s && s->due == Mark::Snow) { s->due = Mark::End; snowDraw(l, *s); return; }
    wasOf<void(STDMETHODCALLTYPE*)(void*, UINT, UINT, UINT, INT, UINT)>(l, DrawIndexed)(l, a, b, c, d, e);
}
void unlike(void* l) {
    State* s = follow(l);
    if (s && s->due == Mark::Snow) s->due = Mark::End, ++g_unlike;
}
void STDMETHODCALLTYPE onIndirect(void* l, void* what, UINT n, void* args, UINT64 at, void* count, UINT64 countAt) {
    unlike(l);
    wasOf<decltype(&onIndirect)>(l, Indirect)(l, what, n, args, at, count, countAt);
}
void STDMETHODCALLTYPE onMesh(void* l, UINT x, UINT y, UINT z) {
    unlike(l);
    wasOf<decltype(&onMesh)>(l, Mesh)(l, x, y, z);
}
void STDMETHODCALLTYPE onTopology(void* l, D3D12_PRIMITIVE_TOPOLOGY t) {
    wasOf<decltype(&onTopology)>(l, Topology)(l, t);
    if (State* s = follow(l)) s->topology = t;
}
void STDMETHODCALLTYPE onViewports(void* l, UINT n, const D3D12_VIEWPORT* v) {
    wasOf<RawViews>(l, Viewports)(l, n, v);
    if (State* s = follow(l)) {
        s->viewCount = v ? n : 0;
        if (s->viewCount > 8) s->good = false;
        else if (n) memcpy(s->views, v, n * sizeof *v);
    }
}
void STDMETHODCALLTYPE onScissors(void* l, UINT n, const D3D12_RECT* v) {
    wasOf<RawCuts>(l, Scissors)(l, n, v);
    if (State* s = follow(l)) {
        s->cutCount = v ? n : 0;
        if (s->cutCount > 8) s->good = false;
        else if (n) memcpy(s->cuts, v, n * sizeof *v);
    }
}
void STDMETHODCALLTYPE onBlend(ID3D12GraphicsCommandList* l, const FLOAT* f) {
    float own[4];
    if (marked(l, f, own)) f = own;
    else unmarked(l);
    wasOf<void(STDMETHODCALLTYPE*)(void*, const FLOAT*)>(l, Blend)(l, f);
}
void STDMETHODCALLTYPE onPipeline(void* l, ID3D12PipelineState* p) {
    wasOf<decltype(&onPipeline)>(l, Pipeline)(l, p);
    if (State* s = follow(l)) s->pipeline = p, s->object = nullptr;
}
void STDMETHODCALLTYPE onPipeline1(void* l, ID3D12StateObject* p) {
    wasOf<decltype(&onPipeline1)>(l, Pipeline1)(l, p);
    if (State* s = follow(l)) s->object = p;
}
void STDMETHODCALLTYPE onBundle(void* l, void* b) {
    wasOf<decltype(&onBundle)>(l, Bundle)(l, b);
    if (State* s = follow(l)) s->good = false;   // a bundle may change what this list has set
}
void STDMETHODCALLTYPE onHeaps(void* l, UINT n, ID3D12DescriptorHeap* const* h) {
    wasOf<decltype(&onHeaps)>(l, Heaps)(l, n, h);
    State* s = follow(l);
    if (!s) return;
    if (n > 2 || (n && !h)) { s->good = false; return; }
    s->heapCount = n;
    for (UINT i = 0; i < n; ++i) s->heaps[i] = h[i];
}
template <int Compute> void STDMETHODCALLTYPE onRoot(void* l, ID3D12RootSignature* r) {
    wasOf<decltype(&onRoot<Compute>)>(l, Compute ? RootC : RootG)(l, r);
    State* s = follow(l);
    if (!s || s->side[Compute].root == r) return;   // the same one again keeps its arguments
    s->side[Compute].clear();
    s->side[Compute].root = r;
}
Argument* argument(void* l, int compute, UINT i, State** out = nullptr) {
    State* s = follow(l);
    if (!s) return nullptr;
    if (i >= 64) { s->good = false; return nullptr; }
    Side& d = s->side[compute];
    d.top = std::max<uint8_t>(d.top, uint8_t(i + 1));
    if (out) *out = s;
    return &d.args[i];
}
template <int Compute> void STDMETHODCALLTYPE onTable(void* l, UINT i, D3D12_GPU_DESCRIPTOR_HANDLE h) {
    wasOf<decltype(&onTable<Compute>)>(l, Compute ? TableC : TableG)(l, i, h);
    if (Argument* a = argument(l, Compute, i)) a->kind = 1, a->value = h.ptr;
}
template <int Slot, int Compute, int What> void STDMETHODCALLTYPE onView(void* l, UINT i, D3D12_GPU_VIRTUAL_ADDRESS at) {
    wasOf<decltype(&onView<Slot, Compute, What>)>(l, Slot)(l, i, at);
    if (Argument* a = argument(l, Compute, i)) a->kind = What, a->value = at;
}
void constants(void* l, int compute, UINT i, UINT n, const void* from, UINT at) {
    State* s = nullptr;
    Argument* a = argument(l, compute, i, &s);
    if (!a) return;
    Side& d = s->side[compute];
    if (at + n > 64 || (a->kind != 5 && d.blocks >= 8)) { s->good = false; return; }
    if (a->kind != 5) a->kind = 5, a->block = d.blocks, d.have[d.blocks++] = 0;
    memcpy(d.words[a->block] + at, from, n * size_t(4));
    d.have[a->block] |= (n >= 64 ? ~0ull : (1ull << n) - 1) << at;
}
template <int Compute> void STDMETHODCALLTYPE onConst(void* l, UINT i, UINT v, UINT at) {
    wasOf<decltype(&onConst<Compute>)>(l, Compute ? ConstC : ConstG)(l, i, v, at);
    constants(l, Compute, i, 1, &v, at);
}
template <int Compute> void STDMETHODCALLTYPE onConsts(void* l, UINT i, UINT n, const void* v, UINT at) {
    wasOf<decltype(&onConsts<Compute>)>(l, Compute ? ConstsC : ConstsG)(l, i, n, v, at);
    if (n && v) constants(l, Compute, i, n, v, at);
}
void STDMETHODCALLTYPE onTargets(void* l, UINT n, const D3D12_CPU_DESCRIPTOR_HANDLE* rtv, BOOL oneRange, const D3D12_CPU_DESCRIPTOR_HANDLE* dsv) {
    wasOf<RawTargets>(l, Targets)(l, n, rtv, oneRange, dsv);
    State* s = follow(l);
    if (!s) return;
    static const UINT step = g_device ? g_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV) : 32;
    s->targets = std::min(n, 8u);
    for (UINT i = 0; i < s->targets; ++i) s->rtv[i].ptr = oneRange ? rtv[0].ptr + SIZE_T(i) * step : rtv[i].ptr, s->target[i] = target(s->rtv[i].ptr);
    s->dsv = dsv ? *dsv : D3D12_CPU_DESCRIPTOR_HANDLE{};
    s->depth = dsv ? target(dsv->ptr) : Target{};
}

// Right after its beginning a list has these set already.
void noBlend(void* f, void* l) { reinterpret_cast<void(STDMETHODCALLTYPE*)(void*, const FLOAT*)>(f)(l, nullptr); }
void noViews(void* f, void* l) { reinterpret_cast<RawViews>(f)(static_cast<ID3D12GraphicsCommandList*>(l), 0, nullptr); }
void noTargets(void* f, void* l) { reinterpret_cast<RawTargets>(f)(static_cast<ID3D12GraphicsCommandList*>(l), 0, nullptr, FALSE, nullptr); }
extern const slots::Hook kListHooks[] = {
    {Reset, (void*)&slots::Once<g_lists, &onReset>::call<Reset>}, {ClearState, (void*)&slots::Once<g_lists, &onClearState>::call<ClearState>}, {DrawInstanced, (void*)&slots::Once<g_lists, &onDraw>::call<DrawInstanced>}, {DrawIndexed, (void*)&slots::Once<g_lists, &onDrawIndexed>::call<DrawIndexed>}, {Topology, (void*)&slots::Once<g_lists, &onTopology>::call<Topology>},
    {Viewports, (void*)&slots::Once<g_lists, &onViewports>::call<Viewports>, &noViews}, {Scissors, (void*)&slots::Once<g_lists, &onScissors>::call<Scissors>}, {Blend, (void*)&slots::Once<g_lists, &onBlend>::call<Blend>, &noBlend}, {Pipeline, (void*)&slots::Once<g_lists, &onPipeline>::call<Pipeline>}, {Bundle, (void*)&slots::Once<g_lists, &onBundle>::call<Bundle>}, {Heaps, (void*)&slots::Once<g_lists, &onHeaps>::call<Heaps>},
    {RootC, (void*)&slots::Once<g_lists, &onRoot<1>>::call<RootC>}, {RootG, (void*)&slots::Once<g_lists, &onRoot<0>>::call<RootG>}, {TableC, (void*)&slots::Once<g_lists, &onTable<1>>::call<TableC>}, {TableG, (void*)&slots::Once<g_lists, &onTable<0>>::call<TableG>}, {ConstC, (void*)&slots::Once<g_lists, &onConst<1>>::call<ConstC>}, {ConstG, (void*)&slots::Once<g_lists, &onConst<0>>::call<ConstG>},
    {ConstsC, (void*)&slots::Once<g_lists, &onConsts<1>>::call<ConstsC>}, {ConstsG, (void*)&slots::Once<g_lists, &onConsts<0>>::call<ConstsG>}, {CbvC, (void*)&slots::Once<g_lists, &onView<CbvC, 1, 2>>::call<CbvC>}, {CbvG, (void*)&slots::Once<g_lists, &onView<CbvG, 0, 2>>::call<CbvG>}, {SrvC, (void*)&slots::Once<g_lists, &onView<SrvC, 1, 3>>::call<SrvC>},
    {SrvG, (void*)&slots::Once<g_lists, &onView<SrvG, 0, 3>>::call<SrvG>}, {UavC, (void*)&slots::Once<g_lists, &onView<UavC, 1, 4>>::call<UavC>}, {UavG, (void*)&slots::Once<g_lists, &onView<UavG, 0, 4>>::call<UavG>}, {Targets, (void*)&slots::Once<g_lists, &onTargets>::call<Targets>, &noTargets}, {Pipeline1, (void*)&slots::Once<g_lists, &onPipeline1>::call<Pipeline1>},
    {Indirect, (void*)&slots::Once<g_lists, &onIndirect>::call<Indirect>}, {Mesh, (void*)&slots::Once<g_lists, &onMesh>::call<Mesh>}};
extern const int kListHookCount = int(std::size(kListHooks));
// ---- queues, devices -------------------------------------------------------------------------------------------------------
void STDMETHODCALLTYPE onExecute(void* q, UINT n, ID3D12CommandList* const* lists) {
    was<decltype(&onExecute)>(g_queues, q, Execute)(q, n, lists);
    if (!g_track.load(std::memory_order_relaxed)) return;
    flakes::met(static_cast<ID3D12CommandQueue*>(q));
    for (UINT i = 0; i < n; ++i) {
        State* const s = find(lists[i]);
        if (!s || !s->kept) continue;
        const uint32_t number = s->kept;
        s->kept = 0;
        const Order& o = g_orders[number % kSlots];
        if (o.number.load(std::memory_order_acquire) != number) continue;
        std::lock_guard<std::mutex> hold(g_madeLock);   // the pictures may be made anew by another thread
        const Ring& r = g_card.ring[number % flakes::kKept];
        flakes::submitted({o.seen, r.distances.Get(), r.roofs.Get(), r.width, r.height});
        ComPtr<ID3D12CommandQueue> queue;
        if (SUCCEEDED(static_cast<IUnknown*>(q)->QueryInterface(IID_PPV_ARGS(&queue)))) handedOver(queue.Get());
    }
}
const slots::Hook kQueueHooks[] = {{Execute, (void*)&onExecute}};
HRESULT STDMETHODCALLTYPE onCreateQueue(void* d, const D3D12_COMMAND_QUEUE_DESC* v, REFIID iid, void** out) {
    const HRESULT hr = was<decltype(&onCreateQueue)>(g_devices, d, CreateQueue)(d, v, iid, out);
    ComPtr<ID3D12CommandQueue> q;
    if (SUCCEEDED(hr) && out && *out && SUCCEEDED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&q)))) g_queues.take(q.Get(), kQueueHooks, int(std::size(kQueueHooks)));
    return hr;
}
void listMade(IUnknown* made, bool open, ID3D12PipelineState* p) {
    ComPtr<ID3D12GraphicsCommandList6> l6;
    if (FAILED(made->QueryInterface(IID_PPV_ARGS(&l6)))) return;
    if (State* s = find(l6.Get())) s->good = false;   // of an older list in the same place
    if (l6->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    if (open) begun(l6.Get(), p, true);
    else if (g_track.load(std::memory_order_relaxed)) g_lists.take(l6.Get(), kListHooks, kListHookCount, true, true);   // its first reset does not go through the shared table
}
HRESULT STDMETHODCALLTYPE onCreateList(void* d, UINT node, D3D12_COMMAND_LIST_TYPE type, void* a, ID3D12PipelineState* p, REFIID iid, void** out) {
    const HRESULT hr = was<decltype(&onCreateList)>(g_devices, d, CreateList)(d, node, type, a, p, iid, out);
    if (SUCCEEDED(hr) && out && *out) listMade(static_cast<IUnknown*>(*out), true, p);
    return hr;
}
HRESULT STDMETHODCALLTYPE onCreateList1(void* d, UINT node, D3D12_COMMAND_LIST_TYPE type, UINT flags, REFIID iid, void** out) {
    const HRESULT hr = was<decltype(&onCreateList1)>(g_devices, d, CreateList1)(d, node, type, flags, iid, out);
    if (SUCCEEDED(hr) && out && *out) listMade(static_cast<IUnknown*>(*out), false, nullptr);
    return hr;
}
void sizeOf(ID3D12Resource* r, uint32_t mip, Target* t) {
    if (!r) return;
    const D3D12_RESOURCE_DESC d = r->GetDesc();
    t->width = std::max(1u, uint32_t(d.Width) >> mip), t->height = std::max(1u, d.Height >> mip);
    if (t->format == DXGI_FORMAT_UNKNOWN) t->format = d.Format;
}
void STDMETHODCALLTYPE onCreateRtv(void* d, ID3D12Resource* r, const D3D12_RENDER_TARGET_VIEW_DESC* v, D3D12_CPU_DESCRIPTOR_HANDLE at) {
    was<decltype(&onCreateRtv)>(g_devices, d, CreateRtv)(d, r, v, at);
    Target t;
    if (v) t.format = v->Format;
    sizeOf(r, v && v->ViewDimension == D3D12_RTV_DIMENSION_TEXTURE2D ? v->Texture2D.MipSlice : 0, &t);
    note(at.ptr, t);
}
void STDMETHODCALLTYPE onCreateDsv(void* d, ID3D12Resource* r, const D3D12_DEPTH_STENCIL_VIEW_DESC* v, D3D12_CPU_DESCRIPTOR_HANDLE at) {
    was<decltype(&onCreateDsv)>(g_devices, d, CreateDsv)(d, r, v, at);
    Target t;
    if (v) t.format = v->Format;
    sizeOf(r, v && v->ViewDimension == D3D12_DSV_DIMENSION_TEXTURE2D ? v->Texture2D.MipSlice : 0, &t);
    note(at.ptr, t);
}
void looked(void* pipeline, const Look& k) {
    AcquireSRWLockExclusive(&g_viewLock);
    g_looks[pipeline] = k;
    ReleaseSRWLockExclusive(&g_viewLock);
}
HRESULT STDMETHODCALLTYPE onCreatePipeline(void* d, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* v, REFIID iid, void** out) {
    const HRESULT hr = was<decltype(&onCreatePipeline)>(g_devices, d, CreatePipeline)(d, v, iid, out);
    if (SUCCEEDED(hr) && out && *out && v && v->NumRenderTargets == 4 && v->PS.pShaderBytecode) looked(*out, {v->BlendState, v->DepthStencilState, v->RasterizerState});
    if (SUCCEEDED(hr) && out && *out && v) {
        const D3D12_RENDER_TARGET_BLEND_DESC& b = v->BlendState.RenderTarget[0];
        const bool over = v->NumRenderTargets == 1 && !v->InputLayout.NumElements && v->PS.pShaderBytecode && b.BlendEnable && b.SrcBlend == D3D12_BLEND_ONE && b.DestBlend == D3D12_BLEND_INV_SRC_ALPHA;
        AcquireSRWLockExclusive(&g_viewLock);
        if (over) g_overlays.insert(*out);
        else if (!g_overlays.empty()) g_overlays.erase(*out);
        ReleaseSRWLockExclusive(&g_viewLock);
    }
    return hr;
}
// A pipeline given as a stream: a kind, then its part, each on eight bytes.
bool streamed(const D3D12_PIPELINE_STATE_STREAM_DESC& v, Look* k) {
    static const size_t bytes[] = {8, 16, 16, 16, 16, 16, 16, sizeof(D3D12_STREAM_OUTPUT_DESC), sizeof(D3D12_BLEND_DESC), 4, sizeof(D3D12_RASTERIZER_DESC), sizeof(D3D12_DEPTH_STENCIL_DESC), sizeof(D3D12_INPUT_LAYOUT_DESC), 4, 4,
                                   sizeof(D3D12_RT_FORMAT_ARRAY), 4, sizeof(DXGI_SAMPLE_DESC), 4, sizeof(D3D12_CACHED_PIPELINE_STATE), 4, sizeof(D3D12_DEPTH_STENCIL_DESC1), sizeof(D3D12_VIEW_INSTANCING_DESC), 0, 16, 16};
    static const bool wide[] = {true, true, true, true, true, true, true, true, false, false, false, false, true, false, false, false, false, false, false, true, false, false, true, false, true, true};
    bool four = false;
    const uint8_t* const at = static_cast<const uint8_t*>(v.pPipelineStateSubobjectStream);
    for (size_t i = 0; i + 8 <= v.SizeInBytes;) {
        uint32_t kind = 0;
        memcpy(&kind, at + i, 4);
        if (kind >= std::size(bytes) || !bytes[kind]) return false;
        const uint8_t* const part = at + i + (wide[kind] ? 8 : 4);
        if (size_t(part - at) + bytes[kind] > v.SizeInBytes) return false;
        if (kind == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND) memcpy(&k->blend, part, sizeof k->blend);
        else if (kind == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER) memcpy(&k->raster, part, sizeof k->raster);
        else if (kind == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL || kind == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1) memcpy(&k->depth, part, sizeof k->depth);
        else if (kind == D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS) four = reinterpret_cast<const D3D12_RT_FORMAT_ARRAY*>(part)->NumRenderTargets == 4;
        i = (size_t(part - at) + bytes[kind] + 7) & ~size_t(7);
    }
    return four;
}
HRESULT STDMETHODCALLTYPE onCreatePipeline2(void* d, const D3D12_PIPELINE_STATE_STREAM_DESC* v, REFIID iid, void** out) {
    const HRESULT hr = was<decltype(&onCreatePipeline2)>(g_devices, d, CreatePipeline2)(d, v, iid, out);
    Look k{};
    if (SUCCEEDED(hr) && out && *out && v && streamed(*v, &k) && k.raster.FillMode) looked(*out, k);
    return hr;
}
const slots::Hook kDeviceHooks[] = {{CreateQueue, (void*)&onCreateQueue}, {CreatePipeline, (void*)&onCreatePipeline}, {CreateList, (void*)&onCreateList}, {CreateList1, (void*)&onCreateList1},
                                    {CreateRtv, (void*)&onCreateRtv}, {CreateDsv, (void*)&onCreateDsv}, {CreatePipeline2, (void*)&onCreatePipeline2}};

// The layer's device call. Another mod may have put itself there too, before or after this one: whatever is found is called.
using CreateDeviceF = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
void** g_deviceSlot = nullptr;
std::atomic<CreateDeviceF> g_before{nullptr};
HRESULT WINAPI onCreateDevice(IUnknown* adapter, D3D_FEATURE_LEVEL level, REFIID iid, void** out) {
    // Whoever stood there before is called. Only the program's own stub is not, it would put itself back: then the library is
    // looked for as the stub does it, so that one beside the program is found first.
    static const CreateDeviceF windows = [] { const HMODULE m = LoadLibraryW(L"d3d12.dll"); return m ? reinterpret_cast<CreateDeviceF>(GetProcAddress(m, "D3D12CreateDevice")) : nullptr; }();
    static thread_local bool inside = false;   // two mods that each found the other
    const CreateDeviceF before = inside ? nullptr : g_before.load(), create = before ? before : windows;
    if (!create) return E_FAIL;
    const bool outer = !inside;
    inside = true;
    const HRESULT hr = create(adapter, level, iid, out);
    if (outer) inside = false;
    if (SUCCEEDED(hr) && out && *out) adopt(*out);
    return hr;
}

// ---- making programs ------------------------------------------------------------------------------------------------------
D3D12_GRAPHICS_PIPELINE_STATE_DESC plain(ID3D12RootSignature* root, const void* code, size_t bytes, DXGI_FORMAT f) {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = root;
    d.VS = {k_whole, sizeof k_whole}, d.PS = {code, bytes};
    d.SampleMask = UINT_MAX, d.SampleDesc.Count = 1, d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID, d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE, d.RasterizerState.DepthClipEnable = TRUE;
    d.NumRenderTargets = 1, d.RTVFormats[0] = f, d.BlendState.RenderTarget[0].RenderTargetWriteMask = 0xF;
    return d;
}
HRESULT build(Program& p) {
    const auto made = [&](const D3D12_GRAPHICS_PIPELINE_STATE_DESC& d, ComPtr<ID3D12PipelineState>* out) { return g_device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(out->GetAddressOf())); };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d = plain(p.key.root, k_lie, sizeof k_lie, DXGI_FORMAT_UNKNOWN);
    d.NumRenderTargets = 4, d.DSVFormat = p.key.depth;
    memcpy(d.RTVFormats, p.key.targets, sizeof p.key.targets);
    if (p.known) {
        d.BlendState = p.look.blend, d.DepthStencilState = p.look.depth;
    } else {
        d.BlendState.IndependentBlendEnable = TRUE;
        for (int i = 0; i < 4; ++i) d.BlendState.RenderTarget[i] = {TRUE, FALSE, D3D12_BLEND_SRC_ALPHA, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD, D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP, UINT8(i == 1 ? 1 : 7)};
        D3D12_RENDER_TARGET_BLEND_DESC& last = d.BlendState.RenderTarget[3];
        last.SrcBlendAlpha = D3D12_BLEND_ZERO, last.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA, last.RenderTargetWriteMask = 0xF;
        if (p.key.depth != DXGI_FORMAT_UNKNOWN) {
            d.DepthStencilState.StencilEnable = TRUE, d.DepthStencilState.StencilReadMask = 0x0F;
            d.DepthStencilState.FrontFace = d.DepthStencilState.BackFace = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_GREATER_EQUAL};
        }
    }
    d.DepthStencilState.DepthEnable = FALSE, d.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    if (p.key.depth == DXGI_FORMAT_UNKNOWN) d.DepthStencilState.StencilEnable = FALSE;
    D3D12_RENDER_TARGET_BLEND_DESC& first = d.BlendState.RenderTarget[0];   // the kind of surface under the snow goes: it is snow now
    first.SrcBlendAlpha = first.DestBlendAlpha = D3D12_BLEND_ZERO, first.RenderTargetWriteMask = 0xF;
    HRESULT hr = made(d, &p.lie);
    const bool bound = hr == E_INVALIDARG;   // no lists of places in this layer's binding: then each picture is bound by itself
    if (bound) d.PS = {k_lie_bound, sizeof k_lie_bound}, hr = made(d, &p.lie);
    const auto rest = [&](const BYTE* one, size_t oneBytes, const BYTE* other, size_t otherBytes, DXGI_FORMAT format, ComPtr<ID3D12PipelineState>* out) {
        if (SUCCEEDED(hr)) hr = made(plain(p.key.root, bound ? other : one, bound ? otherBytes : oneBytes, format), out);
    };
    rest(k_distance_kept, sizeof k_distance_kept, k_distance_kept_bound, sizeof k_distance_kept_bound, DXGI_FORMAT_R16_FLOAT, &p.distances);
    rest(k_roofs_kept, sizeof k_roofs_kept, k_roofs_kept_bound, sizeof k_roofs_kept_bound, DXGI_FORMAT_R32_FLOAT, &p.roofs);
    rest(k_proof, sizeof k_proof, k_proof_bound, sizeof k_proof_bound, DXGI_FORMAT_R32G32B32A32_FLOAT, &p.proof);
    const D3D12_RENDER_TARGET_BLEND_DESC* const b = d.BlendState.RenderTarget;
    const D3D12_DEPTH_STENCIL_DESC& z = d.DepthStencilState;
    logf("drawing: snow program, targets %d %d %d %d, depth format %d, look %s, masks %X %X %X %X, blends %d %d %d %d, stencil %d mask %X func %d, %s: %s (0x%08lX)", int(p.key.targets[0]), int(p.key.targets[1]), int(p.key.targets[2]), int(p.key.targets[3]), int(p.key.depth),
         p.known ? "seen" : "assumed", b[0].RenderTargetWriteMask, b[1].RenderTargetWriteMask, b[2].RenderTargetWriteMask, b[3].RenderTargetWriteMask, b[0].BlendEnable, b[1].BlendEnable, b[2].BlendEnable, b[3].BlendEnable, z.StencilEnable, z.StencilReadMask,
         int(z.FrontFace.StencilFunc), bound ? "each picture bound by itself" : "lists of places", SUCCEEDED(hr) ? "made" : "refused", static_cast<unsigned long>(hr));
    return hr;
}
void judge(Proof& q) {
    float is[kProofTexels][4];
    memcpy(is, q.at, sizeof is);
    if (is[7][3] != 4711.f) {
        if (GetTickCount64() - q.since > 5000) {   // that list never reached the card
            if (q.of->proofs >= 3) q.of->proven.store(-1);
            q.state = 0;
        }
        return;
    }
    if (GetTickCount64() - q.since < 200) return;
    bool same = true;
    for (int i = 0; i < 5; ++i) for (int k = 0; k < (i ? 4 : 3); ++k) same = same && is[i][k] == q.expected[i][k];
    const bool sizes = is[5][3] > 0 && is[5][3] <= 1 && is[6][0] >= 64 && is[6][1] >= 64 && is[6][2] >= 1 && is[7][0] >= 64 && is[7][0] <= is[6][0] && is[7][1] <= is[6][1] && is[7][2] == 0;
    logf("drawing: proof: camera %s, amount %.3f, depths %gx%g, snow picture %gx%g, screen %gx%g: %s", same ? "as known" : "another one", double(is[5][3]), double(is[6][0]), double(is[6][1]), double(is[6][2]), double(is[6][3]), double(is[7][0]), double(is[7][1]), same && sizes ? "good" : "not usable");
    const uint32_t bit = q.table >= 0 && q.table < 32 ? 1u << q.table : 0;
    if (same && sizes) g_table = q.table, q.of->proven.store(1, std::memory_order_release);
    else if (!same && bit) g_otherTables.fetch_or(bit), g_otherSince = GetTickCount64(), q.of->proofs.fetch_sub(1);   // not from this table: the next one is asked
    else if (q.of->proofs >= 3) q.of->proven.store(-1);
    memset(const_cast<uint8_t*>(q.at), 0, sizeof is);
    q.state.store(0, std::memory_order_release);
}
}  // namespace

void adopt(void* made) {
    ComPtr<ID3D12Device> d;
    ComPtr<ID3D12Device4> d4;
    if (FAILED(static_cast<IUnknown*>(made)->QueryInterface(IID_PPV_ARGS(&d))) || FAILED(d.As(&d4))) return;
    if (!g_devices.take(d.Get(), kDeviceHooks, int(std::size(kDeviceHooks)))) return;
    if (static_cast<void*>(d4.Get()) != static_cast<void*>(d.Get()) && !g_devices.take(d4.Get(), kDeviceHooks, int(std::size(kDeviceHooks)))) return;
    if (!g_seen || (g_device.Get() != d.Get() && !g_ready)) g_device = d;   // the last one made before ours is loaded is the one in use
    g_seen = true;
}
bool seen() { return g_seen.load(std::memory_order_acquire); }

void watchDevices() {
    if (!g_deviceSlot) {
        g_deviceSlot = slots::import(GetModuleHandleW(nullptr), "d3d12.dll", "D3D12CreateDevice");
        if (!g_deviceSlot) { logf("drawing: the layer's device call is not in its import table"); return; }
    }
    void* const now = *g_deviceSlot;
    if (now == reinterpret_cast<void*>(&onCreateDevice)) return;
    HMODULE in = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(now), &in);
    if (in != GetModuleHandleW(nullptr) && now && now != reinterpret_cast<void*>(g_before.load())) {
        g_before = reinterpret_cast<CreateDeviceF>(now);
        if (in != GetModuleHandleW(L"d3d12.dll")) logf("drawing: another mod watches the layer's device too");
    }
    slots::write(g_deviceSlot, reinterpret_cast<void*>(&onCreateDevice));
}

// Mods are loaded beside the layer's own start, so its device may be there before anyone could watch the call. Windows gives
// the same device again to whoever asks for the same card. Which card that is: the one this program has memory on.
void lookForDevice() {
    const HMODULE dll = GetModuleHandleW(L"d3d12.dll"), dxgi = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto create = dll ? reinterpret_cast<CreateDeviceF>(GetProcAddress(dll, "D3D12CreateDevice")) : nullptr;
    const auto factory = dxgi ? reinterpret_cast<HRESULT(WINAPI*)(UINT, REFIID, void**)>(GetProcAddress(dxgi, "CreateDXGIFactory2")) : nullptr;
    ComPtr<IDXGIFactory2> f;
    if (!create || !factory || FAILED(factory(0, IID_PPV_ARGS(&f)))) return;
    ComPtr<IDXGIAdapter1> a, used;
    UINT64 most = 1 << 20;
    for (UINT i = 0; f->EnumAdapters1(i, a.ReleaseAndGetAddressOf()) == S_OK; ++i) {
        ComPtr<IDXGIAdapter3> a3;
        DXGI_QUERY_VIDEO_MEMORY_INFO m{};
        if (SUCCEEDED(a.As(&a3)) && SUCCEEDED(a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &m)) && m.CurrentUsage > most) most = m.CurrentUsage, used = a;
    }
    ComPtr<ID3D12Device> d;
    if (!used || FAILED(create(used.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&d)))) return;
    d->AddRef();
    const ULONG held = d->Release();
    logf("drawing: the layer's device was there first, %lu hold it", held);
    if (held > 1) adopt(d.Get());
}

std::string card() {
    const HMODULE dxgi = GetModuleHandleW(L"dxgi.dll");
    const auto open = dxgi ? reinterpret_cast<HRESULT(WINAPI*)(REFIID, void**)>(GetProcAddress(dxgi, "CreateDXGIFactory1")) : nullptr;
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIAdapter1> a;
    if (!seen() || !g_device) return "no graphics device of the layer was seen";
    const LUID id = g_device->GetAdapterLuid();
    if (open && SUCCEEDED(open(IID_PPV_ARGS(&factory))))
        for (UINT i = 0; factory->EnumAdapters1(i, a.ReleaseAndGetAddressOf()) == S_OK; ++i) {
            DXGI_ADAPTER_DESC1 d{};
            LARGE_INTEGER v{};
            if (FAILED(a->GetDesc1(&d)) || d.AdapterLuid.LowPart != id.LowPart || d.AdapterLuid.HighPart != id.HighPart) continue;
            a->CheckInterfaceSupport(__uuidof(IDXGIDevice), &v);
            char name[256] = {}, text[400];
            WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name - 1, nullptr, nullptr);
            snprintf(text, sizeof text, "graphics card %s, driver %u.%u.%u.%u", name, HIWORD(v.HighPart), LOWORD(v.HighPart), HIWORD(v.LowPart), LOWORD(v.LowPart));
            return text;
        }
    return "graphics card not known";
}

bool load(std::string* why) {
    if (!seen()) return *why = "no graphics device was seen", false;
    D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_6};
    if (FAILED(g_device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof model)) || model.HighestShaderModel < D3D_SHADER_MODEL_6_6) return *why = "the graphics card or its driver is too old", false;
    // A list made past every mod shows the driver's functions for open lists. Once it is closed it leads to the shared table.
    ComPtr<ID3D12CommandAllocator> memory;
    ComPtr<ID3D12GraphicsCommandList> closed;
    const auto create = reinterpret_cast<decltype(&onCreateList)>(g_devices.drivers(g_device.Get(), CreateList));
    if (FAILED(g_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&memory))) || FAILED(create(g_device.Get(), 0, D3D12_COMMAND_LIST_TYPE_DIRECT, memory.Get(), nullptr, IID_PPV_ARGS(&closed)))) return *why = "no list", false;
    g_lists.learn(closed.Get(), kListHooks, kListHookCount);
    if (FAILED(closed->Close()) || !g_lists.take(closed.Get(), kListHooks, kListHookCount)) return *why = "the driver's list table was not found", false;
    ComPtr<ID3D12CommandQueue> any;   // leads to the table of all queues, also of those made before the device was known
    const D3D12_COMMAND_QUEUE_DESC direct{};
    if (SUCCEEDED(g_device->CreateCommandQueue(&direct, IID_PPV_ARGS(&any)))) g_queues.take(any.Get(), kQueueHooks, int(std::size(kQueueHooks)));
    D3D12_DESCRIPTOR_HEAP_DESC h{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, Places, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    if (FAILED(g_device->CreateDescriptorHeap(&h, IID_PPV_ARGS(&g_card.rtvs)))) return *why = "no descriptor heap", false;
    g_card.step = g_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    for (int i = 0; i < flakes::kKept; ++i) if (!picture(DXGI_FORMAT_R32_FLOAT, kRoofsWide, kRoofsHigh, kRead, KeptAt + 2 * i + 1, &g_card.ring[i].roofs)) return *why = "no memory for the roofs", false;
    for (uint32_t i = 0; i < kProofs; ++i) {
        Proof& q = g_proofs[i];
        void* at = nullptr;
        if (!picture(DXGI_FORMAT_R32G32B32A32_FLOAT, kProofTexels, 1, D3D12_RESOURCE_STATE_RENDER_TARGET, ProofAt + int(i), &q.picture) ||
            FAILED(make(D3D12_HEAP_TYPE_READBACK, bufferOf(kProofPitch), D3D12_RESOURCE_STATE_COPY_DEST, nullptr, &q.back)) || FAILED(q.back->Map(0, nullptr, &at))) return *why = "no memory", false;
        q.at = static_cast<const uint8_t*>(at);
    }
    D3D12_QUERY_HEAP_DESC c{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 128, 0};
    if (SUCCEEDED(g_device->CreateQueryHeap(&c, IID_PPV_ARGS(&g_card.clocks))) && SUCCEEDED(make(D3D12_HEAP_TYPE_READBACK, bufferOf(1024), D3D12_RESOURCE_STATE_COPY_DEST, nullptr, &g_card.times))) {
        void* at = nullptr;
        ComPtr<ID3D12CommandQueue> q;
        D3D12_COMMAND_QUEUE_DESC v{};
        uint64_t rate = 0;
        if (SUCCEEDED(g_card.times->Map(0, nullptr, &at)) && SUCCEEDED(g_device->CreateCommandQueue(&v, IID_PPV_ARGS(&q))) && SUCCEEDED(q->GetTimestampFrequency(&rate)) && rate) g_card.ticks = static_cast<const uint64_t*>(at), g_card.tick = 1000.0 / double(rate);
        else g_card.clocks.Reset();
    }
    if (!flakes::load(g_device.Get(), why)) return false;
    if (FAILED(g_device->GetDeviceRemovedReason())) return *why = "the graphics device was lost", false;
    g_ready.store(true, std::memory_order_release);
    return true;
}
bool ready() { return g_ready; }

void work() {
    const int n = g_programCount.load(std::memory_order_acquire);
    bool good = n == 0, all = n > 0;
    for (int i = 0; i < n; ++i) {
        Program& p = g_programs[i];
        if (!p.state.load(std::memory_order_relaxed)) p.state.store(SUCCEEDED(build(p)) ? 1 : -1, std::memory_order_release);
        if (!p.proven && g_table < 0 && g_otherSince && GetTickCount64() - g_otherSince > kNoOtherTable) p.proven = -1;
        const bool bad = p.state < 0 || p.proven < 0;
        good = good || !bad, all = all && bad;
    }
    if (all && !good && !g_refused) g_refused = "the snow draw reads other things here than expected";
    for (Proof& q : g_proofs) if (q.state.load(std::memory_order_acquire) == 2) judge(q);
}
void track(bool on) { g_track.store(on, std::memory_order_release); }

uint32_t offer(const Seen& seen) {
    if (!g_ready.load(std::memory_order_acquire)) return 0;
    uint32_t number = g_number.fetch_add(1) + 1;
    if (number > 8000000u) g_number = 0, number = 1;   // a float counts exactly up to there
    Order& o = g_orders[number % kSlots];
    o.number.store(0, std::memory_order_release);
    o.seen = seen;
    o.number.store(number, std::memory_order_release);
    return number;
}
void marker(Mark kind, uint32_t number, const float factor[4], float out[4]) {
    const uint32_t at = g_factorNext.fetch_add(1, std::memory_order_relaxed) % kFactors;
    AcquireSRWLockExclusive(&g_factorLock);
    memcpy(g_factors[at], factor, 16);
    ReleaseSRWLockExclusive(&g_factorLock);
    out[0] = kMarkA, out[1] = float(number), out[2] = kMarkB, out[3] = float(at * 4 + uint32_t(kind));
}
uint32_t drawn() { return g_drawn.load(std::memory_order_relaxed); }
uint32_t otherTables() { return g_otherTables.load(std::memory_order_relaxed); }
int provenTable() { return g_table.load(std::memory_order_relaxed); }
bool heard() { return g_heard.load(std::memory_order_relaxed) != 0; }
Arrived arrived() {
    uint32_t left = g_unlike.load(std::memory_order_relaxed);
    for (int i : {1, 2, 3, 4, 5, 7}) left += g_why[i].load(std::memory_order_relaxed);
    return {g_marked.load(std::memory_order_relaxed), g_empty.load(std::memory_order_relaxed), left};
}
bool making() {
    for (int i = 0, n = g_programCount.load(std::memory_order_acquire); i < n; ++i) if (!g_programs[i].state.load(std::memory_order_relaxed)) return true;
    return false;
}
const char* refused() { return g_refused.load(); }
void timing(bool on) { g_timing = on; }
std::string report() {
    double sum = 0, most = 0;
    int n = 0;
    if (g_card.ticks && g_timing)
        for (int i = 0; i < 64; ++i) {
            const uint64_t a = g_card.ticks[2 * i], b = g_card.ticks[2 * i + 1];
            const double ms = b > a ? double(b - a) * g_card.tick : 0;
            if (ms > 0 && ms < 50) sum += ms, most = std::max(most, ms), ++n;
        }
    char text[700];
    snprintf(text, sizeof text, "snow drawn %u, left out %u (not ready %u, late %u, no root %u, heap %u, no words %u, formats %u, no program yet %u, device %u), kept for flakes %u, interface covers %u, snow %.3f ms a picture, most %.3f; PC lists: %u not known, %u begun, %u questions heard, %u snow marks, %u without a draw, %u with another kind of draw, %s", g_drawn.load(), g_left.load(), g_why[0].load(), g_why[1].load(),
             g_why[2].load(), g_why[3].load(), g_why[4].load(), g_why[5].load(), g_why[6].load(), g_why[7].load(), g_keptCount.load(), g_coversDrawn.load(), n ? sum / n : 0.0, most, g_strange.load(), g_begun.load(), g_heard.load(), g_marked.load(), g_empty.load(), g_unlike.load(), g_lists.state().c_str());
    return text;
}
}  // namespace host
