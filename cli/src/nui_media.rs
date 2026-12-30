//! The microphone and the webcam for resource pages (`getUserMedia`). The browser asks here (WebView2's
//! `PermissionRequested` of the resource's own iframe, CEF's `OnRequestMediaAccessPermission`), vimp.dll asks the
//! player (client/nui_media.h) and its answer completes the request. Nothing is kept in the browser's profile, so every
//! `getUserMedia` comes through here and a permission taken back counts at once.
//! Pages outside a resource's iframe (the root, the player's own pages) are refused, and so is every screen capture.
//!
//! The player's own PC and network go the same way: with ASK_LOCAL_NETWORK (nui.rs) Chromium asks for them as for a
//! device, one permission for the PC and one for the network, which are one question to the player.
//!
//! What is in use goes to vimp.dll for the sign on the screen. For the microphone Windows says it (a capture session of
//! one of the browser's processes), whatever the page claims. For the webcam it is lit from the permission until the
//! page's script (nui_media.js) says its tracks ended.
use super::{js_str, send, valid_resource_name, RootMsg, FROM_MEDIA_ASK, FROM_MEDIA_LIVE};
use std::cell::RefCell;
use std::collections::HashMap;
use std::net::TcpStream;
use std::rc::Rc;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};
use webview2_com::Microsoft::Web::WebView2::Win32::{
    ICoreWebView2Deferral, ICoreWebView2Environment8, ICoreWebView2Frame3, ICoreWebView2PermissionRequestedEventArgs2,
    ICoreWebView2PermissionRequestedEventArgs3, ICoreWebView2_2, ICoreWebView2_27, ICoreWebView2_4,
    COREWEBVIEW2_PERMISSION_KIND, COREWEBVIEW2_PERMISSION_KIND_CAMERA, COREWEBVIEW2_PERMISSION_KIND_MICROPHONE,
    COREWEBVIEW2_PERMISSION_STATE_ALLOW, COREWEBVIEW2_PERMISSION_STATE_DENY,
};
use webview2_com::{
    take_pwstr, FrameCreatedEventHandler, FramePermissionRequestedEventHandler, PermissionRequestedEventHandler,
    ScreenCaptureStartingEventHandler,
};
use windows_core::{Interface, PWSTR};
use wry::WebViewExtWindows;

/// `name` of a resource's iframe, read when WebView2 makes the frame (before any script of the page runs).
pub(super) const FRAME_NAME: &str = "vimp-res:";
/// vimp.dll answers "no" after a minute without the player's answer; past this it is not going to answer.
const ANSWER_WAIT: Duration = Duration::from_secs(90);
/// How long Windows may take to show the microphone open after the permission, and to close it after a stop.
const SETTLE: Duration = Duration::from_secs(2);

/// Chromium's loopback and local network permissions as WebView2 159 numbers them; its SDK has no names for them yet.
const LOCAL_NETWORK: [i32; 2] = [14, 15];

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(super) enum Kind {
    Mic,
    Cam,
    Net,
}

impl Kind {
    fn of(kind: COREWEBVIEW2_PERMISSION_KIND) -> Option<Kind> {
        match kind {
            COREWEBVIEW2_PERMISSION_KIND_MICROPHONE => Some(Kind::Mic),
            COREWEBVIEW2_PERMISSION_KIND_CAMERA => Some(Kind::Cam),
            k if LOCAL_NETWORK.contains(&k.0) => Some(Kind::Net),
            _ => None,
        }
    }

    pub(super) fn parse(s: &str) -> Option<Kind> {
        match s {
            "mic" => Some(Kind::Mic),
            "cam" => Some(Kind::Cam),
            "net" => Some(Kind::Net),
            _ => None,
        }
    }

    fn word(self) -> &'static str {
        match self {
            Kind::Mic => "mic",
            Kind::Cam => "cam",
            Kind::Net => "net",
        }
    }
}

