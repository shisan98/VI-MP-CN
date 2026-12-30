//! The client in the game layer's mods only while a game started by VI:MP runs.
//!
//! larp and VODKA load everything in their `mods` folder, so a vimp.asi left there would start VI:MP in a game
//! the player opened on their own. `vimp play` therefore puts the client in (prepare + install), hands the
//! session to a small detached `vimp mods-guard` that follows the game (the layer's process and the ones it
//! starts), and when the last game of VI:MP is gone the files come out again and whatever was there before
//! under the same name (another mod's ViceHook.dll) comes back.
//!
//! VI:MP plays alone in `mods`: whatever else the player has there (trainers, other multiplayers, their folders and
//! settings: `foreign`) waits in `mods.vimp-saved`, beside `mods`, while a game of VI:MP runs, and goes back with the
//! same steps. Files and folders are renamed on their own disk, never copied, so their size does not matter.
//!
//! What is in, and for whom, is a manifest beside config.ini (`mods-installed.txt`): one `file` line per file we
//! put in (with the copy of a file it replaced, if any), one `aside` line per thing of the player's that waits
//! elsewhere (written before it is moved, so a crash in between loses nothing), and one `session` line per live owner (the vimp.exe
//! preparing a start, then the guard), each a pid and its creation time so a reused pid is not mistaken for it.
//! A session whose process is gone (a crash, a closed console) no longer counts: the next `vimp play`, the
//! window, or the guard of another game then takes the files out (`cleanup`).
//!
//! vimp.ini is not one of these files: it holds the player's in-game settings and loads nothing by itself.

use std::path::{Path, PathBuf};
use std::time::{Duration, Instant};

/// An owner of the installed client: a process, by pid and creation time (100 ns since 1601; 0 if unknown).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Session {
    pub pid: u32,
    pub created: u64,
}

impl Session {
    pub fn this_process() -> Session {
        let pid = std::process::id();
        Session { pid, created: sys::created(pid).unwrap_or(0) }
    }

    pub fn of(pid: u32) -> Session {
        Session { pid, created: sys::created(pid).unwrap_or(0) }
    }
}

/// Whether the process of `s` still runs (the real check; tests pass their own).
pub fn alive(s: &Session) -> bool {
    sys::alive(s.pid, s.created)
}

/// One file we put in: where, and the copy of what was there before (to put back), if anything was.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Entry {
    pub dst: PathBuf,
    pub backup: Option<PathBuf>,
}

/// One file or folder of the player's that is not in the mods while VI:MP plays: where it was, and where it waits.
/// Nothing of ours ever takes its place.
#[derive(Clone, Debug, PartialEq, Eq)]
struct Aside {
    dst: PathBuf,
    saved: PathBuf,
}

#[derive(Clone, Default, Debug, PartialEq, Eq)]
struct Manifest {
    files: Vec<Entry>,
    asides: Vec<Aside>,
    sessions: Vec<Session>,
}

impl Manifest {
    fn parse(text: &str) -> Manifest {
        let mut m = Manifest::default();
        for line in text.lines() {
            let f: Vec<&str> = line.split('\t').collect();
            match f.as_slice() {
                ["file", dst, backup] => m.files.push(Entry {
                    dst: PathBuf::from(dst),
                    backup: (!backup.is_empty()).then(|| PathBuf::from(backup)),
                }),
                ["aside", dst, saved] => m.asides.push(Aside { dst: PathBuf::from(dst), saved: PathBuf::from(saved) }),
                ["session", pid, created] => {
                    if let (Ok(pid), Ok(created)) = (pid.parse(), created.parse()) {
                        m.sessions.push(Session { pid, created });
                    }
                }
                _ => {}
            }
        }
        m
    }

    fn text(&self) -> String {
        let mut s = String::from("# VI:MP: the client files `vimp play` put in a game's mods, and who uses them. Not for editing.\n");
        for e in &self.files {
            let b = e.backup.as_ref().map(|b| b.display().to_string()).unwrap_or_default();
            s.push_str(&format!("file\t{}\t{b}\n", e.dst.display()));
        }
        for a in &self.asides {
            s.push_str(&format!("aside\t{}\t{}\n", a.dst.display(), a.saved.display()));
        }
        for x in &self.sessions {
            s.push_str(&format!("session\t{}\t{}\n", x.pid, x.created));
        }
        s
    }

    fn records(&self, dst: &Path) -> bool {
        self.files.iter().any(|e| same_path(&e.dst, dst))
    }
}

fn same_path(a: &Path, b: &Path) -> bool {
    a.as_os_str().to_string_lossy().eq_ignore_ascii_case(&b.as_os_str().to_string_lossy())
}

/// Other multiplayer clients a game layer loads from the same mods folder, lower case: AmericasM's, and SixM's two
/// (with them in the game, VI:MP could create no vehicle and no player). Only for a mods folder that may hold more
/// than mods ([`foreign`]).
const OTHER_CLIENTS: &[&str] = &["americasm.asi", "sixm.dll", "sixm_host.dll"];

/// Whether `p` cannot share a game with VI:MP, whatever a server allows: another multiplayer's client, or a
/// ViceHook.dll (it hooks the same places as VI:MP, and larp leaves every .asi beside one to it).
pub fn never_beside_vimp(p: &Path) -> bool {
    p.file_name().is_some_and(|n| {
        let n = n.to_string_lossy().to_ascii_lowercase();
        n == "vicehook.dll" || OTHER_CLIENTS.contains(&n.as_str())
    })
}

/// Whether a layer would load this file as a program.
fn is_program(name: &str) -> bool {
    [".asi", ".dll", ".exe"].iter().any(|e| name.ends_with(e))
}

/// The folder where the client's F8 console keeps its binds, in `mods`. Ours as long as it holds only text.
pub const CONSOLE_DIR: &str = "vimp-console";

/// Whether there is anything in folder `d` that could bring code into a game: a program, or another folder.
fn holds_program(d: &Path) -> bool {
    std::fs::read_dir(d).map_or(true, |x| x.flatten().any(|e| may_load(&e.path())))
}

