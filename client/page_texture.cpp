// page_texture.cpp: the running part of page_texture.h (which says what it does and how).
//
// Threads: set() and clear() on the script thread; picture(), hole() and epoch() on the thread that draws the pages;
// the hooks on whatever threads the game records and submits on. What happens on those is bounded: a description
// read per texture barrier, and for a texture of ours one copy recorded, after at most one memory copy of the
// page's rectangle when it changed. A recording thread never waits for a picture being written: it takes the last.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <d3d12.h>
#include <tmmintrin.h>

#include "page_texture.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <utility>
#include <vector>
#include <cstring>

namespace pagetex {

void scale(const uint8_t* page, size_t stride, const nuisurf::Rect& src, uint32_t* out, uint32_t tw, uint32_t th) {
    const uint32_t sw = static_cast<uint32_t>(src.right - src.left), sh = static_cast<uint32_t>(src.bottom - src.top);
    const auto row = [&](uint32_t y) { return reinterpret_cast<const uint32_t*>(page + (static_cast<size_t>(src.top) + y) * stride) + src.left; };
    if (sw == tw && sh == th) {
        for (uint32_t y = 0; y < th; ++y) {
            const uint32_t* s = row(y);
            uint32_t* d = out + static_cast<size_t>(y) * tw;
            for (uint32_t x = 0; x < tw; ++x) d[x] = s[x] | 0xFF000000u;
        }
        return;
    }
    // 8 bits of fraction are enough for a picture scaled by a little.
    const auto pos = [](uint32_t i, uint32_t n, uint32_t from) {
        const int64_t v = ((static_cast<int64_t>(i) * 2 + 1) * from * 256 / (2 * static_cast<int64_t>(n))) - 128;
        return static_cast<uint32_t>(std::clamp<int64_t>(v, 0, (static_cast<int64_t>(from) - 1) * 256));
    };
    for (uint32_t y = 0; y < th; ++y) {
        const uint32_t fy = pos(y, th, sh), y0 = fy >> 8, wy = fy & 255;
        const uint32_t *a = row(y0), *b = row((std::min)(y0 + 1, sh - 1));
        uint32_t* d = out + static_cast<size_t>(y) * tw;
        for (uint32_t x = 0; x < tw; ++x) {
            const uint32_t fx = pos(x, tw, sw), x0 = fx >> 8, wx = fx & 255, x1 = (std::min)(x0 + 1, sw - 1);
            uint32_t v = 0xFF000000u;
            for (int c = 0; c < 24; c += 8) {
                const uint32_t t = ((a[x0] >> c) & 255) * (256 - wx) + ((a[x1] >> c) & 255) * wx;
                const uint32_t u = ((b[x0] >> c) & 255) * (256 - wx) + ((b[x1] >> c) & 255) * wx;
                v |= ((t * (256 - wy) + u * wy) >> 16) << c;
            }
            d[x] = v;
        }
    }
}

namespace {

// ---- the picture ------------------------------------------------------------------------------------------------
std::atomic<uint32_t> g_epoch{0};
// What happened, for GetVimpPageTextureInfo: pictures taken, copies at a barrier and at a list's start, and why not.
std::atomic<uint32_t> g_pictures{0}, g_inList{0}, g_startCopies{0}, g_noTexture{0}, g_noBarrier{0}, g_noUpload{0};
std::atomic<uint32_t> g_follows{0};  // later barriers of the kept textures
std::atomic<uint64_t> g_refreshUs{0}, g_refreshMaxUs{0};
// The last sizes of textures seen leaving the render target state that no slot asked for (info(), to find a screen).
constexpr int kSeen = 16;
std::atomic<uint32_t> g_seen[kSeen];
std::atomic<uint32_t> g_seenAt{0};
void sawSize(uint32_t w, uint32_t h) {
    const uint32_t v = (w << 16) | (h & 0xFFFF);
    for (auto& s : g_seen)
        if (s.load(std::memory_order_relaxed) == v) return;
    g_seen[g_seenAt.fetch_add(1, std::memory_order_relaxed) % kSeen].store(v, std::memory_order_relaxed);
}

// ---- the upload buffers -----------------------------------------------------------------------------------------
// A new picture goes to the next buffer. The GPU is a few frames behind at most, so a buffer is written again only
// long after its last use; they are kept for the session (freeing what the GPU may read is worse than 20 MB).
constexpr int kBuffers = 6;
struct Uploads {
    ID3D12Device* device = nullptr;  // compared only
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    uint32_t w = 0, h = 0;
    ID3D12Resource* buffer[kBuffers] = {};
    uint8_t* mapped[kBuffers] = {};
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT foot{};
    int now = -1;
    uint32_t version = 0;
};

// ---- a texture the game no longer renders -----------------------------------------------------------------------
// The game renders a script's texture only in the frames that draw into it; a phone's screen it then only reads. So
// the last texture of a slot seen leaving the render target state is kept, with the state or layout it was left in,
// and a new picture is copied into it at the start of a command list of the game's.
struct Known {
    ID3D12Resource* tex = nullptr;  // a reference of ours
    bool enhanced = false;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    D3D12_BARRIER_LAYOUT layout = D3D12_BARRIER_LAYOUT_COMMON;
    D3D12_BARRIER_ACCESS access = D3D12_BARRIER_ACCESS_COMMON;
    uint32_t version = 0;  // of the picture in it
};

// ---- the slots --------------------------------------------------------------------------------------------------
// One rectangle of the pages and the textures of its size: a phone, an ATM, each television near the player. Locks:
// none is held while a method of the game's lists or device runs (VODKA may wait inside one for the game's script
// thread, which takes askLock, pixLock and knownLock in set() and clear()): knownLock guards `known` for a few
// instructions, upLock the upload buffers, and the script thread never takes upLock.
struct Slot {
    std::atomic<bool> on{false};
    std::atomic<bool> paused{false};  // pause(): no hole, no new picture
    std::atomic<uint32_t> copies{0};
    SRWLOCK askLock = SRWLOCK_INIT;
    Ask ask;
    SRWLOCK pixLock = SRWLOCK_INIT;  // the three below, and version's writes
    std::vector<uint32_t> pix;       // the rectangle at the texture's size, BGRA opaque
    uint32_t pixW = 0, pixH = 0, lastVersion = 0;
    std::atomic<uint32_t> version{0};  // of pix; 0: no picture yet
    SRWLOCK upLock = SRWLOCK_INIT;
    Uploads up;
    SRWLOCK knownLock = SRWLOCK_INIT;
    Known known;
    std::atomic<ID3D12Resource*> knownTex{nullptr};
    std::atomic<uint64_t> lastRefresh{0};
    std::atomic<uint64_t> gapMs{33};  // copies a second into a texture the game only reads (SetVimpPageTexture's 7th)
};
Slot g_slots[kAllSlots];
std::atomic<int> g_onCount{0};  // slots on: at 0 the hooks only call the game's methods
bool anyOn() { return g_onCount.load(std::memory_order_acquire) > 0; }
Slot* slotAt(int i) { return i >= 0 && i < kAllSlots ? &g_slots[i] : nullptr; }

Ask askOf(Slot& sl) {
    AcquireSRWLockShared(&sl.askLock);
    const Ask a = sl.ask;
    ReleaseSRWLockShared(&sl.askLock);
    return a;
}

enum class Order { None, Bgra, Rgba };
Order orderOf(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return Order::Bgra;
        case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return Order::Rgba;
        default: return Order::None;
    }
}

void copyRow(uint8_t* dst, const uint32_t* src, uint32_t n, Order o) {
    if (o == Order::Bgra) {
        std::memcpy(dst, src, static_cast<size_t>(n) * 4);
        return;
    }
    const __m128i swap = _mm_setr_epi8(2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15);
    uint32_t x = 0;
    for (; x + 4 <= n; x += 4)
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dst + static_cast<size_t>(x) * 4),
                         _mm_shuffle_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(src + x)), swap));
    for (; x < n; ++x) {
        const uint32_t v = (src[x] & 0xFF00FF00u) | ((src[x] & 0xFFu) << 16) | ((src[x] >> 16) & 0xFFu);
        std::memcpy(dst + static_cast<size_t>(x) * 4, &v, 4);
    }
}

