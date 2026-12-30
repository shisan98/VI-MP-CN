//! A raw NUI callback (`RegisterRawNuiCallback`) that a resource page fetches at its own origin, in a real `vimp nui`:
//! the request reaches the game whole (method, query, headers, body) and the game's status, headers and body come
//! back to the page. With VIMP_TEST_NUI_EXE it runs against the CEF helper. Windows only, as `vimp nui` is.
#![cfg(windows)]

mod nui_helper;
use nui_helper::Helper;

// The kinds of cli/src/nui.rs.
const TO_FILE: u8 = 1;
const TO_PAGE: u8 = 2;
const TO_MESSAGE: u8 = 4;
const TO_REPLY: u8 = 6;
const FROM_CALL: u8 = 10;
const FROM_HELLO: u8 = 11;
const TO_RAW_ROUTE: u8 = 20;

const PAGE: &str = r#"<!DOCTYPE html><html><head></head><body><script>
const say = text => fetch('https://phone/said', { method: 'POST', body: JSON.stringify(text) }).catch(() => {});
addEventListener('message', async () => {
    try {
        const r = await fetch('https://cfx-nui-phone/api/item?id=7', {
            method: 'POST', headers: { 'X-Test': 'yes', 'Content-Type': 'text/plain' }, body: 'hello' });
        say(r.status + ' ' + r.headers.get('x-answer') + ' ' + await r.text());
    } catch (err) { say('failed ' + err); }
    // Not through the page's fetch: the browser's own request, which the helper takes.
    navigator.sendBeacon('https://cfx-nui-phone/api/beacon', 'beep');
});
say('loaded');
</script></body></html>"#;

#[test]
fn a_raw_callback_goes_to_the_game_and_back() {
    let mut h = Helper::start("raw", &[]);
    h.next(FROM_HELLO);
    h.send(TO_RAW_ROUTE, &["phone", "api", "1"]);
    h.send(TO_FILE, &["phone", "index.html", PAGE]);
    h.send(TO_PAGE, &["phone", "index.html"]);
    let is_said = |call: &[String], text: &str| {
        assert_eq!((call[0].as_str(), call[1].as_str(), call[2].trim_matches('"')), ("phone", "said", text));
    };
    is_said(&h.next(FROM_CALL), "loaded");

    h.send(TO_MESSAGE, &["phone", "{}"]);
    let call = h.next(FROM_CALL);
    assert_eq!((call[0].as_str(), call[1].as_str(), call[2].as_str()), ("phone", "api/item", "hello"));
    let meta = &call[4];
    for part in [r#""method":"POST""#, r#""query":"?id=7""#, r#""x-test":"yes""#, r#""body64":"aGVsbG8=""#, r#""resource":"phone""#] {
        assert!(meta.contains(part), "{part} not in {meta}");
    }
    h.send(TO_REPLY, &[&call[3], "pong", r#"{"status":201,"headers":{"X-Answer":"yes","Access-Control-Allow-Origin":"*","Access-Control-Expose-Headers":"X-Answer"}}"#]);
    // The page sends these two one after the other, but they travel apart (the page's fetch and the browser's own
    // request), so either can come first.
    let (first, second) = (h.next(FROM_CALL), h.next(FROM_CALL));
    let (answer, call) = if first[1] == "said" { (first, second) } else { (second, first) };
    is_said(&answer, "201 yes pong");
    assert_eq!((call[0].as_str(), call[1].as_str(), call[2].as_str()), ("phone", "api/beacon", "beep"));
    assert!(call[4].contains(r#""method":"POST""#), "{}", call[4]);
    h.send(TO_REPLY, &[&call[3], "", r#"{"status":204,"headers":{}}"#]);
}