/// What is in `mods` and is not VI:MP's: it goes aside while a game of VI:MP runs. `ours` are the names of VI:MP's
/// programs (lower case); a program called anything else is someone else's, also `vimp-something.dll`. Files that
/// are not programs are ours when their name starts with `vimp` (vimp.ini, logs, resources' storage).
/// A folder not called `mods` (a custom layer's `runtime_mods`) may be the game's own: there, only the known
/// [`OTHER_CLIENTS`].
pub fn foreign(mods: &Path, ours: &[&str]) -> Vec<PathBuf> {
    let only_mods = is_mods_folder(mods);
    let Ok(entries) = std::fs::read_dir(mods) else { return Vec::new() };
    let mut found: Vec<PathBuf> = entries
        .flatten()
        .filter(|e| {
            let name = e.file_name().to_string_lossy().to_ascii_lowercase();
            let file = e.path().is_file();
            if !only_mods {
                return file && OTHER_CLIENTS.contains(&name.as_str());
            }
            if !file {
                return name != CONSOLE_DIR || holds_program(&e.path());
            }
            if is_program(&name) {
                return !ours.contains(&name.as_str());
            }
            // The two overlay-*.txt switch the client's overlay; .vimp-saved is what VI:MP up to 0.3.10 set aside here.
            !(name.starts_with("vimp") || name == "overlay-focus-only.txt" || name == "overlay-legacy-dpi.txt" || name.contains(".vimp-saved"))
        })
        .map(|e| e.path())
        .collect();
    found.sort();
    found
}

fn is_mods_folder(p: &Path) -> bool {
    p.file_name().is_some_and(|n| n.eq_ignore_ascii_case("mods"))
}

/// Whether `p` can bring code into a game: a program, or a folder (which may hold one).
pub fn may_load(p: &Path) -> bool {
    !p.is_file() || p.file_name().is_some_and(|n| is_program(&n.to_string_lossy().to_ascii_lowercase()))
}

/// A file to put in, and whether whatever is already there under its name is ours (another VI:MP install,
/// to replace and later take out) or someone else's (to keep aside and put back).
pub struct Want {
    pub dst: PathBuf,
    pub existing_is_ours: bool,
}

/// The manifest of one config folder. Every change takes `<manifest>.lock` first: a guard ending while another
/// game starts must not lose the other's line.
pub struct Guard {
    pub manifest: PathBuf,
}

/// What taking the client out did.
#[derive(Default, Debug, PartialEq, Eq)]
pub struct Removed {
    /// Files of ours that are gone now.
    pub removed: Vec<PathBuf>,
    /// Files that were there before and are back.
    pub restored: Vec<PathBuf>,
    /// Files a running program still holds: they stay listed, and go at the next cleanup.
    pub held: Vec<PathBuf>,
    /// Older copies that stay where they waited: the player put another one in the mods while VI:MP played.
    pub kept: Vec<PathBuf>,
}

impl Removed {
    pub fn lines(&self) -> Vec<String> {
        let mut v: Vec<String> = self.removed.iter().map(|p| format!("removed {}", p.display())).collect();
        v.extend(self.restored.iter().map(|p| format!("put back the one that was there before: {}", p.display())));
        v.extend(self.kept.iter().map(|p| format!("a newer one is in the mods, so the older one stays in {}", p.display())));
        v.extend(self.held.iter().map(|p| format!("{} is still in use; it goes next time", p.display())));
        v
    }

    pub fn is_empty(&self) -> bool {
        self.removed.is_empty() && self.restored.is_empty() && self.held.is_empty() && self.kept.is_empty()
    }
}

struct Lock(PathBuf);

impl Drop for Lock {
    fn drop(&mut self) {
        let _ = std::fs::remove_file(&self.0);
    }
}

impl Guard {
    pub fn new(manifest: PathBuf) -> Guard {
        Guard { manifest }
    }

    fn lock(&self) -> Result<Lock, String> {
        let path = PathBuf::from(format!("{}.lock", self.manifest.display()));
        if let Some(d) = path.parent() {
            let _ = std::fs::create_dir_all(d);
        }
        let start = Instant::now();
        loop {
            match std::fs::OpenOptions::new().write(true).create_new(true).open(&path) {
                Ok(_) => return Ok(Lock(path)),
                Err(e) if e.kind() == std::io::ErrorKind::AlreadyExists => {
                    // A lock left by a process that died while holding it: older than a few seconds.
                    let stale = std::fs::metadata(&path)
                        .and_then(|m| m.modified())
                        .ok()
                        .and_then(|t| t.elapsed().ok())
                        .is_some_and(|age| age > Duration::from_secs(10));
                    if stale {
                        let _ = std::fs::remove_file(&path);
                    } else if start.elapsed() > Duration::from_secs(15) {
                        return Err(format!("{} is busy (another vimp?)", path.display()));
                    } else {
                        std::thread::sleep(Duration::from_millis(50));
                    }
                }
                Err(e) => return Err(format!("cannot write {}: {e}", path.display())),
            }
        }
    }

    fn load(&self) -> Manifest {
        Manifest::parse(&std::fs::read_to_string(&self.manifest).unwrap_or_default())
    }

    fn store(&self, m: &Manifest) -> Result<(), String> {
        if m.files.is_empty() && m.asides.is_empty() && m.sessions.is_empty() {
            return match std::fs::remove_file(&self.manifest) {
                Err(e) if e.kind() != std::io::ErrorKind::NotFound => Err(format!("cannot remove {}: {e}", self.manifest.display())),
                _ => Ok(()),
            };
        }
        if let Some(d) = self.manifest.parent() {
            std::fs::create_dir_all(d).map_err(|e| format!("cannot make {}: {e}", d.display()))?;
        }
        std::fs::write(&self.manifest, m.text()).map_err(|e| format!("cannot write {}: {e}", self.manifest.display()))
    }

    /// Whether a live session holds the client: a game VI:MP started still runs. Reads only, no lock.
    pub fn in_use(&self, alive: &dyn Fn(&Session) -> bool) -> bool {
        self.load().sessions.iter().any(alive)
    }

