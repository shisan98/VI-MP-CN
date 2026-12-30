//! Chromium (CEF) for resource pages: about 200 MB that change only when VI:MP moves to another Chromium, so a
//! release carries them in a zip of their own and the launcher takes it once, in the background. Until they are in
//! place the client shows the pages with WebView2 (client/nui.cpp, preferredHelper).
//!
//! `nui-cef\chromium.txt` comes with every release: the Chromium VI:MP's own two DLLs beside it were built for, and
//! the zip's name, size and SHA-256. `nui-cef\chromium-installed.txt` is written last, once every file is in place.

use std::fs::File;
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};
use std::process::Stdio;
use std::time::{Duration, Instant};

use crate::update;
const REPO: &str = "VI-MP/VI-MP";

pub const FOLDER: &str = "nui-cef";
const WANTED: &str = "chromium.txt";
const INSTALLED: &str = "chromium-installed.txt";
/// What the folder must have after unzipping.
const NEEDED: [&str; 3] = ["vimp_nui_game.exe", "libcef.dll", "icudtl.dat"];
const TRIES: u32 = 4;

#[derive(Debug, Clone, PartialEq)]
pub struct Wanted {
    pub version: String,
    pub asset: String,
    pub size: u64,
    pub sha256: String,
}

fn parse(text: &str) -> Option<Wanted> {
    let get = |key: &str| {
        text.lines().find_map(|l| l.split_once('=').filter(|(k, _)| k.trim() == key).map(|(_, v)| v.trim().to_string()))
    };
    let plain = |s: &String| !s.is_empty() && s.bytes().all(|b| b.is_ascii_alphanumeric() || b".-_+".contains(&b)) && !s.contains("..");
    Some(Wanted {
        version: get("version").filter(plain)?,
        asset: get("asset").filter(plain).filter(|a| a.ends_with(".zip"))?,
        size: get("size")?.parse().ok().filter(|n| *n > 0)?,
        sha256: get("sha256").filter(|h| h.len() == 64 && h.bytes().all(|b| b.is_ascii_hexdigit()))?.to_ascii_lowercase(),
    })
}

/// The Chromium this version needs and `dir` does not have. None when it is there, or the release brings none.
pub fn missing(dir: &Path) -> Option<Wanted> {
    let dir = dir.join(FOLDER);
    let wanted = parse(&std::fs::read_to_string(dir.join(WANTED)).ok()?)?;
    let have = std::fs::read_to_string(dir.join(INSTALLED)).unwrap_or_default();
    let complete = have.trim() == wanted.version && NEEDED.iter().all(|f| dir.join(f).is_file());
    (!complete).then_some(wanted)
}

/// This version's own release carries it. In a test (docs/UPDATES.md) VIMP_CHROMIUM_URL says where.
fn address(w: &Wanted) -> String {
    format!("https://github.com/{REPO}/releases/download/v{}/{}", update::current(), w.asset.replace('+', "%2B"))
}

/// Our own copy of the download while it comes: nobody else writes it, so a second VI:MP gives up at once.
fn open_part(path: &Path) -> Result<File, String> {
    let mut o = File::options();
    o.create(true).write(true).truncate(false); // not append: that cannot shorten it
    #[cfg(windows)]
    {
        use std::os::windows::fs::OpenOptionsExt;
        o.share_mode(0);
    }
    let mut file = o.open(path).map_err(|e| format!("cannot write {}: {e}", path.display()))?;
    file.seek(SeekFrom::End(0)).map_err(|e| e.to_string())?;
    Ok(file)
}

