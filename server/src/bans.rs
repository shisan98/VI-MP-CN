//! The server's ban list: who may not join, why, by whom and until when.
//!
//! A ban names one or more identifiers (`license:..`, `ip:..`, `vimp:..`), and a player who has any of them is
//! kept out while the ban is in force. The list lives in memory and, when it was loaded from a path, is written
//! back to that JSON file on every change. Times are Unix seconds.

use std::ffi::OsString;
use std::fs::{self, File};
use std::io::{ErrorKind, Write};
use std::path::{Path, PathBuf};

use mlua::{Lua, Table, Value};

use crate::luaval;

/// The longest identifier accepted, in characters.
pub const MAX_IDENTIFIER_LENGTH: usize = 128;
/// The longest reason kept, in characters; the rest is cut.
pub const MAX_REASON_LENGTH: usize = 256;
/// What a player reads when nobody wrote a reason.
pub const DEFAULT_REASON: &str = "Banned by the server.";

const MINUTES_PER_DAY: u64 = 24 * 60;
const SECONDS_PER_DAY: u64 = MINUTES_PER_DAY * 60;
/// A ban with an end lasts 100 years at most.
const MAX_MINUTES: u64 = 100 * 365 * MINUTES_PER_DAY;

/// One ban.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Ban {
    pub id: u64,
    pub identifiers: Vec<String>,
    /// The player's name when they were banned.
    pub name: String,
    pub reason: String,
    /// Who banned them.
    pub by: String,
    pub created: u64,
    /// When it stops being in force; `None`: never.
    pub expires: Option<u64>,
}

impl Ban {
    /// Is it in force at `now`? At the very second it expires it no longer is.
    pub fn active(&self, now: u64) -> bool {
        self.expires.is_none_or(|end| now < end)
    }

    /// How long it lasts, to put in a sentence: `permanently` or `until 2030-01-31 18:00 UTC`.
    pub fn until(&self) -> String {
        match self.expires {
            Some(end) => format!("until {}", utc(end)),
            None => "permanently".to_string(),
        }
    }

    /// Sorts bans by how long they last, with the permanent ones last.
    fn end_order(&self) -> (bool, u64) {
        (self.expires.is_none(), self.expires.unwrap_or(0))
    }
}

/// The form in which an identifier is stored and compared, or `None` if it can't be one.
///
/// `license2:X` and `license:X` are the same key, so both give `license:X`.
pub fn clean_identifier(identifier: &str) -> Option<String> {
    let trimmed = identifier.trim();
    let key = match trimmed.strip_prefix("license2:") {
        Some(license) => format!("license:{license}"),
        None => trimmed.to_string(),
    };
    let usable = !key.is_empty() && key.chars().count() <= MAX_IDENTIFIER_LENGTH && !key.chars().any(char::is_control);
    usable.then_some(key)
}

/// Every usable identifier once, in the order given.
fn clean_identifiers<S: AsRef<str>>(identifiers: &[S]) -> Vec<String> {
    let mut clean = Vec::with_capacity(identifiers.len());
    for key in identifiers.iter().filter_map(|raw| clean_identifier(raw.as_ref())) {
        if !clean.contains(&key) {
            clean.push(key);
        }
    }
    clean
}

fn clean_reason(reason: &str) -> String {
    let cut: String = reason.chars().filter(|c| !c.is_control()).take(MAX_REASON_LENGTH).collect();
    match cut.trim() {
        "" => DEFAULT_REASON.to_string(),
        text => text.to_string(),
    }
}

/// A Unix time as `YYYY-MM-DD HH:MM UTC`.
pub fn utc(secs: u64) -> String {
    let (year, month, day) = date_of(secs / SECONDS_PER_DAY);
    let minute = secs % SECONDS_PER_DAY / 60;
    format!("{year:04}-{month:02}-{day:02} {:02}:{:02} UTC", minute / 60, minute % 60)
}

fn is_leap(year: u64) -> bool {
    year.is_multiple_of(4) && (!year.is_multiple_of(100) || year.is_multiple_of(400))
}

