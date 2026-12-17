// Linux: модули, которые ещё не перенесены (см. docs/linux-port.md, «Очередь»).
// Здесь — безопасные замены: ничего не стирают и не ломают, а честно отвечают «в Linux пока нет».
// Простое уже сделано по-настоящему: громкость (wpctl), буфер обмена (wl-paste), автозапуск (.desktop).
// Перенёс модуль — добавь его в CORE_PORTABLE и убери его раздел отсюда.

#include "../Crypto.h"
#include "../Desktop.h"
#include "../Os.h"

#include "Autostart.h"
#include "Settings.h"
#include "Launcher.h"
#include "KeyBinds.h"
#include "Browser.h"
#include "EcoMode.h"
#include "Fps.h"
#include "Input.h"
#include "Log.h"
#include "MediaNow.h"
#include "LookFile.h"
#include "AudioDevices.h"
#include "Pc.h"
#include "PowerMode.h"
#include "ProcessGovernor.h"
#include "Pult.h"
#include "RemoteDesktop.h"
#include "Screen.h"
#include "Skills.h"
#include "TelegramLogin.h"
#include "TextUtils.h"
#include "Uninstall.h"
#include "Updater.h"
#include "Voice.h"

#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <vector>
#include <cwchar>
#include <chrono>
#include <thread>
#include <cwctype>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace {
    // вывод команды (без оболочки пользователя: команды здесь — свои, без внешних данных)
    bool Run(const std::string& command, std::string& out) {
        out.clear();
        FILE* pipe = popen((command + " 2>/dev/null").c_str(), "r");
        if (!pipe) return false;
        char buffer[512];
        while (fgets(buffer, sizeof(buffer), pipe)) out += buffer;
        return pclose(pipe) == 0;
    }
    bool Run(const std::string& command) { std::string ignored; return Run(command, ignored); }

    const char* kNotYet = "в Linux пока нет";
}

// ------------------------------------------------------------ Pc: громкость — PipeWire (wpctl), буфер — Wayland (wl-paste)
std::optional<int> Pc::Volume() {
    std::string out; // «Volume: 0.45» или «Volume: 0.45 [MUTED]»
    if (!Run("wpctl get-volume @DEFAULT_AUDIO_SINK@", out)) return std::nullopt;
    const size_t at = out.find(':');
    if (at == std::string::npos) return std::nullopt;
    return static_cast<int>(std::atof(out.c_str() + at + 1) * 100.0 + 0.5);
}
bool Pc::SetVolume(int percent) {
    percent = std::clamp(percent, 0, 100);
    return Run("wpctl set-volume @DEFAULT_AUDIO_SINK@ " + std::to_string(percent) + "%");
}
bool Pc::IsMuted() {
    std::string out;
    return Run("wpctl get-volume @DEFAULT_AUDIO_SINK@", out) && out.find("[MUTED]") != std::string::npos;
}
bool Pc::SetMute(bool mute) { return Run(std::string("wpctl set-mute @DEFAULT_AUDIO_SINK@ ") + (mute ? "1" : "0")); }
std::string Pc::Clipboard() {
    std::string out;
    Run("wl-paste --no-newline --type text", out);
    return out;
}

// ------------------------------------------------------------ Autostart: ~/.config/autostart/zaviria.desktop
namespace {
    std::filesystem::path AutostartFile() {
        std::wstring config = Os::Env(L"XDG_CONFIG_HOME");
        if (config.empty()) config = Os::Env(L"HOME") + L"/.config";
        return Os::FsPath(config) / "autostart" / "zaviria.desktop";
    }
}
bool Autostart::Enabled() {
    std::ifstream in(AutostartFile());
    if (!in) return false;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // запись ведёт именно на эту программу и не выключена в «Автозапуске» KDE
    return text.find(Os::ToUtf8(Os::ExecutablePath())) != std::string::npos && text.find("Hidden=true") == std::string::npos;
}
void Autostart::Set(bool enabled) {
    std::error_code error;
    const auto file = AutostartFile();
    if (!enabled) { std::filesystem::remove(file, error); return; }
    std::filesystem::create_directories(file.parent_path(), error);
    std::ofstream out(file, std::ios::trunc);
    out << "[Desktop Entry]\nType=Application\nName=ZAVIRIA\nIcon=zaviria\n"
        << "Exec=\"" << Os::ToUtf8(Os::ExecutablePath()) << "\" " << Os::ToUtf8(Autostart::kFlag) << "\n"
        << "X-GNOME-Autostart-enabled=true\n";
}
void Autostart::Migrate() {}

