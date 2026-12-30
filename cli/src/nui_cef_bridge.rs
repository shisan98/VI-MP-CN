//! Rust side of experiments/nui-cef/cef_host.h. The CEF bootstrap owns the engine;
//! the game helper owns policy, resource bytes, the compositor transport and IPC.

use std::ffi::{c_char, c_int, c_void, CStr, CString};
use std::marker::PhantomData;
use std::ops::Range;
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::ptr::NonNull;
use std::rc::Rc;
use std::slice;
use std::sync::Arc;

const ABI_VERSION: u32 = 2; // V2: shared textures and media (OptionsV1 grew at the end), the request's headers
const MAX_JSON: usize = 8 * 1024 * 1024;
const MAX_REQUEST_BODY: usize = 16 * 1024 * 1024;
const MAX_FRAME: usize = 256 * 1024 * 1024;

type Opaque = c_void;
type ReplyFn = unsafe extern "C" fn(
    *mut c_void, c_int, *const c_char, *const c_char, *const u8, usize,
);
type MediaAnswerFn = unsafe extern "C" fn(*mut c_void, u32);

#[repr(C)]
struct CallbacksV1 {
    user: *mut c_void,
    paint: unsafe extern "C" fn(*mut c_void, *const u8, c_int, c_int),
    request: unsafe extern "C" fn(
        *mut c_void, *const c_char, *const c_char, *const c_char, *const c_char,
        *const u8, usize, *const c_char, ReplyFn, *mut c_void,
    ),
    message: unsafe extern "C" fn(*mut c_void, *const c_char, usize),
    state: unsafe extern "C" fn(*mut c_void, c_int),
    log: unsafe extern "C" fn(*mut c_void, c_int, *const c_char),
}

#[repr(C)]
struct OptionsV1 {
    callbacks: CallbacksV1,
    parent_hwnd: *mut c_void,
    width_dip: c_int,
    height_dip: c_int,
    scale: f32,
    frame_rate: c_int,
    allow_devtools: c_int,
    shared_texture: c_int,
    accelerated: unsafe extern "C" fn(*mut c_void, *mut c_void, c_int, c_int, c_int, c_int, c_int, c_int, c_int, c_int),
    media: unsafe extern "C" fn(*mut c_void, *const c_char, *const c_char, u32, MediaAnswerFn, *mut c_void),
}

/// Mirrors VimpCefInputV1. Use CEF's modifier flags, not the game's input bitset.
#[repr(C)]
#[derive(Debug, Clone, Copy)]
pub(crate) struct Input {
    pub kind: c_int,
    pub x: c_int,
    pub y: c_int,
    pub a: c_int,
    pub b: c_int,
    pub modifiers: u32,
    pub system_key: c_int,
}

type Create = unsafe extern "C" fn(*const OptionsV1) -> *mut Opaque;
type PostJson = unsafe extern "C" fn(*mut Opaque, *const c_char, usize) -> c_int;
type Resize = unsafe extern "C" fn(*mut Opaque, c_int, c_int, f32) -> c_int;
type Flag = unsafe extern "C" fn(*mut Opaque, c_int) -> c_int;
type SendInput = unsafe extern "C" fn(*mut Opaque, *const Input) -> c_int;
type Number = unsafe extern "C" fn(*mut Opaque, u32) -> c_int;
type Command = unsafe extern "C" fn(*mut Opaque) -> c_int;

#[repr(C)]
pub(crate) struct ApiV1 {
    version: u32,
    size: u32,
    create: Option<Create>,
    post_json: Option<PostJson>,
    resize: Option<Resize>,
    hidden: Option<Flag>,
    focus: Option<Flag>,
    input: Option<SendInput>,
    devtools: Option<Command>,
    close: Option<Command>,
    game: Option<Number>,
}

/// Checked, non-null API copied from the bootstrap's function table.
/// Not Send/Sync: calls must be made on the thread that owns CEF.
pub(crate) struct Api {
    create: Create,
    post_json: PostJson,
    resize: Resize,
    hidden: Flag,
    focus: Flag,
    input: SendInput,
    devtools: Command,
    close: Command,
    game: Number,
    _thread: PhantomData<Rc<()>>,
}