/// The Gregorian (year, month, day) that is `days` days after 1970-01-01.
fn date_of(days: u64) -> (u64, u64, u64) {
    // The calendar repeats every 400 years, so only the last, incomplete cycle has to be walked.
    const DAYS_PER_CYCLE: u64 = 400 * 365 + 97;
    let mut year = 1970 + days / DAYS_PER_CYCLE * 400;
    let mut left = days % DAYS_PER_CYCLE;
    loop {
        let length = if is_leap(year) { 366 } else { 365 };
        if left < length {
            break;
        }
        left -= length;
        year += 1;
    }
    let february = if is_leap(year) { 29 } else { 28 };
    let mut month = 1;
    for length in [31, february, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31] {
        if left < length {
            break;
        }
        left -= length;
        month += 1;
    }
    (year, month, left + 1)
}

/// The ban list. The default one is in memory only.
#[derive(Debug, Default)]
pub struct Bans {
    list: Vec<Ban>,
    /// The highest number given so far, lifted bans included.
    last_id: u64,
    file: Option<PathBuf>,
}

impl Bans {
    /// Reads the list kept at `path`; a file that isn't there yet is an empty list.
    ///
    /// A file that can't be understood is an error, because going on with an empty list would write over it.
    pub fn load(path: &Path) -> Result<Bans, String> {
        let list = match fs::read(path) {
            Ok(bytes) => parse(&bytes).map_err(|why| {
                format!(
                    "{} is not a valid ban list ({why}). Correct it, or move it away to start with an empty list.",
                    path.display()
                )
            })?,
            Err(e) if e.kind() == ErrorKind::NotFound => Vec::new(),
            Err(e) => {
                return Err(format!(
                    "The ban list {} can't be read ({e}). Check that it is a file the server is allowed to read.",
                    path.display()
                ))
            }
        };
        let last_id = list.iter().map(|ban| ban.id).max().unwrap_or(0);
        Ok(Bans { list, last_id, file: Some(path.to_path_buf()) })
    }

    /// Is the list kept in a file?
    pub fn kept(&self) -> bool {
        self.file.is_some()
    }

    /// The ban that keeps out a player with these identifiers; of several, the one that lasts longest.
    pub fn find(&self, identifiers: &[String], now: u64) -> Option<&Ban> {
        let keys = clean_identifiers(identifiers);
        self.list
            .iter()
            .filter(|ban| ban.active(now) && ban.identifiers.iter().any(|key| keys.contains(key)))
            .max_by_key(|ban| ban.end_order())
    }

    /// Bans these identifiers for `minutes` (`None` or 0: for ever).
    ///
    /// The ban is in force from now on in any case; the `Result` says whether it also reached the file.
    pub fn add(
        &mut self,
        identifiers: &[String],
        name: &str,
        reason: &str,
        by: &str,
        minutes: Option<u64>,
        now: u64,
    ) -> (Ban, Result<(), String>) {
        self.last_id = self.last_id.saturating_add(1);
        let ban = Ban {
            id: self.last_id,
            identifiers: clean_identifiers(identifiers),
            name: name.to_string(),
            reason: clean_reason(reason),
            by: by.to_string(),
            created: now,
            expires: minutes.filter(|&m| m > 0).map(|m| now.saturating_add(m.min(MAX_MINUTES) * 60)),
        };
        self.list.push(ban.clone());
        let saved = self.save(now);
        (ban, saved)
    }

    /// Lifts ban number 12 (`#12`) or every ban with an identifier (`license:..`), and says how many went.
    ///
    /// On an error the bans are lifted in memory, but the file still has them.
    pub fn remove(&mut self, what: &str, now: u64) -> Result<usize, String> {
        let before = self.list.len();
        if let Some(id) = what.trim().strip_prefix('#').and_then(|number| number.parse::<u64>().ok()) {
            self.list.retain(|ban| ban.id != id);
        } else if let Some(key) = clean_identifier(what) {
            self.list.retain(|ban| !ban.identifiers.contains(&key));
        }
        let lifted = before - self.list.len();
        if lifted > 0 {
            self.save(now)?;
        }
        Ok(lifted)
    }

