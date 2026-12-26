#include "geo_economy.h"

namespace godot {

namespace {

std::array<ElementDef, COMMODITY_COUNT> build_commodity_catalog() {
    std::array<ElementDef, COMMODITY_COUNT> t{};

    auto set = [&](uint16_t id, const char *sym, const char *name_ru,
                   uint8_t period, uint8_t group, ElementCategory cat, MarketTier tier,
                   int64_t price_cents, float density, bool rad, bool comp, bool core,
                   const char *recipe, const char *role) {
        if (id >= COMMODITY_COUNT) return;
        ElementDef &d = t[id];
        d.id = id;
        d.symbol = sym;
        d.name_ru = name_ru;
        d.period = period;
        d.group = group;
        d.category = cat;
        d.market_tier = tier;
        d.base_price_cents = price_cents;
        d.storage_density = density;
        d.is_radioactive = rad;
        d.is_composite = comp;
        d.is_strategic_core = core;
        d.recipe_ru = recipe;
        d.role_ru = role;
    };

    using EC = ElementCategory;
    using MT = MarketTier;

    // Period 1
    set(1,  "H",  "Водород",       1,  1, EC::NONMETAL,       MT::INDUSTRIAL,  95,  0.5f, false, false, false, "Электролиз / газохимия", "Химпром, ракетное топливо, синтез аммиака");
    set(2,  "He", "Гелий",         1, 18, EC::NOBLE_GAS,      MT::SPECIALTY,  420,  0.6f, false, false, false, "Криогенная сепарация газа", "Криогеника, охлаждение радаров и МРТ, аэростаты");

    // Period 2
    set(3,  "Li", "Литий",         2,  1, EC::ALKALI,         MT::STRATEGIC,  760,  1.2f, false, false, true,  "Солончаки и сподуменовые руды", "Аккумуляторы, БПЛА, накопители энергии");
    set(4,  "Be", "Бериллий",      2,  2, EC::ALKALINE_EARTH, MT::SPECIALTY,  980,  1.0f, false, false, false, "Добыча берилла", "Аэрокосмические сплавы, отражатели нейтронов");
    set(5,  "B",  "Бор",           2, 13, EC::METALLOID,      MT::INDUSTRIAL, 240,  1.0f, false, false, false, "Боратные месторождения", "Композитная броня, боросиликаты, ядерные стержни");
    set(6,  "C",  "Углерод",       2, 14, EC::NONMETAL,       MT::INDUSTRIAL, 190,  1.0f, false, false, false, "Графит и коксование", "Углеволокно, графит, электроды и сталь");
    set(7,  "N",  "Азот",          2, 15, EC::NONMETAL,       MT::INDUSTRIAL,  80,  0.8f, false, false, false, "Разделение воздуха", "Удобрения для агрокомплекса и взрывчатые вещества");
    set(8,  "O",  "Кислород",      2, 16, EC::NONMETAL,       MT::INDUSTRIAL,  75,  0.8f, false, false, false, "Криогенное разделение воздуха", "Металлургия стали, ракетный окислитель");
    set(9,  "F",  "Фтор",          2, 17, EC::HALOGEN,        MT::INDUSTRIAL, 290,  0.9f, false, false, false, "Флюоритовые рудники", "Обогащение урана (UF6), фторполимеры");
    set(10, "Ne", "Неон",          2, 18, EC::NOBLE_GAS,      MT::SPECIALTY,  540,  0.7f, false, false, false, "Сепарация воздуха", "Литографические лазеры для производства чипов");

    // Period 3
    set(11, "Na", "Натрий",        3,  1, EC::ALKALI,         MT::INDUSTRIAL, 110,  1.0f, false, false, false, "Электролиз каменной соли", "Химпром, теплоноситель быстрых реакторов");
    set(12, "Mg", "Магний",        3,  2, EC::ALKALINE_EARTH, MT::INDUSTRIAL, 280,  1.1f, false, false, false, "Магнезит и морская вода", "Лёгкие авиационные сплавы, осветительные составы");
    set(13, "Al", "Алюминий",      3, 13, EC::POST_TRANSITION,MT::STRATEGIC,  360,  1.2f, false, false, true,  "Бокситы + электролиз", "Авиация, корпуса БПЛА, лёгкая броня, ЛЭП");
    set(14, "Si", "Кремний",       3, 14, EC::METALLOID,      MT::STRATEGIC,  440,  1.1f, false, false, true,  "Кварцевый песок + очистка", "Полупроводники для сборки электроники (TECH)");
    set(15, "P",  "Фосфор",        3, 15, EC::NONMETAL,       MT::INDUSTRIAL, 175,  1.0f, false, false, false, "Апатиты и фосфориты", "Минеральные удобрения, дымовые боеприпасы");
    set(16, "S",  "Сера",          3, 16, EC::NONMETAL,       MT::INDUSTRIAL, 125,  1.0f, false, false, false, "Сероочистка газа и руд", "Серная кислота, химпром и выщелачивание руд");
    set(17, "Cl", "Хлор",          3, 17, EC::HALOGEN,        MT::INDUSTRIAL, 140,  0.9f, false, false, false, "Хлор-щелочной электролиз", "Полимеры, очистка титана и воды");
    set(18, "Ar", "Аргон",         3, 18, EC::NOBLE_GAS,      MT::INDUSTRIAL, 150,  0.8f, false, false, false, "Разделение воздуха", "Защитная среда сварки титана и выплавки сплавов");

    // Period 4
    set(19, "K",  "Калий",         4,  1, EC::ALKALI,         MT::INDUSTRIAL, 165,  1.0f, false, false, false, "Калийные соли", "Удобрения, рост выпуска продовольствия");
    set(20, "Ca", "Кальций",       4,  2, EC::ALKALINE_EARTH, MT::INDUSTRIAL, 115,  1.0f, false, false, false, "Известняк и руды", "Металлургический раскислитель, стройиндустрия");
    set(21, "Sc", "Скандий",       4,  3, EC::TRANSITION,     MT::SPECIALTY, 1320,  1.0f, false, false, false, "Попутное извлечение из руд", "Сверхлёгкие алюминий-скандиевые авиасплавы");
    set(22, "Ti", "Титан",         4,  4, EC::TRANSITION,     MT::STRATEGIC,  880,  1.3f, false, false, true,  "Ильменит и рутил -> губка", "Сырьё для титанового сплава, авиация, АПЛ, ракеты");
    set(23, "V",  "Ванадий",       4,  5, EC::TRANSITION,     MT::INDUSTRIAL, 520,  1.1f, false, false, false, "Титаномагнетитовые руды", "Высокопрочное легирование броневой стали");
    set(24, "Cr", "Хром",          4,  6, EC::TRANSITION,     MT::STRATEGIC,  490,  1.2f, false, false, true,  "Хромитовые рудники", "Легирование брони, стволов и нержавеющей стали");
    set(25, "Mn", "Марганец",      4,  7, EC::TRANSITION,     MT::INDUSTRIAL, 260,  1.1f, false, false, false, "Марганцевые руды", "Раскисление и упрочнение стали на меткомбинатах");
    set(26, "Fe", "Железо",        4,  8, EC::TRANSITION,     MT::STRATEGIC,  210,  1.5f, false, false, true,  "Железорудные карьеры", "Базовая руда для выплавки стали (Fe + Уголь -> Сталь)");
    set(27, "Co", "Кобальт",       4,  9, EC::TRANSITION,     MT::STRATEGIC,  840,  1.2f, false, false, true,  "Медно-кобальтовые руды", "Жаропрочные турбины, батареи БПЛА, магниты");
    set(28, "Ni", "Никель",        4, 10, EC::TRANSITION,     MT::STRATEGIC,  620,  1.2f, false, false, true,  "Сульфидные руды", "Броневые сплавы, жаропрочные двигатели, аккумуляторы");
    set(29, "Cu", "Медь",          4, 11, EC::TRANSITION,     MT::STRATEGIC,  410,  1.3f, false, false, true,  "Медные рудники", "Энергосети, связь, радары, ПВО, электродвигатели");
    set(30, "Zn", "Цинк",          4, 12, EC::TRANSITION,     MT::INDUSTRIAL, 240,  1.1f, false, false, false, "Полиметаллические руды", "Защита корпусов кораблей, латунь для гильз");
    set(31, "Ga", "Галлий",        4, 13, EC::POST_TRANSITION,MT::SPECIALTY, 1120,  1.0f, false, false, false, "Побочный продукт бокситов", "Нитрид-галлиевые АФАР радары ПВО и истребителей");
    set(32, "Ge", "Германий",      4, 14, EC::METALLOID,      MT::SPECIALTY, 1080,  1.0f, false, false, false, "Переработка цинковых руд", "Тепловизионная оптика, оптоволокно, ГСН ракет");
    set(33, "As", "Мышьяк",        4, 15, EC::METALLOID,      MT::SPECIALTY,  380,  0.9f, false, false, false, "Медно-мышьяковые руды", "Арсенид галлия для СВЧ-электроники");
    set(34, "Se", "Селен",         4, 16, EC::NONMETAL,       MT::SPECIALTY,  410,  0.9f, false, false, false, "Рафинирование меди", "Фотоэлектроника, стекло и металлургия");
    set(35, "Br", "Бром",          4, 17, EC::HALOGEN,        MT::INDUSTRIAL, 230,  0.9f, false, false, false, "Рассолы и соляные озёра", "Огнезащитные составы, химия бурения");
    set(36, "Kr", "Криптон",       4, 18, EC::NOBLE_GAS,      MT::SPECIALTY,  620,  0.7f, false, false, false, "Криогенная сепарация воздуха", "Ионные двигатели спутников и лазерная оптика");

    // Period 5
    set(37, "Rb", "Рубидий",       5,  1, EC::ALKALI,         MT::SPECIALTY,  890,  0.8f, false, false, false, "Попутно с литием", "Атомные часы для навигации и синхронизации связи");
    set(38, "Sr", "Стронций",      5,  2, EC::ALKALINE_EARTH, MT::INDUSTRIAL, 250,  1.0f, false, false, false, "Целестиновые руды", "Ферритовые магниты и сигнальные составы");
    set(39, "Y",  "Иттрий",        5,  3, EC::TRANSITION,     MT::SPECIALTY,  960,  1.0f, false, false, false, "Редкоземельные руды", "Лазерные дальномеры, термобарьеры турбин, группа РЗМ");
    set(40, "Zr", "Цирконий",      5,  4, EC::TRANSITION,     MT::SPECIALTY,  590,  1.1f, false, false, false, "Цирконовые пески", "Оболочки ТВЭЛ ядерных реакторов, керамика");
    set(41, "Nb", "Ниобий",        5,  5, EC::TRANSITION,     MT::SPECIALTY,  820,  1.1f, false, false, false, "Пирохлоровые руды", "Сверхпроводящие магниты, трубы магистралей, сопла");
    set(42, "Mo", "Молибден",      5,  6, EC::TRANSITION,     MT::INDUSTRIAL, 560,  1.1f, false, false, false, "Молибденитовые руды", "Высокопрочная броня и артиллерийская сталь");
    set(43, "Tc", "Технеций",      5,  7, EC::TRANSITION,     MT::LAB_ONLY,  2200,  0.5f, true,  false, false, "Ядерный синтез (лабораторный)", "Научный радиоизотоп (не добывается в шахтах)");
    set(44, "Ru", "Рутений",       5,  8, EC::NOBLE_METAL,    MT::SPECIALTY, 1540,  1.0f, false, false, false, "Платиноидные руды", "Тонкоплёночные резисторы и спецкатализаторы");
    set(45, "Rh", "Родий",         5,  9, EC::NOBLE_METAL,    MT::SPECIALTY, 2450,  1.0f, false, false, false, "Платиноидные руды", "Термопары, оптические зеркала, катализаторы");
    set(46, "Pd", "Палладий",      5, 10, EC::NOBLE_METAL,    MT::STRATEGIC, 1850,  1.2f, false, false, true,  "Никель-платиноидные рудники", "Катализаторы, авиа- и ракетные двигатели, чипы");
    set(47, "Ag", "Серебро",       5, 11, EC::NOBLE_METAL,    MT::STRATEGIC,  920,  1.4f, false, false, true,  "Серебряные и полимет. рудники", "Резервный металл, оптика, микроэлектроника, СЭС");
    set(48, "Cd", "Кадмий",        5, 12, EC::TRANSITION,     MT::INDUSTRIAL, 270,  1.0f, false, false, false, "Переработка цинка", "Поглотители нейтронов, спецпокрытия");
    set(49, "In", "Индий",         5, 13, EC::POST_TRANSITION,MT::SPECIALTY,  980,  1.0f, false, false, false, "Попутно с цинком", "Дисплеи командных центров, ИК-датчики");
    set(50, "Sn", "Олово",         5, 14, EC::POST_TRANSITION,MT::INDUSTRIAL, 390,  1.1f, false, false, false, "Касситеритовые руды", "Припои электроники, антикоррозионные сплавы");
    set(51, "Sb", "Сурьма",        5, 15, EC::METALLOID,      MT::INDUSTRIAL, 360,  1.0f, false, false, false, "Антимонитовые руды", "Упрочнение свинца боеприпасов, полупроводники");
    set(52, "Te", "Теллур",        5, 16, EC::METALLOID,      MT::SPECIALTY,  740,  1.0f, false, false, false, "Рафинирование меди", "Тепловизоры (CdHgTe), солнечные панели");
    set(53, "I",  "Йод",           5, 17, EC::HALOGEN,        MT::INDUSTRIAL, 290,  0.9f, false, false, false, "Нефтяные рассолы и водоросли", "Радиозащитная медицина и химпром");
    set(54, "Xe", "Ксенон",        5, 18, EC::NOBLE_GAS,      MT::SPECIALTY,  860,  0.7f, false, false, false, "Криогенная сепарация", "Ионные двигатели спутников и спецлазеры");

    // Period 6 (Main + Lanthanides 57..71)
    set(55, "Cs", "Цезий",         6,  1, EC::ALKALI,         MT::SPECIALTY, 1180,  0.9f, false, false, false, "Поллуцитовые руды", "Эталоны времени для систем наведения и GPS/ГЛОНАСС");
    set(56, "Ba", "Барий",         6,  2, EC::ALKALINE_EARTH, MT::INDUSTRIAL, 190,  1.0f, false, false, false, "Баритовые рудники", "Буровые растворы нефтедобычи, радзащита");

    // Lanthanides (57..71)
    set(57, "La", "Лантан",        6,  3, EC::LANTHANIDE,     MT::SPECIALTY,  680,  1.0f, false, false, false, "Монацит / бастнезит", "Оптические линзы, катализаторы крекинга, РЗМ");
    set(58, "Ce", "Церий",         6,  3, EC::LANTHANIDE,     MT::SPECIALTY,  590,  1.0f, false, false, false, "Редкоземельные руды", "Полировка оптики и катализаторы, РЗМ");
    set(59, "Pr", "Празеодим",     6,  3, EC::LANTHANIDE,     MT::SPECIALTY,  860,  1.0f, false, false, false, "Редкоземельные руды", "Сверхпрочные авиационные магниты, РЗМ");
    set(60, "Nd", "Неодим",        6,  3, EC::LANTHANIDE,     MT::SPECIALTY, 1140,  1.1f, false, false, false, "Редкоземельные руды", "Ключевые магниты электроприводов, ракет и БПЛА (РЗМ)");
    set(61, "Pm", "Прометий",      6,  3, EC::LANTHANIDE,     MT::LAB_ONLY,  2400,  0.5f, true,  false, false, "Продукт деления в реакторе", "Радиоизотопные источники (лабораторный)");
    set(62, "Sm", "Самарий",       6,  3, EC::LANTHANIDE,     MT::SPECIALTY,  920,  1.0f, false, false, false, "Редкоземельные руды", "Термостойкие магниты систем наведения, РЗМ");
    set(63, "Eu", "Европий",       6,  3, EC::LANTHANIDE,     MT::SPECIALTY, 1280,  1.0f, false, false, false, "Редкоземельные руды", "Поглотители нейтронов, люминофоры, РЗМ");
    set(64, "Gd", "Гадолиний",     6,  3, EC::LANTHANIDE,     MT::SPECIALTY, 1020,  1.0f, false, false, false, "Редкоземельные руды", "Ядерная защита и СВЧ-ферриты радаров, РЗМ");
    set(65, "Tb", "Тербий",        6,  3, EC::LANTHANIDE,     MT::SPECIALTY, 1460,  1.0f, false, false, false, "Ионно-адсорбционные глины", "Сонары подлодок и термостойкие магниты, РЗМ");
    set(66, "Dy", "Диспрозий",     6,  3, EC::LANTHANIDE,     MT::SPECIALTY, 1490,  1.1f, false, false, false, "Ионно-адсорбционные глины", "Критическая добавка для высокотемпературных магнитов (РЗМ)");
    set(67, "Ho", "Гольмий",       6,  3, EC::LANTHANIDE,     MT::SPECIALTY, 1120,  1.0f, false, false, false, "Редкоземельные руды", "Сверхсильные магнитные концентраторы, РЗМ");
    set(68, "Er", "Эрбий",         6,  3, EC::LANTHANIDE,     MT::SPECIALTY,  960,  1.0f, false, false, false, "Редкоземельные руды", "Оптоволоконные усилители военной связи, РЗМ");
    set(69, "Tm", "Тулий",         6,  3, EC::LANTHANIDE,     MT::SPECIALTY, 1340,  1.0f, false, false, false, "Редкоземельные руды", "Портативные рентген- и лазерные системы, РЗМ");
    set(70, "Yb", "Иттербий",      6,  3, EC::LANTHANIDE,     MT::SPECIALTY,  910,  1.0f, false, false, false, "Редкоземельные руды", "Волоконные лазеры ПВО/ПРО, РЗМ");
    set(71, "Lu", "Лютеций",       6,  3, EC::LANTHANIDE,     MT::SPECIALTY, 1680,  1.0f, false, false, false, "Редкоземельные руды", "Детекторы и спецкатализаторы крекинга, РЗМ");

    // Period 6 (cont.)
    set(72, "Hf", "Гафний",        6,  4, EC::TRANSITION,     MT::SPECIALTY, 1290,  1.1f, false, false, false, "Разделение циркония", "Управляющие стержни реакторов АПЛ, микрочипы");
    set(73, "Ta", "Тантал",        6,  5, EC::TRANSITION,     MT::SPECIALTY, 1240,  1.1f, false, false, false, "Колтан-танталитовые руды", "Танталовые конденсаторы военной электроники и сопла");
    set(74, "W",  "Вольфрам",      6,  6, EC::TRANSITION,     MT::STRATEGIC,  780,  1.4f, false, false, true,  "Вольфрамитовые рудники", "Бронебойные сердечники, стволы артиллерии, жаропрочка");
    set(75, "Re", "Рений",         6,  7, EC::TRANSITION,     MT::SPECIALTY, 1980,  1.1f, false, false, false, "Попутно с молибденом", "Лопатки сверхзвуковых турбин истребителей");
    set(76, "Os", "Осмий",         6,  8, EC::NOBLE_METAL,    MT::SPECIALTY, 1820,  1.1f, false, false, false, "Платиноидные руды", "Сверхтвёрдые износостойкие узлы приборов");
    set(77, "Ir", "Иридий",        6,  9, EC::NOBLE_METAL,    MT::SPECIALTY, 2320,  1.1f, false, false, false, "Платиноидные руды", "Тигли кристаллов электроники, сопла ракет");
    set(78, "Pt", "Платина",       6, 10, EC::NOBLE_METAL,    MT::STRATEGIC, 1960,  1.3f, false, false, true,  "Платиноидные рудники", "Катализаторы, авиа- и ракетные двигатели, точная электроника");
    set(79, "Au", "Золото",        6, 11, EC::NOBLE_METAL,    MT::STRATEGIC, 2200,  1.5f, false, false, true,  "Золоторудные прииски", "Валютный резерв (единый учёт дома/за рубежом/заморозка), расчёты, элитная электроника");
    set(80, "Hg", "Ртуть",         6, 12, EC::TRANSITION,     MT::INDUSTRIAL, 310,  1.0f, false, false, false, "Киноварные руды", "Приборостроение и химические реагенты");
    set(81, "Tl", "Таллий",        6, 13, EC::POST_TRANSITION,MT::SPECIALTY,  690,  0.9f, false, false, false, "Сульфидные руды", "Инфракрасная оптика спецназначения");
    set(82, "Pb", "Свинец",        6, 14, EC::POST_TRANSITION,MT::INDUSTRIAL, 215,  1.2f, false, false, false, "Галенитовые руды", "Радиационная защита, аккумуляторы, боеприпасы");
    set(83, "Bi", "Висмут",        6, 15, EC::POST_TRANSITION,MT::INDUSTRIAL, 340,  1.0f, false, false, false, "Попутно со свинцом", "Теплоноситель реакторов и термоэлектрика");
    set(84, "Po", "Полоний",       6, 16, EC::POST_TRANSITION,MT::LAB_ONLY,  2800,  0.4f, true,  false, false, "Облучение висмута в реакторе", "Изотопный источник (лабораторный)");
    set(85, "At", "Астат",         6, 17, EC::HALOGEN,        MT::LAB_ONLY,  3200,  0.4f, true,  false, false, "Синтез на циклотроне", "Сверхредкий короткоживущий галоген (лабораторный)");
    set(86, "Rn", "Радон",         6, 18, EC::NOBLE_GAS,      MT::LAB_ONLY,  2500,  0.4f, true,  false, false, "Распад радия", "Радиоактивный газ (не торгуется)");

    // Period 7 (Main + Actinides 89..103 + Superheavies 104..118)
    set(87, "Fr", "Франций",       7,  1, EC::ALKALI,         MT::LAB_ONLY,  3400,  0.4f, true,  false, false, "Ядерный синтез", "Короткоживущий элемент (лабораторный)");
    set(88, "Ra", "Радий",         7,  2, EC::ALKALINE_EARTH, MT::LAB_ONLY,  2900,  0.5f, true,  false, false, "Следы в урановых рудах", "Исторический радиоизотоп (лабораторный)");

    // Actinides (89..103)
    set(89, "Ac", "Актиний",       7,  3, EC::ACTINIDE,       MT::LAB_ONLY,  3100,  0.5f, true,  false, false, "Реакторный синтез", "Радиоизотоп для науки (лабораторный)");
    set(90, "Th", "Торий",         7,  3, EC::ACTINIDE,       MT::SPECIALTY,  840,  1.2f, true,  false, false, "Монацитовые пески", "Перспективная ядерная энергетика и жаропрочные сплавы");
    set(91, "Pa", "Протактиний",   7,  3, EC::ACTINIDE,       MT::LAB_ONLY,  3000,  0.5f, true,  false, false, "Продукт ториевого цикла", "Научный актиноид (лабораторный)");
    set(92, "U",  "Уран",          7,  3, EC::ACTINIDE,       MT::STRATEGIC, 1280,  1.3f, true,  false, true,  "Урановые рудники", "Топливо АЭС, обогащение и наработка плутония");
    set(93, "Np", "Нептуний",      7,  3, EC::ACTINIDE,       MT::LAB_ONLY,  2950,  0.5f, true,  false, false, "ОЯТ ядерных реакторов", "Научный трансуран (лабораторный)");
    set(94, "Pu", "Плутоний",      7,  3, EC::ACTINIDE,       MT::STRATEGIC, 2600,  1.0f, true,  false, true,  "Только наработка в реакторах из U", "Стратегические боеголовки, МБР, РИТЭГ");
    set(95, "Am", "Америций",      7,  3, EC::SYNTHETIC,      MT::LAB_ONLY,  3500,  0.4f, true,  false, false, "Синтез в реакторе", "Синтетический трансуран (поздний научный проект)");
    set(96, "Cm", "Кюрий",         7,  3, EC::SYNTHETIC,      MT::LAB_ONLY,  3600,  0.4f, true,  false, false, "Синтез в реакторе", "Синтетический трансуран (поздний научный проект)");
    set(97, "Bk", "Берклий",       7,  3, EC::SYNTHETIC,      MT::LAB_ONLY,  3700,  0.4f, true,  false, false, "Синтез на ускорителе", "Синтетический трансуран (лабораторный)");
    set(98, "Cf", "Калифорний",    7,  3, EC::SYNTHETIC,      MT::LAB_ONLY,  3900,  0.4f, true,  false, false, "Синтез в реакторе", "Источник нейтронов для науки (лабораторный)");
    set(99, "Es", "Эйнштейний",    7,  3, EC::SYNTHETIC,      MT::LAB_ONLY,  4000,  0.4f, true,  false, false, "Синтез на ускорителе", "Синтетический трансуран (лабораторный)");
    set(100,"Fm", "Фермий",        7,  3, EC::SYNTHETIC,      MT::LAB_ONLY,  4100,  0.4f, true,  false, false, "Синтез на ускорителе", "Синтетический трансуран (лабораторный)");
    set(101,"Md", "Менделевий",    7,  3, EC::SYNTHETIC,      MT::LAB_ONLY,  4200,  0.4f, true,  false, false, "Синтез на ускорителе", "Синтетический трансуран (лабораторный)");
    set(102,"No", "Нобелий",       7,  3, EC::SYNTHETIC,      MT::LAB_ONLY,  4300,  0.4f, true,  false, false, "Синтез на ускорителе", "Синтетический трансуран (лабораторный)");
    set(103,"Lr", "Лоуренсий",     7,  3, EC::SYNTHETIC,      MT::LAB_ONLY,  4400,  0.4f, true,  false, false, "Синтез на ускорителе", "Синтетический трансуран (лабораторный)");

    // Superheavy Transactinides (104..118) — ALL LAB_ONLY (0 daily market / AI cost)
    set(104,"Rf", "Резерфордий",   7,  4, EC::SYNTHETIC,      MT::LAB_ONLY,  4500,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(105,"Db", "Дубний",        7,  5, EC::SYNTHETIC,      MT::LAB_ONLY,  4600,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(106,"Sg", "Сиборгий",      7,  6, EC::SYNTHETIC,      MT::LAB_ONLY,  4700,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(107,"Bh", "Борий",         7,  7, EC::SYNTHETIC,      MT::LAB_ONLY,  4800,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(108,"Hs", "Хассий",        7,  8, EC::SYNTHETIC,      MT::LAB_ONLY,  4900,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(109,"Mt", "Мейтнерий",     7,  9, EC::SYNTHETIC,      MT::LAB_ONLY,  5000,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(110,"Ds", "Дармштадтий",   7, 10, EC::SYNTHETIC,      MT::LAB_ONLY,  5100,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(111,"Rg", "Рентгений",     7, 11, EC::SYNTHETIC,      MT::LAB_ONLY,  5200,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(112,"Cn", "Коперниций",    7, 12, EC::SYNTHETIC,      MT::LAB_ONLY,  5300,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(113,"Nh", "Нихоний",       7, 13, EC::SYNTHETIC,      MT::LAB_ONLY,  5400,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(114,"Fl", "Флеровий",      7, 14, EC::SYNTHETIC,      MT::LAB_ONLY,  5500,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(115,"Mc", "Московий",      7, 15, EC::SYNTHETIC,      MT::LAB_ONLY,  5600,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(116,"Lv", "Ливерморий",    7, 16, EC::SYNTHETIC,      MT::LAB_ONLY,  5700,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(117,"Ts", "Теннессин",     7, 17, EC::SYNTHETIC,      MT::LAB_ONLY,  5800,  0.3f, true,  false, false, "Тяжелоионный синтез", "Сверхтяжёлый синтетический элемент (лабораторный)");
    set(118,"Og", "Оганесон",      7, 18, EC::SYNTHETIC,      MT::LAB_ONLY,  6000,  0.3f, true,  false, false, "Тяжелоионный синтез", "Замыкающий 118-й элемент (научный проект)");

    // 119..127: Composite Energy, Alloys, Economy & Defense Goods
    set(119,"УГ",  "Уголь и кокс",         0, 0, EC::COMPOSITE_ALLOY, MT::STRATEGIC,  180, 1.5f, false, true, true, "Угольные бассейны", "Кокс для выплавки стали и теплоэнергетика");
    set(120,"ТПЛ", "Топливо (нефть/газ)",  0, 0, EC::COMPOSITE_ALLOY, MT::STRATEGIC,  340, 1.4f, false, true, true, "Нефтегазовые промыслы", "Снабжение танков, авиации, флота и заводов");
    set(121,"СТЛ", "Сталь",                0, 0, EC::COMPOSITE_ALLOY, MT::STRATEGIC,  420, 1.6f, false, true, true, "1.2 Fe + 0.6 Уголь -> 1.0 Сталь", "Основа танков, БМП, кораблей, бункеров и заводов");
    set(122,"ТИТ", "Титановый сплав",      0, 0, EC::COMPOSITE_ALLOY, MT::STRATEGIC, 1250, 1.3f, false, true, true, "1.0 Ti + 0.25 Al -> 1.0 Титановый сплав", "Сверхзвуковые истребители, АПЛ, корпуса ракет и МБР");
    set(123,"ПРД", "Продовольствие",       0, 0, EC::COMPOSITE_ALLOY, MT::STRATEGIC,  195, 1.3f, false, true, true, "Агрокомплексы и фермы", "Население, организация армии и темп мобилизации");
    set(124,"ТЕХ", "Электроника и чипы",   0, 0, EC::COMPOSITE_ALLOY, MT::STRATEGIC, 1480, 1.0f, false, true, true, "0.8 Si + 0.5 Cu + 0.1 РЗМ + 0.05 Au/Pd -> 1.0 Техн.", "Истребители, РСЗО, ПВО/ПРО, радары, наведение");
    set(125,"ТНП", "Гражданские товары",   0, 0, EC::COMPOSITE_ALLOY, MT::STRATEGIC,  310, 1.2f, false, true, true, "Гражданские заводы (Fe/Топливо/Прод)", "Налоговая база и стабильность населения");
    set(126,"РЗМ", "Редкоземельные (РЗМ)", 0, 0, EC::COMPOSITE_ALLOY, MT::STRATEGIC, 1380, 1.1f, false, true, true, "Обогащение Nd, Dy, Y, La, Ce, Pr", "Магниты, системы наведения ракет, радары и истребители");
    set(127,"ВОР", "Вооружения (ВПК)",     0, 0, EC::COMPOSITE_ALLOY, MT::STRATEGIC,  690, 1.3f, false, true, true, "0.6 Сталь + 0.15 Al + 0.1 Cu + 0.1 Топливо -> 1.0 ВПК", "Снабжение своей армии, экспорт оружия и ленд-лиз");

    return t;
}

} // namespace

const std::array<ElementDef, COMMODITY_COUNT> &get_commodity_catalog() {
    static const std::array<ElementDef, COMMODITY_COUNT> kCatalog = build_commodity_catalog();
    return kCatalog;
}

const std::vector<uint16_t> &get_active_market_commodity_ids() {
    static const std::vector<uint16_t> kIds = []() {
        std::vector<uint16_t> v;
        v.reserve(COMMODITY_COUNT);
        const auto &cat = get_commodity_catalog();
        for (uint16_t i = 1; i < COMMODITY_COUNT; ++i) {
            if (cat[i].market_tier != MarketTier::LAB_ONLY) {
                v.push_back(i);
            }
        }
        return v;
    }();
    return kIds;
}

const std::vector<uint16_t> &get_strategic_core_commodity_ids() {
    static const std::vector<uint16_t> kCore = []() {
        std::vector<uint16_t> v;
        v.reserve(32);
        const auto &cat = get_commodity_catalog();
        for (uint16_t i = 1; i < COMMODITY_COUNT; ++i) {
            if (cat[i].is_strategic_core) {
                v.push_back(i);
            }
        }
        return v;
    }();
    return kCore;
}

const char *element_category_to_ru(ElementCategory cat) {
    switch (cat) {
        case ElementCategory::ALKALI:          return "Щелочной металл";
        case ElementCategory::ALKALINE_EARTH:  return "Щёлочноземельный металл";
        case ElementCategory::TRANSITION:      return "Переходный металл";
        case ElementCategory::POST_TRANSITION: return "Постпереходный металл";
        case ElementCategory::METALLOID:       return "Полуметалл";
        case ElementCategory::NONMETAL:        return "Неметалл";
        case ElementCategory::HALOGEN:         return "Галоген";
        case ElementCategory::NOBLE_GAS:       return "Инертный газ";
        case ElementCategory::LANTHANIDE:      return "Лантаноид (РЗМ)";
        case ElementCategory::ACTINIDE:        return "Актиноид";
        case ElementCategory::NOBLE_METAL:     return "Драгоценный металл";
        case ElementCategory::SYNTHETIC:       return "Синтетический трансуран";
        case ElementCategory::COMPOSITE_ALLOY: return "Сплав / Композит";
    }
    return "Элемент";
}

const char *market_tier_to_ru(MarketTier tier) {
    switch (tier) {
        case MarketTier::STRATEGIC:  return "Стратегический";
        case MarketTier::INDUSTRIAL: return "Промышленный";
        case MarketTier::SPECIALTY:  return "Спецэлемент";
        case MarketTier::LAB_ONLY:   return "Лабораторный";
    }
    return "Ресурс";
}

const char *diplo_action_type_to_ru(DiploActionType t) {
    switch (t) {
        case DiploActionType::WAR_DECLARED_AGGR:     return "Агрессивная война";
        case DiploActionType::WAR_DECLARED_DEF:      return "Оборонительная война";
        case DiploActionType::CITY_CAPTURED_STRIKE:  return "Удар и захват города";
        case DiploActionType::NUKE_STRIKE:           return "Ядерный удар";
        case DiploActionType::EXPEDITIONARY_SENT:    return "Отправка экспедиционного корпуса";
        case DiploActionType::CITY_LIBERATED:        return "Освобождение города";
        case DiploActionType::CONVOY_SUNK:           return "Потопление торгового конвоя";
        case DiploActionType::NAVAL_BLOCKADE:        return "Морская блокада";
        case DiploActionType::TRADE_DEAL_FAVORABLE:  return "Выгодная торговая сделка";
        case DiploActionType::TRADE_CONTRACT_BROKEN: return "Срыв торгового контракта";
        case DiploActionType::TARIFF_HIKE:           return "Повышение пошлин";
        case DiploActionType::EMBARGO_IMPOSED:       return "Введение эмбарго";
        case DiploActionType::SECONDARY_SANCTION:    return "Вторичные санкции";
        case DiploActionType::ASSETS_FROZEN:         return "Заморозка резервов";
        case DiploActionType::YIELD_REDIRECTED:      return "Перенаправление процентов заморозки";
        case DiploActionType::ASSETS_CONFISCATED:    return "Конфискация активов";
        case DiploActionType::ASSETS_UNFROZEN:       return "Разморозка активов";
        case DiploActionType::LOAN_GRANTED:          return "Выдача кредита";
        case DiploActionType::DEBT_FORGIVEN:         return "Списание / реструктуризация долга";
        case DiploActionType::LOAN_DEFAULTED:        return "Дефолт по кредиту";
        case DiploActionType::TRANSIT_CLOSED:        return "Перекрытие транзита";
        case DiploActionType::HUMANITARIAN_AID:      return "Гуманитарная помощь";
        case DiploActionType::RESOURCE_SUPPLY_GIFT:  return "Безвозмездная поставка ресурсов";
        case DiploActionType::DIPLOMATIC_VISIT:      return "Государственный визит";
        case DiploActionType::SECURITY_GUARANTEE:    return "Гарантия безопасности";
        case DiploActionType::UN_VOTE_SUPPORT:       return "Поддержка в Совбезе ООН";
        case DiploActionType::PACT_BROKEN:           return "Нарушение пакта / предательство";
        case DiploActionType::AID_ACCEPTED_FULL:     return "Полная помощь в кризисе";
        case DiploActionType::AID_ACCEPTED_PARTIAL:  return "Частичная помощь в кризисе";
        case DiploActionType::AID_REFUSED_EXPIRED:   return "Отказ в помощи союзнику";
        case DiploActionType::PEACE_SIGNED:          return "Подписание мирного договора";
        case DiploActionType::ALLIANCE_FORMED:       return "Заключение военного союза";
        case DiploActionType::ULTIMATUM_YIELDED:     return "Уступка ультиматуму под угрозой войны";
        case DiploActionType::ULTIMATUM_REFUSED:     return "Отказ от ультиматума (начата война)";
    }
    return "Дипломатическое действие";
}

const char *frozen_status_to_ru(FrozenAssetStatus s) {
    switch (s) {
        case FrozenAssetStatus::ACTIVE:         return "Активен";
        case FrozenAssetStatus::FROZEN:         return "Заморожен";
        case FrozenAssetStatus::YIELD_REDIRECT: return "Доход в фонд жертвы";
        case FrozenAssetStatus::CONFISCATED:    return "Конфискован";
        case FrozenAssetStatus::UNFROZEN:       return "Разморожен";
    }
    return "Неизвестно";
}

const char *loan_status_to_ru(LoanStatus s) {
    switch (s) {
        case LoanStatus::OFFERED:      return "Предложен";
        case LoanStatus::COUNTERED:    return "Контрпредложение";
        case LoanStatus::ACTIVE:       return "Действует";
        case LoanStatus::ARREARS:      return "Просрочка";
        case LoanStatus::RESTRUCTURED: return "Реструктурирован";
        case LoanStatus::DEFAULTED:    return "Дефолт";
        case LoanStatus::PAID_OFF:     return "Погашен";
        case LoanStatus::REJECTED:     return "Отклонён";
    }
    return "Неизвестно";
}

const char *fund_kind_to_ru(FundKind k) {
    switch (k) {
        case FundKind::SOVEREIGN_RESERVE:       return "Суверенный резервный фонд";
        case FundKind::DEFENSE:                 return "Фонд обороны";
        case FundKind::RECONSTRUCTION:          return "Фонд восстановления";
        case FundKind::HUMANITARIAN:            return "Гуманитарный фонд";
        case FundKind::COALITION_INTERNATIONAL: return "Союзный международный фонд";
        case FundKind::UN_RECOVERY:             return "Фонд восстановления ООН";
    }
    return "Фонд";
}

} // namespace godot
