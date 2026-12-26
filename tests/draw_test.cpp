// Draws snow and flakes on Windows' own software renderer, with the debug layer and its checks on the card, on a stand-in for
// the game and its PC layer: a street with a wall, a roof, a slope and grass, made from numbers. No game, no graphics card.
//   draw_test.exe <folder for pictures> [reference.dxil [reference_vertex.dxil]]
#include "render/flakes.h"
#include "render/gameside.h"
#include "render/host.h"

#include "../src/render/slots.h"
#include "company.h"

#include <d3d12.h>
#include <d3dcompiler.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "user32.lib")
#include "whole.h"
using Microsoft::WRL::ComPtr;
void logf(const char* f, ...) { va_list a; va_start(a, f), printf("  "), vprintf(f, a), printf("\n"), va_end(a); }
static snow::Fall g_testFall;
static bool g_testFalls = false;
bool snow::falls(snow::Fall* f) { if (g_testFalls) *f = g_testFall; return g_testFalls; }

static int g_bad = 0;
static void check(bool ok, const char* what) { printf("%s %s\n", ok ? "ok  " : "BAD ", what); if (!ok) ++g_bad; }
static void need(HRESULT hr, const char* what) { if (FAILED(hr)) { printf("BAD  %s: 0x%08lX\n", what, static_cast<unsigned long>(hr)); exit(1); } }

constexpr uint32_t W = 960, H = 540, kHeap = 1000000, kMapWide = 512;
constexpr uint32_t kAllView = kHeap - 1 - (1u << 17) - (1u << 18);
static ComPtr<ID3D12Device> dev;
static ComPtr<ID3D12CommandQueue> queue;
static ComPtr<ID3D12DescriptorHeap> heap;
static UINT step;

