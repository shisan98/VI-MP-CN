#!/usr/bin/env python3
"""Summarize local Chrome/Edge DevTools trace exports without printing URLs or arguments."""

import argparse
from collections import Counter, defaultdict
import gzip
import json
import math
import sys

MAX_BYTES = 128 * 1024 * 1024
# Chromium can emit both a top-level scheduler task and a nested alias for the same work.
TASKS = {"RunTask", "ThreadControllerImpl::RunTask", "TaskQueueManager::ProcessTaskFromWorkQueue"}
# Report known names only; User Timing and extension labels can contain private data.
EVENTS = TASKS | {
    "EvaluateScript", "FunctionCall", "TimerFire", "EventDispatch", "UpdateLayoutTree",
    "Layout", "PrePaint", "Paint", "RasterTask", "CompositeLayers", "Commit",
    "FireAnimationFrame", "MinorGC", "MajorGC", "ResourceSendRequest",
}
MAX_SAFE_US = 2 ** 53 - 1


def load_trace(path):
    with open(path, "rb") as raw:
        compressed = raw.read(2) == b"\x1f\x8b"
        raw.seek(0)
        if compressed:
            with gzip.GzipFile(fileobj=raw) as stream:
                data = stream.read(MAX_BYTES + 1)
        else:
            data = raw.read(MAX_BYTES + 1)
    if len(data) > MAX_BYTES:
        raise ValueError("trace exceeds 128 MiB uncompressed; record a shorter session")
    return json.loads(data)


def numeric(value):
    return type(value) in (int, float) and -MAX_SAFE_US <= value <= MAX_SAFE_US and math.isfinite(value)


def thread_key(event):
    pid, tid = event.get("pid"), event.get("tid")
    return (pid, tid) if type(pid) is int and type(tid) is int else None


def summarize(trace):
    events = trace.get("traceEvents") if isinstance(trace, dict) else trace
    if not isinstance(events, list):
        raise ValueError("not a DevTools trace: expected a traceEvents array")
    renderer_threads = set()
    tasks = defaultdict(list)
    event_counts = Counter()
    event_us = Counter()
    requests = 0
    ignored = 0
    for event in events:
        if not isinstance(event, dict):
            ignored += 1
            continue
        key, phase, name = thread_key(event), event.get("ph"), event.get("name")
        args = event.get("args")
        if (phase == "M" and name == "thread_name" and key and isinstance(args, dict)
                and args.get("name") in ("CrRendererMain", "RendererMain")):
            renderer_threads.add(key)
        if name == "ResourceSendRequest" and isinstance(phase, str) and phase in ("I", "i", "R"):
            requests += 1
        if phase != "X":
            continue
        start, duration = event.get("ts"), event.get("dur")
        if not numeric(start) or not numeric(duration) or duration < 0:
            ignored += 1
            continue
        if isinstance(name, str) and name in EVENTS:
            event_counts[name] += 1
            event_us[name] += duration
        if isinstance(name, str) and name in TASKS and key and duration > 0:
            tasks[key].append((start, start + duration))

    report = []
    for key in sorted(renderer_threads):
        # Chromium scheduler tasks can nest or duplicate; overlapping slices count once.
        # Adjacent tasks are separate tasks and must not create a spurious long task.
        merged = []
        for start, end in sorted(tasks[key]):
            if merged and start < merged[-1][1]:
                merged[-1] = (merged[-1][0], max(end, merged[-1][1]))
            else:
                merged.append((start, end))
        durations = [end - start for start, end in merged]
        report.append({
            "pid": key[0], "tid": key[1], "scheduler_slices": len(durations),
            "scheduler_slice_ms": round(sum(durations) / 1000, 3),
            "long_slices_over_50ms": sum(d > 50_000 for d in durations),
            "longest_slice_ms": round(max(durations, default=0) / 1000, 3),
        })
    return {
        "scope": "browser trace only; inclusive event times overlap; not CPU %, RAM, or GTA frame timing",
        "event_count": len(events), "invalid_records_ignored": ignored,
        "resource_request_markers": requests + event_counts["ResourceSendRequest"],
        "renderer_main_threads": report,
        "known_complete_events": {
            name: {"count": event_counts[name], "inclusive_ms": round(event_us[name] / 1000, 3)}
            for name in sorted(event_counts)
        },
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", help="local Performance panel .json or .json.gz export")
    args = parser.parse_args()
    try:
        report = summarize(load_trace(args.trace))
    except (ValueError, OSError, EOFError, RecursionError) as error:
        # Avoid dumping JSON fragments from malformed inputs.
        parser.exit(2, f"Could not read trace ({type(error).__name__}); use a valid local export under 128 MiB.\n")
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