/// Downloads the zip into `part`, from where an earlier try stopped. `progress(done)` says whether to go on.
fn fetch(w: &Wanted, part: &Path, progress: &mut impl FnMut(u64) -> bool) -> Result<(), String> {
    let url = address(w);
    if !url.starts_with("https://github.com/VI-MP/VI-MP/releases/download/") {
        return Err(format!("{} is not on {REPO}'s releases ({url})", w.asset));
    }
    let mut error = String::new();
    for attempt in 0..TRIES {
        if attempt > 0 {
            std::thread::sleep(Duration::from_secs(2 * u64::from(attempt)));
        }
        let mut file = open_part(part)?;
        let mut done = file.metadata().map_err(|e| e.to_string())?.len();
        if done > w.size {
            file.set_len(0).and_then(|()| file.rewind()).map_err(|e| e.to_string())?;
            done = 0;
        }
        if done == w.size {
            return Ok(());
        }
        // Through our hands instead of -o: when VI:MP closes, curl loses its pipe and stops too.
        let mut child = update::tool("curl").args(["-q","-fsSL","--proto","=https","--proto-redir","=https","--max-redirs","5",&url])
            .args(["--speed-limit", "1024", "--speed-time", "60", "-C", &done.to_string()])
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .spawn()
            .map_err(|e| format!("cannot run curl.exe: {e}"))?;
        let mut out = child.stdout.take().ok_or("curl.exe has no output")?;
        let mut buf = vec![0u8; 256 * 1024];
        let copied = loop {
            match out.read(&mut buf) {
                Ok(0) => break Ok(()),
                Ok(n) => {
                    done += n as u64;
                    if done > w.size {
                        break Err(format!("the download is larger than the {} bytes it should be", w.size));
                    }
                    if let Err(e) = file.write_all(&buf[..n]) {
                        break Err(format!("cannot write {}: {e}", part.display()));
                    }
                    if !progress(done) {
                        break Err("stopped".into());
                    }
                }
                Err(e) => break Err(format!("cannot read from curl.exe: {e}")),
            }
        };
        if let Err(e) = copied {
            let _ = child.kill();
            let _ = child.wait();
            return Err(e);
        }
        let end = child.wait_with_output().map_err(|e| e.to_string())?;
        if end.status.success() && done == w.size {
            return Ok(());
        }
        error = String::from_utf8_lossy(&end.stderr).trim().to_string();
        if end.status.code() == Some(33) {
            let _ = file.set_len(0); // the server does not go on from the middle
        }
    }
    Err(format!("the download stopped: {error}"))
}