/// One resource page's use of the devices since it opened.
#[derive(Default)]
struct Use {
    mic: Option<Instant>, // allowed since
    cam: bool,            // allowed
    net: bool,            // allowed
    mic_on: bool,         // the page's word: it has a running track
    cam_on: bool,
    stopped: Option<Instant>, // the player took the microphone back
    said: (bool, bool),       // what vimp.dll was told last
}

#[derive(Default)]
struct Uses {
    pages: HashMap<String, Use>,
    /// Whether Windows sees a microphone open in WebView2's processes (None: it could not be asked).
    open: Option<bool>,
}

impl Uses {
    fn allowed(&mut self, res: &str, kind: Kind, now: Instant) {
        let u = self.pages.entry(res.into()).or_default();
        match kind {
            Kind::Mic => {
                u.mic = Some(now);
                u.mic_on = true;
                u.stopped = None;
            }
            Kind::Cam => {
                u.cam = true;
                u.cam_on = true;
            }
            Kind::Net => u.net = true,
        }
    }

    fn report(&mut self, res: &str, mic: bool, cam: bool) {
        if let Some(u) = self.pages.get_mut(res) {
            u.mic_on = mic && u.mic.is_some();
            u.cam_on = cam && u.cam;
        }
    }

    fn mic_live(&self, res: &str, now: Instant) -> bool {
        let Some(u) = self.pages.get(res) else { return false };
        let Some(since) = u.mic else { return false };
        match self.open {
            Some(true) => u.mic_on || !self.pages.values().any(|p| p.mic_on),
            Some(false) => u.mic_on && now.duration_since(since) < SETTLE,
            None => u.mic_on,
        }
    }

    /// The pages whose state changed since the last call: (resource, microphone, webcam).
    fn changes(&mut self, now: Instant) -> Vec<(String, bool, bool)> {
        let live: Vec<_> = self.pages.iter().map(|(r, u)| (r.clone(), self.mic_live(r, now), u.cam_on)).collect();
        live.into_iter()
            .filter(|(r, mic, cam)| {
                let u = self.pages.get_mut(r).unwrap();
                std::mem::replace(&mut u.said, (*mic, *cam)) != (*mic, *cam)
            })
            .collect()
    }

    /// The pages told to stop the microphone that still hold it.
    fn defiant(&self, now: Instant) -> Vec<String> {
        let late = |u: &Use| u.stopped.is_some_and(|t| now.duration_since(t) >= SETTLE);
        self.pages.iter().filter(|(r, u)| late(u) && self.mic_live(r, now)).map(|(r, _)| r.clone()).collect()
    }
}

struct Pending {
    how: How,
    res: String,
    kind: Kind,
    since: Instant,
}

/// What completes a request.
enum How {
    WebView2 { args: ICoreWebView2PermissionRequestedEventArgs2, deferral: ICoreWebView2Deferral },
    /// One of CEF's requests (in `State::cef`): it may want both devices, asked one after the other.
    Cef(u32),
}

/// A CEF request: the devices still to ask, and those allowed so far (1 microphone, 2 webcam).
struct CefAsk {
    answer: super::cef::MediaAnswer,
    left: Vec<Kind>,
    allowed: u32,
}

struct State {
    writer: Arc<Mutex<TcpStream>>,
    next: u32,
    pending: HashMap<u32, Pending>,
    cef: HashMap<u32, CefAsk>,
    uses: Uses,
}

impl State {
    fn new(writer: Arc<Mutex<TcpStream>>) -> Rc<RefCell<State>> {
        Rc::new(RefCell::new(State { writer, next: 0, pending: HashMap::new(), cef: HashMap::new(), uses: Uses::default() }))
    }

    fn ask(&mut self, res: &str, kind: Kind, how: How) {
        self.next = self.next.wrapping_add(1);
        let id = self.next;
        self.pending.insert(id, Pending { how, res: res.into(), kind, since: Instant::now() });
        send(&self.writer, FROM_MEDIA_ASK, &[id.to_string().as_bytes(), res.as_bytes(), kind.word().as_bytes()]);
    }
}