impl Api {
    /// The table must be native and readable for at least its two-word ABI header. If the
    /// header advertises V1 and a sufficient size, its V1 prefix must be initialized and
    /// those C functions must remain loaded for the lifetime of the returned Api and hosts.
    pub(crate) unsafe fn from_ptr(ptr: *const ApiV1) -> Result<Self, &'static str> {
        let ptr = NonNull::new(ptr.cast_mut()).ok_or("CEF API table is null")?;
        // Read the header without creating a reference to a full-size Rust value first.
        let header: *const u32 = ptr.as_ptr().cast();
        let version = unsafe { header.read_unaligned() };
        let size = unsafe { header.add(1).read_unaligned() };
        if version != ABI_VERSION || (size as usize) < std::mem::size_of::<ApiV1>() {
            return Err("CEF API table version or size mismatch");
        }
        let v1 = unsafe { ptr.as_ref() };
        Ok(Self {
            create: v1.create.ok_or("CEF API missing create")?,
            post_json: v1.post_json.ok_or("CEF API missing post_json")?,
            resize: v1.resize.ok_or("CEF API missing resize")?,
            hidden: v1.hidden.ok_or("CEF API missing hidden")?,
            focus: v1.focus.ok_or("CEF API missing focus")?,
            input: v1.input.ok_or("CEF API missing input")?,
            devtools: v1.devtools.ok_or("CEF API missing devtools")?,
            close: v1.close.ok_or("CEF API missing close")?,
            game: v1.game.ok_or("CEF API missing game")?,
            _thread: PhantomData,
        })
    }
}

pub(crate) struct Options {
    pub parent_hwnd: isize,
    pub width_dip: i32,
    pub height_dip: i32,
    pub scale: f32,
    pub frame_rate: i32,
    pub allow_devtools: bool,
    /// Chromium draws into shared textures and `Callbacks::accelerated` gets them (none to `paint`).
    pub shared_texture: bool,
}

pub(crate) struct Request<'a> {
    pub url: &'a str,
    pub method: &'a str,
    pub origin: Option<&'a str>,
    pub range: Option<&'a str>,
    pub body: &'a [u8],
    /// All of the request's headers, as "Name: value\r\n" lines.
    pub headers: &'a str,
}

/// The answer to a request that comes later (a raw NUI callback, which the game answers). Exactly once: dropped
/// unsent, it answers 500.
pub(crate) struct Later {
    reply: ReplyFn,
    ctx: *mut c_void,
}
// SAFETY: cef_host.cpp takes the reply on any thread, once (it keeps its request alive until then).
unsafe impl Send for Later {}

impl Later {
    pub(crate) fn send(mut self, response: Response) {
        let ctx = std::mem::replace(&mut self.ctx, std::ptr::null_mut());
        unsafe { reply_with(self.reply, ctx, &response) };
    }
}

impl Drop for Later {
    fn drop(&mut self) {
        if !self.ctx.is_null() {
            unsafe { reply_with(self.reply, self.ctx, &Response::empty(500, "Internal Server Error")) };
        }
    }
}

/// The player's answer to a page's request for the microphone (1) and/or the webcam (2). Exactly once: dropped
/// unanswered, it refuses.
pub(crate) struct MediaAnswer {
    answer: MediaAnswerFn,
    ctx: *mut c_void,
}
// SAFETY: cef_host.cpp takes the answer on any thread, once.
unsafe impl Send for MediaAnswer {}

impl MediaAnswer {
    pub(crate) fn give(mut self, allowed: u32) {
        let ctx = std::mem::replace(&mut self.ctx, std::ptr::null_mut());
        unsafe { (self.answer)(ctx, allowed) };
    }
}

impl Drop for MediaAnswer {
    fn drop(&mut self) {
        if !self.ctx.is_null() {
            unsafe { (self.answer)(self.ctx, 0) };
        }
    }
}

pub(crate) enum Body {
    Empty,
    Owned(Vec<u8>),
    Shared(Arc<[u8]>, Range<usize>),
}

impl Body {
    fn bytes(&self) -> Option<&[u8]> {
        match self {
            Self::Empty => Some(&[]),
            Self::Owned(bytes) => Some(bytes),
            Self::Shared(bytes, range) => bytes.get(range.clone()),
        }
    }
}

