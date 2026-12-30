//! Bounded, local native NUI telemetry in Chromium trace-event format.
//!
//! This measures the host bridge, not whole-game CPU or renderer JavaScript. Keep
//! browser-native recordings (DevTools/CefBeginTracing) separate. Only trusted
//! host code starts a recorder; nothing here accepts strings from a resource.

use std::fmt::Write;
use std::fs::OpenOptions;
use std::io::{self, Write as IoWrite};
use std::path::Path;
use std::time::{Duration, Instant};

const MAX_EVENTS: usize = 1_024;
const MAX_TRACE_BYTES: usize = 256 * 1024;
const FOOTER_RESERVE: usize = 256;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Backend {
    Cef,
    WebView2,
}

impl Backend {
    fn name(self) -> &'static str {
        match self {
            Self::Cef => "CEF",
            Self::WebView2 => "WebView2",
        }
    }
}

/// Strict allowlist for labels recorded in reports. No URLs, key values, page
/// identifiers, request bodies, machine names, asset paths or user data.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Event {
    RootReady,
    SurfaceReady,
    SurfaceFallback,
    Paint,
    PublishedFrames { count: u32 },
    InputBatch { events: u32 },
    OutboundQueue { messages: u32 },
    CallbackRoundTrip { duration: Duration },
}

pub struct TraceRecorder {
    started: Instant,
    limit: Duration,
    data: String,
    count: usize,
    dropped: u64,
    last_us: u64,
}

fn micros(duration: Duration) -> u64 {
    duration.as_micros().min(u64::MAX as u128) as u64
}

