//! FiveM's DUI (`CreateDui`): a page with a browser of its own, drawn nowhere on the screen, whose picture vimp.dll
//! puts in a texture of the game (client/dui_surface.h, client/page_texture.h).
//!
//! Each DUI is a WebView2 window like the resource pages' in in-game mode: off every monitor, never activated,
//! captured with Windows.Graphics.Capture into shared memory (nui_surface.rs). It shares nothing with the pages over
//! the screen but the resources' files, so it shows any size and cuts no hole in them.
//!
//! What it shows is one of two:
//! - a page of a resource (`nui://<resource>/<file>`, `https://cfx-nui-<resource>/<file>`): an iframe of the same root
//!   page as the resource pages, so callbacks (`fetch('https://<resource>/<name>')`) and messages work alike;
//! - any other address (`https:`, `http:`, `data:`, `about:blank`): the top page of the browser, as in FiveM, because
//!   many sites refuse to be in an iframe. Nothing of ours is in it: messages reach it as a `message` event, and
//!   what it posts to this program is ignored.
//!
//! A DUI never asks the player anything and never leaves the texture: no microphone, camera or location, no screen
//! capture, no dialogs, downloads, popups or links to the browser.
use super::*;

/// At once (client/page_texture.h, kDuiSlots): each is a browser page of its own, about 50 to 100 MB.
pub const MAX: usize = 8;
pub const MIN_SIDE: u32 = 16;
pub const MAX_SIDE: u32 = 4096;
/// Messages kept for a page that is still loading.
const MAX_QUEUED: usize = 256;
/// The least time between two pictures, in 100 ns: 16 ms. A screen in the world gets 30 a second by default.
const PICTURE_INTERVAL_100NS: i64 = 160_000;
const ROOT_URL: &str = "http://nui.localhost/";
const BAD_ADDRESS: &str = "its address is not a resource's page, https, http or data";
const OWN_NETWORK: &str = "its address is on the player's own PC or network";

/// What an address given to `CreateDui` or `SetDuiUrl` shows.
#[derive(Debug, PartialEq, Eq)]
pub enum Target {
    /// A resource's page: its name and address, in its own origin.
    Page { res: String, url: String },
    /// The top page of the browser.
    Web(String),
}

pub fn target(url: &str) -> Option<Target> {
    let url = url.trim();
    if url.is_empty() {
        return Some(Target::Web("about:blank".into()));
    }
    if url.chars().any(char::is_control) {
        return None;
    }
    let (scheme, rest) = url.split_once(':')?;
    let scheme = scheme.to_ascii_lowercase();
    if scheme != "data" && url.len() > 8192 {
        return None;
    }
    let cfx = match scheme.as_str() {
        "nui" => Some(format!("https://{CFX_HOST_PREFIX}{}", rest.strip_prefix("//")?)),
        "https" => Some(format!("https:{rest}")),
        _ => None,
    };
    if let Some(cfx) = cfx {
        if let Some((res, path)) = parse_cfx_url(&cfx) {
            return valid_file_path(&path).then_some(Target::Page { res, url: cfx });
        }
        if scheme == "nui" {
            return None;
        }
    }
    match scheme.as_str() {
        "https" | "http" => {
            let host = rest.strip_prefix("//")?.split(['/', '?', '#']).next()?;
            // Not the pages' own root, which has our bridge, nor the player's own pages.
            (!host.is_empty() && !is_own_page(url)).then(|| Target::Web(url.to_string()))
        }
        "data" => (url.len() <= 2 * 1024 * 1024).then(|| Target::Web(url.to_string())),
        "about" => (rest.eq_ignore_ascii_case("blank")).then(|| Target::Web("about:blank".into())),
        _ => None,
    }
}

