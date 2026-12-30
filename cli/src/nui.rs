//! `vimp nui --port P --hwnd H --pid PID`: resource web pages (FiveM's NUI) over the game.
//!
//! vimp.dll starts this when a resource with a `ui_page` starts (client/nui.cpp). It is a borderless,
//! transparent, topmost WebView2 window kept on the game's client area. It has no owner (issue #83, as
//! ViceHook 0.3.4 did with its overlay): a window of this process owned by the game's window ties the input
//! of the two threads, and the game could be greyed out as "not responding" while the page window was busy.
//! Topmost keeps it above the game; it hides itself while the game is not the program in use (minimized, or
//! another program's window has the foreground: alt-tab), and it is raised back to the top only when another
//! program's topmost window covers it.
//!
//! Each resource's page runs as an iframe of one root page (`http://nui.localhost/`), served from memory
//! under its own FiveM-compatible origin `https://cfx-nui-<resource>/<file>` via WebView2's
//! `WebResourceRequested` interceptor (so root-relative URLs like `/assets/app.js`, isolated
//! `localStorage`/`IndexedDB`, secure-context APIs, cross-origin isolation from the root page and other
//! resources, and HTTP Range requests for `<audio>`/`<video>` all work like FiveM). `nui://<resource>/<file>`
//! URLs are rewritten to `https://cfx-nui-<resource>/<file>` in HTML, CSS, and at runtime by the injected
//! shim. `http://nui.localhost/<resource>/<file>` remains available as a fallback.
//!
//! Performance design:
//! - Resource files are stored as `Arc<[u8]>` in a case-folded `HashMap` (O(1) lookup, zero-copy serving),
//!   with HTML shim injection and CSS `nui://` rewriting pre-computed once on `TO_FILE`.
//! - Host -> root communication uses WebView2's `PostWebMessageAsJson` (`window.chrome.webview` message
//!   event) instead of `ExecuteScript`, avoiding V8 compilation and double-JSON escaping on every HUD tick.
//! - Messages sent before `ROOT` finishes loading wait in `pending_msgs` until `ROOT` posts `root_ready`.
//! - Resource iframes report readiness right after `DOMContentLoaded` (with `onload` as fallback) so slow
//!   external images/fonts do not stall queued `SendNUIMessage` delivery.
//! - When no resource or personal pages are active, the overlay window hides (`SW_HIDE`) so DWM does not
//!   composite an idle transparent layer over the game.
//!
//! The player's own pages (kind `page` from resources.vimp.app, client/personal.h) are iframes of the same
//! root, served from `http://personal.localhost/<name>/<file>`, sandboxed (scripts only: no forms, popups,
//! dialogs, top navigation, nor the root's or the resources' pages) and with a Content-Security-Policy that
//! lets them load only their own files: nothing from the internet, nothing sent anywhere. They never take the
//! mouse or the keyboard, have no callbacks, no `invokeNative`, and get only the client's fixed feed as
//! `message` events. The root and resource pages ignore messages from them.
//!
//! Links out: a resource page's `window.open(url)`, `<a target="_blank">`, or `invokeNative('openUrl', url)`
//! never opens a browser window of its own. An `https:`, `http:` or `discord:` address goes to Windows
//! (ShellExecute, as the launcher's links), so a `https://discord.gg/...` invite opens the Discord app if it
//! is installed, otherwise the browser; anything else is dropped. At most one address a second.
//!
//! In-game mode (`--surface`, always asked for by vimp.dll, cli/src/nui_surface.rs): the same window and pages,
//! but the window is kept off every monitor and never activated. Its picture is captured and handed to vimp.dll
//! through shared memory (announced with `FROM_SURFACE`), vimp.dll draws it in the game's window, and the game's
//! keys and mouse come back through a second shared section and go to the page with the DevTools protocol. The
//! game keeps the foreground the whole time.

use std::borrow::Cow;
use std::cell::RefCell;
use std::collections::{HashMap, HashSet};
use std::io::{Read, Write};
use std::net::{Shutdown, TcpStream};
use std::path::PathBuf;
use std::rc::Rc;
use std::sync::{atomic::{AtomicBool, AtomicU64, Ordering}, Arc, Mutex};
use std::time::Duration;

use tao::dpi::{PhysicalPosition, PhysicalSize};
use tao::event::{Event, WindowEvent};
use tao::event_loop::{ControlFlow, EventLoopBuilder};
use tao::platform::run_return::EventLoopExtRunReturn;
use tao::platform::windows::{WindowBuilderExtWindows, WindowExtWindows};
use tao::window::WindowBuilder;
use wry::http::{header::CONTENT_TYPE, Request, Response};
use wry::{WebContext, WebViewBuilder};

#[path = "nui_cef_bridge.rs"]
pub(crate) mod cef;
#[path = "nui_cef_input.rs"]
mod cef_input;
use cef_input::CefInput;
#[path = "nui_cef_trace.rs"]
mod native_trace;
#[path = "game_view.rs"]
mod game_view;
#[path = "dui.rs"]
mod dui;
#[path = "nui_media.rs"]
mod media;

// Frame kinds (client/nui.cpp has the same).
const TO_FILE: u8 = 1;
const TO_PAGE: u8 = 2;
const TO_DROP: u8 = 3;
const TO_MESSAGE: u8 = 4;
const TO_FOCUS: u8 = 5;
const TO_REPLY: u8 = 6;
// The player's own pages (client/nui.cpp has the same).
const TO_PFILE: u8 = 7;
const TO_PPAGE: u8 = 8;
const TO_PDROP: u8 = 9;
const TO_PMESSAGE: u8 = 12;
const FROM_CALL: u8 = 10;
const FROM_HELLO: u8 = 11;
const FROM_LOG: u8 = 13;
const FROM_CONSOLE: u8 = 17;
const TO_DEVTOOLS: u8 = 14;
// In-game mode only (`--surface`): the picture's section and the input ring (nui_surface.rs). Fields: picture
// section, width, height, frame event, input section, input event. An older client never passes `--surface`.
const FROM_SURFACE: u8 = 15;
// In-game mode only: vimp.dll cannot show the pictures or take the game's input (it says why in its log): back to
// the window over the game. No fields.
const TO_SURFACE_OFF: u8 = 16;
const TO_PROFILE: u8 = 17;
const FROM_REQUEST_SURFACE_OFF: u8 = 19;
const FROM_GAME_VIEW: u8 = 18;
const TO_ZINDEX: u8 = 19;
const TO_RAW_ROUTE: u8 = 20;
/// What to tell the server once the game's process is gone (goodbye.rs). Empty fields: nothing.
const TO_GOODBYE: u8 = 21;
// CreateDui (cli/src/dui.rs), numbers apart from the pages'.
const TO_DUI_OPEN: u8 = 50;
const TO_DUI_CLOSE: u8 = 51;
const TO_DUI_URL: u8 = 52;
const TO_DUI_MESSAGE: u8 = 53;
const TO_DUI_MOUSE: u8 = 54;
const FROM_DUI_SURFACE: u8 = 55;
const FROM_DUI_FAILED: u8 = 56;
// The microphone, the webcam and the local network (nui_media.rs). Ask: id, resource, `mic`, `cam` or `net`; answer: id, `1`/`0`; live: resource,
// microphone `1`/`0`, webcam `1`/`0`; revoke: resource, `mic`, `cam` or `net`.
const FROM_MEDIA_ASK: u8 = 40;
const TO_MEDIA_ANSWER: u8 = 41;
const FROM_MEDIA_LIVE: u8 = 42;
const TO_MEDIA_REVOKE: u8 = 43;
/// In-game mode: how long the capture may run, with a page shown, before its first picture; past it the window
/// mode takes over (vimp.dll has not heard FROM_SURFACE yet, so it is still in the window mode).
const FIRST_PICTURE_WAIT: Duration = Duration::from_secs(10);

/// Maximum incoming TCP frame size (64 MiB): guards against a corrupt length field causing an OOM.
const MAX_FRAME_BYTES: usize = 64 * 1024 * 1024;
const CFX_HOST_PREFIX: &str = "cfx-nui-";

#[repr(C)]
#[derive(Default)]
struct Rect {
    left: i32,
    top: i32,
    right: i32,
    bottom: i32,
}
#[repr(C)]
#[derive(Default)]
struct Point {
    x: i32,
    y: i32,
}

#[link(name = "user32")]
extern "system" {
    fn GetClientRect(hwnd: isize, r: *mut Rect) -> i32;
    fn ClientToScreen(hwnd: isize, p: *mut Point) -> i32;
    fn IsWindow(hwnd: isize) -> i32;
    fn IsIconic(hwnd: isize) -> i32;
    fn SetForegroundWindow(hwnd: isize) -> i32;
    fn SetLayeredWindowAttributes(hwnd: isize, key: u32, alpha: u8, flags: u32) -> i32;
    fn GetWindow(hwnd: isize, cmd: u32) -> isize;
    fn SetWindowPos(hwnd: isize, after: isize, x: i32, y: i32, cx: i32, cy: i32, flags: u32) -> i32;
    fn GetForegroundWindow() -> isize;
    fn GetWindowThreadProcessId(hwnd: isize, pid: *mut u32) -> u32;
    fn ShowWindow(hwnd: isize, cmd: i32) -> i32;
    fn GetWindowLongW(hwnd: isize, index: i32) -> i32;
    fn SetWindowLongW(hwnd: isize, index: i32, new_long: i32) -> i32;
    fn GetTopWindow(hwnd: isize) -> isize;
    fn IsWindowVisible(hwnd: isize) -> i32;
    fn GetWindowRect(hwnd: isize, r: *mut Rect) -> i32;
    fn GetClassNameW(hwnd: isize, name: *mut u16, max: i32) -> i32;
    fn GetSystemMetrics(index: i32) -> i32;
    fn MonitorFromWindow(hwnd: isize, flags: u32) -> isize;
    fn GetDoubleClickTime() -> u32;
}

#[link(name = "shcore")]
extern "system" {
    fn GetDpiForMonitor(monitor: isize, kind: u32, x: *mut u32, y: *mut u32) -> i32;
}

/// The scale of the monitor the game is on (what the page window had over the game in the window mode).
pub(crate) fn game_monitor_scale(game: isize) -> f64 {
    let (mut x, mut y) = (96u32, 96u32);
    // MONITOR_DEFAULTTONEAREST, MDT_EFFECTIVE_DPI
    let ok = unsafe { GetDpiForMonitor(MonitorFromWindow(game, 2), 0, &mut x, &mut y) } == 0;
    if ok && x >= 48 { x as f64 / 96.0 } else { 1.0 }
}

/// In-game mode: where the page window waits, right of every monitor (Windows.Graphics.Capture reads it there).
pub(crate) fn off_screen_x() -> i32 {
    // SM_XVIRTUALSCREEN + SM_CXVIRTUALSCREEN: the right edge of the desktop.
    unsafe { GetSystemMetrics(76) + GetSystemMetrics(78) + 64 }
}

#[link(name = "dwmapi")]
extern "system" {
    fn DwmGetWindowAttribute(hwnd: isize, attr: u32, value: *mut core::ffi::c_void, size: u32) -> i32;
}

#[link(name = "kernel32")]
extern "system" {
    fn OpenProcess(access: u32, inherit: i32, pid: u32) -> *mut core::ffi::c_void;
    fn WaitForSingleObject(h: *mut core::ffi::c_void, ms: u32) -> u32;
    fn CloseHandle(h: *mut core::ffi::c_void) -> i32;
}

const GW_HWNDNEXT: u32 = 2;
const GW_HWNDPREV: u32 = 3;
const GW_OWNER: u32 = 4;
const WS_EX_TOPMOST: i32 = 0x0008;
const WS_EX_TOOLWINDOW: i32 = 0x0000_0080;
const DWMWA_CLOAKED: u32 = 14;
const GWL_EXSTYLE: i32 = -20;
const WS_EX_NOACTIVATE: i32 = 0x0800_0000;
const HWND_TOPMOST: isize = -1;
const SW_HIDE: i32 = 0;
const SW_SHOWNOACTIVATE: i32 = 4;

