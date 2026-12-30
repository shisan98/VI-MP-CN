//! Says that VI:MP is open, so the launcher and vimp.app can show how many people are online: a random id to
//! `POST https://masterlist.vimp.app/online`, every 2 minutes, while the window or a game it started is open.
//!
//! The id is made each time the window opens and is not saved: it only keeps one person from counting twice (the
//! window hands it to the game it starts, so a game left open without the window still counts, once). Nothing else is
//! sent (docs/SECURITY.md).

use std::io::Write;
use std::process::Stdio;
use std::time::Duration;

use crate::update;

const URL: &str = "https://masterlist.vimp.app/online";
const EVERY: Duration = Duration::from_secs(120);
/// How the window's id reaches `vimp play` and the process that follows the game.
pub const ENV: &str = "VIMP_ONLINE_ID";

/// The id of the window that started this process, or a new one.
pub fn id() -> String {
    std::env::var(ENV).ok().filter(|v| valid(v)).unwrap_or_else(crate::gamelink::random_hex)
}

fn valid(id: &str) -> bool {
    id.len() == 32 && id.bytes().all(|b| matches!(b, b'0'..=b'9' | b'a'..=b'f'))
}

/// Says so now and every 2 minutes, for as long as this process runs. `masterlist` (config.ini) is read each time:
/// with a list of one's own, VI:MP's is told nothing.
pub fn start(id: String, masterlist: impl Fn() -> Option<String> + Send + 'static) {
    std::thread::spawn(move || loop {
        if tells(masterlist()) {
            say(&id);
        }
        std::thread::sleep(EVERY);
    });
}

fn tells(masterlist: Option<String>) -> bool {
    crate::masterlist::url(masterlist) == crate::masterlist::URL
}

/// One request. A failure is nothing to tell anyone about: the next one is 2 minutes away.
fn say(id: &str) {
    let child = update::tool("curl")
        .args(["-fsS", "--proto", "=https", "--max-time", "6", "-H", "Content-Type: application/json", "-A"])
        .arg(format!("VI-MP-launcher/{}", update::current()))
        .args(["--data-binary", "@-", URL])
        .stdin(Stdio::piped())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .spawn();
    if let Ok(mut c) = child {
        if let Some(mut i) = c.stdin.take() {
            let _ = i.write_all(format!("{{\"id\":\"{id}\"}}").as_bytes());
        }
        let _ = c.wait();
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn an_id_is_random_and_as_the_masterlist_takes_it() {
        let (a, b) = (crate::gamelink::random_hex(), crate::gamelink::random_hex());
        assert!(valid(&a) && valid(&b) && a != b);
        assert!(!valid("") && !valid(&a[1..]) && !valid(&"G".repeat(32)));
    }

    #[test]
    fn a_list_of_ones_own_tells_nothing() {
        assert!(tells(None) && tells(Some(" ".into())));
        assert!(!tells(Some("file:///C:/list.json".into())));
        assert!(!tells(Some("https://example.com/servers".into())));
    }
}
