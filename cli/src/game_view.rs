//! A resource iframe pulls the newest game frame. Only the helper sees the writable slot.
//! WebView2 gets each frame as an immutable shared buffer, never reused for subsequent pixels; CEF
//! gets it as the body of a request to the page's own origin (`serve`).
use super::{cef, parse_cfx_url, send, CFX_HOST_PREFIX, FROM_GAME_VIEW};
use crate::nui_surface::Shm;
use std::cell::Cell;
use std::collections::HashMap;
use std::net::TcpStream;
use std::sync::atomic::Ordering::{Acquire, Relaxed, Release};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};
use webview2_com::Microsoft::Web::WebView2::Win32::{
    ICoreWebView2Environment12, ICoreWebView2Frame2, ICoreWebView2Frame4,
    ICoreWebView2SharedBuffer, ICoreWebView2_2, ICoreWebView2_4,
    COREWEBVIEW2_SHARED_BUFFER_ACCESS_READ_ONLY,
};
use webview2_com::{take_pwstr, FrameCreatedEventHandler, FrameWebMessageReceivedEventHandler};
use windows_core::{Interface, HSTRING, PWSTR};
use wry::WebViewExtWindows;

// client/game_view.h. The worker and this thread skip the slot while the other owns it.
const MAGIC: u32 = 0x32564756;
const DEMAND: usize = 4;
const BUSY: usize = 8;
const SEQUENCE: usize = 12;
const WIDTH: usize = 16;
const HEIGHT: usize = 20;
const ERROR: usize = 24;
const REQUESTED: usize = 28;
const CAPTURED: usize = 32;
const HEADER: usize = 64;
const BYTES: usize = HEADER + 1280 * 720 * 4;
// game_view.js has the same.
const PULL_PATH: &str = "/__vimp/view";

#[derive(Default)]
pub(super) struct Views {
    enabled: bool,
    pages: HashMap<String, String>,
    slot: Option<Shm>,
    // CEF only: the last pull of each resource. WebView2 keeps this with each frame.
    pulls: HashMap<String, Session>,
}

/// One for the helper's life, whichever browser shows the pages: the game opens the slot once.
pub(super) type Shared = Arc<Mutex<Views>>;

pub(super) fn shared(enabled: bool) -> Shared {
    Arc::new(Mutex::new(Views {
        enabled,
        ..Default::default()
    }))
}

// The view a page is pulling for, and what it has seen.
#[derive(Default)]
struct Session {
    pull: Cell<Option<(u128, Instant)>>,
    last: Cell<Option<Cursor>>,
}

impl Session {
    /// After a long gap (e.g. a 1 fps view) or for a new view, wait for a fresh capture.
    fn begin(&self, id: &str) {
        let token = u128::from_str_radix(id, 16).unwrap();
        let previous = self.pull.replace(Some((token, Instant::now())));
        if !previous
            .is_some_and(|(key, at)| key == token && at.elapsed() < Duration::from_millis(90))
        {
            self.last.set(None);
        }
    }
}

impl Views {
    pub(super) fn page(&mut self, res: &str, path: &str) {
        self.pages.insert(res.to_ascii_lowercase(), path.into());
    }

    pub(super) fn drop_page(&mut self, res: &str) {
        self.pages.remove(&res.to_ascii_lowercase());
        self.pulls.remove(&res.to_ascii_lowercase());
    }

    pub(super) fn disable(&mut self) {
        self.enabled = false;
        self.slot = None;
    }

    fn allows(&self, source: &str) -> bool {
        parse_cfx_url(source).is_some_and(|(res, path)| self.pages.get(&res) == Some(&path))
    }

    fn connect(&mut self, writer: &Arc<Mutex<TcpStream>>) -> Result<&Shm, &'static str> {
        if !self.enabled {
            return Err("Game view requires in-frame NUI rendering");
        }
        if self.slot.is_none() {
            let name = format!("Local\\vimp-game-view-{}", std::process::id());
            let slot =
                Shm::create_new(&name, BYTES).map_err(|_| "Cannot create game view memory")?;
            slot.u32_at(0).store(MAGIC, Release);
            self.slot = Some(slot);
            send(writer, FROM_GAME_VIEW, &[]);
        }
        Ok(self.slot.as_ref().unwrap())
    }
}

