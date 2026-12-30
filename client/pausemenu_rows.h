// pausemenu_rows.h: what the VI:MP entry of the game's pause menu holds (pausemenu.h), and what its entries do.
//
// Escape > VI:MP has two pages, in the game's own style:
// (Both hidden for now, kShowList: the menu has only the two entries further down.)
// - Servers: "Refresh the list", then the servers as the F2 menu lists them (lobby.h): the name, and the players and
//   ping on the right of it. Selecting one starts the game on it (lobby::join: vimp.exe checks first, then this game
//   closes and opens again on that server), at once, even under the menu. The list is the one read last; it is read again when it is a minute old,
//   and the menu shows it the next time it opens.
// - Settings: the everyday rows of the F2 menu (page 0 of settings.h), each a choice stepped with left and right.
//   A step is saved to vimp.ini as from F2, once the script thread runs again (offline: when the menu closes).
// In the main list itself, after VI:MP: Disconnect (only on a server: leaves it and stays in the game) and Quit the
// game. Each opens a page with one entry that does it, so a stray press does nothing; B or Escape goes back.
// The game rebuilds the pause menu each time it opens, so both show what is true then.
//
// The game's interface thread posts the events (event() below).
// Included by vimp.cpp inside its anonymous namespace, after settings.h (it uses lobby::, settings::, logf).
#pragma once

namespace pausemenu_rows {

namespace pm = modsdk::pause_menu;

constexpr size_t kServersPage = 0, kSettingsPage = 1;
// The VI:MP entry (Servers and Settings) is not shown for now: only Disconnect and Quit the game are. True brings it
// back as it was.
constexpr bool kShowList = false;
constexpr size_t kMostServers = 40;  // the game's list scrolls, but the layout grows with every entry

struct Built {
    std::vector<serverlist::Server> servers;  // entry i + 1 of Servers
    std::vector<int> opts;                    // entry i of Settings: an index into settings::opts()
    size_t leavePage = SIZE_MAX, quitPage = SIZE_MAX;  // Disconnect and Quit the game (SIZE_MAX: not there)
};

std::mutex g_mu;
Built g_built;                  // what the last pages built hold (the game shows those)
std::vector<pm::Event> g_queue;  // events not done yet
std::atomic<bool> g_onServer{false};  // on a server now (frame()): the menu has Disconnect
std::atomic<uint32_t> g_language{0};  // GET_CURRENT_LANGUAGE as last read (readLanguage)
// The game's own icons, in its pausemenu_textures (each has its _focus).
constexpr const char* kLeaveIcon = "index_personal";
constexpr const char* kQuitIcon = "index_quit";
std::atomic<bool> g_leave{false};     // Disconnect was picked: the script thread leaves (takeLeave)

// ASCII only: the game's menu font may lack "·".
std::string serverValue(const serverlist::Server& s) {
    if (!s.online) return "offline";
    std::string v = std::to_string(s.players) + "/" + std::to_string(s.max) + "   " + std::to_string(s.ping) + " ms";
    if (s.locked) v += "   password";
    if (!s.same) v += "   other version";
    return v;
}

// On the thread that reads the layout: reads what the menu shows, changes nothing of the game.
void listPages(std::vector<pm::Page>& all, Built& b) {
    pm::Page servers{"Servers", {}};
    {
        std::lock_guard<std::mutex> lk(lobby::g_mu);
        b.servers = lobby::g_list;
        pm::Entry refresh;
        refresh.label = lobby::g_reading ? "Reading the server list..." : "Refresh the list";
        servers.entries.push_back(refresh);
    }
    if (b.servers.size() > kMostServers) b.servers.resize(kMostServers);
    for (const auto& s : b.servers) {
        pm::Entry e;
        const bool here = lobby::onServer(s);
        e.label = serverlist::title(s) + "   " + (here ? std::string("you are here") : serverValue(s));
        servers.entries.push_back(e);
    }
    pm::Page prefs{"Settings", {}};
    for (int at : settings::rows(0)) {
        settings::Opt& o = settings::opts()[static_cast<size_t>(at)];
        if (o.meter || o.choices.empty()) continue;
        pm::Entry e;
        e.label = o.restart ? std::string(o.label) + " (restart)" : o.label;
        if (o.button) {
            e.label = std::string(o.label) + ": " + o.choices[0].label;
        } else {
            if (o.choices.size() < 2 || o.choices.size() > pm::kMostChoices) continue;
            e.kind = pm::Entry::Kind::Choice;
            for (const auto& c : o.choices) e.choices.push_back(c.label);
            e.index = settings::indexOf(o, o.get());
            e.wrap = true;  // as F2 steps them
        }
        prefs.entries.push_back(e);
        b.opts.push_back(at);
    }
    all = {servers, prefs};
}

std::vector<pm::Page> pages() {
    Built b;
    std::vector<pm::Page> all;
    if (kShowList) listPages(all, b);
    const auto ask = [&](const char* title, const char* yes, const char* icon) {
        pm::Entry e;
        e.label = yes;
        all.push_back(pm::Page{title, {e}, true, icon});
        return all.size() - 1;
    };
    const pausemenu_lang::Words& w = pausemenu_lang::wordsFor(pausemenu_lang::localeOf(g_language));
    if (g_onServer) b.leavePage = ask(w.disconnect, w.leaveYes, kLeaveIcon);
    b.quitPage = ask(w.quit, lobby::g_on ? w.quitUnsaved : w.quitYes, kQuitIcon);
    std::lock_guard<std::mutex> lk(g_mu);
    g_built = std::move(b);
    return all;
}

// On the game's interface thread. Offline no script runs while the pause menu is up, so the servers' rows act at
// once, from a thread of their own (they only start vimp.exe); the settings' steps wait for the script thread
// (frame(), when the menu closes offline, at once in a game), as F2's do: their set() may touch the game.
void event(const pm::Event& e) {
    // Disconnect and Quit first: with the list hidden they are the first pages.
    {
        std::unique_lock<std::mutex> lk(g_mu);
        if (e.page == g_built.leavePage || e.page == g_built.quitPage) {
            const bool quit = e.page == g_built.quitPage;
            lk.unlock();
            if (e.kind != pm::Event::Kind::Select) return;
            logf("pause menu: %s picked", quit ? "Quit the game" : "Disconnect");
            if (quit) closeGame("pause menu");  // here: offline no script runs under this menu
            else g_leave = true;
            return;
        }
    }
    if (!kShowList) return;
    if (e.page == kServersPage) {
        if (e.kind != pm::Event::Kind::Select) return;
        serverlist::Server pick;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            if (e.entry > g_built.servers.size()) return;
            if (e.entry > 0) pick = g_built.servers[e.entry - 1];
        }
        if (e.entry == 0) {
            logf("pause menu: Refresh the list");
            lobby::refresh();
            return;
        }
        if (pick.locked || lobby::onServer(pick)) {
            logf("pause menu: %s not joined from here (%s)", pick.addr.c_str(), pick.locked ? "password" : "you are on it");
            return;
        }
        // The game sends a select for each press: one pick at a time.
        static std::atomic<uint64_t> lastPick{0};
        const uint64_t t = GetTickCount64();
        uint64_t was = lastPick.load();
        if (lobby::g_starting || lobby::g_quitAt || (was && t - was < 3000) || !lastPick.compare_exchange_strong(was, t))
            return;
        logf("pause menu: %s picked", pick.addr.c_str());
        std::thread([pick] { lobby::join(pick); }).detach();
        return;
    }
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_queue.size() < 64) g_queue.push_back(e);
}

