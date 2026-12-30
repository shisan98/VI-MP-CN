// nui_bench: the same resource page through the real page helper (WebView2, or CEF with nui-cef beside vimp.exe) over a
// program that stands in for the game (a D3D12 swap chain presenting at 60 frames a second), measured from the game's
// side. Input goes straight into the page ring (nuisurf::injectForTest): Windows' mouse and keyboard are not touched.
//
// The page paints three boxes in its top-left corner: its requestAnimationFrame counter, the mouse's x and a count of
// keys. Each frame the bench copies them back from the composited frame (the oldest of three flip-sequential buffers,
// presented two frames before) and decodes them. So it sees what a player would: a page picture is counted when it
// reaches the game's frame, and input latency is from the event entering the ring to its effect being in a frame.
//   nui_bench <vimp.exe> <width> <height> <idle|busy> <seconds> <out.json>
#include <winsock2.h>
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <mmsystem.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include "nui.h"
#include "nui_frame.h"
#include "nui_surface.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <atomic>
#include <thread>
#include <vector>

#pragma comment(lib, "pdh.lib")
#pragma comment(lib, "winmm.lib")

namespace {
using Microsoft::WRL::ComPtr;

std::string page(bool busy) {
    std::string html = R"html(<!doctype html><html><head><meta charset="utf-8"><style>
html,body{margin:0;background:transparent;overflow:hidden;font:14px system-ui,sans-serif}
.b{position:fixed;top:8px;width:40px;height:40px;z-index:9}
#f{left:8px}#m{left:56px}#k{left:104px}#t{left:152px}#r{left:200px}
#stage{position:fixed;left:0;top:64px;width:100vw;height:calc(100vh - 64px)}
.d{position:absolute;width:22px;height:22px;border-radius:6px;background:linear-gradient(#3cf,#f3c);
 box-shadow:0 0 10px #fff8;animation:s 2.4s linear infinite}
@keyframes s{from{transform:rotate(0) translateX(0)}to{transform:rotate(360deg) translateX(36px)}}
#list{position:absolute;right:24px;top:16px;width:440px;height:70%;overflow:hidden;background:#0009;color:#fff;
 border-radius:10px;backdrop-filter:blur(8px)}
#list div{padding:6px 10px;border-bottom:1px solid #fff2}
canvas{position:absolute;left:24px;bottom:24px;background:#0006;border-radius:10px}
</style></head><body><div id=f class=b></div><div id=m class=b></div><div id=k class=b></div><div id=t class=b></div><div id=r class=b></div><div id=stage></div><select id=sel style="position:fixed;left:240px;top:10px;width:70px;font:14px sans-serif"><option>one</option><option>two</option><option>three</option><option>four</option></select>
<script>
const BUSY=__BUSY__;
const enc=v=>{v&=4095;return `rgb(${((v>>8)&15)*16+8},${((v>>4)&15)*16+8},${(v&15)*16+8})`};
const T=document.getElementById('t'),R=document.getElementById('r'),now=()=>Math.round(performance.timeOrigin+performance.now()),F=document.getElementById('f'),M=document.getElementById('m'),K=document.getElementById('k');
const post=(n,o)=>fetch(`https://${GetParentResourceName()}/${n}`,{method:'POST',body:JSON.stringify(o||{})});
let n=0,keys=0,cx=null,list=null,rows=0;
if(BUSY){const st=document.getElementById('stage');
 for(let i=0;i<400;i++){const d=document.createElement('div');d.className='d';d.style.left=(i%40)*2.4+'%';
  d.style.top=Math.floor(i/40)*8+'%';d.style.animationDelay=(-i*0.05)+'s';st.appendChild(d)}
 list=document.createElement('div');list.id='list';st.appendChild(list);
 for(;rows<200;rows++){const r=document.createElement('div');r.textContent='Item '+rows+' · weapon_pistol · 1 kg · $'+(rows*37%999);list.appendChild(r)}
 const c=document.createElement('canvas');c.width=720;c.height=300;st.appendChild(c);cx=c.getContext('2d')}
function tick(t){F.style.background=enc(++n);T.style.background=enc(now());
 if(BUSY){cx.clearRect(0,0,720,300);cx.lineWidth=1.5;
  for(let i=0;i<600;i++){cx.strokeStyle=`hsl(${(i+t/10)%360},90%,60%)`;cx.beginPath();
   cx.moveTo(i*1.2,150+Math.sin(i/9+t/300)*120);cx.lineTo(i*1.2+8,150+Math.cos(i/7+t/250)*120);cx.stroke()}
  const r=document.createElement('div');r.textContent='Item '+(rows++)+' · added';list.prepend(r);
  if(list.childElementCount>200)list.lastElementChild.remove()}
 requestAnimationFrame(tick)}
addEventListener('mousemove',e=>{M.style.background=enc(Math.round(e.clientX));R.style.background=enc(now())});
addEventListener('keydown',e=>{K.style.background=enc(++keys)});
addEventListener('message',e=>{if(e.data&&e.data.type==='report')post('report',{n,t:performance.now(),keys})});
requestAnimationFrame(tick);
post('ready',{iw:innerWidth*devicePixelRatio,dpr:devicePixelRatio,w:innerWidth,h:innerHeight,ua:navigator.userAgent});
</script></body></html>)html";
    const auto at = html.find("__BUSY__");
    html.replace(at, 8, busy ? "true" : "false");
    return html;
}

void check(HRESULT hr, const char* step) {
    if (FAILED(hr)) {
        std::printf("HRESULT 0x%08lx\n", hr);
        throw std::runtime_error(step);
    }
}

double nowMs() {
    static LARGE_INTEGER f{};
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * 1000.0 / static_cast<double>(f.QuadPart);
}

double epochMs() {
    FILETIME f;
    GetSystemTimePreciseAsFileTime(&f);
    const uint64_t t = (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
    return static_cast<double>(t) / 1e4 - 11644473600000.0;
}
// The age, mod 4096 ms, of a time a box carries, at `at` (epoch ms).
double age(int box, double at) {
    const int a = static_cast<int>(std::llround(at)) & 4095;
    return static_cast<double>((a - box + 4096) & 4095);
}

// Decodes a box: each channel is 16 * nibble + 8. -1: not a box colour (black: nothing painted yet).
int decode(const uint8_t* px) {
    int v = 0;
    for (int c = 0; c < 3; ++c) {
        const int x = px[c];
        if (x < 4 || (x & 15) < 3 || (x & 15) > 13) return -1;
        v = (v << 4) | (x >> 4);
    }
    return v;
}

// ---- the helper's processes: all descendants of this one ------------------------------------------------------
std::set<DWORD> descendants() {
    std::map<DWORD, DWORD> parent;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{sizeof e};
    if (s != INVALID_HANDLE_VALUE && Process32FirstW(s, &e)) do parent[e.th32ProcessID] = e.th32ParentProcessID; while (Process32NextW(s, &e));
    if (s != INVALID_HANDLE_VALUE) CloseHandle(s);
    std::set<DWORD> out{GetCurrentProcessId()};
    for (bool grew = true; grew;) {
        grew = false;
        for (const auto& [pid, pp] : parent)
            if (!out.count(pid) && out.count(pp)) out.insert(pid), grew = true;
    }
    out.erase(GetCurrentProcessId());
    return out;
}

struct Usage {
    double cpuMs = 0;      // kernel + user, summed
    double privateMb = 0;  // commit
    double wsMb = 0;       // working set
    int processes = 0;
};
Usage usageOf(const std::set<DWORD>& pids) {
    Usage u;
    for (DWORD pid : pids) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!h) continue;
        FILETIME c, x, k, us;
        if (GetProcessTimes(h, &c, &x, &k, &us)) {
            auto t = [](FILETIME f) { return static_cast<double>((static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime) / 1e4; };
            u.cpuMs += t(k) + t(us);
        }
        PROCESS_MEMORY_COUNTERS_EX m{};
        if (GetProcessMemoryInfo(h, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m)) {
            u.privateMb += static_cast<double>(m.PrivateUsage) / 1048576.0;
            u.wsMb += static_cast<double>(m.WorkingSetSize) / 1048576.0;
        }
        ++u.processes;
        CloseHandle(h);
    }
    return u;
}
Usage selfUsage() { return usageOf({GetCurrentProcessId()}); }

// GPU engine use (all engines summed, % of one engine) and dedicated memory of some processes, from Windows' counters.
struct Gpu {
    PDH_HQUERY q = nullptr;
    PDH_HCOUNTER engine = nullptr, memory = nullptr;
    bool ok = false;
    void start() {
        ok = PdhOpenQueryW(nullptr, 0, &q) == ERROR_SUCCESS &&
             PdhAddEnglishCounterW(q, L"\\GPU Engine(*)\\Utilization Percentage", 0, &engine) == ERROR_SUCCESS &&
             PdhAddEnglishCounterW(q, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &memory) == ERROR_SUCCESS &&
             PdhCollectQueryData(q) == ERROR_SUCCESS;
    }
    static bool ofPid(const wchar_t* name, const std::set<DWORD>& pids) {
        const wchar_t* p = wcsstr(name, L"pid_");
        return p && pids.count(static_cast<DWORD>(wcstoul(p + 4, nullptr, 10)));
    }
    static double sum(PDH_HCOUNTER c, const std::set<DWORD>& pids) {
        DWORD bytes = 0, n = 0;
        if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &bytes, &n, nullptr) != PDH_MORE_DATA) return 0;
        std::vector<uint8_t> buf(bytes);
        auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
        if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &bytes, &n, items) != ERROR_SUCCESS) return 0;
        double s = 0;
        for (DWORD i = 0; i < n; ++i)
            if (items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA && ofPid(items[i].szName, pids)) s += items[i].FmtValue.doubleValue;
        return s;
    }
    // One sample: engine % and dedicated MB of `pids`.
    bool sample(const std::set<DWORD>& pids, double& pct, double& mb) {
        if (!ok || PdhCollectQueryData(q) != ERROR_SUCCESS) return false;
        pct = sum(engine, pids);
        mb = sum(memory, pids) / 1048576.0;
        return true;
    }
};

