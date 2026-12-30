// dui_surface.cpp: the thread of dui_surface.h.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "dui_surface.h"

#include <atomic>
#include <cstring>
#include <utility>

#include "nui_surface.h"
#include "page_texture.h"

namespace duisurf {
namespace {

struct Wanted {
    std::string section, frameEvent;
    uint32_t w = 0, h = 0, gen = 0;  // gen: changes with every open() and close()
    bool again = false;
};
SRWLOCK g_lock = SRWLOCK_INIT;  // g_wanted
Wanted g_wanted[pagetex::kDuiSlots];
HANDLE g_wake = nullptr, g_thread = nullptr;
std::atomic<bool> g_stop{false}, g_done{false};

// A section mapped here, with the reader's side of its triple buffer.
struct Picture {
    uint32_t gen = 0, w = 0, h = 0, front = 2;
    HANDLE map = nullptr;
    uint8_t* view = nullptr;
    bool have = false;  // `front` holds a picture

    void close() {
        if (view) UnmapViewOfFile(view);
        if (map) CloseHandle(map);
        view = nullptr;
        map = nullptr;
        front = 2;
        have = false;
    }
    void open(const Wanted& a) {
        close();
        gen = a.gen;
        if (a.section.empty()) return;
        w = a.w;
        h = a.h;
        // Gone already when the DUI closed, or has another size now: a newer open() or close() is on its way.
        map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, a.section.c_str());
        if (map) view = static_cast<uint8_t*>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, nuisurf::surfaceBytes(w, h)));
        uint32_t magic = 0, ww = 0, hh = 0;
        if (view) {
            std::memcpy(&magic, view + nuisurf::kOffMagic, 4);
            std::memcpy(&ww, view + nuisurf::kOffWidth, 4);
            std::memcpy(&hh, view + nuisurf::kOffHeight, 4);
        }
        if (magic == nuisurf::kSurfaceMagic && ww == w && hh == h) return;
        close();
    }
    bool take() {
        if (!view) return false;
        const int slot = nuisurf::take(*reinterpret_cast<std::atomic<uint32_t>*>(view + nuisurf::kOffMiddle), front);
        if (slot < 0 || slot > 2) return false;
        return have = true;
    }
    const uint8_t* bits() const { return view + nuisurf::slotOffset(front, w, h); }
};

DWORD WINAPI threadMain(void*) {
    {
        Picture pictures[pagetex::kDuiSlots];
        HANDLE frame = nullptr;
        std::string frameName;
        while (!g_stop.load(std::memory_order_acquire)) {
            const HANDLE waits[2] = {g_wake, frame};
            WaitForMultipleObjects(frame ? 2 : 1, waits, FALSE, INFINITE);
            if (g_stop.load(std::memory_order_acquire)) break;
            for (int i = 0; i < pagetex::kDuiSlots; ++i) {
                Picture& p = pictures[i];
                Wanted a;
                bool changed = false;
                AcquireSRWLockExclusive(&g_lock);
                const bool again = std::exchange(g_wanted[i].again, false);
                if (g_wanted[i].gen != p.gen) {
                    a = g_wanted[i];
                    changed = true;
                }
                ReleaseSRWLockExclusive(&g_lock);
                if (changed) {
                    p.open(a);
                    if (!a.frameEvent.empty() && a.frameEvent != frameName) {
                        if (frame) CloseHandle(frame);
                        frame = OpenEventA(SYNCHRONIZE, FALSE, a.frameEvent.c_str());
                        frameName = frame ? a.frameEvent : std::string();
                        if (!frame) nuisurf::note("dui: cannot open " + a.frameEvent + " (error " + std::to_string(GetLastError()) + ")");
                    }
                }
                const bool fresh = p.take();
                if (p.have && (fresh || again)) pagetex::feed(pagetex::kSlots + i, p.bits(), p.w, p.h);
            }
        }
        for (Picture& p : pictures) p.close();
        if (frame) CloseHandle(frame);
    }
    g_done.store(true, std::memory_order_release);
    return 0;
}

void change(int index, const std::string& section, uint32_t w, uint32_t h, const std::string& frameEvent) {
    if (index < 0 || index >= pagetex::kDuiSlots) return;
    AcquireSRWLockExclusive(&g_lock);
    Wanted& a = g_wanted[index];
    a.section = section;
    a.frameEvent = frameEvent;
    a.w = w;
    a.h = h;
    if (++a.gen == 0) a.gen = 1;
    a.again = false;
    ReleaseSRWLockExclusive(&g_lock);
    if (g_wake) SetEvent(g_wake);
}

}  // namespace

void open(int index, const std::string& section, uint32_t w, uint32_t h, const std::string& frameEvent) {
    if (!g_wake) g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_wake) return;
    change(index, section, w, h, frameEvent);
    if (!g_thread) g_thread = CreateThread(nullptr, 0, threadMain, nullptr, 0, nullptr);
    if (!g_thread) nuisurf::note("dui: cannot start the pictures' thread (error " + std::to_string(GetLastError()) + ")");
}

void close(int index) { change(index, std::string(), 0, 0, std::string()); }

void again(int index) {
    if (index < 0 || index >= pagetex::kDuiSlots || !g_wake) return;
    AcquireSRWLockExclusive(&g_lock);
    g_wanted[index].again = true;
    ReleaseSRWLockExclusive(&g_lock);
    SetEvent(g_wake);
}

void stop() {
    g_stop.store(true, std::memory_order_release);
    if (!g_thread) return;
    SetEvent(g_wake);
    // As nuisurf::stop(): the thread takes no loader lock before it is done, so waiting in DllMain cannot deadlock.
    for (int i = 0; i < 1000 && !g_done.load(std::memory_order_acquire); ++i) Sleep(1);
    Sleep(10);
}

}  // namespace duisurf