/// Toggles `WS_EX_NOACTIVATE` so cursor-only `keepInput` clicks do not steal foreground keyboard focus.
pub(crate) fn set_no_activate(hwnd: isize, on: bool) {
    if hwnd == 0 {
        return;
    }
    unsafe {
        let ex = GetWindowLongW(hwnd, GWL_EXSTYLE);
        let want = if on { ex | WS_EX_NOACTIVATE } else { ex & !WS_EX_NOACTIVATE };
        if want != ex {
            SetWindowLongW(hwnd, GWL_EXSTYLE, want);
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
struct VisibilityInputs {
    any_page: bool,
    game_valid: bool,
    game_visible: bool,
    game_minimized: bool,
    game_cloaked: bool,
    game_has_area: bool,
    fg_is_zero: bool,
    fg_is_game: bool,
    fg_is_nui: bool,
    game_covered: bool,
}

/// Decides whether the NUI overlay may be shown. Any missing or obscured game state keeps it hidden so it
/// can never float over another program, desktop, or Alt+Tab switcher.
fn evaluate_visibility(v: VisibilityInputs) -> (bool, &'static str) {
    if !v.any_page {
        return (false, "no page is open");
    }
    if !v.game_valid {
        return (false, "no game window");
    }
    if !v.game_visible {
        return (false, "the game window is hidden");
    }
    if v.game_minimized {
        return (false, "the game is minimized");
    }
    if v.game_cloaked {
        return (false, "the game is on another desktop");
    }
    if !v.game_has_area {
        return (false, "the game window has no area");
    }
    if v.fg_is_zero {
        return (false, "no window is in front");
    }
    if v.fg_is_game {
        if v.game_covered {
            return (false, "another window covers the game");
        }
        return (true, "the game is in front");
    }
    if v.fg_is_nui {
        if v.game_covered {
            return (false, "another window covers the game");
        }
        return (true, "a page has the focus");
    }
    (false, "another program is in front")
}

fn is_cloaked(hwnd: isize) -> bool {
    let mut cloaked = 0u32;
    unsafe { DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &mut cloaked as *mut u32 as *mut _, 4) == 0 && cloaked != 0 }
}

/// Whether another program's non-topmost window sits above `game` in Z-order and overlaps its client area
/// (e.g. Discord or another app covering the game while NUI holds foreground focus).
fn game_covered_above(game: isize, game_pid: u32, o: &Rect) -> bool {
    if o.right <= o.left || o.bottom <= o.top {
        return true;
    }
    let own = std::process::id();
    unsafe {
        let mut h = GetWindow(game, GW_HWNDPREV);
        let mut n = 0;
        while h != 0 && n < 4096 {
            n += 1;
            let prev = GetWindow(h, GW_HWNDPREV);
            if IsWindowVisible(h) == 0 || IsIconic(h) != 0 {
                h = prev;
                continue;
            }
            if GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOPMOST != 0 {
                h = prev;
                continue;
            }
            let mut pid = 0u32;
            GetWindowThreadProcessId(h, &mut pid);
            if pid == own || pid == game_pid {
                h = prev;
                continue;
            }
            let cls = class_name(h);
            if matches!(cls.as_str(), "Progman" | "WorkerW" | "Shell_TrayWnd" | "Shell_SecondaryTrayWnd") {
                h = prev;
                continue;
            }
            if is_cloaked(h) {
                h = prev;
                continue;
            }
            let mut r = Rect::default();
            GetWindowRect(h, &mut r);
            if r.left.max(o.left) < r.right.min(o.right) && r.top.max(o.top) < r.bottom.min(o.bottom) {
                return true;
            }
            h = prev;
        }
    }
    false
}

/// Whether the game is the program in use right now: visible, unminimized, on the current desktop, with a
/// non-empty client area, and either the game or this NUI window has foreground without another window
/// covering the game.
fn game_in_use(any_page: bool, game: isize, game_pid: u32) -> (bool, &'static str) {
    if !any_page {
        return (false, "no page is open");
    }
    if game == 0 || unsafe { IsWindow(game) } == 0 {
        return (false, "no game window");
    }
    let game_visible = unsafe { IsWindowVisible(game) } != 0;
    let game_minimized = unsafe { IsIconic(game) } != 0;
    let game_cloaked = is_cloaked(game);
    let mut cr = Rect::default();
    let mut pt = Point::default();
    let have_rect = unsafe { GetClientRect(game, &mut cr) != 0 && ClientToScreen(game, &mut pt) != 0 };
    let screen_rect = Rect {
        left: pt.x,
        top: pt.y,
        right: pt.x + cr.right,
        bottom: pt.y + cr.bottom,
    };
    let game_has_area = have_rect && screen_rect.right > screen_rect.left && screen_rect.bottom > screen_rect.top;
    let fg = unsafe { GetForegroundWindow() };
    let mut fg_pid = 0u32;
    if fg != 0 {
        unsafe { GetWindowThreadProcessId(fg, &mut fg_pid) };
    }
    let fg_is_game = fg != 0 && (fg == game || fg_pid == game_pid);
    let fg_is_nui = fg != 0 && fg_pid == std::process::id();
    let game_covered = if (fg_is_game || fg_is_nui) && game_visible && !game_minimized && !game_cloaked && game_has_area {
        game_covered_above(game, game_pid, &screen_rect)
    } else {
        false
    };
    evaluate_visibility(VisibilityInputs {
        any_page,
        game_valid: true,
        game_visible,
        game_minimized,
        game_cloaked,
        game_has_area,
        fg_is_zero: fg == 0,
        fg_is_game,
        fg_is_nui,
        game_covered,
    })
}

/// How good a top-level window of the game's process is as "the game's window": `None` for one that never is,
/// otherwise higher is better. The game draws in a visible, unowned window that can be activated. Not in
/// The client's overlay, the console, nor larp's `larp-backdrop`: a monitor-sized popup (no-activate, hidden most
/// of the time) that used to win as "the largest window", so the pages covered the whole monitor instead of a
/// windowed game. larp's own window class wins outright; otherwise the largest client area does.
fn game_window_rank(class: &str, visible: bool, ex_style: i32, owned: bool, area: i64) -> Option<i64> {
    if !visible || owned || area <= 0 || ex_style & (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW) != 0 {
        return None;
    }
    if matches!(class, "VimpOverlay" | "ConsoleWindowClass" | "larp-backdrop") {
        return None;
    }
    Some(if class == "sgaWindowClass" { area + (1 << 40) } else { area })
}

fn class_name(hwnd: isize) -> String {
    let mut cls = [0u16; 64];
    let len = unsafe { GetClassNameW(hwnd, cls.as_mut_ptr(), 64) }.max(0) as usize;
    String::from_utf16_lossy(&cls[..len])
}

/// The game's window among the top-level windows of its process (see `game_window_rank`), or 0.
pub(crate) fn find_game_window(game_pid: u32) -> isize {
    if game_pid == 0 {
        return 0;
    }
    let mut best = (0isize, 0i64);
    unsafe {
        let mut h = GetTopWindow(0);
        let mut n = 0;
        while h != 0 && n < 4096 {
            n += 1;
            let mut pid = 0u32;
            GetWindowThreadProcessId(h, &mut pid);
            if pid == game_pid {
                let mut r = Rect::default();
                GetClientRect(h, &mut r);
                let area = (r.right - r.left) as i64 * (r.bottom - r.top) as i64;
                let rank = game_window_rank(
                    &class_name(h),
                    IsWindowVisible(h) != 0,
                    GetWindowLongW(h, GWL_EXSTYLE),
                    GetWindow(h, GW_OWNER) != 0,
                    area,
                );
                if let Some(rank) = rank {
                    if rank > best.1 {
                        best = (h, rank);
                    }
                }
            }
            h = GetWindow(h, GW_HWNDNEXT);
        }
    }
    best.0
}

/// Another program's window above this one that hides part of it: a topmost window made after it (a scaler's
/// picture, an overlay). The desktop, the taskbar, cloaked and invisible windows don't count, nor the game's
/// process (the client's own topmost overlay: raising over it every tick would fight it) or this one.
fn covered_above(me: isize, game_pid: u32) -> bool {
    unsafe {
        let mut o = Rect::default();
        if GetWindowRect(me, &mut o) == 0 {
            return false;
        }
        let own = std::process::id();
        let mut h = GetTopWindow(0);
        let mut n = 0;
        while h != 0 && h != me && n < 4096 {
            n += 1;
            let next = GetWindow(h, GW_HWNDNEXT);
            if IsWindowVisible(h) == 0 || IsIconic(h) != 0 {
                h = next;
                continue;
            }
            let mut pid = 0u32;
            GetWindowThreadProcessId(h, &mut pid);
            if pid == own || pid == game_pid {
                h = next;
                continue;
            }
            let cls = class_name(h);
            if matches!(cls.as_str(), "Progman" | "WorkerW" | "Shell_TrayWnd" | "Shell_SecondaryTrayWnd") {
                h = next;
                continue;
            }
            let mut cloaked = 0u32;
            if DwmGetWindowAttribute(h, DWMWA_CLOAKED, &mut cloaked as *mut u32 as *mut _, 4) == 0 && cloaked != 0 {
                h = next;
                continue;
            }
            let mut r = Rect::default();
            GetWindowRect(h, &mut r);
            if r.left.max(o.left) < r.right.min(o.right) && r.top.max(o.top) < r.bottom.min(o.bottom) {
                return true;
            }
            h = next;
        }
        false
    }
}

/// Puts the window at the top of the topmost band. SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE.
fn raise_topmost(me: isize) {
    unsafe { SetWindowPos(me, HWND_TOPMOST, 0, 0, 0, 0, 0x0001 | 0x0002 | 0x0010) };
}

/// Whether the mouse goes through the window to the game. Through: tao makes the window layered
/// (WS_EX_TRANSPARENT | WS_EX_LAYERED), and a layered window is not drawn until its attributes are set
/// (LWA_ALPHA, opaque: the page's own transparency stays).
pub(crate) fn click_through(window: &tao::window::Window, on: bool) {
    let _ = window.set_ignore_cursor_events(on);
    if on {
        unsafe { SetLayeredWindowAttributes(window.hwnd() as isize, 0, 255, 2) };
    }
}

/// Tracks which resource holds NUI focus, keyboard/cursor flags, and `SetNuiFocusKeepInput`.
#[derive(Debug, Default, Clone, PartialEq, Eq)]
struct FocusState {
    res: String,
    kb: bool,
    cursor: bool,
    keep_input: bool,
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct FocusEffect {
    changed: bool,
    click_through: bool,
    focusable: bool,
    no_activate: bool,
    activate_nui: bool,
    focus_kb: bool,
    focus_webview: bool,
    give_back_game: bool,
}

impl FocusState {
    fn wants_activation(&self) -> bool {
        self.kb || (self.cursor && !self.keep_input)
    }

    fn apply(&mut self, res: &str, kb: bool, cursor: bool, keep_input: bool) -> FocusEffect {
        let was_active = self.wants_activation();
        let wants = kb || cursor;
        let next_res = if wants { res.to_string() } else { String::new() };
        let next_keep = if wants { keep_input } else { false };
        let changed = self.res != next_res || self.kb != kb || self.cursor != cursor || self.keep_input != next_keep;
        let was_kb = self.kb;
        let was_cursor = self.cursor;
        self.res = next_res;
        self.kb = kb;
        self.cursor = cursor;
        self.keep_input = next_keep;
        let now_active = self.wants_activation();
        FocusEffect {
            changed,
            click_through: !cursor,
            focusable: now_active,
            no_activate: !now_active,
            activate_nui: now_active && (!was_active || (kb && !was_kb) || (cursor && !was_cursor)),
            focus_kb: now_active && kb && !was_kb,
            focus_webview: now_active && (!was_active || kb != was_kb || cursor != was_cursor),
            give_back_game: was_active && !now_active,
        }
    }

    fn drop_resource(&mut self, res: &str) -> Option<FocusEffect> {
        if !self.res.is_empty() && self.res.eq_ignore_ascii_case(res) {
            Some(self.apply("", false, false, false))
        } else {
            None
        }
    }
}

enum Ev {
    Frame(u8, Vec<Vec<u8>>),
    /// In-game mode: the game's keys and mouse (nui_surface.rs).
    Input(Vec<crate::nui_surface::InputEvent>),
    CefSurface(crate::nui_surface::Announce),
    CefFailed,
    CefMessage(String),
    /// A page's `fetch` to a raw NUI callback, from CEF's request thread.
    CefRawCall(CefRawCall),
    /// A resource's iframe in CEF asks for devices: its name, its origin, 1 microphone | 2 webcam.
    CefMedia(String, String, u32, cef::MediaAnswer),
    RootReady,
    /// A DUI's page has loaded: its number, and whether it is the root page (dui.rs).
    DuiReady(u32, bool),
    /// What a resource's page says of its tracks: microphone, webcam.
    Media(String, bool, bool),
    /// Whether Windows sees a microphone open in WebView2's processes.
    MicOpen(Option<bool>),
    Tick,
    Quit(String),
}

/// Pre-prepared, zero-copy file store keyed by lowercased resource name (O(1) case-insensitive lookup).
type ResourceStore = Arc<Mutex<HashMap<String, HashMap<String, Arc<[u8]>>>>>;
type PersonalStore = Arc<Mutex<HashMap<String, HashMap<String, Arc<[u8]>>>>>;

struct CefRawCall {
    res: String,
    name: String,
    text: String,
    metadata: String,
    later: cef::Later,
}

/// A page's `fetch` to a raw NUI callback (`RegisterRawNuiCallback`), held until the game answers.
struct NativeCall {
    done: Done,
    started: std::time::Instant,
    resource: String,
}

/// Where the answer to a raw NUI callback goes.
enum Done {
    WebView2 {
        args: webview2_com::Microsoft::Web::WebView2::Win32::ICoreWebView2WebResourceRequestedEventArgs,
        deferral: webview2_com::Microsoft::Web::WebView2::Win32::ICoreWebView2Deferral,
        env: webview2_com::Microsoft::Web::WebView2::Win32::ICoreWebView2Environment,
    },
    Cef(cef::Later),
}

/// A raw NUI callback request as the game gets it: the body as text, and its metadata (method, query, headers, the
/// body in base64 and the resource of the page that asked).
fn raw_call(method: &str, uri: &str, origin: Option<&str>, headers: &[(String, String)], body: &[u8]) -> (String, String) {
    let mut raw_headers = Vec::new();
    let mut all_headers: Vec<(String, String)> = Vec::new();
    let mut referer = None;
    for (k, v) in headers {
        let k = k.to_ascii_lowercase();
        if k == "referer" { referer = Some(v.as_str()); }
        match all_headers.iter_mut().find(|(n, _)| *n == k) {
            Some((_, s)) => { s.push_str(", "); s.push_str(v); }
            None => all_headers.push((k.clone(), v.clone())),
        }
        raw_headers.push(format!(r#"{{"key":{},"value":{}}}"#, js_str(&k), js_str(v)));
    }
    let header_json = all_headers.iter().map(|(k, v)| format!("{}:{}", js_str(k), js_str(v))).collect::<Vec<_>>().join(",");
    let query = uri.split_once('?').map(|(_, q)| format!("?{}", q.split('#').next().unwrap_or(""))).unwrap_or_default();
    let source = origin.and_then(parse_cfx_url).or_else(|| referer.and_then(parse_cfx_url)).map(|(r, _)| r);
    let source_field = source.map(|r| format!(r#","resource":{}"#, js_str(&r))).unwrap_or_default();
    let metadata = format!(r#"{{"method":{},"query":{},"headers":{{{}}},"rawHeaders":[{}],"body64":{}{} }}"#,
        js_str(method), js_str(&query), header_json, raw_headers.join(","), js_str(&base64(body)), source_field);
    let text = if body.is_empty() { "{}".to_string() } else { String::from_utf8_lossy(body).to_string() };
    (text, metadata)
}

#[derive(Default)]
struct NativeCalls {
    /// Shared with CEF's request thread, which asks `matches` too.
    routes: RawRoutes,
    pending: HashMap<u32, NativeCall>,
    next: u32,
}

impl NativeCalls {
    fn matches(&self, res: &str, path: &str) -> bool {
        raw_route_matches(&self.routes, res, path)
    }

    fn allocate(&mut self) -> Option<u32> {
        for _ in 0..=self.pending.len() {
            self.next = (self.next.wrapping_add(1) & 0x7fff_ffff) | 0x8000_0000;
            if !self.pending.contains_key(&self.next) {
                return Some(self.next);
            }
        }
        None
    }

}

type RawRoutes = Arc<Mutex<HashMap<String, HashSet<String>>>>;

fn raw_route_matches(routes: &RawRoutes, res: &str, path: &str) -> bool {
    routes.lock().unwrap().get(res).is_some_and(|routes| {
        routes.contains(path) || routes.contains(path.split('/').next().unwrap_or(""))
    })
}

fn finish_native(native: &Rc<RefCell<NativeCalls>>, id: u32, body: &[u8], metadata: Option<&str>, legacy: bool) {
    let Some(call) = native.borrow_mut().pending.remove(&id) else { return };
    let (status, headers, body) = match metadata.and_then(parse_raw_response) {
        Some((status, headers)) => (status, headers, body),
        None if legacy && metadata.is_none() => (200, "Content-Type: application/json; charset=UTF-8\r\n".to_string(), body),
        None => (500, "Content-Type: text/plain\r\n".to_string(), b"invalid NUI callback response".as_slice()),
    };
    if let Err(e) = complete_native_call(call, status, &headers, body) {
        eprintln!("vimp nui: could not complete raw callback: {e}");
    }
}

fn complete_native_call(call: NativeCall, status: u16, headers: &str, body: &[u8]) -> windows_core::Result<()> {
    use windows::Win32::UI::Shell::SHCreateMemStream;
    use windows_core::HSTRING;
    let (args, deferral, env) = match call.done {
        Done::WebView2 { args, deferral, env } => (args, deferral, env),
        Done::Cef(later) => {
            let headers = headers.split("\r\n").filter_map(|l| l.split_once(':'))
                .map(|(k, v)| (k.trim().to_string(), v.trim().to_string())).collect();
            later.send(cef::Response { status, reason: "NUI".into(), headers, body: cef::Body::Owned(body.to_vec()) });
            return Ok(());
        }
    };
    let call = (args, deferral, env);
    let result = unsafe {
        let stream = if body.is_empty() { None } else { SHCreateMemStream(Some(body)) };
        call.2.CreateWebResourceResponse(stream.as_ref(), status as i32, &HSTRING::from("NUI"), &HSTRING::from(headers))
            .and_then(|response| call.0.SetResponse(&response))
    };
    let completed = unsafe { call.1.Complete() };
    result.and(completed)
}

fn parse_raw_response(meta: &str) -> Option<(u16, String)> {
    use wry::http::header::{HeaderName, HeaderValue};
    let status: u16 = json_string_or_u64_field(meta, "status")?.parse().ok()?;
    if !(200..=599).contains(&status) { return None; }
    let raw = find_json_field(meta, "headers")?.trim_start();
    if raw.starts_with("[]") { return Some((status, String::new())); }
    let mut rest = raw.strip_prefix('{')?.trim_start();
    let mut headers = String::new();
    while !rest.starts_with('}') {
        let (name, tail) = take_json_str(rest)?;
        let name = HeaderName::from_bytes(name.as_bytes()).ok()?;
        rest = tail.trim_start().strip_prefix(':')?.trim_start();
        let mut values = Vec::new();
        if let Some(after) = rest.strip_prefix('[') {
            rest = after.trim_start();
            while !rest.starts_with(']') {
                let (value, tail) = take_json_str(rest)?;
                values.push(value);
                rest = tail.trim_start();
                if rest.starts_with(']') { break; }
                rest = rest.strip_prefix(',')?.trim_start();
            }
            rest = rest.strip_prefix(']')?;
        } else {
            let (value, tail) = take_json_str(rest)?;
            values.push(value);
            rest = tail;
        }
        for value in values {
            HeaderValue::from_str(&value).ok()?;
            headers.push_str(name.as_str());
            headers.push_str(": ");
            headers.push_str(&value);
            headers.push_str("\r\n");
        }
        rest = rest.trim_start();
        if rest.starts_with('}') { break; }
        rest = rest.strip_prefix(',')?.trim_start();
    }
    Some((status, headers))
}

fn insert_resource_file(store: &ResourceStore, res: &str, path: &str, bytes: Vec<u8>) {
    let prepared: Arc<[u8]> = prepare_resource_bytes(res, path, bytes).into();
    store
        .lock()
        .unwrap()
        .entry(res.to_ascii_lowercase())
        .or_default()
        .insert(path.to_string(), prepared);
}

fn insert_personal_file(store: &PersonalStore, name: &str, path: &str, bytes: Vec<u8>) {
    let prepared: Arc<[u8]> = if mime(path).starts_with("text/html") {
        let html = String::from_utf8_lossy(&bytes);
        let at = find_html_inject_offset(&html);
        let mut out = String::with_capacity(html.len() + PSHIM.len());
        out.push_str(&html[..at]);
        out.push_str(PSHIM);
        out.push_str(&html[at..]);
        out.into_bytes().into()
    } else {
        bytes.into()
    };
    store.lock().unwrap().entry(name.to_string()).or_default().insert(path.to_string(), prepared);
}

/// A message queued for `ROOT` via WebView2's `PostWebMessageAsJson`.
#[derive(Clone)]
struct RootMsg {
    primary: String,
    fallback: Option<String>,
}

impl RootMsg {
    fn size(&self) -> usize {
        self.primary.len() + self.fallback.as_ref().map_or(0, String::len)
    }

    fn plain(json: String) -> Self {
        Self { primary: json, fallback: None }
    }

    fn zindex(res: &str, value: &str) -> Option<Self> {
        let index = value.parse::<i32>().ok()?;
        Some(Self::plain(format!(r#"{{"t":"zindex","res":{},"index":{index}}}"#, js_str(res))))
    }

    fn with_raw_data(kind: &str, key: &str, name: &str, raw_json: &str) -> Self {
        let trimmed = raw_json.trim();
        let data = if trimmed.is_empty() { "null" } else { trimmed };
        let primary = format!(r#"{{"t":{},{}:{},"data":{}}}"#, js_str(kind), js_str(key), js_str(name), data);
        let fallback = format!(r#"{{"t":{},{}:{},"data":{}}}"#, js_str(kind), js_str(key), js_str(name), js_str(raw_json));
        Self { primary, fallback: Some(fallback) }
    }
}

/// Sends a pre-serialized JSON object directly to `ROOT`'s `window.chrome.webview` message listener
/// without compiling or executing JavaScript through V8.
enum Browser {
    WebView2(wry::WebView),
    Cef(cef::Host),
}

impl Browser {
    fn set_visible(&self, visible: bool) {
        match self {
            Self::WebView2(view) => { let _ = view.set_visible(visible); }
            Self::Cef(host) => { host.hidden(!visible); }
        }
    }
    fn focus(&self) {
        match self {
            Self::WebView2(view) => { let _ = view.focus(); }
            Self::Cef(host) => { host.focus(true); }
        }
    }
}

fn post_root_msg(browser: &Browser, msg: &RootMsg) {
    match browser {
        Browser::WebView2(view) => post_webview_msg(view, msg),
        Browser::Cef(host) => {
            if let Some(fallback) = &msg.fallback {
                host.post_json(&format!(
                    r#"{{"__vimpNativeRaw":1,"primary":{},"fallback":{}}}"#,
                    js_str(&msg.primary), js_str(fallback)
                ));
            } else {
                host.post_json(&msg.primary);
            }
        }
    }
}

/// The same to a WebView2 page (the root, or a DUI's).
fn post_webview_msg(webview: &wry::WebView, msg: &RootMsg) {
    use windows_core::HSTRING;
    use wry::WebViewExtWindows;
    let Ok(core) = (unsafe { webview.controller().CoreWebView2() }) else {
        return;
    };
    let h = HSTRING::from(&msg.primary);
    if unsafe { core.PostWebMessageAsJson(&h) }.is_err() {
        if let Some(ref fb) = msg.fallback {
            let hf = HSTRING::from(fb);
            let _ = unsafe { core.PostWebMessageAsJson(&hf) };
        }
    }
}

// The CEF bootstrap shuts down after this DLL entry point returns. All Rust worker
// threads must have stopped by then, including on startup failure.
struct WorkerGroup {
    stop: Arc<AtomicBool>,
    socket: TcpStream,
    joins: Vec<std::thread::JoinHandle<()>>,
}
impl Drop for WorkerGroup {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        let _ = self.socket.shutdown(Shutdown::Both);
        for worker in self.joins.drain(..) {
            let _ = worker.join();
        }
    }
}

#[allow(dead_code)] // The companion DLL calls run_with_backend directly.
pub fn run(args: &[String]) -> Result<(), String> {
    run_with_backend(args, None)
}

pub(crate) fn run_with_backend(args: &[String], cef_api: Option<cef::Api>) -> Result<(), String> {
    let arg = |name: &str| -> Option<String> {
        args.iter().position(|a| a == name).and_then(|i| args.get(i + 1)).cloned()
    };
    let port: u16 = arg("--port").and_then(|p| p.parse().ok()).ok_or("nui: --port is needed")?;
    // The window vimp.dll saw first; the one followed is looked for again while running (see `Ev::Tick`).
    let mut game: isize = arg("--hwnd").and_then(|h| h.parse::<u64>().ok()).unwrap_or(0) as isize;
    let pid: u32 = arg("--pid").and_then(|p| p.parse().ok()).unwrap_or(0);
    // In-game mode (see the header): vimp.dll draws the pages. An older client never asks for it.
    let surface_mode = args.iter().any(|a| a == "--surface");

    let stream = TcpStream::connect(("127.0.0.1", port)).map_err(|e| format!("nui: cannot reach the game: {e}"))?;
    let _ = stream.set_nodelay(true);
    let writer = Arc::new(Mutex::new(stream.try_clone().map_err(|e| e.to_string())?));
    let _ = stream.set_write_timeout(Some(Duration::from_secs(2)));
    let mut workers = WorkerGroup { stop: Arc::new(AtomicBool::new(false)),
        socket: stream.try_clone().map_err(|e| e.to_string())?, joins: Vec::new() };

    let mut event_loop = EventLoopBuilder::<Ev>::with_user_event().build();
    let builder = WindowBuilder::new()
        .with_title("VI:MP pages")
        .with_decorations(false)
        .with_transparent(true)
        .with_resizable(false)
        .with_focused(false)
        .with_focusable(false)
        .with_skip_taskbar(true)
        .with_undecorated_shadow(false)
        .with_always_on_top(false)
        .with_visible(false)
        .with_inner_size(PhysicalSize::new(1280u32, 720u32));
    // In-game mode: off every monitor from the start, and shown only while a page is open (see `Ev::Tick`).
    let builder = if surface_mode {
        builder.with_position(PhysicalPosition::new(off_screen_x(), 0))
    } else {
        builder
    };
    // No owner window (#83): see the header.
    let window = builder.build(&event_loop).map_err(|e| format!("nui: cannot open the window: {e}"))?;
    click_through(&window, true);
    set_no_activate(window.hwnd() as isize, true);

    // The socket, read on a thread of its own.
    {
        let proxy = event_loop.create_proxy();
        let mut s = stream;
        workers.joins.push(std::thread::spawn(move || loop {
            let mut len = [0u8; 4];
            if s.read_exact(&mut len).is_err() {
                let _ = proxy.send_event(Ev::Quit("the game closed the socket".into()));
                return;
            }
            let frame_len = u32::from_le_bytes(len) as usize;
            if frame_len == 0 || frame_len > MAX_FRAME_BYTES {
                let _ = proxy.send_event(Ev::Quit(format!("invalid frame length {frame_len}")));
                return;
            }
            let mut body = vec![0u8; frame_len];
            if s.read_exact(&mut body).is_err() {
                let _ = proxy.send_event(Ev::Quit("the game closed the socket".into()));
                return;
            }
            let kind = body[0];
            let mut fields = Vec::new();
            let mut p = &body[1..];
            while p.len() >= 4 {
                let n = u32::from_le_bytes([p[0], p[1], p[2], p[3]]) as usize;
                if p.len() < 4 + n {
                    break;
                }
                fields.push(p[4..4 + n].to_vec());
                p = &p[4 + n..];
            }
            if proxy.send_event(Ev::Frame(kind, fields)).is_err() {
                return;
            }
        }));
    }
    // The game's process, to know when it ends.
    let proc = if pid != 0 { (unsafe { OpenProcess(0x0010_0000, 0, pid) }) as usize } else { 0 };
    let mut goodbye: Option<crate::goodbye::Goodbye> = None;
    // ~30 Hz: follow the game's window smoothly (only acts when rect/order changes); end with the game.
    {
        let proxy = event_loop.create_proxy();
        let stop = workers.stop.clone();
        workers.joins.push(std::thread::spawn(move || {
            while !stop.load(Ordering::Acquire) {
                std::thread::sleep(Duration::from_millis(33));
                if proc != 0 && unsafe { WaitForSingleObject(proc as *mut core::ffi::c_void, 0) } == 0 {
                    let _ = proxy.send_event(Ev::Quit("the game ended".into()));
                    break;
                }
                if proxy.send_event(Ev::Tick).is_err() { break; }
            }
        }));
    }

    let files: ResourceStore = Arc::new(Mutex::new(HashMap::new()));
    let personal: PersonalStore = Arc::new(Mutex::new(HashMap::new()));
    let served_personal = personal.clone();
    let data = std::env::var_os("LOCALAPPDATA").map(|d| PathBuf::from(d).join("ViMP").join("nui"));
    let served = files.clone();
    let cfx_files = files.clone();
    let native = Rc::new(RefCell::new(NativeCalls::default()));
    let calls = writer.clone();
    let call_ids = Arc::new(Mutex::new(CallIds::default()));
    let ids_for_webview = call_ids.clone();
    let ready_proxy = event_loop.create_proxy();
    // For cli/tests/nui_media.rs and nui_dui.rs. WebView2 ignores WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS in an
    // elevated process, which GitHub's runners are.
    let page_args = |off_screen: bool| {
        let fake = if args.iter().any(|a| a == "--fake-media") { " --use-fake-device-for-media-stream" } else { "" };
        // The server is on the player's own PC or network: its pages fetch from it.
        let own = if args.iter().any(|a| a == "--own-network") { "" } else { ASK_LOCAL_NETWORK };
        let surface = if off_screen { SURFACE_BROWSER_ARGS } else { "" };
        format!("{BROWSER_ARGS}{surface}{own}{fake}")
    };
    let browser_args = Some(page_args(surface_mode));
    let make_webview = |web: &mut WebContext, off_screen: bool| -> Result<Browser,String> {
    let (served, served_personal, cfx_files, calls, ready_proxy) =
        (served.clone(), served_personal.clone(), cfx_files.clone(), calls.clone(), ready_proxy.clone());
    let web_ids = ids_for_webview.clone();
    let builder = WebViewBuilder::new_with_web_context(web)
        .with_transparent(true)
        .with_visible(false)
        .with_custom_protocol("nui".into(), move |_id, req| serve(&served, req))
        .with_custom_protocol("personal".into(), move |_id, req| serve_personal(&served_personal, req))
        .with_ipc_handler(move |req: Request<String>| {
            handle_ipc(&calls, &ready_proxy, Some(&web_ids), req.body());
        })
        .with_new_window_req_handler(|url, _features| {
            // Never WebView2's own popup window: the address, if allowed, goes to Windows.
            open_external(&url);
            wry::NewWindowResponse::Deny
        })
        .with_navigation_handler(|url| {
            // The root page and the iframes' own origins stay; anything else would take every page down.
            if is_own_page(&url) {
                return true;
            }
            open_external(&url);
            false
        })
        .with_download_started_handler(|url, _path| {
            // A page must not put files on the player's disk: the window is not even one they see.
            eprintln!("vimp nui: a page's download was refused: {:?}", url.chars().take(200).collect::<String>());
            false
        })
        .with_devtools(std::env::var_os("VIMP_NUI_DEVTOOLS").is_some())
        .with_url("http://nui.localhost/");
    // In-game mode: the window is off-screen, so Chromium must not count it as hidden (it would stop drawing and
    // slow the pages' timers).
    let builder = {
        let args = page_args(off_screen);
        use wry::WebViewBuilderExtWindows;
        builder.with_additional_browser_args(args)
    };
    let webview = builder
        .build(&window)
        .map_err(|e| format!("nui: cannot start WebView2 (is the WebView2 runtime installed?): {e}"))?;
    install_cfx_nui_protocol(&webview, cfx_files, native.clone(), writer.clone());
    if std::env::var_os("VIMP_NUI_DEVTOOLS").is_none() {
        game_like(&webview);
    }

    eprintln!("vimp nui: WebView2 {}", wry::webview_version().unwrap_or_default());
    Ok(Browser::WebView2(webview))
    };
    let mut web = WebContext::new(data);

    // In-game mode: the input ring and the frame event (the picture's sections come with the capture).
    let me_pid = std::process::id();
    let frame_event_name = format!("Local\\vimp-nui-frame-{me_pid}");
    let input_name = format!("Local\\vimp-nui-input-{me_pid}");
    let input_event_name = format!("Local\\vimp-nui-input-event-{me_pid}");
    let mut frame_event: Option<Arc<crate::nui_surface::Event>> = None;
    if surface_mode {
        frame_event = Some(Arc::new(crate::nui_surface::Event::create(&frame_event_name).map_err(|e| format!("nui: {e}"))?));
        let ring = crate::nui_surface::InputRing::create(&input_name, &input_event_name).map_err(|e| format!("nui: {e}"))?;
        let proxy = event_loop.create_proxy();
        let stop = workers.stop.clone();
        workers.joins.push(std::thread::spawn(move || {
            let mut batch = Vec::new();
            while !stop.load(Ordering::Acquire) {
                ring.read(100, &mut batch);
                if !batch.is_empty() && proxy.send_event(Ev::Input(std::mem::take(&mut batch))).is_err() {
                    break;
                }
            }
        }));
    }
    let paint_count = Arc::new(AtomicU64::new(0));
    let cef_mode = cef_api.is_some() && surface_mode;
    let views = game_view::shared(surface_mode);
    let mut webview = if let Some(api) = cef_api.filter(|_| cef_mode) {
        match start_cef(api, &window, &event_loop, files.clone(), personal.clone(), native.borrow().routes.clone(),
                        (views.clone(), writer.clone()), frame_event.clone().expect("surface event"), paint_count.clone(), me_pid) {
            Ok(host) => Browser::Cef(host),
            Err(error) => {
                send(&writer, FROM_LOG, &[b"backend", format!("CEF unavailable: {error}; using WebView2").as_bytes()]);
                make_webview(&mut web, surface_mode)?
            }
        }
    } else { make_webview(&mut web, surface_mode)? };
    if surface_mode {
        match &webview {
            Browser::WebView2(view) => cdp(view, "Emulation.setFocusEmulationEnabled", r#"{"enabled":true}"#),
            Browser::Cef(host) => { host.hidden(true); }
        }
    }
    let mut duis = dui::Duis::new(files.clone(), native.clone(), writer.clone(), event_loop.create_proxy(), browser_args.clone());
    duis.pictures = !args.iter().any(|a| a == "--no-dui-pictures");
    // The microphone and the webcam: the browser's permission request goes to the player (nui_media.rs).
    let mut media = match &webview {
        Browser::WebView2(view) => media::install(view, writer.clone()),
        Browser::Cef(_) => media::cef(writer.clone()),
    };
    let media_proxy = event_loop.create_proxy();
    if let Browser::WebView2(view) = &webview {
        game_view::install(view, writer.clone(), views.clone());
    }
    let activated_cef = matches!(webview, Browser::Cef(_));
    send(&writer, FROM_LOG, &[b"backend", if activated_cef { b"CEF off-screen" } else { b"WebView2" }]);
    send(&writer, FROM_HELLO, &[]);

    let mut last = (0, 0, 0, 0);
    let game_pid = if game != 0 {
        let mut p = 0u32;
        unsafe { GetWindowThreadProcessId(game, &mut p) };
        if p != 0 { p } else { pid }
    } else {
        pid
    };
    let mut looked_at: Option<std::time::Instant> = None;
    // Nothing is shown until a page is open (and, in the window mode, the game is in front).
    let mut shown = false;
    // Cleared if the capture cannot start: the window mode then takes over (vimp.dll never heard FROM_SURFACE, so it
    // still works the window mode's way).
    let surface_on = std::cell::Cell::new(surface_mode);
    let mut shown_why: &'static str = "";
    // In-game mode.
    let mut capture: Option<crate::nui_surface::Capture> = None;
    let mut capture_failed = false;
    // When the capture started (the watchdog's), and the in-game mode's state between this thread and the capture's:
    // SURF_WAITING (no picture announced yet), SURF_ANNOUNCED (vimp.dll heard FROM_SURFACE), SURF_OFF (given way to
    // the window mode: nothing more is announced). One atomic, so the watchdog and a first picture cannot both win.
    let mut capture_since: Option<std::time::Instant> = None;
    const SURF_WAITING: u8 = 0;
    const SURF_ANNOUNCED: u8 = 1;
    const SURF_OFF: u8 = 2;
    let surf_state = Arc::new(std::sync::atomic::AtomicU8::new(SURF_WAITING));
    // Set when the in-game mode must give way to the window mode (applied on the next tick): why, and whether to say
    // it in vimp.log (not when vimp.dll asked for it: it said so itself).
    let mut fall_back: Option<(String, bool)> = None;
    let mut scale = 0.0f64; // the page's device pixel ratio: the game's monitor's (0: not set yet)
    let double_click_ms = unsafe { GetDoubleClickTime() } as u64;
    let mut translator = crate::nui_surface::Translator::new(double_click_ms);
    let mut cef_input = CefInput::default();
    let mut cef_replay = CefReplay::default();
    let cef_events = event_loop.create_proxy();
    let mut profile: Option<native_trace::TraceRecorder> = None;
    let mut seen_frames = 0;
    let mut game_refused_surface = false;
    let started = std::time::Instant::now();
    let mut raised_at = std::time::Instant::now();
    let mut last_devtools_snapshot: Option<std::time::Instant> = None;
    let mut root_ready = false;
    let mut pending_msgs: Vec<RootMsg> = Vec::new();
    let mut pending_bytes = 0;
    let mut queue_full_logged = false;
    let mut focus = FocusState::default();
    let mut focus_dirty = false;
    let mut pages: HashSet<String> = HashSet::new();
    let mut personal_pages: HashSet<String> = HashSet::new();

    fn sync_focus_styles(window: &tao::window::Window, st: &FocusState) {
        let wants_act = st.wants_activation();
        click_through(window, !st.cursor);
        let _ = window.set_focusable(wants_act);
        set_no_activate(window.hwnd() as isize, !wants_act);
    }

    fn apply_focus(window: &tao::window::Window, webview: &Browser, eff: &FocusEffect, game: isize, shown: bool, focus_dirty: &mut bool) {
        if !eff.changed {
            return;
        }
        if !shown {
            *focus_dirty = true;
            return;
        }
        *focus_dirty = false;
        click_through(window, eff.click_through);
        let _ = window.set_focusable(eff.focusable);
        set_no_activate(window.hwnd() as isize, eff.no_activate);
        if eff.activate_nui {
            unsafe { SetForegroundWindow(window.hwnd() as isize) };
        }
        if eff.focus_kb {
            window.set_focus();
        }
        if eff.focus_webview {
            let _ = webview.focus();
        }
        if eff.give_back_game && game != 0 {
            unsafe { SetForegroundWindow(game) };
        }
    }

    fn hide_overlay(
        window: &tao::window::Window,
        webview: &Browser,
        writer: &Arc<Mutex<TcpStream>>,
        shown: &mut bool,
        shown_why: &mut &'static str,
        why: &'static str,
    ) {
        let me = window.hwnd() as isize;
        let _ = webview.set_visible(false);
        window.set_always_on_top(false);
        window.set_visible(false);
        if unsafe { IsWindowVisible(me) } != 0 {
            unsafe { ShowWindow(me, SW_HIDE) };
        }
        *shown = false;
        if why != *shown_why {
            *shown_why = why;
            let msg = format!("window hidden: {why}");
            eprintln!("vimp nui: {msg}");
            send(writer, FROM_LOG, &[b"window", msg.as_bytes()]);
        }
    }

    fn show_overlay(
        window: &tao::window::Window,
        webview: &Browser,
        writer: &Arc<Mutex<TcpStream>>,
        focus: &FocusState,
        focus_dirty: &mut bool,
        shown: &mut bool,
        shown_why: &mut &'static str,
        raised_at: &mut std::time::Instant,
        why: &'static str,
    ) {
        let me = window.hwnd() as isize;
        if !*shown {
            if *focus_dirty {
                sync_focus_styles(window, focus);
                *focus_dirty = false;
            }
            let _ = webview.set_visible(true);
            window.set_visible(true);
            window.set_always_on_top(true);
            raise_topmost(me);
            if !focus.cursor {
                unsafe { SetLayeredWindowAttributes(me, 0, 255, 2) };
            }
            if focus.kb {
                window.set_focus();
                let _ = webview.focus();
            }
            *shown = true;
            *raised_at = std::time::Instant::now();
        }
        if why != *shown_why {
            *shown_why = why;
            let msg = format!("window shown: {why}");
            eprintln!("vimp nui: {msg}");
            send(writer, FROM_LOG, &[b"window", msg.as_bytes()]);
        }
    }

    let code = event_loop.run_return(|event, target, flow| {
        *flow = ControlFlow::Wait;
        let ev = match event {
            Event::UserEvent(ev) => ev,
            Event::WindowEvent { event: WindowEvent::Focused(false), .. } => {
                if surface_on.get() {
                    return; // off-screen and never in front: the tick alone shows and hides it
                }
                let any_page = !pages.is_empty() || !personal_pages.is_empty();
                let (want, why) = game_in_use(any_page, game, game_pid);
                if !want && (shown || unsafe { IsWindowVisible(window.hwnd() as isize) } != 0) {
                    hide_overlay(&window, &webview, &writer, &mut shown, &mut shown_why, why);
                }
                return;
            }
            _ => return,
        };
        match ev {
            Ev::Quit(why) => {
                eprintln!("vimp nui: {why}");
                window.set_visible(false);
                // The socket goes a moment before the process does. A game that only closed its pages goes on: no goodbye.
                if let Some(g) = goodbye.take() {
                    if proc != 0 && unsafe { WaitForSingleObject(proc as *mut core::ffi::c_void, 3000) } == 0 {
                        if let Err(e) = g.send() {
                            eprintln!("vimp nui: could not tell the server: {e}");
                        }
                    }
                }
                *flow = ControlFlow::Exit;
            }
            Ev::Input(events) => {
                if let Some(trace) = &mut profile {
                    trace.record(native_trace::Event::InputBatch { events: events.len() as u32 });
                }
                let now = started.elapsed().as_millis() as u64;
                match &webview {
                    Browser::WebView2(view) => {
                        for c in translator.translate(&events, scale, now) {
                            cdp(view, c.method, &c.params);
                        }
                    }
                    Browser::Cef(host) => {
                        let mut events = events.into_iter().peekable();
                        while let Some(event) = events.next() {
                            if event.kind == crate::nui_surface::EV_MOVE &&
                                events.peek().is_some_and(|next| next.kind == crate::nui_surface::EV_MOVE)
                            {
                                continue;
                            }
                            if let Some(input) = cef_input.translate(event, scale, now, double_click_ms) {
                                host.input(&input);
                            }
                        }
                    }
                }
            }
            Ev::CefSurface(a) => {
                if matches!(webview, Browser::Cef(_)) && surface_on.get() {
                    surf_state.store(SURF_ANNOUNCED, Ordering::Release);
                    if let Some(trace) = &mut profile { trace.record(native_trace::Event::SurfaceReady); }
                    announce_surface(&writer, &a, &frame_event_name, &input_name, &input_event_name);
                }
            }
            Ev::CefMessage(msg) => {
                if matches!(webview, Browser::Cef(_)) {
                    match parse_ipc(&msg) {
                        Some(IpcMsg::RootReady) => {
                            if !root_ready {
                                root_ready = true;
                                flush_pending_root(&webview, &writer, &mut pending_msgs, &mut profile);
                                pending_bytes = 0;
                                queue_full_logged = false;
                            }
                        }
                        _ => handle_ipc(&writer, &cef_events, Some(&call_ids), &msg),
                    }
                }
            }
            Ev::CefRawCall(call) => {
                let CefRawCall { res, name, text, metadata, later } = call;
                let mut calls = native.borrow_mut();
                let Some(id) = calls.allocate() else {
                    later.send(cef::Response { status: 503, reason: "NUI".into(), headers: Vec::new(), body: cef::Body::Empty });
                    return;
                };
                let id_text = id.to_string();
                let fields = [res.as_bytes(), name.as_bytes(), text.as_bytes(), id_text.as_bytes(), metadata.as_bytes()];
                calls.pending.insert(id, NativeCall { done: Done::Cef(later), started: std::time::Instant::now(), resource: res.clone() });
                drop(calls);
                if let Err(e) = send_checked(&writer, FROM_CALL, &fields) {
                    eprintln!("vimp nui: could not send raw callback: {e}");
                    let call = native.borrow_mut().pending.remove(&id);
                    if let Some(call) = call {
                        let _ = complete_native_call(call, 503, "Content-Type: text/plain\r\n", b"NUI callback unavailable");
                    }
                }
            }
            Ev::CefMedia(name, origin, wanted, answer) => media.ask_cef(&name, &origin, wanted, answer),
            Ev::CefFailed => {
                if matches!(webview, Browser::Cef(_)) {
                    fall_back = Some(("CEF renderer unavailable".into(), true));
                }
            }
            Ev::RootReady => {
                if matches!(webview, Browser::WebView2(_)) && !root_ready {
                    root_ready = true;
                    flush_pending_root(&webview, &writer, &mut pending_msgs, &mut profile);
                    pending_bytes = 0;
                    queue_full_logged = false;
                }
            }
            Ev::DuiReady(id, root) => duis.ready(id, root),
            Ev::Media(res, mic, cam) => media.report(&res, mic, cam),
            Ev::MicOpen(open) => {
                for m in media.opened(open) {
                    post_root_msg(&webview, &m);
                }
            }
            Ev::Tick => {
                if profile.as_ref().is_some_and(native_trace::TraceRecorder::expired) {
                    finish_profile(&writer, profile.take());
                }
                let frames = paint_count.load(Ordering::Relaxed);
                if frames != seen_frames {
                    if let Some(trace) = &mut profile {
                        trace.record(native_trace::Event::Paint);
                        trace.record(native_trace::Event::PublishedFrames {
                            count: frames.saturating_sub(seen_frames).min(u32::MAX as u64) as u32 });
                    }
                    seen_frames = frames;
                }
                duis.tick();
                let expired: Vec<u32> = native.borrow().pending.iter()
                    .filter(|(_, c)| c.started.elapsed() >= Duration::from_secs(30))
                    .map(|(id, _)| *id).collect();
                for id in expired { finish_native(&native, id, b"", None, false); }
                media.tick(|pids| {
                    let proxy = media_proxy.clone();
                    std::thread::spawn(move || {
                        let _ = proxy.send_event(Ev::MicOpen(media::mic_open(&pids)));
                    });
                });
                // Which window is the game's is asked again once a second (or right away if the current
                // handle disappeared, e.g. fullscreen/borderless toggle): the one vimp.dll passed can be
                // another window of the game (larp's monitor-sized backdrop), or the game can remake its own.
                let game_gone = game != 0 && unsafe { IsWindow(game) } == 0;
                if game_gone || looked_at.map_or(true, |t| t.elapsed() >= Duration::from_secs(1)) {
                    looked_at = Some(std::time::Instant::now());
                    let found = find_game_window(game_pid);
                    if found != 0 && found != game {
                        game = found;
                        let mut r = Rect::default();
                        unsafe { GetClientRect(game, &mut r) };
                        let msg = format!(
                            "following the game's window {game} ({}, {}x{})",
                            class_name(game),
                            r.right - r.left,
                            r.bottom - r.top
                        );
                        eprintln!("vimp nui: {msg}");
                        send(&writer, FROM_LOG, &[b"window", msg.as_bytes()]);
                    }
                }
                if game != 0 && unsafe { IsWindow(game) } == 0 {
                    hide_overlay(&window, &webview, &writer, &mut shown, &mut shown_why, "no game window");
                    *flow = ControlFlow::Exit;
                    return;
                }
                if surface_on.get() {
                    // The capture shows nothing after a while: vimp.dll never heard FROM_SURFACE, so it is still in
                    // the window mode; this side follows.
                    if fall_back.is_none()
                        && capture_since.is_some_and(|t| t.elapsed() >= FIRST_PICTURE_WAIT)
                        && surf_state
                            .compare_exchange(SURF_WAITING, SURF_OFF, std::sync::atomic::Ordering::AcqRel, std::sync::atomic::Ordering::Acquire)
                            .is_ok()
                    {
                        fall_back = Some((format!("no picture from the capture in {} s", FIRST_PICTURE_WAIT.as_secs()), true));
                    }
                    if let Some((why, tell_game)) = fall_back.take() {
                        if let Some(trace) = &mut profile { trace.record(native_trace::Event::SurfaceFallback); }
                        finish_profile(&writer, profile.take());
                        capture = None;
                        capture_since = None;
                        shown = false;
                        last = (0, 0, 0, 0);
                        scale = 0.0;
                        focus_dirty = true;
                        let was_cef = matches!(webview, Browser::Cef(_));
                        // Keep the negotiated VNUI/VNIN route where possible. A CEF failure has
                        // not taken away the game's ability to composite a new WebView2 surface.
                        let try_wgc = was_cef && !game_refused_surface;
                        surf_state.store(if try_wgc { SURF_WAITING } else { SURF_OFF }, Ordering::Release);
                        capture_failed = !try_wgc;
                        surface_on.set(try_wgc);
                        if was_cef {
                            call_ids.lock().unwrap().pending.clear();
                            match make_webview(&mut web, try_wgc) {
                                Ok(fallback) => webview = fallback,
                                Err(err) => {
                                    send(&writer, FROM_LOG, &[b"backend", err.as_bytes()]);
                                    *flow = ControlFlow::Exit;
                                    return;
                                }
                            }
                            root_ready = false;
                            pending_msgs = cef_replay.rebuild();
                            pending_bytes = pending_msgs.iter().map(RootMsg::size).sum();
                            queue_full_logged = false;
                        }
                        if let Browser::WebView2(view) = &webview {
                            if was_cef {
                                game_view::install(view, writer.clone(), views.clone());
                                media = media::install(view, writer.clone());
                            }
                            if !try_wgc { views.lock().unwrap().disable(); }
                            if try_wgc { cdp(view, "Emulation.setFocusEmulationEnabled", r#"{"enabled":true}"#); }
                            else { set_page_scale(view, 0.0); }
                        }
                        let mode = if try_wgc { "WebView2 in-game capture" } else { "WebView2 overlay window" };
                        if tell_game || was_cef {
                            let msg = format!("NUI switched to {mode}: {why}");
                            send(&writer, FROM_LOG, &[b"backend", msg.as_bytes()]);
                        }
                        // If WGC also fails after an announced CEF surface, the game must
                        // release the old input route before the window can take it again.
                        if !try_wgc && !game_refused_surface && surface_mode {
                            send(&writer, FROM_REQUEST_SURFACE_OFF, &[]);
                        }
                        return;
                    }
                    if let Browser::Cef(host) = &webview {
                        let any_page = !pages.is_empty() || !personal_pages.is_empty();
                        if any_page != shown {
                            shown = any_page;
                            host.hidden(!any_page);
                            if any_page {
                                capture_since = Some(std::time::Instant::now());
                            } else {
                                capture_since = None;
                            }
                        }
                        let mut rect = Rect::default();
                        unsafe { GetClientRect(game, &mut rect) };
                        let viewport = (rect.right - rect.left, rect.bottom - rect.top);
                        let wanted_scale = game_monitor_scale(game).clamp(0.5, 4.0);
                        if viewport.0 > 0 && viewport.1 > 0
                            && (viewport != (last.2, last.3) || (wanted_scale - scale).abs() > 0.001)
                        {
                            last = (0, 0, viewport.0, viewport.1);
                            scale = wanted_scale;
                            let dip = |pixels: i32| ((pixels as f64 / scale).round() as i32).max(1);
                            if !host.resize(dip(viewport.0), dip(viewport.1), scale as f32) {
                                fall_back = Some(("CEF could not resize".into(), true));
                            }
                        }
                        return;
                    }
                    // Off-screen, as big as the game's client area, drawn at the game's monitor's scale, shown
                    // (so it draws and can be captured) only while a page is open.
                    let me = window.hwnd() as isize;
                    let any_page = !pages.is_empty() || !personal_pages.is_empty();
                    if any_page != shown {
                        shown = any_page;
                        let _ = webview.set_visible(any_page); // made hidden; a hidden page draws nothing to capture
                        unsafe { ShowWindow(me, if any_page { SW_SHOWNOACTIVATE } else { SW_HIDE }) };
                        let msg = if any_page { "page window drawing off-screen" } else { "page window idle: no page is open" };
                        send(&writer, FROM_LOG, &[b"window", msg.as_bytes()]);
                    }
                    let mut r = Rect::default();
                    unsafe { GetClientRect(game, &mut r) };
                    let now = (off_screen_x(), 0, r.right - r.left, r.bottom - r.top);
                    // Also when the window's size moved on its own (a DPI change where it waits resizes it).
                    let size_off = window.inner_size() != PhysicalSize::new(now.2.max(0) as u32, now.3.max(0) as u32);
                    if (now != last || size_off) && now.2 > 0 && now.3 > 0 {
                        last = now;
                        window.set_outer_position(PhysicalPosition::new(now.0, now.1));
                        window.set_inner_size(PhysicalSize::new(now.2 as u32, now.3 as u32));
                    }
                    let want = game_monitor_scale(game);
                    if (want - scale).abs() > 0.001 {
                        scale = want;
                        if let Browser::WebView2(view) = &webview { set_page_scale(view, scale); }
                    }
                    if any_page && capture.is_none() && !capture_failed {
                        let w = writer.clone();
                        let w_log = writer.clone();
                        let (fe, inp, inp_ev) = (frame_event_name.clone(), input_name.clone(), input_event_name.clone());
                        let state = surf_state.clone();
                        let announce = move |a: crate::nui_surface::Announce| {
                            // Not after the window mode took over (a picture in flight when the capture stopped).
                            if state.load(std::sync::atomic::Ordering::Acquire) == SURF_OFF
                                || state
                                    .compare_exchange(SURF_WAITING, SURF_ANNOUNCED, std::sync::atomic::Ordering::AcqRel, std::sync::atomic::Ordering::Acquire)
                                    == Err(SURF_OFF)
                            {
                                return;
                            }
                            let (wd, ht) = (a.width.to_string(), a.height.to_string());
                            send(
                                &w,
                                FROM_SURFACE,
                                &[a.section.as_bytes(), wd.as_bytes(), ht.as_bytes(), fe.as_bytes(), inp.as_bytes(), inp_ev.as_bytes()],
                            );
                        };
                        let log = move |m: String| send(&w_log, FROM_LOG, &[b"surface", m.as_bytes()]);
                        match crate::nui_surface::Capture::start(
                            me,
                            format!("Local\\vimp-nui-surface-{me_pid}"),
                            frame_event.clone().expect("made with surface_mode"),
                            crate::nui_surface::MIN_PICTURE_INTERVAL_100NS,
                            announce,
                            log,
                        ) {
                            Ok(c) => {
                                capture = Some(c);
                                capture_since = Some(std::time::Instant::now());
                                send(&writer, FROM_LOG, &[b"surface", b"capturing the page window"]);
                            }
                            // vimp.dll has not heard FROM_SURFACE: it is still in the window mode too.
                            Err(e) => fall_back = Some((format!("cannot capture the page window: {e}"), true)),
                        }
                    }
                    return;
                }
                let any_page = !pages.is_empty() || !personal_pages.is_empty();
                let (want_show, why) = game_in_use(any_page, game, game_pid);
                let me = window.hwnd() as isize;
                if !want_show {
                    if shown || unsafe { IsWindowVisible(me) } != 0 {
                        hide_overlay(&window, &webview, &writer, &mut shown, &mut shown_why, why);
                    } else if why != shown_why {
                        shown_why = why;
                        let msg = format!("window hidden: {why}");
                        eprintln!("vimp nui: {msg}");
                        send(&writer, FROM_LOG, &[b"window", msg.as_bytes()]);
                    }
                    return;
                }
                let mut r = Rect::default();
                let mut p = Point::default();
                unsafe {
                    GetClientRect(game, &mut r);
                    ClientToScreen(game, &mut p);
                }
                let now = (p.x, p.y, r.right - r.left, r.bottom - r.top);
                if now != last && now.2 > 0 && now.3 > 0 {
                    last = now;
                    window.set_outer_position(PhysicalPosition::new(now.0, now.1));
                    window.set_inner_size(PhysicalSize::new(now.2 as u32, now.3 as u32));
                }
                show_overlay(&window, &webview, &writer, &focus, &mut focus_dirty, &mut shown, &mut shown_why, &mut raised_at, why);
                // Raised only when another program's topmost window covers it, at most twice a second.
                if raised_at.elapsed() >= Duration::from_millis(500) {
                    raised_at = std::time::Instant::now();
                    if covered_above(me, game_pid) {
                        raise_topmost(me);
                        let msg = "window raised: another program's topmost window covered it";
                        eprintln!("vimp nui: {msg}");
                        send(&writer, FROM_LOG, &[b"window", msg.as_bytes()]);
                    }
                }
            }
            Ev::Frame(kind, f) => {
                let s = |i: usize| f.get(i).map(|b| String::from_utf8_lossy(b).to_string()).unwrap_or_default();
                let mut emit = |msg: RootMsg| {
                    if matches!(webview, Browser::Cef(_)) {
                        cef_replay.observe(&msg);
                    }
                    if root_ready {
                        post_root_msg(&webview, &msg);
                    } else {
                        let bytes = msg.size();
                        if pending_msgs.len() < 1024 && pending_bytes + bytes <= 16 * 1024 * 1024 {
                            pending_bytes += bytes;
                            pending_msgs.push(msg);
                        } else if !queue_full_logged {
                            queue_full_logged = true;
                            send(&writer, FROM_LOG, &[b"root", b"NUI startup queue full; excess messages discarded"]);
                        }
                    }
                };
                match kind {
                    TO_GOODBYE => goodbye = crate::goodbye::Goodbye::read(&f),
                    TO_FILE => {
                        if let (Some(res), Some(path), Some(bytes)) = (f.first(), f.get(1), f.get(2)) {
                            let res = String::from_utf8_lossy(res);
                            let path = String::from_utf8_lossy(path).replace('\\', "/");
                            if valid_resource_name(&res) && valid_file_path(&path) {
                                insert_resource_file(&files, &res, &path, bytes.clone());
                            }
                        }
                    }
                    TO_PAGE => {
                        let (res, path) = (s(0), s(1).replace('\\', "/"));
                        let path = path.trim_start_matches('/').to_string();
                        if !valid_resource_name(&res) || !valid_file_path(&path) {
                            return;
                        }
                        pages.insert(res.clone());
                        views.lock().unwrap().page(&res, &path);
                        let origin = cfx_origin(&res);
                        let url = format!("{origin}/{path}");
                        emit(RootMsg::plain(format!(
                            r#"{{"t":"page","res":{},"url":{},"origin":{}}}"#,
                            js_str(&res),
                            js_str(&url),
                            js_str(&origin)
                        )));
                    }
                    TO_DROP => {
                        let res = s(0);
                        let expired: Vec<u32> = native.borrow().pending.iter()
                            .filter(|(_, c)| c.resource.eq_ignore_ascii_case(&res))
                            .map(|(id, _)| *id).collect();
                        for id in expired { finish_native(&native, id, b"", None, false); }
                        pages.remove(&res);
                        media.drop_page(&res);
                        views.lock().unwrap().drop_page(&res);
                        files.lock().unwrap().remove(&res.to_ascii_lowercase());
                        if let Some(eff) = focus.drop_resource(&res) {
                            if !surface_on.get() {
                                apply_focus(&window, &webview, &eff, game, shown, &mut focus_dirty);
                            }
                        }
                        emit(RootMsg::plain(format!(r#"{{"t":"drop","res":{}}}"#, js_str(&res))));
                        if !surface_on.get() && pages.is_empty() && personal_pages.is_empty() && (shown || unsafe { IsWindowVisible(window.hwnd() as isize) } != 0) {
                            hide_overlay(&window, &webview, &writer, &mut shown, &mut shown_why, "no page is open");
                        }
                    }
                    TO_MESSAGE => {
                        emit(RootMsg::with_raw_data("msg", "res", &s(0), &s(1)));
                    }
                    TO_MEDIA_ANSWER => media.answer(s(0).parse().unwrap_or(0), s(1) == "1"),
                    TO_MEDIA_REVOKE => {
                        if let Some(msg) = media::Kind::parse(&s(1)).and_then(|kind| media.revoke(&s(0), kind)) {
                            emit(msg);
                        }
                    }
                    TO_ZINDEX => {
                        if let Some(msg) = RootMsg::zindex(&s(0), &s(1)) {
                            emit(msg);
                        }
                    }
                    TO_FOCUS => {
                        let (res, kb, cursor) = (s(0), s(1) == "1", s(2) == "1");
                        let keep_input = f.get(3).map(|b| b == b"1").unwrap_or(false);
                        emit(RootMsg::plain(format!(
                            r#"{{"t":"focus","res":{},"kb":{},"cursor":{}}}"#,
                            js_str(&res),
                            kb,
                            cursor
                        )));
                        let eff = focus.apply(&res, kb, cursor, keep_input);
                        if let Browser::Cef(host) = &webview { host.focus(kb || cursor); }
                        // In-game mode the window never takes the foreground: vimp.dll routes the game's input to the page.
                        if !surface_on.get() {
                            apply_focus(&window, &webview, &eff, game, shown, &mut focus_dirty);
                        }
                    }
                    TO_PFILE => {
                        if let (Some(name), Some(path), Some(bytes)) = (f.first(), f.get(1), f.get(2)) {
                            let name = String::from_utf8_lossy(name);
                            let path = String::from_utf8_lossy(path).replace('\\', "/");
                            if valid_personal_name(&name) && valid_file_path(&path) {
                                insert_personal_file(&personal, &name, &path, bytes.clone());
                            }
                        }
                    }
                    TO_PPAGE => {
                        let (name, path) = (s(0), s(1).replace('\\', "/"));
                        if !valid_personal_name(&name) || !valid_file_path(&path) {
                            return;
                        }
                        personal_pages.insert(name.clone());
                        let url = format!("http://personal.localhost/{name}/{path}");
                        emit(RootMsg::plain(format!(
                            r#"{{"t":"ppage","name":{},"url":{}}}"#,
                            js_str(&name),
                            js_str(&url)
                        )));
                    }
                    TO_PDROP => {
                        let name = s(0);
                        personal_pages.remove(&name);
                        personal.lock().unwrap().remove(&name);
                        emit(RootMsg::plain(format!(r#"{{"t":"pdrop","name":{}}}"#, js_str(&name))));
                        if !surface_on.get() && pages.is_empty() && personal_pages.is_empty() && (shown || unsafe { IsWindowVisible(window.hwnd() as isize) } != 0) {
                            hide_overlay(&window, &webview, &writer, &mut shown, &mut shown_why, "no page is open");
                        }
                    }
                    TO_PMESSAGE => {
                        emit(RootMsg::with_raw_data("pmsg", "name", &s(0), &s(1)));
                    }
                    TO_REPLY => {
                        let wire_id = s(0).parse::<u32>().unwrap_or(0);
                        if wire_id & 0x8000_0000 != 0 {
                            let meta = f.get(2).and_then(|b| std::str::from_utf8(b).ok());
                            finish_native(&native, wire_id, f.get(1).map_or(&[], Vec::as_slice), meta, f.get(2).is_none());
                            return;
                        }
                        let raw = f.get(2).is_some();
                        let text = if raw { base64(f.get(1).map_or(&[], Vec::as_slice)) } else { s(1) };
                        let metadata = f.get(2).map(|_| format!(r#","metadata":{},"binary":true"#, js_str(&s(2)))).unwrap_or_default();
                        let reply = |id: &str| format!(r#"{{"t":"reply","id":{id},"text":{}{metadata}}}"#, js_str(&text));
                        if !duis.reply(wire_id, reply) {
                            // The page's own number: a late reply after a browser replacement completes nothing.
                            if let Some((id, start)) = call_ids.lock().unwrap().pending.remove(&wire_id) {
                                if let Some(trace) = &mut profile {
                                    let duration = start.elapsed();
                                    if duration <= trace.elapsed() {
                                        trace.record(native_trace::Event::CallbackRoundTrip { duration });
                                    }
                                }
                                emit(RootMsg::plain(reply(&id.to_string())));
                            }
                        }
                    }
                    TO_DEVTOOLS => {
                        // One snapshot per explicit request, bounded even if the command is repeated.
                        let snapshot = last_devtools_snapshot.map_or(true, |t| t.elapsed() >= Duration::from_secs(2));
                        let opened = match &webview {
                            Browser::WebView2(view) => open_devtools(view, &writer, snapshot, surface_on.get(), pages.len(), personal_pages.len()),
                            Browser::Cef(host) => host.game(game_pid) && host.devtools(),
                        };
                        if opened && snapshot {
                            last_devtools_snapshot = Some(std::time::Instant::now());
                        }
                    }
                    TO_PROFILE => {
                        if profile.is_some() {
                            finish_profile(&writer, profile.take());
                                } else {
                            let backend = if matches!(webview, Browser::Cef(_)) { native_trace::Backend::Cef }
                                else { native_trace::Backend::WebView2 };
                            let mut trace = native_trace::TraceRecorder::start(backend, Duration::from_secs(15));
                            if root_ready { trace.record(native_trace::Event::RootReady); }
                            if surf_state.load(Ordering::Acquire) == SURF_ANNOUNCED {
                                trace.record(native_trace::Event::SurfaceReady);
                            }
                            seen_frames = paint_count.load(Ordering::Relaxed);
                            profile = Some(trace);
                            send(&writer, FROM_LOG, &[b"profile", b"Recording native NUI timings for 15 seconds; nui_profile stops early"]);
                        }
                    }
                    TO_SURFACE_OFF => {
                        game_refused_surface = true;
                        if surface_on.get() {
                            fall_back = Some(("vimp.dll cannot show the pictures (vimp.log says why)".into(), false));
                        }
                    }
                    TO_RAW_ROUTE => {
                        let (res, name) = (s(0).to_ascii_lowercase(), s(1));
                        if !valid_resource_name(&res) || name.is_empty() { return; }
                        let routes = native.borrow().routes.clone();
                        let mut routes = routes.lock().unwrap();
                        if s(2) == "1" {
                            routes.entry(res.clone()).or_default().insert(name.clone());
                        } else if let Some(names) = routes.get_mut(&res) {
                            names.remove(&name);
                            if names.is_empty() { routes.remove(&res); }
                        }
                        drop(routes);
                        let json = raw_route_json(&res, &name, s(2) == "1");
                        duis.raw_route(&json);
                        emit(RootMsg::plain(json));
                    }
                    TO_DUI_OPEN => {
                        let n = |i: usize| s(i).parse::<u32>().unwrap_or(0);
                        duis.create(target, &mut web, n(0), &s(1), n(2), n(3));
                    }
                    TO_DUI_CLOSE => duis.destroy(s(0).parse().unwrap_or(0)),
                    TO_DUI_URL => duis.navigate(s(0).parse().unwrap_or(0), &s(1)),
                    TO_DUI_MESSAGE => duis.message(s(0).parse().unwrap_or(0), &s(1)),
                    TO_DUI_MOUSE => duis.mouse(s(0).parse().unwrap_or(0), &s(1), &s(2), &s(3)),
                    _ => {}
                }
            }
        }
    });
    finish_profile(&writer, profile.take());
    if code == 0 { Ok(()) } else { Err(format!("NUI event loop returned {code}")) }
}

fn raw_route_json(res: &str, name: &str, enabled: bool) -> String {
    format!(r#"{{"t":"rawroute","res":{},"name":{},"enabled":{enabled}}}"#, js_str(res), js_str(name))
}

/// Intercepts `https://cfx-nui-<resource>/<path>` inside WebView2 so every resource runs in its own isolated
/// origin, matching FiveM's NUI origin layout. Supports CORS preflight and HTTP Range requests (`206`).
// Browser resource requests stay in-process. Routes use the exact same asset logic as WebView2.
fn cef_resource(files: &ResourceStore, personal: &PersonalStore, request: cef::Request<'_>) -> Option<cef::Response> {
    let uri: wry::http::Uri = request.url.parse().ok()?;
    let host = uri.host()?;
    let scheme = uri.scheme_str()?;
    if scheme == "https" && host.starts_with(CFX_HOST_PREFIX) && uri.port().is_none() {
        let parts = serve_cfx_parts(files, request.method, request.url, request.origin, request.range);
        return Some(cef::Response {
            status: parts.status,
            reason: parts.reason.into(),
            headers: parts.headers.into_iter().map(|(k,v)| (k.into(), v)).collect(),
            body: match parts.body {
                Some((arc, start, end)) => cef::Body::Shared(arc, start..end),
                None => cef::Body::Owned(parts.inline_body),
            },
        });
    }
    if scheme != "http" || uri.port().is_some() || !matches!(host, "nui.localhost" | "personal.localhost") {
        return None;
    }
    if !request.body.is_empty() || !matches!(request.method, "GET" | "HEAD") {
        return Some(cef::Response {
            status: 405, reason: "Method Not Allowed".into(), headers: Vec::new(), body: cef::Body::Empty,
        });
    }
    let personal_request = host == "personal.localhost";
    let root_document = !personal_request && uri.path() == "/";
    let mut builder = Request::builder().method(request.method).uri(uri);
    if let Some(value) = request.origin { builder = builder.header("Origin", value); }
    if let Some(value) = request.range { builder = builder.header("Range", value); }
    let req = builder.body(Vec::new()).ok()?;
    let resp = if personal_request { serve_personal(personal, req) } else { serve(files, req) };
    let (parts, body) = resp.into_parts();
    let mut headers: Vec<(String, String)> = parts.headers.iter()
        .filter_map(|(k, v)| Some((k.as_str().into(), v.to_str().ok()?.into()))).collect();
    if root_document {
        // Only the fixed bridge runs in the privileged root, never resource scripts.
        headers.push(("Content-Security-Policy".into(), concat!(
            "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; ",
            "frame-src https: http://personal.localhost; img-src data:; base-uri 'none'; ",
            "object-src 'none'; form-action 'none'; frame-ancestors 'none'"
        ).into()));
    }
    Some(cef::Response {
        status: parts.status.as_u16(),
        reason: parts.status.canonical_reason().unwrap_or("Unknown").into(),
        headers,
        body: if request.method == "HEAD" { cef::Body::Empty } else { cef::Body::Owned(body.into_owned()) },
    })
}

#[allow(clippy::too_many_arguments)]
fn start_cef(
    api: cef::Api, window: &tao::window::Window, event_loop: &tao::event_loop::EventLoop<Ev>,
    files: ResourceStore, personal: PersonalStore, routes: RawRoutes,
    (views, writer): (game_view::Shared, Arc<Mutex<TcpStream>>),
    frame_event: Arc<crate::nui_surface::Event>, paint_count: Arc<AtomicU64>, pid: u32,
) -> Result<cef::Host, &'static str> {
    use crate::nui_surface::{BgraPublisher, GpuFrames};
    let surface = Arc::new(Mutex::new(BgraPublisher::new(format!("Local\\vimp-nui-cef-surface-{pid}"), frame_event)));
    let paint_proxy = event_loop.create_proxy();
    let gpu_proxy = event_loop.create_proxy();
    let state_proxy = event_loop.create_proxy();
    let messages = event_loop.create_proxy();
    let (raw_proxy, media_proxy) = (event_loop.create_proxy(), event_loop.create_proxy());
    let failed = Arc::new(AtomicBool::new(false));
    // Chromium's pictures as textures, copied on the GPU (nui_surface.rs). Without a device for them, pixels.
    let gpu = match GpuFrames::new() {
        Ok(g) => {
            send(&writer, FROM_LOG, &[b"backend", format!("CEF pictures go to the game as shared textures ({})", g.adapter).as_bytes()]);
            Some(Mutex::new(g))
        }
        Err(e) => {
            send(&writer, FROM_LOG, &[b"backend", format!("CEF pictures go as pixels: {e}").as_bytes()]);
            None
        }
    };
    let shared_texture = gpu.is_some();
    let accelerated: Option<cef::Accelerated> = gpu.map(|gpu| {
        let (surface, failed, paint_count, writer) = (surface.clone(), failed.clone(), paint_count.clone(), writer.clone());
        Box::new(move |lent: &crate::nui_surface::Lent| {
            if failed.load(Ordering::Relaxed) { return; }
            let (Ok(mut surface), Ok(mut gpu)) = (surface.lock(), gpu.lock()) else { return };
            let result = surface.publish_texture(&mut gpu, lent, |a| {
                let _ = gpu_proxy.send_event(Ev::CefSurface(a));
            });
            if let Some(why) = gpu.logged.take() {
                send(&writer, FROM_LOG, &[b"backend", format!("CEF textures cannot be shared ({why}): pixels").as_bytes()]);
            }
            match result {
                Ok(true) => { paint_count.fetch_add(1, Ordering::Relaxed); gpu.failures = 0; }
                Ok(false) => {}
                Err(e) => {
                    // Chromium's texture cannot be read here at all: give the pages to WebView2.
                    gpu.failures += 1;
                    if gpu.failures == 1 {
                        send(&writer, FROM_LOG, &[b"backend", format!("CEF texture: {e}").as_bytes()]);
                    }
                    if gpu.failures >= 30 {
                        failed.store(true, Ordering::Relaxed);
                        let _ = gpu_proxy.send_event(Ev::CefFailed);
                    }
                }
            }
        }) as cef::Accelerated
    });
    cef::Host::create(api, cef::Options {
        parent_hwnd: window.hwnd() as isize, width_dip: 1280, height_dip: 720,
        // 120: a picture is ready closer to the game's next frame (a page that moves reaches the game a frame sooner).
        scale: 1.0, frame_rate: 120,
        // The only call site for devtools is the existing F8/ACL game command. No TCP listener.
        allow_devtools: true,
        shared_texture,
    }, cef::Callbacks {
        accelerated,
        paint: Box::new(move |pixels, width, height| {
            if failed.load(Ordering::Relaxed) { return; }
            if let Ok(mut surface) = surface.lock() {
                let result = surface.publish(pixels, width, height, width as usize * 4, |a| {
                    let _ = paint_proxy.send_event(Ev::CefSurface(a));
                });
                match result {
                    Ok(true) => { paint_count.fetch_add(1, Ordering::Relaxed); }
                    Ok(false) => {}
                    Err(_) => {
                        failed.store(true, Ordering::Relaxed);
                        let _ = paint_proxy.send_event(Ev::CefFailed);
                    }
                }
            }
        }),
        request: Box::new(move |request, later| {
            // A raw NUI callback: the game answers, later (as WebView2's deferral does).
            if let Some((res, name)) = parse_cfx_url(request.url) {
                if !origin_is_personal(request.origin) && raw_route_matches(&routes, &res, &name) {
                    let headers: Vec<(String, String)> = request.headers.split("\r\n").filter_map(|l| l.split_once(':'))
                        .map(|(k, v)| (k.trim().to_string(), v.trim().to_string())).collect();
                    let (text, metadata) = raw_call(request.method, request.url, request.origin, &headers, request.body);
                    if text.len() + metadata.len() + res.len() + name.len() + 64 > MAX_FRAME_BYTES {
                        return Some(cef::Response {
                            status: 413, reason: "Payload Too Large".into(), headers: Vec::new(), body: cef::Body::Empty,
                        });
                    }
                    if let Some(later) = later.take() {
                        let _ = raw_proxy.send_event(Ev::CefRawCall(CefRawCall { res, name, text, metadata, later }));
                    }
                    return None;
                }
            }
            game_view::serve(&views, &writer, &request).or_else(|| cef_resource(&files, &personal, request))
        }),
        media: Some(Box::new(move |name, origin, wanted, answer| {
            let _ = media_proxy.send_event(Ev::CefMedia(name.to_owned(), origin.to_owned(), wanted, answer));
        })),
        message: Box::new(move |message| { let _ = messages.send_event(Ev::CefMessage(message.to_owned())); }),
        state: Box::new(move |state| {
            if state < 0 { let _ = state_proxy.send_event(Ev::CefFailed); }
        }),
        log: Box::new(move |_severity, _message| {
            // Console content is available in DevTools; never flood the host IPC or log resource data.
        }),
    })
}

fn flush_pending_root(
    browser: &Browser, writer: &Arc<Mutex<TcpStream>>, pending: &mut Vec<RootMsg>,
    profile: &mut Option<native_trace::TraceRecorder>,
) {
    let count = pending.len();
    if let Some(trace) = profile {
        trace.record(native_trace::Event::RootReady);
        trace.record(native_trace::Event::OutboundQueue { messages: count.min(u32::MAX as usize) as u32 });
    }
    for msg in pending.drain(..) { post_root_msg(browser, &msg); }
    send(writer, FROM_LOG, &[b"root", format!("ready (flushed {count} queued)").as_bytes()]);
}

fn finish_profile(writer: &Arc<Mutex<TcpStream>>, profile: Option<native_trace::TraceRecorder>) {
    let Some(profile) = profile else { return; };
    let Some(local) = std::env::var_os("LOCALAPPDATA") else {
        send(writer, FROM_LOG, &[b"profile", b"Trace not written: LOCALAPPDATA is unavailable"]);
        return;
    };
    let dir = PathBuf::from(local).join("ViMP").join("nui-traces");
    let time = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap_or_default().as_nanos();
    let file = format!("nui-{time}-{}.json", std::process::id());
    let status = std::fs::create_dir_all(&dir).and_then(|_| profile.finish_to_new_file(&dir.join(&file)));
    let message = match status {
        Ok(()) => format!("Native NUI trace saved in %LOCALAPPDATA%\\ViMP\\nui-traces: {file}"),
        Err(e) => format!("Native NUI trace not written: {}", e.kind()),
    };
    send(writer, FROM_LOG, &[b"profile", message.as_bytes()]);
}

fn announce_surface(
    writer: &Arc<Mutex<TcpStream>>, a: &crate::nui_surface::Announce, frame_event: &str,
    input: &str, input_event: &str,
) {
    let (width, height) = (a.width.to_string(), a.height.to_string());
    send(writer, FROM_SURFACE, &[a.section.as_bytes(), width.as_bytes(), height.as_bytes(),
        frame_event.as_bytes(), input.as_bytes(), input_event.as_bytes()]);
}

// Resource declarations survive switching to WebView2. Event payloads are intentionally
// not replayed: they can describe side effects or trigger a second Lua callback. The new
// page receives subsequent messages normally. No persistent copy of user data is made.
#[derive(Default)]
struct CefReplay {
    pages: Vec<(String, RootMsg)>,
    personal: Vec<(String, RootMsg)>,
    focus: Option<RootMsg>,
}

impl CefReplay {
    fn observe(&mut self, msg: &RootMsg) {
        let Some(kind) = json_string_field(&msg.primary, "t") else { return };
        let update = |pages: &mut Vec<(String, RootMsg)>, key, add| {
            if let Some(name) = json_string_field(&msg.primary, key) {
                pages.retain(|(n, _)| n != &name);
                if add { pages.push((name, msg.clone())); }
            }
        };
        match kind.as_str() {
            "page" => update(&mut self.pages, "res", true),
            "drop" => {
                if self.focus.as_ref().and_then(|f| json_string_field(&f.primary, "res"))
                    == json_string_field(&msg.primary, "res") { self.focus = None; }
                update(&mut self.pages, "res", false);
            }
            "ppage" => update(&mut self.personal, "name", true),
            "pdrop" => update(&mut self.personal, "name", false),
            "focus" => self.focus = Some(msg.clone()),
            _ => {}
        }
    }

    fn rebuild(&self) -> Vec<RootMsg> {
        self.pages.iter().chain(self.personal.iter()).map(|(_, msg)| msg.clone())
            .chain(self.focus.iter().cloned()).collect()
    }
}

#[link(name = "shell32")]
extern "system" {
    fn ShellExecuteW(hwnd: *mut core::ffi::c_void, op: *const u16, file: *const u16, params: *const u16,
                     dir: *const u16, show: i32) -> *mut core::ffi::c_void;
}
fn shell_open_url(url: &str) -> bool {
    let wide = |s: &str| s.encode_utf16().chain(std::iter::once(0)).collect::<Vec<u16>>();
    unsafe { ShellExecuteW(std::ptr::null_mut(), wide("open").as_ptr(), wide(url).as_ptr(), std::ptr::null(), std::ptr::null(), 1) as isize > 32 }
}

fn install_cfx_nui_protocol(webview: &wry::WebView, files: ResourceStore, native: Rc<RefCell<NativeCalls>>, writer: Arc<Mutex<TcpStream>>) {
    use webview2_com::Microsoft::Web::WebView2::Win32::{
        ICoreWebView2_2, ICoreWebView2_22, COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,
        COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL,
    };
    use webview2_com::{take_pwstr, WebResourceRequestedEventHandler};
    use windows::Win32::UI::Shell::SHCreateMemStream;
    use windows_core::{Interface, HSTRING, PWSTR};
    use wry::WebViewExtWindows;

    let result: windows_core::Result<()> = (|| unsafe {
        let core = webview.controller().CoreWebView2()?;
        let env = core.cast::<ICoreWebView2_2>()?.Environment()?;
        let filter = HSTRING::from("https://cfx-nui-*/*");
        if let Ok(core22) = core.cast::<ICoreWebView2_22>() {
            core22.AddWebResourceRequestedFilterWithRequestSourceKinds(
                &filter,
                COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,
                COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL,
            )?;
        } else {
            core.AddWebResourceRequestedFilter(&filter, COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL)?;
        }
        let mut token = 0i64;
        core.add_WebResourceRequested(
            &WebResourceRequestedEventHandler::create(Box::new(move |_, args| {
                let Some(args) = args else {
                    return Ok(());
                };
                let req = args.Request()?;
                let mut uri_raw = PWSTR::null();
                req.Uri(&mut uri_raw)?;
                let uri = take_pwstr(uri_raw);
                if parse_cfx_url(&uri).is_none() {
                    return Ok(());
                }
                let mut method_raw = PWSTR::null();
                req.Method(&mut method_raw)?;
                let method = take_pwstr(method_raw);
                let headers = req.Headers()?;
                let get_header = |name: &str| -> Option<String> {
                    let hname = HSTRING::from(name);
                    let mut val = PWSTR::null();
                    if headers.GetHeader(&hname, &mut val).is_ok() && !val.is_null() {
                        Some(take_pwstr(val))
                    } else {
                        None
                    }
                };
                let origin = get_header("Origin");
                let range = get_header("Range");
                let (res, name) = parse_cfx_url(&uri).unwrap();
                if !origin_is_personal(origin.as_deref()) && native.borrow().matches(&res, &name) {
                    let mut all = Vec::new();
                    let iter = headers.GetIterator()?;
                    let mut has = windows_core::BOOL::default();
                    iter.HasCurrentHeader(&mut has)?;
                    while has.as_bool() {
                        let (mut k, mut v) = (PWSTR::null(), PWSTR::null());
                        iter.GetCurrentHeader(&mut k, &mut v)?;
                        all.push((take_pwstr(k), take_pwstr(v)));
                        iter.MoveNext(&mut has)?;
                    }
                    let mut body = Vec::new();
                    if let Ok(stream) = req.Content() {
                        loop {
                            let mut buffer = [0u8; 16384];
                            let mut read = 0u32;
                            stream.Read(buffer.as_mut_ptr().cast(), buffer.len() as u32, Some(&mut read)).ok()?;
                            if read == 0 { break; }
                            body.extend_from_slice(&buffer[..read as usize]);
                            if body.len() > MAX_FRAME_BYTES / 2 {
                                eprintln!("vimp nui: raw callback request exceeds the frame limit");
                                return Err(windows_core::Error::from_hresult(windows_core::HRESULT(0x8007000eu32 as i32)));
                            }
                        }
                    }
                    let (text, metadata) = raw_call(&method, &uri, origin.as_deref(), &all, &body);
                    let mut calls = native.borrow_mut();
                    let Some(id) = calls.allocate() else { return Ok(()) };
                    let id_text = id.to_string();
                    let fields = [res.as_bytes(), name.as_bytes(), text.as_bytes(), id_text.as_bytes(), metadata.as_bytes()];
                    if 1 + fields.iter().map(|f| f.len() + 4).sum::<usize>() > MAX_FRAME_BYTES {
                        eprintln!("vimp nui: raw callback request exceeds the frame limit");
                        return Err(windows_core::Error::from_hresult(windows_core::HRESULT(0x8007000eu32 as i32)));
                    }
                    let deferral = args.GetDeferral()?;
                    let done = Done::WebView2 { args: args.clone(), deferral, env: env.clone() };
                    calls.pending.insert(id, NativeCall { done, started: std::time::Instant::now(), resource: res.clone() });
                    drop(calls);
                    if let Err(e) = send_checked(&writer, FROM_CALL, &fields) {
                        eprintln!("vimp nui: could not send raw callback: {e}");
                        let call = native.borrow_mut().pending.remove(&id);
                        if let Some(call) = call {
                            if let Err(e) = complete_native_call(call, 503, "Content-Type: text/plain\r\n", b"NUI callback unavailable") {
                                eprintln!("vimp nui: could not complete raw callback: {e}");
                            }
                        }
                    }
                    return Ok(());
                }
                let resp = serve_cfx_parts(&files, &method, &uri, origin.as_deref(), range.as_deref());
                let mut hdr_text = String::with_capacity(192);
                for (name, value) in &resp.headers {
                    hdr_text.push_str(name);
                    hdr_text.push_str(": ");
                    hdr_text.push_str(value);
                    hdr_text.push_str("\r\n");
                }
                let reason = HSTRING::from(resp.reason);
                let hdr_h = HSTRING::from(hdr_text);
                let slice = resp.body_slice();
                let stream = if slice.is_empty() { None } else { SHCreateMemStream(Some(slice)) };
                let web_resp = env.CreateWebResourceResponse(stream.as_ref(), resp.status as i32, &reason, &hdr_h)?;
                args.SetResponse(&web_resp)?;
                Ok(())
            })),
            &mut token,
        )?;
        Ok(())
    })();
    if let Err(e) = result {
        eprintln!("vimp nui: could not register https://cfx-nui-* handler: {e}");
    }
}

/// A DevTools protocol call on the root page (in-game mode: the game's input, the focus emulation). Calls go to the
/// browser in the order made; the answer is not waited for.
pub(crate) fn cdp(webview: &wry::WebView, method: &str, params: &str) {
    use webview2_com::CallDevToolsProtocolMethodCompletedHandler;
    use windows_core::HSTRING;
    use wry::WebViewExtWindows;
    let result: windows_core::Result<()> = (|| unsafe {
        let core = webview.controller().CoreWebView2()?;
        core.CallDevToolsProtocolMethod(
            &HSTRING::from(method),
            &HSTRING::from(params),
            &CallDevToolsProtocolMethodCompletedHandler::create(Box::new(|_, _| Ok(()))),
        )
    })();
    if let Err(e) = result {
        eprintln!("vimp nui: {method}: {e}");
    }
}

/// In-game mode: the page is drawn at the game's monitor's scale, not at the one of the monitor nearest the
/// off-screen window (which can be another), so pages look as they do over the game in the window mode.
/// `scale` 0: back to WebView2's own (the monitor the window is on), for the window mode.
pub(crate) fn set_page_scale(webview: &wry::WebView, scale: f64) {
    use webview2_com::Microsoft::Web::WebView2::Win32::ICoreWebView2Controller3;
    use windows_core::Interface;
    use wry::WebViewExtWindows;
    let result: windows_core::Result<()> = (|| unsafe {
        let c3 = webview.controller().cast::<ICoreWebView2Controller3>()?;
        if scale <= 0.0 {
            return c3.SetShouldDetectMonitorScaleChanges(true);
        }
        c3.SetShouldDetectMonitorScaleChanges(false)?;
        c3.SetRasterizationScale(scale)
    })();
    if let Err(e) = result {
        eprintln!("vimp nui: could not set the page scale: {e}");
    }
}

/// Opens the local DevTools frontend from the F8 command. Sampling doesn't need a remote-debugging port.
fn open_devtools(
    webview: &wry::WebView,
    writer: &Arc<Mutex<TcpStream>>,
    snapshot: bool,
    surface: bool,
    pages: usize,
    personal_pages: usize,
) -> bool {
    use wry::WebViewExtWindows;
    let result: windows_core::Result<()> = (|| unsafe {
        let core = webview.controller().CoreWebView2()?;
        core.Settings()?.SetAreDevToolsEnabled(true)?;
        core.OpenDevToolsWindow()?;
        if snapshot {
            let mode = if surface { "in-game surface" } else { "overlay window" };
            devtools_log(writer, &format!(
                "Chromium (WebView2), {mode}, {pages} resource pages, {personal_pages} personal pages. Use Performance to record/export a trace; Network or Memory for deeper inspection."
            ));
            devtools_sample(&core, writer, "Runtime.getHeapUsage", "JS heap", &[
                ("usedSize", "used bytes"),
                ("totalSize", "allocated bytes"),
            ]);
            devtools_sample(&core, writer, "Memory.getDOMCounters", "DOM", &[
                ("documents", "documents"),
                ("nodes", "nodes"),
                ("jsEventListeners", "JS event listeners"),
            ]);
        }
        Ok(())
    })();
    if let Err(e) = result {
        devtools_log(writer, &format!("could not open DevTools: {e}"));
        return false;
    }
    true
}

fn devtools_log(writer: &Arc<Mutex<TcpStream>>, msg: &str) {
    eprintln!("vimp nui: {msg}");
    send(writer, FROM_LOG, &[b"devtools", msg.as_bytes()]);
}

/// Read-only, single-target inspection. No enabling domains or sharing generic CDP access with resources.
fn devtools_sample(
    core: &webview2_com::Microsoft::Web::WebView2::Win32::ICoreWebView2,
    writer: &Arc<Mutex<TcpStream>>,
    method: &'static str,
    group: &'static str,
    fields: &'static [(&'static str, &'static str)],
) {
    use webview2_com::CallDevToolsProtocolMethodCompletedHandler;
    use windows_core::HSTRING;

    let callback_writer = Arc::clone(writer);
    let callback = CallDevToolsProtocolMethodCompletedHandler::create(Box::new(move |status, json| {
        let mut values = Vec::new();
        if status.is_ok() && json.len() <= 4096 {
            for &(field, unit) in fields {
                if let Some(value) = devtools_counter(&json, field) {
                    values.push(format!("{value} {unit}"));
                }
            }
        }
        let detail = if values.is_empty() { "unavailable".to_string() } else { values.join(", ") };
        devtools_log(&callback_writer, &format!("Chromium root target {group} (not whole game, child targets may differ): {detail}"));
        Ok(())
    }));
    let result = unsafe { core.CallDevToolsProtocolMethod(&HSTRING::from(method), &HSTRING::from("{}"), &callback) };
    if result.is_err() {
        devtools_log(writer, &format!("Chromium root target {group}: unavailable"));
    }
}

/// Only accept a numeric value from the named top-level response field, never raw response content.
fn devtools_counter(json: &str, field: &str) -> Option<u64> {
    let value = find_json_field(json, field)?;
    let end = value.find(|c: char| c == ',' || c == '}')?;
    let number = value[..end].trim_end();
    if !number.as_bytes().first().is_some_and(u8::is_ascii_digit)
        || !number.bytes().all(|b| b.is_ascii_digit() || matches!(b, b'.' | b'e' | b'E' | b'+' | b'-'))
    {
        return None;
    }
    if let Ok(integer) = number.parse() {
        return Some(integer);
    }
    // CDP calls these values "number" and may encode an integral value with a decimal or exponent.
    let exact: f64 = number.parse().ok()?;
    (exact.is_finite() && (0.0..=9_007_199_254_740_991.0).contains(&exact) && exact.fract() == 0.0)
        .then_some(exact as u64)
}

/// Makes the pages behave like a game's UI and not like a browser, as FiveM's NUI does: no context menu on a
/// right click (Back, Reload, Print...), no browser shortcuts (F5, Ctrl+R, Ctrl+P, Ctrl+F, Alt+Left...), no
/// zoom (Ctrl+wheel, Ctrl+plus/minus) and no status bar with link addresses. Editing keys (typing, Ctrl+C/V in
/// a field) still work. `VIMP_NUI_DEVTOOLS` leaves everything as it was, for debugging pages.
pub(crate) fn game_like(webview: &wry::WebView) {
    use webview2_com::Microsoft::Web::WebView2::Win32::ICoreWebView2Settings3;
    use windows_core::Interface;
    use wry::WebViewExtWindows;
    let result: windows_core::Result<()> = (|| unsafe {
        let settings = webview.controller().CoreWebView2()?.Settings()?;
        settings.SetAreDefaultContextMenusEnabled(false)?;
        settings.SetIsZoomControlEnabled(false)?;
        settings.SetIsStatusBarEnabled(false)?;
        settings.cast::<ICoreWebView2Settings3>()?.SetAreBrowserAcceleratorKeysEnabled(false)?;
        Ok(())
    })();
    if let Err(e) = result {
        eprintln!("vimp nui: could not turn the browser features off: {e}");
    }
}

/// Handles a JSON IPC message posted by `ROOT` (`root_ready`, `call`, `open_url`, or `log`).
#[derive(Default)]
struct CallIds {
    next: u32,
    pending: HashMap<u32, (u32, std::time::Instant)>,
}

impl CallIds {
    fn register(&mut self, browser_id: u32) -> Option<u32> {
        if self.pending.len() >= 2048 {
            self.pending.retain(|_, (_, start)| start.elapsed() < Duration::from_secs(31));
            if self.pending.len() >= 2048 { return None; }
        }
        self.next = self.next.checked_add(1)?;
        self.pending.insert(self.next, (browser_id, std::time::Instant::now()));
        Some(self.next)
    }
}

/// `ids`: the root's own numbering of its callbacks (None for a DUI, which numbers its own).
fn handle_ipc(
    calls: &Arc<Mutex<TcpStream>>, proxy: &tao::event_loop::EventLoopProxy<Ev>,
    ids: Option<&Arc<Mutex<CallIds>>>, raw: &str,
) {
    match parse_ipc(raw) {
        Some(IpcMsg::RootReady) => {
            let _ = proxy.send_event(Ev::RootReady);
        }
        Some(IpcMsg::Call { id, res, name, body, metadata }) => {
            if !valid_resource_name(&res) {
                return;
            }
            let Ok(browser_id) = id.parse::<u32>() else { return };
            // Do not reuse browser-local IDs after a renderer replacement. A late reply
            // from the game must never complete a new backend's callback.
            let wire_id = match ids { Some(ids) => ids.lock().unwrap().register(browser_id), None => Some(browser_id) };
            if let Some(wire_id) = wire_id {
                let wire = wire_id.to_string();
                let mut fields = vec![res.as_bytes(), name.as_bytes(), body.as_bytes(), wire.as_bytes()];
                if let Some(ref metadata) = metadata { fields.push(metadata.as_bytes()); }
                send(calls, FROM_CALL, &fields);
            }
        }
        Some(IpcMsg::Say { res, level, msg }) => {
            if !valid_resource_name(&res) {
                return;
            }
            let clean: String = msg.chars().filter(|c| !c.is_control() || *c == '\n' || *c == '\t').take(16384).collect();
            send(calls, FROM_CONSOLE, &[res.as_bytes(), level.as_bytes(), clean.as_bytes()]);
        }
        Some(IpcMsg::OpenUrl { url }) => {
            open_external(&url);
        }
        Some(IpcMsg::Media { res, mic, cam }) => {
            let _ = proxy.send_event(Ev::Media(res, mic, cam));
        }
        Some(IpcMsg::Log { res, msg, stack }) => {
            if !valid_resource_name(&res) {
                return;
            }
            let clean: String = msg.chars().take(512).collect();
            match stack {
                Some(stack) => {
                    let stack: String = stack.chars().take(2048).collect();
                    send(calls, FROM_LOG, &[res.as_bytes(), clean.as_bytes(), stack.as_bytes()]);
                }
                None => send(calls, FROM_LOG, &[res.as_bytes(), clean.as_bytes()]),
            }
        }
        None => {}
    }
}

#[derive(Debug, PartialEq, Eq)]
enum IpcMsg {
    RootReady,
    Say { res: String, level: String, msg: String },
    Call { id: String, res: String, name: String, body: String, metadata: Option<String> },
    OpenUrl { url: String },
    Media { res: String, mic: bool, cam: bool },
    Log { res: String, msg: String, stack: Option<String> },
}

/// Parses a flat JSON object sent by `ROOT` (`window.ipc.postMessage(JSON.stringify(...))`).
fn parse_ipc(raw: &str) -> Option<IpcMsg> {
    let t = json_string_field(raw, "t")?;
    match t.as_str() {
        "root_ready" => Some(IpcMsg::RootReady),
        "say" => Some(IpcMsg::Say {
            res: json_string_field(raw, "res")?,
            level: json_string_field(raw, "level")?,
            msg: json_string_field(raw, "msg")?,
        }),
        "call" => Some(IpcMsg::Call {
            id: json_string_or_u64_field(raw, "id")?,
            res: json_string_field(raw, "res")?,
            name: json_string_field(raw, "name")?,
            body: json_string_field(raw, "body").unwrap_or_else(|| "{}".to_string()),
            metadata: json_string_field(raw, "metadata"),
        }),
        "media" => Some(IpcMsg::Media {
            res: json_string_field(raw, "res")?,
            mic: json_string_or_u64_field(raw, "mic")? == "1",
            cam: json_string_or_u64_field(raw, "cam")? == "1",
        }),
        "open_url" => Some(IpcMsg::OpenUrl { url: json_string_field(raw, "url")? }),
        "log" => Some(IpcMsg::Log {
            res: json_string_field(raw, "res")?,
            msg: json_string_field(raw, "msg")?,
            stack: json_string_field(raw, "stack"),
        }),
        _ => None,
    }
}

/// Extracts a JSON string value for `"key": "..."` from a top-level JSON object (no external crates).
fn find_json_field<'a>(obj: &'a str, key: &str) -> Option<&'a str> {
    let mut rest = obj.trim_start();
    if !rest.starts_with('{') {
        return None;
    }
    rest = &rest[1..];
    loop {
        rest = rest.trim_start();
        if rest.is_empty() || rest.starts_with('}') {
            return None;
        }
        if rest.starts_with(',') {
            rest = &rest[1..];
            continue;
        }
        let (k, after_k) = take_json_str(rest)?;
        let after_colon = after_k.trim_start().strip_prefix(':')?.trim_start();
        if k == key {
            return Some(after_colon);
        }
        rest = skip_json_value(after_colon)?;
    }
}

fn json_string_field(obj: &str, key: &str) -> Option<String> {
    take_json_str(find_json_field(obj, key)?).map(|(s, _)| s)
}

fn json_string_or_u64_field(obj: &str, key: &str) -> Option<String> {
    let v = find_json_field(obj, key)?;
    if v.starts_with('"') {
        take_json_str(v).map(|(s, _)| s)
    } else {
        let end = v.find(|c: char| !c.is_ascii_digit()).unwrap_or(v.len());
        (end > 0).then(|| v[..end].to_string())
    }
}

fn take_json_str(s: &str) -> Option<(String, &str)> {
    let mut chars = s.char_indices();
    if chars.next()?.1 != '"' {
        return None;
    }
    let mut out = String::new();
    while let Some((i, c)) = chars.next() {
        match c {
            '"' => return Some((out, &s[i + 1..])),
            '\\' => {
                let (_, esc) = chars.next()?;
                match esc {
                    '"' => out.push('"'),
                    '\\' => out.push('\\'),
                    '/' => out.push('/'),
                    'b' => out.push('\u{0008}'),
                    'f' => out.push('\u{000C}'),
                    'n' => out.push('\n'),
                    'r' => out.push('\r'),
                    't' => out.push('\t'),
                    'u' => {
                        fn read_hex4(it: &mut std::str::CharIndices<'_>) -> Option<u16> {
                            let mut v = 0u16;
                            for _ in 0..4 {
                                let (_, d) = it.next()?;
                                v = (v << 4) | d.to_digit(16)? as u16;
                            }
                            Some(v)
                        }
                        let u = read_hex4(&mut chars)?;
                        if (0xD800..=0xDBFF).contains(&u) {
                            let (_, b) = chars.next()?;
                            let (_, u2) = chars.next()?;
                            if b == '\\' && u2 == 'u' {
                                let lo = read_hex4(&mut chars)?;
                                if (0xDC00..=0xDFFF).contains(&lo) {
                                    let cp = 0x10000 + (((u as u32 - 0xD800) << 10) | (lo as u32 - 0xDC00));
                                    if let Some(ch) = char::from_u32(cp) {
                                        out.push(ch);
                                    }
                                }
                            }
                        } else if let Some(ch) = char::from_u32(u as u32) {
                            out.push(ch);
                        }
                    }
                    _ => return None,
                }
            }
            _ => out.push(c),
        }
    }
    None
}

fn skip_json_value(s: &str) -> Option<&str> {
    let s = s.trim_start();
    if s.starts_with('"') {
        return take_json_str(s).map(|(_, r)| r);
    }
    if s.starts_with('{') || s.starts_with('[') {
        let mut depth = 0usize;
        let mut in_str = false;
        let mut esc = false;
        for (i, c) in s.char_indices() {
            if in_str {
                if esc {
                    esc = false;
                } else if c == '\\' {
                    esc = true;
                } else if c == '"' {
                    in_str = false;
                }
                continue;
            }
            match c {
                '"' => in_str = true,
                '{' | '[' => depth += 1,
                '}' | ']' => {
                    depth = depth.saturating_sub(1);
                    if depth == 0 {
                        return Some(&s[i + c.len_utf8()..]);
                    }
                }
                _ => {}
            }
        }
        return None;
    }
    let end = s.find(|c: char| matches!(c, ',' | '}' | ']') || c.is_whitespace()).unwrap_or(s.len());
    (end > 0).then(|| &s[end..])
}

/// An address a page may hand to Windows: `https:`, `http:` (to a host) or `discord:`, short, and with no space,
/// quote or control character that ShellExecute or a command line could read another way. No `file:`,
/// `ms-settings:`, `javascript:` nor any other scheme.
fn external_link_allowed(url: &str) -> bool {
    if url.is_empty() || url.len() > 2048 || url.chars().any(|c| c.is_control() || c.is_whitespace() || matches!(c, '"' | '<' | '>' | '\\' | '^' | '`' | '|')) {
        return false;
    }
    let Some((scheme, rest)) = url.split_once(':') else {
        return false;
    };
    match scheme.to_ascii_lowercase().as_str() {
        "https" | "http" => rest.starts_with("//") && rest[2..].split(['/', '?', '#']).next().is_some_and(|h| !h.is_empty()),
        "discord" => !rest.is_empty(),
        _ => false,
    }
}

/// Parses `https://cfx-nui-<resource>/<path>` into `(resource_lower, decoded_path)`.
fn parse_cfx_url(url: &str) -> Option<(String, String)> {
    let rest = url.strip_prefix("https://").or_else(|| url.strip_prefix("HTTPS://"))?;
    let (host, tail) = match rest.find(['/', '?', '#']) {
        Some(i) => (&rest[..i], &rest[i..]),
        None => (rest, "/"),
    };
    let host_low = host.to_ascii_lowercase();
    let res = host_low.strip_prefix(CFX_HOST_PREFIX)?;
    if !valid_resource_name(res) {
        return None;
    }
    let path_part = tail.split(['?', '#']).next().unwrap_or("/");
    let decoded = percent_decode(path_part.trim_start_matches('/'));
    Some((res.to_string(), decoded))
}

fn cfx_origin(res: &str) -> String {
    format!("https://{CFX_HOST_PREFIX}{}", res.to_ascii_lowercase())
}

/// The pages' own addresses (the root, the resources' `cfx-nui-*` origins, and the player's pages), which
/// the window may navigate to.
fn is_own_page(url: &str) -> bool {
    let lower = url.to_ascii_lowercase();
    if lower == "about:blank" {
        return true;
    }
    if parse_cfx_url(url).is_some() {
        return true;
    }
    let rest = lower.strip_prefix("http://").or_else(|| lower.strip_prefix("https://"));
    rest.is_some_and(|r| {
        let host = r.split(['/', '?', '#']).next().unwrap_or("");
        host == "nui.localhost" || host == "personal.localhost"
    })
}

/// How many addresses the pages may hand to Windows: one a second, and OPENS_PER_MINUTE in any minute.
#[derive(Default)]
struct OpenGate(std::collections::VecDeque<std::time::Instant>);

const OPENS_PER_MINUTE: usize = 6;

impl OpenGate {
    fn pass(&mut self, now: std::time::Instant) -> bool {
        while self.0.front().is_some_and(|t| now.duration_since(*t) >= Duration::from_secs(60)) {
            self.0.pop_front();
        }
        if self.0.len() >= OPENS_PER_MINUTE || self.0.back().is_some_and(|t| now.duration_since(*t) < Duration::from_secs(1)) {
            return false;
        }
        self.0.push_back(now);
        true
    }
}

/// Hands an allowed address to Windows, as often as `OpenGate` lets it (a page cannot open a flood of tabs).
pub(crate) fn open_external(url: &str) {
    static GATE: Mutex<OpenGate> = Mutex::new(OpenGate(std::collections::VecDeque::new()));
    if !external_link_allowed(url) {
        eprintln!("vimp nui: not opening {:?}: only https, http and discord links", url.chars().take(200).collect::<String>());
        return;
    }
    if !GATE.lock().unwrap().pass(std::time::Instant::now()) {
        return;
    }
    if !shell_open_url(url) {
        eprintln!("vimp nui: Windows could not open {url}");
    }
}

fn send(w: &Arc<Mutex<TcpStream>>, kind: u8, fields: &[&[u8]]) {
    if let Err(e) = send_checked(w, kind, fields) {
        eprintln!("vimp nui: could not send frame {kind}: {e}");
    }
}

fn send_checked(w: &Arc<Mutex<TcpStream>>, kind: u8, fields: &[&[u8]]) -> std::io::Result<()> {
    let mut body = vec![kind];
    for f in fields {
        body.extend_from_slice(&(f.len() as u32).to_le_bytes());
        body.extend_from_slice(f);
    }
    let mut out = (body.len() as u32).to_le_bytes().to_vec();
    out.extend_from_slice(&body);
    w.lock().unwrap().write_all(&out)
}

#[cfg(test)]
#[test]
fn send_checked_reports_a_closed_socket() {
    let listener = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
    let socket = TcpStream::connect(listener.local_addr().unwrap()).unwrap();
    let _peer = listener.accept().unwrap();
    socket.shutdown(std::net::Shutdown::Write).unwrap();
    let writer = Arc::new(Mutex::new(socket));
    assert!(send_checked(&writer, FROM_CALL, &[b"request"]).is_err());
}

fn base64(bytes: &[u8]) -> String {
    const DIGITS: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity(bytes.len().div_ceil(3) * 4);
    for chunk in bytes.chunks(3) {
        let a = chunk[0];
        let b = chunk.get(1).copied().unwrap_or(0);
        let c = chunk.get(2).copied().unwrap_or(0);
        out.push(DIGITS[(a >> 2) as usize] as char);
        out.push(DIGITS[(((a & 3) << 4) | (b >> 4)) as usize] as char);
        out.push(if chunk.len() > 1 { DIGITS[(((b & 15) << 2) | (c >> 6)) as usize] as char } else { '=' });
        out.push(if chunk.len() > 2 { DIGITS[(c & 63) as usize] as char } else { '=' });
    }
    out
}

#[cfg(test)]
#[test]
fn base64_raw_nui_bytes() {
    assert_eq!(base64(&[]), "");
    assert_eq!(base64(b"a"), "YQ==");
    assert_eq!(base64(b"ab"), "YWI=");
    assert_eq!(base64(b"abc"), "YWJj");
    assert_eq!(base64(&[0, 255, 128, 65]), "AP+AQQ==");
}

#[cfg(test)]
#[test]
fn raw_nui_route_and_response_validation() {
    let mut native = NativeCalls::default();
    native.routes.lock().unwrap().entry("shop".into()).or_default().insert("api".into());
    assert!(native.matches("shop", "api/item"));
    assert!(native.matches("shop", "api"));
    assert!(!native.matches("shop", "apix/item"));
    assert!(!native.matches("other", "api"));
    assert_eq!(native.allocate(), Some(0x8000_0001));
    native.next = u32::MAX;
    assert_eq!(native.allocate(), Some(0x8000_0000));
    let (status, headers) = parse_raw_response(r#"{"status":201,"headers":{"x-one":"a","x-multi":["b","c"]}}"#).unwrap();
    assert_eq!(status, 201);
    assert!(headers.contains("x-one: a\r\n"));
    assert!(headers.contains("x-multi: b\r\nx-multi: c\r\n"));
    assert!(parse_raw_response(r#"{"status":99,"headers":{}}"#).is_none());
    assert!(parse_raw_response(r#"{"status":200,"headers":{"x-ok":"a\r\nbad: b"}}"#).is_none());
    assert_eq!(parse_raw_response(r#"{"status":200,"headers":[]}"#), Some((200, String::new())));
}

/// A resource name the game may send: 1 to 64 of A-Z a-z 0-9 _ - (client/script_guard.h).
fn valid_resource_name(s: &str) -> bool {
    !s.is_empty() && s.len() <= 64 && s.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'_' || b == b'-')
}

/// The path of a file in a resource: relative, '/' between non-empty parts, none "." or "..", and no
/// character a URL or Windows path could read another way (client/script_guard.h).
fn valid_file_path(s: &str) -> bool {
    !s.is_empty()
        && s.len() <= 260
        && !s.starts_with('/')
        && s.split('/').all(|p| {
            !p.is_empty()
                && p != "."
                && p != ".."
                && !p.chars().any(|c| c.is_control() || matches!(c, '\\' | ':' | '*' | '?' | '"' | '<' | '>' | '|'))
        })
}

/// A JavaScript string literal (JSON's rules, which JavaScript reads).
fn js_str(s: &str) -> String {
    let mut o = String::with_capacity(s.len() + 2);
    o.push('"');
    for c in s.chars() {
        match c {
            '"' => o.push_str("\\\""),
            '\\' => o.push_str("\\\\"),
            '\n' => o.push_str("\\n"),
            '\r' => o.push_str("\\r"),
            '\t' => o.push_str("\\t"),
            '\u{2028}' => o.push_str("\\u2028"),
            '\u{2029}' => o.push_str("\\u2029"),
            c if (c as u32) < 0x20 => o.push_str(&format!("\\u{:04x}", c as u32)),
            c => o.push(c),
        }
    }
    o.push('"');
    o
}

fn mime(path: &str) -> &'static str {
    let ext = path.rsplit('.').next().unwrap_or("").to_ascii_lowercase();
    match ext.as_str() {
        "html" | "htm" => "text/html; charset=utf-8",
        "js" | "mjs" | "cjs" => "text/javascript; charset=utf-8",
        "css" => "text/css; charset=utf-8",
        "json" | "map" => "application/json",
        "webmanifest" => "application/manifest+json",
        "xml" => "application/xml; charset=utf-8",
        "txt" => "text/plain; charset=utf-8",
        "wasm" => "application/wasm",
        "svg" => "image/svg+xml",
        "png" => "image/png",
        "jpg" | "jpeg" => "image/jpeg",
        "webp" => "image/webp",
        "avif" => "image/avif",
        "gif" => "image/gif",
        "ico" => "image/x-icon",
        "woff" => "font/woff",
        "woff2" => "font/woff2",
        "ttf" => "font/ttf",
        "otf" => "font/otf",
        "ogg" => "audio/ogg",
        "mp3" => "audio/mpeg",
        "wav" => "audio/wav",
        "m4a" => "audio/mp4",
        "flac" => "audio/flac",
        "aac" => "audio/aac",
        "webm" => "video/webm",
        "mp4" => "video/mp4",
        "glb" => "model/gltf-binary",
        "gltf" => "model/gltf+json",
        _ => "application/octet-stream",
    }
}

/// O(1) zero-copy lookup using the case-folded resource key.
fn lookup_file(files: &ResourceStore, res_lower: &str, file: &str) -> Option<Arc<[u8]>> {
    files.lock().unwrap().get(res_lower).and_then(|m| m.get(file).cloned())
}

/// Rewrites `nui://<resource>/<path>` to `https://cfx-nui-<resource>/<path>` in HTML and CSS.
fn rewrite_nui_urls(text: &str) -> Cow<'_, str> {
    if !text.to_ascii_lowercase().contains("nui://") {
        return Cow::Borrowed(text);
    }
    let bytes = text.as_bytes();
    let mut out = String::with_capacity(text.len() + 32);
    let mut i = 0;
    while i < bytes.len() {
        if i + 6 <= bytes.len() && bytes[i..i + 6].eq_ignore_ascii_case(b"nui://") {
            let start = i + 6;
            let mut end = start;
            while end < bytes.len() {
                let b = bytes[end];
                if b.is_ascii_alphanumeric() || b == b'_' || b == b'-' {
                    end += 1;
                } else {
                    break;
                }
            }
            if end > start && end < bytes.len() && bytes[end] == b'/' {
                let host = &text[start..end];
                if valid_resource_name(host) {
                    out.push_str("https://");
                    out.push_str(CFX_HOST_PREFIX);
                    out.push_str(&host.to_ascii_lowercase());
                    out.push('/');
                    i = end + 1;
                    continue;
                }
            }
        }
        let ch = text[i..].chars().next().unwrap();
        out.push(ch);
        i += ch.len_utf8();
    }
    Cow::Owned(out)
}

/// Finds where to inject `<script>...</script>` inside an HTML document without ever placing it before
/// `<!DOCTYPE ...>` (which would trigger Quirks Mode).
fn find_html_inject_offset(html: &str) -> usize {
    let base = if html.starts_with('\u{feff}') { 3 } else { 0 };
    let body = &html[base..];
    let lower = body.to_ascii_lowercase();
    let bytes = lower.as_bytes();

    let find_tag_end = |prefix: &str| -> Option<usize> {
        let mut from = 0;
        while let Some(rel) = lower[from..].find(prefix) {
            let start = from + rel;
            let after = start + prefix.len();
            if after < bytes.len() && matches!(bytes[after], b'>' | b' ' | b'\t' | b'\r' | b'\n' | b'/') {
                if let Some(gt) = lower[after..].find('>') {
                    return Some(base + after + gt + 1);
                }
            }
            from = after;
        }
        None
    };

    if let Some(at) = find_tag_end("<head") {
        return at;
    }
    if let Some(at) = find_tag_end("<html") {
        return at;
    }
    if let Some(rel) = lower.find("<!doctype") {
        if let Some(gt) = lower[rel..].find('>') {
            return base + rel + gt + 1;
        }
    }
    base
}

fn prepare_resource_bytes(res: &str, file: &str, bytes: Vec<u8>) -> Vec<u8> {
    let ty = mime(file);
    if ty.starts_with("text/html") {
        let raw = String::from_utf8_lossy(&bytes);
        let rewritten = rewrite_nui_urls(&raw);
        let shim = format!(
            "<script>{}\n{}\n{}\n{}</script>",
            include_str!("game_view.js"), // first: it keeps the browser's own fetch
            SHIM.replace("__RES__", &js_str(res)),
            include_str!("nui_widgets.js"),
            include_str!("nui_media.js")
        );
        let at = find_html_inject_offset(&rewritten);
        let mut out = String::with_capacity(rewritten.len() + shim.len());
        out.push_str(&rewritten[..at]);
        out.push_str(&shim);
        out.push_str(&rewritten[at..]);
        out.into_bytes()
    } else if ty.starts_with("text/css") {
        let raw = String::from_utf8_lossy(&bytes);
        match rewrite_nui_urls(&raw) {
            Cow::Borrowed(_) => bytes,
            Cow::Owned(s) => s.into_bytes(),
        }
    } else {
        bytes
    }
}

/// Parses a single HTTP `Range: bytes=start-end` header against `total` length.
fn parse_byte_range(header: &str, total: usize) -> Option<Result<(usize, usize), ()>> {
    let spec = header.trim().strip_prefix("bytes=")?;
    if spec.contains(',') {
        return None; // Multi-range not needed; fall back to full 200.
    }
    let (start_s, end_s) = spec.split_once('-')?;
    if total == 0 {
        return Some(Err(()));
    }
    let start_s = start_s.trim();
    let end_s = end_s.trim();
    if start_s.is_empty() {
        let suffix: usize = end_s.parse().ok()?;
        if suffix == 0 {
            return Some(Err(()));
        }
        let take = suffix.min(total);
        Some(Ok((total - take, total - 1)))
    } else {
        let start: usize = start_s.parse().ok()?;
        if start >= total {
            return Some(Err(()));
        }
        let end = if end_s.is_empty() {
            total - 1
        } else {
            end_s.parse::<usize>().ok()?.min(total - 1)
        };
        if end < start {
            return Some(Err(()));
        }
        Some(Ok((start, end)))
    }
}

fn origin_is_personal(origin: Option<&str>) -> bool {
    origin.is_some_and(|o| {
        let low = o.trim().to_ascii_lowercase();
        low == "null" || low == "http://personal.localhost" || low == "https://personal.localhost"
    })
}

/// Zero-copy response descriptor backed by an `Arc<[u8]>` slice (avoids copying large assets before `SHCreateMemStream`).
struct RespParts {
    status: u16,
    reason: &'static str,
    headers: Vec<(&'static str, String)>,
    body: Option<(Arc<[u8]>, usize, usize)>,
    inline_body: Vec<u8>,
}

impl RespParts {
    fn body_slice(&self) -> &[u8] {
        if let Some((ref arc, start, end)) = self.body {
            &arc[start..end]
        } else {
            &self.inline_body
        }
    }

    #[cfg(test)]
    fn header(&self, name: &str) -> Option<&str> {
        self.headers.iter().find(|(k, _)| k.eq_ignore_ascii_case(name)).map(|(_, v)| v.as_str())
    }
}

fn build_resource_parts(
    method: &str,
    ty: &str,
    bytes: Arc<[u8]>,
    origin: Option<&str>,
    range: Option<&str>,
) -> RespParts {
    let is_head = method.eq_ignore_ascii_case("HEAD");
    let allow_cors = !origin_is_personal(origin);
    let total = bytes.len();
    let mut headers = Vec::with_capacity(6);
    headers.push(("Content-Type", ty.to_string()));
    headers.push(("Cache-Control", "no-store".to_string()));
    headers.push(("Accept-Ranges", "bytes".to_string()));
    if allow_cors {
        headers.push(("Access-Control-Allow-Origin", "*".to_string()));
    }

    if let Some(r_hdr) = range {
        match parse_byte_range(r_hdr, total) {
            Some(Ok((start, end))) => {
                let len = end - start + 1;
                headers.push(("Content-Range", format!("bytes {start}-{end}/{total}")));
                headers.push(("Content-Length", len.to_string()));
                return RespParts {
                    status: 206,
                    reason: "Partial Content",
                    headers,
                    body: if is_head { None } else { Some((bytes, start, end + 1)) },
                    inline_body: Vec::new(),
                };
            }
            Some(Err(())) => {
                headers.push(("Content-Range", format!("bytes */{total}")));
                return RespParts {
                    status: 416,
                    reason: "Range Not Satisfiable",
                    headers,
                    body: None,
                    inline_body: Vec::new(),
                };
            }
            None => {}
        }
    }

    headers.push(("Content-Length", total.to_string()));
    RespParts {
        status: 200,
        reason: "OK",
        headers,
        body: if is_head { None } else { Some((bytes, 0, total)) },
        inline_body: Vec::new(),
    }
}

fn serve_cfx_parts(
    files: &ResourceStore,
    method: &str,
    uri: &str,
    origin: Option<&str>,
    range: Option<&str>,
) -> RespParts {
    if method.eq_ignore_ascii_case("OPTIONS") {
        let mut headers = vec![("Cache-Control", "no-store".to_string())];
        if !origin_is_personal(origin) {
            headers.push(("Access-Control-Allow-Origin", "*".to_string()));
            headers.push(("Access-Control-Allow-Methods", "GET, HEAD, POST, OPTIONS".to_string()));
            headers.push(("Access-Control-Allow-Headers", "*".to_string()));
        }
        return RespParts { status: 204, reason: "No Content", headers, body: None, inline_body: Vec::new() };
    }
    if !method.eq_ignore_ascii_case("GET") && !method.eq_ignore_ascii_case("HEAD") {
        return RespParts {
            status: 405,
            reason: "Method Not Allowed",
            headers: vec![("Content-Type", "text/plain".to_string())],
            body: None,
            inline_body: b"method not allowed".to_vec(),
        };
    }
    let Some((res_low, file)) = parse_cfx_url(uri) else {
        return RespParts {
            status: 404,
            reason: "Not Found",
            headers: vec![("Content-Type", "text/plain".to_string())],
            body: None,
            inline_body: b"not found".to_vec(),
        };
    };
    if !valid_file_path(&file) {
        return RespParts {
            status: 404,
            reason: "Not Found",
            headers: vec![("Content-Type", "text/plain".to_string())],
            body: None,
            inline_body: b"not found".to_vec(),
        };
    }
    match lookup_file(files, &res_low, &file) {
        Some(bytes) => build_resource_parts(method, mime(&file), bytes, origin, range),
        None => RespParts {
            status: 404,
            reason: "Not Found",
            headers: vec![
                ("Content-Type", "text/plain".to_string()),
                ("Cache-Control", "no-store".to_string()),
            ],
            body: None,
            inline_body: format!("not found: {res_low}/{file}").into_bytes(),
        },
    }
}

fn serve(files: &ResourceStore, req: Request<Vec<u8>>) -> Response<Cow<'static, [u8]>> {
    let path = percent_decode(req.uri().path());
    if path == "/" || path.is_empty() {
        return Response::builder()
            .status(200)
            .header(CONTENT_TYPE, "text/html; charset=utf-8")
            .header("Cache-Control", "no-store")
            .body(Cow::Borrowed(ROOT.as_bytes()))
            .unwrap();
    }
    if path == "/favicon.ico" {
        return Response::builder().status(204).header("Cache-Control", "no-store").body(Cow::Borrowed(b"".as_slice())).unwrap();
    }
    let rest = path.trim_start_matches('/');
    let (res, file) = rest.split_once('/').unwrap_or((rest, ""));
    let not_found = || {
        Response::builder()
            .status(404)
            .header(CONTENT_TYPE, "text/plain")
            .header("Cache-Control", "no-store")
            .body(Cow::Owned(format!("not found: {path}").into_bytes()))
            .unwrap()
    };
    if !valid_resource_name(res) || !valid_file_path(file) {
        return not_found();
    }
    let origin = req.headers().get("origin").and_then(|v| v.to_str().ok());
    let range = req.headers().get("range").and_then(|v| v.to_str().ok());
    let method = req.method().as_str();
    match lookup_file(files, &res.to_ascii_lowercase(), file) {
        Some(bytes) => {
            let parts = build_resource_parts(method, mime(file), bytes, origin, range);
            let mut b = Response::builder().status(parts.status);
            for (k, v) in &parts.headers {
                b = b.header(*k, v.as_str());
            }
            b.body(Cow::Owned(parts.body_slice().to_vec())).unwrap()
        }
        None => not_found(),
    }
}

/// A personal resource's name (the hub's rule): 2 to 48 of a-z 0-9 - _, starting with a letter or a digit.
fn valid_personal_name(s: &str) -> bool {
    let b = s.as_bytes();
    (2..=48).contains(&b.len())
        && (b[0].is_ascii_lowercase() || b[0].is_ascii_digit())
        && b.iter().all(|&c| c.is_ascii_lowercase() || c.is_ascii_digit() || c == b'-' || c == b'_')
}

/// What a personal page may load: its own folder and nothing else (no internet, no other page, no frames).
fn personal_csp(name: &str) -> String {
    let own = format!("http://personal.localhost/{name}/");
    format!(
        "default-src {own}; script-src {own} 'unsafe-inline' 'unsafe-eval'; style-src {own} 'unsafe-inline'; \
         img-src {own} data: blob:; font-src {own} data:; media-src {own} data: blob:; connect-src {own}; \
         worker-src 'none'; child-src 'none'; frame-src 'none'; object-src 'none'; form-action 'none'; base-uri 'none'"
    )
}

fn serve_personal(files: &PersonalStore, req: Request<Vec<u8>>) -> Response<Cow<'static, [u8]>> {
    let path = percent_decode(req.uri().path());
    // The page is sandboxed (its origin is "null"): its own fetches of its files need this answer; any other page
    // (a resource's, origin cfx-nui-* or nui.localhost) gets no such header, so cannot read the player's pages.
    let sandboxed = req.headers().get("origin").map(|o| o.as_bytes() == b"null").unwrap_or(false);
    let rest = path.trim_start_matches('/');
    let (name, file) = rest.split_once('/').unwrap_or((rest, ""));
    let reply = |status: u16, ty: &str, body: Vec<u8>| {
        let mut r = Response::builder()
            .status(status)
            .header(CONTENT_TYPE, ty)
            .header("Cache-Control", "no-store")
            .header("X-Content-Type-Options", "nosniff")
            .header("Content-Security-Policy", personal_csp(if valid_personal_name(name) { name } else { "-" }));
        if sandboxed {
            r = r.header("Access-Control-Allow-Origin", "null");
        }
        r.body(Cow::Owned(body)).unwrap()
    };
    if !valid_personal_name(name) || !valid_file_path(file) {
        return reply(404, "text/plain", b"not found".to_vec());
    }
    let got = files.lock().unwrap().get(name).and_then(|m| m.get(file).cloned());
    match got {
        Some(bytes) => reply(200, mime(file), bytes.to_vec()),
        None => reply(404, "text/plain", b"not found".to_vec()),
    }
}

/// First in a personal page: what the sandbox and the CSP leave and a page does not need (peer-to-peer
/// connections are not covered by connect-src).
const PSHIM: &str = "<script>(function(){['RTCPeerConnection','webkitRTCPeerConnection','RTCDataChannel','WebTransport']\
.forEach(function(k){try{delete window[k]}catch(e){}try{Object.defineProperty(window,k,{value:undefined,configurable:false})}catch(e){}});})();</script>";

fn percent_decode(s: &str) -> String {
    let b = s.as_bytes();
    let mut out = Vec::with_capacity(b.len());
    let mut i = 0;
    while i < b.len() {
        if b[i] == b'%' && i + 2 < b.len() {
            if let Ok(v) = u8::from_str_radix(&s[i + 1..i + 3], 16) {
                out.push(v);
                i += 3;
                continue;
            }
        }
        out.push(b[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).to_string()
}

/// The root page: one cross-origin iframe per resource page (`https://cfx-nui-<res>/`), verified
/// `postMessage` bridge to `window.ipc`, native `window.chrome.webview` receiver (zero `ExecuteScript`),
/// collision-free call IDs, bounded pre-ready queue, cleanup on drop, focus management, and isolated
/// personal page iframes (`http://personal.localhost/`).
const ROOT: &str = r#"<!doctype html><html><head><meta charset="utf-8"><link rel="icon" href="data:,"><style>
html,body{margin:0;width:100%;height:100%;overflow:hidden;background:transparent}
iframe{position:fixed;inset:0;width:100%;height:100%;border:0;background:transparent;pointer-events:none;z-index:1}
iframe.focus{pointer-events:auto;z-index:1000000}
iframe.inspect{pointer-events:auto}
iframe.personal{z-index:0;pointer-events:none}iframe.personal.hide{visibility:hidden}
</style></head><body><script>
const frames={},calls=new Map(),rawRoutes=new Map(),CALL_TIMEOUT=30000;let next=1,order=0,focusState={res:'',kb:false,cursor:false};
const callLimitPerFrame=128,totalCallLimit=2048;
const deliver=(fr,d)=>{try{fr.el.contentWindow.postMessage(d,fr.origin)}catch(e){}};
const forgetCall=id=>{const c=calls.get(id);if(!c)return;
 calls.delete(id);c.frame.pending.delete(c.key);clearTimeout(c.timer);return c};
const replyCall=(id,text,error,metadata,binary)=>{const c=forgetCall(id);if(!c||frames[c.frame.res]!==c.frame)return;
 deliver(c.frame,{__vimpReply:1,id:c.localId,gen:c.gen,text:metadata!==undefined?String(text==null?'':text):text==null||text===''?'{}':String(text),error,metadata,binary})};
const layerFrames=()=>{const list=Object.values(frames),explicit=list.some(fr=>fr.explicit);
 if(explicit){list.sort((a,b)=>a.z-b.z||a.order-b.order);
  list.forEach((fr,i)=>{fr.el.style.zIndex=String(i+1)})}
 else for(const fr of list){const on=fr.res===focusState.res&&(focusState.kb||focusState.cursor);
  fr.el.style.zIndex=on?'1000000':String(fr.order)}};
const applyFrameFocus=fr=>{const on=fr.res===focusState.res&&(focusState.kb||focusState.cursor);
 fr.el.classList.toggle('focus',on&&focusState.cursor);
 if(on&&focusState.kb&&fr.ready){fr.el.focus();try{fr.el.contentWindow.focus()}catch(e){}}};
const markReady=fr=>{if(fr.ready)return;fr.ready=true;for(const m of fr.q)deliver(fr,m);fr.q.length=0;applyFrameFocus(fr)};
window.__vimpPage=(res,url,origin)=>{__vimpDrop(res);const el=document.createElement('iframe');
 el.setAttribute('allowtransparency','true');el.setAttribute('allow','clipboard-read; clipboard-write; autoplay; microphone; camera; local-network-access; local-network; loopback-network');
 el.name='vimp-res:'+res;
 const fr={res,el,url,origin:origin||new URL(url,location.href).origin,ready:false,q:[],pending:new Map(),z:0,order:++order,explicit:false};
 frames[res]=fr;layerFrames();
 el.onload=()=>markReady(fr);
 el.src=url;document.body.appendChild(el)};
window.__vimpDrop=res=>{const fr=frames[res];if(fr){
 for(const id of fr.pending.values())forgetCall(id);
 fr.el.remove();delete frames[res]}
 if(focusState.res===res)focusState={res:'',kb:false,cursor:false};layerFrames()};
window.__vimpReload=res=>{const fr=frames[res];if(!fr)return;const focus=focusState;
 __vimpPage(res,fr.url,fr.origin);const now=frames[res];now.z=fr.z;now.order=fr.order;now.explicit=fr.explicit;
 __vimpFocus(focus.res,focus.kb,focus.cursor)};
window.__vimpMsg=(res,data)=>{const fr=frames[res];if(!fr)return;
 if(fr.ready)deliver(fr,data);else{if(fr.q.length>=256)fr.q.shift();fr.q.push(data)}};
window.__vimpFocus=(res,kb,cursor)=>{focusState={res:kb||cursor?res:'',kb:!!kb,cursor:!!cursor};
 for(const k in frames){if(frames[k])applyFrameFocus(frames[k])}layerFrames()};
// DevTools' element picker over the game (CEF, inspect_pointer.h): the page under the mouse takes it although it has no
// focus. Pages lie over each other, all as big as the window, so each says how small its smallest visible element at
// that point is, and the smallest wins. x and y: 0 to 1; negative when it ends.
let pick=null,pickRound=0,pickTime=0,pickBest=null;
const setPick=fr=>{if(pick===fr)return;if(pick)pick.el.classList.remove('inspect');pick=fr;if(fr)fr.el.classList.add('inspect')};
window.__vimpInspect=(x,y)=>{if(x<0||focusState.cursor){pickRound++;pickBest=null;setPick(null);return}
 const now=performance.now();if(now-pickTime<50)return;pickTime=now;
 if(pickRound)setPick(pickBest&&frames[pickBest.fr.res]===pickBest.fr?pickBest.fr:null);
 pickBest=null;pickRound++;for(const k in frames){if(frames[k].ready)deliver(frames[k],{__vimpAt:pickRound,x,y})}};
window.__vimpZindex=(res,index)=>{const fr=frames[res];if(!fr||!Number.isInteger(index)||index< -2147483648||index>2147483647)return;
 fr.z=index;fr.explicit=true;layerFrames()};
window.__vimpReply=(id,text,metadata,binary)=>replyCall(id,text,undefined,metadata,binary);
window.__vimpRawRoute=(res,name,enabled)=>{res=res.toLowerCase();let routes=rawRoutes.get(res);
 if(enabled){if(!routes){routes=new Set();rawRoutes.set(res,routes)}routes.add(name)}
 else if(routes){routes.delete(name);if(!routes.size)rawRoutes.delete(res)}};
window.addEventListener('message',e=>{const d=e.data;if(!d||typeof d!=='object')return;
 let owner=null;for(const k in frames){const f=frames[k];if(f&&f.el.contentWindow===e.source&&e.origin===f.origin){owner=f;break}}
 if(!owner)return;
 if(d.__vimpFrameReady===1){markReady(owner);
 }else if(typeof d.__vimpArea==='number'){
  if(d.n===pickRound&&(!pickBest||d.__vimpArea<pickBest.area||(d.__vimpArea===pickBest.area&&owner.z>pickBest.fr.z)))
   pickBest={fr:owner,area:d.__vimpArea};
 }else if(d.__vimpRouteQuery===1){
  if(!Number.isSafeInteger(d.id)||d.id<1||typeof d.gen!=='string'||!/^[0-9a-f]{32}$/.test(d.gen)||typeof d.res!=='string'||typeof d.name!=='string')return;
  const routes=rawRoutes.get(d.res.toLowerCase()),first=d.name.split('/')[0];
  deliver(owner,{__vimpRouteReply:1,id:d.id,gen:d.gen,raw:!!routes&&(routes.has(d.name)||routes.has(first))});
 }else if(d.__vimpCall===1||d.__vimpCancel===1){
  const localId=d.id,gen=d.gen;
  if(!Number.isSafeInteger(localId)||localId<1||typeof gen!=='string'||!/^[0-9a-f]{32}$/.test(gen))return;
  // An iframe can navigate without changing contentWindow; its new document starts IDs at 1 again.
  const key=gen+':'+localId,previous=owner.pending.get(key);
  if(d.__vimpCancel===1){if(previous!==undefined)forgetCall(previous);return}
  if(previous!==undefined)return;
  if(owner.pending.size>=callLimitPerFrame||calls.size>=totalCallLimit){deliver(owner,{__vimpReply:1,id:localId,gen,text:'{}'});return}
  while(calls.has(next)){next=next===0x7fffffff?1:next+1}
  const ipcId=next;next=next===0x7fffffff?1:next+1;
  const timer=setTimeout(()=>replyCall(ipcId,'','timeout'),CALL_TIMEOUT);
  owner.pending.set(key,ipcId);
  calls.set(ipcId,{frame:owner,key,localId,gen,timer});
  const target=typeof d.res==='string'&&d.res?d.res:owner.res;
  const name=typeof d.name==='string'?d.name:'';
  const body=d.body==null?'{}':String(d.body);
  const m={t:'call',id:ipcId,res:target,name,body};
  if(d.metadata&&typeof d.metadata==='object'){m.metadata=JSON.stringify({...d.metadata,resource:owner.res})}
  const enc=new TextEncoder(),size=21+[target,name,body,String(ipcId),m.metadata||''].reduce((n,s)=>n+enc.encode(s).length,0);
  if(size>64*1024*1024){replyCall(ipcId,'','network');return}
  try{window.ipc.postMessage(JSON.stringify(m))}
  catch(e){replyCall(ipcId,'','network')}
 }else if(d.__vimpSay===1&&typeof d.msg==='string'){
  window.ipc.postMessage(JSON.stringify({t:'say',res:owner.res,level:String(d.level),msg:d.msg.slice(0,16384)}));
 }else if(d.__vimpMedia===1){
  window.ipc.postMessage(JSON.stringify({t:'media',res:owner.res,mic:d.mic===true?1:0,cam:d.cam===true?1:0}));
 }else if(d.__vimpOpenUrl===1&&typeof d.url==='string'){
  window.ipc.postMessage(JSON.stringify({t:'open_url',url:d.url}));
 }else if(d.__vimpLog===1&&typeof d.msg==='string'){
  const m={t:'log',res:owner.res,msg:d.msg.slice(0,512)};if(typeof d.stack==='string')m.stack=d.stack.slice(0,2048);
  window.ipc.postMessage(JSON.stringify(m));
 }});
const mine={};
window.__vimpPPage=(name,url)=>{__vimpPDrop(name);const el=document.createElement('iframe');el.className='personal';
 el.setAttribute('sandbox','allow-scripts');el.setAttribute('allowtransparency','true');el.setAttribute('tabindex','-1');
 el.setAttribute('referrerpolicy','no-referrer');const fr={el,ready:false,last:null};mine[name]=fr;
 el.onload=()=>{fr.ready=true;if(fr.last)el.contentWindow.postMessage(fr.last,'*')};el.src=url;document.body.prepend(el)};
window.__vimpPDrop=name=>{const fr=mine[name];if(fr){fr.el.remove();delete mine[name]}};
window.__vimpPMsg=(name,data)=>{const fr=mine[name];if(!fr)return;fr.el.classList.toggle('hide',!!(data&&data.paused));
 if(fr.ready)fr.el.contentWindow.postMessage(data,'*');else fr.last=data};
if(window.chrome&&window.chrome.webview){window.chrome.webview.addEventListener('message',e=>{
 const m=e.data;if(!m||typeof m!=='object')return;
 switch(m.t){
  case'page':__vimpPage(m.res,m.url,m.origin);break;
  case'drop':__vimpDrop(m.res);break;
  case'msg':__vimpMsg(m.res,m.data);break;
  case'focus':__vimpFocus(m.res,m.kb,m.cursor);break;
  case'zindex':__vimpZindex(m.res,m.index);break;
  case'reload':__vimpReload(m.res);break;
  case'mediastop':if(frames[m.res])deliver(frames[m.res],{__vimpMediaStop:1});break;
  case'reply':__vimpReply(m.id,m.text,m.metadata,m.binary);break;
  case'rawroute':__vimpRawRoute(m.res,m.name,m.enabled);break;
  case'ppage':__vimpPPage(m.name,m.url);break;
  case'pdrop':__vimpPDrop(m.name);break;
  case'pmsg':__vimpPMsg(m.name,m.data);break;
 }});}
window.ipc.postMessage(JSON.stringify({t:'root_ready'}));
</script></body></html>"#;

/// Put first inside every resource HTML page (after `<head ...>`). Gives FiveM's `GetParentResourceName()`,
/// `invokeNative('openUrl', url)`, `nui://` URL rewriting (DOM, CSS, `new Audio`), early `DOMContentLoaded`
/// readiness signal, JS error forwarding, and `fetch`/`XMLHttpRequest` callback interception over `postMessage`
/// to `ROOT` (`http://nui.localhost`).
const SHIM: &str = r#"(function(){var R=__RES__,RL=R.toLowerCase(),P=window.parent,RO='http://nui.localhost',pend=new Map(),seq=1,DEADLINE=30000;
var generation=Array.from(window.crypto.getRandomValues(new Uint32Array(4)),function(n){return n.toString(16).padStart(8,'0')}).join('');
var localCallLimit=128;
window.GetParentResourceName=function(){return R};
window.invokeNative=function(t,a){if(t==='openUrl'&&typeof a==='string')P.postMessage({__vimpOpenUrl:1,url:a},RO)};
window.addEventListener('message',function(e){
 if(e.origin==='null'||e.origin==='http://personal.localhost'){e.stopImmediatePropagation();return}
 if(e.source===P&&e.origin===RO&&e.data&&e.data.__vimpRouteReply===1){
  var d=e.data,p=d.gen===generation&&pend.get(d.id);if(p)p.route(!!d.raw);e.stopImmediatePropagation();return}
 if(e.source===P&&e.origin===RO&&e.data&&e.data.__vimpReply===1){
  var d=e.data,p=d.gen===generation&&pend.get(d.id);if(p)p.reply(d);e.stopImmediatePropagation();return}
 if(e.source===P&&e.origin===RO&&e.data&&e.data.__vimpAt){e.stopImmediatePropagation();
  var a=areaAt(e.data.x*innerWidth,e.data.y*innerHeight);if(a)P.postMessage({__vimpArea:a,n:e.data.__vimpAt},RO)}},true);
// The area of the smallest visible element at a point, 0 for none (DevTools' element picker, ROOT's __vimpInspect).
function areaAt(x,y){var best=0,all=document.body?document.body.getElementsByTagName('*'):[];
 for(var i=0;i<all.length&&i<5000;i++){var r=all[i].getBoundingClientRect(),a=r.width*r.height;
  if(a>0&&x>=r.left&&x<r.right&&y>=r.top&&y<r.bottom&&(!best||a<best)&&
   all[i].checkVisibility({opacityProperty:true,visibilityProperty:true}))best=a}
 return best}
function sigReady(){setTimeout(function(){try{P.postMessage({__vimpFrameReady:1},RO)}catch(e){}},0)}
if(document.readyState==='loading')document.addEventListener('DOMContentLoaded',sigReady,{once:true});else sigReady();
function aborted(){return new DOMException('The operation was aborted.','AbortError')}
function timedOut(){return new DOMException('The NUI callback did not reply before the deadline.','TimeoutError')}
function request(route,body,signal,ms,metadata,rawBody){
 var id=seq++,sent=false,done=false,timer,resolve,reject,listen=false,resolveRoute;
 var promise=new Promise(function(ok,fail){resolve=ok;reject=fail});
 var routePromise=new Promise(function(ok){resolveRoute=ok});
 function finish(ok,value,notify){
  if(done)return;done=true;pend.delete(id);clearTimeout(timer);
  if(listen)try{signal.removeEventListener('abort',onAbort)}catch(e){}
  // Retire the bridge request, not the Lua handler or any effects already dispatched to it.
  if(notify&&sent)try{P.postMessage({__vimpCancel:1,id:id,gen:generation},RO)}catch(e){}
  if(ok)resolve(value);else reject(value);
 }
 function cancel(reason){finish(false,reason,true)}
 function onAbort(){if(signal.aborted)cancel(signal.reason===undefined?aborted():signal.reason)}
 var pending={promise:promise,cancel:cancel,route:function(raw){resolveRoute(raw)},reply:function(d){
  if(d.error)finish(false,d.error==='timeout'?timedOut():new TypeError('The NUI callback could not be sent.'),false);
  else finish(true,{text:d.text,metadata:d.metadata,binary:d.binary},false)}};
 if(signal!=null){
  if(typeof signal.addEventListener!=='function'||typeof signal.removeEventListener!=='function'){
   cancel(new TypeError('Invalid AbortSignal'));return pending}
  if(signal.aborted){onAbort();return pending}
  try{signal.addEventListener('abort',onAbort);listen=true}catch(e){cancel(e);return pending}
 }
 if(pend.size>=localCallLimit){finish(true,'{}',false);return pending}
 pend.set(id,pending);timer=setTimeout(function(){cancel(timedOut())},ms);
 try{P.postMessage({__vimpRouteQuery:1,id:id,gen:generation,res:route[0],name:route[1]},RO)}catch(e){cancel(e)}
 routePromise.then(function(raw){if(!done)return Promise.all([body(),raw?rawBody():null]).then(function(v){return [v,raw]})}).then(function(result){
  if(done)return;
  var values=result[0],isRaw=result[1];
  if(done)return;sent=true;
  var value=values[0],raw=values[1],message={__vimpCall:1,id:id,gen:generation,res:route[0],name:route[1],body:value==null?'{}':String(value)};
  if(isRaw){metadata.body64=raw.data;
   if(raw.contentType&&!metadata.headers['content-type']){
    metadata.headers['content-type']=raw.contentType;metadata.rawHeaders.push({key:'content-type',value:raw.contentType})}
   message.metadata=metadata}
  P.postMessage(message,RO)
 }).catch(cancel);
 return pending;
}
window.addEventListener('pagehide',function(){for(var p of pend.values())p.cancel(aborted())});
var logN=0,logT=Date.now();
function sendLog(m,stack){try{var now=Date.now();if(now-logT>2000){logT=now;logN=0}if(++logN>10)return;
 var o={__vimpLog:1,msg:String(m).slice(0,512)};if(stack!==undefined)o.stack=String(stack).slice(0,2048);P.postMessage(o,RO)}catch(e){}}
window.addEventListener('error',function(e){sendLog((e.message||'error')+(e.filename?' @ '+e.filename+':'+e.lineno:''),e.error&&e.error.stack||'')});
window.addEventListener('unhandledrejection',function(e){var r=e.reason;sendLog('unhandled rejection: '+(r&&r.stack||r&&r.message||r),r&&r.stack||'')});
var sayN=[0,0],sayT=Date.now(),sayLost=0;
function dump(x){var left=12000,above=[];
 function text(s){var t=JSON.stringify(s.length>2000?s.slice(0,2000)+'\u2026':s);left-=t.length;return t}
 function go(v){var t=typeof v;
  if(t==='string')return text(v);
  if(t==='function')return text('function '+(v.name||''));
  if(t==='symbol'||t==='bigint')return text(String(v));
  if(v===null||t!=='object'){left-=8;return String(v)}
  if(v instanceof Error)return text(String(v.stack||v));
  if(v.nodeType)return text('<'+String(v.nodeName).toLowerCase()+(v.id?'#'+v.id:'')+'>');
  if(v instanceof Date)return text(isNaN(v)?'Invalid Date':v.toISOString());
  if(above.indexOf(v)>=0)return text('[Circular]');
  if(above.length>8)return text(Array.isArray(v)?'[Array]':'[Object]');
  var list=Array.isArray(v)||ArrayBuffer.isView(v)&&v.length>=0?v:v instanceof Set?Array.from(v):null,out=[],i=0,n;
  above.push(v);
  if(list){for(n=list.length;i<n&&left>0;i++)out.push(go(list[i]));if(i<n)out.push(text((n-i)+' more'))}
  else{var map=v instanceof Map?Array.from(v):null,keys=map||Object.keys(v);
   for(n=keys.length;i<n&&left>0;i++){var k=map?keys[i][0]:keys[i],h=above.length,y;try{y=go(map?keys[i][1]:v[k])}catch(e){above.length=h;y=text(String(e))}
    out.push(text(typeof k==='object'&&k?'[Object]':String(k))+':'+y)}
   if(i<n)out.push(text('\u2026')+':'+text((n-i)+' more'))}
  above.pop();return list?'['+out.join(',')+']':'{'+out.join(',')+'}'}
 return go(x)}
function shown(x){if(typeof x==='string')return x;if(x instanceof Error)return String(x.stack||x);
 if(x&&typeof x==='object'&&!x.nodeType){try{return dump(x)}catch(e){}}return String(x)}
function told(a){a=Array.prototype.slice.call(a);var out=[];
 if(typeof a[0]==='string'&&/%[sdifoOjc%]/.test(a[0]))out.push(a.shift().replace(/%([sdifoOjc%])/g,function(m,k){if(k==='%')return'%';if(!a.length)return m;
  var v=a.shift();return k==='c'?'':k==='d'||k==='i'?String(parseInt(v,10)):k==='f'?String(parseFloat(v)):shown(v)}));
 return out.concat(a.map(shown)).join(' ')}
function say(level,a){try{var now=Date.now();
 if(now-sayT>2000){if(sayLost)P.postMessage({__vimpSay:1,level:1,msg:sayLost+' more console lines of this page left out (at most 20 and 20 errors every 2 s)'},RO);sayT=now;sayN=[0,0];sayLost=0}
 if(++sayN[level===2?1:0]>20){sayLost++;return}
 P.postMessage({__vimpSay:1,level:level,msg:told(a).slice(0,16384)},RO)}catch(e){}}
[['log',0],['info',0],['debug',0],['dir',0],['table',0],['warn',1],['error',2]].forEach(function(m){var own=console[m[0]];
 if(own)console[m[0]]=function(){say(m[1],arguments);return own.apply(console,arguments)}});
var CT=console.trace,CA=console.assert;
if(CT)console.trace=function(){say(0,[told(arguments)+'\n'+String(new Error().stack).split('\n').slice(2).join('\n')]);return CT.apply(console,arguments)};
if(CA)console.assert=function(ok){if(!ok)say(2,['Assertion failed:'].concat(Array.prototype.slice.call(arguments,1)));return CA.apply(console,arguments)};
function rw(u){if(typeof u!=='string')return u;var m=u.match(/^nui:\/\/([A-Za-z0-9_-]+)\/(.*)$/i);
 return m?'https://cfx-nui-'+m[1].toLowerCase()+'/'+m[2]:u}
function rwCss(v){return typeof v==='string'&&/nui:\/\//i.test(v)?v.replace(/nui:\/\/([A-Za-z0-9_-]+)\//gi,function(_,h){return'https://cfx-nui-'+h.toLowerCase()+'/'}):v}
function cb(u,m){try{u=rw(String(u));var x=new URL(u,location.href);var h=x.hostname.toLowerCase(),p=x.protocol;
 if(p!=='https:'&&p!=='http:')return null;
 var cfx=h.indexOf('cfx-nui-')===0;
 var meth=String(m||'GET').toUpperCase();
 if(cfx){if(meth==='GET'||meth==='HEAD'||meth==='OPTIONS')return null;h=h.slice(8)}
 else if(h.indexOf('.')>=0||h==='localhost')return null;
 var name=decodeURIComponent(x.pathname.replace(/^\//,''));if(!name)return null;
 return[h===RL?R:h,name,x.search]}catch(e){}return null}
function readBody(b){if(b==null)return Promise.resolve('{}');
 if(typeof b==='string')return Promise.resolve(b);
 if(typeof URLSearchParams!=='undefined'&&b instanceof URLSearchParams)return Promise.resolve(b.toString());
 if(typeof FormData!=='undefined'&&b instanceof FormData){var o={};b.forEach(function(v,k){o[k]=v});return Promise.resolve(JSON.stringify(o))}
 if(typeof Blob!=='undefined'&&b instanceof Blob)return b.text();
 if(typeof ArrayBuffer!=='undefined'&&(b instanceof ArrayBuffer||ArrayBuffer.isView(b))){try{return Promise.resolve(new TextDecoder().decode(b))}catch(e){}}
 return Promise.resolve(String(b))}
function bytes64(b){var a=new Uint8Array(b),parts=[];
 for(var i=0;i<a.length;i+=8192)parts.push(String.fromCharCode.apply(null,a.subarray(i,i+8192)));
 return btoa(parts.join(''))}
function readRaw(b){if(b==null)return Promise.resolve({data:''});
 var req=new Request('https://nui.invalid/',{method:'POST',body:b});
 return req.arrayBuffer().then(function(bytes){return {data:bytes64(bytes),contentType:req.headers.get('content-type')}})}
function responseInfo(r){
 if(r.metadata===undefined)return {text:r.text==null||r.text===''?'{}':r.text,status:200,headers:new Headers({'Content-Type':'application/json; charset=UTF-8'}),legacy:true};
 var m=JSON.parse(r.metadata),bytes=null,text=r.text==null?'':r.text;
 if(r.binary){var s=atob(text);bytes=new Uint8Array(s.length);for(var i=0;i<s.length;i++)bytes[i]=s.charCodeAt(i);text=new TextDecoder().decode(bytes)}
 return {text:text,bytes:bytes,status:m.status,headers:new Headers(m.headers),legacy:false};
}
function resp(r){var a=responseInfo(r);return new Response([204,205,304].indexOf(a.status)>=0?null:a.bytes||a.text,{status:a.status,headers:a.headers})}
function reqInfo(method,query,headers,empty,raw){
 var all=[],one={};headers.forEach(function(value,key){all.push({key:key,value:value});one[key]=value});
 return {method:String(method).toUpperCase(),query:query,headers:one,rawHeaders:raw||all,emptyBody:empty};
}
var F=window.fetch;window.fetch=function(u,o){
 var isReq=u&&typeof u==='object'&&typeof u.url==='string';
 var url=rw(isReq?u.url:typeof u==='string'?u:String(u));
 var meth=(o&&o.method)||(isReq&&u.method)||'GET';
 var c=cb(url,meth);
 if(!c){if(isReq){if(url!==u.url)return F.call(this,new Request(url,u),o);return F.apply(this,arguments)}
  return F.call(this,url,o)}
 var sig=o&&o.signal!==undefined?o.signal:isReq?u.signal:null;
 var headers=new Headers(o&&o.headers!==undefined?o.headers:isReq?u.headers:undefined);
 var empty=!(o&&o.body!=null)&&(!isReq||u.body==null);
 return request(c,function(){
  if(o&&o.body!=null)return readBody(o.body);
  return isReq&&meth.toUpperCase()!=='GET'&&meth.toUpperCase()!=='HEAD'?u.clone().text().then(function(t){return t||'{}'}):'{}';
 },sig,DEADLINE,reqInfo(meth,c[2],headers,empty),function(){
  if(o&&o.body!=null)return readRaw(o.body);
  if(isReq&&u.body!=null)return u.clone().arrayBuffer().then(function(b){return {data:bytes64(b)}});
  return readRaw(null);
 }).promise.then(resp)};
var X=window.XMLHttpRequest.prototype,O=X.open,S=X.send,H=X.setRequestHeader,A=X.abort,xhrs=new WeakMap();
var xhrFields=['readyState','status','statusText','response','responseURL','responseText','getResponseHeader','getAllResponseHeaders'];
function xhrPut(t,k,v){Object.defineProperty(t,k,{value:v,configurable:true})}
function xhrFinish(t,state,r,event){
 if(xhrs.get(t)!==state||!state.call)return;
 var load=event==='load',rt=t.responseType||'',info=load?responseInfo(r):null,text=load?info.text:'',rv=load?text:null;
 state.call=null;state.opened=false;
 if(load){
  if(rt==='json'){try{rv=JSON.parse(text)}catch(e){rv=null}}
  else if(rt==='arraybuffer'){rv=info.bytes?info.bytes.buffer:new TextEncoder().encode(text).buffer}
  else if(rt==='blob'){rv=new Blob([info.bytes||text],{type:info.headers.get('content-type')||''})}
 }
 xhrPut(t,'readyState',4);xhrPut(t,'status',load?info.status:0);xhrPut(t,'statusText',load&&info.legacy?'OK':'');
 xhrPut(t,'response',!load&&(rt===''||rt==='text')?'':rv);xhrPut(t,'responseURL',load?state.url:'');
 if(rt===''||rt==='text')xhrPut(t,'responseText',text);
 xhrPut(t,'getResponseHeader',function(k){return load?info.headers.get(k):null});
 xhrPut(t,'getAllResponseHeaders',function(){if(!load)return '';var h='';info.headers.forEach(function(v,k){h+=k+': '+v+'\r\n'});return h});
 ['readystatechange',event,'loadend'].forEach(function(ev){
  if(xhrs.get(t)===state)t.dispatchEvent(ev==='readystatechange'?new Event(ev):new ProgressEvent(ev))});
 if(event==='abort'&&xhrs.get(t)===state)xhrPut(t,'readyState',0);
}
X.open=function(m,u){
 var t=this,previous=xhrs.get(t);
 if(previous){
  xhrs.delete(t);if(previous.call)previous.call.cancel(aborted());
  xhrFields.forEach(function(k){delete t[k]});
 }
 var a=Array.prototype.slice.call(arguments),ru=rw(typeof u==='string'?u:String(u));a[1]=ru;
 var c=cb(ru,m||'GET');if(!c)return O.apply(t,a);
 if(a[2]===false)throw new DOMException('NUI callbacks require an asynchronous request.','InvalidAccessError');
 var state={route:c,url:ru,method:m||'GET',headers:new Headers(),rawHeaders:[],call:null,opened:true};
 xhrs.set(t,state);
 // Native open initializes readyState/responseType/timeout without sending a network request.
 try{return O.apply(t,a)}catch(e){if(xhrs.get(t)===state)xhrs.delete(t);throw e}
};
X.setRequestHeader=function(k,v){var state=xhrs.get(this);if(!state)return H.apply(this,arguments);
 if(!state.opened||state.call)throw new DOMException('The request is not open for headers.','InvalidStateError');
 state.headers.append(k,v);state.rawHeaders.push({key:String(k).toLowerCase(),value:String(v).trim()})};
X.send=function(b){
 var t=this,state=xhrs.get(t);if(!state)return S.apply(t,arguments);
 if(!state.opened||state.call)throw new DOMException('The request is not open for sending.','InvalidStateError');
 var call=request(state.route,function(){return readBody(b)},null,t.timeout>0?Math.min(t.timeout,DEADLINE):DEADLINE,
  reqInfo(state.method,state.route[2],state.headers,b==null,state.rawHeaders),function(){return readRaw(b)});
 state.call=call;
 call.promise.then(function(r){try{xhrFinish(t,state,r,'load')}catch(e){xhrFinish(t,state,null,'error')}},function(e){
  xhrFinish(t,state,null,e&&e.name==='TimeoutError'?'timeout':e&&e.name==='AbortError'?'abort':'error')});
};
X.abort=function(){
 var t=this,state=xhrs.get(t);if(!state)return A.apply(t,arguments);
 if(state.call){state.call.cancel(aborted());xhrFinish(t,state,null,'abort')}
 else{state.opened=false;xhrPut(t,'readyState',0)}
};
function wrapProp(C,k,fn){try{var d=Object.getOwnPropertyDescriptor(C.prototype,k);if(!d||!d.set)return;
 Object.defineProperty(C.prototype,k,{configurable:true,enumerable:d.enumerable,get:d.get,set:function(v){d.set.call(this,fn(v))}})}catch(e){}}
[window.HTMLImageElement,window.HTMLMediaElement,window.HTMLScriptElement,window.HTMLSourceElement,window.HTMLIFrameElement].forEach(function(c){if(c)wrapProp(c,'src',rw)});
if(window.HTMLLinkElement)wrapProp(window.HTMLLinkElement,'href',rw);
if(window.Audio){var OA=window.Audio;window.Audio=function(u){return u===undefined?new OA():new OA(rw(u))};window.Audio.prototype=OA.prototype}
var SA=Element.prototype.setAttribute;Element.prototype.setAttribute=function(k,v){
 var kl=String(k).toLowerCase();
 if(kl==='src'||kl==='href'||kl==='poster')v=rw(v);else if(kl==='style')v=rwCss(v);
 return SA.call(this,k,v)};
if(window.CSSStyleDeclaration){
 if(CSSStyleDeclaration.prototype.setProperty){var SP=CSSStyleDeclaration.prototype.setProperty;
  CSSStyleDeclaration.prototype.setProperty=function(p,v,pr){return SP.call(this,p,rwCss(v),pr)}}
}
// Chromium has no accessors for CSS properties on CSSStyleDeclaration.prototype, so `style.backgroundImage = ...` (React's
// inline styles) cannot be wrapped: the style attribute is watched instead, before the next paint.
function fixStyle(e){var s=e.getAttribute('style'),n=s&&rwCss(s);if(n&&n!==s&&e.style)e.style.cssText=n}
if(window.MutationObserver)new MutationObserver(function(ms){ms.forEach(function(m){
 if(m.type==='attributes')return fixStyle(m.target);
 m.addedNodes.forEach(function(x){if(x.nodeType===1){fixStyle(x);x.querySelectorAll('[style*="nui:" i]').forEach(fixStyle)}})})})
 .observe(document,{subtree:true,childList:true,attributes:true,attributeFilter:['style']});
})();"#;

/// Chromium's arguments. Giving any replaces wry's own, so these are wry's (`--disable-features=...` and
/// `--autoplay-policy`, without which a page has no sound until the player clicks on one) and ours.
pub(crate) const BROWSER_ARGS: &str = "--disable-features=msWebOOUI,msPdfOOUI,msSmartScreenProtection,CalculateNativeWinOcclusion \
     --autoplay-policy=no-user-gesture-required";
/// The in-game mode's.
pub(crate) const SURFACE_BROWSER_ARGS: &str = " --disable-backgrounding-occluded-windows --disable-renderer-backgrounding --disable-background-timer-throttling";

/// Chromium asks before a page reaches the player's PC or network (Local Network Access): WebView2 has it, turned off by
/// a switch of its own, and hands the question to nui_media.rs. The pages without a player to ask (CreateDui) are
/// refused. WebView2 158 holds such a request for good and asks nobody, 159 asks; one too old for the check ignores this.
/// cli/tests/nui_network.rs tells when a new one stops asking.
const ASK_LOCAL_NETWORK: &str = " --enable-features=msWebViewAllowLocalNetworkAccessChecks,\
LocalNetworkAccessChecks:LocalNetworkAccessChecksWarn/false,LocalNetworkAccessChecksWebSockets";

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn late_callback_reply_does_not_cross_backend_generation() {
        let mut ids = CallIds::default();
        let old_wire_id = ids.register(1).unwrap();
        ids.pending.clear();
        let new_wire_id = ids.register(1).unwrap();
        assert_ne!(old_wire_id, new_wire_id);
        assert!(ids.pending.remove(&old_wire_id).is_none());
        assert_eq!(ids.pending.remove(&new_wire_id).unwrap().0, 1);
    }

    #[test]
    fn devtools_only_reports_selected_numeric_top_level_counters() {
        assert_eq!(devtools_counter(r#"{"usedSize": 4102,"totalSize":9000}"#, "usedSize"), Some(4102));
        assert_eq!(devtools_counter(r#"{"usedSize": 4102,"totalSize":9000}"#, "totalSize"), Some(9000));
        assert_eq!(devtools_counter(r#"{"body":{"usedSize":9000},"other":0}"#, "usedSize"), None);
        assert_eq!(devtools_counter(r#"{"usedSize":"4000"}"#, "usedSize"), None);
        assert_eq!(devtools_counter(r#"{"usedSize":true}"#, "usedSize"), None);
        assert_eq!(devtools_counter(r#"{"usedSize":4000.9}"#, "usedSize"), None);
        assert_eq!(devtools_counter(r#"{"usedSize":4000.0}"#, "usedSize"), Some(4000));
        assert_eq!(devtools_counter(r#"{"usedSize":4e3}"#, "usedSize"), Some(4000));
        assert_eq!(devtools_counter(r#"{"usedSize":1e200}"#, "usedSize"), None);
    }

    #[test]
    fn in_game_pages_keep_what_wry_would_have_passed() {
        // wry 0.58 webview2/mod.rs: its defaults, which with_additional_browser_args replaces.
        for arg in ["msWebOOUI", "msPdfOOUI", "msSmartScreenProtection", "--autoplay-policy=no-user-gesture-required"] {
            assert!(BROWSER_ARGS.contains(arg), "{arg}");
        }
        let all = format!("{BROWSER_ARGS}{SURFACE_BROWSER_ARGS}{ASK_LOCAL_NETWORK}");
        assert_eq!(all.matches("--disable-features=").count(), 1, "Chromium reads only one");
        assert_eq!(all.matches("--enable-features=").count(), 1);
        assert_eq!(all.split(' ').filter(|a| !a.starts_with("--")).count(), 0, "{all}");
    }

    #[test]
    fn strings_for_javascript() {
        assert_eq!(js_str("a\"b\\c\nd"), r#""a\"b\\c\nd""#);
        assert_eq!(js_str("\u{1}"), "\"\\u0001\"");
    }

    #[test]
    fn html_shim_injection_preserves_doctype_and_head_attrs() {
        let cases = [
            ("<html><head><title>x</title></head></html>", "<html><head><script>", "<title>x</title>"),
            ("<!DOCTYPE html><html lang=\"en\"><HEAD data-x=\"1\"><meta></HEAD></html>", "<!DOCTYPE html><html lang=\"en\"><HEAD data-x=\"1\"><script>", "<meta>"),
            ("\u{feff}<!doctype html><html><body/></html>", "\u{feff}<!doctype html><html><script>", "<body/>"),
            ("<!doctype html><div>hi</div>", "<!doctype html><script>", "<div>hi</div>"),
            ("<div>hi</div>", "<script>", "<div>hi</div>"),
        ];
        for (input, prefix, contains) in cases {
            let at = find_html_inject_offset(input);
            let out = format!("{}<script></script>{}", &input[..at], &input[at..]);
            assert!(out.starts_with(prefix), "input={input:?} -> out={out:?}");
            assert!(out.contains(contains), "input={input:?} -> out={out:?}");
        }
    }

    #[test]
    fn nui_urls_are_rewritten_in_html_and_css() {
        assert_eq!(
            rewrite_nui_urls(r#"<img src="nui://MyHud/img/logo.png">"#),
            r#"<img src="https://cfx-nui-myhud/img/logo.png">"#
        );
        assert_eq!(
            rewrite_nui_urls("background: url(NUI://menu-v2/bg.webp)"),
            "background: url(https://cfx-nui-menu-v2/bg.webp)"
        );
        assert_eq!(rewrite_nui_urls("plain https://example.com/a"), "plain https://example.com/a");
        assert_eq!(rewrite_nui_urls("nui://bad.host/x"), "nui://bad.host/x");
    }

    #[test]
    fn range_requests_work_for_media() {
        assert_eq!(parse_byte_range("bytes=0-9", 100), Some(Ok((0, 9))));
        assert_eq!(parse_byte_range("bytes=50-", 100), Some(Ok((50, 99))));
        assert_eq!(parse_byte_range("bytes=-10", 100), Some(Ok((90, 99))));
        assert_eq!(parse_byte_range("bytes=10-500", 100), Some(Ok((10, 99))));
        assert_eq!(parse_byte_range("bytes=100-110", 100), Some(Err(())));
        assert_eq!(parse_byte_range("bytes=0-1", 0), Some(Err(())));
        assert_eq!(parse_byte_range("bytes=-0", 100), Some(Err(())));
        assert_eq!(parse_byte_range("bytes=0-1, 2-3", 100), None);
    }

    #[test]
    fn cfx_nui_origin_serves_isolated_resources_case_insensitively() {
        let files: ResourceStore = Arc::new(Mutex::new(HashMap::new()));
        insert_resource_file(
            &files,
            "MyMenu",
            "html/index.html",
            b"<!DOCTYPE html><html><head class=\"a\"><title>x</title></head><body><img src=\"nui://MyMenu/a.png\"></body></html>".to_vec(),
        );
        insert_resource_file(&files, "MyMenu", "sound.ogg", b"0123456789".to_vec());

        let page = serve_cfx_parts(&files, "GET", "https://cfx-nui-mymenu/html/index.html", Some("http://nui.localhost"), None);
        assert_eq!(page.status, 200);
        let body = String::from_utf8(page.body_slice().to_vec()).unwrap();
        assert!(body.starts_with("<!DOCTYPE html><html><head class=\"a\"><script>") && body.contains("(function(){var R=\"MyMenu\""), "{body}");
        assert!(body.contains("src=\"https://cfx-nui-mymenu/a.png\""), "{body}");
        assert_eq!(page.header("Access-Control-Allow-Origin"), Some("*"));

        let part = serve_cfx_parts(&files, "GET", "https://cfx-nui-mymenu/sound.ogg", None, Some("bytes=2-5"));
        assert_eq!(part.status, 206);
        assert_eq!(part.header("Content-Range"), Some("bytes 2-5/10"));
        assert_eq!(part.body_slice(), b"2345");

        let head = serve_cfx_parts(&files, "HEAD", "https://cfx-nui-mymenu/sound.ogg", None, None);
        assert_eq!(head.status, 200);
        assert_eq!(head.header("Content-Length"), Some("10"));
        assert!(head.body_slice().is_empty());

        let opts = serve_cfx_parts(&files, "OPTIONS", "https://cfx-nui-mymenu/cb", Some("https://cfx-nui-mymenu"), None);
        assert_eq!(opts.status, 204);

        let blocked_cors = serve_cfx_parts(&files, "GET", "https://cfx-nui-mymenu/sound.ogg", Some("null"), None);
        assert!(blocked_cors.header("Access-Control-Allow-Origin").is_none());

        assert_eq!(serve_cfx_parts(&files, "GET", "https://cfx-nui-mymenu/../secret", None, None).status, 404);
        assert_eq!(serve_cfx_parts(&files, "POST", "https://cfx-nui-mymenu/cb", None, None).status, 405);
    }

    #[test]
    fn pages_get_the_shim_and_files_their_type() {
        let files: ResourceStore = Arc::new(Mutex::new(HashMap::new()));
        insert_resource_file(&files, "menu", "html/index.html", b"<html><head><title>x</title></head></html>".to_vec());
        insert_resource_file(&files, "menu", "html/app.js", b"1".to_vec());
        let get = |p: &str| serve(&files, Request::builder().uri(format!("http://nui.localhost{p}")).body(Vec::new()).unwrap());
        let page = get("/menu/html/index.html");
        let body = String::from_utf8(page.body().to_vec()).unwrap();
        assert!(body.starts_with("<html><head><script>") && body.contains("(function(){var R=\"menu\""), "{body}");
        assert!(body.contains("<title>x</title>"));
        assert_eq!(get("/menu/html/app.js").headers()[CONTENT_TYPE], "text/javascript; charset=utf-8");
        assert_eq!(get("/favicon.ico").status(), 204);
        assert_eq!(get("/menu/html/none.js").status(), 404);
        assert_eq!(get("/other/html/app.js").status(), 404);
        assert_eq!(get("/bad.name/html/app.js").status(), 404);
        assert_eq!(get("/menu/../x").status(), 404);
        let root = String::from_utf8(get("/").body().to_vec()).unwrap();
        assert!(root.contains("__vimpCall") && root.contains("e.origin===f.origin"));
        assert!(root.contains("window.chrome.webview.addEventListener"));
        assert!(root.contains("1000000"), "focused iframe z-index stays above unfocused frames");
    }

    #[test]
    fn root_message_payloads_handle_empty_and_raw_json() {
        let m = RootMsg::with_raw_data("msg", "res", "hud", r#"{"speed":120}"#);
        assert_eq!(m.primary, r#"{"t":"msg","res":"hud","data":{"speed":120}}"#);
        let empty = RootMsg::with_raw_data("msg", "res", "hud", "   ");
        assert_eq!(empty.primary, r#"{"t":"msg","res":"hud","data":null}"#);
    }

    #[test]
    fn zindex_messages_accept_only_signed_32_bit_layers() {
        assert_eq!(RootMsg::zindex("hud", "-2147483648").unwrap().primary, r#"{"t":"zindex","res":"hud","index":-2147483648}"#);
        assert_eq!(RootMsg::zindex("hud", "2147483647").unwrap().primary, r#"{"t":"zindex","res":"hud","index":2147483647}"#);
        for invalid in ["", "2147483648", "-2147483649", "1.5", "1\n"] {
            assert!(RootMsg::zindex("hud", invalid).is_none());
        }
    }

    #[test]
    fn ipc_json_messages_are_parsed_safely() {
        assert_eq!(
            parse_ipc(r#"{"t":"call","id":7,"res":"my-menu","name":"a\nb","body":"{\"k\":\"v\"}"}"#),
            Some(IpcMsg::Call {
                id: "7".into(),
                res: "my-menu".into(),
                name: "a\nb".into(),
                body: r#"{"k":"v"}"#.into(),
                metadata: None,
            })
        );
        assert_eq!(
            parse_ipc(r#"{"t":"call","id":8,"res":"shop","name":"raw","body":"x","metadata":"{\"method\":\"PUT\"}"}"#),
            Some(IpcMsg::Call {
                id: "8".into(), res: "shop".into(), name: "raw".into(), body: "x".into(),
                metadata: Some(r#"{"method":"PUT"}"#.into()),
            })
        );
        assert_eq!(
            parse_ipc(r#"{"t":"open_url","url":"https://discord.gg/test"}"#),
            Some(IpcMsg::OpenUrl { url: "https://discord.gg/test".into() })
        );
        assert_eq!(
            parse_ipc(r#"{"t":"log","res":"hud","msg":"boom \u00e9"}"#),
            Some(IpcMsg::Log { res: "hud".into(), msg: "boom é".into(), stack: None })
        );
        assert_eq!(
            parse_ipc(r#"{"t":"log","res":"hud","msg":"boom @ app.js:3","stack":"Error: boom\n    at f"}"#),
            Some(IpcMsg::Log { res: "hud".into(), msg: "boom @ app.js:3".into(), stack: Some("Error: boom\n    at f".into()) })
        );
        assert_eq!(
            parse_ipc(r#"{"t":"say","res":"hud","level":"1","msg":"money 5"}"#),
            Some(IpcMsg::Say { res: "hud".into(), level: "1".into(), msg: "money 5".into() })
        );
        assert_eq!(parse_ipc(r#"{"t":"root_ready"}"#), Some(IpcMsg::RootReady));
        assert_eq!(parse_ipc(r#"{"t":"unknown"}"#), None);
        assert_eq!(parse_ipc("not json"), None);
    }

    #[test]
    fn a_page_reports_its_microphone_and_webcam() {
        assert_eq!(
            parse_ipc(r#"{"t":"media","res":"phone","mic":1,"cam":0}"#),
            Some(IpcMsg::Media { res: "phone".into(), mic: true, cam: false })
        );
        assert_eq!(parse_ipc(r#"{"t":"media","res":"phone"}"#), None);
        assert!(ROOT.contains(&format!("el.name='{}'+res", media::FRAME_NAME)));
    }

    #[test]
    fn the_game_window_is_not_the_backdrop_nor_an_overlay() {
        let full = 2560 * 1080;
        let windowed = 1818 * 993;
        // larp's backdrop: monitor-sized, no-activate (and hidden most of the time).
        assert_eq!(game_window_rank("larp-backdrop", true, WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, false, full), None);
        assert_eq!(game_window_rank("larp-backdrop", true, 0, false, full), None);
        assert_eq!(game_window_rank("VimpOverlay", true, 0, true, windowed), None);
        assert_eq!(game_window_rank("ConsoleWindowClass", true, 0, false, full), None);
        // Hidden, owned, no-activate or empty windows never are the game.
        assert_eq!(game_window_rank("sgaWindowClass", false, 0, false, windowed), None);
        assert_eq!(game_window_rank("Other", true, 0, true, windowed), None);
        assert_eq!(game_window_rank("Other", true, WS_EX_NOACTIVATE, false, full), None);
        assert_eq!(game_window_rank("Other", true, 0, false, 0), None);
        // larp's window wins over a larger unknown one; among unknown ones the largest wins.
        let game = game_window_rank("sgaWindowClass", true, 0x100, false, windowed).unwrap();
        let other = game_window_rank("Other", true, 0, false, full).unwrap();
        assert!(game > other);
        assert!(other > game_window_rank("Other", true, 0, false, windowed).unwrap());
    }

    #[test]
    fn nui_only_shows_when_game_is_visible_uncovered_and_in_front() {
        let base = VisibilityInputs {
            any_page: true,
            game_valid: true,
            game_visible: true,
            game_minimized: false,
            game_cloaked: false,
            game_has_area: true,
            fg_is_zero: false,
            fg_is_game: true,
            fg_is_nui: false,
            game_covered: false,
        };
        assert_eq!(evaluate_visibility(base), (true, "the game is in front"));
        assert_eq!(
            evaluate_visibility(VisibilityInputs { fg_is_game: false, fg_is_nui: true, ..base }),
            (true, "a page has the focus")
        );
        // Any missing page, invalid/hidden/minimized/cloaked/empty game, missing foreground,
        // other app in front, or another window covering the game must hide NUI.
        assert!(!evaluate_visibility(VisibilityInputs { any_page: false, ..base }).0);
        assert!(!evaluate_visibility(VisibilityInputs { game_valid: false, ..base }).0);
        assert!(!evaluate_visibility(VisibilityInputs { game_visible: false, ..base }).0);
        assert!(!evaluate_visibility(VisibilityInputs { game_minimized: true, ..base }).0);
        assert!(!evaluate_visibility(VisibilityInputs { game_cloaked: true, ..base }).0);
        assert!(!evaluate_visibility(VisibilityInputs { game_has_area: false, ..base }).0);
        assert!(!evaluate_visibility(VisibilityInputs { fg_is_zero: true, fg_is_game: false, ..base }).0);
        assert!(!evaluate_visibility(VisibilityInputs { fg_is_game: false, ..base }).0);
        assert!(!evaluate_visibility(VisibilityInputs { game_covered: true, ..base }).0);
        assert!(!evaluate_visibility(VisibilityInputs { fg_is_game: false, fg_is_nui: true, game_covered: true, ..base }).0);
    }

    #[test]
    fn focus_state_handles_keep_input_and_transitions() {
        let mut st = FocusState::default();
        // Cursor-only with keepInput: interactive mouse, NO foreground stealing.
        let e = st.apply("hud", false, true, true);
        assert!(e.changed);
        assert!(!e.click_through);
        assert!(!e.focusable);
        assert!(e.no_activate);
        assert!(!e.activate_nui);
        assert!(!e.give_back_game);

        // Full focus: takes foreground and keyboard.
        let e = st.apply("hud", true, true, false);
        assert!(e.changed && e.activate_nui && e.focus_kb && !e.no_activate);

        // Same state again: no redundant OS calls.
        let e = st.apply("hud", true, true, false);
        assert!(!e.changed && !e.activate_nui);

        // Switching to cursor-only with keepInput gives game foreground back while keeping cursor.
        let e = st.apply("hud", false, true, true);
        assert!(e.changed && !e.click_through && e.no_activate && e.give_back_game);

        // Dropping the focused resource releases cursor cleanly.
        let e = st.drop_resource("hud").unwrap();
        assert!(e.changed && e.click_through && e.no_activate);
        assert_eq!(st, FocusState::default());
        assert!(st.drop_resource("hud").is_none());
    }

    #[test]
    fn names_and_paths_from_the_game_are_checked() {
        for ok in ["menu", "my-res_2", "A"] {
            assert!(valid_resource_name(ok), "{ok}");
        }
        for bad in ["", "a.b", "../x", "a/b", "a\\b", "a:b", "a\0b", "evil.com", &"x".repeat(65)] {
            assert!(!valid_resource_name(bad), "{bad}");
        }
        for ok in ["html/index.html", "__vimp_ui_page", "a b/c.js"] {
            assert!(valid_file_path(ok), "{ok}");
        }
        for bad in ["", "/x", "../x", "a/../b", "a//b", "./a", "a\\b", "c:/x", "a:stream", "a\0b", "x?y"] {
            assert!(!valid_file_path(bad), "{bad}");
        }
    }

    #[test]
    fn personal_pages_are_kept_to_their_own_files() {
        let files: PersonalStore = Arc::new(Mutex::new(HashMap::new()));
        insert_personal_file(&files, "my-hud", "index.html", b"<html><head></head><body>hi</body></html>".to_vec());
        insert_personal_file(&files, "my-hud", "data.json", b"{}".to_vec());
        let get = |p: &str, origin: Option<&str>| {
            let mut r = Request::builder().uri(format!("http://personal.localhost{p}"));
            if let Some(o) = origin {
                r = r.header("origin", o);
            }
            serve_personal(&files, r.body(Vec::new()).unwrap())
        };
        let page = get("/my-hud/index.html", None);
        let body = String::from_utf8(page.body().to_vec()).unwrap();
        assert!(body.starts_with("<html><head><script>(function(){['RTCPeerConnection'"), "{body}");
        assert!(!body.contains("__vimpCall") && !body.contains("GetParentResourceName") && !body.contains("invokeNative"), "no callbacks for personal pages");
        let csp = page.headers()["Content-Security-Policy"].to_str().unwrap().to_string();
        assert!(csp.starts_with("default-src http://personal.localhost/my-hud/;"), "{csp}");
        assert!(csp.contains("connect-src http://personal.localhost/my-hud/;") && csp.contains("frame-src 'none'"), "{csp}");
        assert!(!csp.contains("https:") && !csp.contains(" *"), "nothing from the internet: {csp}");
        assert_eq!(get("/my-hud/data.json", Some("null")).headers()["Access-Control-Allow-Origin"], "null");
        assert!(get("/my-hud/data.json", Some("http://nui.localhost")).headers().get("Access-Control-Allow-Origin").is_none());
        assert_eq!(get("/my-hud/../x", None).status(), 404);
        assert_eq!(get("/Bad/index.html", None).status(), 404);
        assert_eq!(get("/other/index.html", None).status(), 404);
        let root = String::from_utf8(serve(&Arc::new(Mutex::new(HashMap::new())), Request::builder().uri("http://nui.localhost/").body(Vec::new()).unwrap()).body().to_vec()).unwrap();
        assert!(root.contains("'sandbox','allow-scripts'") && root.contains("__vimpPMsg"));
        assert!(SHIM.contains("e.origin==='null'"), "resource pages ignore the personal pages' messages");
        for ok in ["my-hud", "a1", "9x"] {
            assert!(valid_personal_name(ok), "{ok}");
        }
        for bad in ["a", "My-hud", "-a", "a.b", "a/b", &"x".repeat(49)] {
            assert!(!valid_personal_name(bad), "{bad}");
        }
    }

    #[test]
    fn a_page_opens_a_few_addresses_a_minute() {
        let (mut gate, start) = (OpenGate::default(), std::time::Instant::now());
        let at = |ms: u64| start + Duration::from_millis(ms);
        assert!(gate.pass(at(0)) && !gate.pass(at(900)) && gate.pass(at(1000)));
        let more = (2..60).filter(|s| gate.pass(at(s * 1000))).count();
        assert_eq!(more, OPENS_PER_MINUTE - 2);
        assert!(gate.pass(at(60_000)) && !gate.pass(at(60_500)));
    }

    #[test]
    fn paths_are_decoded() {
        assert_eq!(percent_decode("/a%20b/c%2Fd"), "/a b/c/d");
        assert_eq!(percent_decode("/a%2"), "/a%2");
    }

    #[test]
    fn only_web_and_discord_links_go_out() {
        for ok in ["https://discord.gg/hJqGZ6JxWJ", "HTTPS://discord.com/invite/x", "http://example.com", "https://a.b/c?d=e#f", "discord://-/invite/x"] {
            assert!(external_link_allowed(ok), "{ok}");
        }
        for bad in [
            "",
            "file:///C:/Windows/System32/calc.exe",
            "ms-settings:privacy",
            "javascript:alert(1)",
            "data:text/html,x",
            "nui://menu/x",
            "C:\\Windows\\notepad.exe",
            "https:",
            "https://",
            "https:///x",
            "https:/discord.gg",
            "discord:",
            "https://a.b/ x",
            "https://a.b/\"x",
            "https://a.b/\nx",
            "//discord.gg/x",
        ] {
            assert!(!external_link_allowed(bad), "{bad}");
        }
        assert!(!external_link_allowed(&format!("https://a.b/{}", "x".repeat(2048))));
    }

    #[test]
    fn the_window_stays_on_its_own_pages() {
        for own in [
            "http://nui.localhost/",
            "http://nui.localhost/menu/index.html",
            "https://cfx-nui-menu/index.html",
            "https://cfx-nui-My_Menu-2/assets/app.js",
            "https://personal.localhost/p/a",
            "about:blank",
        ] {
            assert!(is_own_page(own), "{own}");
        }
        for other in [
            "https://discord.gg/x",
            "http://nui.localhost.evil.com/",
            "https://cfx-nui-evil.com/",
            "http://cfx-nui-menu/index.html",
            "http://evil.com/nui.localhost",
            "file:///C:/x",
        ] {
            assert!(!is_own_page(other), "{other}");
        }
    }
}
