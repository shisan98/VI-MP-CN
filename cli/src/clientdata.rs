//! Where the client keeps what it writes: vimp.ini (the player's settings), its logs, the resources' storage (KVP) and
//! what the player answered. The layer's mods folder holds vimp.dll and nothing else of ours; the rest is in
//! `%APPDATA%\ViMP\client`, one for every game layer. client/datadir.h works out the same folder in the game.
//!
//! VI:MP up to 0.4.0-beta.1 kept all of it beside vimp.asi, in each layer's mods. `adopt` brings those files over when the
//! client is installed, and `hand_back` puts the settings there again for a player who goes back to such a version.

use std::path::{Path, PathBuf};
use std::time::SystemTime;

use crate::modguard::CONSOLE_DIR;
use crate::runtime::Runtime;

/// The data folder: VIMP_DATA_DIR (tests, two games that must not share it), else `%APPDATA%\ViMP\client`. The layer's
/// mods folder when the client could not use that one: it falls back to its own folder too.
pub fn dir(rt: &Runtime) -> PathBuf {
    if cfg!(test) {
        return rt.mods.with_file_name("client-data"); // never this PC's own
    }
    let set = |k: &str| std::env::var_os(k).filter(|v| !v.is_empty()).map(PathBuf::from);
    set("VIMP_DATA_DIR")
        .or_else(|| set("APPDATA").map(|a| a.join("ViMP").join("client")))
        .filter(|d| std::fs::create_dir_all(d).is_ok() && client_can_name(d))
        .unwrap_or_else(|| rt.mods.clone())
}

/// Whether the Windows code page can write this path, or its short name (`ansi` in client/datadir.h): the client opens
/// its files with it. It cannot for, say, a user called in Cyrillic on a Spanish Windows whose disk has no short names.
#[cfg(windows)]
fn client_can_name(dir: &Path) -> bool {
    use std::os::windows::ffi::OsStrExt;
    #[link(name = "kernel32")]
    extern "system" {
        fn GetACP() -> u32;
        fn GetShortPathNameW(long: *const u16, short: *mut u16, len: u32) -> u32;
        fn WideCharToMultiByte(cp: u32, flags: u32, w: *const u16, wn: i32, s: *mut u8, sn: i32, default: *const u8, lost: *mut i32) -> i32;
    }
    const CP_UTF8: u32 = 65001;
    const WC_NO_BEST_FIT_CHARS: u32 = 0x400;
    let exact = |w: &[u16]| {
        let mut lost = 0;
        let n = unsafe {
            WideCharToMultiByte(0, WC_NO_BEST_FIT_CHARS, w.as_ptr(), w.len() as i32, std::ptr::null_mut(), 0, std::ptr::null(), &mut lost)
        };
        n > 0 && lost == 0
    };
    let wide: Vec<u16> = dir.as_os_str().encode_wide().chain([0]).collect();
    if unsafe { GetACP() } == CP_UTF8 || exact(&wide[..wide.len() - 1]) {
        return true;
    }
    let mut short = vec![0u16; 1024];
    let n = unsafe { GetShortPathNameW(wide.as_ptr(), short.as_mut_ptr(), short.len() as u32) } as usize;
    n > 0 && n < short.len() && exact(&short[..n])
}

#[cfg(not(windows))]
fn client_can_name(_: &Path) -> bool {
    true
}

/// The client's vimp.ini, where the next game reads it.
pub fn ini(rt: &Runtime) -> PathBuf {
    dir(rt).join("vimp.ini")
}

/// The vimp.ini that holds the player's settings now. After an update that is still the one in the layer's mods, until
/// the next install brings it over (`adopt`): the older client may be playing with it.
pub fn current_ini(rt: &Runtime) -> PathBuf {
    let (new, old) = (ini(rt), rt.mods.join("vimp.ini"));
    if old.is_file() && (!new.is_file() || changed(&old) >= changed(&new)) {
        old
    } else {
        new
    }
}

fn changed(p: &Path) -> SystemTime {
    std::fs::metadata(p).and_then(|m| m.modified()).unwrap_or(SystemTime::UNIX_EPOCH)
}

/// Whether a file of a mods folder is one an older client wrote there (vimp.ini, vimp-host.log, vimp-<name>.log and
/// the ones kept from sessions before, vimp-kvp-*.txt, recordings...) or read there. Never a program.
fn is_ours(name: &str) -> bool {
    let n = name.to_ascii_lowercase();
    matches!(n.as_str(), "vimp.ini" | "vimp.log" | "overlay-legacy-dpi.txt" | "overlay-focus-only.txt")
        || n.starts_with("vimp-") && [".log", ".txt", ".csv", ".jsonl", ".run"].iter().any(|e| n.ends_with(e))
}