    /// Whether the manifest lists `dst` (we put it there and it is not out yet).
    pub fn records(&self, dst: &Path) -> bool {
        self.load().records(dst)
    }

    /// Before the client is copied in: sets aside what someone else has under our names and everything in `aside`
    /// ([`foreign`]), lists it all, and adds `owner` as a session. Takes out first what a gone session left behind
    /// (`cleanup` before listing `aside`: that may put more of the player's back).
    /// All or nothing: when something that brings code into the game cannot be moved, what was moved goes back. A
    /// file that brings none (a log someone has open) just stays.
    pub fn prepare(&self, wants: &[Want], aside: &[PathBuf], owner: Session, alive: &dyn Fn(&Session) -> bool) -> Result<Removed, String> {
        let _l = self.lock()?;
        let mut m = self.load();
        let cleaned = take_out_if_unused(&mut m, alive);
        let before = m.clone();
        let mut moved: Vec<(PathBuf, PathBuf)> = Vec::new();
        let r = self.move_in(&mut m, wants, aside, owner, &mut moved);
        if let Err(e) = r {
            for (dst, saved) in moved.iter().rev() {
                let _ = std::fs::rename(saved, dst);
                drop_empty_store(saved);
            }
            let _ = self.store(&before);
            return Err(e);
        }
        Ok(cleaned)
    }

    fn move_in(&self, m: &mut Manifest, wants: &[Want], aside: &[PathBuf], owner: Session, moved: &mut Vec<(PathBuf, PathBuf)>) -> Result<(), String> {
        for w in wants {
            if m.records(&w.dst) {
                continue;
            }
            let mut backup = None;
            if w.dst.is_file() && !w.existing_is_ours {
                let b = free_backup_name(&w.dst);
                std::fs::rename(&w.dst, &b).map_err(|e| format!("cannot set {} aside (to put ours in): {e}", w.dst.display()))?;
                moved.push((w.dst.clone(), b.clone()));
                backup = Some(b);
            }
            m.files.push(Entry { dst: w.dst.clone(), backup });
        }
        let mut plan = Vec::new();
        for dst in aside {
            if there(dst) {
                let saved = saved_name(dst, &plan);
                plan.push(Aside { dst: dst.clone(), saved });
            }
        }
        m.asides.extend(plan.iter().cloned());
        if !m.sessions.contains(&owner) {
            m.sessions.push(owner);
        }
        // Written before anything moves: a crash from here on finds each one where it was or where the list says.
        self.store(m)?;
        for a in &plan {
            if let Some(d) = a.saved.parent() {
                std::fs::create_dir_all(d).map_err(|e| format!("cannot make {}: {e}", d.display()))?;
            }
            match std::fs::rename(&a.dst, &a.saved) {
                Ok(()) => moved.push((a.dst.clone(), a.saved.clone())),
                Err(e) if may_load(&a.dst) => {
                    drop_empty_store(&a.saved);
                    return Err(format!(
                        "cannot set {} aside while VI:MP plays (another game or program is using it? Close it, then connect again): {e}",
                        a.dst.display()
                    ));
                }
                Err(_) => m.asides.retain(|x| x != a),
            }
        }
        self.store(m)
    }

    /// `to` takes over from `from` (vimp play hands the game to its guard).
    pub fn hand_over(&self, from: Session, to: Session) -> Result<(), String> {
        let _l = self.lock()?;
        let mut m = self.load();
        m.sessions.retain(|s| *s != from);
        if !m.sessions.contains(&to) {
            m.sessions.push(to);
        }
        self.store(&m)
    }

    /// `owner` is done: if no other session is alive, the client comes out.
    pub fn release(&self, owner: Session, alive: &dyn Fn(&Session) -> bool) -> Result<Removed, String> {
        let _l = self.lock()?;
        let mut m = self.load();
        m.sessions.retain(|s| *s != owner);
        let r = take_out_if_unused(&mut m, alive);
        self.store(&m)?;
        Ok(r)
    }

    /// Takes out what sessions that are gone left behind (vimp.exe crashed, the PC restarted...).
    pub fn cleanup(&self, alive: &dyn Fn(&Session) -> bool) -> Result<Removed, String> {
        let _l = self.lock()?;
        let mut m = self.load();
        if m.files.is_empty() && m.asides.is_empty() && m.sessions.is_empty() {
            return Ok(Removed::default());
        }
        let r = take_out_if_unused(&mut m, alive);
        self.store(&m)?;
        Ok(r)
    }

    /// Takes everything out now, sessions or not (`vimp remove`).
    pub fn take_out_all(&self) -> Result<Removed, String> {
        let _l = self.lock()?;
        let mut m = self.load();
        m.sessions.clear();
        let r = take_out(&mut m);
        self.store(&m)?;
        Ok(r)
    }
}

/// `<file>.vimp-saved`, or `.vimp-saved2`... if that is taken (never a name a layer loads: not .dll or .asi).
fn free_backup_name(dst: &Path) -> PathBuf {
    let base = dst.display().to_string();
    (1..)
        .map(|n| PathBuf::from(if n == 1 { format!("{base}.vimp-saved") } else { format!("{base}.vimp-saved{n}") }))
        .find(|p| !p.exists())
        .unwrap()
}

/// Whether anything is at `p`, a broken link too.
fn there(p: &Path) -> bool {
    std::fs::symlink_metadata(p).is_ok()
}

/// Where `dst` waits: `mods.vimp-saved\<name>` beside its mods folder (on the disk the folder really is on), so that
/// not even a layer that looks into folders inside mods finds it. `<name>.vimp-saved` beside it when its folder is
/// not called mods. A name already taken, there or in `plan`, gets a number.
fn saved_name(dst: &Path, plan: &[Aside]) -> PathBuf {
    let store = dst.parent().filter(|d| is_mods_folder(d)).and_then(|d| {
        // A link to a folder elsewhere: renaming works only within one disk.
        let linked = std::fs::symlink_metadata(d).is_ok_and(|m| m.file_type().is_symlink());
        let real = if linked { std::fs::canonicalize(d).ok()? } else { d.to_path_buf() };
        let mut name = real.file_name()?.to_os_string();
        name.push(".vimp-saved");
        Some(real.with_file_name(name))
    });
    let (Some(store), Some(name)) = (store, dst.file_name()) else { return free_backup_name(dst) };
    (1..)
        .map(|n| store.join(if n == 1 { name.to_os_string() } else { format!("{}.{n}", name.to_string_lossy()).into() }))
        .find(|p| !there(p) && !plan.iter().any(|a| same_path(&a.saved, p)))
        .unwrap()
}

