#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace gamehud {

enum class Pack : uint8_t { Hud, Navigation, Notifications, Progress, Controls };
constexpr int kPackCount = 5;
constexpr const char* kPackConvar[kPackCount] = {
    "vimp_game_hud", "vimp_game_navigation", "vimp_game_notifications", "vimp_game_progress", "vimp_game_controls",
};

constexpr uint32_t kBuild = 1794606036u;
constexpr uintptr_t kProfileHolder = 0x0AAD3CE0;
constexpr uintptr_t kSettingsGetter = 0x05073A10;
constexpr size_t kGetterSlot = 9;
constexpr uintptr_t kSettingsAt = 0x848;
constexpr size_t kSettingsSize = 0x800;
constexpr uint8_t kMaxValue = 3;

struct Setting {
    uint16_t at;
    uint8_t off;
    Pack pack;
};
constexpr Setting kSettings[] = {
    {0x318, 0, Pack::Hud},            // Player & vehicle status: player vitals
    {0x319, 0, Pack::Hud},            // Player & vehicle status: wanted stars
    {0x31A, 0, Pack::Hud},            // Player & vehicle status: alert indicators
    {0x31B, 0, Pack::Hud},            // Player & vehicle status: money
    {0x31C, 0, Pack::Hud},            // Player & vehicle status: vehicle name and state
    {0x36C, 0, Pack::Hud},            // Combat: weapon preview
    {0x36D, 0, Pack::Hud},            // Combat: ammo
    {0x36E, 0, Pack::Hud},            // Combat: threat indicators
    {0x36F, 0, Pack::Hud},            // Combat: damage zone highlights
    {0x330, 2, Pack::Navigation},     // Navigation: minimap
    {0x334, 2, Pack::Navigation},     // Navigation: compass
    {0x340, 2, Pack::Navigation},     // Navigation: GPS direction indicators
    {0x348, 1, Pack::Navigation},     // Navigation: in-world markers
    {0x3F4, 2, Pack::Navigation},     // Navigation: door indicators
    {0x3FC, 0, Pack::Navigation},     // Navigation: interaction indicators
    {0x371, 0, Pack::Notifications},  // HUD notifications: area discovery
    {0x372, 0, Pack::Notifications},  // HUD notifications: area name
    {0x373, 0, Pack::Notifications},  // HUD notifications: street names
    {0x374, 0, Pack::Notifications},  // HUD notifications: news feed
    {0x375, 0, Pack::Notifications},  // HUD notifications: criminal profile
    {0x376, 0, Pack::Notifications},  // HUD notifications: relationship
    {0x377, 0, Pack::Notifications},  // HUD notifications: help messages
    {0x378, 0, Pack::Notifications},  // HUD notifications: tips and reminders
    {0x379, 0, Pack::Notifications},  // HUD notifications: objective
    {0x37A, 0, Pack::Notifications},  // HUD notifications: mission updates
    {0x37B, 0, Pack::Notifications},  // HUD notifications: phone notifications
    {0x37C, 0, Pack::Progress},       // Progression notifications, with all of its sub-options
    {0x3D8, 0, Pack::Progress},       // Activities: mini scoreboard
    {0x3D9, 0, Pack::Progress},       // Activities: center messages
    {0x3DA, 0, Pack::Progress},       // Activities: timer and activity stats
    {0x3F1, 0, Pack::Controls},       // Controls: in-game controls
    {0x3F0, 0, Pack::Controls},       // Controls: mini-game interface
    {0x3F2, 0, Pack::Controls},       // Controls: bottom-right interactions
    {0x3FD, 0, Pack::Controls},       // Controls: persistent controls
};
constexpr size_t kCount = sizeof(kSettings) / sizeof(kSettings[0]);

constexpr uint8_t bit(Pack p) { return static_cast<uint8_t>(1u << static_cast<int>(p)); }

inline size_t countOff(uint8_t packsOff) {
    size_t n = 0;
    for (const Setting& s : kSettings)
        if (packsOff & bit(s.pack)) ++n;
    return n;
}

struct Hold {
    bool held[kCount] = {};
    uint8_t before[kCount] = {};

    bool any() const {
        for (bool h : held)
            if (h) return true;
        return false;
    }

    bool apply(uint8_t* settings, uint8_t packsOff) {
        for (const Setting& s : kSettings)
            if (settings[s.at] > kMaxValue) return false;
        for (size_t i = 0; i < kCount; ++i) {
            uint8_t& v = settings[kSettings[i].at];
            if (packsOff & bit(kSettings[i].pack)) {
                if (!held[i]) {
                    before[i] = v;
                    held[i] = true;
                }
                if (v != kSettings[i].off) v = kSettings[i].off;
            } else if (held[i]) {
                v = before[i];
                held[i] = false;
            }
        }
        return true;
    }
};

// The player's own values, kept in a file from the moment a server turns a setting off. The game may save its profile
// while we hold them (it does when it closes on such a server), and then the next start reads Off as the player's own.
// A value is dropped once a start finds the setting not Off, or once the player changes it while no server holds it.
struct Own {
    bool has[kCount] = {};
    uint8_t value[kCount] = {};

    bool any() const {
        for (bool h : has)
            if (h) return true;
        return false;
    }

    // One "<offset> <value>" line each, in hex.
    std::string text() const {
        std::string out;
        char line[16];
        for (size_t i = 0; i < kCount; ++i) {
            if (!has[i]) continue;
            std::snprintf(line, sizeof line, "%03X %X\n", static_cast<unsigned>(kSettings[i].at), static_cast<unsigned>(value[i]));
            out += line;
        }
        return out;
    }

    // Lines that are not a setting of ours, or whose value it cannot have, are skipped.
    void read(const std::string& from) {
        *this = Own{};
        for (size_t p = 0; p < from.size();) {
            size_t e = from.find('\n', p);
            if (e == std::string::npos) e = from.size();
            const std::string line = from.substr(p, e - p);
            p = e + 1;
            unsigned at = 0, v = 0;
            if (std::sscanf(line.c_str(), "%x %x", &at, &v) != 2 || v > kMaxValue) continue;
            for (size_t i = 0; i < kCount; ++i)
                if (kSettings[i].at == at && v != kSettings[i].off) {
                    has[i] = true;
                    value[i] = static_cast<uint8_t>(v);
                }
        }
    }

    // Once, before the first Hold::apply of a game: a setting saved as Off gets the player's value again. How many did.
    size_t giveBack(uint8_t* settings) {
        size_t n = 0;
        for (const Setting& s : kSettings)
            if (settings[s.at] > kMaxValue) return 0;
        for (size_t i = 0; i < kCount; ++i) {
            if (!has[i]) continue;
            uint8_t& v = settings[kSettings[i].at];
            if (v == kSettings[i].off) {
                v = value[i];
                ++n;
            } else {
                has[i] = false;  // the game did not save ours
            }
        }
        return n;
    }

    // After every Hold::apply.
    void follow(const uint8_t* settings, const Hold& hold) {
        for (size_t i = 0; i < kCount; ++i) {
            if (hold.held[i]) {
                has[i] = hold.before[i] != kSettings[i].off;
                value[i] = has[i] ? hold.before[i] : 0;
            } else if (has[i] && settings[kSettings[i].at] != value[i]) {
                has[i] = false;  // changed by the player
            }
        }
    }
};

}
