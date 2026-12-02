"""S3: evaluate the product name heuristic on synthetic legacy-codepage names.

Each "archive" is a folder of realistic 3D-model file names in one language,
encoded with one legacy code page, as an archiver without the UTF-8 flag would
store them. The harness (product source text_encoding.cpp) decodes every name;
a name is correct when the decoded UTF-8 equals the original text.

Usage: python -X utf8 -I synth_eval.py <harness> <out.json> [--wsl]
"""
import collections
import json
import subprocess
import sys

RU = [
    "Дракон", "Голова", "Тело", "Руки", "Ноги", "Подставка", "База", "Меч", "Щит", "Крылья",
    "Хвост", "Глаза", "Волосы", "Плащ", "Сапоги", "мир", "ухо", "нос", "рот", "лук", "Шлем",
    "Доспех", "Ведьма", "Эльфийка", "Рыцарь", "Чародей", "Демон", "Ангел", "Кошка", "Сова",
    "Поддержки", "без поддержек", "с поддержками", "финал", "черновик", "исправлено", "версия",
    "Масштаб 1-6", "Масштаб 1-10", "Инструкция", "Описание", "Превью", "Фото", "Сборка",
    "левая рука", "правая рука", "левая нога", "правая нога", "торс", "юбка", "ёлка", "Ёж",
    "Эскиз", "Юла", "Ящер", "Щука", "Цветок", "Чаша", "Шар", "Жезл",
]
RU_FILES = ["{w}.stl", "{w}_v2.stl", "{w} (копия).stl", "{w}/{w2}.stl", "Модели/{w}.obj", "{w}.lys", "{w}.png"]

ZH = [
    "武僧英雄", "微信图片", "头部", "身体", "左手", "右手", "底座", "支撑", "无支撑", "预支撑",
    "说明", "模型", "盔甲", "翅膀", "尾巴", "剑", "盾牌", "头发", "眼睛", "披风", "龙", "精灵",
    "女巫", "骑士", "恶魔", "天使", "猫", "猫头鹰", "版本", "最终版",
]
JA = [
    "フィギュア", "頭部", "胴体", "左腕", "右腕", "台座", "サポート", "サポートなし", "説明書", "モデル",
    "鎧", "翼", "尻尾", "剣", "盾", "髪", "目", "マント", "ドラゴン", "エルフ", "魔女", "騎士",
    "悪魔", "天使", "猫", "ふくろう", "完成版", "修正版", "パーツ", "組み立て",
]
KO = ["머리", "몸통", "왼팔", "오른팔", "받침대", "서포트", "설명서", "모델", "갑옷", "날개", "용", "엘프"]
WEST = [
    "Café", "Señorita", "Größe", "Pokémon", "Mädchen", "Kämpfer", "Schwert", "Élfe", "Déesse",
    "Niño", "Corazón", "Fräulein", "Übung", "Ölgemälde", "garçon", "naïve", "Château", "Façade",
]
ASIAN_FILES = ["{w}.stl", "{w}_v2.stl", "{w}/{w2}.stl", "{w}.png", "{w}-{w2}.obj"]
WEST_FILES = ["{w}.stl", "{w}_v2.stl", "{w}/{w2}.stl", "{w}.png"]

# (language, words, file patterns, encodings); the codec name is Python's.
SETS = [
    ("ru", RU, RU_FILES, ["cp866", "cp1251"]),
    ("zh", ZH, ASIAN_FILES, ["gbk"]),
    ("ja", JA, ASIAN_FILES, ["cp932"]),
    ("ko", KO, ASIAN_FILES, ["cp949"]),
    ("west", WEST, WEST_FILES, ["cp437", "cp850"]),
]
PER_ARCHIVE = 12


def archives():
    for lang, words, pats, encs in SETS:
        for enc in encs:
            for a in range(0, len(words), 3):
                names = []
                for i in range(PER_ARCHIVE):
                    w = words[(a + i) % len(words)]
                    w2 = words[(a + 2 * i + 1) % len(words)]
                    names.append(pats[i % len(pats)].format(w=w, w2=w2))
                yield lang, enc, a, names


def main(harness, out, use_wsl):
    rows = []
    for lang, enc, idx, names in archives():
        for n in names:
            rows.append((lang, enc, idx, n, n.encode(enc)))
    stdin = "".join(r[4].hex() + "\n" for r in rows)
    cmd = ["wsl.exe", harness] if use_wsl else [harness]
    res = subprocess.run(cmd, input=stdin, capture_output=True, text=True, encoding="utf-8", check=True)
    outs = res.stdout.splitlines()
    assert len(outs) == len(rows), (len(outs), len(rows))
    per = collections.defaultdict(lambda: collections.Counter())
    arch = collections.defaultdict(lambda: collections.defaultdict(list))
    examples = collections.defaultdict(list)
    for (lang, enc, idx, name, raw), line in zip(rows, outs):
        cp, conf, exact, hexed = line.split("\t")
        decoded = bytes.fromhex(hexed).decode("utf-8", "replace")
        ok = decoded == name
        key = f"{lang}/{enc}"
        per[key]["names"] += 1
        per[key]["correct"] += ok
        per[key]["exact_claimed"] += exact == "1"
        per[key][f"as:{cp}@{conf}"] += 1
        arch[key][idx].append(cp)
        if not ok and len(examples[key]) < 3:
            examples[key].append({"original": name, "decoded": decoded, "codepage": cp, "confidence": conf})
    summary = {}
    for key, c in per.items():
        mixed = sum(1 for cps in arch[key].values() if len(set(cps)) > 1)
        summary[key] = {
            "names": c["names"], "correct": c["correct"], "archives": len(arch[key]),
            "archives_with_mixed_guesses": mixed,
            "guesses": {k[3:]: v for k, v in c.items() if k.startswith("as:")},
            "exact_claimed": c["exact_claimed"], "wrong_examples": examples[key],
        }
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        json.dump(summary, f, ensure_ascii=False, indent=1)
    for key, s in summary.items():
        print(f"{key:10} correct {s['correct']:3}/{s['names']:3}  mixed archives {s['archives_with_mixed_guesses']}/{s['archives']}  {s['guesses']}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], "--wsl" in sys.argv)
