//! A resource page that asks for the microphone, the webcam and the screen, in a real `vimp nui` (WebView2) with
//! Chromium's fake devices. This test is the game's side of the socket: it answers in the player's place.
//!
//! What it does not show: a real microphone, the sign and the menu in the game (client/nui_media_test.cpp has their
//! logic). Windows only, as `vimp nui` is.
#![cfg(windows)]

mod nui_helper;
use nui_helper::Helper;

// The kinds of cli/src/nui.rs.
const TO_FILE: u8 = 1;
const TO_PAGE: u8 = 2;
const TO_MESSAGE: u8 = 4;
const FROM_CALL: u8 = 10;
const FROM_HELLO: u8 = 11;
const FROM_MEDIA_ASK: u8 = 40;
const TO_MEDIA_ANSWER: u8 = 41;
const FROM_MEDIA_LIVE: u8 = 42;
const TO_MEDIA_REVOKE: u8 = 43;

const PAGE: &str = r#"<!DOCTYPE html><html><head></head><body><script>
const say = text => fetch('https://phone/said', { method: 'POST', body: JSON.stringify(text) }).catch(() => {});
let stream;
addEventListener('message', async e => {
    const m = e.data;
    if (m.stop) return stream.getTracks().forEach(t => t.stop());
    try {
        stream = m.screen ? await navigator.mediaDevices.getDisplayMedia({ video: true })
                          : await navigator.mediaDevices.getUserMedia(m.want);
        say('got ' + stream.getTracks().map(t => t.kind).sort().join('+'));
    } catch (err) { say(err.name); }
});
say('loaded');
</script></body></html>"#;

trait Phone {
    fn said(&mut self) -> String;
    fn answer(&mut self, device: &str, allow: bool);
    fn live(&mut self) -> (bool, bool);
}
impl Phone for Helper {
    /// What the page says next.
    fn said(&mut self) -> String {
        let call = self.next(FROM_CALL);
        assert_eq!((call[0].as_str(), call[1].as_str()), ("phone", "said"));
        call[2].trim_matches('"').to_string()
    }

    /// Answers the page's next request for `device`.
    fn answer(&mut self, device: &str, allow: bool) {
        let ask = self.next(FROM_MEDIA_ASK);
        assert_eq!((ask[1].as_str(), ask[2].as_str()), ("phone", device));
        self.send(TO_MEDIA_ANSWER, &[&ask[0], if allow { "1" } else { "0" }]);
    }

    fn live(&mut self) -> (bool, bool) {
        let f = self.next(FROM_MEDIA_LIVE);
        assert_eq!(f[0], "phone");
        (f[1] == "1", f[2] == "1")
    }
}

#[test]
fn a_page_gets_only_what_the_player_allows() {
    let mut h = Helper::start("media", &["--fake-media"]);
    h.next(FROM_HELLO);
    h.send(TO_FILE, &["phone", "index.html", PAGE]);
    h.send(TO_PAGE, &["phone", "index.html"]);
    assert_eq!(h.said(), "loaded");

    // Blocked, then asked again: nothing was kept in WebView2.
    h.send(TO_MESSAGE, &["phone", r#"{"want":{"audio":true}}"#]);
    h.answer("mic", false);
    assert_eq!(h.said(), "NotAllowedError");
    h.send(TO_MESSAGE, &["phone", r#"{"want":{"audio":true}}"#]);
    h.answer("mic", true);
    assert_eq!(h.live(), (true, false));
    assert_eq!(h.said(), "got audio");
    h.send(TO_MESSAGE, &["phone", r#"{"stop":true}"#]);
    assert_eq!(h.live(), (false, false));

    // The screen: refused, and the player is not even asked (a request would be an unanswered one here).
    h.send(TO_MESSAGE, &["phone", r#"{"screen":true}"#]);
    assert_eq!(h.said(), "NotAllowedError");

    // The webcam, taken back while in use: the page is loaded again.
    h.send(TO_MESSAGE, &["phone", r#"{"want":{"video":true}}"#]);
    h.answer("cam", true);
    assert_eq!(h.live(), (false, true));
    assert_eq!(h.said(), "got video");
    h.send(TO_MEDIA_REVOKE, &["phone", "cam"]);
    assert_eq!(h.live(), (false, false));
    assert_eq!(h.said(), "loaded");
    h.send(TO_MESSAGE, &["phone", r#"{"want":{"video":true}}"#]);
    h.answer("cam", false);
    assert_eq!(h.said(), "NotAllowedError");
}
