"""S3: held-out check of archive_proto.py and the product per-name heuristic.

Words below were not used while tuning the prototype. Archives of 1, 3 and 12
names show how confidence degrades with fewer names.

Usage: python -X utf8 -I holdout.py <harness> [--wsl]
"""
import collections
import subprocess
import sys

sys.path.insert(0, __file__.rsplit("\\", 1)[0].rsplit("/", 1)[0])
import archive_proto as ap  # noqa: E402

HOLD = {
    "ru": (["Вампирша", "Русалка", "Медведь", "Гном", "Орк", "Пила", "Топор", "Корона", "Цепь", "Лодка",
            "Замок", "Башня", "Колесо", "Пушка", "Лиса", "Волк", "Заяц", "Ворон", "Змея", "Паук"], ["cp866", "cp1251"]),
    "zh": (["吸血鬼", "美人鱼", "熊", "矮人", "兽人", "斧头", "王冠", "城堡", "塔", "狐狸", "狼", "兔子", "乌鸦", "蛇", "蜘蛛"], ["gbk"]),
    "ja": (["吸血鬼", "人魚", "クマ", "ドワーフ", "オーク", "斧", "王冠", "城", "塔", "キツネ", "オオカミ", "ウサギ", "カラス", "ヘビ", "クモ"], ["cp932"]),
    "ko": (["흡혈귀", "인어", "곰", "난쟁이", "오크", "도끼", "왕관", "성", "탑", "여우"], ["cp949"]),
    "west": (["Hexe", "Drache", "Löwe", "Bär", "Pingüino", "Mariée", "Sirène", "Fée", "Hôtel", "Ñandú"], ["cp437", "cp850"]),
}
PATS = ["{w}.stl", "{w}_base.stl", "{w}/{w2}.stl", "{w}.png"]


def gen(size):
    for lang, (words, encs) in HOLD.items():
        for enc in encs:
            for a in range(len(words)):
                names = [PATS[i % len(PATS)].format(w=words[(a + i) % len(words)], w2=words[(a + 2 * i + 1) % len(words)])
                         for i in range(size)]
                yield lang, enc, names


def product(harness, use_wsl, names_by_enc):
    rows = [(enc, n, n.encode(enc)) for enc, n in names_by_enc]
    cmd = ["wsl.exe", harness] if use_wsl else [harness]
    out = subprocess.run(cmd, input="".join(r[2].hex() + "\n" for r in rows), capture_output=True,
                         text=True, encoding="utf-8", check=True).stdout.splitlines()
    return [bytes.fromhex(line.split("\t")[3]).decode("utf-8", "replace") == n for (_, n, _), line in zip(rows, out)]


def main(harness, use_wsl):
    for size in (1, 3, 12):
        res = collections.defaultdict(collections.Counter)
        flat = []
        for lang, enc, names in gen(size):
            raws = [n.encode(enc) for n in names]
            cp, margin, _ = ap.decide(raws)
            ok = cp not in ("ascii", "utf-8", "unknown") and all(r.decode(cp) == n for r, n in zip(raws, names))
            outcome = "ask" if margin < ap.ASK_MARGIN else "correct" if ok else "wrong"
            res[f"{lang}/{enc}"][outcome] += 1
            flat += [(f"{lang}/{enc}", enc, n) for n in names]
        oks = product(harness, use_wsl, [(enc, n) for _, enc, n in flat])
        prod = collections.defaultdict(collections.Counter)
        for (key, _, _), ok in zip(flat, oks):
            prod[key]["names"] += 1
            prod[key]["correct"] += ok
        print(f"--- archive size {size}")
        for key, c in res.items():
            p = prod[key]
            print(f"  {key:10} proto: correct {c['correct']:2} ask {c['ask']:2} WRONG {c['wrong']:2} | product per-name correct {p['correct']}/{p['names']}")


if __name__ == "__main__":
    main(sys.argv[1], "--wsl" in sys.argv)