// ------------------------------------------------------------ Screen: снимки — TODO (портал Screenshot), картинки — TODO
std::vector<uint8_t> Screen::CaptureJpeg(int, int) { return {}; }
std::string Screen::Base64(const std::vector<uint8_t>& data) { return Crypto::Base64(data.data(), data.size()); }
std::vector<uint8_t> Screen::ClipboardJpeg(int, int) { return {}; }
bool Screen::ClipboardHasImage() { return false; }
std::vector<uint8_t> Screen::FileJpeg(const std::wstring&, int, int) { return {}; }

// ------------------------------------------------------------ Voice: TODO — нейроголоса (Python-серверы) и запасной голос (speech-dispatcher)


// ------------------------------------------------------------ Skills: в Linux пока самое нужное — музыка, звук, блокировка; остальное уходит нейросети
static std::optional<std::string> SimpleSkill(const std::string& command) {
    std::wstring w = Text::LowerRu(Text::ToWide(command));
    for (wchar_t& c : w) { if (c == L'ё') c = L'е'; else if (std::iswpunct(c)) c = L' '; }
    w = L" " + w + L" ";
    const auto has = [&](std::initializer_list<const wchar_t*> list) {
        return std::any_of(list.begin(), list.end(), [&](const wchar_t* p) { return w.find(p) != std::wstring::npos; });
    };
    int number = -1; // «громкость 40», «на 20 процентов»
    for (size_t i = 0; i < w.size(); ++i)
        if (std::iswdigit(w[i])) { number = std::min(100, std::stoi(w.substr(i, 3))); break; }

    if (has({ L"выключи звук", L"отключи звук", L"без звука", L"замьют", L"заглуши", L"убери звук" })) {
        return Pc::SetMute(true) ? std::string("Выключила звук") : std::string("Не получилось выключить звук");
    }
    if (has({ L"включи звук", L"верни звук", L"размьют" })) {
        return Pc::SetMute(false) ? std::string("Звук включён") : std::string("Не получилось включить звук");
    }
    const bool sound = has({ L"звук", L"громк", L"музык" }); // «уменьши яркость» — не про звук
    const bool louder = has({ L"громче" }) || (sound && has({ L"прибав", L"увелич", L"повысь", L"подними" }));
    const bool quieter = has({ L"тише" }) || (sound && has({ L"убав", L"уменьш", L"понизь", L"снизь", L"приглуши" }));
    if (louder || quieter || (has({ L"громкост" }) && number >= 0)) {
        const int now = Pc::Volume().value_or(50);
        const int target = std::clamp(louder || quieter ? now + (louder ? 1 : -1) * (number > 0 ? number : 10) : number, 0, 100);
        if (target > 0) Pc::SetMute(false);
        return Pc::SetVolume(target) ? "Громкость " + std::to_string(target) + "%" : std::string("Не получилось поменять громкость");
    }
    const MediaNow::Track t = MediaNow::Snapshot();
    if (has({ L"следующий трек", L"следующая песн", L"следующую песн", L"следующее видео", L" следующую ", L"скипни", L"пропусти трек", L"пропусти песн", L"переключи трек", L"переключи песн" })) {
        if (!t.present) return std::string("Сейчас ничего не играет");
        MediaNow::Control(MediaNow::Action::Next);
        return std::string("");
    }
    if (has({ L"предыдущий трек", L"предыдущая песн", L"предыдущую песн", L"предыдущее видео", L"прошлый трек", L"прошлую песн", L"верни трек" })) {
        if (!t.present) return std::string("Сейчас ничего не играет");
        MediaNow::Control(MediaNow::Action::Previous);
        return std::string("");
    }
    if (has({ L" пауз", L"останови музык", L"останови видео", L"стоп музык", L"стоп видео", L"выключи музык" })) {
        if (t.playing) MediaNow::Control(MediaNow::Action::PlayPause);
        return std::string(t.present ? "" : "Сейчас ничего не играет");
    }
    if (has({ L"сними с паузы", L"продолжи музык", L"продолжи видео", L"включи музык", L"играй дальше", L" плей " })) {
        if (!t.present) return std::string("Плеер не открыт — запусти музыку, и я подхвачу");
        if (!t.playing) MediaNow::Control(MediaNow::Action::PlayPause);
        return std::string("");
    }
    if (has({ L"заблокируй" })) { PowerMode::Lock(); return std::string("Блокирую. Возвращайся скорее!"); }
    return std::nullopt;
}