pub(super) struct Media {
    state: Rc<RefCell<State>>,
    env: Option<ICoreWebView2Environment8>,
    /// CEF: the browser's processes are this process's children.
    cef: bool,
    looked: Instant,
}

fn request(state: &Rc<RefCell<State>>, res: &str, args: ICoreWebView2PermissionRequestedEventArgs2) -> windows_core::Result<()> {
    unsafe {
        let mut kind = COREWEBVIEW2_PERMISSION_KIND::default();
        args.PermissionKind(&mut kind)?;
        let Some(kind) = Kind::of(kind) else {
            eprintln!("vimp nui: [{res}] asks for WebView2's permission {}, which nobody answers", kind.0);
            return Ok(());
        };
        args.SetHandled(true)?;
        args.SetState(COREWEBVIEW2_PERMISSION_STATE_DENY)?;
        // A WebView2 that would keep the answer by itself could not be told "not any more": it stays refused.
        args.cast::<ICoreWebView2PermissionRequestedEventArgs3>()?.SetSavesInProfile(false)?;
        let deferral = args.GetDeferral()?;
        state.borrow_mut().ask(res, kind, How::WebView2 { args, deferral });
        Ok(())
    }
}

/// CEF's requests come through `Media::ask_cef`.
pub(super) fn cef(writer: Arc<Mutex<TcpStream>>) -> Media {
    Media { state: State::new(writer), env: None, cef: true, looked: Instant::now() }
}

pub(super) fn install(webview: &wry::WebView, writer: Arc<Mutex<TcpStream>>) -> Media {
    let state = State::new(writer);
    let frames = state.clone();
    let mut env = None;
    let result: windows_core::Result<()> = (|| unsafe {
        let core = webview.controller().CoreWebView2()?;
        let mut cookie = 0;
        // What no resource frame took: refused, never WebView2's own prompt (in a window nobody sees).
        core.add_PermissionRequested(
            &PermissionRequestedEventHandler::create(Box::new(|_, args| {
                let Some(args) = args else { return Ok(()) };
                let mut kind = COREWEBVIEW2_PERMISSION_KIND::default();
                args.PermissionKind(&mut kind)?;
                eprintln!("vimp nui: a page outside the resources asks for WebView2's permission {}", kind.0);
                if Kind::of(kind).is_some() {
                    args.SetState(COREWEBVIEW2_PERMISSION_STATE_DENY)?;
                }
                Ok(())
            })),
            &mut cookie,
        )?;
        // The screen: the iframes' permissions policy already refuses it; this is the second lock.
        if let Ok(core) = core.cast::<ICoreWebView2_27>() {
            core.add_ScreenCaptureStarting(
                &ScreenCaptureStartingEventHandler::create(Box::new(|_, args| {
                    let Some(args) = args else { return Ok(()) };
                    args.SetCancel(true)
                })),
                &mut cookie,
            )?;
        }
        env = core.cast::<ICoreWebView2_2>()?.Environment()?.cast().ok();
        core.cast::<ICoreWebView2_4>()?.add_FrameCreated(
            &FrameCreatedEventHandler::create(Box::new(move |_, args| {
                let Some(args) = args else { return Ok(()) };
                let frame = args.Frame()?;
                let mut name = PWSTR::null();
                frame.Name(&mut name)?;
                let name = take_pwstr(name);
                let Some(res) = name.strip_prefix(FRAME_NAME).filter(|r| valid_resource_name(r)) else {
                    return Ok(());
                };
                let (res, state) = (res.to_string(), frames.clone());
                let mut cookie = 0;
                frame.cast::<ICoreWebView2Frame3>()?.add_PermissionRequested(
                    &FramePermissionRequestedEventHandler::create(Box::new(move |_, args| match args {
                        Some(args) => request(&state, &res, args),
                        None => Ok(()),
                    })),
                    &mut cookie,
                )
            })),
            &mut cookie,
        )
    })();
    if let Err(e) = result {
        eprintln!("vimp nui: microphone and webcam unavailable to pages: {e}");
    }
    Media { state, env, cef: false, looked: Instant::now() }
}

