//! The game's side of a real `vimp nui` (WebView2, or CEF with VIMP_TEST_NUI_EXE): the socket vimp.dll has with it
//! (client/nui.cpp).

use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream};
use std::process::{Child, Command};
use std::time::{Duration, Instant};

pub struct Helper {
    child: Child,
    game: TcpStream,
    data: std::path::PathBuf,
    /// Frames read while another kind was awaited.
    waiting: Vec<(u8, Vec<String>)>,
}

impl Drop for Helper {
    fn drop(&mut self) {
        let _ = self.child.kill();
        let _ = self.child.wait();
        let _ = std::fs::remove_dir_all(&self.data); // best effort: WebView2's processes may still be closing
    }
}

impl Helper {
    pub fn start(name: &str, args: &[&str]) -> Helper {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let data = std::env::temp_dir().join(format!("vimp-nui-{name}-{}", std::process::id()));
        std::fs::create_dir_all(&data).unwrap();
        // VIMP_TEST_NUI_EXE: another helper with the same arguments, such as the CEF one (nui-cef\vimp_nui_game.exe).
        let exe = std::env::var_os("VIMP_TEST_NUI_EXE").filter(|v| !v.is_empty()).unwrap_or_else(|| env!("CARGO_BIN_EXE_vimp").into());
        let mut child = Command::new(exe)
            .args(["nui", "--port", &listener.local_addr().unwrap().port().to_string()])
            .args(["--pid", &std::process::id().to_string(), "--surface"])
            .args(args)
            .env("LOCALAPPDATA", &data)
            .spawn()
            .unwrap();
        listener.set_nonblocking(true).unwrap();
        let until = Instant::now() + Duration::from_secs(30);
        let game = loop {
            match listener.accept() {
                Ok((s, _)) => break s,
                Err(_) if Instant::now() < until => std::thread::sleep(Duration::from_millis(50)),
                Err(e) => {
                    let _ = child.kill();
                    panic!("vimp nui never connected: {e}");
                }
            }
        };
        game.set_nonblocking(false).unwrap();
        game.set_read_timeout(Some(Duration::from_secs(60))).unwrap();
        Helper { child, game, data, waiting: Vec::new() }
    }

    pub fn send(&mut self, kind: u8, fields: &[&str]) {
        let mut body = vec![kind];
        for f in fields {
            body.extend((f.len() as u32).to_le_bytes());
            body.extend(f.as_bytes());
        }
        self.game.write_all(&(body.len() as u32).to_le_bytes()).unwrap();
        self.game.write_all(&body).unwrap();
    }

    /// The next frame of `kind`; the others wait their turn. All are printed, so a failure shows them.
    pub fn next(&mut self, kind: u8) -> Vec<String> {
        self.next_of(&[kind]).1
    }

    /// The next frame of any of `kinds`, with its kind.
    pub fn next_of(&mut self, kinds: &[u8]) -> (u8, Vec<String>) {
        if let Some(at) = self.waiting.iter().position(|(k, _)| kinds.contains(k)) {
            return self.waiting.remove(at);
        }
        loop {
            let mut len = [0; 4];
            self.game.read_exact(&mut len).unwrap_or_else(|e| panic!("no frame {kinds:?} came: {e}"));
            let mut body = vec![0; u32::from_le_bytes(len) as usize];
            self.game.read_exact(&mut body).unwrap();
            let (mut p, mut fields) = (&body[1..], Vec::new());
            while p.len() >= 4 {
                let n = u32::from_le_bytes(p[..4].try_into().unwrap()) as usize;
                fields.push(String::from_utf8_lossy(&p[4..4 + n]).into_owned());
                p = &p[4 + n..];
            }
            println!("{} {fields:?}", body[0]);
            if kinds.contains(&body[0]) {
                return (body[0], fields);
            }
            self.waiting.push((body[0], fields));
        }
    }
}