// ------------------------------------------------------------ голосовые действия: программы и сообщения
// «Ави, открой телеграм, зайди в чат с Мамой и напиши ей привет»: открыть мессенджер, найти чат поиском, вставить текст, отправить.
// Wayland не даёт нажимать клавиши в чужие окна — нажимает виртуальная клавиатура (KeyBinds::Press), текст идёт через буфер обмена.
namespace {
    std::wstring Low(const std::string& s) {
        std::wstring w = Text::LowerRu(Text::ToWide(s));
        for (wchar_t& c : w) if (c == L'ё') c = L'е';
        return w;
    }
    std::string Trimmed(std::string s) {
        static const char* kTrim = " \t\r\n.,!?;:«»\"'";
        s.erase(0, s.find_first_not_of(kTrim));
        const size_t end = s.find_last_not_of(kTrim);
        s.erase(end == std::string::npos ? 0 : end + 1);
        return s;
    }
    // позиция слова/фразы в исходной строке (без учёта регистра), npos — нет
    size_t FindWord(const std::wstring& low, const std::wstring& what, size_t from = 0) {
        for (size_t at = low.find(what, from); at != std::wstring::npos; at = low.find(what, at + 1)) {
            const bool startOk = at == 0 || !std::iswalnum(low[at - 1]);
            if (startOk) return at;
        }
        return std::wstring::npos;
    }

    struct Messenger_ { const char* app; const char* cls; const char* search; };
    const Messenger_ kTelegram{ "telegram", "telegram", "ctrl+f" }; // Telegram Desktop и его форки (AyuGram…): класс окна содержит «telegram»/«ayugram»
    const Messenger_ kDiscord{ "discord", "discord", "ctrl+k" };

    // «Мамой» → «Мам»: поиск чатов ищет по началу слова, так находится и «Мама», и «Мамуля»
    std::string SearchStem(const std::string& spoken) {
        // свои названия из [contacts]: «мама=Мамочка»
        const std::string key = Text::ToUtf8(Low(spoken));
        if (const std::string own = Config::Value("contacts", key.c_str(), ""); !own.empty()) return own;
        std::wstring w = Text::ToWide(spoken);
        const std::wstring lw = Low(spoken);
        static const wchar_t* kEnds[] = { L"ою", L"ею", L"ой", L"ей", L"ом", L"ем", L"ым", L"им", L"ам", L"ям", L"у", L"ю", L"е", L"и", L"а", L"я" };
        for (const wchar_t* e : kEnds) {
            const size_t n = std::wcslen(e);
            if (lw.size() >= n + 3 && lw.compare(lw.size() - n, n, e) == 0) { w.resize(w.size() - n); break; }
        }
        return Text::ToUtf8(w);
    }

    bool WaitActive(const char* cls, int ms) {
        for (int t = 0; t < ms; t += 100) {
            const std::string a = KeyBinds::ActiveApp();
            if (a.find(cls) != std::string::npos || (std::string(cls) == "telegram" && a.find("ayugram") != std::string::npos)) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        return false;
    }

    // Открыть программу и дождаться её окна впереди
    bool OpenAndFocus(const Messenger_& m, std::string& shownName) {
        const auto opened = Launcher::Open(m.app);
        if (!opened.found) return false;
        shownName = opened.name;
        if (WaitActive(m.cls, 1500)) return true;
        for (int i = 0; i < 12; ++i) { // окно ещё грузится или KWin не дал ему фокус — выводим вперёд сами
            if (KeyBinds::Activate(m.cls) || (std::string(m.cls) == "telegram" && KeyBinds::Activate("ayugram"))) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(700));
        }
        return WaitActive(m.cls, 500);
    }

