//! DUIs (`CreateDui`) in a real `vimp nui` (WebView2): their pages, messages, callbacks and mouse. This test is the
//! game's side of the socket.
//!
//! What it does not show: the picture. Windows' capture refuses every window on GitHub's machines, so it is off here;
//! client/dui_test.cpp checks it on a PC. Windows only, as `vimp nui` is.
#![cfg(windows)]

mod nui_helper;
use nui_helper::Helper;
use std::io::{Read, Write};
use std::net::TcpListener;
use std::sync::mpsc;
use std::time::Duration;

// The kinds of cli/src/nui.rs.
const TO_FILE: u8 = 1;
const TO_REPLY: u8 = 6;
const FROM_CALL: u8 = 10;
const FROM_HELLO: u8 = 11;
const TO_DUI_OPEN: u8 = 50;
const TO_DUI_CLOSE: u8 = 51;
const TO_DUI_URL: u8 = 52;
const TO_DUI_MESSAGE: u8 = 53;
const TO_DUI_MOUSE: u8 = 54;
const FROM_DUI_FAILED: u8 = 56;

const PAGE: &str = r#"<!DOCTYPE html><html><head></head><body style="margin:0;height:100vh;background:#204060"><script>
const say = text => fetch('https://' + GetParentResourceName() + '/said', { method: 'POST', body: JSON.stringify(text) })
    .then(r => r.json()).catch(() => ({}));
addEventListener('message', async e => {
    if (e.data.ask) { const r = await say('ask'); say('answer ' + r.n); }
    if (e.data.size) say(innerWidth + 'x' + innerHeight);
    if (e.data.drawn) requestAnimationFrame(() => requestAnimationFrame(() => say('drawn')));
    if (e.data.mic) navigator.mediaDevices.getUserMedia({ audio: true }).then(() => say('mic'), err => say(err.name));
});
addEventListener('click', e => say('click ' + e.clientX + ',' + e.clientY));
addEventListener('wheel', e => say('wheel ' + Math.sign(e.deltaY)));
say('loaded');
</script></body></html>"#;

/// A site of its own: it tells its server what it gets, and tries to pass for a resource's page.
const SITE: &str = r#"<!DOCTYPE html><script>
try { window.ipc.postMessage(JSON.stringify({ t: 'call', id: 1, res: 'tv', name: 'stolen', body: '{}' })) } catch (e) {}
addEventListener('message', e => fetch('/got-' + e.data.n));
</script>"#;

/// What the page of a DUI says next, and the id its answer needs.
fn said(h: &mut Helper) -> (String, String) {
    let call = h.next(FROM_CALL);
    assert_eq!((call[0].as_str(), call[1].as_str()), ("tv", "said"));
    (call[2].trim_matches('"').to_string(), call[3].clone())
}

/// `text`'s two numbers, within the pixels a page drawn smaller is rounded to.
fn near(text: &str, between: &str, want: [i32; 2]) -> bool {
    let got: Vec<i32> = text.split(between).filter_map(|n| n.parse().ok()).collect();
    got.len() == 2 && got.iter().zip(want).all(|(a, b)| (a - b).abs() <= 4)
}

fn site() -> (String, mpsc::Receiver<String>) {
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let url = format!("http://{}/", listener.local_addr().unwrap());
    let (tx, rx) = mpsc::channel();
    std::thread::spawn(move || {
        for s in listener.incoming() {
            let (Ok(mut s), tx) = (s, tx.clone()) else { continue };
            std::thread::spawn(move || {
                let mut head = [0; 4096];
                let n = s.read(&mut head).unwrap_or(0); // the browser may open one it does not use
                let head = String::from_utf8_lossy(&head[..n]);
                let Some(path) = head.split(' ').nth(1) else { return };
                let _ = write!(s, "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{SITE}", SITE.len());
                let _ = tx.send(path.to_string());
            });
        }
    });
    (url, rx)
}

