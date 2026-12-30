//! Chinese launcher releases only: the owner-authorized GitHub repository is the single
//! publication authority. Never fall back to the upstream English updater or a test URL.
//! The exact published CN Windows ZIP, tag and SHA-256 must match before installation.

use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::time::{Duration, Instant};

/// Sole release authority for the Chinese client. GitHub publication + verified SHA-256
/// is the trust model, not an independent publisher signature.
pub const REPO: &str = "shisan98/VI-MP-CN";
const API_ROOT: &str = "https://api.github.com/repos/shisan98/VI-MP-CN";
const RELEASE_ROOT: &str = "https://github.com/shisan98/VI-MP-CN/releases";
const CN_UPDATE_CONTRACT: &str = "VI-MP-CN-UPDATE-V1";
pub const OLDEST_PICK: &str = "0.3.9";

/// The actual build version, not a runtime input that can alter upgrade/downgrade policy.
pub fn current() -> String {
    env!("CARGO_PKG_VERSION").to_string()
}

/// Chinese launcher revision only. Game compatibility and Chromium use the upstream version.
pub fn revision() -> String {
    format!("{}.cn.1", current())
}

/// What `update_channel` says: "stable" or "beta".
pub fn channel(value: Option<String>) -> &'static str {
    match value.unwrap_or_default().trim().to_ascii_lowercase().as_str() {
        "beta" | "staging" | "pre" | "prerelease" | "develop" => "beta",
        _ => "stable",
    }
}

/// What `auto_update` says: "auto", "notify" or "off".
pub fn mode(value: Option<String>) -> &'static str {
    match value.unwrap_or_default().trim().to_ascii_lowercase().as_str() {
        "off" | "0" | "no" | "false" => "off",
        "notify" | "ask" => "notify",
        _ => "auto",
    }
}

/// A vimp.exe built from the repo (in target\release or target\debug): updates would mix a release into a
/// working copy, so they are off there.
pub fn dev_build(exe_dir: &Path) -> bool {
    let in_target = exe_dir.parent().and_then(|p| p.file_name()).is_some_and(|n| n.eq_ignore_ascii_case("target"));
    in_target && exe_dir.join("../../Cargo.toml").is_file()
}

// ---- versions -----------------------------------------------------------------------------------

/// A version as semver orders it: "v0.2.3-beta.1" -> ([0, 2, 3], ["beta", "1"]). Build metadata (+...) does
/// not count.
fn parse_version(v: &str) -> (Vec<u64>, Vec<String>) {
    let v = v.trim().strip_prefix("cn-").unwrap_or(v.trim()).trim_start_matches(['v', 'V']);
    let v = v.split('+').next().unwrap_or("");
    let (core, pre) = v.split_once('-').unwrap_or((v, ""));
    let mut nums: Vec<u64> = core.split('.').map(|p| p.trim().parse().unwrap_or(0)).collect();
    while nums.len() > 1 && nums.last() == Some(&0) {
        nums.pop();
    }
    let pre = if pre.is_empty() { Vec::new() } else { pre.split('.').map(|s| s.trim().to_ascii_lowercase()).collect() };
    (nums, pre)
}

fn cmp_pre_part(a: &str, b: &str) -> std::cmp::Ordering {
    match (a.parse::<u64>(), b.parse::<u64>()) {
        (Ok(x), Ok(y)) => x.cmp(&y),
        (Ok(_), Err(_)) => std::cmp::Ordering::Less,
        (Err(_), Ok(_)) => std::cmp::Ordering::Greater,
        (Err(_), Err(_)) => a.cmp(b),
    }
}

/// Semver order: 0.2.3-beta.1 < 0.2.3-beta.2 < 0.2.3-rc.1 < 0.2.3 < 0.2.4-beta.1.
pub fn compare(a: &str, b: &str) -> std::cmp::Ordering {
    use std::cmp::Ordering::*;
    let ((mut an, ap), (mut bn, bp)) = (parse_version(a), parse_version(b));
    let n = an.len().max(bn.len());
    an.resize(n, 0);
    bn.resize(n, 0);
    match an.cmp(&bn) {
        Equal => {}
        o => return o,
    }
    match (ap.is_empty(), bp.is_empty()) {
        (true, true) => return Equal,
        (true, false) => return Greater,
        (false, true) => return Less,
        _ => {}
    }
    for (x, y) in ap.iter().zip(&bp) {
        match cmp_pre_part(x, y) {
            Equal => {}
            o => return o,
        }
    }
    ap.len().cmp(&bp.len())
}

/// Is `latest` newer than `current`?
pub fn newer(latest: &str, current: &str) -> bool {
    compare(latest, current) == std::cmp::Ordering::Greater
}

// ---- a small JSON reader (the release from GitHub's API) ------------------------------------------

#[derive(Debug, Clone, PartialEq)]
pub enum Json {
    Null,
    Bool(bool),
    Num(f64),
    Str(String),
    Arr(Vec<Json>),
    Obj(Vec<(String, Json)>),
}

impl Json {
    pub fn parse(s: &str) -> Option<Json> {
        let mut p = Parser { s: s.as_bytes(), i: 0 };
        let v = p.value(0)?;
        p.ws();
        (p.i == p.s.len()).then_some(v)
    }

    pub fn get(&self, key: &str) -> Option<&Json> {
        match self {
            Json::Obj(o) => o.iter().find(|(k, _)| k == key).map(|(_, v)| v),
            _ => None,
        }
    }

    pub fn str(&self, key: &str) -> Option<&str> {
        match self.get(key)? {
            Json::Str(s) => Some(s),
            _ => None,
        }
    }

    pub fn num(&self, key: &str) -> Option<f64> {
        match self.get(key)? {
            Json::Num(n) => Some(*n),
            _ => None,
        }
    }

    pub fn truthy(&self, key: &str) -> bool {
        matches!(self.get(key), Some(Json::Bool(true)))
    }
}

struct Parser<'a> {
    s: &'a [u8],
    i: usize,
}

impl Parser<'_> {
    fn ws(&mut self) {
        while self.i < self.s.len() && self.s[self.i].is_ascii_whitespace() {
            self.i += 1;
        }
    }

    fn eat(&mut self, word: &str) -> bool {
        if self.s[self.i..].starts_with(word.as_bytes()) {
            self.i += word.len();
            true
        } else {
            false
        }
    }

    fn value(&mut self, depth: u32) -> Option<Json> {
        if depth > 64 {
            return None;
        }
        self.ws();
        match *self.s.get(self.i)? {
            b'{' => {
                self.i += 1;
                let mut o = Vec::new();
                self.ws();
                if self.eat("}") {
                    return Some(Json::Obj(o));
                }
                loop {
                    self.ws();
                    let k = self.string()?;
                    self.ws();
                    if !self.eat(":") {
                        return None;
                    }
                    o.push((k, self.value(depth + 1)?));
                    self.ws();
                    if self.eat(",") {
                        continue;
                    }
                    return self.eat("}").then_some(Json::Obj(o));
                }
            }
            b'[' => {
                self.i += 1;
                let mut a = Vec::new();
                self.ws();
                if self.eat("]") {
                    return Some(Json::Arr(a));
                }
                loop {
                    a.push(self.value(depth + 1)?);
                    self.ws();
                    if self.eat(",") {
                        continue;
                    }
                    return self.eat("]").then_some(Json::Arr(a));
                }
            }
            b'"' => self.string().map(Json::Str),
            b't' if self.eat("true") => Some(Json::Bool(true)),
            b'f' if self.eat("false") => Some(Json::Bool(false)),
            b'n' if self.eat("null") => Some(Json::Null),
            _ => {
                let start = self.i;
                while self.i < self.s.len() && matches!(self.s[self.i], b'-' | b'+' | b'.' | b'e' | b'E' | b'0'..=b'9') {
                    self.i += 1;
                }
                std::str::from_utf8(&self.s[start..self.i]).ok()?.parse().ok().map(Json::Num)
            }
        }
    }

    fn hex4(&mut self) -> Option<u32> {
        let h = std::str::from_utf8(self.s.get(self.i..self.i + 4)?).ok()?;
        self.i += 4;
        u32::from_str_radix(h, 16).ok()
    }

    fn string(&mut self) -> Option<String> {
        if !self.eat("\"") {
            return None;
        }
        let mut out = Vec::new();
        loop {
            let c = *self.s.get(self.i)?;
            self.i += 1;
            match c {
                b'"' => return String::from_utf8(out).ok(),
                b'\\' => {
                    let e = *self.s.get(self.i)?;
                    self.i += 1;
                    let ch = match e {
                        b'n' => '\n',
                        b't' => '\t',
                        b'r' => '\r',
                        b'b' => '\u{8}',
                        b'f' => '\u{c}',
                        b'u' => {
                            let hi = self.hex4()?;
                            let cp = if (0xD800..0xDC00).contains(&hi) && self.eat("\\u") {
                                let lo = self.hex4()?;
                                0x10000 + ((hi - 0xD800) << 10) + (lo.wrapping_sub(0xDC00) & 0x3FF)
                            } else {
                                hi
                            };
                            char::from_u32(cp).unwrap_or('\u{FFFD}')
                        }
                        other => other as char,
                    };
                    let mut buf = [0u8; 4];
                    out.extend_from_slice(ch.encode_utf8(&mut buf).as_bytes());
                }
                c => out.push(c),
            }
        }
    }
}

