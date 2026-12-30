// page_texture_test: page_texture.h on a real Direct3D 12 device, no game. Lists are recorded, submitted and reset as
// the game's are; the texture is cleared to red as the game would draw it, and read back.
//   page_texture_test [nodebug]   nodebug: without the debug layer, whose lists have other method tables
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d12.h>

#include <cmath>
#include <cstdio>
#include <vector>

#include "page_texture.h"

extern "C" const int kSdkSlotExecute, kSdkSlotReset, kSdkSlotLegacy, kSdkSlotBarrier;

namespace nuisurf {
void note(const std::string& line) { std::printf("note: %s\n", line.c_str()); }
}  // namespace nuisurf

namespace {
int g_bad = 0;
void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_bad;
}
void need(HRESULT hr, const char* what) {
    if (SUCCEEDED(hr)) return;
    std::printf("FAIL %s: 0x%08lX\n", what, static_cast<unsigned long>(hr));
    std::exit(2);
}

constexpr uint32_t kPageW = 320, kPageH = 200, kTexW = 90, kTexH = 160;

struct Gpu {
    ID3D12Device* dev = nullptr;
    ID3D12Device10* dev10 = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    ID3D12CommandAllocator* alloc = nullptr;
    ID3D12GraphicsCommandList7* list = nullptr;
    ID3D12Fence* fence = nullptr;
    ID3D12DescriptorHeap* rtvs = nullptr;
    UINT64 value = 0;

    explicit Gpu(bool debug) {
        ID3D12Debug* d = nullptr;
        if (debug && SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&d)))) d->EnableDebugLayer();
        std::printf("debug layer: %s\n", d ? "on" : "off");
        need(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)), "device");
        dev->QueryInterface(IID_PPV_ARGS(&dev10));
        D3D12_COMMAND_QUEUE_DESC qd{};
        need(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)), "queue");
        need(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc)), "allocator");
        need(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr, IID_PPV_ARGS(&list)), "list");
        list->Close();
        need(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "fence");
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        need(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtvs)), "heap");
    }
    void run() {
        need(list->Close(), "close");
        ID3D12CommandList* lists[] = {list};
        queue->ExecuteCommandLists(1, lists);
        need(queue->Signal(fence, ++value), "signal");
        while (fence->GetCompletedValue() < value) Sleep(0);
    }
    UINT64 errors() {
        ID3D12InfoQueue* q = nullptr;
        if (FAILED(dev->QueryInterface(IID_PPV_ARGS(&q)))) return 0;
        UINT64 bad = 0;
        for (UINT64 i = 0; i < q->GetNumStoredMessages(); ++i) {
            SIZE_T n = 0;
            q->GetMessage(i, nullptr, &n);
            std::vector<char> b(n);
            auto* m = reinterpret_cast<D3D12_MESSAGE*>(b.data());
            q->GetMessage(i, m, &n);
            if (m->Severity > D3D12_MESSAGE_SEVERITY_ERROR) continue;
            ++bad;
            std::printf("  D3D12: %s\n", m->pDescription);
        }
        q->ClearStoredMessages();
        q->Release();
        return bad;
    }
};

// A texture the game renders to and then reads.
struct Screen {
    Gpu& g;
    bool enhanced;
    ID3D12Resource *tex = nullptr, *back = nullptr;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT foot{};

