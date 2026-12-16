#!/usr/bin/env python3
"""Fixes distorted Russian/Cyrillic city names in data/world_map/cities.json & world_metadata.json.

Root cause of earlier glitches (Смулен, Белгарад, Лтава, Чарапавец, Иж, Ульск, Анжи, Чкалов,
Сталинск, Брежнев, Шывашар, Двинск, Вилнус, Плоскуров, Липеск...): sorting GeoNames alternatenames
by shortest length picked Belarusian/Ukrainian/Serbian/Turkic/historical nicknames instead of
standard modern Russian names.

This script cross-matches every city against GeoNames cities15000.txt using phonetic similarity
+ a comprehensive curated Russian dictionary, updating both cities.json and world_metadata.json.
"""

from __future__ import annotations

import json
import math
import re
from difflib import SequenceMatcher
from pathlib import Path

from process_world_geojson import CURATED_CITY_RU

WIDTH = 3840
HEIGHT = 1920
MAP_DATA = Path("tools/map_data/cities15000.txt")
CITIES_JSON = Path("data/world_map/cities.json")
META_JSON = Path("data/world_map/world_metadata.json")

PURE_RU_RE = re.compile(r"^[А-ЯЁ][А-ЯЁа-яё0-9\-\s\.]{1,42}$")