// ---- the latest release -------------------------------------------------------------------------

#[derive(Debug, Clone, PartialEq)]
pub struct Release {
    pub tag: String,
    /// The release's page on GitHub.
    pub page: String,
    pub notes: String,
    pub asset: String,
    pub url: String,
    pub size: u64,
    /// Lowercase hex, when GitHub gives it.
    pub sha256: Option<String>,
    /// The release's SHA256SUMS.txt (tools/package-release.ps1), when it has one.
    pub sums_url: Option<String>,
    /// A GitHub pre-release (the beta channel's).
    pub prerelease: bool,
    /// When it came out (YYYY-MM-DD), "" when GitHub did not say.
    pub date: String,
}

/// The newest installable release on this channel, or a confirmed absence. An old
/// CN release with the retired updater is normal history, not a network failure.
pub fn release_from(json:&str,channel:&str)->Result<Option<Release>,String>{
    let list=catalog_from(json,Some(channel))?;
    Ok(list.into_iter().next())
}

/// Strict owner release tag and exact package name, not arbitrary .zip.
fn cn_version(tag: &str) -> Option<&str> {
    let v = tag.strip_prefix("cn-")?;
    if v.len()>40 || v.contains("..") { return None; }
    let (core, pre) = v.split_once('-').map_or((v,None), |(a,b)|(a,Some(b)));
    let numeric = |part: &str| !part.is_empty() && part.bytes().all(|b| b.is_ascii_digit())
         && (part=="0" || !part.starts_with('0')) && part.parse::<u64>().is_ok();
    if core.split('.').count()!=3 || !core.split('.').all(numeric) { return None; }
    if let Some(pre)=pre {
        if pre.is_empty() || !pre.split('.').all(|p| !p.is_empty() && p.bytes().all(|c|c.is_ascii_alphanumeric() || c==b'-')) {return None;}
    }
    Some(v)
}
fn release_tag(rel: &Release) -> String { format!("cn-{}",rel.tag.trim_start_matches('v')) }
fn expected_asset(v: &str) -> String { format!("VI-MP-CN-v{v}-windows-x64.zip") }
fn asset_url(tag: &str, name: &str) -> String { format!("{RELEASE_ROOT}/download/{tag}/{name}") }

/// Official body checksum only when the body explicitly names the sole expected Windows asset.
fn body_digest(body: &str, asset: &str) -> Result<Option<String>, String> {
    if !body.contains(asset) {return Ok(None);}
    let mut values=Vec::new();
    for line in body.lines() {
        let line=line.trim().trim_matches(['#','*','`',' ']);
        let lower=line.to_ascii_lowercase();
        if lower.starts_with("sha-256") || lower.starts_with("sha256") {
            for word in line.split(|c:char|!c.is_ascii_hexdigit()) {
                if is_hex64(word) {values.push(word.to_ascii_lowercase());}
            }
        } else if let Some(h)=sum_for(line,asset) {values.push(h);}
    }
    values.sort();values.dedup();
    if values.len()>1 {return Err("中文发布页的 SHA-256 相互冲突，未安装。".into());}
    Ok(values.pop())
}
fn release_of(j: &Json) -> Result<Release, String> {
    let raw = j.str("tag_name").ok_or("中文发布缺少版本标签")?;
    let v = cn_version(raw).ok_or("不是 VI-MP-CN 正式版本标签")?;
    if compare(v, OLDEST_PICK).is_lt() {return Err(format!("旧中文版本 {v} 不支持安全自有更新，不可切换。"));}
    if j.truthy("draft") {return Err("草稿不是可安装的中文发布".into());}
    let assets = match j.get("assets") {Some(Json::Arr(a))=>a.as_slice(), _=> &[]};
    let asset = expected_asset(v);
    let mut zips=assets.iter().filter(|a|a.str("name")==Some(asset.as_str()));
    let zip=zips.next().ok_or_else(||format!("{raw} 没有正式中文 Windows x64 安装包"))?;
    if zips.next().is_some() {return Err("重复中文 Windows 安装包，拒绝更新".into());}
    let url=zip.str("browser_download_url").ok_or("中文安装包没有下载地址")?;
    if url!=asset_url(raw,&asset) {return Err("中文安装包地址与发布标签不符，未安装。".into());}
    let size=zip.num("size").filter(|n|n.is_finite() && n.fract()==0.0 && *n>0.0 && *n<=4_294_967_296.0)
        .ok_or("中文安装包大小无效")? as u64;
    let digest=match zip.get("digest") {
        None|Some(Json::Null)=>None,
        Some(Json::Str(d))=>Some(d.strip_prefix("sha256:").filter(|h|is_hex64(h)).ok_or("发布包 SHA-256 无效")?.to_ascii_lowercase()),
        _=>return Err("发布包 SHA-256 无效".into())
    };
    let notes=j.str("body").unwrap_or_default().to_string();
    let body=body_digest(&notes,&asset)?;
    if let (Some(a),Some(b))=(&digest,&body) {if a!=b {return Err("GitHub 与中文发布页 SHA-256 冲突，未安装。".into());}}
    let sha256=digest.or(body);
    let mut lists=assets.iter().filter(|a|a.str("name")==Some(SUMS));
    let sums_url=match lists.next() {
        None=>None,
        Some(a)=>{
            let u=a.str("browser_download_url").ok_or("校验清单缺少地址")?;
            if u!=asset_url(raw,SUMS) || lists.next().is_some(){return Err("中文校验清单地址或数量异常".into());}
            Some(u.to_string())
        }
    };
    if sha256.is_none() && sums_url.is_none() {return Err("中文发行未发布 SHA-256，不能安装。".into());}
    Ok(Release{ page:format!("{RELEASE_ROOT}/tag/{raw}"), notes, asset, url:url.to_string(),size,sha256,sums_url,
        prerelease:j.truthy("prerelease") || v.contains('-'),
        date:j.str("published_at").map(|d|d.chars().take(10).collect()).unwrap_or_default(),
        tag:format!("v{v}") })
}

pub const SUMS: &str = "SHA256SUMS.txt";
fn is_hex64(h: &str) -> bool {h.len()==64 && h.bytes().all(|b|b.is_ascii_hexdigit())}

/// Revalidate even cached releases; never a runtime test override.
fn origin(rel: &Release) -> Result<(), String> {
    let tag=release_tag(rel);
    let v=cn_version(&tag).ok_or("中文发布标签无效")?;
    if compare(v,OLDEST_PICK).is_lt() || rel.asset!=expected_asset(v) || rel.url!=asset_url(&tag,&rel.asset)
       || rel.sums_url.as_ref().is_some_and(|u|*u!=asset_url(&tag,SUMS))
       || rel.sha256.as_ref().is_some_and(|h|!is_hex64(h)) || rel.size==0 || rel.size>4_294_967_296
       || (rel.sha256.is_none() && rel.sums_url.is_none()) {
        return Err("发布包不符合 VI-MP-CN 安全更新合同，未安装。".into());
    }
    Ok(())
}

/// The SHA-256 for `asset` in a SHA256SUMS.txt (`<hex>  <name>`, or `<hex> *<name>`), lowercase.
pub fn sum_for(sums: &str, asset: &str) -> Option<String> {
    let mut result:Option<String>=None;
    for l in sums.lines() {
        if let Some((hash,name))=l.trim().split_once(char::is_whitespace) {
            if name.trim_start().trim_start_matches('*')!=asset {continue;}
            if !is_hex64(hash){return None;}
            let h=hash.to_ascii_lowercase();
            if result.as_ref().is_some_and(|v|*v!=h){return None;}
            result=Some(h);
        }
    }
    result
}

/// The SHA-256 the download must have: GitHub's digest of the asset and the line for it in SHA256SUMS.txt.
/// Both must agree when both are there; at least one must be. `sums` is the text of SHA256SUMS.txt if the
/// release has one.
pub fn expected_sha256(digest: Option<&str>, sums: Option<&str>, asset: &str) -> Result<String, String> {
    if digest.is_some_and(|h|!is_hex64(h)) {return Err("发布包 SHA-256 无效，未安装。".into());}
    let listed = match sums {
        Some(text) => Some(sum_for(text, asset).ok_or_else(|| format!("{SUMS} does not list {asset}: not installed"))?),
        None => None,
    };
    match (digest.map(str::to_ascii_lowercase), listed) {
        (Some(d), Some(l)) if d != l => Err(format!("GitHub says {asset} has SHA-256 {d}, {SUMS} says {l}: not installed")),
        (Some(d), _) => Ok(d),
        (None, Some(l)) => Ok(l),
        (None, None) => Err(format!("the release publishes no SHA-256 for {asset}, so it cannot be checked: not installed")),
    }
}

