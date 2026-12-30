//! A resource page's sound starts without a click (as in FiveM, where nothing on the screen can be clicked before a
//! page asks for the focus): an `<audio>` may play, in a real `vimp nui`. With VIMP_TEST_NUI_EXE it runs against the
//! CEF helper. Whether the sound comes out is the PC's: a machine without speakers (GitHub's runners) has an
//! AudioContext that never runs, so that part is printed, not checked. Windows only.
#![cfg(windows)]

mod nui_helper;
use nui_helper::Helper;

// The kinds of cli/src/nui.rs.
const TO_FILE: u8 = 1;
const TO_PAGE: u8 = 2;
const FROM_CALL: u8 = 10;
const FROM_HELLO: u8 = 11;

const PAGE: &str = r#"<!DOCTYPE html><html><head></head><body><script>
const say = text => fetch('https://radio/said', { method: 'POST', body: JSON.stringify(text) }).catch(() => {});
// Half a second of a 440 Hz tone, as a WAV file.
function wav() {
    const rate = 22050, n = rate / 2, b = new DataView(new ArrayBuffer(44 + n * 2));
    const str = (o, s) => [...s].forEach((c, i) => b.setUint8(o + i, c.charCodeAt(0)));
    str(0, 'RIFF'); b.setUint32(4, 36 + n * 2, true); str(8, 'WAVEfmt '); b.setUint32(16, 16, true);
    b.setUint16(20, 1, true); b.setUint16(22, 1, true); b.setUint32(24, rate, true); b.setUint32(28, rate * 2, true);
    b.setUint16(32, 2, true); b.setUint16(34, 16, true); str(36, 'data'); b.setUint32(40, n * 2, true);
    for (let i = 0; i < n; i++) b.setInt16(44 + i * 2, Math.sin(i * 2 * Math.PI * 440 / rate) * 8000, true);
    return URL.createObjectURL(new Blob([b.buffer], { type: 'audio/wav' }));
}
(async () => {
    const audio = new Audio(wav());
    let played;
    try { await audio.play(); played = 'played'; } catch (e) { played = e.name; }
    const ctx = new AudioContext();
    const osc = ctx.createOscillator(), gain = ctx.createGain();
    gain.gain.value = 0.01;
    osc.connect(gain).connect(ctx.destination);
    osc.start();
    const t0 = ctx.currentTime, a0 = audio.currentTime;
    await new Promise(r => setTimeout(r, 400));
    say([played, audio.currentTime > a0 ? 'audio moves' : 'audio stuck', ctx.state,
         ctx.currentTime > t0 ? 'clock moves' : 'clock stuck'].join(' '));
})();
</script></body></html>"#;

#[test]
fn a_page_plays_sound_without_a_click() {
    let mut h = Helper::start("audio", &[]);
    h.next(FROM_HELLO);
    h.send(TO_FILE, &["radio", "index.html", PAGE]);
    h.send(TO_PAGE, &["radio", "index.html"]);
    let call = h.next(FROM_CALL);
    assert_eq!((call[0].as_str(), call[1].as_str()), ("radio", "said"));
    let said = call[2].trim_matches('"');
    println!("the page: {said}");
    assert!(said.starts_with("played "), "the browser held the sound until a click: {said}");
}