# Direct exact overrides by broken/alternate Cyrillic name -> official modern Russian name
DIRECT_RU_FIXES: dict[str, str] = {
    # Russia
    "Смулен": "Смоленск",
    "Белгарад": "Белгород",
    "Чарапавец": "Череповец",
    "Липес": "Липецк",
    "Липеск": "Липецк",
    "Иванов": "Иваново",
    "Твер": "Тверь",
    "Орел": "Орёл",
    "Тюмен": "Тюмень",
    "Запарожжа": "Запорожье",
    "Толиати": "Тольятти",
    "Иж": "Ижевск",
    "Ульск": "Ульяновск",
    "Анжи": "Махачкала",
    "Чкалов": "Оренбург",
    "Кемерава": "Кемерово",
    "Сталинск": "Новокузнецк",
    "Астрахан": "Астрахань",
    "Брежнев": "Набережные Челны",
    "Шывашар": "Чебоксары",
    "Ставропол": "Ставрополь",
    "Улан Уде": "Улан-Удэ",
    "Саран": "Саранск",
    "Волагда": "Вологда",
    "Тэрчкъалэ": "Владикавказ",
    "Соргыт": "Сургут",
    "Грозна": "Грозный",
    "Томбу": "Тамбов",
    "Петроской": "Петрозаводск",
    "Кастрама": "Кострома",
    "Брацк": "Братск",
    "Сиктивкар": "Сыктывкар",
    "Горловк": "Горловка",
    "Налчик": "Нальчик",
    "Анат Кама": "Нижнекамск",
    "Старий Оскол": "Старый Оскол",
    "Благовешенск": "Благовещенск",
    "Новгород": "Великий Новгород",
    "Шахти": "Шахты",
    "Рибинск": "Рыбинск",
    "Балакова": "Балаково",
    "Южносахалинск": "Южно-Сахалинск",
    "Енгельс": "Энгельс",
    "Петропавловск Камчатски": "Петропавловск-Камчатский",
    "Валгадонск": "Волгодонск",
    "Миас": "Миасс",
    "Новачаркаск": "Новочеркасск",
    "Наьсар": "Назрань",
    "Люберци": "Люберцы",
    "Каломна": "Коломна",
    "Норилск": "Норильск",
    "Королев": "Королёв",
    "Невиномиск": "Невинномысск",
    "Нартсанэ": "Кисловодск",
    "Мелекес": "Димитровград",
    "Бобрики": "Новомосковск",
    "Камишин": "Камышин",
    "Мурам": "Муром",
    "Хасав": "Хасавюрт",
    "Нефтекама": "Нефтекамск",
    "Черкеск": "Черкесск",
    "Арэхава-Зуева": "Орехово-Зуево",
    "Кизил": "Кызыл",
    "Щелково": "Щёлково",
    "Новокуйбишевск": "Новокуйбышевск",
    "Элст": "Элиста",
    "Киселевск": "Киселёвск",
    "Артем": "Артём",
    "Уква": "Ухта",
    "Ёмвош": "Ханты-Мансийск",
    "Совкар": "Йошкар-Ола",
    "Глаз": "Глазов",
    "Улала": "Горно-Алтайск",
    "Обдор": "Салехард",
    "Анадир": "Анадырь",
    "Ростов": "Ростов-на-Дону",
    "Царицино": "Царицыно",
    # Belarus
    "Гомел": "Гомель",
    "Гродна": "Гродно",
    "Могилев": "Могилёв",
    "Бабруйск": "Бобруйск",
    "Мазыр": "Мозырь",
    # Ukraine
    "Харков": "Харьков",
    "Лвов": "Львов",
    "Адэса": "Одесса",
    "Криви Рог": "Кривой Рог",
    "Лтава": "Полтава",
    "Плоскуров": "Хмельницкий",
    "Чаркасы": "Черкассы",
    "Чернивци": "Черновцы",
    "Суми": "Сумы",
    "Крамянчуг": "Кременчуг",
    "Кирово": "Кропивницкий",
    "Била Церква": "Белая Церковь",
    "Ужгарад": "Ужгород",
    "Бравары": "Бровары",
    "Каменец-Подолски": "Каменец-Подольский",
    "Салтивский": "Салтовский",
    "Дарниця": "Дарница",
    "Днипровский": "Днепровский",
    "Шевченкивский": "Шевченковский",
    "Кийвский": "Киевский",
    "Печерськ": "Печерск",
    # Kazakhstan
    "Чымкен": "Шымкент",
    "Карганда": "Караганда",
    "Перовск": "Кызылорда",
    "Орал": "Уральск",
    "Атирау": "Атырау",
    "Петропавл": "Петропавловск",
    "Екибастуз": "Экибастуз",
    "Талдикорган": "Талдыкорган",
    "Ленинск": "Байконур",
    # Baltics & Moldova
    "Вилнус": "Вильнюс",
    "Клаипеда": "Клайпеда",
    "Телшяй": "Тельшяй",
    "Двинск": "Даугавпилс",
    "Либава": "Лиепая",
    "Вентспил": "Вентспилс",
    "Саласпил": "Саласпилс",
    "Тукум": "Тукумс",
    "Сесис": "Цесис",
    "Талин": "Таллин",
    "Вилянди": "Вильянди",
    "Кишинев": "Кишинёв",
    "Тираспол": "Тирасполь",
    "Белци": "Бельцы",
    "Бендер": "Бендеры",
    "Унген": "Унгены",
    "Камрат": "Комрат",
    "Флорешт": "Флорешты",
    # Poland
    "Лодз": "Лодзь",
    "Познан": "Познань",
    "Гданск": "Гданьск",
    "Лублин": "Люблин",
    "Бидгощ": "Быдгощ",
    "Беласток": "Белосток",
    "Катовица": "Катовице",
    "Гдиня": "Гдыня",
    "Чанстахова": "Ченстохова",
    "Сасновец": "Сосновец",
    "Радам": "Радом",
    "Торун": "Торунь",
    "Келце": "Кельце",
    "Битом": "Бытом",
    "Олштин": "Ольштын",
    "Аполе": "Ополе",
    "Елблаг": "Эльблонг",
    "Рибник": "Рыбник",
    "Тарнов": "Тарнув",
    "Гожов Велкополски": "Гожув-Велькопольски",
    "Хожов": "Хожув",
    # Finland
    "Еспо": "Эспоо",
    "Ванта": "Вантаа",
    "Овлу": "Оулу",
    "Ёэнсу": "Йоэнсуу",
    "Коввола": "Коувола",
    "Лапенранта": "Лаппеэнранта",
    "Васа": "Вааса",
    "Хеменлина": "Хямеэнлинна",
    "Кокола": "Коккола",
    "Каяни": "Каяани",
    # Caucasus & Central Asia
    "Ганжа": "Гянджа",
    "Нахчивон": "Нахичевань",
    "Ланкаран": "Ленкорань",
    "Сирван": "Ширван",
    "Ащарак": "Аштарак",
    "Камо": "Гавар",
    "Харгол": "Каракол",
    "Хужант": "Худжанд",
    "Дасогуз": "Дашогуз",
    "Мари": "Мары",
    "Небит-Даг": "Балканабат",
    "Самаркан": "Самарканд",
    "Букар": "Бухара",
    "Кокон": "Коканд",
    "Жызак": "Джизак",
    "Урганч": "Ургенч",
    "Шахрисаб": "Шахрисабз",
    "Алмалик": "Алмалык",
    "Chilanzar": "Чиланзар",
    "Sergeli": "Сергели",
}

