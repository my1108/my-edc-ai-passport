import http.client
import json
import shutil
import sys
import tempfile
import threading
import unittest
from http.server import HTTPServer
from pathlib import Path
from unittest.mock import call, patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

from usage_bridge import (
    AntigravityAdapter, CodexAdapter, antigravity_access_token, antigravity_legacy_quota,
    antigravity_summary_weekly, claude_provider, make_handler, post_antigravity,
)

FIXTURES = ROOT / "tests" / "fixtures" / "usage"


class UsageBridgeTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.sessions = self.root / "sessions"
        date_dir = self.sessions / "2026" / "11" / "28"
        date_dir.mkdir(parents=True)
        self.rollout = date_dir / "rollout-fixture.jsonl"
        self.codex = CodexAdapter(self.sessions)
        self.claude = self.root / "claude.json"

    def test_codex_latest_matching_event_and_changed_file(self):
        self.assertFalse(self.codex.read()["ok"])
        shutil.copyfile(FIXTURES / "codex-rollout.jsonl", self.rollout)
        reading = self.codex.read()
        self.assertEqual(reading["updated_at"], 1795864200)
        self.assertEqual(reading["five_hour"], {"used_percent": 16.5, "resets_at": 1795878000})
        self.assertEqual(reading["weekly"], {"used_percent": 18, "resets_at": 1796428800})

        with self.rollout.open("a", encoding="utf-8") as log:
            log.write("\n" + json.dumps({
                "timestamp": "2026-11-28T11:35:00Z",
                "type": "event_msg",
                "payload": {
                    "type": "token_count",
                    "rate_limits": {"secondary": {
                        "window_minutes": 300, "used_percent": 21, "resets_at": 1795878000,
                    }},
                },
            }) + "\n")
        reading = self.codex.read()
        self.assertEqual(reading["updated_at"], 1795865700)
        self.assertEqual(reading["five_hour"]["used_percent"], 21)
        self.assertIsNone(reading["weekly"])

    def test_claude_extracts_quota_and_observation_time(self):
        reading = claude_provider(FIXTURES / "claude-cache.json")
        self.assertTrue(reading["ok"])
        self.assertEqual(reading["updated_at"], 1795865400)
        self.assertEqual(reading["five_hour"], {"used_percent": 42.5, "resets_at": 1795878000})
        self.assertEqual(reading["weekly"], {"used_percent": 12, "resets_at": 1796428800})
        self.assertNotIn("fixture-identity", json.dumps(reading))

    def test_claude_missing_or_malformed_cache(self):
        self.assertEqual(claude_provider(self.claude)["error"], "no cached usage")
        for content in ("{", "{}", '{"cachedUsageUtilization":[]}',
                        '{"cachedUsageUtilization":{"fetchedAtMs":1795865400000,"utilization":[]}}'):
            with self.subTest(content=content):
                self.claude.write_text(content, encoding="utf-8")
                reading = claude_provider(self.claude)
                self.assertFalse(reading["ok"])
                self.assertEqual(reading["error"], "no cached usage")
                self.assertIsNone(reading["updated_at"])

    def test_http_preserves_other_providers_on_failure(self):
        shutil.copyfile(FIXTURES / "codex-rollout.jsonl", self.rollout)
        with HTTPServer(("127.0.0.1", 0), make_handler(self.codex, self.claude)) as server:
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            try:
                client = http.client.HTTPConnection(*server.server_address, timeout=3)
                try:
                    client.request("GET", "/usage")
                    response = client.getresponse()
                    self.assertEqual(response.status, 200)
                    self.assertEqual(response.getheader("Content-Type"), "application/json")
                    body = response.read()
                    self.assertEqual(int(response.getheader("Content-Length")), len(body))
                    self.assertLess(len(body), 2048)
                    data = json.loads(body)
                    self.assertEqual(data["schema_version"], 1)
                    self.assertEqual([p["id"] for p in data["providers"]], ["codex", "claude", "antigravity"])
                    self.assertEqual([p["ok"] for p in data["providers"]], [True, False, False])
                    client.request("GET", "/")
                    response = client.getresponse()
                    self.assertEqual(response.status, 404)
                    response.read()
                finally:
                    client.close()
            finally:
                server.shutdown()
                thread.join()

    def test_antigravity_rate_limits_fetches_including_failures(self):
        credential = (FIXTURES / "antigravity-credential.json").read_bytes()
        quota = json.loads((FIXTURES / "antigravity-summary-gemini.json").read_bytes())
        with (
            patch("usage_bridge.read_antigravity_credential", return_value=credential) as read_credential,
            patch("usage_bridge.read_antigravity_project", return_value="fixture-project"),
            patch("usage_bridge.post_antigravity",
                  side_effect=[(401, {}), (401, {}), (200, quota), (500, {})]) as request,
            patch("usage_bridge.time.time", return_value=1795865400),
            patch("usage_bridge.time.monotonic", side_effect=[100, 101, 399.9, 400, 401]),
            patch("builtins.print") as log,
        ):
            adapter = AntigravityAdapter()
            expired = adapter.read()
            self.assertEqual(expired["error"], "open Antigravity to refresh")
            self.assertIs(adapter.read(), expired)
            self.assertIs(adapter.read(), expired)
            fresh = adapter.read()
            self.assertIs(adapter.read(), fresh)
        self.assertEqual(read_credential.call_count, 2)
        self.assertEqual(request.call_args_list, [
            call("fixture-access", "fixture-project"),
            call("fixture-access"),
            call("fixture-access", "fixture-project"),
            call("fixture-access"),
        ])
        log.assert_called_once_with("Antigravity quota sources: weekly=gemini", flush=True)
        self.assertEqual(fresh["updated_at"], 1795865400)
        self.assertIsNone(fresh["five_hour"])
        self.assertEqual(fresh["weekly"], {"used_percent": 18.0, "resets_at": 0})
        self.assertNotIn("fixture-access", json.dumps(fresh))

    def test_antigravity_request_is_one_post_to_google(self):
        quota = (FIXTURES / "antigravity-quota.json").read_bytes()
        with patch("usage_bridge.http.client.HTTPSConnection") as connect:
            connection = connect.return_value
            response = connection.getresponse.return_value
            response.status = 200
            response.read.return_value = quota
            self.assertEqual(post_antigravity("fixture-access"), (200, json.loads(quota)))

            connect.assert_called_once_with("daily-cloudcode-pa.googleapis.com", timeout=2)
            connection.request.assert_called_once_with(
                "POST", "/v1internal:retrieveUserQuota", b"{}",
                {"Authorization": "Bearer fixture-access", "Content-Type": "application/json",
                 "User-Agent": "antigravity"},
            )
            connection.close.assert_called_once()

            summary = (FIXTURES / "antigravity-summary.json").read_bytes()
            response.read.return_value = summary
            self.assertEqual(post_antigravity("fixture-access", "fixture-project"), (200, json.loads(summary)))
            _, route, payload, _ = connection.request.call_args.args
            self.assertEqual(route, "/v1internal:retrieveUserQuotaSummary")
            self.assertEqual(json.loads(payload), {"project": "fixture-project"})

            response.status = 302
            self.assertEqual(post_antigravity("fixture-access"), (302, {}))
            self.assertEqual(connect.call_count, 3)  # the redirect was not followed

    def test_antigravity_summary_requires_gemini_and_weekly_labels(self):
        summary = json.loads((FIXTURES / "antigravity-summary-gemini.json").read_bytes())
        summary["buckets"] = [
            {"bucketId": "gemini-secondary", "window": "weekly", "remainingFraction": 0.61,
             "resetTime": "2026-11-28T16:10:49Z"},
            {"bucketId": "gemini-disabled-weekly", "window": "weekly", "remainingFraction": 0.2, "disabled": True},
            {"bucketId": "gemini-unlabeled-weekly", "remainingFraction": 0.1},
            {"window": "weekly", "remainingFraction": 0.05},
            {"window": "daily", "remainingFraction": 0.1},
        ]
        weekly = antigravity_summary_weekly(summary)
        self.assertEqual(weekly.as_window(), {"used_percent": 39.0, "resets_at": 1795882249})

    def test_antigravity_uses_gemini_from_both_endpoints(self):
        credential = (FIXTURES / "antigravity-credential.json").read_bytes()
        legacy = json.loads((FIXTURES / "antigravity-quota.json").read_bytes())
        for summary_file, expected_weekly, expected_sources in (
            ("antigravity-summary-gemini.json", {"used_percent": 18.0, "resets_at": 0}, "5h=gemini, weekly=gemini"),
            ("antigravity-summary.json", None, "5h=gemini"),
        ):
            summary = json.loads((FIXTURES / summary_file).read_bytes())
            with (
                self.subTest(summary=summary_file),
                patch("usage_bridge.read_antigravity_credential", return_value=credential),
                patch("usage_bridge.read_antigravity_project", return_value="fixture-project"),
                patch("usage_bridge.post_antigravity", side_effect=[(200, summary), (200, legacy)]) as request,
                patch("usage_bridge.time.time", return_value=1795865400),
                patch("builtins.print") as log,
            ):
                reading = AntigravityAdapter().read()
                self.assertTrue(reading["ok"])
                self.assertEqual(reading["five_hour"], {"used_percent": 28.1, "resets_at": 1795882249})
                self.assertEqual(reading["weekly"], expected_weekly)
                self.assertEqual(request.call_count, 2)
                log.assert_called_once_with(f"Antigravity quota sources: {expected_sources}", flush=True)

    def test_antigravity_falls_back_to_legacy_when_summary_fails(self):
        credential = (FIXTURES / "antigravity-credential.json").read_bytes()
        legacy = json.loads((FIXTURES / "antigravity-quota.json").read_bytes())
        with (
            patch("usage_bridge.read_antigravity_credential", return_value=credential),
            patch("usage_bridge.read_antigravity_project", return_value="fixture-project"),
            patch("usage_bridge.post_antigravity", side_effect=[(404, {}), (200, legacy)]) as request,
            patch("usage_bridge.time.time", return_value=1795865400),
            patch("builtins.print"),
        ):
            reading = AntigravityAdapter().read()
        self.assertEqual(request.call_args_list, [call("fixture-access", "fixture-project"), call("fixture-access")])
        self.assertEqual(reading["five_hour"], {"used_percent": 28.1, "resets_at": 1795882249})
        self.assertIsNone(reading["weekly"])

    def test_antigravity_errors_when_both_responses_are_unusable(self):
        credential = (FIXTURES / "antigravity-credential.json").read_bytes()
        third_party = json.loads((FIXTURES / "antigravity-summary.json").read_bytes())
        legacy_third_party = {"buckets": [
            {"modelId": "claude-fixture", "remainingFraction": 0.34, "resetTime": "2026-11-28T16:10:49Z"},
        ]}
        for summary, legacy, error in (
            ((500, {}), (503, {}), "quota unavailable"),
            ((200, {}), (200, {}), "no quota data"),
            ((200, third_party), (200, legacy_third_party), "no quota data"),
        ):
            with (
                self.subTest(error=error),
                patch("usage_bridge.read_antigravity_credential", return_value=credential),
                patch("usage_bridge.read_antigravity_project", return_value="fixture-project"),
                patch("usage_bridge.post_antigravity", side_effect=[summary, legacy]) as request,
                patch("usage_bridge.time.time", return_value=1795865400),
            ):
                reading = AntigravityAdapter().read()
                self.assertFalse(reading["ok"])
                self.assertEqual(reading["error"], error)
                self.assertEqual(request.call_count, 2)

    def test_antigravity_ignores_untimed_or_invalid_buckets(self):
        for data in ({}, {"buckets": {}}, {"buckets": [
            {"modelId": "gemini-untimed", "remainingFraction": 0},
            {"modelId": "gemini-invalid", "remainingFraction": 1.5, "resetTime": "2026-11-28T16:10:49Z"},
        ]}):
            with self.subTest(data=data):
                self.assertIsNone(antigravity_legacy_quota(data))

    def test_antigravity_credential_expiry_and_missing_data(self):
        credential = (FIXTURES / "antigravity-credential.json").read_bytes() + b"\0"
        self.assertEqual(antigravity_access_token(credential, 1795865400), "fixture-access")
        self.assertIsNone(antigravity_access_token(credential, 1795890000))
        for blob in (None, b"{}", b"\xff", b"["):
            self.assertIsNone(antigravity_access_token(blob, 1795865400))
        with (
            patch("usage_bridge.read_antigravity_credential", return_value=None),
            patch("usage_bridge.post_antigravity") as request,
        ):
            reading = AntigravityAdapter().read()
        self.assertEqual(reading["error"], "open Antigravity to refresh")
        request.assert_not_called()


if __name__ == "__main__":
    unittest.main()
