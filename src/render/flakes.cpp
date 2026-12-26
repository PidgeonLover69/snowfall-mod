#include "flakes.h"
#include "../guarded.h"
#include "../log.h"
#include "slots.h"

#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>

#include "flake.h"
#include "gather.h"
#include "paint.h"

using Microsoft::WRL::ComPtr;

namespace flakes {
namespace {
constexpr double kPeriod = 512, kBoxes[3] = {9, 26, 64}, kFlakes[3] = {22000, 48000, 48000};
constexpr double kGain = 1.9, kGainPq = 1.15, kNearFollows = 0.35, kFarFollows = 0.12, kStepMost = 0.1;
constexpr uint32_t kFlakesMost = 200000, kRows = 20, kFrames = 8, kViews = 5, kLights = 145;
constexpr D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATES(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
enum Swap : int { Present = 8, Present1 = 22, ColourSpace = 38, SwapSlots = 41 };

enum Factory : int { CreateSwap = 10, CreateForWindow = 15, CreateForCore = 16, CreateForPicture = 24, FactorySlots = 25 };
slots::Tables g_swaps(SwapSlots), g_factories(FactorySlots);
template <class F> F was(void* self, int slot) { return reinterpret_cast<F>(g_swaps.original(self, slot)); }

// A swap chain does not tell its queue afterwards, so it is noted when the swap chain is made.
SRWLOCK g_queueLock = SRWLOCK_INIT;
struct Pair { void* swap; ID3D12CommandQueue* queue; } g_queues[8] = {};
unsigned g_queueNext = 0;
void noted(IUnknown* swap, IUnknown* of) {
    ComPtr<ID3D12CommandQueue> q;
    ComPtr<IUnknown> self;
    if (!swap || !of || FAILED(of->QueryInterface(IID_PPV_ARGS(&q))) || FAILED(swap->QueryInterface(IID_PPV_ARGS(&self)))) return;
    AcquireSRWLockExclusive(&g_queueLock);
    Pair* to = nullptr;
    for (Pair& p : g_queues) if (p.swap == self.Get()) to = &p;
    if (!to) to = &g_queues[g_queueNext++ % std::size(g_queues)];
    *to = {self.Get(), q.Get()};   // the swap chain keeps its queue alive
    ReleaseSRWLockExclusive(&g_queueLock);
}
ID3D12CommandQueue* queueOf(IUnknown* swap) {
    ComPtr<IUnknown> self;
    if (FAILED(swap->QueryInterface(IID_PPV_ARGS(&self)))) return nullptr;
    ID3D12CommandQueue* q = nullptr;
    AcquireSRWLockShared(&g_queueLock);
    for (const Pair& p : g_queues) if (p.swap == self.Get()) q = p.queue;
    ReleaseSRWLockShared(&g_queueLock);
    return q;
}

// A swap chain older than this mod: its object holds the queue, so one of the queues at work is looked for in it.
std::atomic<ID3D12CommandQueue*> g_met[16] = {};
ID3D12CommandQueue* heldBy(IUnknown* swap) {
    for (uint64_t at = reinterpret_cast<uint64_t>(swap), end = at + 0x400; at < end; at += 8) {
        uint64_t held = 0;
        if (!guarded::copy(at, &held, sizeof held)) return nullptr;
        for (const auto& m : g_met) if (held && reinterpret_cast<uint64_t>(m.load(std::memory_order_acquire)) == held) return m;
    }
    return nullptr;
}

struct Frame { ComPtr<ID3D12CommandAllocator> allocator; ComPtr<ID3D12GraphicsCommandList> list; uint64_t done = 0; bool timed = false; };
struct Card {
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> gather;
    ComPtr<ID3D12DescriptorHeap> views, rtvs;
    ComPtr<ID3D12Resource> rows, light, picture;
    uint8_t* mapped = nullptr;
    UINT viewStep = 0;
    struct Drawn { DXGI_FORMAT format; ComPtr<ID3D12PipelineState> made; } drawn[6];
    int drawnCount = 0;
    D3D12_RESOURCE_DESC size{};
    Frame frames[kFrames];
    uint32_t next = 0;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12CommandQueue> fenceOf;
    uint64_t sent = 0;
    ComPtr<ID3D12QueryHeap> clocks;
    ComPtr<ID3D12Resource> times;
    const uint64_t* ticks = nullptr;
    double tick = 0;
} g_card;
std::mutex g_lock;               // the card's part, one shown picture at a time
std::atomic<bool> g_loaded{false}, g_timing{false};
std::atomic<const char*> g_refused{nullptr};
std::atomic<uint32_t> g_shown{0}, g_painted{0}, g_records{0}, g_dropped{0}, g_noQueue{0}, g_busy{0};
std::atomic<double> g_msSum{0}, g_msMost{0};
std::atomic<uint32_t> g_msCount{0};

// ---- which snow draw a shown picture belongs to ------------------------------------------------------------------------
struct Cover { ID3D12Resource *white = nullptr, *black = nullptr; DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; ULONGLONG at = 0; };
struct Line {                    // snow draws handed to the card, and how many pictures each of them gives
    std::mutex lock;
    std::deque<Kept> waiting;
    Kept now, last;
    bool hasNow = false, hasLast = false, fresh = true;
    int shown = 0, each = 1;     // of the present one; pictures for one draw
    ULONGLONG submittedAt = 0, since = 0;
    uint32_t draws = 0, pictures = 0;
    Cover cover;
    LARGE_INTEGER at{};
    double seconds = 0, step = 0;
} g_line;
struct Moment { Kept kept; Eye eye, before; double seconds = 0, step = 0; bool fresh = false, first = false; Cover cover; };

double dot(const double a[3], const double b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void unit(double v[3]) { const double n = std::sqrt(dot(v, v)); for (int i = 0; i < 3; ++i) v[i] /= n; }
Eye between(const Eye& a, const Eye& b, double t) {
    Eye e = b;
    for (int i = 0; i < 3; ++i) e.back[i] = a.back[i] + (b.back[i] - a.back[i]) * t, e.right[i] = a.right[i] + (b.right[i] - a.right[i]) * t, e.at[i] = a.at[i] + (b.at[i] - a.at[i]) * t;
    unit(e.back);
    const double lean = dot(e.right, e.back);
    for (int i = 0; i < 3; ++i) e.right[i] -= e.back[i] * lean;
    unit(e.right);
    for (int i = 0; i < 3; ++i) { const int j = (i + 1) % 3, k = (i + 2) % 3; e.up[i] = e.back[j] * e.right[k] - e.back[k] * e.right[j]; }
    e.sx = a.sx + (b.sx - a.sx) * t, e.sy = a.sy + (b.sy - a.sy) * t;
    return e;
}
bool farApart(const Eye& a, const Eye& b) {   // a cut: nothing is drawn out between the two
    double way = 0;
    for (int i = 0; i < 3; ++i) way += (a.at[i] - b.at[i]) * (a.at[i] - b.at[i]);
    return way > 20.0 * 20.0 || dot(a.back, b.back) < 0.5;
}
}
unsigned long long g_quiet = 250;
namespace {
bool moment(Moment* m) {
    Line& l = g_line;
    std::lock_guard<std::mutex> hold(l.lock);
    const ULONGLONG t = GetTickCount64();
    if (!l.submittedAt || t - l.submittedAt > g_quiet) { l.waiting.clear(), l.hasNow = l.hasLast = false, l.shown = 0, l.draws = l.pictures = 0, l.since = t; return false; }
    ++l.pictures;
    if (t - l.since >= 1000) {   // generated pictures come on top: 2, 3 or 4 for one draw
        if (l.draws >= 5) l.each = std::max(1, std::min(8, int(double(l.pictures) / l.draws + 0.5)));
        l.draws = l.pictures = 0, l.since = t;
    }
    bool first = false;
    while (l.waiting.size() > 3) l.waiting.pop_front(), ++g_dropped;
    if (!l.waiting.empty() && (!l.hasNow || l.shown >= l.each)) {
        const Kept next = l.waiting.front();
        l.waiting.pop_front();
        l.last = l.now, l.hasLast = l.hasNow && !farApart(l.now.seen.eye, next.seen.eye);
        l.now = next, l.hasNow = first = true, l.shown = 0;
        LARGE_INTEGER c, per;
        QueryPerformanceCounter(&c), QueryPerformanceFrequency(&per);
        l.step = l.at.QuadPart ? std::min(kStepMost, double(c.QuadPart - l.at.QuadPart) / double(per.QuadPart)) : 0;
        l.at = c, l.seconds += l.step;
    }
    if (!l.hasNow) return false;
    ++l.shown;
    const double part = std::min(1.0, double(l.shown) / l.each);
    const Eye& now = l.now.seen.eye;
    const Eye& last = l.hasLast ? l.last.seen.eye : now;
    m->kept = l.now, m->eye = part < 1 ? between(last, now, part) : now, m->before = part < 1 ? between(last, now, part - 1) : last;
    m->seconds = l.seconds - (1 - part) * l.step, m->step = l.step, m->fresh = !l.hasLast, m->first = first;
    if (l.cover.white && t - l.cover.at < g_quiet) m->cover = l.cover;
    return true;
}

// ---- drawing ---------------------------------------------------------------------------------------------------------------
double whole(double v) { return v - std::floor(v); }
void rowsOf(const Moment& m, double w, double h, bool wide, bool pq, float out[kRows][4]) {
    const snow::Fall& f = m.kept.seen.fall;
    const Eye &e = m.eye, &b = m.before;
    const double turn = whole(m.seconds / kPeriod), rw = m.kept.width, rh = m.kept.height;
    const auto put = [&](int r, double a, double c, double d, double g) { out[r][0] = float(a), out[r][1] = float(c), out[r][2] = float(d), out[r][3] = float(g); };
    put(0, e.right[0], e.right[1], e.right[2], e.sx), put(1, e.up[0], e.up[1], e.up[2], e.sy), put(2, e.back[0], e.back[1], e.back[2], 0);
    put(3, b.right[0], b.right[1], b.right[2], b.sx), put(4, b.up[0], b.up[1], b.up[2], b.sy), put(5, b.back[0], b.back[1], b.back[2], 0);
    put(6, e.at[0] - b.at[0], e.at[1] - b.at[1], e.at[2] - b.at[2], m.step);
    put(7, w, h, 1 / w, 1 / h);
    put(8, rw, rh, m.kept.seen.eye.jitter[0] * 0.5 * rw, -m.kept.seen.eye.jitter[1] * 0.5 * rh);
    put(9, e.at[0], e.at[1], e.at[2], turn);
    put(10, f.scale[0], f.scale[1], f.scale[2], f.roofs), put(11, f.offset[0], f.offset[1], f.offset[2], turn - m.step / kPeriod);
    put(12, f.metres[0], f.metres[1], f.speed[0], f.speed[1]);
    put(13, m.step, pq ? kGainPq : kGain, m.fresh ? 1 : kNearFollows, m.fresh ? 1 : kFarFollows);
    const double more[3] = {0, m.cover.white ? 1.0 : 0.0, wide ? 1.0 : 0.0};
    for (int i = 0; i < 3; ++i) {
        put(14 + i, kBoxes[i], more[i], f.wind[0], f.wind[1]);
        put(17 + i, whole((e.at[0] - f.wind[0] * m.seconds) / kBoxes[i]), whole((e.at[1] - f.wind[1] * m.seconds) / kBoxes[i]), whole(e.at[2] / kBoxes[i]), 0);
    }
}
D3D12_RESOURCE_BARRIER turned(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER b{};
    b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
    return b;
}
HRESULT make(D3D12_HEAP_TYPE type, const D3D12_RESOURCE_DESC& d, D3D12_RESOURCE_STATES state, ComPtr<ID3D12Resource>* out) {
    D3D12_HEAP_PROPERTIES h{};
    h.Type = type;
    return g_card.device->CreateCommittedResource(&h, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(out->ReleaseAndGetAddressOf()));
}
D3D12_RESOURCE_DESC bufferOf(uint64_t bytes, D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, d.Width = bytes, d.Height = 1, d.DepthOrArraySize = 1, d.MipLevels = 1, d.SampleDesc.Count = 1, d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR, d.Flags = flags;
    return d;
}
ID3D12PipelineState* drawer(DXGI_FORMAT f) {
    Card& c = g_card;
    for (int i = 0; i < c.drawnCount; ++i) if (c.drawn[i].format == f) return c.drawn[i].made.Get();
    if (c.drawnCount >= int(std::size(c.drawn))) return nullptr;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = c.root.Get(), d.VS = {k_flake, sizeof k_flake}, d.PS = {k_paint, sizeof k_paint};
    d.SampleMask = UINT_MAX, d.SampleDesc.Count = 1, d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID, d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE, d.RasterizerState.DepthClipEnable = TRUE;
    d.NumRenderTargets = 1, d.RTVFormats[0] = f;
    d.BlendState.RenderTarget[0] = {TRUE, FALSE, D3D12_BLEND_ONE, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD, D3D12_BLEND_ZERO, D3D12_BLEND_ONE, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP, 0xF};
    Card::Drawn& n = c.drawn[c.drawnCount++];
    n.format = f;
    const HRESULT hr = c.device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&n.made));
    if (FAILED(hr)) logf("flakes: no program for format %d (0x%08lX)", int(f), static_cast<unsigned long>(hr));
    return n.made.Get();
}

bool painted(ID3D12CommandQueue* queue, ID3D12Resource* back, DXGI_FORMAT format, bool pq) {
    Card& c = g_card;
    Moment m;
    if (!moment(&m) || !m.kept.seen.falls || !m.kept.distances) return false;
    if (c.fenceOf.Get() != queue) {
        if (c.fence && c.fence->GetCompletedValue() < c.sent) { ++g_busy; return false; }   // the card is still at work for the other queue
        c.fence.Reset(), c.fenceOf = queue, c.sent = 0;
        for (Frame& f : c.frames) f = Frame{};
        if (FAILED(c.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&c.fence)))) return false;
        uint64_t rate = 0;
        if (SUCCEEDED(queue->GetTimestampFrequency(&rate)) && rate) c.tick = 1000.0 / double(rate);
    }
    const uint32_t at = c.next++ % kFrames;
    Frame& f = c.frames[at];
    if (c.fence->GetCompletedValue() < f.done) { ++g_busy; return false; }   // never waits: one picture without flakes instead
    if (f.timed && c.ticks) {
        const double ms = double(c.ticks[2 * at + 1] - c.ticks[2 * at]) * c.tick;
        if (ms > 0 && ms < 50) g_msSum = g_msSum + ms, g_msMost = std::max(g_msMost.load(), ms), ++g_msCount;
        f.timed = false;
    }
    const D3D12_RESOURCE_DESC d = back->GetDesc();
    if (!(d.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) || d.SampleDesc.Count != 1) { g_refused = "the pictures shown cannot be drawn into"; return false; }
    if (c.size.Width != d.Width || c.size.Height != d.Height || c.size.Format != d.Format) {
        if (c.picture && c.fence->GetCompletedValue() < c.sent) { ++g_busy; return false; }
        D3D12_RESOURCE_DESC p = d;
        p.Flags = D3D12_RESOURCE_FLAG_NONE, p.MipLevels = 1, p.Alignment = 0, p.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        if (FAILED(make(D3D12_HEAP_TYPE_DEFAULT, p, kRead, &c.picture))) { g_refused = "no memory for a copy of the picture"; return false; }
        c.size = d;
        logf("flakes: pictures of %llux%u, format %d%s", static_cast<unsigned long long>(d.Width), d.Height, int(format), pq ? ", HDR10" : "");
    }
    ID3D12PipelineState* const with = drawer(format);
    if (!with) { g_refused = "the pictures shown have a format this mod does not know"; return false; }
    if (!f.allocator) {
        if (FAILED(c.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&f.allocator))) || FAILED(c.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, f.allocator.Get(), nullptr, IID_PPV_ARGS(&f.list)))) { f = Frame{}; return false; }
    } else if (FAILED(f.allocator->Reset()) || FAILED(f.list->Reset(f.allocator.Get(), nullptr))) {
        return false;
    }
    const bool wide = format == DXGI_FORMAT_R16G16B16A16_FLOAT;
    rowsOf(m, double(d.Width), double(d.Height), wide, pq, reinterpret_cast<float(*)[4]>(c.mapped + at * 512));
    const D3D12_CPU_DESCRIPTOR_HANDLE start = c.views->GetCPUDescriptorHandleForHeapStart();
    const auto view = [&](uint32_t i, ID3D12Resource* r, DXGI_FORMAT as) {
        D3D12_SHADER_RESOURCE_VIEW_DESC v{};
        v.Format = as, v.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D, v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, v.Texture2D.MipLevels = 1;
        c.device->CreateShaderResourceView(r, &v, {start.ptr + SIZE_T(at * kViews + i) * c.viewStep});
    };
    view(0, c.picture.Get(), format), view(1, m.kept.distances, DXGI_FORMAT_R16_FLOAT), view(2, m.kept.roofs, DXGI_FORMAT_R32_FLOAT);
    view(3, m.cover.white, m.cover.white ? m.cover.format : DXGI_FORMAT_R8G8B8A8_UNORM), view(4, m.cover.black, m.cover.black ? m.cover.format : DXGI_FORMAT_R8G8B8A8_UNORM);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = c.rtvs->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += SIZE_T(at) * c.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_RENDER_TARGET_VIEW_DESC r{};
    r.Format = format, r.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    c.device->CreateRenderTargetView(back, &r, rtv);

    ID3D12GraphicsCommandList* const l = f.list.Get();
    const bool timed = g_timing && c.clocks;
    if (timed) l->EndQuery(c.clocks.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 2 * at);
    D3D12_RESOURCE_BARRIER b[2] = {turned(back, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE), turned(c.picture.Get(), kRead, D3D12_RESOURCE_STATE_COPY_DEST)};
    l->ResourceBarrier(2, b);
    l->CopyResource(c.picture.Get(), back);
    b[0] = turned(back, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET), b[1] = turned(c.picture.Get(), D3D12_RESOURCE_STATE_COPY_DEST, kRead);
    l->ResourceBarrier(2, b);
    ID3D12DescriptorHeap* const heap = c.views.Get();
    l->SetDescriptorHeaps(1, &heap);
    const D3D12_GPU_VIRTUAL_ADDRESS rows = c.rows->GetGPUVirtualAddress() + at * 512, light = c.light->GetGPUVirtualAddress();
    const D3D12_GPU_DESCRIPTOR_HANDLE table{c.views->GetGPUDescriptorHandleForHeapStart().ptr + UINT64(at * kViews) * c.viewStep};
    if (m.first) {
        b[0] = turned(c.light.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        l->ResourceBarrier(1, b);
        l->SetComputeRootSignature(c.root.Get());
        l->SetComputeRootConstantBufferView(0, rows), l->SetComputeRootDescriptorTable(2, table), l->SetComputeRootUnorderedAccessView(3, light);
        l->SetPipelineState(c.gather.Get());
        l->Dispatch(1, 1, 1);
        b[0] = turned(c.light.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
        l->ResourceBarrier(1, b);
    }
    b[0] = turned(c.light.Get(), D3D12_RESOURCE_STATE_COMMON, kRead);
    l->ResourceBarrier(1, b);
    const D3D12_VIEWPORT v{0, 0, float(d.Width), float(d.Height), 0, 1};
    const D3D12_RECT cut{0, 0, LONG(d.Width), LONG(d.Height)};
    l->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    l->RSSetViewports(1, &v), l->RSSetScissorRects(1, &cut);
    l->SetGraphicsRootSignature(c.root.Get());
    l->SetGraphicsRootConstantBufferView(0, rows), l->SetGraphicsRootDescriptorTable(2, table), l->SetGraphicsRootShaderResourceView(4, light);
    l->SetPipelineState(with);
    l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    for (UINT i = 0; i < 3; ++i) {
        const uint32_t n = uint32_t(std::min(double(kFlakesMost), kFlakes[i] * m.kept.seen.fall.share));
        l->SetGraphicsRoot32BitConstant(1, i, 0);
        if (n) l->DrawInstanced(4, n, 0, 0);
    }
    b[0] = turned(c.light.Get(), kRead, D3D12_RESOURCE_STATE_COMMON), b[1] = turned(back, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    l->ResourceBarrier(2, b);
    if (timed) l->EndQuery(c.clocks.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 2 * at + 1), l->ResolveQueryData(c.clocks.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 2 * at, 2, c.times.Get(), 16 * at);
    if (FAILED(l->Close())) { f = Frame{}; g_refused = "the card refused the flakes"; return false; }
    ID3D12CommandList* const lists[] = {l};
    queue->ExecuteCommandLists(1, lists);
    f.done = ++c.sent, f.timed = timed;
    queue->Signal(c.fence.Get(), f.done);
    ++g_painted;
    return true;
}

// ---- on the way to the screen ------------------------------------------------------------------------------------------------
std::atomic<int> g_format{0};
std::atomic<uint64_t> g_size{0};
std::atomic<int> g_colours{0};   // the last colour space given to a swap chain
void shown(IDXGISwapChain* s, UINT flags) {
    ++g_shown;
    if (!g_loaded || g_refused.load() || (flags & DXGI_PRESENT_TEST) || !g_line.submittedAt) return;
    std::lock_guard<std::mutex> hold(g_lock);
    ComPtr<IDXGISwapChain3> s3;
    ComPtr<ID3D12Resource> back;
    ComPtr<ID3D12Device> device;
    DXGI_SWAP_CHAIN_DESC1 d{};
    if (FAILED(s->QueryInterface(IID_PPV_ARGS(&s3))) || FAILED(s3->GetDesc1(&d)) || d.Width < 320 || d.Height < 200) return;
    g_format = int(d.Format), g_size = uint64_t(d.Width) << 32 | d.Height;
    ID3D12CommandQueue* const queue = wayOf(s);
    if (!queue) { if (++g_noQueue > 600 && !g_painted) g_refused = "the way to the screen is not known"; return; }
    if (queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT || FAILED(s3->GetBuffer(s3->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&back))) || FAILED(back->GetDevice(IID_PPV_ARGS(&device))) || device.Get() != g_card.device.Get()) return;
    painted(queue, back.Get(), d.Format, g_colours == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 && d.Format == DXGI_FORMAT_R10G10B10A2_UNORM);
}
thread_local bool t_inside = false;   // one of the two methods may call the other
HRESULT STDMETHODCALLTYPE onPresent(IDXGISwapChain* s, UINT sync, UINT flags) {
    const bool outer = !t_inside;
    if (outer) t_inside = true, shown(s, flags);
    const HRESULT hr = was<decltype(&onPresent)>(s, Present)(s, sync, flags);
    if (outer) t_inside = false;
    return hr;
}
HRESULT STDMETHODCALLTYPE onPresent1(IDXGISwapChain* s, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    const bool outer = !t_inside;
    if (outer) t_inside = true, shown(s, flags);
    const HRESULT hr = was<decltype(&onPresent1)>(s, Present1)(s, sync, flags, p);
    if (outer) t_inside = false;
    return hr;
}
HRESULT STDMETHODCALLTYPE onColourSpace(IDXGISwapChain3* s, DXGI_COLOR_SPACE_TYPE t) {
    const HRESULT hr = was<decltype(&onColourSpace)>(s, ColourSpace)(s, t);
    if (SUCCEEDED(hr)) g_colours = int(t);
    return hr;
}
const slots::Hook kSwapHooks[] = {{Present, (void*)&onPresent}, {Present1, (void*)&onPresent1}, {ColourSpace, (void*)&onColourSpace}};

HRESULT STDMETHODCALLTYPE onCreateSwap(void* f, IUnknown* of, DXGI_SWAP_CHAIN_DESC* d, IDXGISwapChain** out) {
    const HRESULT hr = reinterpret_cast<decltype(&onCreateSwap)>(g_factories.original(f, CreateSwap))(f, of, d, out);
    if (SUCCEEDED(hr) && out) noted(*out, of);
    return hr;
}
HRESULT STDMETHODCALLTYPE onCreateForWindow(void* f, IUnknown* of, HWND w, const DXGI_SWAP_CHAIN_DESC1* d, const void* full, IDXGIOutput* o, IDXGISwapChain1** out) {
    const HRESULT hr = reinterpret_cast<decltype(&onCreateForWindow)>(g_factories.original(f, CreateForWindow))(f, of, w, d, full, o, out);
    if (SUCCEEDED(hr) && out) noted(*out, of);
    return hr;
}
HRESULT STDMETHODCALLTYPE onCreateForCore(void* f, IUnknown* of, IUnknown* w, const DXGI_SWAP_CHAIN_DESC1* d, IDXGIOutput* o, IDXGISwapChain1** out) {
    const HRESULT hr = reinterpret_cast<decltype(&onCreateForCore)>(g_factories.original(f, CreateForCore))(f, of, w, d, o, out);
    if (SUCCEEDED(hr) && out) noted(*out, of);
    return hr;
}
HRESULT STDMETHODCALLTYPE onCreateForPicture(void* f, IUnknown* of, const DXGI_SWAP_CHAIN_DESC1* d, IDXGIOutput* o, IDXGISwapChain1** out) {
    const HRESULT hr = reinterpret_cast<decltype(&onCreateForPicture)>(g_factories.original(f, CreateForPicture))(f, of, d, o, out);
    if (SUCCEEDED(hr) && out) noted(*out, of);
    return hr;
}
const slots::Hook kFactoryHooks[] = {{CreateSwap, (void*)&onCreateSwap}, {CreateForWindow, (void*)&onCreateForWindow}, {CreateForCore, (void*)&onCreateForCore}, {CreateForPicture, (void*)&onCreateForPicture}};
ComPtr<IDXGIFactory2> factoryMade() {
    const HMODULE dll = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto create = dll ? reinterpret_cast<HRESULT(WINAPI*)(UINT, REFIID, void**)>(GetProcAddress(dll, "CreateDXGIFactory2")) : nullptr;
    ComPtr<IDXGIFactory2> f;
    if (create) create(0, IID_PPV_ARGS(&f));
    return f;
}

bool rootMade() {
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kViews, 0, 0, 0};
    D3D12_ROOT_PARAMETER p[5] = {};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, p[1].Constants = {1, 0, 1};
    p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, p[2].DescriptorTable = {1, &range};
    p[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    p[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV, p[4].Descriptor.ShaderRegister = 5;
    D3D12_STATIC_SAMPLER_DESC s{};
    s.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR, s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP, s.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS, s.MaxLOD = D3D12_FLOAT32_MAX;
    const D3D12_ROOT_SIGNATURE_DESC d{5, p, 1, &s, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    using Serialize = HRESULT(WINAPI*)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**);
    const HMODULE dll = GetModuleHandleW(L"d3d12.dll");
    const auto serialize = dll ? reinterpret_cast<Serialize>(GetProcAddress(dll, "D3D12SerializeRootSignature")) : nullptr;
    ComPtr<ID3DBlob> blob, said;
    return serialize && SUCCEEDED(serialize(&d, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &said)) && SUCCEEDED(g_card.device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&g_card.root)));
}
// Every swap chain of the program has the same table of methods: a small one of our own, never shown, leads to it.
bool swapsWatched() {
    const ComPtr<IDXGIFactory2> factory = factoryMade();
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDXGISwapChain1> s1;
    ComPtr<IDXGISwapChain4> s4;
    const D3D12_COMMAND_QUEUE_DESC q{};
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width = d.Height = 16, d.Format = DXGI_FORMAT_R8G8B8A8_UNORM, d.SampleDesc.Count = 1, d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT, d.BufferCount = 2, d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    return factory && SUCCEEDED(g_card.device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue))) && SUCCEEDED(factory->CreateSwapChainForComposition(queue.Get(), &d, nullptr, &s1)) &&
           SUCCEEDED(s1.As(&s4)) && g_swaps.take(s4.Get(), kSwapHooks, int(std::size(kSwapHooks)));
}
}  // namespace

