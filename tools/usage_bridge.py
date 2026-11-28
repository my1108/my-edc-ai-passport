#!/usr/bin/env python3
"""Serve AI usage from local application data as JSON."""

from __future__ import annotations

import argparse
import ctypes
import http.client
import json
import os
import time
from contextlib import closing
from datetime import datetime
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from typing import NamedTuple

MAX_JSON_BYTES = 2048
MAX_CACHE_BYTES = 8 * 1024 * 1024
MAX_EPOCH = 253402300799
ANTIGRAVITY_REFRESH_SECONDS = 5 * 60
ANTIGRAVITY_HOST = "daily-cloudcode-pa.googleapis.com"
ANTIGRAVITY_TIMEOUT = 2
ANTIGRAVITY_REFRESH_ERROR = "open Antigravity to refresh"


def object_or_empty(value: object) -> dict:
    return value if isinstance(value, dict) else {}


def epoch(value: object) -> int | None:
    return value if type(value) is int and 0 < value <= MAX_EPOCH else None


def iso_timestamp(value: object) -> float | None:
    if not isinstance(value, str):
        return None
    try:
        stamp = datetime.fromisoformat(value.replace("Z", "+00:00"))
        return stamp.timestamp() if stamp.tzinfo is not None else None
    except (ValueError, OverflowError, OSError):
        return None


def iso_epoch(value: object) -> int | None:
    stamp = iso_timestamp(value)
    return epoch(int(stamp)) if stamp is not None else None


def window(percent: object, reset: int | None) -> dict | None:
    if type(percent) not in (int, float) or not 0 <= percent <= 100 or reset is None:
        return None
    return {"used_percent": percent, "resets_at": reset}


def provider(
    provider_id: str, name: str, *, error: str | None = None,
    updated_at: int | None = None, five_hour: dict | None = None, weekly: dict | None = None,
) -> dict:
    return {
        "id": provider_id, "name": name, "ok": error is None, "error": error,
        "updated_at": updated_at, "five_hour": five_hour, "weekly": weekly,
    }


def read_object(path: Path) -> dict:
    try:
        with path.open("rb") as source:
            data = source.read(MAX_CACHE_BYTES + 1)
        return object_or_empty(json.loads(data)) if len(data) <= MAX_CACHE_BYTES else {}
    except (OSError, ValueError, RecursionError):
        return {}


def claude_provider(config: Path) -> dict:
    cache = object_or_empty(read_object(config).get("cachedUsageUtilization"))
    utilization = object_or_empty(cache.get("utilization"))
    observed_ms = cache.get("fetchedAtMs")
    observed = epoch(observed_ms // 1000) if type(observed_ms) is int else None
    five_hour = object_or_empty(utilization.get("five_hour"))
    seven_day = object_or_empty(utilization.get("seven_day"))
    short = window(five_hour.get("utilization"), iso_epoch(five_hour.get("resets_at")))
    weekly = window(seven_day.get("utilization"), iso_epoch(seven_day.get("resets_at")))
    if not observed or (short is None and weekly is None):
        return provider("claude", "Claude Code", error="no cached usage")
    return provider("claude", "Claude Code", updated_at=observed, five_hour=short, weekly=weekly)


class CodexReading(NamedTuple):
    timestamp: float
    data: dict


def codex_file_usage(path: Path) -> CodexReading | None:
    newest = None
    try:
        with path.open("rb") as source:
            for line in source:
                if b'"token_count"' not in line or b'"rate_limits"' not in line:
                    continue
                try:
                    event = object_or_empty(json.loads(line))
                except (ValueError, RecursionError):
                    continue
                payload = object_or_empty(event.get("payload"))
                timestamp = iso_timestamp(event.get("timestamp"))
                observed = epoch(int(timestamp)) if timestamp is not None else None
                if (event.get("type") != "event_msg" or payload.get("type") != "token_count"
                        or observed is None or (newest and timestamp < newest.timestamp)):
                    continue
                rates = object_or_empty(payload.get("rate_limits"))
                windows = {}
                for key in ("primary", "secondary"):
                    entry = object_or_empty(rates.get(key))
                    minutes = entry.get("window_minutes")
                    if type(minutes) is int and minutes in (300, 10080):
                        windows[minutes] = window(entry.get("used_percent"), epoch(entry.get("resets_at")))
                if any(windows.values()):
                    newest = CodexReading(timestamp, provider(
                        "codex", "Codex", updated_at=observed, five_hour=windows.get(300), weekly=windows.get(10080),
                    ))
    except OSError:
        pass
    return newest


class CodexAdapter:
    """Rescan only rollouts that have changed since the last request."""

    def __init__(self, sessions: Path):
        self.sessions = sessions
        self.rollouts: dict[Path, tuple[tuple[int, int], CodexReading | None]] = {}

    def read(self) -> dict:
        current = {}
        newest = None
        try:
            for path in self.sessions.glob("*/*/*/rollout-*.jsonl"):
                try:
                    stat = path.stat()
                except OSError:
                    continue
                stamp = (stat.st_mtime_ns, stat.st_size)
                cached_stamp, reading = self.rollouts.get(path, (None, None))
                if cached_stamp != stamp:
                    reading = codex_file_usage(path)
                current[path] = (stamp, reading)
                if reading and (newest is None or reading.timestamp > newest.timestamp):
                    newest = reading
        except OSError:
            return provider("codex", "Codex", error="no local usage")
        self.rollouts = current
        return newest.data if newest else provider("codex", "Codex", error="no local usage")


def read_antigravity_credential() -> bytes | None:
    if os.name != "nt":
        return None
    from ctypes import wintypes

    class Credential(ctypes.Structure):
        _fields_ = [
            ("flags", wintypes.DWORD),
            ("type", wintypes.DWORD),
            ("target", wintypes.LPWSTR),
            ("comment", wintypes.LPWSTR),
            ("last_written", wintypes.FILETIME),
            ("blob_size", wintypes.DWORD),
            ("blob", ctypes.c_void_p),
            ("persist", wintypes.DWORD),
            ("attribute_count", wintypes.DWORD),
            ("attributes", ctypes.c_void_p),
            ("target_alias", wintypes.LPWSTR),
            ("username", wintypes.LPWSTR),
        ]

    credential_ptr = ctypes.POINTER(Credential)
    cred_read = ctypes.windll.advapi32.CredReadW
    cred_read.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.POINTER(credential_ptr)]
    cred_read.restype = wintypes.BOOL
    cred_free = ctypes.windll.advapi32.CredFree
    cred_free.argtypes = [ctypes.c_void_p]
    cred_free.restype = None

    credential = credential_ptr()
    generic = 1
    if not cred_read("gemini:antigravity", generic, 0, ctypes.byref(credential)):
        return None
    try:
        entry = credential.contents
        return ctypes.string_at(entry.blob, entry.blob_size) if entry.blob else None
    finally:
        cred_free(credential)