/// Moves what an older client left in the layer's mods to the data folder. Of two files of one name (two layers had
/// VI:MP, each with its settings) the one changed last is used and the other is kept in `old`. A file a game still
/// holds stays for the next time. The names moved.
pub fn adopt(rt: &Runtime) -> Vec<String> {
    let data = dir(rt);
    let same = |a: &Path, b: &Path| a == b || a.canonicalize().is_ok_and(|a| b.canonicalize().is_ok_and(|b| a == b));
    if std::fs::create_dir_all(&data).is_err() || same(&data, &rt.mods) {
        return Vec::new();
    }
    let mut moved = bring(&rt.mods, &data, &data.join("old"), is_ours);
    let console = rt.mods.join(CONSOLE_DIR);
    if console.is_dir() && std::fs::create_dir_all(data.join(CONSOLE_DIR)).is_ok() {
        moved.extend(bring(&console, &data.join(CONSOLE_DIR), &data.join("old").join(CONSOLE_DIR), |_| true));
        let _ = std::fs::remove_dir(&console); // only when nothing stayed in it
    }
    moved.sort();
    moved
}

/// Moves the files of `from` that `take` says to `to`; of two of one name, the one that loses goes to `old`.
fn bring(from: &Path, to: &Path, old: &Path, take: fn(&str) -> bool) -> Vec<String> {
    let mut moved = Vec::new();
    for e in std::fs::read_dir(from).into_iter().flatten().flatten() {
        let name = e.file_name();
        if !take(&name.to_string_lossy()) || !e.path().is_file() {
            continue;
        }
        let (src, dst) = (e.path(), to.join(&name));
        let r = if !dst.exists() {
            move_file(&src, &dst)
        } else if changed(&src) >= changed(&dst) {
            std::fs::create_dir_all(old).and_then(|()| move_file(&dst, &old.join(&name))).and_then(|()| {
                move_file(&src, &dst).inspect_err(|_| {
                    let _ = move_file(&old.join(&name), &dst);
                })
            })
        } else {
            std::fs::create_dir_all(old).and_then(|()| move_file(&src, &old.join(&name)))
        };
        if r.is_ok() {
            moved.push(name.to_string_lossy().into_owned());
        }
    }
    moved
}

/// Renames, or copies to another drive (the date goes with it: it says which settings are newer).
fn move_file(src: &Path, dst: &Path) -> std::io::Result<()> {
    if std::fs::rename(src, dst).is_ok() {
        return Ok(());
    }
    let when = changed(src);
    std::fs::copy(src, dst)?;
    let _ = set_changed(dst, when);
    std::fs::remove_file(src).inspect_err(|_| {
        let _ = std::fs::remove_file(dst);
    })
}

/// Gives a file its date back, after a change that is not the player's.
pub fn set_changed(p: &Path, when: SystemTime) -> std::io::Result<()> {
    std::fs::OpenOptions::new().write(true).open(p)?.set_modified(when)
}

/// The date of a file, for `set_changed`; None when it is not there.
pub fn date(p: &Path) -> Option<SystemTime> {
    std::fs::metadata(p).and_then(|m| m.modified()).ok()
}

/// After going back to a VI:MP that keeps its files in the layer's mods: the player's settings and binds go there
/// too, and vimp.dll comes out (a client beside vimp.asi stays off anyway). The data folder keeps its copy.
pub fn hand_back(rt: &Runtime) -> std::io::Result<()> {
    let (from, to) = (current_ini(rt), rt.mods.join("vimp.ini"));
    if from.is_file() && from != to {
        std::fs::create_dir_all(&rt.mods)?;
        std::fs::copy(&from, &to)?;
        set_changed(&to, changed(&from))?;
    }
    let (from, to) = (dir(rt).join(CONSOLE_DIR), rt.mods.join(CONSOLE_DIR));
    if from.is_dir() && !to.exists() {
        std::fs::create_dir_all(&to)?;
        for e in std::fs::read_dir(&from)?.flatten().filter(|e| e.path().is_file()) {
            std::fs::copy(e.path(), to.join(e.file_name()))?;
        }
    }
    let _ = std::fs::remove_file(rt.mods.join(crate::CLIENT)); // a game that holds it: it stays, off
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_the_clients_own_files_are_moved() {
        for n in ["vimp.ini", "VIMP.INI", "vimp.log", "vimp-host.log", "vimp-Ana-anterior.log", "vimp-Ana-sesion.txt", "vimp-kvp-v2-abc.txt", "vimp-nui-media.txt", "vimp-rec-x.csv", "vimp-Ana.trace.jsonl", "vimp-natives.run"] {
            assert!(is_ours(n), "{n}");
        }
        for n in ["vimp.dll", "vimp.asi", "vimp_stream.dll", "vimp-tool.dll", "ViceHook.log", "menu.ini", "vimp.ini.bak", "vimp.exe"] {
            assert!(!is_ours(n), "{n}");
        }
    }
}
