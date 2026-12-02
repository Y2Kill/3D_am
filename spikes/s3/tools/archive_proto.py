"""S3 prototype: one code page per archive instead of a guess per name.

Not product code. Shows whether an archive-level vote over all non-flag names,
with strict multi-byte decoding as a hard filter and a plausibility score,
fixes the per-name failures measured by synth_eval.py.

Rules:
1. If every non-ASCII name without bit 11 is strict UTF-8 -> utf-8 (exact).
2. Otherwise every such name is legacy; candidates that fail strict decoding of
   any name are rejected (strong signal for GBK/CP932/CP949).
3. Remaining candidates are scored: share of non-ASCII characters that are
   letters of one script, plus a Russian letter-frequency log-likelihood to
   separate CP866 from CP1251, and a penalty for box drawing / symbols.
4. Margin between best and second best -> confidence; low margin -> ask.

Usage: python -X utf8 -I archive_proto.py <out.json>
"""
import collections
import json
import math
import sys
import unicodedata

sys.path.insert(0, __file__.rsplit("\\", 1)[0].rsplit("/", 1)[0])
from synth_eval import archives  # noqa: E402

ASK_MARGIN = 0.05
CANDIDATES = ["cp866", "cp1251", "cp437", "cp850", "gbk", "cp932", "cp949"]
# Approximate Russian letter frequencies (per mille), lower case.
RU_FREQ = dict(zip("оеаинтсрвлкмдпуяыьгзбчйхжшюцщэфъё",
                   [110, 85, 80, 74, 67, 63, 55, 47, 45, 44, 35, 32, 30, 28, 26, 20, 19, 17, 17, 16, 16, 14,
                    12, 10, 9, 7, 6, 5, 4, 3, 3, 0.4, 0.4]))


def script(ch):
    name = unicodedata.name(ch, "")
    if not name:
        return "unassigned"
    for s in ("CYRILLIC", "CJK", "HIRAGANA", "KATAKANA", "HANGUL", "LATIN", "GREEK"):
        if name.startswith(s):
            return {"HIRAGANA": "KANA", "KATAKANA": "KANA"}.get(s, s)
    return "other"


def mixed_words(texts):
    # A word mixing ASCII Latin letters with Cyrillic/CJK is implausible:
    # "Cafв" is CP437 "Café" read as CP866.
    bad = total = 0
    for t in texts:
        word = []
        for c in t + " ":
            if c.isalpha():
                word.append(c)
                continue
            if word and any(ord(x) >= 0x80 for x in word):
                total += 1
                kinds = {"ascii" if ord(x) < 0x80 else script(x) for x in word}
                kinds.discard("LATIN")  # accented Latin mixes with ASCII naturally
                if "ascii" in kinds and len(kinds) > 1:
                    bad += 1
            word = []
    return bad / total if total else 0.0


def rare_han(texts, cand):
    # GBK extension characters (outside GB2312) are rare in real names; CP932
    # bytes read as GBK land there often.
    han = [c for t in texts for c in t if script(c) == "CJK"]
    if not han or cand != "gbk":
        return 0.0
    rare = 0
    for c in han:
        try:
            c.encode("gb2312")
        except UnicodeEncodeError:
            rare += 1
    return rare / len(han)


def score(texts, cand=""):
    chars = [c for t in texts for c in t if ord(c) >= 0x80]
    if not chars:
        return 0.0
    scripts = collections.Counter(script(c) for c in chars)
    letters = sum(v for k, v in scripts.items() if k not in ("other", "unassigned"))
    families = collections.Counter()
    for k, v in scripts.items():
        if k not in ("other", "unassigned"):
            families["JA" if k in ("CJK", "KANA") and scripts.get("KANA") else k] += v
    dominant = max(families.values(), default=0)  # Japanese mixes kana with kanji
    s = dominant / len(chars) - 0.5 * (len(chars) - letters) / len(chars)
    cyr = [c.lower() for c in chars if script(c) == "CYRILLIC"]
    if cyr and len(cyr) == len(chars):
        ll = sum(math.log((RU_FREQ.get(c, 0.2) + 0.1) / 1000) for c in cyr) / len(cyr)
        s += 0.05 * (ll + 5)  # mean log-probability, shifted to stay small
    s -= 0.5 * mixed_words(texts) + 0.5 * rare_han(texts, cand) + 0.5 * accent_density(texts)
    return s


def accent_density(texts):
    # Real Western names carry few diacritics per word; multi-byte CJK read as
    # CP437/CP850 yields words made mostly of accented letters ("âtâBâMâàâA").
    dense = total = 0
    for t in texts:
        for word in "".join(c if c.isalpha() else " " for c in t).split():
            accented = sum(1 for c in word if ord(c) >= 0x80 and script(c) == "LATIN")
            if accented:
                total += 1
                dense += accented / len(word) > 0.34
    return dense / total if total else 0.0


def decide(raws):
    nonascii = [r for r in raws if any(b >= 0x80 for b in r)]
    if not nonascii:
        return "ascii", 1.0, []
    if all(_utf8(r) for r in nonascii):
        return "utf-8", 1.0, []
    scored = []
    for cand in CANDIDATES:
        try:
            texts = [r.decode(cand) for r in nonascii]
        except UnicodeDecodeError:
            continue
        scored.append((score(texts, cand), cand, tuple(texts)))
    scored.sort(key=lambda x: x[0], reverse=True)
    if not scored:
        return "unknown", 0.0, []
    # Candidates that decode to the same text (CP437/CP850 on common accents)
    # are one answer; the margin is measured against a different text.
    rival = next((s for s in scored[1:] if s[2] != scored[0][2]), None)
    margin = scored[0][0] - (rival[0] if rival else -1)
    return scored[0][1], margin, [(s, c) for s, c, _ in scored[:3]]


def _utf8(b):
    try:
        b.decode("utf-8")
        return True
    except UnicodeDecodeError:
        return False


def main(out):
    per = collections.defaultdict(collections.Counter)
    examples = collections.defaultdict(list)
    for lang, enc, idx, names in archives():
        raws = [n.encode(enc) for n in names]
        cp, margin, top = decide(raws)
        key = f"{lang}/{enc}"
        decoded = [r.decode(cp) if cp not in ("ascii", "utf-8", "unknown") else r.decode("utf-8", "replace") for r in raws]
        ok = sum(d == n for d, n in zip(decoded, names)) == len(names)
        outcome = "ask" if margin < ASK_MARGIN else "correct" if ok else "wrong"
        per[key]["archives"] += 1
        per[key][outcome] += 1
        per[key][f"as:{cp}"] += 1
        if outcome != "correct" and len(examples[key]) < 2:
            examples[key].append({"outcome": outcome, "chosen": cp, "margin": round(margin, 3),
                                  "top": [(round(s, 3), c) for s, c in top]})
    summary = {k: dict(v, examples=examples[k]) for k, v in per.items()}
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        json.dump(summary, f, ensure_ascii=False, indent=1)
    for k, v in per.items():
        print(f"{k:10} archives {v['archives']:2}: correct {v['correct']:2}, ask {v['ask']:2}, WRONG {v['wrong']:2}  "
              + str({a[3:]: b for a, b in v.items() if a.startswith('as:')}))


if __name__ == "__main__":
    main(sys.argv[1])