def antigravity_access_token(blob: bytes | None, now: float) -> str | None:
    if not blob:
        return None
    try:
        document = object_or_empty(json.loads(blob.rstrip(b"\x00")))
    except (ValueError, RecursionError):
        return None
    token = object_or_empty(document.get("token"))
    expiry = iso_timestamp(token.get("expiry"))
    access = token.get("access_token")
    if expiry is None or expiry <= now or not isinstance(access, str) or not access:
        return None
    return access


def read_antigravity_project() -> str | None:
    path = Path.home() / ".gemini" / "antigravity-cli" / "cache" / "default_project_id.txt"
    try:
        with path.open(encoding="utf-8") as source:
            project = source.read(257)
    except (OSError, UnicodeError):
        return None
    return (project.strip() or None) if len(project) <= 256 else None


def post_antigravity(access: str, project: str | None = None) -> tuple[int, dict]:
    headers = {"Authorization": f"Bearer {access}", "Content-Type": "application/json",
               "User-Agent": "antigravity"}
    route, body = (("/v1internal:retrieveUserQuotaSummary", json.dumps({"project": project}).encode("ascii"))
                   if project else ("/v1internal:retrieveUserQuota", b"{}"))
    try:
        with closing(http.client.HTTPSConnection(ANTIGRAVITY_HOST, timeout=ANTIGRAVITY_TIMEOUT)) as connection:
            connection.request("POST", route, body, headers)
            response = connection.getresponse()
            if response.status != 200:
                return response.status, {}
            data = response.read(MAX_CACHE_BYTES + 1)
        if len(data) <= MAX_CACHE_BYTES:
            return 200, object_or_empty(json.loads(data))
    except (OSError, http.client.HTTPException, ValueError, RecursionError):
        pass
    return 0, {}


class AntigravityQuota(NamedTuple):
    remaining: float
    resets_at: int
    group: str

    def priority(self) -> tuple[float, bool, int]:
        # Prefer a known reset when equal fractions occur in several buckets.
        return self.remaining, self.resets_at == 0, self.resets_at

    def as_window(self) -> dict:
        return {"used_percent": round(100 * (1 - self.remaining), 1), "resets_at": self.resets_at}


def antigravity_group(identifier: object) -> str:
    if isinstance(identifier, str):
        if identifier.startswith("gemini-"):
            return "gemini"
        if identifier.startswith(("3p-", "claude-", "gpt-")):
            return "3p"
    return "other"


def antigravity_legacy_quota(data: dict, gemini_only: bool = False) -> AntigravityQuota | None:
    timed = []
    buckets = data.get("buckets")
    for entry in buckets if isinstance(buckets, list) else ():
        quota = object_or_empty(entry)
        remaining = quota.get("remainingFraction")
        reset = iso_epoch(quota.get("resetTime"))
        group = antigravity_group(quota.get("modelId"))
        if gemini_only and group != "gemini":
            continue
        if type(remaining) in (int, float) and 0 <= remaining <= 1 and reset is not None:
            timed.append(AntigravityQuota(remaining, reset, group))
    return min(timed, key=AntigravityQuota.priority, default=None)


