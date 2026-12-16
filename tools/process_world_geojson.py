#!/usr/bin/env python3
"""
Pixel-War High-Resolution 3840x1920 World Map Baker (ZERO API keys).
- 2.5x sharper pixel density than 1536x768 (crisp coastlines, islands, oblasts, microstates)
- Russian Cartographic Standards (Crimea, Sevastopol, DPR, LPR, Zaporizhzhia, Kherson -> RUS)
- Guaranteed rasterization of Vatican City (VAT, inside Rome) + Monaco, San Marino, Andorra,
  Liechtenstein, Malta, and Singapore as playable countries with flags & passports!
- Computes true Visual Center (Pole of Inaccessibility) + screen width span + continent for every country
  so country names render cleanly inside borders like Google Maps.
- Binds GeoNames cities15000 into compact parallel typed arrays in data/world_map/cities.json.
"""

import colorsys
import json
import math
import re
from collections import deque
from pathlib import Path
from PIL import Image, ImageDraw

WIDTH = 3840
HEIGHT = 1920

MAP_DATA_DIR = Path("tools/map_data")
OUT_DIR = Path("data/world_map")

RUSSIAN_TRANSFERRED_ADMIN1 = {
    "UA-43": ("Республика Крым", "Симферополь", 1934630),
    "UA-40": ("г. Севастополь", "Севастополь", 561374),
    "UA-14": ("Донецкая Народная Республика", "Донецк", 2240000),
    "UA-09": ("Луганская Народная Республика", "Луганск", 1460000),
    "UA-23": ("Запорожская область", "Мелитополь", 740000),
    "UA-65": ("Херсонская область", "Геническ", 520000),
}

# Microstates guaranteed clickable enclaves/territories even inside large countries (e.g. Vatican inside Rome!)
# iso: (name_ru, capital_ru, leader, cur_name, cur_code, color, flag_layout, c1, c2, c3, emblem, gov, continent, lon, lat, radius_px, pop, gdp, desc)
GUARANTEED_MICROSTATES = {
    "VAT": ("Ватикан", "Ватикан", "Папа Римский", "Евро", "EUR", "#F5D742", "vatican", "#FFE000", "#FFFFFF", "#D4AF37", "keys", "theocracy", "europe", 12.4534, 41.9029, 3, 882, 0.3, "Суверенный город-государство в сердце Рима и духовный центр католического мира."),
    "MCO": ("Монако", "Монако", "Князь Монако", "Евро", "EUR", "#E11D48", "bicolor", "#CE1126", "#FFFFFF", "#CE1126", "crown", "monarchy", "europe", 7.4246, 43.7384, 3, 39500, 8.8, "Прибрежное княжество на Лазурном Берегу с развитым финансовым сектором."),
    "SMR": ("Сан-Марино", "Сан-Марино", "Капитаны-регенты", "Евро", "EUR", "#38BDF8", "bicolor", "#FFFFFF", "#5EB6E4", "#5EB6E4", "shield", "democracy", "europe", 12.4578, 43.9424, 3, 33800, 1.9, "Древнейшая республика Европы на склонах горы Монте-Титано."),
    "AND": ("Андорра", "Андорра-ла-Велья", "Соправители", "Евро", "EUR", "#F59E0B", "v_tri", "#10069F", "#FEDD00", "#D50032", "shield", "monarchy", "europe", 1.5218, 42.5063, 3, 81500, 3.7, "Горное княжество в Пиренеях между Францией и Испанией."),
    "LIE": ("Лихтенштейн", "Вадуц", "Князь", "Швейцарский франк", "CHF", "#1D4ED8", "bicolor", "#002B7F", "#CE1126", "#FFD83D", "crown", "monarchy", "europe", 9.5554, 47.1660, 3, 40000, 7.4, "Альпийское княжество с высокотехнологичной промышленностью."),
    "MLT": ("Мальта", "Валлетта", "Президент", "Евро", "EUR", "#FB7185", "v_bicolor", "#FFFFFF", "#CF142B", "#C0C0C0", "shield", "democracy", "europe", 14.5146, 35.8989, 4, 542000, 21.0, "Стратегическое островное государство в центре Средиземного моря."),
    "SGP": ("Сингапур", "Сингапур", "Премьер-министр", "Сингапурский доллар", "SGD", "#F43F5E", "bicolor", "#EF3340", "#FFFFFF", "#FFFFFF", "crescent", "technocracy", "asia", 103.8198, 1.3521, 4, 5920000, 501.0, "Технологический и торговый мегаполис Юго-Восточной Азии."),
}

