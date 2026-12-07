#!/usr/bin/env python3
"""Offline retrieval-quality smoke benchmark for Fyxa's first-party knowledge corpus.

This measures source-path retrieval only. It does not call a model or imply an answer-quality score.
"""
from __future__ import annotations
import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from fyxa_search import Index, load_synonyms  # noqa: E402  (the same search Studio uses)

MAX_CHUNKS_PER_SOURCE = 2  # like FyxaKnowledge: at most two pieces of one file in the results

def chunks(text: str, size: int = 1200) -> list[str]:
    out, current = [], ""
    for line in text.splitlines():
        if len(line) > size:
            if current: out.append(current); current = ""
            out.extend(line[offset:offset + size] for offset in range(0, len(line), size))
            continue
        if current and len(current) + len(line) + 1 > size:
            out.append(current); current = ""
        current += ("\n" if current else "") + line
    if current: out.append(current)
    return out

def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--top-k", type=int, default=8)
    parser.add_argument("--fail-on-zero-hits", action="store_true", help="Fail CI if more than one quarter of cases retrieve no expected source path.")
    args = parser.parse_args()
    root = args.root.resolve()
    manifest = json.loads((root / "assets/fyxa/knowledge/sources.json").read_text(encoding="utf-8"))
    cases = [json.loads(line) for line in (root / "assets/fyxa/evals/engine-core.jsonl").read_text(encoding="utf-8").splitlines() if line.strip()]
    if manifest.get("purpose") != "reference_only" or manifest.get("schema_version") != 1:
        raise SystemExit("Knowledge corpus manifest is not reference_only/schema v1.")
    synonyms_path = root / "assets/fyxa/knowledge/synonyms.txt"
    synonyms = load_synonyms(synonyms_path.read_text(encoding="utf-8")) if synonyms_path.is_file() else {}
    source_texts = {}
    for src in manifest.get("sources", []):
        if src.get("authority") != "first_party_repository" or src.get("index_policy") != "reference_only":
            continue
        path = Path(src["path"])
        if path.is_absolute() or ".." in path.parts:
            raise SystemExit(f"Unsafe corpus path: {path}")
        try: source_texts[path.as_posix()] = chunks((root / path).read_text(encoding="utf-8", errors="strict"))
        except (OSError, UnicodeError) as exc: print(f"skip source {path}: {exc}")
    scores = []
    misses = []
    index, owners = Index(), []
    for path, pieces in source_texts.items():
        for piece in pieces:
            index.add(piece, path)
            owners.append(path)
    for case in cases:
        top, per_path = [], {}
        for doc, _score in index.rank(case["prompt"], len(owners), synonyms):
            path = owners[doc]
            if per_path.get(path, 0) >= MAX_CHUNKS_PER_SOURCE:
                continue
            per_path[path] = per_path.get(path, 0) + 1
            top.append(path)
            if len(top) >= args.top_k:
                break
        expected = set(case.get("source_paths", []))
        hits = len(expected.intersection(top))
        recall = hits / max(1, len(expected))
        scores.append(recall)
        if recall == 0: misses.append(case["id"])
        print(f"{case['id']}: source recall@{args.top_k}={recall:.2f}; expected={len(expected)}; found={hits}; top={top[:3]}")
    avg = sum(scores) / len(scores) if scores else 0.0
    zero = len(misses)
    print(f"\nCases: {len(scores)}  Mean source recall@{args.top_k}: {avg:.3f}  zero-hit cases: {zero}")
    if misses: print("Zero-hit cases: " + ", ".join(misses))
    return 1 if not scores or (args.fail_on_zero_hits and zero > len(scores) * 0.25) else 0

if __name__ == "__main__":
    raise SystemExit(main())