// Once after Disconnect was picked, on the script thread.
bool takeLeave() { return g_leave.exchange(false); }

// On the script thread: the game's language, which can change in its settings.
void readLanguage() {
    const uint32_t l = gta::invoke<uint32_t>(0x397CA033246E825Aull);  // GET_CURRENT_LANGUAGE
    if (g_language.exchange(l) == l) return;
    const std::string_view locale = pausemenu_lang::localeOf(l);
    logf("pause menu: the game's language is %.*s (0x%08X): entries in %s", static_cast<int>(locale.size()),
         locale.data(), l, pausemenu_lang::wordsFor(locale).language);
}

// Every frame, on the script thread.
void frame(uint64_t now) {
    static uint64_t nextLanguage = 0;
    if (now >= nextLanguage) {
        nextLanguage = now + 1000;
        readLanguage();
    }
    g_onServer = !lobby::g_on && !g_lost.dropped && g_myId >= 0;
    std::vector<pm::Event> todo;
    Built b;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g_queue.empty()) return;
        todo.swap(g_queue);
        b = g_built;
    }
    for (const pm::Event& e : todo) {
        if (e.page == kSettingsPage && e.entry < b.opts.size()) {
            settings::Opt& o = settings::opts()[static_cast<size_t>(b.opts[e.entry])];
            if (o.button ? e.kind == pm::Event::Kind::Select : e.kind == pm::Event::Kind::Adjust) {
                logf("pause menu: %s stepped %+d", o.key, o.button ? 1 : e.direction);
                settings::stepOpt(o, o.button ? 1 : e.direction);
            }
        }
    }
    (void)now;
}

// Once, when the plugin starts: the list is read early (vimp.exe servers), so the first Escape already has it.
void start() {
    readLanguage();
    pausemenu::Hooks h;
    h.pages = pages;
    h.event = event;
    if (pausemenu::start(reinterpret_cast<uintptr_t>(vimp::host::gameBase()),
                         ::vimp::gamehost::runtime_info().game_build_stamp(), [](const char* line) { logf("%s", line); },
                         std::move(h)) &&
        kShowList && !lobby::g_readAt)
        lobby::refresh();
}

// A list a minute old is read again while the pause menu is up, for the next time it opens.
void step(bool menuUp) {
    if (!kShowList || !pausemenu::on() || !menuUp) return;
    uint64_t t = GetTickCount64();
    if (!lobby::g_reading && (!lobby::g_readAt || t - lobby::g_readAt > 60000)) lobby::refresh();
}

}  // namespace pausemenu_rows
