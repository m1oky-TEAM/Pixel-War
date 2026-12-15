#!/usr/bin/env python3
"""
Pixel-War World Map Baker (Yandex Maps API / Geocoder + Natural Earth GeoJSON + Russian Cartographic Standards).
Bakes high-resolution offline map layers for instant zero-API-limit 60 FPS gameplay & ENet multiplayer:
  - assets/maps/modern_world/ownership_init.png  (1024x512 RGB16 country ID)
  - assets/maps/modern_world/regions.png         (1024x512 RGB16 region/oblast/state ID)
  - assets/maps/modern_world/terrain.png         (1024x512 RGB pixel-art relief + A terrain enum)
  - assets/maps/modern_world/borders_baked.png   (1024x512 crisp national & admin-1 border overlay)
  - assets/maps/modern_world/world_metadata.json (countries, exact 2026 populations, cities, regions, alliances)
"""

import argparse
import json
import math
import os
import urllib.parse
import urllib.request
from pathlib import Path
from PIL import Image, ImageDraw

WIDTH = 1024
HEIGHT = 512

GEOJSON_URL = "https://raw.githubusercontent.com/nvkelso/natural-earth-vector/master/geojson/ne_110m_admin_0_countries.geojson"
GEOJSON_CACHE = Path("tools/ne_110m_admin_0_countries.geojson")
OUT_DIR = Path("assets/maps/modern_world")


def lonlat_to_px(lon: float, lat: float) -> tuple[float, float]:
    # Equirectangular projection cropped to playable latitudes [-60, +82]
    x = (lon + 180.0) / 360.0 * WIDTH
    lat_clamped = max(-60.0, min(82.0, lat))
    y = (82.0 - lat_clamped) / 142.0 * HEIGHT
    return (max(0.0, min(WIDTH - 1.0, x)), max(0.0, min(HEIGHT - 1.0, y)))


def geocode_city_yandex(city_query: str, api_key: str) -> tuple[float, float] | None:
    """Optional live Yandex Maps Geocoder API lookup (ru_RU cartographic standard)."""
    if not api_key:
        return None
    params = urllib.parse.urlencode({
        "apikey": api_key,
        "geocode": city_query,
        "format": "json",
        "lang": "ru_RU",
        "results": "1",
    })
    url = f"https://geocode-maps.yandex.ru/1.x/?{params}"
    try:
        req = urllib.request.Request(url, headers={"User-Agent": "PixelWarMapBaker/1.0"})
        with urllib.request.urlopen(req, timeout=6) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        members = data["response"]["GeoObjectCollection"]["featureMember"]
        if not members:
            return None
        pos_str = members[0]["GeoObject"]["Point"]["pos"]
        lon_s, lat_s = pos_str.split()
        return (float(lon_s), float(lat_s))
    except Exception:
        return None


