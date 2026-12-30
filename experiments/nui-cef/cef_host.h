#pragma once
// ABI v1 between the sandboxed CEF bootstrap DLL and the Windows Rust NUI runtime.
// All strings are UTF-8, NUL terminated unless paired with a length. All borrowed
// arguments (including frame pixels) expire when the call returns.
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// V2 added the shared-texture and media fields at the end of VimpCefHostOptionsV1, and the request's headers.
enum { VIMP_CEF_ABI_V1 = 2 };
typedef struct VimpCefHost VimpCefHost;

// Rust callbacks run on CEF threads and must be nonblocking, thread-safe and must not unwind.
// Request runs on a CEF worker thread; call reply exactly once, before returning or later from any thread (a raw NUI
// callback answers when the game does). To decline a recognized route, reply 404. Headers use literal
// "Name: value\r\n" lines, the request's too; body is copied by the receiver.
typedef void (*VimpCefReply)(void* reply_ctx, int status, const char* reason,
                            const char* headers, const uint8_t* bytes, size_t size);
typedef struct VimpCefCallbacksV1 {
    void* user;
    void (*paint)(void*, const uint8_t* premul_bgra, int width, int height);
    void (*request)(void*, const char* url, const char* method, const char* origin,
                    const char* range, const uint8_t* body, size_t body_size, const char* headers,
                    VimpCefReply reply, void* reply_ctx);
    void (*message)(void*, const char* json, size_t size);
    void (*state)(void*, int state); // 1 browser created, 2 root loaded; -1 failed, -2 renderer gone
    void (*log)(void*, int severity, const char* utf8);
} VimpCefCallbacksV1;

// Answers a media request: the CEF_MEDIA_PERMISSION_DEVICE_* bits allowed, 0 for none. Exactly once, any thread.
typedef void (*VimpCefMediaAnswer)(void* answer_ctx, uint32_t allowed);
typedef struct VimpCefHostOptionsV1 {
    VimpCefCallbacksV1 callbacks;
    void* parent_hwnd;            // borrowed; may be null for in-game shared BGRA mode
    int width_dip, height_dip;    // logical viewport in CSS/device independent pixels
    float scale;                 // device scale factor
    int frame_rate;              // 1..240
    int allow_devtools;          // local explicit opt-in only, no TCP
    // V2. Non-zero: Chromium draws into shared D3D11 textures (OnAcceleratedPaint) and `accelerated` gets each one
    // instead of `paint` getting pixels. The handle is valid only during the call (copy it on the GPU before
    // returning). kind 0: the view, 1: the popup (a <select> list), 2: no new texture, only the popup's place or
    // visibility changed. popup_* are in device pixels.
    int shared_texture;
    void (*accelerated)(void*, void* handle, int kind, int width, int height, int popup_x, int popup_y,
                        int popup_w, int popup_h, int popup_visible);
    // V2. A resource's iframe (its `name`, its origin) asks for the microphone (1) and/or the webcam (2). Null: refused.
    void (*media)(void*, const char* frame_name, const char* origin, uint32_t wanted, VimpCefMediaAnswer answer,
                  void* answer_ctx);
} VimpCefHostOptionsV1;

enum VimpCefInputKind {
    VIMP_CEF_MOUSE_MOVE, VIMP_CEF_MOUSE_LEAVE, VIMP_CEF_MOUSE_DOWN, VIMP_CEF_MOUSE_UP,
    VIMP_CEF_MOUSE_WHEEL, VIMP_CEF_KEY_DOWN, VIMP_CEF_KEY_UP, VIMP_CEF_KEY_CHAR
};
enum VimpCefModifiers { // matches CEF event flags; do not pass VIMP ring raw modifiers
    VIMP_CEF_SHIFT = 2, VIMP_CEF_CTRL = 4, VIMP_CEF_ALT = 8,
    VIMP_CEF_LEFT = 16, VIMP_CEF_MIDDLE = 32, VIMP_CEF_RIGHT = 64,
    VIMP_CEF_META = 128, VIMP_CEF_KEYPAD = 512
};
typedef struct VimpCefInputV1 {
    int kind;
    int x, y;                    // DIPs
    int a, b;                    // click: button (0=L, 1=M, 2=R), count; wheel: delta X, Y;
                                 // key: Windows virtual-key/wchar, native lParam
    uint32_t modifiers;
    int system_key;              // Win32 WM_SYSKEY* / WM_SYSCHAR
} VimpCefInputV1;

typedef struct VimpCefApiV1 {
    uint32_t version;
    uint32_t size;
    VimpCefHost* (*create)(const VimpCefHostOptionsV1*);
    int (*post_json)(VimpCefHost*, const char*, size_t);
    int (*resize)(VimpCefHost*, int width_dip, int height_dip, float scale);
    int (*hidden)(VimpCefHost*, int);
    int (*focus)(VimpCefHost*, int);
    int (*input)(VimpCefHost*, const VimpCefInputV1*);
    int (*devtools)(VimpCefHost*);
    int (*close)(VimpCefHost*);  // consumes on success; on failure keep handle for retry
    int (*game)(VimpCefHost*, uint32_t pid);  // whose window the pages are drawn in: DevTools picks elements there
} VimpCefApiV1;

#ifdef __cplusplus
}
// Provided by cef_host.cpp for C++ bootstrap only (not directly called by Rust).
#include "include/cef_app.h"
CefRefPtr<CefApp> VimpCefApp();
const VimpCefApiV1* VimpCefApi();
bool VimpCefAllBrowsersClosed();
#endif