    Screen(Gpu& gpu, DXGI_FORMAT f, bool enh, uint32_t w = kTexW, uint32_t h = kTexH) : g(gpu), enhanced(enh) {
        D3D12_HEAP_PROPERTIES def{}, rb{};
        def.Type = D3D12_HEAP_TYPE_DEFAULT;
        rb.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = w;
        d.Height = h;
        d.DepthOrArraySize = 1;
        d.MipLevels = 1;
        d.Format = f;
        d.SampleDesc.Count = 1;
        d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        if (enhanced) {
            D3D12_RESOURCE_DESC1 d1{};
            std::memcpy(&d1, &d, sizeof d);
            need(g.dev10->CreateCommittedResource3(&def, D3D12_HEAP_FLAG_NONE, &d1, D3D12_BARRIER_LAYOUT_RENDER_TARGET, nullptr, nullptr, 0, nullptr, IID_PPV_ARGS(&tex)), "texture");
        } else {
            need(g.dev->CreateCommittedResource(&def, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&tex)), "texture");
        }
        UINT64 total = 0;
        g.dev->GetCopyableFootprints(&d, 0, 1, 0, &foot, nullptr, nullptr, &total);
        D3D12_RESOURCE_DESC b{};
        b.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        b.Width = total;
        b.Height = 1;
        b.DepthOrArraySize = 1;
        b.MipLevels = 1;
        b.SampleDesc.Count = 1;
        b.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        need(g.dev->CreateCommittedResource(&rb, D3D12_HEAP_FLAG_NONE, &b, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&back)), "readback");
    }
    void turn(bool toRead) {
        if (enhanced) {
            D3D12_TEXTURE_BARRIER b{};
            b.SyncBefore = D3D12_BARRIER_SYNC_RENDER_TARGET;
            b.AccessBefore = D3D12_BARRIER_ACCESS_RENDER_TARGET;
            b.LayoutBefore = D3D12_BARRIER_LAYOUT_RENDER_TARGET;
            b.SyncAfter = D3D12_BARRIER_SYNC_COPY;
            b.AccessAfter = D3D12_BARRIER_ACCESS_COPY_SOURCE;
            b.LayoutAfter = D3D12_BARRIER_LAYOUT_GENERIC_READ;
            b.pResource = tex;
            b.Subresources.IndexOrFirstMipLevel = 0xFFFFFFFFu;
            if (!toRead) {
                std::swap(b.SyncBefore, b.SyncAfter);
                std::swap(b.AccessBefore, b.AccessAfter);
                std::swap(b.LayoutBefore, b.LayoutAfter);
            }
            D3D12_BARRIER_GROUP one{};
            one.Type = D3D12_BARRIER_TYPE_TEXTURE;
            one.NumBarriers = 1;
            one.pTextureBarriers = &b;
            g.list->Barrier(1, &one);
        } else {
            D3D12_RESOURCE_BARRIER b{};
            b.Transition = {tex, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, toRead ? D3D12_RESOURCE_STATE_RENDER_TARGET : D3D12_RESOURCE_STATE_COPY_SOURCE,
                            toRead ? D3D12_RESOURCE_STATE_COPY_SOURCE : D3D12_RESOURCE_STATE_RENDER_TARGET};
            g.list->ResourceBarrier(1, &b);
        }
    }
    bool reading = false;
    // One frame of the game: it renders the texture, or (render false, after a frame that rendered and stayed to
    // read) only reads it, as a phone's screen. The pixel read is its raw 32 bits.
    uint32_t frame(uint32_t x, uint32_t y, bool render = true, bool stay = false) {
        need(g.alloc->Reset(), "allocator reset");
        need(g.list->Reset(g.alloc, nullptr), "list reset");
        if (render) {
            const auto rtv = g.rtvs->GetCPUDescriptorHandleForHeapStart();
            g.dev->CreateRenderTargetView(tex, nullptr, rtv);
            const float red[4] = {1, 0, 0, 1};
            if (reading) turn(false);
            g.list->ClearRenderTargetView(rtv, red, 0, nullptr);
            turn(true);
        }
        D3D12_TEXTURE_COPY_LOCATION s{}, d{};
        s.pResource = tex;
        d.pResource = back;
        d.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        d.PlacedFootprint = foot;
        g.list->CopyTextureRegion(&d, 0, 0, 0, &s, nullptr);
        reading = stay || !render;
        if (!reading) turn(false);
        g.run();
        uint8_t* m = nullptr;
        need(back->Map(0, nullptr, reinterpret_cast<void**>(&m)), "map");
        uint32_t v;
        std::memcpy(&v, m + y * foot.Footprint.RowPitch + static_cast<size_t>(x) * 4, 4);
        back->Unmap(0, nullptr);
        return v;
    }
    void close() {
        tex->Release();
        back->Release();
    }
};

