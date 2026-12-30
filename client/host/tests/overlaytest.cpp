// Renders a sample draw list through the overlay's own paint code into a PNG,
// without the game: rects, text, an image (both sizes), and notifications.
// Then the same list without Direct2D (paintSoft), as on a Mac, checked and kept as <out.png>.gdi.png.
//   host_overlay_test.exe <image file> <out.png>
#include "../overlay.cpp"

#include <cstdarg>

namespace vimp::host {

void hostLog(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

const std::wstring& hostDir() {
    static std::wstring d = L".";
    return d;
}

bool savePng(IWICImagingFactory* wic, IWICBitmapSource* from, const std::wstring& path) {
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    return SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
           SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
           SUCCEEDED(enc->Initialize(stream, WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) &&
           SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->WriteSource(from, nullptr)) &&
           SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
}

// The draw list of run() painted in memory: its colours, its text and its images are there, and a repaint of one part
// changes nothing.
bool softTest(IWICImagingFactory* wic, int w, int h, const std::wstring& out) {
    std::vector<uint32_t> bits(static_cast<size_t>(w) * h, 0xDEADBEEF);
    const Canvas c{bits.data(), w, h};
    SoftText text;
    paintSoft(c, {0, 0, w, h}, text, wic, g_building);
    const uint32_t empty = premultiplied(0x30405080);
    // How many pixels of a box (as shares of the picture) are not the plain background.
    auto drawn = [&](float x0, float y0, float x1, float y1) {
        int n = 0;
        for (int y = static_cast<int>(y0 * h); y < static_cast<int>(y1 * h); y++)
            for (int x = static_cast<int>(x0 * w); x < static_cast<int>(x1 * w); x++) n += bits[y * w + x] != empty;
        return n;
    };
    bool ok = true;
    auto check = [&](bool good, const char* what) {
        if (!good) printf("FAIL without Direct2D: %s\n", what);
        ok = ok && good;
    };
    check(premultiplied(0xFF8000FF) == 0xFFFF8000 && premultiplied(0xFFFFFF00) == 0, "colours");
    check(bits[h * w - 1] == empty, "the full rectangle reaches the last pixel");
    check(drawn(0.03f, 0.05f, 0.20f, 0.10f) > 200, "text on the left");
    check(drawn(0.20f, 0.12f, 0.25f, 0.17f) > 50 && drawn(0.25f, 0.12f, 0.30f, 0.17f) > 50, "centred text on both sides");
    check(drawn(0.35f, 0.65f, 0.45f, 0.70f) > 100 && drawn(0.46f, 0.65f, 0.54f, 0.70f) == 0, "fixed-width text ends where it should");
    check(drawn(0.55f, 0.05f, 0.95f, 0.50f) > 1000, "an image with its own shape");
    check(drawn(0.55f, 0.55f, 0.75f, 0.70f) > 1000, "a stretched image");
    check(drawn(0.40f, 0.20f, 0.50f, 0.60f) == 0, "nothing where nothing is drawn");
    const std::vector<uint32_t> whole = bits;
    paintSoft(c, {40, 40, 700, 400}, text, wic, g_building);
    check(bits == whole, "a repaint of one part gives the same picture");

    IWICBitmap* picture = nullptr;
    check(SUCCEEDED(wic->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppPBGRA, w * 4, w * h * 4,
                                                reinterpret_cast<BYTE*>(bits.data()), &picture)) &&
              savePng(wic, picture, out),
          "the picture is saved");
    printf("%s: drawn without Direct2D\n", ok ? "PASS" : "FAIL");
    return ok;
}

int run(int argc, wchar_t** argv) {
    if (argc < 3) { fprintf(stderr, "usage: overlaytest <image> <out.png>\n"); return 2; }
    const int w = 1280, h = 720;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* wic = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
        fprintf(stderr, "no WIC\n");
        return 2;
    }

    char path[MAX_PATH * 3];
    WideCharToMultiByte(CP_UTF8, 0, argv[1], -1, path, sizeof(path), nullptr, nullptr);
    overlayBeginFrame();
    drawRect(0, 0, 1, 1, 0x30405080);  // stands in for the game
    int tex = loadTexture(path);
    drawImage(tex, 0.55f, 0.05f, 0.40f, 0, 1.f);         // aspect kept
    drawImage(tex, 0.55f, 0.55f, 0.20f, 0.15f, 0.5f);    // stretched, half opacity
    drawImage(loadTexture("no-such-file.png"), 0, 0, 1, 1, 1.f);  // -1: draws nothing
    drawText("drawText left", 0.03f, 0.05f, 0.04f, 0xFFFFFFFF, 0);
    drawText("centre", 0.25f, 0.12f, 0.04f, 0x2EE6D6FF, 1);
    drawText("fixed", 0.45f, 0.65f, 0.04f, 0xFFFFFFFF, 2 | kMonoText);
    showNotification("First notification");
    showNotification("Second notification");
    showNotification("Native count done: see vimp-trace.log");
    overlayToasts();

    const bool soft = softTest(wic, w, h, std::wstring(argv[2]) + L".gdi.png");

    ID2D1Factory* d2d = nullptr;
    IDWriteFactory* dw = nullptr;
    IWICBitmap* target = nullptr;
    ID2D1RenderTarget* rt = nullptr;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(&dw))) ||
        FAILED(wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &target)) ||
        FAILED(d2d->CreateWicBitmapRenderTarget(
            target, D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                                 D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)),
            &rt))) {
        fprintf(stderr, "no Direct2D\n");
        return 2;
    }

    rt->BeginDraw();
    paint(rt, dw, wic, g_building, w, h, 0, 0);
    HRESULT hr = rt->EndDraw();

    const bool ok = SUCCEEDED(hr) && tex == 0 && savePng(wic, target, argv[2]);
    printf("%s: %zu items, texture %d\n", ok ? "PASS" : "FAIL", g_building.size(), tex);
    return ok && soft ? 0 : 1;
}

}  // namespace vimp::host

int wmain(int argc, wchar_t** argv) { return vimp::host::run(argc, argv); }