    // Весь путь — в фоне: программа может запускаться несколько секунд, а ответ голосом нужен сразу
    void SendInChat(Messenger_ m, std::string who, std::string text) {
        std::thread([m, who, text] {
            std::string name;
            if (!OpenAndFocus(m, name)) { Log::Write("действия: не открыла " + std::string(m.app) + " или его окно не стало активным"); return; }
            if (!KeyBinds::HasAccess() && !KeyBinds::Press("esc")) { Log::Write("действия: нет доступа к виртуальной клавиатуре (/dev/uinput)"); return; }
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            const auto stillThere = [&] { return WaitActive(m.cls, 300); }; // окно увели — дальше не жмём: клавиши ушли бы не туда
            if (std::string(m.cls) == "telegram") { KeyBinds::Press("esc"); std::this_thread::sleep_for(std::chrono::milliseconds(150)); KeyBinds::Press("esc"); }
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            if (!stillThere()) return;
            KeyBinds::Press(m.search);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            KeyBinds::Press("ctrl+a");
            KeyBinds::Paste(SearchStem(who));
            std::this_thread::sleep_for(std::chrono::milliseconds(1200)); // результаты поиска приходят с сервера
            if (!stillThere()) return;
            KeyBinds::Press("enter");
            std::this_thread::sleep_for(std::chrono::milliseconds(800));
            if (text.empty() || !stillThere()) return;
            KeyBinds::Paste(text);
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            if (!stillThere()) return;
            KeyBinds::Press("enter");
            Log::Write("действия: сообщение в " + std::string(m.app) + " отправлено");
        }).detach();
    }