impl Media {
    /// A request of CEF's: `name` and `origin` of the frame (a resource's own iframe only), the devices it wants.
    /// The screen never comes here (cef_host.cpp refuses it).
    pub(super) fn ask_cef(&self, name: &str, origin: &str, wanted: u32, answer: super::cef::MediaAnswer) {
        let res = name.strip_prefix(FRAME_NAME).filter(|r| valid_resource_name(r));
        let same = res.is_some_and(|r| origin.trim_end_matches('/').eq_ignore_ascii_case(&format!("https://cfx-nui-{r}")));
        let (Some(res), true, true) = (res, same, wanted != 0 && wanted & !3 == 0) else {
            return answer.give(0);
        };
        let mut left: Vec<Kind> = [(2, Kind::Cam), (1, Kind::Mic)].iter().filter(|(b, _)| wanted & b != 0).map(|(_, k)| *k).collect();
        let first = left.pop().unwrap();
        let mut st = self.state.borrow_mut();
        st.next = st.next.wrapping_add(1);
        let group = st.next;
        st.cef.insert(group, CefAsk { answer, left, allowed: 0 });
        st.ask(res, first, How::Cef(group));
    }

    /// The player's answer (or vimp.dll's, from what the player chose before).
    pub(super) fn answer(&self, id: u32, allow: bool) {
        let Some(p) = self.state.borrow_mut().pending.remove(&id) else { return };
        if allow {
            self.state.borrow_mut().uses.allowed(&p.res, p.kind, Instant::now());
        }
        match p.how {
            How::WebView2 { args, deferral } => {
                let state = if allow { COREWEBVIEW2_PERMISSION_STATE_ALLOW } else { COREWEBVIEW2_PERMISSION_STATE_DENY };
                // Not under the borrow: completing may bring the page's next request at once.
                if let Err(e) = unsafe { args.SetState(state).and(deferral.Complete()) } {
                    eprintln!("vimp nui: could not answer a permission request: {e}");
                }
            }
            How::Cef(group) => {
                let ask = self.state.borrow_mut().cef.remove(&group);
                if let Some(mut ask) = ask {
                    let bit = if p.kind == Kind::Mic { 1 } else { 2 };
                    if !allow {
                        ask.answer.give(0); // both or nothing: getUserMedia fails either way
                    } else if let Some(next) = ask.left.pop() {
                        ask.allowed |= bit;
                        let mut st = self.state.borrow_mut();
                        st.cef.insert(group, ask);
                        st.ask(&p.res, next, How::Cef(group));
                    } else {
                        ask.answer.give(ask.allowed | bit);
                    }
                }
            }
        }
        self.tell();
    }

    pub(super) fn drop_page(&self, res: &str) {
        let ids: Vec<u32> =
            self.state.borrow().pending.iter().filter(|(_, p)| p.res.eq_ignore_ascii_case(res)).map(|(id, _)| *id).collect();
        for id in ids {
            self.answer(id, false);
        }
        self.state.borrow_mut().uses.report(res, false, false);
        self.tell();
        self.state.borrow_mut().uses.pages.remove(res);
    }

    /// The page's own word on its tracks (nui_media.js).
    pub(super) fn report(&self, res: &str, mic: bool, cam: bool) {
        self.state.borrow_mut().uses.report(res, mic, cam);
        self.tell();
    }