    /// The bans in force, oldest first.
    pub fn active(&self, now: u64) -> Vec<&Ban> {
        let mut bans: Vec<&Ban> = self.list.iter().filter(|ban| ban.active(now)).collect();
        bans.sort_by_key(|ban| (ban.created, ban.id));
        bans
    }

    /// Forgets the bans that are over and writes the rest to the file, if there is one.
    fn save(&mut self, now: u64) -> Result<(), String> {
        self.list.retain(|ban| ban.active(now));
        match &self.file {
            Some(path) => replace_file(path, &to_json(&self.list))
                .map_err(|e| format!("The ban list {} can't be saved: {e}", path.display())),
            None => Ok(()),
        }
    }
}

/// Puts `text` in `path` in one step: a crash leaves either the old file or the new one, never a part.
fn replace_file(path: &Path, text: &str) -> std::io::Result<()> {
    let mut beside = OsString::from(path);
    beside.push(".tmp");
    let beside = PathBuf::from(beside);
    let mut file = File::create(&beside)?;
    let written = file.write_all(text.as_bytes()).and_then(|()| file.sync_all());
    // Windows doesn't rename a file that is open.
    drop(file);
    written.and_then(|()| fs::rename(&beside, path)).inspect_err(|_| {
        // Only tidying up: the error worth telling is the first one.
        let _ = fs::remove_file(&beside);
    })
}

fn quoted(text: &str) -> String {
    let mut out = String::with_capacity(text.len() + 2);
    luaval::json_str(&mut out, text);
    out
}

fn to_json(bans: &[Ban]) -> String {
    if bans.is_empty() {
        return "{\n  \"bans\": []\n}\n".to_string();
    }
    let entries: Vec<String> = bans.iter().map(ban_to_json).collect();
    format!("{{\n  \"bans\": [\n{}\n  ]\n}}\n", entries.join(",\n"))
}

fn ban_to_json(ban: &Ban) -> String {
    let identifiers: Vec<String> = ban.identifiers.iter().map(|key| quoted(key)).collect();
    let fields = [
        ("id", ban.id.to_string()),
        ("identifiers", format!("[{}]", identifiers.join(", "))),
        ("name", quoted(&ban.name)),
        ("reason", quoted(&ban.reason)),
        ("by", quoted(&ban.by)),
        ("created", ban.created.to_string()),
        ("expires", ban.expires.map_or("null".to_string(), |end| end.to_string())),
    ];
    let lines: Vec<String> = fields.iter().map(|(key, value)| format!("      \"{key}\": {value}")).collect();
    format!("    {{\n{}\n    }}", lines.join(",\n"))
}

/// The bans in the contents of a file, or what is wrong with them.
fn parse(bytes: &[u8]) -> Result<Vec<Ban>, String> {
    let text = std::str::from_utf8(bytes).map_err(|_| "it is not UTF-8 text".to_string())?;
    let text = text.strip_prefix('\u{feff}').unwrap_or(text);
    // The decoder stops at the end of the first value. With a mark after the text it has to go through all of it,
    // so bans left behind a misplaced bracket are an error instead of being lost on the next save.
    let lua = Lua::new();
    let marked = format!("{{\"file\": {text}\n, \"end\": true}}");
    let whole = match luaval::json_decode(&lua, &marked).map_err(|e| e.to_string())? {
        Value::Table(whole) if whole.pairs::<Value, Value>().count() == 2 => whole,
        _ => return Err("it is not one JSON object".to_string()),
    };
    let (Value::Table(root), Value::Boolean(true)) = (field(&whole, "file")?, field(&whole, "end")?) else {
        return Err("it is not one JSON object".to_string());
    };
    let bans = items(&field(&root, "bans")?).ok_or("it has no \"bans\" list")?;
    let numbered = bans.iter().enumerate();
    numbered.map(|(i, ban)| read_ban(ban).map_err(|why| format!("ban {} of the list: {why}", i + 1))).collect()
}