# Curated English -> Russian official names
CURATED_EN_RU: dict[str, str] = {
    "Smolensk": "Смоленск",
    "Belgorod": "Белгород",
    "Cherepovets": "Череповец",
    "Poltava": "Полтава",
    "Khmelnytskyi": "Хмельницкий",
    "Lipetsk": "Липецк",
    "Ivanovo": "Иваново",
    "Tver": "Тверь",
    "Oryol": "Орёл",
    "Orel": "Орёл",
    "Tyumen": "Тюмень",
    "Zaporizhzhia": "Запорожье",
    "Tolyatti": "Тольятти",
    "Izhevsk": "Ижевск",
    "Ulyanovsk": "Ульяновск",
    "Makhachkala": "Махачкала",
    "Orenburg": "Оренбург",
    "Kemerovo": "Кемерово",
    "Novokuznetsk": "Новокузнецк",
    "Astrakhan": "Астрахань",
    "Naberezhnye Chelny": "Набережные Челны",
    "Cheboksary": "Чебоксары",
    "Stavropol": "Ставрополь",
    "Ulan-Ude": "Улан-Удэ",
    "Saransk": "Саранск",
    "Vologda": "Вологда",
    "Vladikavkaz": "Владикавказ",
    "Surgut": "Сургут",
    "Groznyy": "Грозный",
    "Grozny": "Грозный",
    "Tambov": "Тамбов",
    "Petrozavodsk": "Петрозаводск",
    "Kostroma": "Кострома",
    "Bratsk": "Братск",
    "Syktyvkar": "Сыктывкар",
    "Horlivka": "Горловка",
    "Nalchik": "Нальчик",
    "Nizhnekamsk": "Нижнекамск",
    "Staryy Oskol": "Старый Оскол",
    "Blagoveshchensk": "Благовещенск",
    "Velikiy Novgorod": "Великий Новгород",
    "Shakhty": "Шахты",
    "Rybinsk": "Рыбинск",
    "Balakovo": "Балаково",
    "Yuzhno-Sakhalinsk": "Южно-Сахалинск",
    "Engels": "Энгельс",
    "Petropavlovsk-Kamchatsky": "Петропавловск-Камчатский",
    "Volgodonsk": "Волгодонск",
    "Miass": "Миасс",
    "Novocherkassk": "Новочеркасск",
    "Nazran": "Назрань",
    "Lyubertsy": "Люберцы",
    "Kolomna": "Коломна",
    "Norilsk": "Норильск",
    "Korolev": "Королёв",
    "Nevinnomyssk": "Невинномысск",
    "Kislovodsk": "Кисловодск",
    "Dimitrovgrad": "Димитровград",
    "Novomoskovsk": "Новомосковск",
    "Kamyshin": "Камышин",
    "Murom": "Муром",
    "Khasavyurt": "Хасавюрт",
    "Neftekamsk": "Нефтекамск",
    "Cherkessk": "Черкесск",
    "Orekhovo-Zuyevo": "Орехово-Зуево",
    "Kyzyl": "Кызыл",
    "Shchyolkovo": "Щёлково",
    "Novokuybyshevsk": "Новокуйбышевск",
    "Elista": "Элиста",
    "Kiselevsk": "Киселёвск",
    "Artyom": "Артём",
    "Ukhta": "Ухта",
    "Khanty-Mansiysk": "Ханты-Мансийск",
    "Glazov": "Глазов",
    "Gorno-Altaysk": "Горно-Алтайск",
    "Salekhard": "Салехард",
    "Anadyr": "Анадырь",
    "Gomel": "Гомель",
    "Hrodna": "Гродно",
    "Mahilyow": "Могилёв",
    "Babruysk": "Бобруйск",
    "Mazyr": "Мозырь",
    "Kharkiv": "Харьков",
    "Lviv": "Львов",
    "Odesa": "Одесса",
    "Odessa": "Одесса",
    "Kryvyi Rih": "Кривой Рог",
    "Cherkasy": "Черкассы",
    "Chernivtsi": "Черновцы",
    "Sumy": "Сумы",
    "Kremenchuk": "Кременчуг",
    "Kropyvnytskyi": "Кропивницкий",
    "Bila Tserkva": "Белая Церковь",
    "Uzhhorod": "Ужгород",
    "Brovary": "Бровары",
    "Kamianets-Podilskyi": "Каменец-Подольский",
    "Vilnius": "Вильнюс",
    "Klaipeda": "Клайпеда",
    "Daugavpils": "Даугавпилс",
    "Liepaja": "Лиепая",
    "Ventspils": "Вентспилс",
    "Tallinn": "Таллин",
    "Chisinau": "Кишинёв",
    "Tiraspol": "Тирасполь",
    "Shymkent": "Шымкент",
    "Karagandy": "Караганда",
    "Kyzylorda": "Кызылорда",
    "Oral": "Уральск",
    "Atyrau": "Атырау",
    "Petropavl": "Петропавловск",
    "Taldykorgan": "Талдыкорган",
    "Lodz": "Лодзь",
    "Poznan": "Познань",
    "Gdansk": "Гданьск",
    "Lublin": "Люблин",
    "Bydgoszcz": "Быдгощ",
    "Bialystok": "Белосток",
    "Katowice": "Катовице",
    "Gdynia": "Гдыня",
    "Czestochowa": "Ченстохова",
    "Olsztyn": "Ольштын",
    "Opole": "Ополе",
    "Torun": "Торунь",
    "Kielce": "Кельце",
    "Espoo": "Эспоо",
    "Vantaa": "Вантаа",
    "Oulu": "Оулу",
    "Joensuu": "Йоэнсуу",
    "Kouvola": "Коувола",
    "Lappeenranta": "Лаппеэнранта",
    "Vaasa": "Вааса",
    "Samarkand": "Самарканд",
    "Bukhara": "Бухара",
    "Kokand": "Коканд",
    "Ganja": "Гянджа",
    "Nakhchivan": "Нахичевань",
    "Khujand": "Худжанд",
    "Dashoguz": "Дашогуз",
    "Mary": "Мары",
}
CURATED_EN_RU.update(CURATED_CITY_RU)
PROTECTED_RU_NAMES: set[str] = set(CURATED_EN_RU.values()) | set(DIRECT_RU_FIXES.values())