// The game keeps a script's render target in linear light, in a format with no sRGB in its name: the page's colours
// (sRGB) are turned into linear values for it, or the screen comes out washed out (seen in GTA VI, 20.12.2026).
bool linearOf(DXGI_FORMAT f) { return f == DXGI_FORMAT_R8G8B8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_UNORM; }
void toLinear(uint8_t* row, uint32_t n) {
    static const auto table = [] {
        std::array<uint8_t, 256> t{};
        for (int i = 0; i < 256; ++i) {
            const double c = i / 255.0, l = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
            t[i] = static_cast<uint8_t>(std::lround(l * 255.0));
        }
        return t;
    }();
    for (uint32_t x = 0; x < n; ++x, row += 4) {
        row[0] = table[row[0]];
        row[1] = table[row[1]];
        row[2] = table[row[2]];
    }
}

// Makes u.buffer[i], mapped. False: no memory for it.
bool makeBuffer(Uploads& u, int i, ID3D12Device* dev, const D3D12_RESOURCE_DESC& d) {
    UINT64 total = 0;
    dev->GetCopyableFootprints(&d, 0, 1, 0, &u.foot, nullptr, nullptr, &total);
    D3D12_HEAP_PROPERTIES up{};
    up.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC bd{};
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = total;
    bd.Height = 1;
    bd.DepthOrArraySize = 1;
    bd.MipLevels = 1;
    bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource* b = nullptr;
    if (FAILED(dev->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&b)))) return false;
    const D3D12_RANGE none{0, 0};
    void* p = nullptr;
    if (FAILED(b->Map(0, &none, &p))) {
        b->Release();
        return false;
    }
    u.buffer[i] = b;
    u.mapped[i] = static_cast<uint8_t*>(p);
    return true;
}