# Curated major countries with accurate 2026 Russian-standard metadata, flags, ideologies, GDP, AI personalities
COUNTRY_DEFS = [
    # id, iso, name, capital, leader, currency_name, currency_code, color, flag_layout, c1, c2, c3, emblem, gov, ai, gdp, alliance_id, starting_techs
    (1, "RUS", "Россия", "Москва", "Президент РФ", "Российский рубль", "RUB", "#2E8B57", "h_tri", "#FFFFFF", "#0039A6", "#D52B1E", "eagle", "authoritarian", "defender", 2240, 1, ["ind_1", "inf_1", "arm_1", "arm_2", "air_1", "fort_1"]),
    (2, "USA", "США", "Вашингтон", "Президент США", "Доллар США", "USD", "#2E6FD9", "canton", "#B22234", "#FFFFFF", "#3C3B6E", "star", "democracy", "bloc_builder", 28500, 2, ["ind_1", "elec_1", "arm_1", "arm_2", "air_1", "air_2", "nav_1"]),
    (3, "CHN", "Китай", "Пекин", "Председатель КНР", "Юань", "CNY", "#D9383A", "canton", "#DE2910", "#DE2910", "#FFDE00", "star", "communism", "tech_rusher", 18500, 0, ["ind_1", "ind_2", "elec_1", "arm_1", "arm_2", "air_1", "nav_1"]),
    (4, "BLR", "Беларусь", "Минск", "Президент РБ", "Белорусский рубль", "BYN", "#38A169", "bicolor", "#C8313E", "#4AA657", "#FFFFFF", "shield", "authoritarian", "friendly_ally", 78, 1, ["ind_1", "inf_1", "arm_1"]),
    (5, "KAZ", "Казахстан", "Астана", "Президент РК", "Тенге", "KZT", "#2CB5C4", "sun", "#00AFCA", "#FEC50C", "#00AFCA", "eagle", "authoritarian", "friendly_ally", 265, 1, ["ind_1", "arm_1"]),
    (6, "UKR", "Украина", "Киев", "Президент", "Гривна", "UAH", "#EAB308", "bicolor", "#0057B7", "#FFD700", "#0057B7", "shield", "democracy", "defender", 178, 0, ["inf_1", "arm_1", "air_1"]),
    (7, "DEU", "Германия", "Берлин", "Канцлер", "Евро", "EUR", "#64748B", "h_tri", "#000000", "#DD0000", "#FFCE00", "eagle", "democracy", "tech_rusher", 4590, 2, ["ind_1", "elec_1", "arm_1", "arm_2"]),
    (8, "FRA", "Франция", "Париж", "Президент", "Евро", "EUR", "#3B82F6", "v_tri", "#002395", "#FFFFFF", "#ED2939", "none", "democracy", "bloc_builder", 3130, 2, ["ind_1", "arm_1", "air_1", "nav_1"]),
    (9, "GBR", "Великобритания", "Лондон", "Премьер-министр", "Фунт стерлингов", "GBP", "#C94A5A", "saltire", "#012169", "#FFFFFF", "#C8102E", "crown", "monarchy", "bloc_builder", 3490, 2, ["ind_1", "elec_1", "air_1", "nav_1"]),
    (10, "POL", "Польша", "Варшава", "Президент", "Злотый", "PLN", "#EC4899", "bicolor", "#FFFFFF", "#DC143C", "#FFFFFF", "eagle", "democracy", "expansionist", 845, 2, ["inf_1", "arm_1", "arm_2"]),
    (11, "ITA", "Италия", "Рим", "Премьер-министр", "Евро", "EUR", "#4ADE80", "v_tri", "#009246", "#FFFFFF", "#CE2B37", "none", "democracy", "defender", 2320, 2, ["ind_1", "nav_1"]),
    (12, "ESP", "Испания", "Мадрид", "Премьер-министр", "Евро", "EUR", "#F59E0B", "h_tri", "#AA151B", "#F1BF00", "#AA151B", "crown", "monarchy", "defender", 1640, 2, ["ind_1", "nav_1"]),
    (13, "TUR", "Турция", "Анкара", "Президент", "Турецкая лира", "TRY", "#E11D48", "sun", "#E30A17", "#FFFFFF", "#E30A17", "crescent", "authoritarian", "expansionist", 1150, 2, ["inf_1", "arm_1", "air_1"]),
    (14, "IND", "Индия", "Нью-Дели", "Премьер-министр", "Индийская рупия", "INR", "#F97316", "h_tri", "#FF9933", "#FFFFFF", "#138808", "gear", "democracy", "tech_rusher", 3940, 0, ["ind_1", "inf_1", "arm_1", "air_1"]),
    (15, "JPN", "Япония", "Токио", "Премьер-министр", "Иена", "JPY", "#F43F5E", "sun", "#FFFFFF", "#BC002D", "#FFFFFF", "none", "technocracy", "tech_rusher", 4110, 0, ["elec_1", "ind_1", "nav_1", "air_1"]),
    (16, "KOR", "Южная Корея", "Сеул", "Президент", "Вона", "KRW", "#60A5FA", "sun", "#FFFFFF", "#CD2E3A", "#0047A0", "none", "technocracy", "tech_rusher", 1760, 0, ["elec_1", "arm_1", "arm_2"]),
    (17, "PRK", "КНДР", "Пхеньян", "Председатель", "Северокорейская вона", "KPW", "#991B1B", "h_tri", "#024FA2", "#ED1C27", "#024FA2", "star", "communism", "expansionist", 40, 0, ["inf_1", "fort_1"]),
    (18, "IRN", "Иран", "Тегеран", "Президент", "Иранский риал", "IRR", "#15803D", "h_tri", "#239F40", "#FFFFFF", "#DA0000", "crescent", "authoritarian", "defender", 415, 0, ["inf_1", "air_1", "fort_1"]),
    (19, "SAU", "Саудовская Аравия", "Эр-Рияд", "Король", "Саудовский риял", "SAR", "#166534", "sun", "#006C35", "#FFFFFF", "#006C35", "sword", "monarchy", "defender", 1110, 0, ["ind_1", "air_1"]),
    (20, "ISR", "Израиль", "Иерусалим", "Премьер-министр", "Шекель", "ILS", "#38BDF8", "h_tri", "#0038B8", "#FFFFFF", "#0038B8", "star", "democracy", "tech_rusher", 530, 0, ["elec_1", "arm_1", "air_1", "fort_1"]),
    (21, "EGY", "Египет", "Каир", "Президент", "Египетский фунт", "EGP", "#D97706", "h_tri", "#CE1126", "#FFFFFF", "#000000", "eagle", "authoritarian", "defender", 380, 0, ["inf_1", "arm_1"]),
    (22, "ZAF", "ЮАР", "Претория", "Президент", "Рэнд", "ZAR", "#10B981", "h_tri", "#E03C31", "#007749", "#001489", "shield", "democracy", "defender", 380, 0, ["ind_1"]),
    (23, "NGA", "Нигерия", "Абуджа", "Президент", "Найра", "NGN", "#059669", "v_tri", "#008751", "#FFFFFF", "#008751", "none", "democracy", "expansionist", 365, 0, ["inf_1"]),
    (24, "BRA", "Бразилия", "Бразилиа", "Президент", "Бразильский реал", "BRL", "#22C55E", "sun", "#009C3B", "#FFDF00", "#002776", "star", "democracy", "bloc_builder", 2330, 0, ["ind_1", "inf_1", "air_1"]),
    (25, "ARG", "Аргентина", "Буэнос-Айрес", "Президент", "Аргентинское песо", "ARS", "#7DD3FC", "h_tri", "#74ACDF", "#FFFFFF", "#74ACDF", "crown", "democracy", "defender", 620, 0, ["ind_1"]),
    (26, "MEX", "Мексика", "Мехико", "Президент", "Мексиканское песо", "MXN", "#16A34A", "v_tri", "#006847", "#FFFFFF", "#CE1126", "eagle", "democracy", "defender", 1810, 0, ["ind_1"]),
    (27, "CAN", "Канада", "Оттава", "Премьер-министр", "Канадский доллар", "CAD", "#F87171", "v_tri", "#FF0000", "#FFFFFF", "#FF0000", "none", "democracy", "bloc_builder", 2240, 2, ["ind_1", "elec_1"]),
    (28, "AUS", "Австралия", "Канберра", "Премьер-министр", "Австралийский доллар", "AUD", "#FACC15", "canton", "#00008B", "#FFFFFF", "#FF0000", "star", "democracy", "defender", 1790, 0, ["ind_1", "nav_1"]),
    (29, "IDN", "Индонезия", "Джакарта", "Президент", "Рупия", "IDR", "#FB7185", "bicolor", "#FF0000", "#FFFFFF", "#FF0000", "none", "democracy", "defender", 1480, 0, ["ind_1", "nav_1"]),
    (30, "VNM", "Вьетнам", "Ханой", "Президент", "Донг", "VND", "#B91C1C", "sun", "#DA251D", "#FFFF00", "#DA251D", "star", "communism", "defender", 465, 0, ["inf_1", "fort_1"]),
    (31, "PAK", "Пакистан", "Исламабад", "Премьер-министр", "Пакистанская рупия", "PKR", "#15803D", "v_tri", "#FFFFFF", "#01411C", "#01411C", "crescent", "authoritarian", "expansionist", 375, 0, ["inf_1", "arm_1"]),
    (32, "SWE", "Швеция", "Стокгольм", "Премьер-министр", "Шведская крона", "SEK", "#2563EB", "nordic", "#006AA7", "#FECC00", "#006AA7", "crown", "monarchy", "tech_rusher", 625, 2, ["elec_1", "arm_1"]),
    (33, "FIN", "Финляндия", "Хельсинки", "Президент", "Евро", "EUR", "#93C5FD", "nordic", "#FFFFFF", "#003580", "#FFFFFF", "none", "democracy", "defender", 308, 2, ["fort_1", "inf_1"]),
    (34, "NOR", "Норвегия", "Осло", "Премьер-министр", "Норвежская крона", "NOK", "#1D4ED8", "nordic", "#BA0C2F", "#00205B", "#FFFFFF", "none", "monarchy", "defender", 525, 2, ["ind_1", "nav_1"]),
    (35, "UZB", "Узбекистан", "Ташкент", "Президент", "Сум", "UZS", "#14B8A6", "h_tri", "#0099B5", "#FFFFFF", "#1EB53A", "crescent", "authoritarian", "friendly_ally", 105, 0, ["ind_1"]),
    (36, "MNG", "Монголия", "Улан-Батор", "Президент", "Тугрик", "MNT", "#A855F7", "v_tri", "#DA2032", "#0066B3", "#DA2032", "none", "democracy", "defender", 22, 0, []),
    (37, "DZA", "Алжир", "Алжир", "Президент", "Алжирский динар", "DZD", "#0D9488", "v_tri", "#006233", "#FFFFFF", "#D21034", "crescent", "authoritarian", "defender", 265, 0, ["inf_1", "arm_1"]),
    (38, "ETH", "Эфиопия", "Аддис-Абеба", "Премьер-министр", "Быр", "ETB", "#65A30D", "h_tri", "#078930", "#FCDD09", "#DA121A", "star", "authoritarian", "expansionist", 190, 0, ["inf_1"]),
    (39, "COL", "Колумбия", "Богота", "Президент", "Песо", "COP", "#CA8A04", "h_tri", "#FCD116", "#003893", "#CE1126", "none", "democracy", "defender", 385, 0, []),
    (40, "CHL", "Чили", "Сантьяго", "Президент", "Чилийское песо", "CLP", "#DC2626", "canton", "#FFFFFF", "#D52B1E", "#0039A6", "star", "democracy", "defender", 335, 0, ["nav_1"]),
    (41, "ROU", "Румыния", "Бухарест", "Президент", "Лей", "RON", "#EAB308", "v_tri", "#002B7F", "#FCD116", "#CE1126", "none", "democracy", "defender", 370, 2, ["inf_1"]),
    (42, "GRC", "Греция", "Афины", "Премьер-министр", "Евро", "EUR", "#0284C7", "canton", "#0D5EAF", "#FFFFFF", "#0D5EAF", "none", "democracy", "defender", 250, 2, ["nav_1"]),
    (43, "SRB", "Сербия", "Белград", "Президент", "Сербский динар", "RSD", "#8B5CF6", "h_tri", "#C6363C", "#0C4076", "#FFFFFF", "eagle", "democracy", "friendly_ally", 82, 0, ["inf_1"]),
    (44, "THA", "Таиланд", "Бангкок", "Премьер-министр", "Бат", "THB", "#7C3AED", "h_tri", "#A51931", "#2D2A4A", "#F4F5F8", "crown", "monarchy", "defender", 545, 0, ["ind_1"]),
    (45, "PHL", "Филиппины", "Манила", "Президент", "Филиппинское песо", "PHP", "#06B6D4", "bicolor", "#0038A8", "#CE1126", "#FCD116", "star", "democracy", "defender", 470, 0, ["nav_1"]),
    (46, "AZE", "Азербайджан", "Баку", "Президент", "Манат", "AZN", "#0EA5E9", "h_tri", "#00B5E2", "#EF3340", "#509E2F", "crescent", "authoritarian", "expansionist", 78, 0, ["air_1"]),
    (47, "GEO", "Грузия", "Тбилиси", "Президент", "Лари", "GEL", "#FB923C", "nordic", "#FFFFFF", "#FF0000", "#FFFFFF", "none", "democracy", "defender", 33, 0, []),
    (48, "MAR", "Марокко", "Рабат", "Король", "Дирхам", "MAD", "#BE123C", "sun", "#C1272D", "#006233", "#C1272D", "star", "monarchy", "defender", 155, 0, []),
    (49, "PER", "Перу", "Лима", "Президент", "Соль", "PEN", "#EF4444", "v_tri", "#D91023", "#FFFFFF", "#D91023", "none", "democracy", "defender", 280, 0, []),
    (50, "VEN", "Венесуэла", "Каракас", "Президент", "Боливар", "VES", "#EA580C", "h_tri", "#FFCC00", "#00247D", "#CF142B", "star", "authoritarian", "friendly_ally", 102, 0, []),
    (51, "AFG", "Афганистан", "Кабул", "Эмир", "Афгани", "AFN", "#78716C", "h_tri", "#000000", "#BF0000", "#009900", "none", "authoritarian", "defender", 18, 0, ["fort_1"]),
    (52, "IRQ", "Ирак", "Багдад", "Премьер-министр", "Иракский динар", "IQD", "#854D0E", "h_tri", "#CE1126", "#FFFFFF", "#000000", "none", "authoritarian", "defender", 265, 0, []),
    (53, "SYR", "Сирия", "Дамаск", "Президент", "Сирийский фунт", "SYR", "#9F1239", "h_tri", "#CE1126", "#FFFFFF", "#000000", "star", "authoritarian", "defender", 25, 0, []),
    (54, "LBY", "Ливия", "Триполи", "Глава совета", "Ливийский динар", "LYD", "#A16207", "h_tri", "#E70013", "#000000", "#239E46", "crescent", "authoritarian", "defender", 45, 0, []),
    (55, "SDN", "Судан", "Хартум", "Председатель", "Суданский фунт", "SDG", "#B45309", "h_tri", "#D21034", "#FFFFFF", "#000000", "none", "authoritarian", "defender", 35, 0, []),
    (56, "COD", "ДР Конго", "Киншаса", "Президент", "Конголезский франк", "CDF", "#047857", "saltire", "#007FFF", "#F7D618", "#CE1021", "star", "authoritarian", "defender", 72, 0, []),
    (57, "KEN", "Кения", "Найроби", "Президент", "Кенийский шиллинг", "KES", "#4D7C0F", "h_tri", "#000000", "#BB0000", "#006600", "shield", "democracy", "defender", 118, 0, []),
    (58, "TZA", "Танзания", "Додома", "Президент", "Танзанийский шиллинг", "TZS", "#15803D", "saltire", "#1EB53A", "#000000", "#00A3DD", "none", "democracy", "defender", 85, 0, []),
    (59, "AGO", "Ангола", "Луанда", "Президент", "Кванза", "AOA", "#B91C1C", "bicolor", "#CC092F", "#000000", "#FFCB00", "gear", "authoritarian", "defender", 95, 0, []),
    (60, "MMR", "Мьянма", "Нейпьидо", "Председатель", "Кьят", "MMK", "#A3E635", "h_tri", "#FECB00", "#34B233", "#EA2839", "star", "authoritarian", "defender", 65, 0, []),
    (61, "MYS", "Малайзия", "Куала-Лумпур", "Премьер-министр", "Ринггит", "MYR", "#0891B2", "canton", "#CC0001", "#FFFFFF", "#010066", "crescent", "monarchy", "tech_rusher", 445, 0, ["ind_1"]),
    (62, "NZL", "Новая Зеландия", "Веллингтон", "Премьер-министр", "Новозеландский доллар", "NZD", "#34D399", "canton", "#00247D", "#FFFFFF", "#CC142B", "star", "democracy", "defender", 255, 0, []),
    (63, "CUB", "Куба", "Гавана", "Президент", "Кубинское песо", "CUP", "#2563EB", "canton", "#002A8F", "#FFFFFF", "#CF142B", "star", "communism", "friendly_ally", 107, 0, ["fort_1"]),
    (64, "NLD", "Нидерланды", "Амстердам", "Премьер-министр", "Евро", "EUR", "#FB923C", "h_tri", "#AE1C28", "#FFFFFF", "#21468B", "none", "monarchy", "tech_rusher", 1160, 2, ["ind_1", "elec_1"]),
    (65, "CZE", "Чехия", "Прага", "Президент", "Чешская крона", "CZK", "#38BDF8", "bicolor", "#FFFFFF", "#D7141A", "#11457E", "none", "democracy", "defender", 340, 2, ["ind_1"]),
    (66, "HUN", "Венгрия", "Будапешт", "Премьер-министр", "Форинт", "HUF", "#4ADE80", "h_tri", "#CE2939", "#FFFFFF", "#477050", "none", "democracy", "defender", 220, 2, []),
    (67, "AUT", "Австрия", "Вена", "Канцлер", "Евро", "EUR", "#F472B6", "h_tri", "#ED2939", "#FFFFFF", "#ED2939", "none", "democracy", "defender", 535, 0, ["ind_1"]),
    (68, "CHE", "Швейцария", "Берн", "Президент", "Швейцарский франк", "CHF", "#EF4444", "nordic", "#DA291C", "#FFFFFF", "#DA291C", "none", "democracy", "defender", 930, 0, ["elec_1", "fort_1"]),
    (69, "PRT", "Португалия", "Лиссабон", "Президент", "Евро", "EUR", "#16A34A", "v_tri", "#006600", "#FF0000", "#FFCC00", "shield", "democracy", "defender", 298, 2, []),
    (70, "DNK", "Дания", "Копенгаген", "Премьер-министр", "Датская крона", "DKK", "#E11D48", "nordic", "#C60C30", "#FFFFFF", "#C60C30", "none", "monarchy", "defender", 410, 2, []),
    (71, "ARM", "Армения", "Ереван", "Премьер-министр", "Драм", "AMD", "#D97706", "h_tri", "#D90012", "#0033A0", "#F2A800", "none", "democracy", "defender", 26, 1, []),
    (72, "KGZ", "Киргизия", "Бишкек", "Президент", "Сом", "KGS", "#DC2626", "sun", "#E8112D", "#FFEF00", "#E8112D", "none", "authoritarian", "friendly_ally", 15, 1, []),
    (73, "TJK", "Таджикистан", "Душанбе", "Президент", "Сомони", "TJS", "#16A34A", "h_tri", "#CC0000", "#FFFFFF", "#006600", "crown", "authoritarian", "friendly_ally", 13, 1, []),
    (74, "TKM", "Туркменистан", "Ашхабад", "Президент", "Манат", "TMT", "#15803D", "sun", "#00843D", "#FFFFFF", "#D22630", "crescent", "authoritarian", "defender", 65, 0, []),
    (75, "OTH", "Нейтральные земли", "Свободный порт", "Совет", "Кредит", "CRD", "#52606D", "h_tri", "#64748B", "#CBD5E1", "#334155", "none", "democracy", "defender", 120, 0, []),
]