static ComPtr<ID3D12Resource> buffer(size_t n, D3D12_HEAP_TYPE t, void** at) {
    D3D12_HEAP_PROPERTIES h{}; h.Type = t;
    D3D12_RESOURCE_DESC d{}; d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, d.Width = n, d.Height = 1, d.DepthOrArraySize = 1, d.MipLevels = 1, d.SampleDesc.Count = 1, d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> r;
    need(dev->CreateCommittedResource(&h, D3D12_HEAP_FLAG_NONE, &d, t == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&r)), "buffer");
    if (at) need(r->Map(0, nullptr, at), "map");
    return r;
}
static ComPtr<ID3D12Resource> texture(DXGI_FORMAT f, uint32_t w, uint32_t h, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES p{}; p.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC d{}; d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D, d.Width = w, d.Height = h, d.DepthOrArraySize = 1, d.MipLevels = 1, d.Format = f, d.SampleDesc.Count = 1, d.Flags = flags;
    ComPtr<ID3D12Resource> r;
    need(dev->CreateCommittedResource(&p, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&r)), "texture");
    return r;
}
struct Runner {
    ComPtr<ID3D12CommandAllocator> a; ComPtr<ID3D12GraphicsCommandList6> l; ComPtr<ID3D12Fence> f; uint64_t n = 0;
    void make() { need(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a)), "allocator"); need(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, a.Get(), nullptr, IID_PPV_ARGS(&l)), "list"); l->Close(); need(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&f)), "fence"); }
    void begin() { a->Reset(), l->Reset(a.Get(), nullptr); }
    void end() { need(l->Close(), "close"); ID3D12CommandList* c = l.Get(); queue->ExecuteCommandLists(1, &c); wait(); }
    void wait() { queue->Signal(f.Get(), ++n); f->SetEventOnCompletion(n, nullptr); }
};
static Runner run;
static void barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) { D3D12_RESOURCE_BARRIER x{}; x.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, a, b}; run.l->ResourceBarrier(1, &x); }
static void upload(ID3D12Resource* t, UINT plane, DXGI_FORMAT f, const void* from, uint32_t w, uint32_t h, uint32_t texel, D3D12_RESOURCE_STATES now) {
    const uint32_t pitch = (w * texel + 255) & ~255u;
    void* at;
    const auto up = buffer(size_t(pitch) * h, D3D12_HEAP_TYPE_UPLOAD, &at);
    for (uint32_t y = 0; y < h; ++y) memcpy(static_cast<uint8_t*>(at) + size_t(y) * pitch, static_cast<const uint8_t*>(from) + size_t(y) * w * texel, size_t(w) * texel);
    run.begin();
    barrier(t, now, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_TEXTURE_COPY_LOCATION a{}, b{};
    a.pResource = t, a.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, a.SubresourceIndex = plane;
    b.pResource = up.Get(), b.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, b.PlacedFootprint.Footprint = {f, w, h, 1, pitch};
    run.l->CopyTextureRegion(&a, 0, 0, 0, &b, nullptr);
    barrier(t, D3D12_RESOURCE_STATE_COPY_DEST, now);
    run.end();
}
static std::vector<uint8_t> read(ID3D12Resource* t, uint32_t texel, D3D12_RESOURCE_STATES now) {
    const D3D12_RESOURCE_DESC d = t->GetDesc();
    const uint32_t w = uint32_t(d.Width), h = d.Height, pitch = (w * texel + 255) & ~255u;
    void* at;
    const auto back = buffer(size_t(pitch) * h, D3D12_HEAP_TYPE_READBACK, &at);
    run.begin();
    barrier(t, now, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION a{}, b{};
    b.pResource = t, b.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    a.pResource = back.Get(), a.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, a.PlacedFootprint.Footprint = {d.Format, w, h, 1, pitch};
    run.l->CopyTextureRegion(&a, 0, 0, 0, &b, nullptr);
    barrier(t, D3D12_RESOURCE_STATE_COPY_SOURCE, now);
    run.end();
    std::vector<uint8_t> out(size_t(w) * h * texel);
    for (uint32_t y = 0; y < h; ++y) memcpy(out.data() + size_t(y) * w * texel, static_cast<uint8_t*>(at) + size_t(y) * pitch, size_t(w) * texel);
    return out;
}
static std::string g_folder;
static void picture(const std::string& name, const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h) {
    if (g_folder.empty()) return;
    std::ofstream o(g_folder + "\\" + name + ".bmp", std::ios::binary);
    const uint32_t row = (w * 3 + 3) & ~3u, size = 54 + row * h;
    uint8_t head[54] = {'B', 'M'};
    const auto put = [&](int at, uint32_t v) { memcpy(head + at, &v, 4); };
    put(2, size), put(10, 54), put(14, 40), put(18, w), put(22, h), head[26] = 1, head[28] = 24, put(34, row * h);
    o.write(reinterpret_cast<char*>(head), 54);
    std::vector<uint8_t> line(row);
    for (uint32_t y = h; y-- > 0;) { for (uint32_t x = 0; x < w; ++x) for (int k = 0; k < 3; ++k) line[x * 3 + k] = rgba[(size_t(y) * w + x) * 4 + 2 - k]; o.write(reinterpret_cast<char*>(line.data()), row); }
}

// ---- the stand-in for the game's side: objects with tables of functions, forwarding to one PC list as a layer does ----
struct Object { void** table; };
static void* g_listTable[160], *g_deviceTable[160], *g_queueTable[38];
static Object g_list{g_listTable}, g_device{g_deviceTable}, g_queue{g_queueTable};
struct Scene {
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> own, laid, again;
    ComPtr<ID3D12DescriptorHeap> rtvs, dsvs, samplers;
    ComPtr<ID3D12Resource> depth, normals, gbuffer[4], roofs, colour, bump, noise, constants, lists, shown;
    uint8_t* block = nullptr;
    uint32_t* words = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(int i) const { return {rtvs->GetCPUDescriptorHandleForHeapStart().ptr + SIZE_T(i) * dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV)}; }
} sc;
static uint32_t g_first[16 * 8], g_second[16 * 8], g_leftover[16 * 8];   // the last: what an earlier picture left behind another table
alignas(256) static uint8_t g_oldBlock[512];
static bool g_keeps = false, g_kept = false;
static long gReset(void*, void*, void*) { g_keeps = !g_keeps, g_kept = false; run.begin(); return 0; }
// Every other list the layer keeps the blend factor back until the next draw and passes on the last one only.
static float g_factor[4];
static void gBlend(void*, const float* f) { if (g_keeps) memcpy(g_factor, f, 16), g_kept = true; else run.l->OMSetBlendFactor(f); }
static void passOn() { if (g_kept) run.l->OMSetBlendFactor(g_factor), g_kept = false; }
static void onTable(void*, uint32_t, uint64_t) {}
static bool g_interface = false;
static void onTargets(void*, uint32_t n, const uint64_t*, int, const uint64_t*) {
    if (n == 4) {
        const D3D12_CPU_DESCRIPTOR_HANDLE r[4] = {sc.rtv(0), sc.rtv(1), sc.rtv(2), sc.rtv(3)}, z = sc.dsvs->GetCPUDescriptorHandleForHeapStart();
        run.l->OMSetRenderTargets(4, r, FALSE, &z);
    } else {
        const D3D12_CPU_DESCRIPTOR_HANDLE r = sc.rtv(4);
        run.l->OMSetRenderTargets(1, &r, FALSE, nullptr);
    }
}
static const bool g_bound = getenv("TEST_BOUND") != nullptr;   // a layer that binds each picture and block of the draw by itself
static void layerDraw(ID3D12PipelineState* p) {
    const D3D12_VIEWPORT v{0, 0, float(W), float(H), 0, 1};
    const D3D12_RECT r{0, 0, LONG(W), LONG(H)};
    ID3D12DescriptorHeap* const h = heap.Get();
    run.l->RSSetViewports(1, &v), run.l->RSSetScissorRects(1, &r);
    run.l->SetDescriptorHeaps(1, &h);
    run.l->SetGraphicsRootSignature(sc.root.Get());
    const uint32_t words[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 512 * 8, 0, 0};
    run.l->SetGraphicsRoot32BitConstants(0, 12, words, 0);
    D3D12_GPU_DESCRIPTOR_HANDLE g = heap->GetGPUDescriptorHandleForHeapStart();
    g.ptr += UINT64(20) * step;
    if (!g_bound) run.l->SetGraphicsRootDescriptorTable(1, g);
    else {
        const auto at = sc.constants->GetGPUVirtualAddress();
        for (UINT i = 0; i < 4; ++i) run.l->SetGraphicsRootConstantBufferView(1 + i, at + (i == 3 ? 0 : i == 1 ? 1024 : 2048));
        run.l->SetGraphicsRootShaderResourceView(5, at + 2048);
        const UINT places[13] = {7, 7, 3, 6, 1, 3, 3, 0, 3, 2, 3, 3, 4};
        for (UINT i = 0; i < 13; ++i) g.ptr = heap->GetGPUDescriptorHandleForHeapStart().ptr + UINT64(places[i]) * step, run.l->SetGraphicsRootDescriptorTable(6 + i, g);
    }
    run.l->SetPipelineState(p);
    run.l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    run.l->OMSetStencilRef(0x0F);
}
static ID3D12PipelineState* g_uses = nullptr;
static void gDraw(void*, uint32_t n, uint32_t i, uint32_t f, uint32_t fi) { layerDraw(g_uses); passOn(); run.l->DrawInstanced(n, i, f, fi); }
static long gCreateList(void*, uint32_t, uint32_t, void*, void*, const void*, void** out) { *out = &g_list; return 0; }
static long gCreateQueue(void*, const void*, const void*, void** out) { *out = &g_queue; return 0; }
static void gCreateTarget(void*, void*, const void*, uint64_t) {}
static void gCreateConstants(void*, const uint64_t* d, uint64_t h) {
    const uint64_t bits = uint64_t(uint32_t(d[1])) << 47 | d[0];
    const uint32_t w[3] = {0x45495676u, uint32_t(bits), uint32_t(bits >> 32) | 1u << 30};
    memcpy(reinterpret_cast<void*>(h), w, sizeof w);
}
static long gPresent(void*, uint32_t, const void*, const void*) { return 0; }
template <class F> F call(Object& o, int slot) { return reinterpret_cast<F>(o.table[slot]); }

// ---- the street -----------------------------------------------------------------------------------------------------------
struct V3 { double x, y, z; };
static V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
static double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static V3 norm(V3 a) { return a * (1 / std::sqrt(dot(a, a))); }
static const V3 g_eye{100, 200, 12}, g_ahead = norm({0.9, 0.45, -0.32});
static const V3 g_right = norm(cross(g_ahead, {0, 0, 1})), g_up = cross(g_right, g_ahead);
constexpr double kSx = 1.0, kSy = kSx * W / H, kNear = 0.1;
static double top(double x, double y) {   // what lies highest: a roof on posts, a wall, a slope, grass
    if (x > 112 && x < 120 && y > 202 && y < 210) return 14.5;
    if (x > 124 && x < 126) return 13.5;
    return 10;
}
static bool hit(V3 o, V3 d, double* t, V3* n, int* kind) {
    double best = 1e9;
    const auto plane = [&](double z, double x0, double x1, double y0, double y1, V3 normal, int k) {
        const double s = (z - o.z) / d.z;
        const V3 p = o + d * s;
        if (s > 0.1 && s < best && p.x > x0 && p.x < x1 && p.y > y0 && p.y < y1) best = s, *n = normal, *kind = k;
    };
    plane(10, -400, 124, -400, 600, {0, 0, 1}, 4), plane(14.5, 112, 120, 202, 210, {0, 0, 1}, 0), plane(13.5, 124, 126, -400, 600, {0, 0, 1}, 0);
    const double s = (124 - o.x) / d.x;
    const V3 p = o + d * s;
    if (s > 0.1 && s < best && p.z > 10 && p.z < 13.5) best = s, *n = {-1, 0, 0}, *kind = 0;
    if (best > 300) return false;
    const V3 q = o + d * best;
    if (*kind == 4 && q.y < 200) *kind = 3, *n = norm({std::sin(q.x * 9) * 0.5, std::cos(q.y * 7) * 0.5, 1});          // grass
    if (*kind == 4 && q.y > 214) *n = norm({0.0, -0.9 * std::min(1.0, (q.y - 214) / 6), 1});                               // steeper and steeper
    return *t = best, true;
}
static uint32_t packed(V3 n) {
    const double s = std::fabs(n.x) + std::fabs(n.y) + std::fabs(n.z);
    double x = n.x / s, y = n.y / s;
    if (n.z < 0) { const double a = (1 - std::fabs(y)) * (x < 0 ? -1 : 1), b = (1 - std::fabs(x)) * (y < 0 ? -1 : 1); x = a, y = b; }
    const uint32_t a = uint32_t(std::lround((x * 0.5 + 0.5) * 4095)), b = uint32_t(std::lround((y * 0.5 + 0.5) * 4095));
    return 90u | (a | b << 12) << 8;
}
static void rows(float amount, bool above) {
    float* const f = reinterpret_cast<float*>(sc.block + 1024 + 64);
    const float r[12] = {1 / 64.f, -1 / 64.f, 1 / 100.f, above ? 1.f : 0.f, float(-(116 - 32) / 64.0), float((206 + 32) / 64.0), 0.f, amount, 1.2f, 1.f, 160 / 512.f, 12 / 512.f};
    memcpy(f, r, sizeof r);
}
static void view(uint32_t i, ID3D12Resource* r, DXGI_FORMAT f, UINT plane = 0) {
    D3D12_SHADER_RESOURCE_VIEW_DESC v{};
    v.Format = f, v.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D, v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, v.Texture2D.MipLevels = 1, v.Texture2D.PlaneSlice = plane;
    dev->CreateShaderResourceView(r, &v, {heap->GetCPUDescriptorHandleForHeapStart().ptr + SIZE_T(i) * step});
}
static void raw(uint32_t i, ID3D12Resource* r, uint64_t at, uint32_t bytes) {
    D3D12_SHADER_RESOURCE_VIEW_DESC v{};
    v.Format = DXGI_FORMAT_R32_TYPELESS, v.ViewDimension = D3D12_SRV_DIMENSION_BUFFER, v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, v.Buffer = {at / 4, bytes / 4, 0, D3D12_BUFFER_SRV_FLAG_RAW};
    dev->CreateShaderResourceView(r, &v, {heap->GetCPUDescriptorHandleForHeapStart().ptr + SIZE_T(i) * step});
}

static void build() {
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kHeap, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    need(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap)), "heap");
    step = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    hd = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 8, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0}; need(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&sc.rtvs)), "rtvs");
    hd = {D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0}; need(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&sc.dsvs)), "dsvs");
    // depth, stencil, normals
    std::vector<float> z(W * H);
    std::vector<uint8_t> s(W * H);
    std::vector<uint32_t> n(W * H);
    for (uint32_t y = 0; y < H; ++y) for (uint32_t x = 0; x < W; ++x) {
        const double sx = ((x + 0.5) / W * 2 - 1) / kSx, sy = (1 - (y + 0.5) / H * 2) / kSy;
        const V3 d = g_ahead + g_right * sx + g_up * sy;
        double t = 0; V3 nn{0, 0, 1}; int kind = 1;
        const bool any = hit(g_eye, d, &t, &nn, &kind);
        z[y * W + x] = any ? float(kNear / t) : 0.f, s[y * W + x] = uint8_t(any ? kind : 1), n[y * W + x] = packed(nn);
    }
    const auto read_ = D3D12_RESOURCE_STATES(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    const auto depthRest = D3D12_RESOURCE_STATES(read_ | D3D12_RESOURCE_STATE_DEPTH_READ);
    sc.depth = texture(DXGI_FORMAT_R32G8X24_TYPELESS, W, H, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, depthRest);
    upload(sc.depth.Get(), 0, DXGI_FORMAT_R32_TYPELESS, z.data(), W, H, 4, depthRest), upload(sc.depth.Get(), 1, DXGI_FORMAT_R8_TYPELESS, s.data(), W, H, 1, depthRest);
    D3D12_DEPTH_STENCIL_VIEW_DESC dv{DXGI_FORMAT_D32_FLOAT_S8X24_UINT, D3D12_DSV_DIMENSION_TEXTURE2D, D3D12_DSV_FLAGS(D3D12_DSV_FLAG_READ_ONLY_DEPTH | D3D12_DSV_FLAG_READ_ONLY_STENCIL), {}};
    dev->CreateDepthStencilView(sc.depth.Get(), &dv, sc.dsvs->GetCPUDescriptorHandleForHeapStart());
    sc.normals = texture(DXGI_FORMAT_R8G8B8A8_UNORM, W, H, D3D12_RESOURCE_FLAG_NONE, read_);
    upload(sc.normals.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM, n.data(), W, H, 4, read_);
    std::vector<float> map(kMapWide * kMapWide);
    for (uint32_t y = 0; y < kMapWide; ++y) for (uint32_t x = 0; x < kMapWide; ++x) map[y * kMapWide + x] = float(top(84 + 64 * (x + 0.5) / kMapWide, 238 - 64 * (y + 0.5) / kMapWide) / 100);
    sc.roofs = texture(DXGI_FORMAT_R32_FLOAT, kMapWide, kMapWide, D3D12_RESOURCE_FLAG_NONE, read_);
    upload(sc.roofs.Get(), 0, DXGI_FORMAT_R32_FLOAT, map.data(), kMapWide, kMapWide, 4, read_);
    const auto speckled = [&](uint32_t lo, uint32_t span, uint32_t alpha) {
        std::vector<uint32_t> t(256 * 256);
        uint32_t h = 7;
        for (uint32_t& p : t) { h = h * 1664525u + 1013904223u; const uint32_t v = lo + (h >> 24) * span / 255; p = v | v << 8 | v << 16 | alpha << 24; }
        const auto r = texture(DXGI_FORMAT_R8G8B8A8_UNORM, 256, 256, D3D12_RESOURCE_FLAG_NONE, read_);
        upload(r.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM, t.data(), 256, 256, 4, read_);
        return r;
    };
    sc.colour = speckled(200, 40, 200), sc.bump = speckled(118, 20, 255), sc.noise = speckled(60, 140, 255);
    // constants: camera 480 bytes, snow 144, screen, the game's snow table
    void* at = nullptr;
    sc.constants = buffer(65536, D3D12_HEAP_TYPE_UPLOAD, &at), sc.block = static_cast<uint8_t*>(at);
    memset(at, 0, 65536);
    float m[4][4] = {};
    const V3 ax[4] = {g_right * kSx, g_up * kSy, {0, 0, 0}, g_ahead};
    for (int k = 0; k < 4; ++k) m[0][k] = float(ax[k].x), m[1][k] = float(ax[k].y), m[2][k] = float(ax[k].z);
    m[3][2] = float(kNear);
    const float place[3] = {float(-g_eye.x), float(-g_eye.y), float(-g_eye.z)};
    memcpy(sc.block + 192, place, 12), memcpy(sc.block + 352, m, 64), memcpy(sc.block + 416, m, 64);
    const float screen[4] = {0, float(W), float(H), 0}, planes[4] = {0, 0, -float(kNear), -1.f};
    memcpy(sc.block + 2048, planes, 16), memcpy(sc.block + 2048 + 64, screen, 16);
    const float snowTable[13] = {1, 0.0333f, -4.3264f, 160, 12, 0, 0.2f, 1, 1, 1.246f, 1.168f, 0.521f, 0.7f};
    memcpy(sc.block + 4096, snowTable, 52), memcpy(sc.block + 4096 + 52, snowTable, 52);
    rows(1, true);
    // the layer's heap: views at 0 to 15, the lists at 20, the shifts at 21, everything at once at its own place
    view(0, sc.depth.Get(), DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS), view(1, sc.depth.Get(), DXGI_FORMAT_X32_TYPELESS_G8X24_UINT, 1), view(2, sc.normals.Get(), DXGI_FORMAT_R8G8B8A8_UNORM), view(3, sc.roofs.Get(), DXGI_FORMAT_R32_FLOAT);
    view(4, sc.colour.Get(), DXGI_FORMAT_R8G8B8A8_UNORM), view(5, sc.bump.Get(), DXGI_FORMAT_R8G8B8A8_UNORM), view(6, sc.noise.Get(), DXGI_FORMAT_R8G8B8A8_UNORM);
    raw(7, sc.constants.Get(), 2048, 256), raw(8, sc.constants.Get(), 4096, 256), raw(kHeap - 1, sc.constants.Get(), 8192, 256), raw(kAllView, sc.constants.Get(), 0, 65536);
    sc.lists = buffer(8192, D3D12_HEAP_TYPE_UPLOAD, &at), sc.words = static_cast<uint32_t*>(at);
    for (int i = 0; i < 2048; ++i) sc.words[i] = i < 1024 ? kHeap - 1 : 0;
    sc.words[11] = 0, sc.words[7] = 1, sc.words[14] = 2;
    uint32_t* const b = sc.words + 128;
    b[0] = 8, b[1] = 7, b[2] = 3, b[3] = 4, b[4] = 5, b[6] = 6, b[7] = 0x80000000u, b[8] = 0x80000000u | 1024 >> 4;   // two blocks as a stretch of the view of everything
    raw(20, sc.lists.Get(), 0, 4096), raw(21, sc.lists.Get(), 4096, 4096);
    // targets, as the game's: colour, smoothness and packed normal, reflectance, normal to be merged
    const DXGI_FORMAT f[5] = {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM};
    for (int i = 0; i < 5; ++i) {
        auto& r = i < 4 ? sc.gbuffer[i] : sc.shown;
        r = texture(f[i], W, H, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_RENDER_TARGET);
        dev->CreateRenderTargetView(r.Get(), nullptr, sc.rtv(i));
    }
    // the layer's root signature
    D3D12_DESCRIPTOR_RANGE range[1] = {{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 2, 252, 1, 0}};
    D3D12_ROOT_PARAMETER p[2] = {};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, p[0].Constants = {0, 0, 12}, p[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, p[1].DescriptorTable = {1, range}, p[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sm[5] = {};
    for (UINT i = 0; i < 5; ++i) sm[i].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR, sm[i].AddressU = sm[i].AddressV = sm[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP, sm[i].ShaderRegister = i, sm[i].MaxLOD = 16, sm[i].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    D3D12_ROOT_SIGNATURE_DESC rd{2, p, 5, sm, D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED};
    D3D12_ROOT_PARAMETER q[19] = {};
    D3D12_DESCRIPTOR_RANGE each[13];
    if (g_bound) {
        q[0] = p[0];
        for (UINT i = 0; i < 5; ++i) q[1 + i].ParameterType = i < 4 ? D3D12_ROOT_PARAMETER_TYPE_CBV : D3D12_ROOT_PARAMETER_TYPE_SRV, q[1 + i].Descriptor = {i < 4 ? 128 + i : 128, 1};
        for (UINT i = 0; i < 13; ++i) each[i] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, i < 12 ? 1u : 3u, i, 2, 0}, q[6 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, q[6 + i].DescriptorTable = {1, &each[i]};
        for (UINT i = 1; i < 19; ++i) q[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        rd.NumParameters = 19, rd.pParameters = q;
    }
    ComPtr<ID3DBlob> blob, said;
    need(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &said), "root text"), need(dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&sc.root)), "root");
}
#include "laid.h"
#include "plain.h"
static ComPtr<ID3D12PipelineState> pipeline(const void* vs, size_t vn, const void* ps, size_t pn, int targets) {
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = sc.root.Get(), d.VS = {vs, vn}, d.PS = {ps, pn}, d.SampleMask = UINT_MAX, d.SampleDesc.Count = 1, d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID, d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE, d.RasterizerState.DepthClipEnable = TRUE;
    d.NumRenderTargets = UINT(targets), d.BlendState.IndependentBlendEnable = TRUE;
    for (int i = 0; i < targets; ++i) d.RTVFormats[i] = (i < 4 && targets == 4 ? sc.gbuffer[i] : sc.shown)->GetDesc().Format, d.BlendState.RenderTarget[i] = {TRUE, FALSE, targets == 4 ? D3D12_BLEND_SRC_ALPHA : D3D12_BLEND_ONE, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD, D3D12_BLEND_ZERO, i == 3 ? D3D12_BLEND_INV_SRC_ALPHA : D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP, UINT8(i == 1 ? 1 : i == 2 ? 7 : 15)};
    if (targets == 4) {
        d.DSVFormat = DXGI_FORMAT_D32_FLOAT_S8X24_UINT, d.DepthStencilState.StencilEnable = TRUE, d.DepthStencilState.StencilReadMask = 0x0F;
        d.DepthStencilState.FrontFace = d.DepthStencilState.BackFace = {D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_GREATER_EQUAL};
    }
    ComPtr<ID3D12PipelineState> o;
    need(dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&o)), "pipeline");
    return o;
}
static ComPtr<ID3D12InfoQueue> g_said;
static void grounds() {   // the stand-in's targets have no clear value of their own: that hint is not about the mod
    D3D12_MESSAGE_ID hint = D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE;
    D3D12_INFO_QUEUE_FILTER quiet{};
    quiet.DenyList.NumIDs = 1, quiet.DenyList.pIDList = &hint;
    if (g_said) g_said->PushStorageFilter(&quiet);
    run.begin();
    const float colour[4][4] = {{0.16f, 0.16f, 0.17f, 0.02f}, {0.35f, 0.5f, 0.5f, 0.5f}, {0.2f, 0.2f, 0.2f, 1}, {0.5f, 0.5f, 1, 0}}, sky[4] = {0.35f, 0.42f, 0.5f, 1};
    for (int i = 0; i < 4; ++i) run.l->ClearRenderTargetView(sc.rtv(i), colour[i], 0, nullptr);
    run.l->ClearRenderTargetView(sc.rtv(4), sky, 0, nullptr);
    run.end();
    if (g_said) g_said->PopStorageFilter();
}
static void frame(ID3D12PipelineState* pso, bool marked) {   // one picture of the game: its snow draw, then its interface
    gameside::set(marked), host::track(marked);
    const uint64_t rtv[4] = {1, 2, 3, 4}, one[1] = {77}, z = 5;
    call<long (*)(void*, void*, void*)>(g_list, 10)(&g_list, nullptr, nullptr);
    call<void (*)(void*, uint32_t, uint64_t)>(g_list, 36)(&g_list, 0, uint64_t(g_first)), call<void (*)(void*, uint32_t, uint64_t)>(g_list, 36)(&g_list, 1, uint64_t(g_second)), call<void (*)(void*, uint32_t, uint64_t)>(g_list, 36)(&g_list, 5, uint64_t(g_leftover));
    call<void (*)(void*, uint32_t, const uint64_t*, int, const uint64_t*)>(g_list, 50)(&g_list, 4, rtv, 0, &z);
    g_uses = pso;
    call<void (*)(void*, uint32_t, uint32_t, uint32_t, uint32_t)>(g_list, 12)(&g_list, 3, 1, 0, 0);
    if (g_interface) {
        call<void (*)(void*, uint32_t, const uint64_t*, int, const uint64_t*)>(g_list, 50)(&g_list, 1, one, 0, nullptr);
        g_uses = sc.laid.Get();
        call<void (*)(void*, uint32_t, uint32_t, uint32_t, uint32_t)>(g_list, 12)(&g_list, 3, 1, 0, 0);
    }
    run.end();
}
static std::vector<uint8_t> bytes(const char* p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static double apart(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int* most) {
    double sum = 0;
    *most = 0;
    for (size_t i = 0; i < a.size(); ++i) if (i % 4 != 3) { const int d = std::abs(int(a[i]) - int(b[i])); sum += d, *most = std::max(*most, d); }
    return sum / (double(a.size()) * 0.75);
}
static double white(const std::vector<uint8_t>& a, int x, int y) { double s = 0; for (int j = -4; j <= 4; ++j) for (int i = -4; i <= 4; ++i) s += a[(size_t(y + j) * W + size_t(x + i)) * 4 + 1]; return s / 81 / 255; }
static void spot(V3 p, int* x, int* y) { const V3 v = p + g_eye * -1.0; const double w = dot(v, g_ahead); *x = int((dot(v, g_right) * kSx / w * 0.5 + 0.5) * W), *y = int((0.5 - dot(v, g_up) * kSy / w * 0.5) * H); }

int main(int argc, char** argv) {
    if (argc > 1) g_folder = argv[1];
    ComPtr<ID3D12Debug1> debug;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) debug->EnableDebugLayer(), debug->SetEnableGPUBasedValidation(!getenv("TEST_QUICK"));
    else printf("     no debug layer on this PC\n");
    ComPtr<IDXGIFactory6> factory;
    ComPtr<IDXGIAdapter> warp;
    need(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "factory"), need(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)), "warp");
    need(D3D12CreateDevice(warp.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev)), "device");
    ComPtr<ID3D12InfoQueue>& said = g_said;
    dev.As(&said);
    if (g_bound && said) {   // the first form of the program does not fit here and is refused: that is how the mod finds out
        D3D12_MESSAGE_ID no[] = {D3D12_MESSAGE_ID_CREATEGRAPHICSPIPELINESTATE_PS_ROOT_SIGNATURE_MISMATCH};
        D3D12_INFO_QUEUE_FILTER quiet{};
        quiet.DenyList.NumIDs = 1, quiet.DenyList.pIDList = no, said->AddStorageFilterEntries(&quiet);
    }
    if (said) said->ClearStoredMessages();
    company::tables(dev.Get());
    if (own_tables::g_shared) slots::g_onDisk = &own_tables::onDisk, slots::g_imitated = &own_tables::ours;
    company::enter(dev.Get(), "TEST_BEFORE");
    flakes::watchSwaps();
    host::adopt(dev.Get());
    check(host::seen(), "the device is known");
    const D3D12_COMMAND_QUEUE_DESC qd{};
    need(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)), "queue");
    run.make();
    build();
    g_listTable[10] = (void*)&gReset, g_listTable[12] = (void*)&gDraw, g_listTable[23] = (void*)&gBlend, g_listTable[36] = (void*)&onTable, g_listTable[50] = (void*)&onTargets, g_listTable[139] = (void*)&gReset;
    g_deviceTable[8] = (void*)&gCreateQueue, g_deviceTable[12] = (void*)&gCreateList, g_deviceTable[17] = (void*)&gCreateConstants, g_deviceTable[20] = (void*)&gCreateTarget, g_deviceTable[73] = (void*)&gCreateList, g_queueTable[32] = (void*)&gPresent;
    gameside::adopt(&g_device);
    void* made = nullptr;
    call<long (*)(void*, uint32_t, uint32_t, void*, void*, const void*, void**)>(g_device, 12)(&g_device, 0, 0, nullptr, nullptr, nullptr, &made);
    call<long (*)(void*, const void*, const void*, void**)>(g_device, 8)(&g_device, nullptr, nullptr, &made);
    call<void (*)(void*, void*, const void*, uint64_t)>(g_device, 20)(&g_device, sc.shown.Get(), nullptr, 77);
    const auto constant = [&](void* at, uint32_t size, void* to) { const uint64_t d[2] = {uint64_t(at), size}; call<void (*)(void*, const uint64_t*, uint64_t)>(g_device, 17)(&g_device, d, uint64_t(to)); };
    for (int i = 0; i < 20; ++i) constant(sc.block, 256, g_first);
    constant(sc.block, 480, g_second + 7 * 8), constant(sc.block + 1024, 144, g_second + 8 * 8);
    memcpy(g_oldBlock, sc.block, 480), reinterpret_cast<float*>(g_oldBlock + 192)[0] += 3.f;
    constant(g_oldBlock, 480, g_leftover + 7 * 8), constant(sc.block + 1024, 144, g_leftover + 8 * 8);
    check(gameside::understood(), "the layer's records read as expected");
    void* const pictures[1] = {sc.shown.Get()};
    struct { uint64_t token; uint32_t count; void* const* p; const void *a, *b; uint32_t c, rest[7]; } plane{0, 1, pictures, nullptr, nullptr, 0, {}};
    call<long (*)(void*, uint32_t, const void*, const void*)>(g_queue, 32)(&g_queue, 1, &plane, nullptr);

    std::string why;
    check(host::load(&why), why.empty() ? "loaded" : why.c_str());
    company::enter(dev.Get(), "TEST_AFTER");
    sc.own = pipeline(k_whole, sizeof k_whole, k_plain, sizeof k_plain, 4), sc.laid = pipeline(k_whole, sizeof k_whole, k_laid, sizeof k_laid, 1);

    // first pictures: the program is asked for, then it proves what it reads
    for (int i = 0; i < 40 && !host::drawn(); ++i) grounds(), frame(sc.own.Get(), true), host::work(), Sleep(30);
    check(host::drawn() > 0, "snow drawn after the proof");
    check(!host::refused(), "nothing refused");
    const auto rest = D3D12_RESOURCE_STATE_RENDER_TARGET;
    int x, y;
    std::vector<uint8_t> full;
    for (const float amount : {1.f, 0.5f, 0.25f}) {
        rows(amount, true), grounds(), frame(sc.own.Get(), true);
        const auto c = read(sc.gbuffer[0].Get(), 4, rest);
        const std::string name = "snow-" + std::to_string(int(amount * 100));
        picture(name, c, W, H);
        spot({110, 212, 10}, &x, &y);
        const double open = white(c, x, y);
        spot({116, 206, 10}, &x, &y);
        const double under = white(c, x, y);
        printf("     amount %.2f: open ground %.2f, under the roof %.2f\n", double(amount), open, under);
        check(under < 0.2, "bare under the roof");
        if (amount == 1.f) check(open > 0.4, "white in the open"), full = c;
        if (argc > 2) {   // the same street with the program this one was made from
            static const auto ps = bytes(argv[2]), vs = argc > 3 ? bytes(argv[3]) : std::vector<uint8_t>(k_whole, k_whole + sizeof k_whole);
            static const auto was = pipeline(vs.data(), vs.size(), ps.data(), ps.size(), 4);
            for (int t = 0; t < 4; ++t) {
                if (!t) grounds(), frame(was.Get(), false);
                const auto r = read(sc.gbuffer[t].Get(), 4, rest);
                if (!t) picture(name + "-reference", r, W, H);
                static std::vector<uint8_t> ours[4];
                if (!t) { grounds(), frame(sc.own.Get(), true); for (int k = 0; k < 4; ++k) ours[k] = read(sc.gbuffer[k].Get(), 4, rest); grounds(), frame(was.Get(), false); }
                int most;
                const double mean = apart(ours[t], r, &most);
                printf("     target %d beside the reference: mean %.3f of 255, most %d\n", t, mean, most);
                if (t < 3) check(mean < 2.5, "the same picture");
            }
        }
    }
    // The picture from above ends some way below the camera. Its far end is not a roof, its near end is one.
    for (const float end : {0.f, 1.f}) {
        const auto state = D3D12_RESOURCE_STATES(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        const std::vector<float> flat(kMapWide * kMapWide, end);
        const auto map = texture(DXGI_FORMAT_R32_FLOAT, kMapWide, kMapWide, D3D12_RESOURCE_FLAG_NONE, state);
        upload(map.Get(), 0, DXGI_FORMAT_R32_FLOAT, flat.data(), kMapWide, kMapWide, 4, state), view(3, map.Get(), DXGI_FORMAT_R32_FLOAT);
        rows(1, true), reinterpret_cast<float*>(sc.block + 1024 + 64)[6] = -0.4f;   // its far end lies 30 m above the street
        grounds(), frame(sc.own.Get(), true);
        const auto c = read(sc.gbuffer[0].Get(), 4, rest);
        spot({110, 212, 10}, &x, &y);
        const double open = white(c, x, y);
        printf("     picture from above at its %s end: %.2f\n", end ? "near" : "far", open);
        check(end ? open < 0.2 : open > 0.4, end ? "a roof at the near end" : "no roof at the far end");
        view(3, sc.roofs.Get(), DXGI_FORMAT_R32_FLOAT);
    }
    rows(1, true);
    // switched off: nothing of ours in the picture
    grounds(), frame(sc.own.Get(), false);
    { const auto c = read(sc.gbuffer[0].Get(), 4, rest); spot({110, 212, 10}, &x, &y); check(c[(size_t(y) * W + size_t(x)) * 4] > 200 && c[(size_t(y) * W + size_t(x)) * 4 + 1] < 40, "off: the game's own draw, untouched"); }

    // flakes
    rows(1, true), g_interface = true, g_testFalls = true, flakes::g_quiet = 20000;
    g_testFall.share = 1, g_testFall.metres[0] = 0.01f, g_testFall.metres[1] = 0.032f, g_testFall.speed[0] = 0.9f, g_testFall.speed[1] = 1.6f, g_testFall.wind[0] = 0.35f, g_testFall.wind[1] = -0.2f, g_testFall.roofs = true;
    memcpy(g_testFall.scale, sc.block + 1024 + 64, 12), memcpy(g_testFall.offset, sc.block + 1024 + 80, 12);
    std::vector<uint8_t> before, after;
    for (int i = 0; i < 6; ++i) {
        grounds(), frame(sc.own.Get(), true);
        run.begin(), barrier(sc.shown.Get(), rest, D3D12_RESOURCE_STATE_PRESENT), run.end();
        before = read(sc.shown.Get(), 4, D3D12_RESOURCE_STATE_PRESENT);
        check(flakes::paint(queue.Get(), sc.shown.Get(), DXGI_FORMAT_R8G8B8A8_UNORM, false), "flakes painted"), run.wait();
        after = read(sc.shown.Get(), 4, D3D12_RESOURCE_STATE_PRESENT);
        run.begin(), barrier(sc.shown.Get(), D3D12_RESOURCE_STATE_PRESENT, rest), run.end();
    }
    picture("flakes", after, W, H);
    size_t open = 0, under = 0;
    for (uint32_t j = 0; j < H; ++j) for (uint32_t i = 0; i < W; ++i) if (memcmp(&before[(size_t(j) * W + i) * 4], &after[(size_t(j) * W + i) * 4], 3)) ++(i < W / 4 && j < H / 4 ? under : open);
    printf("     %zu pixels with flakes, %zu of them under the interface; %s\n", open, under, flakes::report().c_str());
    check(open > 2000, "flakes in the picture"), check(under == 0, "none over the interface");

    // a real swap chain, hidden: Present leads to us and gives its queue
    const HWND w = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 640, 360, nullptr, nullptr, nullptr, nullptr);
    DXGI_SWAP_CHAIN_DESC1 d{};
    d.Width = 640, d.Height = 360, d.Format = DXGI_FORMAT_R10G10B10A2_UNORM, d.SampleDesc.Count = 1, d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT, d.BufferCount = 3, d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> s1;
    need(factory->CreateSwapChainForHwnd(queue.Get(), w, &d, nullptr, nullptr, &s1), "swap chain");
    for (int i = 0; i < 12; ++i) { grounds(), frame(sc.own.Get(), true); for (int k = 0; k < 2; ++k) need(s1->Present(0, 0), "present"); if (i == 6) run.wait(), need(s1->ResizeBuffers(0, 800, 450, DXGI_FORMAT_UNKNOWN, 0), "another size"); }
    run.wait();
    {   // the interface as a picture of its own, laid over the finished one by the layer
        const char* const code = "Texture2D p : register(t0); float4 vs(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); } float4 ps(float4 a : SV_Position) : SV_Target { return a.x < 200 ? float4(0.2, 0.3, 0.4, 1) : 0; }";
        ComPtr<ID3DBlob> v, q, r;
        need(D3DCompile(code, strlen(code), nullptr, nullptr, nullptr, "vs", "vs_5_0", 0, 0, &v, nullptr), "vs"), need(D3DCompile(code, strlen(code), nullptr, nullptr, nullptr, "ps", "ps_5_0", 0, 0, &q, nullptr), "ps");
        D3D12_ROOT_SIGNATURE_DESC rd{};
        ComPtr<ID3D12RootSignature> root;
        ComPtr<ID3D12PipelineState> lay;
        need(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &r, nullptr), "root"), need(dev->CreateRootSignature(0, r->GetBufferPointer(), r->GetBufferSize(), IID_PPV_ARGS(&root)), "root");
        D3D12_GRAPHICS_PIPELINE_STATE_DESC g{};
        g.pRootSignature = root.Get(), g.VS = {v->GetBufferPointer(), v->GetBufferSize()}, g.PS = {q->GetBufferPointer(), q->GetBufferSize()}, g.SampleMask = ~0u, g.NumRenderTargets = 1, g.RTVFormats[0] = DXGI_FORMAT_R10G10B10A2_UNORM, g.SampleDesc.Count = 1;
        g.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID, g.RasterizerState.CullMode = D3D12_CULL_MODE_NONE, g.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        g.BlendState.RenderTarget[0] = {TRUE, FALSE, D3D12_BLEND_ONE, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD, D3D12_BLEND_ONE, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP, 15};
        need(dev->CreateGraphicsPipelineState(&g, IID_PPV_ARGS(&lay)), "overlay pipeline");
        struct Handed { uint64_t token; uint32_t count; void* const* p; const void *a, *b; uint32_t c, rest[7]; } two[2] = {{0, 1, pictures, nullptr, nullptr, 0, {}}, {0, 1, pictures, nullptr, nullptr, 0, {}}};
        call<long (*)(void*, uint32_t, const void*, const void*)>(g_queue, 32)(&g_queue, 2, two, nullptr);
        ComPtr<ID3D12DescriptorHeap> heap;
        D3D12_DESCRIPTOR_HEAP_DESC h{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        need(dev->CreateDescriptorHeap(&h, IID_PPV_ARGS(&heap)), "heap");
        ComPtr<IDXGISwapChain3> s3;
        need(s1.As(&s3), "swap chain 3");
        for (int i = 0; i < 4; ++i) {
            grounds(), frame(sc.own.Get(), true);
            ComPtr<ID3D12Resource> back;
            need(s3->GetBuffer(s3->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&back)), "back buffer");
            const auto at = heap->GetCPUDescriptorHandleForHeapStart();
            dev->CreateRenderTargetView(back.Get(), nullptr, at);
            run.begin(), barrier(back.Get(), D3D12_RESOURCE_STATE_PRESENT, rest);
            const float grey[4] = {0.5f, 0.5f, 0.5f, 1};
            const D3D12_VIEWPORT vp{0, 0, 800, 450, 0, 1};
            const D3D12_RECT cut{0, 0, 800, 450};
            run.l->SetGraphicsRootSignature(root.Get()), run.l->SetPipelineState(lay.Get()), run.l->OMSetRenderTargets(1, &at, FALSE, nullptr), run.l->ClearRenderTargetView(at, grey, 0, nullptr);
            run.l->RSSetViewports(1, &vp), run.l->RSSetScissorRects(1, &cut), run.l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST), run.l->DrawInstanced(3, 1, 0, 0);
            barrier(back.Get(), rest, D3D12_RESOURCE_STATE_PRESENT), run.end();
            if (i == 3) {
                before = read(back.Get(), 4, D3D12_RESOURCE_STATE_PRESENT), check(flakes::paint(queue.Get(), back.Get(), DXGI_FORMAT_R10G10B10A2_UNORM, false), "flakes painted"), run.wait(), after = read(back.Get(), 4, D3D12_RESOURCE_STATE_PRESENT);
                size_t in = 0, beside = 0;
                for (uint32_t y = 0; y < 450; ++y) for (uint32_t x = 0; x < 800; ++x) if (memcmp(&before[(size_t(y) * 800 + x) * 4], &after[(size_t(y) * 800 + x) * 4], 4)) ++(x < 199 ? in : beside);
                printf("     interface as its own picture: %zu pixels with flakes beside it, %zu over it\n", beside, in), check(beside > 1000 && !in, "none over the interface's own picture");
            }
            need(s1->Present(0, 0), "present");
        }
        run.wait();
    }
    const std::string report = flakes::report();
    printf("     %s\n", report.c_str());
    check(!flakes::refused() && report.find("no queue 0") != std::string::npos, "the way to the screen is known");
    s1.Reset(), DestroyWindow(w);

    UINT64 messages = 0;
    if (said) {
        messages = said->GetNumStoredMessages();
        for (UINT64 i = 0; i < messages && i < 20; ++i) { SIZE_T n = 0; said->GetMessage(i, nullptr, &n); std::vector<uint8_t> b(n); said->GetMessage(i, reinterpret_cast<D3D12_MESSAGE*>(b.data()), &n); printf("     %s\n", reinterpret_cast<D3D12_MESSAGE*>(b.data())->pDescription); }
    }
    check(messages == 0, "no message of the debug layer");
    check(company::good(), "no circle, no other table's function, the others are served");
    check(SUCCEEDED(dev->GetDeviceRemovedReason()), "the device is well");
    printf("     %s\n     %s\n%s\n", host::report().c_str(), gameside::report().c_str(), g_bad ? "FAILED" : "ALL GOOD");
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), UINT(g_bad != 0));
}