// The buffer with the newest picture of `sl` for `tex`, or null. Under sl.upLock.
ID3D12Resource* uploadFor(Slot& sl, ID3D12Resource* tex, const D3D12_RESOURCE_DESC& d) {
    const Order o = orderOf(d.Format);
    const uint32_t version = sl.version.load(std::memory_order_acquire);
    if (o == Order::None || !version) return nullptr;
    Uploads& u = sl.up;
    const uint32_t w = static_cast<uint32_t>(d.Width), h = d.Height;
    if (u.version == version && u.now >= 0 && u.w == w && u.h == h && u.format == d.Format) return u.buffer[u.now];
    ID3D12Device* dev = nullptr;
    if (FAILED(tex->GetDevice(IID_PPV_ARGS(&dev))) || !dev) return nullptr;
    if (u.device != dev || u.w != w || u.h != h || u.format != d.Format) {
        u = Uploads{};  // what the GPU may still read stays allocated
        u.device = dev;
        u.w = w;
        u.h = h;
        u.format = d.Format;
    }
    const int next = (u.now + 1) % kBuffers;
    const bool have = u.buffer[next] || makeBuffer(u, next, dev, d);
    dev->Release();
    ID3D12Resource* last = u.now >= 0 ? u.buffer[u.now] : nullptr;
    if (!have || !TryAcquireSRWLockShared(&sl.pixLock)) return last;
    const bool fits = sl.pixW == w && sl.pixH == h;
    const uint32_t taken = sl.version.load(std::memory_order_relaxed);
    if (fits && taken) {
        // An upload buffer is write-combined memory: reading it back is very slow (half a second for a phone's
        // screen). Each row is made in ordinary memory and only written there.
        thread_local std::vector<uint8_t> line;
        line.resize(static_cast<size_t>(w) * 4);
        const bool linear = linearOf(d.Format);
        for (uint32_t y = 0; y < h; ++y) {
            copyRow(line.data(), sl.pix.data() + static_cast<size_t>(y) * w, w, o);
            if (linear) toLinear(line.data(), w);
            std::memcpy(u.mapped[next] + u.foot.Offset + static_cast<size_t>(y) * u.foot.Footprint.RowPitch, line.data(), line.size());
        }
    }
    ReleaseSRWLockShared(&sl.pixLock);
    if (!fits || !taken) return last;
    u.now = next;
    u.version = taken;
    return u.buffer[next];
}

// The slot whose textures `tex` is one of (its size), and its description; null if none.
Slot* ours(ID3D12Resource* tex, D3D12_RESOURCE_DESC& d) {
    d = tex->GetDesc();
    if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.SampleDesc.Count != 1 || d.DepthOrArraySize != 1 || orderOf(d.Format) == Order::None)
        return nullptr;
    for (Slot& sl : g_slots) {
        if (!sl.on.load(std::memory_order_acquire)) continue;
        const Ask a = askOf(sl);
        if (d.Width == a.tw && d.Height == a.th) return &sl;
    }
    return nullptr;
}

// Any later barrier of a kept texture: its state or layout now, so that a copy at a list's start starts from it
// (VODKA puts a script's render target back in the render target layout after reading it, and leaves it there).
thread_local bool t_ours = false;  // our own barriers (a copy at a list's start): not followed
void follow(ID3D12Resource* tex, bool enhanced, D3D12_RESOURCE_STATES state, D3D12_BARRIER_LAYOUT layout, D3D12_BARRIER_ACCESS access) {
    if (t_ours) return;
    for (Slot& sl : g_slots) {
        if (tex != sl.knownTex.load(std::memory_order_relaxed)) continue;
        g_follows.fetch_add(1, std::memory_order_relaxed);
        AcquireSRWLockExclusive(&sl.knownLock);
        if (sl.known.tex == tex && sl.known.enhanced == enhanced) {
            sl.known.state = state;
            sl.known.layout = layout;
            sl.known.access = access;
        }
        ReleaseSRWLockExclusive(&sl.knownLock);
    }
}

// Forgets the slot's kept texture; its reference is dropped after the lock.
void forget(Slot& sl) {
    AcquireSRWLockExclusive(&sl.knownLock);
    ID3D12Resource* old = sl.known.tex;
    sl.known = Known{};
    sl.knownTex.store(nullptr, std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&sl.knownLock);
    if (old) old->Release();
}
void keep(Slot& sl, ID3D12Resource* tex, const Known& k) {
    tex->AddRef();
    AcquireSRWLockExclusive(&sl.knownLock);
    ID3D12Resource* old = sl.known.tex;
    sl.known = k;
    sl.known.tex = tex;
    sl.knownTex.store(tex, std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&sl.knownLock);
    if (old) old->Release();
}

// Records the copy into `tex`: before() takes it to the copy destination state, after() back.
template <class Before, class After>
void copyInto(Slot& sl, ID3D12GraphicsCommandList* l, ID3D12Resource* tex, const D3D12_RESOURCE_DESC& d, const Known& left, Before before, After after) {
    if (l->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    AcquireSRWLockExclusive(&sl.upLock);
    ID3D12Resource* upload = uploadFor(sl, tex, d);
    const D3D12_PLACED_SUBRESOURCE_FOOTPRINT foot = sl.up.foot;
    Known k = left;
    k.version = upload ? sl.up.version : 0;
    if (upload) upload->AddRef();  // held while the list records, past the lock
    ReleaseSRWLockExclusive(&sl.upLock);
    keep(sl, tex, k);
    if (!upload) return;
    D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
    dst.pResource = tex;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.pResource = upload;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = foot;
    before();
    l->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    after();
    upload->Release();
    sl.copies.fetch_add(1, std::memory_order_relaxed);
    g_inList.fetch_add(1, std::memory_order_relaxed);
}

// ---- the hooks --------------------------------------------------------------------------------------------------
// The slots in the methods' tables: ID3D12CommandQueue and ID3D12GraphicsCommandList(7), in the order of d3d12.h
// (page_texture_test.cpp checks them against the SDK's C declarations, page_texture_slots.c).
constexpr int kSlotExecute = 10, kSlotReset = 10, kSlotLegacy = 26, kSlotBarrier = 80;

using ExecuteFn = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
using ResetFn = HRESULT(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12CommandAllocator*, ID3D12PipelineState*);
using LegacyFn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT, const D3D12_RESOURCE_BARRIER*);
using BarrierFn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList7*, UINT32, const D3D12_BARRIER_GROUP*);