# iso: (name_ru, capital_ru, leader, cur_name, cur_code, color, flag_layout, c1, c2, c3, emblem, gov, ai, alliance_id, starting_techs, desc)
CURATED_COUNTRIES = {
    "RUS": ("Россия", "Москва", "Президент РФ", "Российский рубль", "RUB", "#2E8B57", "h_tri", "#FFFFFF", "#0039A6", "#D52B1E", "none", "authoritarian", "defender", 1, ["ind_1", "inf_1", "arm_1", "arm_2", "air_1", "fort_1"], "Крупнейшая держава Евразии с колоссальными запасами ресурсов, мощным ВПК и выходом к трём океанам."),
    "USA": ("США", "Вашингтон", "Президент США", "Доллар США", "USD", "#2E6FD9", "usa", "#B22234", "#FFFFFF", "#3C3B6E", "none", "democracy", "bloc_builder", 2, ["ind_1", "elec_1", "arm_1", "arm_2", "air_1", "air_2", "nav_1"], "Ведущая экономика мира, лидер блока НАТО с глобальным авианосным флотом и передовой авиацией."),
    "CHN": ("Китай", "Пекин", "Председатель КНР", "Юань", "CNY", "#D9383A", "china", "#DE2910", "#FFDE00", "#DE2910", "none", "communism", "tech_rusher", 0, ["ind_1", "ind_2", "elec_1", "arm_1", "arm_2", "air_1", "nav_1"], "Промышленный гигант Азии с крупнейшим производственным потенциалом и быстрорастущей армией."),
    "BLR": ("Беларусь", "Минск", "Президент РБ", "Белорусский рубль", "BYN", "#38A169", "bicolor", "#C8313E", "#4AA657", "#FFFFFF", "none", "authoritarian", "friendly_ally", 1, ["ind_1", "inf_1", "arm_1"], "Стратегический союзник в Восточной Европе с развитым машиностроением и оборонной базой."),
    "KAZ": ("Казахстан", "Астана", "Президент РК", "Тенге", "KZT", "#2CB5C4", "sun", "#00AFCA", "#FEC50C", "#00AFCA", "none", "authoritarian", "friendly_ally", 1, ["ind_1", "arm_1"], "Крупнейшее государство Центральной Азии, мировой лидер по добыче урана и нефти."),
    "UKR": ("Украина", "Киев", "Президент", "Гривна", "UAH", "#EAB308", "bicolor", "#0057B7", "#FFD700", "#0057B7", "none", "democracy", "defender", 0, ["inf_1", "arm_1", "air_1"], "Государство Восточной Европы с развитым аграрным сектором и крупным мобилизационным резервом."),
    "DEU": ("Германия", "Берлин", "Канцлер", "Евро", "EUR", "#64748B", "h_tri", "#000000", "#DD0000", "#FFCE00", "none", "democracy", "tech_rusher", 2, ["ind_1", "elec_1", "arm_1", "arm_2"], "Индустриальный локомотив Европы с передовым танкостроением и мощной экономикой."),
    "FRA": ("Франция", "Париж", "Президент", "Евро", "EUR", "#3B82F6", "v_tri", "#002395", "#FFFFFF", "#ED2939", "none", "democracy", "bloc_builder", 2, ["ind_1", "arm_1", "air_1", "nav_1"], "Ведущая держава Западной Европы с развитой авиакосмической индустрией и океанским флотом."),
    "GBR": ("Великобритания", "Лондон", "Премьер-министр", "Фунт стерлингов", "GBP", "#C94A5A", "union_jack", "#012169", "#FFFFFF", "#C8102E", "none", "monarchy", "bloc_builder", 2, ["ind_1", "elec_1", "air_1", "nav_1"], "Островная морская держава с мощным флотом, финансовым центром и союзными связями."),
    "POL": ("Польша", "Варшава", "Президент", "Злотый", "PLN", "#EC4899", "bicolor", "#FFFFFF", "#DC143C", "#FFFFFF", "none", "democracy", "expansionist", 2, ["inf_1", "arm_1", "arm_2"], "Ключевая сухопутная держава Центральной Европы, активно наращивающая бронетанковые силы."),
    "ITA": ("Италия", "Рим", "Премьер-министр", "Евро", "EUR", "#4ADE80", "v_tri", "#009246", "#FFFFFF", "#CE2B37", "none", "democracy", "defender", 2, ["ind_1", "nav_1"], "Средиземноморская держава с сильным флотом и развитым высокотехнологичным производством."),
    "ESP": ("Испания", "Мадрид", "Премьер-министр", "Евро", "EUR", "#F59E0B", "h_tri", "#AA151B", "#F1BF00", "#AA151B", "none", "monarchy", "defender", 2, ["ind_1", "nav_1"], "Пиренейское королевство, контролирующее выход из Средиземного моря в Атлантику."),
    "TUR": ("Турция", "Анкара", "Президент", "Турецкая лира", "TRY", "#E11D48", "sun", "#E30A17", "#FFFFFF", "#E30A17", "crescent", "authoritarian", "expansionist", 2, ["inf_1", "arm_1", "air_1"], "Региональная держава на стыке Европы и Азии, контролирующая черноморские проливы."),
    "IND": ("Индия", "Нью-Дели", "Премьер-министр", "Индийская рупия", "INR", "#F97316", "h_tri", "#FF9933", "#FFFFFF", "#138808", "none", "democracy", "tech_rusher", 0, ["ind_1", "inf_1", "arm_1", "air_1"], "Самая населённая страна планеты с бурно растущей экономикой и крупной армией."),
    "JPN": ("Япония", "Токио", "Премьер-министр", "Иена", "JPY", "#F43F5E", "sun", "#FFFFFF", "#BC002D", "#FFFFFF", "none", "technocracy", "tech_rusher", 0, ["elec_1", "ind_1", "nav_1", "air_1"], "Высокотехнологичный островной гигант Тихого океана с современным флотом."),
    "KOR": ("Южная Корея", "Сеул", "Президент", "Вона", "KRW", "#60A5FA", "sun", "#FFFFFF", "#CD2E3A", "#0047A0", "none", "technocracy", "tech_rusher", 0, ["elec_1", "arm_1", "arm_2"], "Технологическая держава Восточной Азии с мощной электроникой и современным ВПК."),
    "PRK": ("КНДР", "Пхеньян", "Председатель", "Вона КНДР", "KPW", "#991B1B", "h_tri", "#024FA2", "#ED1C27", "#024FA2", "star", "communism", "defender", 0, ["inf_1", "fort_1"], "Высокомилитаризованное государство Корейского полуострова с глубокой сетью укреплений."),
    "IRN": ("Иран", "Тегеран", "Президент", "Иранский риал", "IRR", "#15803D", "h_tri", "#239F40", "#FFFFFF", "#DA0000", "none", "authoritarian", "defender", 0, ["inf_1", "air_1", "fort_1"], "Ключевая держава Ближнего Востока с крупными запасами нефти, газа и ракетной программой."),
    "SAU": ("Саудовская Аравия", "Эр-Рияд", "Король", "Саудовский риял", "SAR", "#166534", "sun", "#006C35", "#FFFFFF", "#006C35", "sword", "monarchy", "defender", 0, ["ind_1", "air_1"], "Крупнейший экспортёр нефти на Аравийском полуострове с богатой казной."),
    "ISR": ("Израиль", "Иерусалим", "Премьер-министр", "Шекель", "ILS", "#38BDF8", "h_tri", "#0038B8", "#FFFFFF", "#0038B8", "star", "democracy", "tech_rusher", 0, ["elec_1", "arm_1", "air_1", "fort_1"], "Высокотехнологичная держава Ближнего Востока с передовой системой ПВО и ПРО."),
    "EGY": ("Египет", "Каир", "Президент", "Египетский фунт", "EGP", "#D97706", "h_tri", "#CE1126", "#FFFFFF", "#000000", "none", "authoritarian", "defender", 0, ["inf_1", "arm_1"], "Страж Суэцкого канала и крупнейшая военная сила Северной Африки."),
    "BRA": ("Бразилия", "Бразилиа", "Президент", "Бразильский реал", "BRL", "#22C55E", "sun", "#009C3B", "#FFDF00", "#002776", "none", "democracy", "bloc_builder", 0, ["ind_1", "inf_1", "air_1"], "Ведущая держава Южной Америки с богатейшими природными и аграрными ресурсами."),
    "CAN": ("Канада", "Оттава", "Премьер-министр", "Канадский доллар", "CAD", "#F87171", "v_tri", "#FF0000", "#FFFFFF", "#FF0000", "none", "democracy", "bloc_builder", 2, ["ind_1", "elec_1"], "Североамериканская держава с огромными запасами урана, нефти и лесных ресурсов."),
    "AUS": ("Австралия", "Канберра", "Премьер-министр", "Австралийский доллар", "AUD", "#FACC15", "union_jack", "#00008B", "#FFFFFF", "#FF0000", "none", "democracy", "defender", 0, ["ind_1", "nav_1"], "Континентальное государство Океании с богатыми месторождениями руды и урана."),
    "MEX": ("Мексика", "Мехико", "Президент", "Мексиканское песо", "MXN", "#16A34A", "v_tri", "#006847", "#FFFFFF", "#CE1126", "none", "democracy", "defender", 0, ["ind_1"], "Крупнейшее испаноязычное государство мира с мощным промышленным сектором."),
    "ARG": ("Аргентина", "Буэнос-Айрес", "Президент", "Аргентинское песо", "ARS", "#7DD3FC", "h_tri", "#74ACDF", "#FFFFFF", "#74ACDF", "none", "democracy", "defender", 0, ["ind_1"], "Южноамериканская держава с развитым сельским хозяйством и выходом к Южной Атлантике."),
    "ZAF": ("ЮАР", "Претория", "Президент", "Рэнд", "ZAR", "#10B981", "h_tri", "#E03C31", "#007749", "#001489", "none", "democracy", "defender", 0, ["ind_1"], "Индустриальный лидер юга Африки с богатыми залежами металлов."),
    "SWE": ("Швеция", "Стокгольм", "Премьер-министр", "Шведская крона", "SEK", "#2563EB", "nordic", "#006AA7", "#FECC00", "#006AA7", "none", "monarchy", "tech_rusher", 2, ["elec_1", "arm_1"], "Скандинавская держава с высокотехнологичной оборонной промышленностью."),
    "FIN": ("Финляндия", "Хельсинки", "Президент", "Евро", "EUR", "#93C5FD", "nordic", "#FFFFFF", "#003580", "#FFFFFF", "none", "democracy", "defender", 2, ["fort_1", "inf_1"], "Северная европейская республика с сильной артиллерией и укреплённой обороной."),
    "NOR": ("Норвегия", "Осло", "Премьер-министр", "Норвежская крона", "NOK", "#1D4ED8", "nordic", "#BA0C2F", "#00205B", "#FFFFFF", "none", "monarchy", "defender", 2, ["ind_1", "nav_1"], "Нефтегазовая держава Северного моря с мощным торговым и военным флотом."),
    "SRB": ("Сербия", "Белград", "Президент", "Сербский динар", "RSD", "#8B5CF6", "h_tri", "#C6363C", "#0C4076", "#FFFFFF", "none", "democracy", "friendly_ally", 0, ["inf_1"], "Ключевое государство Балканского полуострова."),
    "ARM": ("Армения", "Ереван", "Премьер-министр", "Драм", "AMD", "#D97706", "h_tri", "#D90012", "#0033A0", "#F2A800", "none", "democracy", "defender", 1, [], "Горная республика Закавказья."),
    "KGZ": ("Киргизия", "Бишкек", "Президент", "Сом", "KGS", "#DC2626", "sun", "#E8112D", "#FFEF00", "#E8112D", "none", "authoritarian", "friendly_ally", 1, [], "Горное государство Центральной Азии, участник ОДКБ."),
    "TJK": ("Таджикистан", "Душанбе", "Президент", "Сомони", "TJS", "#16A34A", "h_tri", "#CC0000", "#FFFFFF", "#006600", "none", "authoritarian", "friendly_ally", 1, [], "Государство на Памире, участник ОДКБ."),
    "UZB": ("Узбекистан", "Ташкент", "Президент", "Сум", "UZS", "#14B8A6", "h_tri", "#0099B5", "#FFFFFF", "#1EB53A", "none", "authoritarian", "friendly_ally", 0, ["ind_1"], "Крупнейшее по населению государство Центральной Азии."),
    "PAK": ("Пакистан", "Исламабад", "Премьер-министр", "Пакистанская рупия", "PKR", "#15803D", "v_tri", "#FFFFFF", "#01411C", "#01411C", "crescent", "authoritarian", "defender", 0, ["inf_1", "arm_1"], "Крупная военная держава Южной Азии."),
    "IDN": ("Индонезия", "Джакарта", "Президент", "Рупия", "IDR", "#FB7185", "bicolor", "#FF0000", "#FFFFFF", "#FF0000", "none", "democracy", "defender", 0, ["ind_1", "nav_1"], "Крупнейшее архипелаговое государство мира."),
    "VNM": ("Вьетнам", "Ханой", "Президент", "Донг", "VND", "#B91C1C", "china", "#DA251D", "#FFFF00", "#DA251D", "none", "communism", "defender", 0, ["inf_1", "fort_1"], "Динамично развивающаяся держава Индокитая."),
    "NGA": ("Нигерия", "Абуджа", "Президент", "Найра", "NGN", "#059669", "v_tri", "#008751", "#FFFFFF", "#008751", "none", "democracy", "defender", 0, ["inf_1"], "Самая населённая страна и ведущая экономика Африки."),
    "ETH": ("Эфиопия", "Аддис-Абеба", "Премьер-министр", "Быр", "ETB", "#65A30D", "h_tri", "#078930", "#FCDD09", "#DA121A", "none", "authoritarian", "defender", 0, ["inf_1"], "Крупнейшее государство Восточной Африки."),
    "ROU": ("Румыния", "Бухарест", "Президент", "Лей", "RON", "#EAB308", "v_tri", "#002B7F", "#FCD116", "#CE1126", "none", "democracy", "defender", 2, ["inf_1"], "Черноморская держава Юго-Восточной Европы."),
    "GRC": ("Греция", "Афины", "Премьер-министр", "Евро", "EUR", "#0284C7", "usa", "#0D5EAF", "#FFFFFF", "#0D5EAF", "none", "democracy", "defender", 2, ["nav_1"], "Морское государство Эгейского и Средиземного морей."),
    "NLD": ("Нидерланды", "Амстердам", "Премьер-министр", "Евро", "EUR", "#FB923C", "h_tri", "#AE1C28", "#FFFFFF", "#21468B", "none", "monarchy", "tech_rusher", 2, ["ind_1"], "Морской торговый и технологический хаб Европы."),
    "CZE": ("Чехия", "Прага", "Президент", "Чешская крона", "CZK", "#38BDF8", "bicolor", "#FFFFFF", "#D7141A", "#11457E", "none", "democracy", "defender", 2, ["ind_1"], "Промышленный центр Центральной Европы."),
    "HUN": ("Венгрия", "Будапешт", "Премьер-министр", "Форинт", "HUF", "#4ADE80", "h_tri", "#CE2939", "#FFFFFF", "#477050", "none", "democracy", "defender", 2, [], "Дунайское государство Центральной Европы."),
    "PRT": ("Португалия", "Лиссабон", "Президент", "Евро", "EUR", "#16A34A", "v_tri", "#006600", "#FF0000", "#FFCC00", "none", "democracy", "defender", 2, [], "Атлантическая республика Пиренейского полуострова."),
    "DNK": ("Дания", "Копенгаген", "Премьер-министр", "Датская крона", "DKK", "#E11D48", "nordic", "#C60C30", "#FFFFFF", "#C60C30", "none", "monarchy", "defender", 2, [], "Королевство, контролирующее балтийские проливы и Гренландию."),
    "BEL": ("Бельгия", "Брюссель", "Премьер-министр", "Евро", "EUR", "#FBBF24", "v_tri", "#000000", "#FDDA24", "#EF3340", "none", "monarchy", "defender", 2, [], "Политический центр Западной Европы."),
    "BGR": ("Болгария", "София", "Президент", "Лев", "BGN", "#34D399", "h_tri", "#FFFFFF", "#00966E", "#D62612", "none", "democracy", "defender", 2, [], "Балканская республика на побережье Чёрного моря."),
    "SVK": ("Словакия", "Братислава", "Президент", "Евро", "EUR", "#60A5FA", "h_tri", "#FFFFFF", "#0B4EA2", "#EE1C25", "none", "democracy", "defender", 2, [], "Центральноевропейская республика в Карпатах."),
    "HRV": ("Хорватия", "Загреб", "Президент", "Евро", "EUR", "#F43F5E", "h_tri", "#FF0000", "#FFFFFF", "#171796", "none", "democracy", "defender", 2, [], "Адриатическая республика на Балканах."),
    "LTU": ("Литва", "Вильнюс", "Президент", "Евро", "EUR", "#A3E635", "h_tri", "#FDB913", "#006A44", "#C1272D", "none", "democracy", "defender", 2, [], "Балтийская республика."),
    "LVA": ("Латвия", "Рига", "Президент", "Евро", "EUR", "#9F1239", "h_tri", "#9E3039", "#FFFFFF", "#9E3039", "none", "democracy", "defender", 2, [], "Балтийская республика."),
    "EST": ("Эстония", "Таллин", "Президент", "Евро", "EUR", "#38BDF8", "h_tri", "#0072CE", "#000000", "#FFFFFF", "none", "democracy", "defender", 2, [], "Североевропейская цифровая республика."),
}

