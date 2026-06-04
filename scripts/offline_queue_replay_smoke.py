#!/usr/bin/env python3
"""Replay synthetic Cardputer offline-note queue scenarios without live services."""

from __future__ import annotations

import argparse
import json
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any


DEFAULT_FIXTURE = Path("tests/fixtures/offline-queue-replay/scenarios.json")
DEFAULT_REPORT = Path("reports/offline-queue-replay-smoke.json")


@dataclass
class QueueState:
    pending: list[dict[str, Any]] = field(default_factory=list)
    delivered_ids: set[str] = field(default_factory=set)
    failed_once_ids: set[str] = field(default_factory=set)
    uploads: list[dict[str, Any]] = field(default_factory=list)
    ignored_duplicates: list[str] = field(default_factory=list)


def enqueue_note(state: QueueState, note: dict[str, Any]) -> None:
    note_id = note["id"]
    if note_id in state.delivered_ids or any(item["id"] == note_id for item in state.pending):
        state.ignored_duplicates.append(note_id)
        return
    state.pending.append(note)


def replay_pending(state: QueueState, fail_once: set[str]) -> None:
    remaining: list[dict[str, Any]] = []
    for note in state.pending:
        note_id = note["id"]
        if note_id in state.delivered_ids:
            state.ignored_duplicates.append(note_id)
            continue
        if note_id in fail_once and note_id not in state.failed_once_ids:
            state.failed_once_ids.add(note_id)
            remaining.append(note)
            continue
        state.delivered_ids.add(note_id)
        state.uploads.append(
            {
                "id": note_id,
                "target": note["target"],
                "content_preview": note["content"][:48],
            }
        )
    state.pending = remaining


def cleanup_delivered(state: QueueState) -> None:
    state.pending = [note for note in state.pending if note["id"] not in state.delivered_ids]


def run_scenario(scenario: dict[str, Any]) -> dict[str, Any]:
    state = QueueState()
    fail_once = set(scenario.get("fail_once", []))

    for event in scenario["events"]:
        event_type = event["type"]
        if event_type == "capture_offline":
            enqueue_note(state, event["note"])
        elif event_type == "reconnect":
            replay_pending(state, fail_once)
        elif event_type == "duplicate_replay":
            enqueue_note(state, event["note"])
            replay_pending(state, fail_once)
        elif event_type == "cleanup":
            cleanup_delivered(state)
        else:
            raise ValueError(f"Unsupported event type: {event_type}")

    actual = {
        "delivered_ids": sorted(state.delivered_ids),
        "pending_ids": sorted(note["id"] for note in state.pending),
        "ignored_duplicates": sorted(state.ignored_duplicates),
        "failed_once_ids": sorted(state.failed_once_ids),
        "upload_count": len(state.uploads),
    }
    expected = scenario["expected"]
    passed = actual == expected
    return {
        "scenario_id": scenario["id"],
        "description": scenario["description"],
        "passed": passed,
        "actual": actual,
        "expected": expected,
        "uploads": state.uploads,
    }


def run_smoke(fixture_path: Path, report_path: Path) -> tuple[dict[str, Any], str]:
    fixture = json.loads(fixture_path.read_text(encoding="utf-8"))
    scenario_results = [run_scenario(scenario) for scenario in fixture["scenarios"]]
    passed = sum(1 for result in scenario_results if result["passed"])
    failed = len(scenario_results) - passed
    summary = (
        "Cardputer offline queue replay smoke: "
        f"{len(scenario_results)} scenarios checked, {passed} passed, {failed} failed"
    )
    report = {
        "schema_version": 1,
        "fixture": fixture["fixture_name"],
        "public_safety": {
            "uses_real_notes": False,
            "requires_feishu": False,
            "requires_llm": False,
            "requires_device": False,
            "uses_live_services": False,
        },
        "summary": {
            "scenarios_checked": len(scenario_results),
            "passed": passed,
            "failed": failed,
            "line": summary,
        },
        "results": scenario_results,
    }
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_bytes((json.dumps(report, indent=2) + "\n").encode("utf-8"))
    return report, summary


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Run the public-safe Cardputer offline queue replay smoke."
    )
    parser.add_argument("--fixture", type=Path, default=DEFAULT_FIXTURE)
    parser.add_argument("--report", type=Path, default=DEFAULT_REPORT)
    args = parser.parse_args()

    report, summary = run_smoke(args.fixture, args.report)
    print(summary)
    return 0 if report["summary"]["failed"] == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