/// Whether the downloaded file's SHA-256 (`have`) is the published one (`want`).
pub fn verify(have: &str, want: &str, asset: &str) -> Result<(), String> {
    if have.eq_ignore_ascii_case(want) {
        Ok(())
    } else {
        Err(format!("the download's SHA-256 is {have}, the release says {want} for {asset}: not installed"))
    }
}

/// Only the owner's exact GitHub metadata endpoint.
fn ask<T>(github: &str, none: &str, parse: impl Fn(&str) -> Result<T, String>) -> Result<T, String> {
    parse(&api_get(&format!("{API_ROOT}{github}"), none)?)
}

pub(crate) fn tool(name: &str) -> Command {
    // System32's own, not one that happens to be first in PATH.
    let path = std::env::var_os("SystemRoot")
        .map(|r| PathBuf::from(r).join("System32").join(format!("{name}.exe")))
        .filter(|p| p.is_file())
        .unwrap_or_else(|| PathBuf::from(name));
    let mut c = Command::new(path);
    c.stdin(Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        c.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    c
}

/// TLS only; do not read user curlrc or enable alternative update protocols.
fn curl(url: &str) -> Command {
    let mut c=tool("curl");
    c.args(["-q","-fsSL","--proto","=https","--proto-redir","=https","--max-redirs","5","--retry","2","-A"])
        .arg(format!("{CN_UPDATE_CONTRACT}/{}",current())).arg(url);
    c
}

/// The owner repository's GitHub API response.
fn api_get(url: &str, none: &str) -> Result<String, String> {
    let out = curl(url)
        .args(["-H", "Accept: application/vnd.github+json", "--connect-timeout", "5", "--max-time", "10"])
        .args(["--max-redirs","0"])
        .output()
        .map_err(|e| format!("cannot run curl.exe ({e}); it comes with Windows 10 and 11"))?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr);
        let err = err.trim();
        return Err(if err.contains("404") {
            none.to_string()
        } else if err.contains("403") || err.contains("429") {
            "GitHub 暂时限制检查次数，请稍后重试。".into()
        } else {
            format!("无法连接 VI-MP-CN 官方发布：{}", if err.is_empty() { "无响应" } else { err })
        });
    }
    Ok(String::from_utf8_lossy(&out.stdout).into_owned())
}

/// Eligible CN packages for both channels; never consult upstream.
pub fn latest(channel: &str) -> Result<Option<Release>, String> {
    crate::update_health::observe(&crate::config_path(),channel,crate::now_ms,||{
        ask("/releases?per_page=100","无法获取 VI-MP-CN 官方发行目录（404）。",|body| release_from(body,channel))
    })
}

// ---- picking a version (Settings > Updates > Version to play, `vimp update --to`) ------------------
//
// Unlike the updates above, a pick may go back: Stable after a beta, or the exact version a server runs.

/// What a pick asks for.
#[derive(Debug, Clone, PartialEq)]
pub enum Want {
    /// The newest release of a channel ("stable" or "beta"), older than this one or not.
    Latest(&'static str),
    /// One version, without the v ("0.2.7", "0.2.8-beta.3").
    Exact(String),
}

/// `stable`, `staging` (or `beta`), or a version such as `0.2.7` / `v0.2.8-beta.3`.
pub fn want(s: &str) -> Result<Want, String> {
    let t = s.trim();
    match t.to_ascii_lowercase().as_str() {
        "stable" | "main" => return Ok(Want::Latest("stable")),
        "beta" | "staging" | "pre" | "prerelease" | "develop" => return Ok(Want::Latest("beta")),
        _ => {}
    }
    let v = t.strip_prefix("cn-").unwrap_or(t).trim_start_matches(['v', 'V']);
    let ok = v.len() <= 32
        && v.as_bytes().first().is_some_and(u8::is_ascii_digit)
        && v.chars().all(|c| c.is_ascii_alphanumeric() || ".-+".contains(c));
    if ok {
        Ok(Want::Exact(v.to_string()))
    } else {
        Err(format!("\"{t}\" is not a version: stable, staging (beta) or a number such as 0.2.7"))
    }
}

/// Distinguish real metadata errors/rejected eligible assets from a successful catalog
/// with only old, draft, foreign, or another channel's releases. Never install an old CN file.
fn catalog_from(json:&str,channel:Option<&str>)->Result<Vec<Release>,String>{
    let j=Json::parse(json).ok_or("GitHub 回复不是有效 JSON")?;
    if let Some(m)=j.str("message"){return Err(format!("GitHub API: {m}"));}
    let list=match &j {
        Json::Arr(a)=>a.iter().collect::<Vec<_>>(),
        Json::Obj(_) if j.str("tag_name").is_some()=>vec![&j],
        _=>return Err("GitHub 中文发行目录格式无效".into())
    };
    let mut out=Vec::new();
    for row in list{
        let raw=row.str("tag_name").ok_or("GitHub 中文发行记录缺少标签")?;
        if row.truthy("draft"){continue;}
        let Some(ver)=cn_version(raw)else{
            if raw.starts_with("cn-"){return Err("中文发行标签无效，未通过校验。".into());}
            continue;
        };
        if compare(ver,OLDEST_PICK).is_lt(){continue;}
        if channel==Some("stable") && (row.truthy("prerelease")||ver.contains('-')){continue;}
        out.push(release_of(row)?);
    }
    out.sort_by(|a,b|compare(&b.tag,&a.tag));out.dedup_by(|a,b|compare(&a.tag,&b.tag).is_eq());
    Ok(out)
}
pub fn releases_from(json:&str)->Result<Vec<Release>,String>{catalog_from(json,None)}

/// The release `want` names in a list from `releases_from` (newest first).
pub fn pick<'a>(list: &'a [Release], want: &Want) -> Result<&'a Release, String> {
    match want {
        Want::Latest(ch) => list
            .iter()
            .find(|r| *ch == "beta" || !r.prerelease)
            .ok_or_else(|| format!("{REPO} has no {} release yet", if *ch == "beta" { "staging (beta)" } else { "stable" })),
        Want::Exact(v) => list.iter().find(|r| compare(&r.tag, v) == std::cmp::Ordering::Equal).ok_or_else(|| {
            if compare(v, OLDEST_PICK) == std::cmp::Ordering::Less {
                format!("旧中文版 {v} 早于自有更新基线 {OLDEST_PICK}，不能安全切换。")
            } else {
                format!("VI-MP-CN 官方尚无支持安全更新的版本 {v}。")
            }
        }),
    }
}

/// How to pick version `v` to play on a server that runs it: by its channel when it is the newest there, so VI:MP
/// keeps following that channel; else that exact version, pinned. As the window's "Play vX.Y.Z" does.
pub fn pick_for(list: &[Release], v: &str) -> Want {
    ["stable", "beta"]
        .into_iter()
        .map(Want::Latest)
        .find(|w| pick(list, w).is_ok_and(|r| compare(&r.tag, v) == std::cmp::Ordering::Equal))
        .unwrap_or_else(|| Want::Exact(v.trim_start_matches(['v', 'V']).to_string()))
}

/// The releases that can be picked (GitHub's last 100), newest first.
pub fn releases() -> Result<Vec<Release>, String> {
    ask("/releases?per_page=100", "无法获取 VI-MP-CN 官方发行目录（404）。", releases_from)
}

// ---- download -----------------------------------------------------------------------------------

fn work_dir(to:&Path,tag:&str)->PathBuf {
    use std::sync::atomic::{AtomicU64,Ordering};
    static NEXT:AtomicU64=AtomicU64::new(0);
    let tag:String=tag.chars().filter(|c|c.is_ascii_alphanumeric()||".-_".contains(*c)).collect();
    to.join(format!("vimp-cn-update-{tag}-{}-{}",std::process::id(),NEXT.fetch_add(1,Ordering::Relaxed)))
}

/// Official checksum on the exact CN release.
fn fetch_sums(rel: &Release) -> Result<Option<String>, String> {
    let Some(url)=&rel.sums_url else{return Ok(None);};
    let sums=fetch_small(url,SUMS)?;
    String::from_utf8(sums).map(Some).map_err(|_|"中文校验清单编码无效".into())
}

fn github_asset_final(url:&str)->bool{
    [RELEASE_ROOT,"https://release-assets.githubusercontent.com/","https://objects.githubusercontent.com/","https://github-releases.githubusercontent.com/"]
       .iter().any(|host|url.starts_with(*host) && (host.ends_with('/') || url.as_bytes().get(host.len())==Some(&b'/')))
}
/// A published checksum file; split the final URL from its body and reject foreign destinations.
fn fetch_small(url:&str,name:&str)->Result<Vec<u8>,String>{
    let out=curl(url).args(["--max-time","30","--max-filesize","1048576","--write-out","\n%{url_effective}"])
       .output().map_err(|e|e.to_string())?;
    if !out.status.success(){return Err(format!("无法下载校验清单 {name}"));}
    let Some(split)=out.stdout.iter().rposition(|b|*b==b'\n')else{return Err("校验清单下载来源未知".into());};
    if !github_asset_final(&String::from_utf8_lossy(&out.stdout[split+1..])){return Err("校验清单重定向非官方 GitHub 存储".into());}
    Ok(out.stdout[..split].to_vec())
}

