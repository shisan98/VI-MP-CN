//! A resource page that tries to put files on the player's disk, in a real `vimp nui` (WebView2). Windows only, as
//! `vimp nui` is.
#![cfg(windows)]

mod nui_helper;
use nui_helper::Helper;

// The kinds of cli/src/nui.rs.
const TO_FILE: u8 = 1;
const TO_PAGE: u8 = 2;
const FROM_CALL: u8 = 10;
const FROM_HELLO: u8 = 11;

const PAGE: &str = r#"<!DOCTYPE html><html><head></head><body><script>
const say = text => fetch('https://phone/said', { method: 'POST', body: JSON.stringify(text) }).catch(() => {});
const a = document.createElement('a');
a.href = URL.createObjectURL(new Blob(['a page wrote this']));
a.download = 'FILE';
document.body.append(a);
a.click();
setTimeout(() => say('tried'), 3000);
</script></body></html>"#;

#[test]
fn a_page_cannot_download() {
    let file = format!("vimp-nui-test-{}.txt", std::process::id());
    let saved = std::path::Path::new(&std::env::var("USERPROFILE").unwrap()).join("Downloads").join(&file);
    let mut h = Helper::start("download", &[]);
    h.next(FROM_HELLO);
    h.send(TO_FILE, &["phone", "index.html", &PAGE.replace("FILE", &file)]);
    h.send(TO_PAGE, &["phone", "index.html"]);
    assert_eq!(h.next(FROM_CALL)[2], "\"tried\"");
    let there = saved.exists();
    let _ = std::fs::remove_file(&saved);
    assert!(!there, "the page saved {}", saved.display());
}
