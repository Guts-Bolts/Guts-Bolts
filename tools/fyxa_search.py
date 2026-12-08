"""Fyxa's word search, the same as src/editor/FyxaSearch.cpp (keep the two in step).

Word families ("saving" -> "sav"), code names split ("RemoteEvent" -> remote + event),
extra words from assets/fyxa/knowledge/synonyms.txt, and BM25 scoring.
"""
from __future__ import annotations

import math
import re

STOP = {"a", "an", "and", "are", "as", "at", "be", "but", "by", "can", "do", "does", "for", "from", "how", "i", "if",
        "in", "is", "it", "its", "me", "my", "of", "on", "or", "our", "please", "should", "so", "that", "the", "then",
        "this", "to", "us", "we", "what", "when", "where", "which", "who", "why", "will", "with", "would", "you", "your"}
_PARTS = re.compile(r"[A-Z]+(?=[A-Z][a-z])|[A-Z]?[a-z]+|[A-Z]+|[0-9]+")


def stem(w: str) -> str:
    if len(w) > 4 and w.endswith("ies"):
        w = w[:-3] + "y"
    elif w.endswith("sses"):
        w = w[:-2]
    elif len(w) > 3 and w.endswith("s") and not w.endswith(("ss", "us", "is")):
        w = w[:-1]
    cut = False
    if len(w) > 5 and w.endswith("ing"):
        w, cut = w[:-3], True
    elif len(w) > 4 and w.endswith("ed"):
        w, cut = w[:-2], True
    if cut and len(w) > 2 and w[-1] == w[-2] and w[-1] not in "aeiouls":
        w = w[:-1]
    if len(w) > 3 and w.endswith("e"):
        w = w[:-1]
    return w


def words(text: str) -> list[str]:
    out: list[str] = []
    for token in re.findall(r"[A-Za-z0-9]+", text):
        parts = _PARTS.findall(token)
        for w in [token] + (parts if len(parts) > 1 else []):
            w = w.lower()
            if len(w) > 1 and w not in STOP:
                out.append(stem(w))
    return out


def load_synonyms(text: str) -> dict[str, list[str]]:
    table: dict[str, list[str]] = {}
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("#") or ":" not in line:
            continue
        keys, extra = line.split(":", 1)
        extra_words = words(extra)
        for key in keys.split(","):
            key_words = words(key)
            if len(key_words) != 1:
                continue
            bucket = table.setdefault(key_words[0], [])
            for w in extra_words:
                if w != key_words[0] and w not in bucket:
                    bucket.append(w)
    return table


class Index:
    def __init__(self) -> None:
        self.docs: list[tuple[dict[str, int], float, float]] = []
        self.df: dict[str, int] = {}
        self.total = 0.0

    def add(self, text: str, title: str, boost: float = 1.0) -> None:
        body = words(text)
        tf: dict[str, int] = {}
        for w in body:
            tf[w] = tf.get(w, 0) + 1
        for w in set(words(title)):
            tf[w] = tf.get(w, 0) + 3
        length = max(1.0, float(len(body)))
        self.docs.append((tf, length, boost))
        for w in tf:
            self.df[w] = self.df.get(w, 0) + 1
        self.total += length

    def rank(self, query: str, limit: int, synonyms: dict[str, list[str]] | None = None) -> list[tuple[int, float]]:
        base = list(dict.fromkeys(words(query)))
        if not self.docs or not base or limit <= 0:
            return []
        terms = {w: 1.0 for w in base}
        for w in base:
            for e in (synonyms or {}).get(w, []):
                terms.setdefault(e, 0.4)
        n = len(self.docs)
        average = self.total / n
        out = []
        for i, (tf, length, boost) in enumerate(self.docs):
            score, matched = 0.0, 0
            for term, weight in terms.items():
                f = tf.get(term)
                if not f:
                    continue
                df = self.df[term]
                idf = math.log(1 + (n - df + 0.5) / (df + 0.5))
                score += weight * idf * f * 2.2 / (f + 1.2 * (0.25 + 0.75 * length / average))
                if weight == 1.0:
                    matched += 1
            if score > 0:
                out.append((i, score * boost * (0.5 + 0.5 * matched / len(base))))
        out.sort(key=lambda row: row[1], reverse=True)
        return out[:limit]


MATCH_MIN_SCORE, MATCH_LEAD = 4.0, 1.1  # the same as FyxaSkills::match


def match_guide(request: str, guides: dict[str, str]) -> str:
    """The guide name that clearly fits a request, or "" (like FyxaSkills::match). guides: {name: Markdown}."""
    if len(words(request)) < 2:
        return ""
    index, names = Index(), []
    for name, text in sorted(guides.items()):
        first = next((line.strip().lstrip("# ") for line in text.splitlines() if line.strip()), "")[:200]
        index.add(text, f"{name} {first}")
        names.append(name)
    ranked = index.rank(request, 2)
    if not ranked or ranked[0][1] < MATCH_MIN_SCORE:
        return ""
    if len(ranked) > 1 and ranked[0][1] < ranked[1][1] * MATCH_LEAD:
        return ""
    return names[ranked[0][0]]