/// Removes the folder `saved` waited in, once nothing is left in it.
fn drop_empty_store(saved: &Path) {
    if let Some(d) = saved.parent().filter(|d| d.file_name().is_some_and(|n| n.to_string_lossy().ends_with(".vimp-saved"))) {
        let _ = std::fs::remove_dir(d);
    }
}

fn same_contents(a: &Path, b: &Path) -> bool {
    let len = |p: &Path| std::fs::metadata(p).ok().filter(|m| m.is_file()).map(|m| m.len());
    len(a).is_some() && len(a) == len(b) && std::fs::read(a).is_ok_and(|x| std::fs::read(b).is_ok_and(|y| x == y))
}

fn take_out_if_unused(m: &mut Manifest, alive: &dyn Fn(&Session) -> bool) -> Removed {
    m.sessions.retain(|s| alive(s));
    if m.sessions.is_empty() {
        take_out(m)
    } else {
        Removed::default()
    }
}

/// Removes each listed file and puts back what it replaced. One a program holds stays listed.
fn take_out(m: &mut Manifest) -> Removed {
    let mut r = Removed::default();
    let mut keep = Vec::new();
    for e in std::mem::take(&mut m.files) {
        let gone = match std::fs::remove_file(&e.dst) {
            Ok(()) => {
                r.removed.push(e.dst.clone());
                true
            }
            Err(err) if err.kind() == std::io::ErrorKind::NotFound => true,
            Err(_) => false,
        };
        if !gone {
            r.held.push(e.dst.clone());
            keep.push(e);
            continue;
        }
        if let Some(b) = &e.backup {
            if b.is_file() {
                if std::fs::rename(b, &e.dst).is_ok() {
                    r.restored.push(e.dst.clone());
                } else {
                    r.held.push(e.dst.clone());
                    keep.push(e);
                }
            }
        }
    }
    m.files = keep;
    // After ours: the last one set aside first, so of two under one name the newer goes back.
    let mut waiting = Vec::new();
    for a in std::mem::take(&mut m.asides).into_iter().rev() {
        if !there(&a.saved) {
            continue; // never moved (a crash before it), or the player took it back
        }
        // An empty folder in its place is nobody's work; this leaves one that is not empty.
        let _ = std::fs::remove_dir(&a.dst);
        if there(&a.dst) {
            // Installed again while VI:MP played (another multiplayer's launcher, an update of a mod): the one in the
            // mods is the player's choice now. The older one is theirs too, unless it is the same file.
            if !(same_contents(&a.dst, &a.saved) && std::fs::remove_file(&a.saved).is_ok()) {
                r.kept.push(a.saved.clone());
            }
        } else if a.dst.parent().is_some_and(|d| std::fs::create_dir_all(d).is_ok()) && std::fs::rename(&a.saved, &a.dst).is_ok() {
            r.restored.push(a.dst.clone());
        } else {
            r.held.push(a.dst.clone());
            waiting.push(a);
            continue;
        }
        drop_empty_store(&a.saved);
    }
    waiting.reverse();
    m.asides = waiting;
    r
}

// ---- following the game -------------------------------------------------------------------------

/// Programs a game's process tree may start that are not the game: they do not keep the client in.
const NOT_THE_GAME: &[&str] = &["vimp.exe", "conhost.exe", "werfault.exe", "werfaultsecure.exe"];

/// Waits until the process `root` and everything it started (a larp that hands the game on, VODKA's
/// injector...) are gone. `game_name` (game_scarlett_master.exe) is looked for too once they are, in case the
/// game was started and its parent ended between two looks.
pub fn wait_for_tree(root: Session, game_name: Option<&str>, since: u64) {
    let mut watched: Vec<Session> = vec![root];
    let mut idle_checks = 0;
    loop {
        let procs = sys::processes();
        // New children of what we watch (started after their parent, so not a reused pid).
        let mut added = true;
        while added {
            added = false;
            for p in &procs {
                if watched.iter().any(|w| w.pid == p.pid) || NOT_THE_GAME.contains(&p.name.to_ascii_lowercase().as_str()) {
                    continue;
                }
                if let Some(parent) = watched.iter().find(|w| w.pid == p.ppid) {
                    let s = Session::of(p.pid);
                    if s.created == 0 || parent.created == 0 || s.created >= parent.created {
                        watched.push(s);
                        added = true;
                    }
                }
            }
        }
        watched.retain(|w| procs.iter().any(|p| p.pid == w.pid) && alive(w));
        if watched.is_empty() {
            let late = game_name.and_then(|g| {
                procs.iter().find(|p| p.name.eq_ignore_ascii_case(g)).map(|p| Session::of(p.pid)).filter(|s| s.created >= since)
            });
            match late {
                Some(s) => watched.push(s),
                // Twice in a row, half a second apart: nothing of the game is left.
                None if idle_checks >= 1 => return,
                None => idle_checks += 1,
            }
        } else {
            idle_checks = 0;
        }
        std::thread::sleep(Duration::from_millis(500));
    }
}

/// A process in the system's list.
pub struct Proc {
    pub pid: u32,
    pub ppid: u32,
    pub name: String,
}

#[cfg(windows)]
mod sys {
    use super::Proc;
    use core::ffi::c_void;

    #[repr(C)]
    struct ProcessEntry32W {
        size: u32,
        usage: u32,
        pid: u32,
        heap: usize,
        module: u32,
        threads: u32,
        ppid: u32,
        prio: i32,
        flags: u32,
        exe: [u16; 260],
    }

