//! A resource page that reaches for the player's own PC and network, in a real `vimp nui` (WebView2). This test is the
//! game's side of the socket and answers in the player's place. Windows only, as `vimp nui` is.
//!
//! It also says whether the WebView2 of this PC still asks: the switch for it is not documented (ASK_LOCAL_NETWORK).
#![cfg(windows)]

mod nui_helper;
use nui_helper::Helper;
use std::io::{Read, Write};
use std::net::TcpListener;
use std::sync::{Arc, Mutex};

// The kinds of cli/src/nui.rs.
const TO_FILE: u8 = 1;
const TO_PAGE: u8 = 2;
const TO_MESSAGE: u8 = 4;
const FROM_CALL: u8 = 10;
const FROM_HELLO: u8 = 11;
const FROM_MEDIA_ASK: u8 = 40;
const TO_DUI_OPEN: u8 = 50;
const TO_DUI_URL: u8 = 52;
const TO_DUI_MESSAGE: u8 = 53;
const FROM_DUI_FAILED: u8 = 56;
const TO_MEDIA_ANSWER: u8 = 41;
const TO_MEDIA_REVOKE: u8 = 43;

const PAGE: &str = r#"<!DOCTYPE html><html><head></head><body><script>
const say = text => fetch('https://phone/said', { method: 'POST', body: JSON.stringify(text) }).catch(() => {});
addEventListener('message', async e => {
    const { how, host, tag } = e.data || {};
    if (!how) return;
    if (how === 'fetch') await fetch(`http://${host}/${tag}`, { mode: 'no-cors' }).then(() => say('sent'), () => say('refused'));
    if (how === 'ws') { const w = new WebSocket(`ws://${host}/${tag}`); w.onclose = () => say('closed'); }
    const other = `fetch('http://${host}/${tag}', { mode: 'no-cors' }).then(() => 'sent', () => 'refused')`;
    if (how === 'worker') { const w = new Worker(URL.createObjectURL(new Blob([other + '.then(t => postMessage(t))']))); w.onmessage = m => say(m.data); }
    if (how === 'blank') { const f = document.createElement('iframe'); document.body.append(f); say(await f.contentWindow.eval(other)); }
    if (how === 'data') { // its messages do not get out: what matters is what arrives
        const f = document.createElement('iframe');
        f.src = 'data:text/html,<script>' + encodeURIComponent(other) + '</' + 'script>';
        document.body.append(f);
        setTimeout(() => say('tried'), 1500);
    }
    if (how === 'frame') { const f = document.createElement('iframe'); f.onload = () => say('loaded'); f.src = `http://${host}/${tag}`; document.body.append(f); }
});
say('ready');
</script></body></html>"#;

/// Whether this PC's WebView2 asks. 158 (GitHub's runners, 2026-12-25) holds the request and asks nobody; 159 asks.
fn webview_asks() -> bool {
    let version = wry::webview_version().unwrap();
    version.split('.').next().unwrap().parse::<u32>().unwrap() >= 159
}

