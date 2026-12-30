// The readings of sysperf.h.
#include "sysperf.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#include <d3dkmthk.h>
#include <dxgi1_4.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cwchar>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace sysperf {
namespace {

using Microsoft::WRL::ComPtr;
constexpr float kGb = 1024.0f * 1024.0f * 1024.0f;
constexpr uint64_t kIdleMs = 5000;

std::mutex g_mu;
Reading g_last;          // under g_mu
bool g_running = false;  // under g_mu
std::atomic<uint64_t> g_askedAt{0};
std::atomic<bool> g_stop{false}, g_alive{false};

struct Item {
    std::wstring name;
    double value;
};

// Every instance of a counter with a * in its path.
std::vector<Item> items(PDH_HCOUNTER c) {
    std::vector<Item> out;
    DWORD bytes = 0, n = 0;
    if (!c || PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &bytes, &n, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA)) return out;
    std::vector<uint8_t> buf(bytes);
    auto* it = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
    if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &bytes, &n, it) != ERROR_SUCCESS) return out;
    for (DWORD i = 0; i < n; ++i)
        if (it[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA || it[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA)
            out.push_back({it[i].szName, it[i].FmtValue.doubleValue});
    return out;
}

// "pid_19888_luid_0x00000000_0x0001439A_phys_0_eng_0_engtype_3D": whose, on which card, and which engine of it.
bool parse(const std::wstring& name, unsigned& pid, LUID& luid, std::wstring& engine) {
    unsigned hi = 0, lo = 0;
    if (swscanf_s(name.c_str(), L"pid_%u_luid_0x%x_0x%x", &pid, &hi, &lo) != 3) return false;
    const size_t at = name.find(L"_phys_");
    if (at == std::wstring::npos) return false;
    luid.HighPart = static_cast<LONG>(hi);
    luid.LowPart = lo;
    engine = name.substr(at);
    return true;
}

bool same(const LUID& a, const LUID& b) { return a.HighPart == b.HighPart && a.LowPart == b.LowPart; }

struct Reader {
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER cpu = nullptr, engines = nullptr, memory = nullptr;
    LUID card{};
    bool haveCard = false;
    ComPtr<IDXGIAdapter3> adapter;
    float total = -1;
    D3DKMT_HANDLE kmt = 0;
    PFND3DKMT_QUERYADAPTERINFO ask = nullptr;
    PFND3DKMT_CLOSEADAPTER closeCard = nullptr;

    Reader() {
        if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS) {
            query = nullptr;
            return;
        }
        if (PdhAddEnglishCounterW(query, L"\\Processor Information(_Total)\\% Processor Utility", 0, &cpu) != ERROR_SUCCESS) cpu = nullptr;
        if (PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &engines) != ERROR_SUCCESS) engines = nullptr;
        if (PdhAddEnglishCounterW(query, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &memory) != ERROR_SUCCESS) memory = nullptr;
        PdhCollectQueryData(query);
    }
    ~Reader() {
        closeKmt();
        if (query) PdhCloseQuery(query);
    }
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    void closeKmt() {
        if (!kmt || !closeCard) return;
        D3DKMT_CLOSEADAPTER c{kmt};
        closeCard(&c);
        kmt = 0;
    }

    // The card the game draws on: the one this process keeps busiest.
    void use(const LUID& l) {
        if (haveCard && same(card, l)) return;
        closeKmt();
        adapter.Reset();
        total = -1;
        card = l;
        haveCard = true;
        ComPtr<IDXGIFactory4> factory;
        if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) && SUCCEEDED(factory->EnumAdapterByLuid(l, IID_PPV_ARGS(&adapter)))) {
            DXGI_ADAPTER_DESC d{};
            if (SUCCEEDED(adapter->GetDesc(&d))) total = static_cast<float>(d.DedicatedVideoMemory) / kGb;
        }
        HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
        if (!gdi) return;
        auto open = reinterpret_cast<PFND3DKMT_OPENADAPTERFROMLUID>(GetProcAddress(gdi, "D3DKMTOpenAdapterFromLuid"));
        ask = reinterpret_cast<PFND3DKMT_QUERYADAPTERINFO>(GetProcAddress(gdi, "D3DKMTQueryAdapterInfo"));
        closeCard = reinterpret_cast<PFND3DKMT_CLOSEADAPTER>(GetProcAddress(gdi, "D3DKMTCloseAdapter"));
        D3DKMT_OPENADAPTERFROMLUID o{};
        o.AdapterLuid = l;
        if (open && ask && closeCard && open(&o) >= 0) kmt = o.hAdapter;
    }

    float temperature() const {
        if (!kmt) return -1;
        D3DKMT_ADAPTER_PERFDATA p{};
        D3DKMT_QUERYADAPTERINFO q{};
        q.hAdapter = kmt;
        q.Type = KMTQAITYPE_ADAPTERPERFDATA;
        q.pPrivateDriverData = &p;
        q.PrivateDriverDataSize = sizeof p;
        if (ask(&q) < 0 || !p.Temperature) return -1;
        const float t = static_cast<float>(p.Temperature) / 10;  // tenths of a degree
        return t > 200 ? t / 100 : t;                            // some drivers answer in thousandths (FiveM's DrawPerf.cpp)
    }

    Reading read() {
        Reading r;
        if (query && PdhCollectQueryData(query) == ERROR_SUCCESS) {
            PDH_FMT_COUNTERVALUE v{};
            if (cpu && PdhGetFormattedCounterValue(cpu, PDH_FMT_DOUBLE, nullptr, &v) == ERROR_SUCCESS)
                r.cpu = static_cast<float>(std::clamp(v.doubleValue, 0.0, 100.0));
            struct Engine {
                LUID card;
                std::wstring name;
                double value;
            };
            std::vector<Engine> all;
            const DWORD me = GetCurrentProcessId();
            double most = 0;
            LUID mine{};
            for (const Item& i : items(engines)) {
                unsigned pid = 0;
                Engine e{{}, {}, i.value};
                if (!parse(i.name, pid, e.card, e.name)) continue;
                if (pid == me && i.value > most) {
                    most = i.value;
                    mine = e.card;
                }
                all.push_back(std::move(e));
            }
            if (most > 0) use(mine);
            if (haveCard) {
                std::map<std::wstring, double> sum;
                for (const Engine& e : all)
                    if (same(e.card, card)) sum[e.name] += e.value;
                double top = -1;
                for (const auto& [name, x] : sum) top = std::max(top, x);
                if (top >= 0) r.gpu = static_cast<float>(std::min(top, 100.0));
                wchar_t ref[48];
                swprintf_s(ref, L"luid_0x%08X_0x%08X", static_cast<unsigned>(card.HighPart), static_cast<unsigned>(card.LowPart));
                for (const Item& i : items(memory))
                    if (_wcsnicmp(i.name.c_str(), ref, wcslen(ref)) == 0)
                        r.vramUsed = std::max(r.vramUsed, 0.0f) + static_cast<float>(i.value / kGb);
            }
        }
        if (adapter) {
            DXGI_QUERY_VIDEO_MEMORY_INFO m{};
            if (SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &m)))
                r.vramGame = static_cast<float>(m.CurrentUsage) / kGb;
        }
        r.vramTotal = total;
        r.gpuTemp = temperature();
        return r;
    }
};