    #[link(name = "kernel32")]
    extern "system" {
        fn OpenProcess(access: u32, inherit: i32, pid: u32) -> *mut c_void;
        fn CloseHandle(h: *mut c_void) -> i32;
        fn GetProcessTimes(h: *mut c_void, c: *mut u64, e: *mut u64, k: *mut u64, u: *mut u64) -> i32;
        fn GetExitCodeProcess(h: *mut c_void, code: *mut u32) -> i32;
        fn GetLastError() -> u32;
        fn CreateToolhelp32Snapshot(flags: u32, pid: u32) -> *mut c_void;
        fn Process32FirstW(snap: *mut c_void, e: *mut ProcessEntry32W) -> i32;
        fn Process32NextW(snap: *mut c_void, e: *mut ProcessEntry32W) -> i32;
    }

    const PROCESS_QUERY_LIMITED_INFORMATION: u32 = 0x1000;
    const STILL_ACTIVE: u32 = 259;
    const ERROR_ACCESS_DENIED: u32 = 5;

    pub fn created(pid: u32) -> Option<u64> {
        // SAFETY: plain Win32 calls on a handle we open and close here.
        unsafe {
            let h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, pid);
            if h.is_null() {
                return None;
            }
            let (mut c, mut e, mut k, mut u) = (0u64, 0u64, 0u64, 0u64);
            let ok = GetProcessTimes(h, &mut c, &mut e, &mut k, &mut u) != 0;
            CloseHandle(h);
            ok.then_some(c)
        }
    }

    pub fn alive(pid: u32, created: u64) -> bool {
        if pid == 0 {
            return false;
        }
        // SAFETY: as above.
        unsafe {
            let h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, 0, pid);
            if h.is_null() {
                // A process we may not look at (an elevated game) is still a process.
                return GetLastError() == ERROR_ACCESS_DENIED;
            }
            let mut code = 0u32;
            let running = GetExitCodeProcess(h, &mut code) != 0 && code == STILL_ACTIVE;
            let (mut c, mut e, mut k, mut u) = (0u64, 0u64, 0u64, 0u64);
            let same = created == 0 || (GetProcessTimes(h, &mut c, &mut e, &mut k, &mut u) != 0 && c == created);
            CloseHandle(h);
            running && same
        }
    }

    pub fn processes() -> Vec<Proc> {
        let mut v = Vec::new();
        // SAFETY: a Toolhelp snapshot read with a correctly sized entry, then closed.
        unsafe {
            let snap = CreateToolhelp32Snapshot(2 /* TH32CS_SNAPPROCESS */, 0);
            if snap.is_null() || snap as isize == -1 {
                return v;
            }
            let mut e: ProcessEntry32W = std::mem::zeroed();
            e.size = std::mem::size_of::<ProcessEntry32W>() as u32;
            let mut ok = Process32FirstW(snap, &mut e) != 0;
            while ok {
                let n = e.exe.iter().position(|&c| c == 0).unwrap_or(e.exe.len());
                v.push(Proc { pid: e.pid, ppid: e.ppid, name: String::from_utf16_lossy(&e.exe[..n]) });
                ok = Process32NextW(snap, &mut e) != 0;
            }
            CloseHandle(snap);
        }
        v
    }
}

