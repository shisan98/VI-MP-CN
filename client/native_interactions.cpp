// Literal UTF-8 labels, input overrides, built-in prompt hiding, and 3D list menu items for GTA VI.
#include "native_interactions.h"
#include "native_blip_names.h"

#include <windows.h>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace native_interactions {
namespace {

constexpr uint32_t kBuild = 1794606036u;
constexpr uintptr_t kLock        = 0x4B40;
constexpr uintptr_t kUnlock      = 0x4D9DAB0;
constexpr uintptr_t kGuard       = 0xAAD44E0;
constexpr uintptr_t kApplyText   = 0x20F48D0;
constexpr uintptr_t kActionPool  = 0xA9B3F48;
constexpr uintptr_t kUiAppInit   = 0x4EC8B40;
constexpr uintptr_t kListMgrGet  = 0x4C2BA0;
constexpr uintptr_t kListInsert  = 0x225E620;

constexpr uint32_t kHideBits = (1u << 5) | (1u << 28);  // _INHIBIT_INTERACTION | _SET_PLAYER_ACTION_PAUSED

uintptr_t g_base = 0;  // 0: off (another build, or a call faulted)

// What resources changed in the game's own actions, to put it back.
struct Input {
    int handle;
    uint16_t was1, was2, set1, set2;
    std::string resource;  // the last one that set it
};
struct Hidden {
    uint32_t index;  // slot of the pool; the handle and the name say whether it is still the same action
    int handle;
    uint32_t name, bits;  // the bits we turned on
};
struct Hider {
    uint32_t name;
    std::string resource;
};
std::vector<Input> g_inputs;
std::vector<Hidden> g_hidden;
std::vector<Hider> g_hiders;

// Called from inside __try, where a function cannot hold C++ objects of its own.
void noteHidden(uint32_t index, int handle, uint32_t name, uint32_t bits) {
    for (Hidden& h : g_hidden) {
        if (h.index != index) continue;
        if (h.handle == handle && h.name == name) h.bits |= bits;
        else h = {index, handle, name, bits};
        return;
    }
    g_hidden.push_back({index, handle, name, bits});
}

template <size_t N>
bool matches(uintptr_t image, uintptr_t offset, const char (&bytes)[N]) {
    __try {
        return !memcmp(reinterpret_cast<const void*>(image + offset), bytes, N - 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

const char* submitLabel(int actionHandle, const char* text) {
    using Lock  = void (*)(void*);
    using Apply = void (*)(int, const char*);
    void* guard = reinterpret_cast<void*>(g_base + kGuard);
    __try {
        reinterpret_cast<Lock>(g_base + kLock)(guard);
        __try {
            reinterpret_cast<Apply>(g_base + kApplyText)(actionHandle, text);
        } __finally {
            reinterpret_cast<Lock>(g_base + kUnlock)(guard);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_base = 0;
        return "game_fault";
    }
    return nullptr;
}

const char* insertListItemRaw(const char* text, bool b1, bool b2, bool b3, int index) {
    using Lock    = void (*)(void*);
    using UiInit  = void (*)();
    using MgrGet  = void* (*)();
    using Insert  = void (*)(void*, const char*, uint8_t, uint8_t, uint8_t, int);
    void* guard = reinterpret_cast<void*>(g_base + kGuard);
    __try {
        reinterpret_cast<Lock>(g_base + kLock)(guard);
        __try {
            reinterpret_cast<UiInit>(g_base + kUiAppInit)();  // makes sure the UI app system is up
            void* mgr = reinterpret_cast<MgrGet>(g_base + kListMgrGet)();
            if (!mgr) return "no_list_mgr";
            reinterpret_cast<Insert>(g_base + kListInsert)(
                mgr, text, b1 ? 1 : 0, b2 ? 1 : 0, b3 ? 1 : 0, index);
        } __finally {
            reinterpret_cast<Lock>(g_base + kUnlock)(guard);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_base = 0;
        return "game_fault";
    }
    return nullptr;
}

uint8_t* findActionSlotRaw(int actionHandle) {
    uint8_t* pool = *reinterpret_cast<uint8_t**>(g_base + kActionPool);
    if (!pool) return nullptr;
    uint8_t* items = *reinterpret_cast<uint8_t**>(pool + 0x0);
    uint32_t stride = *reinterpret_cast<const uint32_t*>(pool + 0x8);
    uint32_t maxN = *reinterpret_cast<const uint32_t*>(pool + 0xC);
    if (!items || stride < 0x300 || stride > 0x2000 || maxN == 0 || maxN > 32768) return nullptr;
    for (uint32_t i = 0; i < maxN; ++i) {
        uint8_t* a = items + static_cast<size_t>(i) * stride;
        if (*reinterpret_cast<const int*>(a + 0x248) == actionHandle) return a;
    }
    return nullptr;
}

bool getActionInputRaw(int actionHandle, uint16_t& id1, uint16_t& id2) {
    __try {
        uint8_t* a = findActionSlotRaw(actionHandle);
        if (!a) return false;
        id1 = *reinterpret_cast<const uint16_t*>(a + 0x2E8);
        id2 = *reinterpret_cast<const uint16_t*>(a + 0x2EA);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_base = 0;
        return false;
    }
}

const char* setActionInputRaw(int actionHandle, uint16_t id1, uint16_t id2) {
    using Lock = void (*)(void*);
    void* guard = reinterpret_cast<void*>(g_base + kGuard);
    __try {
        reinterpret_cast<Lock>(g_base + kLock)(guard);
        __try {
            uint8_t* a = findActionSlotRaw(actionHandle);
            if (!a) return "not_found";
            *reinterpret_cast<uint16_t*>(a + 0x2E8) = id1;
            *reinterpret_cast<uint16_t*>(a + 0x2EA) = id2;
        } __finally {
            reinterpret_cast<Lock>(g_base + kUnlock)(guard);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_base = 0;
        return "game_fault";
    }
    return nullptr;
}

int setActionsByNameHiddenRaw(uint32_t nameHash, bool hidden) {
    using Lock = void (*)(void*);
    void* guard = reinterpret_cast<void*>(g_base + kGuard);
    int updated = 0;
    __try {
        reinterpret_cast<Lock>(g_base + kLock)(guard);
        __try {
            uint8_t* pool = *reinterpret_cast<uint8_t**>(g_base + kActionPool);
            if (!pool) return 0;
            uint8_t* items = *reinterpret_cast<uint8_t**>(pool + 0x0);
            uint32_t stride = *reinterpret_cast<const uint32_t*>(pool + 0x8);
            uint32_t maxN = *reinterpret_cast<const uint32_t*>(pool + 0xC);
            if (!items || stride < 0x300 || stride > 0x2000 || maxN == 0 || maxN > 32768) return 0;
            for (uint32_t i = 0; i < maxN; ++i) {
                uint8_t* a = items + static_cast<size_t>(i) * stride;
                if (*reinterpret_cast<const uint32_t*>(a + 0x24) == nameHash) {
                    uint32_t& flags = *reinterpret_cast<uint32_t*>(a + 0x8C);
                    if (hidden) {
                        if (const uint32_t bits = kHideBits & ~flags) {
                            noteHidden(i, *reinterpret_cast<const int*>(a + 0x248), nameHash, bits);
                            flags |= bits;
                        }
                    } else {
                        flags &= ~kHideBits;
                    }
                    ++updated;
                }
            }
        } __finally {
            reinterpret_cast<Lock>(g_base + kUnlock)(guard);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_base = 0;
        return -1;
    }
    return updated;
}

// Turns off the bits we turned on, in the actions named `nameHash` that are still in their slot.
void showRaw(const Hidden* list, size_t count, uint32_t nameHash) {
    using Lock = void (*)(void*);
    void* guard = reinterpret_cast<void*>(g_base + kGuard);
    __try {
        reinterpret_cast<Lock>(g_base + kLock)(guard);
        __try {
            uint8_t* pool = *reinterpret_cast<uint8_t**>(g_base + kActionPool);
            if (!pool) return;
            uint8_t* items = *reinterpret_cast<uint8_t**>(pool + 0x0);
            uint32_t stride = *reinterpret_cast<const uint32_t*>(pool + 0x8);
            uint32_t maxN = *reinterpret_cast<const uint32_t*>(pool + 0xC);
            if (!items || stride < 0x300 || stride > 0x2000) return;
            for (size_t i = 0; i < count; ++i) {
                if (list[i].name != nameHash || list[i].index >= maxN) continue;
                uint8_t* a = items + static_cast<size_t>(list[i].index) * stride;
                if (*reinterpret_cast<const uint32_t*>(a + 0x24) != nameHash ||
                    *reinterpret_cast<const int*>(a + 0x248) != list[i].handle) continue;
                *reinterpret_cast<uint32_t*>(a + 0x8C) &= ~list[i].bits;
            }
        } __finally {
            reinterpret_cast<Lock>(g_base + kUnlock)(guard);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_base = 0;
    }
}

void forgetHidden(uint32_t nameHash) {
    g_hidden.erase(std::remove_if(g_hidden.begin(), g_hidden.end(), [&](const Hidden& h) { return h.name == nameHash; }),
                   g_hidden.end());
}

}  // namespace

const char* init(uintptr_t image, uint32_t build) {
    g_base = 0;
    if (!image || build != kBuild) return "unsupported game build";
    if (!matches(image, kLock,       "\x41\x57\x41\x56\x56\x57\x55\x53\x48\x83\xEC\x28")) return "lock at 0x4B40";
    if (!matches(image, kUnlock,     "\x48\x8B\x01\xFF\x49\x10\x75\x2A\x49\xB8"))         return "unlock at 0x4D9DAB0";
    if (!matches(image, kApplyText,  "\x41\x56\x56\x57\x53\x48\x83\xEC\x38\x48\x89\xD3")) return "applyText at 0x20F48D0";
    if (!matches(image, kUiAppInit,  "\xE9\x1B\x00\x00\x00\xCC\xCC\xCC\xCC\xCC\xCC\xCC"))   return "uiAppInit at 0x4EC8B40";
    if (!matches(image, kListMgrGet, "\x48\x8B\x05\x41\x5F\x03\x07\xC3"))                 return "listMgrGet at 0x4C2BA0";
    if (!matches(image, kListInsert, "\x41\x57\x41\x56\x41\x54\x56\x57\x55\x53\x48\x83")) return "listInsert at 0x225E620";
    g_base = image;
    return nullptr;
}

const char* setLabelText(int actionHandle, const char* text, size_t length) {
    if (actionHandle <= 0) return "invalid_handle";
    if (!native_blip_names::validText(text, length)) return "invalid_text";
    if (!g_base) return "unsupported";
    char buf[65] = {};
    memcpy(buf, text, length);
    return submitLabel(actionHandle, buf);
}

const char* insertListMenuItem(const char* text, size_t length, bool b1, bool b2, bool b3, int index) {
    if (!native_blip_names::validText(text, length)) return "invalid_text";
    if (!g_base) return "unsupported";
    char buf[65] = {};
    memcpy(buf, text, length);
    return insertListItemRaw(buf, b1, b2, b3, index);
}

bool getActionInput(int actionHandle, uint16_t& id1, uint16_t& id2) {
    if (actionHandle <= 0 || !g_base) return false;
    return getActionInputRaw(actionHandle, id1, id2);
}

const char* setActionInput(const char* resource, int actionHandle, uint16_t id1, uint16_t id2) {
    if (actionHandle <= 0) return "invalid_handle";
    if (!g_base) return "unsupported";
    uint16_t was1 = 0, was2 = 0;
    if (!getActionInputRaw(actionHandle, was1, was2)) return g_base ? "not_found" : "game_fault";
    if (const char* error = setActionInputRaw(actionHandle, id1, id2)) return error;
    auto it = std::find_if(g_inputs.begin(), g_inputs.end(), [&](const Input& i) { return i.handle == actionHandle; });
    if (it == g_inputs.end()) {
        g_inputs.push_back({actionHandle, was1, was2, id1, id2, resource});
    } else {
        // Not what we set last: the game changed it since, so that is what goes back.
        if (was1 != it->set1 || was2 != it->set2) it->was1 = was1, it->was2 = was2;
        it->set1 = id1, it->set2 = id2;
        it->resource = resource;
    }
    return nullptr;
}

int setActionsByNameHidden(const char* resource, uint32_t nameHash, bool hidden) {
    if (nameHash == 0 || !g_base) return -1;
    const int updated = setActionsByNameHiddenRaw(nameHash, hidden);
    if (updated < 0) return updated;
    if (hidden) {
        const bool known = std::any_of(g_hiders.begin(), g_hiders.end(),
                                       [&](const Hider& h) { return h.name == nameHash && h.resource == resource; });
        if (!known) g_hiders.push_back({nameHash, resource});
    } else {  // shown for everyone, as asked
        g_hiders.erase(std::remove_if(g_hiders.begin(), g_hiders.end(), [&](const Hider& h) { return h.name == nameHash; }),
                       g_hiders.end());
        forgetHidden(nameHash);
    }
    return updated;
}

void resourceStopped(const char* resource) {
    for (auto it = g_inputs.begin(); it != g_inputs.end();) {
        if (it->resource != resource) {
            ++it;
            continue;
        }
        uint16_t id1 = 0, id2 = 0;
        if (g_base && getActionInputRaw(it->handle, id1, id2) && id1 == it->set1 && id2 == it->set2)
            setActionInputRaw(it->handle, it->was1, it->was2);
        it = g_inputs.erase(it);
    }
    std::vector<uint32_t> names;
    for (auto it = g_hiders.begin(); it != g_hiders.end();) {
        if (it->resource != resource) {
            ++it;
            continue;
        }
        names.push_back(it->name);
        it = g_hiders.erase(it);
    }
    for (uint32_t name : names) {
        if (std::any_of(g_hiders.begin(), g_hiders.end(), [&](const Hider& h) { return h.name == name; })) continue;
        if (g_base) showRaw(g_hidden.data(), g_hidden.size(), name);
        forgetHidden(name);
    }
}

}  // namespace native_interactions
