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
- `CORE_PORTABLE` в `ZAVIRIA/CMakeLists.txt` — модули, которые уже собираются в Linux. Перенёс модуль — добавь в список.

## Сборка в Linux

```
cmake -S ZAVIRIA -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```
Пакеты Arch: `base-devel cmake ninja qt6-base qt6-declarative qt6-svg qt6-shadertools qt6-tools vulkan-headers curl dbus libpulse`.
Пока собирается только ядро (`libzaviria_core.a`), без интерфейса.

## Готово (2026-12-05)

AudioOut, Chatter, ChatHistory, Fuzzy, Glyphs, Json, Lang, Layout (в Linux — пусто), Log, QrCode, Rates, Settings, SpeechHealth, State, TextUtils, TrackWave.

## Очередь

1. **Ядро разговора:** Security (DPAPI → libsecret/KWallet, bcrypt → OpenSSL), Spake2, Brain (тянет Browser.h с HWND),
   Skills/ExtraSkills/OfflineSkills, Knowledge, LocalAi (запуск llama-server — `posix_spawn`, без shell), Messenger, Telegram.
2. **Голос:** Ears (микрофон через miniaudio — уже кроссплатформенный; whisper/ggml собрать под Linux с Vulkan),
   Voice + EspeechVoice/ChatterboxVoice/SileroVoice/NeuralVoice/OfflineTranslate (общий кусок — запуск Python-серверов: вынести в `Os::Spawn`), Sidecar.
3. **Интерфейс Qt:** qt/main.cpp, AppBridge, Prefs, ChatModel, WindowFrame (рамка окна — KWin сам), трей — QSystemTrayIcon.
4. **Системное:** MediaNow → MPRIS (D-Bus), AudioDevices/AudioBands → PipeWire/PulseAudio + BlueZ (заряд), SystemMonitor/ProcessMonitor → /proc, /sys, NVML,
   Pc (громкость, яркость), Autostart → `~/.config/autostart/*.desktop`, Launcher → `.desktop`-файлы, Downloads → inotify, Notifications → D-Bus.
5. **Поверх экрана:** островок (Notch) → layer-shell (`layer-shell-qt` у KDE), окно нагрузки, круговое меню, перевод/поиск по экрану
   (снимок — портал `org.freedesktop.portal.Screenshot`, глобальные клавиши — портал GlobalShortcuts). Fps — в Linux только через MangoHud-подобный путь, позже.
6. **Не переносим:** старые ImGui-экраны (Ui, *Page.cpp, Widgets, HomeWidgets, Theme, Visuals, ShaderBackdrop) — в Qt-сборке не используются; EcoMode, Uninstall, Updater (в Linux — пакет).

Карта ошибок компилятора по всем файлам `app/` — скрипт `g++ -fsyntax-only` по каждому файлу (см. журнал CLAUDE.md, 2026-12-05).