#[cfg(not(windows))]
mod sys {
    use super::Proc;
    pub fn created(_: u32) -> Option<u64> {
        None
    }
    pub fn alive(pid: u32, _: u64) -> bool {
        pid != 0 && std::path::Path::new(&format!("/proc/{pid}")).exists()
    }
    pub fn processes() -> Vec<Proc> {
        Vec::new()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tmp(tag: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("vimp-modguard-{tag}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("mods")).unwrap();
        d
    }

    const A: Session = Session { pid: 101, created: 1 };
    const B: Session = Session { pid: 202, created: 2 };

    fn copy_in(dst: &Path, what: &[u8]) {
        std::fs::write(dst, what).unwrap();
    }

    #[test]
    fn manifest_round_trips() {
        let m = Manifest {
            files: vec![
                Entry { dst: "C:\\L\\mods\\vimp.asi".into(), backup: None },
                Entry { dst: "C:\\L\\mods\\ViceHook.dll".into(), backup: Some("C:\\L\\mods\\ViceHook.dll.vimp-saved".into()) },
            ],
            asides: vec![Aside { dst: "C:\\L\\mods\\menu".into(), saved: "C:\\L\\mods.vimp-saved\\menu".into() }],
            sessions: vec![A, B],
        };
        assert_eq!(Manifest::parse(&m.text()), m);
    }

    const OURS: &[&str] = &["vimp.asi", "vimp_stream.dll"];

    fn names(d: &Path) -> Vec<String> {
        let mut v: Vec<String> = std::fs::read_dir(d).map(|x| x.flatten().map(|e| e.file_name().to_string_lossy().into_owned()).collect()).unwrap_or_default();
        v.sort();
        v
    }

    fn full_mods(mods: &Path) -> Vec<String> {
        for f in ["AmericasM.asi", "sixm.dll", "sixm_host.dll", "trainer.asi", "vimp-trainer.dll", "menu.ini", ".sixm-launcher.lock"] {
            copy_in(&mods.join(f), f.as_bytes());
        }
        std::fs::create_dir_all(mods.join("menu").join("deep")).unwrap();
        copy_in(&mods.join("menu").join("deep").join("menu.dll"), b"nested");
        for f in ["vimp.asi", "vimp_stream.dll", "vimp.ini", "vimp-Ana.log", "vimp-kvp-v2-ab.txt"] {
            copy_in(&mods.join(f), b"ours");
        }
        names(mods)
    }

    /// Only VI:MP is in the mods while it plays, and everything is back after a game that closed well and after a
    /// vimp.exe that did not.
    #[test]
    fn everything_that_is_not_vimps_waits_outside_the_mods() {
        let d = tmp("all");
        let (mods, store) = (d.join("mods"), d.join("mods.vimp-saved"));
        let g = Guard::new(d.join("mods-installed.txt"));
        let before = full_mods(&mods);
        for crashed in [false, true] {
            let aside = foreign(&mods, OURS);
            assert_eq!(aside.len(), 8);
            g.prepare(&[], &aside, A, &|_| true).unwrap();
            assert_eq!(names(&mods), ["vimp-Ana.log", "vimp-kvp-v2-ab.txt", "vimp.asi", "vimp.ini", "vimp_stream.dll"]);
            assert_eq!(names(&store).len(), 8);
            assert!(foreign(&mods, OURS).is_empty(), "a second game finds nothing more");
            let r = if crashed { g.cleanup(&|_| false) } else { g.release(A, &|_| true) }.unwrap();
            assert_eq!((r.restored.len(), r.kept.len(), r.held.len()), (8, 0, 0));
            assert_eq!(names(&mods), before);
            assert_eq!(std::fs::read(mods.join("menu").join("deep").join("menu.dll")).unwrap(), b"nested");
            assert!(!store.exists() && !g.manifest.exists());
        }
        assert!(foreign(&d.join("mods-that-is-not-there"), OURS).is_empty());
        let _ = std::fs::remove_dir_all(&d);
    }

    /// The console's binds are there while VI:MP plays; a program hidden in that folder is not.
    #[test]
    fn the_consoles_folder_stays_unless_it_holds_a_program() {
        let d = tmp("console");
        let mods = d.join("mods");
        let dir = mods.join("vimp-console");
        std::fs::create_dir_all(&dir).unwrap();
        assert!(foreign(&mods, OURS).is_empty());
        copy_in(&dir.join("binds.cfg"), b"bind f5 say hi");
        assert!(foreign(&mods, OURS).is_empty());
        copy_in(&dir.join("trainer.dll"), b"theirs");
        assert_eq!(foreign(&mods, OURS), [dir]);
        let _ = std::fs::remove_dir_all(&d);
    }

    /// `runtime_mods` can name any folder, the game's own too: there only the clients VI:MP knows go aside.
    #[test]
    fn a_folder_not_called_mods_keeps_what_is_not_known() {
        let d = tmp("custom");
        let game = d.join("game");
        std::fs::create_dir_all(game.join("data")).unwrap();
        for f in ["game.exe", "engine.dll", "sixm.dll"] {
            copy_in(&game.join(f), f.as_bytes());
        }
        let g = Guard::new(d.join("mods-installed.txt"));
        let aside = foreign(&game, OURS);
        assert_eq!(aside, vec![game.join("sixm.dll")]);
        g.prepare(&[], &aside, A, &|_| true).unwrap();
        assert_eq!(names(&game), ["data", "engine.dll", "game.exe", "sixm.dll.vimp-saved"]);
        g.release(A, &|_| true).unwrap();
        assert_eq!(names(&game), ["data", "engine.dll", "game.exe", "sixm.dll"]);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn what_the_player_installs_while_vimp_plays_is_not_overwritten() {
        let d = tmp("again");
        let (mods, store) = (d.join("mods"), d.join("mods.vimp-saved"));
        let g = Guard::new(d.join("mods-installed.txt"));
        for f in ["updated.asi", "same.dll"] {
            copy_in(&mods.join(f), b"old");
        }
        for f in ["menu", "emptied"] {
            std::fs::create_dir_all(mods.join(f)).unwrap();
            copy_in(&mods.join(f).join("a.dll"), b"old");
        }
        g.prepare(&[], &foreign(&mods, OURS), A, &|_| true).unwrap();
        copy_in(&mods.join("updated.asi"), b"new");
        copy_in(&mods.join("same.dll"), b"old");
        std::fs::create_dir_all(mods.join("menu")).unwrap();
        copy_in(&mods.join("menu").join("a.dll"), b"new");
        std::fs::create_dir_all(mods.join("emptied")).unwrap();
        let r = g.release(A, &|_| true).unwrap();
        assert_eq!(std::fs::read(mods.join("updated.asi")).unwrap(), b"new");
        assert_eq!(std::fs::read(mods.join("menu").join("a.dll")).unwrap(), b"new");
        assert_eq!(std::fs::read(mods.join("emptied").join("a.dll")).unwrap(), b"old");
        // The older ones are not thrown away, and no longer followed.
        assert_eq!(names(&store), ["menu", "updated.asi"]);
        assert_eq!(r.kept.len(), 2);
        assert!(!g.manifest.exists());
        // The next game keeps both apart.
        g.prepare(&[], &foreign(&mods, OURS), A, &|_| true).unwrap();
        assert!(names(&mods).is_empty());
        g.release(A, &|_| true).unwrap();
        assert_eq!(std::fs::read(mods.join("updated.asi")).unwrap(), b"new");
        assert_eq!(std::fs::read(store.join("updated.asi")).unwrap(), b"old");
        let _ = std::fs::remove_dir_all(&d);
    }

    /// Installed again between two games that overlap: it goes aside for the second one too, and the newer comes back.
    #[test]
    fn of_two_set_aside_under_one_name_the_newer_goes_back() {
        let d = tmp("twice");
        let mods = d.join("mods");
        let g = Guard::new(d.join("mods-installed.txt"));
        copy_in(&mods.join("sixm.dll"), b"old");
        g.prepare(&[], &foreign(&mods, OURS), A, &|_| true).unwrap();
        copy_in(&mods.join("sixm.dll"), b"new");
        g.prepare(&[], &foreign(&mods, OURS), B, &|_| true).unwrap();
        assert!(names(&mods).is_empty());
        assert!(g.release(A, &|_| true).unwrap().is_empty(), "B still plays");
        g.release(B, &|_| true).unwrap();
        assert_eq!(std::fs::read(mods.join("sixm.dll")).unwrap(), b"new");
        assert_eq!(names(&d.join("mods.vimp-saved")).len(), 1);
        let _ = std::fs::remove_dir_all(&d);
    }

    /// The PC went off between writing the list and moving the files: nothing is lost, and nothing is deleted.
    #[test]
    fn a_crash_halfway_leaves_every_file_somewhere_known() {
        let d = tmp("halfway");
        let (mods, store) = (d.join("mods"), d.join("mods.vimp-saved"));
        let g = Guard::new(d.join("mods-installed.txt"));
        std::fs::create_dir_all(&store).unwrap();
        copy_in(&store.join("a.asi"), b"moved");
        copy_in(&mods.join("b.asi"), b"not yet");
        let aside = |n: &str| Aside { dst: mods.join(n), saved: store.join(n) };
        g.store(&Manifest { files: vec![], asides: vec![aside("a.asi"), aside("b.asi")], sessions: vec![A] }).unwrap();
        g.cleanup(&|_| false).unwrap();
        assert_eq!(names(&mods), ["a.asi", "b.asi"]);
        assert!(!store.exists() && !g.manifest.exists());
        let _ = std::fs::remove_dir_all(&d);
    }

    /// Something in the mods cannot be moved (here, because the folder to hold it cannot be made): the start is
    /// refused with everything where it was.
    #[test]
    fn what_cannot_be_set_aside_undoes_the_rest() {
        let d = tmp("undo");
        let mods = d.join("mods");
        let g = Guard::new(d.join("mods-installed.txt"));
        copy_in(&mods.join("trainer.asi"), b"theirs");
        copy_in(&mods.join("ViceHook.dll"), b"another mod's");
        copy_in(&d.join("mods.vimp-saved"), b"a file where the folder would be");
        let wants = [Want { dst: mods.join("ViceHook.dll"), existing_is_ours: false }];
        assert!(g.prepare(&wants, &[mods.join("trainer.asi")], A, &|_| true).is_err());
        assert_eq!(names(&mods), ["ViceHook.dll", "trainer.asi"]);
        assert!(!g.manifest.exists());
        let _ = std::fs::remove_dir_all(&d);
    }

    /// Windows lets no one move a folder with a file open in it: Connect says so, and a log is not worth that.
    #[test]
    #[cfg(windows)]
    fn a_mod_in_use_stops_the_start_and_an_open_log_does_not() {
        use std::os::windows::fs::OpenOptionsExt;
        let d = tmp("inuse2");
        let mods = d.join("mods");
        let g = Guard::new(d.join("mods-installed.txt"));
        std::fs::create_dir_all(mods.join("menu")).unwrap();
        for f in ["a.asi", "trainer.log", "menu/menu.dll"] {
            copy_in(&mods.join(f), b"x");
        }
        let open = |f: &str| std::fs::OpenOptions::new().read(true).share_mode(1).open(mods.join(f)).unwrap();
        let log = open("trainer.log");
        let dll = open("menu/menu.dll");
        let before = names(&mods);
        assert!(g.prepare(&[], &foreign(&mods, OURS), A, &|_| true).is_err());
        assert_eq!(names(&mods), before);
        drop(dll);
        g.prepare(&[], &foreign(&mods, OURS), A, &|_| true).unwrap();
        assert_eq!(names(&mods), ["trainer.log"]);
        drop(log);
        g.release(A, &|_| true).unwrap();
        assert_eq!(names(&mods), before);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn puts_in_then_takes_out_and_restores_what_was_there() {
        let d = tmp("cycle");
        let mods = d.join("mods");
        let g = Guard::new(d.join("mods-installed.txt"));
        // Someone else's ViceHook.dll is there already; vimp.ini (the player's settings) too.
        copy_in(&mods.join("ViceHook.dll"), b"another mod's vicehook");
        copy_in(&mods.join("vimp.ini"), b"[vimp]\nchat=1\n");
        let wants = [
            Want { dst: mods.join("ViceHook.dll"), existing_is_ours: false },
            Want { dst: mods.join("vimp.asi"), existing_is_ours: true },
        ];
        g.prepare(&wants, &[], A, &|_| true).unwrap();
        assert!(!mods.join("ViceHook.dll").exists(), "set aside");
        assert!(mods.join("ViceHook.dll.vimp-saved").is_file());
        copy_in(&mods.join("ViceHook.dll"), b"ours");
        copy_in(&mods.join("vimp.asi"), b"vimp");
        assert!(g.records(&mods.join("vimp.asi")));

        // The game ends: ours out, theirs back, the settings stay, the manifest goes.
        let r = g.release(A, &|_| true).unwrap();
        assert_eq!(r.removed.len(), 2);
        assert_eq!(r.restored, vec![mods.join("ViceHook.dll")]);
        assert_eq!(std::fs::read(mods.join("ViceHook.dll")).unwrap(), b"another mod's vicehook");
        assert!(!mods.join("vimp.asi").exists());
        assert!(!mods.join("ViceHook.dll.vimp-saved").exists());
        assert!(mods.join("vimp.ini").is_file());
        assert!(!g.manifest.exists());
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn stays_while_another_game_of_vimp_runs() {
        let d = tmp("two");
        let mods = d.join("mods");
        let g = Guard::new(d.join("mods-installed.txt"));
        let wants = [Want { dst: mods.join("vimp.asi"), existing_is_ours: true }];
        g.prepare(&wants, &[], A, &|_| true).unwrap();
        copy_in(&mods.join("vimp.asi"), b"vimp");
        g.prepare(&wants, &[], B, &|_| true).unwrap();
        // The first ends while the second plays: nothing comes out.
        assert!(g.release(A, &|_| true).unwrap().is_empty());
        assert!(mods.join("vimp.asi").is_file());
        // The second ends.
        assert_eq!(g.release(B, &|_| true).unwrap().removed, vec![mods.join("vimp.asi")]);
        assert!(!mods.join("vimp.asi").exists());
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn in_use_while_a_live_session_holds_the_client() {
        let d = tmp("inuse");
        let mods = d.join("mods");
        let g = Guard::new(d.join("mods-installed.txt"));
        assert!(!g.in_use(&|_| true), "no manifest: no game");
        g.prepare(&[Want { dst: mods.join("vimp.asi"), existing_is_ours: true }], &[], A, &|_| true).unwrap();
        assert!(g.in_use(&|_| true));
        assert!(!g.in_use(&|s| *s != A), "its process is gone");
        g.release(A, &|_| true).unwrap();
        assert!(!g.in_use(&|_| true));
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn a_gone_session_leaves_an_orphan_that_cleanup_takes_out() {
        let d = tmp("orphan");
        let mods = d.join("mods");
        let g = Guard::new(d.join("mods-installed.txt"));
        copy_in(&mods.join("ViceHook.dll"), b"theirs");
        let wants = [
            Want { dst: mods.join("ViceHook.dll"), existing_is_ours: false },
            Want { dst: mods.join("vimp.asi"), existing_is_ours: true },
        ];
        g.prepare(&wants, &[], A, &|_| true).unwrap();
        copy_in(&mods.join("ViceHook.dll"), b"ours");
        copy_in(&mods.join("vimp.asi"), b"vimp");
        // While A lives, cleanup leaves it all.
        assert!(g.cleanup(&|_| true).unwrap().is_empty());
        assert!(mods.join("vimp.asi").is_file());
        // vimp.exe crashed: A is gone.
        let r = g.cleanup(&|_| false).unwrap();
        assert_eq!(r.restored, vec![mods.join("ViceHook.dll")]);
        assert!(!mods.join("vimp.asi").exists());
        assert_eq!(std::fs::read(mods.join("ViceHook.dll")).unwrap(), b"theirs");
        // And a next start cleans too before it puts in again.
        g.prepare(&wants[1..], &[], A, &|_| true).unwrap();
        copy_in(&mods.join("vimp.asi"), b"vimp");
        let r = g.prepare(&wants[1..], &[], B, &|s| *s == B).unwrap();
        assert_eq!(r.removed, vec![mods.join("vimp.asi")], "A's leftover goes first");
        assert!(g.records(&mods.join("vimp.asi")), "then it is listed again for B");
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn hand_over_keeps_it_in_for_the_new_owner() {
        let d = tmp("hand");
        let mods = d.join("mods");
        let g = Guard::new(d.join("mods-installed.txt"));
        g.prepare(&[Want { dst: mods.join("vimp.asi"), existing_is_ours: true }], &[], A, &|_| true).unwrap();
        copy_in(&mods.join("vimp.asi"), b"vimp");
        g.hand_over(A, B).unwrap();
        // vimp play (A) has ended; the guard (B) lives.
        assert!(g.cleanup(&|s| *s == B).unwrap().is_empty());
        assert!(mods.join("vimp.asi").is_file());
        assert_eq!(g.release(B, &|_| false).unwrap().removed, vec![mods.join("vimp.asi")]);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn an_old_install_of_ours_is_replaced_and_taken_out_not_kept() {
        let d = tmp("legacy");
        let mods = d.join("mods");
        let g = Guard::new(d.join("mods-installed.txt"));
        copy_in(&mods.join("vimp.asi"), b"old vimp");
        copy_in(&mods.join("ViceHook.dll"), b"old vicehook");
        let wants = [
            Want { dst: mods.join("ViceHook.dll"), existing_is_ours: true },
            Want { dst: mods.join("vimp.asi"), existing_is_ours: true },
        ];
        g.prepare(&wants, &[], A, &|_| true).unwrap();
        let r = g.release(A, &|_| true).unwrap();
        assert_eq!(r.removed.len(), 2);
        assert!(r.restored.is_empty());
        assert!(std::fs::read_dir(&mods).unwrap().next().is_none(), "nothing of VI:MP is left");
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn a_backup_name_already_taken_gets_another() {
        let d = tmp("names");
        let mods = d.join("mods");
        copy_in(&mods.join("ViceHook.dll.vimp-saved"), b"someone's");
        assert_eq!(free_backup_name(&mods.join("ViceHook.dll")), mods.join("ViceHook.dll.vimp-saved2"));
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    #[cfg(windows)]
    fn a_held_file_stays_listed_until_it_is_free() {
        use std::os::windows::fs::OpenOptionsExt;
        let d = tmp("held");
        let mods = d.join("mods");
        let g = Guard::new(d.join("mods-installed.txt"));
        g.prepare(&[Want { dst: mods.join("vimp.asi"), existing_is_ours: true }], &[], A, &|_| true).unwrap();
        copy_in(&mods.join("vimp.asi"), b"vimp");
        // Like a game that loaded it: open without FILE_SHARE_DELETE.
        let f = std::fs::OpenOptions::new().read(true).share_mode(1).open(mods.join("vimp.asi")).unwrap();
        let r = g.release(A, &|_| true).unwrap();
        assert_eq!(r.held, vec![mods.join("vimp.asi")]);
        assert!(g.records(&mods.join("vimp.asi")));
        drop(f);
        assert_eq!(g.cleanup(&|_| false).unwrap().removed, vec![mods.join("vimp.asi")]);
        assert!(!g.manifest.exists());
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    #[cfg(windows)]
    fn this_process_is_alive_and_a_wrong_creation_time_is_not() {
        let me = Session::this_process();
        assert!(me.created != 0);
        assert!(alive(&me));
        assert!(!alive(&Session { pid: me.pid, created: me.created + 1 }), "a reused pid is another process");
        assert!(!alive(&Session { pid: 0, created: 0 }));
        assert!(sys::processes().iter().any(|p| p.pid == me.pid));
    }

    #[test]
    #[cfg(windows)]
    fn waits_for_a_child_the_watched_process_hands_on_to() {
        use std::os::windows::process::CommandExt;
        // Like a larp that hands the game on: cmd (about 1 s) starts a second cmd that outlives it (about 4 s).
        let t0 = Instant::now();
        let mut c = std::process::Command::new("cmd")
            .raw_arg("/c \"start /b cmd /c ping -n 5 127.0.0.1 >nul & ping -n 2 127.0.0.1 >nul\"")
            .stdout(std::process::Stdio::null())
            .spawn()
            .unwrap();
        let root = Session::of(c.id());
        let waiter = std::thread::spawn(move || wait_for_tree(root, None, 0));
        let _ = c.wait();
        let parent_done = t0.elapsed();
        waiter.join().unwrap();
        assert!(t0.elapsed() >= parent_done + Duration::from_millis(1500), "parent {parent_done:?}, wait {:?}", t0.elapsed());
    }
}