/// The values of a JSON array in order (nulls left out), or `None` if it isn't one.
fn items(value: &Value) -> Option<Vec<Value>> {
    let Value::Table(table) = value else { return None };
    let mut found = Vec::new();
    for pair in table.pairs::<Value, Value>() {
        match pair {
            Ok((Value::Integer(place), item)) => found.push((place, item)),
            _ => return None,
        }
    }
    found.sort_by_key(|(place, _)| *place);
    Some(found.into_iter().map(|(_, item)| item).collect())
}

fn read_ban(value: &Value) -> Result<Ban, String> {
    let Value::Table(ban) = value else { return Err("it is not an object".to_string()) };
    let identifiers = items(&field(ban, "identifiers")?).ok_or("\"identifiers\" has to be a list")?;
    let identifiers: Option<Vec<String>> = identifiers.iter().map(as_text).collect();
    let identifiers = identifiers.ok_or("\"identifiers\" has something that is not text")?;
    Ok(Ban {
        id: number(ban, "id")?.ok_or("it has no \"id\"")?,
        identifiers: clean_identifiers(&identifiers),
        name: text(ban, "name")?,
        reason: clean_reason(&text(ban, "reason")?),
        by: text(ban, "by")?,
        created: number(ban, "created")?.unwrap_or(0),
        expires: number(ban, "expires")?,
    })
}

fn field(table: &Table, key: &str) -> Result<Value, String> {
    table.raw_get(key).map_err(|e| e.to_string())
}

fn as_text(value: &Value) -> Option<String> {
    match value {
        Value::String(s) => Some(s.to_string_lossy()),
        _ => None,
    }
}

/// A text field; missing or null is empty.
fn text(table: &Table, key: &str) -> Result<String, String> {
    match field(table, key)? {
        Value::Nil => Ok(String::new()),
        value => as_text(&value).ok_or_else(|| format!("\"{key}\" has to be text")),
    }
}

