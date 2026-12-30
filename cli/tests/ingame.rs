//! The launcher's page in the game (cli/src/ingame.rs) in a real WebView2, with this test as the game: what they say to
//! each other over the pipes. No picture: this "game" has no window, and Windows' capture refuses every window on GitHub's
//! machines. Windows only.
#![cfg(windows)]

use std::io::{BufRead, BufReader, Write};
use std::process::{Child, Command, Stdio};
use std::sync::mpsc::{channel, Receiver};
use std::time::Duration;

struct Launcher {
    child: Child,
    heard: Receiver<String>,
    data: std::path::PathBuf,
    /// Lines read while another was awaited.
    waiting: Vec<String>,
}

impl Drop for Launcher {
    fn drop(&mut self) {
        let _ = self.child.kill();
        let _ = self.child.wait();
        let _ = std::fs::remove_dir_all(&self.data); // best effort: WebView2's processes may still be closing
    }
}

impl Launcher {
    /// `script` runs in the page after its first list.
    fn start(name: &str, script: &str) -> Launcher {
        let data = std::env::temp_dir().join(format!("vimp-ingame-{name}-{}", std::process::id()));
        std::fs::create_dir_all(&data).unwrap();
        let mut child = Command::new(env!("CARGO_BIN_EXE_vimp"))
            .args(["ingame", "--pid", &std::process::id().to_string(), "--server", "127.0.0.1:7788"])
            .env("LOCALAPPDATA", &data)
            .env("APPDATA", &data)
            .env("VIMP_UI_EVAL", script)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .spawn()
            .unwrap();
        let out = BufReader::new(child.stdout.take().unwrap());
        let (tx, heard) = channel();
        std::thread::spawn(move || {
            for line in out.lines().map_while(Result::ok) {
                println!("{line}");
                let _ = tx.send(line);
            }
        });
        Launcher { child, heard, data, waiting: Vec::new() }
    }

    fn say(&mut self, line: &str) {
        writeln!(self.child.stdin.as_mut().unwrap(), "{line}").unwrap();
    }

    fn hears(&mut self, start: &str) -> String {
        if let Some(at) = self.waiting.iter().position(|l| l.starts_with(start)) {
            return self.waiting.remove(at);
        }
        loop {
            let line = self.heard.recv_timeout(Duration::from_secs(60)).unwrap_or_else(|e| panic!("no {start:?}: {e}"));
            if line.starts_with(start) {
                return line;
            }
            self.waiting.push(line);
        }
    }
}

const POST: &str = "const post = m => window.ipc.postMessage(JSON.stringify(m));";

#[test]
fn the_page_opens_joins_and_closes() {
    // It is the launcher's own page, it knows where it is, and its Connect and its X reach the game.
    let mut page = Launcher::start(
        "join",
        &format!(
            "{POST} setTimeout(() => {{
                if (!window.vimpInGame || !document.documentElement.classList.contains('ingame') || !document.querySelector('#nav')) return;
                post({{ cmd: 'win', what: 'max' }});
                post({{ cmd: 'direct', addr: '127.0.0.1:9', serverName: 'Nobody' }});
                setTimeout(() => post({{ cmd: 'win', what: 'close' }}), 300);
            }}, 500)"
        ),
    );
    page.hears("VIMP1\thello");
    page.say("something a library wrote");
    page.say("VIMP1\topen");
    page.hears("VIMP1\tclose");
    let join = page.hears("VIMP1\tjoin\t");
    assert!(join.starts_with("VIMP1\tjoin\t127.0.0.1:9\tNobody\t"), "{join}");
}

#[test]
fn it_ends_with_the_game() {
    let mut page = Launcher::start("end", "");
    page.hears("VIMP1\thello");
    drop(page.child.stdin.take()); // the game is gone
    for _ in 0..100 {
        if page.child.try_wait().unwrap().is_some() {
            return;
        }
        std::thread::sleep(Duration::from_millis(100));
    }
    panic!("vimp ingame is still there without its game");
}
