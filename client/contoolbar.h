// Local F8 toolbar state and geometry, independent of Win32 and the game.
#pragma once
#include <algorithm>
#include <cstring>

namespace contoolbar {

// A command that ends in a space is one to finish: it goes to the entry line instead of running.
// `check`: an on/off option, drawn with a mark while it is on.
struct Item { const char* label; const char* command; bool check = false; };
struct Menu { const char* label; const Item* items; int count; };
inline constexpr Item overlays[] = {{"Draw FPS", "cl_drawfps", true},
                                    {"Draw performance", "cl_drawperf", true},
                                    {"Performance graphs", "perfgraph", true},
                                    {"Network graphs", "netgraph", true},
                                    {"Resource monitor", "resmon", true}};
inline constexpr Item launch[] = {{"Connect to a server...", "connect "},
                                  {"Disconnect", "disconnect"},
                                  {"Network latency", "ping"}};
inline constexpr Item quit[] = {{"Quit game...", nullptr}};
inline constexpr Item confirm[] = {{"Cancel", nullptr}, {"Quit game", "quit"}};
inline constexpr Item tools[] = {{"NUI DevTools", "nui_devtools"},
                                 {"NUI performance trace", "nui_profile"},
                                 {"Record 300 frames of scripts", "profiler record 300"},
                                 {"View the recording", "profiler view"},
                                 {"Show client log", "console_log toggle", true},
                                 {"Open client log", "open_log"},
                                 {"Filter the lines...", "filter "},
                                 {"Clear console", "clear"},
                                 {"List commands", "cmdlist"}};
inline constexpr Item game[] = {{"Debug overlay", "debug", true},
                                {"Prompt logging", "prompt_debug", true},
                                {"Key binds", "bind"},
                                {"Bind a key...", "bind keyboard "},
                                {"Settings", "settings"}};
template <int N> constexpr Menu menuOf(const char* label, const Item (&items)[N]) { return {label, items, N}; }
// FiveM's order.
inline constexpr Menu menus[] = {menuOf("Overlays", overlays), menuOf("Launch", launch), menuOf("Quit", quit),
                                 menuOf("Tools", tools), menuOf("Game", game)};
inline constexpr int menuCount = static_cast<int>(sizeof(menus) / sizeof(menus[0]));
inline constexpr int quitMenu = 2;

// Whether a menu command is one to finish by typing.
inline bool unfinished(const char* command) { return command && *command && command[std::strlen(command) - 1] == ' '; }

struct Bounds {
    float x = 0, y = 0, w = 0, h = 0;
    bool has(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

// The bar's and the open menu's rectangles. `cell`: the width of one letter (the console's face has one for all), made
// smaller when the bar would not fit.
struct Layout {
    float x, y, width, row, cell;
    Layout(float x_, float y_, float w, float row_, float cell_) : x(x_), y(y_), width(w), row(row_), cell(cell_) {
        cell = std::min(cell, w / static_cast<float>(letters(menuCount)));
    }
    static int letters(int before) {
        int n = 0;
        for (int i = 0; i < before; ++i) n += length(menus[i].label) + 2;
        return n;
    }
    static int length(const char* s) { return s ? static_cast<int>(std::strlen(s)) : 0; }
    Bounds header(int i) const {
        return {x + static_cast<float>(letters(i)) * cell, y, static_cast<float>(length(menus[i].label) + 2) * cell, row};
    }
    // Room for the mark, the label, and the command on the right.
    float popup(int m) const {
        int most = 0;
        const Item* items = menus[m].items;
        for (int i = 0; i < menus[m].count; ++i) most = std::max(most, length(items[i].label) + length(items[i].command) + 8);
        return std::min(width, static_cast<float>(std::max(most, 24)) * cell);
    }
    Bounds entry(int m, int i) const {
        const float w = popup(m);
        return {std::min(header(m).x, x + width - w), y + row * static_cast<float>(i + 1), w, row};
    }
};

// Where the toolbar's pointer is, in pixels of the game's client area. Windows' cursor while the game shows it. A game
// that steers the camera hides it and may hold it in place: then the raw motion kept from the game moves ours, or, when
// none comes that way, the steps Windows' cursor makes.
struct Pointer {
    float x = 0, y = 0;
    int osX = 0, osY = 0;
    bool placed = false, raw = false;
    void reset() { placed = raw = false; }
    void step(int ox, int oy, bool visible, int dx, int dy, float w, float h) {
        const bool osMoved = placed && (ox != osX || oy != osY), rawMoved = dx || dy;
        if (!placed || (visible && (osMoved || !rawMoved))) {
            x = static_cast<float>(ox);
            y = static_cast<float>(oy);
        } else if (rawMoved) {
            raw = true;
            x += dx;
            y += dy;
        } else if (!raw && osMoved) {
            x += ox - osX;
            y += oy - osY;
        }
        if (!visible) {  // ours cannot leave the game; Windows' can
            x = std::clamp(x, 0.0f, std::max(0.0f, w - 1));
            y = std::clamp(y, 0.0f, std::max(0.0f, h - 1));
        }
        osX = ox;
        osY = oy;
        placed = true;
    }
};

struct State {
    int menu = -1;
    int row = 0;
    bool confirming = false;
    int pressed = -1;
    bool wasDown = false;
    float lastX = -1, lastY = -1;

    int count() const { return menu < 0 ? 0 : confirming ? 2 : menus[menu].count; }
    const Item& item(int i) const { return confirming ? confirm[i] : menus[menu].items[i]; }

    void select(int i) { menu = i; row = 0; confirming = false; pressed = -1; }
    void hide() { select(-1); pressed = -1; }
    void reset() { hide(); wasDown = true; } // Opening while held cannot activate a menu item.
    void nextMenu(int step) {
        select(menu < 0 ? (step < 0 ? menuCount - 1 : 0) : (menu + step + menuCount) % menuCount);
    }
    void nextRow(int step) {
        const int n = count();
        if (n) row = (row + step + n) % n;
    }
    const char* activate() {
        if (menu < 0) return nullptr;
        if (menu == quitMenu && !confirming) {
            confirming = true;
            row = 0;  // Keyboard Enter again defaults to Cancel.
            return nullptr;
        }
        const char* command = item(row).command;
        hide();
        return command;
    }
    int hit(const Layout& l, float x, float y) const {
        for (int i = 0; i < menuCount; ++i)
            if (l.header(i).has(x, y)) return i;
        for (int i = 0; i < count(); ++i)
            if (l.entry(menu, i).has(x, y)) return menuCount + i;
        return -1;
    }
    const char* pointer(const Layout& l, float x, float y, bool down, bool valid) {
        if (!valid) { pressed = -1; wasDown = down; return nullptr; }
        const bool moved = x != lastX || y != lastY;
        lastX = x;
        lastY = y;
        if (moved && !down && menu >= 0) {  // with a menu open, the one pointed at opens and its row lights
            const int at = hit(l, x, y);
            if (at >= menuCount) row = at - menuCount;
            else if (at >= 0 && at != menu) select(at);
        }
        const int over = hit(l, x, y);
        if (down && !wasDown) {
            pressed = over;
            if (over < 0 && menu >= 0) hide();  // a click outside closes it
        }
        const bool released = !down && wasDown && pressed >= 0 && pressed == over;
        if (!down) pressed = -1;
        wasDown = down;
        if (!released) return nullptr;
        if (over < menuCount) {
            select(menu == over ? -1 : over);
            return nullptr;
        }
        row = over - menuCount;
        return activate();
    }
};

}  // namespace contoolbar