/// Downloads, checks and puts in place what `missing` found. Anything that goes wrong leaves WebView2 in charge.
pub fn install(dir: &Path, w: &Wanted, mut progress: impl FnMut(u64, u64) -> bool) -> Result<(), String> {
    let work = std::env::temp_dir().join("vimp-chromium").join(&w.sha256);
    std::fs::create_dir_all(&work).map_err(|e| format!("cannot make {}: {e}", work.display()))?;
    let part = work.join("chromium.zip");
    let mut last = Instant::now();
    fetch(w, &part, &mut |done| {
        if last.elapsed() < Duration::from_millis(250) && done != w.size {
            return true;
        }
        last = Instant::now();
        progress(done, w.size)
    })?;
    let checked = update::sha256_file(&part).and_then(|have| update::verify(&have, &w.sha256, &w.asset));
    if checked.is_err() {
        let _ = std::fs::remove_dir_all(&work);
    }
    checked?;
    let files = work.join("files");
    let _ = std::fs::remove_dir_all(&files);
    std::fs::create_dir_all(&files).map_err(|e| format!("cannot make {}: {e}", files.display()))?;
    let out = update::tool("tar").arg("-xf").arg(&part).arg("-C").arg(&files).output().map_err(|e| format!("cannot run tar.exe: {e}"))?;
    if !out.status.success() {
        return Err(format!("cannot unzip {}: {}", w.asset, String::from_utf8_lossy(&out.stderr).trim()));
    }
    if let Some(f) = NEEDED.iter().find(|f| !files.join(FOLDER).join(f).is_file()) {
        return Err(format!("{} has no {FOLDER}/{f}", w.asset));
    }
    // VI:MP may have been closed or updated meanwhile: what is wanted now is what counts.
    if missing(dir).as_ref() != Some(w) {
        return Err("another version of VI:MP is being installed".into());
    }
    let stamp: PathBuf = dir.join(FOLDER).join(INSTALLED);
    match std::fs::remove_file(&stamp) {
        Err(e) if e.kind() != std::io::ErrorKind::NotFound => return Err(format!("cannot replace {}: {e}", stamp.display())),
        _ => {}
    }
    update::install_chromium(&files, dir)?;
    std::fs::write(&stamp, format!("{}\n", w.version)).map_err(|e| format!("cannot write {}: {e}", stamp.display()))?;
    let _ = std::fs::remove_dir_all(std::env::temp_dir().join("vimp-chromium"));
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    const TEXT: &str = "version=158.0.7\nasset=VI-MP-chromium-158.0.7-x64.zip\nsize=12\n";

    #[test]
    fn reads_only_a_complete_safe_list() {
        let sum = "AB".repeat(32);
        let w = parse(&format!("{TEXT}sha256={sum}\r\n")).unwrap();
        assert_eq!((w.version.as_str(), w.size, w.sha256), ("158.0.7", 12, sum.to_ascii_lowercase()));
        assert!(parse(TEXT).is_none());
        let full = format!("{TEXT}sha256={sum}");
        for (a, b) in [("size=12", "size=0"), ("size=12", "size=x"), ("VI-MP-ch", "../ch"), ("x64.zip", "x64.exe"), ("asset=VI", "asset=a/b")] {
            assert!(parse(&full.replace(a, b)).is_none(), "{b}");
        }
    }

    #[test]
    fn missing_until_the_same_chromium_is_whole() {
        let dir = std::env::temp_dir().join(format!("vimp-chromium-test-{}", std::process::id()));
        let cef = dir.join(FOLDER);
        std::fs::create_dir_all(&cef).unwrap();
        assert!(missing(&dir).is_none(), "a release without Chromium asks for none");
        std::fs::write(cef.join(WANTED), format!("{TEXT}sha256={}", "0".repeat(64))).unwrap();
        assert!(missing(&dir).is_some());
        for f in NEEDED {
            std::fs::write(cef.join(f), "x").unwrap();
        }
        std::fs::write(cef.join(INSTALLED), "157.0.1\n").unwrap();
        assert!(missing(&dir).is_some(), "another Chromium's files");
        std::fs::write(cef.join(INSTALLED), "158.0.7\r\n").unwrap();
        assert!(missing(&dir).is_none());
        std::fs::remove_file(cef.join(NEEDED[1])).unwrap();
        assert!(missing(&dir).is_some());
        std::fs::remove_dir_all(&dir).unwrap();
    }

    /// A whole install from a packed release folder, with no window: VIMP_UPDATE_URL set, VIMP_CHROMIUM_URL the
    /// file:// address of its Chromium zip and VIMP_TEST_INSTALL a copy of the folder to install into.
    #[test]
    #[ignore]
    fn chromium_live() {
        let dir = PathBuf::from(std::env::var_os("VIMP_TEST_INSTALL").unwrap());
        let wanted = missing(&dir).expect("Chromium is missing");
        let part = std::env::temp_dir().join("vimp-chromium").join(&wanted.sha256).join("chromium.zip");
        let _ = std::fs::remove_file(&part); // a whole one from an earlier run would leave nothing to stop
        assert_eq!(install(&dir, &wanted, |_, _| false).unwrap_err(), "stopped");
        let first = std::fs::metadata(&part).unwrap().len().min(wanted.size / 2); // a disk may be done before it stops
        assert!(first > 0);
        {
            let other = open_part(&part).unwrap();
            other.set_len(first).unwrap();
            assert!(install(&dir, &wanted, |_, _| true).is_err(), "two at once");
        }
        let mut seen = 0;
        fetch(&wanted, &part, &mut |done| {
            seen += 1;
            assert!(seen > 1 || done > first, "goes on from where it stopped");
            true
        })
        .unwrap();
        install(&dir, &wanted, |_, _| true).unwrap();
        assert!(missing(&dir).is_none());
        assert!(!part.exists());
    }
}