    /// The player took a permission back. The page's script stops the microphone, and a page that still holds it is
    /// loaded again (`tick`). Nothing but the page can tell about the webcam, so that page is loaded again at once.
    pub(super) fn revoke(&self, res: &str, kind: Kind) -> Option<RootMsg> {
        let reload = {
            let mut st = self.state.borrow_mut();
            let u = st.uses.pages.get_mut(res)?;
            match kind {
                Kind::Cam if u.cam => true,
                Kind::Net if u.net => true, // a connection it holds ends with the page
                Kind::Mic if u.mic.is_some() => {
                    u.stopped = Some(Instant::now());
                    false
                }
                _ => return None,
            }
        };
        Some(if reload { self.reload(res) } else { RootMsg::plain(format!(r#"{{"t":"mediastop","res":{}}}"#, js_str(res))) })
    }

    fn reload(&self, res: &str) -> RootMsg {
        self.drop_page(res);
        RootMsg::plain(format!(r#"{{"t":"reload","res":{}}}"#, js_str(res)))
    }

    /// On every tick. Once a second while a page may use the microphone, `look` is handed WebView2's process ids to ask
    /// Windows with (`mic_open`, off this thread); its answer comes back through `opened`.
    pub(super) fn tick(&mut self, look: impl FnOnce(Vec<u32>)) {
        if self.looked.elapsed() < Duration::from_secs(1) {
            return;
        }
        self.looked = Instant::now();
        let late: Vec<u32> =
            self.state.borrow().pending.iter().filter(|(_, p)| p.since.elapsed() >= ANSWER_WAIT).map(|(id, _)| *id).collect();
        for id in late {
            self.answer(id, false);
        }
        if self.state.borrow().uses.pages.values().any(|u| u.mic.is_some()) {
            look(self.processes().unwrap_or_default());
        }
    }

    pub(super) fn opened(&self, open: Option<bool>) -> Vec<RootMsg> {
        self.state.borrow_mut().uses.open = open;
        self.tell();
        let defiant = self.state.borrow().uses.defiant(Instant::now());
        defiant.iter().map(|res| self.reload(res)).collect()
    }

    fn processes(&self) -> windows_core::Result<Vec<u32>> {
        if self.cef {
            return Ok(children());
        }
        let Some(env) = &self.env else { return Ok(Vec::new()) };
        unsafe {
            let list = env.GetProcessInfos()?;
            let mut n = 0;
            list.Count(&mut n)?;
            (0..n)
                .map(|i| {
                    let mut pid = 0;
                    list.GetValueAtIndex(i)?.ProcessId(&mut pid)?;
                    Ok(pid as u32)
                })
                .collect()
        }
    }

    fn tell(&self) {
        let mut st = self.state.borrow_mut();
        let bit = |on: bool| if on { b"1".as_slice() } else { b"0" };
        for (res, mic, cam) in st.uses.changes(Instant::now()) {
            send(&st.writer, FROM_MEDIA_LIVE, &[res.as_bytes(), bit(mic), bit(cam)]);
        }
    }
}

/// This process's descendants (CEF's processes are its children; Chromium's own come from the browser process).
fn children() -> Vec<u32> {
    use windows::Win32::Foundation::CloseHandle;
    use windows::Win32::System::Diagnostics::ToolHelp::{
        CreateToolhelp32Snapshot, Process32FirstW, Process32NextW, PROCESSENTRY32W, TH32CS_SNAPPROCESS,
    };
    let mut all = Vec::new();
    unsafe {
        let Ok(snap) = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0) else { return Vec::new() };
        let mut e = PROCESSENTRY32W { dwSize: std::mem::size_of::<PROCESSENTRY32W>() as u32, ..Default::default() };
        let mut ok = Process32FirstW(snap, &mut e).is_ok();
        while ok {
            all.push((e.th32ProcessID, e.th32ParentProcessID));
            ok = Process32NextW(snap, &mut e).is_ok();
        }
        let _ = CloseHandle(snap);
    }
    let mut ours = vec![std::process::id()];
    let mut i = 0;
    while i < ours.len() {
        let parent = ours[i];
        ours.extend(all.iter().filter(|(pid, p)| *p == parent && *pid != parent && !ours.contains(pid)).map(|(pid, _)| *pid).collect::<Vec<_>>());
        i += 1;
    }
    ours
}

/// Whether one of these processes has a microphone open now, as Windows' audio sessions say. None: it cannot be told.
pub(super) fn mic_open(pids: &[u32]) -> Option<bool> {
    use windows::Win32::Media::Audio::{
        eCapture, AudioSessionStateActive, IAudioSessionControl2, IAudioSessionManager2, IMMDeviceEnumerator, MMDeviceEnumerator,
        DEVICE_STATE_ACTIVE,
    };
    use windows::Win32::System::Com::{CoCreateInstance, CoInitializeEx, CoUninitialize, CLSCTX_ALL, COINIT_MULTITHREADED};
    if pids.is_empty() {
        return None;
    }
    unsafe {
        let com = CoInitializeEx(None, COINIT_MULTITHREADED);
        let found = (|| -> windows_core::Result<bool> {
            let all: IMMDeviceEnumerator = CoCreateInstance(&MMDeviceEnumerator, None, CLSCTX_ALL)?;
            let mics = all.EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE)?;
            for i in 0..mics.GetCount()? {
                let sessions = mics.Item(i)?.Activate::<IAudioSessionManager2>(CLSCTX_ALL, None)?.GetSessionEnumerator()?;
                for j in 0..sessions.GetCount()? {
                    let s = sessions.GetSession(j)?;
                    if s.GetState()? == AudioSessionStateActive && pids.contains(&s.cast::<IAudioSessionControl2>()?.GetProcessId()?) {
                        return Ok(true);
                    }
                }
            }
            Ok(false)
        })();
        if com.is_ok() {
            CoUninitialize();
        }
        found.ok()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn windows_has_the_last_word_on_the_microphone() {
        let t0 = Instant::now();
        let later = t0 + SETTLE;
        let mut u = Uses::default();
        u.report("phone", true, true);
        assert!(u.changes(t0).is_empty(), "nothing was allowed");
        u.allowed("phone", Kind::Mic, t0);
        assert_eq!(u.changes(t0), [("phone".to_string(), true, false)]);
        u.open = Some(false); // not open yet
        assert!(u.changes(t0).is_empty());
        u.open = Some(true);
        assert!(u.changes(later).is_empty());
        u.report("phone", false, false); // the page says it stopped, but the microphone is open
        assert!(u.changes(later).is_empty());
        u.open = Some(false);
        assert_eq!(u.changes(later), [("phone".to_string(), false, false)]);
    }

    #[test]
    fn a_stopped_page_is_not_blamed_for_another_ones_microphone() {
        let t0 = Instant::now();
        let later = t0 + SETTLE;
        let mut u = Uses { open: Some(true), ..Default::default() };
        u.allowed("phone", Kind::Mic, t0);
        u.allowed("radio", Kind::Mic, t0);
        u.report("phone", false, false);
        assert!(!u.mic_live("phone", later) && u.mic_live("radio", later));
        u.pages.get_mut("phone").unwrap().stopped = Some(t0);
        assert!(u.defiant(later).is_empty());
        u.report("radio", false, false);
        assert!(u.defiant(t0).is_empty(), "it has a moment to close");
        assert_eq!(u.defiant(later), ["phone"]);
    }

    #[test]
    fn the_webcam_is_lit_until_the_page_says_it_ended() {
        let t0 = Instant::now();
        let mut u = Uses::default();
        u.allowed("phone", Kind::Cam, t0);
        assert_eq!(u.changes(t0), [("phone".to_string(), false, true)]);
        u.open = Some(false);
        assert!(u.changes(t0 + SETTLE).is_empty());
        u.report("phone", true, false); // the microphone was never allowed
        assert_eq!(u.changes(t0 + SETTLE), [("phone".to_string(), false, false)]);
    }

    #[test]
    fn no_process_no_answer() {
        assert_eq!(mic_open(&[]), None);
    }
}