pub(crate) struct Response {
    pub status: u16,
    pub reason: String,
    pub headers: Vec<(String, String)>,
    pub body: Body,
}

impl Response {
    fn empty(status: u16, reason: &str) -> Self {
        Self { status, reason: reason.into(), headers: Vec::new(), body: Body::Empty }
    }
}

type Paint = Box<dyn Fn(&[u8], u32, u32) + Send + Sync>;
/// A texture Chromium lends for the call (crate::nui_surface::Lent).
pub(crate) type Accelerated = Box<dyn Fn(&crate::nui_surface::Lent) + Send + Sync>;
/// Answers now, or takes the `Later` to answer when it can (then what it returns is not used).
type Resolve = Box<dyn for<'a> Fn(Request<'a>, &mut Option<Later>) -> Option<Response> + Send + Sync>;
/// A resource's iframe (its name, its origin) asks for these devices (1 the microphone, 2 the webcam).
pub(crate) type Media = Box<dyn Fn(&str, &str, u32, MediaAnswer) + Send + Sync>;
type Message = Box<dyn Fn(&str) + Send + Sync>;
type State = Box<dyn Fn(i32) + Send + Sync>;
type Log = Box<dyn Fn(i32, &str) + Send + Sync>;

/// UI/IO callbacks may run concurrently. Enqueue notifications; do not block waiting
/// for the helper UI, or make the engine re-enter its Rust Host from one of these closures.
pub(crate) struct Callbacks {
    pub paint: Paint,
    pub accelerated: Option<Accelerated>,
    pub request: Resolve,
    pub media: Option<Media>,
    pub message: Message,
    pub state: State,
    pub log: Log,
}

pub(crate) struct Host {
    api: Api,
    raw: Option<NonNull<Opaque>>,
    callbacks: Option<Box<Callbacks>>,
}

/// The same limits as `viewport_ok` in experiments/nui-cef/viewport.h.
fn valid_viewport(width: i32, height: i32, scale: f32) -> bool {
    (1..=8192).contains(&width) && (1..=8192).contains(&height)
        && scale.is_finite() && (0.5..=4.0).contains(&scale)
        && (f64::from(width) * f64::from(scale)).ceil() * (f64::from(height) * f64::from(scale)).ceil()
            <= crate::nui_surface::MAX_DIRECT_PIXELS as f64
}

impl Host {
    pub(crate) fn create(api: Api, opts: Options, callbacks: Callbacks) -> Result<Self, &'static str> {
        if !valid_viewport(opts.width_dip, opts.height_dip, opts.scale)
            || !(1..=240).contains(&opts.frame_rate)
        {
            return Err("invalid CEF browser viewport or frame rate");
        }
        let mut callbacks = Box::new(callbacks);
        let opts = OptionsV1 {
            callbacks: CallbacksV1 {
                user: (&mut *callbacks as *mut Callbacks).cast(),
                paint: on_paint,
                request: on_request,
                message: on_message,
                state: on_state,
                log: on_log,
            },
            parent_hwnd: opts.parent_hwnd as *mut c_void,
            width_dip: opts.width_dip,
            height_dip: opts.height_dip,
            scale: opts.scale,
            frame_rate: opts.frame_rate,
            allow_devtools: i32::from(opts.allow_devtools),
            shared_texture: i32::from(opts.shared_texture),
            accelerated: on_accelerated,
            media: on_media,
        };
        // ABI: create copies options; null means no retained callback references.
        let raw = NonNull::new(unsafe { (api.create)(&opts) }).ok_or("CEF browser creation failed")?;
        Ok(Self { api, raw: Some(raw), callbacks: Some(callbacks) })
    }

    pub(crate) fn post_json(&self, json: &str) -> bool {
        json.len() <= MAX_JSON && self.raw.is_some_and(|p| unsafe {
            (self.api.post_json)(p.as_ptr(), json.as_ptr().cast(), json.len()) > 0
        })
    }

    pub(crate) fn resize(&self, w: i32, h: i32, scale: f32) -> bool {
        valid_viewport(w, h, scale)
            && self.raw.is_some_and(|p| unsafe { (self.api.resize)(p.as_ptr(), w, h, scale) > 0 })
    }

    pub(crate) fn hidden(&self, hidden: bool) -> bool {
        self.raw.is_some_and(|p| unsafe { (self.api.hidden)(p.as_ptr(), i32::from(hidden)) > 0 })
    }

    pub(crate) fn focus(&self, focused: bool) -> bool {
        self.raw.is_some_and(|p| unsafe { (self.api.focus)(p.as_ptr(), i32::from(focused)) > 0 })
    }

    pub(crate) fn input(&self, input: &Input) -> bool {
        (0..=7).contains(&input.kind)
            && self.raw.is_some_and(|p| unsafe { (self.api.input)(p.as_ptr(), input) > 0 })
    }

    pub(crate) fn devtools(&self) -> bool {
        self.raw.is_some_and(|p| unsafe { (self.api.devtools)(p.as_ptr()) > 0 })
    }

    /// The game's process: DevTools' element picker works over its window.
    pub(crate) fn game(&self, pid: u32) -> bool {
        self.raw.is_some_and(|p| unsafe { (self.api.game)(p.as_ptr(), pid) > 0 })
    }

    /// Retains the context on error: active CEF callbacks may still be using it.
    pub(crate) fn close(&mut self) -> bool {
        let Some(raw) = self.raw else { return true };
        if unsafe { (self.api.close)(raw.as_ptr()) } <= 0 {
            return false;
        }
        self.raw = None;
        self.callbacks = None;
        true
    }
}