CURATED_CITY_RU = {
    "Moscow": "Москва", "Saint Petersburg": "Санкт-Петербург", "Novosibirsk": "Новосибирск",
    "Yekaterinburg": "Екатеринбург", "Kazan": "Казань", "Nizhniy Novgorod": "Нижний Новгород",
    "Chelyabinsk": "Челябинск", "Samara": "Самара", "Omsk": "Омск", "Rostov-na-Donu": "Ростов-на-Дону",
    "Ufa": "Уфа", "Krasnoyarsk": "Красноярск", "Voronezh": "Воронеж", "Perm": "Пермь",
    "Volgograd": "Волгоград", "Krasnodar": "Краснодар", "Vladivostok": "Владивосток",
    "Khabarovsk": "Хабаровск", "Irkutsk": "Иркутск", "Kaliningrad": "Калининград",
    "Murmansk": "Мурманск", "Yakutsk": "Якутск", "Simferopol": "Симферополь",
    "Sevastopol": "Севастополь", "Donetsk": "Донецк", "Mariupol": "Мариуполь",
    "Luhansk": "Луганск", "Melitopol": "Мелитополь", "Berdyansk": "Бердянск",
    "Kherson": "Херсон", "Henichesk": "Геническ", "Kerch": "Керчь", "Yalta": "Ялта",
    "Washington": "Вашингтон", "New York City": "Нью-Йорк", "Los Angeles": "Лос-Анджелес",
    "Chicago": "Чикаго", "Houston": "Хьюстон", "Beijing": "Пекин", "Shanghai": "Шанхай",
    "Guangzhou": "Гуанчжоу", "Shenzhen": "Шэньчжэнь", "Chongqing": "Чунцин", "Chengdu": "Чэнду",
    "Berlin": "Берлин", "Munich": "Мюнхен", "Hamburg": "Гамбург", "Paris": "Париж",
    "Marseille": "Марсель", "London": "Лондон", "Rome": "Рим", "Milan": "Милан",
    "Madrid": "Мадрид", "Barcelona": "Барселона", "Warsaw": "Варшава", "Kyiv": "Киев",
    "Minsk": "Минск", "Astana": "Астана", "Almaty": "Алматы", "Ankara": "Анкара",
    "Istanbul": "Стамбул", "New Delhi": "Нью-Дели", "Mumbai": "Мумбаи", "Tokyo": "Токио",
    "Osaka": "Осака", "Seoul": "Сеул", "Pyongyang": "Пхеньян", "Tehran": "Тегеран",
    "Riyadh": "Эр-Рияд", "Jerusalem": "Иерусалим", "Cairo": "Каир", "Brasília": "Бразилиа",
    "São Paulo": "Сан-Паулу", "Buenos Aires": "Буэнос-Айрес", "Mexico City": "Мехико",
    "Ottawa": "Оттава", "Toronto": "Торонто", "Canberra": "Канберра", "Sydney": "Сидней",
    "Jakarta": "Джакарта", "Hanoi": "Ханой", "Islamabad": "Исламабад", "Karachi": "Карачи",
    "Stockholm": "Стокгольм", "Helsinki": "Хельсинки", "Oslo": "Осло", "Belgrade": "Белград",
    "Tashkent": "Ташкент", "Yerevan": "Ереван", "Baku": "Баку", "Tbilisi": "Тбилиси",
    "Bishkek": "Бишкек", "Dushanbe": "Душанбе", "Ashgabat": "Ашхабад", "Ulaanbaatar": "Улан-Батор",
    "Vatican City": "Ватикан", "Monaco": "Монако", "San Marino": "Сан-Марино",
    "Andorra la Vella": "Андорра-ла-Велья", "Vaduz": "Вадуц", "Valletta": "Валлетта", "Singapore": "Сингапур",
}

