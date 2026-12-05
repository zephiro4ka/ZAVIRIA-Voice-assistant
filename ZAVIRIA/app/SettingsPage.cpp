#include "Glyphs.h"
#include "Logo.h"
#include "ResLines.h"
#include "SettingsPage.h"

#include <map>
#include "Lang.h"
#include "PieMenu.h"
#include "PieEditor.h"
#include "ScreenTranslate.h"
#include "Graphics.h"
#include "Launcher.h"
#include "Knowledge.h"
#include "Security.h"
#include "Updater.h"
#include "RemoteDesktop.h"
#include "Autostart.h"
#include "EcoMode.h"
#include "ProcessGovernor.h"
#include "HomeLayout.h"
#include "Uninstall.h"
#include "QrCode.h"
#include "Brain.h"
#include "DiscordRpc.h"
#include "Telegram.h"
#include "TelegramLogin.h"
#include "Wallpaper.h"
#include "LookFile.h"
#include "LocalAi.h"
#include "CozyArt.h"
#include "Http.h"
#include "Json.h"
#include "Platform.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <filesystem>
#include "Ears.h"
#include "ModelStore.h"
#include "NeuralVoice.h"
#include "Overlay.h"
#include "Rates.h"
#include "Tour.h"
#include "Visuals.h"
#include "Notch.h"
#include "IslandSettings.h"
#include "Settings.h"
#include "TextUtils.h"
#include "Fps.h"
#include "ResGroups.h"
#include "SystemMonitor.h"
#include "Theme.h"
#include "Voice.h"
#include "Weather.h"
#include "Widgets.h"
#include "../ImGui/imgui_internal.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <fstream>
#include <unordered_map>
#include <unordered_set>

using Theme::Px;
using Widgets::Icon;

namespace {
    // ---------------------------------------------------------------- разделы
    enum Section { General, PhoneSync, SecurityLink, AiVoice, OverlayPage, WidgetsSection, Appearance, About, kSections,
                   VoiceSection = 200, Hearing, AiSection, SearchSection, Overlay, Privacy, SystemSection, Updates }; // имена после kSections — только для инструкций

    struct SectionInfo { Icon icon; const char* name; const char* about; };
    const SectionInfo kInfo[kSections] = {
        { Icon::Sliders, "Общее", "Обучение, имена, обновления и запуск" },
        { Icon::Phone, "Синхронизация", "Связь с телефоном — скоро" },
        { Icon::Shield, "Безопасность и связь", "Телефон, Telegram и Discord" },
        { Icon::Spark, "ИИ и голос", "Нейросеть, её характер, распознавание и озвучка" },
        { Icon::Window, "Оверлей и островок", "Что видно поверх других окон" },
        { Icon::Grid, "Виджеты", "Что показывать на главном экране" },
        { Icon::Palette, "Внешний вид", "Фон, тема и эффекты окна" },
        { Icon::Info, "О приложении", "Версия ZAVIRIA, сброс и удаление" },
    };

    // плашка «В разработке»: раздел виден, но пока ничего не делает
    float SoonBadge(ImDrawList* dl, ImVec2 pos, ImFont* font, bool draw = true) {
        const char* text = Lang::Tr("В разработке");
        const float size = font->LegacySize * 0.82f;
        const ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
        const ImVec2 pad(Px(8), Px(3));
        const ImVec2 b(pos.x + ts.x + pad.x * 2, pos.y + ts.y + pad.y * 2);
        if (draw) {
            const Theme::Color accent = Theme::Accent();
            dl->AddRectFilled(pos, b, accent.WithAlpha(0.22f), (b.y - pos.y) * 0.5f);
            dl->AddRect(pos, b, accent.WithAlpha(0.55f), (b.y - pos.y) * 0.5f, 0, Px(1));
            dl->AddText(font, size, ImVec2(pos.x + pad.x, pos.y + pad.y), Theme::kInk, text);
        }
        return b.x - pos.x;
    }

    bool g_open = false;
    bool g_justOpened = false;
    float g_anim = 0.0f;
    Theme::PageSlide g_slide;   // въезд/уезд страницы
    int g_section = General;
    int g_page = -1; // -1 — главная настроек (быстрые плитки и список разделов), иначе открыт один раздел
    int g_lastShown = -1;
    float g_sectionTop[16] = {};  // где на общей странице начинается каждый раздел
    int g_scrollToSection = -1;
    double g_holdSectionUntil = 0; // пока едем к разделу, подсветка меню не прыгает
    char g_query[128] = "";
    int g_sectionDir = 1;         // разделы листаются вверх или вниз
    float g_contentAnim = 1.0f;   // появление карточек при смене раздела или поиска
    bool g_colorDirty = false;    // цвет меняли в палитре — сохраним в файл, когда палитра закроется

    char g_name[64] = "", g_spoken[64] = "", g_city[96] = "", g_toCollege[16] = "", g_backHome[16] = "";
    char g_prompt[1024] = "";
    char g_token[128] = "", g_owner[256] = "", g_discordApp[32] = ""; 

    std::mutex g_cityMutex;
    std::string g_cityStatus; // «ищу…», «нашла: …», «не нашла»
    bool g_citySearching = false;

    // копия строки в буфер ImGui (вместо strncpy_s — работает и на Linux)
    void Copy(char* buffer, size_t size, const std::string& text) { snprintf(buffer, size, "%s", text.c_str()); }
    template <size_t N> void Copy(char (&buffer)[N], const std::string& text) { Copy(buffer, N, text); }

    float ControlWidth(float width) { return std::min(width, Px(380)); }
    ImU32 Accent() { return Theme::Accent().WithAlpha(1.0f); }
    ImU32 PageColor(float alpha) { return Theme::Background(1).Mix(Theme::Background(0), 0.5f).WithAlpha(alpha); }

    // ---------------------------------------------------------------- маленькие помощники
    void ToggleSetting(const char* id, bool Settings::*field) {
        bool value = Config::Get().*field;
        if (Widgets::Toggle(id, ImGui::GetCursorScreenPos(), &value, Accent()))
            Config::Update([&](Settings& s) { s.*field = value; });
    }

    // Слайдер пишет в настройки на лету, а в файл — когда отпустили
    void SliderSetting(const char* id, int Settings::*field, int min, int max, float width, const char* format = "%d") {
        int value = Config::Get().*field;
        if (Widgets::Slider(id, &value, min, max, format, ControlWidth(width))) Config::Update([&](Settings& s) { s.*field = value; }, false);
        if (ImGui::IsItemDeactivatedAfterEdit()) Config::Save();
    }

    void TextSetting(const char* id, char* buffer, size_t size, float width, std::string Settings::*field, const char* fallback) {
        ImGui::SetNextItemWidth(ControlWidth(width));
        if (ImGui::InputText(id, buffer, size)) {
            const std::string value = Text::Trim(buffer);
            Config::Update([&](Settings& s) { s.*field = value.empty() ? fallback : value; });
        }
    }

    // «8:00», «08:00» → «08:00»; ерунда — пусто
    std::string NormalizeTime(const char* text) {
        const char* colon = std::strchr(text, ':');
        if (!colon || !std::isdigit(static_cast<unsigned char>(text[0])) || !std::isdigit(static_cast<unsigned char>(colon[1]))) return {};
        const int h = std::atoi(text), m = std::atoi(colon + 1);
        if (h < 0 || h > 23 || m < 0 || m > 59) return {};
        char out[8];
        snprintf(out, sizeof(out), "%02d:%02d", h, m);
        return out;
    }

    void TimeSetting(const char* id, char* buffer, size_t size, const char* key, const char* fallback) {
        ImGui::SetNextItemWidth(Px(90));
        ImGui::InputTextWithHint(id, fallback, buffer, size);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            const std::string time = NormalizeTime(buffer);
            if (time.empty()) Copy(buffer, size, Config::Value("weather", key, fallback)); // не время — вернуть как было
            else { Config::SetValue("weather", key, time); Copy(buffer, size, time); }
        }
    }

    // ---------------------------------------------------------------- элементы настроек
    char g_assistant[64] = "";
    void DrawAssistant(float w) {
        TextSetting("##assistant", g_assistant, sizeof(g_assistant), w, &Settings::assistant, "Ави");
    }
    void DrawName(float w) { TextSetting("##name", g_name, sizeof(g_name), w, &Settings::name, "друг"); }

    void DrawSpokenName(float w) { TextSetting("##spoken", g_spoken, sizeof(g_spoken), w, &Settings::spokenName, ""); }

    void DrawWakeWord(float) { ToggleSetting("##wakeWord", &Settings::wakeWord); }

    void DrawVoice(float w) {
        const auto voices = Voice::List();
        const std::wstring current = Config::Get().voice;
        const Voice::Info* chosen = Voice::Choose(voices, current);
        const std::string preview = current.empty()
            ? (chosen ? Text::ToUtf8(chosen->name) : std::string("нет голосов"))
            : Text::ToUtf8(current);
        const float listenWidth = ImGui::CalcTextSize("проверить голос").x + ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().ItemSpacing.x; // список и кнопка вместе не шире блока
        if (Widgets::BeginCombo("##voice", preview.c_str(), std::min(ControlWidth(w), w - listenWidth))) {
            auto select = [](const std::wstring& name) {
                Config::Update([&](Settings& s) { s.voice = name; });
                Voice::ReloadVoice();
            };
            for (const auto& v : voices) {
                const std::string label = Text::ToUtf8(v.name) + (v.female ? "  ♀" : "");
                if (Widgets::ComboItem(label.c_str(), v.name == current)) select(v.name);
            }
            Widgets::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("проверить голос")) {
            Brain::Interrupt();
            Voice::Speak("Привет, " + Config::Get().name + "! Вот так я звучу. Нравится?");
        }
    }

    void DrawNeuralPitch(float w) { SliderSetting("##neuralPitch", &Settings::neuralPitch, -6, 6, w); }
    void DrawPitch(float w) { SliderSetting("##pitch", &Settings::pitch, -10, 10, w); }
    void DrawRate(float w) { SliderSetting("##rate", &Settings::rate, -5, 6, w); }
    void DrawSilence(float w) { SliderSetting("##silence", &Settings::silenceMs, 300, 2000, w, "%d мс"); }
    void DrawBodySounds(float) { ToggleSetting("##bodySounds", &Settings::bodySounds); }

    void DrawPersonality(float w) {
        static const char* kNames[] = { "Строгая и холодная", "По умолчанию (50 на 50)", "Милая и верная", "Свой характер (промт)" };
        int current = static_cast<int>(Config::Get().personality);
                if (Widgets::Combo("##personality", &current, kNames, IM_ARRAYSIZE(kNames), ControlWidth(w)))
            Config::Update([&](Settings& s) { s.personality = static_cast<Personality>(current); });
        if (current != static_cast<int>(Personality::Custom)) return;

        if (ImGui::InputTextMultiline("##customPrompt", g_prompt, sizeof(g_prompt), ImVec2(w, Px(96)), ImGuiInputTextFlags_WordWrap))
            Config::Update([&](Settings& s) { s.customPrompt = g_prompt; }, false);
        if (ImGui::IsItemDeactivatedAfterEdit()) Config::Save();
        if (!g_prompt[0]) ImGui::TextDisabled("например: «отвечай как пират» или «будь дерзкой и шути»");
    }

    void StatusLine(const std::string& status, bool good);
    void IniText(const char* id, char* buffer, size_t size, const char* section, const char* key, const char* hint, float w, void (*reload)(),
                 ImGuiInputTextFlags flags);

    // Итог проверки: фраза переводится целиком, а подробности после «: » (ответ сервиса) — как есть
    void TrStatus(const std::string& status, bool good) {
        const size_t colon = status.find(": ");
        StatusLine(colon == std::string::npos ? std::string(Lang::Tr(status.c_str()))
                                              : std::string(Lang::Tr(status.substr(0, colon).c_str())) + status.substr(colon), good);
    }

    void DrawModel(float w) {
        const auto models = Ai::Models();
        const std::string current = Config::Get().model;
        auto fileName = [](const std::string& path) { return path.substr(path.find_last_of("\\/") + 1); };
        const std::string preview = models.empty() ? std::string("модели .gguf не найдены")
                                  : current.empty() ? "авто — " + Ai::ActiveModel() : fileName(current);
        if (Widgets::BeginCombo("##model", preview.c_str(), ControlWidth(w))) {
            auto select = [](const std::string& model) {
                Config::Update([&](Settings& s) { s.model = model; });
                Ai::Restart(); // перезапуск нейросети с новой моделью
            };
            if (Widgets::ComboItem("авто", current.empty())) select("");
            for (const auto& m : models)
                if (Widgets::ComboItem(fileName(m).c_str(), m == current)) select(m);
            Widgets::EndCombo();
        }
        if (Ai::CloudOn()) ImGui::TextDisabled("сейчас отвечает облачный ИИ — эта модель подождёт");

        // своя модель: копируем .gguf (и «глаза» mmproj рядом) в папку models
        float progress = 0.0f;
        if (Ai::Importing(progress)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float barW = ControlWidth(w);
            const ImVec2 cursor = ImGui::GetCursorScreenPos();
            const ImVec2 a(cursor.x, cursor.y + Px(8));
            dl->AddRectFilled(a, ImVec2(a.x + barW, a.y + Px(6)), Theme::Overlay(24), Px(3));
            dl->AddRectFilled(a, ImVec2(a.x + barW * std::clamp(progress, 0.0f, 1.0f), a.y + Px(6)), Theme::Accent().WithAlpha(1.0f), Px(3));
            ImGui::Dummy(ImVec2(barW, Px(18)));
            ImGui::TextDisabled("%s %d%%", Lang::Tr("копирую модель…"), static_cast<int>(progress * 100.0f + 0.5f));
            return;
        }
        if (ImGui::Button("Добавить свою модель…")) Ai::ImportModel();
        bool good = false;
        if (const std::string status = Ai::ImportStatus(good); !status.empty()) TrStatus(status, good);
    }

    // ---------------------------------------------------------------- облачный ИИ
    struct CloudPreset { const char* name; const char* url; const char* model; };
    constexpr CloudPreset kCloudPresets[] = {
        { "OpenAI", "https://api.openai.com/v1", "gpt-4o-mini" },
        { "OpenRouter", "https://openrouter.ai/api/v1", "openai/gpt-4o-mini" },
        { "DeepSeek", "https://api.deepseek.com/v1", "deepseek-chat" },
    };
    constexpr int kCloudCustom = IM_ARRAYSIZE(kCloudPresets); // «свой адрес»
    char g_cloudUrl[256] = "", g_cloudKey[256] = "", g_cloudModel[128] = "";
    bool g_cloudCustom = false;

    bool CloudToggle() { return Config::Value("ai", "cloud", "0") == "1"; }
    void CloudReload() { if (CloudToggle()) Ai::CloudChanged(); } // адрес или ключ поменяли при включённом облаке

    void DrawCloudOn(float) {
        bool on = CloudToggle();
        if (Widgets::Toggle("##cloudOn", ImGui::GetCursorScreenPos(), &on, Accent())) {
            Config::SetValue("ai", "cloud", on ? "1" : "0");
            Ai::CloudChanged();
        }
    }

    int CloudPresetIndex() {
        const std::string url = Text::Trim(g_cloudUrl);
        for (int i = 0; i < kCloudCustom; ++i)
            if (url == kCloudPresets[i].url) return i;
        return kCloudCustom;
    }

    void DrawCloudUrl(float w) {
        static const char* kNames[] = { kCloudPresets[0].name, kCloudPresets[1].name, kCloudPresets[2].name, "Свой адрес" };
        int current = g_cloudCustom ? kCloudCustom : CloudPresetIndex();
        if (!g_cloudCustom && Text::Trim(g_cloudUrl).empty()) current = -1; // ещё ничего не выбрали
        const char* preview = current < 0 ? "выбери сервис" : kNames[current];
        if (Widgets::BeginCombo("##cloudUrl", preview, ControlWidth(w))) {
            for (int i = 0; i <= kCloudCustom; ++i) {
                if (!Widgets::ComboItem(kNames[i], i == current)) continue;
                if (i == kCloudCustom) { g_cloudCustom = true; break; }
                g_cloudCustom = false;
                const std::string model = Text::Trim(g_cloudModel);
                bool presetModel = model.empty();
                for (const CloudPreset& p : kCloudPresets) presetModel |= model == p.model;
                Copy(g_cloudUrl, kCloudPresets[i].url);
                Config::SetValue("ai", "cloud_url", kCloudPresets[i].url);
                if (presetModel) { // модель от другого сервиса здесь не подойдёт — подставляем обычную для этого
                    Copy(g_cloudModel, kCloudPresets[i].model);
                    Config::SetValue("ai", "cloud_model", kCloudPresets[i].model);
                }
                CloudReload();
            }
            Widgets::EndCombo();
        }
        if (current == kCloudCustom)
            IniText("##cloudUrlText", g_cloudUrl, sizeof(g_cloudUrl), "ai", "cloud_url", "https://…/v1", w, CloudReload, 0);
    }

    void DrawCloudKey(float w) {
        IniText("##cloudKey", g_cloudKey, sizeof(g_cloudKey), "ai", "cloud_key", "sk-…", w, CloudReload, ImGuiInputTextFlags_Password);
    }

    void DrawCloudModel(float w) {
        const int preset = CloudPresetIndex();
        IniText("##cloudModel", g_cloudModel, sizeof(g_cloudModel), "ai", "cloud_model", preset < kCloudCustom ? kCloudPresets[preset].model : "название модели", w,
                [] {}, 0);
    }

    void DrawCloudCheck(float) {
        if (ImGui::Button("Проверить")) Ai::TestCloud();
        bool good = false;
        const std::string status = Ai::CloudStatus(good);
        if (!status.empty()) TrStatus(status, good);
        else if (CloudToggle() && !Ai::CloudOn()) { TrStatus("пока отвечает своя модель — нужны адрес и ключ", false); }
    }

    void DrawAiIdle(float w) {
        static const char* kNames[] = { "никогда", "через 5 минут", "через 10 минут", "через 30 минут" };
        static const int kMinutes[] = { 0, 5, 10, 30 };
        const int now = std::atoi(Config::Value("ai", "idle_minutes", "10").c_str());
        int current = 2;
        for (int i = 0; i < 4; ++i) if (kMinutes[i] == now) current = i;
                if (Widgets::Combo("##aiIdle", &current, kNames, 4, ControlWidth(w))) Config::SetValue("ai", "idle_minutes", std::to_string(kMinutes[current]));
    }

    void DrawSearchEngine(float w) {
        static const char* kNames[] = { "Google", "Яндекс", "DuckDuckGo", "Bing" };
        int current = static_cast<int>(Config::Get().search);
                if (Widgets::Combo("##search", &current, kNames, IM_ARRAYSIZE(kNames), ControlWidth(w)))
            Config::Update([&](Settings& s) { s.search = static_cast<SearchEngine>(current); });
    }

    void DrawQuickPhrases(float) { ToggleSetting("##quickPhrases", &Settings::quickPhrases); }
    void DrawWeatherWidget(float) { ToggleSetting("##weatherWidget", &Settings::weatherWidget); }

    void FindCityAsync(const std::string& name) {
        {
            std::lock_guard lock(g_cityMutex);
            if (g_citySearching) return;
            g_citySearching = true;
            g_cityStatus = "ищу…";
        }
        std::thread([name] {
            const auto city = Weather::FindCity(name);
            if (city) Weather::SetCity(*city);
            std::lock_guard lock(g_cityMutex);
            g_citySearching = false;
            g_cityStatus = city ? "нашла: " + city->name + (city->country.empty() ? "" : ", " + city->country) : "не нашла такой город";
        }).detach();
    }

    void DrawCity(float w) {
        ImGui::SetNextItemWidth(ControlWidth(w) - Px(90));
        const bool enter = ImGui::InputTextWithHint("##city", "например, Ташкент", g_city, sizeof(g_city), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("найти") || enter) && !Text::Trim(g_city).empty()) FindCityAsync(g_city);
        std::lock_guard lock(g_cityMutex);
        if (!g_cityStatus.empty()) ImGui::TextDisabled("%s", g_cityStatus.c_str());
    }

    // ---------------------------------------------------------------- внешний вид
    ImVec4 ToVec(int rgb) {
        const Theme::Color c = Theme::FromRgb(rgb);
        return ImVec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, 1.0f);
    }
    int FromVec(const ImVec4& v) { return Theme::ToRgb({ v.x * 255.0f, v.y * 255.0f, v.z * 255.0f }); }

    int Segments(ImDrawList* dl, ImVec2 rightTop, float h, const char* const* names, int count, int current, const char* id, bool alignRight);
    float SegmentsWidth(const char* const* names, int count);
    // Выбор одного из нескольких внутри строки настройки — тем же сегментом, что «Фон» и «Где на экране»
    // (раньше такие выборы были отдельными «таблетками» и переносились на вторую строку). Возвращает выбранный или −1.
    int SegInline(const char* id, const char* const* names, int count, int current) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = Px(34);
        const int picked = Segments(ImGui::GetWindowDrawList(), p, h, names, count, current, id, false);
        ImGui::SetCursorScreenPos(p);
        ImGui::Dummy(ImVec2(SegmentsWidth(names, count), h));
        return picked;
    }

    // Палитра во всплывающем окне; true — цвет поменяли
    bool ColorPopup(const char* id, int& rgb) {
        bool changed = false;
        if (Widgets::BeginPopupAnimated(id)) {
            // Держим точное значение между кадрами: из округлённого цвета колесо на тёмных оттенках теряет положение
            static std::unordered_map<std::string, ImVec4> s_exact;
            ImVec4& v = s_exact[id];
            if (s_exact.size() > 0 && (v.w != 1.0f || FromVec(v) != rgb)) v = ToVec(rgb);
            ImGui::SetNextItemWidth(Px(220));
            if (ImGui::ColorPicker3("##picker", &v.x, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel)) {
                rgb = FromVec(v);
                changed = true;
            }
            Widgets::EndPopupAnimated();
        }
        return changed;
    }

    void DrawLookPresets(float w) {
        const float right = ImGui::GetCursorScreenPos().x + w; // переносим по ширине колонки, а не окна — иначе вылезает за островок
        // только три варианта: тёмная, светлая и как в Windows — все в нейтральных цветах Windows 11
        static const char* kNames[] = { "Тёмная тема", "Светлая тема", "Системная тема" };
        const bool windowsLook = Theme::Atmosphere() == Theme::kAtmosphereAurora;
        (void)right;
        if (const int i = SegInline("##presets", kNames, 3, windowsLook ? Theme::Mode() : -1); i >= 0) { Theme::SetAtmosphere(Theme::kAtmosphereAurora); Theme::SetMode(i); Theme::ReloadOptions(); }
    }
    void DrawLookFile(float w) {
        if (Widgets::Action("сохранить в файл", Widgets::Icon::Download, Widgets::ActionStyle::Primary)) LookFile::SaveWithDialog();
        if (Widgets::Action("открыть файл", Widgets::Icon::Book, Widgets::ActionStyle::Normal, true)) LookFile::OpenWithDialog();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w); // перенос по ширине колонки — не вылезает за островок
        ImGui::TextDisabled("%s", "или просто перетащи файл .zavirialook на окно Ани");
        if (const std::string status = LookFile::Status(); !status.empty()) ImGui::TextDisabled("%s", status.c_str());
        ImGui::PopTextWrapPos();
    }
    void DrawStyle(float) {
        static const char* kNames[] = { "обычные", "пилюли", "чёткие", "контур" };
        if (const int i = SegInline("##btnStyle", kNames, 4, Theme::Style()); i >= 0) Theme::SetStyle(i);
    }
    void DrawMode(float) {
        static const char* kNames[] = { "тёмная", "светлая", "как в Windows" };
        if (const int i = SegInline("##themeMode", kNames, 3, Theme::Mode()); i >= 0) Theme::SetMode(i);
    }
    // Атмосфера: плитки с настоящей палитрой (в текущем светлом или тёмном варианте); «Свои цвета» — прежние темы
    void DrawLookTiles(float w);
    // Темы — две (его выбор): «Основная тема» и «Свои цвета»; у плитки — мини-копия главного экрана в цветах темы.
    // Возвращает высоту ряда. Прежние атмосферы (Системная, Airy, Уют, Midnight) остались в коде, но не выбираются.
    float ThemeChoice(ImVec2 start, float tileW) {
        const int current = Theme::Atmosphere();
        const bool light = Theme::Light();
        const ImVec2 tile(tileW, std::round(tileW * 0.62f));
        const float gap = Px(14);
        static const int kOrder[] = { 0, Theme::kAtmosphereAurora, 2 }; // системная (по умолчанию), минимализм, домашний уют
        for (int place = 0; place < 3; ++place) {
            const int i = kOrder[place];
            const Theme::Atmo p = Theme::AtmospherePalette(i, light);
            const bool own = i == Theme::kAtmosphereCustom;
            ImU32 top, bottom, panel, accent;
            if (own) { // свои цвета — из настроек вида (пока выбрана основная тема, Background() её, поэтому берём пресет «Своих цветов»)
                const Settings s = Config::Get();
                const auto look = Theme::LookPreset(static_cast<int>(s.look), s.lookColor);
                top = look.top.WithAlpha(1.0f); bottom = look.bottom.WithAlpha(1.0f); panel = look.surface.WithAlpha(1.0f);
                accent = Theme::Accent().WithAlpha(1.0f);
            } else {
                top = p.top.WithAlpha(1.0f); bottom = p.bottom.WithAlpha(1.0f); panel = p.surface.WithAlpha(1.0f); accent = p.accent.WithAlpha(1.0f);
            }
            const ImU32 ink = own ? IM_COL32(244, 239, 250, 255) : p.ink.WithAlpha(1.0f);
            ImGui::PushID(i);
            if (Widgets::ThemePreview("##atmo", ImVec2(start.x + place * (tile.x + gap), start.y + Px(4)), tile, top, bottom, panel, accent, ink, Theme::AtmosphereName(i), current == i))
                Theme::SetAtmosphere(i);
            ImGui::PopID();
        }
        return Px(4) + tile.y + Px(Theme::kControlText) + Px(16);
    }
    void DrawLook(float w) {
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float h = ThemeChoice(start, std::min(Px(132), (w - Px(28)) / 3.0f));
        ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + h));
        ImGui::Dummy(ImVec2(std::min(w, Px(278)), 0));
        if (Theme::Atmosphere() == Theme::kAtmosphereCustom) DrawLookTiles(w);
    }
    void DrawLookTiles(float w) {
        static const char* kNames[] = { "Ночь", "Графит", "Уголь", "Полночь", "Своя" };
        const Settings s = Config::Get();
        const ImVec2 tile(Px(92), Px(58));
        const float gap = Px(14), rowHeight = tile.y + Theme::semibold->LegacySize + Px(20);
        const int perRow = std::max(1, static_cast<int>((w + gap) / (tile.x + gap)));
        const ImVec2 start = ImGui::GetCursorScreenPos();
        for (int i = 0; i < IM_ARRAYSIZE(kNames); ++i) {
            const auto look = Theme::LookPreset(i, s.lookColor);
            const ImVec2 pos(start.x + (i % perRow) * (tile.x + gap), start.y + Px(4) + (i / perRow) * rowHeight);
            ImGui::PushID(i);
            if (Widgets::ThemeTile("##look", pos, tile, look.top.WithAlpha(1.0f), look.bottom.WithAlpha(1.0f), look.surface.WithAlpha(1.0f),
                    kNames[i], static_cast<int>(s.look) == i)) {
                Config::Update([&](Settings& x) { x.look = static_cast<Look>(i); });
                if (i == 4) ImGui::OpenPopup("##lookColor");
            }
            int rgb = s.lookColor;
            if (i == 4 && ColorPopup("##lookColor", rgb)) {
                Config::Update([&](Settings& x) { x.lookColor = rgb; }, false);
                g_colorDirty = true;
            }
            ImGui::PopID();
        }
        const int rows = (IM_ARRAYSIZE(kNames) + perRow - 1) / perRow;
        ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + rows * rowHeight));
        ImGui::Dummy(ImVec2(w, 0));
    }

    void DrawAccent(float w) {
        const Settings s = Config::Get();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float r = Px(12), step = Px(38);
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float cy = start.y + r + Px(6);
        for (int i = 0; i < Theme::kAccentPresets; ++i) {
            ImGui::PushID(i);
            if (Widgets::Swatch("##accent", ImVec2(start.x + r + Px(4) + i * step, cy), r, Theme::AccentPreset(i).WithAlpha(1.0f), s.accent == i))
                Config::Update([&](Settings& x) { x.accent = i; });
            ImGui::PopID();
        }
        // свой цвет: кружок с радужной каймой и палитрой
        const ImVec2 own(start.x + r + Px(4) + Theme::kAccentPresets * step + Px(12), cy);
        for (int k = 0; k < 24; ++k) {
            float red, green, blue;
            ImGui::ColorConvertHSVtoRGB(k / 24.0f, 0.55f, 1.0f, red, green, blue);
            const float a0 = k * 6.2831853f / 24.0f, a1 = (k + 1) * 6.2831853f / 24.0f;
            dl->PathArcTo(own, r + Px(1.5f), a0, a1 + 0.02f, 3);
            dl->PathStroke(ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f)), 0, Px(3));
        }
        if (Widgets::Swatch("##accentOwn", own, r - Px(3), Theme::FromRgb(s.accentColor).WithAlpha(1.0f), s.accent == Theme::kAccentPresets)) {
            Config::Update([&](Settings& x) { x.accent = Theme::kAccentPresets; });
            ImGui::OpenPopup("##accentColor");
        }
        Widgets::Text(dl, Theme::semibold, ImVec2(own.x + r + Px(10), cy - Theme::semibold->LegacySize * 0.55f), Theme::kInkSoft, "свой цвет");
        int rgb = s.accentColor;
        if (ColorPopup("##accentColor", rgb)) {
            Config::Update([&](Settings& x) { x.accentColor = rgb; x.accent = Theme::kAccentPresets; }, false);
            g_colorDirty = true;
        }
        ImGui::SetCursorScreenPos(ImVec2(start.x, cy + r + Px(10)));
        ImGui::Dummy(ImVec2(w, 0));
    }

    void DrawWallpaper(float w) {
        const std::string path = Config::Get().wallpaper;
        if (ImGui::Button(path.empty() ? "выбрать картинку…" : "другая картинка…")) Wallpaper::PickAsync();
        if (!path.empty()) {
            ImGui::SameLine();
            if (ImGui::Button("убрать")) {
                Config::Update([](Settings& x) { x.wallpaper.clear(); });
                if (Config::Get().autoColors) Wallpaper::ApplyAutoColors(false);
            }
            const std::string name = path.substr(path.find_last_of("\\/") + 1);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
            ImGui::TextDisabled("%s", name.c_str());
            ImGui::PopTextWrapPos();
        }
    }
    void DrawWallpaperDim(float w) { SliderSetting("##wallpaperDim", &Settings::wallpaperDim, 0, 100, w, "%d%%"); }
    void DrawAutoColors(float) {
        bool on = Config::Get().autoColors;
        if (Widgets::Toggle("##autoColors", ImGui::GetCursorScreenPos(), &on, Accent())) Wallpaper::ApplyAutoColors(on && Wallpaper::Loaded());
    }

    void DrawBackdrop(float w) {
        static const char* kNames[] = { "Сакура", "Звезда", "Нити", "Вуаль", "Свечение", "Каракули", "Дыхание", "Шёлк", "Голос" };
        static const int kValues[] = { 25, 26, 27, 28, 24, 23, 20, 21, 22 };
        bool on = Config::Value("look", "backdrop_on", "1") == "1"; // галочка: выключено — только цвет темы
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (Widgets::Toggle("##backdropOn", ImVec2(at.x, at.y + Px(8)), &on, Accent())) Config::SetValue("look", "backdrop_on", on ? "1" : "0");
        if (!on) return;
        ImGui::SetCursorScreenPos(ImVec2(at.x + Px(46), at.y)); // список — в той же строке, справа от переключателя
        int current = 0;
        for (int i = 0; i < IM_ARRAYSIZE(kValues); ++i) if (kValues[i] == static_cast<int>(Config::Get().backdrop)) current = i;
        if (Widgets::Combo("##backdrop", &current, kNames, IM_ARRAYSIZE(kNames), std::max(Px(120), ControlWidth(w) - Px(54))))
            Config::Update([&](Settings& x) { x.backdrop = static_cast<Backdrop>(kValues[current]); });
    }

    void DrawBackdropSpeed(float w) { // середина ползунка — обычная скорость
        const int speed = Config::Get().backdropSpeed;
        int position = speed <= 100 ? (speed - 20) * 50 / 80 : 50 + (speed - 100) * 50 / 200;
        if (Widgets::Slider("##backdropSpeed", &position, 0, 100, "%d%%", ControlWidth(w))) {
            const int value = position <= 50 ? 20 + position * 80 / 50 : 100 + (position - 50) * 200 / 50;
            Config::Update([&](Settings& s) { s.backdropSpeed = value; }, false);
        }
    }
    void DrawIdleBackdrop(float w) { // через N секунд без мыши и клавиш всё, кроме фона, плавно исчезает
        bool on = Config::Value("look", "idle_backdrop", "1") == "1";
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (Widgets::Toggle("##idleBackdrop", ImVec2(at.x, at.y + Px(5)), &on, Accent())) Config::SetValue("look", "idle_backdrop", on ? "1" : "0");
        if (!on) return;
        ImGui::SetCursorScreenPos(ImVec2(at.x + Px(46), at.y)); // ползунок секунд — в той же строке
        static int s_sec = -1;
        if (s_sec < 0) s_sec = std::clamp(std::atoi(Config::Value("look", "idle_sec", "10").c_str()), 3, 120);
        if (Widgets::Slider("##idleSec", &s_sec, 3, 120, Lang::Tr("через %d с"), std::max(Px(120), ControlWidth(w) - Px(54))))
            Config::SetValue("look", "idle_sec", std::to_string(s_sec));
    }
    void DrawAnimateInactive(float) { ToggleSetting("##animateInactive", &Settings::animateInactive); }

    // Свой цвет поверх автоматического: образец цвета (нажми — палитра) и «сбросить»
    void ColorOverride(const char* id, int Settings::*field, const Theme::Color& fallback, const char* autoLabel) {
        const int value = Config::Get().*field;
        const ImVec2 pos = ImGui::GetCursorScreenPos(), size(Px(48), Px(28));
        ImGui::PushID(id);
        if (ImGui::InvisibleButton("##swatch", size)) ImGui::OpenPopup("##color");
        const bool hovered = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), (value >= 0 ? Theme::FromRgb(value) : fallback).WithAlpha(1.0f), Px(8));
        dl->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), Theme::Overlay(hovered ? 90 : 40), Px(8));
        ImGui::SameLine();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (size.y - ImGui::GetFrameHeight()) * 0.5f);
        if (value >= 0) {
            if (ImGui::Button("сбросить")) Config::Update([&](Settings& x) { x.*field = -1; });
        } else {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (ImGui::GetFrameHeight() - ImGui::GetTextLineHeight()) * 0.5f);
            ImGui::TextDisabled("%s", autoLabel);
        }
        int rgb = value >= 0 ? value : Theme::ToRgb(fallback);
        if (ColorPopup("##color", rgb)) {
            Config::Update([&](Settings& x) { x.*field = rgb; }, false);
            g_colorDirty = true;
        }
        ImGui::PopID();
    }

    void DrawBackgroundColor(float) {
        const Settings s = Config::Get();
        ColorOverride("bg", &Settings::backgroundColor, Theme::LookPreset(static_cast<int>(s.look), s.lookColor).top, "по теме");
    }
    void DrawAnimationColor(float) { ColorOverride("anim", &Settings::animationColor, Theme::Palette(0), "по моему настроению"); }
    void DrawGlass(float) { ToggleSetting("##glass", &Settings::glass); }
    void DrawPlates(float) { ToggleSetting("##plates", &Settings::buttonPlates); }
    void DrawTray(float) { ToggleSetting("##tray", &Settings::tray); }
    void DrawStartHidden(float);

    // ---------------------------------------------------------------- автозапуск, эффект окна
    void DrawMemCap(float w) {
        bool on = Config::Value("memory", "cap", "0") == "1";
        if (Widgets::Toggle("##memCap", ImGui::GetCursorScreenPos(), &on, Accent())) Config::SetValue("memory", "cap", on ? "1" : "0");
        ImGui::SameLine(0, Px(14));
        static int s_cap = -1;
        if (s_cap < 0) s_cap = std::clamp(std::atoi(Config::Value("memory", "cap_percent", "50").c_str()), 20, 95);
        if (Widgets::Slider("##memCapPct", &s_cap, 20, 95, Lang::Tr("не больше %d%%"), std::max(Px(160), w - Px(70)))) Config::SetValue("memory", "cap_percent", std::to_string(s_cap));
    }
    // ---------------------------------------------------------------- управление процессами: простое / глубокое
    void DrawProcessMode(float w) {
        const ProcessGovernor::Status st = ProcessGovernor::Get();
        static const char* kModes[] = { "простое", "глубокое" };
        if (const int i = SegInline("##procMode", kModes, 2, st.deep ? 1 : 0); i >= 0 && (i == 1) != st.deep && !st.busy) ProcessGovernor::SetDeep(i == 1);
        if (st.busy) { ImGui::SameLine(); ImGui::TextDisabled("%s", Lang::Tr("жду разрешения Windows…")); }
        if (!st.error.empty()) StatusLine(Lang::Tr(st.error.c_str()), false);
        if (!st.deep) return;
        static double s_waiting = 0; // с какого момента ждём ответа стража
        if (st.connected || st.busy) s_waiting = 0;
        else if (s_waiting == 0) s_waiting = ImGui::GetTime();
        if (!st.connected) {
            const bool stuck = !st.busy && s_waiting > 0 && ImGui::GetTime() - s_waiting > 8.0;
            StatusLine(Lang::Tr(stuck ? "Помощник не отвечает." : "подключаюсь…"), false);
            if (stuck) { ImGui::SameLine(); if (ImGui::Button("запустить заново")) ProcessGovernor::Repair(); }
        } else if (st.limited.empty()) {
            StatusLine(Lang::Tr(st.admin ? "Работает: ZAVIRIA впереди, сейчас никого не притормаживаю."
                                         : "Работает, но без прав администратора: трогаю только твои обычные программы."), true);
        } else {
            std::string names;
            for (size_t i = 0; i < st.limited.size() && i < 4; ++i) names += (i ? ", " : "") + st.limited[i];
            if (st.limited.size() > 4) names += "…";
            char line[512];
            snprintf(line, sizeof(line), Lang::Tr("Компьютер загружен — притормаживаю: %s"), names.c_str());
            StatusLine(line, true);
            if (ImGui::Button("отпустить всех")) ProcessGovernor::ReleaseAll();
        }
        static int s_cpu = -1, s_ram = -1;
        if (s_cpu < 0) s_cpu = std::clamp(std::atoi(Config::Value("processes", "cpu", "85").c_str()), 50, 99);
        if (s_ram < 0) s_ram = std::clamp(std::atoi(Config::Value("processes", "ram", "85").c_str()), 50, 99);
        if (Widgets::Slider("##procCpu", &s_cpu, 50, 99, Lang::Tr("процессор от %d%%"), ControlWidth(w))) Config::SetValue("processes", "cpu", std::to_string(s_cpu));
        if (Widgets::Slider("##procRam", &s_ram, 50, 99, Lang::Tr("память от %d%%"), ControlWidth(w))) Config::SetValue("processes", "ram", std::to_string(s_ram));
    }
    void DrawTranslateEngine(float) {
        const bool ai = Config::Value("translate", "engine", "fast") == "ai";
        static const char* kEngines[] = { "быстро", "нейросетью" };
        if (const int i = SegInline("##trEngine", kEngines, 2, ai ? 1 : 0); i >= 0) Config::SetValue("translate", "engine", i ? "ai" : "fast");
    }
    void DrawUserGender(float) {
        const std::string g = Config::Value("user", "gender", "f");
        static const char* kNames[] = { "в женском роде", "в мужском роде", "без рода" };
        static const char* kKeys[] = { "f", "m", "n" };
        const int cur = g == "m" ? 1 : g == "n" ? 2 : 0;
        if (const int i = SegInline("##gender", kNames, 3, cur); i >= 0) Config::SetValue("user", "gender", kKeys[i]); // подсказка нейросети собирается заново к каждому вопросу
    }
    void DrawSwear(float) {
        bool on = Config::Value("ai", "swear", "0") == "1";
        if (Widgets::Toggle("##swear", ImGui::GetCursorScreenPos(), &on, Accent())) Config::SetValue("ai", "swear", on ? "1" : "0"); // подсказка нейросети собирается заново к каждому вопросу
    }
    void DrawAutostart(float) {
        bool on = Autostart::Enabled();
        if (Widgets::Toggle("##autostart", ImGui::GetCursorScreenPos(), &on, Accent())) Autostart::Set(on);
    }

    // ---------------------------------------------------------------- режим экономии
    void DrawEco(float) {
        bool on = EcoMode::Active();
        if (Widgets::Toggle("##ecoMode", ImGui::GetCursorScreenPos(), &on, Accent())) EcoMode::RequestToggle();
        if (EcoMode::Busy()) { ImGui::SameLine(); ImGui::TextDisabled("%s", Lang::Tr("переключаю…")); }
    }
    void DrawEcoPreview(float) { if (ImGui::Button("что будет ограничено")) EcoMode::OpenPreview(); }
    void DrawEcoBrightness(float w) {
        static int s_level = -1;
        if (s_level < 0) s_level = std::clamp(std::atoi(Config::Value("eco", "brightness", "40").c_str()), 5, 100);
        Widgets::Slider("##ecoBrightness", &s_level, 5, 100, "%d%%", ControlWidth(w));
        if (ImGui::IsItemDeactivatedAfterEdit()) Config::SetValue("eco", "brightness", std::to_string(s_level));
    }

    // Список имён exe: «таблетки» (нажми — убрать) и поле, чтобы добавить
    void EcoList(const char* key, char* buffer, size_t size, float w) {
        auto items = EcoMode::List(key);
        const ImVec2 start = ImGui::GetCursorScreenPos();
        float x = start.x, y = start.y, chipH = 0;
        int remove = -1;
        for (size_t i = 0; i < items.size(); ++i) {
            const std::string label = items[i] + "  ×";
            const float chipW = Widgets::TextSize(Theme::semibold, label.c_str()).x + Px(28);
            if (x > start.x && x + chipW > start.x + w) { x = start.x; y += chipH + Px(6); }
            ImVec2 chip;
            if (Widgets::Chip((std::string("##") + key + std::to_string(i)).c_str(), ImVec2(x, y), label.c_str(), &chip)) remove = static_cast<int>(i);
            if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("убрать из списка"));
            chipH = chip.y;
            x += chip.x + Px(6);
        }
        if (remove >= 0) { items.erase(items.begin() + remove); EcoMode::SetList(key, items); }
        if (!items.empty()) ImGui::SetCursorScreenPos(ImVec2(start.x, y + chipH + Px(8)));
        else { ImGui::TextDisabled("%s", Lang::Tr("список пуст")); }
        ImGui::SetNextItemWidth(std::min(ControlWidth(w) - Px(110), Px(260)));
        const bool enter = ImGui::InputTextWithHint((std::string("##add") + key).c_str(), "program.exe", buffer, size, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button((std::string(Lang::Tr("добавить")) + "##" + key).c_str()) || enter) && !Text::Trim(buffer).empty()) {
            items.push_back(buffer);
            EcoMode::SetList(key, items);
            buffer[0] = 0;
        }
    }
    char g_ecoWhite[96] = "", g_ecoSuspend[96] = "", g_ecoClose[96] = "";
    void DrawEcoWhitelist(float w) { EcoList("whitelist", g_ecoWhite, sizeof(g_ecoWhite), w); }
    void DrawEcoSuspend(float w) { EcoList("suspend", g_ecoSuspend, sizeof(g_ecoSuspend), w); }
    void DrawEcoClose(float w) { EcoList("close", g_ecoClose, sizeof(g_ecoClose), w); }

    void DrawWindowEffect(float w) {
        static const char* kNames[] = { "Нет — плотный фон", "Mica — мягкий оттенок обоев", "Акрил — размытие того, что за окном" };
        int current = Config::Get().windowEffect;
                if (Widgets::Combo("##windowEffect", &current, kNames, IM_ARRAYSIZE(kNames), ControlWidth(w))) Config::Update([&](Settings& x) { x.windowEffect = current; });
    }
    void DrawWindowOpacity(float w) { SliderSetting("##windowOpacity", &Settings::windowOpacity, 0, 100, w, "%d%%"); }

    // ---------------------------------------------------------------- телеграм и Discord (раздел zaviria.ini, не Settings)
    void IniToggle(const char* id, const char* section, const char* key, const char* fallback, void (*reload)()) {
        bool on = Config::Value(section, key, fallback) == "1";
        if (Widgets::Toggle(id, ImGui::GetCursorScreenPos(), &on, Accent())) {
            Config::SetValue(section, key, on ? "1" : "0");
            reload();
        }
    }

    void IniText(const char* id, char* buffer, size_t size, const char* section, const char* key, const char* hint, float w, void (*reload)(),
                 ImGuiInputTextFlags flags = 0) {
        ImGui::SetNextItemWidth(ControlWidth(w));
        ImGui::InputTextWithHint(id, hint, buffer, size, flags);
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            Config::SetValue(section, key, Text::Trim(buffer));
            reload();
        }
    }

    void StatusLine(const std::string& status, bool good) {
        ImGui::PushStyleColor(ImGuiCol_Text, good ? Theme::kOk : Theme::kInkMuted);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
        ImGui::TextUnformatted(("● " + status).c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

    void DrawAutoLang(float) { IniToggle("##autoLang", "ears", "autolang", "0", [] {}); } // Ears читает при каждой фразе
    void DrawTelegram(float) { IniToggle("##telegram", "telegram", "enabled", "1", Telegram::Reload); }
    void DrawTelegramToken(float w) {
        IniText("##token", g_token, sizeof(g_token), "telegram", "token", "123456:ABC… от @BotFather", w, Telegram::Reload, ImGuiInputTextFlags_Password);
        StatusLine(Telegram::Status(), Telegram::Ready());
    }
    // QR-код: камера телефона → файл с GitHub (открывается всегда и сразу). Пока QR на экране, ПК рассылает по Wi-Fi
    // код привязки — свежее приложение при первом запуске ловит его и подключается само
    // Без браузера: по Bluetooth (окно Windows «Отправка файлов») или файлом по кабелю — Проводник сразу показывает ZAVIRIA.apk
    void DrawPhoneFileWays(float width) {
        const std::wstring apk = Text::ExecutableDirectory() + L"\\phone\\zaviria.apk";
        const bool have = GetFileAttributesW(apk.c_str()) != INVALID_FILE_ATTRIBUTES;
        if (!have) { ImGui::TextDisabled("%s", Lang::Tr("приложения для телефона рядом с программой нет")); return; }
        { // Quick Share от Google (если стоит): одна кнопка — на телефоне всплывёт «Принять?»
            static const std::wstring kQuickShare = L"C:\\Program Files\\Google\\NearbyShare\\nearby_share.exe";
            if (GetFileAttributesW(kQuickShare.c_str()) != INVALID_FILE_ATTRIBUTES &&
                Widgets::Action("отправить через Quick Share", Icon::Phone, Widgets::ActionStyle::Primary)) {
                const std::wstring arg = L"--files-from=context-menu \"" + apk + L"\""; // так открывает его пункт «Отправить» в меню Проводника — файл уже выбран
                ShellExecuteW(nullptr, L"open", kQuickShare.c_str(), arg.c_str(), nullptr, SW_SHOWNORMAL);
            }
        }
        if (Widgets::Action("отправить по Bluetooth", Icon::Send)) {
            ShellExecuteW(nullptr, L"open", L"fsquirt.exe", L"-send", nullptr, SW_SHOWNORMAL); // мастер Windows: выбрать телефон, потом файл
            const std::wstring select = L"/select,\"" + apk + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", select.c_str(), nullptr, SW_SHOWNORMAL);
        }
        if (Widgets::Action("показать файл", Icon::Download, Widgets::ActionStyle::Normal, true)) { // рядом с Bluetooth — обе короткие
            const std::wstring select = L"/select,\"" + apk + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", select.c_str(), nullptr, SW_SHOWNORMAL);
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(Px(220), width));
        ImGui::TextDisabled("%s", Lang::Tr("Bluetooth: в окне Windows выбери телефон, потом файл ZAVIRIA.apk из открывшейся папки — на телефоне прими файл и нажми на него. Кабель: подключи телефон («Передача файлов»), перетащи ZAVIRIA.apk в «Download» и открой его на телефоне через «Файлы»."));
        ImGui::PopTextWrapPos();
    }

    void DrawPhoneInstall(float w) {
        static bool s_show = false;
        if (!s_show) {
            if (Widgets::Action("показать QR-код", Icon::Phone)) {
                s_show = true;
                if (Security::PhoneCode().empty()) Security::OpenPhoneCode();
                RemoteDesktop::ShareCode(true);
                RemoteDesktop::StartPhoneBeacon();
            }
            DrawPhoneFileWays(w);
            return;
        }
        if (Security::PhoneCode().empty()) { Security::OpenPhoneCode(); RemoteDesktop::StartPhoneBeacon(); } // 5 минут прошли — новый код
        static const std::string kLink = "https://github.com/zephiro4ka/ZAVIRIA-Voice-assistant/raw/main/phone/ZAVIRIA.apk";
        static const std::vector<bool> s_modules = QrCode::Encode(kLink);
        if (s_modules.empty()) { ImGui::TextUnformatted(kLink.c_str()); return; }
        const float cell = Px(3.6f), quiet = Px(10), side = QrCode::kSize * cell + quiet * 2; // компактно: код слева, текст и кнопки справа
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, ImVec2(p.x + side, p.y + side), IM_COL32(255, 255, 255, 255), Px(14)); // белая подложка — камера читает только тёмное на светлом
        for (int y = 0; y < QrCode::kSize; ++y)
            for (int x = 0; x < QrCode::kSize; ++x)
                if (s_modules[y * QrCode::kSize + x])
                    dl->AddRectFilled(ImVec2(p.x + quiet + x * cell, p.y + quiet + y * cell), ImVec2(p.x + quiet + (x + 1) * cell, p.y + quiet + (y + 1) * cell), IM_COL32(20, 20, 28, 255));
        const float startX = ImGui::GetCursorPosX(), colX = startX + side + Px(14);
        const float colW = std::max(Px(160), w - side - Px(14));
        ImGui::SetCursorScreenPos(ImVec2(p.x + side + Px(14), p.y));
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(colX + colW);
        ImGui::TextColored(ImColor(Theme::kInkMuted), "%s", Lang::Tr("Наведи камеру — скачается ZAVIRIA. Открой её: телефон в том же Wi-Fi подключится сам."));
        const std::string status = RemoteDesktop::BeaconStatus();
        if (!status.empty()) ImGui::TextColored(ImColor(Theme::kInkMuted), "%s", Lang::Tr(status.c_str()));
        ImGui::PopTextWrapPos();
        if (Widgets::Action("сбросить код", Icon::Spark)) { Security::ClosePhoneCode(); Security::OpenPhoneCode(); }
        if (Widgets::Action("скрыть", Icon::Close, Widgets::ActionStyle::Normal, true)) { s_show = false; RemoteDesktop::ShareCode(false); }
        ImGui::EndGroup();
        ImGui::SetCursorScreenPos(ImVec2(p.x, std::max(p.y + side, ImGui::GetItemRectMax().y) + Px(6)));
        ImGui::Dummy(ImVec2(1, 1));
    }

    void DrawPhoneLink(float width) {
        static std::string s_error;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(Px(220), width)); // текст по ширине колонки, не за край
        struct PopWrap { ~PopWrap() { ImGui::PopTextWrapPos(); } } popWrap;
        const std::string code = Security::PhoneCode(), name = Config::Value("phone", "name", "");
        const bool paired = !Config::Value("phone", "key", "").empty();
        if (!code.empty()) {
            // без QR: телефон в том же Wi-Fi сам находит компьютер по маяку, нужен только код
            const std::string spaced = code.substr(0, 4) + " " + code.substr(4);
            ImGui::TextDisabled("Введи этот код в приложении ZAVIRIA на телефоне (телефон в том же Wi-Fi):");
            ImGui::PushFont(Theme::plain, Theme::plain->LegacySize);
            ImGui::TextUnformatted(spaced.c_str());
            ImGui::PopFont();
            ImGui::TextDisabled("Действует 5 минут");
            const std::string beacon = RemoteDesktop::BeaconStatus();
            if (!beacon.empty()) ImGui::TextDisabled("%s", Lang::Tr(beacon.c_str()));
            if (Widgets::Action("сбросить код", Icon::Spark)) { Security::ClosePhoneCode(); Security::OpenPhoneCode(); } // старый код больше не подойдёт
            return;
        }
        if (paired) {
            ImGui::Text("Подключён: %s", name.c_str());
            ImGui::TextDisabled("Связь защищена: SPAKE2 и сквозное шифрование");
            const auto unlink = RemoteDesktop::PhoneUnlinkState(); // отключение — только с согласия обеих сторон
            if (unlink.done) ImGui::TextDisabled("Отключение подтверждено, телефон отвязывается…");
            else if (unlink.phone && !unlink.pc) {
                ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "Телефон просит отключиться от компьютера");
                if (Widgets::Action("подтвердить отключение", Widgets::Icon::Close, Widgets::ActionStyle::Danger)) RemoteDesktop::ApprovePhoneUnlink();
                if (Widgets::Action("отклонить", Widgets::Icon::Previous, Widgets::ActionStyle::Normal, true)) RemoteDesktop::CancelPhoneUnlink();
            } else if (unlink.pc && !unlink.phone) {
                ImGui::TextDisabled("Подтверди отключение на телефоне (откроется в приложении ZAVIRIA)");
                if (Widgets::Action("отмена", Widgets::Icon::Previous)) RemoteDesktop::CancelPhoneUnlink();
            } else if (Widgets::Action("отключить телефон", Widgets::Icon::Close, Widgets::ActionStyle::Danger)) RemoteDesktop::ApprovePhoneUnlink();
            return;
        }
        if (Widgets::Action("подключить телефон", Widgets::Icon::Phone, Widgets::ActionStyle::Primary)) {
            s_error.clear();
            Security::OpenPhoneCode();
            RemoteDesktop::StartPhoneBeacon();
        }
        if (!s_error.empty()) ImGui::TextDisabled("%s", s_error.c_str());
    }

    void DrawTwoFactor(float w) {
        static std::string s_secret, s_error;
        static char s_code[16] = "";
        if (Security::TwoFactorEnabled()) {
            ImGui::TextUnformatted("Включено.");
            if (ImGui::Button("выключить")) { Security::DisableTwoFactor(); s_secret.clear(); s_error.clear(); }
            return;
        }
        if (s_secret.empty()) {
            if (ImGui::Button("настроить код")) s_secret = Security::NewTwoFactorSecret();
            return;
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
        ImGui::TextUnformatted("Добавь этот ключ в Google Authenticator: «ввести ключ вручную», тип «по времени». Никому его не показывай.");
        ImGui::PopTextWrapPos();
        ImGui::TextUnformatted(s_secret.c_str());
        if (ImGui::Button("скопировать ключ")) ImGui::SetClipboardText(s_secret.c_str());
        ImGui::SetNextItemWidth(std::min(w, Px(220)));
        ImGui::InputTextWithHint("##totp", "код из приложения", s_code, sizeof(s_code), ImGuiInputTextFlags_CharsDecimal);
        ImGui::SameLine();
        if (ImGui::Button("подтвердить")) {
            if (Security::EnableTwoFactor(s_secret, s_code)) { s_secret.clear(); s_error.clear(); s_code[0] = 0; ImGui::SetClipboardText(""); }
            else s_error = "Код не подошёл. Проверь время на телефоне.";
        }
        if (!s_error.empty()) ImGui::TextDisabled("%s", s_error.c_str());
    }

    void DrawTelegramOwner(float w) {
        IniText("##owner", g_owner, sizeof(g_owner), "telegram", "owner", "например: 1234567890, 0987654321", w, Telegram::Reload);
    }
    void DrawSyncSoon(float) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = SoonBadge(nullptr, p, Theme::semibold, false);
        ImGui::Dummy(ImVec2(w, Theme::semibold->LegacySize * 0.82f + Px(6)));
        SoonBadge(ImGui::GetWindowDrawList(), p, Theme::semibold);
    }
    void DrawGreet(float) { IniToggle("##greet", "telegram", "greet", "1", [] {}); }
    void DrawRemoteDesktop(float) { IniToggle("##remoteDesktop", "telegram", "remote_desktop", "1", Telegram::Reload); }
    void DrawLockOnStandby(float) { IniToggle("##lockOnStandby", "telegram", "lock_on_standby", "0", Telegram::Reload); }
    void DrawDiscord(float) { IniToggle("##discord", "discord", "enabled", "1", DiscordRpc::Reload); }
    void DrawDiscordApp(float w) {
        IniText("##discordApp", g_discordApp, sizeof(g_discordApp), "discord", "app_id", Lang::Tr("встроенное ZAVIRIA"), w, DiscordRpc::Reload, ImGuiInputTextFlags_CharsDecimal);
        StatusLine(DiscordRpc::Status(), DiscordRpc::Status().rfind("показываю", 0) == 0);
    }
    void DrawDiscordMusic(float) { IniToggle("##discordMusic", "discord", "show_music", "1", DiscordRpc::Reload); }
    void DrawDiscordVideo(float) { IniToggle("##discordVideo", "discord", "show_video", "1", DiscordRpc::Reload); }

    // ---------------------------------------------------------------- полная кастомизация
    void DrawEditBlocks(float) {
        bool on = HomeLayout::Editing();
        if (Widgets::Check("После нажатия на данную галочку вы можете редактировать позицию ЛЮБОГО БЛОКА", &on)) {
            HomeLayout::SetEditing(on);
            if (on) SettingsPage::Close(); // сразу на главный экран — там блоки уже можно тянуть
        }
    }

    // Окно подтверждения: danger — красная кнопка; needCheck — сначала поставить «я понимаю»
    bool Confirm(const char* id, const char* text, const char* action, bool danger, bool needCheck) {
        bool confirmed = false;
        ImGui::SetNextWindowSize(ImVec2(Px(460), 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(22), Px(20)));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Px(18));
        if (ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            static bool s_understood = false;
            if (ImGui::IsWindowAppearing()) s_understood = false;
            ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
            ImGui::TextUnformatted(text);
            ImGui::PopTextWrapPos();
            ImGui::Dummy(ImVec2(0, Px(8)));
            if (needCheck) Widgets::Check("Да, я понимаю — это нельзя отменить", &s_understood);
            ImGui::Dummy(ImVec2(0, Px(8)));
            const bool enabled = !needCheck || s_understood;
            ImGui::BeginDisabled(!enabled);
            if (danger) ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(200, 55, 60, 255)), ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(225, 70, 75, 255));
            if (ImGui::Button(action)) confirmed = true;
            if (danger) ImGui::PopStyleColor(2);
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("отмена")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(2);
        return confirmed;
    }

    void DrawResetAll(float) {
        if (ImGui::Button("вернуть всё по умолчанию")) ImGui::OpenPopup("##confirmReset");
        if (Confirm("##confirmReset", "Все настройки вернутся как были при установке: имя, голос, внешний вид, блоки и показатели. "
                                       "Телеграм-бот, Discord и контакты останутся. Программа перезапустится.", "сбросить и перезапустить", false, false))
            Uninstall::ResetSettings();
    }

    void DrawRemoveAll(float) {
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(170, 45, 52, 230));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(205, 60, 66, 255));
        if (ImGui::Button("удалить программу полностью")) ImGui::OpenPopup("##confirmRemove");
        ImGui::PopStyleColor(2);
        static std::string s_text;
        if (ImGui::IsPopupOpen("##confirmRemove") && s_text.empty()) {
            const std::string folder = Text::ToUtf8(Uninstall::Folder());
            s_text = Uninstall::SafeToDeleteFolder()
                ? "Будет удалена папка программы со ВСЕМИ данными — настройки, токен бота, сценарии, журналы, голоса и нейросеть, "
                  "если они лежат в ней:\n\n" + folder + "\n\nАвтозапуск тоже отключится. Программа закроется."
                : "Программа лежит в общей папке, поэтому удалю только её файлы (ZAVIRIA.exe, настройки, сценарии, журналы, модели):\n\n" + folder +
                  "\n\nАвтозапуск тоже отключится. Программа закроется.";
        }
        if (!ImGui::IsPopupOpen("##confirmRemove")) s_text.clear();
        if (Confirm("##confirmRemove", s_text.c_str(), "удалить навсегда", true, true)) Uninstall::RemoveEverything();
    }

    void DrawToCollege(float) { TimeSetting("##toCollege", g_toCollege, sizeof(g_toCollege), "to_college", "08:00"); }
    void DrawBackHome(float) { TimeSetting("##backHome", g_backHome, sizeof(g_backHome), "back_home", "15:10"); }

    // inlineControl — переключатель справа от названия, а не под ним
    // ---- тонкая настройка нейросети
    std::unordered_map<std::string, int> g_aiValues; // не читать zaviria.ini каждый кадр
    int g_aiSeen = -1;
    char g_aiExtra[480] = "", g_aiArgs[480] = "", g_aiAbout[480] = "";

    int& AiCached(const char* key, const char* fallback) {
        if (g_aiSeen != Ai::TuningVersion()) { // профиль сменили (в том числе с телефона)
            g_aiSeen = Ai::TuningVersion();
            g_aiValues.clear();
            Copy(g_aiExtra, Config::Value("ai", "extra_prompt", ""));
            Copy(g_aiArgs, Config::Value("ai", "engine_args", ""));
            Copy(g_aiAbout, Config::Value("ai", "about_me", ""));
        }
        const auto it = g_aiValues.find(key);
        if (it != g_aiValues.end()) return it->second;
        return g_aiValues[key] = std::atoi(Config::Value("ai", key, fallback).c_str());
    }

    void AiSlider(const char* key, const char* fallback, int min, int max, float w, const char* format, bool sampling) {
        int& value = AiCached(key, fallback);
        const std::string id = std::string("##ai_") + key;
        if (Widgets::Slider(id.c_str(), &value, min, max, format, ControlWidth(w))) {
            Config::SetValue("ai", key, std::to_string(value));
            if (sampling && Ai::Profile() != Ai::kProfiles - 1) { // тронули ползунок — значит, это уже свой профиль
                Config::SetValue("ai", "profile", std::to_string(Ai::kProfiles - 1));
                g_aiValues.erase("profile");
            }
        }
    }

    void DrawAiProfile(float w) {
        const char* names[Ai::kProfiles];
        for (int i = 0; i < Ai::kProfiles; ++i) names[i] = Ai::ProfileName(i);
        int current = Ai::Profile();
        AiCached("profile", "0");
        if (Widgets::Combo("##aiProfile", &current, names, Ai::kProfiles, ControlWidth(w))) Ai::SetProfile(current);
    }
    void DrawChatTemp(float w) { AiSlider("chat_temp", "70", 0, 200, w, "%d%%", true); }
    void DrawChatTopP(float w) { AiSlider("chat_top_p", "90", 0, 100, w, "%d%%", true); }
    void DrawChatTopK(float w) { AiSlider("chat_top_k", "40", 0, 200, w, "%d", true); }
    void DrawChatMinP(float w) { AiSlider("chat_min_p", "5", 0, 100, w, "%d%%", true); }
    void DrawChatRepeat(float w) { AiSlider("chat_repeat", "100", 50, 150, w, "%d%%", true); }
    void DrawChatTokens(float w) { AiSlider("chat_tokens", "600", 50, 4000, w, "%d", true); }
    void DrawTaskTemp(float w) { AiSlider("task_temp", "60", 0, 200, w, "%d%%", true); }
    void DrawTaskTopP(float w) { AiSlider("task_top_p", "95", 0, 100, w, "%d%%", true); }
    void DrawTaskTopK(float w) { AiSlider("task_top_k", "20", 0, 200, w, "%d", true); }
    void DrawTaskMinP(float w) { AiSlider("task_min_p", "5", 0, 100, w, "%d%%", true); }
    void DrawTaskRepeat(float w) { AiSlider("task_repeat", "100", 50, 150, w, "%d%%", true); }
    void DrawTaskTokens(float w) { AiSlider("task_tokens", "5000", 200, 16000, w, "%d", true); }
    void DrawAiSeed(float w) { AiSlider("seed", "-1", -1, 9999, w, "%d", true); }
    void DrawThinkMode(float w) {
        static const char* kNames[] = { "только когда попросишь", "ещё и для задач", "никогда" };
        int current = std::clamp(AiCached("think_mode", "0"), 0, 2);
        if (Widgets::Combo("##thinkMode", &current, kNames, 3, ControlWidth(w))) {
            Config::SetValue("ai", "think_mode", std::to_string(current));
            AiCached("think_mode", "0") = current;
        }
    }
    void DrawThinkSeconds(float w) { AiSlider("think_seconds", "10", 3, 300, w, "%d с", false); }
    void AiTextField(const char* id, char* buffer, size_t size, const char* key, const char* hint, float w) {
        AiCached("profile", "0"); // подхватить значение из файла
        ImGui::SetNextItemWidth(ControlWidth(w));
        ImGui::InputTextWithHint(id, hint, buffer, size);
        if (ImGui::IsItemDeactivatedAfterEdit()) Config::SetValue("ai", key, Text::Trim(buffer));
    }
    void DrawExtraPrompt(float w) { AiTextField("##aiExtra", g_aiExtra, sizeof(g_aiExtra), "extra_prompt", "например: отвечай с лёгким сарказмом", w); }
    void DrawGpuLayers(float w) { AiSlider("gpu_layers", "99", 0, 99, w, "%d", false); }
    void DrawKnowledge(float) {
        const auto stats = Knowledge::GetStats();
        ImGui::TextDisabled("%s %zu, %zu %s", Lang::Tr("записей:"), stats.entries, stats.bytes / 1024, Lang::Tr("КБ из 4096"));
        ImGui::SameLine();
        if (ImGui::Button("забыть выученное")) Knowledge::Clear();
    }
    void DrawPrecise(float) { IniToggle("##aiPrecise", "ai", "precise", "1", [] {}); }
    void DrawPreciseTemp(float w) { AiSlider("precise_temp", "30", 0, 100, w, "%d%%", false); }
    void DrawAiThreads(float w) { AiSlider("threads", "0", 0, 64, w, "%d", false); }
    void DrawAiContext(float w) {
        static const int kSizes[] = { 2048, 4096, 8192, 16384, 32768, 65536, 131072 };
        static const char* kNames[] = { "2 048", "4 096", "8 192", "16 384", "32 768", "65 536", "131 072" };
        int& value = AiCached("context", "16384");
        int current = 3;
        for (int i = 0; i < 7; ++i) if (kSizes[i] == value) current = i;
        if (Widgets::Combo("##aiContext", &current, kNames, 7, ControlWidth(w))) {
            value = kSizes[current];
            Config::SetValue("ai", "context", std::to_string(value));
        }
    }
    void DrawAiParallel(float w) { AiSlider("parallel", "2", 1, 4, w, "%d", false); }
    void DrawAiVision(float) { IniToggle("##aiVision", "ai", "vision", "1", [] {}); }
    void DrawEngineArgs(float w) { AiTextField("##aiArgs", g_aiArgs, sizeof(g_aiArgs), "engine_args", "например: --mlock", w); }
    void DrawPrivacyScreen(float) { IniToggle("##privacyScreen", "privacy", "screen", "1", [] {}); }
    void DrawClearLog(float) {
        static float s_done = 0;
        if (ImGui::Button("очистить журнал")) {
            std::ofstream(std::filesystem::path(Text::LogFile(L"zaviria.log")), std::ios::trunc);
            s_done = static_cast<float>(ImGui::GetTime());
        }
        if (s_done > 0 && ImGui::GetTime() - s_done < 3) { ImGui::SameLine(); ImGui::TextDisabled("очищено"); }
    }
    void DrawAboutMe(float w) { AiTextField("##aboutMe", g_aiAbout, sizeof(g_aiAbout), "about_me", "например: учусь в колледже, люблю короткие ответы", w); }
    void DrawFileSearch(float w) {
        static const char* kNames[] = { "ZAVIRIA (по умолчанию)", "Поиск Windows", "Everything" };
        static int s_current = -1;
        if (s_current < 0) s_current = std::clamp(std::atoi(Config::Value("search", "files", "0").c_str()), 0, 2);
        if (Widgets::Combo("##fileSearch", &s_current, kNames, 3, ControlWidth(w))) Config::SetValue("search", "files", std::to_string(s_current));
    }
    constexpr const char* kVersion = Updater::kVersion;
    std::mutex g_updateMutex;
    std::string g_updateStatus;
    std::atomic<bool> g_updateChecking{ false };
    void DrawUpdates(float) {
        ImGui::TextUnformatted((std::string("ZAVIRIA ") + kVersion).c_str());
        if (ImGui::Button(g_updateChecking.load() ? "проверяю…" : "проверить обновления") && !g_updateChecking.exchange(true))
            std::thread([] {
                const auto tag = Json::FindStrings(Http::HttpsGet(L"api.github.com", L"/repos/zephiro4ka/ZAVIRIA-Voice-assistant/releases/latest", 12000), "tag_name", 1);
                std::lock_guard lock(g_updateMutex);
                g_updateStatus = tag.empty() ? "не удалось проверить — нет связи с GitHub" : tag[0] == std::string("v") + kVersion ? "у тебя последняя версия" : "вышла версия " + tag[0];
                g_updateChecking = false;
            }).detach();
        ImGui::SameLine();
        if (ImGui::Button("страница релизов")) ShellExecuteW(nullptr, L"open", L"https://github.com/zephiro4ka/ZAVIRIA-Voice-assistant/releases/latest", nullptr, nullptr, SW_SHOWNORMAL);
        std::lock_guard lock(g_updateMutex);
        if (!g_updateStatus.empty()) ImGui::TextDisabled("%s", g_updateStatus.c_str());
    }
    void DrawLanguage(float w) {
        static const char* kNames[] = { "Как в системе", "Русский", "English" };
        static const char* kCodes[] = { "system", "ru", "en" };
        const std::string now = Config::Value("app", "lang", "system");
        int current = now == "ru" ? 1 : now == "en" ? 2 : 0;
        if (Widgets::Combo("##language", &current, kNames, 3, ControlWidth(w))) {
            Config::SetValue("app", "lang", kCodes[current]);
            Lang::Reload();
            Ears::ReloadModel(); // распознавание сразу на новом языке
        }
    }
    void DrawAutoUpdate(float) {
        IniToggle("##autoUpdate", "update", "auto", "0", [] {});
        const std::string status = Updater::Status();
        if (!status.empty()) ImGui::TextDisabled("%s", status.c_str());
        if (Updater::HasPending() && ImGui::Button("установить сейчас")) Updater::InstallNow();
    }
    void DrawStartHidden(float) { IniToggle("##startHidden", "app", "start_hidden", "0", [] {}); }
    void DrawIslandOn(float) { IniToggle("##islandOn", "overlay", "island", "1", Overlay::Reload); }
    void DrawNotchOn(float) { IniToggle("##notchOn", "overlay", "notch", "1", Overlay::Reload); } // старый островок сверху уступает место чёлке
    // Мини-экран (как выбор места уведомлений в Telegram), но без заготовок: островок тянут мышкой куда угодно —
    // он прилипает к ближайшему краю, место вдоль края любое. [overlay] notch_edge 0 верх/1 низ/2 лево/3 право, notch_along 0…1000
    void DrawNotchPlace(float w) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        MONITORINFO info{ sizeof(info) };
        GetMonitorInfoW(MonitorFromPoint(POINT{ 0, 0 }, MONITOR_DEFAULTTOPRIMARY), &info);
        const float aspect = static_cast<float>(info.rcMonitor.right - info.rcMonitor.left) / std::max(1.0f, static_cast<float>(info.rcMonitor.bottom - info.rcMonitor.top));
        const float sw = std::min(w, Px(380)), sh = sw / aspect;
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const ImVec2 a(start.x + (w - sw) * 0.5f, start.y + Px(6)), b(a.x + sw, a.y + sh);
        // монитор: рамка, экран в цвет темы, ножка
        dl->AddRectFilled(ImVec2(a.x - Px(7), a.y - Px(7)), ImVec2(b.x + Px(7), b.y + Px(7)), Theme::Overlay(Theme::Paper() ? 30 : 26), Px(12));
        dl->AddRectFilledMultiColor(a, b, Theme::Background(0).WithAlpha(1.0f), Theme::Background(0).Mix(Theme::Accent(), 0.12f).WithAlpha(1.0f),
            Theme::Background(1).WithAlpha(1.0f), Theme::Background(1).WithAlpha(1.0f));
        dl->AddRectFilled(ImVec2((a.x + b.x) * 0.5f - Px(26), b.y + Px(7)), ImVec2((a.x + b.x) * 0.5f + Px(26), b.y + Px(26)), Theme::Overlay(20));
        dl->AddRectFilled(ImVec2((a.x + b.x) * 0.5f - Px(60), b.y + Px(26)), ImVec2((a.x + b.x) * 0.5f + Px(60), b.y + Px(32)), Theme::Overlay(26), Px(3));

        static int s_edge = -1;
        static float s_along = 0.5f;
        static bool s_drag = false;
        if (!s_drag) {
            s_edge = std::clamp(std::atoi(Config::Value("overlay", "notch_edge", "0").c_str()), 0, 3);
            s_along = std::clamp(std::atoi(Config::Value("overlay", "notch_along", "500").c_str()) / 1000.0f, 0.0f, 1.0f);
        }
        ImGui::SetCursorScreenPos(a);
        ImGui::InvisibleButton("##notchPlace", ImVec2(sw, sh));
        const bool hovered = ImGui::IsItemHovered();
        if (ImGui::IsItemActive()) {
            s_drag = true;
            const ImVec2 m = ImGui::GetIO().MousePos;
            const float fx = std::clamp((m.x - a.x) / sw, 0.0f, 1.0f), fy = std::clamp((m.y - a.y) / sh, 0.0f, 1.0f);
            const float d[4] = { fy, 1.0f - fy, fx * sw / sh, (1.0f - fx) * sw / sh }; // расстояние до краёв в одних единицах
            s_edge = static_cast<int>(std::min_element(d, d + 4) - d);
            s_along = s_edge < 2 ? fx : fy;
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
            // островок на экране едет вместе с мышкой: сохраняем на ходу (не чаще ~25 раз в секунду)
            static int s_savedEdge = -1, s_savedAlong = -1;
            static double s_savedAt = 0;
            const int along = static_cast<int>(std::lround(s_along * 1000));
            if ((s_edge != s_savedEdge || std::abs(along - s_savedAlong) >= 3) && ImGui::GetTime() - s_savedAt > 0.04) {
                Config::SetValue("overlay", "notch_edge", std::to_string(s_edge));
                Config::SetValue("overlay", "notch_along", std::to_string(along));
                s_savedEdge = s_edge; s_savedAlong = along; s_savedAt = ImGui::GetTime();
                Notch::Reload();
            }
        } else if (s_drag) { // отпустили — точное место
            s_drag = false;
            Config::SetValue("overlay", "notch_edge", std::to_string(s_edge));
            Config::SetValue("overlay", "notch_along", std::to_string(static_cast<int>(std::lround(s_along * 1000))));
            Notch::Reload();
        }
        if (hovered && !s_drag) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        // островок на мини-экране: прилипшая «таблетка» у края
        const float len = sw * 0.26f, thick = Px(11);
        ImVec2 p0, p1;
        if (s_edge < 2) {
            const float c = std::clamp(a.x + s_along * sw, a.x + len * 0.5f, b.x - len * 0.5f);
            p0 = ImVec2(c - len * 0.5f, s_edge == 0 ? a.y : b.y - thick);
            p1 = ImVec2(c + len * 0.5f, s_edge == 0 ? a.y + thick : b.y);
        } else {
            const float l = sh * 0.3f, c = std::clamp(a.y + s_along * sh, a.y + l * 0.5f, b.y - l * 0.5f);
            p0 = ImVec2(s_edge == 2 ? a.x : b.x - thick, c - l * 0.5f);
            p1 = ImVec2(s_edge == 2 ? a.x + thick : b.x, c + l * 0.5f);
        }
        const ImDrawFlags corners = s_edge == 0 ? ImDrawFlags_RoundCornersBottom : s_edge == 1 ? ImDrawFlags_RoundCornersTop : s_edge == 2 ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersLeft;
        if (s_drag || hovered) dl->AddRectFilled(ImVec2(p0.x - Px(4), p0.y - Px(4)), ImVec2(p1.x + Px(4), p1.y + Px(4)), Theme::Accent().WithAlpha(0.25f), Px(9), corners);
        dl->AddRectFilled(p0, p1, Theme::Accent().Mix({ 20, 14, 30 }, 0.55f).WithAlpha(1.0f), Px(6), corners);
        dl->AddRectFilled(p0, p1, Theme::Accent().WithAlpha(0.35f), Px(6), corners);
        ImGui::SetCursorScreenPos(ImVec2(start.x, b.y + Px(40)));
        ImGui::TextDisabled("%s", Lang::Tr("перетащи островок к любому краю — он прилипнет там, где отпустишь"));
    }

    void DrawNotchEyes(float) { IniToggle("##notchEyes", "overlay", "notch_eyes", "1", [] {}); }
    // ---- круговое меню (зажать среднюю кнопку мыши): свой список программ и их порядок по кругу
    // ---- перевод области экрана
    void DrawTranslateOn(float) { IniToggle("##trOn", "translate", "enabled", "1", ScreenTranslate::Reload); }
    void DrawTranslateKey(float) {
        std::string got;
        if (PieMenu::TakeCaptured(got, 1) && !got.empty()) {
            if (got.find("|k|") == std::string::npos) got = "2|k|84"; // переводу нужна клавиша, кнопка мыши не подходит
            Config::SetValue("translate", "hotkey", got);
            ScreenTranslate::Reload();
        }
        const std::string now = Config::Value("translate", "hotkey", "2|k|84");
        ImGui::AlignTextToFramePadding();
        if (PieMenu::Capturing(1)) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Accent()), "%s", Lang::Tr("нажми сочетание клавиш… (Esc — отмена)"));
        else ImGui::TextUnformatted(PieMenu::TriggerName(now).c_str());
        if (!PieMenu::Capturing(1)) {
            if (Widgets::Action("изменить", Icon::Gear, Widgets::ActionStyle::Normal, false)) PieMenu::StartCapture(1);
            if (Widgets::Action("попробовать", Icon::Search, Widgets::ActionStyle::Primary, true)) ScreenTranslate::Run();
        }
    }
    // ---- поиск по выделению: своё сочетание (захват owner 2)
    void DrawSearchOn(float) { IniToggle("##srOn", "search", "enabled", "1", ScreenTranslate::Reload); }
    void DrawSearchKey(float) {
        std::string got;
        if (PieMenu::TakeCaptured(got, 2) && !got.empty()) {
            if (got.find("|k|") == std::string::npos) got = ScreenTranslate::kSearchHotkeyDefault; // нужна клавиша, кнопка мыши не подходит
            Config::SetValue("search", "hotkey", got);
            ScreenTranslate::Reload();
        }
        const std::string now = Config::Value("search", "hotkey", ScreenTranslate::kSearchHotkeyDefault);
        ImGui::AlignTextToFramePadding();
        if (PieMenu::Capturing(2)) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Accent()), "%s", Lang::Tr("нажми сочетание клавиш… (Esc — отмена)"));
        else ImGui::TextUnformatted(PieMenu::TriggerName(now).c_str());
        if (!PieMenu::Capturing(2)) {
            if (Widgets::Action("изменить", Icon::Gear, Widgets::ActionStyle::Normal, false)) PieMenu::StartCapture(2);
            if (Widgets::Action("попробовать", Icon::Search, Widgets::ActionStyle::Primary, true)) ScreenTranslate::RunSearch();
        }
    }
    void DrawTranslateLang(float w) {
        int count = 0;
        const auto* langs = ScreenTranslate::Languages(count);
        const std::string code = Config::Value("translate", "lang", Lang::IsEnglish() ? "en" : "ru");
        int current = 0;
        for (int i = 0; i < count; ++i) if (code == langs[i].code) current = i;
        if (Widgets::BeginCombo("##trLang", langs[current].name, std::min(ControlWidth(w), Px(240)), ImGuiComboFlags_HeightLarge)) {
            for (int i = 0; i < count; ++i)
                if (Widgets::ComboItem(langs[i].name, i == current)) Config::SetValue("translate", "lang", langs[i].code);
            Widgets::EndCombo();
        }
    }

    void DrawPieOn(float) { IniToggle("##pieOn", "pie", "enabled", "1", [] {}); }
    void DrawPieTap(float) { IniToggle("##pieTap", "pie", "tap_open", "0", PieMenu::ReloadTrigger); }
    // Чем открывать круговое меню: своё сочетание клавиш или кнопок мыши (в том числе боковых)
    void DrawPieTrigger(float) {
        // список сочетаний через «;» — по умолчанию одно (колёсико), можно добавить ещё
        std::vector<std::string> list;
        {
            const std::string all = Config::Value("pie", "trigger", "0|m|3");
            size_t from = 0;
            while (from <= all.size()) {
                const size_t semi = all.find(';', from);
                const std::string t = all.substr(from, semi == std::string::npos ? std::string::npos : semi - from);
                if (!t.empty()) list.push_back(t);
                if (semi == std::string::npos) break;
                from = semi + 1;
            }
            if (list.empty()) list.push_back("0|m|3");
        }
        auto save = [&] {
            std::string all;
            for (const auto& t : list) all += (all.empty() ? "" : ";") + t;
            Config::SetValue("pie", "trigger", all);
            PieMenu::ReloadTrigger();
        };
        constexpr int kAdd = 99; // запись нового; 10+i — замена i-го
        std::string got;
        for (int i = 0; i < static_cast<int>(list.size()); ++i)
            if (PieMenu::TakeCaptured(got, 10 + i) && !got.empty() && std::find(list.begin(), list.end(), got) == list.end()) { list[i] = got; save(); }
        if (PieMenu::TakeCaptured(got, kAdd) && !got.empty() && std::find(list.begin(), list.end(), got) == list.end() && list.size() < 8) { list.push_back(got); save(); }
        int remove = -1;
        for (int i = 0; i < static_cast<int>(list.size()); ++i) {
            ImGui::PushID(i);
            ImGui::AlignTextToFramePadding();
            if (PieMenu::Capturing(10 + i)) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Accent()), "%s", Lang::Tr("нажми сочетание или кнопку мыши… (Esc — отмена)"));
            else {
                ImGui::TextUnformatted(PieMenu::TriggerName(list[i]).c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton(Lang::Tr("изменить"))) PieMenu::StartCapture(10 + i);
                if (list.size() > 1) { ImGui::SameLine(); if (ImGui::SmallButton(Lang::Tr("убрать"))) remove = i; }
            }
            ImGui::PopID();
        }
        if (remove >= 0) { list.erase(list.begin() + remove); save(); }
        if (PieMenu::Capturing(kAdd)) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Accent()), "%s", Lang::Tr("нажми сочетание или кнопку мыши… (Esc — отмена)"));
        else if (list.size() < 8 && Widgets::Action("+ ещё сочетание", Icon::Plus, Widgets::ActionStyle::Normal, false)) PieMenu::StartCapture(kAdd);
    }
    // Редактор кругового меню: сверху — картинка, как круг выглядит; ниже — путь по папкам и пункты этой папки.
    // Папки вкладываются сколько угодно: в папке — свой круг со своими пунктами.
    void DrawPieApps(float w) { PieEditor::Draw(w); } // редактор прямо на холсте: PieEditor.cpp

    void DrawNotchSize(float w) {
        static const char* kNames[] = { "обычный", "крупнее" };
        int current = std::clamp(std::atoi(Config::Value("overlay", "notch_size", "0").c_str()), 0, 1);
        if (Widgets::Combo("##notchSize", &current, kNames, 2, ControlWidth(w))) Config::SetValue("overlay", "notch_size", std::to_string(current));
    }
    void DrawNotchMusic(float) { IniToggle("##notchMusic", "overlay", "notch_music", "1", [] {}); }
    void DrawNotchShelf(float) { IniToggle("##notchShelf", "overlay", "notch_shelf", "1", [] {}); }
    void DrawNotchWeather(float) { IniToggle("##notchWeather", "overlay", "notch_weather", "1", [] {}); }
    void DrawNotchTimers(float) { IniToggle("##notchTimers", "overlay", "notch_timers", "1", [] {}); }
    void DrawNotchStopwatch(float) { IniToggle("##notchStopwatch", "overlay", "notch_stopwatch", "1", [] {}); }
    void DrawNotchPomodoro(float) { IniToggle("##DrawNotchPomodoro", "overlay", "notch_pomodoro", "1", [] {}); }
    void DrawNotchWater(float) { IniToggle("##DrawNotchWater", "overlay", "notch_water", "1", [] {}); }
    void DrawNotchLyrics(float) { IniToggle("##DrawNotchLyrics", "overlay", "notch_lyrics", "0", [] {}); }
    void DrawNotchLayout(float) { IniToggle("##DrawNotchLayout", "overlay", "notch_layout", "1", [] {}); }
    void DrawNotchPower(float) { IniToggle("##DrawNotchPower", "overlay", "notch_power", "1", [] {}); }
    void DrawNotchWave(float) { IniToggle("##DrawNotchWave", "overlay", "notch_wave", "1", [] {}); }
    void DrawNotchIdle(float) { IniToggle("##notchIdle", "overlay", "notch_idle", "1", [] {}); }
    void DrawPageMusic(float) { IniToggle("##pageMusic", "overlay", "page_music", "1", Overlay::Reload); }
    void DrawPageTime(float) { IniToggle("##pageTime", "overlay", "page_time", "1", Overlay::Reload); }
    void DrawPageNext(float) { IniToggle("##pageNext", "overlay", "page_next", "1", Overlay::Reload); }
    void DrawResOn(float) { IniToggle("##resOn", "overlay", "res", "0", Overlay::Reload); }
    void DrawResPin(float) { IniToggle("##resPin", "overlay", "pinned", "0", Overlay::Reload); }
    void DrawIslandPlace(float w) {
        static const char* kNames[] = { "сверху по центру", "сверху слева", "сверху справа", "снизу по центру" };
        int current = std::clamp(std::atoi(Config::Value("overlay", "place", "0").c_str()), 0, 3);
        if (Widgets::Combo("##islandPlace", &current, kNames, 4, ControlWidth(w))) { Config::SetValue("overlay", "place", std::to_string(current)); Overlay::Reload(); }
    }
    void DrawResOpacity(float w) {
        static int s_value = -1;
        if (s_value < 0) s_value = std::clamp(std::atoi(Config::Value("overlay", "opacity", "85").c_str()), 20, 100);
        if (Widgets::Slider("##resOpacity", &s_value, 0, 100, "%d%%", ControlWidth(w))) {
            s_value = std::max(s_value, 20);
            Config::SetValue("overlay", "opacity", std::to_string(s_value));
            Overlay::Reload();
        }
    }
    void DrawGamePreview(ImDrawList* dl, ImVec2 p, const std::string& list, const Theme::Color& color);
    void DrawResScale(float w);
    // блоки окна нагрузки (см. ResGroups.h): чтение и запись
    std::vector<ResGroups::Group> LoadGroups() {
        auto g = ResGroups::Parse(Config::Value("overlay", "res_groups", ""));
        if (g.empty()) {
            ResGroups::Group one;
            one.items = ResGroups::FromList(Config::Value("overlay", "res_items", "fps,cpu,ram,gpu"));
            one.x = std::atoi(Config::Value("overlay", "x", "-1").c_str());
            one.y = std::atoi(Config::Value("overlay", "y", "-1").c_str());
            one.pos = std::atoi(Config::Value("overlay", "res_pos", "0").c_str());
            g.push_back(one);
        }
        return g;
    }
    void StoreGroups(std::vector<ResGroups::Group> g) {
        std::erase_if(g, [](const ResGroups::Group& x) { return x.items.empty(); });
        if (g.empty()) { ResGroups::Group one; one.items = "cpu"; g.push_back(one); }
        Config::SetValue("overlay", "res_groups", ResGroups::Serialize(g));
        Overlay::Reload();
    }
    const std::pair<const char*, const char*> kResKeys[] = { { "fps", "FPS" }, { "cpu", "Процессор" }, { "ram", "Память" }, { "gpu", "Видеокарта" }, { "disk", "Диск" }, { "net", "Сеть" }, { "frame", "Время кадра" } };
    const char* ResName(const std::string& key) { for (const auto& [k, n] : kResKeys) if (key == k) return n; return key.c_str(); }
    void DrawResItems(float w) {
        auto groups = LoadGroups();
        bool changed = false;
        float used = 0;
        for (size_t i = 0; i < std::size(kResKeys); ++i) {
            bool on = false;
            for (const auto& g : groups) on = on || ResGroups::Has(g.items, kResKeys[i].first);
            const float iw = ImGui::CalcTextSize(Lang::Tr(kResKeys[i].second), nullptr, true).x + Px(40);
            if (i > 0 && used + Px(14) + iw <= w) { ImGui::SameLine(0, Px(14)); used += Px(14) + iw; } else used = iw; // не влезло — на новую строку
            if (Widgets::Check(kResKeys[i].second, &on)) {
                changed = true;
                if (on) groups[0].items += (groups[0].items.empty() ? "" : "+") + std::string(kResKeys[i].first);
                else for (auto& g : groups) g.items = ResGroups::Remove(g.items, kResKeys[i].first);
            }
        }
        if (changed) StoreGroups(groups);
        static bool s_asked = false;
        const Fps::State fpsState = Fps::Peek().state;
        bool fpsOn = false;
        for (const auto& g : groups) fpsOn = fpsOn || ResGroups::Has(g.items, "fps");
        if (fpsOn && (fpsState == Fps::State::NeedRights || fpsState == Fps::State::Approx) && !s_asked) {
            ImGui::TextDisabled("%s", Lang::Tr("Сейчас FPS примерный (≈): сколько кадров Windows выводит на экран. Для точного — разрешить один раз:"));
            if (ImGui::Button(Lang::Tr("Разрешить точный FPS"))) s_asked = Fps::AllowExact();
        } else if (s_asked) ImGui::TextDisabled("%s", Lang::Tr("Готово — перезайди в Windows (выйти и войти), и FPS станет точным."));
    }
    // Блоки: слева предпоказ, справа его настройки (цвет, место, экран, «отделить»/«соединить»); у первого ещё — что показывать, размер, прозрачность
    // строка внутри блока «Окно нагрузки»: подпись слева, управление справа, тонкая линия сверху — как остальные настройки
    float ResRow(const char* label, float w, bool line = true) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (line) ImGui::GetWindowDrawList()->AddLine(ImVec2(at.x, at.y + Px(4)), ImVec2(at.x + w, at.y + Px(4)), Theme::Overlay(14), Px(1));
        ImGui::Dummy(ImVec2(0, Px(line ? 10 : 2)));
        const float labelW = std::min(Px(150), w * 0.34f);
        const float fs = Px(13.5f);
        const ImVec2 c = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddText(Theme::semibold, fs, ImVec2(c.x, c.y + (Px(34) - fs) * 0.5f), Theme::kInkSoft, Lang::Tr(label));
        ImGui::Dummy(ImVec2(labelW, Px(34)));
        ImGui::SameLine(0, 0);
        return w - labelW;
    }
    // кружки цвета: первый — «как тема» / «обычные»
    bool ResSwatches(const char* id, std::string& value, const char* const hexes[], int count, unsigned first) {
        bool changed = false;
        const float r = Px(11), step = Px(30);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        bool ok = false;
        const unsigned cur = ResGroups::HexColor(value, ok);
        ImGui::PushID(id);
        for (int i = 0; i < count; ++i) {
            unsigned hex = first;
            if (i > 0) { bool k2 = false; hex = ResGroups::HexColor(hexes[i], k2); }
            const ImU32 col = IM_COL32((hex >> 16) & 255, (hex >> 8) & 255, hex & 255, 255);
            const bool sel = i == 0 ? !ok : (ok && cur == hex);
            ImGui::PushID(i);
            if (Widgets::Swatch("##sw", ImVec2(at.x + r + Px(2) + step * i, at.y + Px(17)), r, col, sel)) { value = i == 0 ? std::string() : std::string(hexes[i]); changed = true; }
            ImGui::PopID();
        }
        ImGui::PopID();
        ImGui::Dummy(ImVec2(step * count, Px(34)));
        return changed;
    }
    void DrawResGroups(ImDrawList* dl, float w) {
        auto groups = LoadGroups();
        const bool on = Config::Value("overlay", "res", "0") == "1";
        const int monitors = std::max(1, GetSystemMetrics(SM_CMONITORS));
        static const char* kPlaces[] = { "куда перетащишь мышкой", "сверху слева", "сверху по центру", "сверху справа", "снизу слева", "снизу справа" };
        static const char* kColors[] = { "", "9B7BFF", "5B9BFF", "4FD1B5", "FF8FB8", "FFB454", "EDEDF2" };
        static const char* kValues[] = { "", "D9D9E3", "9B7BFF", "4FD1B5", "FFB454" };
        const float rw = w;
        bool changed = false;
        for (size_t gi = 0; gi < groups.size() && !changed; ++gi) {
            ImGui::PushID(static_cast<int>(gi));
            bool ok = false;
            const unsigned hex = ResGroups::HexColor(groups[gi].color, ok);
            const Theme::Color color = ok ? Theme::Color{ static_cast<float>((hex >> 16) & 255), static_cast<float>((hex >> 8) & 255), static_cast<float>(hex & 255) } : Theme::Accent();
            if (groups.size() > 1) { // подпись блока — только когда их несколько
                const float fs = Px(12);
                ImGui::GetWindowDrawList()->AddText(Theme::semibold, fs, ImGui::GetCursorScreenPos(), Theme::kInkMuted, (std::string(Lang::Tr("Блок")) + " " + std::to_string(gi + 1)).c_str());
                ImGui::Dummy(ImVec2(0, fs + Px(6)));
            }
            { // предпоказ (бледный, пока окно выключено)
                std::string list = groups[gi].items; for (char& c : list) if (c == '+') c = ',';
                ImGui::BeginGroup();
                ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (on ? 1.0f : 0.55f));
                DrawGamePreview(dl, ImGui::GetCursorScreenPos(), list, color);
                ImGui::PopStyleVar();
                ImGui::EndGroup();
                if (ImGui::IsItemHovered())
                    Widgets::Tooltip("%s", Lang::Tr("Предпоказ. На экране: зажми название показателя и тяни — он оторвётся в своё окошко; зажми в другом месте — едет весь блок"));
            }
            ResGroups::Group& g = groups[gi];
            const unsigned acc = (static_cast<unsigned>(Theme::Accent().r) << 16) | (static_cast<unsigned>(Theme::Accent().g) << 8) | static_cast<unsigned>(Theme::Accent().b);
            ResRow("Цвет подписей", rw, false);
            if (ResSwatches("c", g.color, kColors, IM_ARRAYSIZE(kColors), acc)) changed = true;
            ResRow("Цвет цифр", rw);
            if (ResSwatches("v", g.values, kValues, IM_ARRAYSIZE(kValues), 0xFFFFFF)) changed = true;
            const float cw = ResRow("Где на экране", rw);
            const float comboW = std::min(Px(220), monitors > 1 ? (cw - Px(8)) / 2 : cw);
            int place = std::clamp(g.pos, 0, 5);
            if (Widgets::Combo("##place", &place, kPlaces, 6, comboW)) { g.pos = place; changed = true; }
            if (monitors > 1) {
                ImGui::SameLine(0, Px(8));
                std::vector<std::string> names; std::vector<const char*> ptr;
                for (int m = 0; m < monitors; ++m) names.push_back(m == 0 ? Lang::Tr("основной экран") : std::string(Lang::Tr("экран")) + " " + std::to_string(m + 1));
                for (auto& n : names) ptr.push_back(n.c_str());
                int mon = std::clamp(g.monitor, 0, monitors - 1);
                if (Widgets::Combo("##monitor", &mon, ptr.data(), monitors, comboW)) { g.monitor = mon; if (g.pos == 0) g.pos = 3; changed = true; }
            }
            const auto keys = ResGroups::Split(g.items, '+');
            if (keys.size() > 1 && !changed) { // нажми — показатель уедет в своё окошко
                ResRow("В своё окно", rw);
                ImGui::BeginGroup();
                for (size_t n = 0; n < keys.size() && !changed; ++n) {
                    if (n) ImGui::SameLine(0, Px(6));
                    if (Widgets::Radio((std::string(Lang::Tr(ResName(keys[n]))) + "  \xE2\x86\x97##split" + keys[n]).c_str(), false)) {
                        ResGroups::Group part = g; part.items = keys[n]; part.x = part.y = -1; part.pos = 0;
                        g.items = ResGroups::Remove(g.items, keys[n].c_str());
                        groups.push_back(part); changed = true; // g дальше не трогаем: вектор мог переехать
                    }
                }
                ImGui::EndGroup();
            }
            if (!changed && gi > 0) {
                ResRow("Объединить", rw);
                if (Widgets::Radio("соединить с блоком 1", false)) { groups[0].items += "+" + groups[gi].items; groups[gi].items.clear(); changed = true; }
            }
            if (gi == 0 && !changed) { // общее для окна нагрузки
                static const char* kDetail[] = { "Базовый", "Стандартный", "Подробный" };
                static const char* kSets[] = { "fps", "fps+gpu+cpu+ram", "fps+gpu+cpu+ram+disk+net" };
                const int detail = std::clamp(std::atoi(Config::Value("overlay", "res_detail", "1").c_str()), 0, 2);
                ResRow("Вид", rw);
                if (const int d = SegInline("##resDetail", kDetail, 3, detail); d >= 0) { Config::SetValue("overlay", "res_detail", std::to_string(d)); groups[0].items = kSets[d]; changed = true; }
                const bool inRow = Config::Value("overlay", "res_row", "0") == "1";
                ResRow("Показатели", rw);
                static const char* kRowNames[] = { "в столбик", "в строчку" };
                if (const int r = SegInline("##resRow", kRowNames, 2, inRow ? 1 : 0); r >= 0) { Config::SetValue("overlay", "res_row", r ? "1" : "0"); Overlay::Reload(); }
                const float iw = ResRow("Что показывать", rw);
                ImGui::BeginGroup(); DrawResItems(iw); ImGui::EndGroup();
                const float sw = ResRow("Размер", rw);
                DrawResScale(std::min(sw, Px(320)));
                const float ow = ResRow("Прозрачность", rw);
                DrawResOpacity(std::min(ow, Px(320)));
            }
            ImGui::PopID();
            ImGui::Dummy(ImVec2(0, Px(14)));
        }
        if (changed) StoreGroups(groups);
    }
    void DrawResPos(float w) {
        static const char* kNames[] = { "куда перетащишь мышкой", "сверху слева", "сверху по центру", "сверху справа", "снизу слева", "снизу справа" };
        int current = std::clamp(std::atoi(Config::Value("overlay", "res_pos", "0").c_str()), 0, 5);
        if (Widgets::Combo("##resPos", &current, kNames, 6, ControlWidth(w))) { Config::SetValue("overlay", "res_pos", std::to_string(current)); Overlay::Reload(); }
    }
    void DrawResScale(float w) {
        static int s_value = -1;
        if (s_value < 0) s_value = std::clamp(std::atoi(Config::Value("overlay", "res_scale", "100").c_str()), 70, 160);
        if (Widgets::Slider("##resScale", &s_value, 70, 160, "%d%%", ControlWidth(w))) { Config::SetValue("overlay", "res_scale", std::to_string(s_value)); Overlay::Reload(); }
    }
    void DrawGamePreview(ImDrawList* dl, ImVec2 p, const std::string& list, const Theme::Color& color) {
        const float k = std::clamp(std::atoi(Config::Value("overlay", "res_scale", "100").c_str()), 70, 160) / 100.0f;
        const int detail = std::clamp(std::atoi(Config::Value("overlay", "res_detail", "1").c_str()), 0, 2);
        const bool inRow = Config::Value("overlay", "res_row", "0") == "1";
        const float opacity = std::clamp(std::atoi(Config::Value("overlay", "opacity", "85").c_str()), 20, 100) / 100.0f;
        const auto lines = ResLines::Build(ResLines::Mask(list), detail, SystemMonitor::Snapshot(), Fps::Peek());
        ImFont* f = Theme::semibold;
        const float fl = f->LegacySize * 0.80f * k, fv = f->LegacySize * 0.92f * k, fs = f->LegacySize * 0.76f * k, fb = f->LegacySize * 1.75f * k;
        auto tw = [&](float size, const std::string& s) { return s.empty() ? 0.0f : f->CalcTextSizeA(size, FLT_MAX, 0, s.c_str()).x; };
        const float pad = Px(8) * k, rowH = Px(19) * k, bigH = Px(34) * k;
        float labelW = 0;
        for (const auto& l : lines) if (!l.big) labelW = std::max(labelW, tw(fl, l.label));
        const ImU32 accent = color.Mix({ 255, 255, 255 }, 0.25f).WithAlpha(1.0f), white = IM_COL32(255, 255, 255, 255),
                    hot = IM_COL32(255, 110, 110, 255), soft = IM_COL32(185, 192, 204, 255);
        // два прохода: сперва меряем, потом рисуем на «кадре игры» с подложкой
        float W = 0, H = 0;
        for (int pass = 0; pass < 2; ++pass) {
            const bool draw = pass == 1;
            const ImVec2 o(p.x + Px(10), p.y + Px(10));
            if (draw) {
                dl->AddRectFilled(p, ImVec2(p.x + W + Px(20), p.y + H + Px(20)), IM_COL32(27, 34, 48, 255), Px(10)); // «кадр игры»
                dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), IM_COL32(8, 10, 14, static_cast<int>(std::min(200.0f, opacity * 200.0f))), Px(6) * k);
            }
            float x = pad, y = Px(5) * k, right = 0, lineH = 0;
            auto text = [&](float size, float tx, float ty, ImU32 c, const std::string& s) {
                if (!draw || s.empty()) return;
                dl->AddText(f, size, ImVec2(o.x + tx + 1, o.y + ty + 1), IM_COL32(0, 0, 0, 150), s.c_str());
                dl->AddText(f, size, ImVec2(o.x + tx, o.y + ty), c, s.c_str());
            };
            for (const auto& l : lines) {
                const ImU32 vc = l.muted ? soft : l.hot ? hot : white;
                const float h = l.big ? bigH : rowH;
                float cx = x;
                if (l.big) {
                    text(fb, cx, y - Px(2) * k, vc, l.value); cx += tw(fb, l.value) + Px(5) * k;
                    text(fl, cx, y + Px(14) * k, accent, l.label); cx += tw(fl, l.label);
                } else {
                    text(fl, cx, y + Px(2) * k, accent, l.label);
                    cx += (inRow ? tw(fl, l.label) : labelW) + Px(7) * k;
                    text(fv, cx, y, vc, l.value); cx += tw(fv, l.value);
                    if (!l.sub.empty()) { cx += Px(5) * k; text(fs, cx, y + Px(2.5f) * k, soft, l.sub); cx += tw(fs, l.sub); }
                }
                right = std::max(right, cx);
                if (inRow) { x = cx + Px(16) * k; lineH = std::max(lineH, h); }
                else y += h;
            }
            W = right + pad;
            H = (inRow ? y + lineH : y) + Px(5) * k;
        }
        ImGui::Dummy(ImVec2(W + Px(20), H + Px(20)));
    }
    void DrawResPanel(float w) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        // включатель и «закрепить» — одной строкой
        ResRow("Показывать", w, false); DrawResOn(0);
        ResRow("Клики сквозь окно", w); DrawResPin(0);
        ImGui::Dummy(ImVec2(0, Px(10)));
        DrawResGroups(dl, w); // как двигать блоки на экране — подсказкой у предпоказа, а не текстом на странице
    }
    void DrawFontFace(float w) {
        std::vector<const char*> names;
        for (int i = 0; i < Theme::FontCount(); ++i) names.push_back(Theme::FontName(i));
        const int current = Theme::FontIndex();
        if (Widgets::BeginCombo("##fontFace", names[current], ControlWidth(w))) {
            for (int i = 0; i < Theme::FontCount(); ++i) // каждый шрифт написан сам собой
                if (Widgets::ComboItem(names[i], i == current, Theme::FontPreview(i))) Theme::SetFont(i, Theme::FontScale());
            Widgets::EndCombo();
        }
    }
    void DrawFontSize(float w) {
        static int s_scale = -1;
        if (s_scale < 0) s_scale = Theme::FontScale();
        Widgets::Slider("##fontSize", &s_scale, 80, 120, "%d%%", ControlWidth(w));
        if (ImGui::IsItemDeactivatedAfterEdit()) Theme::SetFont(Theme::FontIndex(), s_scale); // шрифты грузим, когда ползунок отпустили
    }
    void DrawAiPreload(float) { IniToggle("##aiPreload", "ai", "preload", "0", [] {}); }
    void DrawGameMode(float w) {
        static const char* kNames[] = { "выгружать", "отвечать с процессора", "ничего не менять" };
        const char* fallback = Config::Value("ai", "game_unload", "1") == "1" ? "1" : "2";
        int current = std::clamp(AiCached("game_mode", fallback), 0, 2);
        if (Widgets::Combo("##gameMode", &current, kNames, 3, ControlWidth(w))) {
            Config::SetValue("ai", "game_mode", std::to_string(current));
            AiCached("game_mode", fallback) = current;
        }
    }
    void DrawWidgetsOn(float) { IniToggle("##widgetsOn", "widgets", "show", "1", [] {}); }
    void DrawWidgetsLayout(float) {
        const bool chips = Config::Value("widgets", "layout", "chips") != "cards";
        static const char* kLayouts[] = { "таблетки внизу", "карточки по бокам" };
        if (const int i = SegInline("##widgetsLayout", kLayouts, 2, chips ? 0 : 1); i >= 0) Config::SetValue("widgets", "layout", i ? "cards" : "chips");
    }
    void DrawClockWidget(float) { IniToggle("##clockW", "widgets", "clock", "1", [] {}); }
    void DrawNotesWidget(float) { IniToggle("##notesW", "widgets", "notes", "0", [] {}); }
    void DrawCalendarWidget(float) { IniToggle("##calendarW", "widgets", "calendar", "0", [] {}); }
    void DrawSystemWidget(float) { IniToggle("##systemW", "widgets", "system", "1", [] {}); }
    void DrawRatesWidget(float) { IniToggle("##ratesWidget", "rates", "widget", "1", Rates::Reload); }
    void DrawRatesCurrency(float w) {
        static const char* kCodes[] = { "auto", "UZS", "RUB", "KZT", "BYN", "KGS", "TJS", "UAH", "AZN", "AMD", "GEL", "TRY", "NOK", "EUR", "USD" };
        static const char* kNames[] = { "по городу из настроек", "UZS — сум", "RUB — рубль", "KZT — тенге", "BYN — белорусский рубль", "KGS — сом", "TJS — сомони", "UAH — гривна",
                                        "AZN — манат", "AMD — драм", "GEL — лари", "TRY — лира", "NOK — норвежская крона", "EUR — евро", "USD — доллар" };
        static int s_current = -1;
        if (s_current < 0) {
            s_current = 0;
            const std::string now = Config::Value("rates", "currency", "auto");
            for (int i = 0; i < IM_ARRAYSIZE(kCodes); ++i) if (now == kCodes[i]) s_current = i;
        }
        if (Widgets::Combo("##ratesCurrency", &s_current, kNames, IM_ARRAYSIZE(kNames), ControlWidth(w))) {
            Config::SetValue("rates", "currency", kCodes[s_current]);
            Rates::Reload();
        }
    }
    void DrawAiApply(float) {
        if (ImGui::Button("перезапустить нейросеть")) Ai::Restart();
        ImGui::SameLine();
        if (ImGui::Button("всё по умолчанию")) ImGui::OpenPopup("##confirmAiReset");
        if (Confirm("##confirmAiReset", "Все настройки нейросети вернутся как при установке, и она перезапустится.", "вернуть", false, false)) {
            Ai::ResetTuning();
            Ai::Restart();
        }
    }

    bool g_openTelegram = false, g_openDiscord = false, g_openPhone = false, g_guideTelegram = false, g_guideDiscord = false;

    // Стрелочка раскрытия меню пункта
    void Chevron(const char* id, bool* open) {
        const float size = ImGui::GetFrameHeight();
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::PushID(id);
        if (ImGui::InvisibleButton("##arrow", ImVec2(size, size))) *open = !*open;
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 c(at.x + size * 0.5f, at.y + size * 0.5f);
        dl->AddCircleFilled(c, size * 0.5f, Theme::Overlay(hovered ? 26 : 12), 28);
        const float r = Px(5), lift = *open ? Px(2) : -Px(2);
        const ImVec2 points[3] = { ImVec2(c.x - r, c.y + lift), ImVec2(c.x, c.y - lift), ImVec2(c.x + r, c.y + lift) };
        dl->AddPolyline(points, 3, Theme::kInk, 0, Px(1.8f));
    }

    void GuideButton(const char* id, bool* shown) {
        ImGui::PushID(id);
        if (ImGui::Button(*shown ? "скрыть инструкцию" : "показать как это сделать")) *shown = !*shown;
        ImGui::PopID();
        ImGui::SameLine();
    }

    void DrawTelegramExpand(float w) {
        DrawTelegram(w);
        ImGui::SameLine();
        if (g_openTelegram) GuideButton("tgGuide", &g_guideTelegram);
        Chevron("tg", &g_openTelegram);
    }
    void DrawDiscordExpand(float w) {
        DrawDiscord(w);
        ImGui::SameLine();
        Chevron("ds", &g_openDiscord);
    }
    void DrawPhoneControl(float) {
        const bool online = RemoteDesktop::PhoneOnline();
        ImGui::TextDisabled("%s", online ? "телефон на связи" : "телефон не отвечает: включи на нём защиту");
        const auto task = [](const char* label, Widgets::Icon icon, Widgets::ActionStyle style, bool sameLine, const char* name) {
            if (Widgets::Action(label, icon, style, sameLine)) RemoteDesktop::PhoneTask(name);
        };
        ImGui::Dummy(ImVec2(0, Px(2)));
        task("заблокировать", Widgets::Icon::Lock, Widgets::ActionStyle::Normal, false, "lock");
        task("где телефон", Widgets::Icon::Search, Widgets::ActionStyle::Normal, true, "locate");
        task("сирена", Widgets::Icon::Wave, Widgets::ActionStyle::Danger, true, "siren");
        task("выключить сирену", Widgets::Icon::Stop, Widgets::ActionStyle::Normal, true, "siren_off");
        const std::string reports = RemoteDesktop::PhoneReports(), place = RemoteDesktop::PhoneLastPlace();
        if (!reports.empty()) ImGui::TextDisabled("%s", reports.c_str());
        if (!place.empty() && Widgets::Action("показать на карте", Widgets::Icon::Home)) ShellExecuteW(nullptr, L"open", Text::ToWide("https://www.google.com/maps?q=" + place).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    // Вход как «Войти с Google»: одна кнопка, Telegram сам спросит «Войти?», на компьютере ничего вводить не нужно
    void DrawTelegramAccount(float) {
        static std::string s_seen = "?";
        const std::string account = TelegramLogin::Account();
        if (account != s_seen) { s_seen = account; Copy(g_owner, Config::Value("telegram", "owner", "")); } // «Кому можно» поменялся
        const TelegramLogin::State state = TelegramLogin::Current();
        if (state.phase == TelegramLogin::Phase::Waiting || state.phase == TelegramLogin::Phase::Checking) {
            ImGui::TextDisabled("%s", Lang::Tr(state.phase == TelegramLogin::Phase::Waiting ? "Подтверди вход в открывшемся окне Telegram…" : "Проверяю вход…"));
            if (state.phase == TelegramLogin::Phase::Waiting && Widgets::Action("отменить вход", Icon::Close)) TelegramLogin::Cancel();
            return;
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (!account.empty()) { // вошли: кружок с первой буквой имени, имя и «Выйти»
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float d = Px(30);
            if (void* avatar = TelegramLogin::Avatar()) { // аватар Telegram, если скачался
                dl->AddImageRounded(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(avatar))), p, ImVec2(p.x + d, p.y + d),
                                    ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, d * 0.5f);
            } else {
                Theme::FillG(dl, p, ImVec2(p.x + d, p.y + d), d * 0.5f, 1.0f, false);
                std::wstring first = Text::ToWide(account).substr(0, 1);
                if (!first.empty()) CharUpperBuffW(first.data(), 1);
                const std::string letter = Text::ToUtf8(first);
                const float ls = Px(15);
                const ImVec2 lt = Theme::semibold->CalcTextSizeA(ls, FLT_MAX, 0.0f, letter.c_str());
                dl->AddText(Theme::semibold, ls, ImVec2(p.x + (d - lt.x) * 0.5f, p.y + (d - lt.y) * 0.5f), IM_COL32(251, 250, 255, 255), letter.c_str());
            }
            const ImVec2 nt = Theme::body->CalcTextSizeA(Px(15), FLT_MAX, 0.0f, account.c_str());
            dl->AddText(Theme::body, Px(15), ImVec2(p.x + d + Px(10), p.y + (d - nt.y) * 0.5f), Theme::kInk, account.c_str());
            ImGui::Dummy(ImVec2(d + Px(10) + nt.x, d));
            if (Widgets::Action("Выйти", Icon::Close, Widgets::ActionStyle::Normal, true)) TelegramLogin::SignOut();
            return;
        }
        if (!TelegramLogin::Available()) { ImGui::TextDisabled("%s", Lang::Tr("Вход через Telegram скоро появится.")); return; } // сервер входа не задан (свой форк)
        { // кнопка как «Войти через Google»: значок Telegram и подпись на фирменном цвете
            const char* label = Lang::Tr("Войти через Telegram");
            const float fs = Px(15), ic = Px(20), padX = Px(14), gap = Px(10);
            const ImVec2 ts = Theme::semibold->CalcTextSizeA(fs, FLT_MAX, 0.0f, label);
            const ImVec2 p = ImGui::GetCursorScreenPos(), size(padX * 2 + ic + gap + ts.x, Px(40));
            const bool clicked = ImGui::InvisibleButton("##tgLogin", size);
            const bool hover = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
            if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const ImVec2 b(p.x + size.x, p.y + size.y);
            // фирменный цвет Telegram (#2AABEE), белые значок и подпись
            const Theme::Color tg{ 42, 171, 238 };
            dl->AddRectFilled(p, b, tg.Mix(held ? Theme::Color{ 0, 0, 0 } : Theme::Color{ 255, 255, 255 }, held ? 0.12f : hover ? 0.10f : 0.0f).WithAlpha(1.0f), Px(12));
            const ImVec2 ip(p.x + padX, p.y + (size.y - ic) * 0.5f);
            Widgets::DrawIcon(dl, Icon::Plane, ImVec2(ip.x + ic * 0.5f, ip.y + ic * 0.5f), ic * 0.8f, IM_COL32(255, 255, 255, 255));
            dl->AddText(Theme::semibold, fs, ImVec2(ip.x + ic + gap, p.y + (size.y - ts.y) * 0.5f), IM_COL32(255, 255, 255, 255), label);
            if (clicked) TelegramLogin::Begin();
        }
        if (state.phase == TelegramLogin::Phase::Failed && !state.message.empty()) ImGui::TextDisabled("%s", Lang::Tr(state.message.c_str()));
    }

    void DrawPhoneExpand(float w) {
        Chevron("phone", &g_openPhone);
        if (g_openPhone) DrawPhoneLink(w);
    }
    void DrawRecommended(float width);
    void DrawAbout(float width);
    void DrawLearnGuide(float width);
    void DrawCustomVoice(float width);
    template <int Guide> void DrawGuide(float width);
    void DrawTourAgain(float);
    void DrawModelStore(float width);
    void DrawSpeechStore(float width);
    enum { GuideTelegram = 100, GuideDiscord = 101 };

    struct Item { Section section; const char* title; const char* hint; void (*draw)(float width); bool inlineControl = false; };
    const Item kItems[] = {
        { General, "Обучение", "Ещё раз покажу по шагам, что и где находится.", DrawTourAgain },
        { General, "Язык", "Интерфейс, распознавание и озвучка.", DrawLanguage },
        { General, "Имя помощницы", "Так она отзывается на голос и подписывается в окне, Discord и телеграме. Склоняю сама: «Лиза» → «с Лизой».", DrawAssistant },
        { General, "Как тебя зовут", "Так Аня пишет твоё имя на экране и в разговоре.", DrawName },
        { General, "Обращаться ко мне", "В каком роде Аня говорит о тебе: «ты сделала», «ты сделал» или без рода («получилось»).", DrawUserGender },
        { General, "Как произносить имя вслух", "Ник не всегда читается красиво: например, «Sasha_07» можно произносить как «Саша».", DrawSpokenName },
        { General, "Запускать вместе с Windows", "Аня тихо стартует в трее, когда включаешь компьютер.", DrawAutostart, true },
        { General, "Фоновый режим", "Крестик не закрывает программу, а прячет её к часам. Она продолжает слушать и почти не нагружает компьютер. Открыть — нажать на значок, выйти — правой кнопкой по нему.", DrawTray, true },
        { General, "Запускать сразу в фоне", "Программа стартует без окна и ждёт, когда её позовут. Нужен включённый фоновый режим.", DrawStartHidden, true },
        { General, "Поисковик", "Куда Аня отправляет «найди …», «загугли …» и «найди в интернете …».", DrawSearchEngine },
        { General, "Поиск файлов", "Как выполнять «найди файл …»: своим поиском ZAVIRIA, через Windows или через Everything.", DrawFileSearch },
        { General, "Контроль памяти", "Если занято больше заданной доли памяти, у программ (кроме игр на весь экран и окна впереди) лишнее выгружается на диск. "
                                      "Показатель памяти падает до порога; выгруженная программа при возврате может секунду подтормозить.", DrawMemCap },
        { General, "Управление процессами", "Простое — Аня следит только за обычными программами. Глубокое — Windows один раз спросит разрешения, и Аня станет главнее остальных программ: когда процессор или память долго заняты выше порога, она притормозит самые прожорливые фоновые. Окно впереди, звук, системные процессы и белый список режима экономии не трогает. Нагрузка спала — всё вернётся само.", DrawProcessMode },
        { General, "Анимировать в неактивном окне", "Выключено — пока ты в другом окне, фон замирает и видеокарта отдыхает. "
                                                     "Когда я слушаю или говорю, всё оживает само.", DrawAnimateInactive, true },
        { General, "Как это работает", "Нажми на ссылку — перейду к настройке и подсвечу её.", DrawLearnGuide },
        { General, "Общие простыми словами", "Как устроен этот раздел.", DrawGuide<General> },
        { General, "Поиск простыми словами", "Как просить её что-то найти.", DrawGuide<SearchSection> },
        { General, "Система простыми словами", "Если что-то пошло не так.", DrawGuide<SystemSection> },
        { General, "Обновления простыми словами", "Как обновиться.", DrawGuide<Updates> },
        // синхронизация с телефоном пока в разработке: вместо установки и привязки — одна строка-заглушка
        { PhoneSync, "Связь с телефоном", "Приложение ZAVIRIA для телефона и синхронизация скоро появятся. Пока подключить телефон нельзя.", DrawSyncSoon },
        { SecurityLink, "Аккаунт Telegram", "Нажми кнопку и подтверди вход в Telegram. Больше ничего делать не нужно.", DrawTelegramAccount },
        { SecurityLink, "Телеграм-бот", "Управляй компьютером с телефона: снимок экрана, «реши с экрана», громкость, блокировка, "
                                       "«выключить, но остаться на связи».", DrawTelegramExpand, true },
        { SecurityLink, "Токен бота", "Выдаёт @BotFather. Никому не показывай — с ним можно управлять ботом.", DrawTelegramToken },
        { SecurityLink, "Кому можно", "Один ID или несколько через запятую. У каждого будет полное управление компьютером, всем остальным бот откажет.", DrawTelegramOwner },
        { SecurityLink, "Код для опасных команд", "Выключение, рабочий стол, снимок экрана и свободные команды боту будут требовать код из Google Authenticator. Код действует 15 минут.", DrawTwoFactor },
        { SecurityLink, "Уведомления в телеграме", "Сообщения, которые бот шлёт сам: запуск, свежая кнопка пульта, блокировка компьютера. Выключено — бот пишет только в ответ.", DrawGreet, true },
        { SecurityLink, "Пульт в телеграме", "Приложение в меню бота: быстрые команды, запуск программ и удалённый рабочий стол. Вход только для владельца. "
                                            "Пока включено, работает защищённый туннель cloudflared.", DrawRemoteDesktop, true },
        { SecurityLink, "Снимки экрана", "Разрешить боту и нейросети снимать экран по запросу с телефона.", DrawPrivacyScreen, true },
        { SecurityLink, "Блокировать при «Выключить»", "Надёжнее, но тогда «☀ Включить» покажет экран блокировки — пароль придётся вводить "
                                                     "за компьютером: снять блокировку с телефона Windows не даёт.", DrawLockOnStandby, true },
        { SecurityLink, "Показывать активность в Discord", "В профиле Discord: «Играет в ZAVIRIA», а когда играет музыка или видео — «Слушает» или «Смотрит». Ничего вводить не нужно.", DrawDiscordExpand, true },
        { SecurityLink, "Своё приложение Discord", "Не обязательно: ZAVIRIA уже встроена и показывается сразу. Нужно, только если хочешь своё название и картинку — "
                                                  "вставь Application ID своего приложения с discord.com/developers. Пусто — встроенное.", DrawDiscordApp },
        { SecurityLink, "Показывать музыку", "«Слушает: трек — исполнитель» из Яндекс Музыки, Spotify и других плееров.", DrawDiscordMusic, true },
        { SecurityLink, "Показывать видео", "«Смотрит: название видео» из браузера (YouTube).", DrawDiscordVideo, true },
        { SecurityLink, "Телеграм: по шагам", "Сделаешь один раз за пару минут. Иди по порядку.", DrawGuide<GuideTelegram> },
        { SecurityLink, "Приватность простыми словами", "Что и куда уходит.", DrawGuide<Privacy> },
        { AiVoice, "Характер", "Как Аня разговаривает. Можно написать свой характер.", DrawPersonality },
        { AiVoice, "Можно материться", "Аня может ругаться матом — по-дружески и к месту. Выключено — говорит без грубых слов.", DrawSwear },
        { AiVoice, "Свои указания", "Добавляются к системному промпту: как отвечать, о чём помнить.", DrawExtraPrompt },
        { AiVoice, "Что помнить обо мне", "Интересы, привычки, как к тебе обращаться. Нейросеть учитывает это в каждом ответе.", DrawAboutMe },
        { AiVoice, "Скачать нейросеть", "Выбери подходящую и нажми «скачать». Всё остальное программа сделает сама.", DrawModelStore },
        { AiVoice, "Нейросеть", "Модель .gguf для домашки и сложных вопросов. Работает прямо на компьютере.", DrawModel },
        { AiVoice, "Профиль ответов", "Стандарт, Быстро, Умно, Креативно или Свой. Меняется сразу и с пульта на телефоне.", DrawAiProfile },
        { AiVoice, "Отвечать через облако", "Нейросеть в интернете по ключу API", DrawCloudOn, true },
        { AiVoice, "Адрес API", "Сервис, совместимый с OpenAI", DrawCloudUrl },
        { AiVoice, "Ключ API", "Хранится зашифрованным, как токен бота", DrawCloudKey },
        { AiVoice, "Модель в облаке", "Например, gpt-4o-mini или deepseek-chat", DrawCloudModel },
        { AiVoice, "Проверить облако", "Подошли ли адрес, ключ и модель", DrawCloudCheck },
        { AiVoice, "Модель распознавания", "Быстрая подходит почти всем. Остальные можно скачать здесь же.", DrawSpeechStore },
        { AiVoice, "Сама определять язык", "Говори по-русски или по-английски — Аня поймёт язык каждой фразы и ответит на нём. Выключи — будет слушать только на языке программы.", DrawAutoLang, true },
        { AiVoice, "Голос", "Silero звучит живее всех, Supertonic и голоса Windows — запасные.", DrawVoice },
        { AiVoice, "Свой голос", "Можно поставить голос, который скачаешь сам. Три шага.", DrawCustomVoice },
        { AiVoice, "Скорость речи", "Насколько быстро она говорит.", DrawRate },
        { AiVoice, "Пауза — конец фразы", "Меньше — отвечает быстрее, но может обрезать фразу на паузе.", DrawSilence },
        { AiVoice, "Реакция на кашель и чих", "«Будь здоров!» на чих и «Всё в порядке? Не заболел?» на кашель.", DrawBodySounds, true },
        { AiVoice, "Высота нейроголоса", "0 — естественно, без обработки.", DrawNeuralPitch },
        { AiVoice, "Высота голосов Windows", "Только для голосов Windows.", DrawPitch },
        { AiVoice, "Освобождать видеокарту", "Если долго не спрашиваешь — нейросеть выгружается, и видеокарта свободна для игр. "
                                               "Первый ответ после этого — на 5–15 секунд дольше.", DrawAiIdle },
        { AiVoice, "Голос простыми словами", "Как поменять то, как она говорит.", DrawGuide<VoiceSection> },
        { AiVoice, "Распознавание простыми словами", "Если она тебя плохо слышит.", DrawGuide<Hearing> },
        { AiVoice, "Интеллект простыми словами", "Что менять, а что лучше не трогать.", DrawGuide<AiSection> },
        { OverlayPage, "Островок Ани у края экрана", "Островок, прилипший к краю экрана. Подведи к нему мышку — раскроется: музыка, полка для файлов и другое. Сам выдвигается, когда Аня слушает, думает и отвечает. Фокус не забирает.", DrawNotchOn, true },
        { OverlayPage, "Перевод области экрана", "Нажми сочетание, выдели мышкой текст на экране — рядом появится перевод. Щёлкни по переводу, чтобы скопировать.", DrawTranslateOn, true },
        { OverlayPage, "Сочетание для перевода", "Клавиши, которые начинают выделение.", DrawTranslateKey },
        { OverlayPage, "Переводить на", "Язык, на который переводить текст с экрана.", DrawTranslateLang },
        { OverlayPage, "Как переводить", "Быстро — встроенный переводчик (русский и английский), меньше секунды. Нейросетью — точнее и любые языки, но дольше.", DrawTranslateEngine },
        { OverlayPage, "Поиск по выделению", "Нажми сочетание и выдели мышкой область экрана — рядом откроется окошко: что это, точные и похожие результаты поиска и строка для вопроса. "
                                             "С нейросетью отвечает она, без неё — текст с картинки ищется в интернете.", DrawSearchOn, true },
        { OverlayPage, "Сочетание для поиска", "Клавиши, которые начинают выделение для поиска.", DrawSearchKey },
        { OverlayPage, "Круговое меню", "Зажми среднюю кнопку мыши (колёсико) в любом месте — вокруг курсора раскроется круг с программами. Отпусти на нужной или щёлкни по ней. Короткое нажатие колёсика работает как обычно.", DrawPieOn, true },
        { OverlayPage, "Открывать коротким нажатием", "Меню открывается и от быстрого нажатия (касание тачпада тремя пальцами) и ждёт выбора. Обычный щелчок этой кнопкой тогда не работает.", DrawPieTap, true },
        { OverlayPage, "Чем открывать круговое меню", "Одно или несколько сочетаний — любое открывает меню: клавиши (с Ctrl, Alt, Shift, Win) или кнопка мыши — колёсико, правая, боковые, тоже с клавишами.", DrawPieTrigger },
        { OverlayPage, "Что в круговом меню", "Плюс добавляет программу, папку, сайт или файл. Наведи на пункт — крестик в углу уберёт его, перетащи — поменяешь порядок. Папка раскрывается своим кругом рядом.", DrawPieApps },
        { OverlayPage, "Окно нагрузки", "Полоска поверх всех окон: FPS игры, процессор, память, видеокарта — что выберешь.", DrawResPanel },
        { OverlayPage, "Оверлей простыми словами", "Зачем это нужно.", DrawGuide<Overlay> },
        { WidgetsSection, "Показывать виджеты", "Главный выключатель всех карточек.", DrawWidgetsOn, true },
        { WidgetsSection, "Вид виджетов", "Таблетки внизу главной (щелчок раскрывает карточку) или прежние карточки по бокам.", DrawWidgetsLayout },
        { WidgetsSection, "Время", "Часы и дата.", DrawClockWidget, true },
        { WidgetsSection, "Погода", "Слева от сферы: 4 часа, а при наведении — весь день.", DrawWeatherWidget, true },
        { WidgetsSection, "Город", "Для погоды, прогноза и виджета.", DrawCity },
        { WidgetsSection, "Заметки", "Твои напоминания на главном экране.", DrawNotesWidget, true },
        { WidgetsSection, "Календарь", "Месяц с отмеченным сегодняшним днём.", DrawCalendarWidget, true },
        { WidgetsSection, "Курсы валют", "Карточка на главном экране, под блоками системы и музыки.", DrawRatesWidget, true },
        { WidgetsSection, "Валюта курсов", "В какой валюте показывать. По умолчанию — валюта страны твоего города.", DrawRatesCurrency },
        { WidgetsSection, "Мониторинг системы", "Нагрузка и кнопка оптимизации памяти.", DrawSystemWidget, true },
        { WidgetsSection, "Быстрые фразы", "Подсказки-кнопки под полем ввода.", DrawQuickPhrases, true },
        { Appearance, "Фон", "Анимация на главном экране.", DrawBackdrop },
        { Appearance, "Свои обои", "Любая картинка на фоне Ани. Анимация фона идёт поверх неё.", DrawWallpaper },
        { Appearance, "Цвета по обоям", "Тема, любимый цвет и цвет анимации подбираются под картинку. Только в Ане — Windows не трогаю. "
                                       "Выключишь — вернутся прежние цвета.", DrawAutoColors, true },
        { Appearance, "Затемнение обоев", "Чтобы текст и сфера хорошо читались на яркой картинке.", DrawWallpaperDim },
        { Appearance, "Скорость анимации", "Насколько быстро движется фон.", DrawBackdropSpeed },
        { Appearance, "Только фон при бездействии", "Не трогаешь мышь и клавиши — всё лишнее плавно исчезает, остаётся только фон. Шевельни мышью — всё вернётся.", DrawIdleBackdrop },
        { Appearance, "Готовые варианты", "Тёмная, светлая или как сейчас в Windows — в цветах Windows 11.", DrawLookPresets },
        { Appearance, "Внешний вид файлом", "Сохрани своё оформление в файл и отправь кому хочешь: у другого человека Аня станет такой же. Обои в файл не попадают.", DrawLookFile },
        { Appearance, "Форма плашек и кнопок", "«Пилюли» — сильно скруглённые плашки и кнопки, «чёткие» — почти прямые углы, «контур» — тонкая рамка любимого цвета вместо заливки.", DrawStyle },
        { Appearance, "Тема", "Основная тема или свои цвета — светлая и тёмная у обеих.", DrawLook, true },
        { Appearance, "Любимый цвет", "Этим цветом я крашу кнопки, переключатели и всё, что ты выбираешь, — и сферу, когда отдыхаю.", DrawAccent },
        { Appearance, "Цвет фона", "Свой цвет фона поверх темы.", DrawBackgroundColor },
        { Appearance, "Цвет анимации", "Без него фон переливается цветами моего настроения.", DrawAnimationColor },
        { Appearance, "Эффект окна", "Как в Windows 11: сквозь Аню видно размытый фон. Акрил — заметнее, Mica — спокойнее.", DrawWindowEffect },
        { Appearance, "Плотность фона", "Насколько фон Ани закрывает эффект окна. Меньше — прозрачнее.", DrawWindowOpacity },
        { Appearance, "Стекло", "Полупрозрачные панели вместо плотных.", DrawGlass, true },
        { Appearance, "Подложка под кнопками окна", "Подложка за кнопками «свернуть», «развернуть» и «закрыть». Без неё — только значки.", DrawPlates, true },
        { Appearance, "Шрифт", "Как выглядит весь текст программы.", DrawFontFace },
        { Appearance, "Размер интерфейса", "Текст и блоки вместе: от 80% до 120%, посередине — обычный размер.", DrawFontSize },
        { Appearance, "Внешний вид простыми словами", "С чего начать, если хочется сделать красиво.", DrawGuide<Appearance> },
        { About, "О программе", "Голосовая помощница, которая работает прямо на твоём компьютере.", DrawAbout },
        { About, "Версия", "Проверить, вышла ли новая версия на GitHub.", DrawUpdates },
        { About, "Автообновления", "Сама скачает новую версию и поставит при следующем запуске.", DrawAutoUpdate, true },
        { About, "Настройки по умолчанию", "Если что-то сломалось или запуталась — вернуть всё как было при установке.", DrawResetAll },
        { About, "Журнал", "Файл с действиями программы лежит только на этом компьютере.", DrawClearLog },
        { About, "Удалить программу", "Полностью: все данные, настройки и автозапуск. Перед удалением спрошу ещё раз.", DrawRemoveAll },
        { AiVoice, "Точный режим для учёбы и кода", "Вопросы по предметам, фактам и программированию Аня узнаёт сама и отвечает строже: "
                                                     "меньше выдумок, ответ подлиннее, код показывает на экране, а вслух не читает.", DrawPrecise, true },
        { AiVoice, "База знаний", "Переводы и проверенные ответы из интернета, которые Аня запомнила. Знакомое отвечает сразу, без сети и нейросети.", DrawKnowledge },
        { AiVoice, "Точный режим: температура", "Ниже — точнее и строже. 30% подходит для кода и задач.", DrawPreciseTemp },
        { AiVoice, "Размышления", "Когда модель думает «про себя» перед ответом. Долго, зато точнее.", DrawThinkMode },
        { AiVoice, "Время на размышления", "Сколько модель может думать при голосовом ответе. Потом ответит сразу.", DrawThinkSeconds },
        { AiVoice, "Разговор: температура", "Выше — живее и неожиданнее, ниже — точнее и однообразнее.", DrawChatTemp },
        { AiVoice, "Разговор: top-p", "Какую долю вероятных слов рассматривать.", DrawChatTopP },
        { AiVoice, "Разговор: top-k", "Из скольких лучших слов выбирать. 0 — без ограничения.", DrawChatTopK },
        { AiVoice, "Разговор: min-p", "Отсекает слишком маловероятные слова.", DrawChatMinP },
        { AiVoice, "Разговор: штраф за повторы", "100% — без штрафа, выше — меньше повторов.", DrawChatRepeat },
        { AiVoice, "Разговор: длина ответа", "Предел в токенах (примерно слоги).", DrawChatTokens },
        { AiVoice, "Задачи: температура", "Для размышлений и задач из телеграма.", DrawTaskTemp },
        { AiVoice, "Задачи: top-p", "Какую долю вероятных слов рассматривать.", DrawTaskTopP },
        { AiVoice, "Задачи: top-k", "Из скольких лучших слов выбирать. 0 — без ограничения.", DrawTaskTopK },
        { AiVoice, "Задачи: min-p", "Отсекает слишком маловероятные слова.", DrawTaskMinP },
        { AiVoice, "Задачи: штраф за повторы", "100% — без штрафа, выше — меньше повторов.", DrawTaskRepeat },
        { AiVoice, "Задачи: длина ответа", "Предел в токенах вместе с размышлениями.", DrawTaskTokens },
        { AiVoice, "Seed", "Одинаковое число — повторяемые ответы, −1 — каждый раз случайно.", DrawAiSeed },
        { AiVoice, "Загружать при запуске", "Выключено — видеокарта свободна, пока не спросишь; первый ответ на 5–15 секунд дольше.", DrawAiPreload, true },
        { AiVoice, "Во время игры", "Когда на весь экран открыта игра. «С процессора» — видеопамять вся у игры, Аня отвечает той же моделью 4B, "
                                     "чуть медленнее (около 8 слов в секунду). «Выгружать» — нейросеть уходит через минуту тишины и на вопрос загружается на видеокарту.", DrawGameMode },
        { AiVoice, "Глаза модели", "Понимать картинки. Загружаются только когда приходит снимок экрана (+0,9 ГБ видеопамяти до выгрузки).", DrawAiVision, true },
        { AiVoice, "Слои на видеокарте", "99 — сколько поместится: остальное возьмёт процессор. 0 — только процессор. Нужен перезапуск.", DrawGpuLayers },
        { AiVoice, "Потоки процессора", "0 — движок выберет сам. Нужен перезапуск.", DrawAiThreads },
        { AiVoice, "Размер контекста", "Сколько нейросеть помнит за раз, делится между запросами. Больше — больше памяти. Нужен перезапуск.", DrawAiContext },
        { AiVoice, "Запросов одновременно", "2 — можно говорить с Аней, пока она решает задачу для телеграма. Нужен перезапуск.", DrawAiParallel },
        { AiVoice, "Свои параметры движка", "Для знающих: дополнительные аргументы llama-server. Ошибка в них не даст нейросети запуститься.", DrawEngineArgs },
        { AiVoice, "Применить", "Настройки ответов работают сразу, настройки движка — после перезапуска.", DrawAiApply },
    };

    // ---------------------------------------------------------------- «где эта настройка?» — подсветка
    std::atomic<int> g_revealRequest{ -1 }; // номер пункта, который попросили показать (из любого потока)
    int g_reveal = -1;                      // какой пункт светится сейчас
    float g_revealTime = 0.0f;              // сколько он уже светится
    bool g_revealScroll = false;            // надо доехать до него прокруткой
    float g_scrollTo = -1.0f;
    void GlassPanel(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, bool scrolled = false);
    constexpr float kRevealSeconds = 6.0f;
    ImU32 Orange(float alpha) { return IM_COL32(255, 152, 48, static_cast<int>(255 * std::clamp(alpha, 0.0f, 1.0f))); }

    // ---------------------------------------------------------------- «компактный минимализм»: страницы настроек по её мокапу
    // Две вкладки: «Приложение» (карточка Ави и группы разделов) и «Поверх экрана» (островок, круговое меню, переводчик).
    // Строка открывает страницу; на странице — те же настройки (kItems), только своего раздела (MPageOf).
    enum MPage { MGeneral, MVoice, MAi, MAppearance, MWidgets, MPhone, MSecurity, MAbout, MLookMore, MIsland, MPie, MTranslate, MSearch, MLoad, kMPages }; // с MIsland — вкладка «Поверх экрана»
    struct MPageInfo { Glyphs::Id glyph; Glyphs::Tone tone; const char* name; const char* about; Section section; };
    const MPageInfo kMPage[kMPages] = {
        { Glyphs::Id::Gear, Glyphs::Tone::Blu, "Общее", "Автозапуск, язык, обновления", General },
        { Glyphs::Id::Voice, Glyphs::Tone::Vio, "Голос и слух", "Микрофон, имя для вызова, как Ави отвечает", AiVoice },
        { Glyphs::Id::Ai, Glyphs::Tone::Blu, "Нейросеть", "Модель, скорость ответа, память", AiVoice },
        { Glyphs::Id::Look, Glyphs::Tone::Ros, "Внешний вид", "Тема, любимый цвет, фон, шрифт, размер", Appearance },
        { Glyphs::Id::Widgets, Glyphs::Tone::Tea, "Виджеты", "Погода, музыка, нагрузка ПК", WidgetsSection },
        { Glyphs::Id::Phone, Glyphs::Tone::Pea, "Телефон", "Пульт и экран ПК в кармане", PhoneSync },
        { Glyphs::Id::Shield, Glyphs::Tone::Tea, "Связь и безопасность", "Вход, устройства, пароли и доступ", SecurityLink },
        { Glyphs::Id::Info, Glyphs::Tone::Vio, "О приложении", "Версия, обновления, журнал", About },
        { Glyphs::Id::Sliders, Glyphs::Tone::Amb, "Все настройки вида", "Обои, стекло, форма кнопок, файл вида", Appearance },
        { Glyphs::Id::Island, Glyphs::Tone::Pea, "Островок", "Музыка, таймеры и загрузки у края экрана", OverlayPage },
        { Glyphs::Id::Pie, Glyphs::Tone::Vio, "Круговое меню", "Любимые программы вокруг курсора", OverlayPage },
        { Glyphs::Id::Translate, Glyphs::Tone::Blu, "Переводчик экрана", "Выдели текст на экране — рядом появится перевод", OverlayPage },
        { Glyphs::Id::Search, Glyphs::Tone::Tea, "Поиск по выделению", "Выдели что угодно на экране — найду и отвечу на вопрос", OverlayPage },
        { Glyphs::Id::Chip, Glyphs::Tone::Amb, "Окно нагрузки", "FPS, процессор и память поверх игр", OverlayPage },
    };
    // компактные строки: короткое название и переключатель — сеткой в две колонки, без высоких строк и линий
    bool IsCompactRow(const char* title) {
        static const char* kCompact[] = { "Время", "Погода", "Заметки", "Календарь", "Курсы валют", "Мониторинг системы", "Быстрые фразы" };
        for (const char* t : kCompact) if (!std::strcmp(t, title)) return true;
        return false;
    }
    int g_tab = 0;        // 0 — «Приложение», 1 — «Поверх экрана»
    int g_mpage = -1;     // открытая страница (−1 — список вкладки)
    int g_cardPage = -1;  // DrawCard показывает только строки этой страницы (−1 — все строки раздела)
    std::atomic<bool> g_islandRequest{ false }; // шестерёнка в островке попросила страницу «Островок»
    bool TitleIn(const char* title, std::initializer_list<const char*> list) {
        for (const char* t : list) if (!std::strcmp(t, title)) return true;
        return false;
    }
    int MPageOf(const Item& item) {
        switch (item.section) {
        case General: return MGeneral;
        case PhoneSync: return MPhone;
        case SecurityLink: return MSecurity;
        case WidgetsSection: return MWidgets;
        case Appearance: return MLookMore;
        case About: return MAbout;
        case AiVoice:
            return TitleIn(item.title, { "Модель распознавания", "Сама определять язык", "Голос", "Свой голос", "Скорость речи", "Пауза — конец фразы",
                "Реакция на кашель и чих", "Высота нейроголоса", "Высота голосов Windows", "Голос простыми словами", "Распознавание простыми словами" }) ? MVoice : MAi;
        case OverlayPage:
            if (TitleIn(item.title, { "Островок Ани у края экрана" })) return MIsland;
            if (TitleIn(item.title, { "Перевод области экрана", "Сочетание для перевода", "Переводить на", "Как переводить" })) return MTranslate;
            if (TitleIn(item.title, { "Поиск по выделению", "Сочетание для поиска" })) return MSearch;
            if (TitleIn(item.title, { "Круговое меню", "Открывать коротким нажатием", "Чем открывать круговое меню", "Что в круговом меню" })) return MPie;
            return MLoad;
        default: return MGeneral;
        }
    }
    int MPageForSection(int section) {
        switch (section) {
        case PhoneSync: return MPhone;
        case SecurityLink: return MSecurity;
        case AiVoice: return MAi;
        case OverlayPage: return -1; // «Поверх экрана» — список
        case WidgetsSection: return MWidgets;
        case Appearance: return MAppearance;
        case About: return MAbout;
        default: return MGeneral;
        }
    }
    void ApplyMPage(int page, int tab) {
        g_sectionDir = page >= 0 ? 1 : g_mpage < 0 ? (tab >= g_tab ? 1 : -1) : -1;
        g_mpage = page;
        g_tab = page >= MIsland ? 1 : page >= 0 ? 0 : tab;
        if (page >= 0) g_section = g_page = kMPage[page].section;
        g_contentAnim = 0.0f;
        g_scrollTo = 0.0f;
    }
    // смена страницы: старая сначала уезжает вверх и гаснет (Motion::kFast), потом новая въезжает на 24 px с проявлением
    bool g_navPending = false;
    int g_navPage = -1, g_navTab = 0;
    float g_leaveT = 0.0f;
    void OpenMPage(int page, int tab) {
        if (g_open && g_anim > 0.95f && !g_justOpened) {
            if (!g_navPending && page == g_mpage && (page >= 0 || tab == g_tab)) return;
            g_navPage = page; g_navTab = tab;
            if (!g_navPending) g_leaveT = 0.0f;
            g_navPending = true;
        } else { g_navPending = false; ApplyMPage(page, tab); }
    }

    // ---------------------------------------------------------------- поиск
    std::wstring Lower(const char* text) { return Text::LowerRu(Text::ToWide(text)); }

    bool Matches(const Item& item, const std::wstring& query) {
        if (query.empty()) return true; // все разделы на одной странице
        const std::wstring hay = Lower(item.title) + L" " + Lower(item.hint) + L" " + Lower(kInfo[item.section].name);
        return hay.find(query) != std::wstring::npos;
    }

    // ---------------------------------------------------------------- части страницы
    // разделы-гармошка (её выбор, вариант A): каждый раздел сворачивается стрелочкой в шапке
    unsigned SectionMask() { return static_cast<unsigned>(std::strtoul(Config::Value("settings", "collapsed", "0").c_str(), nullptr, 10)); }
    bool SectionCollapsed(int s) { return (SectionMask() >> s) & 1u; }
    void SetSectionCollapsed(int s, bool on) {
        const unsigned m = on ? SectionMask() | (1u << s) : SectionMask() & ~(1u << s);
        Config::SetValue("settings", "collapsed", std::to_string(m));
    }

    void DrawSidebar(ImDrawList* dl, ImVec2 pos, float width) {
        const bool minimal = Theme::Aurora(); // «компактный минимализм»: без панели, эмодзи, выбранный — мягкая подложка акцента
        const float itemHeight = minimal ? Px(38) : Px(34), pad = minimal ? 0.0f : Px(7);
        const bool compact = width < Px(120);
        const ImVec2 max(pos.x + width, pos.y + pad * 2 + itemHeight * static_cast<float>(kSections));
        if (!minimal) GlassPanel(dl, pos, max, Px(20));

        { // плашка выбора перетекает между пунктами и слегка вытягивается на ходу
            static float s_y = -1.0f;
            const float target = pos.y + pad + g_section * itemHeight, dt = ImGui::GetIO().DeltaTime;
            if (s_y < 0.0f) s_y = target - pos.y;
            s_y += (target - pos.y - s_y) * Theme::Ease(dt, 13.0f);
            const float distance = std::fabs(target - pos.y - s_y), y = pos.y + s_y, stretch = std::min(distance * 0.35f, itemHeight * 0.45f);
            const ImVec2 a(pos.x + pad, y - stretch * 0.5f), b(pos.x + width - pad, y + itemHeight - Px(4) + stretch * 0.5f);
            if (!g_query[0] && minimal) dl->AddRectFilled(a, b, Theme::AccentSoft(), Px(10));
            else if (!g_query[0]) {
                dl->AddRectFilled(a, b, Theme::Overlay(14), Px(8)); // «минимализм»: тихая подложка без рамки
                dl->AddRectFilled(ImVec2(a.x + Px(1), a.y + Px(10)), ImVec2(a.x + Px(4), b.y - Px(10)), Theme::Accent().WithAlpha(1.0f), Px(2));
            }
        }

        for (int i = 0; i < kSections; ++i) {
            const ImVec2 a(pos.x + pad, pos.y + pad + i * itemHeight), b(pos.x + width - pad, a.y + itemHeight - Px(4));
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##section", ImVec2(b.x - a.x, b.y - a.y)) && true) {
                g_section = i;
                g_query[0] = '\0';
                g_scrollToSection = i;
                if (SectionCollapsed(i)) SetSectionCollapsed(i, false); // выбрали в меню — раздел раскрывается
                if (minimal && g_page != i) { g_page = i; g_contentAnim = 0.35f; g_sectionDir = 1; g_scrollTo = 0.0f; }
                g_holdSectionUntil = ImGui::GetTime() + 0.8;
            }
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            const bool selected = i == g_section && !g_query[0];
            static float s_hover[kSections] = {}, s_pick[kSections] = {};
            const float k = Theme::Ease(ImGui::GetIO().DeltaTime, 8.7f);
            s_hover[i] += ((hovered ? 1.0f : 0.0f) - s_hover[i]) * k;
            s_pick[i] += ((selected ? 1.0f : 0.0f) - s_pick[i]) * k;
            const float fill = std::max(s_pick[i] * 22.0f, s_hover[i] * 12.0f);
            if (fill > 0.5f) dl->AddRectFilled(a, b, Theme::Overlay(static_cast<int>(s_hover[i] * 12.0f)), Px(10));
            const ImU32 color = selected ? Theme::kInk : minimal ? Theme::InkSoft2() : Theme::kInkMuted;
            const float cy = (a.y + b.y) * 0.5f;
            if (minimal) {
                const float e = Px(18);
                Glyphs::Tone tone;
                const Glyphs::Id gid = Glyphs::ForTitle(kInfo[i].name, &tone);
                Glyphs::Draw(dl, gid, ImVec2(a.x + Px(11) + e * 0.5f, cy), e, Theme::Tone(tone).WithAlpha(1.0f), Theme::SurfaceSolid());
                const float fs = Px(15);
                dl->AddText(selected ? Theme::semibold : Theme::body, fs, ImVec2(a.x + Px(40), cy - fs * 0.6f), color, Lang::Tr(kInfo[i].name));
                if (i == PhoneSync) dl->AddCircleFilled(ImVec2(b.x - Px(14), cy), Px(3), Theme::Accent().WithAlpha(0.8f));
                continue;
            }
            Widgets::DrawIcon(dl, kInfo[i].icon, ImVec2(compact ? (a.x + b.x) * 0.5f : a.x + Px(20), cy), Px(15), color);
            if (compact) {
                if (hovered) Widgets::Tooltip("%s", kInfo[i].name);
            } else {
                ImFont* font = Theme::semibold; // одинаковый размер: длинные названия не вылезают за плашку
                Widgets::Text(dl, font, ImVec2(a.x + Px(38), cy - font->LegacySize * 0.55f), color, kInfo[i].name);
                if (i == PhoneSync) { // точка-метка «в разработке» у правого края пункта меню
                    const ImVec2 c(b.x - Px(14), cy);
                    dl->AddCircleFilled(c, Px(3.5f), Theme::Accent().WithAlpha(0.9f));
                    if (hovered) Widgets::Tooltip("%s", Lang::Tr("В разработке"));
                }
            }
        }
    }

    bool DrawSearchField(ImDrawList* dl, ImVec2 pos, float width) {
        const float height = Theme::Aurora() ? Px(46) : Px(38); // минимализм: поиск 46
        static bool s_active = false; // поле в фокусе (с прошлого кадра) — подсветить рамку
        const bool active = s_active;
        const ImVec2 max(pos.x + width, pos.y + height);
        dl->AddRectFilled(pos, max, Theme::Control(active ? 16 : 10), Px(10));
        dl->AddRect(pos, max, Theme::Overlay(active ? 30 : 22), Px(10), 0, Px(1.0f));
        if (active) dl->AddRectFilled(ImVec2(pos.x + Px(10), max.y - Px(2)), ImVec2(max.x - Px(10), max.y), Theme::Accent().WithAlpha(1.0f), Px(1));
        Widgets::DrawIcon(dl, Icon::Search, ImVec2(pos.x + Px(20), pos.y + height * 0.5f), Px(15), Theme::kInkMuted);

        ImGui::SetCursorScreenPos(ImVec2(pos.x + Px(36), pos.y + (height - ImGui::GetFrameHeight()) * 0.5f));
        ImGui::SetNextItemWidth(width - Px(48));
        for (ImGuiCol col : { ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive, ImGuiCol_Border })
            ImGui::PushStyleColor(col, IM_COL32(0, 0, 0, 0));
        if (g_justOpened) ImGui::SetKeyboardFocusHere();
        if (Theme::Aurora()) ImGui::PushFont(Theme::body, Px(15));
        const bool changed = ImGui::InputTextWithHint("##settingsSearch", Theme::Aurora() ? Lang::Tr("Найти настройку — например, «голос» или «тема»") : "поиск настроек…", g_query, sizeof(g_query));
        if (Theme::Aurora()) ImGui::PopFont();
        s_active = ImGui::IsItemActive();
        ImGui::PopStyleColor(4);
        return changed;
    }

    // Текст по центру с переносом по словам; возвращает высоту
    // Разделы — плитками над карточкой: значок, название и одна строка о разделе. Нажала — ниже раскрывается этот раздел
    constexpr float kTileH = 46, kTileGap = 5;
    float TilesHeight(float) { return kSections * Px(kTileH) + (kSections - 1) * Px(kTileGap); }
    void DrawSectionTiles(ImDrawList* dl, ImVec2 pos, float width) {
        const bool compact = width < Px(140);
        const float tw = width, th = Px(kTileH), gap = Px(kTileGap), dt = ImGui::GetIO().DeltaTime;
        static float s_hover[kSections] = {}, s_pick[kSections] = {};
        for (int i = 0; i < kSections; ++i) {
            const ImVec2 a(pos.x, pos.y + i * (th + gap)), b(a.x + tw, a.y + th);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##tile", ImVec2(tw, th))) {
                g_holdSectionUntil = ImGui::GetTime() + 0.8;
                g_section = i;
                g_query[0] = '\0';
                g_scrollToSection = i;
                if (SectionCollapsed(i)) SetSectionCollapsed(i, false); // выбрали в меню — раздел раскрывается
            }
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            const bool selected = i == g_section && !g_query[0];
            const float k = Theme::Ease(dt, 9.0f);
            s_hover[i] += ((hovered ? 1.0f : 0.0f) - s_hover[i]) * k;
            s_pick[i] += ((selected ? 1.0f : 0.0f) - s_pick[i]) * k;
            const float lift = s_hover[i] * Px(3);
            const ImVec2 ra(a.x + lift, a.y), rb(b.x + lift, b.y); // при наведении чуть выезжает вправо
            GlassPanel(dl, ra, rb, Px(13));
            if (s_pick[i] > 0.02f) Theme::Pick(dl, ra, rb, Px(13), s_pick[i], true);
            if (s_hover[i] > 0.02f) dl->AddRectFilled(ra, rb, Theme::Overlay(static_cast<int>(s_hover[i] * 10.0f)), Px(13));
            // значок — в плашке цвета логотипа
            const float box = Px(28), bx = compact ? (ra.x + rb.x) * 0.5f - box * 0.5f : ra.x + Px(8), by = (ra.y + rb.y) * 0.5f - box * 0.5f;
            if (compact && hovered) Widgets::Tooltip("%s", kInfo[i].name);
            const Theme::Color accent = Theme::Accent();
            dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + box, by + box), accent.WithAlpha(0.18f + 0.62f * s_pick[i]), Px(9));
            Widgets::DrawIcon(dl, kInfo[i].icon, ImVec2(bx + box * 0.5f, by + box * 0.5f), Px(14), selected ? IM_COL32(255, 255, 255, 255) : Theme::kInk);
            const float tx = bx + box + Px(9), maxW = rb.x - tx - Px(12);
            if (compact) continue;
            ImGui::PushClipRect(ImVec2(tx, ra.y), ImVec2(rb.x - Px(8), rb.y), true);
            const float nameSize = Theme::semibold->LegacySize * 0.86f, aboutSize = Theme::body->LegacySize * 0.78f; // мельче — плитки компактнее
            dl->AddText(Theme::semibold, nameSize, ImVec2(tx, ra.y + Px(6)), Theme::kInk, Lang::Tr(kInfo[i].name));
            std::wstring about = Text::ToWide(Lang::Tr(kInfo[i].about)); // не влезает — с многоточием
            const auto width = [&](const std::string& s) { return Theme::body->CalcTextSizeA(aboutSize, FLT_MAX, 0.0f, s.c_str()).x; };
            if (width(Text::ToUtf8(about)) > maxW) {
                while (!about.empty() && width(Text::ToUtf8(about) + "…") > maxW) about.pop_back();
                while (!about.empty() && (about.back() == L' ' || about.back() == L',')) about.pop_back();
                about += L"…";
            }
            dl->AddText(Theme::body, aboutSize, ImVec2(tx, ra.y + Px(24)), Theme::kInkMuted, Text::ToUtf8(about).c_str());
            ImGui::PopClipRect();
        }
    }

    float CenteredText(ImDrawList* dl, ImFont* font, float centerX, float top, float maxWidth, ImU32 color, const std::string& text) {
        std::vector<std::string> lines(1);
        size_t at = 0;
        while (at < text.size()) {
            size_t end = text.find(' ', at);
            if (end == std::string::npos) end = text.size();
            const std::string word = text.substr(at, end - at);
            const std::string candidate = lines.back().empty() ? word : lines.back() + " " + word;
            if (!lines.back().empty() && Widgets::TextSize(font, candidate.c_str()).x > maxWidth) lines.push_back(word);
            else lines.back() = candidate;
            at = end + 1;
        }
        const float height = font->LegacySize * 1.3f;
        for (size_t i = 0; i < lines.size(); ++i)
            Widgets::Text(dl, font, ImVec2(centerX - Widgets::TextSize(font, lines[i].c_str()).x * 0.5f, top + height * i), color, lines[i].c_str());
        return height * lines.size();
    }

    void DrawModelRows(int first, int count, float width);
    void DrawModelStore(float width) { DrawModelRows(0, ModelStore::Count(), width); }
    void DrawSpeechStore(float width) { DrawModelRows(ModelStore::SpeechFirst(), ModelStore::SpeechCount(), width); }
    void DrawModelRows(int first, int count, float width) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        // карточки сеткой по её рисунку: на широком экране — по две в ряд, на узком — одна
        const float gapX = Px(8);
        const int cols = width >= Px(560) ? 2 : 1; // его просьба 28.11: выбор поменьше — две колонки раньше, строки ниже
        const float rowWidth = (width - gapX * (cols - 1)) / cols;
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const auto progress = ModelStore::Now();
        const std::string active = Ai::ActiveModel();
        // компактно (её просьба): одна строка — название, размер и кнопка; описание — подсказкой при наведении
        const float rowH = Px(34);
        float y = start.y;
        for (int i = first; i < first + count; ++i) {
            const auto& model = ModelStore::Get(i);
            const int col = (i - first) % cols;
            const float x = start.x + col * (rowWidth + gapX);
            const ImVec2 a(x, y), b(x + rowWidth, y + rowH);
            const bool speech = std::string(model.id) == "speech";
            const bool used = speech ? Config::Value("ears", "model", "ggml-small.bin") == model.files[0].name : active == model.files[0].name;
            const bool hover = ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            dl->AddRectFilled(a, b, used ? Theme::Accent().WithAlpha(0.20f) : Theme::Overlay(hover ? 14 : 8), Px(9));
            if (used) dl->AddRect(a, b, Theme::Accent().WithAlpha(0.7f), Px(9), 0, Px(1.0f));
            char size[32];
            snprintf(size, sizeof(size), "%.1f %s", ModelStore::SizeOf(i) / 1073741824.0, Lang::Tr("ГБ"));
            const std::string name = Lang::Tr(model.name);
            const float ty = a.y + (rowH - Theme::semibold->LegacySize) * 0.5f;
            Widgets::Text(dl, Theme::semibold, ImVec2(a.x + Px(12), ty), Theme::kInk, name.c_str());
            Widgets::Text(dl, Theme::semibold, ImVec2(a.x + Px(22) + Widgets::TextSize(Theme::semibold, name.c_str()).x, ty), Theme::kInkMuted, size);
            if (hover && !ImGui::IsAnyItemHovered()) Widgets::Tooltip("%s", Lang::Tr(model.about));
            ImGui::PushID(i);
            const char* label = progress.running && progress.index == i ? "отмена" : used ? "работает" : ModelStore::Installed(i) ? "включить" : "скачать";
            const float bw = Widgets::TextSize(Theme::semibold, Lang::Tr(label)).x + Px(24);
            // своя кнопка: ровно по центру строки и внутри карточки (стандартная маленькая была выше и вылезала за край)
            auto rowButton = [&](const char* text, bool disabled = false) {
                const char* tr = Lang::Tr(text);
                const ImVec2 ts = Widgets::TextSize(Theme::semibold, tr);
                const float w2 = ts.x + Px(18), h2 = Px(24);
                const ImVec2 p(b.x - w2 - Px(5), a.y + (rowH - h2) * 0.5f);
                ImGui::SetCursorScreenPos(p);
                const bool clicked = ImGui::InvisibleButton(text, ImVec2(w2, h2)) && !disabled;
                const bool bh = ImGui::IsItemHovered() && !disabled;
                if (bh) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                dl->AddRectFilled(p, ImVec2(p.x + w2, p.y + h2), Theme::Overlay(bh ? 30 : 18), Px(7));
                Widgets::Text(dl, Theme::semibold, ImVec2(p.x + (w2 - ts.x) * 0.5f, p.y + (h2 - ts.y) * 0.5f), disabled ? Theme::kInkMuted : Theme::kInk, tr);
                return clicked;
            };
            if (progress.running && progress.index == i) {
                const float k = progress.total ? static_cast<float>(progress.done) / static_cast<float>(progress.total) : 0.0f;
                dl->AddRectFilled(ImVec2(a.x + Px(12), b.y - Px(5)), ImVec2(b.x - Px(12), b.y - Px(3)), Theme::Overlay(24), Px(1));
                dl->AddRectFilled(ImVec2(a.x + Px(12), b.y - Px(5)), ImVec2(a.x + Px(12) + (rowWidth - Px(24)) * k, b.y - Px(3)), Theme::Accent().WithAlpha(1.0f), Px(1));
                char percent[16];
                snprintf(percent, sizeof(percent), "%d%%", static_cast<int>(k * 100.0f));
                Widgets::Text(dl, Theme::semibold, ImVec2(b.x - bw - Px(16) - Widgets::TextSize(Theme::semibold, percent).x, ty), Theme::kInkSoft, percent);
                if (rowButton("отмена")) ModelStore::Cancel();
            } else if (used) {
                Widgets::Text(dl, Theme::semibold, ImVec2(b.x - bw - Px(2), ty), Theme::Accent().Mix({ 255, 255, 255 }, 0.4f).WithAlpha(1.0f), Lang::Tr("работает"));
            } else if (ModelStore::Installed(i)) {
                if (rowButton("включить")) {
                    if (speech) { Config::SetValue("ears", "model", model.files[0].name); Ears::ReloadModel(); }
                    else { Config::Update([&](Settings& s) { s.model = ModelStore::Path(i); }); Ai::Restart(); }
                }
            } else {
                if (rowButton("скачать", progress.running)) ModelStore::Download(i);
            }
            ImGui::PopID();
            if (col == cols - 1 || i == first + count - 1) y += rowH + Px(4);
        }
        if (!progress.status.empty() && progress.index >= first && progress.index < first + count) {
            ImGui::SetCursorScreenPos(ImVec2(start.x, y));
            ImGui::TextDisabled("%s", progress.status.c_str());
            y += ImGui::GetTextLineHeightWithSpacing();
        }
        ImGui::SetCursorScreenPos(start);
        ImGui::Dummy(ImVec2(width, y - start.y));
    }

    void DrawTourAgain(float) { if (ImGui::Button("показать обучение")) Tour::Start(); }

    // Подчёркнутая ссылка по центру
    bool GuideLink(ImDrawList* dl, float centerX, float y, const std::string& label, ImVec2& size) {
        size = Widgets::TextSize(Theme::semibold, label.c_str());
        const ImVec2 at(centerX - size.x * 0.5f, y);
        ImGui::SetCursorScreenPos(at);
        const bool clicked = ImGui::InvisibleButton(label.c_str(), size);
        const bool hovered = ImGui::IsItemHovered();
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const ImU32 color = Theme::Accent().Mix({ 255, 255, 255 }, hovered ? 0.8f : 0.55f).WithAlpha(1.0f);
        Widgets::Text(dl, Theme::semibold, at, color, label.c_str());
        dl->AddLine(ImVec2(at.x, at.y + size.y + Px(1)), ImVec2(at.x + size.x, at.y + size.y + Px(1)), color, Px(1));
        return clicked;
    }

    // Объяснения простыми словами: строка, ссылка на настройку и/или на сайт
    struct GuideRow { const char* text; const char* setting; const char* url; const char* urlLabel; };
    void DrawGuideRows(const GuideRow* rows, int count, float width) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float rowWidth = std::min(width, Px(640));
        const ImVec2 start = ImGui::GetCursorScreenPos();
        float y = start.y;
        // ссылка стоит слева, ровно под текстом шага
        const auto linkCenter = [&](const std::string& label) { return start.x + Widgets::TextSize(Theme::semibold, label.c_str()).x * 0.5f; };
        const float fontSize = Theme::semibold->LegacySize;
        for (int r = 0; r < count; ++r) {
            const GuideRow& row = rows[r];
            const char* text = Lang::Tr(row.text); // перевод до переноса строк
            dl->AddText(Theme::semibold, fontSize, ImVec2(start.x, y), Theme::kInkSoft, text, nullptr, rowWidth);
            y += Theme::semibold->CalcTextSizeA(fontSize, FLT_MAX, rowWidth, text).y + Px(3);
            ImGui::PushID(r);
            ImVec2 size(0, 0);
            const std::string openLabel = row.url ? std::string(Lang::IsEnglish() ? "open: " : "открыть: ") + Lang::Tr(row.urlLabel) : std::string();
            if (row.url && GuideLink(dl, linkCenter(openLabel), y, openLabel, size)) {
                ShellExecuteW(nullptr, L"open", Text::ToWide(row.url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            if (row.url) y += size.y + Px(4);
            if (row.setting) {
                int index = -1;
                for (int i = 0; i < static_cast<int>(std::size(kItems)); ++i) if (std::strcmp(kItems[i].title, row.setting) == 0) index = i;
                if (index >= 0) {
                    const std::string goLabel = std::string(Lang::IsEnglish() ? "go to: " : "перейти: ") + Lang::Tr(row.setting);
                    if (GuideLink(dl, linkCenter(goLabel), y, goLabel, size)) g_revealRequest = index;
                    y += size.y + Px(4);
                }
            }
            ImGui::PopID();
            y += Px(6);
        }
        ImGui::SetCursorScreenPos(start);
        ImGui::Dummy(ImVec2(rowWidth, y - start.y));
    }

    template <int Guide> void DrawGuide(float width) {
        static const GuideRow kGeneral[] = {
            { "Здесь её имя и то, как она обращается к тебе.", "Имя помощницы", nullptr, nullptr },
            { "Хочешь, чтобы она реагировала только на кнопку, а не на имя? Выключи это.", "Слушать всегда", nullptr, nullptr } };
        static const GuideRow kAppearance[] = {
            { "Самое простое — выбрать тему, например «Домашний уют».", "Тема", nullptr, nullptr },
            { "Или поставить свою картинку на фон.", "Свои обои", nullptr, nullptr },
            { "Мелкий текст? Сделай всё крупнее.", "Размер интерфейса", nullptr, nullptr } };
        static const GuideRow kVoice[] = {
            { "Выбери голос и нажми «послушать».", "Голос", nullptr, nullptr },
            { "Говорит слишком быстро или медленно — поправь здесь.", "Скорость речи", nullptr, nullptr } };
        static const GuideRow kHearing[] = {
            { "Она обрывает тебя на полуслове? Сдвинь ползунок вправо.", "Пауза — конец фразы", nullptr, nullptr } };
        static const GuideRow kAi[] = {
            { "Обычно тут ничего менять не надо. Хочешь другой стиль ответов — начни с этого.", "Профиль ответов", nullptr, nullptr },
            { "Характер: строгая, милая или какая угодно.", "Характер", nullptr, nullptr },
            { "Расскажи о себе, и она будет это учитывать.", "Что помнить обо мне", nullptr, nullptr },
            { "Всё, что ниже профиля, — для тех, кто разбирается. Сломалось — внизу есть кнопка «всё по умолчанию».", "Применить", nullptr, nullptr } };
        static const GuideRow kSearch[] = {
            { "Скажи: «найди котиков» — откроется браузер. Здесь выбирается поисковик.", "Поисковик", nullptr, nullptr },
            { "Скажи: «найди файл диплом» — она поищет на компьютере.", "Поиск файлов", nullptr, nullptr } };
        static const GuideRow kOverlay[] = {
            { "Подведи мышку к верхнему краю экрана — появится островок: музыка, время с погодой и таймеры.", "Островок", nullptr, nullptr },
            { "Хочешь видеть нагрузку на компьютер поверх игры — включи это.", "Окно нагрузки", nullptr, nullptr } };
        static const GuideRow kTelegram[] = {
            { "1. Открой Telegram и нажми «Запустить» у создателя ботов.", nullptr, "https://t.me/BotFather", "BotFather" },
            { "2. Отправь ему сообщение: /newbot", nullptr, nullptr, nullptr },
            { "3. Он спросит имя. Напиши любое, например ZAVIRIA.", nullptr, nullptr, nullptr },
            { "4. Потом спросит ник. В конце обязательно bot, например sasha_zaviria_bot. Занят — придумай другой.", nullptr, nullptr, nullptr },
            { "5. Придёт сообщение с длинным кодом вида 123456:ABC… Скопируй код и вставь сюда:", "Токен бота", nullptr, nullptr },
            { "6. Нажми «Войти через Telegram» и подтверди вход. Всё! Слева от поля ввода появится кнопка «Пульт».", "Аккаунт Telegram", nullptr, nullptr },
            { "Код бота — как пароль. Никому его не показывай.", nullptr, nullptr, nullptr } };
        static const GuideRow kDiscord[] = {
            { "1. Открой страницу Discord и войди в свой аккаунт.", nullptr, "https://discord.com/developers/applications", "страницу Discord" },
            { "2. Справа вверху нажми синюю кнопку New Application.", nullptr, nullptr, nullptr },
            { "3. Напиши ZAVIRIA, поставь галочку и нажми Create.", nullptr, nullptr, nullptr },
            { "4. Найди строку Application ID и нажми Copy рядом с ней.", nullptr, nullptr, nullptr },
            { "5. Вставь скопированное сюда:", "ID приложения Discord", nullptr, nullptr },
            { "6. Включи статус. Discord должен быть открыт на компьютере.", "Показывать активность в Discord", nullptr, nullptr } };
        static const GuideRow kPrivacy[] = {
            { "Голос и нейросеть работают прямо на компьютере. Ничего не уходит в облако.", nullptr, nullptr, nullptr },
            { "Управлять с телефона может только один человек — ты.", "Кому можно", nullptr, nullptr },
            { "Не хочешь, чтобы бот снимал экран? Выключи.", "Снимки экрана", nullptr, nullptr } };
        static const GuideRow kSystem[] = {
            { "Чтобы программа запускалась сама вместе с компьютером.", "Запускать вместе с Windows", nullptr, nullptr },
            { "Чтобы при закрытии окна она оставалась работать возле часов.", "Фоновый режим", nullptr, nullptr },
            { "Что-то сломалось? Верни всё как было.", "Настройки по умолчанию", nullptr, nullptr } };
        static const GuideRow kUpdates[] = {
            { "Нажми кнопку — скажу, вышла ли новая версия.", "Версия", nullptr, nullptr } };
#define GUIDE(id, rows) if (Guide == id) { DrawGuideRows(rows, static_cast<int>(std::size(rows)), width); return; }
        GUIDE(General, kGeneral) GUIDE(Appearance, kAppearance) GUIDE(VoiceSection, kVoice) GUIDE(Hearing, kHearing) GUIDE(AiSection, kAi)
        GUIDE(SearchSection, kSearch) GUIDE(Overlay, kOverlay) GUIDE(GuideTelegram, kTelegram) GUIDE(GuideDiscord, kDiscord)
        GUIDE(Privacy, kPrivacy) GUIDE(SystemSection, kSystem) GUIDE(Updates, kUpdates)
#undef GUIDE
    }

    void DrawCustomVoice(float width) {
        static const GuideRow kRows[] = {
            { "1. Скачай файл голоса с расширением .json. Открой страницу и нажми стрелку скачивания рядом с файлом.", nullptr, "https://huggingface.co/Supertone/supertonic-3/tree/main/voice_styles", "страницу голосов" },
            { "2. Нажми кнопку ниже: откроется папка. Перетащи скачанный файл туда.", nullptr, nullptr, nullptr } };
        static const GuideRow kAfter[] = {
            { "3. Закрой и снова открой ZAVIRIA. Голос появится в списке выше как «Свой голос».", nullptr, nullptr, nullptr },
            { "Подходят только файлы голосов для Supertonic. Голоса Windows ставятся отдельно, в параметрах системы.", nullptr, "ms-settings:speech", "голоса Windows" } };
        { // инструкция спрятана под стрелкой — не занимает место, пока не нужна
            static bool s_open = false;
            static float s_anim = 0;
            s_anim += ((s_open ? 1.0f : 0.0f) - s_anim) * std::min(1.0f, ImGui::GetIO().DeltaTime * 14.0f);
            const char* label = Lang::Tr("как поставить свой голос");
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const ImVec2 size(Px(26) + Widgets::TextSize(Theme::semibold, label).x + Px(8), Px(28));
            if (ImGui::InvisibleButton("##voiceHow", size)) s_open = !s_open;
            const bool hover = ImGui::IsItemHovered();
            if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const ImU32 ink = hover ? Theme::kInk : Theme::kInkSoft;
            const ImVec2 c(at.x + Px(9), at.y + size.y * 0.5f);
            const float r = Px(4.5f), ang = s_anim * 1.5708f; // ▸ поворачивается в ▾
            auto rot = [&](float x, float y) { return ImVec2(c.x + x * std::cos(ang) - y * std::sin(ang), c.y + x * std::sin(ang) + y * std::cos(ang)); };
            const ImVec2 tri[3] = { rot(-r * 0.6f, -r), rot(r * 0.9f, 0), rot(-r * 0.6f, r) };
            dl->AddTriangleFilled(tri[0], tri[1], tri[2], ink);
            Widgets::Text(dl, Theme::semibold, ImVec2(at.x + Px(22), c.y - Theme::semibold->LegacySize * 0.55f), ink, label);
            if (!s_open) return;
        }
        DrawGuideRows(kRows, static_cast<int>(std::size(kRows)), width);
        if (ImGui::Button("открыть папку с голосами")) {
            const std::wstring folder = NeuralVoice::VoicesFolder();
            if (!folder.empty()) ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        ImGui::Dummy(ImVec2(0, Px(8)));
        ImGui::PushID("after");
        DrawGuideRows(kAfter, static_cast<int>(std::size(kAfter)), width);
        ImGui::PopID();
    }

    // «Обучение»: что на что влияет — со ссылками на сами настройки
    void DrawLearnGuide(float width) {
        struct Link { const char* what; const char* title; };
        static const Link kLinks[] = {
            { "Манера речи: строгая, дружелюбная, милая или твоя собственная.", "Характер" },
            { "Правила на каждый ответ: как отвечать и чего избегать.", "Свои указания" },
            { "Факты о тебе. Нейросеть учитывает их в каждом разговоре, сама ничего не запоминает.", "Что помнить обо мне" },
            { "Как к тебе обращаться и как произносить ник вслух.", "Как произносить имя вслух" },
            { "Выше — живее и неожиданнее, ниже — точнее.", "Разговор: температура" },
            { "Когда модель сначала думает, а потом отвечает.", "Размышления" },
            { "Какая модель отвечает на вопросы.", "Нейросеть" },
        };
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float rowWidth = std::min(width, Px(620));
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float centerX = start.x + rowWidth * 0.5f;
        float y = start.y;
        for (const Link& link : kLinks) {
            int index = -1;
            for (int i = 0; i < static_cast<int>(std::size(kItems)); ++i) if (std::strcmp(kItems[i].title, link.title) == 0) index = i;
            if (index < 0) continue;
            y += CenteredText(dl, Theme::semibold, centerX, y, rowWidth, Theme::kInkSoft, link.what) + Px(1);
            const std::string label = std::string(kInfo[kItems[index].section].name) + " → " + link.title;
            const ImVec2 size = Widgets::TextSize(Theme::semibold, label.c_str());
            const ImVec2 at(centerX - size.x * 0.5f, y);
            ImGui::SetCursorScreenPos(at);
            ImGui::PushID(link.title);
            if (ImGui::InvisibleButton("##link", size)) g_revealRequest = index;
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const ImU32 color = Theme::Accent().Mix({ 255, 255, 255 }, hovered ? 0.8f : 0.55f).WithAlpha(1.0f);
            Widgets::Text(dl, Theme::semibold, at, color, label.c_str());
            dl->AddLine(ImVec2(at.x, at.y + size.y + Px(1)), ImVec2(at.x + size.x, at.y + size.y + Px(1)), color, Px(1));
            y += size.y + Px(9);
        }
        ImGui::SetCursorScreenPos(start);
        ImGui::Dummy(ImVec2(rowWidth, y - start.y));
    }

    // Сложные настройки спрятаны, чтобы не пугать новичков
    bool g_more[kSections] = {};
    bool Collapsed(const char* title) { // эти пункты живут внутри меню своего раздела и открываются стрелочкой
        const std::string name = title;
        if (name == "Токен бота" || name == "Кому можно" || name == "Уведомления в телеграме" || name == "Пульт в телеграме" ||
            name == "Снимки экрана" || name == "Блокировать при «Выключить»") return !g_openTelegram;
        if (name == "ID приложения Discord" || name == "Показывать музыку" || name == "Показывать видео") return !g_openDiscord;
        if (name == "Адрес API" || name == "Ключ API" || name == "Модель в облаке" || name == "Проверить облако") return !CloudToggle();
        if (name == "Телеграм: по шагам") return !g_openTelegram || !g_guideTelegram;
        if (name == "Discord: по шагам") return !g_openDiscord || !g_guideDiscord;
        return false;
    }

    // Что пользователь трогает чаще — то и показываем первым
    std::map<std::string, int> g_usage;
    bool g_usageLoaded = false;
    void LoadUsage() {
        if (g_usageLoaded) return;
        g_usageLoaded = true;
        std::string text = Config::Value("settings", "usage", "");
        for (size_t at = 0; at < text.size();) {
            size_t end = text.find('|', at);
            if (end == std::string::npos) end = text.size();
            const std::string pair = text.substr(at, end - at);
            if (const size_t colon = pair.rfind('='); colon != std::string::npos) g_usage[pair.substr(0, colon)] = std::atoi(pair.c_str() + colon + 1);
            at = end + 1;
        }
    }
    void NoteUse(const char* title) {
        LoadUsage();
        ++g_usage[title];
        std::vector<std::pair<int, std::string>> top;
        for (const auto& [name, count] : g_usage) top.push_back({ count, name });
        std::sort(top.rbegin(), top.rend());
        std::string text;
        for (size_t i = 0; i < std::min<size_t>(top.size(), 12); ++i) text += (i ? "|" : "") + top[i].second + "=" + std::to_string(top[i].first);
        Config::SetValue("settings", "usage", text);
    }

    void DrawRecommended(float width) {
        LoadUsage();
        std::vector<std::pair<int, std::string>> top;
        for (const auto& [name, count] : g_usage) top.push_back({ count, name });
        std::sort(top.rbegin(), top.rend());
        std::vector<std::string> titles;
        for (const auto& entry : top) if (titles.size() < 4) titles.push_back(entry.second);
        for (const char* fallback : { "Имя помощницы", "Голос", "Тема", "Телеграм-бот" }) if (titles.size() < 4 && std::find(titles.begin(), titles.end(), fallback) == titles.end()) titles.push_back(fallback);
        for (const std::string& title : titles) {
            int index = -1;
            for (int i = 0; i < static_cast<int>(std::size(kItems)); ++i) if (title == kItems[i].title) index = i;
            if (index < 0) continue;
            ImGui::PushID(index);
            if (ImGui::Button(title.c_str())) g_revealRequest = index;
            ImGui::PopID();
            ImGui::SameLine();
        }
        ImGui::NewLine();
        (void)width;
    }

    void DrawAbout(float) {
        ImGui::Text("ZAVIRIA, версия %s", kVersion);
        ImGui::TextDisabled("Создатель: Зефир");
        if (ImGui::Button("страница на GitHub")) ShellExecuteW(nullptr, L"open", L"https://github.com/zephiro4ka/ZAVIRIA-Voice-assistant", nullptr, nullptr, SW_SHOWNORMAL);
    }

    bool IsAdvanced(const char* title) {
        static const char* kTitles[] = { "Время на размышления", "Размышления", "Seed", "Глаза модели", "Слои на видеокарте", "Потоки процессора", "Размер контекста",
            "Запросов одновременно", "Свои параметры движка", "Применить", "Загружать при запуске", "Освобождать в играх", "Эффект окна", "Плотность фона", "Затемнение обоев",
            "Цвета по обоям", "Скорость анимации", "Анимировать в неактивном окне", "Цвет анимации", "Цвет фона", "Стекло", "Подложка под кнопками окна", "Высота нейроголоса",
            "Высота голосов Windows", "Как произносить имя вслух", "Своё приложение Discord" };
        const std::string name = title;
        if (name.find("простыми словами") != std::string::npos || name == "Как это работает") return true;
        if (name.rfind("Разговор:", 0) == 0 || name.rfind("Задачи:", 0) == 0) return true;
        for (const char* t : kTitles) if (name == t) return true;
        return false;
    }

    // Вторичные настройки: на странице раздела прячутся под строку «Дополнительно» в конце (поиск находит их как обычно).
    bool IsSecondary(const char* title) {
        static const char* kTitles[] = {
            "Обучение", "Запускать сразу в фоне", "Поисковик", "Поиск файлов", "Контроль памяти", "Управление процессами",
            "Токен бота", "Кому можно", "Код для опасных команд", "Уведомления в телеграме", "Блокировать при «Выключить»",
            "Показывать музыку", "Показывать видео", "Телеграм: по шагам",
            "Отвечать через облако", "Адрес API", "Ключ API", "Модель в облаке", "Проверить облако", "Освобождать видеокарту",
            "Точный режим: температура", "База знаний", "Во время игры",
            "Свой голос", "Пауза — конец фразы", "Реакция на кашель и чих", "Сама определять язык",
            "Валюта курсов", "Вид виджетов", "Как переводить", "Открывать коротким нажатием",
            "Настройки по умолчанию", "Журнал", "Удалить программу", "Внешний вид файлом", "Подложка под кнопками окна" };
        for (const char* t : kTitles) if (!std::strcmp(t, title)) return true;
        return false;
    }
    bool g_moreOpen[32] = {}; // «Дополнительно» раскрыто на странице (по номеру страницы)

    // видимая полоса списка карточек: края в ней растворяются (Theme::FadeEdges)
    float g_viewTop = 0.0f, g_viewBottom = 0.0f;

    // за плашкой видно тетрадь с каракулями, поэтому не совсем плотная
    // плашка в прокручиваемом списке: true — нарисована полосками (вышла за край), false — целиком помещается
    bool Strips(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 fill, ImU32 edge, ImU32 topEdge, float rounding) {
        const float top = g_viewTop, bottom = g_viewBottom;
        if (top >= bottom || Theme::Style() != 0 || (a.y >= top - Px(40) && b.y <= bottom + Px(40))) return false;
        // карточка длиннее окна: растворение идёт по вершинам, а у большого прямоугольника они далеко за краем —
        // и вся плашка пропадала. Рисуем видимую часть полосками, тогда края тают плавно.
        const float y0 = std::max(a.y, top - Px(2)), y1 = std::min(b.y, bottom + Px(2));
        if (y1 <= y0) return true;
        const float step = Px(14);
        for (float y = y0; y < y1;) {
            const bool first = y == a.y, last = y1 == b.y && y1 - y <= std::max(step, rounding) * 2.0f;
            const float next = last ? y1 : std::min(y1, y + (first ? std::max(step, rounding) : step));
            const ImDrawFlags flags = (first ? ImDrawFlags_RoundCornersTop : 0) | (next == b.y ? ImDrawFlags_RoundCornersBottom : 0);
            dl->AddRectFilled(ImVec2(a.x, y), ImVec2(b.x, next), fill, flags ? rounding : 0.0f, flags ? flags : ImDrawFlags_RoundCornersNone);
            const float s0 = first ? y + rounding : y, s1 = next == b.y ? next - rounding : next;
            if (s1 > s0) { // боковые края
                dl->AddLine(ImVec2(a.x + Px(0.5f), s0), ImVec2(a.x + Px(0.5f), s1), edge, Px(1));
                dl->AddLine(ImVec2(b.x - Px(0.5f), s0), ImVec2(b.x - Px(0.5f), s1), edge, Px(1));
            }
            y = next;
        }
        if (a.y >= y0) { // верхний край с углами виден
            dl->PathArcTo(ImVec2(a.x + rounding, a.y + rounding), rounding - Px(0.5f), IM_PI, IM_PI * 1.5f);
            dl->PathArcTo(ImVec2(b.x - rounding, a.y + rounding), rounding - Px(0.5f), IM_PI * 1.5f, IM_PI * 2.0f);
            dl->PathStroke(topEdge, 0, Px(1));
        }
        if (b.y <= y1) {
            dl->PathArcTo(ImVec2(b.x - rounding, b.y - rounding), rounding - Px(0.5f), 0.0f, IM_PI * 0.5f);
            dl->PathArcTo(ImVec2(a.x + rounding, b.y - rounding), rounding - Px(0.5f), IM_PI * 0.5f, IM_PI);
            dl->PathStroke(edge, 0, Px(1));
        }
        return true;
    }

    void GlassPanel(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, bool scrolled) {
        const ImU32 base = Theme::Surface(1.05f), fill = (base & ~IM_COL32_A_MASK) | (205u << IM_COL32_A_SHIFT);
        if (scrolled && Strips(dl, a, b, fill, Theme::Overlay(Theme::Paper() ? 16 : 18), Theme::Overlay(Theme::Paper() ? 26 : 34), rounding)) return;
        Theme::Plate(dl, a, b, fill, rounding);
    }

    // Разделитель, будто проведённый карандашом
    void PencilLine(ImDrawList* dl, float x0, float x1, float y, float seed) {
        ImVec2 points[64];
        const int count = 64;
        for (int i = 0; i < count; ++i) {
            const float k = static_cast<float>(i) / (count - 1), x = x0 + (x1 - x0) * k;
            points[i] = ImVec2(x, y + std::sin(k * 19.0f + seed * 1.7f) * Px(0.9f) + std::sin(k * 47.0f + seed) * Px(0.45f));
        }
        dl->AddPolyline(points, count, Theme::Overlay(24), 0, Px(1.1f));
    }

    std::string FirstSentence(const std::string& text) {
        const size_t dot = text.find_first_of(".!?");
        return dot == std::string::npos ? text : text.substr(0, dot);
    }

    std::string FitLine(ImFont* font, const std::string& text, float width) {
        if (Widgets::TextSize(font, text.c_str()).x <= width) return text;
        std::wstring w = Text::ToWide(text);
        while (!w.empty() && Widgets::TextSize(font, (Text::ToUtf8(w) + "…").c_str()).x > width) w.pop_back();
        return Text::ToUtf8(w) + "…";
    }

    const char* GroupTitle(const char* title) {
        struct Pair { const char* item; const char* group; };
        static const Pair kGroups[] = {
            { "Имя помощницы", "Помощница" }, { "Версия", "Обновления" }, { "Запускать вместе с Windows", "Запуск" }, { "Поисковик", "Поиск" }, { "Контроль памяти", "Память" },
            { "Телеграм-бот", "Telegram" }, { "Показывать активность в Discord", "Discord" },
            { "Характер", "Поведение" }, { "Скачать нейросеть", "Нейросеть" }, { "Отвечать через облако", "Облачный ИИ" }, { "Модель распознавания", "Распознавание" }, { "Голос", "Озвучка" },
            { "Островок «Сейчас играет»", "Музыка" }, { "Окно нагрузки", "Нагрузка" },
            { "Показывать виджеты", "На главном экране" },
            { "Фон", "Фон" }, { "Тема", "Цвета" }, { "Эффект окна", "Окно" }, { "Шрифт", "Текст" },
        };
        for (const Pair& pair : kGroups) if (std::strcmp(pair.item, title) == 0) return pair.group;
        return nullptr;
    }

    // Карточка раздела: заголовок, пояснение и его настройки (только подходящие под поиск)
    void DrawCard(Section section, const std::wstring& query, float width) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        // без большой карточки вокруг раздела: заголовок прямо на странице, под ним — островки групп (как в Telegram и Windows 11)
        // как у Astra: раздел — одна большая карточка, внутри строки через тонкие линии
        const float pad = Theme::Aurora() ? Px(6) : Px(18), inner = width - pad * 2; // минимализм: группы — во всю ширину колонки
        const ImVec2 start = ImGui::GetCursorScreenPos();

        dl->ChannelsSplit(3); // 0 — карточка раздела, 1 — подложки плиток, 2 — содержимое
        dl->ChannelsSetCurrent(2);
        ImGui::SetCursorScreenPos(ImVec2(start.x + pad, start.y + pad));
        ImGui::BeginGroup();
        const ImVec2 head = ImGui::GetCursorScreenPos();
        const float tile = Px(26);
        // шапка карточки: тонкий значок, жирный заголовок, под ним пояснение моноширинным
        const bool pageMode = g_page >= 0 && query.empty();
        if (!pageMode) { // в разделе-странице название уже крупно сверху
            Widgets::DrawIcon(dl, kInfo[section].icon, ImVec2(head.x + tile * 0.5f, head.y + Theme::title->LegacySize * 0.5f), Px(17), Theme::kInkSoft);
            Widgets::Text(dl, Theme::title, ImVec2(head.x + tile + Px(6), head.y - Px(2)), Theme::kInk, kInfo[section].name);
        }
        if (section == PhoneSync && !pageMode && !Theme::Aurora()) { // в минимализме плашка уже стоит в строке — вторая наезжала на название
            const float nameW = Theme::title->CalcTextSizeA(Theme::title->LegacySize, FLT_MAX, 0.0f, Lang::Tr(kInfo[section].name)).x;
            SoonBadge(dl, ImVec2(head.x + tile + Px(16) + nameW, head.y + Px(2)), Theme::semibold);
        }
        // описание раздела под заголовком убрано — только название (её просьба: меньше подробностей)
        // редкие настройки прячутся за стрелочкой в шапке раздела
        if (false) { // «показать редкие настройки» убрано по её просьбе: редкие настройки больше не показываются
            ImGui::SetCursorScreenPos(ImVec2(head.x + inner - ImGui::GetFrameHeight(), head.y));
            Chevron(kInfo[section].name, &g_more[section]);
            if (ImGui::IsItemHovered()) Widgets::Tooltip(g_more[section] ? "скрыть редкие настройки" : "показать редкие настройки");
        }
        // «ИИ и голос»: галочка в шапке — нейросеть вкл/выкл; выключена — раздел свёрнут под стрелочку
        static bool s_aiOpen = false;
        bool aiCollapsed = false;
        if (section == AiVoice && query.empty() && (g_cardPage < 0 || g_cardPage == MAi)) {
            bool on = Ai::Enabled();
            const float tw = Widgets::TextSize(Theme::semibold, Lang::Tr("нейросеть")).x;
            // переключатель — сразу за заголовком раздела, а не у правого края (её просьба: ближе к словам)
            const float nameW = Theme::title->CalcTextSizeA(Theme::title->LegacySize, FLT_MAX, 0.0f, Lang::Tr(kInfo[section].name)).x;
            const ImVec2 tg(pageMode ? head.x : head.x + tile + Px(6) + nameW + Px(16), head.y);
            if (Widgets::Toggle("##aiOn", tg, &on, Theme::Accent().WithAlpha(1.0f))) { Ai::SetEnabled(on); s_aiOpen = false; }
            Widgets::Text(dl, Theme::semibold, ImVec2(ImGui::GetItemRectMax().x + Px(8), tg.y + Px(2)), on ? Theme::kInk : Theme::kInkMuted, "нейросеть");
            (void)tw;
            if (!on) {
                ImGui::SetCursorScreenPos(ImVec2(head.x + inner - ImGui::GetFrameHeight(), head.y));
                Chevron("##aiMore", &s_aiOpen);
                if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr(s_aiOpen ? "свернуть" : "показать настройки"));
                aiCollapsed = !s_aiOpen;
            }
        }
        // «Оверлей» и «Виджеты»: переключатель в шапке — включить или выключить весь раздел разом
        if (((section == OverlayPage && g_cardPage < 0) || section == WidgetsSection) && query.empty()) {
            const char* sec = section == OverlayPage ? "overlay" : "widgets";
            const char* key = section == OverlayPage ? "all" : "show";
            bool on = Config::Value(sec, key, "1") == "1";
            const float nameW = Theme::title->CalcTextSizeA(Theme::title->LegacySize, FLT_MAX, 0.0f, Lang::Tr(kInfo[section].name)).x;
            const ImVec2 tg(pageMode ? head.x : head.x + tile + Px(6) + nameW + Px(16), head.y);
            if (Widgets::Toggle(section == OverlayPage ? "##allOverlay" : "##allWidgets", tg, &on, Theme::Accent().WithAlpha(1.0f))) {
                Config::SetValue(sec, key, on ? "1" : "0");
                if (section == OverlayPage) { Config::ForgetSection("overlay"); Overlay::Reload(); Notch::Reload(); } // круговое меню само перечитает раз в несколько секунд
            }
            Widgets::Text(dl, Theme::semibold, ImVec2(ImGui::GetItemRectMax().x + Px(8), tg.y + Px(2)), on ? Theme::kInk : Theme::kInkMuted,
                          section == OverlayPage ? "все оверлеи" : "все виджеты");
        }
        bool sectionCollapsed = false;
        if (query.empty() && g_page < 0 && !(section == AiVoice && !Ai::Enabled())) {
            bool open = !SectionCollapsed(section);
            const float nameW = Theme::title->CalcTextSizeA(Theme::title->LegacySize, FLT_MAX, 0.0f, Lang::Tr(kInfo[section].name)).x;
            ImGui::SetCursorScreenPos(ImVec2(head.x, head.y - Px(2)));
            ImGui::PushID(section);
            if (ImGui::InvisibleButton("##sectionName", ImVec2(tile + Px(6) + nameW, Theme::title->LegacySize + Px(4)))) open = !open;
            if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::SetCursorScreenPos(ImVec2(head.x + inner - ImGui::GetFrameHeight(), head.y));
            Chevron("##sectionFold", &open);
            if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr(open ? "свернуть раздел" : "развернуть раздел"));
            ImGui::PopID();
            if (open == SectionCollapsed(section)) SetSectionCollapsed(section, !open);
            sectionCollapsed = !open;
            if (sectionCollapsed) { // сколько внутри — тихой подписью у стрелочки
                int n = 0;
                for (const Item& it : kItems) if (it.section == section && !IsAdvanced(it.title)) ++n;
                char line[64];
                snprintf(line, sizeof(line), Lang::Tr("%d настроек"), n);
                const ImVec2 ts = Widgets::TextSize(Theme::semibold, line);
                Widgets::Text(dl, Theme::semibold, ImVec2(head.x + inner - ImGui::GetFrameHeight() - Px(10) - ts.x, head.y + Px(3)), Theme::kInkMuted, line);
            }
        }
        if (sectionCollapsed) aiCollapsed = true; // дальше — тот же путь, что у свёрнутого «ИИ и голос»: только шапка
        ImGui::SetCursorScreenPos(head);
        const bool headToggle = (section == AiVoice && (g_cardPage < 0 || g_cardPage == MAi)) || (section == OverlayPage && g_cardPage < 0) || section == WidgetsSection;
        ImGui::Dummy(ImVec2(inner, pageMode && !headToggle ? 0.0f : Theme::title->LegacySize + Px(8)));
        const float gridLeft = head.x;
        float gridTop = ImGui::GetCursorScreenPos().y, gridRow = 0;
        int blockIndex = 0;
        bool hasMore = false;

        ImVec2 glowMin(0, 0), glowMax(0, 0);
        // строки собираются в островки по группам (как в Telegram); рисуются под строками, когда известна высота
        struct Span { float top, bottom; };
        std::vector<Span> islands;
        float islandTop = -1.0f;
        auto closeIsland = [&](float bottomY) { if (islandTop >= 0.0f && bottomY > islandTop + 1.0f) islands.push_back({ islandTop, bottomY }); islandTop = -1.0f; };
        const bool cozyLines = Theme::Cozy(); (void)cozyLines;
        // Настройки — плитками слева направо: сверху название, под ним (или справа, у переключателей) управление.
        // Подробности — только во всплывающей подсказке у названия. Широкие (списки, темы, модели) — на всю строку.
        const bool minimal = Theme::Aurora(); // «компактный минимализм»: одна колонка спокойных строк, под названием — короткое пояснение
        const int cols = minimal ? 1 : inner >= Px(900) ? 2 : 1; // плотными строками (её выбор): название слева, управление справа
        const float tileGap = minimal ? Px(2) : Px(6), tileW0 = (inner - tileGap * (cols - 1)) / cols, tp = minimal ? Px(11) : Px(8); // плотно: меньше пустого места
        static std::unordered_set<std::string> s_autoWide; // управление не влезло в плитку — эта настройка на всю строку
        auto isWide = [&](const std::string& name) {
            return s_autoWide.count(name) || name.find("простыми словами") != std::string::npos || name.find("по шагам") != std::string::npos || name == "Как это работает" || name == "Скачать нейросеть" ||
                   name == "Модель распознавания" || name == "Свой голос" || name == "Любимый цвет" || name == "Полная кастомизация" || 
                   name == "Окно нагрузки" || name == "Где островок" || name == "Часто настраиваешь" || name == "Управление телефоном" || name == "Что в круговом меню";
        };
        // Порядок строк: основные, затем строка «Дополнительно · N», под ней (если раскрыта) вторичные.
        // Подсвеченную («где эта настройка?») вторичную раскрываем сами.
        std::vector<const Item*> order;
        int moreAt = -1, moreCount = 0;
        const int morePage = std::clamp(g_cardPage, 0, 31);
        {
            const bool splitMore = minimal && g_cardPage >= 0 && query.empty();
            std::vector<const Item*> later;
            for (const Item& it : kItems) {
                if (it.section != section || !Matches(it, query) || (g_cardPage >= 0 && MPageOf(it) != g_cardPage)) continue;
                if (Collapsed(it.title) && query.empty() && &it - kItems != g_reveal) continue;
                if (IsAdvanced(it.title)) continue;
                if (splitMore && IsSecondary(it.title)) { later.push_back(&it); if (&it - kItems == g_reveal) g_moreOpen[morePage] = true; }
                else order.push_back(&it);
            }
            if (!later.empty()) {
                moreAt = static_cast<int>(order.size());
                moreCount = static_cast<int>(later.size());
                if (g_moreOpen[morePage]) order.insert(order.end(), later.begin(), later.end());
            }
        }
        // заранее: сколько плиток в каждом ряду — неполный ряд растягивается на всю ширину, без пустого места справа
        std::unordered_map<const Item*, float> rowWidth;
        {
            std::vector<const Item*> row;
            auto close = [&] { for (const Item* it : row) rowWidth[it] = (inner - tileGap * (row.size() - 1)) / row.size(); row.clear(); };
            for (size_t oi = 0; oi < order.size(); ++oi) {
                const Item& item = *order[oi];
                if (static_cast<int>(oi) == moreAt) close();
                if (query.empty() && GroupTitle(item.title)) close();
                if (isWide(item.title)) { close(); continue; }
                row.push_back(&item);
                if (static_cast<int>(row.size()) == cols) close();
            }
            close();
        }
        int col = 0;
        float rowMax = 0.0f;
        int compactCol = 0; // компактные строки: колонка в сетке (0 — новая строка сетки)
        const int compactCols = minimal && inner >= Px(600) ? 2 : 1;
        const float compactH = Px(40), compactGap = Px(6);
        auto closeCompact = [&] { if (compactCol > 0) { gridTop += compactH + compactGap; compactCol = 0; } };
        struct Pending { ImVec2 a; float w; bool over; };
        std::vector<Pending> pending;
        auto flushRow = [&]() {
            if (pending.empty() && col == 0) return;
            dl->ChannelsSetCurrent(1);
            for (const Pending& p : pending) {
                if (p.over && !minimal) dl->AddRectFilled(p.a, ImVec2(p.a.x + p.w, p.a.y + rowMax), Theme::Overlay(10), Px(8)); // в минимализме подсветка своя, плавная // «минимализм»: подложка только под мышкой
                dl->AddLine(ImVec2(p.a.x + Px(8), p.a.y + rowMax + Px(1)), ImVec2(p.a.x + p.w - Px(8), p.a.y + rowMax + Px(1)), Theme::Overlay(14), Px(1)); // строки — списком
            }
            dl->ChannelsSetCurrent(2);
            pending.clear();
            if (col > 0) gridTop += rowMax + tileGap;
            col = 0; rowMax = 0.0f;
        };
        for (size_t oi = 0; oi <= order.size(); ++oi) {
            if (aiCollapsed) break; // нейросеть выключена и раздел свёрнут
            if (static_cast<int>(oi) == moreAt) { // строка «Дополнительно · N»: раскрывает вторичные настройки на месте
                closeCompact();
                flushRow();
                closeIsland(gridTop);
                gridTop += Px(14);
                const ImVec2 m0(gridLeft, gridTop), m1(gridLeft + inner, gridTop + Px(40));
                ImGui::SetCursorScreenPos(m0);
                ImGui::PushID("##moreRow");
                if (ImGui::InvisibleButton("##more", ImVec2(inner, Px(40)))) g_moreOpen[morePage] = !g_moreOpen[morePage];
                const bool hot = ImGui::IsItemHovered();
                ImGui::PopID();
                if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                dl->ChannelsSetCurrent(1);
                dl->AddRectFilled(m0, m1, Theme::Line(hot ? 0.9f : 0.45f), Px(12));
                dl->ChannelsSetCurrent(2);
                char label[96];
                snprintf(label, sizeof(label), "%s · %d", Lang::Tr(g_moreOpen[morePage] ? "Скрыть дополнительные" : "Дополнительно"), moreCount);
                const float fs = Px(14.5f);
                dl->AddText(Theme::semibold, fs, ImVec2(m0.x + Px(18), (m0.y + m1.y) * 0.5f - fs * 0.6f), hot ? Theme::kInk : Theme::kInkSoft, label);
                const ImVec2 c(m1.x - Px(22), (m0.y + m1.y) * 0.5f);
                const float s = Px(4.5f), f = g_moreOpen[morePage] ? -1.0f : 1.0f;
                dl->AddLine(ImVec2(c.x - s, c.y - s * 0.5f * f), ImVec2(c.x, c.y + s * 0.5f * f), Theme::kInkSoft, Px(1.6f));
                dl->AddLine(ImVec2(c.x, c.y + s * 0.5f * f), ImVec2(c.x + s, c.y - s * 0.5f * f), Theme::kInkSoft, Px(1.6f));
                gridTop = m1.y + Px(10);
                blockIndex = 0; // первая вторичная группа — без лишнего отступа
            }
            if (oi == order.size()) break;
            const Item& item = *order[oi];
            const bool glowing = &item - kItems == g_reveal;
            const std::string name = item.title;
            const bool wide = isWide(name);
            const float tileW = rowWidth.count(&item) ? rowWidth[&item] : tileW0;
            if (query.empty())
                if (const char* group = GroupTitle(item.title)) {
                    closeCompact();
                    flushRow();
                    closeIsland(gridTop);
                    gridTop += blockIndex ? Px(10) : Px(2);
                    if (Theme::Aurora()) { // «Аврора»: мелко, заглавными, с разрядкой
                        gridTop += Px(6);
                        Theme::GroupCaption(dl, ImVec2(gridLeft + Px(2), gridTop), Lang::Tr(group));
                        gridTop += Theme::Mk(11) + Px(12);
                    } else { // подпись группы — моноширинная, тихим цветом
                    const ImVec2 chip = Widgets::TextSize(Theme::mono, group);
                    Widgets::Text(dl, Theme::mono, ImVec2(gridLeft + Px(8), gridTop), Theme::Accent().Mix(Theme::Paper() ? Theme::Color{ 30, 18, 24 } : Theme::Color{ 255, 255, 255 }, Theme::Paper() ? 0.35f : 0.45f).WithAlpha(1.0f), group);
                    gridTop += chip.y + Px(5);
                    }
                }
            if (islandTop < 0.0f) islandTop = gridTop;
            if (minimal && IsCompactRow(item.title)) { // компактно: значок 28 + название + переключатель; щелчок по всей строке
                flushRow();
                if (compactCol == 0) gridTop += Px(4);
                const float cw = (inner - compactGap * (compactCols - 1)) / compactCols;
                const ImVec2 c0(gridLeft + compactCol * (cw + compactGap), gridTop), c1(c0.x + cw, c0.y + compactH);
                ImGui::PushID(item.title);
                const bool cover = ImGui::IsMouseHoveringRect(c0, c1) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
                static std::unordered_map<std::string, float> s_cellHot;
                const float hot = Theme::Motion::To(s_cellHot[name], cover ? 1.0f : 0.0f, ImGui::GetIO().DeltaTime, Theme::Motion::kFast);
                dl->ChannelsSetCurrent(1);
                if (hot > 0.01f) dl->AddRectFilled(c0, c1, Theme::Line(0.6f * hot), Px(12));
                dl->ChannelsSetCurrent(2);
                Glyphs::Tone tone;
                const Glyphs::Id gid = Glyphs::ForTitle(item.title, &tone);
                Glyphs::Badge(dl, gid, tone, ImVec2(c0.x + Px(10) + Px(14), (c0.y + c1.y) * 0.5f), Px(28), Theme::Light() ? Theme::SurfaceSolid() : Theme::Background(0).Mix({ 255, 255, 255 }, 0.06f).WithAlpha(1.0f));
                const std::string title = Text::Brand(item.title, Config::Get().assistant);
                dl->AddText(Theme::semibold, Px(14), ImVec2(c0.x + Px(48), (c0.y + c1.y) * 0.5f - Px(8)), Theme::kInk, title.c_str());
                if (cover && item.hint && *item.hint) Widgets::Tooltip("%s", Lang::Tr(item.hint));
                Widgets::SetNextToggleHit(c0, c1);
                ImGui::SetCursorScreenPos(ImVec2(c1.x - Px(12) - Px(34), (c0.y + c1.y) * 0.5f - Px(9)));
                ImGui::BeginGroup();
                item.draw(Px(34));
                ImGui::EndGroup();
                ImGui::PopID();
                if (glowing) { glowMin = c0; glowMax = c1; }
                if (++compactCol >= compactCols) { gridTop += compactH + compactGap; compactCol = 0; }
                ++blockIndex;
                continue;
            }
            closeCompact();
            static std::unordered_map<std::string, float> s_controlWidth, s_rowTall;
            if (wide) flushRow();
            const float w = wide ? inner : tileW;
            const ImVec2 a(gridLeft + (wide ? 0.0f : col * (tileW + tileGap)), gridTop);
            float tall = s_rowTall[name];
            const float viewTop = ImGui::GetWindowPos().y, viewBottom = viewTop + ImGui::GetWindowHeight();
            const bool skip = tall > 0 && !glowing && (gridTop + tall < viewTop - Px(200) || gridTop > viewBottom + Px(200)); // далеко за экраном — не рисуем
            if (!skip) {
                const ImVec2 b(a.x + w, a.y + std::max(tall, wide ? tall : rowMax));
                const bool over = ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
                ImGui::PushID(item.title);
                const std::string title = Text::Brand(item.title, Config::Get().assistant), hint = Lang::IsEnglish() ? std::string(Lang::Tr(item.hint)) : Text::Brand(item.hint, Config::Get().assistant);
                float& control = s_controlWidth[name];
                const bool rightControl = item.inlineControl || !wide; // всё, что влезает, — справа от названия, одной строкой
                const float iconW = minimal ? Px(52) : Px(34); // свой двухтонный значок; в минимализме — в кружке 40
                {
                    Glyphs::Tone tone;
                    const Glyphs::Id gid = Glyphs::ForTitle(item.title, &tone);
                    if (minimal) Glyphs::Badge(dl, gid, tone, ImVec2(a.x + Px(10) + Px(20), std::round(a.y + std::min(tall > 0 ? tall * 0.5f : Px(28), Px(28)))), Px(36),
                                               Theme::Light() ? Theme::SurfaceSolid() : Theme::Background(0).Mix({ 255, 255, 255 }, 0.06f).WithAlpha(1.0f));
                    else {
                        const float lineMid = a.y + tp + (rightControl ? Px(5) : Px(2)) + Theme::semibold->LegacySize * 0.5f;
                        Glyphs::Draw(dl, gid, ImVec2(a.x + tp + Px(10), lineMid), Px(20), Theme::Tone(tone).WithAlpha(1.0f), Theme::SurfaceSolid());
                    }
                }
                const float titleW = (rightControl ? w - tp * 2 - control - Px(12) : w - tp * 2) - iconW;
                const ImVec2 tpos(a.x + tp + iconW, a.y + tp);
                float bottom = a.y + tp + Theme::semibold->LegacySize + Px(2);
                if (minimal) { // название 15 px, под ним одна строка пояснения тише; строка под мышкой чуть подсвечена
                    const auto fit = [](ImFont* f, float size, std::string s, float width) {
                        while (s.size() > 1 && f->CalcTextSizeA(size, FLT_MAX, 0.0f, s.c_str()).x > width) {
                            std::wstring ws = Text::ToWide(s);
                            if (ws.size() < 2) break;
                            ws.resize(ws.size() - 2);
                            s = Text::ToUtf8(ws) + "…";
                        }
                        return s;
                    };
                    static std::unordered_map<std::string, float> s_rowHot; // наведение строки — плавно (Motion::kFast)
                    const float hot = Theme::Motion::To(s_rowHot[name], over ? 1.0f : 0.0f, ImGui::GetIO().DeltaTime, Theme::Motion::kFast);
                    if (hot > 0.01f && tall > 0) {
                        dl->ChannelsSetCurrent(1);
                        dl->AddRectFilled(ImVec2(a.x + Px(2), a.y + Px(2)), ImVec2(a.x + w - Px(2), a.y + tall - Px(2)), Theme::Line(0.55f * hot), Px(10));
                        dl->ChannelsSetCurrent(2);
                    }
                    const float ts = Px(16), ss = Px(13.5f); // название 16, пояснение 13,5
                    const std::string sub = hint.empty() ? std::string() : FirstSentence(hint);
                    const float ty = sub.empty() ? a.y + Px(28) - ts * 0.6f : tpos.y;
                    dl->AddText(Theme::semibold, ts, ImVec2(tpos.x, ty), Theme::kInk, fit(Theme::semibold, ts, title, titleW).c_str());
                    if (!sub.empty()) dl->AddText(Theme::body, ss, ImVec2(tpos.x, ty + ts + Px(4)), Theme::kInkMuted, fit(Theme::body, ss, sub, titleW).c_str());
                    if (!hint.empty() && sub != hint && ImGui::IsMouseHoveringRect(tpos, ImVec2(tpos.x + titleW, ty + ts + ss + Px(8))))
                        Widgets::Tooltip("%s", hint.c_str());
                    bottom = std::max(ty + ts + (sub.empty() ? Px(4) : ss + Px(6)), a.y + Px(56) - tp); // строка не ниже 56
                } else {
                Widgets::Text(dl, Theme::semibold, ImVec2(tpos.x, tpos.y + (rightControl ? Px(5) : Px(2))), over ? Theme::kInk : Theme::kInkSoft, FitLine(Theme::semibold, title, titleW).c_str()); // в строке — по середине управления
                if (!hint.empty() && ImGui::IsMouseHoveringRect(tpos, ImVec2(tpos.x + titleW, tpos.y + Theme::semibold->LegacySize + Px(6))))
                    Widgets::Tooltip("%s", hint.c_str()); // подробности — по наведению, а не текстом
                }
                if (rightControl) {
                    ImGui::SetCursorScreenPos(ImVec2(a.x + w - (minimal ? Px(18) : tp) - control, minimal ? a.y + Px(28) - (item.inlineControl ? Px(9) : Px(17)) : a.y + tp + (item.inlineControl ? Px(3) : Px(-4)))); // по середине строки
                    ImGui::BeginGroup();
                    if (minimal) ImGui::PushFont(Theme::body, Px(Theme::kControlText)); // минимализм: текст в управлении — Theme::kControlText
                    item.draw(item.inlineControl ? w * 0.5f : std::min(w * 0.5f, Px(320)));
                    if (minimal) ImGui::PopFont();
                    ImGui::EndGroup();
                    { // ширина управления только растёт: если от места зависит перенос кнопок, строка иначе дрожит кадр за кадром
                        const float measured = ImGui::GetItemRectSize().x;
                        if (measured > control || measured < control - Px(80)) control = measured;
                    }
                    if (!wide && control > w - tp * 2 - Px(110)) s_autoWide.insert(name); // названию не остаётся места — на всю строку
                    bottom = std::max(bottom, ImGui::GetItemRectMax().y);
                } else {
                    ImGui::SetCursorScreenPos(ImVec2(a.x + tp, bottom + Px(6)));
                    ImGui::BeginGroup();
                    if (minimal) ImGui::PushFont(Theme::body, Px(Theme::kControlText));
                    item.draw(w - tp * 2);
                    if (minimal) ImGui::PopFont();
                    ImGui::EndGroup();
                    bottom = std::max(bottom, ImGui::GetItemRectMax().y);
                    if (!wide && ImGui::GetItemRectMax().x > a.x + w - Px(2)) s_autoWide.insert(name);
                }
                ImGui::PopID();
                tall = bottom + tp - a.y;
                s_rowTall[name] = tall;
                if (wide && over && !minimal) { dl->ChannelsSetCurrent(1); dl->AddRectFilled(a, ImVec2(a.x + w, a.y + tall), Theme::Overlay(10), Px(10)); dl->ChannelsSetCurrent(2); }
                else pending.push_back({ a, w, over });
                if (glowing) {
                    glowMin = a; glowMax = ImVec2(a.x + w, a.y + tall);
                    if (g_revealScroll) { // доехать, чтобы блок был в верхней трети
                        g_scrollTo = ImGui::GetScrollY() + (a.y - ImGui::GetWindowPos().y) - ImGui::GetWindowHeight() * 0.3f;
                        g_revealScroll = false;
                    }
                }
            }
            if (wide) gridTop += tall + tileGap;
            else { rowMax = std::max(rowMax, tall); if (++col >= cols) flushRow(); }
            ++blockIndex;
        }
        closeCompact();
        flushRow();
        closeIsland(gridTop);
        {
            ImGui::SetCursorScreenPos(ImVec2(gridLeft, gridTop + gridRow + Px(10)));
            ImGui::Dummy(ImVec2(inner, 0));
        }
        ImGui::EndGroup();

        const ImVec2 cardMax(start.x + width, ImGui::GetItemRectMax().y + pad - Px(14));
        dl->ChannelsSetCurrent(0);
        // вариант A: у каждой группы свой островок (как в Telegram), без большой карточки вокруг раздела
        for (const Span& s : islands)
            if (!minimal) Theme::Plate(dl, ImVec2(gridLeft - Px(6), s.top - Px(4)), ImVec2(gridLeft + inner + Px(6), s.bottom - Px(2)), Theme::Surface(0.9f), Px(16));
            else {
                const ImVec2 g0(gridLeft - Px(6), s.top - Px(4)), g1(gridLeft + inner + Px(6), s.bottom - Px(2));
                dl->AddRectFilled(g0, g1, Theme::Light() ? Theme::SurfaceSolid() : IM_COL32(255, 255, 255, 11), Px(20));
                dl->AddRect(g0, g1, Theme::Line(Theme::Light() ? 0.9f : 1.0f), Px(20), 0, Px(1));
            }
        (void)&GlassPanel;
        if (glowMax.x > glowMin.x) { // оранжевое свечение: пульсирует и плавно гаснет
            const float t = g_revealTime;
            const float fade = std::min(1.0f, t * 4.0f) * std::clamp((kRevealSeconds - t) / 1.5f, 0.0f, 1.0f);
            const float pulse = 0.65f + 0.35f * std::sin(t * 5.0f);
            for (int i = 3; i >= 1; --i) // мягкий ореол
                dl->AddRect(ImVec2(glowMin.x - Px(2.0f * i), glowMin.y - Px(2.0f * i)), ImVec2(glowMax.x + Px(2.0f * i), glowMax.y + Px(2.0f * i)),
                    Orange(fade * pulse * 0.12f * (4 - i)), Px(14 + 2.0f * i), 0, Px(2));
            dl->AddRectFilled(glowMin, glowMax, Orange(fade * pulse * 0.13f), Px(14));
            dl->AddRect(glowMin, glowMax, Orange(fade * (0.55f + 0.35f * pulse)), Px(14), 0, Px(1.6f));
        }
        dl->ChannelsMerge();
        ImGui::SetCursorScreenPos(ImVec2(start.x, cardMax.y + Px(16)));
        ImGui::Dummy(ImVec2(width, 0));
    }

    // ---------------------------------------------------------------- главная настроек (её выбор — вариант F):
    // сверху быстрые плитки-переключатели, как шторка телефона, ниже — разделы островком с цветными значками и подсказкой, что внутри
    // item — где эта настройка (ПКМ по плитке открывает раздел и подсвечивает её); section — если отдельной строки нет
    struct QuickTile { const char* name; Icon icon; bool (*get)(); void (*set)(bool); const char* item; int section; };
    bool IniOn(const char* s, const char* k, const char* d) { return Config::Value(s, k, d) == "1"; }
    const QuickTile kQuick[] = {
        { "Нейросеть", Icon::Spark, [] { return Ai::Enabled(); }, [](bool on) { Ai::SetEnabled(on); }, "Нейросеть", AiVoice },
        { "Слушать всегда", Icon::Wave, [] { return Config::Get().wakeWord; }, [](bool on) { Config::Update([&](Settings& x) { x.wakeWord = on; }); }, nullptr, -1 },
        { "Островок", Icon::Layers, [] { return IniOn("overlay", "notch", "1"); }, [](bool on) { Config::SetValue("overlay", "notch", on ? "1" : "0"); Overlay::Reload(); }, "Островок Ани у края экрана", OverlayPage },
        { "Окно нагрузки", Icon::Grid, [] { return IniOn("overlay", "res", "0"); }, [](bool on) { Config::SetValue("overlay", "res", on ? "1" : "0"); Overlay::Reload(); }, "Окно нагрузки", OverlayPage },
        { "Круговое меню", Icon::Spark, [] { return IniOn("pie", "enabled", "1"); }, [](bool on) { Config::SetValue("pie", "enabled", on ? "1" : "0"); }, "Круговое меню", OverlayPage },
        { "Виджеты", Icon::Home, [] { return IniOn("widgets", "show", "1"); }, [](bool on) { Config::SetValue("widgets", "show", on ? "1" : "0"); }, nullptr, WidgetsSection },
        { "Тёмная тема", Icon::Sun, [] { return Theme::Mode() == 0; },
          [](bool on) { Theme::SetMode(on ? 0 : 1); Theme::ReloadOptions(); }, "Готовые варианты", Appearance },
        { "Контроль памяти", Icon::Layers, [] { return IniOn("memory", "cap", "0"); }, [](bool on) { Config::SetValue("memory", "cap", on ? "1" : "0"); }, "Контроль памяти", General },
        { "Автозапуск", Icon::Play, [] { return Autostart::Enabled(); }, [](bool on) { Autostart::Set(on); }, "Запускать вместе с Windows", General },
        { "Фоновый режим", Icon::Minimize, [] { return Config::Get().tray; }, [](bool on) { Config::Update([&](Settings& x) { x.tray = on; }); }, "Фоновый режим", General },
        { "Облачный ИИ", Icon::Spark, [] { return CloudToggle(); }, [](bool on) { Config::SetValue("ai", "cloud", on ? "1" : "0"); Ai::CloudChanged(); }, "Отвечать через облако", AiVoice },
        { "Кашель и чих", Icon::Wave, [] { return Config::Get().bodySounds; }, [](bool on) { Config::Update([&](Settings& x) { x.bodySounds = on; }); }, "Реакция на кашель и чих", AiVoice },
        { "Перевод экрана", Icon::Search, [] { return IniOn("translate", "enabled", "1"); }, [](bool on) { Config::SetValue("translate", "enabled", on ? "1" : "0"); ScreenTranslate::Reload(); }, "Перевод области экрана", OverlayPage },
        { "Часы на главной", Icon::Home, [] { return IniOn("widgets", "clock", "1"); }, [](bool on) { Config::SetValue("widgets", "clock", on ? "1" : "0"); }, "Время", WidgetsSection },
    };
    constexpr int kQuickSlots = 8;
    const char* kQuickDefault = "Нейросеть|Слушать всегда|Островок|Окно нагрузки|Круговое меню|Виджеты|Тёмная тема|Контроль памяти";
    std::vector<int> QuickChosen() { // какие плитки стоят — [settings] quick, через «|»
        std::vector<int> out;
        const std::string s = Config::Value("settings", "quick", kQuickDefault);
        size_t p = 0;
        while (p <= s.size()) {
            const size_t e = std::min(s.find('|', p), s.size());
            const std::string name = s.substr(p, e - p);
            for (int i = 0; i < static_cast<int>(std::size(kQuick)); ++i)
                if (name == kQuick[i].name && std::find(out.begin(), out.end(), i) == out.end() && static_cast<int>(out.size()) < kQuickSlots) out.push_back(i);
            p = e + 1;
        }
        return out;
    }
    void QuickStore(const std::vector<int>& list) {
        std::string s;
        for (int i : list) s += (s.empty() ? "" : "|") + std::string(kQuick[i].name);
        Config::SetValue("settings", "quick", s);
    }
    void RevealSetting(const QuickTile& q) { // ПКМ по плитке: открыть раздел и подсветить строку
        if (q.section < 0) return;
        g_page = q.section; g_section = q.section; g_contentAnim = 0.35f; g_sectionDir = 1; g_scrollTo = 0.0f;
        if (!q.item) return;
        for (int i = 0; i < static_cast<int>(std::size(kItems)); ++i)
            if (kItems[i].section == q.section && !strcmp(kItems[i].title, q.item)) { g_reveal = i; g_revealTime = 0.0f; g_revealScroll = true; break; }
    }
    const Theme::Color kSectionColor[kSections] = { { 127, 119, 221 }, { 55, 138, 221 }, { 136, 135, 128 }, { 212, 83, 126 },
                                                   { 29, 158, 117 }, { 55, 138, 221 }, { 216, 90, 48 }, { 136, 135, 128 } };

    void DrawSettingsHome(float width, float dt) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 o = ImGui::GetCursorScreenPos();
        // плитки: 4 в ряд (в узком окне — 2); какие — выбирает сама (8 мест), ПКМ — показать, где эта настройка
        static bool s_edit = false;
        std::vector<int> chosen = QuickChosen();
        const int cols = width >= Px(760) ? 4 : 2;
        const float gap = Px(10), tw = (width - gap * (cols - 1)) / cols, th = Px(76);
        static float s_on[std::size(kQuick)] = {}, s_hover[std::size(kQuick)] = {};
        static bool s_init = false;
        const int slots = s_edit ? kQuickSlots : static_cast<int>(chosen.size());
        int removeAt = -1;
        for (int slot = 0; slot < slots; ++slot) {
            const ImVec2 a(o.x + (slot % cols) * (tw + gap), o.y + (slot / cols) * (th + gap)), b(a.x + tw, a.y + th);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(slot);
            if (slot >= static_cast<int>(chosen.size())) { // пустое место — «+», выбрать плитку
                const bool clicked = ImGui::InvisibleButton("##add", ImVec2(tw, th));
                const bool hover = ImGui::IsItemHovered();
                dl->AddRect(a, b, hover ? Theme::kInkSoft : Theme::Overlay(40), Px(16), 0, Px(1.5f));
                const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
                dl->AddLine(ImVec2(c.x - Px(8), c.y), ImVec2(c.x + Px(8), c.y), Theme::kInkSoft, Px(2));
                dl->AddLine(ImVec2(c.x, c.y - Px(8)), ImVec2(c.x, c.y + Px(8)), Theme::kInkSoft, Px(2));
                if (clicked) ImGui::OpenPopup("##addTile");
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(8), Px(8)));
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, Px(2)));
                ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, Px(14));
                if (Widgets::BeginPopupAnimated("##addTile")) { // список плиток: значок в кружке и название, подсветка строки под мышкой
                    ImDrawList* pd = ImGui::GetWindowDrawList();
                    const float rowW = Px(230), rowH2 = Px(36);
                    const ImVec2 hp = ImGui::GetCursorScreenPos();
                    pd->AddText(Theme::semibold, Theme::semibold->LegacySize * 0.85f, ImVec2(hp.x + Px(8), hp.y + Px(2)), Theme::kInkMuted, Lang::Tr("добавить плитку"));
                    ImGui::Dummy(ImVec2(rowW, Px(24)));
                    for (int i = 0; i < static_cast<int>(std::size(kQuick)); ++i) {
                        if (std::find(chosen.begin(), chosen.end(), i) != chosen.end()) continue;
                        const ImVec2 rp = ImGui::GetCursorScreenPos();
                        ImGui::PushID(i);
                        if (ImGui::InvisibleButton("##pick", ImVec2(rowW, rowH2))) { chosen.push_back(i); QuickStore(chosen); ImGui::CloseCurrentPopup(); }
                        const bool rh = ImGui::IsItemHovered();
                        ImGui::PopID();
                        if (rh) pd->AddRectFilled(rp, ImVec2(rp.x + rowW, rp.y + rowH2), Theme::Overlay(16), Px(10));
                        const ImVec2 ic(rp.x + Px(22), rp.y + rowH2 * 0.5f);
                        pd->AddCircleFilled(ic, Px(12), Theme::Accent().WithAlpha(rh ? 0.9f : 0.55f), 24);
                        Widgets::DrawIcon(pd, kQuick[i].icon, ic, Px(12), IM_COL32(255, 255, 255, 255));
                        Widgets::Text(pd, Theme::semibold, ImVec2(rp.x + Px(42), rp.y + (rowH2 - Theme::semibold->LegacySize) * 0.5f), rh ? Theme::kInk : Theme::kInkSoft, kQuick[i].name);
                    }
                    Widgets::EndPopupAnimated();
                }
                ImGui::PopStyleVar(3);
                ImGui::PopID();
                continue;
            }
            const int i = chosen[slot];
            const QuickTile& q = kQuick[i];
            const bool on = q.get();
            if (!s_init) s_on[i] = on ? 1.0f : 0.0f;
            if (ImGui::InvisibleButton("##quick", ImVec2(tw, th), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight)) {
                if (s_edit) removeAt = slot;                                   // правка: щелчок убирает плитку
                else if (ImGui::IsMouseReleased(ImGuiMouseButton_Right)) RevealSetting(q);
                else q.set(!on);
            }
            const bool hover = ImGui::IsItemHovered();
            if (hover) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (!s_edit && q.section >= 0) Widgets::Tooltip("%s", Lang::Tr("правая кнопка — показать, где эта настройка"));
                if (!s_edit && q.section < 0) Widgets::Tooltip("%s", Lang::Tr("ещё есть на главной, под полем ввода"));
            }
            ImGui::PopID();
            s_on[i] += ((on ? 1.0f : 0.0f) - s_on[i]) * Theme::Ease(dt, 14.0f);
            s_hover[i] += ((hover ? 1.0f : 0.0f) - s_hover[i]) * Theme::Ease(dt, 12.0f);
            const Theme::Color acc = Theme::Accent();
            // выключена — тихая подложка, включена — цвет акцента; переход плавный
            dl->AddRectFilled(a, b, Theme::Overlay(static_cast<int>(10 + 8 * s_hover[i])), Px(16));
            if (s_on[i] > 0.01f) dl->AddRectFilled(a, b, acc.WithAlpha(0.82f * s_on[i]), Px(16));
            const ImU32 ink = s_on[i] > 0.5f ? IM_COL32(255, 255, 255, 255) : Theme::kInk;
            const ImU32 soft = s_on[i] > 0.5f ? IM_COL32(255, 255, 255, 190) : Theme::kInkMuted;
            const ImVec2 ic(a.x + Px(26), a.y + Px(24));
            dl->AddCircleFilled(ic, Px(13), s_on[i] > 0.5f ? IM_COL32(255, 255, 255, 46) : Theme::Overlay(14), 24);
            Widgets::DrawIcon(dl, q.icon, ic, Px(14), ink);
            Widgets::Text(dl, Theme::semibold, ImVec2(a.x + Px(14), a.y + Px(44)), ink, q.name);
            if (s_edit) { // крестик — убрать
                const ImVec2 xc(b.x - Px(18), a.y + Px(18));
                dl->AddCircleFilled(xc, Px(10), IM_COL32(232, 72, 104, 230), 20);
                dl->AddLine(ImVec2(xc.x - Px(4), xc.y - Px(4)), ImVec2(xc.x + Px(4), xc.y + Px(4)), IM_COL32_WHITE, Px(1.6f));
                dl->AddLine(ImVec2(xc.x - Px(4), xc.y + Px(4)), ImVec2(xc.x + Px(4), xc.y - Px(4)), IM_COL32_WHITE, Px(1.6f));
            } else {
                const char* state = Lang::Tr(on ? "вкл" : "выкл");
                const float sw = Widgets::TextSize(Theme::semibold, state).x;
                Widgets::Text(dl, Theme::semibold, ImVec2(b.x - Px(14) - sw, a.y + Px(14)), soft, state);
            }
        }
        s_init = true;
        if (removeAt >= 0) { chosen.erase(chosen.begin() + removeAt); QuickStore(chosen); }
        const int rows = (slots + cols - 1) / cols;
        { // «изменить плитки» / «готово» — тихой надписью под ними справа
            const char* label = Lang::Tr(s_edit ? "готово" : "изменить плитки");
            const ImVec2 ls = Widgets::TextSize(Theme::semibold, label);
            const ImVec2 lp(o.x + width - ls.x - Px(4), o.y + rows * (th + gap) - Px(2));
            ImGui::SetCursorScreenPos(lp);
            if (ImGui::InvisibleButton("##editTiles", ls)) s_edit = !s_edit;
            const bool lh = ImGui::IsItemHovered();
            if (lh) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            Widgets::Text(dl, Theme::semibold, lp, lh || s_edit ? Theme::kInk : Theme::kInkMuted, label);
        }
        float y = o.y + rows * (th + gap) + Px(26);

        // разделы — один островок, строки с цветным квадратиком, названием, подсказкой и «›»
        const float rowH = Px(58);
        const ImVec2 ia(o.x, y), ib(o.x + width, y + rowH * kSections);
        Theme::Plate(dl, ia, ib, Theme::Surface(0.9f), Px(16));
        static float s_rowHover[kSections] = {};
        for (int s = 0; s < kSections; ++s) {
            const ImVec2 a(ia.x, y + s * rowH), b(ib.x, a.y + rowH);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(1000 + s);
            if (ImGui::InvisibleButton("##section", ImVec2(width, rowH))) { g_page = s; g_section = s; g_contentAnim = 0.35f; g_sectionDir = 1; g_scrollTo = 0.0f; }
            const bool hover = ImGui::IsItemHovered();
            if (hover) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::PopID();
            s_rowHover[s] += ((hover ? 1.0f : 0.0f) - s_rowHover[s]) * Theme::Ease(dt, 12.0f);
            const float r = s == 0 ? Px(16) : 0.0f, rb = s == kSections - 1 ? Px(16) : 0.0f;
            if (s_rowHover[s] > 0.01f)
                dl->AddRectFilled(a, b, Theme::Overlay(static_cast<int>(10 * s_rowHover[s])), std::max(r, rb),
                                  s == 0 ? ImDrawFlags_RoundCornersTop : s == kSections - 1 ? ImDrawFlags_RoundCornersBottom : ImDrawFlags_RoundCornersNone);
            if (s) dl->AddLine(ImVec2(a.x + Px(58), a.y), ImVec2(b.x - Px(14), a.y), Theme::Overlay(14), Px(1));
            const ImVec2 sq(a.x + Px(16), a.y + (rowH - Px(30)) * 0.5f);
            {
                Glyphs::Tone tone;
                const Glyphs::Id gid = Glyphs::ForTitle(kInfo[s].name, &tone);
                Glyphs::Badge(dl, gid, tone, ImVec2(sq.x + Px(15), sq.y + Px(15)), Px(30), Theme::SurfaceSolid()); // значок раздела в кружке
            }
            Widgets::Text(dl, Theme::semibold, ImVec2(a.x + Px(60), a.y + Px(10)), Theme::kInk, kInfo[s].name);
            dl->AddText(Theme::semibold, Theme::semibold->LegacySize * 0.86f, ImVec2(a.x + Px(60), a.y + Px(32)), Theme::kInkMuted, Lang::Tr(kInfo[s].about));
            if (s == PhoneSync) SoonBadge(dl, ImVec2(a.x + Px(70) + Widgets::TextSize(Theme::semibold, Lang::Tr(kInfo[s].name)).x, a.y + Px(10)), Theme::semibold);
            { // «›» — откроется своей страницей
                const ImVec2 c(b.x - Px(24), (a.y + b.y) * 0.5f);
                const ImU32 cc = hover ? Theme::kInk : Theme::kInkMuted;
                dl->AddLine(ImVec2(c.x - Px(3), c.y - Px(6)), ImVec2(c.x + Px(3), c.y), cc, Px(1.8f));
                dl->AddLine(ImVec2(c.x + Px(3), c.y), ImVec2(c.x - Px(3), c.y + Px(6)), cc, Px(1.8f));
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(o.x, ib.y + Px(8)));
        ImGui::Dummy(ImVec2(width, 0));
    }

    void LoadBuffers() {
        const Settings s = Config::Get();
        Copy(g_name, s.name);
        Copy(g_assistant, s.assistant);
        Copy(g_spoken, s.spokenName);
        Copy(g_prompt, s.customPrompt);
        Copy(g_city, Config::Value("weather", "city", "Москва"));
        Copy(g_toCollege, Config::Value("weather", "to_college", "08:00"));
        Copy(g_backHome, Config::Value("weather", "back_home", "15:10"));
        Copy(g_token, Config::Value("telegram", "token", ""));
        Copy(g_owner, Config::Value("telegram", "owner", ""));
        Copy(g_discordApp, Config::Value("discord", "app_id", ""));
        Copy(g_cloudUrl, Config::Value("ai", "cloud_url", ""));
        Copy(g_cloudKey, Config::Value("ai", "cloud_key", ""));
        Copy(g_cloudModel, Config::Value("ai", "cloud_model", ""));
        g_cloudCustom = CloudPresetIndex() == kCloudCustom && !Text::Trim(g_cloudUrl).empty();
        g_query[0] = '\0';
        std::lock_guard lock(g_cityMutex);
        if (!g_citySearching) g_cityStatus.clear();
    }
}


// ---------------------------------------------------------------- «компактный минимализм»: новые настройки по её мокапу
namespace {
    float RowHover(ImGuiID id, bool hovered) { // плавное наведение строк и карточек (Motion::kFast)
        static std::unordered_map<ImGuiID, float> s_hover;
        return Theme::Motion::To(s_hover[id], hovered ? 1.0f : 0.0f, ImGui::GetIO().DeltaTime, Theme::Motion::kFast);
    }
    ImU32 WithA(ImU32 c, float k) { return (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(((c >> IM_COL32_A_SHIFT) & 0xFF) * std::clamp(k, 0.0f, 1.0f)) << IM_COL32_A_SHIFT); }
    ImU32 GroupFill() { return Theme::Light() ? Theme::SurfaceSolid() : IM_COL32(255, 255, 255, 11); }
    ImU32 BadgeUnder() { return Theme::Light() ? Theme::SurfaceSolid() : Theme::Background(0).Mix({ 255, 255, 255 }, 0.06f).WithAlpha(1.0f); } // что примерно под кружком значка (группа поверх фона)
    ImU32 CtlFill() { return Theme::Light() ? Theme::Overlay(9) : IM_COL32(255, 255, 255, 9); }
    void Txt(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 c, const char* t) { dl->AddText(f, size, p, c, t); }
    float TxtW(ImFont* f, float size, const char* t) { return f->CalcTextSizeA(size, FLT_MAX, 0.0f, t).x; }
    std::string Fit(ImFont* f, float size, std::string s, float width) {
        while (s.size() > 1 && TxtW(f, size, s.c_str()) > width) {
            std::wstring w = Text::ToWide(s);
            if (w.size() < 2) break;
            w.resize(w.size() - 2);
            s = Text::ToUtf8(w) + "…";
        }
        return s;
    }
    void Chevron(ImDrawList* dl, ImVec2 c, ImU32 col) {
        const float s = Px(4.5f);
        dl->AddLine(ImVec2(c.x - s * 0.5f, c.y - s), ImVec2(c.x + s * 0.5f, c.y), col, Px(1.7f));
        dl->AddLine(ImVec2(c.x + s * 0.5f, c.y), ImVec2(c.x - s * 0.5f, c.y + s), col, Px(1.7f));
    }
    void SetOverlay(const char* key, bool on) {
        Config::SetValue("overlay", key, on ? "1" : "0");
        Config::ForgetSection("overlay");
        Overlay::Reload();
        Notch::Reload();
    }

    // Группа строк: подпись 12 px заглавными, скруглённая поверхность (20) и тонкие линии между строками
    struct MGroup {
        ImDrawList* dl; float x, w; ImVec2 start; int rows = 0; float rowTop = 0;
        MGroup(ImDrawList* d, const char* caption, float left, float width) : dl(d), x(left), w(width) {
            float y = ImGui::GetCursorScreenPos().y;
            if (caption) { Theme::GroupCaption(dl, ImVec2(x + Px(6), y), Lang::Tr(caption)); y += Px(12) + Px(12); }
            start = ImVec2(x, y);
            ImGui::SetCursorScreenPos(start);
            dl->ChannelsSplit(2);
            dl->ChannelsSetCurrent(1); // строки сверху, поверхность группы — под ними (слой 0)
        }
        ImVec2 Row(float h, bool divider, bool* hovered = nullptr) { // строка высотой h: линия сверху (кроме первой) и мягкая подсветка под мышью
            const ImVec2 p = ImGui::GetCursorScreenPos();
            rowTop = p.y;
            const ImVec2 b(x + w, p.y + h);
            const bool over = ImGui::IsMouseHoveringRect(p, b) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            static int s_frame = -1, s_seq = 0; // номер строки за кадр — порядок строк одинаковый, наведение у каждой своё
            if (s_frame != ImGui::GetFrameCount()) { s_frame = ImGui::GetFrameCount(); s_seq = 0; }
            const float k = RowHover(0x5E770000u + static_cast<ImGuiID>(s_seq++), over);
            if (k > 0.01f) dl->AddRectFilled(ImVec2(p.x + Px(4), p.y + Px(4)), ImVec2(b.x - Px(4), b.y - Px(4)), WithA(Theme::Overlay(Theme::Light() ? 6 : 8), k), Px(14));
            if (divider && rows++) dl->AddLine(ImVec2(x + Px(68), p.y), ImVec2(x + w - Px(18), p.y), Theme::Line(), Px(1));
            if (hovered) *hovered = over;
            return p;
        }
        void End(float h) { ImGui::SetCursorScreenPos(ImVec2(x, rowTop + h)); }
        ~MGroup() {
            const ImVec2 end(x + w, ImGui::GetCursorScreenPos().y);
            dl->ChannelsSetCurrent(0);
            dl->AddRectFilled(start, end, GroupFill(), Px(20));
            dl->AddRect(start, end, Theme::Line(Theme::Light() ? 0.9f : 1.0f), Px(20), 0, Px(1));
            dl->ChannelsMerge();
            ImGui::SetCursorScreenPos(ImVec2(x, end.y + Px(22)));
            ImGui::Dummy(ImVec2(w, 0));
            ImGui::SetCursorScreenPos(ImVec2(x, end.y + Px(22)));
        }
    };

    constexpr float kRowH = 56; // строка с описанием или управлением (было 64 — его просьба «компактнее»)

    // значок в кружке 40, название 16, под ним описание 13,5; возвращает, где кончается текст справа
    void RowLabel(ImDrawList* dl, ImVec2 p, float h, Glyphs::Id glyph, Glyphs::Tone tone, const char* title, const char* about, float maxW) {
        Glyphs::Badge(dl, glyph, tone, ImVec2(p.x + Px(18) + Px(20), p.y + h * 0.5f), Px(40), BadgeUnder());
        const float x = p.x + Px(68), ts = Px(16), ds = Px(13.5f);
        const bool two = about && *about;
        const float ty = two ? p.y + h * 0.5f - (ts + ds + Px(4)) * 0.5f - Px(1) : p.y + (h - ts) * 0.5f - Px(1);
        Txt(dl, Theme::semibold, ts, ImVec2(x, ty), Theme::kInk, Fit(Theme::semibold, ts, Lang::Tr(title), maxW).c_str());
        if (two) Txt(dl, Theme::body, ds, ImVec2(x, ty + ts + Px(4)), Theme::kInkMuted, Fit(Theme::body, ds, Lang::Tr(about), maxW).c_str());
    }

    // строка-ссылка: значок, название и описание, справа значение 14 и «>»
    bool NavRow(MGroup& g, Glyphs::Id glyph, Glyphs::Tone tone, const char* title, const char* about, const std::string& value) {
        const float h = Px(kRowH);
        bool over = false;
        const ImVec2 p = g.Row(h, true, &over);
        ImGui::PushID(title);
        const bool clicked = ImGui::InvisibleButton("##nav", ImVec2(g.w, h));
        ImGui::PopID();
        if (over) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const float vs = Px(14);
        const std::string v = Fit(Theme::body, vs, value, g.w * 0.34f);
        const float vw = v.empty() ? 0.0f : TxtW(Theme::body, vs, v.c_str());
        RowLabel(g.dl, p, h, glyph, tone, title, about, g.w - Px(68) - vw - Px(64));
        if (!v.empty()) Txt(g.dl, Theme::body, vs, ImVec2(p.x + g.w - Px(40) - vw, p.y + (h - vs) * 0.5f - Px(1)), Theme::InkFaint(), v.c_str());
        Chevron(g.dl, ImVec2(p.x + g.w - Px(22), p.y + h * 0.5f), over ? Theme::kInkSoft : Theme::InkFaint());
        g.End(h);
        return clicked;
    }

    // строка-раскрывашка: щелчок открывает содержимое прямо под ней (вторичные настройки не мешают, пока не нужны)
    bool ExpandRow(MGroup& g, Glyphs::Id glyph, Glyphs::Tone tone, const char* title, const char* about, const std::string& value, bool* open) {
        const float h = Px(kRowH);
        bool over = false;
        const ImVec2 p = g.Row(h, true, &over);
        ImGui::PushID(title);
        const bool clicked = ImGui::InvisibleButton("##exp", ImVec2(g.w, h));
        ImGui::PopID();
        if (clicked) *open = !*open;
        if (over) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const float vs = Px(14);
        const std::string v = Fit(Theme::body, vs, value, g.w * 0.34f);
        const float vw = v.empty() ? 0.0f : TxtW(Theme::body, vs, v.c_str());
        RowLabel(g.dl, p, h, glyph, tone, title, about, g.w - Px(68) - vw - Px(64));
        if (!v.empty()) Txt(g.dl, Theme::body, vs, ImVec2(p.x + g.w - Px(40) - vw, p.y + (h - vs) * 0.5f - Px(1)), Theme::InkFaint(), v.c_str());
        { // стрелка вниз / вверх
            const ImVec2 c(p.x + g.w - Px(22), p.y + h * 0.5f);
            const float s = Px(4.5f), f = *open ? -1.0f : 1.0f;
            const ImU32 col = over ? Theme::kInkSoft : Theme::InkFaint();
            g.dl->AddLine(ImVec2(c.x - s, c.y - s * 0.5f * f), ImVec2(c.x, c.y + s * 0.5f * f), col, Px(1.6f));
            g.dl->AddLine(ImVec2(c.x, c.y + s * 0.5f * f), ImVec2(c.x + s, c.y - s * 0.5f * f), col, Px(1.6f));
        }
        g.End(h);
        return clicked;
    }

    // строка с переключателем (щелчок по всей строке переключает)
    bool SwitchRow(MGroup& g, Glyphs::Id glyph, Glyphs::Tone tone, const char* title, const char* about, bool* on) {
        const float h = Px(kRowH);
        const ImVec2 p = g.Row(h, true);
        RowLabel(g.dl, p, h, glyph, tone, title, about, g.w - Px(68) - Px(70));
        ImGui::PushID(title);
        Widgets::SetNextToggleHit(p, ImVec2(p.x + g.w, p.y + h));
        const bool changed = Widgets::Toggle("##sw", ImVec2(p.x + g.w - Px(18) - Px(34), p.y + (h - Px(18)) * 0.5f), on, Theme::Accent().WithAlpha(1.0f));
        ImGui::PopID();
        g.End(h);
        return changed;
    }

    // сегменты (13 px): выбранная подложка переезжает пружиной; возвращает выбранный или −1
    int Segments(ImDrawList* dl, ImVec2 rightTop, float h, const char* const* names, int count, int current, const char* id, bool alignRight = true) {
        const float fs = Px(13), pad = Px(12);
        float total = Px(4);
        for (int i = 0; i < count; ++i) total += TxtW(Theme::semibold, fs, Lang::Tr(names[i])) + pad * 2;
        const ImVec2 a(alignRight ? rightTop.x - total : rightTop.x, rightTop.y), b(a.x + total, a.y + h);
        dl->AddRectFilled(a, b, CtlFill(), h * 0.5f);
        int picked = -1;
        float xs[8] = {}, ws[8] = {};
        {
            float x = a.x + Px(2);
            for (int i = 0; i < count && i < 8; ++i) { xs[i] = x; ws[i] = TxtW(Theme::semibold, fs, Lang::Tr(names[i])) + pad * 2; x += ws[i]; }
        }
        static std::unordered_map<ImGuiID, Theme::Motion::Spring> s_pos;
        const ImGuiID key = ImGui::GetID(id);
        auto found = s_pos.find(key);
        if (found == s_pos.end()) found = s_pos.emplace(key, Theme::Motion::Spring{ static_cast<float>(current), 0.0f }).first;
        const float at = found->second.Step(static_cast<float>(std::clamp(current, 0, count - 1)), ImGui::GetIO().DeltaTime, Theme::Motion::kNormal);
        {
            const int i0 = std::clamp(static_cast<int>(std::floor(at)), 0, count - 1), i1 = std::min(i0 + 1, count - 1);
            const float f = std::clamp(at - i0, 0.0f, 1.0f);
            const float sx = xs[i0] + (xs[i1] - xs[i0]) * f, sw = ws[i0] + (ws[i1] - ws[i0]) * f;
            const ImVec2 s0(sx, a.y + Px(2)), s1(sx + sw, b.y - Px(2));
            if (Theme::Light()) Theme::SoftShadow(dl, s0, s1, (s1.y - s0.y) * 0.5f, Px(1), Px(4), Theme::ShadowColor(1.6f));
            dl->AddRectFilled(s0, s1, Theme::Light() ? Theme::SurfaceSolid() : IM_COL32(255, 255, 255, 26), (s1.y - s0.y) * 0.5f);
        }
        for (int i = 0; i < count && i < 8; ++i) {
            const char* name = Lang::Tr(names[i]);
            const ImVec2 s0(xs[i], a.y + Px(2)), s1(xs[i] + ws[i], b.y - Px(2));
            ImGui::SetCursorScreenPos(s0);
            ImGui::PushID(id); ImGui::PushID(i);
            if (ImGui::InvisibleButton("##seg", ImVec2(ws[i], s1.y - s0.y))) picked = i;
            const bool hot = ImGui::IsItemHovered();
            const float hk = RowHover(ImGui::GetItemID(), hot && i != current);
            ImGui::PopID(); ImGui::PopID();
            if (hot && i != current) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (hk > 0.01f) dl->AddRectFilled(s0, s1, WithA(Theme::Overlay(6), hk), (s1.y - s0.y) * 0.5f);
            const float on = std::clamp(1.0f - std::fabs(at - i), 0.0f, 1.0f); // цвет подписи перетекает вместе с подложкой
            const ImVec4 c0 = ImGui::ColorConvertU32ToFloat4(Theme::kInkSoft), c1 = ImGui::ColorConvertU32ToFloat4(Theme::kInk);
            const ImU32 ink = ImGui::ColorConvertFloat4ToU32(ImVec4(c0.x + (c1.x - c0.x) * on, c0.y + (c1.y - c0.y) * on, c0.z + (c1.z - c0.z) * on, c0.w + (c1.w - c0.w) * on));
            Txt(dl, Theme::semibold, fs, ImVec2(s0.x + pad, (s0.y + s1.y - fs) * 0.5f - Px(1)), ink, name);
        }
        return picked;
    }
    float SegmentsWidth(const char* const* names, int count) {
        float total = Px(4);
        for (int i = 0; i < count; ++i) total += TxtW(Theme::semibold, Px(13), Lang::Tr(names[i])) + Px(24);
        return total;
    }

    int SegRow(MGroup& g, Glyphs::Id glyph, Glyphs::Tone tone, const char* title, const char* about, const char* const* names, int count, int current) {
        const float h = Px(kRowH);
        const ImVec2 p = g.Row(h, true);
        const float segW = SegmentsWidth(names, count);
        RowLabel(g.dl, p, h, glyph, tone, title, about, g.w - Px(68) - segW - Px(30));
        const int picked = Segments(g.dl, ImVec2(p.x + g.w - Px(14), p.y + (h - Px(34)) * 0.5f), Px(34), names, count, current, title);
        g.End(h);
        return picked;
    }

    // компактный список: строка 40, значок в кружке 28, название 14, справа маленький переключатель; от 600 px — в две колонки
    struct Compact { Glyphs::Id glyph; Glyphs::Tone tone; const char* title; bool on; };
    int CompactGrid(ImDrawList* dl, float x, float w, const Compact* items, int count) { // возвращает номер переключённого или −1
        const int cols = w >= Px(600) ? 2 : 1;
        const float gap = Px(8), cw = (w - gap * (cols - 1)) / cols, ch = Px(40);
        const ImVec2 top = ImGui::GetCursorScreenPos();
        const int rows = (count + cols - 1) / cols;
        const ImVec2 g0(x, top.y), g1(x + w, top.y + rows * (ch + Px(2)) + Px(12));
        dl->AddRectFilled(g0, g1, GroupFill(), Px(20));
        dl->AddRect(g0, g1, Theme::Line(Theme::Light() ? 0.9f : 1.0f), Px(20), 0, Px(1));
        int toggled = -1;
        for (int i = 0; i < count; ++i) {
            const int r = i / cols, c = i % cols; // читаем по строкам: слева направо, потом вниз
            const ImVec2 c0(x + Px(6) + c * (cw + gap), top.y + Px(6) + r * (ch + Px(2))), c1(c0.x + cw - Px(12) / cols, c0.y + ch);
            const bool over = ImGui::IsMouseHoveringRect(c0, c1) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            const float hk = RowHover(ImGui::GetID(items[i].title), over);
            if (hk > 0.01f) dl->AddRectFilled(c0, c1, WithA(Theme::Overlay(Theme::Light() ? 6 : 8), hk), Px(12));
            Glyphs::Badge(dl, items[i].glyph, items[i].tone, ImVec2(c0.x + Px(8) + Px(14), (c0.y + c1.y) * 0.5f), Px(28), BadgeUnder());
            Txt(dl, Theme::semibold, Px(14), ImVec2(c0.x + Px(44), (c0.y + c1.y) * 0.5f - Px(8.5f)), Theme::kInk, Fit(Theme::semibold, Px(14), Lang::Tr(items[i].title), cw - Px(100)).c_str());
            bool on = items[i].on;
            ImGui::PushID(items[i].title);
            Widgets::SetNextToggleHit(c0, c1);
            if (Widgets::Toggle("##c", ImVec2(c1.x - Px(10) - Px(34), (c0.y + c1.y) * 0.5f - Px(9)), &on, Theme::Accent().WithAlpha(1.0f))) toggled = i;
            ImGui::PopID();
        }
        ImGui::SetCursorScreenPos(ImVec2(x, g1.y + Px(22)));
        ImGui::Dummy(ImVec2(w, 0));
        ImGui::SetCursorScreenPos(ImVec2(x, g1.y + Px(22)));
        return toggled;
    }

    // «кейкап» — сочетание клавиш
    float Keycap(ImDrawList* dl, ImVec2 rightCenter, const std::string& text) {
        const float fs = Px(12.5f);
        const std::string t = Fit(Theme::semibold, fs, text, Px(150));
        const float w = TxtW(Theme::semibold, fs, t.c_str()) + Px(18), h = Px(26);
        const ImVec2 a(rightCenter.x - w, rightCenter.y - h * 0.5f), b(rightCenter.x, rightCenter.y + h * 0.5f);
        dl->AddRectFilled(ImVec2(a.x, a.y + Px(2)), ImVec2(b.x, b.y + Px(1)), Theme::Line(1.8f), Px(7));
        dl->AddRectFilled(a, b, Theme::Light() ? Theme::SurfaceSolid() : IM_COL32(255, 255, 255, 16), Px(7));
        dl->AddRect(a, b, Theme::Line(1.4f), Px(7), 0, Px(1));
        Txt(dl, Theme::semibold, fs, ImVec2(a.x + Px(9), (a.y + b.y - fs) * 0.5f - Px(1)), Theme::kInkSoft, t.c_str());
        return w;
    }

    std::string VoiceShort() {
        std::string v = Text::ToUtf8(Config::Get().voice);
        const size_t dash = v.find(" — ");
        if (dash != std::string::npos) v = v.substr(0, dash);
        return v.empty() ? std::string("Ави") : v;
    }

    // карточка Ави: логотип в круге 52, имя, строка о голосе, справа вход через Telegram
    void AviCard(ImDrawList* dl, float x, float w) {
        const ImVec2 a = ImGui::GetCursorScreenPos(), b(x + w, a.y + Px(88));
        dl->AddRectFilled(ImVec2(x, a.y), b, GroupFill(), Px(20));
        dl->AddRect(ImVec2(x, a.y), b, Theme::Line(), Px(20), 0, Px(1));
        const ImVec2 c(x + Px(18) + Px(26), (a.y + b.y) * 0.5f);
        dl->AddCircleFilled(c, Px(26), Theme::AccentSoft(1.4f), 40);
        Logo::DrawPlain(dl, ImVec2(c.x - Px(18), c.y - Px(18)), Px(36));
        const TelegramLogin::State st = TelegramLogin::Current();
        const std::string account = TelegramLogin::Account();
        float rightW = 0;
        const float by = (a.y + b.y) * 0.5f - Px(18);
        if (st.phase == TelegramLogin::Phase::Waiting || st.phase == TelegramLogin::Phase::Checking) {
            const char* t = Lang::Tr(st.phase == TelegramLogin::Phase::Waiting ? "Подтверди вход в Telegram…" : "Проверяю вход…");
            rightW = TxtW(Theme::body, Px(14), t);
            Txt(dl, Theme::body, Px(14), ImVec2(b.x - Px(18) - rightW, by + Px(9)), Theme::InkSoft2(), t);
            if (ImGui::IsMouseHoveringRect(ImVec2(b.x - Px(18) - rightW, by), ImVec2(b.x, by + Px(36)))) Widgets::Tooltip("%s", Lang::Tr("нажми — отменить вход"));
            ImGui::SetCursorScreenPos(ImVec2(b.x - Px(18) - rightW, by));
            if (ImGui::InvisibleButton("##tgCancel", ImVec2(rightW, Px(36)))) TelegramLogin::Cancel();
        } else if (!account.empty()) {
            const char* out = Lang::Tr("Выйти");
            const float ow = TxtW(Theme::semibold, Px(13), out) + Px(28);
            const ImVec2 o0(b.x - Px(18) - ow, by), o1(b.x - Px(18), by + Px(36));
            ImGui::SetCursorScreenPos(o0);
            if (ImGui::InvisibleButton("##tgOut", ImVec2(ow, Px(36)))) TelegramLogin::SignOut();
            const bool hot = ImGui::IsItemHovered();
            dl->AddRectFilled(o0, o1, hot ? Theme::Overlay(12) : CtlFill(), Px(12));
            Txt(dl, Theme::semibold, Px(13), ImVec2(o0.x + Px(14), by + Px(10)), Theme::kInk, out);
            const std::string name = Fit(Theme::body, Px(14), account, w * 0.3f);
            const float nw = TxtW(Theme::body, Px(14), name.c_str());
            Txt(dl, Theme::body, Px(14), ImVec2(o0.x - Px(12) - nw, by + Px(9)), Theme::InkSoft2(), name.c_str());
            rightW = ow + Px(12) + nw;
            if (void* avatar = TelegramLogin::Avatar()) { // кружок с аватаром Telegram слева от имени
                const float r = Px(14), ax = o0.x - Px(12) - nw - Px(10) - r * 2;
                dl->AddImageRounded(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(avatar))), ImVec2(ax, by + Px(18) - r),
                                    ImVec2(ax + r * 2, by + Px(18) + r), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, r);
                rightW += Px(10) + r * 2;
            }
        } else if (TelegramLogin::Available()) { // фирменный цвет Telegram (#2AABEE), белые значок и подпись
            const char* label = Lang::Tr("Войти через Telegram");
            const float fs = Px(13.5f), ic = Px(18), bw = Px(14) + ic + Px(8) + TxtW(Theme::semibold, fs, label) + Px(16);
            const ImVec2 t0(b.x - Px(18) - bw, by), t1(b.x - Px(18), by + Px(36));
            ImGui::SetCursorScreenPos(t0);
            const bool clicked = ImGui::InvisibleButton("##tgLoginCard", ImVec2(bw, Px(36)));
            const bool hot = ImGui::IsItemHovered();
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const Theme::Color tg{ 42, 171, 238 };
            const ImU32 fill = tg.Mix({ 0, 0, 0 }, hot ? 0.08f : 0.0f).WithAlpha(1.0f);
            dl->AddRectFilled(t0, t1, fill, Px(12));
            Glyphs::Draw(dl, Glyphs::Id::Telegram, ImVec2(t0.x + Px(14) + ic * 0.5f, by + Px(18)), ic, IM_COL32(252, 252, 254, 255), fill);
            Txt(dl, Theme::semibold, fs, ImVec2(t0.x + Px(14) + ic + Px(8), by + Px(9)), IM_COL32(252, 252, 254, 255), label);
            if (clicked) TelegramLogin::Begin();
            rightW = bw;
        }
        const float tx = c.x + Px(26) + Px(16), textW = b.x - Px(18) - rightW - Px(16) - tx;
        const std::string name = Config::Get().assistant.empty() ? std::string("Ави") : Config::Get().assistant;
        Txt(dl, Theme::semibold, Px(18), ImVec2(tx, c.y - Px(21)), Theme::kInk, Fit(Theme::semibold, Px(18), name, textW).c_str());
        const std::string line = std::string(Lang::Tr("Твоя помощница")) + " · " + Lang::Tr("отвечает голосом") + " «" + VoiceShort() + "»";
        Txt(dl, Theme::body, Px(13.5f), ImVec2(tx, c.y + Px(3)), Theme::kInkMuted, Fit(Theme::body, Px(13.5f), line, textW).c_str());
        ImGui::SetCursorScreenPos(ImVec2(x, b.y + Px(26)));
        ImGui::Dummy(ImVec2(w, 0));
        ImGui::SetCursorScreenPos(ImVec2(x, b.y + Px(26)));
    }

    std::string MValue(int page) {
        switch (page) {
        case MVoice: return VoiceShort();
        case MAi: return !Ai::Enabled() ? Lang::Tr("выключена") : Config::Value("ai", "cloud", "0") == "1" ? Lang::Tr("в облаке") : Lang::Tr("на компьютере");
        case MAppearance: return Lang::Tr(Theme::Mode() == 1 ? "светлая" : Theme::Mode() == 2 ? "как в Windows" : "тёмная");
        case MWidgets: return Lang::Tr(Config::Value("widgets", "show", "1") == "1" ? "включены" : "выключены");
        case MPhone: return Lang::Tr("скоро");
        case MSecurity: return TelegramLogin::Account().empty() ? std::string() : "Telegram · " + TelegramLogin::Account();
        case MAbout: return std::string(Lang::Tr("версия")) + " " + kVersion;
        case MLoad: return Lang::Tr(Config::Value("overlay", "res", "0") == "1" ? "включено" : "выключено");
        default: return {};
        }
    }
    bool PageRow(MGroup& g, int page, int tab) {
        const MPageInfo& info = kMPage[page];
        if (!NavRow(g, info.glyph, info.tone, info.name, info.about, MValue(page))) return false;
        OpenMPage(page, tab);
        return true;
    }

    // карточка инструмента «Поверх экрана»: значок в кружке 48, название 16 и описание 13,5, справа кейкап, переключатель и «>»
    void ToolCard(ImDrawList* dl, float x, float w, int page, const std::string& keys, bool on, void (*set)(bool)) {
        const MPageInfo& info = kMPage[page];
        const float h = Px(80);
        const ImVec2 a = ImGui::GetCursorScreenPos(), b(x + w, a.y + h);
        const bool over = ImGui::IsMouseHoveringRect(ImVec2(x, a.y), b) && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        dl->AddRectFilled(ImVec2(x, a.y), b, GroupFill(), Px(20));
        if (const float k = RowHover(ImGui::GetID(page + 9000), over); k > 0.01f) dl->AddRectFilled(ImVec2(x, a.y), b, WithA(Theme::Overlay(Theme::Light() ? 5 : 7), k), Px(20));
        dl->AddRect(ImVec2(x, a.y), b, Theme::Line(), Px(20), 0, Px(1));
        Glyphs::Badge(dl, info.glyph, info.tone, ImVec2(x + Px(18) + Px(24), a.y + h * 0.5f), Px(48), BadgeUnder());
        float r = b.x - Px(18);
        Chevron(dl, ImVec2(r - Px(4), a.y + h * 0.5f), over ? Theme::kInkSoft : Theme::InkFaint());
        r -= Px(24);
        bool value = on;
        ImGui::PushID(page);
        if (Widgets::Toggle("##tool", ImVec2(r - Px(34), a.y + (h - Px(18)) * 0.5f), &value, Theme::Accent().WithAlpha(1.0f))) set(value);
        ImGui::PopID();
        r -= Px(34) + Px(16);
        if (!keys.empty() && w > Px(520)) r -= Keycap(dl, ImVec2(r, a.y + h * 0.5f), keys) + Px(14);
        const float tx = x + Px(18) + Px(48) + Px(16), tw = r - tx;
        Txt(dl, Theme::semibold, Px(16), ImVec2(tx, a.y + h * 0.5f - Px(20)), Theme::kInk, Fit(Theme::semibold, Px(16), Lang::Tr(info.name), tw).c_str());
        Txt(dl, Theme::body, Px(13.5f), ImVec2(tx, a.y + h * 0.5f + Px(3)), Theme::kInkMuted, Fit(Theme::body, Px(13.5f), Lang::Tr(info.about), tw).c_str());
        ImGui::SetCursorScreenPos(ImVec2(x, a.y)); // вся карточка — кнопка (после переключателя: он забирает наведение первым)
        ImGui::PushID(page + 100);
        if (ImGui::InvisibleButton("##card", ImVec2(w, h))) OpenMPage(page, 1);
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::PopID();
        ImGui::SetCursorScreenPos(ImVec2(x, b.y + Px(14)));
    }

    std::string FirstTrigger(const char* section, const char* key, const char* def) {
        std::string all = Config::Value(section, key, def);
        const size_t semi = all.find(';');
        if (semi != std::string::npos) all = all.substr(0, semi);
        return all.empty() ? std::string() : PieMenu::TriggerName(all);
    }

    void DrawAppHome(ImDrawList* dl, float x, float w) {
        AviCard(dl, x, w);
        { MGroup g(dl, "Основное", x, w); for (int p : { MVoice, MAi, MAppearance, MWidgets }) PageRow(g, p, 0); }
        // короткие независимые группы — рядом, если ширина позволяет (меньше листать)
        const bool sideBySide = w >= Px(700);
        const float gw = sideBySide ? (w - Px(20)) * 0.5f : w;
        const float y0 = ImGui::GetCursorScreenPos().y;
        { MGroup g(dl, "Связь", x, gw); for (int p : { MPhone, MSecurity }) PageRow(g, p, 0); }
        float bottom = ImGui::GetCursorScreenPos().y;
        if (sideBySide) ImGui::SetCursorScreenPos(ImVec2(x + gw + Px(20), y0));
        { MGroup g(dl, "Ещё", sideBySide ? x + gw + Px(20) : x, gw); for (int p : { MGeneral, MAbout }) PageRow(g, p, 0); }
        bottom = std::max(bottom, ImGui::GetCursorScreenPos().y);
        ImGui::SetCursorScreenPos(ImVec2(x, bottom));
    }

    void DrawOverlayHome(ImDrawList* dl, float x, float w) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        Theme::GroupCaption(dl, ImVec2(x + Px(6), p.y), Lang::Tr("Инструменты поверх других окон"));
        ImGui::SetCursorScreenPos(ImVec2(x, p.y + Px(24)));
        ToolCard(dl, x, w, MIsland, "", Config::Value("overlay", "notch", "1") == "1", [](bool on) { SetOverlay("notch", on); });
        ToolCard(dl, x, w, MPie, FirstTrigger("pie", "trigger", "0|m|3"), Config::Value("pie", "enabled", "1") == "1", [](bool on) { Config::SetValue("pie", "enabled", on ? "1" : "0"); });
        ToolCard(dl, x, w, MTranslate, FirstTrigger("translate", "hotkey", "2|k|84"), Config::Value("translate", "enabled", "1") == "1",
                 [](bool on) { Config::SetValue("translate", "enabled", on ? "1" : "0"); ScreenTranslate::Reload(); });
        ToolCard(dl, x, w, MSearch, FirstTrigger("search", "hotkey", ScreenTranslate::kSearchHotkeyDefault), Config::Value("search", "enabled", "1") == "1",
                 [](bool on) { Config::SetValue("search", "enabled", on ? "1" : "0"); ScreenTranslate::Reload(); });
        ImGui::SetCursorScreenPos(ImVec2(x, ImGui::GetCursorScreenPos().y + Px(12)));
        { MGroup g(dl, "Общее", x, w);
          bool all = Config::Value("overlay", "all", "1") == "1";
          if (SwitchRow(g, Glyphs::Id::Layers, Glyphs::Tone::Amb, "Все инструменты поверх окон", "Выключено — островок, окно нагрузки и круговое меню прячутся разом", &all)) SetOverlay("all", all);
          PageRow(g, MLoad, 1); }
    }

    // ---------------------------------------------------------------- страница «Островок»
    void* g_islandTex = nullptr;
    int g_islandTexW = 0, g_islandTexH = 0, g_islandShown = -1, g_islandState = 0;
    double g_islandAsked = -10.0;
    void DrawIslandPreview(ImDrawList* dl, float x, float w) {
        // свежий кадр: при смене состояния сразу, иначе раз в 1,5 с (размер, глазки, музыка меняются на лету)
        if ((ImGui::GetTime() - g_islandAsked > 1.5 || g_islandShown != g_islandState) && ImGui::GetTime() - g_islandAsked > 0.2) {
            Notch::RequestPreview(g_islandState);
            g_islandAsked = ImGui::GetTime();
        }
        int state = -1, tw = 0, th = 0;
        std::vector<unsigned char> px;
        if (Notch::TakePreview(&state, &px, &tw, &th) && tw > 0 && th > 0) {
            if (g_islandTex) static_cast<IUnknown*>(g_islandTex)->Release();
            g_islandTex = Graphics::CreateTexture(px.data(), tw, th);
            g_islandTexW = tw; g_islandTexH = th; g_islandShown = state;
        }
        const float h = Px(150);
        const ImVec2 a = ImGui::GetCursorScreenPos(), b(x + w, a.y + h);
        dl->AddRectFilled(ImVec2(x, a.y), b, Theme::Light() ? Theme::Background(1).Mix({ 0, 0, 0 }, 0.03f).WithAlpha(1.0f) : IM_COL32(0, 0, 0, 60), Px(20));
        dl->AddRect(ImVec2(x, a.y), b, Theme::Line(), Px(20), 0, Px(1));
        dl->AddLine(ImVec2(x + Px(18), a.y + Px(14)), ImVec2(b.x - Px(18), a.y + Px(14)), Theme::Line(2.0f), Px(1)); // край экрана
        if (g_islandTex && g_islandTexW > 0) {
            float iw = static_cast<float>(g_islandTexW), ih = static_cast<float>(g_islandTexH);
            const float k = std::min({ 1.0f, (w - Px(40)) / iw, (h - Px(60)) / ih });
            iw *= k; ih *= k;
            const ImVec2 i0(std::round(x + (w - iw) * 0.5f), a.y + Px(14));
            dl->AddImage(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(g_islandTex))), i0, ImVec2(i0.x + iw, i0.y + ih));
        } else {
            const char* t = Lang::Tr("рисую островок…");
            Txt(dl, Theme::body, Px(13.5f), ImVec2(x + (w - TxtW(Theme::body, Px(13.5f), t)) * 0.5f, a.y + h * 0.45f), Theme::InkFaint(), t);
        }
        static const char* kStates[] = { "Покой", "Слушает", "Музыка" };
        const int picked = Segments(dl, ImVec2(b.x - Px(12), b.y - Px(12) - Px(32)), Px(32), kStates, 3, g_islandState, "##islandState");
        if (picked >= 0) g_islandState = picked;
        ImGui::SetCursorScreenPos(ImVec2(x, b.y + Px(26)));
    }

    // Порядок блоков раскрытого островка: мини-полоска из трёх частей (ширины как у настоящего), часть тянут мышью влево-вправо
    void IslandBlocksRow(MGroup& g) {
        struct Blk { const char* key; const char* name; Theme::ToneId tone; float w; };
        static const Blk kBlk[] = { { "lyrics", "Текст", Theme::ToneId::Blu, 170 }, { "media", "Медиа", Theme::ToneId::Ros, 292 }, { "dock", "Док", Theme::ToneId::Vio, 110 } };
        int order[3] = { 0, 1, 2 };
        { // разбор [overlay] notch_blocks; испорчено — по умолчанию
            const std::string v = Config::Value("overlay", "notch_blocks", "lyrics,media,dock");
            int n = 0, seen = 0;
            size_t p = 0;
            while (p <= v.size() && n < 3) {
                const size_t e = std::min(v.find(',', p), v.size());
                const std::string t = v.substr(p, e - p);
                for (int i = 0; i < 3; ++i) if (t == kBlk[i].key && !(seen & (1 << i))) { order[n++] = i; seen |= 1 << i; }
                p = e + 1;
            }
            if (n != 3) { order[0] = 0; order[1] = 1; order[2] = 2; }
        }
        const float h = Px(kRowH), stripW = std::min(Px(320), g.w * 0.5f), stripH = Px(34);
        const ImVec2 p = g.Row(h, true);
        RowLabel(g.dl, p, h, Glyphs::Id::Layers, Glyphs::Tone::Vio, "Порядок блоков", "Потяни часть полоски влево или вправо", g.w - Px(68) - stripW - Px(30));
        const ImVec2 a(p.x + g.w - Px(14) - stripW, p.y + (h - stripH) * 0.5f);
        const float total = kBlk[0].w + kBlk[1].w + kBlk[2].w, gap = Px(4);
        static int s_drag = -1;     // какой блок тянут (номер в kBlk)
        static float s_from = 0;    // откуда начали тянуть (x мыши)
        float x = a.x;
        bool changed = false;
        for (int slot = 0; slot < 3; ++slot) {
            const int b = order[slot];
            const float bw = (stripW - gap * 2) * kBlk[b].w / total;
            const ImVec2 s0(std::round(x), a.y), s1(std::round(x + bw), a.y + stripH);
            ImGui::SetCursorScreenPos(s0);
            ImGui::PushID("islandBlocks"); ImGui::PushID(b);
            ImGui::InvisibleButton("##blk", ImVec2(s1.x - s0.x, stripH));
            const bool hot = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
            ImGui::PopID(); ImGui::PopID();
            if (hot || active) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            if (ImGui::IsItemActivated()) { s_drag = b; s_from = ImGui::GetIO().MousePos.x; }
            if (active && s_drag == b && !changed) {
                const float dx = ImGui::GetIO().MousePos.x - s_from;
                const int to = dx > Px(28) ? slot + 1 : dx < -Px(28) ? slot - 1 : slot;
                if (to != slot && to >= 0 && to < 3) { std::swap(order[slot], order[to]); s_from = ImGui::GetIO().MousePos.x; changed = true; }
            }
            const Theme::Color c = Theme::Tone(kBlk[b].tone);
            g.dl->AddRectFilled(s0, s1, c.WithAlpha(active ? 0.42f : hot ? 0.32f : 0.22f), Px(8));
            g.dl->AddRect(s0, s1, c.WithAlpha(0.6f), Px(8), 0, Px(1));
            const char* name = Lang::Tr(kBlk[b].name);
            const float tw = TxtW(Theme::semibold, Px(13), name);
            if (tw < s1.x - s0.x - Px(6)) Txt(g.dl, Theme::semibold, Px(13), ImVec2(std::round((s0.x + s1.x - tw) * 0.5f), std::round(a.y + (stripH - Px(13)) * 0.5f - Px(1))), Theme::kInk, name);
            x += bw + gap;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) s_drag = -1;
        if (changed) {
            std::string v;
            for (int i = 0; i < 3; ++i) v += (i ? "," : "") + std::string(kBlk[order[i]].key);
            Config::SetValue("overlay", "notch_blocks", v);
            Config::ForgetSection("overlay");
            Notch::Reload();
        }
        g.End(h);
    }

    void DrawIslandPage(ImDrawList* dl, float x, float w) {
        DrawIslandPreview(dl, x, w);
        { MGroup g(dl, nullptr, x, w);
          bool on = Config::Value("overlay", "notch", "1") == "1";
          if (SwitchRow(g, Glyphs::Id::Island, Glyphs::Tone::Pea, "Показывать островок", "Подведи мышку к краю экрана — раскроется", &on)) SetOverlay("notch", on);
          const int edge = std::clamp(std::atoi(Config::Value("overlay", "notch_edge", "0").c_str()), 0, 3);
          const int along = std::clamp(std::atoi(Config::Value("overlay", "notch_along", "500").c_str()), 0, 1000);
          static const char* kWhereH[] = { "Слева", "По центру", "Справа" };
          static const char* kWhereV[] = { "Сверху", "По центру", "Снизу" };
          const int where = along < 250 ? 0 : along > 750 ? 2 : 1;
          const int pw = SegRow(g, Glyphs::Id::Pin, Glyphs::Tone::Ros, "Где на экране", nullptr, edge >= 2 ? kWhereV : kWhereH, 3, where);
          if (pw >= 0) { Config::SetValue("overlay", "notch_along", pw == 0 ? "0" : pw == 2 ? "1000" : "500"); Config::ForgetSection("overlay"); Notch::Reload(); }
          const int scale = std::clamp(std::atoi(Config::Value("overlay", "notch_scale", "100").c_str()), 70, 150);
          static const char* kSize[] = { "Компактный", "Обычный", "Крупный" };
          static const char* kSizePct[] = { "88", "100", "115" };
          const int ps = SegRow(g, Glyphs::Id::Ruler, Glyphs::Tone::Tea, "Размер", nullptr, kSize, 3, scale < 94 ? 0 : scale >= 108 ? 2 : 1);
          if (ps >= 0) { Config::SetValue("overlay", "notch_scale", kSizePct[ps]); Config::ForgetSection("overlay"); Notch::Reload(); }
          IslandBlocksRow(g);
          static bool s_place = false;
          static const char* kEdges[] = { "верх", "низ", "лево", "право" };
          ExpandRow(g, Glyphs::Id::Compass, Glyphs::Tone::Blu, "Край и точное место", "Перетащи островок на мини-экране к любому краю", Lang::Tr(kEdges[edge]), &s_place);
          if (s_place) {
              const float ph = IslandSettings::PlacePickerHeight(w - Px(20));
              const ImVec2 q = g.Row(ph, true);
              ImGui::SetCursorScreenPos(ImVec2(q.x + Px(10), q.y));
              IslandSettings::PlacePicker(dl, w - Px(20));
              g.End(ph);
          }
          if (Config::Value("overlay", "notch_eyes", "1") == "1") {
              static bool s_eyes = false;
              static const char* kShapes[] = { "овалы", "сердечки", "звёздочки", "стрелочки", "плюсики", "искры" };
              const int shape = std::clamp(std::atoi(Config::Value("overlay", "notch_eye_shape", "0").c_str()), 0, 5);
              ExpandRow(g, Glyphs::Id::Eye, Glyphs::Tone::Pea, "Форма глазок", nullptr, Lang::Tr(kShapes[shape]), &s_eyes);
              if (s_eyes) {
                  const float eh = IslandSettings::EyeShapesHeight(w - Px(36)) + Px(16);
                  const ImVec2 q = g.Row(eh, true);
                  ImGui::SetCursorScreenPos(ImVec2(q.x + Px(18), q.y + Px(12)));
                  IslandSettings::EyeShapes(dl, w - Px(36));
                  g.End(eh);
              }
          } }
        struct Mod { Glyphs::Id glyph; Glyphs::Tone tone; const char* title; const char* key; const char* def; };
        static const Mod kMods[] = {
            { Glyphs::Id::Music, Glyphs::Tone::Ros, "Музыка", "notch_music", "1" }, { Glyphs::Id::Lyrics, Glyphs::Tone::Vio, "Текст песен", "notch_lyrics", "1" },
            { Glyphs::Id::Download, Glyphs::Tone::Tea, "Загрузки", "notch_downloads", "1" }, { Glyphs::Id::Timer, Glyphs::Tone::Blu, "Секундомер", "notch_stopwatch", "1" },
            { Glyphs::Id::Trash, Glyphs::Tone::Ros, "Удаление файлов", "notch_shelf", "1" },
            { Glyphs::Id::Keys, Glyphs::Tone::Vio, "Раскладка клавиатуры", "notch_layout", "1" }, { Glyphs::Id::Battery, Glyphs::Tone::Tea, "Заряд", "notch_power", "1" },
            { Glyphs::Id::Clock, Glyphs::Tone::Blu, "Часы в покое", "notch_idle", "1" }, { Glyphs::Id::Wave, Glyphs::Tone::Ros, "Волна музыки", "notch_wave", "1" },
            { Glyphs::Id::Eye, Glyphs::Tone::Pea, "Глазки", "notch_eyes", "1" },
        };
        Compact items[IM_ARRAYSIZE(kMods)];
        for (int i = 0; i < IM_ARRAYSIZE(kMods); ++i) items[i] = { kMods[i].glyph, kMods[i].tone, kMods[i].title, Config::Value("overlay", kMods[i].key, kMods[i].def) == "1" };
        const ImVec2 p = ImGui::GetCursorScreenPos();
        Theme::GroupCaption(dl, ImVec2(x + Px(6), p.y), Lang::Tr("Что показывать"));
        ImGui::SetCursorScreenPos(ImVec2(x, p.y + Px(24)));
        const int t = CompactGrid(dl, x, w, items, IM_ARRAYSIZE(kMods));
        if (t >= 0) SetOverlay(kMods[t].key, !items[t].on);
    }

    // ---------------------------------------------------------------- страница «Внешний вид»: всё главное на одном экране без прокрутки
    void DrawAppearancePage(ImDrawList* dl, float x, float w) {
        { MGroup g(dl, nullptr, x, w);
          // тема: сегменты в строке, под ними — плитки атмосфер в один ряд
          const float h = Px(kRowH), previewW = std::min(Px(150), (w - Px(68) - Px(18) - Px(28)) / 3.0f), tilesH = std::round(previewW * 0.62f) + Px(Theme::kControlText) + Px(26);
          const ImVec2 p = g.Row(h + tilesH, true);
          static const char* kModes[] = { "Как в системе", "Светлая", "Тёмная" };
          const int mode = Theme::Mode(), shown = mode == 2 ? 0 : mode == 1 ? 1 : 2;
          const float segW = SegmentsWidth(kModes, 3);
          RowLabel(dl, p, h, Glyphs::Id::Theme, Glyphs::Tone::Vio, "Тема", nullptr, w - Px(68) - segW - Px(30));
          const int pm = Segments(dl, ImVec2(p.x + w - Px(14), p.y + (h - Px(34)) * 0.5f), Px(34), kModes, 3, shown, "##themeMode");
          if (pm >= 0) { Theme::SetMode(pm == 0 ? 2 : pm == 1 ? 1 : 0); Theme::ReloadOptions(); }
          ThemeChoice(ImVec2(p.x + Px(68), p.y + h - Px(6)), previewW);
          g.End(h + tilesH);

          // любимый цвет: кружки 24 в той же строке справа
          { const ImVec2 q = g.Row(h, true);
            const int presets = Theme::kAccentPresets;
            const float r = Px(12), step = Px(32);
            const float rowW = step * presets + Px(8);
            RowLabel(dl, q, h, Glyphs::Id::Heart, Glyphs::Tone::Ros, "Любимый цвет", nullptr, w - Px(68) - rowW - Px(30));
            const Settings s = Config::Get();
            for (int i = 0; i < presets; ++i) {
                ImGui::PushID(i);
                if (Widgets::Swatch("##accent", ImVec2(q.x + w - Px(18) - r - (presets - 1 - i) * step, q.y + h * 0.5f), r, Theme::AccentPreset(i).WithAlpha(1.0f), s.accent == i))
                    Config::Update([&](Settings& x2) { x2.accent = i; });
                ImGui::PopID();
            }
            g.End(h); }

          // фон: «Дыхание / Шёлк / Голос» и выключатель
          { static const char* kNames[] = { "Сакура", "Звезда", "Нити", "Вуаль", "Каракули" }; // остальные фоны — в «Все настройки вида»
            static const int kValues[] = { 25, 26, 27, 28, 23 };
            const bool on = Config::Value("look", "backdrop_on", "1") == "1";
            int cur = -1;
            for (int i = 0; i < 5; ++i) if (kValues[i] == static_cast<int>(Config::Get().backdrop)) cur = i;
            const char* kWith[] = { "Нет", kNames[0], kNames[1], kNames[2], kNames[3], kNames[4] };
            const int ps = SegRow(g, Glyphs::Id::Wallpaper, Glyphs::Tone::Blu, "Фон", "Живой фон главного экрана", kWith, 6, on ? cur + 1 : 0);
            if (ps == 0) Config::SetValue("look", "backdrop_on", "0");
            else if (ps > 0) { Config::SetValue("look", "backdrop_on", "1"); Config::Update([&](Settings& x2) { x2.backdrop = static_cast<Backdrop>(kValues[ps - 1]); }); } }

          // «Каракули» — свои настройки под стрелочкой (его просьба 28.11): узор-тетрадь, сколько, размер, яркость, где, какие, движение
          if (Config::Value("look", "backdrop_on", "1") == "1" && Config::Get().backdrop == Backdrop::Doodles) {
            static bool s_open = false;
            { const ImVec2 q = g.Row(h, true);
              RowLabel(dl, q, h, Glyphs::Id::Heart, Glyphs::Tone::Ros, "Каракули", s_open ? "Узор, сколько, где и какие" : "Нажми, чтобы настроить", w - Px(120));
              ImGui::SetCursorScreenPos(q);
              if (ImGui::InvisibleButton("##doodlesOpen", ImVec2(w, h))) s_open = !s_open;
              if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
              static float s_arrow = 0;
              Theme::Motion::To(s_arrow, s_open ? 1.0f : 0.0f, ImGui::GetIO().DeltaTime, Theme::Motion::kFast);
              const ImVec2 ac(q.x + w - Px(30), q.y + h * 0.5f);
              const float r = Px(5), an = s_arrow * 1.5708f; // стрелка вправо → вниз
              const auto R = [&](float x, float y) { return ImVec2(ac.x + x * std::cos(an) - y * std::sin(an), ac.y + x * std::sin(an) + y * std::cos(an)); };
              dl->AddPolyline(std::vector<ImVec2>{ R(-r * 0.5f, -r), R(r * 0.5f, 0), R(-r * 0.5f, r) }.data(), 3, Theme::kInkSoft, 0, Px(1.8f));
              g.End(h); }
            if (s_open) {
              const auto num = [](const char* key, const char* def) { return std::atoi(Config::Value("doodles", key, def).c_str()); };
              static const char* kPattern[] = { "Каракули", "Клетка", "Линейка", "Точки" };
              const int pp = SegRow(g, Glyphs::Id::Doc, Glyphs::Tone::Vio, "Узор", "Основа под рисунками", kPattern, 4, std::clamp(num("pattern", "0"), 0, 3));
              if (pp >= 0) Config::SetValue("doodles", "pattern", std::to_string(pp));
              struct SliderDef { const char* key; const char* def; const char* title; const char* about; int lo, hi; const char* fmt; };
              static const SliderDef kSliders[] = {
                  { "amount", "100", "Сколько", "0 — только узор, без рисунков", 0, 200, "%d%%" },
                  { "size", "100", "Размер", nullptr, 50, 200, "%d%%" },
                  { "bright", "100", "Заметность", nullptr, 30, 250, "%d%%" } };
              for (const SliderDef& sd : kSliders) {
                const ImVec2 q = g.Row(h, true);
                const float sw = std::min(Px(260), w * 0.38f);
                RowLabel(dl, q, h, Glyphs::Id::Sliders, Glyphs::Tone::Blu, sd.title, sd.about, w - Px(68) - sw - Px(40));
                int value = std::clamp(num(sd.key, sd.def), sd.lo, sd.hi);
                ImGui::SetCursorScreenPos(ImVec2(q.x + w - Px(18) - sw, q.y + h * 0.5f - Px(12)));
                ImGui::PushFont(Theme::body, Px(Theme::kControlText));
                ImGui::PushID(sd.key);
                if (Widgets::Slider("##v", &value, sd.lo, sd.hi, sd.fmt, sw)) Config::SetValue("doodles", sd.key, std::to_string(value));
                ImGui::PopID();
                ImGui::PopFont();
                g.End(h);
              }
              static const char* kPlace[] = { "Везде", "По краям", "В углах" };
              const int pl = SegRow(g, Glyphs::Id::Layers, Glyphs::Tone::Tea, "Где", "Под полем ввода рисунки всегда тише", kPlace, 3, std::clamp(num("place", "0"), 0, 2));
              if (pl >= 0) Config::SetValue("doodles", "place", std::to_string(pl));
              { // какие рисунки: шесть слов-переключателей
                const ImVec2 q = g.Row(h, true);
                static const char* kKinds[] = { "звёзды", "сердца", "спирали", "волны", "плюсы", "искры" };
                int kinds = std::clamp(num("kinds", "63"), 0, 63);
                float totalW = 0;
                for (const char* k : kKinds) totalW += TxtW(Theme::semibold, Px(13), Lang::Tr(k)) + Px(24) + Px(6);
                RowLabel(dl, q, h, Glyphs::Id::Star, Glyphs::Tone::Amb, "Какие", nullptr, w - Px(68) - totalW);
                float x = q.x + w - Px(14) - totalW;
                for (int k = 0; k < 6; ++k) {
                  const char* label = Lang::Tr(kKinds[k]);
                  const float cw = TxtW(Theme::semibold, Px(13), label) + Px(24);
                  const ImVec2 c0(x, q.y + h * 0.5f - Px(15)), c1(x + cw, q.y + h * 0.5f + Px(15));
                  const bool on = (kinds >> k) & 1;
                  ImGui::SetCursorScreenPos(c0);
                  ImGui::PushID(k);
                  if (ImGui::InvisibleButton("##kind", ImVec2(cw, c1.y - c0.y))) { kinds ^= 1 << k; Config::SetValue("doodles", "kinds", std::to_string(kinds)); }
                  const bool hov = ImGui::IsItemHovered();
                  ImGui::PopID();
                  if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                  dl->AddRectFilled(c0, c1, on ? Theme::Accent().WithAlpha(Theme::Light() ? 0.16f : 0.24f) : Theme::Overlay(hov ? 10 : 5), Px(15));
                  Txt(dl, Theme::semibold, Px(13), ImVec2(c0.x + Px(12), (c0.y + c1.y - Px(13)) * 0.5f - Px(1)), on ? Theme::kInk : Theme::kInkSoft, label);
                  x += cw + Px(6);
                }
                g.End(h);
              }
              { const ImVec2 q = g.Row(h, true);
                RowLabel(dl, q, h, Glyphs::Id::Wave, Glyphs::Tone::Pea, "Покачиваются", nullptr, w - Px(120));
                bool motion = Config::Value("doodles", "motion", "1") == "1";
                Widgets::SetNextToggleHit(q, ImVec2(q.x + w, q.y + h));
                if (Widgets::Toggle("##doodleMotion", ImVec2(q.x + w - Px(18) - Px(34), q.y + h * 0.5f - Px(9)), &motion, Theme::Accent().WithAlpha(1.0f)))
                  Config::SetValue("doodles", "motion", motion ? "1" : "0");
                g.End(h); }
            }
          }

          // размер интерфейса: 80–120 %
          { const ImVec2 q = g.Row(h, true);
            const float sw = std::min(Px(260), w * 0.38f);
            RowLabel(dl, q, h, Glyphs::Id::Search, Glyphs::Tone::Tea, "Размер интерфейса", "Текст и блоки вместе", w - Px(68) - sw - Px(40));
            static int s_scale = -1;
            if (s_scale < 0) s_scale = Theme::FontScale();
            ImGui::SetCursorScreenPos(ImVec2(q.x + w - Px(18) - sw, q.y + h * 0.5f - Px(12)));
            ImGui::PushFont(Theme::body, Px(Theme::kControlText));
            Widgets::Slider("##fontSizeMin", &s_scale, 80, 120, "%d%%", sw);
            ImGui::PopFont();
            if (ImGui::IsItemDeactivatedAfterEdit()) Theme::SetFont(Theme::FontIndex(), s_scale); // шрифты грузим, когда ползунок отпустили
            g.End(h); }

          // шрифт
          { const ImVec2 q = g.Row(h, true);
            const float cw = std::min(Px(260), w * 0.38f);
            RowLabel(dl, q, h, Glyphs::Id::Font, Glyphs::Tone::Amb, "Шрифт", nullptr, w - Px(68) - cw - Px(40));
            ImGui::SetCursorScreenPos(ImVec2(q.x + w - Px(18) - cw, q.y + h * 0.5f - Px(17)));
            ImGui::PushFont(Theme::body, Px(Theme::kControlText));
            DrawFontFace(cw);
            ImGui::PopFont();
            g.End(h); }
          PageRow(g, MLookMore, 0); }
    }

    // ---------------------------------------------------------------- вся страница
    void DrawMinimal(ImVec2 origin, ImVec2 size, float dt) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float w = std::min(Px(760), size.x - Px(48)), x = std::round(origin.x + (size.x - w) * 0.5f);
        const float y0 = origin.y + Px(10);
        bool searched = false;
        Tour::Mark("search", ImVec2(x, y0), ImVec2(x + w, y0 + Px(46)));
        if (DrawSearchField(dl, ImVec2(x, y0), w)) searched = true; // поиск 46 / 15 px
        const std::wstring query = Lower(Text::Trim(g_query).c_str());
        const float y1 = y0 + Px(46) + Px(14);
        if (g_mpage < 0) { // переключатель «Приложение / Поверх экрана» на всю ширину (38 / 14,5)
            const float h = Px(38);
            const ImVec2 a(x, y1), b(x + w, y1 + h);
            dl->AddRectFilled(a, b, CtlFill(), h * 0.5f);
            static Theme::Motion::Spring s_tabSpring{ static_cast<float>(g_tab), 0.0f };
            const float s_pos = std::clamp(s_tabSpring.Step(static_cast<float>(g_navPending && g_navPage < 0 ? g_navTab : g_tab), dt, Theme::Motion::kNormal), 0.0f, 1.0f);
            const float half = (w - Px(8)) * 0.5f;
            const ImVec2 s0(a.x + Px(4) + half * s_pos, a.y + Px(4)), s1(s0.x + half, b.y - Px(4));
            if (Theme::Light()) Theme::SoftShadow(dl, s0, s1, (s1.y - s0.y) * 0.5f, Px(1), Px(5), Theme::ShadowColor(1.8f));
            dl->AddRectFilled(s0, s1, Theme::Light() ? Theme::SurfaceSolid() : IM_COL32(255, 255, 255, 26), (s1.y - s0.y) * 0.5f);
            static const Glyphs::Id kGlyph[] = { Glyphs::Id::Gear, Glyphs::Id::Overlay };
            static const char* kName[] = { "Приложение", "Поверх экрана" };
            for (int i = 0; i < 2; ++i) {
                const ImVec2 h0(a.x + Px(4) + half * i, a.y), h1(h0.x + half, b.y);
                ImGui::SetCursorScreenPos(h0);
                ImGui::PushID(i);
                if (ImGui::InvisibleButton("##tab", ImVec2(half, h))) { if (g_tab != i || g_navPending) OpenMPage(-1, i); g_query[0] = 0; }
                if (ImGui::IsItemHovered() && g_tab != i) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ImGui::PopID();
                const char* name = Lang::Tr(kName[i]);
                const float fs = Px(14.5f), tw = Px(18) + Px(8) + TxtW(Theme::semibold, fs, name), tx = std::round((h0.x + h1.x - tw) * 0.5f);
                const float on = std::clamp(1.0f - std::fabs(s_pos - i), 0.0f, 1.0f);
                const ImU32 ink = on > 0.5f ? Theme::kInk : Theme::kInkSoft;
                Glyphs::Draw(dl, kGlyph[i], ImVec2(tx + Px(9), (a.y + b.y) * 0.5f), Px(18), ink, on > 0.5f && Theme::Light() ? Theme::SurfaceSolid() : (Theme::Light() ? Theme::Background(0).WithAlpha(1.0f) : IM_COL32(48, 42, 60, 255)));
                Txt(dl, Theme::semibold, fs, ImVec2(tx + Px(26), (a.y + b.y - fs) * 0.5f - Px(1)), ink, name);
            }
        } else { // «< Настройки» и заголовок страницы 30
            const char* back = Lang::Tr("Настройки");
            const float fs = Px(14), bw = Px(16) + TxtW(Theme::body, fs, back);
            ImGui::SetCursorScreenPos(ImVec2(x - Px(4), y1 - Px(4)));
            if (ImGui::InvisibleButton("##mBack", ImVec2(bw + Px(8), Px(26)))) { OpenMPage(-1, g_tab); g_query[0] = 0; }
            const bool hot = ImGui::IsItemHovered();
            if (hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const ImU32 col = hot ? Theme::kInk : Theme::InkSoft2();
            const float cy = y1 + Px(9);
            dl->AddLine(ImVec2(x + Px(6), cy - Px(5)), ImVec2(x + Px(1), cy), col, Px(1.7f));
            dl->AddLine(ImVec2(x + Px(1), cy), ImVec2(x + Px(6), cy + Px(5)), col, Px(1.7f));
            Txt(dl, Theme::body, fs, ImVec2(x + Px(14), cy - fs * 0.6f), col, back);
            if (g_mpage >= 0) Txt(dl, Theme::semibold, Px(30), ImVec2(x, y1 + Px(22)), Theme::kInk, Lang::Tr(kMPage[g_mpage].name));
        }
        const float contentTop = y1 + Px(54);

        // прокрутка — на всю ширину окна (полоса у края), содержимое — колонкой по центру
        if (g_lastShown == -1) { ImGui::SetNextWindowScroll(ImVec2(0, 0)); g_lastShown = 0; }
        ImGui::SetCursorScreenPos(ImVec2(origin.x, contentTop));
        ImGui::BeginChild("##settingsMinimal", ImVec2(size.x - Px(6), origin.y + size.y - contentTop), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
        ImDrawList* cl = ImGui::GetWindowDrawList();
        const int vtx0 = cl->VtxBuffer.Size;
        const ImVec2 bodyPos = ImGui::GetWindowPos(), bodySize = ImGui::GetWindowSize();
        g_viewTop = bodyPos.y; g_viewBottom = bodyPos.y + bodySize.y;
        Widgets::SmoothScroll(&g_scrollTo);
        if (g_navPending && (g_leaveT += dt / Theme::Motion::kFast) >= 1.0f) { g_navPending = false; ApplyMPage(g_navPage, g_navTab); ImGui::SetScrollY(0.0f); }
        const float leave = g_navPending ? Theme::Motion::Out(g_leaveT) : 0.0f;
        if (!g_navPending) Theme::Motion::To(g_contentAnim, 1.0f, dt, Theme::Motion::kLarge);
        const float appear = g_navPending ? 1.0f : Theme::Motion::Out(std::min(1.0f, g_contentAnim * 1.05f));
        const float pageTop = g_mpage >= 0 ? Px(18) : Px(26); // под заголовком 30 — без пустой полосы (компактнее)
        ImGui::SetCursorScreenPos(ImVec2(x, bodyPos.y - ImGui::GetScrollY() + pageTop + std::round((1.0f - appear) * Px(24) * g_sectionDir - leave * Px(12))));
        if (!query.empty()) { // поиск — по всем разделам, строки как на страницах
            bool any = false;
            for (int s = 0; s < kSections; ++s) {
                if (!std::any_of(std::begin(kItems), std::end(kItems), [&](const Item& it) { return it.section == s && Matches(it, query) && !IsAdvanced(it.title); })) continue;
                any = true;
                DrawCard(static_cast<Section>(s), query, w);
                ImGui::SetCursorScreenPos(ImVec2(x, ImGui::GetCursorScreenPos().y));
            }
            if (!any) {
                const std::string empty = std::string(Lang::Tr("ничего не нашла по")) + " «" + Text::Trim(g_query) + "»";
                Txt(cl, Theme::body, Px(14), ImVec2(x + (w - TxtW(Theme::body, Px(14), empty.c_str())) * 0.5f, ImGui::GetCursorScreenPos().y + Px(30)), Theme::InkFaint(), empty.c_str());
                ImGui::Dummy(ImVec2(w, Px(60)));
            }
        } else if (g_mpage < 0) {
            if (g_tab == 0) DrawAppHome(cl, x, w); else DrawOverlayHome(cl, x, w);
        } else if (g_mpage == MIsland) {
            DrawIslandPage(cl, x, w);
        } else if (g_mpage == MAppearance) {
            DrawAppearancePage(cl, x, w);
        } else {
            g_page = g_section = kMPage[g_mpage].section;
            g_cardPage = g_mpage;
            DrawCard(kMPage[g_mpage].section, query, w);
            g_cardPage = -1;
        }
        ImGui::Dummy(ImVec2(w, Px(16)));
        Theme::FadeEdges(cl, vtx0, bodyPos.y, bodyPos.y + bodySize.y, Px(24));
        if (const float alpha = appear * (1.0f - leave); alpha < 0.999f) // уезжающая гаснет, новая проявляется
            for (int i = vtx0; i < cl->VtxBuffer.Size; ++i) {
                ImU32& c = cl->VtxBuffer[i].col;
                c = (c & 0x00FFFFFFu) | (static_cast<ImU32>((c >> 24) * alpha) << 24);
            }
        ImGui::EndChild();
        if (searched) { g_lastShown = -1; g_contentAnim = 0.3f; }
    }
}

void SettingsPage::Open(int section) {
    static const int kFromOldSections[13] = { 0, 6, 3, 3, 3, 0, 4, 5, 2, 2, 0, 0, 0 }; // обучение и проверки зовут разделы старыми номерами
    if (section >= 0 && section < 13) section = kFromOldSections[section];
    if (section >= 0 && section < kSections) {
        g_section = section;
        g_page = section; // сразу этот раздел
        const int mp = MPageForSection(section);
        OpenMPage(mp, section == OverlayPage ? 1 : 0);
        g_scrollTo = 0.0f;
        g_holdSectionUntil = ImGui::GetTime() + 0.8;
    } else if (!g_open) { g_page = -1; g_mpage = -1; } // просто открыли — главная настроек
    if (g_open) return;
    LoadBuffers();
    g_open = true;
    g_justOpened = true;
    g_contentAnim = 0.0f;
}

void SettingsPage::Close() { g_open = false; }
void SettingsPage::OpenIsland() { g_islandRequest = true; } // откроется в PollReveal — там же закрываются другие страницы
void SettingsPage::OpenTab(int tab, int page) { Open(-1); OpenMPage(page >= 0 && page < kMPages ? page : -1, tab ? 1 : 0); }
bool SettingsPage::IsOpen() { return g_open; }
// В минимализме место в настройках — страница (g_mpage) и вкладка списка: page ≥ 0 — страница, −1 — список «Приложение», −2 — «Поверх экрана».
int SettingsPage::Page() { return Theme::Aurora() ? (g_navPending ? (g_navPage >= 0 ? g_navPage : -1 - g_navTab) : g_mpage >= 0 ? g_mpage : -1 - g_tab) : g_page; }
bool SettingsPage::Back() {
    if (!Theme::Aurora()) { if (g_page < 0) return false; SetPage(-1); return true; }
    const int page = g_navPending ? g_navPage : g_mpage;
    if (page < 0) return false;
    OpenMPage(-1, page >= MIsland ? 1 : 0); // наверх — к списку своей вкладки
    return true;
}
void SettingsPage::SetPage(int page) {
    if (Theme::Aurora()) { OpenMPage(page >= 0 && page < kMPages ? page : -1, page >= 0 ? (page >= MIsland ? 1 : 0) : (page == -2 ? 1 : 0)); return; }
    if (page == g_page) return;
    g_sectionDir = page > g_page ? 1 : -1;
    g_page = page >= 0 && page < kSections ? page : -1;
    if (g_page >= 0) g_section = g_page;
    if (g_page < 0) g_mpage = -1; else if (g_mpage < 0 || kMPage[g_mpage].section != g_page) g_mpage = MPageForSection(g_page);
    g_contentAnim = 0.35f;
    g_scrollTo = 0.0f;
}
bool SettingsPage::Covers() { return g_open && g_anim > 0.97f; }
float SettingsPage::Visibility() { return g_anim; }

void SettingsPage::Draw(ImVec2 screen, float top, float dt) {
    g_anim += ((g_open ? 1.0f : 0.0f) - g_anim) * Theme::Ease(dt, g_open ? 13.0f : 24.0f); // старая страница исчезает сразу, не наезжая на новую
    if (g_anim < 0.04f) return;
    const float ease = Theme::PageAlpha(g_anim, g_open);
    const float slide = (1.0f - ease) * Px(14); // въезжает чуть снизу

    ImGui::SetNextWindowPos(ImVec2(Theme::railWidth + Theme::PageShift(g_slide, g_open, g_anim, screen.x), top)); // правее панели вкладок
    ImGui::SetNextWindowSize(ImVec2(screen.x - Theme::railWidth, screen.y - top));
    if (g_justOpened) ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ease);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, PageColor(Config::Get().glass ? 0.7f : 0.85f)); // фон Ани виден, но не мешает читать (3D-фоны яркие)
    if (g_reveal >= 0 && (g_revealTime += dt) > kRevealSeconds) g_reveal = -1;
    ImGui::Begin("##settingsPage", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 origin(ImGui::GetWindowPos().x, ImGui::GetWindowPos().y + slide);
    const ImVec2 size = ImGui::GetWindowSize();
    const float margin = Px(16);

    // разделы слева — плавающая карточка (в узком окне — только значки)
    const float headerY = origin.y + Px(8); // заголовок и поиск — повыше, настройкам больше места

    // разделы — плитками столбиком слева, колонка настроек — правее, широкая (до 1280)
    // «компактный минимализм»: слева узкая колонка (поиск + разделы с эмодзи), справа — открытый раздел строками
    const bool minimal = Theme::Aurora();
    if (minimal) { // «компактный минимализм»: колонка по центру, вкладки «Приложение / Поверх экрана», страницы разделов
        DrawMinimal(origin, size, dt);
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(4);
        g_justOpened = false;
        if (g_colorDirty && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) { Config::Save(); g_colorDirty = false; }
        return;
    }
    const float sideW = std::clamp(size.x * 0.2f, Px(200), Px(240)), sideX = origin.x + Px(20);
    const float tilesW = minimal ? sideW : 0.0f; // в прежнем виде меню разделов слева нет: разделы — на главной настроек (вариант F)
    const float sideRight = minimal ? sideX + sideW + Px(32) : origin.x + margin;
    float columnWidth = std::min(minimal ? Px(860) : Px(1100), origin.x + size.x - margin - Px(12) - sideRight);
    const float left = minimal ? sideRight : std::max(sideRight, origin.x + (size.x - columnWidth) * 0.5f);
    columnWidth = std::min(columnWidth, origin.x + size.x - margin - Px(12) - left);
    const float right = left + columnWidth;

    const char* pageTitle = g_page >= 0 ? kInfo[g_page].name : "Настройки";
    const float backW = g_page >= 0 && !minimal ? Px(44) : 0.0f; // в разделе — стрелка «назад» перед названием
    const float titleSize = Px(26), aboutSize = Px(14);
    const float titleWidth = minimal
        ? std::max(Theme::semibold->CalcTextSizeA(titleSize, FLT_MAX, 0.0f, Lang::Tr(pageTitle)).x, Theme::body->CalcTextSizeA(aboutSize, FLT_MAX, 0.0f, Lang::Tr(kInfo[g_page].about)).x)
        : Widgets::TextSize(Theme::hero, Lang::Tr(pageTitle)).x + backW;
    float searchWidth = minimal ? sideW : std::min(Px(320), columnWidth - titleWidth - Px(24));
    ImVec2 searchPos = minimal ? ImVec2(sideX, headerY + Px(4)) : ImVec2(right - searchWidth, headerY);
    float contentTop = headerY + (minimal ? Px(70) : Px(56));
    if (!minimal && searchWidth < Px(180)) { // не влезает рядом с заголовком — под ним во всю ширину
        searchWidth = right - left;
        searchPos = ImVec2(left, contentTop);
        contentTop += Px(52);
    }
    const float tilesTop = contentTop, tilesH = Px(37) * kSections + Px(14);

    // «Редактирование»: заголовок, поиск, разделы и карточки двигаются. Пока ничего не трогали — всё как задумано;
    // иначе прокрутка на всю страницу, а заголовок, поиск и разделы рисуются в ней поверх карточек (иначе под прокруткой их не нажать)
    std::string cardIds[kSections];
    bool custom = HomeLayout::Editing() || HomeLayout::Moved("set_title") || HomeLayout::Moved("set_search") || HomeLayout::Moved("set_side");
    float cardsUp = 0.0f; // насколько карточки подняли выше их обычного верха
    for (int s = 0; s < kSections; ++s) {
        cardIds[s] = "set_card_" + std::to_string(s);
        custom = custom || HomeLayout::Moved(cardIds[s].c_str());
        cardsUp = std::min(cardsUp, HomeLayout::Shift(cardIds[s].c_str(), screen).y);
    }
    const ImVec2 pageMin = origin, pageMax(origin.x + size.x, origin.y + size.y);
    bool searched = false;
    auto drawHeader = [&](ImDrawList* dl) {
        HomeLayout::SetArea(pageMin, pageMax);
        const ImVec2 ts = HomeLayout::Shift("set_title", screen);
        const ImVec2 title(left + ts.x, headerY + ts.y);
        if (g_page >= 0 && !minimal) { // назад — на главную настроек
            ImGui::SetCursorScreenPos(ImVec2(title.x - Px(4), title.y + Px(8)));
            if (ImGui::InvisibleButton("##settingsBack", ImVec2(Px(36), Px(36)))) { g_page = -1; g_contentAnim = 0.35f; g_sectionDir = -1; g_scrollTo = 0.0f; }
            const bool bh = ImGui::IsItemHovered();
            if (bh) { dl->AddRectFilled(ImVec2(title.x - Px(4), title.y + Px(8)), ImVec2(title.x + Px(32), title.y + Px(44)), Theme::Overlay(14), Px(10)); Widgets::Tooltip("%s", Lang::Tr("все настройки")); }
            const ImVec2 c(title.x + Px(14), title.y + Px(26));
            dl->AddLine(ImVec2(c.x + Px(4), c.y - Px(8)), ImVec2(c.x - Px(4), c.y), bh ? Theme::kInk : Theme::kInkSoft, Px(2));
            dl->AddLine(ImVec2(c.x - Px(4), c.y), ImVec2(c.x + Px(4), c.y + Px(8)), bh ? Theme::kInk : Theme::kInkSoft, Px(2));
        }
        if (minimal) { // название раздела и одна строка пояснения — без плиток и градиентов
            dl->AddText(Theme::semibold, titleSize, ImVec2(title.x, title.y + Px(2)), Theme::kInk, Lang::Tr(pageTitle));
            dl->AddText(Theme::body, aboutSize, ImVec2(title.x + Px(1), title.y + titleSize + Px(8)), Theme::InkSoft2(), Lang::Tr(kInfo[g_page].about));
        } else
        Widgets::Text(dl, Theme::hero, ImVec2(title.x + backW, title.y), Theme::kInk, pageTitle);
        HomeLayout::Report("set_title", "заголовок", ImVec2(title.x - Px(8), title.y - Px(6)), ImVec2(title.x + titleWidth + Px(8), title.y + Px(52)), HomeLayout::kFixed);

        const ImVec2 ss = HomeLayout::Shift("set_search", screen);
        const float searchW = std::clamp(searchWidth * HomeLayout::Scale("set_search"), Px(140), std::max(Px(140), size.x - Px(32)));
        const ImVec2 search(searchPos.x + ss.x, searchPos.y + ss.y);
        Tour::Mark("search", search, ImVec2(search.x + searchW, search.y + Px(38)));
        if (DrawSearchField(dl, search, searchW)) searched = true;
        HomeLayout::Report("set_search", "поиск", ImVec2(search.x - Px(4), search.y - Px(4)), ImVec2(search.x + searchW + Px(4), search.y + Px(42)), HomeLayout::kWidth);

        if (minimal) DrawSidebar(dl, ImVec2(sideX, searchPos.y + Px(50)), tilesW); // разделы — под поиском
        (void)tilesTop; (void)tilesH; (void)tilesW; (void)&DrawSidebar; // в прежнем виде панель разделов слева не рисуется
        HomeLayout::ClearArea();
    };
    Tour::Mark("content", ImVec2(left, contentTop), ImVec2(right, std::min(origin.y + size.y - Px(12), contentTop + Px(520))));
    if (!custom) drawHeader(dl);

    // карточки
    const std::wstring query = Lower(Text::Trim(g_query).c_str());
    const float bodyTop = custom ? origin.y : contentTop;
    ImGui::SetCursorScreenPos(ImVec2(custom ? origin.x : left - Px(4), bodyTop));
    if (g_lastShown == -1) { // новый поисковый запрос — список снова сверху
        ImGui::SetNextWindowScroll(ImVec2(0, 0));
        g_lastShown = 0;
    }
    // прокрутка — до правого края окна (полоса прокрутки у края, как в Astra)
    const float bodyLeft = custom ? origin.x : left - Px(4);
    ImGui::BeginChild("##settingsCards", ImVec2(origin.x + size.x - Px(6) - bodyLeft, origin.y + size.y - bodyTop), ImGuiChildFlags_None,
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
    ImDrawList* cardsList = ImGui::GetWindowDrawList();
    const int cardsVtx = cardsList->VtxBuffer.Size;
    const ImVec2 bodyPos = ImGui::GetWindowPos(), bodySize = ImGui::GetWindowSize();
    const float cardsTop = std::max(bodyPos.y, contentTop + cardsUp), cardsBottom = bodyPos.y + bodySize.y;
    g_viewTop = cardsTop;
    g_viewBottom = cardsBottom;
    Widgets::SmoothScroll(&g_scrollTo);
    g_contentAnim += (1.0f - g_contentAnim) * Theme::Ease(dt, 13.0f);
    const float appear = 1.0f - std::pow(1.0f - g_contentAnim, 3.0f);
    ImGui::PushClipRect(ImVec2(bodyPos.x, cardsTop), ImVec2(bodyPos.x + bodySize.x, cardsBottom), true);
    // следующий раздел приезжает снизу, предыдущий — сверху
    ImGui::SetCursorPos(ImVec2(left - bodyLeft, contentTop - bodyTop + Px(10) + std::round((1.0f - appear) * Px(70) * g_sectionDir)));
    // сдвинутая карточка оставляет своё место пустым — соседи не прыгают
    HomeLayout::SetArea(ImVec2(bodyPos.x + Px(4), bodyPos.y - ImGui::GetScrollY() + Px(2)), ImVec2(bodyPos.x + bodySize.x - Px(10), 1e6f));
    const float widest = bodySize.x - Px(14);
    bool any = false;
    if (query.empty() && g_page < 0) { DrawSettingsHome(std::min(columnWidth, widest), dt); any = true; }
    for (int s = 0; s < kSections && !(query.empty() && g_page < 0); ++s) {
        if (query.empty() && s != g_page) continue; // открыт один раздел; при поиске — все, где нашлось
        const bool show = std::any_of(std::begin(kItems), std::end(kItems), [&](const Item& item) {
            return item.section == s && Matches(item, query);
        });
        if (!show) continue;
        any = true;
        const char* id = cardIds[s].c_str();
        const ImVec2 flow = ImGui::GetCursorScreenPos(), shift = HomeLayout::Shift(id, screen);
        const float w = std::min(columnWidth * HomeLayout::Scale(id), widest);
        g_sectionTop[s] = ImGui::GetCursorPosY() + shift.y;
        ImGui::SetCursorScreenPos(ImVec2(flow.x + shift.x, flow.y + shift.y));
        DrawCard(static_cast<Section>(s), query, w);
        const float bottom = ImGui::GetItemRectMin().y - Px(16), next = ImGui::GetCursorScreenPos().y; // DrawCard ставит Dummy под собой
        HomeLayout::Report(id, kInfo[s].name, ImVec2(flow.x + shift.x, flow.y + shift.y), ImVec2(flow.x + shift.x + w, bottom), HomeLayout::kWidth);
        ImGui::SetCursorScreenPos(ImVec2(flow.x, flow.y + next - (flow.y + shift.y)));
        ImGui::Dummy(ImVec2(0, Px(12)));
    }
    HomeLayout::ClearArea();
    if (query.empty()) {
        if (g_scrollToSection >= 0) { g_scrollTo = 0.0f; g_scrollToSection = -1; } // раздел открывается своей страницей — сверху
        else if (ImGui::GetTime() > g_holdSectionUntil) { // плитка следует за прокруткой
            if (g_page >= 0) g_section = g_page;
        }
    }
    if (!any) {
        const std::string empty = "ничего не нашла по «" + Text::Trim(g_query) + "»";
        ImGui::Dummy(ImVec2(0, Px(40)));
        ImGui::SetCursorPosX(left - bodyLeft + (columnWidth - Widgets::TextSize(Theme::body, empty.c_str()).x) * 0.5f);
        ImGui::TextDisabled("%s", empty.c_str());
    }
    ImGui::Dummy(ImVec2(0, Px(12)));
    ImGui::PopClipRect();
    Theme::FadeEdges(cardsList, cardsVtx, cardsTop, cardsBottom, Px(34)); // у краёв карточки тают, а не обрезаются
    if (custom) { // заголовок, поиск и разделы — поверх карточек и не листаются; размер прокрутки они не меняют
        ImGuiWindow* body = ImGui::GetCurrentWindow();
        const ImVec2 maxPos = body->DC.CursorMaxPos;
        drawHeader(cardsList);
        body->DC.CursorMaxPos = maxPos;
    }
    ImGui::EndChild();
    if (searched) { g_lastShown = -1; g_contentAnim = 0.3f; } // новый запрос — список снова сверху

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(4);
    g_justOpened = false;
    if (g_colorDirty && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) { // палитру закрыли — сохраняем
        Config::Save();
        g_colorDirty = false;
    }
}

// ---------------------------------------------------------------- «где эта настройка?»
namespace {
    // слово → основа: «погоды» и «погода» совпадут
    std::wstring Stem(const std::wstring& w) { return w.substr(0, std::clamp<size_t>(w.size() - 1, 3, 5)); }

    std::vector<std::wstring> Stems(const std::wstring& text) {
        static const std::wstring kSkip[] = { L"где", L"как", L"мне", L"это", L"эта", L"этот", L"там", L"тут", L"аня", L"есть", L"можно",
            L"настройка", L"настройки", L"настройку", L"настроек", L"настройках", L"настроить", L"найти", L"найди", L"покажи",
            L"поменять", L"изменить", L"включить", L"выключить", L"отключить", L"сделать", L"поставить", L"убрать", L"менять",
            L"меняется", L"пункт", L"где-то", L"пожалуйста", L"потерялся", L"потерялась", L"подскажи", L"скажи", L"чтобы", L"что" };
        std::vector<std::wstring> out;
        std::wstring word;
        auto flush = [&] {
            if (word.size() >= 3 && std::find(std::begin(kSkip), std::end(kSkip), word) == std::end(kSkip)) out.push_back(Stem(word));
            word.clear();
        };
        for (wchar_t c : Text::LowerRu(text) + L" ") {
            if (std::iswalnum(c)) word += c;
            else flush();
        }
        return out;
    }

    int Score(const Item& item, const std::vector<std::wstring>& stems) {
        const std::wstring title = Text::LowerRu(Text::ToWide(item.title)), hint = Text::LowerRu(Text::ToWide(item.hint)),
                           section = Text::LowerRu(Text::ToWide(kInfo[item.section].name));
        int score = 0;
        for (const auto& s : stems) {
            if (title.find(s) != std::wstring::npos) score += 3;
            else if (section.find(s) != std::wstring::npos) score += 2;
            else if (hint.find(s) != std::wstring::npos) score += 1;
        }
        return score;
    }

    int FindByWords(const std::string& question, int* bestScore) {
        const auto stems = Stems(Text::ToWide(question));
        int best = -1, top = 0;
        for (int i = 0; i < static_cast<int>(std::size(kItems)); ++i)
            if (const int s = Score(kItems[i], stems); s > top) { top = s; best = i; }
        if (bestScore) *bestScore = top;
        return best;
    }

    // слова не помогли — нейросеть выбирает пункт по смыслу («где сделать её прозрачной» → «Плотность фона»)
    int FindByAi(const std::string& question) {
        std::string list;
        for (int i = 0; i < static_cast<int>(std::size(kItems)); ++i)
            list += std::to_string(i + 1) + ". " + kInfo[kItems[i].section].name + " → " + kItems[i].title + ": " + kItems[i].hint + "\n";
        const std::string answer = Ai::Quiet("Вот пункты настроек программы:\n" + list + "\nПользователь спрашивает: «" + question +
            "». Какой пункт ему нужен? Ответь только номером пункта, без слов. Если ни один не подходит — ответь 0.");
        const int n = std::atoi(Text::Trim(answer).c_str());
        return n >= 1 && n <= static_cast<int>(std::size(kItems)) ? n - 1 : -1;
    }
}

std::optional<SettingsPage::Found> SettingsPage::Reveal(const std::string& question, bool askAi) {
    int score = 0;
    int index = FindByWords(question, &score);
    if (score < (askAi ? 2 : 3)) index = askAi ? FindByAi(question) : -1; // без нейросети — только если слово есть в названии
    if (index < 0) return std::nullopt;
    g_revealRequest = index;
    return Found{ kInfo[kItems[index].section].name, kItems[index].title };
}

bool SettingsPage::PollReveal() {
    if (g_islandRequest.exchange(false)) { Open(OverlayPage); OpenMPage(MIsland, 1); g_query[0] = '\0'; return true; }
    const int index = g_revealRequest.exchange(-1);
    if (index < 0) return false;
    Open(kItems[index].section);
    OpenMPage(MPageOf(kItems[index]), 0); // минимализм: страница, где эта строка
    if (IsAdvanced(kItems[index].title)) g_more[kItems[index].section] = true;
    g_query[0] = '\0';
    g_reveal = index;
    g_revealTime = 0.0f;
    g_revealScroll = true;
    g_lastShown = g_section; // прокрутку не сбрасывать наверх — сами доедем
    return true;
}
