//! `vimp ingame`: the launcher's own page, drawn inside the game (F2). vimp.dll starts it on the first F2
//! (client/launcherpage.cpp) and keeps it for the next ones. It is the page of window.rs, served by the same code and
//! answered by the same `Host`, in a window off the screen whose picture goes to the game the way the server's pages do
//! (nui_surface.rs).
//!
//! A server must never reach it: it can start programs, change settings and see the saved servers. So it is a process
//! and a browser profile of its own, apart from `vimp nui`, which runs the server's pages, and it talks with the game
//! over its standard input and output, which only the process that started it holds. No port, no name to look for.
//!
//! One message a line: `VIMP1`, the command and its fields, with tabs between them (`line`, `parse`). Other lines are
//! left alone: they are something this program or a library printed.
//!   game -> here: open | close | join_failed why
//!   here -> game: hello | surface section w h frame_event input_section input_event | close | fail why | log text
//!                 | join addr name profile known(0/1) password

use std::io::{BufRead, Write};
use std::path::PathBuf;
use std::sync::Arc;
use std::time::{Duration, Instant};

use tao::dpi::{PhysicalPosition, PhysicalSize};
use tao::event::Event;
use tao::event_loop::{ControlFlow, EventLoopBuilder};
use tao::platform::windows::{WindowBuilderExtWindows, WindowExtWindows};
use tao::window::WindowBuilder;
use wry::http::Request;
use wry::{WebContext, WebViewBuilder, WebViewBuilderExtWindows};

use crate::nui;
use crate::nui_surface::{Announce, Capture, InputEvent, InputRing, Translator, MIN_PICTURE_INTERVAL_100NS};
use crate::window::{serve, Host, UserEvent};

const MARK: &str = "VIMP1";
const PAGE: &str = "http://vimp.localhost/launcher/index.html";
/// The game waits a little longer than this for the first picture before it opens its own menu instead.
const FIRST_PICTURE_WAIT: Duration = Duration::from_secs(10);
/// The size the page is laid out for (launcher.css), in its own pixels: a game's window smaller than this gets it smaller.
const PAGE_MIN: (f64, f64) = (1100.0, 640.0);

#[repr(C)]
#[derive(Default)]
struct Rect {
    left: i32,
    top: i32,
    right: i32,
    bottom: i32,
}

#[link(name = "user32")]
extern "system" {
    fn GetClientRect(hwnd: isize, r: *mut Rect) -> i32;
    fn IsWindow(hwnd: isize) -> i32;
    fn ShowWindow(hwnd: isize, cmd: i32) -> i32;
    fn GetDoubleClickTime() -> u32;
}

const SW_HIDE: i32 = 0;
const SW_SHOWNOACTIVATE: i32 = 4;

pub(crate) enum Ev {
    /// The game said this.
    Said(Vec<String>),
    Input(Vec<InputEvent>),
    Tick,
    /// The game is gone.
    Quit,
}

/// One message as a line, without its end.
fn line(cmd: &str, fields: &[&str]) -> String {
    let mut out = format!("{MARK}\t{cmd}");
    for f in fields {
        out.push('\t');
        for c in f.chars() {
            match c {
                '\\' => out.push_str("\\\\"),
                '\t' => out.push_str("\\t"),
                '\n' => out.push_str("\\n"),
                '\r' => out.push_str("\\r"),
                c => out.push(c),
            }
        }
    }
    out
}

/// The command and its fields, or None for a line that is not a message.
fn parse(text: &str) -> Option<Vec<String>> {
    let rest = text.trim_end_matches(['\r', '\n']).strip_prefix(MARK)?.strip_prefix('\t')?;
    Some(
        rest.split('\t')
            .map(|f| {
                let (mut out, mut it) = (String::new(), f.chars());
                while let Some(c) = it.next() {
                    out.push(match c {
                        '\\' => match it.next() {
                            Some('t') => '\t',
                            Some('n') => '\n',
                            Some('r') => '\r',
                            Some(c) => c,
                            None => '\\',
                        },
                        c => c,
                    });
                }
                out
            })
            .collect(),
    )
}

/// Tells the game. A game that is gone is noticed by the thread that reads it.
pub(crate) fn say(cmd: &str, fields: &[&str]) {
    let mut out = std::io::stdout().lock();
    let _ = writeln!(out, "{}", line(cmd, fields)).and_then(|()| out.flush());
}

/// The page's device pixel ratio in a game window of `w` x `h`: the monitor's, or less when the page would not fit.
fn page_scale(monitor: f64, w: i32, h: i32) -> f64 {
    monitor.min(w as f64 / PAGE_MIN.0).min(h as f64 / PAGE_MIN.1).max(0.5)
}