void pure() {
    using nuisurf::Rect;
    pagetex::Ask a{0.25f, 0.1f, 0.5f, 0.8f, kTexW, kTexH};
    const Rect r = pagetex::pixels(a, kPageW, kPageH);
    expect(r.left == 80 && r.top == 20 && r.right == 240 && r.bottom == 180, "the rectangle in pixels");
    expect(pagetex::valid(a), "a good rectangle");
    a.w = 0.9f;
    expect(!pagetex::valid(a), "one past the page's edge is refused");
    a.w = 0.5f;
    a.tw = 5000;
    expect(!pagetex::valid(a), "a texture too large is refused");
    a.tw = kTexW;
    a.x = NAN;
    expect(!pagetex::valid(a), "a number that is none is refused");

    std::vector<uint32_t> page(100, 0xFFFFFFFFu);  // 10 x 10
    pagetex::punch(reinterpret_cast<uint8_t*>(page.data()), 40, Rect{0, 0, 10, 10}, Rect{2, 3, 5, 12});
    int cleared = 0;
    for (uint32_t v : page) cleared += v == 0;
    expect(cleared == 3 * 7 && page[3 * 10 + 2] == 0 && page[3 * 10 + 5] != 0 && page[2 * 10 + 2] != 0, "the hole is cut inside the picture only");

    std::vector<uint32_t> src(16 * 16, 0x80402010u), out(8 * 24, 0);
    pagetex::scale(reinterpret_cast<uint8_t*>(src.data()), 64, Rect{0, 0, 16, 16}, out.data(), 8, 24);
    bool flat = true;
    for (uint32_t v : out) flat = flat && v == 0xFF402010u;
    expect(flat, "one colour scaled stays that colour, opaque");
}

