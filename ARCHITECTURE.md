# ARCHITECTURE.md — Руководство разработчика и ИИ-агента Pixel-War

**Pixel-War** — 2D-мультиплеерная глобальная стратегия в реальном времени (в духе Hearts of Iron IV) на **Godot 4.7+ (GL Compatibility)** с высокопроизводительным нативным ядром **C++20 (GDExtension + ENet + Radmin VPN)**.

Репозиторий готов к немедленному запуску после клонирования: запечённая карта мира `3840×1920` (`data/world_map/`), процедурные звуки (`assets/audio/`), векторные иконки (`assets/icons/`) и собранная Windows-библиотека (`bin/libpixelwar_core.windows.template_debug.x86_64.dll`) уже включены в Git.

---

## 1. Структура проекта

```text
Pixel-War/
├── .agent/skills/pixel-war-dev/   # Правила разработки для ИИ-агентов команды
├── assets/
│   ├── audio/                     # 11 процедурных WAV-семплов (16-bit PCM, 44100 Hz)
│   ├── fonts/                     # JetBrains Mono (Regular / SemiBold) для табличных цифр
│   ├── icons/                     # Минималистичные SVG-иконки (24×24, 1.5px stroke)
│   ├── maps/modern_world/         # Резервные растровые слои политической карты
│   ├── sprites/                   # Пиксель-арт спрайты дивизий, техники и маркеров (Nearest)
│   └── ui/                        # Тема Dark Glassmorphism (tactical_theme.tres) и иконка игры
├── bin/
│   └── libpixelwar_core.windows.template_debug.x86_64.dll  # Готовое C++20 ядро для Windows
├── data/
│   ├── technologies.json          # Древо технологий (промышленность, армия, бункеры, ЯО)
│   ├── units.json                 # Арсенал и национальные образцы техники стран мира
│   └── world_map/                 # Запечённая карта 3840×1920 (235 стран, 4170 регионов, 19992 города)
├── scenes/
│   └── Main.tscn                  # Корневая сцена (WorldRoot + UILayer)
├── scripts/
│   ├── MainController.gd          # Оркестратор сцен (меню, редактор, матч, мультиплеер-лобби)
│   ├── autoload/
│   │   ├── GameBridge.gd          # Единственный мост между Godot UI и C++20 ядром + сетевой протокол
│   │   └── AudioSynth.gd          # Пул из 12 AudioStreamPlayer, громкость, кулдауны WAV
│   ├── editor/
│   │   └── CustomMapEditorUI.gd   # Редактор своей страны и карты
│   ├── map/
│   │   ├── WorldMapController.gd  # 32-чанковый (8×4) GPU-рендер карты, зум в курсор, рамка, бои, Лассо
│   │   └── CityOverlay.gd         # Экранный LOD-рендер названий стран и городов с анти-наложением
│   └── ui/
│       ├── MainMenuLobby.gd       # Главное меню, выбор страны, Radmin VPN браузер и общее лобби
│       ├── TacticalHUD.gd         # Верхняя панель ресурсов, Штаб управления (5 вкладок), сводка
│       ├── CountryActionDialog.gd # Окно иностранного государства, война и факторы дипломатии ИИ
│       ├── CountryPassportDialog.gd # Паспорт государства и редактор флага/герба
│       ├── FlagGenerator.gd       # Процедурный генератор флагов и гербов (РФ, США, Ватикан и др.)
│       └── IconLibrary.gd         # Кэш SVG-иконок, шрифтов и русской локализации терминов
├── shaders/
│   └── world_map.gdshader         # 2D-шейдер границ стран/регионов, рельефа, бункеров и захвата
├── src_cpp/
│   ├── CMakeLists.txt             # Конфигурация сборки C++20 (GDExtension + vendored ENet 1.3.18)
│   ├── build_core.ps1             # Скрипт пересборки DLL и Pixel-War-Launcher.exe (MSVC + Ninja)
│   ├── launcher/                  # Нативный Win32 GUI-лаунчер (без консоли и без .bat)
│   ├── src/
│   │   ├── register_types.{h,cpp} # Регистрация классов GDExtension в Godot 4
│   │   ├── world_sim.{h,cpp}      # Симуляция мира: фронт, бои, экономика, очереди, ИИ, .pwsave v3
│   │   ├── enet_transport.{h,cpp} # Сервер/клиент ENet (команды, дельты, снапшоты, лобби)
│   │   └── radmin_network.{h,cpp} # Автодетектор Radmin VPN (26.x.x.x) и UDP-поиск комнат по имени
│   └── thirdparty/
│       └── enet/                  # Встроенные исходники ENet 1.3.18
├── tools/
│   ├── fetch_open_map_data.py     # Загрузка открытых геоданных (Natural Earth + GeoNames)
│   ├── process_world_geojson.py   # Запекание карты 3840×1920 в data/world_map/
│   ├── generate_audio_assets.py   # Генерация 11 WAV-семплов в assets/audio/
│   ├── generate_svg_icons.py      # Генерация векторных SVG-иконок в assets/icons/
│   ├── generate_pixel_sprites.py  # Генерация пиксель-арт спрайтов юнитов
│   └── verify_pixel_war.gd        # Комплексный headless-автотест ядра, карты, дипломатии и сети
├── pixelwar_core.gdextension      # Манифест подключения нативной библиотеки к Godot 4
├── Pixel-War-Launcher.exe         # Портативный Win32-лаунчер (сам находит Godot 4 в Steam / GODOT_PATH)
└── project.godot                  # Конфигурация Godot 4 (Nearest, GL Compatibility, Adaptive VSync)
```

