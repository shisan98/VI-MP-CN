// launcherpage.cpp: the launcher's page in the game (launcherpage.h): its program, the pipes and when it shows.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "launcherpage.h"

#include "launcherline.h"
#include "nui_surface.h"
#include "serverlist.h"

#include <cstdlib>
#include <utility>
#include <vector>

namespace launcherpage {
namespace {

// The program says `fail` when it has no picture after 10 s: this is for one that says nothing.
constexpr uint64_t kOpenMs = 14000;

HANDLE g_proc = nullptr, g_in = nullptr, g_out = nullptr;  // the program; what it reads; what it writes
std::string g_read;           // of a line not whole yet
State g_state = State::Closed;
bool g_havePicture = false;   // it announced one: it can be shown at once
bool g_broken = false;        // it could not be shown once: not tried again in this session
int g_key = 0;
uint64_t g_openedAt = 0;
std::string g_joining;        // why the page's Connect failed, to say in step()
void (*g_log)(const char*) = nullptr;

void log(const std::string& s) {
    if (g_log) g_log(("launcher in the game: " + s).c_str());
}

std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

void drop(HANDLE& h) {
    if (h) CloseHandle(h);
    h = nullptr;
}

// Its input ends, so it ends by itself; one that hangs is ended.
void end() {
    drop(g_in);
    drop(g_out);
    if (g_proc && WaitForSingleObject(g_proc, 0) == WAIT_TIMEOUT) TerminateProcess(g_proc, 0);
    drop(g_proc);
    g_read.clear();
    g_havePicture = false;
}

bool start(const std::wstring& exe, const std::string& server) {
    // The program's ends of the pipes are the only handles it gets (PROC_THREAD_ATTRIBUTE_HANDLE_LIST), and ours are
    // inherited by nobody: another program started by the game cannot hold them open, nor read them.
    HANDLE childIn = nullptr, childOut = nullptr;
    if (!CreatePipe(&childIn, &g_in, nullptr, 0) || !CreatePipe(&g_out, &childOut, nullptr, 1 << 16)) {
        drop(childIn);
        return end(), false;
    }
    SetHandleInformation(childIn, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    SetHandleInformation(childOut, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    HANDLE both[2] = {childIn, childOut};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<uint8_t> memory(size);
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = childIn;
    si.StartupInfo.hStdOutput = childOut;
    std::wstring line = serverlist::quoteArg(exe) + L" ingame --pid " + std::to_wstring(GetCurrentProcessId());
    if (!server.empty()) line += L" --server " + serverlist::quoteArg(widen(server));
    PROCESS_INFORMATION pi{};
    BOOL ok = FALSE;
    if (InitializeProcThreadAttributeList(attrs, 1, 0, &size)) {
        si.lpAttributeList = attrs;
        ok = UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, both, sizeof both, nullptr, nullptr) &&
             CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                            nullptr, &si.StartupInfo, &pi);
        const DWORD error = GetLastError();
        DeleteProcThreadAttributeList(attrs);
        if (!ok) log("vimp.exe did not start (error " + std::to_string(error) + ")");
    }
    drop(childIn);
    drop(childOut);
    if (!ok) return end(), false;
    CloseHandle(pi.hThread);
    g_proc = pi.hProcess;
    return true;
}

void say(const std::vector<std::string>& words) {
    if (!g_in) return;
    const std::string text = launcherline::make(words);
    DWORD wrote = 0;
    WriteFile(g_in, text.data(), static_cast<DWORD>(text.size()), &wrote, nullptr);  // one that is gone: step() sees it
}

}  // namespace

void joinFailed(const std::string& why) { say({"join_failed", why}); }

namespace {
void hide() {
    if (g_state == State::Closed) return;
    g_state = State::Closed;
    nuisurf::showLauncher(false);
    say({"close"});
}

void show() {
    g_state = State::Open;
    nuisurf::showLauncher(true, g_key);
}

void heard(const std::vector<std::string>& w, Step& out) {
    const std::string& cmd = w[0];
    if (cmd == "surface" && w.size() >= 7) {
        const unsigned long width = strtoul(w[2].c_str(), nullptr, 10), height = strtoul(w[3].c_str(), nullptr, 10);
        if (!width || !height || width > 16384 || height > 16384) return;
        g_havePicture = nuisurf::open(w[1].c_str(), width, height, w[4].c_str(), w[5].c_str(), w[6].c_str(), nuisurf::Source::Launcher);
        if (!g_havePicture) out.failed = "its picture cannot be opened";
        else if (g_state == State::Opening) show();
    } else if (cmd == "close") {
        out.closed = out.closed || g_state != State::Closed;
    } else if (cmd == "fail") {
        out.failed = w.size() > 1 ? w[1] : "vimp.exe says nothing more";
    } else if (cmd == "join" && w.size() >= 6) {
        // Only from the page the player is looking at: closed while the server's files came, it is a no.
        if (g_state == State::Open) out.join = Join{w[1], w[2], w[3], w[5], w[4] == "1"};
        else joinFailed("VI:MP was closed before the game restarted.");
    } else if (cmd == "log" && w.size() > 1) {
        log(w[1]);
    }
}

}  // namespace

State state() { return g_state; }

bool open(const std::wstring& exe, const std::string& server, int closeKey, uint64_t now, void (*logFn)(const char*)) {
    g_log = logFn;
    if (g_state != State::Closed) return true;
    std::string why;
    if (g_broken || exe.empty() || nuisurf::failed(why)) return false;
    if (!g_proc && !start(exe, server)) return g_broken = true, false;
    g_key = closeKey;
    g_openedAt = now;
    g_state = State::Opening;
    say({"open"});
    if (g_havePicture) show();  // the one it had, until the next
    return true;
}

void close() { hide(); }

Step step(uint64_t now) {
    Step out;
    if (!g_proc) return out;
    if (nuisurf::takeLauncherKey()) out.closed = g_state == State::Open;
    DWORD waiting = 0;
    while (out.failed.empty() && PeekNamedPipe(g_out, nullptr, 0, nullptr, &waiting, nullptr) && waiting) {
        char buf[4096];
        DWORD got = 0;
        if (!ReadFile(g_out, buf, waiting < sizeof buf ? waiting : sizeof buf, &got, nullptr) || !got) break;
        g_read.append(buf, got);
        for (size_t at; (at = g_read.find('\n')) != std::string::npos;) {
            const std::vector<std::string> words = launcherline::parse(g_read.substr(0, at));
            g_read.erase(0, at + 1);
            if (!words.empty()) heard(words, out);
        }
        if (g_read.size() > (1u << 16)) g_read.clear();
    }
    nuisurf::takeLog(g_log);  // offline, and without a page of a resource, nobody else does
    std::string why;
    if (nuisurf::launcherLost(why)) {
        g_havePicture = false;
        if (g_state != State::Closed) out.failed = why;
    }
    if (nuisurf::failed(why)) out.failed = why;
    if (out.failed.empty() && WaitForSingleObject(g_proc, 0) == WAIT_OBJECT_0) {
        DWORD code = 0;
        GetExitCodeProcess(g_proc, &code);
        out.failed = "vimp.exe ended (code " + std::to_string(code) + ")";
        // It worked before: a new one is started the next time.
        if (g_havePicture) {
            log(out.failed);
            const bool was = g_state != State::Closed;
            hide();
            end();
            out = {};
            out.closed = was;
            return out;
        }
    }
    if (out.failed.empty() && g_state == State::Opening && now - g_openedAt > kOpenMs) out.failed = "no picture of the page";
    if (!out.failed.empty()) {
        log("not available: " + out.failed);
        const bool was = g_state != State::Closed;
        hide();
        end();
        g_broken = true;
        if (!was) out.failed.clear();  // nobody was waiting for it
        out.closed = false;
        out.join.reset();
        return out;
    }
    if (out.closed) hide();
    return out;
}

void shutdown() {
    g_state = State::Closed;
    end();
}

}  // namespace launcherpage