/// Downloads the release's zip; `progress(done, total)` while it comes. Refuses an address that `origin`
/// does, then checks size and SHA-256 (`expected_sha256`): a file that does not match is deleted.
pub fn download(rel: &Release, to: &Path, mut progress: impl FnMut(u64, u64)) -> Result<PathBuf, String> {
    origin(rel)?;
    let sums = fetch_sums(rel)?;
    let want = expected_sha256(rel.sha256.as_deref(), sums.as_deref(), &rel.asset)?;
    let dir = work_dir(to,&rel.tag);
    std::fs::create_dir(&dir).map_err(|e| format!("cannot make {}: {e}",dir.display()))?;
    struct OwnedDownload(Option<PathBuf>);
    impl Drop for OwnedDownload {fn drop(&mut self){if let Some(p)=self.0.take(){let _=std::fs::remove_dir_all(p);}}}
    let mut cleanup=OwnedDownload(Some(dir.clone()));
    let zip = dir.join("release.zip");
    let mut child = curl(&rel.url)
        .args(["--connect-timeout","10","--speed-limit","1024","--speed-time","45","--max-time","900","--max-filesize",&rel.size.to_string(),"--write-out","%{url_effective}","-o"])
        .arg(&zip)
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .map_err(|e| format!("cannot run curl.exe: {e}"))?;
    let mut last = Instant::now();
    let status = loop {
        match child.try_wait() {
            Ok(Some(s)) => break s,
            Ok(None) => {
                if last.elapsed() >= Duration::from_millis(250) {
                    last = Instant::now();
                    progress(std::fs::metadata(&zip).map(|m| m.len()).unwrap_or(0), rel.size);
                }
                std::thread::sleep(Duration::from_millis(50));
            }
            Err(e) => return Err(format!("cannot watch curl.exe: {e}")),
        }
    };
    if !status.success() {
        let mut err = String::new();
        if let Some(mut e) = child.stderr.take() {
            let _ = std::io::Read::read_to_string(&mut e, &mut err);
        }
        return Err(format!("the download failed: {}", err.trim()));
    }
    let mut final_url=String::new();
    if let Some(mut stream)=child.stdout.take(){std::io::Read::read_to_string(&mut stream,&mut final_url).map_err(|e|e.to_string())?;}
    if !github_asset_final(&final_url){return Err("安装包重定向非官方 GitHub 存储，未安装。".into());}
    let got = std::fs::metadata(&zip).map(|m| m.len()).unwrap_or(0);
    progress(got, rel.size.max(got));
    if rel.size > 0 && got != rel.size {
        let _ = std::fs::remove_dir_all(&dir);
        return Err(format!("the download is {got} bytes, the release says {}", rel.size));
    }
    let checked = sha256_file(&zip).and_then(|have| verify(&have, &want, &rel.asset));
    checked?;
    cleanup.0=None;
    Ok(zip)
}

// ---- SHA-256 (FIPS 180-4), so the check needs no other program ---------------------------------------

pub struct Sha256 {
    h: [u32; 8],
    buf: [u8; 64],
    len: usize,
    total: u64,
}

const K: [u32; 64] = [
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
];

impl Default for Sha256 {
    fn default() -> Self {
        Sha256 {
            h: [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19],
            buf: [0; 64],
            len: 0,
            total: 0,
        }
    }
}

impl Sha256 {
    fn block(&mut self, b: &[u8; 64]) {
        let mut w = [0u32; 64];
        for (i, c) in b.chunks_exact(4).enumerate() {
            w[i] = u32::from_be_bytes([c[0], c[1], c[2], c[3]]);
        }
        for i in 16..64 {
            let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
            let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16].wrapping_add(s0).wrapping_add(w[i - 7]).wrapping_add(s1);
        }
        let [mut a, mut b, mut c, mut d, mut e, mut f, mut g, mut h] = self.h;
        for i in 0..64 {
            let t1 = h
                .wrapping_add(e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25))
                .wrapping_add((e & f) ^ (!e & g))
                .wrapping_add(K[i])
                .wrapping_add(w[i]);
            let t2 = (a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22)).wrapping_add((a & b) ^ (a & c) ^ (b & c));
            (h, g, f, e, d, c, b, a) = (g, f, e, d.wrapping_add(t1), c, b, a, t1.wrapping_add(t2));
        }
        for (s, v) in self.h.iter_mut().zip([a, b, c, d, e, f, g, h]) {
            *s = s.wrapping_add(v);
        }
    }

    pub fn update(&mut self, mut data: &[u8]) {
        self.total = self.total.wrapping_add(data.len() as u64);
        while !data.is_empty() {
            let n = (64 - self.len).min(data.len());
            self.buf[self.len..self.len + n].copy_from_slice(&data[..n]);
            self.len += n;
            data = &data[n..];
            if self.len == 64 {
                let b = self.buf;
                self.block(&b);
                self.len = 0;
            }
        }
    }

    /// The digest, lowercase hex.
    pub fn hex(mut self) -> String {
        let bits = self.total.wrapping_mul(8);
        self.update(&[0x80]);
        while self.len != 56 {
            self.update(&[0]);
        }
        self.update(&bits.to_be_bytes());
        self.h.iter().map(|w| format!("{w:08x}")).collect()
    }
}

/// The SHA-256 of a file, lowercase hex.
pub fn sha256_file(path: &Path) -> Result<String, String> {
    use std::io::Read;
    let mut f = std::fs::File::open(path).map_err(|e| format!("cannot read {}: {e}", path.display()))?;
    let mut h = Sha256::default();
    let mut buf = vec![0u8; 1 << 16];
    loop {
        match f.read(&mut buf) {
            Ok(0) => break,
            Ok(n) => h.update(&buf[..n]),
            Err(e) if e.kind() == std::io::ErrorKind::Interrupted => {}
            Err(e) => return Err(format!("cannot read {}: {e}", path.display())),
        }
    }
    Ok(h.hex())
}

/// Portable archive member names only. Reject absolute, traversal, ADS and Win32 aliases.
fn normal_name(name:&str)->bool {
    let n=name.trim_end_matches('/');
    if n.is_empty()||n.starts_with('/')||n.contains('\\')||n.contains(':'){return false;}
    n.split('/').all(|c|{
        let base=c.split('.').next().unwrap_or("").to_ascii_uppercase();
        !c.is_empty() && c!="." && c!=".." && !c.ends_with(['.',' '])
            && !c.chars().any(|x|x.is_control()||"<>:\"|?*".contains(x))
            && !matches!(base.as_str(),"CON"|"PRN"|"AUX"|"NUL"|"COM1"|"COM2"|"COM3"|"COM4"|"COM5"|"COM6"|"COM7"|"COM8"|"COM9"|"LPT1"|"LPT2"|"LPT3"|"LPT4"|"LPT5"|"LPT6"|"LPT7"|"LPT8"|"LPT9")
    })
}
fn zip_entries(list:&str)->bool {
    let mut seen=std::collections::BTreeSet::new();
    let mut any=false;
    for n in list.lines(){
        if !normal_name(n)||!seen.insert(n.trim_end_matches('/').to_ascii_lowercase()){return false;}
        any=true;
    }
    any
}
/// Inspect before extracting a checked ZIP; no symbolic/hardlink or special entries.
pub fn extract(zip:&Path)->Result<PathBuf,String>{
    let names=tool("tar").arg("-tf").arg(zip).output().map_err(|e|e.to_string())?;
    let lines=String::from_utf8_lossy(&names.stdout);
    let types=tool("tar").arg("-tvf").arg(zip).output().map_err(|e|e.to_string())?;
    let typed=String::from_utf8_lossy(&types.stdout);
    if !names.status.success()||!types.status.success()||!zip_entries(&lines)
      || lines.lines().count()!=typed.lines().count()||typed.lines().any(|l| !matches!(l.as_bytes().first(),Some(b'-'|b'd'))) {
        return Err("中文安装包含不安全路径或链接，未安装。".into());
    }
    let dir=zip.with_file_name("files");
    if dir.exists(){return Err("更新解压目录已存在，未安装。".into());}
    std::fs::create_dir(&dir).map_err(|e|format!("cannot make {}: {e}",dir.display()))?;
    let out=tool("tar").arg("-xf").arg(zip).arg("-C").arg(&dir).output().map_err(|e|e.to_string())?;
    if !out.status.success(){return Err("中文安装包解压失败，原版本未更改。".into());}
    release_root(&dir)
}