impl Drop for Host {
    fn drop(&mut self) {
        if !self.close() {
            // A leaking renderer is preferable to freeing live FFI callback memory.
            if let Some(callbacks) = self.callbacks.take() {
                let _ = Box::leak(callbacks);
            }
        }
    }
}

unsafe fn borrowed_bytes<'a>(data: *const u8, length: usize, max: usize) -> Option<&'a [u8]> {
    if length > max {
        None
    } else if length == 0 {
        Some(&[])
    } else if data.is_null() {
        None
    } else {
        Some(unsafe { slice::from_raw_parts(data, length) })
    }
}

unsafe fn text<'a>(value: *const c_char) -> Option<&'a str> {
    if value.is_null() {
        None
    } else {
        unsafe { CStr::from_ptr(value) }.to_str().ok()
    }
}

#[allow(clippy::too_many_arguments)]
unsafe extern "C" fn on_accelerated(
    user: *mut c_void, handle: *mut c_void, kind: c_int, _w: c_int, _h: c_int, x: c_int, y: c_int, pw: c_int, ph: c_int,
    shown: c_int,
) {
    let _ = catch_unwind(AssertUnwindSafe(|| {
        let Some(ctx) = (unsafe { user.cast::<Callbacks>().as_ref() }) else { return };
        let Some(call) = &ctx.accelerated else { return };
        if !(0..=2).contains(&kind) || (kind < 2 && handle.is_null()) {
            return;
        }
        call(&crate::nui_surface::Lent { handle: handle as isize, kind, popup: (x, y, pw, ph), popup_shown: shown != 0 });
    }));
}

unsafe extern "C" fn on_paint(user: *mut c_void, bytes: *const u8, w: c_int, h: c_int) {
    let _ = catch_unwind(AssertUnwindSafe(|| {
        let Some(ctx) = (unsafe { user.cast::<Callbacks>().as_ref() }) else { return };
        if w <= 0 || h <= 0 {
            return;
        }
        let Some(len) = (w as usize).checked_mul(h as usize).and_then(|p| p.checked_mul(4)) else {
            return;
        };
        if let Some(frame) = unsafe { borrowed_bytes(bytes, len, MAX_FRAME) } {
            (ctx.paint)(frame, w as u32, h as u32);
        }
    }));
}