def antigravity_summary_quotas(data: dict) -> dict[str, AntigravityQuota]:
    kinds = {"5h": "five_hour", "weekly": "weekly"}
    selected = {}
    groups = data.get("groups")
    containers = [data]
    if isinstance(groups, list):
        containers.extend(object_or_empty(group) for group in groups)

    for container in containers:
        entries = container.get("buckets")
        if not isinstance(entries, list):
            continue
        for entry in entries:
            bucket = object_or_empty(entry)
            label = bucket.get("window")
            kind = kinds.get(label.casefold()) if isinstance(label, str) else None
            bucket_id = bucket.get("bucketId")
            if kind is None and isinstance(bucket_id, str):
                kind = kinds.get(bucket_id.rsplit("-", 1)[-1].casefold())
            fraction = bucket.get("remainingFraction")
            if kind is None or bucket.get("disabled") is True or type(fraction) not in (int, float):
                continue
            reset_time = bucket.get("resetTime")
            reset = 0 if reset_time is None else iso_epoch(reset_time)
            if not 0 <= fraction <= 1 or reset is None:
                continue
            candidate = AntigravityQuota(fraction, reset, antigravity_group(bucket_id))
            if kind not in selected or candidate.priority() < selected[kind].priority():
                selected[kind] = candidate
    return selected


class AntigravityAdapter:
    def __init__(self):
        self.reading: dict | None = None
        self.next_fetch = 0.0

    def read(self) -> dict:
        now = time.monotonic()
        if self.reading is None or now >= self.next_fetch:
            self.next_fetch = now + ANTIGRAVITY_REFRESH_SECONDS
            self.reading = self.fetch()
        return self.reading

    def fetch(self) -> dict:
        try:
            access = antigravity_access_token(read_antigravity_credential(), time.time())
        except OSError:
            access = None
        if not access:
            return provider("antigravity", "Antigravity", error=ANTIGRAVITY_REFRESH_ERROR)

        project = read_antigravity_project()
        summary_status, summary = post_antigravity(access, project) if project else (0, {})
        quotas = antigravity_summary_quotas(summary) if summary_status == 200 else {}
        legacy_status, legacy = post_antigravity(access)
        if legacy_status == 200:
            # The summary is authoritative for third-party models. Supplement
            # its five-hour window with legacy Gemini quota.
            short = quotas.get("five_hour")
            legacy_short = antigravity_legacy_quota(legacy, gemini_only=short is not None)
            if legacy_short and (short is None or legacy_short.priority() < short.priority()):
                quotas["five_hour"] = legacy_short

        if quotas:
            labels = {"five_hour": "5h", "weekly": "weekly"}
            groups = ", ".join(f"{label}={quotas[kind].group}" for kind, label in labels.items() if kind in quotas)
            print(f"Antigravity quota sources: {groups}", flush=True)
            return provider("antigravity", "Antigravity", updated_at=int(time.time()),
                            **{kind: quota.as_window() for kind, quota in quotas.items()})

        statuses = (summary_status, legacy_status)
        if 401 in statuses:
            error = ANTIGRAVITY_REFRESH_ERROR
        else:
            error = "no quota data" if 200 in statuses else "quota unavailable"
        return provider("antigravity", "Antigravity", error=error)


def usage_payload(codex: CodexAdapter, claude_config: Path, antigravity: AntigravityAdapter | None) -> bytes:
    data = {
        "schema_version": 1,
        "generated_at": int(time.time()),
        "providers": [
            codex.read(),
            claude_provider(claude_config),
            antigravity.read() if antigravity else provider("antigravity", "Antigravity", error="not enabled"),
        ],
    }
    body = json.dumps(data, separators=(",", ":"), allow_nan=False).encode("ascii")
    if len(body) >= MAX_JSON_BYTES:
        raise ValueError("usage response exceeds device limit")
    return body


def make_handler(
    codex: CodexAdapter, claude_config: Path, antigravity: AntigravityAdapter | None = None,
) -> type[BaseHTTPRequestHandler]:
    class UsageHandler(BaseHTTPRequestHandler):
        def setup(self) -> None:
            self.request.settimeout(5)
            super().setup()

        def do_GET(self) -> None:
            if self.path != "/usage":
                self.send_error(404)
                return
            body = usage_payload(codex, claude_config, antigravity)
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, _format: str, *_args: object) -> None:
            pass

    return UsageHandler


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bind", default="127.0.0.1", help="PC interface address (default: loopback)")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--codex-home", type=Path,
                        default=Path(os.environ.get("CODEX_HOME") or Path.home() / ".codex"))
    parser.add_argument("--claude-config", type=Path, default=Path.home() / ".claude.json")
    parser.add_argument("--antigravity", action="store_true", help="enable the Antigravity quota adapter on Windows")
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error("--port must be between 1 and 65535")
    antigravity = AntigravityAdapter() if args.antigravity else None
    handler = make_handler(CodexAdapter(args.codex_home / "sessions"), args.claude_config, antigravity)
    with HTTPServer((args.bind, args.port), handler) as server:
        print(f"Serving AI usage at http://{args.bind}:{args.port}/usage", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