// A thread of CreateThread's, not std::thread: that one would keep vimp.dll loaded after ViceHook lets it go.
DWORD WINAPI work(void*) {
    {
        Reader reader;
        for (;;) {
            for (int i = 0; i < 25 && !g_stop.load(std::memory_order_relaxed); ++i) Sleep(20);
            if (g_stop.load(std::memory_order_relaxed)) break;
            const Reading r = reader.read();
            std::lock_guard<std::mutex> l(g_mu);
            g_last = r;
            if (GetTickCount64() - g_askedAt.load(std::memory_order_relaxed) < kIdleMs) continue;
            g_last = {};
            break;
        }
    }
    {
        std::lock_guard<std::mutex> l(g_mu);
        g_running = false;
    }
    g_alive.store(false, std::memory_order_release);
    return 0;
}

}  // namespace

Reading latest() {
    g_askedAt.store(GetTickCount64(), std::memory_order_relaxed);
    std::lock_guard<std::mutex> l(g_mu);
    if (!g_running && !g_alive.load(std::memory_order_acquire) && !g_stop.load(std::memory_order_relaxed)) {
        g_running = true;
        g_alive.store(true, std::memory_order_release);
        HANDLE t = CreateThread(nullptr, 0, work, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
        else g_running = false, g_alive.store(false, std::memory_order_release);
    }
    return g_last;
}

void stop() {
    g_stop.store(true, std::memory_order_relaxed);
    if (!g_alive.load(std::memory_order_acquire)) return;
    for (int i = 0; i < 1000 && g_alive.load(std::memory_order_acquire); ++i) Sleep(1);
    Sleep(10);  // its last instructions
}

}  // namespace sysperf