void gpu(Gpu& g, DXGI_FORMAT f, bool enhanced) {
    char what[160];
    const auto say = [&](const char* s) {
        std::snprintf(what, sizeof what, "%s (format %d, %s)", s, static_cast<int>(f), enhanced ? "Barrier" : "ResourceBarrier");
        return what;
    };
    const bool bgra = f == DXGI_FORMAT_B8G8R8A8_UNORM;
    const uint32_t red = bgra ? 0xFFFF0000u : 0xFF0000FFu;
    // The test's formats are UNORM, which get linear values (page_texture.cpp: toLinear).
    const auto lin = [](uint32_t c) {
        const double v = c / 255.0;
        return static_cast<uint32_t>(std::lround((v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4)) * 255.0));
    };
    const auto raw = [&](uint32_t argb) {
        argb = (argb & 0xFF000000u) | lin((argb >> 16) & 0xFF) << 16 | lin((argb >> 8) & 0xFF) << 8 | lin(argb & 0xFF);
        return bgra ? argb : (argb & 0xFF00FF00u) | ((argb & 0xFF) << 16) | ((argb >> 16) & 0xFF);
    };
    Screen s(g, f, enhanced);
    expect(s.frame(45, 80) == red, say("the game's own picture without a page"));

    std::vector<uint32_t> page(static_cast<size_t>(kPageW) * kPageH, 0xFF112233u);
    const pagetex::Ask a{0.0f, 0.0f, kTexW / static_cast<float>(kPageW), kTexH / static_cast<float>(kPageH), kTexW, kTexH};
    const nuisurf::Rect all{0, 0, kPageW, kPageH};
    const auto give = [&](const nuisurf::Rect& dirty) { pagetex::picture(reinterpret_cast<const uint8_t*>(page.data()), kPageW, kPageH, dirty); };
    std::string why;
    const uint32_t e = pagetex::epoch();
    expect(pagetex::set(a, why), say("set"));
    expect(pagetex::epoch() != e, say("a new epoch"));
    expect(s.frame(45, 80) == red, say("no picture yet: the game's stays"));  // also teaches the class of the list
    page[80 * kPageW + 45] = 0xFF445566u;
    give(all);
    expect(s.frame(45, 80) == raw(0xFF445566u) && s.frame(3, 2) == raw(0xFF112233u), say("the page is in the texture, pixel for pixel"));
    page[80 * kPageW + 45] = 0xFF778899u;
    give(nuisurf::Rect{200, 170, 210, 180});
    expect(s.frame(45, 80) == raw(0xFF445566u), say("a change elsewhere on the page copies nothing new"));
    for (uint32_t i = 0; i < 20; ++i) {  // more pictures than buffers
        page[80 * kPageW + 45] = 0xFF000000u | (i * 7 + 1);
        give(nuisurf::Rect{40, 70, 50, 90});
        if (s.frame(45, 80) != raw(0xFF000000u | (i * 7 + 1))) {
            expect(false, say("every new picture arrives"));
            break;
        }
    }
    // Rendered once, then only read: each new picture still gets into it.
    page[80 * kPageW + 45] = 0xFF00AA00u;
    give(nuisurf::Rect{40, 70, 50, 90});
    expect(s.frame(45, 80, true, true) == raw(0xFF00AA00u), say("rendered once more, and left to be read"));
    for (uint32_t i = 0; i < 9; ++i) {
        Sleep(60);  // a texture only read gets at most 30 pictures a second (page_texture.cpp: g_gapMs; the tick clock steps 16 ms)
        page[80 * kPageW + 45] = 0xFF000000u | (i * 11 + 3) << 8;
        give(nuisurf::Rect{40, 70, 50, 90});
        if (s.frame(45, 80, false) != raw(0xFF000000u | (i * 11 + 3) << 8)) {
            expect(false, say("a texture only read gets every new picture"));
            break;
        }
    }
    expect(s.frame(45, 80, false) == raw(0xFF000000u | (8 * 11 + 3) << 8), say("and nothing more without a new picture"));
    // Paused while another page is in front: nothing left out of the pages, no new picture; resumed: the same texture.
    nuisurf::Rect cut;
    pagetex::pause(true);
    expect(!pagetex::hole(kPageW, kPageH, cut), say("paused: nothing left out of the pages"));
    Sleep(60);
    page[80 * kPageW + 45] = 0xFF0000AAu;
    give(nuisurf::Rect{40, 70, 50, 90});
    expect(s.frame(45, 80, false) == raw(0xFF000000u | (8 * 11 + 3) << 8), say("paused: no new picture"));
    pagetex::pause(false);
    expect(pagetex::hole(kPageW, kPageH, cut), say("resumed: left out again"));
    Sleep(60);
    give(all);
    expect(s.frame(45, 80, false) == raw(0xFF0000AAu), say("resumed: the new picture, in the texture it knew"));
    s.frame(45, 80);  // rendered again: back to the render target state for what follows
    Screen other(g, f, enhanced, kTexW, kTexH + 2);
    expect(other.frame(45, 80) == red, say("a texture of another size is left alone"));
    // A second slot, with textures of that other size: each texture gets its own rectangle of the page.
    const pagetex::Ask b{200.0f / kPageW, 0.0f, kTexW / static_cast<float>(kPageW), (kTexH + 2) / static_cast<float>(kPageH), kTexW, kTexH + 2};
    expect(pagetex::set(1, b, why), say("a second slot"));
    std::string taken;
    expect(!pagetex::set(2, b, taken), say("a size another slot has is refused"));
    nuisurf::Rect cut2[pagetex::kSlots];
    expect(pagetex::holes(kPageW, kPageH, cut2) == 2, say("two rectangles left out of the pages"));
    page[80 * kPageW + 45] = 0xFF2468ACu;
    page[80 * kPageW + 200 + 45] = 0xFF13579Bu;
    give(all);
    expect(other.frame(45, 80) == raw(0xFF13579Bu), say("the second slot's textures get the second rectangle"));
    expect(s.frame(45, 80) == raw(0xFF2468ACu), say("and the first slot's keep the first"));
    pagetex::clear(1);
    expect(pagetex::holes(kPageW, kPageH, cut2) == 1 && other.frame(45, 80) == red, say("the second slot cleared, the first goes on"));
    // A DUI's slot: a picture of its own, and nothing left out of the pages for it.
    const uint32_t before = pagetex::epoch();
    std::vector<uint32_t> dui(static_cast<size_t>(kTexW + 2) * (kTexH + 4), 0xFF99AA33u);
    dui[81 * (kTexW + 2) + 46] = 0xFF405060u;
    const float dw = static_cast<float>(kTexW + 2), dh = static_cast<float>(kTexH + 4);
    const pagetex::Ask c{1 / dw, 1 / dh, kTexW / dw, (kTexH + 2) / dh, kTexW, kTexH + 2};
    const auto show = [&] { pagetex::feed(pagetex::kSlots, reinterpret_cast<const uint8_t*>(dui.data()), kTexW + 2, kTexH + 4); };
    show();  // off: nothing
    expect(pagetex::set(pagetex::kSlots, c, why) && other.frame(45, 80) == red, say("a DUI's slot, no picture yet"));
    show();
    expect(other.frame(45, 80) == raw(0xFF405060u) && other.frame(3, 2) == raw(0xFF99AA33u), say("a DUI in its textures, pixel for pixel"));
    expect(pagetex::holes(kPageW, kPageH, cut2) == 1 && pagetex::epoch() == before, say("and the pages over the screen are as they were"));
    pagetex::clear();
    expect(s.frame(45, 80) == red, say("cleared: the game's picture again"));
    expect(other.frame(45, 80) == raw(0xFF405060u), say("clearing the pages' slots leaves the DUI"));
    pagetex::clear(pagetex::kSlots);
    expect(other.frame(45, 80) == red, say("the DUI cleared"));
    expect(g.dev->GetDeviceRemovedReason() == S_OK && g.errors() == 0, say("no Direct3D error"));
    other.close();
    s.close();
}
}  // namespace