void watchSwaps() {
    const ComPtr<IDXGIFactory2> f = factoryMade();
    if (!f || !g_factories.take(f.Get(), kFactoryHooks, int(std::size(kFactoryHooks)))) logf("flakes: swap chains cannot be watched");
}
bool load(ID3D12Device* device, std::string* why) {
    Card& c = g_card;
    c.device = device;
    if (!rootMade()) return *why = "the flakes' root signature was refused", false;
    D3D12_COMPUTE_PIPELINE_STATE_DESC g{};
    g.pRootSignature = c.root.Get(), g.CS = {k_gather, sizeof k_gather};
    D3D12_DESCRIPTOR_HEAP_DESC v{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kFrames * kViews, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0}, r{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kFrames, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    const D3D12_RANGE none{};
    if (FAILED(device->CreateComputePipelineState(&g, IID_PPV_ARGS(&c.gather))) || FAILED(device->CreateDescriptorHeap(&v, IID_PPV_ARGS(&c.views))) || FAILED(device->CreateDescriptorHeap(&r, IID_PPV_ARGS(&c.rtvs))) ||
        FAILED(make(D3D12_HEAP_TYPE_UPLOAD, bufferOf(kFrames * 512), D3D12_RESOURCE_STATE_GENERIC_READ, &c.rows)) || FAILED(c.rows->Map(0, &none, reinterpret_cast<void**>(&c.mapped))) ||
        FAILED(make(D3D12_HEAP_TYPE_DEFAULT, bufferOf(kLights * 16, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS), D3D12_RESOURCE_STATE_COMMON, &c.light))) return *why = "the flakes' programs or memory were refused", false;
    c.viewStep = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    const D3D12_QUERY_HEAP_DESC q{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2 * kFrames, 0};
    void* at = nullptr;
    if (SUCCEEDED(device->CreateQueryHeap(&q, IID_PPV_ARGS(&c.clocks))) && SUCCEEDED(make(D3D12_HEAP_TYPE_READBACK, bufferOf(16 * kFrames), D3D12_RESOURCE_STATE_COPY_DEST, &c.times)) && SUCCEEDED(c.times->Map(0, nullptr, &at))) c.ticks = static_cast<const uint64_t*>(at);
    else c.clocks.Reset();
    if (!swapsWatched()) g_refused = "the way to the screen is not known", logf("flakes: %s", g_refused.load());
    g_loaded = true;
    return true;   // the snow on the ground does without the flakes
}
void met(ID3D12CommandQueue* queue) {
    for (const auto& m : g_met) if (m.load(std::memory_order_relaxed) == queue) return;
    if (queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    static std::atomic<unsigned> next{0};
    g_met[next++ % std::size(g_met)] = queue;
}
ID3D12CommandQueue* wayOf(IUnknown* swap) {
    ID3D12CommandQueue* q = queueOf(swap);
    if (q) return q;
    // A swap chain made on a queue hands that queue back as its device: asked first, before its memory is looked through.
    ComPtr<IDXGISwapChain> s;
    ComPtr<ID3D12CommandQueue> asked;
    if (SUCCEEDED(swap->QueryInterface(IID_PPV_ARGS(&s))) && SUCCEEDED(s->GetDevice(IID_PPV_ARGS(&asked))) && asked && asked->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
        noted(swap, asked.Get());   // the swap chain keeps its queue alive
        logf("flakes: the way to the screen was there first, its queue was asked for");
        return asked.Get();
    }
    if ((q = heldBy(swap)) != nullptr) noted(swap, q), logf("flakes: the way to the screen was there first, its queue is found");
    return q;
}
void submitted(const Kept& k) {
    std::lock_guard<std::mutex> hold(g_line.lock);
    g_line.waiting.push_back(k);
    g_line.submittedAt = GetTickCount64(), ++g_line.draws, ++g_records;
}
void cover(ID3D12Resource* white, ID3D12Resource* black, DXGI_FORMAT format) {
    std::lock_guard<std::mutex> hold(g_line.lock);
    g_line.cover = {white, black, format, GetTickCount64()};
}
bool shownAs(DXGI_FORMAT f, uint32_t w, uint32_t h) { return g_format.load(std::memory_order_relaxed) == int(f) && g_size.load(std::memory_order_relaxed) == (uint64_t(w) << 32 | h); }
const char* refused() { return g_refused.load(); }
void timing(bool on) { g_timing = on; }
bool paint(ID3D12CommandQueue* queue, ID3D12Resource* picture, DXGI_FORMAT format, bool pq) {
    std::lock_guard<std::mutex> hold(g_lock);
    return painted(queue, picture, format, pq);
}
std::string report() {
    char b[400];
    const uint32_t n = g_msCount.load();
    snprintf(b, sizeof b, "flakes on %u of %u pictures shown, %u snow draws, %d pictures each, left out %u, busy %u, no queue %u, flakes %.3f ms a picture, most %.3f%s%s", g_painted.load(), g_shown.load(), g_records.load(), g_line.each, g_dropped.load(), g_busy.load(), g_noQueue.load(),
             n ? g_msSum / n : 0.0, g_msMost.load(), g_refused.load() ? "; refused: " : "", g_refused.load() ? g_refused.load() : "");
    g_msSum = 0, g_msMost = 0, g_msCount = 0;
    return b;
}
}  // namespace flakes