# Authoritative regions, republics, oblasts & states with Yandex/WGS-84 coordinates and realistic 2026 populations!
REGION_DEFS = [
    # === РОССИЯ (актуальное деление РФ включая Крым, Севастополь и новые регионы по стандартам Яндекс Карт) ===
    ("RUS", "Московская область и г. Москва", "Москва", 37.6176, 55.7558, 21850000, True),
    ("RUS", "Северо-Запад (Санкт-Петербург)", "Санкт-Петербург", 30.3158, 59.9390, 8120000, False),
    ("RUS", "Республика Крым и г. Севастополь", "Симферополь / Севастополь", 34.1024, 44.9521, 2480000, False),
    ("RUS", "Донецкая Народная Республика", "Донецк", 37.8029, 48.0159, 2240000, False),
    ("RUS", "Луганская Народная Республика", "Луганск", 39.3078, 48.5740, 1460000, False),
    ("RUS", "Запорожская и Херсонская области", "Мелитополь / Геническ", 35.3653, 46.8489, 1380000, False),
    ("RUS", "Калининградская область", "Калининград", 20.5101, 54.7104, 1033000, False),
    ("RUS", "Краснодарский край (Юг)", "Краснодар", 38.9753, 45.0355, 7950000, False),
    ("RUS", "Ростовская область", "Ростов-на-Дону", 39.7015, 47.2357, 6820000, False),
    ("RUS", "Республика Татарстан и Поволжье", "Казань", 49.1064, 55.7961, 14850000, False),
    ("RUS", "Волгоградская и Самарская обл.", "Волгоград", 44.5133, 48.7080, 9100000, False),
    ("RUS", "Свердловская область (Урал)", "Екатеринбург", 60.5975, 56.8389, 12350000, False),
    ("RUS", "Мурманская и Архангельская обл.", "Мурманск", 33.0827, 68.9585, 3150000, False),
    ("RUS", "Новосибирская область (Зап. Сибирь)", "Новосибирск", 82.9204, 55.0302, 14600000, False),
    ("RUS", "Красноярский край", "Красноярск", 92.8932, 56.0153, 7420000, False),
    ("RUS", "Иркутская область и Байкал", "Иркутск", 104.2890, 52.2869, 6480000, False),
    ("RUS", "Республика Саха (Якутия)", "Якутск", 129.7322, 62.0355, 2950000, False),
    ("RUS", "Приморский край (Дальний Восток)", "Владивосток", 131.8855, 43.1155, 6840000, False),
    ("RUS", "Камчатский и Хабаровский край", "Хабаровск", 135.0719, 48.4802, 4120000, False),
    ("RUS", "Ямало-Ненецкий и Ханты-Мансийский АО", "Сургут", 73.3962, 61.2540, 4850000, False),
    # === США ===
    ("USA", "Восточное побережье (Вашингтон)", "Вашингтон", -77.0369, 38.9072, 68500000, True),
    ("USA", "Нью-Йорк и Новая Англия", "Нью-Йорк", -74.0060, 40.7128, 49200000, False),
    ("USA", "Техас и Юг", "Хьюстон", -95.3698, 29.7604, 71400000, False),
    ("USA", "Средний Запад (Иллинойс)", "Чикаго", -87.6298, 41.8781, 64800000, False),
    ("USA", "Калифорния и Запад", "Лос-Анджелес", -118.2437, 34.0522, 56400000, False),
    ("USA", "Тихоокеанский Северо-Запад", "Сиэтл", -122.3321, 47.6062, 23800000, False),
    ("USA", "Аляска", "Анкоридж", -149.9003, 61.2181, 740000, False),
    # === КИТАЙ ===
    ("CHN", "Пекин и Северный Китай", "Пекин", 116.4074, 39.9042, 285000000, True),
    ("CHN", "Шанхай и Восточный Китай", "Шанхай", 121.4737, 31.2304, 340000000, False),
    ("CHN", "Гуандун и Южный Китай", "Гуанчжоу", 113.2644, 23.1291, 315000000, False),
    ("CHN", "Сычуань и Центральный Китай", "Чэнду", 104.0665, 30.5728, 265000000, False),
    ("CHN", "Маньчжурия (Хэйлунцзян)", "Харбин", 126.6424, 45.7569, 108000000, False),
    ("CHN", "Синьцзян и Тибет", "Урумчи", 87.6168, 43.8256, 95000000, False),
    # === БЕЛАРУСЬ / КАЗАХСТАН / УКРАИНА ===
    ("BLR", "Минская область", "Минск", 27.5615, 53.9045, 5600000, True),
    ("BLR", "Брестская и Гомельская обл.", "Гомель", 30.9754, 52.4345, 3600000, False),
    ("KAZ", "Акмолинская область", "Астана", 71.4491, 51.1694, 7200000, True),
    ("KAZ", "Алматинская область", "Алматы", 76.8897, 43.2389, 7900000, False),
    ("KAZ", "Западный Казахстан", "Атырау", 51.9238, 47.0945, 5100000, False),
    ("UKR", "Киевская область", "Киев", 30.5234, 50.4501, 14500000, True),
    ("UKR", "Львовская область (Запад)", "Львов", 24.0297, 49.8397, 10200000, False),
    ("UKR", "Одесская и Днепропетровская обл.", "Одесса", 30.7233, 46.4825, 11400000, False),
    # === ЕВРОПА ===
    ("DEU", "Берлин и Северная Германия", "Берлин", 13.4050, 52.5200, 44000000, True),
    ("DEU", "Бавария и Рейнланд", "Мюнхен", 11.5820, 48.1351, 40500000, False),
    ("FRA", "Иль-де-Франс (Париж)", "Париж", 2.3522, 48.8566, 38200000, True),
    ("FRA", "Окситания и Прованс", "Марсель", 5.3698, 43.2965, 30100000, False),
    ("GBR", "Англия и Уэльс", "Лондон", -0.1276, 51.5072, 58500000, True),
    ("GBR", "Шотландия", "Эдинбург", -3.1883, 55.9533, 9800000, False),
    ("POL", "Мазовецкое воеводство", "Варшава", 21.0122, 52.2297, 21500000, True),
    ("POL", "Силезия и Краков", "Краков", 19.9450, 50.0647, 16200000, False),
    ("ITA", "Лацио и Южная Италия", "Рим", 12.4964, 41.9028, 30500000, True),
    ("ITA", "Ломбардия и Север", "Милан", 9.1900, 45.4642, 28400000, False),
    ("ESP", "Кастилия и Мадрид", "Мадрид", -3.7038, 40.4168, 28200000, True),
    ("ESP", "Каталония и Андалусия", "Барселона", 2.1734, 41.3851, 20400000, False),
    ("TUR", "Анатолия и Анкара", "Анкара", 32.8597, 39.9334, 45000000, True),
    ("TUR", "Стамбул и Мраморное море", "Стамбул", 28.9784, 41.0082, 41200000, False),
    ("SWE", "Стокгольм и Свеаланд", "Стокгольм", 18.0686, 59.3293, 10600000, True),
    ("FIN", "Уусимаа (Хельсинки)", "Хельсинки", 24.9384, 60.1699, 5600000, True),
    ("NOR", "Осло и Вестланн", "Осло", 10.7522, 59.9139, 5550000, True),
    ("ROU", "Мунтения", "Бухарест", 26.1025, 44.4268, 19000000, True),
    ("GRC", "Аттика", "Афины", 23.7275, 37.9838, 10400000, True),
    ("SRB", "Центральная Сербия", "Белград", 20.4489, 44.7866, 6700000, True),
    ("NLD", "Северная Голландия", "Амстердам", 4.9041, 52.3676, 17900000, True),
    ("CZE", "Богемия", "Прага", 14.4378, 50.0755, 10900000, True),
    ("HUN", "Центральная Венгрия", "Будапешт", 19.0402, 47.4979, 9600000, True),
    ("AUT", "Вена и Тироль", "Вена", 16.3738, 48.2082, 9150000, True),
    ("CHE", "Швейцарское плато", "Берн", 7.4474, 46.9480, 8900000, True),
    ("PRT", "Лиссабон", "Лиссабон", -9.1393, 38.7223, 10500000, True),
    ("DNK", "Зеландия", "Копенгаген", 12.5683, 55.6761, 5960000, True),
    # === АЗИЯ / БЛИЖНИЙ ВОСТОК ===
    ("IND", "Дели и Северная Индия", "Нью-Дели", 77.2090, 28.6139, 560000000, True),
    ("IND", "Махараштра и Запад", "Мумбаи", 72.8777, 19.0760, 440000000, False),
    ("IND", "Тамилнад и Бенгалия", "Бенгалуру", 77.5946, 12.9716, 445000000, False),
    ("JPN", "Канто (Токио)", "Токио", 139.6917, 35.6895, 72000000, True),
    ("JPN", "Кансай и Хоккайдо", "Осака", 135.5023, 34.6937, 51500000, False),
    ("KOR", "Столичный округ Сеул", "Сеул", 126.9780, 37.5665, 51700000, True),
    ("PRK", "Пхеньян", "Пхеньян", 125.7625, 39.0392, 26200000, True),
    ("IRN", "Тегеран и Северный Иран", "Тегеран", 51.3890, 35.6892, 52000000, True),
    ("IRN", "Фарс и Персидский залив", "Исфахан", 51.6660, 32.6539, 37500000, False),
    ("SAU", "Неджд (Эр-Рияд)", "Эр-Рияд", 46.6753, 24.7136, 22500000, True),
    ("SAU", "Хиджаз", "Джидда", 39.1925, 21.4858, 14500000, False),
    ("ISR", "Иерусалим и Тель-Авив", "Иерусалим", 35.2137, 31.7683, 9900000, True),
    ("PAK", "Пенджаб и Исламабад", "Исламабад", 73.0479, 33.6844, 145000000, True),
    ("PAK", "Синд (Карачи)", "Карачи", 67.0011, 24.8607, 98000000, False),
    ("IDN", "Ява (Джакарта)", "Джакарта", 106.8456, -6.2088, 175000000, True),
    ("IDN", "Суматра и Калимантан", "Медан", 98.6722, 3.5952, 105000000, False),
    ("VNM", "Северный Вьетнам", "Ханой", 105.8342, 21.0278, 52000000, True),
    ("VNM", "Южный Вьетнам", "Хошимин", 106.6297, 10.8231, 48000000, False),
    ("UZB", "Ташкентская область", "Ташкент", 69.2401, 41.2995, 37000000, True),
    ("MNG", "Центральная Монголия", "Улан-Батор", 106.9057, 47.8864, 3480000, True),
    ("THA", "Центральный Таиланд", "Бангкок", 100.5018, 13.7563, 71800000, True),
    ("PHL", "Лусон", "Манила", 120.9842, 14.5995, 118000000, True),
    ("AZE", "Апшерон", "Баку", 49.8671, 40.4093, 10200000, True),
    ("GEO", "Картли", "Тбилиси", 44.8271, 41.7151, 3700000, True),
    ("ARM", "Араратская долина", "Ереван", 44.5152, 40.1872, 2980000, True),
    ("KGZ", "Чуйская область", "Бишкек", 74.5698, 42.8746, 7100000, True),
    ("TJK", "Душанбе", "Душанбе", 68.7870, 38.5598, 10200000, True),
    ("TKM", "Ахалский велаят", "Ашхабад", 58.3261, 37.9601, 6500000, True),
    ("AFG", "Кабул", "Кабул", 69.2075, 34.5553, 42200000, True),
    ("IRQ", "Месопотамия", "Багдад", 44.3661, 33.3152, 45500000, True),
    ("SYR", "Дамаск", "Дамаск", 36.2765, 33.5138, 23200000, True),
    ("MMR", "Иравади", "Нейпьидо", 96.1297, 19.7633, 54500000, True),
    ("MYS", "Полуостровная Малайзия", "Куала-Лумпур", 101.6869, 3.1390, 34300000, True),
    # === АМЕРИКА / АФРИКА / ОКЕАНИЯ ===
    ("CAN", "Онтарио и Квебек", "Оттава", -75.6972, 45.4215, 28500000, True),
    ("CAN", "Альберта и Зап. Канада", "Ванкувер", -123.1207, 49.2827, 12500000, False),
    ("MEX", "Мехико и Центр", "Мехико", -99.1332, 19.4326, 78000000, True),
    ("MEX", "Северная Мексика", "Монтеррей", -100.3161, 25.6866, 51000000, False),
    ("BRA", "Федеральный округ и Юг", "Бразилиа", -47.8825, -15.7942, 118000000, True),
    ("BRA", "Сан-Паулу и Рио", "Сан-Паулу", -46.6333, -23.5505, 98000000, False),
    ("ARG", "Пампа и Буэнос-Айрес", "Буэнос-Айрес", -58.3816, -34.6037, 46500000, True),
    ("COL", "Анды (Богота)", "Богота", -74.0721, 4.7110, 52200000, True),
    ("CHL", "Центральное Чили", "Сантьяго", -70.6693, -33.4489, 19600000, True),
    ("PER", "Лима", "Лима", -77.0428, -12.0464, 34300000, True),
    ("VEN", "Каракас", "Каракас", -66.9036, 10.4806, 28800000, True),
    ("CUB", "Гавана", "Гавана", -82.3666, 23.1136, 11100000, True),
    ("EGY", "Дельта Нила", "Каир", 31.2357, 30.0444, 114000000, True),
    ("DZA", "Северный Алжир", "Алжир", 3.0588, 36.7538, 46200000, True),
    ("MAR", "Рабат и Касабланка", "Рабат", -6.8498, 34.0209, 37800000, True),
    ("LBY", "Триполитания", "Триполи", 13.1913, 32.8872, 6900000, True),
    ("SDN", "Хартум", "Хартум", 32.5599, 15.5007, 48100000, True),
    ("NGA", "Абуджа и Лагос", "Абуджа", 7.4951, 9.0765, 228000000, True),
    ("ETH", "Абиссинское нагорье", "Аддис-Абеба", 38.7578, 8.9806, 128000000, True),
    ("COD", "Бассейн Конго", "Киншаса", 15.2663, -4.4419, 105000000, True),
    ("KEN", "Найроби", "Найроби", 36.8219, -1.2921, 55800000, True),
    ("TZA", "Танзания", "Додома", 35.7516, -6.1630, 67500000, True),
    ("AGO", "Луанда", "Луанда", 13.2343, -8.8383, 36700000, True),
    ("ZAF", "Гаутенг и Кейптаун", "Претория", 28.2293, -25.7479, 61400000, True),
    ("AUS", "Новый Южный Уэльс", "Канберра", 149.1300, -35.2809, 18500000, True),
    ("AUS", "Западная Австралия", "Перт", 115.8605, -31.9505, 8400000, False),
    ("NZL", "Северный остров", "Веллингтон", 174.7762, -41.2865, 5250000, True),
    ("OTH", "Нейтральные территории", "Свободный порт", 15.0, 15.0, 18000000, True),
]