fn release_root(dir: &Path) -> Result<PathBuf, String> {
    if dir.join("vimp.exe").is_file() {
        return Ok(dir.to_path_buf());
    }
    let subs: Vec<PathBuf> = std::fs::read_dir(dir).map_err(|e| e.to_string())?.flatten().map(|e| e.path()).filter(|p| p.is_dir()).collect();
    match subs.as_slice() {
        [one] if one.join("vimp.exe").is_file() => Ok(one.clone()),
        _ => Err("the release zip has no vimp.exe".into()),
    }
}

// ---- install ------------------------------------------------------------------------------------

/// File paths shipped by the actual CN client package. This is not an arbitrary ZIP installer.
/// All user configuration, server data, caches, saves, mods and unknown paths stay untouched.
fn package_file(rel:&Path)->bool {
    let n=rel.to_string_lossy().replace('\\',"/").to_ascii_lowercase();
    if !normal_name(&n){return false;}
    let parts:Vec<_>=n.split('/').collect();
    if parts.iter().any(|p|matches!(*p,"config.ini"|"vimp.ini"|"server.cfg"|"mods"|"save"|"saves"|"data"|"cache"|"userdata"|"online-data"|"server"|"vodka")){return false;}
    if parts.len()==1 {
        return matches!(parts[0],"vimp.exe"|"vimp.dll"|"vimp.asi"|"vicehook.dll"|"vimp_stream.dll"|"client.sha256"|"license"|"third_party.md"|"使用说明.txt");
    }
    if parts[0]=="loader" {return n=="loader/xinput1_4.dll";}
    if is_old(parts.last().unwrap_or(&"")){return false;}
    match parts.as_slice(){
        ["nui-cef",file]=>matches!(*file,"chromium.txt"|"vimp_nui_backend.dll"|"vimp_nui_game.dll"),
        ["cs",file]=>matches!(*file,"vimp-cs.exe"|"citizenfx.core.client.dll"|"citizenfx.core.client.deps.json"|"citizenfx.core.client.runtimeconfig.json"),
        ["v8",file]=>matches!(*file,"icudtl.dat"|"icuuc.dll"|"third_party_abseil-cpp_absl.dll"|"third_party_icu_icui18n.dll"|"third_party_zlib.dll"|"v8_libbase.dll"|"v8_libplatform.dll"|"v8.dll"),
        ["licenses",file]=> (file.contains("license")||file.contains("notice")||file.starts_with("ofl-")) && (file.ends_with(".txt")||file.ends_with(".md")),
        ["dotnet",file]=>matches!(*file,"dotnet.exe"|"license.txt"|"thirdpartynotices.txt"),
        ["dotnet","host","fxr",ver,"hostfxr.dll"]=>ver.split('.').count()==3&&ver.split('.').all(|p|p.parse::<u64>().is_ok()),
        ["dotnet","shared","microsoft.netcore.app",ver,file]=>ver.split('.').count()==3&&ver.split('.').all(|p|p.parse::<u64>().is_ok())
            && (file.ends_with(".dll")||file.ends_with(".json")||matches!(*file,"createdump.exe"|".version")),
        _=>false
    }
}
fn reparse(m:&std::fs::Metadata)->bool {
    #[cfg(windows)] {use std::os::windows::fs::MetadataExt; if m.file_attributes() & 0x400 !=0{return true;}}
    m.file_type().is_symlink()
}
fn safe_path(root:&Path,rel:&Path)->Result<(),String>{
    let mut p=root.to_path_buf();
    let inspect=|p:&Path|->Result<(),String>{match std::fs::symlink_metadata(p){
        Ok(m) if reparse(&m)=>Err(format!("拒绝链接或重解析点：{}",p.display())),
        Ok(_)=>Ok(()),Err(e) if e.kind()==std::io::ErrorKind::NotFound=>Ok(()),Err(e)=>Err(e.to_string())
    }};
    for parent in root.ancestors(){inspect(parent)?;}
    inspect(&p)?;
    for c in rel.components(){
       if !matches!(c,std::path::Component::Normal(_)){return Err("不安全的安装路径".into());}
       p.push(c.as_os_str());inspect(&p)?;
    }
    Ok(())
}
fn files(root:&Path)->Result<Vec<PathBuf>,String>{
    let mut out=Vec::new();let mut todo=vec![PathBuf::new()];
    safe_path(root,Path::new(""))?;
    while let Some(rel)=todo.pop(){
        for e in std::fs::read_dir(root.join(&rel)).map_err(|e|e.to_string())? {
            let e=e.map_err(|e|e.to_string())?;
            let r=rel.join(e.file_name());let m=std::fs::symlink_metadata(e.path()).map_err(|e|e.to_string())?;
            if reparse(&m){return Err("安装包不能含链接。".into());}
            if m.is_dir(){todo.push(r);}else if m.is_file(){out.push(r);}else{return Err("安装包含非普通文件。".into());}
        }
    }
    out.sort();Ok(out)
}
/// Check the actual CN launcher contract and the package's own component manifest before
/// any installation writes. An old/untranslated launcher cannot pass merely by naming its ZIP.
fn validate_payload(root:&Path)->Result<(),String>{
    for rel in files(root)?{safe_path(root,&rel)?;}
    let exe=std::fs::read(root.join("vimp.exe")).map_err(|_|"中文包缺少启动器")?;
    if !exe.windows(CN_UPDATE_CONTRACT.len()).any(|w|w==CN_UPDATE_CONTRACT.as_bytes())
        || !exe.windows(API_ROOT.len()).any(|w|w==API_ROOT.as_bytes()) {
        return Err("该中文启动器未实现自有更新合同；禁止安装旧版或英文版。".into());
    }
    let manifest=std::fs::read_to_string(root.join("client.sha256")).map_err(|_|"中文安装包缺少组件校验清单")?;
    let modern = root.join("vimp.dll").is_file();
    let required: &[&str] = if modern {
        &["vimp.dll","vimp.asi","ViceHook.dll","loader/xinput1_4.dll","cs/vimp-cs.exe",
          "nui-cef/chromium.txt","nui-cef/vimp_nui_backend.dll","nui-cef/vimp_nui_game.dll"]
    } else {
        &["vimp.asi","ViceHook.dll","loader/xinput1_4.dll","vimp_stream.dll"]
    };
    for rel in required {
       let want=sum_for(&manifest,rel).ok_or_else(||format!("中文组件校验缺失或冲突：{rel}"))?;
       let have=sha256_file(&root.join(rel))?;
       if have!=want{return Err(format!("中文组件 {rel} 校验失败，未安装。"));}
    }
    Ok(())
}

fn is_old(name: &str) -> bool {
    let n = name.to_ascii_lowercase();
    n.ends_with(".old") || n.contains(".old-") || n.contains(".cn-update-old")
}

/// Windows ERROR_SHARING_VIOLATION (32): another process (or our own hold) has the file open.
fn file_in_use(err: &std::io::Error) -> bool {
    err.raw_os_error() == Some(32)
}

const MOVE_ASIDE_TRIES: u32 = 25;
const MOVE_ASIDE_WAIT: Duration = Duration::from_millis(100);

fn move_aside_hint(path: &Path) -> Option<&'static str> {
    let name = path.file_name()?.to_string_lossy();
    let n = name.as_ref();
    if n.eq_ignore_ascii_case("ViceHook.dll") || n.eq_ignore_ascii_case("vimp.asi") || n.eq_ignore_ascii_case("xinput1_4.dll") {
        Some("Close GTA VI if it is open, then try the update again.")
    } else if n.eq_ignore_ascii_case("vimp.exe") {
        Some("Only one VI:MP window should run during an update.")
    } else {
        None
    }
}

fn move_aside(dst: &Path) -> Result<Option<PathBuf>, String> {
    if !dst.exists() {
        return Ok(None);
    }
    let old = old_name(dst);
    let mut last = None;
    for attempt in 0..MOVE_ASIDE_TRIES {
        match std::fs::rename(dst, &old) {
            Ok(()) => return Ok(Some(old)),
            Err(e) if file_in_use(&e) && attempt + 1 < MOVE_ASIDE_TRIES => {
                last = Some(e);
                std::thread::sleep(MOVE_ASIDE_WAIT);
            }
            Err(e) => return Err(move_aside_err(dst, &e)),
        }
    }
    Err(move_aside_err(dst, last.as_ref().expect("last error after retries")))
}

fn move_aside_err(dst: &Path, err: &std::io::Error) -> String {
    let mut msg = format!("cannot move {} aside: {err}", dst.display());
    if file_in_use(err) {
        if let Some(hint) = move_aside_hint(dst) {
            msg.push_str(" ");
            msg.push_str(hint);
        }
    }
    msg
}

/// Never delete an earlier backup to make a new one.
fn old_name(dst:&Path)->PathBuf {
    let base=dst.file_name().map(|n|n.to_string_lossy().into_owned()).unwrap_or_default();
    let first=dst.with_file_name(format!("{base}.cn-update-old"));
    if !first.exists(){return first;}
    (1..10000).map(|n|dst.with_file_name(format!("{base}.cn-update-old-{n}"))).find(|p|!p.exists())
      .unwrap_or_else(||dst.with_file_name(format!("{base}.cn-update-old-{}",std::process::id())))
}