/// Whether `url`, as the browser writes it, is on the player's own PC or network. Chromium asks before a page fetches
/// from there, but not before a whole DUI goes there (`SetDuiUrl`, a redirect), so that is refused here. A name that
/// only leads there is not known from the address.
fn on_own_network(url: &str) -> bool {
    use std::net::IpAddr;
    let url = url.trim().to_ascii_lowercase();
    let Some(rest) = url.strip_prefix("http://").or_else(|| url.strip_prefix("https://")) else { return false };
    let host = rest.split(['/', '\\', '?', '#']).next().unwrap_or("");
    let host = host.rsplit('@').next().unwrap_or("");
    let host = match host.strip_prefix('[') {
        Some(v6) => v6.split(']').next().unwrap_or(""),
        None => host.split(':').next().unwrap_or(""),
    };
    if host == "localhost" || host.ends_with(".localhost") {
        return true;
    }
    match host.parse::<IpAddr>().map(|ip| ip.to_canonical()) {
        Ok(IpAddr::V4(ip)) => {
            let [a, b, ..] = ip.octets();
            ip.is_loopback() || ip.is_private() || ip.is_link_local() || a == 0 || (a == 100 && (64..128).contains(&b))
        }
        Ok(IpAddr::V6(ip)) => ip.is_loopback() || ip.is_unspecified() || matches!(ip.segments()[0], 0xfc00..=0xfdff | 0xfe80..=0xfebf),
        Err(_) => false,
    }
}

/// The scale a page of `w` x `h` is drawn at so that its window fits Windows' largest (`max_w` x `max_h`, about the
/// size of all the monitors together): the page still sees the size asked for.
pub fn fit(w: u32, h: u32, max_w: i32, max_h: i32) -> f64 {
    let side = |n: u32, max: i32| if max > 0 { f64::from(max) / f64::from(n) } else { 1.0 };
    side(w, max_w).min(side(h, max_h)).min(1.0)
}

/// `scale` as WebView2's rasterization scale, which stops at 0.5, and the page's zoom for the rest. The mouse's places
/// stay the page's own: the DevTools protocol counts both.
fn split_scale(scale: f64) -> (f64, f64) {
    let raster = scale.max(0.5);
    (raster, scale / raster)
}

/// FiveM's names of the mouse buttons, as numbers of the DevTools protocol's `buttons` too.
fn button(name: &str) -> Option<(u32, &'static str, u32)> {
    match name.to_ascii_lowercase().as_str() {
        "left" => Some((0, "left", 1)),
        "right" => Some((1, "right", 2)),
        "middle" => Some((2, "middle", 4)),
        _ => None,
    }
}

/// The mouse a script moves over a DUI (`SendDuiMouse...`), as DevTools protocol events. Its places are in the page's
/// pixels.
#[derive(Default)]
pub struct Mouse {
    x: i32,
    y: i32,
    held: u32,
    clicks: crate::nui_surface::Clicks,
}