double pct(std::vector<double> v, double p) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, static_cast<size_t>(p * static_cast<double>(v.size() - 1) + 0.5))];
}
double mean(const std::vector<double>& v) {
    double s = 0;
    for (double x : v) s += x;
    return v.empty() ? 0 : s / static_cast<double>(v.size());
}

struct Sent {
    double at;
    int value;
};

void run(HWND window, const std::string& helper, uint32_t W, uint32_t H, bool busy, double seconds, FILE* out) {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    check(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)), "D3D12CreateDevice");
    {
        ComPtr<IDXGIAdapter1> ad;
        if (SUCCEEDED(factory->EnumAdapterByLuid(device->GetAdapterLuid(), IID_PPV_ARGS(&ad)))) {
            DXGI_ADAPTER_DESC1 d{};
            ad->GetDesc1(&d);
            std::printf("  bench: the game's adapter is %ls\n", d.Description);
        }
    }
    D3D12_COMMAND_QUEUE_DESC desc{D3D12_COMMAND_LIST_TYPE_DIRECT};
    check(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)), "CreateCommandQueue");
    constexpr UINT kBuffers = 3;
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = W;
    sd.Height = H;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = kBuffers;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;  // a presented buffer keeps its picture: read it back later
    ComPtr<IDXGISwapChain1> sc1;
    ComPtr<IDXGISwapChain3> sc;
    check(factory->CreateSwapChainForHwnd(queue.Get(), window, &sd, nullptr, nullptr, &sc1), "CreateSwapChainForHwnd");
    check(sc1.As(&sc), "IDXGISwapChain3");

    D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1};
    ComPtr<ID3D12DescriptorHeap> rtv;
    ComPtr<ID3D12CommandAllocator> alloc;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    check(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&rtv)), "CreateDescriptorHeap");
    check(device->CreateCommandAllocator(desc.Type, IID_PPV_ARGS(&alloc)), "CreateCommandAllocator");
    check(device->CreateCommandList(0, desc.Type, alloc.Get(), nullptr, IID_PPV_ARGS(&list)), "CreateCommandList");
    check(list->Close(), "Close");
    check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "CreateFence");

    // The corner read back each frame (the boxes, at up to twice CSS pixels).
    constexpr UINT RW = 320, RH = 128;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT foot{};
    D3D12_RESOURCE_DESC bbDesc{};
    {
        ComPtr<ID3D12Resource> bb;
        check(sc->GetBuffer(0, IID_PPV_ARGS(&bb)), "GetBuffer");
        bbDesc = bb->GetDesc();
    }
    D3D12_RESOURCE_DESC region = bbDesc;
    region.Width = RW;
    region.Height = RH;
    UINT64 rbBytes = 0;
    device->GetCopyableFootprints(&region, 0, 1, 0, &foot, nullptr, nullptr, &rbBytes);
    D3D12_HEAP_PROPERTIES rbHeap{D3D12_HEAP_TYPE_READBACK};
    D3D12_RESOURCE_DESC rbDesc{};
    rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rbDesc.Width = rbBytes;
    rbDesc.Height = 1;
    rbDesc.DepthOrArraySize = 1;
    rbDesc.MipLevels = 1;
    rbDesc.SampleDesc.Count = 1;
    rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;
    check(device->CreateCommittedResource(&rbHeap, D3D12_HEAP_FLAG_NONE, &rbDesc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                          IID_PPV_ARGS(&readback)), "readback buffer");
    uint8_t* mapped = nullptr;
    check(readback->Map(0, nullptr, reinterpret_cast<void**>(&mapped)), "Map");

    const double t0 = nowMs();
    nui::init(helper, [](const char* line) { std::printf("  %s\n", line); }, true);
    std::string why;
    if (!nuisurf::ensureFrame(why)) throw std::runtime_error(why);

    std::map<std::string, std::string> files{{"index.html", page(busy)}};
    double iw = 0, pageAsked = 0, readyAt = 0, firstPicture = 0, dpr = 1;
    std::string ua;
    std::vector<double> presentAt;  // per frame
    double measureFrom = 0, measureTo = 0;
    int lastF = -1;
    double lastChange = 0;
    std::vector<double> gaps;    // ms between new page pictures in the game's frames (measured window)
    int pictures = 0, frames = 0;
    std::vector<double> pictureAge, toPage;
    std::vector<std::pair<double, double>> series;
    const double epochOffset = epochMs() - nowMs();
    std::vector<double> mouseLat, keyLat, frameTimes;
    std::deque<Sent> moves, keysSent;
    int lastM = -1, lastK = -1, keyCount = 0, moveIndex = 0;
    double nextMove = 0, nextKey = 0;
    bool clicked = false;
    int popupBefore = -1, popupAfter = -1;  // a pixel where the <select>'s list opens: its brightness
    Usage u0{}, u1{}, g0{}, g1{};
    Gpu gpu;
    std::vector<double> gpuPct, gpuMb, gpuGamePct;
    std::atomic<bool> sampling{false};
    std::thread sampler;
    int pageKeys = 0;
    int reportN0 = -1, reportN1 = -1;
    double reportT0 = 0, reportT1 = 0;
    bool reportAsked = false, done = false;
    const double frameMs = 1000.0 / 60.0;
    double nextFrame = nowMs();
    const double deadline = t0 + 60000 + seconds * 1000;

    for (uint64_t frame = 1; !done; ++frame) {
        if (nowMs() > deadline) throw std::runtime_error("timeout (no page picture, or no report)");
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        nui::poll([&](const auto&, const auto& name, const auto& body, uint32_t id, const auto&) {
            if (name == "ready") {
                readyAt = nowMs();
                const auto d = body.find("\"dpr\":");
                if (d != std::string::npos) dpr = std::atof(body.c_str() + d + 6);
                const auto w = body.find("\"iw\":");
                if (w != std::string::npos) iw = std::atof(body.c_str() + w + 5);
                const auto a = body.find("\"ua\":\"");
                if (a != std::string::npos) ua = body.substr(a + 6, body.find('"', a + 6) - a - 6);
                nui::focus("bench", true, true);
            } else if (name == "report") {
                const auto nn = body.find("\"n\":"), tt = body.find("\"t\":");
                const int n = std::atoi(body.c_str() + nn + 4);
                const double t = std::atof(body.c_str() + tt + 4);
                const auto kk = body.find("\"keys\":");
                if (kk != std::string::npos) pageKeys = std::atoi(body.c_str() + kk + 7);
                if (reportN0 < 0) reportN0 = n, reportT0 = t;
                else reportN1 = n, reportT1 = t, done = true;
            }
            nui::reply(id, "{}");
        });
        if (frame == 30) {
            pageAsked = nowMs();
            nui::page("bench", "index.html", files);
        }

        const double now = nowMs();
        const bool measuring = measureFrom && now >= measureFrom && now < measureTo;
        if (firstPicture && !measureFrom) {
            measureFrom = now + 3000;  // warm-up after the first picture
            measureTo = measureFrom + seconds * 1000;
        }
        if (measureFrom && now >= measureFrom && !reportAsked) {
            reportAsked = true;
            nui::message("bench", R"({"type":"report"})");
            u0 = usageOf(descendants());
            g0 = selfUsage();
            sampling.store(true);
            sampler = std::thread([&] {  // Windows' GPU counters take long to read: never on the frame's thread
                gpu.start();
                while (sampling.load()) {
                    for (int i = 0; i < 20 && sampling.load(); ++i) Sleep(50);
                    if (!sampling.load()) break;
                    double p = 0, mb = 0, pg = 0, mg = 0;
                    if (gpu.sample(descendants(), p, mb)) gpuPct.push_back(p), gpuMb.push_back(mb);
                    if (gpu.sample({GetCurrentProcessId()}, pg, mg)) gpuGamePct.push_back(pg);
                }
            });
        }
        if (measureTo && now >= measureTo && reportN1 < 0 && reportN0 >= 0 && !u1.processes) {
            u1 = usageOf(descendants());
            g1 = selfUsage();
            nui::message("bench", R"({"type":"report"})");
        }
        if (measureTo && now >= measureTo && sampler.joinable()) {
            sampling.store(false);
            sampler.join();
        }
        // Input, straight into the ring: a move every 33 ms (x 100..896, device pixels), a key every 250 ms.
        // The <select>'s list (a popup: drawn apart by Chromium) opens for a moment, a second after the page is up.
        if (readyAt && !clicked && now >= readyAt + 1000) {
            clicked = true;
            nuisurf::Event e;
            e.x = static_cast<int32_t>(270 * dpr);
            e.y = static_cast<int32_t>(20 * dpr);
            e.kind = nuisurf::EV_MOVE;
            nuisurf::injectForTest(e);
            e.kind = nuisurf::EV_BUTTON_DOWN;
            nuisurf::injectForTest(e);
            e.kind = nuisurf::EV_BUTTON_UP;
            nuisurf::injectForTest(e);
        }
        if (readyAt && now >= readyAt + 500 && (!clicked || now >= readyAt + 2500)) {
            if (now >= nextMove) {
                nextMove = now + 33;
                const int x = 100 + (moveIndex++ % 200) * 4;
                nuisurf::Event e;
                e.kind = nuisurf::EV_MOVE;
                e.x = x;
                e.y = static_cast<int32_t>(H / 2);
                nuisurf::injectForTest(e);
                moves.push_back({nowMs(), x});
                if (moves.size() > 400) moves.pop_front();
            }
            if (now >= nextKey) {
                nextKey = now + 250;
                nuisurf::Event e;
                e.kind = nuisurf::EV_KEY_DOWN;
                e.a = 0x41 | (0x1E << 8);
                e.x = 'a';
                nuisurf::injectForTest(e);
                keysSent.push_back({nowMs(), ++keyCount});
                e.kind = nuisurf::EV_KEY_UP;
                nuisurf::injectForTest(e);
                if (keysSent.size() > 400) keysSent.pop_front();
            }
        }

        // The frame: copy the corner of the oldest buffer (presented two frames ago), clear this one, present.
        const UINT cur = sc->GetCurrentBackBufferIndex(), old = (cur + 1) % kBuffers;
        ComPtr<ID3D12Resource> bb, ob;
        check(sc->GetBuffer(cur, IID_PPV_ARGS(&bb)), "GetBuffer");
        check(sc->GetBuffer(old, IID_PPV_ARGS(&ob)), "GetBuffer old");
        const auto view = rtv->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(bb.Get(), nullptr, view);
        check(alloc->Reset(), "allocator reset");
        check(list->Reset(alloc.Get(), nullptr), "command list reset");
        const bool read = frame > kBuffers;
        if (read) {
            D3D12_RESOURCE_BARRIER b{};
            b.Transition = {ob.Get(), 0, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE};
            list->ResourceBarrier(1, &b);
            D3D12_TEXTURE_COPY_LOCATION dst{readback.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
            dst.PlacedFootprint = foot;
            D3D12_TEXTURE_COPY_LOCATION src{ob.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
            src.SubresourceIndex = 0;
            const D3D12_BOX box{0, 0, 0, RW, RH, 1};
            list->CopyTextureRegion(&dst, 0, 0, 0, &src, &box);
            std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
            list->ResourceBarrier(1, &b);
        }
        D3D12_RESOURCE_BARRIER b{};
        b.Transition = {bb.Get(), 0, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
        list->ResourceBarrier(1, &b);
        const float clear[4] = {0, 0, 0, 1};
        list->ClearRenderTargetView(view, clear, 0, nullptr);
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        list->ResourceBarrier(1, &b);
        check(list->Close(), "Close");
        ID3D12CommandList* lists[] = {list.Get()};
        queue->ExecuteCommandLists(1, lists);
        const double before = nowMs();
        check(sc->Present(0, 0), "Present");  // the page is drawn into the frame here (nui_frame.cpp)
        presentAt.push_back(before);
        if (measuring && presentAt.size() >= 2) frameTimes.push_back(before - presentAt[presentAt.size() - 2]);
        check(queue->Signal(fence.Get(), frame), "Signal");
        while (fence->GetCompletedValue() < frame) Sleep(0);

        if (read) {
            const double composited = presentAt[static_cast<size_t>(frame - 1 - (kBuffers - 1))];
            auto at = [&](double cssX) {
                const int x = static_cast<int>(cssX * dpr), y = static_cast<int>(28 * dpr);
                return decode(mapped + static_cast<size_t>(y) * foot.Footprint.RowPitch + static_cast<size_t>(x) * 4);
            };
            const int f = at(28), m = at(76), k = at(124), tb = at(172), rb = at(220);
            const double compositedEpoch = composited + epochOffset;
            {
                const uint8_t* q = mapped + static_cast<size_t>(70 * dpr) * foot.Footprint.RowPitch + static_cast<size_t>(275 * dpr) * 4;
                const int bright = (q[0] + q[1] + q[2]) / 3;
                const double since = composited - readyAt;
                if (readyAt && since > 300 && since < 900) popupBefore = bright;
                if (readyAt && since > 1700 && since < 2300) popupAfter = std::max(popupAfter, bright);
            }
            if (tb >= 0 && composited >= measureFrom && composited < measureTo && measureFrom) pictureAge.push_back(age(tb, compositedEpoch));
            if (f >= 0 && !firstPicture) firstPicture = composited;
            const bool inWindow = composited >= measureFrom && composited < measureTo && measureFrom;
            if (inWindow) ++frames;
            if (f >= 0 && f != lastF) {
                if (inWindow) {
                    ++pictures;
                    if (lastChange) gaps.push_back(composited - lastChange);
                }
                lastF = f;
                lastChange = composited;
            }
            if (m >= 0 && m != lastM) {
                lastM = m;
                for (auto it = moves.rbegin(); it != moves.rend(); ++it)
                    if ((static_cast<int>(std::lround(it->value / dpr)) & 4095) == m) {
                        if (inWindow && it->at < composited) {
                            mouseLat.push_back(composited - it->at);
                            series.push_back({composited - measureFrom, composited - it->at});
                            if (rb >= 0) toPage.push_back(age(static_cast<int>(std::llround(it->at + epochOffset)) & 4095, (rb + 0.0)) );
                        }
                        break;
                    }
            }
            if (k >= 0 && k != lastK) {
                lastK = k;
                for (auto it = keysSent.rbegin(); it != keysSent.rend(); ++it)
                    if ((it->value & 4095) == k) {
                        if (inWindow && it->at < composited) keyLat.push_back(composited - it->at);
                        break;
                    }
            }
        }
        // 60 frames a second, as a game would.
        nextFrame += frameMs;
        const double wait = nextFrame - nowMs();
        if (wait > 1.5) Sleep(static_cast<DWORD>(wait - 1));
        while (nowMs() < nextFrame) YieldProcessor();
        if (nowMs() > nextFrame + 50) nextFrame = nowMs();
    }

    const double wall = measureTo - measureFrom;
    const double cores = (u1.cpuMs - u0.cpuMs) / wall, gameCores = (g1.cpuMs - g0.cpuMs) / wall;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const double pageFps = reportT1 > reportT0 ? (reportN1 - reportN0) * 1000.0 / (reportT1 - reportT0) : 0;
    std::vector<double> ft = frameTimes;
    std::fprintf(out,
                 "{\"width\":%u,\"height\":%u,\"busy\":%s,\"seconds\":%.1f,\"dpr\":%.2f,\"ua\":\"%s\",\n"
                 " \"load_ms\":{\"helper_to_ready\":%.0f,\"page_to_ready\":%.0f,\"page_to_first_picture\":%.0f},\n"
                 " \"page_raf_fps\":%.1f,\"pictures_per_s_in_game\":%.1f,\"game_frames\":%d,\"frames_with_new_picture_pct\":%.1f,\n"
                 " \"picture_gap_ms\":{\"p50\":%.1f,\"p95\":%.1f,\"p99\":%.1f,\"max\":%.1f},\n"
                 " \"game_frame_ms\":{\"p50\":%.2f,\"p99\":%.2f,\"max\":%.2f},\n"
                 " \"mouse_to_frame_ms\":{\"n\":%zu,\"p50\":%.1f,\"p95\":%.1f,\"max\":%.1f},\n"
                 " \"key_to_frame_ms\":{\"n\":%zu,\"p50\":%.1f,\"p95\":%.1f,\"max\":%.1f},\n"
                 " \"helper\":{\"processes\":%d,\"cpu_cores\":%.3f,\"cpu_pct_of_pc\":%.1f,\"private_mb\":%.0f,\"working_set_mb\":%.0f,"
                 "\"gpu_engine_pct\":%.1f,\"gpu_dedicated_mb\":%.0f},\n"
                 " \"page_paint_to_game_frame_ms\":{\"p50\":%.1f,\"p95\":%.1f},\"mouse_into_page_ms\":{\"p50\":%.1f,\"p95\":%.1f},\"page_px_width\":%.0f,\"popup_brightness_before\":%d,\"popup_brightness_open\":%d,\n \"keys_sent\":%d,\"keys_page_got\":%d,\"game_side\":{\"cpu_cores\":%.3f,\"gpu_engine_pct\":%.1f,\"private_mb\":%.0f}}\n",
                 W, H, busy ? "true" : "false", wall / 1000, dpr, ua.c_str(), readyAt - t0, readyAt - pageAsked,
                 firstPicture - pageAsked, pageFps, pictures * 1000.0 / wall, frames, frames ? pictures * 100.0 / frames : 0,
                 pct(gaps, .5), pct(gaps, .95), pct(gaps, .99), pct(gaps, 1), pct(ft, .5), pct(ft, .99), pct(ft, 1),
                 mouseLat.size(), pct(mouseLat, .5), pct(mouseLat, .95), pct(mouseLat, 1), keyLat.size(), pct(keyLat, .5),
                 pct(keyLat, .95), pct(keyLat, 1), u1.processes, cores, cores * 100 / si.dwNumberOfProcessors, u1.privateMb,
                 u1.wsMb, mean(gpuPct), mean(gpuMb), pct(pictureAge, .5), pct(pictureAge, .95), pct(toPage, .5), pct(toPage, .95), iw, popupBefore, popupAfter, keyCount, pageKeys, gameCores, mean(gpuGamePct), g1.privateMb);
    {
        double sum[64] = {}; int cnt[64] = {};
        for (const auto& [t, l] : series) { const int i = std::clamp(static_cast<int>(t / 2000), 0, 63); sum[i] += l; ++cnt[i]; }
        std::printf("mouse delay by 2 s:");
        for (int i = 0; i < 64; ++i) if (cnt[i]) std::printf(" %.0f", sum[i] / cnt[i]);
        std::printf("\n");
    }
    readback->Unmap(0, nullptr);
    nui::drop("bench");
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 7 || !std::filesystem::is_regular_file(argv[1])) {
        std::puts("Usage: nui_bench <vimp.exe> <width> <height> <idle|busy> <seconds> <out.json>");
        return 1;
    }
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const auto marker = std::filesystem::path(exe).parent_path() / "vimp-nui-frame-trial.txt";
    DeleteFileW(marker.c_str());
    timeBeginPeriod(1);
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa)) return 1;
    const int W = std::atoi(argv[2]), H = std::atoi(argv[3]);
    HWND window = CreateWindowExW(0, L"STATIC", L"NUI bench", WS_POPUP, -30000, -30000, W, H, nullptr, nullptr,
                                  GetModuleHandleW(nullptr), nullptr);
    int status = 1;
    FILE* out = nullptr;
    try {
        if (!window) throw std::runtime_error("CreateWindowExW");
        ShowWindow(window, SW_SHOWNOACTIVATE);
        if (fopen_s(&out, argv[6], "w") || !out) throw std::runtime_error("cannot write the result");
        run(window, std::filesystem::absolute(argv[1]).string(), static_cast<uint32_t>(W), static_cast<uint32_t>(H),
            std::string(argv[4]) == "busy", std::atof(argv[5]), out);
        status = 0;
    } catch (const std::exception& e) {
        std::printf("FAILED: %s\n", e.what());
    }
    if (out) std::fclose(out);
    nui::shutdown();
    if (window) DestroyWindow(window);
    WSACleanup();
    DeleteFileW(marker.c_str());
    return status;
}