#[derive(Debug, Default, PartialEq)]
pub struct Installed {
    pub replaced: Vec<String>,
    pub added: Vec<String>,
    /// The user's files that stayed as they are.
    pub kept: Vec<String>,
}

/// Puts the release's files (`from`) into `to`. All or nothing: if one cannot be written, the ones done
/// already go back as they were.
pub fn install(from:&Path,to:&Path)->Result<Installed,String>{
    install_checked(from,to,package_file)
}

// The separately verified upstream Chromium runtime may write only into nui-cef.
pub(crate) fn install_chromium(from:&Path,to:&Path)->Result<Installed,String>{
    install_checked(from,to,|r| r.starts_with("nui-cef") && r!=Path::new("nui-cef/chromium.txt"))
}

fn install_checked(from:&Path,to:&Path,allowed:fn(&Path)->bool)->Result<Installed,String>{
    let mut done=Installed::default();let mut work=Vec::new();
    for rel in files(from)?{
        let name=rel.display().to_string();
        if !allowed(&rel){done.kept.push(name);continue;}
        safe_path(from,&rel)?;safe_path(to,&rel)?;
        let dst=to.join(&rel);
        if dst.is_dir(){return Err(format!("目标组件不是普通文件：{name}；未更改原版本。"));}
        work.push((rel,name));
    }
    let mut undo:Vec<(PathBuf,Option<PathBuf>)>=Vec::new();
    for (idx,(rel,name)) in work.into_iter().enumerate(){
        let src=from.join(&rel);let dst=to.join(&rel);
        if dst.is_file() && sha256_file(&src).ok().zip(sha256_file(&dst).ok()).is_some_and(|(a,b)|a==b){continue;}
        let stage=dst.with_file_name(format!(".cn-update-{}-{idx}.tmp",std::process::id()));
        let step=(||->Result<Option<PathBuf>,String>{
            safe_path(to,&rel)?;
            if let Some(dir)=dst.parent(){std::fs::create_dir_all(dir).map_err(|e|format!("无法准备组件目录：{e}"))?;}
            let mut input=std::fs::File::open(&src).map_err(|e|e.to_string())?;
            let mut output=std::fs::OpenOptions::new().write(true).create_new(true).open(&stage).map_err(|e|e.to_string())?;
            let copied=std::io::copy(&mut input,&mut output).and_then(|_|output.sync_all());drop(output);
            if let Err(e)=copied{let _=std::fs::remove_file(&stage);return Err(e.to_string());}
            if sha256_file(&stage).ok().zip(sha256_file(&src).ok()).is_none_or(|(a,b)|a!=b){
                let _=std::fs::remove_file(&stage);return Err("组件复制校验失败".into());
            }
            let old=match move_aside(&dst){Ok(v)=>v,Err(e)=>{let _=std::fs::remove_file(&stage);return Err(e);}};
            if let Err(e)=std::fs::rename(&stage,&dst){
                let _=std::fs::remove_file(&stage);
                if let Some(ref o)=old{std::fs::rename(o,&dst).map_err(|r|format!("安装失败且原文件需恢复：{} ({r})",o.display()))?;}
                return Err(e.to_string());
            }
            Ok(old)
        })();
        match step{
            Ok(old)=>{if old.is_some(){done.replaced.push(name);}else{done.added.push(name);}undo.push((dst,old));}
            Err(e)=>{
                let mut failed=Vec::new();
                for (d,o) in undo.into_iter().rev(){
                    if let Err(r)=std::fs::remove_file(&d){failed.push(format!("{}: {r}",d.display()));continue;}
                    if let Some(o)=o{if let Err(r)=std::fs::rename(&o,&d){failed.push(format!("{}: {r}",o.display()));}}
                }
                return if failed.is_empty(){Err(format!("{e}。此前已替换组件已回滚。"))}
                    else{Err(format!("{e}。回滚存在错误，保留原备份：{}",failed.join("; ")))};
            }
        }
    }
    // The verified release manifest is installed transactionally like every component.
    // Do not regenerate/truncate the previous manifest during a failed copy.
    Ok(done)
}

/// Clean only this updater's own known client-component backups, never arbitrary .old,
/// games, Mods or saves. Old installers' ambiguous legacy backups are left intact.
pub fn clean_old(dir:&Path){
    let mut dirs=vec![dir.to_path_buf()];
    for sub in ["loader","licenses","cs","dotnet","v8"]{
        let p=dir.join(sub);
        if std::fs::symlink_metadata(&p).is_ok_and(|m|m.is_dir()&&!reparse(&m)){dirs.push(p);}
    }
    for d in dirs{
        let Ok(rd)=std::fs::read_dir(&d)else{continue;};
        for e in rd.flatten(){
            let n=e.file_name().to_string_lossy().to_string();
            let Some((base,suffix))=n.split_once(".cn-update-old")else{continue;};
            if !suffix.is_empty() && !suffix.strip_prefix('-').is_some_and(|n|!n.is_empty()&&n.bytes().all(|b|b.is_ascii_digit())){continue;}
            let rel=d.strip_prefix(dir).unwrap_or(Path::new("")).join(base);
            if package_file(&rel)&&e.file_type().is_ok_and(|t|t.is_file())&&std::fs::symlink_metadata(e.path()).is_ok_and(|m|!reparse(&m)){
                let _=std::fs::remove_file(e.path());
            }
        }
    }
}

pub fn clean_downloads() { /* per-operation owned directory cleanup only */ }