/// Runs in the page before its own script: it is in the game (app.js), and its lists are drawn inside it, where the
/// picture has them (nui_widgets.js).
fn init_script() -> String {
    format!("if (location.origin === 'http://vimp.localhost') window.vimpInGame = true;\n{}", include_str!("nui_widgets.js"))
}

pub(crate) fn run(args: &[String]) -> Result<(), String> {
    let arg = |name: &str| args.iter().position(|a| a == name).and_then(|i| args.get(i + 1)).cloned();
    let pid: u32 = arg("--pid").and_then(|p| p.parse().ok()).ok_or("ingame: --pid is needed")?;
    let mut game: isize = arg("--hwnd").and_then(|h| h.parse::<u64>().ok()).unwrap_or(0) as isize;
    let server = arg("--server").unwrap_or_default();
    // Meant for the resources' pages: a debugging port set there must not open this page too.
    std::env::remove_var("WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS");

    let event_loop = EventLoopBuilder::<UserEvent>::with_user_event().build();
    let window = WindowBuilder::new()
        .with_title("VI:MP launcher (in game)")
        .with_decorations(false)
        .with_transparent(true)
        .with_resizable(false)
        .with_focused(false)
        .with_focusable(false)
        .with_skip_taskbar(true)
        .with_undecorated_shadow(false)
        .with_visible(false)
        .with_inner_size(PhysicalSize::new(1280u32, 720u32))
        .with_position(PhysicalPosition::new(nui::off_screen_x(), 0))
        .build(&event_loop)
        .map_err(|e| format!("cannot open the page's window: {e}"))?;
    let me = window.hwnd() as isize;
    nui::click_through(&window, true);
    nui::set_no_activate(me, true);

    let proxy = event_loop.create_proxy();
    std::thread::spawn(move || {
        for text in std::io::stdin().lock().lines() {
            let Ok(text) = text else { break };
            if let Some(said) = parse(&text) {
                if proxy.send_event(UserEvent::Game(Ev::Said(said))).is_err() {
                    return;
                }
            }
        }
        let _ = proxy.send_event(UserEvent::Game(Ev::Quit));
    });
    let proxy = event_loop.create_proxy();
    std::thread::spawn(move || loop {
        std::thread::sleep(Duration::from_millis(33));
        if proxy.send_event(UserEvent::Game(Ev::Tick)).is_err() {
            return;
        }
    });

    let host = Host::in_game(event_loop.create_proxy(), server);
    // Not the launcher's own folder: two programs with other browser arguments cannot share one.
    let data = std::env::var_os("LOCALAPPDATA").map(|d| PathBuf::from(d).join("ViMP").join("webview-ingame"));
    let mut web = WebContext::new(data);
    let ipc_host = host.clone();
    let webview = WebViewBuilder::new_with_web_context(&mut web)
        .with_transparent(true)
        .with_visible(false)
        .with_custom_protocol("vimp".into(), |_id, req| serve(req))
        .with_ipc_handler(move |req: Request<String>| ipc_host.on_message(req.body()))
        .with_initialization_script(init_script())
        // Only its own page: nothing from outside may load where the launcher's commands are.
        .with_navigation_handler(|url| url == PAGE)
        .with_new_window_req_handler(|_url, _features| wry::NewWindowResponse::Deny)
        .with_devtools(std::env::var_os("VIMP_UI_DEVTOOLS").is_some())
        .with_additional_browser_args(format!("{}{}", nui::BROWSER_ARGS, nui::SURFACE_BROWSER_ARGS))
        .with_url(PAGE)
        .build(&window)
        .map_err(|e| format!("cannot start WebView2 (is the WebView2 runtime installed?): {e}"))?;
    if std::env::var_os("VIMP_UI_DEVTOOLS").is_none() {
        nui::game_like(&webview);
    }
    nui::cdp(&webview, "Emulation.setFocusEmulationEnabled", r#"{"enabled":true}"#);

    let id = std::process::id();
    let frame_name = format!("Local\\vimp-launcher-frame-{id}");
    let input_name = format!("Local\\vimp-launcher-input-{id}");
    let input_event = format!("Local\\vimp-launcher-input-event-{id}");
    let frame_event = Arc::new(crate::nui_surface::Event::create(&frame_name)?);
    let ring = InputRing::create(&input_name, &input_event)?;
    let proxy = event_loop.create_proxy();
    std::thread::spawn(move || {
        let mut batch = Vec::new();
        loop {
            ring.read(100, &mut batch);
            if !batch.is_empty() && proxy.send_event(UserEvent::Game(Ev::Input(std::mem::take(&mut batch)))).is_err() {
                return;
            }
        }
    });
    say("hello", &[]);

    let started = Instant::now();
    let mut translator = Translator::new(unsafe { GetDoubleClickTime() } as u64);
    let pictured = Arc::new(std::sync::atomic::AtomicBool::new(false));
    let mut capture: Option<(Capture, Instant)> = None;
    let mut looked_at: Option<Instant> = None;
    let (mut open, mut scale, mut size) = (false, 0.0f64, (0, 0));

    event_loop.run(move |event, _, flow| {
        *flow = ControlFlow::Wait;
        let Event::UserEvent(event) = event else { return };
        let mut fail = |why: String| {
            say("fail", &[&why]);
            *flow = ControlFlow::Exit;
        };
        match event {
            UserEvent::Eval(js) => {
                let _ = webview.evaluate_script(&js);
            }
            // The launcher's window is moved, made larger or closed: there is none here (window.rs `game_rule`).
            UserEvent::Win(_) => {}
            UserEvent::Game(Ev::Quit) => *flow = ControlFlow::Exit,
            UserEvent::Game(Ev::Input(events)) => {
                for c in translator.translate(&events, scale, started.elapsed().as_millis() as u64) {
                    nui::cdp(&webview, c.method, &c.params);
                }
            }
            UserEvent::Game(Ev::Said(said)) => match said[0].as_str() {
                cmd @ ("open" | "close") => {
                    open = cmd == "open";
                    // A page that is not shown draws nothing, so it costs the game nothing.
                    let _ = webview.set_visible(open);
                    unsafe { ShowWindow(me, if open { SW_SHOWNOACTIVATE } else { SW_HIDE }) };
                    host.game_open(open);
                }
                "join_failed" => host.join_failed(said.get(1).map(String::as_str).unwrap_or("The game could not restart.")),
                _ => {}
            },
            UserEvent::Game(Ev::Tick) => {
                if unsafe { IsWindow(game) } == 0 || looked_at.is_none_or(|t| t.elapsed() >= Duration::from_secs(1)) {
                    looked_at = Some(Instant::now());
                    let found = nui::find_game_window(pid);
                    if found != 0 {
                        game = found;
                    }
                }
                if !open {
                    return;
                }
                let mut r = Rect::default();
                unsafe { GetClientRect(game, &mut r) };
                let now = (r.right - r.left, r.bottom - r.top);
                if now.0 <= 0 || now.1 <= 0 {
                    return; // minimized
                }
                let want = PhysicalSize::new(now.0 as u32, now.1 as u32);
                if now != size || window.inner_size() != want {
                    size = now;
                    window.set_outer_position(PhysicalPosition::new(nui::off_screen_x(), 0));
                    window.set_inner_size(want);
                }
                let fits = page_scale(nui::game_monitor_scale(game), now.0, now.1);
                if (fits - scale).abs() > 0.001 {
                    scale = fits;
                    nui::set_page_scale(&webview, scale);
                }
                match &capture {
                    None => {
                        let (first, frame, input, event) = (pictured.clone(), frame_name.clone(), input_name.clone(), input_event.clone());
                        let announce = move |a: Announce| {
                            first.store(true, std::sync::atomic::Ordering::Release);
                            say("surface", &[&a.section, &a.width.to_string(), &a.height.to_string(), &frame, &input, &event]);
                        };
                        let log = |m: String| say("log", &[&m]);
                        let prefix = format!("Local\\vimp-launcher-surface-{id}");
                        match Capture::start(me, prefix, frame_event.clone(), MIN_PICTURE_INTERVAL_100NS, announce, log) {
                            Ok(c) => capture = Some((c, Instant::now())),
                            Err(e) => fail(e),
                        }
                    }
                    Some((_, since)) if since.elapsed() >= FIRST_PICTURE_WAIT && !pictured.load(std::sync::atomic::Ordering::Acquire) => {
                        fail(format!("no picture of the page in {} s", FIRST_PICTURE_WAIT.as_secs()));
                    }
                    Some(_) => {}
                }
            }
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn messages_go_and_come_whole() {
        let fields = ["203.0.113.7:7788", "Tab\there \\t and\nthere\r", "", "Lucía"];
        let said = parse(&(line("join", &fields) + "\r\n")).unwrap();
        assert_eq!(said[0], "join");
        assert_eq!(&said[1..], &fields);
        assert_eq!(parse("VIMP1\topen\n"), Some(vec!["open".to_string()]));
        // What a library prints is no message.
        assert_eq!(parse("open"), None);
        assert_eq!(parse("VIMP1open"), None);
        assert_eq!(parse(""), None);
    }

    #[test]
    fn the_page_fits_the_game() {
        assert_eq!(page_scale(1.0, 1920, 1080), 1.0);
        assert_eq!(page_scale(1.5, 3840, 2160), 1.5);
        // 150 % on a 1280x720 game: 853x480 would cut the page.
        assert!((page_scale(1.5, 1280, 720) - 1.125).abs() < 0.001);
        assert_eq!(page_scale(1.0, 100, 100), 0.5);
    }
}