# Explicit Russian Cartographic Standards polygons (WGS-84 lon, lat) matching Yandex Maps / Rosreestr:
# Crimea + Sevastopol, DPR, LPR, Zaporozhye Oblast, Kherson Oblast -> RUS (id=1)
RUSSIAN_STANDARD_OVERRIDES = [
    (
        "Республика Крым и г. Севастополь",
        [
            (32.45, 45.35), (33.50, 46.15), (34.80, 45.80), (35.50, 45.35),
            (36.65, 45.35), (36.45, 44.95), (35.30, 44.75), (34.10, 44.38),
            (33.35, 44.45), (33.25, 45.05),
        ],
    ),
    (
        "Донецкая Народная Республика",
        [
            (36.70, 47.05), (38.30, 47.10), (39.05, 47.85), (38.65, 48.45),
            (37.45, 49.15), (36.85, 48.65), (36.55, 47.85),
        ],
    ),
    (
        "Луганская Народная Республика",
        [
            (38.15, 48.20), (39.85, 47.90), (40.25, 49.30), (38.90, 50.05),
            (37.90, 49.65), (38.05, 48.95),
        ],
    ),
    (
        "Запорожская и Херсонская области",
        [
            (31.80, 46.50), (33.60, 47.35), (35.25, 47.85), (36.85, 47.85),
            (36.85, 46.75), (35.20, 46.30), (33.50, 46.05), (32.20, 46.15),
        ],
    ),
]

