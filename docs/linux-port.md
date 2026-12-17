# Переезд ZAVIRIA на Linux (Arch + KDE Plasma, Wayland)

Одна кодовая база под Windows и Linux. Windows-сборка по ходу не ломается.

## Как устроено

- `ZAVIRIA/platform/Os.h` — всё, что различается между ОС: пути, время, ini, регистр букв, язык системы, окружение.
  Реализации: `platform/win/*.cpp` и `platform/linux/*.cpp`. CMake сам выбирает нужную папку.
- `platform/Compat.h` — в Linux заменяет функции MSVC (`sprintf_s`, `_wcsicmp`, `localtime_s`, `_wfopen`…).
  `app/Platform.h` подключает windows.h в Windows и Compat.h в Linux.
- Пути из широких строк — только через `Os::FsPath` / `Os::FromFsPath`: в Linux std::filesystem в локали «C» портит кириллицу.
  Разделитель — `Os::kSepStr`. В широком `swprintf` широкую строку писать `%ls`, а не `%s`.
- ini в Windows читается системой, как раньше (cp1251); в Linux — свой разбор: старый cp1251 читает, пишет UTF-8 через временный файл.
- HTTP: Windows — WinHTTP (`platform/win/Http.cpp`), Linux — libcurl (`platform/linux/Http.cpp`), проверка TLS включена.
- Криптография — `platform/Crypto.h`: Windows — BCrypt и DPAPI, Linux — OpenSSL и Secret Service (KWallet).
  В Linux секреты ini шифруются ключом из связки ключей: `keyring:…`. Значения `dpapi:` из Windows в Linux не расшифровать — ввести заново.
- `CORE_PORTABLE` в `ZAVIRIA/CMakeLists.txt` — модули, которые уже собираются в Linux. Перенёс модуль — добавь в список.

## Сборка в Linux

```
cmake -S ZAVIRIA -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```
Пакеты Arch: `base-devel cmake ninja qt6-base qt6-declarative qt6-svg qt6-shadertools qt6-tools qt6-multimedia vulkan-headers curl openssl libsecret dbus libpulse ffmpeg ggml ggml-vulkan kdialog layer-shell-qt wl-clipboard kglobalaccel`.
Собирается вся программа: `build/bin/ZAVIRIA`. Нейросеть: нет `llama-server` — программа сама качает сборку llama.cpp с Vulkan (закреплённый выпуск b13146, сверка SHA-256) в `bin/llama.cpp`; нет модели — качает подходящую по памяти видеокарты (ModelStore::Recommended).
Непортированные модули — заглушки в `platform/linux/Pending.cpp` (данные не трогают).

## Готово (2026-12-10)
- Перевод с экрана, поиск по выделению, снимок области (qt/linux/ScreenTranslate.cpp): снимок — KWin ScreenShot2 (разрешение в ярлыке), запасной — портал; текст — tesseract (ставится сам через pkexec). Сочетания (Alt+T, Alt+S, Ctrl+Alt+S, Win+Пробел) задаются в программе и сами уходят в KDE.
- Быстрый перевод (Argos, ru↔en): в Linux без пакета argostranslate (тянет PyTorch) — те же модели напрямую через CTranslate2. Ставится сам при первом Alt+T в build/bin/data/argos (venv + модели, ≈550 МБ, лог logs/argos-setup.log); пока ставится — переводит нейросеть.
- Выделение (перевод, поиск, снимок) — на всех мониторах сразу: Wayland не говорит, где мышь, поэтому каждый монитор замирает со своим снимком; результат открывается на том, где выделили.

AudioOut, Chatter, ChatHistory, Fuzzy, Glyphs, Json, Lang, Layout (в Linux — пусто), Log, QrCode, Rates, Security, Settings, SpeechHealth, State, TextUtils, TrackWave,
AudioBands, BodySounds, Brain, ChatterboxVoice, DiscordRpc, Ears, EspeechVoice, Knowledge, LocalAi, Lyrics, ModelStore, Notifications, OfflineSkills,
OfflineTranslate, ScenarioMaker, Scenarios, Sidecar, SileroVoice, Telegram, ThemeCore, Weather; интерфейс Qt (`qt/linux/main.cpp`, `qt/linux/WindowFrame.cpp`).