impl TraceRecorder {
    /// Maximum duration applies even if the consumer hasn't called finish yet.
    /// Give each backend a separate trace so metrics are not silently conflated.
    pub fn start(backend: Backend, limit: Duration) -> Self {
        let mut data = String::from(r#"{"traceEvents":["#);
        let _ = write!(
            data,
            r#"{{"name":"process_name","ph":"M","pid":1,"tid":1,"args":{{"name":"VI:MP NUI host ({})"}}}}"#,
            backend.name()
        );
        Self {
            started: Instant::now(),
            limit: limit.min(Duration::from_secs(60)),
            data,
            count: 0,
            dropped: 0,
            last_us: 0,
        }
    }

    pub fn elapsed(&self) -> Duration {
        self.started.elapsed()
    }

    pub fn expired(&self) -> bool {
        self.elapsed() >= self.limit
    }

    /// Call from the trusted UI thread. Never waits on network, disk or a child.
    pub fn record(&mut self, event: Event) -> bool {
        self.record_at(self.elapsed(), event)
    }

    fn record_at(&mut self, elapsed: Duration, event: Event) -> bool {
        if elapsed >= self.limit || self.count >= MAX_EVENTS {
            self.dropped = self.dropped.saturating_add(1);
            return false;
        }
        let ts = micros(elapsed).max(self.last_us);
        let (name, kind, amount) = match event {
            Event::RootReady => ("root ready", "i", None),
            Event::SurfaceReady => ("surface ready", "i", None),
            Event::SurfaceFallback => ("surface fallback", "i", None),
            Event::Paint => ("paint received", "i", None),
            Event::PublishedFrames { count } => ("published frames", "C", Some(("frames", u64::from(count)))),
            Event::InputBatch { events } => ("input batch", "C", Some(("events", u64::from(events)))),
            Event::OutboundQueue { messages } => ("outbound queue", "C", Some(("messages", u64::from(messages)))),
            Event::CallbackRoundTrip { duration } => {
                ("callback round trip", "X", Some(("duration", micros(duration).min(ts))))
            }
        };
        let before = self.data.len();
        // For complete-duration events, ts denotes the start of the interval.
        let start_ts = if kind == "X" { ts - amount.unwrap_or(("", 0)).1 } else { ts };
        let _ = write!(
            self.data,
            r#",{{"name":"{name}","cat":"vimp.nui.host","ph":"{kind}","pid":1,"tid":1,"ts":{start_ts}"#
        );
        match (kind, amount) {
            ("i", _) => self.data.push_str(r#","s":"t""#),
            ("X", Some((_, dur))) => {
                let _ = write!(self.data, r#","dur":{dur}"#);
            }
            ("C", Some((label, value))) => {
                let _ = write!(self.data, r#","args":{{"{label}":{value}}}"#);
            }
            _ => {}
        }
        self.data.push('}');
        if self.data.len() + FOOTER_RESERVE > MAX_TRACE_BYTES {
            self.data.truncate(before);
            self.dropped = self.dropped.saturating_add(1);
            return false;
        }
        self.last_us = ts;
        self.count += 1;
        true
    }

    /// Return JSON suitable for Perfetto's Chrome JSON importer. Caller owns
    /// consent, destination, non-overwriting file creation and any sharing.
    pub fn finish(mut self) -> String {
        let ts = self.last_us.max(micros(self.elapsed().min(self.limit)));
        let _ = write!(
            self.data,
            r#",{{"name":"events omitted","cat":"vimp.nui.host","ph":"C","pid":1,"tid":1,"ts":{ts},"args":{{"events":{}}}}}],"displayTimeUnit":"ms"}}"#,
            self.dropped
        );
        self.data
    }

    /// Write to a fresh file in a trusted per-user directory chosen by the
    /// caller. Existing files and final-component symlinks are never followed.
    /// On Windows the destination inherits the caller's private directory ACL.
    pub fn finish_to_new_file(self, path: &Path) -> io::Result<()> {
        let json = self.finish();
        let mut options = OpenOptions::new();
        options.write(true).create_new(true);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            options.mode(0o600);
        }
        options.open(path)?.write_all(json.as_bytes())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn labels_backend_and_writes_chrome_events() {
        let mut t = TraceRecorder::start(Backend::Cef, Duration::from_secs(10));
        assert!(t.record_at(Duration::from_micros(6), Event::RootReady));
        assert!(t.record_at(Duration::from_micros(9), Event::InputBatch { events: 3 }));
        assert!(t.record_at(
            Duration::from_micros(20),
            Event::CallbackRoundTrip { duration: Duration::from_micros(8) },
        ));
        let json = t.finish();
        assert!(json.starts_with(r#"{"traceEvents":[{"name":"process_name""#));
        assert!(json.contains("NUI host (CEF)"));
        assert!(json.contains(r#""ts":6,"s":"t""#));
        assert!(json.contains(r#""ts":9,"args":{"events":3}"#));
        assert!(json.contains(r#""ts":12,"dur":8"#));
        assert!(json.ends_with(r#"],"displayTimeUnit":"ms"}"#));
    }

    #[test]
    fn long_sessions_bound_events_bytes_and_report_omissions() {
        let mut t = TraceRecorder::start(Backend::WebView2, Duration::from_secs(120));
        assert!(t.record_at(Duration::from_secs(1), Event::SurfaceReady));
        assert!(t.record_at(Duration::from_secs(2), Event::SurfaceFallback));
        assert!(t.record_at(Duration::from_secs(59), Event::OutboundQueue { messages: u32::MAX }));
        assert!(!t.record_at(Duration::from_secs(60), Event::Paint));
        for _ in 3..MAX_EVENTS {
            assert!(t.record_at(Duration::from_secs(59), Event::Paint));
        }
        assert!(!t.record_at(Duration::from_secs(59), Event::Paint));
        let json = t.finish();
        assert!(json.contains("NUI host (WebView2)"));
        assert!(json.contains(r#""args":{"events":2}"#));
        assert!(json.len() <= MAX_TRACE_BYTES);
    }

    #[test]
    fn clamps_pre_start_duration_and_out_of_order_times() {
        let mut t = TraceRecorder::start(Backend::Cef, Duration::from_secs(1));
        assert!(t.record_at(Duration::from_micros(5), Event::Paint));
        assert!(t.record_at(
            Duration::from_micros(3),
            Event::CallbackRoundTrip { duration: Duration::from_micros(10) },
        ));
        assert!(t.finish().contains(r#""ts":0,"dur":5"#));
    }

    #[test]
    fn creates_report_without_overwriting() {
        use std::fs;
        use std::time::{SystemTime, UNIX_EPOCH};

        let unique = SystemTime::now().duration_since(UNIX_EPOCH).unwrap().as_nanos();
        let path = std::env::temp_dir().join(format!("vimp-nui-trace-{}-{unique}.json", std::process::id()));
        let new_trace = || TraceRecorder::start(Backend::Cef, Duration::from_secs(1));
        new_trace().finish_to_new_file(&path).unwrap();
        assert_eq!(
            new_trace().finish_to_new_file(&path).unwrap_err().kind(),
            io::ErrorKind::AlreadyExists,
        );
        assert!(fs::read_to_string(&path).unwrap().contains("NUI host (CEF)"));
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            assert_eq!(fs::metadata(&path).unwrap().permissions().mode() & 0o077, 0);
        }
        fs::remove_file(path).unwrap();
    }

    #[test]
    fn zero_length_recording_stays_inactive() {
        let mut t = TraceRecorder::start(Backend::Cef, Duration::ZERO);
        assert!(t.expired());
        assert!(!t.record(Event::Paint));
        assert!(t.finish().contains(r#""args":{"events":1}"#));
    }
}
