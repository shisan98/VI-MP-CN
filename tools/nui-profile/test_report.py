import gzip
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

import report


def task(ts, dur, name="RunTask", tid=2):
    return {"ph": "X", "name": name, "pid": 1, "tid": tid, "ts": ts, "dur": dur}


class TraceReport(unittest.TestCase):
    def test_nested_and_adjacent_scheduler_tasks(self):
        trace = [
            {"ph": "M", "name": "thread_name", "pid": 1, "tid": 2, "args": {"name": "CrRendererMain"}},
            task(0, 60_000), task(1, 59_000, "ThreadControllerImpl::RunTask"),
            task(60_000, 50_000), task(110_000, 49_000),
            task(0, 200_000, tid=3),
        ]
        [renderer] = report.summarize(trace)["renderer_main_threads"]
        self.assertEqual(renderer["scheduler_slices"], 3)
        self.assertEqual(renderer["scheduler_slice_ms"], 159)
        self.assertEqual(renderer["long_slices_over_50ms"], 1)
        self.assertEqual(renderer["longest_slice_ms"], 60)

    def test_invalid_records_and_no_private_args_or_labels(self):
        result = report.summarize({"traceEvents": [
            task(0, -1), task(0, float("nan")), task(0, 42, ["test"]), [],
            {"ph": "I", "name": "ResourceSendRequest", "args": {"url": "private-url"}},
            task(0, 20, "private-label"), task(0, 25, "Paint"),
        ]})
        self.assertEqual(result["invalid_records_ignored"], 3)
        self.assertEqual(result["resource_request_markers"], 1)
        self.assertEqual(result["known_complete_events"]["Paint"]["inclusive_ms"], .025)
        self.assertNotIn("private-", json.dumps(result))

    def test_plain_and_gzipped_cli(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            raw = b'{"traceEvents":[]}'
            plain = root / "trace.json"
            zipped = root / "trace.json.gz"
            plain.write_bytes(raw)
            zipped.write_bytes(gzip.compress(raw))
            for path in [plain, zipped]:
                output = subprocess.check_output([sys.executable, report.__file__, str(path)], text=True)
                self.assertEqual(json.loads(output)["event_count"], 0)

    def test_reject_nontrace(self):
        with self.assertRaises(ValueError):
            report.summarize({"metadata": {}})


if __name__ == "__main__":
    unittest.main()