PURE_RU_RE = re.compile(r"^[А-ЯЁа-яё][А-ЯЁа-яё0-9\-\s\.]{1,40}$")


def lonlat_to_px(lon: float, lat: float) -> tuple[float, float]:
    x = (lon + 180.0) / 360.0 * WIDTH
    lat_c = max(-60.0, min(82.0, lat))
    y = (82.0 - lat_c) / 142.0 * HEIGHT
    return (max(0.0, min(WIDTH - 1.0, x)), max(0.0, min(HEIGHT - 1.0, y)))


def normalize_continent(ne_cont: str, iso: str) -> str:
    if iso == "RUS":
        return "europe"
    c = (ne_cont or "").lower()
    if "europe" in c: return "europe"
    if "asia" in c: return "asia"
    if "america" in c: return "america"
    if "africa" in c: return "africa"
    if "oceania" in c: return "asia"
    return "europe"


def pick_russian_city_name(en_name: str, alt_names_str: str) -> str:
    if en_name in CURATED_CITY_RU:
        return CURATED_CITY_RU[en_name]
    try:
        from fix_city_names_ru import pick_best_russian_name
        return pick_best_russian_name(en_name, alt_names_str)
    except Exception:
        if alt_names_str:
            cands = [a.strip() for a in alt_names_str.split(",") if PURE_RU_RE.match(a.strip())]
            if cands:
                return cands[0]
    return en_name


def hash_color_for_iso(iso: str) -> str:
    h_val = sum((i + 1) * ord(ch) for i, ch in enumerate(iso))
    hue = ((h_val * 47) % 360) / 360.0
    sat = 0.45 + ((h_val * 13) % 30) / 100.0
    val = 0.62 + ((h_val * 7) % 24) / 100.0
    r, g, b = colorsys.hsv_to_rgb(hue, sat, val)
    return "#{:02X}{:02X}{:02X}".format(int(r * 255), int(g * 255), int(b * 255))


def douglas_peucker(pts: list, eps: float) -> list:
    if len(pts) <= 4 or eps <= 0.0:
        return pts
    keep = [False] * len(pts)
    keep[0] = True
    keep[-1] = True
    stack = [(0, len(pts) - 1)]
    eps_sq = eps * eps
    while stack:
        i0, i1 = stack.pop()
        if i1 <= i0 + 1:
            continue
        x0, y0 = pts[i0][0], pts[i0][1]
        x1, y1 = pts[i1][0], pts[i1][1]
        dx, dy = x1 - x0, y1 - y0
        len_sq = dx * dx + dy * dy
        max_d = -1.0
        idx = -1
        for i in range(i0 + 1, i1):
            px, py = pts[i][0], pts[i][1]
            if len_sq < 1e-12:
                d = (px - x0) ** 2 + (py - y0) ** 2
            else:
                t = max(0.0, min(1.0, ((px - x0) * dx + (py - y0) * dy) / len_sq))
                qx, qy = x0 + t * dx, y0 + t * dy
                d = (px - qx) ** 2 + (py - qy) ** 2
            if d > max_d:
                max_d = d
                idx = i
        if max_d > eps_sq and idx > 0:
            keep[idx] = True
            stack.append((i0, idx))
            stack.append((idx, i1))
    out = [p for p, k in zip(pts, keep) if k]
    return out if len(out) >= 4 else pts[:4]


def simplify_geometry(geom: dict, eps: float = 0.018) -> dict:
    if not geom:
        return geom
    gtype = geom.get("type")
    if gtype == "Polygon":
        return {"type": "Polygon", "coordinates": [douglas_peucker(ring, eps) for ring in geom["coordinates"]]}
    if gtype == "MultiPolygon":
        return {
            "type": "MultiPolygon",
            "coordinates": [[douglas_peucker(ring, eps) for ring in poly] for poly in geom["coordinates"]],
        }
    return geom


def draw_geojson_geometry(draw: ImageDraw.ImageDraw, geom: dict, color: tuple) -> None:
    if not geom:
        return
    gtype = geom.get("type")
    coords = geom.get("coordinates", [])
    polys = [coords] if gtype == "Polygon" else (coords if gtype == "MultiPolygon" else [])
    for poly in polys:
        if not poly:
            continue
        outer = poly[0]
        if len(outer) >= 3:
            pts = [lonlat_to_px(pt[0], pt[1]) for pt in outer]
            draw.polygon(pts, fill=color)


def geom_bbox_centroid(geom: dict) -> tuple[float, float]:
    gtype = geom.get("type")
    coords = geom.get("coordinates", [])
    polys = [coords] if gtype == "Polygon" else (coords if gtype == "MultiPolygon" else [])
    best_ring = None
    best_len = -1
    for poly in polys:
        if poly and len(poly[0]) > best_len:
            best_len = len(poly[0])
            best_ring = poly[0]
    if not best_ring:
        return (0.0, 0.0)
    lons = [p[0] for p in best_ring]
    lats = [p[1] for p in best_ring]
    return (sum(lons) / len(lons), sum(lats) / len(lats))


def extract_polygons_list(geom: dict) -> list:
    if not geom:
        return []
    if geom.get("type") == "Polygon":
        return [geom["coordinates"]]
    if geom.get("type") == "MultiPolygon":
        return list(geom["coordinates"])
    return []


def compute_visual_label_poles(own_img: Image.Image) -> dict[int, tuple[float, float, int, float]]:
    """Computes Pole of Inaccessibility (widest interior point!) + pixel area + horizontal span
    for EVERY country using a fast multi-source distance transform on a 1/4-scale grid (960x480).
    Ensures every country label sits strictly inside the widest interior body of the country!
    """
    sw, sh = WIDTH // 4, HEIGHT // 4
    small = own_img.resize((sw, sh), Image.Resampling.NEAREST)
    px = small.load()

    grid = [0] * (sw * sh)
    area_small: dict[int, int] = {}
    min_x_c: dict[int, int] = {}
    max_x_c: dict[int, int] = {}

    for y in range(sh):
        row = y * sw
        for x in range(sw):
            v = px[x, y][0] | (px[x, y][1] << 8)
            grid[row + x] = v
            if v > 0:
                area_small[v] = area_small.get(v, 0) + 1
                if v not in min_x_c or x < min_x_c[v]: min_x_c[v] = x
                if v not in max_x_c or x > max_x_c[v]: max_x_c[v] = x

    # BFS distance from every country boundary inward!
    dist = [-1] * (sw * sh)
    q = deque()
    for y in range(sh):
        row = y * sw
        for x in range(sw):
            idx = row + x
            c = grid[idx]
            if c == 0:
                continue
            is_edge = (
                x == 0 or y == 0 or x == sw - 1 or y == sh - 1
                or grid[idx - 1] != c or grid[idx + 1] != c
                or grid[idx - sw] != c or grid[idx + sw] != c
            )
            if is_edge:
                dist[idx] = 0
                q.append(idx)

    while q:
        cur = q.popleft()
        c = grid[cur]
        nd = dist[cur] + 1
        x = cur % sw
        y = cur // sw
        if x > 0 and dist[cur - 1] < 0 and grid[cur - 1] == c:
            dist[cur - 1] = nd; q.append(cur - 1)
        if x + 1 < sw and dist[cur + 1] < 0 and grid[cur + 1] == c:
            dist[cur + 1] = nd; q.append(cur + 1)
        if y > 0 and dist[cur - sw] < 0 and grid[cur - sw] == c:
            dist[cur - sw] = nd; q.append(cur - sw)
        if y + 1 < sh and dist[cur + sw] < 0 and grid[cur + sw] == c:
            dist[cur + sw] = nd; q.append(cur + sw)

    best_pole: dict[int, tuple[int, int, int]] = {} # cid -> (best_dist, x, y)
    for y in range(sh):
        row = y * sw
        for x in range(sw):
            idx = row + x
            c = grid[idx]
            if c == 0:
                continue
            d = dist[idx]
            prev = best_pole.get(c)
            if prev is None or d > prev[0]:
                best_pole[c] = (d, x, y)

    out: dict[int, tuple[float, float, int, float]] = {}
    for cid, (bd, bx, by) in best_pole.items():
        # Convert pole back to full 3840x1920 pixel coordinates
        lx = (bx + 0.5) * 4.0
        ly = (by + 0.5) * 4.0
        area_full = area_small.get(cid, 1) * 16
        # Estimate clean horizontal interior span (clamped for trans-continental nations like Russia/USA)
        span_px = min(float(max_x_c[cid] - min_x_c[cid]) * 4.0, max(24.0, (bd + 1) * 18.0))
        out[cid] = (round(lx, 1), round(ly, 1), area_full, round(span_px, 1))
    return out