#[allow(clippy::too_many_arguments)]
unsafe extern "C" fn on_request(
    user: *mut c_void, url: *const c_char, method: *const c_char, origin: *const c_char,
    range: *const c_char, body: *const u8, size: usize, headers: *const c_char, reply: ReplyFn, reply_ctx: *mut c_void,
) {
    // Exactly one reply, now or through `Later`, including when the caller rejects a route or unwinds.
    let mut later = Some(Later { reply, ctx: reply_ctx });
    let result = catch_unwind(AssertUnwindSafe(|| {
        let Some(ctx) = (unsafe { user.cast::<Callbacks>().as_ref() }) else {
            return Response::empty(500, "Internal Server Error");
        };
        let (Some(url), Some(method), Some(body)) = (unsafe {
            (text(url), text(method), borrowed_bytes(body, size, MAX_REQUEST_BODY))
        }) else {
            return Response::empty(400, "Bad Request");
        };
        (ctx.request)(Request {
            url, method,
            origin: unsafe { text(origin) }.filter(|s| !s.is_empty()),
            range: unsafe { text(range) }.filter(|s| !s.is_empty()),
            body,
            headers: unsafe { text(headers) }.unwrap_or(""),
        }, &mut later).unwrap_or_else(|| Response::empty(404, "Not Found"))
    }));
    if let Some(later) = later {
        later.send(result.unwrap_or_else(|_| Response::empty(500, "Internal Server Error")));
    }
}

unsafe extern "C" fn on_media(
    user: *mut c_void, name: *const c_char, origin: *const c_char, wanted: u32, answer: MediaAnswerFn, ctx: *mut c_void,
) {
    let token = MediaAnswer { answer, ctx };
    let _ = catch_unwind(AssertUnwindSafe(move || {
        let Some(cb) = (unsafe { user.cast::<Callbacks>().as_ref() }) else { return };
        let (Some(media), Some(name), Some(origin)) = (&cb.media, unsafe { text(name) }, unsafe { text(origin) }) else {
            return;
        };
        media(name, origin, wanted, token);
    }));
}

/// # Safety
/// `ctx` is a reply context that has not been answered yet.
unsafe fn reply_with(reply: ReplyFn, ctx: *mut c_void, res: &Response) {
    if let Some((reason, headers, bytes)) = response_parts(res) {
        // C++ copies data before returning. Empty body represented by null + 0.
        let ptr = if bytes.is_empty() { std::ptr::null() } else { bytes.as_ptr() };
        unsafe { reply(ctx, i32::from(res.status), reason.as_ptr(), headers.as_ptr(), ptr, bytes.len()) };
    } else {
        unsafe { reply(ctx, 500, c"Internal Server Error".as_ptr(), c"".as_ptr(), std::ptr::null(), 0) };
    }
}

fn response_parts(response: &Response) -> Option<(CString, CString, &[u8])> {
    if !(100..=599).contains(&response.status)
        || response.reason.bytes().any(|b| b < b' ' || b == 127)
    {
        return None;
    }
    let reason = CString::new(response.reason.as_str()).ok()?;
    let mut headers = String::new();
    for (name, value) in &response.headers {
        if name.is_empty() || !name.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-')
            || value.bytes().any(|b| (b < b' ' && b != b'\t') || b == 127)
        {
            return None;
        }
        headers.push_str(name);
        headers.push_str(": ");
        headers.push_str(value);
        headers.push_str("\r\n");
    }
    Some((reason, CString::new(headers).ok()?, response.body.bytes()?))
}

unsafe extern "C" fn on_message(user: *mut c_void, json: *const c_char, length: usize) {
    let _ = catch_unwind(AssertUnwindSafe(|| {
        let Some(ctx) = (unsafe { user.cast::<Callbacks>().as_ref() }) else { return };
        let Some(bytes) = (unsafe { borrowed_bytes(json.cast(), length, MAX_JSON) }) else { return };
        if let Ok(json) = std::str::from_utf8(bytes) {
            (ctx.message)(json);
        }
    }));
}

unsafe extern "C" fn on_state(user: *mut c_void, code: c_int) {
    let _ = catch_unwind(AssertUnwindSafe(|| {
        if let Some(ctx) = unsafe { user.cast::<Callbacks>().as_ref() } {
            (ctx.state)(code);
        }
    }));
}

