"""Synthetic legacy-codepage file names: training sets and a held-out check.

The committed fixtures are generated from these lists; keep the order stable.
"""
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