#[test]
fn a_dui_has_its_page_messages_callbacks_and_mouse() {
    let mut h = Helper::start("dui", &["--no-dui-pictures", "--fake-media", "--own-network"]); // `site` is on this PC
    h.next(FROM_HELLO);
    h.send(TO_FILE, &["tv", "index.html", PAGE]);
    h.send(TO_DUI_OPEN, &["1", "nui://tv/index.html", "400", "300"]);
    h.send(TO_DUI_MESSAGE, &["1", r#"{"size":1}"#]); // before the page has loaded: it waits
    assert_eq!(said(&mut h).0, "loaded");
    assert_eq!(said(&mut h).0, "400x300");

    h.send(TO_DUI_MESSAGE, &["1", r#"{"ask":1}"#]);
    let (text, id) = said(&mut h);
    assert_eq!(text, "ask");
    h.send(TO_REPLY, &[&id, r#"{"n":7}"#]);
    assert_eq!(said(&mut h).0, "answer 7");

    // The browser finds the page under the mouse by what it has drawn, a moment after the page itself: more than once.
    h.send(TO_DUI_MESSAGE, &["1", r#"{"drawn":1}"#]);
    assert_eq!(said(&mut h).0, "drawn");
    for _ in 0..3 {
        std::thread::sleep(Duration::from_millis(700));
        h.send(TO_DUI_MOUSE, &["1", "move", "120", "70"]);
        h.send(TO_DUI_MOUSE, &["1", "down", "left", "0"]);
        h.send(TO_DUI_MOUSE, &["1", "up", "left", "0"]);
    }
    h.send(TO_DUI_MOUSE, &["1", "wheel", "120", "0"]);
    assert_eq!(said(&mut h).0, "click 120,70");
    let after = std::iter::repeat_with(|| said(&mut h).0).find(|text| text != "click 120,70");
    assert_eq!(after.unwrap(), "wheel -1"); // up

    // Nobody could answer for it, so the microphone is refused.
    h.send(TO_DUI_MESSAGE, &["1", r#"{"mic":1}"#]);
    assert_eq!(said(&mut h).0, "NotAllowedError");

    // Larger than the monitor, and with a page of its own.
    h.send(TO_DUI_OPEN, &["2", "https://cfx-nui-tv/index.html", "500", "3000"]);
    assert_eq!(said(&mut h).0, "loaded");
    h.send(TO_DUI_MESSAGE, &["2", r#"{"size":1}"#]);
    let size = said(&mut h).0;
    assert!(near(&size, "x", [500, 3000]), "{size}");
    h.send(TO_DUI_MESSAGE, &["2", r#"{"drawn":1}"#]);
    assert_eq!(said(&mut h).0, "drawn");
    std::thread::sleep(Duration::from_secs(2));
    h.send(TO_DUI_MOUSE, &["2", "move", "400", "2900"]);
    h.send(TO_DUI_MOUSE, &["2", "down", "left", "0"]);
    h.send(TO_DUI_MOUSE, &["2", "up", "left", "0"]);
    let click = said(&mut h).0;
    assert!(near(click.trim_start_matches("click "), ",", [400, 2900]), "{click}");
    h.send(TO_DUI_CLOSE, &["2"]);

    let (url, got) = site();
    h.send(TO_DUI_URL, &["1", &url]);
    h.send(TO_DUI_MESSAGE, &["1", r#"{"n":5}"#]);
    let wait = Duration::from_secs(30);
    while got.recv_timeout(wait).expect("the site never got the message") != "/got-5" {}

    // Back to the resource's page. Had the site's call come through, it would be the next one here.
    h.send(TO_DUI_URL, &["1", "nui://tv/index.html"]);
    assert_eq!(said(&mut h).0, "loaded");

    h.send(TO_DUI_URL, &["1", "file:///C:/Windows/win.ini"]);
    assert_eq!(h.next(FROM_DUI_FAILED)[0], "1");
    h.send(TO_DUI_MESSAGE, &["1", r#"{"size":1}"#]);
    assert_eq!(said(&mut h).0, "400x300"); // the page is still there
}
