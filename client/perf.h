// perf.h: the performance overlays, as FiveM's. Each is on or off from F8 (its name, or the Overlays menu), until the
// game closes:
//
// - cl_drawperf: a strip in the top left corner: frames a second, ping, packets lost, processor, graphics card, its
//   temperature and its memory.
// - perfgraph: the last minute of this PC's: frames, processor, graphics card, temperature, memory.
// - netgraph: the last minute of the connection: ping, jitter, packets lost, what comes in and goes out.
//
// While one that shows the network is on, the client pings five times a second instead of once, so a loss of 1% can be
// seen; the shared clock still takes only the usual ones (perfstats.h).
//
// Included by vimp.cpp before console.h (perfdraw.h and sysperf.h at its top).
#pragma once

namespace perf {

bool g_strip = false, g_graph = false, g_net = false;
perfstats::Series g_fps, g_cpu, g_gpu, g_temp, g_vram, g_ping, g_jitter, g_loss, g_in, g_out;
sysperf::Reading g_sys;
float g_packetsIn = 0, g_packetsOut = 0;  // a second

void sample(uint64_t now) {
    static uint64_t last = 0, seen = 0;
    static int frames = 0;
    static uint64_t in = 0, out = 0, inN = 0, outN = 0;
    const bool resumed = !seen || now - seen > 3000;  // just turned on (again), or the game stood still
    seen = now;
    ++frames;
    if (!resumed && now - last < perfstats::kStepMs) return;
    const uint64_t bi = g_traffic.in, bo = g_traffic.out, ni = g_traffic.inN, no = g_traffic.outN;
    g_sys = sysperf::latest();
    if (resumed) {
        for (auto* s : {&g_fps, &g_cpu, &g_gpu, &g_temp, &g_vram, &g_ping, &g_jitter, &g_loss, &g_in, &g_out}) s->v.clear();
    } else {
        const float secs = static_cast<float>(now - last) / 1000.0f;
        g_fps.push(static_cast<float>(frames) / secs);
        g_cpu.push(g_sys.cpu);
        g_gpu.push(g_sys.gpu);
        g_temp.push(g_sys.gpuTemp);
        g_vram.push(g_sys.vramUsed);
        const bool joined = g_myId >= 0;
        {
            std::lock_guard<std::mutex> l(g_pingMu);
            g_ping.push(joined ? static_cast<float>(g_pings.rtt) : -1);
            g_jitter.push(joined ? g_pings.jitter : -1);
            g_loss.push(joined ? g_pings.loss(now) : -1);
        }
        g_in.push(static_cast<float>(bi - in) / 1024 / secs);
        g_out.push(static_cast<float>(bo - out) / 1024 / secs);
        g_packetsIn = static_cast<float>(ni - inN) / secs;
        g_packetsOut = static_cast<float>(no - outN) / secs;
    }
    last = now;
    frames = 0;
    in = bi, out = bo, inN = ni, outN = no;
}

std::string vramText() {
    if (g_sys.vramUsed < 0 || g_sys.vramTotal <= 0) return "-";
    char b[48];
    snprintf(b, sizeof b, "%.1f / %.0f GB", g_sys.vramUsed, g_sys.vramTotal);
    return b;
}

std::string rateText(float kb, float packets) {
    if (kb < 0) return "-";
    char b[64];
    snprintf(b, sizeof b, "%.1f KB/s · %.0f packets/s", kb, packets);
    return b;
}

// `consoleH`: where the F8 console ends while it is open (0: closed); the overlays go under it.
void frame(uint64_t now, float consoleH) {
    using namespace kit;
    using perfstats::ceiling;
    using perfstats::say;
    g_morePings = g_strip || g_net;
    if (!g_strip && !g_graph && !g_net) return;
    sample(now);
    const float fps = g_fps.last(), ping = g_ping.last(), loss = g_loss.last();
    float y = consoleH > 0 ? consoleH + u(12) : u(16);
    if (g_strip && consoleH <= 0)
        y = perfStrip({{"FPS", say(fps, "%.0f"), fps < 0 ? kMist2 : fps >= 50 ? kSand : fps >= 30 ? kWarn : kDanger},
                       {"PING", say(ping, "%.0f ms"), highIsBad(ping, 100, 200)},
                       {"LOSS", say(loss, "%.0f%%"), highIsBad(loss, 1, 5)},
                       {"CPU", say(g_sys.cpu, "%.0f%%"), highIsBad(g_sys.cpu, 85, 95)},
                       {"GPU", say(g_sys.gpu, "%.0f%%"), g_sys.gpu < 0 ? kMist2 : kSand},
                       {"GPU TEMP", say(g_sys.gpuTemp, "%.0f°C"), highIsBad(g_sys.gpuTemp, 80, 88)},
                       {"VRAM", vramText(), g_sys.vramUsed < 0 ? kMist2 : kSand}}) +
            u(12);
    float x = u(16);
    if (g_graph) {
        graphPanel(x, y, "PERFORMANCE",
                   {{"FPS", say(fps, "%.0f"), &g_fps, ceiling(g_fps.peak(), 50), kSun},
                    {"CPU", say(g_sys.cpu, "%.0f%%"), &g_cpu, 100, kAqua},
                    {"GPU", say(g_sys.gpu, "%.0f%%"), &g_gpu, 100, kAqua},
                    {"GPU TEMPERATURE", say(g_sys.gpuTemp, "%.0f°C"), &g_temp, 100, kSunset},
                    {"VRAM", vramText(), &g_vram, std::max(g_sys.vramTotal, 1.0f), kAqua}});
        x += graphPanelWidth() + u(12);
    }
    if (g_net)
        graphPanel(x, y, "NETWORK",
                   {{"PING", say(ping, "%.0f ms"), &g_ping, ceiling(g_ping.peak(), 50), kSun},
                    {"JITTER", say(g_jitter.last(), "%.1f ms"), &g_jitter, ceiling(g_jitter.peak(), 10), kAqua},
                    {"PACKET LOSS", say(loss, "%.1f%%"), &g_loss, ceiling(g_loss.peak(), 10), kDanger},
                    {"IN", rateText(g_in.last(), g_packetsIn), &g_in, ceiling(g_in.peak(), 5), kAqua},
                    {"OUT", rateText(g_out.last(), g_packetsOut), &g_out, ceiling(g_out.peak(), 5), kAqua}});
}

}  // namespace perf