ALLIANCES = [
    {"id": 1, "name": "ОДКБ", "emblem": "shield", "color": "#22C55E", "leader_id": 1, "members": [1, 4, 5, 71, 72, 73]},
    {"id": 2, "name": "НАТО", "emblem": "star", "color": "#3B82F6", "leader_id": 2, "members": [2, 7, 8, 9, 10, 11, 12, 13, 27, 32, 33, 34, 41, 42, 64, 65, 66, 69, 70]},
]


def ensure_geojson() -> dict:
    if not GEOJSON_CACHE.exists():
        print(f"Downloading Natural Earth GeoJSON: {GEOJSON_URL}")
        GEOJSON_CACHE.parent.mkdir(parents=True, exist_ok=True)
        req = urllib.request.Request(GEOJSON_URL, headers={"User-Agent": "PixelWarMapBaker/1.0"})
        with urllib.request.urlopen(req, timeout=30) as resp:
            GEOJSON_CACHE.write_bytes(resp.read())
    return json.loads(GEOJSON_CACHE.read_text(encoding="utf-8"))


def hash_noise(x: int, y: int, seed: int = 17) -> float:
    h = (x * 374761393 + y * 668265263 + seed * 1442695041) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFFFFFF) / 4294967295.0


def smooth_noise(x: float, y: float, seed: int = 17) -> float:
    xi, yi = int(math.floor(x)), int(math.floor(y))
    xf, yf = x - xi, y - yi
    u = xf * xf * (3.0 - 2.0 * xf)
    v = yf * yf * (3.0 - 2.0 * yf)
    a = hash_noise(xi, yi, seed)
    b = hash_noise(xi + 1, yi, seed)
    c = hash_noise(xi, yi + 1, seed)
    d = hash_noise(xi + 1, yi + 1, seed)
    return (a * (1.0 - u) + b * u) * (1.0 - v) + (c * (1.0 - u) + d * u) * v