---

## 2. Поток данных и разделение ответственности

```text
[Игрок / UI (TacticalHUD, CountryActionDialog, WorldMapController)]
        │  GameBridge.submit_command({action, ...})
        ▼
[GameBridge.gd (Autoload)] ──(клиент ENet: пакет type 1)──▶ [Хост: PixelWarNet]
        │  execute_authoritative_command()
        ▼
[PixelWarSim (C++20, 12 Гц)]
  ├── Экономика, жилые дома, очередь строительства (step_construction_queue)
  ├── Выборочная мобилизация населения (0..25%)
  ├── Древо технологий и ядерная программа
  ├── Дипломатия ИИ с расчётом очков (-1000..+100) и факторов
  ├── Бои дивизий, отступление и маркеры сражений (active_battles)
  ├── Медленный фронтовой захват (4-связная граница, без круговой заливки)
  └── Дельта-синхронизация (ENet type 2) и ZSTD-сейвы .pwsave v3
        │  pop_dirty_chunks() + get_units_snapshot() + get_active_battles() + pop_recent_events()
        ▼
[WorldMapController + CityOverlay + AudioSynth]
  └── Обновление только изменённых чанков (8×4) на GPU -> 60+ FPS во время войны
```

**Ключевой принцип:** вся бизнес-логика, расчёты и валидация команд выполняются **только в C++20** (`src_cpp/src/world_sim.cpp`). GDScript никогда не меняет напрямую состояние мира — он отправляет команду через `GameBridge.submit_command()` и отображает снимки, возвращаемые ядром.

---

## 3. Быстрый старт и пересборка C++20 модуля (Windows)

### Запуск игры без пересборки C++
1. Установите **Godot Engine 4.3+** (рекомендуется 4.7.x через Steam).
2. Запустите `Pixel-War-Launcher.exe` (автоматически найдёт Godot в Steam или по переменной `GODOT_PATH`) либо откройте `project.godot` в Godot и нажмите **F5**.

### Пересборка нативного модуля C++20 (`GDExtension`)
Требования: **Visual Studio 2022/2026 (Desktop development with C++)**, **CMake 3.20+**, **Ninja**, **Git**.