RU_TO_LAT = {
    "а": "a", "б": "b", "в": "v", "г": "g", "д": "d", "е": "e", "ё": "e",
    "ж": "zh", "з": "z", "и": "i", "й": "y", "к": "k", "л": "l", "м": "m",
    "н": "n", "о": "o", "п": "p", "р": "r", "с": "s", "т": "t", "у": "u",
    "ф": "f", "х": "kh", "ц": "ts", "ч": "ch", "ш": "sh", "щ": "shch",
    "ъ": "", "ы": "y", "ь": "", "э": "e", "ю": "yu", "я": "ya",
}


def translit_ru(s: str) -> str:
    out = []
    for ch in s.lower():
        out.append(RU_TO_LAT.get(ch, ch))
    return "".join(out)


def pick_best_russian_name(en_name: str, alt_names_str: str) -> str:
    if en_name in CURATED_EN_RU:
        return CURATED_EN_RU[en_name]
    if not alt_names_str:
        return en_name
    cands = [a.strip() for a in alt_names_str.split(",") if PURE_RU_RE.match(a.strip())]
    if not cands:
        return en_name
    # Deduplicate preserving order
    seen = set()
    uniq = []
    for c in cands:
        if c not in seen:
            seen.add(c)
            uniq.append(c)

    en_norm = en_name.lower().replace("-", " ").replace("'", "")
    best_score = -1e9
    best_name = uniq[0]
    for cand in uniq:
        if cand in DIRECT_RU_FIXES:
            # Skip known bad/nicknamed alternate if better exists
            score = -50.0
        else:
            lat = translit_ru(cand).replace("-", " ")
            sim = SequenceMatcher(None, en_norm, lat).ratio()
            score = sim * 100.0
            # Penalize very short nicknames/abbreviations compared to English name
            if len(cand) < len(en_name) * 0.55:
                score -= 28.0
            # Penalize non-Russian Belarusian/Serbian endings where Russian uses -ск/-о/-ь/-ий
            if cand.endswith(("ава", "арад", "авец")):
                score -= 18.0
            # Prefer Russian soft sign / standard endings over stripped Serbian variants
            if en_norm.endswith("sk") and cand.endswith("ск"):
                score += 12.0
            if en_norm.endswith("grad") and cand.endswith("град"):
                score += 12.0
            if en_norm.endswith("gorod") and cand.endswith("город"):
                score += 12.0
            if en_norm.endswith("ov") and cand.endswith("ов"):
                score += 8.0
            if en_norm.endswith("ovo") and cand.endswith("ово"):
                score += 10.0
            if en_norm.endswith("y") and cand.endswith(("ы", "ий", "ый")):
                score += 5.0
            if "ь" in cand or "ё" in cand:
                score += 4.5
            # Avoid parenthetical or bureaucratic suffixes
            if "район" in cand.lower() or "область" in cand.lower() or "город " in cand.lower():
                score -= 22.0
        if score > best_score:
            best_score = score
            best_name = cand
    return DIRECT_RU_FIXES.get(best_name, best_name)