std::atomic<int> g_inHook{0};
struct InHook {
    InHook() { g_inHook.fetch_add(1, std::memory_order_acq_rel); }
    ~InHook() { g_inHook.fetch_sub(1, std::memory_order_acq_rel); }
};

// The real methods are a few, shared by all lists: each gets a hook of its own (the template's N), so nothing has
// to be looked up per list.
constexpr int kKinds = 8;
template <class F>
struct Kinds {
    std::atomic<F> real[kKinds]{};
    std::atomic<int> n{0};
};
Kinds<ResetFn> g_resets;
Kinds<LegacyFn> g_legacies;
Kinds<BarrierFn> g_barriers;
SRWLOCK g_kindLock = SRWLOCK_INIT;

// Every table written to, to put back on unload: the classes' and the lists' own.
constexpr size_t kTables = 8192;  // a power of two
std::atomic<void**> g_tables[kTables];
std::atomic<bool> g_stopping{false};

bool remember(void** vt) {
    size_t i = static_cast<size_t>(((reinterpret_cast<uintptr_t>(vt) >> 4) * 0x9E3779B97F4A7C15ull) >> 51);
    for (size_t k = 0; k < 64; ++k, i = (i + 1) % kTables) {
        void** have = g_tables[i].load(std::memory_order_acquire);
        if (have == vt) return true;
        if (!have && (g_tables[i].compare_exchange_strong(have, vt) || have == vt)) return true;
    }
    return false;  // full there: that list is left alone
}

bool writeSlot(void** slot, void* value) {
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(slot, &mi, sizeof mi) || mi.State != MEM_COMMIT) return false;
    DWORD want = 0;
    switch (mi.Protect & 0xFF) {
        case PAGE_READWRITE: InterlockedExchangePointer(slot, value); return true;  // a list's own table
        case PAGE_READONLY: case PAGE_WRITECOPY: want = PAGE_READWRITE; break;
        case PAGE_EXECUTE_READ: case PAGE_EXECUTE_READWRITE: case PAGE_EXECUTE_WRITECOPY: want = PAGE_EXECUTE_READWRITE; break;
        default: return false;
    }
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), want, &old)) return false;
    InterlockedExchangePointer(slot, value);
    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void*), old, &ignored);
    return true;
}

// Puts our hook for the method now in `slot` there (nothing when it is already one of ours).
template <class F>
void place(void** slot, Kinds<F>& kinds, const F* hooks) {
    const F now = reinterpret_cast<F>(*slot);
    for (int i = 0; i < kKinds; ++i)
        if (now == hooks[i]) return;
    const auto find = [&] {
        const int n = kinds.n.load(std::memory_order_acquire);
        for (int i = 0; i < n; ++i)
            if (kinds.real[i].load(std::memory_order_relaxed) == now) return i;
        return -1;
    };
    int k = find();
    if (k < 0) {
        AcquireSRWLockExclusive(&g_kindLock);
        k = find();
        const int n = kinds.n.load(std::memory_order_relaxed);
        if (k < 0 && n < kKinds) {
            kinds.real[n].store(now, std::memory_order_release);
            kinds.n.store(n + 1, std::memory_order_release);
            k = n;
        }
        ReleaseSRWLockExclusive(&g_kindLock);
    }
    if (k >= 0) writeSlot(slot, reinterpret_cast<void*>(hooks[k]));
}

void onLegacy(LegacyFn real, ID3D12GraphicsCommandList* l, UINT n, const D3D12_RESOURCE_BARRIER* b) {
    real(l, n, b);
    if (t_ours || !anyOn()) return;
    for (UINT i = 0; i < n; ++i) {
        if (b[i].Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION || (b[i].Flags & D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY)) continue;
        const D3D12_RESOURCE_TRANSITION_BARRIER& t = b[i].Transition;
        if (!t.pResource) continue;
        if (!(t.StateBefore & D3D12_RESOURCE_STATE_RENDER_TARGET)) {
            follow(t.pResource, false, t.StateAfter, D3D12_BARRIER_LAYOUT_COMMON, D3D12_BARRIER_ACCESS_COMMON);
            continue;
        }
        if (t.Subresource != 0 && t.Subresource != D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) continue;
        D3D12_RESOURCE_DESC d;
        Slot* sl = ours(t.pResource, d);
        if (!sl) {
            if (d.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && d.Width <= 4096 && d.Height <= 4096) sawSize(static_cast<uint32_t>(d.Width), d.Height);
            continue;
        }
        D3D12_RESOURCE_BARRIER x{};
        x.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        x.Transition = {t.pResource, 0, t.StateAfter, D3D12_RESOURCE_STATE_COPY_DEST};
        Known left;
        left.state = t.StateAfter;
        copyInto(*sl, l, t.pResource, d, left, [&] { real(l, 1, &x); }, [&] {
            std::swap(x.Transition.StateBefore, x.Transition.StateAfter);
            real(l, 1, &x);
        });
    }
}