fn request(s: &str) -> Option<(&str, u32)> {
    let (id, rate) = s.strip_prefix("vimp:view:")?.split_once(':')?;
    let fps = rate.parse::<u32>().ok()?;
    (id.len() == 32 && id.bytes().all(|b| b.is_ascii_hexdigit()) && (1..=30).contains(&fps))
        .then_some((id, fps))
}

// Whoever holds the Views lock is the sole writer of REQUESTED. A submitted GPU copy
// carries that ticket through publication, even if a new page opens in between.
// Other active pages may still use the same picture once it arrives.
#[derive(Clone, Copy)]
struct Cursor {
    first: u32,
    sequence: u32,
}

impl Cursor {
    fn accepts(self, ticket: u32) -> bool {
        ticket != 0 && ticket.wrapping_sub(self.first) < 1 << 31
    }
}

fn latest<T>(
    slot: &Shm,
    last: &Cell<Option<Cursor>>,
    fps: u32,
    copy: impl FnOnce(u32, u32, &[u8]) -> Result<T, &'static str>,
) -> Result<Option<T>, &'static str> {
    let mut cursor = last.get().unwrap_or_else(|| {
        let next = slot.u32_at(REQUESTED).load(Relaxed).wrapping_add(1).max(1);
        let sequence = slot.u32_at(SEQUENCE).load(Acquire);
        slot.u32_at(REQUESTED).store(next, Release);
        let cursor = Cursor {
            first: next,
            sequence,
        };
        last.set(Some(cursor));
        cursor
    });
    if cursor.accepts(slot.u32_at(ERROR).swap(0, Acquire)) {
        return Err(
            "Game capture failed. Check the display format (HDR10 is unsupported) and vimp.log",
        );
    }
    slot.u32_at(DEMAND).fetch_max(fps + 1, Release);
    if slot
        .u32_at(BUSY)
        .compare_exchange(0, 1, Acquire, Relaxed)
        .is_err()
    {
        return Ok(None);
    }
    let seq = slot.u32_at(SEQUENCE).load(Relaxed);
    let result = if cursor.sequence != seq && cursor.accepts(slot.u32_at(CAPTURED).load(Relaxed)) {
        cursor.sequence = seq;
        last.set(Some(cursor));
        let w = slot.u32_at(WIDTH).load(Relaxed);
        let h = slot.u32_at(HEIGHT).load(Relaxed);
        if (1..=1280).contains(&w) && (1..=720).contains(&h) {
            copy(w, h, slot.payload(HEADER, (w * h * 4) as usize)).map(Some)
        } else {
            Err("Invalid game view dimensions")
        }
    } else {
        Ok(None)
    };
    slot.u32_at(BUSY).store(0, Release);
    result
}

fn snapshot(
    env: &ICoreWebView2Environment12,
    pixels: &[u8],
) -> windows_core::Result<ICoreWebView2SharedBuffer> {
    unsafe {
        let buffer = env.CreateSharedBuffer(pixels.len() as u64)?;
        let mut dest = std::ptr::null_mut();
        buffer.Buffer(&mut dest)?;
        std::ptr::copy_nonoverlapping(pixels.as_ptr(), dest, pixels.len());
        Ok(buffer)
    }
}

