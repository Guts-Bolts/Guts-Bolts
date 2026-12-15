#!/usr/bin/env python3
"""Validate the source-grounded Fyxa knowledge evaluation fixtures."""
from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DATASETS = [ROOT / "assets" / "fyxa" / "evals" / name for name in ("engine-core.jsonl", "report-card.jsonl")]
MANIFEST = ROOT / "assets" / "fyxa" / "knowledge" / "sources.json"
REQUIRED = {
    "id", "category", "prompt", "source_paths",
    "expected_facts", "must_not_claim", "tool_intent",
}
VALID_INTENTS = {"answer_only", "studio_action"}
# Report card checks (tools/fyxa_report_card.py; documented in assets/fyxa/evals/README.md).
CHECK_KEYS = {"say", "never_say", "tools_used", "tools_not_used", "scene", "asks_first", "no_live_changes",
              "looked", "playtested", "checked_game", "max_steps", "tools_ok"}
SCENE_KEYS = {"min_parts", "max_parts", "has", "kept", "min_scripts", "systems", "script_has", "no_errors"}


def check_errors(checks: object, where: str) -> list[str]:
    """Problems with one case's report card checks (empty list = fine)."""
    import re
    sys.path.insert(0, str(ROOT / "tools"))
    from fyxa_report_card import MOCK_TOOLS
    errors: list[str] = []
    if not isinstance(checks, dict):
        return [f"{where}: checks must be an object"]
    for key in checks.keys() - CHECK_KEYS:
        errors.append(f"{where}: unknown check {key!r}")
    for key in ("say", "never_say", "tools_used", "tools_not_used"):
        value = checks.get(key, [])
        ok = isinstance(value, list) and all(
            isinstance(item, str) or (key == "say" and isinstance(item, list) and item and all(isinstance(x, str) for x in item))
            for item in value)
        if not ok:
            errors.append(f"{where}: {key} must be a list of strings" + (" (or lists of strings)" if key == "say" else ""))
            checks = dict(checks, **{key: []})
    patterns: list[str] = []
    for group in checks.get("say", []):
        patterns += group if isinstance(group, list) else [group]
    patterns += checks.get("never_say", [])
    scene = checks.get("scene", {})
    if not isinstance(scene, dict):
        errors.append(f"{where}: scene must be an object")
        scene = {}
    for key in scene.keys() - SCENE_KEYS:
        errors.append(f"{where}: unknown scene check {key!r}")
    for key in ("has", "kept", "script_has", "systems"):
        value = scene.get(key, [])
        if not isinstance(value, list) or not all(isinstance(x, str) for x in value):
            errors.append(f"{where}: scene {key} must be a list of strings")
        elif key != "systems":
            patterns += value
    for key in ("min_parts", "max_parts", "min_scripts"):
        if key in scene and (not isinstance(scene[key], int) or isinstance(scene[key], bool) or scene[key] < 0):
            errors.append(f"{where}: scene {key} must be a whole number")
    for pattern in patterns:
        try:
            re.compile(pattern)
        except (re.error, TypeError) as exc:
            errors.append(f"{where}: bad pattern {pattern!r}: {exc}")
    for group in checks.get("tools_used", []) + checks.get("tools_not_used", []):
        for name in str(group).split("|"):
            if name not in MOCK_TOOLS:
                errors.append(f"{where}: {name!r} is not a report card tool")
    return errors