void onBarrier(BarrierFn real, ID3D12GraphicsCommandList7* l, UINT32 n, const D3D12_BARRIER_GROUP* g) {
    real(l, n, g);
    if (t_ours || !anyOn()) return;
    for (UINT32 i = 0; i < n; ++i) {
        if (g[i].Type != D3D12_BARRIER_TYPE_TEXTURE) continue;
        for (UINT32 k = 0; k < g[i].NumBarriers; ++k) {
            const D3D12_TEXTURE_BARRIER& t = g[i].pTextureBarriers[k];
            if (!t.pResource) continue;
            if (t.LayoutBefore != D3D12_BARRIER_LAYOUT_RENDER_TARGET || t.LayoutAfter == D3D12_BARRIER_LAYOUT_RENDER_TARGET ||
                t.LayoutAfter == D3D12_BARRIER_LAYOUT_UNDEFINED) {
                if (t.LayoutAfter != D3D12_BARRIER_LAYOUT_UNDEFINED || t.LayoutBefore != D3D12_BARRIER_LAYOUT_UNDEFINED)
                    follow(t.pResource, true, D3D12_RESOURCE_STATE_COMMON, t.LayoutAfter, t.AccessAfter);
                continue;
            }
            const D3D12_BARRIER_SUBRESOURCE_RANGE& s = t.Subresources;
            if (s.IndexOrFirstMipLevel != 0 && !(s.NumMipLevels == 0 && s.IndexOrFirstMipLevel == 0xFFFFFFFFu)) continue;
            D3D12_RESOURCE_DESC d;
            Slot* sl = ours(t.pResource, d);
            if (!sl) {
                if (d.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && d.Width <= 4096 && d.Height <= 4096) sawSize(static_cast<uint32_t>(d.Width), d.Height);
                continue;
            }
            D3D12_TEXTURE_BARRIER x{};  // subresource 0
            x.pResource = t.pResource;
            x.SyncBefore = t.SyncAfter;
            x.AccessBefore = t.AccessAfter;
            x.LayoutBefore = t.LayoutAfter;
            x.SyncAfter = D3D12_BARRIER_SYNC_COPY;
            x.AccessAfter = D3D12_BARRIER_ACCESS_COPY_DEST;
            x.LayoutAfter = D3D12_BARRIER_LAYOUT_COPY_DEST;
            D3D12_BARRIER_GROUP one{};
            one.Type = D3D12_BARRIER_TYPE_TEXTURE;
            one.NumBarriers = 1;
            one.pTextureBarriers = &x;
            Known left;
            left.enhanced = true;
            left.layout = t.LayoutAfter;
            left.access = t.AccessAfter;
            copyInto(*sl, l, t.pResource, d, left, [&] { real(l, 1, &one); }, [&] {
                std::swap(x.SyncBefore, x.SyncAfter);
                std::swap(x.AccessBefore, x.AccessAfter);
                std::swap(x.LayoutBefore, x.LayoutAfter);
                real(l, 1, &one);
            });
        }
    }
}

void hookList(ID3D12GraphicsCommandList* l);
void refresh(ID3D12GraphicsCommandList* l);
template <int N>
HRESULT STDMETHODCALLTYPE resetHook(ID3D12GraphicsCommandList* l, ID3D12CommandAllocator* a, ID3D12PipelineState* p) {
    InHook in;
    const HRESULT hr = g_resets.real[N].load(std::memory_order_acquire)(l, a, p);
    if (SUCCEEDED(hr) && anyOn()) {
        hookList(l);
        refresh(l);
    }
    return hr;
}
template <int N>
void STDMETHODCALLTYPE legacyHook(ID3D12GraphicsCommandList* l, UINT n, const D3D12_RESOURCE_BARRIER* b) {
    InHook in;
    onLegacy(g_legacies.real[N].load(std::memory_order_acquire), l, n, b);
}
template <int N>
void STDMETHODCALLTYPE barrierHook(ID3D12GraphicsCommandList7* l, UINT32 n, const D3D12_BARRIER_GROUP* g) {
    InHook in;
    onBarrier(g_barriers.real[N].load(std::memory_order_acquire), l, n, g);
}
#define VIMP_EIGHT(f) {&f<0>, &f<1>, &f<2>, &f<3>, &f<4>, &f<5>, &f<6>, &f<7>}
const ResetFn kResetHooks[kKinds] = VIMP_EIGHT(resetHook);
const LegacyFn kLegacyHooks[kKinds] = VIMP_EIGHT(legacyHook);
const BarrierFn kBarrierHooks[kKinds] = VIMP_EIGHT(barrierHook);
#undef VIMP_EIGHT

// 1: the lists have the enhanced barriers (ID3D12GraphicsCommandList7) in the same table; 0: not; -1: not looked yet.
std::atomic<int> g_enhanced{-1};

void hookList(ID3D12GraphicsCommandList* l) {
    if (g_stopping.load(std::memory_order_acquire)) return;
    int e = g_enhanced.load(std::memory_order_relaxed);
    if (e < 0) {
        ID3D12GraphicsCommandList7* l7 = nullptr;
        l->QueryInterface(IID_PPV_ARGS(&l7));
        e = l7 && static_cast<void*>(l7) == static_cast<void*>(l) ? 1 : 0;
        if (l7) l7->Release();
        g_enhanced.store(e, std::memory_order_relaxed);
    }
    void** vt = *reinterpret_cast<void***>(l);
    if (!remember(vt)) return;
    place(&vt[kSlotReset], g_resets, kResetHooks);
    place(&vt[kSlotLegacy], g_legacies, kLegacyHooks);
    if (e == 1) place(&vt[kSlotBarrier], g_barriers, kBarrierHooks);
}