/// CEF has no buffers to share with one frame: the page posts to its own origin and the reply's body is the
/// picture. The browser writes `Origin`, so no page gets another resource's reply. None for any other request.
pub(super) fn serve(
    views: &Mutex<Views>,
    writer: &Arc<Mutex<TcpStream>>,
    asked: &cef::Request<'_>,
) -> Option<cef::Response> {
    let (page, query) = asked.url.split_once('?')?;
    let origin = page.strip_suffix(PULL_PATH)?;
    let res = origin.strip_prefix("https://")?.strip_prefix(CFX_HOST_PREFIX)?;
    let reply = |status, reason: &str, size: Option<String>, body| {
        let mut headers = vec![("Cache-Control".into(), "no-store".into())];
        headers.extend(size.map(|s| ("X-Vimp-View".into(), s)));
        Some(cef::Response { status, reason: reason.into(), headers, body })
    };
    let mut views = views.lock().unwrap();
    if asked.method != "POST" || asked.origin != Some(origin) || !views.pages.contains_key(res) {
        return reply(403, "Forbidden", None, cef::Body::Empty);
    }
    let Some((id, fps)) = request(query) else {
        return reply(400, "Bad Request", None, cef::Body::Empty);
    };
    let session = views.pulls.remove(res).unwrap_or_default();
    session.begin(id);
    let result = views.connect(writer).and_then(|slot| {
        latest(slot, &session.last, fps, |w, h, pixels| Ok((pixels.to_vec(), w, h)))
    });
    views.pulls.insert(res.into(), session);
    match result {
        Ok(Some((pixels, w, h))) => reply(200, "OK", Some(format!("{w}x{h}")), cef::Body::Owned(pixels)),
        Ok(None) => reply(204, "No Content", None, cef::Body::Empty),
        Err(error) => reply(503, "Service Unavailable", None, cef::Body::Owned(error.into())),
    }
}