/// A whole number that isn't negative; missing or null is `None`.
fn number(table: &Table, key: &str) -> Result<Option<u64>, String> {
    match field(table, key)? {
        Value::Nil => Ok(None),
        Value::Integer(n) if n >= 0 => Ok(Some(n as u64)),
        // Written with a point or an exponent, or too big for an integer: then it is as big as one gets.
        Value::Number(n) if n >= 0.0 && n.fract() == 0.0 => Ok(Some((n as u64).min(i64::MAX as u64))),
        _ => Err(format!("\"{key}\" has to be a whole number, not negative")),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicU32, Ordering};

    /// A folder of its own for one test, removed at the end even if the test fails.
    struct Folder(PathBuf);

    impl Folder {
        fn new() -> Folder {
            static COUNT: AtomicU32 = AtomicU32::new(0);
            let n = COUNT.fetch_add(1, Ordering::Relaxed);
            let dir = std::env::temp_dir().join(format!("vimp-bans-{}-{n}", std::process::id()));
            fs::create_dir_all(&dir).unwrap();
            Folder(dir)
        }

        fn list(&self) -> PathBuf {
            self.0.join("bans.json")
        }

        fn with(text: impl AsRef<[u8]>) -> Folder {
            let folder = Folder::new();
            fs::write(folder.list(), text).unwrap();
            folder
        }
    }

    impl Drop for Folder {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    fn ids(keys: &[&str]) -> Vec<String> {
        keys.iter().map(|k| k.to_string()).collect()
    }

    fn ban(bans: &mut Bans, key: &str, minutes: Option<u64>, now: u64) -> Ban {
        let (ban, saved) = bans.add(&ids(&[key]), "Ana", "spam", "console", minutes, now);
        saved.unwrap();
        ban
    }

    fn numbers(bans: &[&Ban]) -> Vec<u64> {
        bans.iter().map(|b| b.id).collect()
    }

    #[test]
    fn identifiers_are_cleaned() {
        assert_eq!(clean_identifier("  ip:1.2.3.4\n").as_deref(), Some("ip:1.2.3.4"));
        assert_eq!(clean_identifier("license2:ab").as_deref(), Some("license:ab"));
        assert_eq!(clean_identifier(" license2:ab ").as_deref(), Some("license:ab"));
        assert_eq!(clean_identifier("license:ab").as_deref(), Some("license:ab"));
        for bad in ["", " \t ", "ip:1\n2", "ip:\u{7f}1"] {
            assert_eq!(clean_identifier(bad), None, "{bad:?}");
        }
    }

    #[test]
    fn identifier_length_counts_characters_of_the_key() {
        let longest = "ñ".repeat(MAX_IDENTIFIER_LENGTH);
        assert_eq!(clean_identifier(&longest), Some(longest.clone()));
        assert_eq!(clean_identifier(&format!("{longest}x")), None);
        let value = "a".repeat(MAX_IDENTIFIER_LENGTH - "license:".len());
        assert_eq!(clean_identifier(&format!("license2:{value}")), Some(format!("license:{value}")));
        assert_eq!(clean_identifier(&format!("license2:{value}a")), None);
    }

    #[test]
    fn utc_follows_the_calendar() {
        for (secs, text) in [
            (0, "1970-01-01 00:00 UTC"),
            (59, "1970-01-01 00:00 UTC"),
            (60, "1970-01-01 00:01 UTC"),
            (86_399, "1970-01-01 23:59 UTC"),
            (86_400, "1970-01-02 00:00 UTC"),
            (31_536_000, "1971-01-01 00:00 UTC"),
            // 1972 has a February 29th.
            (68_169_600, "1972-02-29 00:00 UTC"),
            (68_256_000, "1972-03-01 00:00 UTC"),
            // So does 2000, a multiple of 400.
            (951_782_400, "2000-02-29 00:00 UTC"),
            (951_868_800, "2000-03-01 00:00 UTC"),
            (978_220_800, "2000-12-31 00:00 UTC"),
            (1_234_567_890, "2009-02-13 23:31 UTC"),
            (1_677_628_799, "2023-02-28 23:59 UTC"),
            (1_677_628_800, "2023-03-01 00:00 UTC"),
            // 2100 doesn't.
            (4_107_542_399, "2100-02-28 23:59 UTC"),
            (4_107_542_400, "2100-03-01 00:00 UTC"),
            // A whole 400-year cycle after the start.
            (12_622_780_800, "2370-01-01 00:00 UTC"),
        ] {
            assert_eq!(utc(secs), text, "{secs}");
        }
        utc(u64::MAX);
    }

    #[test]
    fn a_ban_ends_at_its_expiry() {
        let mut bans = Bans::default();
        let short = ban(&mut bans, "ip:1", Some(1), 1000);
        assert_eq!(short.expires, Some(1060));
        assert!(short.active(1059));
        assert!(!short.active(1060));
        assert_eq!(short.until(), "until 1970-01-01 00:17 UTC");
        let ever = ban(&mut bans, "ip:2", None, 1000);
        assert!(ever.active(u64::MAX));
        assert_eq!(ever.until(), "permanently");
    }

    #[test]
    fn how_long_a_ban_lasts() {
        let mut bans = Bans::default();
        assert_eq!(ban(&mut bans, "ip:1", Some(0), 10).expires, None);
        let century = 100 * 365 * 86_400;
        assert_eq!(ban(&mut bans, "ip:1", Some(century / 60 - 1), 10).expires, Some(10 + century - 60));
        assert_eq!(ban(&mut bans, "ip:1", Some(century / 60), 10).expires, Some(10 + century));
        assert_eq!(ban(&mut bans, "ip:1", Some(century / 60 + 1), 10).expires, Some(10 + century));
        assert_eq!(ban(&mut bans, "ip:1", Some(u64::MAX), 10).expires, Some(10 + century));
    }

    #[test]
    fn add_cleans_what_it_is_given() {
        let mut bans = Bans::default();
        let keys = ids(&["vimp:9", "", "license2:a", "ip:1", "license:a", "bad\u{1}id", " ip:1 "]);
        let (ban, saved) = bans.add(&keys, "Ana", " be\nnice\u{7} ", "Bo", None, 5);
        assert_eq!(saved, Ok(()));
        let expected = Ban {
            id: 1,
            identifiers: ids(&["vimp:9", "license:a", "ip:1"]),
            name: "Ana".into(),
            reason: "benice".into(),
            by: "Bo".into(),
            created: 5,
            expires: None,
        };
        assert_eq!(ban, expected);
        assert_eq!(bans.active(5), [&expected]);
    }

    #[test]
    fn reasons_are_cut_and_never_empty() {
        assert_eq!(clean_reason(""), DEFAULT_REASON);
        assert_eq!(clean_reason(" \n\t "), DEFAULT_REASON);
        assert_eq!(clean_reason(&"é".repeat(MAX_REASON_LENGTH + 5)), "é".repeat(MAX_REASON_LENGTH));
        // Control characters don't use up the length, and what the cut leaves is trimmed.
        assert_eq!(clean_reason(&format!("\n{}", "a".repeat(MAX_REASON_LENGTH))), "a".repeat(MAX_REASON_LENGTH));
        let word = "a".repeat(MAX_REASON_LENGTH - 1);
        assert_eq!(clean_reason(&format!("{word} b")), word);
    }

    #[test]
    fn find_matches_any_shared_identifier() {
        let mut bans = Bans::default();
        bans.add(&ids(&["license:a", "ip:1"]), "Ana", "", "", Some(1), 0).1.unwrap();
        assert!(bans.find(&ids(&["vimp:3", " license2:a "]), 0).is_some());
        assert!(bans.find(&ids(&["ip:1"]), 59).is_some());
        assert!(bans.find(&ids(&["ip:1"]), 60).is_none());
        assert!(bans.find(&ids(&["ip:12", ""]), 0).is_none());
        assert!(bans.find(&[], 0).is_none());
    }

    #[test]
    fn find_prefers_the_ban_that_lasts_longest() {
        let mut bans = Bans::default();
        ban(&mut bans, "ip:1", Some(5), 0);
        let long = ban(&mut bans, "ip:1", Some(50), 0);
        ban(&mut bans, "ip:1", Some(10), 0);
        assert_eq!(bans.find(&ids(&["ip:1"]), 0), Some(&long));
        let ever = ban(&mut bans, "license:a", None, 0);
        ban(&mut bans, "ip:1", Some(u64::MAX), 0);
        assert_eq!(bans.find(&ids(&["ip:1", "license:a"]), 0), Some(&ever));
    }

    #[test]
    fn numbers_are_not_reused() {
        let mut bans = Bans::default();
        assert_eq!(ban(&mut bans, "ip:1", None, 0).id, 1);
        assert_eq!(ban(&mut bans, "ip:2", None, 0).id, 2);
        assert_eq!(bans.remove("#2", 0), Ok(1));
        assert_eq!(ban(&mut bans, "ip:3", None, 0).id, 3);
    }

    #[test]
    fn numbers_follow_the_loaded_ones() {
        // The highest one counts even when it is over and in the middle.
        let folder = Folder::with(
            r#"{"bans": [{"id": 3, "identifiers": ["ip:1"]}, {"id": 40, "identifiers": ["ip:2"], "expires": 5},
            {"id": 7, "identifiers": []}]}"#,
        );
        let mut bans = Bans::load(&folder.list()).unwrap();
        assert_eq!(ban(&mut bans, "ip:3", None, 100).id, 41);
    }

    #[test]
    fn remove_by_number_or_identifier() {
        let mut bans = Bans::default();
        for key in ["ip:1", "license:a", "ip:1", "ip:2"] {
            ban(&mut bans, key, None, 0);
        }
        assert_eq!(bans.remove("#9", 0), Ok(0));
        assert_eq!(bans.remove("#x", 0), Ok(0));
        assert_eq!(bans.remove("", 0), Ok(0));
        assert_eq!(bans.remove("4", 0), Ok(0));
        assert_eq!(bans.remove("ip:1", 0), Ok(2));
        assert_eq!(bans.remove(" #4 ", 0), Ok(1));
        assert_eq!(bans.remove("license2:a", 0), Ok(1));
        assert!(bans.active(0).is_empty());
    }

    #[test]
    fn active_is_oldest_first_without_the_ended() {
        let mut bans = Bans::default();
        ban(&mut bans, "ip:1", None, 300);
        ban(&mut bans, "ip:2", Some(1), 100);
        ban(&mut bans, "ip:3", None, 100);
        ban(&mut bans, "ip:4", None, 50);
        assert_eq!(numbers(&bans.active(100)), [4, 2, 3, 1]);
        assert_eq!(numbers(&bans.active(160)), [4, 3, 1]);
    }

    #[test]
    fn a_missing_file_is_an_empty_list_kept_there() {
        assert!(!Bans::default().kept());
        let folder = Folder::new();
        let mut bans = Bans::load(&folder.list()).unwrap();
        assert!(bans.kept());
        assert!(bans.active(0).is_empty());
        assert!(!folder.list().exists());
        ban(&mut bans, "ip:1", None, 0);
        assert!(folder.list().exists());
    }

    #[test]
    fn the_file_is_written_to_be_edited() {
        let folder = Folder::new();
        let mut bans = Bans::load(&folder.list()).unwrap();
        bans.add(&ids(&["license:aa", "ip:1"]), "A\"na", "x\\y", "console", None, 1000).1.unwrap();
        bans.add(&ids(&["ip:2"]), "Bo", "", "Ana", Some(1), 1000).1.unwrap();
        let expected = r#"{
  "bans": [
    {
      "id": 1,
      "identifiers": ["license:aa", "ip:1"],
      "name": "A\"na",
      "reason": "x\\y",
      "by": "console",
      "created": 1000,
      "expires": null
    },
    {
      "id": 2,
      "identifiers": ["ip:2"],
      "name": "Bo",
      "reason": "Banned by the server.",
      "by": "Ana",
      "created": 1000,
      "expires": 1060
    }
  ]
}
"#;
        assert_eq!(fs::read_to_string(folder.list()).unwrap(), expected);
        let files: Vec<_> = fs::read_dir(&folder.0).unwrap().map(|f| f.unwrap().file_name()).collect();
        assert_eq!(files, ["bans.json"], "no temporary file is left");
    }

    #[test]
    fn what_is_saved_is_what_loads() {
        let folder = Folder::new();
        let mut bans = Bans::load(&folder.list()).unwrap();
        bans.add(&ids(&["license:ñ\"\\", "ip:1"]), "日本\n\u{1}", "a \"b\" \\ é", "", None, 7).1.unwrap();
        bans.add(&[], "", "", "x", Some(u64::MAX), 1_700_000_000).1.unwrap();
        assert_eq!(Bans::load(&folder.list()).unwrap().list, bans.list);
        assert_eq!(bans.remove("#1", 7), Ok(1));
        assert_eq!(bans.remove("#2", 7), Ok(1));
        assert!(Bans::load(&folder.list()).unwrap().list.is_empty());
    }

    #[test]
    fn saving_drops_the_bans_that_are_over() {
        let folder = Folder::new();
        let mut bans = Bans::load(&folder.list()).unwrap();
        ban(&mut bans, "ip:1", Some(1), 0);
        ban(&mut bans, "ip:2", None, 30);
        assert_eq!(bans.list.len(), 2);
        ban(&mut bans, "ip:3", None, 60);
        assert_eq!(numbers(&bans.list.iter().collect::<Vec<_>>()), [2, 3]);
        assert_eq!(Bans::load(&folder.list()).unwrap().list, bans.list);
    }

    #[test]
    fn remove_saves_only_if_something_went() {
        let folder = Folder::new();
        let mut bans = Bans::load(&folder.list()).unwrap();
        ban(&mut bans, "ip:1", None, 0);
        fs::remove_file(folder.list()).unwrap();
        assert_eq!(bans.remove("ip:2", 0), Ok(0));
        assert!(!folder.list().exists());
        assert_eq!(bans.remove("ip:1", 0), Ok(1));
        assert!(folder.list().exists());
    }

    #[test]
    fn a_ban_holds_even_if_it_is_not_saved() {
        let folder = Folder::new();
        let path = folder.0.join("gone").join("bans.json");
        let mut bans = Bans::load(&path).unwrap();
        let (ban, saved) = bans.add(&ids(&["ip:1"]), "", "", "", None, 0);
        assert!(saved.unwrap_err().contains(&path.display().to_string()));
        assert_eq!(bans.find(&ids(&["ip:1"]), 0), Some(&ban));
        assert!(bans.remove("#1", 0).unwrap_err().contains(&path.display().to_string()));
        assert!(bans.find(&ids(&["ip:1"]), 0).is_none());
    }

    #[test]
    fn a_failed_rename_leaves_no_temporary_file() {
        let folder = Folder::new();
        let mut bans = Bans::load(&folder.list()).unwrap();
        // A folder with something in it can't be replaced by a file.
        fs::create_dir_all(folder.list().join("full")).unwrap();
        assert!(bans.add(&ids(&["ip:1"]), "", "", "", None, 0).1.is_err());
        assert!(!folder.0.join("bans.json.tmp").exists());
    }

    #[test]
    fn optional_fields_may_be_missing_or_null_and_values_are_cleaned() {
        let folder = Folder::with(
            "\u{feff}{\"bans\": [{\"id\": 1, \"identifiers\": [\"license2:a\", \" license:a\", \"\"]},
            {\"id\": 2.0, \"identifiers\": [], \"name\": null, \"reason\": null, \"by\": null, \"created\": null,
             \"expires\": null},
            {\"id\": 3, \"identifiers\": [\"ip:1\"], \"reason\": \" a\\nb \", \"expires\": 99999999999999999999}]}",
        );
        let bans = Bans::load(&folder.list()).unwrap();
        let first = Ban {
            id: 1,
            identifiers: ids(&["license:a"]),
            name: String::new(),
            reason: DEFAULT_REASON.into(),
            by: String::new(),
            created: 0,
            expires: None,
        };
        assert_eq!(bans.list[0], first);
        assert_eq!(bans.list[1], Ban { id: 2, identifiers: vec![], ..first });
        assert_eq!(bans.list[2].reason, "ab");
        assert_eq!(bans.list[2].expires, Some(i64::MAX as u64));
    }

    #[test]
    fn a_file_that_is_not_a_ban_list_is_refused() {
        let cases: &[&[u8]] = &[
            b"",
            b"hello",
            b"[]",
            b"{}",
            b"null",
            b"\xff\xfe",
            br#"{"bans": null}"#,
            br#"{"bans": 3}"#,
            br#"{"bans": {"id": 1}}"#,
            br#"{"bans": [1]}"#,
            br#"{"bans": [{"identifiers": ["ip:1"]}]}"#,
            br#"{"bans": [{"id": 1}]}"#,
            br#"{"bans": [{"id": null, "identifiers": []}]}"#,
            br#"{"bans": [{"id": -1, "identifiers": []}]}"#,
            br#"{"bans": [{"id": 1.5, "identifiers": []}]}"#,
            br#"{"bans": [{"id": "1", "identifiers": []}]}"#,
            br#"{"bans": [{"id": 1, "identifiers": "ip:1"}]}"#,
            br#"{"bans": [{"id": 1, "identifiers": [5]}]}"#,
            br#"{"bans": [{"id": 1, "identifiers": [], "name": 5}]}"#,
            br#"{"bans": [{"id": 1, "identifiers": [], "expires": "soon"}]}"#,
            br#"{"bans": [{"id": 1, "identifiers": ["ip:1"]}"#,
            br#"{"bans": []} {"id": 1, "identifiers": ["ip:1"]}"#,
            br#"{"bans": []}, {"id": 1, "identifiers": ["ip:1"]}"#,
            br#"{"bans": []}]"#,
            br#"{"bans": []}}"#,
            br#"{"bans": []}}, {"id": 1}"#,
            br#"{"bans": []}, "id": 1"#,
        ];
        for case in cases {
            let folder = Folder::with(case);
            let error = Bans::load(&folder.list()).expect_err(&String::from_utf8_lossy(case));
            assert!(error.contains(&folder.list().display().to_string()), "{error}");
            assert_eq!(&fs::read(folder.list()).unwrap(), case, "the file is left as it was");
        }
    }

    #[test]
    fn a_file_that_cannot_be_read_is_an_error() {
        let folder = Folder::new();
        let error = Bans::load(&folder.0).unwrap_err();
        assert!(error.contains(&folder.0.display().to_string()), "{error}");
    }
}