    // «зайди в чат с Мамой и напиши ей привет», «напиши маме в телеграм привет», «отправь Саше в дискорде как дела»
    std::optional<std::string> MessageCommand(const std::string& command) {
        const std::wstring low = Low(command);
        const std::wstring orig = Text::ToWide(command);
        const bool discord = low.find(L"дискорд") != std::wstring::npos || low.find(L"discord") != std::wstring::npos;
        const bool telegram = low.find(L"телеграм") != std::wstring::npos || low.find(L"телег") != std::wstring::npos || low.find(L"телеге") != std::wstring::npos
                              || low.find(L" тг") != std::wstring::npos || low.find(L"telegram") != std::wstring::npos;
        std::wstring who, text;
        // кому: «чат с Мамой», «переписку с Сашей», «диалог с …»
        for (const wchar_t* p : { L"чат с ", L"чат со ", L"переписку с ", L"диалог с ", L"личку с ", L"лс с " }) {
            if (const size_t at = FindWord(low, p); at != std::wstring::npos) {
                const size_t from = at + std::wcslen(p);
                size_t end = from;
                while (end < low.size() && (std::iswalnum(low[end]) || low[end] == L'-')) ++end;
                who = orig.substr(from, end - from);
                break;
            }
        }
        // что: после «напиши/отправь/скажи», без «ей/ему/им/что»
        size_t verbEnd = std::wstring::npos;
        for (const wchar_t* v : { L"напиши ", L"отправь ", L"написать ", L"скажи ", L"передай " }) {
            if (const size_t at = FindWord(low, v); at != std::wstring::npos) { verbEnd = at + std::wcslen(v); break; }
        }
        if (verbEnd != std::wstring::npos) {
            std::wstring rest = orig.substr(verbEnd);
            std::wstring restLow = low.substr(verbEnd);
            const auto dropWord = [&](std::initializer_list<const wchar_t*> words) {
                for (const wchar_t* wd : words) {
                    const size_t n = std::wcslen(wd);
                    if (restLow.compare(0, n, wd) == 0 && (restLow.size() == n || !std::iswalnum(restLow[n]))) {
                        rest.erase(0, std::min(rest.size(), n + 1)); restLow.erase(0, std::min(restLow.size(), n + 1)); return true;
                    }
                }
                return false;
            };
            const auto dropMessenger = [&] { return dropWord({ L"в телеграм", L"в телеграме", L"в телеге", L"в тг", L"в дискорд", L"в дискорде", L"сообщение" }); };
            dropMessenger();
            if (!dropWord({ L"ей", L"ему", L"им", L"ему что", L"ей что" }) && who.empty()) { // «напиши маме привет» — первое слово и есть кому
                size_t end = 0;
                while (end < restLow.size() && (std::iswalnum(restLow[end]) || restLow[end] == L'-')) ++end;
                if (end > 0) { who = rest.substr(0, end); rest.erase(0, std::min(rest.size(), end + 1)); restLow.erase(0, std::min(restLow.size(), end + 1)); }
            }
            dropMessenger();
            dropWord({ L"что" });
            text = rest;
        }
        if (who.empty()) return std::nullopt;
        // без мессенджера в фразе и без «чата» — это не сюда («напиши письмо», «скажи анекдот»)
        const bool chatWords = low.find(L"чат") != std::wstring::npos || low.find(L"переписк") != std::wstring::npos || low.find(L"диалог") != std::wstring::npos;
        if (!discord && !telegram && !chatWords) return std::nullopt;
        const std::string whoU = Trimmed(Text::ToUtf8(who)), textU = Trimmed(Text::ToUtf8(text));
        if (whoU.empty()) return std::nullopt;
        if (textU.size() > 2000) return std::string("Слишком длинное сообщение — скажи покороче");
        const Messenger_ m = discord && !telegram ? kDiscord : kTelegram;
        if (!Launcher::Find(m.app).found) return std::string(discord ? "Не нашла Discord на компьютере" : "Не нашла Telegram на компьютере");
        SendInChat(m, whoU, textU);
        const std::string where = discord && !telegram ? "в Discord" : "в Telegram";
        return textU.empty() ? "Открываю чат с " + whoU + " " + where : "Пишу " + whoU + " " + where + ": «" + textU + "»";
    }