impl Mouse {
    /// `kind`: `move` (x, y), `down` / `up` (a button's name) or `wheel` (deltaY, deltaX; up and left are positive, as
    /// FiveM's Chromium takes them).
    pub fn event(&mut self, kind: &str, a: &str, b: &str, now_ms: u64) -> Option<String> {
        let num = |s: &str| s.parse::<f64>().ok().filter(|v| v.is_finite()).map(|v| v.clamp(-100_000.0, 100_000.0) as i32);
        let (x, y) = (self.x, self.y);
        match kind {
            "move" => {
                (self.x, self.y) = (num(a)?, num(b)?);
                Some(format!(r#"{{"type":"mouseMoved","x":{},"y":{},"button":"{}","buttons":{}}}"#, self.x, self.y, crate::nui_surface::held_button(self.held), self.held))
            }
            "down" => {
                let (n, name, bit) = button(a)?;
                self.held |= bit;
                let count = self.clicks.press(n, x, y, now_ms, 500, 4);
                Some(format!(r#"{{"type":"mousePressed","x":{x},"y":{y},"button":"{name}","buttons":{},"clickCount":{count}}}"#, self.held))
            }
            "up" => {
                let (_, name, bit) = button(a)?;
                self.held &= !bit;
                let count = self.clicks.count().max(1);
                Some(format!(r#"{{"type":"mouseReleased","x":{x},"y":{y},"button":"{name}","buttons":{},"clickCount":{count}}}"#, self.held))
            }
            "wheel" => {
                let (dy, dx) = (num(a)?, num(b)?);
                Some(format!(r#"{{"type":"mouseWheel","x":{x},"y":{y},"deltaX":{},"deltaY":{},"buttons":{}}}"#, -dx, -dy, self.held))
            }
            _ => None,
        }
    }
}

/// The callbacks the DUIs' pages wait for. Each root page counts its calls from 1, and so does the resource pages'
/// root: vimp.dll gets a number of its own for a DUI's, from the upper half of theirs.
#[derive(Default)]
struct Calls {
    next: u32,
    pending: HashMap<u32, (u32, String, std::time::Instant)>,
}

impl Calls {
    fn add(&mut self, dui: u32, local: &str) -> u32 {
        // The pages give up after 30 s (ROOT): what was never answered goes then.
        self.pending.retain(|_, c| c.2.elapsed() < Duration::from_secs(35));
        loop {
            self.next = (self.next.wrapping_add(1) & 0x3fff_ffff) | 0x4000_0000;
            if !self.pending.contains_key(&self.next) {
                break;
            }
        }
        self.pending.insert(self.next, (dui, local.to_string(), std::time::Instant::now()));
        self.next
    }
    fn take(&mut self, id: u32) -> Option<(u32, String)> {
        self.pending.remove(&id).map(|(dui, local, _)| (dui, local))
    }
}

struct Dui {
    window: tao::window::Window,
    webview: wry::WebView,
    capture: Option<crate::nui_surface::Capture>,
    size: PhysicalSize<u32>,
    /// The resource whose page shows ("" while the browser's top page is another address).
    res: String,
    /// The page to open in the root page once it is ready.
    page: Option<(String, String)>,
    root_ready: bool,
    web_ready: bool,
    queued: Vec<String>,
    mouse: Mouse,
}

/// The DUIs open, by the number vimp.dll gave each.
pub struct Duis {
    open: HashMap<u32, Dui>,
    calls: Rc<RefCell<Calls>>,
    files: ResourceStore,
    native: Rc<RefCell<NativeCalls>>,
    writer: Arc<Mutex<TcpStream>>,
    proxy: tao::event_loop::EventLoopProxy<Ev>,
    event: Option<(Arc<crate::nui_surface::Event>, String)>,
    /// The resource pages' browser arguments: WebView2 refuses others in the same data folder.
    browser_args: Option<String>,
    /// Off in cli/tests/nui_dui.rs: GitHub's Windows machines cannot capture a window.
    pub pictures: bool,
    opened: u32,
    started: std::time::Instant,
}

impl Duis {
    pub fn new(
        files: ResourceStore,
        native: Rc<RefCell<NativeCalls>>,
        writer: Arc<Mutex<TcpStream>>,
        proxy: tao::event_loop::EventLoopProxy<Ev>,
        browser_args: Option<String>,
    ) -> Self {
        Duis {
            open: HashMap::new(),
            calls: Rc::default(),
            files,
            native,
            writer,
            proxy,
            event: None,
            browser_args,
            pictures: true,
            opened: 0,
            started: std::time::Instant::now(),
        }
    }

    /// Whether the player's own network is closed to DUIs: not on a server that is on it.
    fn asks(&self) -> bool {
        self.browser_args.as_ref().is_some_and(|a| a.contains(super::ASK_LOCAL_NETWORK))
    }

    /// Where an address leads, or why a DUI may not go there. The own network is looked at here and not only in the
    /// navigation handler: WebView2 has already sent the request when it asks about a navigation.
    fn aim(&self, url: &str) -> Result<Target, &'static str> {
        match target(url) {
            None => Err(BAD_ADDRESS),
            Some(Target::Web(url)) if self.asks() && on_own_network(&url) => Err(OWN_NETWORK),
            Some(to) => Ok(to),
        }
    }

    /// vimp.dll says it in vimp.log, and the DUI is not available.
    fn failed(&self, id: u32, why: &str) {
        eprintln!("vimp nui: dui {id}: {why}");
        send(&self.writer, FROM_DUI_FAILED, &[id.to_string().as_bytes(), why.as_bytes()]);
    }

    pub fn create(&mut self, at: &tao::event_loop::EventLoopWindowTarget<Ev>, web: &mut WebContext, id: u32, url: &str, w: u32, h: u32) {
        if self.open.contains_key(&id) || self.open.len() >= MAX {
            return self.failed(id, "too many at once");
        }
        if !(MIN_SIDE..=MAX_SIDE).contains(&w) || !(MIN_SIDE..=MAX_SIDE).contains(&h) {
            return self.failed(id, "its size is out of range");
        }
        let to = match self.aim(url) {
            Ok(to) => to,
            Err(why) => return self.failed(id, why),
        };
        match self.build(at, web, id, to, w, h) {
            Ok(dui) => {
                self.open.insert(id, dui);
            }
            Err(e) => self.failed(id, &e),
        }
    }

    fn build(&mut self, at: &tao::event_loop::EventLoopWindowTarget<Ev>, web: &mut WebContext, id: u32, to: Target, w: u32, h: u32) -> Result<Dui, String> {
        const SM_CXMAXTRACK: i32 = 59;
        const SM_CYMAXTRACK: i32 = 60;
        let scale = fit(w, h, unsafe { GetSystemMetrics(SM_CXMAXTRACK) }, unsafe { GetSystemMetrics(SM_CYMAXTRACK) });
        let px = |n: u32| ((f64::from(n) * scale).round() as u32).max(1);
        let size = PhysicalSize::new(px(w), px(h));
        let window = WindowBuilder::new()
            .with_title("VI:MP screen")
            .with_decorations(false)
            .with_transparent(true)
            .with_resizable(false)
            .with_focused(false)
            .with_focusable(false)
            .with_skip_taskbar(true)
            .with_undecorated_shadow(false)
            .with_visible(false)
            .with_position(PhysicalPosition::new(off_screen_x(), 0))
            .with_inner_size(size)
            .build(at)
            .map_err(|e| format!("cannot open its window: {e}"))?;
        click_through(&window, true);
        set_no_activate(window.hwnd() as isize, true);

        let (first, res, page) = match to {
            Target::Page { res, url } => (ROOT_URL.to_string(), res.clone(), Some((res, url))),
            Target::Web(url) => (url, String::new(), None),
        };
        let served = self.files.clone();
        let asks = self.asks();
        let (calls, writer, proxy, load_proxy) = (self.calls.clone(), self.writer.clone(), self.proxy.clone(), self.proxy.clone());
        let builder = WebViewBuilder::new_with_web_context(web)
            .with_transparent(true)
            .with_focused(false)
            .with_custom_protocol("nui".into(), move |_id, req| serve(&served, req))
            .with_ipc_handler(move |req: Request<String>| {
                // Only our root page: any other top page is a site the resource chose.
                if !from_root(&req.uri().to_string()) {
                    return;
                }
                match parse_ipc(req.body()) {
                    Some(IpcMsg::RootReady) => {
                        let _ = proxy.send_event(Ev::DuiReady(id, true));
                    }
                    Some(IpcMsg::Call { id: local, res, name, body, metadata }) => {
                        if !valid_resource_name(&res) {
                            return;
                        }
                        let global = calls.borrow_mut().add(id, &local).to_string();
                        let mut fields = vec![res.as_bytes(), name.as_bytes(), body.as_bytes(), global.as_bytes()];
                        if let Some(ref metadata) = metadata {
                            fields.push(metadata.as_bytes());
                        }
                        send(&writer, FROM_CALL, &fields);
                    }
                    Some(IpcMsg::OpenUrl { .. }) | None => {}
                    Some(_) => handle_ipc(&writer, &proxy, None, req.body()),
                }
            })
            .with_new_window_req_handler(|_url, _features| wry::NewWindowResponse::Deny)
            .with_download_started_handler(|_url, _path| false)
            .with_navigation_handler(move |url| {
                if from_root(&url) {
                    return true;
                }
                if asks && on_own_network(&url) {
                    eprintln!("vimp nui: a DUI may not open the player's own network: {:?}", url.chars().take(200).collect::<String>());
                    return false;
                }
                matches!(target(&url), Some(Target::Web(_)))
            })
            .with_on_page_load_handler(move |event, url| {
                if matches!(event, wry::PageLoadEvent::Finished) && !from_root(&url) && url != "about:blank" {
                    let _ = load_proxy.send_event(Ev::DuiReady(id, false));
                }
            })
            .with_url(first);
        let builder = if let Some(args) = &self.browser_args {
            use wry::WebViewBuilderExtWindows;
            builder.with_additional_browser_args(args)
        } else {
            builder
        };
        let webview = builder.build(&window).map_err(|e| format!("cannot start its browser: {e}"))?;
        install_cfx_nui_protocol(&webview, self.files.clone(), self.native.clone(), self.writer.clone());
        game_like(&webview);
        ask_nothing(&webview).map_err(|e| format!("cannot turn its permissions off: {e}"))?;
        let (raster, zoom) = split_scale(scale);
        set_page_scale(&webview, raster);
        webview.zoom(zoom).map_err(|e| format!("cannot set its zoom: {e}"))?;
        cdp(&webview, "Emulation.setFocusEmulationEnabled", r#"{"enabled":true}"#);
        unsafe { ShowWindow(window.hwnd() as isize, SW_SHOWNOACTIVATE) };

        let mut capture = None;
        if self.pictures {
            if self.event.is_none() {
                let name = format!("Local\\vimp-dui-frame-{}", std::process::id());
                self.event = Some((Arc::new(crate::nui_surface::Event::create(&name)?), name));
            }
            let (event, event_name) = self.event.clone().expect("made above");
            self.opened += 1;
            let (w_surface, w_log) = (self.writer.clone(), self.writer.clone());
            let c = crate::nui_surface::Capture::start(
                window.hwnd() as isize,
                format!("Local\\vimp-dui-{}-{}", std::process::id(), self.opened),
                event,
                PICTURE_INTERVAL_100NS,
                move |a: crate::nui_surface::Announce| {
                    let (id, wd, ht) = (id.to_string(), a.width.to_string(), a.height.to_string());
                    send(&w_surface, FROM_DUI_SURFACE, &[id.as_bytes(), a.section.as_bytes(), wd.as_bytes(), ht.as_bytes(), event_name.as_bytes()]);
                },
                move |m: String| send(&w_log, FROM_LOG, &[b"dui", m.as_bytes()]),
            )
            .map_err(|e| format!("cannot capture its picture: {e}"))?;
            capture = Some(c);
        }
        Ok(Dui {
            window,
            webview,
            capture,
            size,
            res,
            page,
            root_ready: false,
            web_ready: false,
            queued: Vec::new(),
            mouse: Mouse::default(),
        })
    }

    /// `CreateDui`'s address, or `SetDuiUrl`'s.
    pub fn navigate(&mut self, id: u32, url: &str) {
        let to = match self.aim(url) {
            Ok(to) => to,
            Err(why) => return self.failed(id, why),
        };
        let Some(d) = self.open.get_mut(&id) else { return };
        d.queued.clear();
        d.web_ready = false;
        match to {
            Target::Page { res, url } => {
                if !d.res.is_empty() && d.res != res && d.root_ready {
                    post_webview_msg(&d.webview, &RootMsg::plain(format!(r#"{{"t":"drop","res":{}}}"#, js_str(&d.res))));
                }
                let root_shows = !d.res.is_empty();
                d.res = res.clone();
                d.page = Some((res, url));
                if root_shows {
                    self.open_page(id); // now, or when the root page says it is ready
                } else {
                    d.root_ready = false;
                    let _ = d.webview.load_url(ROOT_URL);
                }
            }
            Target::Web(url) => {
                d.res.clear();
                d.page = None;
                d.root_ready = false;
                let _ = d.webview.load_url(&url);
            }
        }
    }

    fn open_page(&mut self, id: u32) {
        let Some(d) = self.open.get_mut(&id).filter(|d| d.root_ready) else { return };
        let Some((res, url)) = d.page.take() else { return };
        let post = |json: String| post_webview_msg(&d.webview, &RootMsg::plain(json));
        post(format!(r#"{{"t":"page","res":{},"url":{},"origin":{}}}"#, js_str(&res), js_str(&url), js_str(&cfx_origin(&res))));
        // The page takes the mouse (SendDuiMouse...): a frame of the root page without the focus lets it through.
        post(format!(r#"{{"t":"focus","res":{},"kb":false,"cursor":true}}"#, js_str(&res)));
        for m in d.queued.drain(..) {
            post_webview_msg(&d.webview, &RootMsg::with_raw_data("msg", "res", &res, &m));
        }
    }

    /// The root page (`root`) or another top page has loaded.
    pub fn ready(&mut self, id: u32, root: bool) {
        let Some(d) = self.open.get_mut(&id) else { return };
        if root != !d.res.is_empty() {
            return; // of the address before
        }
        if root {
            d.root_ready = true;
            let routes = self.native.borrow().routes.clone();
            for (res, names) in routes.lock().unwrap().iter() {
                for name in names {
                    post_webview_msg(&d.webview, &RootMsg::plain(raw_route_json(res, name, true)));
                }
            }
            self.open_page(id);
        } else {
            d.web_ready = true;
            for m in std::mem::take(&mut d.queued) {
                post_to_web(&d.webview, &m);
            }
        }
    }

    /// `SendDuiMessage`: a `message` event of the page.
    pub fn message(&mut self, id: u32, json: &str) {
        let Some(d) = self.open.get_mut(&id) else { return };
        if !d.res.is_empty() && d.root_ready && d.page.is_none() {
            post_webview_msg(&d.webview, &RootMsg::with_raw_data("msg", "res", &d.res, json));
        } else if d.res.is_empty() && d.web_ready {
            post_to_web(&d.webview, json);
        } else {
            if d.queued.len() >= MAX_QUEUED {
                d.queued.remove(0);
            }
            d.queued.push(json.to_string());
        }
    }

    pub fn mouse(&mut self, id: u32, kind: &str, a: &str, b: &str) {
        let now = self.started.elapsed().as_millis() as u64;
        let Some(d) = self.open.get_mut(&id) else { return };
        if let Some(params) = d.mouse.event(kind, a, b, now) {
            cdp(&d.webview, "Input.dispatchMouseEvent", &params);
        }
    }

    /// A callback's answer. False: it is not a DUI's.
    pub fn reply(&mut self, id: u32, json: impl FnOnce(&str) -> String) -> bool {
        let Some((dui, local)) = self.calls.borrow_mut().take(id) else { return false };
        if let Some(d) = self.open.get(&dui).filter(|d| d.root_ready) {
            post_webview_msg(&d.webview, &RootMsg::plain(json(&local)));
        }
        true
    }

    pub fn raw_route(&self, json: &str) {
        for d in self.open.values().filter(|d| d.root_ready) {
            post_webview_msg(&d.webview, &RootMsg::plain(json.to_string()));
        }
    }

    pub fn destroy(&mut self, id: u32) {
        if let Some(mut d) = self.open.remove(&id) {
            d.capture = None; // before its window goes
        }
    }

    /// Windows resizes a window when the scale of the monitor nearest to it changes: back to its size.
    pub fn tick(&self) {
        for d in self.open.values() {
            if d.window.inner_size() != d.size {
                d.window.set_inner_size(d.size);
            }
        }
    }
}

fn from_root(url: &str) -> bool {
    url.to_ascii_lowercase().starts_with(ROOT_URL)
}

/// As FiveM does in a DUI: `window.postMessage`. The JSON goes in as a string the page's own parser reads, so what is
/// not JSON is never run as script on a site.
fn post_to_web(webview: &wry::WebView, json: &str) {
    let _ = webview.evaluate_script(&format!("try{{window.postMessage(JSON.parse({}),'*')}}catch(e){{}}", js_str(json)));
}

/// Nobody sees a DUI's window, so nothing in it may wait for an answer: every permission and screen capture is
/// refused, and alert, confirm and prompt return at once.
fn ask_nothing(webview: &wry::WebView) -> windows_core::Result<()> {
    use webview2_com::Microsoft::Web::WebView2::Win32::{ICoreWebView2_27, COREWEBVIEW2_PERMISSION_STATE_DENY};
    use webview2_com::{PermissionRequestedEventHandler, ScreenCaptureStartingEventHandler};
    use windows_core::Interface;
    use wry::WebViewExtWindows;
    unsafe {
        let core = webview.controller().CoreWebView2()?;
        core.Settings()?.SetAreDefaultScriptDialogsEnabled(false)?;
        let mut token = 0i64;
        core.add_PermissionRequested(
            &PermissionRequestedEventHandler::create(Box::new(|_, args| match args {
                Some(args) => {
                    let mut kind = Default::default();
                    args.PermissionKind(&mut kind)?;
                    eprintln!("vimp nui: a DUI was refused WebView2's permission {}", kind.0);
                    args.SetState(COREWEBVIEW2_PERMISSION_STATE_DENY)
                }
                None => Ok(()),
            })),
            &mut token,
        )?;
        // Not in an older WebView2 runtime, which asks through the permission above.
        if let Ok(core) = core.cast::<ICoreWebView2_27>() {
            core.add_ScreenCaptureStarting(
                &ScreenCaptureStartingEventHandler::create(Box::new(|_, args| match args {
                    Some(args) => args.SetCancel(true),
                    None => Ok(()),
                })),
                &mut token,
            )?;
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn page(res: &str, url: &str) -> Option<Target> {
        Some(Target::Page { res: res.into(), url: url.into() })
    }
    fn web(url: &str) -> Option<Target> {
        Some(Target::Web(url.into()))
    }

    #[test]
    fn the_players_own_network_is_known_by_its_address() {
        for own in ["http://127.0.0.1:8080/x", " HTTP://LocalHost:80", "http://127.0.0.1\\x", "http://localhost/", "http://a.localhost/", "http://192.168.1.1/?a", "https://10.0.0.5/",
                    "http://172.16.0.1/", "http://169.254.1.1/", "http://100.64.0.1/", "http://0.0.0.0/", "http://u:p@127.0.0.1/", "http://[::1]:80/",
                    "http://[fd12::1]/", "http://[fe80::1]/", "http://[::ffff:7f00:1]/"] {
            assert!(on_own_network(own), "{own}");
        }
        for far in ["https://vimp.app/127.0.0.1", "http://8.8.8.8/", "http://172.32.0.1/", "http://127.0.0.1.example.com/", "http://127.0.0.1@example.com/",
                    "http://[2606:4700::1]/", "about:blank", "data:text/html,http://127.0.0.1/"] {
            assert!(!on_own_network(far), "{far}");
        }
    }

    #[test]
    fn a_resources_page_keeps_its_own_origin() {
        assert_eq!(target("nui://tv/html/index.html?ch=2#a"), page("tv", "https://cfx-nui-tv/html/index.html?ch=2#a"));
        assert_eq!(target("https://cfx-nui-tv/index.html"), page("tv", "https://cfx-nui-tv/index.html"));
        assert_eq!(target("NUI://TV/index.html"), page("tv", "https://cfx-nui-TV/index.html"));
        assert_eq!(target("nui://tv/../secret.html"), None);
        assert_eq!(target("nui://bad name/index.html"), None);
        assert_eq!(target("nui:tv"), None);
    }

    #[test]
    fn other_addresses_are_the_top_page() {
        assert_eq!(target("https://www.youtube.com/watch?v=1"), web("https://www.youtube.com/watch?v=1"));
        assert_eq!(target("http://192.0.2.1:8080/x"), web("http://192.0.2.1:8080/x"));
        assert_eq!(target("data:text/html,<b>hi</b>"), web("data:text/html,<b>hi</b>"));
        assert_eq!(target(""), web("about:blank"));
        assert_eq!(target("about:blank"), web("about:blank"));
        for bad in [
            "file:///C:/x.html", "javascript:alert(1)", "edge://settings", "https://", "http:x", "index.html", "about:gpu",
            "http://nui.localhost/", "http://personal.localhost/x/y.html", "https://a\n.b/",
        ] {
            assert_eq!(target(bad), None, "{bad}");
        }
    }

    #[test]
    fn only_the_root_page_is_ours() {
        assert!(from_root("http://nui.localhost/"));
        assert!(!from_root("http://nui.localhost.example/"));
        assert!(!from_root("https://example.org/?http://nui.localhost/"));
    }

    #[test]
    fn a_page_larger_than_the_monitors_is_drawn_smaller() {
        assert_eq!(fit(1280, 720, 1940, 1100), 1.0);
        assert_eq!(fit(1000, 2200, 1940, 1100), 0.5);
        assert_eq!(fit(1280, 720, 0, 0), 1.0);
    }

    #[test]
    fn the_scripts_mouse_becomes_mouse_events() {
        let mut m = Mouse::default();
        assert_eq!(m.event("move", "10", "20.7", 0).unwrap(), r#"{"type":"mouseMoved","x":10,"y":20,"button":"none","buttons":0}"#);
        assert_eq!(
            m.event("down", "left", "", 0).unwrap(),
            r#"{"type":"mousePressed","x":10,"y":20,"button":"left","buttons":1,"clickCount":1}"#
        );
        assert!(m.event("move", "11", "20", 1).unwrap().contains(r#""buttons":1"#));
        assert!(m.event("up", "LEFT", "", 2).unwrap().contains(r#""type":"mouseReleased","x":11,"y":20,"button":"left","buttons":0"#));
        assert!(m.event("down", "left", "", 100).unwrap().contains(r#""clickCount":2"#));
        // FiveM: a positive deltaY scrolls up; the DevTools protocol: down.
        assert!(m.event("wheel", "120", "0", 200).unwrap().contains(r#""deltaY":-120"#));
        assert_eq!(m.event("move", "NaN", "1", 0), None);
        assert_eq!(m.event("down", "fourth", "", 0), None);
    }

    #[test]
    fn a_small_scale_is_part_zoom() {
        assert_eq!(split_scale(1.0), (1.0, 1.0));
        assert_eq!(split_scale(0.5), (0.5, 1.0));
        assert_eq!(split_scale(0.25), (0.5, 0.5));
    }

    #[test]
    fn calls_get_numbers_apart_from_the_pages_and_the_raw_ones() {
        let mut c = Calls::default();
        let (a, b) = (c.add(1, "1"), c.add(2, "1"));
        assert_ne!(a, b);
        for id in [a, b] {
            assert_eq!(id >> 30, 1, "neither a raw call's number (the top bit) nor one a page's root reaches");
        }
        assert_eq!(c.take(b), Some((2, "1".into())));
        assert_eq!(c.take(b), None);
        assert_eq!(c.take(a), Some((1, "1".into())));
    }
}
