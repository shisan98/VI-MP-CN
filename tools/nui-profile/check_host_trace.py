#!/usr/bin/env python3
"""Validate the bounded native VI:MP NUI trace, not a Chromium CPU profile."""

import argparse
import json
from pathlib import Path

MAX_EVENTS = 1_024
MAX_BYTES = 256 * 1024
MAX_MICROSECONDS = 60_000_000
INSTANT = {"root ready", "surface ready", "surface fallback", "paint received"}
COUNTER = {
    "input batch": "events",
    "outbound queue": "messages",
    "published frames": "frames",
    "events omitted": "events",
}
COMPLETE = {"callback round trip"}
EVENT_NAMES = sorted(INSTANT | set(COUNTER) | COMPLETE)
COMMON = {"name", "cat", "ph", "pid", "tid", "ts"}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def integer(value, maximum):
    return type(value) is int and 0 <= value <= maximum


def unique_fields(pairs):
    obj = {}
    for key, value in pairs:
        require(key not in obj, "duplicate JSON key")
        obj[key] = value
    return obj


def check_trace(path, backend, required=()):
    with path.open("rb") as handle:
        raw = handle.read(MAX_BYTES + 1)
    require(len(raw) <= MAX_BYTES, "native trace exceeds byte budget")
    transcript = json.loads(raw, object_pairs_hook=unique_fields)
    require(
        isinstance(transcript, dict) and set(transcript) == {"traceEvents", "displayTimeUnit"}
        and transcript["displayTimeUnit"] == "ms",
        "unexpected native trace top-level schema",
    )
    events = transcript["traceEvents"]
    require(isinstance(events, list) and 2 <= len(events) <= MAX_EVENTS + 2, "invalid event count")
    require(events[0] == {
        "name": "process_name", "ph": "M", "pid": 1, "tid": 1,
        "args": {"name": f"VI:MP NUI host ({backend})"},
    }, "unexpected backend or process metadata")
    counts = {}
    published_frames = 0
    for index, event in enumerate(events[1:], start=1):
        require(isinstance(event, dict), "invalid event object")
        name = event.get("name")
        require(isinstance(name, str) and name in EVENT_NAMES, "unexpected native event")
        require(event.get("cat") == "vimp.nui.host" and event.get("pid") == 1
                and event.get("tid") == 1 and integer(event.get("ts"), MAX_MICROSECONDS),
                "unexpected native event source or clock")
        if name in INSTANT:
            require(set(event) == COMMON | {"s"} and event["ph"] == "i" and event["s"] == "t",
                    "invalid instant event")
        elif name in COUNTER:
            require(set(event) == COMMON | {"args"} and event["ph"] == "C"
                    and isinstance(event["args"], dict) and set(event["args"]) == {COUNTER[name]},
                    "invalid counter event")
            value = event["args"][COUNTER[name]]
            ceiling = (1 << (64 if name == "events omitted" else 32)) - 1
            require(integer(value, ceiling), "invalid counter")
            if name == "published frames":
                require(value > 0, "published frame batch must be positive")
                published_frames += value
        else:
            require(set(event) == COMMON | {"dur"} and event["ph"] == "X"
                    and integer(event["dur"], MAX_MICROSECONDS - event["ts"]), "invalid duration event")
        require((index == len(events) - 1) == (name == "events omitted"), "missing or misplaced footer")
        counts[name] = counts.get(name, 0) + 1
    for name in required:
        require(name in counts, f"required event not observed: {name}")
    return {
        "backend": backend,
        "source": "native NUI host (not renderer CPU, renderer memory or whole game)",
        "events": counts,
        "omitted": events[-1]["args"]["events"],
        "trace_duration_us": events[-1]["ts"],
        "published_frames": {
            "batches": counts.get("published frames", 0),
            "observed_total": published_frames if "published frames" in counts else None,
            "scope": "published NUI surface frames in recorded batches, not measured/displayed FPS",
        },
        "bytes": len(raw),
    }


def compare_traces(first, second):
    a = first["published_frames"]["observed_total"]
    b = second["published_frames"]["observed_total"]
    # Batches are event-driven, and an omitted sample may itself contain any number
    # of frames. Don't infer FPS, frame pacing, or even a count delta if unobserved.
    delta = None
    if a is not None and b is not None and not (first["omitted"] or second["omitted"]):
        delta = b - a
    return {
        "baseline": first,
        "comparison": second,
        "comparison_minus_baseline_observed_published_frames": delta,
        "interpretation": "Observed host publication counts only. Check workload and duration before comparing; never game FPS.",
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--backend", choices=("CEF", "WebView2"), required=True)
    parser.add_argument("--require", choices=EVENT_NAMES, action="append", default=[])
    parser.add_argument("--compare", type=Path, help="optional second host trace to report alongside baseline")
    parser.add_argument("--compare-backend", choices=("CEF", "WebView2"), help="defaults to baseline backend")
    args = parser.parse_args()
    if args.compare_backend and not args.compare:
        parser.error("--compare-backend requires --compare")
    try:
        first = check_trace(args.trace, args.backend, args.require)
        result = compare_traces(first, check_trace(args.compare, args.compare_backend or args.backend, args.require)) if args.compare else first
        print(json.dumps(result, indent=2))
    except (OSError, ValueError) as exc:
        parser.exit(1, f"native trace check failed: {exc}\n")


if __name__ == "__main__":
    main()