int main(int argc, char**) {
    pure();
    expect(kSdkSlotExecute == 10 && kSdkSlotReset == 10 && kSdkSlotLegacy == 26 && kSdkSlotBarrier == 80, "the methods' slots are the SDK's");
    Gpu g(argc < 2);
    for (DXGI_FORMAT f : {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM}) {
        gpu(g, f, false);
        if (g.dev10) gpu(g, f, true);
    }
    // Unloaded while the game goes on: every method is the real one again.
    void** queue = *reinterpret_cast<void***>(g.queue);
    void** list = *reinterpret_cast<void***>(g.list);
    HMODULE self = GetModuleHandleW(nullptr);
    const auto inside = [&](void* p) {
        HMODULE m = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(p), &m);
        return m == self;
    };
    expect(inside(queue[kSdkSlotExecute]) && inside(list[kSdkSlotReset]), "hooked while it runs");
    pagetex::stop();
    expect(!inside(queue[kSdkSlotExecute]) && !inside(list[kSdkSlotReset]) && !inside(list[kSdkSlotLegacy]) && !inside(list[kSdkSlotBarrier]), "nothing of ours left after stop()");
    Screen s(g, DXGI_FORMAT_R8G8B8A8_UNORM, false);
    expect(s.frame(1, 1) == 0xFF0000FFu, "and the lists still work");
    s.close();
    std::printf(g_bad ? "%d FAILED\n" : "all passed\n", g_bad);
    return g_bad ? 1 : 0;
}