1. Один раз склонируйте `godot-cpp` (ветка `4.5`) в папку `src_cpp/thirdparty/godot-cpp`:
   ```powershell
   git clone --depth 1 --branch 4.5 https://github.com/godotengine/godot-cpp.git src_cpp/thirdparty/godot-cpp
   ```
2. Проверьте путь к Visual Studio в `src_cpp/build_core.ps1` (переменная `$vsPath`) или запустите сборку из **x64 Native Tools Command Prompt for VS**:
   ```powershell
   powershell -ExecutionPolicy Bypass -File src_cpp/build_core.ps1
   ```
   Либо напрямую через CMake + Ninja из Developer PowerShell for VS:
   ```powershell
   cmake -S src_cpp -B src_cpp/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DGODOTCPP_TARGET=template_debug
   cmake --build src_cpp/build --parallel
   ```
3. Готовая библиотека автоматически сохраняется в:
   `bin/libpixelwar_core.windows.template_debug.x86_64.dll`

### Автоматическая проверка перед пушем
```powershell
& "C:\Program Files (x86)\Steam\steamapps\common\Godot Engine\godot.windows.opt.tools.64.exe" --headless --path . --script res://tools/verify_pixel_war.gd
```
Все проверки (карта `3840×1920`, стандарты РФ + Ватикан, очередь строительства, отказы дипломатии США `-1000`, медленный фронтовой захват, маркеры боёв, 11 WAV-файлов, обнаружение комнаты Radmin VPN и roundtrip `.pwsave v3`) должны завершиться с кодом `0` и нулём ошибок.

---

## 4. Строгие правила для команды и ИИ-агентов

1. **Ноль эмодзи и спецсимволов в интерфейсе и коде.**
   Для всех кнопок, статусов и индикаторов используются исключительно 24×24 SVG-иконки из `assets/icons/` через `IconLibrary.get_icon()`.
2. **Никакого технического мусора и отладочного жаргона в UI.**
   В меню и HUD запрещено выводить слова вроде `C++20`, `ENet`, `ZSTD`, номера портов `26777/26778` и системные имена сетевых драйверов. Игрок видит атмосферную стратегию на чистом русском языке.
3. **Жёсткое разделение симуляции и интерфейса.**
   Любая новая механика (экономика, бои, дипломатия, технологии) добавляется в `PixelWarSim` (C++20), прокидывается через `GameBridge.gd` и сохраняется в `.pwsave`.
4. **Абсолютный запрет на заглушки (`TODO`, пустые кнопки, фейковые числа).**
   Каждый элемент интерфейса должен реально работать, влиять на симуляцию и иметь понятную обратную связь (визуальную и звуковую через `AudioSynth`).
5. **Бюджет производительности и памяти (< 450 МБ ОЗУ, 60+ FPS).**
   - Запрещено создавать отдельные ноды для городов и регионов (используйте `CityOverlay.gd` и `world_map.gdshader`).
   - Запрещено пересканировать все 7,37 млн пикселей карты в игровом тике — только инкрементальные O(1)-обновления и 32-чанковый `dirty_chunk_mask`.
   - Сохраняйте `.import` рядом с текстурами, чтобы не слетала фильтрация пиксель-арта `Nearest`.
6. **Безопасность и совместимость с Windows.**
   - Не создавайте `.bat` и `.cmd` лаунчеры (срабатывают эвристики антивирусов) — используйте `Pixel-War-Launcher.exe` и `.ps1`.
   - Для всех `Control` под `CanvasLayer` используйте `set_anchors_and_offsets_preset(...)` (а не `set_anchors_preset(...)`), чтобы панели не схлопывались в `0×0`.
   - Никогда не коммитьте `.godot/`, `src_cpp/build/`, `*.pdb`, `*.ilk`, `*.obj` и локальные сейвы `saves/*.pwsave`.