/// The whole update: download, check, unzip, install into `to`. `progress` gets a line for each step and
/// (done, total) bytes while downloading.
pub fn update(rel: &Release, to: &Path, mut step: impl FnMut(&str), progress: impl FnMut(u64, u64)) -> Result<Installed, String> {
    step(&format!("Downloading {} ({:.1} MB)...", rel.asset, rel.size as f64 / 1e6));
    let zip = download(rel, to, progress)?;
    step("Checked (SHA-256). Unzipping...");
    let done=(||{let root=extract(&zip)?;validate_payload(&root)?;step("Installing...");install(&root,to)})();
    if let Some(dir)=zip.parent(){let _=std::fs::remove_dir_all(dir);}
    done
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn versions() {
        assert!(newer("v0.4.0-beta.3.cn.1", "0.4.0-beta.3"));
        assert!(newer("v0.4.0-beta.4", "0.4.0-beta.3.cn.1"));
        assert!(newer("v0.2.2", "0.2.1"));
        assert!(newer("v0.10.0", "0.9.9"));
        assert!(newer("1.0", "0.99.99"));
        assert!(!newer("v0.2.1", "0.2.1"));
        assert!(!newer("v0.2.1", "0.2.1.0"));
        assert!(!newer("v0.2.0", "0.2.1"));
        assert!(!newer("v0.2.1-beta", "0.2.1"));
        assert!(newer("v0.2.3-beta.1", "0.2.2"));
        assert!(newer("v0.2.3-beta.2", "0.2.3-beta.1"));
        assert!(newer("v0.2.3-beta.10", "0.2.3-beta.9"));
        assert!(newer("v0.2.3-rc.1", "0.2.3-beta.5"));
        assert!(newer("v0.2.3", "0.2.3-beta.5"));
        assert!(!newer("v0.2.3-beta.5", "0.2.3"));
        assert!(newer("v0.2.3-beta.1.1", "0.2.3-beta.1"));
        assert!(!newer("v0.2.3+build7", "0.2.3"));
        assert_eq!(channel(None), "stable");
        assert_eq!(channel(Some(" Beta ".into())), "beta");
        assert_eq!(channel(Some("staging".into())), "beta");
        assert_eq!(mode(None), "auto");
        assert_eq!(mode(Some(" Off ".into())), "off");
        assert_eq!(mode(Some("0".into())), "off");
        assert_eq!(mode(Some("notify".into())), "notify");
    }

    #[test]
    fn json() {
        let j = Json::parse(r#" {"a":[1,-2.5e1,true,null],"s":"x\"y\\z\n\u00e1\ud83d\ude00","o":{}} "#).unwrap();
        assert_eq!(j.get("a"), Some(&Json::Arr(vec![Json::Num(1.0), Json::Num(-25.0), Json::Bool(true), Json::Null])));
        assert_eq!(j.str("s"), Some("x\"y\\z\ná😀"));
        assert_eq!(j.get("o"), Some(&Json::Obj(vec![])));
        assert!(Json::parse("{\"a\":1,}").is_none());
        assert!(Json::parse("[1] 2").is_none());
        assert!(Json::parse(&"[".repeat(500)).is_none());
    }

    fn cn_api(version:&str,pre:bool,digest:Option<&str>)->String{
        let raw=format!("cn-{version}");let name=expected_asset(version);
        let digest=digest.map(|v|format!(r#","digest":"sha256:{v}""#)).unwrap_or_default();
        format!(r#"{{"tag_name":"{raw}","prerelease":{pre},"draft":false,"body":"","assets":[{{"name":"{name}","size":100,"browser_download_url":"{}"{digest}}}]}}"#,asset_url(&raw,&name))
    }
    #[test]
    fn release_from_github(){
        let h="a".repeat(64);let api=cn_api("0.3.9",false,Some(&h));
        let r=release_from(&api,"stable").unwrap().unwrap();
        assert_eq!(r.tag,"v0.3.9");assert_eq!(r.asset,"VI-MP-CN-v0.3.9-windows-x64.zip");
        assert_eq!(r.sha256.as_deref(),Some(h.as_str()));assert!(origin(&r).is_ok());
        assert_eq!(r.page,"https://github.com/shisan98/VI-MP-CN/releases/tag/cn-0.3.9");
        assert!(release_from(&cn_api("0.3.8",false,Some(&h)),"stable").unwrap().is_none());
        assert!(release_from(&api.replace("cn-0.3.9","v0.3.9"),"stable").unwrap().is_none());
        assert!(release_from(&api.replace("VI-MP-CN-v0.3.9-windows-x64.zip","Source code.zip"),"stable").is_err());
        assert!(release_from(&api.replace("shisan98/VI-MP-CN","VI-MP/VI-MP"),"stable").is_err());
        assert!(release_from(&cn_api("0.3.9",false,None),"stable").is_err());
        assert!(release_from(r#"{"message":"Not Found"}"#,"stable").unwrap_err().contains("Not Found"));
    }

    #[test]
    fn channels_pick_their_release(){
        let h="a".repeat(64);let rel=|v,pre|cn_api(v,pre,Some(&h));
        let list=format!("[{},{},{},{},{}]",rel("0.4.1-beta.1",true),rel("0.4.1-beta.2",false),rel("0.4.0",false),
           rel("0.5.0",true).replace("\"draft\":false","\"draft\":true"),rel("0.3.8",false));
        assert_eq!(release_from(&list,"beta").unwrap().unwrap().tag,"v0.4.1-beta.2");
        assert_eq!(release_from(&list,"stable").unwrap().unwrap().tag,"v0.4.0");
        assert!(release_from(&rel("0.4.1-beta.2",false),"stable").unwrap().is_none());
        assert_eq!(release_from(&format!("[{},{}]",rel("0.4.1",false),rel("0.4.1-beta.2",true)),"beta").unwrap().unwrap().tag,"v0.4.1");
        assert!(release_from("[]","beta").unwrap().is_none());
    }

    #[test]
    fn old_chinese_catalog_is_successful_empty_not_an_api_error(){
        let old=cn_api("0.3.8",false,Some(&"a".repeat(64)));
        let older=cn_api("0.3.0",false,Some(&"b".repeat(64)));
        let historical=format!("[{old},{older}]");
        assert!(releases_from(&historical).unwrap().is_empty());
        assert!(release_from(&historical,"stable").unwrap().is_none());
        assert!(release_from(&historical,"beta").unwrap().is_none());
        assert!(release_from(r#"{"message":"API rate limit exceeded"}"#,"stable").is_err());
        assert!(releases_from("null").is_err());
        let unsafe_new=cn_api("0.4.0",false,None);
        assert!(releases_from(&format!("[{old},{unsafe_new}]")).is_err());
        assert!(release_from(&format!("[{old},{unsafe_new}]"),"stable").is_err());
    }

    #[test]
    fn wants() {
        assert_eq!(want("stable"), Ok(Want::Latest("stable")));
        assert_eq!(want(" Staging "), Ok(Want::Latest("beta")));
        assert_eq!(want("beta"), Ok(Want::Latest("beta")));
        assert_eq!(want("v0.2.7"), Ok(Want::Exact("0.2.7".into())));
        assert_eq!(want("0.2.8-beta.3"), Ok(Want::Exact("0.2.8-beta.3".into())));
        assert!(want("").is_err());
        assert!(want("nightly").is_err());
        assert!(want("0.2.7; del x").is_err());
    }

    #[test]
    fn picks_go_back_too(){
        let h="a".repeat(64);let rel=|v,p|cn_api(v,p,Some(&h));
        let list=format!("[{},{},{},{},{}]",rel("0.4.2-beta.2",true),rel("0.4.2-beta.10",true),rel("0.4.1",false),rel("0.3.9",false),rel("0.3.8",false));
        let l=releases_from(&list).unwrap();
        assert_eq!(l.iter().map(|r|r.tag.as_str()).collect::<Vec<_>>(),["v0.4.2-beta.10","v0.4.2-beta.2","v0.4.1","v0.3.9"]);
        assert_eq!(pick(&l,&Want::Latest("stable")).unwrap().tag,"v0.4.1");
        assert_eq!(pick(&l,&Want::Latest("beta")).unwrap().tag,"v0.4.2-beta.10");
        assert_eq!(pick(&l,&want("cn-0.3.9").unwrap()).unwrap().tag,"v0.3.9");
        assert_eq!(pick_for(&l,"0.4.1"),Want::Latest("stable"));
        assert_eq!(pick_for(&l,"v0.4.2-beta.2"),Want::Exact("0.4.2-beta.2".into()));
        assert!(pick(&l,&want("0.3.8").unwrap()).is_err());
    }

    fn tmp(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("vimp-update-test-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        d
    }

    fn put(dir: &Path, rel: &str, text: &str) {
        let p = dir.join(rel);
        std::fs::create_dir_all(p.parent().unwrap()).unwrap();
        std::fs::write(p, text).unwrap();
    }

    fn read(dir: &Path, rel: &str) -> String {
        std::fs::read_to_string(dir.join(rel)).unwrap_or_else(|_| "<none>".into())
    }

    #[test]
    fn install_keeps_the_users_files(){
        let (from,to)=(tmp("from"),tmp("to"));
        for (f,t) in [("vimp.exe","new exe"),("vimp.asi","new asi"),("ViceHook.dll","same"),("licenses/LICENSE-new.txt","lic"),
            ("config.ini","release config"),("vimp.ini","release vimp"),("server.cfg","release cfg"),("server/resources/hello.lua","evil"),
            ("mods/private.asi","release mod"),("vodka-cache/cache.bin","release cache"),("saves/slot","release save"),("dotnet/config.ini","release inner"),("dotnet/mods/a","evil")]{
            put(&from,f,t);
        }
        for (f,t) in [("vimp.exe","old exe"),("vimp.asi","old asi"),("ViceHook.dll","same"),
            ("config.ini","mine"),("vimp.ini","my vimp"),("server.cfg","my cfg"),("server/resources/hello.lua","my hello"),
            ("mods/private.asi","my mod"),("mods/private.asi.old","my backup"),("vodka-cache/cache.bin","my cache"),("saves/slot","my save"),("dotnet/config.ini","my inner")]{
            put(&to,f,t);
        }
        let done=install(&from,&to).unwrap();
        assert_eq!(read(&to,"vimp.exe"),"new exe");assert_eq!(read(&to,"vimp.exe.cn-update-old"),"old exe");
        assert_eq!(read(&to,"vimp.asi"),"new asi");assert_eq!(read(&to,"licenses/LICENSE-new.txt"),"lic");
        for (f,t) in [("config.ini","mine"),("vimp.ini","my vimp"),("server.cfg","my cfg"),("server/resources/hello.lua","my hello"),
            ("mods/private.asi","my mod"),("vodka-cache/cache.bin","my cache"),("saves/slot","my save"),("dotnet/config.ini","my inner"),("dotnet/mods/a","<none>")]{
            assert_eq!(read(&to,f),t);
        }
        assert_eq!(done.replaced.len(),2);put(&from,"vimp.exe","newer exe");install(&from,&to).unwrap();
        assert_eq!(read(&to,"vimp.exe.cn-update-old"),"old exe");assert_eq!(read(&to,"vimp.exe.cn-update-old-1"),"new exe");
        clean_old(&to);
        assert_eq!(read(&to,"vimp.exe.cn-update-old"),"<none>");assert_eq!(read(&to,"mods/private.asi.old"),"my backup");
        assert_eq!(read(&to,"vimp.exe"),"newer exe");
        let _=std::fs::remove_dir_all(from);let _=std::fs::remove_dir_all(to);
    }

    #[test]
    fn install_undoes_on_failure(){
        let (from,to)=(tmp("from2"),tmp("to2"));
        put(&from,"licenses/LICENSE-test.txt","new a");put(&from,"vimp.exe","new exe");put(&to,"licenses/LICENSE-test.txt","old a");put(&to,"vimp.exe","old exe");
        let blocked=format!(".cn-update-{}-1.tmp",std::process::id());put(&to,&blocked,"unrelated existing temp");
        assert!(install(&from,&to).is_err());assert_eq!(read(&to,"licenses/LICENSE-test.txt"),"old a");
        assert_eq!(read(&to,"vimp.exe"),"old exe");assert_eq!(read(&to,&blocked),"unrelated existing temp");
        let _=std::fs::remove_dir_all(from);let _=std::fs::remove_dir_all(to);
    }

    #[test]
    fn validates_new_contract_before_any_install(){
        let from=tmp("contract");put(&from,"vimp.exe","old upstream");assert!(validate_payload(&from).is_err());
        put(&from,"vimp.exe",&format!("{CN_UPDATE_CONTRACT} {API_ROOT}"));
        let mut manifest=String::new();
        for rel in &["vimp.asi","ViceHook.dll","loader/xinput1_4.dll","vimp_stream.dll"] {put(&from,rel,rel);manifest.push_str(&format!("{}\t{rel}\n",sha256_file(&from.join(rel)).unwrap()));}
        put(&from,"client.sha256",&manifest);assert!(validate_payload(&from).is_ok());
        put(&from,"vimp.asi","wrong");assert!(validate_payload(&from).is_err());
        assert!(zip_entries("CN/vimp.exe\nCN/loader/xinput1_4.dll\n"));
        for bad in ["../mods/a","CN/../a","C:/a","CN/a:stream","CN/CON.txt","CN/filename. ","CN/a\ncn/A","/absolute"]{assert!(!zip_entries(bad),"{bad}");}
        let _=std::fs::remove_dir_all(from);
    }

    #[test]
    fn finds_the_release_folder() {
        let d = tmp("root");
        put(&d, "VI-MP-v0.2.2-windows-x64/vimp.exe", "x");
        assert_eq!(release_root(&d).unwrap(), d.join("VI-MP-v0.2.2-windows-x64"));
        put(&d, "vimp.exe", "x");
        assert_eq!(release_root(&d).unwrap(), d);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn sha256_known_answers() {
        let hex = |d: &[u8]| {
            let mut h = Sha256::default();
            h.update(d);
            h.hex()
        };
        // FIPS 180-4 / NIST examples.
        assert_eq!(hex(b""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        assert_eq!(hex(b"abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        assert_eq!(
            hex(b"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"
        );
        assert_eq!(hex(&vec![b'a'; 1_000_000]), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
        // Any split of the input gives the same digest (lengths around the 55/56/64-byte padding edges).
        for n in [55usize, 56, 63, 64, 65, 119, 120, 200] {
            let data: Vec<u8> = (0..n).map(|i| (i * 7 + 3) as u8).collect();
            let whole = hex(&data);
            for cut in [0, 1, n / 2, n.saturating_sub(1), n] {
                let mut h = Sha256::default();
                h.update(&data[..cut]);
                h.update(&data[cut..]);
                assert_eq!(h.hex(), whole, "n {n} cut {cut}");
            }
        }
        let d = tmp("sha");
        put(&d, "f.bin", "abc");
        assert_eq!(sha256_file(&d.join("f.bin")).unwrap(), hex(b"abc"));
        assert!(sha256_file(&d.join("missing")).is_err());
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn checksums_must_be_published_and_agree() {
        let a = "a".repeat(64);
        let b = "b".repeat(64);
        let zip = "VI-MP-v0.2.5-windows-x64.zip";
        let sums = format!("{a}  {zip}\n\nFiles in the zip (VI-MP-v0.2.5-windows-x64/):\n\n{b}  vimp.exe\n");
        assert_eq!(sum_for(&sums, zip).as_deref(), Some(a.as_str()));
        assert_eq!(sum_for(&sums, "vimp.exe").as_deref(), Some(b.as_str()));
        assert_eq!(sum_for(&format!("{}  {zip}", a.to_uppercase()), zip).as_deref(), Some(a.as_str()));
        assert_eq!(sum_for(&format!("{a} *{zip}"), zip).as_deref(), Some(a.as_str()), "binary-mode marker");
        assert_eq!(sum_for(&sums, "other.zip"), None);
        assert_eq!(sum_for("xyz  VI-MP.zip", "VI-MP.zip"), None, "not a SHA-256");
        // Both there and equal, or only one of them: that one.
        assert_eq!(expected_sha256(Some(&a.to_uppercase()), Some(&sums), zip).unwrap(), a);
        assert_eq!(expected_sha256(Some(&a), None, zip).unwrap(), a);
        assert_eq!(expected_sha256(None, Some(&sums), zip).unwrap(), a);
        // They disagree, the list leaves the zip out, or nothing is published: refused.
        assert!(expected_sha256(Some(&b), Some(&sums), zip).unwrap_err().contains("not installed"));
        assert!(expected_sha256(Some(&a), Some("nothing here"), zip).unwrap_err().contains("does not list"));
        assert!(expected_sha256(None, None, zip).unwrap_err().contains("publishes no SHA-256"));
        assert!(verify(&a, &a.to_uppercase(), zip).is_ok());
        assert!(verify(&a, &b, zip).unwrap_err().contains("not installed"));
    }

    #[test]
    fn downloads_only_from_owner_release_and_exact_checksum(){
        let hash="a".repeat(64);let api=cn_api("0.4.0",false,Some(&hash));let mut r=release_from(&api,"stable").unwrap().unwrap();
        assert_eq!(REPO,"shisan98/VI-MP-CN");
        assert!(origin(&r).is_ok());
        for bad in ["https://updates.vimp.app/download/file.zip","https://github.com/VI-MP/VI-MP/releases/download/cn-0.4.0/VI-MP-CN-v0.4.0-windows-x64.zip",
           "file:///C:/a.zip","https://github.com.evil.example/foo","https://github.com/shisan98/VI-MP-CN/releases/download/cn-0.3.9/VI-MP-CN-v0.4.0-windows-x64.zip"]{
           let bad=Release{url:bad.into(),..r.clone()};assert!(origin(&bad).is_err());
        }
        r.sums_url=Some(format!("{RELEASE_ROOT}/download/cn-0.4.0/{SUMS}"));assert!(origin(&r).is_ok());
        r.sums_url=Some("https://evil.example/SHA256SUMS.txt".into());assert!(origin(&r).is_err());
        assert!(github_asset_final("https://release-assets.githubusercontent.com/assets/file?token=x"));
        assert!(!github_asset_final("https://release-assets.githubusercontent.com.evil.example/file"));
        let note=format!("Download {}\nSHA-256 {}",r.asset,hash);
        assert_eq!(body_digest(&note,&r.asset).unwrap().as_deref(),Some(hash.as_str()));
        let other="b".repeat(64);
        assert!(body_digest(&format!("{note}\nSHA256 {other}"),&r.asset).is_err());
        // GitHub's digest and the named body hash cannot disagree.
        let conflict=api.replace("\"body\":\"\"",&format!("\"body\":\"Download {}\\nSHA-256 {other}\"",r.asset));
        assert!(release_from(&conflict,"stable").is_err());
        let no_digest=cn_api("0.4.0",false,None);
        let body=no_digest.replace("\"body\":\"\"",&format!("\"body\":\"Download {}\\nSHA-256 {hash}\"",r.asset));
        assert_eq!(release_from(&body,"stable").unwrap().unwrap().sha256.as_deref(),Some(hash.as_str()));
        assert!(sum_for(&format!("{hash} {}\n{other} {}",r.asset,r.asset),&r.asset).is_none());
    }

    #[test]
    fn dev_builds_are_left_alone() {
        let d = tmp("dev");
        put(&d, "Cargo.toml", "[workspace]");
        std::fs::create_dir_all(d.join("target").join("release")).unwrap();
        assert!(dev_build(&d.join("target").join("release")));
        assert!(!dev_build(&d));
        let _ = std::fs::remove_dir_all(&d);
    }
}

#[cfg(test)]
#[test]
#[ignore = "requires a disposable copy of a reviewed client and release ZIP"]
fn cn_cross_version_install() {
    let dir = PathBuf::from(std::env::var_os("CN_TEST_STAGE").unwrap());
    let to = dir.join("old");
    let zip = dir.join("candidate.zip");
    let body = std::fs::read_to_string(dir.join("catalog.json")).unwrap();
    let rel = release_from(&body,"beta").unwrap().unwrap();
    assert!(release_from(&body,"stable").unwrap().is_none());
    assert!(newer(&rel.tag, "0.3.9"));
    origin(&rel).unwrap();
    let sums = std::fs::read_to_string(dir.join("SHA256SUMS.txt")).unwrap();
    assert_eq!(sha256_file(&zip).unwrap(), expected_sha256(rel.sha256.as_deref(),Some(&sums),&rel.asset).unwrap());
    let from=extract(&zip).unwrap();
    validate_payload(&from).unwrap();
    let config=std::fs::read(to.join("config.ini")).unwrap();
    let done=install(&from,&to).unwrap();
    assert_eq!(std::fs::read(to.join("config.ini")).unwrap(),config);
    for f in files(&from).unwrap() {
        if f==Path::new("config.ini") {continue;}
        assert_eq!(sha256_file(&from.join(&f)).unwrap(),sha256_file(&to.join(&f)).unwrap(),"missing or stale file {}",f.display());
    }
    validate_payload(&to).unwrap();
    println!("UPGRADE PASS {:?} preserved {:?}, added {}, replaced {}",rel.tag,done.kept,done.added.len(),done.replaced.len());
    std::fs::remove_file(from.join("vimp.dll")).unwrap();
    assert!(validate_payload(&from).is_err());
}