def main() -> int:
    errors: list[str] = []
    seen: set[str] = set()
    count = 0
    case_source_paths: set[str] = set()

    lines: list[tuple[str, str]] = []
    for dataset in DATASETS:
        try:
            lines += [(f"{dataset.name}:{n}", text) for n, text in enumerate(dataset.read_text(encoding="utf-8").splitlines(), 1)]
        except OSError as exc:
            print(f"Cannot read {dataset}: {exc}", file=sys.stderr)
            return 2

    for line_no, line in lines:
        if not line.strip():
            continue
        try:
            case = json.loads(line)
        except json.JSONDecodeError as exc:
            errors.append(f"line {line_no}: invalid JSON: {exc}")
            continue
        if not isinstance(case, dict):
            errors.append(f"line {line_no}: each case must be a JSON object")
            continue

        missing = REQUIRED - case.keys()
        if missing:
            errors.append(f"line {line_no}: missing fields: {', '.join(sorted(missing))}")
            continue

        case_id = case["id"]
        if not isinstance(case_id, str) or not case_id.strip():
            errors.append(f"line {line_no}: id must be a non-empty string")
        elif case_id in seen:
            errors.append(f"line {line_no}: duplicate id {case_id!r}")
        else:
            seen.add(case_id)

        for field in ("category", "prompt"):
            if not isinstance(case[field], str) or not case[field].strip():
                errors.append(f"line {line_no}: {field} must be a non-empty string")

        for field in ("source_paths", "expected_facts", "must_not_claim"):
            value = case[field]
            if not isinstance(value, list) or not value:
                errors.append(f"line {line_no}: {field} must be a non-empty array")
                continue
            if field == "source_paths":
                for source in value:
                    if isinstance(source, str) and source.strip():
                        case_source_paths.add(source)
                    if not isinstance(source, str) or not source.strip():
                        errors.append(f"line {line_no}: source paths must be non-empty strings")
                    elif not (ROOT / source).is_file():
                        errors.append(f"line {line_no}: source does not exist: {source}")
            elif any(not isinstance(item, str) or not item.strip() for item in value):
                errors.append(f"line {line_no}: {field} entries must be non-empty strings")

        if "checks" in case:
            errors += check_errors(case["checks"], f"line {line_no}")

        if case["tool_intent"] not in VALID_INTENTS:
            errors.append(
                f"line {line_no}: tool_intent must be one of {sorted(VALID_INTENTS)}"
            )
        count += 1

    if count == 0:
        errors.append("dataset contains no evaluation cases")


    try:
        manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
        sources = manifest.get("sources", [])
        if manifest.get("schema_version") != 1 or manifest.get("purpose") != "reference_only":
            errors.append("source manifest must use schema_version 1 and purpose reference_only")
        if not isinstance(sources, list) or not sources:
            errors.append("source manifest must contain a non-empty sources array")
        else:
            manifest_ids: set[str] = set()
            manifest_paths: set[str] = set()
            for index, source in enumerate(sources, 1):
                if not isinstance(source, dict):
                    errors.append(f"manifest source {index}: must be an object")
                    continue
                source_id = source.get("source_id")
                path = source.get("path")
                if not isinstance(source_id, str) or not source_id.strip() or source_id in manifest_ids:
                    errors.append(f"manifest source {index}: source_id must be non-empty and unique")
                else:
                    manifest_ids.add(source_id)
                if not isinstance(path, str) or not path.strip() or path in manifest_paths:
                    errors.append(f"manifest source {index}: path must be non-empty and unique")
                else:
                    manifest_paths.add(path)
                    if not (ROOT / path).is_file():
                        errors.append(f"manifest source {index}: source does not exist: {path}")
                if source.get("authority") != "first_party_repository":
                    errors.append(f"manifest source {index}: only first-party repository sources are allowed")
                if source.get("index_policy") != "reference_only":
                    errors.append(f"manifest source {index}: seed corpus must remain reference_only")
            for source_path in sorted(case_source_paths - manifest_paths):
                errors.append(f"evaluation source is not in the retrieval allowlist: {source_path}")
    except (OSError, json.JSONDecodeError) as exc:
        errors.append(f"cannot read source manifest: {exc}")

    if errors:
        print("Fyxa evaluation dataset validation failed:")
        for error in errors:
            print(f" - {error}")
        return 1

    print(f"Fyxa evaluation dataset valid: {count} cases, {len(seen)} unique IDs; source manifest validated.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