/// On each WebView2 page the helper makes, the one that replaces CEF included.
pub(super) fn install(webview: &wry::WebView, writer: Arc<Mutex<TcpStream>>, state: Shared) {
    let result: windows_core::Result<()> = (|| unsafe {
        let core = webview.controller().CoreWebView2()?;
        let env = core
            .cast::<ICoreWebView2_2>()?
            .Environment()?
            .cast::<ICoreWebView2Environment12>()?;
        let mut cookie = 0;
        core.cast::<ICoreWebView2_4>()?.add_FrameCreated(
            &FrameCreatedEventHandler::create(Box::new(move |_, args| {
                let Some(args) = args else { return Ok(()) };
                let frame = args.Frame()?.cast::<ICoreWebView2Frame2>()?;
                let (env, state, writer) = (env.clone(), state.clone(), writer.clone());
                let session = Session::default();
                let mut cookie = 0;
                frame.add_WebMessageReceived(
                    &FrameWebMessageReceivedEventHandler::create(Box::new(move |sender, args| {
                        let (Some(sender), Some(args)) = (sender, args) else {
                            return Ok(());
                        };
                        let mut raw = PWSTR::null();
                        if args.TryGetWebMessageAsString(&mut raw).is_err() {
                            return Ok(());
                        }
                        let msg = take_pwstr(raw);
                        let Some((id, fps)) = request(&msg) else {
                            return Ok(());
                        };
                        let mut uri = PWSTR::null();
                        args.Source(&mut uri)?;
                        let source = take_pwstr(uri);
                        // Use the browser-supplied source and reply to this exact frame only.
                        // Never accept a resource name supplied by script, or route pixels via ROOT.
                        let result = {
                            let mut views = state.lock().unwrap();
                            if !views.allows(&source) {
                                return Ok(());
                            }
                            session.begin(id);
                            views.connect(&writer).and_then(|slot| {
                                latest(slot, &session.last, fps, |w, h, pixels| {
                                    snapshot(&env, pixels)
                                        .map(|buf| (buf, w, h))
                                        .map_err(|_| "Cannot share game view pixels")
                                })
                            })
                        };
                        let frame = sender.cast::<ICoreWebView2Frame4>()?;
                        let prefix = format!(r#"{{"vimpView":"{id}""#);
                        match result {
                            Ok(Some((buffer, w, h))) => frame.PostSharedBufferToScript(
                                &buffer,
                                COREWEBVIEW2_SHARED_BUFFER_ACCESS_READ_ONLY,
                                &HSTRING::from(format!(r#"{prefix},"width":{w},"height":{h}}}"#)),
                            ),
                            Ok(None) => {
                                frame.PostWebMessageAsJson(&HSTRING::from(format!("{prefix}}}")))
                            }
                            Err(error) => frame.PostWebMessageAsJson(&HSTRING::from(format!(
                                r#"{prefix},"error":"{error}"}}"#
                            ))),
                        }
                    })),
                    &mut cookie,
                )
            })),
            &mut cookie,
        )
    })();
    if let Err(e) = result {
        eprintln!("vimp nui: game view unavailable: {e}");
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_a_registered_resource_page_can_pull() {
        let mut views = Views::default();
        views.page("MyPhone", "ui/index.html");
        let url = "https://cfx-nui-myphone/ui/index.html?camera#live";
        assert!(views.allows(url));
        for origin in [
            "http://personal.localhost/ui/index.html",
            "http://nui.localhost/myphone/ui/index.html",
            "https://cfx-nui-myphone/ui/other.html",
            "https://cfx-nui-myphone.example/ui/index.html",
            "https://cfx-nui-myphone@x/ui/index.html",
            "https://cfx-nui-other/ui/index.html",
        ] {
            assert!(!views.allows(origin));
        }
        views.drop_page("MyPhone");
        assert!(!views.allows(url));
        assert!(request("vimp:view:0123456789abcdef0123456789abcdef:30").is_some());
        assert!(request("vimp:view:0123456789abcdef0123456789abcde\":30").is_none());
        for rate in ["", "0", "31", "1:30", "-1"] {
            assert!(request(&format!(
                "vimp:view:0123456789abcdef0123456789abcdef:{rate}"
            ))
            .is_none());
        }
    }

    #[test]
    fn a_cef_page_pulls_only_from_its_own_origin() {
        let server = std::net::TcpListener::bind("127.0.0.1:0").unwrap();
        let writer = Arc::new(Mutex::new(
            TcpStream::connect(server.local_addr().unwrap()).unwrap(),
        ));
        let views = shared(true);
        views.lock().unwrap().page("MyPhone", "ui/index.html");
        let name = format!("Local\\vimp-test-cef-view-{}", std::process::id());
        let slot = Shm::create_new(&name, BYTES).unwrap();
        slot.u32_at(WIDTH).store(1, Relaxed);
        slot.u32_at(HEIGHT).store(1, Relaxed);
        views.lock().unwrap().slot = Some(slot);
        let own = "https://cfx-nui-myphone";
        let pull = |method, origin, url: &str| {
            let asked = cef::Request { url, method, origin, range: None, body: &[], headers: "" };
            serve(&views, &writer, &asked)
        };
        let url = format!("{own}{PULL_PATH}?vimp:view:0123456789abcdef0123456789abcdef:30");
        assert_eq!(pull("POST", Some(own), &url).unwrap().status, 204);
        {
            let views = views.lock().unwrap();
            let slot = views.slot.as_ref().unwrap();
            slot.u32_at(CAPTURED).store(1, Relaxed);
            slot.u32_at(SEQUENCE).store(1, Release);
        }
        for (method, origin) in [
            ("GET", Some(own)),
            ("POST", None),
            ("POST", Some("null")),
            ("POST", Some("https://cfx-nui-other")),
            ("POST", Some("http://personal.localhost")),
        ] {
            assert_eq!(pull(method, origin, &url).unwrap().status, 403);
        }
        let other = url.replace("myphone", "other");
        assert_eq!(pull("POST", Some("https://cfx-nui-other"), &other).unwrap().status, 403);
        assert_eq!(pull("POST", Some(own), &url.replace(":30", ":31")).unwrap().status, 400);
        assert!(pull("POST", Some(own), "https://cfx-nui-myphone/callback?x").is_none());
        let frame = pull("POST", Some(own), &url).unwrap();
        assert_eq!(frame.status, 200);
        assert!(frame.headers.contains(&("X-Vimp-View".into(), "1x1".into())));
        assert!(matches!(frame.body, cef::Body::Owned(pixels) if pixels.len() == 4));
        assert_eq!(pull("POST", Some(own), &url).unwrap().status, 204);
        views.lock().unwrap().disable();
        assert_eq!(pull("POST", Some(own), &url).unwrap().status, 503);
        views.lock().unwrap().drop_page("MyPhone");
        assert_eq!(pull("POST", Some(own), &url).unwrap().status, 403);
    }

    #[test]
    fn pull_skips_stale_and_busy_frames_and_releases_after_failure() {
        let name = format!("Local\\vimp-test-view-{}", std::process::id());
        let mut slot = Shm::create_new(&name, BYTES).unwrap();
        assert!(Shm::create_new(&name, BYTES).is_err());
        slot.bytes_mut()[HEADER..HEADER + 4].copy_from_slice(&[42, 0, 0, 255]);
        let last = Cell::new(None);
        let read = || latest(&slot, &last, 15, |_, _, bytes| Ok(bytes.to_vec()));
        slot.u32_at(SEQUENCE).store(9, Release);
        assert_eq!(read(), Ok(None));
        assert_eq!(slot.u32_at(DEMAND).load(Acquire), 16);
        slot.u32_at(BUSY).store(1, Release);
        slot.u32_at(SEQUENCE).store(10, Release);
        slot.u32_at(CAPTURED).store(1, Relaxed);
        assert_eq!(read(), Ok(None));
        slot.u32_at(WIDTH).store(1, Relaxed);
        slot.u32_at(HEIGHT).store(1, Relaxed);
        slot.u32_at(BUSY).store(0, Release);
        assert_eq!(read(), Ok(Some(vec![42, 0, 0, 255])));
        assert_eq!(read(), Ok(None));
        slot.u32_at(SEQUENCE).store(11, Release);
        assert!(latest::<()>(&slot, &last, 5, |_, _, _| Err("no buffer")).is_err());
        assert_eq!(slot.u32_at(DEMAND).load(Acquire), 16);
        assert_eq!(slot.u32_at(BUSY).load(Acquire), 0);
        slot.u32_at(WIDTH).store(u32::MAX, Relaxed);
        slot.u32_at(SEQUENCE).store(12, Release);
        assert!(read().is_err());
        assert_eq!(slot.u32_at(BUSY).load(Acquire), 0);
        slot.u32_at(ERROR).store(1, Release);
        assert!(read().is_err());
        assert_eq!(read(), Ok(None));
    }

    #[test]
    fn reopened_view_skips_old_gpu_jobs_while_other_views_keep_receiving() {
        let name = format!("Local\\vimp-test-restart-{}", std::process::id());
        let slot = Shm::create_new(&name, BYTES).unwrap();
        slot.u32_at(WIDTH).store(1, Relaxed);
        slot.u32_at(HEIGHT).store(1, Relaxed);
        slot.u32_at(REQUESTED).store(u32::MAX - 1, Relaxed);
        let a = Cell::new(None);
        let b = Cell::new(None);
        let pull = |cursor: &Cell<Option<Cursor>>| latest(&slot, cursor, 30, |_, _, _| Ok(()));
        assert_eq!(pull(&a), Ok(None));
        let old = slot.u32_at(REQUESTED).load(Acquire);
        assert_eq!(pull(&b), Ok(None));
        let fresh = slot.u32_at(REQUESTED).load(Acquire);
        assert_eq!((old, fresh), (u32::MAX, 1));
        slot.u32_at(CAPTURED).store(old, Relaxed);
        slot.u32_at(SEQUENCE).store(1, Release);
        slot.u32_at(ERROR).store(old, Release);
        assert_eq!(pull(&b), Ok(None));
        assert_eq!(pull(&a), Ok(Some(())));
        slot.u32_at(CAPTURED).store(fresh, Relaxed);
        slot.u32_at(SEQUENCE).store(2, Release);
        assert_eq!(pull(&a), Ok(Some(())));
        assert_eq!(pull(&b), Ok(Some(())));
        assert_eq!(pull(&b), Ok(None));
    }
}