unsafe extern "C" fn on_log(user: *mut c_void, severity: c_int, msg: *const c_char) {
    let _ = catch_unwind(AssertUnwindSafe(|| {
        if let (Some(ctx), Some(msg)) = unsafe { (user.cast::<Callbacks>().as_ref(), text(msg)) } {
            (ctx.log)(severity, msg);
        }
    }));
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rejects_incompatible_table_header_without_reading_past_it() {
        let wrong_version = [0u32, 8];
        let short_v1 = [ABI_VERSION, 8];
        for x in [wrong_version, short_v1] {
            assert!(unsafe { Api::from_ptr(x.as_ptr().cast()) }.is_err());
        }
        assert!(unsafe { Api::from_ptr(std::ptr::null()) }.is_err());
    }

    #[test]
    fn forwards_exact_range_and_headers_without_copying_shared_body() {
        let arc: Arc<[u8]> = [0, 1, 2, 3, 4].into();
        let res = Response {
            status: 206, reason: "Partial Content".into(),
            headers: vec![("Content-Range".into(), "bytes 1-2/5".into())],
            body: Body::Shared(arc.clone(), 1..3),
        };
        let (reason, headers, bytes) = response_parts(&res).expect("response");
        assert_eq!(reason.to_str().unwrap(), "Partial Content");
        assert_eq!(headers.to_bytes(), b"Content-Range: bytes 1-2/5\r\n");
        assert_eq!(bytes, [1, 2]);
        assert_eq!(bytes.as_ptr(), arc[1..].as_ptr());
    }

    #[test]
    fn ffi_request_copies_bridge_response_and_uses_fail_closed_status() {
        struct Snapshot {
            statuses: Vec<i32>,
            bytes: Vec<u8>,
        }
        unsafe extern "C" fn receive(
            ctx: *mut c_void, status: c_int, _reason: *const c_char, _headers: *const c_char,
            bytes: *const u8, len: usize,
        ) {
            let result = unsafe { &mut *ctx.cast::<Snapshot>() };
            result.statuses.push(status);
            result.bytes = unsafe { borrowed_bytes(bytes, len, MAX_REQUEST_BODY) }.unwrap().to_vec();
        }
        let mut seen = Snapshot { statuses: Vec::new(), bytes: Vec::new() };
        let mut callbacks = Callbacks {
            paint: Box::new(|_, _, _| {}),
            accelerated: None,
            request: Box::new(|req, _| {
                assert_eq!(req.method, "GET");
                assert_eq!(req.origin, Some("https://cfx-nui-lab"));
                assert!(req.body.is_empty());
                if req.range == Some("bytes=1-2") {
                    return Some(Response {
                        status: 206, reason: "Partial Content".into(),
                        headers: Vec::new(), body: Body::Owned(vec![1, 2]),
                    });
                }
                None
            }),
            media: None,
            message: Box::new(|_| {}),
            state: Box::new(|_| {}),
            log: Box::new(|_, _| {}),
        };
        for range in [c"bytes=1-2".as_ptr(), std::ptr::null()] {
            unsafe {
                on_request(
                    (&mut callbacks as *mut Callbacks).cast(), c"https://cfx-nui-lab/x".as_ptr(),
                    c"GET".as_ptr(), c"https://cfx-nui-lab".as_ptr(), range,
                    std::ptr::null(), 0, c"".as_ptr(), receive, (&mut seen as *mut Snapshot).cast(),
                );
            }
            assert_eq!(seen.bytes.as_slice(), if range.is_null() { &[] } else { &[1u8, 2][..] });
        }
        assert_eq!(seen.statuses, [206, 404]);
    }

    #[test]
    fn checks_headers_ranges_and_viewports() {
        let mut res = Response::empty(200, "OK");
        res.headers.push(("Content-Type".into(), "text/html".into()));
        assert!(response_parts(&res).is_some());
        res.body = Body::Shared([0u8].into(), 0..2);
        assert!(response_parts(&res).is_none());
        res.body = Body::Empty;
        res.headers[0].1 = "text/html\nOther: discarded".into();
        assert!(response_parts(&res).is_none());
        assert!(valid_viewport(1920, 1080, 1.25));
        assert!(valid_viewport(3840, 2400, 1.0)); // a 16:10 laptop
        assert!(valid_viewport(1920, 1200, 2.0));
        assert!(valid_viewport(1707, 960, 2.25)); // 4K at 225%: the rounded DIPs are a pixel over 3840
        assert!(valid_viewport(2160, 3840, 1.0));
        assert!(valid_viewport(5120, 1440, 1.0));
        assert!(valid_viewport(8192, 4320, 1.0));
        assert!(!valid_viewport(8192, 4321, 1.0));
        assert!(!valid_viewport(8192, 8192, 4.0));
        assert!(!valid_viewport(1920, 1080, f32::INFINITY));
    }
}