    // Открытую программу — на экран: в Wayland новое окно часто остаётся позади (защита от кражи фокуса),
    // а уже запущенная может сидеть в трее. Ждём её окно до ~10 с и выводим вперёд скриптом KWin
    void BringToFront(const std::string& shownName) {
        std::string part; // «Google Chrome» → «google»: класс окна обычно содержит первое слово названия
        for (const char c : shownName) {
            if (c == ' ') { if (!part.empty()) break; continue; }
            part += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (part.size() < 3) return;
        std::thread([part] {
            for (int i = 0; i < 20; ++i) {
                if (KeyBinds::ActiveApp().find(part) != std::string::npos || KeyBinds::Activate(part)) return;
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
            Log::Write("действия: окно «" + part + "» не появилось — вывести вперёд не получилось");
        }).detach();
    }

    // «открой телеграм», «запусти стим»
    std::optional<std::string> OpenCommand(const std::string& command) {
        const std::wstring low = Low(command);
        for (const wchar_t* v : { L"открой ", L"запусти ", L"открыть ", L"запустить " }) { // «включи свет» — не про программы
            const size_t at = FindWord(low, v);
            if (at == std::wstring::npos || at > 12) continue; // глагол — в начале шага, а не «как открыть файл»
            std::string what = Trimmed(Text::ToUtf8(Text::ToWide(command).substr(at + std::wcslen(v))));
            if (what.empty() || Text::ToWide(what).size() > 40) return std::nullopt;
            const auto r = Launcher::Open(what);
            if (!r.found) return std::nullopt; // «включи свет» — не программа: пусть разбирается нейросеть
            BringToFront(r.name);
            return "Открываю " + r.name;
        }
        return std::nullopt;
    }

    // шаги цепочки: «…, …», «… и …», «… потом …», «… а затем …»
    std::vector<std::string> SplitSteps(const std::string& command) {
        std::wstring w = Text::ToWide(command);
        const std::wstring low = Low(command);
        std::vector<std::string> parts;
        size_t from = 0;
        const auto push = [&](size_t end) { if (std::string p = Trimmed(Text::ToUtf8(w.substr(from, end - from))); !p.empty()) parts.push_back(p); };
        for (size_t i = 0; i < w.size(); ++i) {
            size_t skip = 0;
            if (w[i] == L',' || w[i] == L';') skip = 1;
            else for (const wchar_t* sep : { L" а потом ", L" а затем ", L" потом ", L" затем ", L" и " })
                if (low.compare(i, std::wcslen(sep), sep) == 0) { skip = std::wcslen(sep); break; }
            if (!skip) continue;
            push(i);
            from = i + skip;
            i = from - 1;
        }
        push(w.size());
        return parts;
    }
}

std::optional<std::string> Skills::Handle(const std::string& command) {
    // сообщение в мессенджер — всей фразой (в ней «и» связывает шаги одного действия)
    if (auto msg = MessageCommand(command)) return msg;
    const auto steps = SplitSteps(command);
    if (steps.size() <= 1) {
        if (auto simple = SimpleSkill(command)) return simple;
        return OpenCommand(command);
    }
    std::string replies;
    bool handled = false;
    for (const std::string& step : steps) {
        std::optional<std::string> r = SimpleSkill(step);
        if (!r) r = OpenCommand(step);
        if (!r) continue;
        handled = true;
        if (!r->empty()) replies += (replies.empty() ? "" : ". ") + *r;
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    if (!handled) return std::nullopt;
    return replies;
}
bool Skills::IsDictating() { return false; }
void Skills::HandleDictation(const std::string&) {}
std::vector<Skills::Countdown> Skills::Countdowns() { return {}; }
void Skills::CancelCountdown(uint64_t) {}
void Skills::PauseCountdown(uint64_t, bool) {}
void Skills::ExtendCountdown(uint64_t, uint64_t) {}


// ------------------------------------------------------------ Browser, Input: TODO — KWin и портал RemoteDesktop
bool Browser::StopScroll() { return false; }
bool Browser::IsScrolling() { return false; }
void Browser::ChangeScrollSpeed(float) {}
bool Browser::SwitchToTab(const std::string&, std::string&) { return false; }
void Input::TypeText(const std::string&) { Log::Write("ввод текста: в Linux пока нет"); }
void Input::Tap(WORD key, int times) { // нажимать клавиши в Wayland нельзя — медиа и звук делаем напрямую
    switch (key) {
    case VK_MEDIA_PLAY_PAUSE: MediaNow::Control(MediaNow::Action::PlayPause); break;
    case VK_MEDIA_NEXT_TRACK: MediaNow::Control(MediaNow::Action::Next); break;
    case VK_MEDIA_PREV_TRACK: MediaNow::Control(MediaNow::Action::Previous); break;
    case VK_VOLUME_MUTE: Pc::SetMute(!Pc::IsMuted()); break;
    case VK_VOLUME_UP: case VK_VOLUME_DOWN:
        Pc::SetVolume(Pc::Volume().value_or(50) + (key == VK_VOLUME_UP ? 2 : -2) * std::max(1, times));
        break;
    default: break;
    }
}
bool Input::ParseChord(const std::string&, std::vector<WORD>&) { return false; }

// ------------------------------------------------------------ AudioDevices: TODO — PipeWire (смена выхода, заряд наушников)
void AudioDevices::Start() {}
void AudioDevices::Stop() {}
bool AudioDevices::Poll(Event&) { return false; }
AudioDevices::Output AudioDevices::Current() { return {}; }

// ------------------------------------------------------------ ProcessGovernor: TODO — /proc (ProcessMonitor уже в platform/linux/ProcessMonitor.cpp). Fps: в Linux не считаем (нужен слой Vulkan, как MangoHud)
void ProcessGovernor::Start() {}
Fps::Reading Fps::Peek() { return {}; }
void Fps::Start() {}
Fps::Reading Fps::Sample() { return {}; }
void Fps::Stop() {}
bool Fps::AllowExact() { return false; }

// ------------------------------------------------------------ PowerMode: TODO — logind и KDE (D-Bus)
void PowerMode::Standby() {}
void PowerMode::Wake() {}
bool PowerMode::IsStandby() { return false; }
void PowerMode::Shutdown(int) { Log::Write("выключение: в Linux пока нет"); }
void PowerMode::Restart(int) { Log::Write("перезагрузка: в Linux пока нет"); }
void PowerMode::CancelShutdown() {}
void PowerMode::Lock() { Run("loginctl lock-session"); }
void PowerMode::SetLocked(bool) {}

// ------------------------------------------------------------ EcoMode: в Linux не переносим (см. docs/linux-port.md)
bool EcoMode::Active() { return false; }
std::string EcoMode::Enable() { return kNotYet; }
std::string EcoMode::Disable() { return kNotYet; }
std::string EcoMode::Toggle() { return kNotYet; }
void EcoMode::RecoverAfterCrash() {}
void EcoMode::Shutdown() {}

// ------------------------------------------------------------ телефон, пульт, вход в Telegram, Discord: TODO
RemoteDesktop::Result RemoteDesktop::Start(const std::string&, long long, std::function<void(const std::string&)>) {
    Result r;
    r.error = "Пульт с телефона в Linux пока не работает";
    return r;
}
void RemoteDesktop::Stop() {}
void RemoteDesktop::KeepForPhone() {}
Pult::Reply Pult::Handle(const std::string&, const std::string&, const std::string&) { Reply r; r.status = 404; r.body = "{}"; return r; }
bool TelegramLogin::Begin() { return false; }
void TelegramLogin::Cancel() {}
TelegramLogin::State TelegramLogin::Current() { return {}; }
std::string TelegramLogin::Account() { return {}; }
void TelegramLogin::SignOut() {}

// ------------------------------------------------------------ вид в файле, обновления, сброс, тексты песен
void LookFile::SaveWithDialog() {}
void LookFile::OpenWithDialog() {}
std::string LookFile::Status() { return {}; }
std::string Updater::Status() { return "в Linux программа обновляется пакетом"; }
void Updater::InstallNow() {}
void Uninstall::ResetSettings() { Log::Write("сброс настроек: в Linux пока нет"); }
// Полное удаление: автозапуск, значок в меню, сама программа и все её данные. Папку стираем целиком только если она своя
// (поставлена установщиком в …/zaviria/app или называется ZAVIRIA), иначе — только свои файлы рядом с программой
void Uninstall::RemoveEverything() {
    namespace fs = std::filesystem;
    std::error_code ec;
    Autostart::Set(false);
    const char* home = std::getenv("HOME");
    const char* xdgData = std::getenv("XDG_DATA_HOME");
    const fs::path data = xdgData && *xdgData ? fs::path(xdgData) : fs::path(home ? home : "") / ".local/share";
    fs::remove(data / "applications/zaviria.desktop", ec);
    fs::remove(data / "icons/hicolor/256x256/apps/zaviria.png", ec);
    fs::remove(data / "kwin/scripts/zaviria-focus", ec);
    const fs::path exeDir = fs::path(Os::ExecutablePath()).parent_path();
    fs::path root = exeDir;
    if (root.filename() == "bin" && root.parent_path().filename() == "usr") root = root.parent_path().parent_path(); // установка из .run
    const std::string name = root.filename().string(), parent = root.parent_path().filename().string();
    const bool own = !root.empty() && home && root != fs::path(home) && root.has_parent_path() && root.parent_path() != root.root_path()
                     && ((name == "app" && parent == "zaviria") || name == "ZAVIRIA" || name == "zaviria");
    Log::Write("полное удаление программы");
    if (own) {
        fs::remove_all(name == "app" ? root.parent_path() : root, ec);
    } else {
        for (const char* item : { "ZAVIRIA", "zaviria.ini", "data", "logs", "runtime", "models", "devprobe.txt" }) fs::remove_all(exeDir / item, ec);
    }
    Desktop::Run({ "kbuildsycoca6" });
    std::_Exit(0);
}