def lonlat_to_px(lon: float, lat: float) -> tuple[float, float]:
    x = (lon + 180.0) / 360.0 * WIDTH
    lat_c = max(-60.0, min(82.0, lat))
    y = (82.0 - lat_c) / 142.0 * HEIGHT
    return (max(0.0, min(WIDTH - 1.0, x)), max(0.0, min(HEIGHT - 1.0, y)))


def main() -> None:
    # 1. Build spatial index from GeoNames cities15000.txt if available
    geo_by_cell: dict[tuple[int, int], list[tuple[float, float, int, str, str]]] = {}
    if MAP_DATA.exists():
        with MAP_DATA.open("r", encoding="utf-8", errors="ignore") as f:
            for line in f:
                parts = line.rstrip("\n").split("\t")
                if len(parts) < 15:
                    continue
                try:
                    lat = float(parts[4])
                    lon = float(parts[5])
                    pop = int(parts[14]) if parts[14].isdigit() else 0
                except ValueError:
                    continue
                px, py = lonlat_to_px(lon, lat)
                en_name = parts[1].strip()
                alt_names = parts[3].strip()
                key = (int(px // 4), int(py // 4))
                geo_by_cell.setdefault(key, []).append((px, py, pop, en_name, alt_names))

    # 2. Fix data/world_map/cities.json
    cities = json.loads(CITIES_JSON.read_text(encoding="utf-8"))
    names: list[str] = cities["names"]
    xs: list[float] = cities["x"]
    ys: list[float] = cities["y"]
    pops: list[int] = cities["pop"]
    cids: list[int] = cities["cid"]

    # Map old -> fixed for regions synchronization
    fixed_count = 0
    for i in range(cities["count"]):
        old = names[i]
        new_nm = old

        # First check exact curated bad-name table; never touch already-protected Russian names!
        if old in PROTECTED_RU_NAMES:
            new_nm = old
        elif old in DIRECT_RU_FIXES:
            new_nm = DIRECT_RU_FIXES[old]
        elif geo_by_cell:
            px, py, pop = xs[i], ys[i], pops[i]
            bx, by = int(px // 4), int(py // 4)
            best_match = None
            best_dist = 4.0
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    for gx, gy, gpop, gen, galt in geo_by_cell.get((bx + dx, by + dy), ()):
                        if abs(gpop - pop) > max(500, pop * 0.05):
                            continue
                        d = math.hypot(gx - px, gy - py)
                        if d < best_dist:
                            best_dist = d
                            best_match = (gen, galt)
            if best_match is not None:
                gen, galt = best_match
                if gen in CURATED_EN_RU:
                    new_nm = CURATED_EN_RU[gen]
                elif cids[i] in (1, 4, 5, 6, 10, 29, 45, 51, 93, 100, 130, 142, 144, 148, 214, 215, 224):
                    # Only replace if existing name looks suspicious (non-Cyrillic, missing soft sign vs twin, or too short)
                    cand = pick_best_russian_name(gen, galt)
                    if cand != old and (
                        not PURE_RU_RE.match(old)
                        or cand == old + "ь"
                        or cand == old + "ск"
                        or len(old) < len(gen) * 0.62
                    ):
                        new_nm = cand

        # Avoid renaming Rostov-Veliky if small pop, only Rostov-na-Donu (>500k)
        if old == "Ростов" and pops[i] < 500000:
            new_nm = "Ростов"

        if new_nm != old:
            names[i] = new_nm
            fixed_count += 1

    CITIES_JSON.write_text(json.dumps(cities, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")

    # 3. Also fix region city names & country capitals in world_metadata.json
    meta = json.loads(META_JSON.read_text(encoding="utf-8"))
    meta_fixed = 0
    for r in meta.get("regions", []):
        rc = str(r.get("city", ""))
        if rc in DIRECT_RU_FIXES and not (rc == "Ростов" and int(r.get("population", 0)) < 500000):
            r["city"] = DIRECT_RU_FIXES[rc]
            meta_fixed += 1
        elif rc in CURATED_EN_RU:
            r["city"] = CURATED_EN_RU[rc]
            meta_fixed += 1
        # Also match by closest major city in cities.json for CIS regions
        if int(r.get("country_id", 0)) in (1, 4, 5, 6, 10, 29, 45, 51, 93, 100, 130, 142, 144, 148, 214, 215, 224):
            rx, ry = float(r.get("x", 0.0)), float(r.get("y", 0.0))
            for i in range(cities["count"]):
                if cids[i] == int(r["country_id"]) and abs(xs[i] - rx) < 1.5 and abs(ys[i] - ry) < 1.5:
                    if names[i] != r["city"]:
                        r["city"] = names[i]
                        meta_fixed += 1
                    break

    for c in meta.get("countries", []):
        cap = str(c.get("capital", ""))
        if cap in DIRECT_RU_FIXES:
            c["capital"] = DIRECT_RU_FIXES[cap]
            meta_fixed += 1
        elif cap in CURATED_EN_RU:
            c["capital"] = CURATED_EN_RU[cap]
            meta_fixed += 1

    META_JSON.write_text(json.dumps(meta, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
    print(f"Fixed {fixed_count} city names in cities.json and {meta_fixed} region/capital names in world_metadata.json.")


if __name__ == "__main__":
    main()
