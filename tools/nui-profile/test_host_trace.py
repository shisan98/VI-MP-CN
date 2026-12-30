import json
from pathlib import Path
import tempfile
import unittest

from check_host_trace import MAX_BYTES, check_trace, compare_traces


def event(name, phase, **fields):
    return {"name": name, "ph": phase, "pid": 1, "tid": 1, "cat": "vimp.nui.host", "ts": 100, **fields}


def fixture():
    return {
        "displayTimeUnit": "ms",
        "traceEvents": [
            {"name": "process_name", "ph": "M", "pid": 1, "tid": 1, "args": {"name": "VI:MP NUI host (CEF)"}},
            event("root ready", "i", s="t"),
            event("input batch", "C", args={"events": 1}),
            event("callback round trip", "X", dur=15),
            event("events omitted", "C", args={"events": 4}),
        ],
    }


class TraceTest(unittest.TestCase):
    def check(self, obj, backend="CEF", required=()):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "native.json"
            path.write_bytes(obj if isinstance(obj, bytes) else json.dumps(obj).encode())
            return check_trace(path, backend, required)

    def test_accepts_supported_shapes(self):
        result = self.check(fixture(), required=("root ready", "input batch", "callback round trip"))
        self.assertEqual(result["omitted"], 4)
        self.assertEqual(result["events"]["root ready"], 1)

    def test_counter_is_sum_of_frame_batches_not_fps(self):
        trace = fixture()
        trace["traceEvents"][4:4] = [
            event("published frames", "C", args={"frames": 7}),
            event("published frames", "C", args={"frames": 2}),
        ]
        counters = self.check(trace, required=("published frames",))["published_frames"]
        self.assertEqual(counters["batches"], 2)
        self.assertEqual(counters["observed_total"], 9)
        self.assertIn("not measured/displayed FPS", counters["scope"])
        for invalid in (0, True, 2.5, (1 << 32)):
            trace["traceEvents"][4]["args"]["frames"] = invalid
            with self.subTest(value=invalid), self.assertRaisesRegex(ValueError, "counter|batch"):
                self.check(trace)

    def test_comparison_preserves_missing_and_omitted_samples(self):
        trace = fixture()
        absent = self.check(trace)
        self.assertIsNone(absent["published_frames"]["observed_total"])
        trace["traceEvents"].insert(-1, event("published frames", "C", args={"frames": 4}))
        partial = self.check(trace)
        self.assertIsNone(compare_traces(partial, partial)["comparison_minus_baseline_observed_published_frames"])

        trace["traceEvents"][-1]["args"]["events"] = 0
        first = self.check(trace)
        trace["traceEvents"][-2]["args"]["frames"] = 12
        second = self.check(trace)
        self.assertEqual(compare_traces(first, second)["comparison_minus_baseline_observed_published_frames"], 8)
        self.assertIsNone(compare_traces(absent, second)["comparison_minus_baseline_observed_published_frames"])

    def test_rejects_missing_evidence(self):
        with self.assertRaisesRegex(ValueError, "required event not observed"):
            self.check(fixture(), required=("paint received",))
        with self.assertRaisesRegex(ValueError, "unexpected backend"):
            self.check(fixture(), backend="WebView2")

    def test_rejects_extra_resource_data(self):
        trace = fixture()
        trace["traceEvents"][2]["args"]["url"] = "https://example.invalid"
        with self.assertRaisesRegex(ValueError, "invalid counter event"):
            self.check(trace)

    def test_rejects_footer_misplacement(self):
        trace = fixture()
        trace["traceEvents"].pop()
        with self.assertRaisesRegex(ValueError, "footer"):
            self.check(trace)

    def test_rejects_trace_byte_budget_and_duplicate_keys(self):
        with self.assertRaisesRegex(ValueError, "budget"):
            self.check(b"x" * (MAX_BYTES + 1))
        with self.assertRaisesRegex(ValueError, "duplicate"):
            self.check(b'{"traceEvents":[],"traceEvents":[]}')


if __name__ == "__main__":
    unittest.main()