/// A web server on every address of this PC: its port and the request lines it got.
fn device() -> (u16, Arc<Mutex<Vec<String>>>) {
    let l = TcpListener::bind("0.0.0.0:0").unwrap();
    let port = l.local_addr().unwrap().port();
    let got = Arc::new(Mutex::new(Vec::new()));
    let lines = got.clone();
    std::thread::spawn(move || {
        for s in l.incoming().flatten() {
            let lines = lines.clone();
            std::thread::spawn(move || {
                let (mut s, mut b) = (s, [0u8; 2048]);
                let n = s.read(&mut b).unwrap_or(0);
                if let Some(path) = String::from_utf8_lossy(&b[..n]).split(' ').nth(1) {
                    lines.lock().unwrap().push(path.to_string());
                }
                let _ = s.write_all(b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok");
            });
        }
    });
    (port, got)
}

fn said(h: &mut Helper) -> String {
    h.next(FROM_CALL)[2].trim_matches('"').to_string()
}

fn go(h: &mut Helper, how: &str, host: &str, tag: &str) {
    h.send(TO_MESSAGE, &["phone", &format!(r#"{{"how":"{how}","host":"{host}","tag":"{tag}"}}"#)]);
}

/// What the page says next, with every ask before it answered: Chromium may ask more than once for one request, and
/// vimp.asi gives them all the player's answer.
fn answered(h: &mut Helper, allow: bool) -> (String, usize) {
    let mut asks = 0;
    loop {
        match h.next_of(&[FROM_CALL, FROM_MEDIA_ASK]) {
            (FROM_CALL, f) => return (f[2].trim_matches('"').to_string(), asks),
            (_, ask) => {
                asks += 1;
                assert_eq!((ask[1].as_str(), ask[2].as_str()), ("phone", "net"));
                h.send(TO_MEDIA_ANSWER, &[&ask[0], if allow { "1" } else { "0" }]);
            }
        }
    }
}

fn page(h: &mut Helper) {
    h.next(FROM_HELLO);
    h.send(TO_FILE, &["phone", "index.html", PAGE]);
    h.send(TO_PAGE, &["phone", "index.html"]);
    assert_eq!(said(h), "ready");
}

#[test]
fn a_page_reaches_the_players_pc_only_when_allowed() {
    let (port, got) = device();
    // The address this PC has on its network, if any (nothing is sent: UDP).
    let udp = std::net::UdpSocket::bind("0.0.0.0:0").unwrap();
    let lan = udp.connect("192.0.2.1:9").ok().and_then(|_| udp.local_addr().ok()).map(|a| a.ip().to_string());
    let mut h = Helper::start("network", &[]);
    page(&mut h);
    let mut hosts = vec![format!("127.0.0.1:{port}"), format!("localhost:{port}")];
    hosts.extend(lan.filter(|ip| ip.starts_with("192.168.") || ip.starts_with("10.")).map(|ip| format!("{ip}:{port}")));
    if !webview_asks() {
        for host in &hosts {
            for how in ["fetch", "ws", "frame", "worker", "blank", "data"] {
                go(&mut h, how, host, "held");
            }
        }
        std::thread::sleep(std::time::Duration::from_secs(5));
        assert!(got.lock().unwrap().is_empty(), "nothing reaches it: {:?}", got.lock().unwrap());
        return;
    }
    for host in &hosts {
        for (how, end) in [("fetch", "refused"), ("ws", "closed"), ("frame", "loaded"), ("worker", "refused"), ("blank", "refused"), ("data", "tried")] {
            go(&mut h, how, host, "blocked");
            let (what, asks) = answered(&mut h, false);
            println!("{how} {host}: {what}, asked {asks} times");
            assert_eq!(what, end, "{how} {host}");
        }
    }
    assert!(got.lock().unwrap().is_empty(), "nothing reaches it: {:?}", got.lock().unwrap());

    go(&mut h, "fetch", &hosts[0], "allowed");
    let (what, asks) = answered(&mut h, true);
    assert!(what == "sent" && asks > 0, "{what}, asked {asks} times");
    assert_eq!(*got.lock().unwrap(), ["/allowed"]);

    // Taken back: the page is loaded again and asks again.
    h.send(TO_MEDIA_REVOKE, &["phone", "net"]);
    assert_eq!(said(&mut h), "ready");
    go(&mut h, "fetch", &hosts[0], "again");
    let (what, asks) = answered(&mut h, false);
    assert!(what == "refused" && asks > 0, "{what}, asked {asks} times");
    assert_eq!(got.lock().unwrap().len(), 1);
}

#[test]
fn the_pages_of_a_server_at_home_are_not_asked_about() {
    let (port, got) = device();
    let mut h = Helper::start("network-home", &["--own-network"]);
    page(&mut h);
    // Every way of the other test does get there when nobody stops it.
    for how in ["fetch", "ws", "frame", "worker", "blank", "data"] {
        go(&mut h, how, &format!("127.0.0.1:{port}"), how);
        said(&mut h);
        assert!(got.lock().unwrap().contains(&format!("/{how}")), "{how}");
    }
}

/// Nobody could answer for a DUI, so it is refused, and it cannot go there either.
#[test]
fn a_dui_never_reaches_the_players_pc() {
    let (port, got) = device();
    let mut h = Helper::start("network-dui", &["--no-dui-pictures"]);
    h.next(FROM_HELLO);
    h.send(TO_FILE, &["phone", "index.html", PAGE]);
    h.send(TO_DUI_OPEN, &["1", "nui://phone/index.html", "400", "300"]);
    assert_eq!(said(&mut h), "ready");
    for (how, end) in [("fetch", "refused"), ("ws", "closed"), ("frame", "loaded")] {
        h.send(TO_DUI_MESSAGE, &["1", &format!(r#"{{"how":"{how}","host":"127.0.0.1:{port}","tag":"{how}"}}"#)]);
        if webview_asks() {
            assert_eq!(said(&mut h), end);
        }
    }
    h.send(TO_DUI_URL, &["1", &format!("http://127.0.0.1:{port}/gone")]);
    assert_eq!(h.next(FROM_DUI_FAILED)[0], "1");
    std::thread::sleep(std::time::Duration::from_secs(2));
    assert!(got.lock().unwrap().is_empty(), "{:?}", got.lock().unwrap());
}
