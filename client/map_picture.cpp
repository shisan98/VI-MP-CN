// Resource pictures on the pause map's tabs, for game build 1.0.2.1. The texture store layout, the insertion and the
// picture gate come from VISE by letilav0 (core/src/game_ui.cpp at 7dfdc11b, MIT, third_party/vise_map/LICENSE).
#include "map_picture.h"
#include "map_hooks.h"
#include "mapper.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>

namespace map_picture {
namespace {
using namespace std::string_view_literals;
using Address = uintptr_t;

constexpr uint32_t kBuild = 1794606036u;
constexpr Address kStore = 0xAB42E88, kStoreClass = 0x61CF7C0;
constexpr Address kLock = 0x4B40, kUnlock = 0x4D9DAB0, kUiLock = 0xAAD44E0;
constexpr Address kAllocate = 0x4F97130, kCreateTexture = 0x34BEB0, kReleaseTexture = 0x4FB0380;
constexpr Address kMakeDictionary = 0x1D5A370, kAddTexture = 0x5C061F0;
constexpr Address kRegister = 0x1D5A3E0, kKeyExists = 0x1D5A310, kFind = 0x1A2FED0;
constexpr Address kAsset = 0x4037A10, kReady = 0x13B8A20, kSize = 0x15BE960;
constexpr uint32_t kNoSlot = 0x3FFFFF;

// 14 bytes are read by the game. All of them are written here: bit 1 of the last one limits the formats.
struct TextureDesc {
    uint16_t width, height, mips = 1;
    uint8_t unknown6 = 1, format = DXGI_FORMAT_R8G8B8A8_UNORM, unknown8 = 0xFF, unknown9 = 0, unknown10 = 1;
    uint8_t unknown11 = 0, flags12 = 0, flags13 = 0, padding[2]{};
};
static_assert(sizeof(TextureDesc) == 16 && offsetof(TextureDesc, flags13) == 0xD);
struct TextureSource {
    const void* pixels;
    uint64_t size, reserved[3]{};
};
static_assert(sizeof(TextureSource) == 40);

// Written on the script thread, read by the UI threads. An entry never changes once it is counted.
struct Entry {
    uint64_t key = 0, digest = 0;
    uint32_t name = 0;
};
Entry entries[kCapacity];
std::atomic<uint32_t> count{0};
std::atomic<bool> ready{false};
Address base = 0;
void (*writeLine)(const char*) = nullptr;
std::atomic<void*> assetNext{}, sizeNext{}, readyNext[3]{};

template <class Fn> Fn game(Address rva) noexcept { return reinterpret_cast<Fn>(base + rva); }
template <class T> T at(Address p) noexcept { return *reinterpret_cast<const T*>(p); }

void disable(const char* reason) noexcept {
    if (ready.exchange(false) && writeLine) writeLine(reason);
}

const Entry* find(uint64_t key) noexcept {
    if (!key || !ready.load(std::memory_order_acquire)) return nullptr;
    const uint32_t n = count.load(std::memory_order_acquire);
    for (uint32_t i = 0; i < n; ++i)
        if (entries[i].key == key) return &entries[i];
    return nullptr;
}

// ---- What the sidebar asks. These run on the game's UI threads, for every picture it draws.

void* storePicture(Address context, Address data, const float* place, const Entry& e) noexcept {
    __try {
        const auto renderer = at<void*>(context + 0x18);
        if (!renderer) return nullptr;
        alignas(16) float rect[4];
        std::memcpy(rect, place, sizeof rect);
        using Find = void* (*)(void*, uint32_t, uint64_t, uint32_t, const void*);
        return game<Find>(kFind)(renderer, at<uint32_t>(data + 0x10), e.key, e.name, rect);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        disable("map tab pictures disabled after a fault at 0x1A2FED0");
        return nullptr;
    }
}

void* onAsset(void* context, void* data, uint64_t key, void* place) noexcept {
    if (context && data && place)
        if (const Entry* e = find(key))
            if (void* image = storePicture(reinterpret_cast<Address>(context), reinterpret_cast<Address>(data),
                                           static_cast<const float*>(place), *e))
                return image;
    using Asset = void* (*)(void*, void*, uint64_t, void*);
    return reinterpret_cast<Asset>(assetNext.load())(context, data, key, place);
}

uint64_t keyOf(const void* reference) noexcept {
    __try {
        return at<uint64_t>(reinterpret_cast<Address>(reference) + 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

template <unsigned site> uint8_t onReady(const void* reference) noexcept {
    if (reference && count.load(std::memory_order_relaxed) && find(keyOf(reference))) return 1;
    return reinterpret_cast<uint8_t (*)(const void*)>(readyNext[site].load())(reference);
}

void onSize(float* out, uint64_t key) noexcept {
    if (out && find(key)) {
        out[0] = out[1] = static_cast<float>(kSide);
        return;
    }
    reinterpret_cast<void (*)(float*, uint64_t)>(sizeNext.load())(out, key);
}

// ---- Putting a picture in the store, on the script thread.

void dropDictionary(uint8_t* dictionary) noexcept {
    if (InterlockedDecrement(reinterpret_cast<volatile LONG*>(dictionary + 0x18)) != 0) return;
    const auto table = at<Address>(reinterpret_cast<Address>(dictionary));
    at<void (*)(void*, int)>(table)(dictionary, 1);
}

// Holds the scripts' UI lock. Null on success.
const char* insertLocked(uint64_t key, uint32_t name, const uint8_t* pixels, std::size_t bytes) noexcept {
    void* store = reinterpret_cast<void*>(base + kStore);
    if (at<Address>(base + kStore) != base + kStoreClass) return "picture_unavailable";
    // The key comes from the pixels, so what an earlier vimp.dll left in the store is this same picture.
    if (game<bool (*)(void*, uint64_t)>(kKeyExists)(store, key)) return nullptr;

    TextureDesc desc{};
    desc.width = desc.height = static_cast<uint16_t>(kSide);
    TextureSource source{pixels, bytes};
    uint8_t extra[0x30]{};
    using Create = void* (*)(uint64_t, const void*, uint32_t, uint32_t, const void*, uint32_t, uint8_t, void*,
                             uint64_t, void*);
    void* texture = game<Create>(kCreateTexture)(0, &desc, 0, 2, &source, 8, 0, extra, 0, nullptr);
    if (!texture) return "picture_refused";

    const auto releaseTexture = game<void (*)(void*)>(kReleaseTexture);
    auto* dictionary = static_cast<uint8_t*>(game<void* (*)(uint64_t)>(kAllocate)(0x40));
    if (!dictionary) {
        releaseTexture(texture);
        return "picture_refused";
    }
    game<void* (*)(void*)>(kMakeDictionary)(dictionary);
    if (!game<bool (*)(void*, uint32_t, void*)>(kAddTexture)(dictionary, name, texture)) {
        dropDictionary(dictionary);
        releaseTexture(texture);
        return "picture_refused";
    }
    uint32_t slot = kNoSlot;
    game<void (*)(void*, uint32_t*, uint64_t, void*)>(kRegister)(&store, &slot, key, dictionary);
    if (slot == kNoSlot) {
        dropDictionary(dictionary);  // It owns the texture by now.
        return "picture_refused";
    }
    return nullptr;
}

const char* insert(uint64_t key, uint32_t name, const uint8_t* pixels, std::size_t bytes) noexcept {
    using Lock = void (*)(void*);
    void* lock = reinterpret_cast<void*>(base + kUiLock);
    const char* why = "picture_refused";
    __try {
        game<Lock>(kLock)(lock);
        __try {
            why = insertLocked(key, name, pixels, bytes);
        } __finally {
            game<Lock>(kUnlock)(lock);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        disable("map tab pictures disabled after a fault while adding one");
        return "picture_unavailable";
    }
    return why;
}

// ---- The file.

bool decode(std::string_view png, std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> pixels;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<char*>(png.data())),
                                            static_cast<DWORD>(png.size()))) ||
        FAILED(factory->CreateDecoder(GUID_ContainerFormatPng, nullptr, &decoder)) ||
        FAILED(decoder->Initialize(stream.Get(), WICDecodeMetadataCacheOnDemand)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&w, &h)) || !w || !h || w > kMaxSide ||
        h > kMaxSide || FAILED(factory->CreateFormatConverter(&pixels)) ||
        FAILED(pixels->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                  WICBitmapPaletteTypeCustom)))
        return false;
    rgba.resize(std::size_t(w) * h * 4);
    return SUCCEEDED(pixels->CopyPixels(nullptr, w * 4, static_cast<UINT>(rgba.size()), rgba.data()));
}