std::atomic<ExecuteFn> g_execute{nullptr};
void** g_executeSlot = nullptr;

// A new picture of a slot for the texture the game only reads now: copied at the start of a direct command list of
// the game's, right after its Reset. Never a submission of ours: a game layer such as VODKA pays for each one with a
// wait for the GPU (seen: 0.2 frames a second, 20.12.2026). At most the slot's rate, as a page that moves changes
// every frame.
void refreshSlot(Slot& sl, ID3D12GraphicsCommandList* l, uint64_t now) {
    const uint32_t version = sl.version.load(std::memory_order_acquire);
    if (!version || now - sl.lastRefresh.load(std::memory_order_relaxed) < sl.gapMs.load(std::memory_order_relaxed)) return;
    LARGE_INTEGER t0, t1, f;
    QueryPerformanceCounter(&t0);
    // What is kept, held by a reference of ours while the list records; no lock is held then.
    AcquireSRWLockShared(&sl.knownLock);
    Known k = sl.known;
    if (k.tex) k.tex->AddRef();
    ReleaseSRWLockShared(&sl.knownLock);
    if (!k.tex || version == k.version) {
        if (!k.tex) g_noTexture++;
        else k.tex->Release();
        return;
    }
    const D3D12_RESOURCE_DESC d = k.tex->GetDesc();
    if (!TryAcquireSRWLockExclusive(&sl.upLock)) {
        k.tex->Release();
        return;
    }
    ID3D12Resource* upload = uploadFor(sl, k.tex, d);
    const D3D12_PLACED_SUBRESOURCE_FOOTPRINT foot = sl.up.foot;
    const uint32_t upVersion = sl.up.version;
    if (upload) upload->AddRef();
    ReleaseSRWLockExclusive(&sl.upLock);
    if (!upload) {
        g_noUpload++;
        k.tex->Release();
        return;
    }
    ID3D12GraphicsCommandList7* l7 = nullptr;
    if (k.enhanced && (FAILED(l->QueryInterface(IID_PPV_ARGS(&l7))) || !l7)) {
        g_noBarrier++;
        upload->Release();
        k.tex->Release();
        return;
    }
    D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
    dst.pResource = k.tex;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.pResource = upload;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = foot;
    const auto turn = [&](bool toCopy) {
        if (l7) {
            D3D12_TEXTURE_BARRIER b{};
            b.pResource = k.tex;
            b.SyncBefore = toCopy ? D3D12_BARRIER_SYNC_ALL : D3D12_BARRIER_SYNC_COPY;
            b.SyncAfter = toCopy ? D3D12_BARRIER_SYNC_COPY : D3D12_BARRIER_SYNC_ALL;
            b.AccessBefore = toCopy ? k.access : D3D12_BARRIER_ACCESS_COPY_DEST;
            b.AccessAfter = toCopy ? D3D12_BARRIER_ACCESS_COPY_DEST : k.access;
            b.LayoutBefore = toCopy ? k.layout : D3D12_BARRIER_LAYOUT_COPY_DEST;
            b.LayoutAfter = toCopy ? D3D12_BARRIER_LAYOUT_COPY_DEST : k.layout;
            D3D12_BARRIER_GROUP g{};
            g.Type = D3D12_BARRIER_TYPE_TEXTURE;
            g.NumBarriers = 1;
            g.pTextureBarriers = &b;
            l7->Barrier(1, &g);
        } else {
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition = {k.tex, 0, toCopy ? k.state : D3D12_RESOURCE_STATE_COPY_DEST, toCopy ? D3D12_RESOURCE_STATE_COPY_DEST : k.state};
            l->ResourceBarrier(1, &b);
        }
    };
    t_ours = true;
    turn(true);
    l->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    turn(false);
    t_ours = false;
    if (l7) l7->Release();
    upload->Release();
    AcquireSRWLockExclusive(&sl.knownLock);
    if (sl.known.tex == k.tex) sl.known.version = upVersion;
    ReleaseSRWLockExclusive(&sl.knownLock);
    k.tex->Release();
    sl.lastRefresh.store(now, std::memory_order_relaxed);
    QueryPerformanceCounter(&t1);
    QueryPerformanceFrequency(&f);
    const uint64_t us = static_cast<uint64_t>((t1.QuadPart - t0.QuadPart) * 1000000 / f.QuadPart);
    g_refreshUs.fetch_add(us, std::memory_order_relaxed);
    if (us > g_refreshMaxUs.load(std::memory_order_relaxed)) g_refreshMaxUs.store(us, std::memory_order_relaxed);
    sl.copies.fetch_add(1, std::memory_order_relaxed);
    g_startCopies.fetch_add(1, std::memory_order_relaxed);
}
void refresh(ID3D12GraphicsCommandList* l) {
    if (l->GetType() != D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    const uint64_t now = GetTickCount64();
    for (Slot& sl : g_slots)
        if (sl.on.load(std::memory_order_acquire)) refreshSlot(sl, l, now);
}

void STDMETHODCALLTYPE executeHook(ID3D12CommandQueue* q, UINT n, ID3D12CommandList* const* lists) {
    InHook in;
    const ExecuteFn execute = g_execute.load(std::memory_order_acquire);
    if (anyOn()) {
        for (UINT i = 0; i < n; ++i)
            if (lists[i]) hookList(static_cast<ID3D12GraphicsCommandList*>(lists[i]));
    }
    execute(q, n, lists);
}

bool install(std::string& why) {
    if (g_executeSlot) return true;
    using CreateDeviceFn = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
    HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll");
    auto create = d3d12 ? reinterpret_cast<CreateDeviceFn>(GetProcAddress(d3d12, "D3D12CreateDevice")) : nullptr;
    if (!create) return why = "the game has not loaded Direct3D 12", false;
    // A queue of our own, only to read its table: Direct3D 12's queues share one.
    ID3D12Device* dev = nullptr;
    ID3D12CommandQueue* q = nullptr;
    if (SUCCEEDED(create(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev))) && dev) {
        D3D12_COMMAND_QUEUE_DESC qd{};
        dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q));
    }
    if (q) {
        void** slot = &(*reinterpret_cast<void***>(q))[kSlotExecute];
        g_execute.store(reinterpret_cast<ExecuteFn>(*slot), std::memory_order_release);
        if (writeSlot(slot, reinterpret_cast<void*>(&executeHook))) g_executeSlot = slot;
        q->Release();
    }
    if (dev) dev->Release();
    if (!g_executeSlot) return why = "Direct3D 12's command queue cannot be hooked", false;
    return true;
}

