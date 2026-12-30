//! The mouse of resource pages in a real `vimp nui` (WebView2): sliders, scroll bars, text, the list of a <select> and
//! drag and drop. The page is a DUI, whose mouse goes in as the in-game pages' does (`Input.dispatchMouseEvent`) and
//! which needs no picture: Windows' capture refuses every window on GitHub's machines. Windows only.
#![cfg(windows)]

mod nui_helper;
use nui_helper::Helper;
use std::time::Duration;

const TO_FILE: u8 = 1;
const FROM_CALL: u8 = 10;
const FROM_HELLO: u8 = 11;
const TO_DUI_OPEN: u8 = 50;
const TO_DUI_MESSAGE: u8 = 53;
const TO_DUI_MOUSE: u8 = 54;

const PAGE: &str = r#"<!DOCTYPE html><html><head><style>
body{margin:0;height:100vh;background:#223;font:16px monospace;color:#fff}body>*{position:absolute;margin:0}
</style></head><body>
<input id="range" type="range" value="0" style="left:20px;top:10px;width:300px">
<p id="text" style="left:20px;top:50px">some text to select</p>
<div id="box" style="left:400px;top:10px;width:100px;height:100px;overflow-y:scroll;background:#fff"><div style="height:1000px"></div></div>
<select id="list" style="left:20px;top:100px;width:120px;height:30px"><option>one<option>two<option>three</select>
<div id="item" draggable="true" style="left:20px;top:300px;width:60px;height:60px;background:#a33"></div>
<div id="bag" style="left:300px;top:300px;width:80px;height:80px;background:#3a3"></div>
<script>
const say = text => fetch('https://' + GetParentResourceName() + '/said', { method: 'POST', body: JSON.stringify(text) });
let dropped = '';
item.addEventListener('dragstart', e => e.dataTransfer.setData('text/plain', 'bread'));
bag.addEventListener('dragover', e => e.preventDefault());
bag.addEventListener('drop', e => dropped += e.dataTransfer.getData('text/plain'));
item.addEventListener('dragend', () => dropped += ' end');
addEventListener('message', e => {
    if (e.data.drawn) requestAnimationFrame(() => requestAnimationFrame(() => say('drawn')));
    if (e.data.ask) setTimeout(() => say({ range: +range.value > 50, text: String(getSelection()).length > 3, scroll: box.scrollTop > 100,
        list: list.value, dropped }[e.data.ask] + ''), 300);
});
say('loaded');
</script></body></html>"#;

fn said(h: &mut Helper) -> String {
    h.next(FROM_CALL)[2].trim_matches('"').to_string()
}

fn drag(h: &mut Helper, from: (i32, i32), to: (i32, i32)) {
    let place = |h: &mut Helper, x: i32, y: i32| h.send(TO_DUI_MOUSE, &["1", "move", &x.to_string(), &y.to_string()]);
    place(h, from.0, from.1);
    h.send(TO_DUI_MOUSE, &["1", "down", "left", "0"]);
    for i in 1..=8 {
        std::thread::sleep(Duration::from_millis(40));
        place(h, from.0 + (to.0 - from.0) * i / 8, from.1 + (to.1 - from.1) * i / 8);
    }
    std::thread::sleep(Duration::from_millis(100));
    h.send(TO_DUI_MOUSE, &["1", "up", "left", "0"]);
}

/// The windows on screen of the WebView2 `vimp nui` started, by class: the list Windows draws for a <select> is one.
fn windows_shown() -> Vec<String> {
    #[link(name = "user32")]
    extern "system" {
        fn EnumWindows(each: extern "system" fn(isize, isize) -> i32, to: isize) -> i32;
        fn IsWindowVisible(w: isize) -> i32;
        fn GetClassNameW(w: isize, name: *mut u16, max: i32) -> i32;
    }
    extern "system" fn each(w: isize, to: isize) -> i32 {
        let mut name = [0u16; 128];
        let n = unsafe { GetClassNameW(w, name.as_mut_ptr(), 128) }.max(0) as usize;
        let name = String::from_utf16_lossy(&name[..n]);
        if unsafe { IsWindowVisible(w) } != 0 && name.starts_with("Chrome_WidgetWin") {
            unsafe { &mut *(to as *mut Vec<String>) }.push(name);
        }
        1
    }
    let mut all = Vec::new();
    unsafe { EnumWindows(each, &mut all as *mut Vec<String> as isize) };
    all
}

#[test]
fn a_pages_mouse_drags_and_chooses() {
    let mut h = Helper::start("mouse", &["--no-dui-pictures"]);
    h.next(FROM_HELLO);
    h.send(TO_FILE, &["tv", "index.html", PAGE]);
    h.send(TO_DUI_OPEN, &["1", "nui://tv/index.html", "600", "400"]);
    assert_eq!(said(&mut h), "loaded");
    h.send(TO_DUI_MESSAGE, &["1", r#"{"drawn":1}"#]);
    assert_eq!(said(&mut h), "drawn");
    std::thread::sleep(Duration::from_secs(2)); // the browser finds what is under the mouse a moment after

    let mut got = Vec::new();
    let mut ask = |h: &mut Helper, what: &str, want: &str| {
        h.send(TO_DUI_MESSAGE, &["1", &format!(r#"{{"ask":"{what}"}}"#)]);
        let have = said(h);
        println!("{what}: {have} (wanted {want})");
        got.push((what.to_string(), have, want.to_string()));
    };
    drag(&mut h, (30, 20), (280, 20));
    ask(&mut h, "range", "true");
    drag(&mut h, (22, 60), (150, 60));
    ask(&mut h, "text", "true");
    drag(&mut h, (492, 30), (492, 70));
    ask(&mut h, "scroll", "true");
    drag(&mut h, (50, 330), (340, 340));
    ask(&mut h, "dropped", "bread end");

    let before = windows_shown();
    h.send(TO_DUI_MOUSE, &["1", "move", "60", "115"]);
    h.send(TO_DUI_MOUSE, &["1", "down", "left", "0"]);
    h.send(TO_DUI_MOUSE, &["1", "up", "left", "0"]);
    std::thread::sleep(Duration::from_secs(1));
    let open = windows_shown();
    println!("windows before the list: {before:?}, with it: {open:?}");
    h.send(TO_DUI_MOUSE, &["1", "move", "60", "165"]); // the second of three rows under it
    h.send(TO_DUI_MOUSE, &["1", "down", "left", "0"]);
    h.send(TO_DUI_MOUSE, &["1", "up", "left", "0"]);
    ask(&mut h, "list", "two");

    for (what, have, want) in &got {
        assert_eq!(have, want, "{what} (all: {got:?})");
    }
    assert_eq!(open.len(), before.len(), "the list opened a window of its own");
}