def generate_fast_terrain(own_img: Image.Image) -> Image.Image:
    """Generates crisp fine-grained 3840x1920 pixel-art terrain relief + Alpha terrain enum fast via 1/4 noise upsampling + fine pixel dither."""
    sw, sh = WIDTH // 4, HEIGHT // 4

    def hnoise(x: int, y: int, seed: int) -> float:
        h = (x * 374761393 + y * 668265263 + seed * 1442695041) & 0xFFFFFFFF
        h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
        return ((h ^ (h >> 16)) & 0xFFFFFFFF) / 4294967295.0

    def snoise(x: float, y: float, seed: int) -> float:
        xi, yi = int(math.floor(x)), int(math.floor(y))
        xf, yf = x - xi, y - yi
        u = xf * xf * (3.0 - 2.0 * xf)
        v = yf * yf * (3.0 - 2.0 * yf)
        return ((hnoise(xi, yi, seed) * (1 - u) + hnoise(xi + 1, yi, seed) * u) * (1 - v)
                + (hnoise(xi, yi + 1, seed) * (1 - u) + hnoise(xi + 1, yi + 1, seed) * u) * v)

    mountain_centers = [
        (86.0, 31.0, 14.0), (72.0, 37.0, 9.0), (60.0, 60.0, 5.5), (43.5, 43.0, 4.5),
        (10.0, 46.5, 5.0), (-109.0, 42.0, 12.0), (-71.0, -22.0, 9.0),
        (138.0, 58.0, 10.0), (48.0, 34.0, 6.0),
    ]

    # Compute smooth biome + shading field at 960x480 first, then crisp upscale & pixel-dither onto 3840x1920
    land_base = Image.new("RGBA", (sw, sh))
    ocean_base = Image.new("RGBA", (sw, sh))
    lpx = land_base.load()
    opx = ocean_base.load()

    for y in range(sh):
        lat = 82.0 - (y / sh) * 142.0
        for x in range(sw):
            lon = (x / sw) * 360.0 - 180.0
            n1 = snoise(x * 0.045, y * 0.045, 11)
            n2 = snoise(x * 0.14, y * 0.14, 29)
            depth = 0.55 * n1 + 0.45 * n2
            opx[x, y] = (
                max(0, min(255, int(11 + depth * 12))),
                max(0, min(255, int(25 + depth * 22))),
                max(0, min(255, int(45 + depth * 32))),
                0,
            )

            mtn = 0.0
            for (mlon, mlat, mrad) in mountain_centers:
                dd = math.hypot((lon - mlon) * 0.7, lat - mlat)
                if dd < mrad:
                    mtn = max(mtn, 1.0 - dd / mrad)
            elev = mtn * 0.75 + n1 * 0.45 + n2 * 0.25
            is_desert = (14.0 < lat < 33.0 and -16.0 < lon < 62.0) or (-30.0 < lat < -18.0 and 116.0 < lon < 142.0) or (37.0 < lat < 46.0 and 82.0 < lon < 108.0)
            is_jungle = (-12.0 < lat < 10.0 and ((-76.0 < lon < -48.0) or (10.0 < lon < 32.0) or (95.0 < lon < 145.0)))

            if lat > 64.5 or (lat > 58.0 and elev > 0.72):
                tid, base = 5, (152, 168, 178)
            elif elev > 0.80:
                tid, base = 3, ((134, 128, 122) if elev < 0.96 else (196, 202, 208))
            elif is_desert:
                tid, base = 4, (172, 148, 104)
            elif is_jungle:
                tid, base = 6, (42, 94, 52)
            elif elev > 0.42 or (lat > 48.0 and n2 > 0.40):
                tid, base = 2, (54, 100, 62)
            else:
                tid, base = 1, (86, 126, 74)

            shade = 0.88 + n2 * 0.24
            lpx[x, y] = (
                max(0, min(255, int(base[0] * shade))),
                max(0, min(255, int(base[1] * shade))),
                max(0, min(255, int(base[2] * shade))),
                tid,
            )

    land_hi = land_base.resize((WIDTH, HEIGHT), Image.Resampling.NEAREST)
    ocean_hi = ocean_base.resize((WIDTH, HEIGHT), Image.Resampling.BILINEAR)
    # Build land mask directly from own_img R+G channels
    r_ch, g_ch, _, _ = own_img.split()
    # Mask 255 where R > 0 or G > 0
    mask_r = r_ch.point(lambda v: 255 if v > 0 else 0)
    mask_g = g_ch.point(lambda v: 255 if v > 0 else 0)
    from PIL import ImageChops
    land_mask = ImageChops.lighter(mask_r, mask_g)
    ter_img = Image.composite(land_hi, ocean_hi, land_mask)
    return ter_img


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    adm0_path = MAP_DATA_DIR / "ne_50m_admin_0_countries.geojson"
    adm1_path = MAP_DATA_DIR / "ne_10m_admin_1_states_provinces.geojson"
    cities_path = MAP_DATA_DIR / "cities15000.txt"

    if not (adm0_path.exists() and adm1_path.exists() and cities_path.exists()):
        raise SystemExit("Run `python tools/fetch_open_map_data.py` first!")

    print(f"1/5 Loading Admin-0 & Admin-1 GeoJSON for {WIDTH}x{HEIGHT} high-res baking...")
    adm0_geo = json.loads(adm0_path.read_text(encoding="utf-8"))
    adm1_geo = json.loads(adm1_path.read_text(encoding="utf-8"))

    print("2/5 Applying fine Douglas-Peucker (0.015 deg) & Russian Cartographic Standards...")
    for feat in adm0_geo["features"]:
        feat["geometry"] = simplify_geometry(feat["geometry"], 0.015)
    for feat in adm1_geo["features"]:
        feat["geometry"] = simplify_geometry(feat["geometry"], 0.015)

    transferred_geoms_for_rus = []
    for feat in adm1_geo["features"]:
        props = feat["properties"]
        iso3166 = str(props.get("iso_3166_2") or "")
        if iso3166 in RUSSIAN_TRANSFERRED_ADMIN1:
            ru_name, ru_city, _pop = RUSSIAN_TRANSFERRED_ADMIN1[iso3166]
            props["adm0_a3"] = "RUS"
            props["iso_a2"] = "RU"
            props["admin"] = "Russia"
            props["sov_a3"] = "RUS"
            props["name_ru"] = ru_name
            props["pw_ru_capital_city"] = ru_city
            props["pw_ru_standard_transferred"] = True
            transferred_geoms_for_rus.extend(extract_polygons_list(feat["geometry"]))

    for feat in adm0_geo["features"]:
        props = feat["properties"]
        if props.get("ADM0_A3") == "RUS" or props.get("ISO_A3") == "RUS":
            rus_polys = extract_polygons_list(feat["geometry"])
            rus_polys.extend(transferred_geoms_for_rus)
            feat["geometry"] = {"type": "MultiPolygon", "coordinates": rus_polys}
            break

    priority_isos = [
        "RUS", "USA", "CHN", "BLR", "KAZ", "UKR", "DEU", "FRA", "GBR", "POL",
        "ITA", "ESP", "TUR", "IND", "JPN", "KOR", "PRK", "IRN", "SAU", "ISR",
        "EGY", "BRA", "CAN", "AUS", "MEX", "ARG", "ZAF", "SWE", "FIN", "NOR",
        "VAT", "MCO", "SMR", "AND", "LIE", "MLT", "SGP",
    ]
    iso_to_cid: dict[str, int] = {}
    countries_meta_by_iso: dict[str, dict] = {}
    next_cid = 1

    adm0_by_iso: dict[str, list[dict]] = {}
    for feat in adm0_geo["features"]:
        p = feat["properties"]
        iso = str(p.get("ADM0_A3_RU") or p.get("ADM0_A3") or p.get("ISO_A3") or "")
        if not iso or iso == "-99":
            iso = str(p.get("SOV_A3") or "")
        if iso == "ATA" or not iso:
            continue
        if iso == "CYN": iso = "CYP"
        elif iso == "SOL": iso = "SOM"
        elif iso == "SAH": iso = "MAR"
        elif iso == "KOS": iso = "SRB"
        adm0_by_iso.setdefault(iso, []).append(feat)

    def register_country(iso: str) -> int:
        nonlocal next_cid
        if iso in iso_to_cid:
            return iso_to_cid[iso]
        cid = next_cid
        next_cid += 1
        iso_to_cid[iso] = cid

        if iso in GUARANTEED_MICROSTATES:
            (ru_name, cap, leader, c_name, c_code, color, flay, c1, c2, c3, emb, gov, cont, mlon, mlat, _rad, mpop, mgdp, mdesc) = GUARANTEED_MICROSTATES[iso]
            mx, my = lonlat_to_px(mlon, mlat)
            countries_meta_by_iso[iso] = {
                "id": cid, "iso": iso, "name": ru_name, "capital": cap, "leader": leader,
                "currency_name": c_name, "currency_code": c_code,
                "bonus": mdesc, "color": color, "flag_layout": flay,
                "flag_c1": c1, "flag_c2": c2, "flag_c3": c3, "flag_emblem": emb,
                "government": gov, "ai_archetype": "defender", "continent": cont,
                "gdp": mgdp, "pop_target": mpop, "alliance_id": 0,
                "cap_x": round(mx, 2), "cap_y": round(my, 2),
                "label_x": round(mx, 2), "label_y": round(my, 2), "label_span": 28.0, "area_px": 25,
                "starting_techs": ["elec_1"] if iso == "SGP" else [],
            }
            return cid

        feats = adm0_by_iso.get(iso, [])
        p0 = feats[0]["properties"] if feats else {}
        pop_est = int(sum(max(0, int(f["properties"].get("POP_EST") or 0)) for f in feats))
        gdp_md = float(sum(max(0.0, float(f["properties"].get("GDP_MD") or 0.0)) for f in feats)) / 1000.0
        cont = normalize_continent(str(p0.get("CONTINENT") or ""), iso)

        if iso in CURATED_COUNTRIES:
            (ru_name, cap, leader, c_name, c_code, color, flay, c1, c2, c3, emb, gov, ai, al_id, stechs, desc) = CURATED_COUNTRIES[iso]
        else:
            ru_name = str(p0.get("NAME_RU") or p0.get("NAME") or iso)
            cap = ru_name
            leader = "Глава государства"
            c_name = "Национальная валюта"
            c_code = iso
            color = hash_color_for_iso(iso)
            flay = ["h_tri", "v_tri", "bicolor"][cid % 3]
            c1, c2, c3 = color, "#FFFFFF", hash_color_for_iso(iso + "X")
            emb = "none"
            gov = ["democracy", "authoritarian", "monarchy"][cid % 3]
            ai = ["defender", "tech_rusher", "expansionist", "bloc_builder"][cid % 4]
            al_id = 0
            stechs = ["ind_1"] if gdp_md > 150.0 else []
            desc = f"Суверенное государство региона ({ru_name})."

        lon_c, lat_c = geom_bbox_centroid(feats[0]["geometry"]) if feats else (0.0, 0.0)
        cx, cy = lonlat_to_px(lon_c, lat_c)
        countries_meta_by_iso[iso] = {
            "id": cid, "iso": iso, "name": ru_name, "capital": cap, "leader": leader,
            "currency_name": c_name, "currency_code": c_code,
            "bonus": desc, "color": color, "flag_layout": flay,
            "flag_c1": c1, "flag_c2": c2, "flag_c3": c3, "flag_emblem": emb,
            "government": gov, "ai_archetype": ai, "continent": cont,
            "gdp": round(max(12.0, gdp_md), 1), "pop_target": max(150000, pop_est),
            "alliance_id": al_id, "cap_x": round(cx, 2), "cap_y": round(cy, 2),
            "label_x": round(cx, 2), "label_y": round(cy, 2), "label_span": 80.0, "area_px": 100,
            "starting_techs": stechs,
        }
        return cid

    for piso in priority_isos:
        if piso in adm0_by_iso or piso in GUARANTEED_MICROSTATES:
            register_country(piso)
    for iso in sorted(adm0_by_iso.keys()):
        if iso not in iso_to_cid:
            register_country(iso)

    print(f"3/5 Rasterizing {WIDTH}x{HEIGHT} Admin-0 + Admin-1 + Vatican & Microstates...")
    own_img = Image.new("RGBA", (WIDTH, HEIGHT), (0, 0, 0, 255))
    own_draw = ImageDraw.Draw(own_img)
    reg_img = Image.new("RGBA", (WIDTH, HEIGHT), (0, 0, 0, 255))
    reg_draw = ImageDraw.Draw(reg_img)

    for iso, feats in adm0_by_iso.items():
        cid = iso_to_cid[iso]
        col = (cid & 0xFF, (cid >> 8) & 0xFF, 0, 255)
        for f in feats:
            draw_geojson_geometry(own_draw, f["geometry"], col)

    admin1_normal = []
    admin1_rus_transferred = []
    for feat in adm1_geo["features"]:
        if feat["properties"].get("pw_ru_standard_transferred"):
            admin1_rus_transferred.append(feat)
        else:
            admin1_normal.append(feat)

    regions_by_rid: dict[int, dict] = {}
    next_rid = 1

    def paint_admin1_feature(feat: dict, force_ownership: bool = False) -> None:
        nonlocal next_rid
        p = feat["properties"]
        iso = str(p.get("adm0_a3") or "")
        if iso == "KOS": iso = "SRB"
        elif iso == "SOL": iso = "SOM"
        elif iso == "SAH": iso = "MAR"
        elif iso == "CYN": iso = "CYP"
        if iso not in iso_to_cid:
            return
        cid = iso_to_cid[iso]
        rid = next_rid
        next_rid += 1
        rname = str(p.get("name_ru") or p.get("name") or p.get("woe_name") or f"Регион {rid}").strip()
        lon_c, lat_c = geom_bbox_centroid(feat["geometry"])
        cx, cy = lonlat_to_px(lon_c, lat_c)
        draw_geojson_geometry(reg_draw, feat["geometry"], (rid & 0xFF, (rid >> 8) & 0xFF, 0, 255))
        if force_ownership:
            draw_geojson_geometry(own_draw, feat["geometry"], (cid & 0xFF, (cid >> 8) & 0xFF, 0, 255))
        regions_by_rid[rid] = {
            "id": rid, "country_id": cid, "iso": iso, "iso_3166_2": str(p.get("iso_3166_2") or ""),
            "name": rname, "city": str(p.get("pw_ru_capital_city") or rname),
            "x": round(cx, 2), "y": round(cy, 2), "population": 0, "is_capital": False,
            "pixel_count": 0, "sum_x": 0.0, "sum_y": 0.0,
        }

    for feat in admin1_normal:
        paint_admin1_feature(feat, force_ownership=False)
    for feat in admin1_rus_transferred:
        paint_admin1_feature(feat, force_ownership=True)

    # Guarantee crisp clickable pixels for Vatican City (inside Rome!) + Monaco, San Marino, Andorra, Liechtenstein, Malta, Singapore!
    for miso, mdata in GUARANTEED_MICROSTATES.items():
        cid = iso_to_cid[miso]
        ru_name, cap, _l, _cn, _cc, _col, _fl, _c1, _c2, _c3, _emb, _gov, _cont, mlon, mlat, mrad, mpop, _mgdp, _md = mdata
        mx, my = lonlat_to_px(mlon, mlat)
        rid = next_rid
        next_rid += 1
        bbox = [mx - mrad, my - mrad, mx + mrad, my + mrad]
        own_draw.ellipse(bbox, fill=(cid & 0xFF, (cid >> 8) & 0xFF, 0, 255))
        reg_draw.ellipse(bbox, fill=(rid & 0xFF, (rid >> 8) & 0xFF, 0, 255))
        regions_by_rid[rid] = {
            "id": rid, "country_id": cid, "iso": miso, "iso_3166_2": miso,
            "name": ru_name, "city": cap, "x": round(mx, 2), "y": round(my, 2),
            "population": mpop, "is_capital": True, "pixel_count": 0, "sum_x": 0.0, "sum_y": 0.0,
        }
        print(f"    -> Guaranteed microstate rasterized: {ru_name} ({miso}) at ({mx:.1f}, {my:.1f}), r={mrad}px")

    # Fast single-pass scan using flat bytes for 3840x1920 speed
    own_bytes = bytearray(own_img.tobytes())
    reg_bytes = bytearray(reg_img.tobytes())
    total_px = WIDTH * HEIGHT
    fallback_rid_by_cid: dict[int, int] = {}

    for i in range(total_px):
        o = i * 4
        cid = own_bytes[o] | (own_bytes[o + 1] << 8)
        if cid == 0:
            reg_bytes[o] = 0
            reg_bytes[o + 1] = 0
            continue
        rid = reg_bytes[o] | (reg_bytes[o + 1] << 8)
        if rid == 0 or rid not in regions_by_rid or regions_by_rid[rid]["country_id"] != cid:
            if cid not in fallback_rid_by_cid:
                ex_rid = next((r["id"] for r in regions_by_rid.values() if r["country_id"] == cid), 0)
                if ex_rid == 0:
                    ex_rid = next_rid
                    next_rid += 1
                    cmeta = next((c for c in countries_meta_by_iso.values() if c["id"] == cid), None)
                    cname = cmeta["name"] if cmeta else f"Регион {ex_rid}"
                    regions_by_rid[ex_rid] = {
                        "id": ex_rid, "country_id": cid, "iso": cmeta["iso"] if cmeta else "UNK",
                        "iso_3166_2": "", "name": cname, "city": cmeta["capital"] if cmeta else cname,
                        "x": float(i % WIDTH), "y": float(i // WIDTH), "population": 0,
                        "is_capital": False, "pixel_count": 0, "sum_x": 0.0, "sum_y": 0.0,
                    }
                fallback_rid_by_cid[cid] = ex_rid
            rid = fallback_rid_by_cid[cid]
            reg_bytes[o] = rid & 0xFF
            reg_bytes[o + 1] = (rid >> 8) & 0xFF

        rinfo = regions_by_rid[rid]
        rinfo["pixel_count"] += 1
        rinfo["sum_x"] += (i % WIDTH)
        rinfo["sum_y"] += (i // WIDTH)

    visible_rids = [rid for rid, r in regions_by_rid.items() if r["pixel_count"] > 0]
    old_to_new_rid = {old_rid: idx + 1 for idx, old_rid in enumerate(visible_rids)}
    compact_regions: dict[int, dict] = {}
    for old_rid, new_rid in old_to_new_rid.items():
        r = regions_by_rid[old_rid]
        r["id"] = new_rid
        r["x"] = round(r["sum_x"] / r["pixel_count"], 2)
        r["y"] = round(r["sum_y"] / r["pixel_count"], 2)
        compact_regions[new_rid] = r

    for i in range(total_px):
        o = i * 4
        old_rid = reg_bytes[o] | (reg_bytes[o + 1] << 8)
        if old_rid > 0:
            nr = old_to_new_rid.get(old_rid, 0)
            reg_bytes[o] = nr & 0xFF
            reg_bytes[o + 1] = (nr >> 8) & 0xFF

    own_img = Image.frombytes("RGBA", (WIDTH, HEIGHT), bytes(own_bytes))
    reg_img = Image.frombytes("RGBA", (WIDTH, HEIGHT), bytes(reg_bytes))

    print("    Computing Pole-of-Inaccessibility visual label centers for all countries...")
    poles = compute_visual_label_poles(own_img)
    for cmeta in countries_meta_by_iso.values():
        p = poles.get(cmeta["id"])
        if p:
            cmeta["label_x"], cmeta["label_y"], cmeta["area_px"], cmeta["label_span"] = p

    print("4/5 Binding GeoNames cities15000 + microstate capitals...")
    own_px = own_img.load()
    reg_px = reg_img.load()
    bound_cities = []
    best_city_for_region: dict[int, tuple[int, int, str, float, float]] = {}
    best_capital_for_country: dict[int, tuple[int, int, int, str, float, float]] = {}
    region_city_pop_sum: dict[int, int] = {}

    # Seed guaranteed microstate capitals directly
    for miso, mdata in GUARANTEED_MICROSTATES.items():
        cid = iso_to_cid[miso]
        ru_name, cap, _l, _cn, _cc, _col, _fl, _c1, _c2, _c3, _emb, _gov, _cont, mlon, mlat, _rad, mpop, _mgdp, _md = mdata
        px, py = lonlat_to_px(mlon, mlat)
        rid = reg_px[int(px), int(py)][0] | (reg_px[int(px), int(py)][1] << 8)
        if rid > 0:
            best_city_for_region[rid] = (3, mpop, cap, px, py)
            best_capital_for_country[cid] = (3, mpop, rid, cap, px, py)
            bound_cities.append({
                "name": cap, "country_id": cid, "region_id": rid,
                "x": round(px, 2), "y": round(py, 2), "pop": mpop,
                "is_capital": True, "is_admin1_cap": True,
            })

    with cities_path.open("r", encoding="utf-8") as cf:
        for line in cf:
            parts = line.rstrip("\n").split("\t")
            if len(parts) < 15:
                continue
            en_name = parts[1]
            alt_names = parts[3]
            lat = float(parts[4])
            lon = float(parts[5])
            fcode = parts[7]
            pop = int(parts[14] or 0)
            if lat < -60.0 or lat > 82.0:
                continue
            px, py = lonlat_to_px(lon, lat)
            ix, iy = int(px), int(py)
            cid = own_px[ix, iy][0] | (own_px[ix, iy][1] << 8)
            rid = reg_px[ix, iy][0] | (reg_px[ix, iy][1] << 8)

            if cid == 0 or rid == 0:
                found = False
                for rad in range(1, 7):
                    for dy in range(-rad, rad + 1):
                        for dx in range(-rad, rad + 1):
                            nx, ny = ix + dx, iy + dy
                            if 0 <= nx < WIDTH and 0 <= ny < HEIGHT:
                                tc = own_px[nx, ny][0] | (own_px[nx, ny][1] << 8)
                                tr = reg_px[nx, ny][0] | (reg_px[nx, ny][1] << 8)
                                if tc > 0 and tr > 0:
                                    cid, rid = tc, tr
                                    ix, iy = nx, ny
                                    px, py = float(nx), float(ny)
                                    found = True
                                    break
                        if found: break
                    if found: break
            if cid == 0 or rid == 0 or rid not in compact_regions:
                continue

            ru_name = pick_russian_city_name(en_name, alt_names)
            is_cap = (fcode == "PPLC")
            prio = 3 if is_cap else (2 if fcode == "PPLA" else (1 if fcode == "PPLA2" else 0))

            region_city_pop_sum[rid] = region_city_pop_sum.get(rid, 0) + pop
            prev_r = best_city_for_region.get(rid)
            if prev_r is None or (prio, pop) > (prev_r[0], prev_r[1]):
                best_city_for_region[rid] = (prio, pop, ru_name, px, py)

            prev_c = best_capital_for_country.get(cid)
            if prev_c is None or (prio, pop) > (prev_c[0], prev_c[1]):
                best_capital_for_country[cid] = (prio, pop, rid, ru_name, px, py)

            if pop >= 30000 or prio >= 2:
                bound_cities.append({
                    "name": ru_name, "country_id": cid, "region_id": rid,
                    "x": round(px, 2), "y": round(py, 2), "pop": pop,
                    "is_capital": is_cap, "is_admin1_cap": (fcode == "PPLA"),
                })

    regions_by_cid: dict[int, list[dict]] = {}
    for r in compact_regions.values():
        regions_by_cid.setdefault(r["country_id"], []).append(r)

    cid_to_meta = {c["id"]: c for c in countries_meta_by_iso.values()}
    for cid, rlist in regions_by_cid.items():
        cmeta = cid_to_meta.get(cid)
        if not cmeta:
            continue
        cap_info = best_capital_for_country.get(cid)
        cap_rid = cap_info[2] if cap_info else rlist[0]["id"]
        if cid == 1:
            moscow_r = next((r for r in rlist if "москва" in r["name"].lower() and "обл" not in r["name"].lower()), None)
            if moscow_r is None:
                moscow_r = next((r for r in rlist if "моск" in r["name"].lower()), None)
            if moscow_r:
                cap_rid = moscow_r["id"]

        weights = []
        for r in rlist:
            bc = best_city_for_region.get(r["id"])
            if bc and r["iso_3166_2"] not in RUSSIAN_TRANSFERRED_ADMIN1 and r["iso"] not in GUARANTEED_MICROSTATES:
                r["city"] = bc[2]
                r["x"] = round(bc[3], 2)
                r["y"] = round(bc[4], 2)
            elif bc and r["iso_3166_2"] in RUSSIAN_TRANSFERRED_ADMIN1:
                r["x"] = round(bc[3], 2)
                r["y"] = round(bc[4], 2)
            r["is_capital"] = (r["id"] == cap_rid)
            if r["is_capital"]:
                cmeta["cap_x"] = r["x"]
                cmeta["cap_y"] = r["y"]
                if cmeta["capital"] == cmeta["name"] and bc:
                    cmeta["capital"] = bc[2]
            w = max(50000, region_city_pop_sum.get(r["id"], 0) + r["pixel_count"] * 300)
            weights.append(w)

        w_total = max(1, sum(weights))
        pop_target = 146150789 if cid == 1 else cmeta["pop_target"]
        for r, w in zip(rlist, weights):
            if r["iso_3166_2"] in RUSSIAN_TRANSFERRED_ADMIN1:
                r["population"] = RUSSIAN_TRANSFERRED_ADMIN1[r["iso_3166_2"]][2]
            elif r["iso"] in GUARANTEED_MICROSTATES:
                r["population"] = GUARANTEED_MICROSTATES[r["iso"]][16]
            else:
                r["population"] = max(800, int(round(pop_target * (w / w_total))))

    print(f"5/5 Baking {WIDTH}x{HEIGHT} terrain relief & menu preview image into data/world_map/...")
    ter_img = generate_fast_terrain(own_img)

    own_img.save(OUT_DIR / "ownership_init.png", compress_level=4)
    reg_img.save(OUT_DIR / "regions.png", compress_level=4)
    ter_img.save(OUT_DIR / "terrain.png", compress_level=4)

    # Also bake a crisp 1280x640 political preview PNG for the instant Country Select screen!
    prev_w, prev_h = 1280, 640
    own_small = own_img.resize((prev_w, prev_h), Image.Resampling.NEAREST)
    ter_small = ter_img.resize((prev_w, prev_h), Image.Resampling.NEAREST)
    prev_img = Image.new("RGBA", (prev_w, prev_h))
    osp = own_small.load()
    tsp = ter_small.load()
    pp = prev_img.load()
    cid_rgb = {}
    for cm in countries_meta_by_iso.values():
        h = cm["color"].lstrip("#")
        cid_rgb[cm["id"]] = (int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16))
    for y in range(prev_h):
        for x in range(prev_w):
            c0 = osp[x, y][0] | (osp[x, y][1] << 8)
            tr, tg, tb, _ = tsp[x, y]
            if c0 == 0:
                pp[x, y] = (tr, tg, tb, 255)
            else:
                cr, cg, cb = cid_rgb.get(c0, (100, 140, 120))
                border = False
                if x + 1 < prev_w and y + 1 < prev_h:
                    c_r = osp[x + 1, y][0] | (osp[x + 1, y][1] << 8)
                    c_d = osp[x, y + 1][0] | (osp[x, y + 1][1] << 8)
                    border = (c0 != c_r or c0 != c_d)
                mr = int(tr * 0.35 + cr * 0.65)
                mg = int(tg * 0.35 + cg * 0.65)
                mb = int(tb * 0.35 + cb * 0.65)
                if border:
                    pp[x, y] = (int(mr * 0.3), int(mg * 0.3), int(mb * 0.3), 255)
                else:
                    pp[x, y] = (mr, mg, mb, 255)
    prev_img.save(OUT_DIR / "preview_political.png", compress_level=6)

    active_cids = set(regions_by_cid.keys())
    countries_out = []
    for c in sorted(countries_meta_by_iso.values(), key=lambda x: x["id"]):
        if c["id"] not in active_cids:
            continue
        entry = {k: v for k, v in c.items() if k != "pop_target"}
        countries_out.append(entry)

    regions_out = []
    for r in sorted(compact_regions.values(), key=lambda x: x["id"]):
        is_cap = r["is_capital"]
        iso = r["iso"]
        regions_out.append({
            "id": r["id"], "country_id": r["country_id"], "iso_3166_2": r["iso_3166_2"],
            "name": r["name"], "city": r["city"], "x": r["x"], "y": r["y"],
            "population": r["population"], "is_capital": is_cap,
            "civ_factories": 5 if is_cap else (2 if r["population"] > 2000000 else 1),
            "mil_factories": 4 if is_cap else (1 if r["population"] > 1500000 else 0),
            "power_plants": 4 if is_cap else 1, "infrastructure": 6 if is_cap else 3,
            "bunkers": 1 if is_cap else 0, "aa_batteries": 1 if is_cap else 0,
            "shelters": 2 if is_cap else 1,
            "oil_wells": 2 if (is_cap and iso in ("RUS", "USA", "SAU", "IRN", "KAZ", "NOR", "VEN", "BRA", "IRQ", "CAN")) else (1 if r["population"] > 3000000 else 0),
            "steel_mines": 2 if is_cap else (1 if r["population"] > 2000000 else 0),
            "tungsten_mines": 1 if (is_cap and iso in ("CHN", "RUS", "VNM", "USA", "AUT", "GBR")) else 0,
            "uranium_mines": 1 if (is_cap and iso in ("KAZ", "RUS", "CAN", "AUS", "UZB", "CHN", "USA", "IND", "IRN", "ZAF")) else 0,
            "farms": 2 if r["population"] > 1000000 else 1,
        })

    csto_members = [iso_to_cid[i] for i in ("RUS", "BLR", "KAZ", "ARM", "KGZ", "TJK") if i in iso_to_cid and iso_to_cid[i] in active_cids]
    nato_members = [iso_to_cid[i] for i in ("USA", "DEU", "FRA", "GBR", "POL", "ITA", "ESP", "TUR", "CAN", "SWE", "FIN", "NOR", "ROU", "GRC", "NLD", "CZE", "HUN", "PRT", "DNK", "BEL", "BGR", "SVK", "HRV", "LTU", "LVA", "EST") if i in iso_to_cid and iso_to_cid[i] in active_cids]

    meta = {
        "map_standard": "Russian Cartographic Standards 2026 (High-Res 3840x1920)",
        "width": WIDTH, "height": HEIGHT,
        "countries": countries_out, "regions": regions_out,
        "alliances": [
            {"id": 1, "name": "ОДКБ", "emblem": "shield", "color": "#22C55E", "leader_id": iso_to_cid["RUS"], "members": csto_members},
            {"id": 2, "name": "НАТО", "emblem": "star", "color": "#3B82F6", "leader_id": iso_to_cid["USA"], "members": nato_members},
        ],
    }
    (OUT_DIR / "world_metadata.json").write_text(json.dumps(meta, ensure_ascii=False), encoding="utf-8")

    # Deduplicate city coordinates slightly & sort descending by capital/pop
    bound_cities.sort(key=lambda c: (1 if c["is_capital"] else 0, c["pop"]), reverse=True)
    compact_cities = {
        "count": len(bound_cities),
        "names": [c["name"] for c in bound_cities],
        "x": [c["x"] for c in bound_cities],
        "y": [c["y"] for c in bound_cities],
        "pop": [c["pop"] for c in bound_cities],
        "cid": [c["country_id"] for c in bound_cities],
        "rid": [c["region_id"] for c in bound_cities],
        "flags": [(1 if c["is_capital"] else 0) | (2 if c["is_admin1_cap"] else 0) for c in bound_cities],
    }
    (OUT_DIR / "cities.json").write_text(json.dumps(compact_cities, ensure_ascii=False), encoding="utf-8")

    print(f"DONE! 3840x1920 baked into {OUT_DIR}:")
    print(f"  - Countries: {len(countries_out)} (Vatican VAT id={iso_to_cid.get('VAT')}, Monaco={iso_to_cid.get('MCO')}, San Marino={iso_to_cid.get('SMR')})")
    print(f"  - Admin-1 Regions: {len(regions_out)}")
    print(f"  - Bound Cities: {len(bound_cities)}")


if __name__ == "__main__":
    main()