// WIC needs COM, and the script thread is the game's. Leave its apartment alone.
bool load(std::string_view png, std::vector<uint8_t>& out) {
    bool ok = false;
    std::thread([&] {
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
        try {
            std::vector<uint8_t> rgba;
            uint32_t w = 0, h = 0;
            ok = decode(png, rgba, w, h) && fit(rgba, w, h, out);
        } catch (...) {
            ok = false;
        }
        CoUninitialize();
    }).join();
    return ok;
}

uint32_t joaat(std::string_view text) noexcept {
    uint32_t h = 0;
    for (const char c : text) {
        h += static_cast<uint8_t>(c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    return h + (h << 15);
}

// ---- The build's checks.

struct Site {
    Address rva;
    std::string_view bytes;
};
bool matches(Address image, const Site& s) noexcept {
    __try {
        return std::memcmp(reinterpret_cast<const void*>(image + s.rva), s.bytes.data(), s.bytes.size()) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
constexpr Site kSites[] = {
    {kLock, "\x41\x57\x41\x56\x56\x57\x55\x53\x48\x83\xEC\x28\x8B\x69\x1C"sv},
    {kUnlock, "\x48\x8B\x01\xFF\x49\x10\x75\x2A\x49\xB8\x00\x00\x00\x00\xFF\xFF"sv},
    {kAllocate, "\xBA\x10\x00\x00\x00\xE9"sv},
    {kCreateTexture, "\x41\x57\x41\x56\x41\x55\x41\x54\x56\x57\x55\x53\x48\x83\xEC\x68"sv},
    {kReleaseTexture, "\x56\x48\x83\xEC\x20\x66\xB8\xFF\xFF\x66\xF0\x0F\xC1\x41\x46"sv},
    {kMakeDictionary, "\x56\x48\x83\xEC\x20\x48\x89\xCE\xE8"sv},
    {kMakeDictionary + 0x2E, "\x48\x89\x46\x20\x89\x46\x28\x48\x89\x46\x30\x89\x46\x38"sv},
    {kAddTexture, "\x56\x57\x53\x48\x83\xEC\x30\x48\x89\xCF\x89\x54\x24\x24\x4C\x89\xC6\x48\x83\xC1\x20\x31\xDB\x0F\xB7\x47\x28"sv},
    {kAddTexture + 0x2B, "\x48\x83\xC7\x30\x4C\x8D\x44\x24\x28\x89\xDA\x48\x89\xF9\x49\x89\x30"sv},
    {kRegister, "\x41\x57\x41\x56\x56\x57\x55\x53\x48\x83\xEC\x28\x48\x89\xCF\x48\x8B\x09"sv},
    {kKeyExists, "\x44\x8B\x91\x98\x00\x00\x00\x49\x89\xD0\x48\x89\xD0\x31\xD2"sv},
    {kFind, "\x41\x56\x56\x57\x55\x53\x48\x83\xEC\x60"sv},
    {kReady, "\x41\x57\x41\x56\x41\x55\x41\x54\x56\x57\x53\x48\x83\xEC\x30\x4C\x8B\x79\x08"sv},
    {kSize, "\x56\x48\x83\xEC\x20\x48\xC7\x01\x00\x00\x00\x00\x48\x85\xD2"sv},
};
}  // namespace

const char* init(uintptr_t image, uint32_t build, void (*log)(const char*)) noexcept {
    if (ready) return nullptr;
    if (!image || build != kBuild) return "unsupported game build";
    static thread_local char message[80];
    for (const Site& s : kSites)
        if (!matches(image, s)) {
            std::snprintf(message, sizeof message, "unexpected instruction at 0x%X", static_cast<unsigned>(s.rva));
            return message;
        }
    base = image;
    writeLine = log;
    using namespace map_hooks;
    // Until `ready` is set, and for every key that is not ours, each of these only calls the game's function.
    constexpr auto asset = "\x41\x56\x56\x57\x53\x48\x83\xEC\x58\x48\x89\xCF\x4C\x89\xC1"sv;
    if (auto* why = detour(image, build, kAsset, asset, reinterpret_cast<void*>(onAsset), assetNext)) return why;
    if (auto* why = redirect(image, build, 0x13B88D7, kReady, reinterpret_cast<void*>(onReady<0>), readyNext[0])) return why;
    if (auto* why = redirect(image, build, 0x22CAD03, kReady, reinterpret_cast<void*>(onReady<1>), readyNext[1])) return why;
    if (auto* why = redirect(image, build, 0x173CB25, kReady, reinterpret_cast<void*>(onReady<2>), readyNext[2])) return why;
    if (auto* why = redirect(image, build, 0x15BE764, kSize, reinterpret_cast<void*>(onSize), sizeNext)) return why;
    ready.store(true, std::memory_order_release);
    return nullptr;
}

const char* add(std::string_view png, uint64_t& key) noexcept {
    if (!ready) return "picture_unavailable";
    if (png.empty() || png.size() > kMaxFile) return "invalid_picture";
    try {
        std::vector<uint8_t> pixels;
        if (!load(png, pixels)) return "invalid_picture";
        const uint64_t hash = digest(pixels);
        const uint32_t n = count.load(std::memory_order_relaxed);
        for (uint32_t i = 0; i < n; ++i)
            if (entries[i].digest == hash) return key = entries[i].key, nullptr;
        if (n == kCapacity) return "picture_limit";

        char name[40];
        std::snprintf(name, sizeof name, "vimp_map_tab_%016llx", static_cast<unsigned long long>(hash));
        const Entry e{mapper::name64(name), hash, joaat(name)};
        if (const char* why = insert(e.key, e.name, pixels.data(), pixels.size())) return why;
        entries[n] = e;
        count.store(n + 1, std::memory_order_release);
        key = e.key;
        return nullptr;
    } catch (...) {
        return "map_storage";
    }
}
}  // namespace map_picture
