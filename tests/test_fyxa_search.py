#!/usr/bin/env python3
"""Fyxa's guides: every question in assets/fyxa/evals/guides.txt picks the right guide,
every guide is in the knowledge list, and the Python search matches the C++ one's rules.
Run: python3 tests/test_fyxa_search.py"""
from __future__ import annotations

import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from fyxa_search import Index, load_synonyms, match_guide, stem, words  # noqa: E402

GUIDES = {p.stem: p.read_text(encoding="utf-8") for p in (ROOT / "assets/fyxa/skills").glob("*.md")}


class FyxaSearchTests(unittest.TestCase):
    def test_word_families(self):
        self.assertEqual(stem("coins"), "coin")
        self.assertEqual(stem("saving"), stem("saved"))
        self.assertEqual(stem("saved"), stem("save"))
        self.assertEqual(stem("enemies"), "enemy")
        self.assertIn("event", words("RemoteEvent"))

    def test_synonyms(self):
        syn = load_synonyms((ROOT / "assets/fyxa/knowledge/synonyms.txt").read_text(encoding="utf-8"))
        index = Index()
        index.add("A leaderstats folder holds the numbers.", "leaderboard")
        index.add("Parts fall when unanchored.", "physics")
        self.assertEqual(index.rank("give money", 2), [])
        self.assertEqual(index.rank("give money", 2, syn)[0][0], 0)

    def test_guides_are_searchable(self):
        manifest = json.loads((ROOT / "assets/fyxa/knowledge/sources.json").read_text(encoding="utf-8"))
        listed = {s["path"] for s in manifest["sources"]}
        for name in GUIDES:
            self.assertIn(f"assets/fyxa/skills/{name}.md", listed, f"add {name}.md to sources.json")

    def test_guides_say_library(self):
        for name, text in GUIDES.items():
            self.assertNotIn("marketplace", text.lower(), f"{name}.md: say Library, not Marketplace")

    def test_right_guide_for_each_question(self):
        wrong = []
        for line in (ROOT / "assets/fyxa/evals/guides.txt").read_text(encoding="utf-8").splitlines():
            if not line.strip() or line.startswith("#") or " | " not in line:
                continue
            question, want = line.split(" | ", 1)
            got = match_guide(question, GUIDES) or "-"
            if got != want.strip():
                wrong.append(f"{question!r}: picked {got}, wanted {want}")
        self.assertEqual(wrong, [])


if __name__ == "__main__":
    unittest.main()