- `platform/linux/MediaNow.cpp` — «Сейчас играет» по MPRIS через sd-bus, обложки — FFmpeg.
- Notifications — чужие уведомления: отдельное подключение к шине сеанса в режиме наблюдателя (`BecomeMonitor`, вызовы `Notify`), только чтение.
- DiscordRpc — Unix-сокет `discord-ipc-N` в `$XDG_RUNTIME_DIR` (и подпапки Flatpak/Snap).
- Ears — ggml из пакетов держит CPU и Vulkan модулями: `ggml_backend_load_all()` до whisper; берётся дискретная видеокарта.
- `Os::DecomposeKD` — Unicode NFKD (Windows — NormalizeString, Linux — ICU).
- SystemMonitor (`platform/linux/SystemMonitor.cpp`) — /proc, /sys/class/hwmon, NVIDIA — libnvidia-ml (спящую карту ноутбука не будим), Intel — по простою rc6, AMD — gpu_busy_percent.
- Круговое меню (PieMenu) — сочетание KDE через KGlobalAccel, по умолчанию Meta+Пробел (2026-12-10 его решение: зажатое колёсико в Wayland не поймать).
  Окно во весь экран, круг — где мышь (Wayland сообщает её при появлении окна; не сообщил за 0,25 с — посередине). Выбор щелчком, ПКМ/Backspace — назад, Esc — закрыть.
  Кнопка «записать сочетание» в настройках открывает «Комбинации клавиш» KDE.
- Launcher — программы из .desktop (XDG_DATA_DIRS/applications), поиск по Name[язык] и Name; запуск по Exec без shell. Показать/спрятать/закрыть окно чужой программы в Wayland нельзя.
- Ярлык `~/.local/share/applications/zaviria.desktop` и значок пишет сама программа при запуске (нужен KDE и порталам).
- Downloads — inotify; FileGuard (`platform/linux/FileGuard.cpp`) — корзина по freedesktop, проверки антивирусом нет.
- Островок (Notch) — тот же `app/Notch.cpp`: GDI+ поверх QPainter (`qt/linux/GdiPlus.h`), Win32-окно поверх Qt + layer-shell (`qt/linux/WinShim.*`).
  Окно нагрузки (Overlay) — так же; блок двигаем сами (в Wayland окна слоя не двигает KWin), только на основном экране. FPS в Linux не считаем.
  Мышь ловится только над островком (в покое — полоска у края). Нет: цвета экрана под островком, скрытия в полноэкранных играх; раскладка — через D-Bus KDE.

## Очередь

1. **Ядро разговора:** Spake2, Brain (тянет Browser.h с HWND),
   Skills/ExtraSkills/OfflineSkills, Knowledge, LocalAi (запуск llama-server — `posix_spawn`, без shell), Messenger, Telegram.
2. **Голос:** Ears (микрофон через miniaudio — уже кроссплатформенный; whisper/ggml собрать под Linux с Vulkan),
   Voice + EspeechVoice/ChatterboxVoice/SileroVoice/NeuralVoice/OfflineTranslate (общий кусок — запуск Python-серверов: вынести в `Os::Spawn`), Sidecar.
3. **Интерфейс Qt:** qt/main.cpp, AppBridge, Prefs, ChatModel, WindowFrame (рамка окна — KWin сам), трей — QSystemTrayIcon.
4. **Системное:** AudioDevices/AudioBands → PipeWire/PulseAudio + BlueZ (заряд), SystemMonitor/ProcessMonitor → /proc, /sys, NVML,
   Pc (громкость, яркость), Autostart → `~/.config/autostart/*.desktop`, Launcher → `.desktop`-файлы. Таймеры островка (Skills::Countdowns) — пока заглушки.
   (снимок — портал `org.freedesktop.portal.Screenshot`, глобальные клавиши — портал GlobalShortcuts). Fps — в Linux только через MangoHud-подобный путь, позже.
5. **Не переносим:** старые ImGui-экраны (Ui, *Page.cpp, Widgets, HomeWidgets, Theme, Visuals, ShaderBackdrop) — в Qt-сборке не используются; EcoMode, Uninstall, Updater (в Linux — пакет).

Карта ошибок компилятора по всем файлам `app/` — скрипт `g++ -fsyntax-only` по каждому файлу (см. журнал CLAUDE.md, 2026-12-05).