template <class F>
void restore(void** slot, const Kinds<F>& kinds, const F* hooks) {
    const F now = reinterpret_cast<F>(*slot);
    for (int i = 0; i < kKinds; ++i)
        if (now == hooks[i]) writeSlot(slot, reinterpret_cast<void*>(kinds.real[i].load()));
}
// A list may be gone by now, and its table with it.
void restoreTable(void** vt) {
    __try {
        restore(&vt[kSlotReset], g_resets, kResetHooks);
        restore(&vt[kSlotLegacy], g_legacies, kLegacyHooks);
        if (g_enhanced.load() == 1) restore(&vt[kSlotBarrier], g_barriers, kBarrierHooks);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

}  // namespace

bool set(int slot, const Ask& a, std::string& why) {
    Slot* sl = slotAt(slot);
    if (!sl) return why = "the slot is 1 to " + std::to_string(kSlots), false;
    if (!valid(a)) return why = "the rectangle is in fractions of the page (0 to 1), the texture 16 to 4096 pixels a side", false;
    for (int i = 0; i < kAllSlots; ++i) {
        if (i == slot || !g_slots[i].on.load(std::memory_order_acquire)) continue;
        const Ask o = askOf(g_slots[i]);
        if (o.tw == a.tw && o.th == a.th) return why = "another slot has textures of that size", false;
    }
    if (!install(why)) return false;
    AcquireSRWLockExclusive(&sl->askLock);
    const bool same = sl->on.load(std::memory_order_relaxed) && std::memcmp(&sl->ask, &a, sizeof a) == 0;
    sl->ask = a;
    ReleaseSRWLockExclusive(&sl->askLock);
    if (same) return true;
    forget(*sl);
    AcquireSRWLockExclusive(&sl->pixLock);
    sl->version.store(0, std::memory_order_release);
    ReleaseSRWLockExclusive(&sl->pixLock);
    sl->copies.store(0, std::memory_order_relaxed);
    if (!sl->on.exchange(true, std::memory_order_acq_rel)) g_onCount.fetch_add(1, std::memory_order_acq_rel);
    if (slot < kSlots) g_epoch.fetch_add(1, std::memory_order_acq_rel);
    return true;
}
bool set(const Ask& a, std::string& why) { return set(0, a, why); }

void clear(int slot) {
    Slot* sl = slotAt(slot);
    if (!sl) return;
    sl->paused.store(false, std::memory_order_release);
    if (!sl->on.exchange(false, std::memory_order_acq_rel)) return;
    g_onCount.fetch_sub(1, std::memory_order_acq_rel);
    if (slot < kSlots) g_epoch.fetch_add(1, std::memory_order_acq_rel);
    forget(*sl);  // the script frees its texture after this
}
void clear() {
    for (int i = 0; i < kSlots; ++i) clear(i);
}

uint32_t copies(int slot) {
    const Slot* sl = slotAt(slot);
    return sl ? sl->copies.load(std::memory_order_relaxed) : 0;
}
uint32_t copies() { return copies(0); }
void setRate(int slot, uint32_t perSecond) {
    if (Slot* sl = slotAt(slot)) sl->gapMs.store(perSecond ? 1000 / (std::min)(perSecond, 120u) : 1000000, std::memory_order_relaxed);
}
void setRate(uint32_t perSecond) { setRate(0, perSecond); }

std::string info() {
    std::string out;
    char b[512];
    std::snprintf(b, sizeof b, "pictures %u | at barriers %u, at list starts %u | not copied: no texture %u, no Barrier %u, no upload %u | "
                  "list-start copies took %llu us, longest %llu us, later barriers %u",
                  g_pictures.load(), g_inList.load(), g_startCopies.load(), g_noTexture.load(), g_noBarrier.load(), g_noUpload.load(),
                  static_cast<unsigned long long>(g_refreshUs.load()), static_cast<unsigned long long>(g_refreshMaxUs.load()), g_follows.load());
    out = b;
    out += " | rendered:";
    for (auto& v : g_seen)
        if (const uint32_t x = v.load(std::memory_order_relaxed)) {
            std::snprintf(b, sizeof b, " %ux%u", x >> 16, x & 0xFFFF);
            out += b;
        }
    for (int i = 0; i < kAllSlots; ++i) {
        Slot& sl = g_slots[i];
        if (!sl.on.load()) continue;
        const Ask a = askOf(sl);
        AcquireSRWLockShared(&sl.knownLock);
        const Known k = sl.known;
        ReleaseSRWLockShared(&sl.knownLock);
        std::snprintf(b, sizeof b, " | %s %d: %ux%u%s version %u copies %u texture %s layout %d state %d version %u gap %llu ms", i < kSlots ? "slot" : "dui slot", i < kSlots ? i + 1 : i - kSlots + 1, a.tw, a.th,
                      sl.paused.load() ? " paused" : "", sl.version.load(), sl.copies.load(), k.tex ? "kept" : "none", static_cast<int>(k.layout),
                      static_cast<int>(k.state), k.version, static_cast<unsigned long long>(sl.gapMs.load()));
        out += b;
    }
    return out;
}
uint32_t epoch() { return g_epoch.load(std::memory_order_acquire); }
void pause(int slot, bool paused) {
    Slot* sl = slotAt(slot);
    if (sl && sl->paused.exchange(paused, std::memory_order_acq_rel) != paused) g_epoch.fetch_add(1, std::memory_order_acq_rel);  // drawn again, all of it
}
void pause(bool paused) {
    for (int i = 0; i < kSlots; ++i) pause(i, paused);
}

namespace {
bool holeOf(Slot& sl, uint32_t w, uint32_t h, nuisurf::Rect& out) {
    if (!sl.on.load(std::memory_order_acquire) || sl.paused.load(std::memory_order_acquire)) return false;
    out = pixels(askOf(sl), w, h);
    return !out.empty();
}
// The slot's rectangle `r` of a picture `w` pixels wide becomes what goes into its textures.
void putPicture(Slot& sl, const uint8_t* page, uint32_t w, const nuisurf::Rect& r) {
    const Ask a = askOf(sl);
    AcquireSRWLockExclusive(&sl.pixLock);
    sl.pix.resize(static_cast<size_t>(a.tw) * a.th);
    sl.pixW = a.tw;
    sl.pixH = a.th;
    scale(page, static_cast<size_t>(w) * 4, r, sl.pix.data(), a.tw, a.th);
    if (++sl.lastVersion == 0) sl.lastVersion = 1;
    g_pictures.fetch_add(1, std::memory_order_relaxed);
    sl.version.store(sl.lastVersion, std::memory_order_release);
    ReleaseSRWLockExclusive(&sl.pixLock);
}
}  // namespace

int holes(uint32_t w, uint32_t h, nuisurf::Rect* out) {
    int n = 0;
    for (int i = 0; i < kSlots; ++i)
        if (holeOf(g_slots[i], w, h, out[n])) ++n;
    return n;
}
bool hole(uint32_t w, uint32_t h, nuisurf::Rect& out) {
    nuisurf::Rect all[kSlots];
    if (holes(w, h, all) == 0) return false;
    out = all[0];
    return true;
}

void picture(const uint8_t* page, uint32_t w, uint32_t h, const nuisurf::Rect& dirty) {
    for (int i = 0; i < kSlots; ++i) {
        Slot& sl = g_slots[i];
        nuisurf::Rect r;
        if (!holeOf(sl, w, h, r) || (sl.version.load(std::memory_order_relaxed) && cross(r, dirty).empty())) continue;
        putPicture(sl, page, w, r);
    }
}
void feed(int slot, const uint8_t* bits, uint32_t w, uint32_t h) {
    nuisurf::Rect r;
    if (slot >= kSlots && slot < kAllSlots && holeOf(g_slots[slot], w, h, r)) putPicture(g_slots[slot], bits, w, r);
}

#ifdef VIMP_NUI_TEST
uint32_t pixelForTest(int slot, uint32_t x, uint32_t y) {
    Slot& sl = g_slots[slot];
    AcquireSRWLockShared(&sl.pixLock);
    const uint32_t v = sl.version.load() && x < sl.pixW && y < sl.pixH ? sl.pix[static_cast<size_t>(y) * sl.pixW + x] : 0;
    ReleaseSRWLockShared(&sl.pixLock);
    return v;
}
#endif

void stop() {
    for (Slot& sl : g_slots) sl.on.store(false, std::memory_order_release);
    g_onCount.store(0, std::memory_order_release);
    g_stopping.store(true, std::memory_order_release);
    if (g_executeSlot && *g_executeSlot == reinterpret_cast<void*>(&executeHook)) writeSlot(g_executeSlot, reinterpret_cast<void*>(g_execute.load()));
    for (auto& t : g_tables)
        if (void** vt = t.load(std::memory_order_acquire)) restoreTable(vt);
    for (int i = 0; i < 200 && g_inHook.load(std::memory_order_acquire); ++i) Sleep(1);
}

}  // namespace pagetex