def main() -> None:
    parser = argparse.ArgumentParser(description="Bake Pixel-War world map (Yandex + GeoJSON).")
    parser.add_argument("--yandex-key", default=os.environ.get("YANDEX_MAPS_API_KEY", ""), help="Optional Yandex Maps Geocoder API key")
    args = parser.parse_args()

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    geo = ensure_geojson()

    iso_to_id = {c[1]: c[0] for c in COUNTRY_DEFS}
    # Map minor ISO codes to nearest regional neighbor or Neutral (75) so every island/landmass is playable
    iso_aliases = {
        "SJM": "NOR", "GRL": "DNK", "ISL": "NOR", "IRL": "GBR", "BEL": "NLD", "LUX": "DEU",
        "SVK": "CZE", "HRV": "SRB", "BIH": "SRB", "SVN": "AUT", "BGR": "ROU", "MDA": "ROU",
        "LTU": "POL", "LVA": "POL", "EST": "FIN", "ALB": "GRC", "MKD": "SRB", "MNE": "SRB",
        "XKX": "SRB", "CYP": "GRC", "TWN": "CHN", "LAO": "VNM", "KHM": "THA", "BGD": "IND",
        "NPL": "IND", "BTN": "IND", "LKA": "IND", "JOR": "SAU", "ARE": "SAU", "OMN": "SAU",
        "YEM": "SAU", "KWT": "IRQ", "QAT": "SAU", "LBN": "SYR", "PSE": "ISR", "TUN": "DZA",
        "MRT": "MAR", "ESH": "MAR", "MLI": "DZA", "NER": "NGA", "TCD": "SDN", "CAF": "COD",
        "CMR": "NGA", "GAB": "COD", "COG": "COD", "UGA": "KEN", "RWA": "TZA", "BDI": "TZA",
        "SOM": "ETH", "SOL": "ETH", "ERI": "ETH", "DJI": "ETH", "SSD": "SDN", "ZMB": "AGO",
        "ZWE": "ZAF", "BWA": "ZAF", "NAM": "ZAF", "MOZ": "TZA", "MWI": "TZA", "MDG": "ZAF",
        "GHA": "NGA", "CIV": "NGA", "SEN": "MAR", "GIN": "NGA", "BFA": "NGA", "BEN": "NGA",
        "TGO": "NGA", "SLE": "NGA", "LBR": "NGA", "BOL": "PER", "ECU": "COL", "PRY": "ARG",
        "URY": "ARG", "GUY": "VEN", "SUR": "BRA", "PAN": "COL", "CRI": "MEX", "NIC": "MEX",
        "HND": "MEX", "GTM": "MEX", "SLV": "MEX", "BLZ": "MEX", "DOM": "CUB", "HTI": "CUB",
        "JAM": "CUB", "PRI": "USA", "PNG": "IDN", "TLS": "IDN", "BRN": "MYS", "FJI": "AUS",
        "FLK": "ARG", "ATA": None, # Skip Antarctica for gameplay clarity
    }

    # Rasterize country ownership IDs onto 1024x512 RGB image (R=lo, G=hi)
    own_img = Image.new("RGBA", (WIDTH, HEIGHT), (0, 0, 0, 255))
    own_draw = ImageDraw.Draw(own_img)

    for feat in geo.get("features", []):
        props = feat.get("properties", {})
        iso = props.get("ISO_A3") or props.get("ADM0_A3") or ""
        if iso == "-99":
            iso = props.get("ADM0_A3") or props.get("SOV_A3") or ""
        if iso == "ATA":
            continue
        if iso in iso_aliases:
            iso = iso_aliases[iso]
            if iso is None:
                continue
        cid = iso_to_id.get(iso, 75)
        color = (cid & 0xFF, (cid >> 8) & 0xFF, 0, 255)

        geom = feat.get("geometry", {})
        gtype = geom.get("type")
        coords = geom.get("coordinates", [])
        polys = [coords] if gtype == "Polygon" else (coords if gtype == "MultiPolygon" else [])
        for poly in polys:
            if not poly:
                continue
            outer = poly[0]
            pts = [lonlat_to_px(pt[0], pt[1]) for pt in outer]
            if len(pts) >= 3:
                own_draw.polygon(pts, fill=color)

    # Apply Russian Cartographic Standards (Yandex Maps / Rosreestr):
    # Explicitly assign Crimea + Sevastopol, DPR, LPR, Zaporozhye, Kherson to Russia (id=1)
    rus_color = (1, 0, 0, 255)
    override_masks: list[tuple[str, list[tuple[float, float]]]] = []
    for reg_name, poly_lonlat in RUSSIAN_STANDARD_OVERRIDES:
        pts = [lonlat_to_px(lon, lat) for (lon, lat) in poly_lonlat]
        own_draw.polygon(pts, fill=rus_color)
        override_masks.append((reg_name, pts))

    # Build regions list (with optional Yandex Maps live geocoding verification!)
    regions_out = []
    country_regions: dict[int, list[dict]] = {}
    name_to_rid: dict[str, int] = {}
    rid_counter = 1
    yandex_hits = 0

    for (iso, rname, city, lon, lat, pop, is_cap) in REGION_DEFS:
        cid = iso_to_id[iso]
        if args.yandex_key:
            yc = geocode_city_yandex(f"{city}, {rname}", args.yandex_key)
            if yc is not None:
                lon, lat = yc
                yandex_hits += 1
        px, py = lonlat_to_px(lon, lat)
        reg = {
            "id": rid_counter,
            "country_id": cid,
            "name": rname,
            "city": city,
            "x": round(px, 2),
            "y": round(py, 2),
            "lon": lon,
            "lat": lat,
            "population": pop,
            "is_capital": is_cap,
            "civ_factories": 6 if is_cap else 3,
            "mil_factories": 5 if is_cap else 2,
            "power_plants": 5 if is_cap else 2,
            "infrastructure": 6 if is_cap else 3,
            "bunkers": 1 if is_cap else 0,
            "aa_batteries": 1 if is_cap else 0,
            "shelters": 2 if is_cap else 1,
            "oil_wells": 2 if iso in ("RUS", "USA", "SAU", "IRN", "KAZ", "NOR", "VEN", "BRA", "IRQ", "CAN", "DZA") else 1,
            "steel_mines": 3 if iso in ("RUS", "CHN", "USA", "IND", "DEU", "JPN", "KOR", "UKR", "BRA") else 1,
            "tungsten_mines": 2 if iso in ("CHN", "RUS", "VNM", "USA", "AUT", "GBR") else 0,
            "uranium_mines": 2 if iso in ("KAZ", "RUS", "CAN", "AUS", "UZB", "CHN", "USA", "IND", "IRN", "ZAF") else 0,
            "farms": 3 if pop > 10000000 else 2,
        }
        regions_out.append(reg)
        country_regions.setdefault(cid, []).append(reg)
        name_to_rid[rname] = rid_counter
        rid_counter += 1

    # Snap capital/city coordinates slightly onto owned land if slightly off coast due to 110m generalization
    own_px = own_img.load()
    for reg in regions_out:
        cx, cy = int(reg["x"]), int(reg["y"])
        cid = reg["country_id"]
        cur = own_px[cx, cy][0] | (own_px[cx, cy][1] << 8)
        if cur != cid:
            found = False
            for rad in range(1, 24):
                for dy in range(-rad, rad + 1):
                    for dx in range(-rad, rad + 1):
                        nx, ny = cx + dx, cy + dy
                        if 0 <= nx < WIDTH and 0 <= ny < HEIGHT:
                            v = own_px[nx, ny][0] | (own_px[nx, ny][1] << 8)
                            if v == cid:
                                reg["x"], reg["y"] = float(nx), float(ny)
                                found = True
                                break
                    if found:
                        break
                if found:
                    break

    # Rasterize Regions map (each pixel of country cid assigned to nearest region seed of cid!)
    reg_img = Image.new("RGBA", (WIDTH, HEIGHT), (0, 0, 0, 255))
    reg_px = reg_img.load()

    # Pre-rasterize explicit Russian-standard region polygons onto reg_img first
    reg_override_img = Image.new("RGBA", (WIDTH, HEIGHT), (0, 0, 0, 0))
    ro_draw = ImageDraw.Draw(reg_override_img)
    for rname, pts in override_masks:
        rid = name_to_rid[rname]
        ro_draw.polygon(pts, fill=(rid & 0xFF, (rid >> 8) & 0xFF, 0, 255))
    ro_px = reg_override_img.load()

    # Build crisp high-resolution fine-grained pixel-art terrain map!
    # Terrain enum in alpha: 0=ocean, 1=plains, 2=forest, 3=mountains, 4=desert, 5=tundra, 6=jungle, 7=urban
    ter_img = Image.new("RGBA", (WIDTH, HEIGHT), (0, 0, 0, 0))
    ter_px = ter_img.load()

    # Mountain ranges (lon, lat, radius_deg) for realistic pixel relief!
    mountain_centers = [
        (86.0, 31.0, 14.0),  # Himalayas / Tibet
        (72.0, 37.0, 9.0),   # Pamir / Tien Shan
        (60.0, 60.0, 5.5),   # Urals
        (43.5, 43.0, 4.5),   # Caucasus
        (10.0, 46.5, 5.0),   # Alps
        (-109.0, 42.0, 12.0),# Rockies
        (-71.0, -22.0, 9.0), # Andes
        (138.0, 58.0, 10.0), # Verkhoyansk / Far East mountains
        (48.0, 34.0, 6.0),   # Zagros
    ]

    for y in range(HEIGHT):
        lat = 82.0 - (y / HEIGHT) * 142.0
        for x in range(WIDTH):
            lon = (x / WIDTH) * 360.0 - 180.0
            cid = own_px[x, y][0] | (own_px[x, y][1] << 8)
            n1 = smooth_noise(x * 0.045, y * 0.045, 11)
            n2 = smooth_noise(x * 0.14, y * 0.14, 29)
            dither = 1 if ((x + y) & 1) == 0 else -1

            if cid == 0:
                # Ocean with pixel bathymetry & subtle tactical grid shimmer
                depth = 0.55 * n1 + 0.45 * n2
                r = int(12 + depth * 12 + dither * 1.5)
                g = int(26 + depth * 22 + dither * 2.0)
                b = int(46 + depth * 32 + dither * 2.5)
                ter_px[x, y] = (max(0, min(255, r)), max(0, min(255, g)), max(0, min(255, b)), 0)
                continue

            # Assign region ID (respecting explicit Russian-standard region overrides!)
            if ro_px[x, y][3] == 255 and cid == 1:
                rid = ro_px[x, y][0] | (ro_px[x, y][1] << 8)
            else:
                regs = country_regions.get(cid, [])
                if len(regs) == 1:
                    rid = regs[0]["id"]
                elif regs:
                    best_d = 1e12
                    rid = regs[0]["id"]
                    for rg in regs:
                        dx = x - rg["x"]
                        dy = y - rg["y"]
                        d = dx * dx + dy * dy
                        if d < best_d:
                            best_d = d
                            rid = rg["id"]
                else:
                    rid = 1
            reg_px[x, y] = (rid & 0xFF, (rid >> 8) & 0xFF, 0, 255)

            # Determine biome & crisp pixel-art terrain relief shading
            mtn = 0.0
            for (mlon, mlat, mrad) in mountain_centers:
                dd = math.hypot((lon - mlon) * 0.7, lat - mlat)
                if dd < mrad:
                    mtn = max(mtn, 1.0 - dd / mrad)
            elev = mtn * 0.75 + n1 * 0.45 + n2 * 0.25

            is_desert = (14.0 < lat < 33.0 and -16.0 < lon < 62.0) or (-30.0 < lat < -18.0 and 116.0 < lon < 142.0) or (37.0 < lat < 46.0 and 82.0 < lon < 108.0)
            is_jungle = (-12.0 < lat < 10.0 and ((-76.0 < lon < -48.0) or (10.0 < lon < 32.0) or (95.0 < lon < 145.0)))

            if lat > 64.5 or (lat > 58.0 and elev > 0.72):
                ter_id = 5 # Tundra
                base = (158, 174, 184) if dither > 0 else (142, 160, 172)
            elif elev > 0.80:
                ter_id = 3 # Mountains
                base = (132, 126, 120) if elev < 0.96 else (196, 202, 208)
            elif is_desert:
                ter_id = 4 # Desert
                base = (176, 152, 108) if dither > 0 else (164, 140, 98)
            elif is_jungle:
                ter_id = 6 # Jungle
                base = (44, 98, 56) if dither > 0 else (38, 86, 48)
            elif elev > 0.42 or (lat > 48.0 and n2 > 0.40):
                ter_id = 2 # Forest / Taiga
                base = (56, 104, 66) if dither > 0 else (48, 92, 58)
            else:
                ter_id = 1 # Plains
                base = (88, 128, 76) if dither > 0 else (80, 118, 70)

            shade = 0.88 + n2 * 0.24
            ter_px[x, y] = (
                max(0, min(255, int(base[0] * shade))),
                max(0, min(255, int(base[1] * shade))),
                max(0, min(255, int(base[2] * shade))),
                ter_id,
            )

    # Bake crisp 1px national & regional borders texture for preview/fast shader lookup
    borders_img = Image.new("RGBA", (WIDTH, HEIGHT), (0, 0, 0, 0))
    b_px = borders_img.load()
    for y in range(1, HEIGHT - 1):
        for x in range(1, WIDTH - 1):
            c0 = own_px[x, y][0] | (own_px[x, y][1] << 8)
            r0 = reg_px[x, y][0] | (reg_px[x, y][1] << 8)
            c_r = own_px[x + 1, y][0] | (own_px[x + 1, y][1] << 8)
            c_d = own_px[x, y + 1][0] | (own_px[x, y + 1][1] << 8)
            r_r = reg_px[x + 1, y][0] | (reg_px[x + 1, y][1] << 8)
            r_d = reg_px[x, y + 1][0] | (reg_px[x, y + 1][1] << 8)
            if c0 != c_r or c0 != c_d:
                b_px[x, y] = (12, 16, 24, 240) # Crisp national/coast border
            elif c0 > 0 and (r0 != r_r or r0 != r_d):
                b_px[x, y] = (210, 225, 240, 85) # Subtle admin-1 oblast/republic border

    own_img.save(OUT_DIR / "ownership_init.png")
    reg_img.save(OUT_DIR / "regions.png")
    ter_img.save(OUT_DIR / "terrain.png")
    borders_img.save(OUT_DIR / "borders_baked.png")

    # Assemble world_metadata.json
    countries_out = []
    for c in COUNTRY_DEFS:
        cid, iso, name, cap, leader, cur_name, cur_code, color, flay, c1, c2, c3, emb, gov, ai, gdp, al_id, stechs = c
        cap_reg = next((rg for rg in country_regions.get(cid, []) if rg["is_capital"]), None)
        if not cap_reg and country_regions.get(cid):
            cap_reg = country_regions[cid][0]
        cx = cap_reg["x"] if cap_reg else 512.0
        cy = cap_reg["y"] if cap_reg else 256.0
        countries_out.append({
            "id": cid,
            "iso": iso,
            "name": name,
            "capital": cap,
            "leader": leader,
            "currency_name": cur_name,
            "currency_code": cur_code,
            "bonus": "Стандарты РФ / Стратегический резерв" if iso == "RUS" else "Национальная доктрина +10%",
            "color": color,
            "flag_layout": flay,
            "flag_c1": c1,
            "flag_c2": c2,
            "flag_c3": c3,
            "flag_emblem": emb,
            "government": gov,
            "ai_archetype": ai,
            "gdp": gdp,
            "alliance_id": al_id,
            "cap_x": cx,
            "cap_y": cy,
            "starting_techs": stechs,
        })

    meta = {
        "map_standard": "Russian Cartographic Standard (Yandex Maps / Rosreestr 2026)",
        "yandex_geocoded_cities": yandex_hits,
        "width": WIDTH,
        "height": HEIGHT,
        "countries": countries_out,
        "regions": regions_out,
        "alliances": ALLIANCES,
    }
    (OUT_DIR / "world_metadata.json").write_text(json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"Baked Modern World map: {len(countries_out)} countries, {len(regions_out)} regions/cities, Yandex API hits={yandex_hits}.")


if __name__ == "__main__":
    main()
