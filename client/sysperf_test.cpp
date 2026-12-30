// sysperf_test: the processor's and graphics card's readings (sysperf.h) on this PC, with this program drawing a little
// so that Windows lists a card for it. A PC with no graphics card gives none: only wrong numbers fail.
#include "sysperf.h"

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <cstdio>

int main() {
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> a, b;
    if (SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) {
        CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_R8G8B8A8_UNORM, 2048, 2048, 1, 1, D3D11_BIND_RENDER_TARGET);
        dev->CreateTexture2D(&d, nullptr, &a);
        dev->CreateTexture2D(&d, nullptr, &b);
    }
    sysperf::Reading r;
    const ULONGLONG from = GetTickCount64();
    while (GetTickCount64() - from < 4000) {
        for (int i = 0; a && b && i < 20; ++i) ctx->CopyResource(a.Get(), b.Get());
        if (ctx) ctx->Flush();
        Sleep(10);
        r = sysperf::latest();
    }
    std::printf("cpu %.1f%%, gpu %.1f%%, %.1f C, vram %.2f GB ours, %.2f of %.2f GB in use\n", r.cpu, r.gpu, r.gpuTemp, r.vramGame,
                r.vramUsed, r.vramTotal);
    const auto in = [](float v, float lo, float hi) { return v == -1 || (v >= lo && v <= hi); };
    bool ok = r.cpu >= 0 && in(r.cpu, 0, 100) && in(r.gpu, 0, 100) && in(r.gpuTemp, 5, 120) && in(r.vramUsed, 0, 1024) &&
              in(r.vramTotal, 0, 1024);
    const ULONGLONG before = GetTickCount64();
    sysperf::stop();
    ok = ok && GetTickCount64() - before < 1000;
    std::printf(ok ? "ok\n" : "FAILED\n");
    return ok ? 0 : 1;
}
