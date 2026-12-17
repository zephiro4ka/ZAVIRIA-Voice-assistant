#include "Ears.h"
#include "EspeechVoice.h"

#include "Lang.h"
#include "Launcher.h"
#include "Pult.h"
#include "Scenarios.h"
#include "Platform.h"
#include "BodySounds.h"
#include "Brain.h"
#include "LocalAi.h"
#include "Log.h"
#include "ModelStore.h"
#include "IdleUnload.h"
#include "Settings.h"
#include "SileroVoice.h"
#include "SpeechHealth.h"
#include "State.h"
#include "TextUtils.h"
#include "Voice.h"

#define MINIAUDIO_IMPLEMENTATION
#include "../miniaudio.h"
#include "../whisper.h"
#include "../ggml-backend.h"
#include "../third_party/nlohmann/json.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace {
    // ggml из пакетов Linux держит CPU и Vulkan в отдельных модулях (/usr/lib/ggml) — их надо подгрузить до whisper,
    // иначе устройств ноль и ggml падает. В Windows всё вшито при сборке.
    void LoadBackends() {
#ifndef _WIN32
        static std::once_flag once;
        std::call_once(once, [] { ggml_backend_load_all(); });
#endif
    }
    whisper_context* InitWhisper(const char* path, whisper_context_params params) {
        LoadBackends();
        // на ноутбуке первой идёт встроенная видеокарта — берём дискретную, если она есть (номер среди GPU, как считает whisper)
        ggml_backend_dev_t chosen = nullptr;
        for (size_t i = 0, gpu = 0; i < ggml_backend_dev_count(); ++i) {
            const auto type = ggml_backend_dev_type(ggml_backend_dev_get(i));
            if (type != GGML_BACKEND_DEVICE_TYPE_GPU && type != GGML_BACKEND_DEVICE_TYPE_IGPU) continue;
            if (!chosen || type == GGML_BACKEND_DEVICE_TYPE_GPU) chosen = ggml_backend_dev_get(i);
            if (type == GGML_BACKEND_DEVICE_TYPE_GPU) { params.gpu_device = static_cast<int>(gpu); break; }
            ++gpu;
        }
        // Видеопамяти мало (её заняла нейросеть или игра) — на видеокарте загрузка падает целиком, а не возвращает ошибку.
        // Поэтому заранее: файл модели + место на расчёты; не влезает — распознаём процессором
        if (params.use_gpu && chosen) {
            size_t free = 0, total = 0;
            ggml_backend_dev_memory(chosen, &free, &total);
            std::error_code ec;
            const auto size = std::filesystem::file_size(Os::FsPath(Text::ToWide(path)), ec);
            const unsigned long long need = ec ? 0ULL : size + size / 4 + (512ULL << 20);
            if (free > 0 && need > 0 && free < need) {
                params.use_gpu = false;
                Log::Write("распознавание: на видеокарте свободно " + std::to_string(free >> 20) + " МБ, модели нужно ≈" + std::to_string(need >> 20) + " МБ — работаю на процессоре");
            }
        }
        return whisper_init_from_file_with_params(path, params);
    }
    // «Стоп», «хватит», «замолчи», «Аня, стоп» — но не её собственные слова из колонок (их видно в подписи)
    bool IsStopWhileSpeaking(const std::string& heard) {
        const std::wstring text = Text::LowerRu(Text::ToWide(heard));
        std::string caption;
        bool live = false;
        Caption::Get(caption, live);
        const std::wstring saying = Text::LowerRu(Text::ToWide(caption));
        for (const wchar_t* word : { L"стоп", L"хватит", L"замолчи", L"помолчи", L"перестань", L"тихо", L"заткнись", L"остановись" })
            if (text.find(word) != std::wstring::npos && saying.find(word) == std::wstring::npos) return true;
        return false;
    }

    constexpr int kSampleRate = 16000;
    constexpr int kFrame = 320;                         // 20 мс
    constexpr size_t kPreRoll = kSampleRate * 3 / 10;   // 300 мс звука до начала речи
    constexpr size_t kMaxUtterance = kSampleRate * 20;  // фраза не длиннее 20 секунд
    constexpr Clock kMinSpeechMs = 350;                 // короче — не речь (но может быть кашлем или чихом)
    constexpr Clock kMinBurstMs = 150;                  // ещё короче — щелчок, даже не смотрим
    constexpr Clock kArmTimeoutMs = 8000;               // «говори» без речи — сдаёмся
    constexpr Clock kStrikeMinMs = 700;                 // самопроверка распознавания: только фразы не короче этого
    constexpr float kStrikeConfidence = 0.3f;           // уверенность ниже — фраза считается неразобранной
    constexpr int kStrikes = 4;                         // столько неразобранных фраз подряд — меняем модель

    std::thread g_thread;
    std::atomic<float> g_confidence{ 1.0f }; // насколько модель уверена в последней фразе
    std::atomic<float> g_nameConfidence{ 1.0f }; // насколько уверена, что в начале прозвучало имя (а не дописано по привычке)
    // Уверенность в имени: самые первые токены, где есть начало имени («Ан…»). Низкая — имя, скорее всего, «додумано»
    template <class TokenText, class TokenP>
    float NameSure(int tokens, TokenText text, TokenP prob) {
        const std::wstring name = Text::LowerRu(Text::ToWide(Config::Get().assistant.empty() ? std::string("Ави") : Config::Get().assistant));
        const std::wstring head = name.substr(0, std::min<size_t>(2, name.size()));
        float sure = 1.0f;
        for (int t = 0, seen = 0; t < tokens && seen < 5; ++t) {
            const std::wstring piece = Text::LowerRu(Text::ToWide(text(t)));
            if (piece.find_first_not_of(L" ,.!?") == std::wstring::npos || piece.find(L"[_") != std::wstring::npos) continue; // служебные и пустые
            ++seen;
            if (piece.find(head) != std::wstring::npos) sure = std::min(sure, prob(t));
        }
        return sure;
    }
    std::mutex g_inputMutex;
    std::vector<float> g_input; // сэмплы из колбэка микрофона
    // Сторож микрофона: когда пришёл последний звук и было ли в нём с открытия хоть что-то, кроме ровных нулей.
    // Одни нули с самого начала — микрофон выключен кнопкой или закрыт доступ к нему. Если звук уже был, нули — это
    // шумодав между фразами, а не поломка: о таком не сообщаем
    std::atomic<Clock> g_micDataAt{ 0 };
    std::atomic<bool> g_micHeard{ false };
    constexpr Clock kMicStalledMs = 3000;   // звук перестал приходить — устройство пропало
    constexpr Clock kMicSilentMs = 15000;   // столько ровной тишины с открытия — микрофон «немой»
    constexpr Clock kMicRetryMs = 3000;     // как часто искать микрофон, пока его нет

    void OnMicData(ma_device*, void*, const void* input, ma_uint32 frames) {
        if (!input || frames == 0) return;
        const float* samples = static_cast<const float*>(input);
        g_micDataAt = NowMs();
        if (!g_micHeard.load(std::memory_order_relaxed) && std::any_of(samples, samples + frames, [](float v) { return v != 0.0f; })) g_micHeard = true;
        std::lock_guard lock(g_inputMutex);
        if (g_input.size() < kSampleRate * 5) g_input.insert(g_input.end(), samples, samples + frames);
    }

    // [ears] gpu=1 (по умолч.): whisper считает на видеокарте через Vulkan (ggml 1.9.6) — фраза ~0,15 с вместо 1–2 с
    // на процессоре, точность та же (замер: тексты совпали). Нет Vulkan/видеокарты — whisper сам остаётся на процессоре.
    // видеокарта отказала посреди работы (кончилась видеопамять — её заняли нейросеть и голос): до перезапуска — процессор
    std::atomic<bool> g_gpuFailed{ false };
    bool UseGpu() { return !g_gpuFailed && Config::Value("ears", "gpu", "1") == "1"; }

    // Модели, от которых отказались в этом запуске: не прошли проверку или раз за разом не разбирали речь
    std::mutex g_skipMutex;
    std::vector<std::wstring> g_sessionSkip;
    bool Skipped(const std::wstring& path) {
        {
            std::lock_guard lock(g_skipMutex);
            if (std::find(g_sessionSkip.begin(), g_sessionSkip.end(), path) != g_sessionSkip.end()) return true;
        }
        return SpeechHealth::IsBroken(path);
    }
    void SkipForSession(const std::wstring& path, bool skip) {
        std::lock_guard lock(g_skipMutex);
        std::erase(g_sessionSkip, path);
        if (skip) g_sessionSkip.push_back(path);
    }

    std::wstring FindModelFile(const wchar_t* only = nullptr) {
        static const wchar_t* kAll[] = { L"ggml-zaviria-ru.bin", L"ggml-small.bin", L"ggml-zaviria-turbo.bin", L"ggml-small-q5_1.bin", L"ggml-base.bin", L"ggml-tiny.bin", L"ggml-medium-q5_0.bin", L"ggml-medium.bin", L"ggml-large-v3-turbo-q5_0.bin" }; // сначала быстрые
        const std::wstring chosen = Text::ToWide(Config::Value("ears", "model", "ggml-small.bin"));
        std::vector<const wchar_t*> kNames;
        if (only) kNames.push_back(only);
        else { kNames.push_back(chosen.c_str()); kNames.insert(kNames.end(), std::begin(kAll), std::end(kAll)); }
        static const wchar_t* kSubdirs[] = { L"", L"\\models", L"\\models\\speech", L"\\ZAVIRIA\\models" };
        std::wstring dir = Text::ExecutableDirectory();
        for (int level = 0; level < 4; ++level) {
            for (const wchar_t* sub : kSubdirs) {
                for (const wchar_t* name : kNames) {
                    std::wstring path = dir + sub + L"\\" + name;
                    if constexpr (Os::kSep != L'\\') for (wchar_t& c : path) if (c == L'\\') c = Os::kSep;
                    const DWORD attributes = GetFileAttributesW(path.c_str());
                    if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY) && (only || !Skipped(path))) return path;
                }
            }
            const size_t slash = dir.find_last_of(L"\\/");
            if (slash == std::wstring::npos) break;
            dir.resize(slash);
        }
        return {};
    }

    // Текст на лету: отдельный поток распознаёт ещё не законченную фразу
    std::mutex g_liveMutex;
    std::vector<float> g_liveAudio;
    std::string g_draftText;             // готовый черновик: если он покрывает всю фразу, ответ начинается сразу
    size_t g_draftSamples = 0;
    std::atomic<float> g_draftConfidence{ 1.0f };
    std::atomic<bool> g_liveWanted{ false }, g_liveBusy{ false }, g_reload{ false };
    std::atomic<bool> g_unreliable{ false };  // перезагрузка из-за плохих результатов, а не по выбору в настройках
    std::atomic<bool> g_decodeFailed{ false }; // последнее итоговое распознавание упало с ошибкой whisper

    // Чище звук для whisper — почти бесплатно по сравнению с самим распознаванием:
    // убрать постоянную составляющую и гул ниже ~90 Гц (вентилятор, сеть, удары по столу), отрезать тишину перед фразой
    void CleanAudio(std::vector<float>& pcm) {
        if (pcm.size() < static_cast<size_t>(kSampleRate / 10)) return;
        double mean = 0.0;
        for (float v : pcm) mean += v;
        mean /= static_cast<double>(pcm.size());
        // фильтр высоких частот второго порядка (Баттерворт), 90 Гц
        const double w0 = 2.0 * 3.14159265358979 * 90.0 / kSampleRate, alpha = std::sin(w0) / (2.0 * 0.7071), c = std::cos(w0);
        const double a0 = 1.0 + alpha;
        const double b0 = (1.0 + c) / 2.0 / a0, b1 = -(1.0 + c) / a0, b2 = b0, a1 = -2.0 * c / a0, a2 = (1.0 - alpha) / a0;
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        for (float& v : pcm) {
            const double x = v - mean;
            const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            v = static_cast<float>(y);
        }
        // тишина перед фразой: оставляем 0,2 с до первого звука — меньше работы и меньше выдумок whisper
        const size_t window = kSampleRate / 50; // 20 мс
        std::vector<float> levels;
        float loudest = 0.0f;
        for (size_t i = 0; i + window <= pcm.size(); i += window) {
            double e = 0.0;
            for (size_t j = i; j < i + window; ++j) e += static_cast<double>(pcm[j]) * pcm[j];
            levels.push_back(static_cast<float>(std::sqrt(e / window)));
            loudest = std::max(loudest, levels.back());
        }
        const float threshold = std::max(loudest * 0.08f, 1e-4f);
        size_t first = 0;
        while (first < levels.size() && levels[first] < threshold) ++first;
        const size_t start = first * window > static_cast<size_t>(kSampleRate / 5) ? first * window - kSampleRate / 5 : 0;
        if (start > 0 && start < pcm.size() / 2) pcm.erase(pcm.begin(), pcm.begin() + static_cast<std::ptrdiff_t>(start));
        // Громкость: тихий микрофон whisper слышит хуже — поднимаем речь до одного уровня (не больше чем в 8 раз)
        double speech = 0.0; size_t loud = 0;
        for (float l : levels) if (l >= threshold) { speech += static_cast<double>(l) * l; ++loud; }
        if (loud > 0) {
            const float rms = static_cast<float>(std::sqrt(speech / loud));
            float peak = 0.0f;
            for (float v : pcm) peak = std::max(peak, std::fabs(v));
            const float gain = std::clamp(std::min(0.1f / std::max(rms, 1e-5f), 0.95f / std::max(peak, 1e-5f)), 1.0f, 8.0f);
            if (gain > 1.05f) for (float& v : pcm) v *= gain;
        }
        // хвост тишины 0,3 с: без него whisper иногда «съедает» последнее слово
        pcm.insert(pcm.end(), kSampleRate * 3 / 10, 0.0f);
    }

    // Личный словарь для подсказки whisper: сценарии, кнопки пульта и программы с компьютера —
    // так он пишет «Discord», «Roblox», «Ночной режим» правильно. Собирается раз в две минуты
    std::string Vocabulary() {
        static std::mutex mutex;
        static std::string cached;
        static ULONGLONG built = 0;
        std::lock_guard lock(mutex);
        if (built && GetTickCount64() - built < 120000) return cached;
        built = GetTickCount64();
        std::vector<std::string> words;
        auto add = [&](std::string word) {
            word = Text::Trim(word);
            if (word.size() < 3 || word.size() > 28) return;
            for (const auto& w : words) if (Text::LowerRu(Text::ToWide(w)) == Text::LowerRu(Text::ToWide(word))) return;
            words.push_back(word);
        };
        for (const auto& s : Scenarios::Load()) add(s.name);
        const auto config = nlohmann::json::parse(Pult::Handle("GET", "/api/config", "").body, nullptr, false);
        if (config.is_object()) for (const char* key : { "home", "apps" })
            if (config.contains(key) && config[key].is_array()) for (const auto& item : config[key]) if (item.is_object()) add(item.value("label", ""));
        // из «Пуска» — короткие названия без «Удалить», «Справка» и прочего
        static const char* kSkip[] = { "uninstall", "удал", "help", "справк", "readme", "documentation", "website", "update", "обновл", "setup", "install" };
        for (const auto& name : Launcher::AppNames()) {
            if (words.size() >= 30) break;
            std::string lower = Text::ToUtf8(Text::LowerRu(Text::ToWide(name)));
            if (std::any_of(std::begin(kSkip), std::end(kSkip), [&](const char* s) { return lower.find(s) != std::string::npos; })) continue;
            if (std::count(name.begin(), name.end(), ' ') > 1) { // длинное название: берём сокращение в начале («NTE Neverness to Everness» → NTE)
                const std::string head = name.substr(0, name.find(' '));
                if (head.size() >= 2 && head.size() <= 5 && std::all_of(head.begin(), head.end(), [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); })) add(head);
                continue;
            }
            add(name);
        }
        std::string out;
        for (const auto& w : words) {
            if (out.size() + w.size() > 320) break; // подсказка whisper ограничена ~220 токенами — не вытесняем примеры команд
            out += (out.empty() ? "" : ", ") + w;
        }
        cached = out.empty() ? "" : "Названия: " + out + ". ";
        return cached;
    }

    void GpuFailed(const char* why) {
        if (!g_gpuFailed.exchange(true)) Log::Write(std::string("распознавание: видеокарта отказала (") + (why ? why : "?") + ") — перехожу на процессор");
        g_reload = true; // модель перезагрузится уже без видеокарты
    }
    std::string Transcribe(whisper_context* ctx, std::vector<float>& pcm, whisper_state* state = nullptr) {
        if (Config::Value("ears", "clean", "1") == "1") CleanAudio(pcm); // [ears] clean=0 — выключить, если вдруг мешает
        // тихий микрофон → нормальная громкость
        float peak = 0.0f;
        double energy = 0.0;
        for (float v : pcm) { peak = std::max(peak, std::fabs(v)); energy += static_cast<double>(v) * v; }
        if (peak > 1e-5f && !pcm.empty()) { // по средней громкости, а не по одному щелчку: тихая речь становится обычной
            const float rms = static_cast<float>(std::sqrt(energy / pcm.size()));
            const float gain = std::min({ 0.1f / std::max(rms, 1e-6f), 0.95f / peak, 200.0f });
            for (float& v : pcm) v *= gain;
        }
        if (pcm.size() < kSampleRate) pcm.resize(kSampleRate, 0.0f); // whisper не любит совсем короткие куски

        // whisper на тишине в конце иногда зацикливается: «…это сколько? Аня, …это сколько? …» — оставляем каждое предложение один раз
        auto DropRepeats = [](const std::string& text) {
            std::string out, sentence;
            std::vector<std::wstring> seen;
            auto flush = [&] {
                const std::string trimmed = Text::Trim(sentence);
                sentence.clear();
                if (trimmed.empty()) return;
                const std::wstring key = Text::LowerRu(Text::ToWide(trimmed));
                if (std::find(seen.begin(), seen.end(), key) != seen.end()) return;
                seen.push_back(key);
                out += (out.empty() ? "" : " ") + trimmed;
            };
            for (char ch : text) {
                sentence.push_back(ch);
                if (ch == '.' || ch == '?' || ch == '!') flush();
            }
            flush();
            return out;
        };
        whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY); // на проверке точнее перебора и в полтора раза быстрее
        if (state) p.abort_callback = [](void*) { return !g_liveWanted.load(); }; // фраза кончилась — бросаем черновик сразу
        // [ears] autolang=1: язык фразы whisper выбирает сам, но только из русского и английского
        // (наш патч в whisper.cpp — шаг декодера на уже посчитанном энкодере, ~десятки мс); язык интерфейса — в приоритете
        p.language = !Lang::AutoSpeech() ? Lang::Code() : Lang::IsEnglish() ? "en|ru" : "ru|en";
        p.n_threads = state ? std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 2, 8) // черновик — вполсилы
                            : std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 2, 2, 12); // итог — быстрее, чтобы хватило на запас ниже
        p.print_progress = p.print_special = p.print_realtime = p.print_timestamps = false;
        p.no_timestamps = true;
        p.single_segment = true;
        p.no_context = true;
        p.suppress_blank = true;
        p.suppress_nst = true;
        p.temperature_inc = state ? 0.0f : 0.2f; // итоговый текст: если вышло неуверенно — пробует ещё раз
        // Подсказка словарю whisper: как пишется имя, типичные команды и имена друзей из [contacts] —
        // меньше «Они откроетим» и «прыща вы» вместо «прыщавый»
        std::string prompt = (Config::Value("ears", "vocab", "1") == "1" ? Vocabulary() : std::string()) + "Открой Steam. Открой браузер, перейди на вкладку YouTube и напиши в поиске. Какая сейчас погода? Почисти память. Что произошло в этом городе в 1941 году? Разговорная русская речь: вопросы об истории, географии, науке, играх и программах.";
        std::string names;
        for (const auto& [spoken, handle] : Config::Contacts()) names += (names.empty() ? "" : ", ") + Text::Capitalize(spoken);
        if (!names.empty()) prompt += " Зайди в чат с " + names + ".";
        prompt += " Помощницу зовут Аня."; // имя — один раз и не в начале фразы: так оно лучше слышится, но не дописывается само
        prompt = Text::Brand(prompt, Config::Get().assistant); // своё имя — whisper лучше его расслышит
        p.initial_prompt = prompt.c_str();
        // Главный ускоритель: энкодер считает только реальную длину звука, а не все 30 секунд
        const float seconds = static_cast<float>(pcm.size()) / kSampleRate;
        // Итог: окно не короче [ears] window секунд (по умолч. 9, как раньше; 15 — точнее, +40 % времени). Замер на 100 командах Golos:
        // 9 с — WER 37,5 %, 15 с — 32,9 % (+40 % времени), 30 с — 32,9 % (втрое дольше). Короче 9 с whisper путает слова.
        const int minWindow = std::clamp(std::atoi(Config::Value("ears", "window", "9").c_str()), 9, 30) * 50;
        p.audio_ctx = state ? std::clamp(static_cast<int>(seconds * 50.0f) + 64, 256, 1500)
                            : std::clamp(static_cast<int>(seconds * 50.0f) + 160, minWindow, 1500);

        if (state) { // черновик на лету: быстро и только текст
            int rc = -1;
            try { rc = whisper_full_with_state(ctx, state, p, pcm.data(), static_cast<int>(pcm.size())); }
            catch (const std::exception& e) { GpuFailed(e.what()); return {}; }
            if (rc != 0) return {};
            std::string draft;
            double sure = 0.0;
            int count = 0;
            for (int i = 0; i < whisper_full_n_segments_from_state(state); ++i) {
                draft += whisper_full_get_segment_text_from_state(state, i);
                for (int t = 0; t < whisper_full_n_tokens_from_state(state, i); ++t) {
                    const auto data = whisper_full_get_token_data_from_state(state, i, t);
                    if (data.id < whisper_token_eot(ctx)) { sure += data.p; ++count; }
                }
            }
            g_draftConfidence = count ? static_cast<float>(sure / count) : 0.0f;
            if (whisper_full_n_segments_from_state(state) > 0)
                g_nameConfidence = NameSure(whisper_full_n_tokens_from_state(state, 0), [&](int t) { return std::string(whisper_full_get_token_text_from_state(ctx, state, 0, t)); },
                                            [&](int t) { return whisper_full_get_token_data_from_state(state, 0, t).p; });
            return DropRepeats(Text::Trim(draft));
        }
        try { g_decodeFailed = whisper_full(ctx, p, pcm.data(), static_cast<int>(pcm.size())) != 0; }
        catch (const std::exception& e) { GpuFailed(e.what()); g_decodeFailed = true; return {}; }
        if (g_decodeFailed) return {};
        std::string text;
        double sureSum = 0.0;
        int sureCount = 0;
        for (int i = 0; i < whisper_full_n_segments(ctx); ++i) {
            text += whisper_full_get_segment_text(ctx, i);
            for (int t = 0; t < whisper_full_n_tokens(ctx, i); ++t)
                if (whisper_full_get_token_id(ctx, i, t) < whisper_token_eot(ctx)) { sureSum += whisper_full_get_token_p(ctx, i, t); ++sureCount; }
        }
        g_confidence = sureCount ? static_cast<float>(sureSum / sureCount) : 0.0f;
        if (whisper_full_n_segments(ctx) > 0)
            g_nameConfidence = NameSure(whisper_full_n_tokens(ctx, 0), [&](int t) { return std::string(whisper_full_get_token_text(ctx, 0, t)); },
                                        [&](int t) { return whisper_full_get_token_p(ctx, 0, t); });
        return DropRepeats(Text::Trim(text));
    }

    // Детектор речи с адаптивным уровнем шума
    class VoiceDetector {
    public:
        enum class Event { None, Started, Finished };

        Event Feed(const float* frame, float rms, int silenceMs) {
            if (!inSpeech_) {
                // шум отслеживаем быстро вниз и медленно вверх
                noise_ = rms < noise_ ? noise_ * 0.9f + rms * 0.1f : noise_ * 0.997f + rms * 0.003f;
                preroll_.insert(preroll_.end(), frame, frame + kFrame);
                if (preroll_.size() > kPreRoll) preroll_.erase(preroll_.begin(), preroll_.end() - kPreRoll);

                float peak = 0.0f;
                for (int i = 0; i < kFrame; ++i) peak = std::max(peak, std::fabs(frame[i]));
                // щелчок клавиши или мыши — короткий удар: пик в разы выше среднего (у голоса — в 3–4 раза). Такие кадры не считаем речью
                const bool click = peak > rms * 6.5f;
                loudFrames_ = rms > std::max(noise_ * 1.8f, 0.00025f) && !click ? loudFrames_ + 1 : 0; // ловит и тихую речь издалека
                if (loudFrames_ < 4) return Event::None; // 80 мс голоса подряд
                inSpeech_ = true;
                segment_ = std::move(preroll_);
                preroll_.clear();
                lastVoice_ = start_ = NowMs();
                return Event::Started;
            }

            segment_.insert(segment_.end(), frame, frame + kFrame);
            if (rms > std::max(noise_ * 1.5f, 0.00025f)) lastVoice_ = NowMs();
            if (NowMs() - lastVoice_ <= static_cast<Clock>(silenceMs) && segment_.size() < kMaxUtterance) return Event::None;

            inSpeech_ = false;
            loudFrames_ = 0;
            // хвост тишины почти целиком отрезаем — меньше работы для whisper
            const size_t silentSamples = std::min<size_t>((NowMs() - lastVoice_) * kSampleRate / 1000, segment_.size());
            segment_.resize(segment_.size() - silentSamples + std::min<size_t>(silentSamples, kSampleRate / 5));
            return Event::Finished;
        }

        void Reset() {
            inSpeech_ = false;
            loudFrames_ = 0;
            preroll_.clear();
            segment_.clear();
        }

        bool InSpeech() const { return inSpeech_; }
        Clock VoicedMs() const { return lastVoice_ - start_; }
        float Noise() const { return noise_; }
        std::vector<float>& Segment() { return segment_; }

    private:
        float noise_ = 0.002f;
        int loudFrames_ = 0;
        bool inSpeech_ = false;
        Clock lastVoice_ = 0, start_ = 0;
        std::vector<float> preroll_, segment_;
    };

    // Распознать фразу: GigaAM-v3 через сервер голоса (точнее), иначе — whisper (грузится только если нужен)
    std::string Recognize(whisper_context*& ctx, const std::wstring& modelPath, std::vector<float>& pcm, bool* viaWhisper = nullptr) {
        if (viaWhisper) *viaWhisper = false;
        if (auto text = SileroVoice::Recognize(pcm)) return *text;
        if (viaWhisper) *viaWhisper = true;
        if (!ctx) {
            whisper_context_params params = whisper_context_default_params();
            params.use_gpu = UseGpu();
            ctx = InitWhisper(Text::ToUtf8(modelPath).c_str(), params);
            if (!ctx) return {};
        }
        return Transcribe(ctx, pcm);
    }

    void LiveLoop(whisper_context** ctx, whisper_state** state) {
        Clock last = 0;
        while (g_app.running) {
            Sleep(40);
            if (!g_liveWanted.load() || NowMs() - last < 250) continue; // чаще — «слушаю» загорается сразу после имени
            g_liveBusy = true;
            if (g_liveWanted.load() && *ctx && *state) {
                std::vector<float> audio;
                { std::lock_guard lock(g_liveMutex); audio = g_liveAudio; }
                if (audio.size() > kSampleRate * 3 / 10) {
                    last = NowMs();
                    const size_t covered = audio.size();
                    const std::string draft = Transcribe(*ctx, audio, *state);
                    if (g_liveWanted.load()) {
                        std::lock_guard lock(g_liveMutex);
                        g_draftText = draft;
                        g_draftSamples = covered;
                    }
                    if (g_liveWanted.load() && !draft.empty() && !Text::IsWhisperGarbage(draft)) {
                        std::string command;
                        const bool mine = g_app.pttArmed.load() || NowMs() < g_app.followUpUntil.load() || Text::FindWakeWord(draft, command, Config::Get().assistant);
                        if (mine) { Caption::Set(draft, true); Ai::Prewarm(); EspeechVoice::Prewarm(); g_app.capturing = true; } // чужой разговор на экран не выводим; нейросеть просыпается заранее
                    }
                }
            }
            g_liveBusy = false;
        }
    }

    // Простой → whisper выгружается (сотни МБ памяти и видеопамяти). Голос (VAD — лёгкий детектор речи) слышен и без него:
    // на первый же звук модель поднимается в фоне, пока человек договаривает, и звук не теряется — он копится в VAD
    std::atomic<whisper_context*> g_warmCtx{ nullptr };
    std::atomic<bool> g_warming{ false };
    void WarmWhisper(const std::wstring& path) {
        if (path.empty() || g_warming.exchange(true)) return;
        std::thread([path] {
            whisper_context_params params = whisper_context_default_params();
            params.use_gpu = UseGpu();
            if (whisper_context* fresh = InitWhisper(Text::ToUtf8(path).c_str(), params)) {
                if (whisper_context* old = g_warmCtx.exchange(fresh)) whisper_free(old);
            }
            g_warming = false;
        }).detach();
    }

    void StopLive() {
        g_liveWanted = false;
        while (g_liveBusy.load()) Sleep(2);
    }

    std::string FileName(const std::wstring& path) { return Text::ToUtf8(Os::FromFsPath(Os::FsPath(path).filename())); }
    std::wstring ChosenModel() { return FindModelFile(Text::ToWide(Config::Value("ears", "model", "ggml-small.bin")).c_str()); }

    // Самопроверка модели после загрузки, заодно прогрев: первая фраза распознаётся так же быстро, как остальные.
    // hard — модель негодна совсем (запоминаем); иначе просто медленная, ею пользуемся, если другой нет
    struct Verdict { std::string problem; bool hard = false; };
    constexpr Clock kSlowModelMs = 20000; // секунда тишины дольше этого — фразы будут ждать ответа вечность
    Verdict SelfTest(whisper_context* ctx) {
        if (!whisper_is_multilingual(ctx) && (Lang::AutoSpeech() || std::string(Lang::Code()) != "en"))
            return { "понимает только английский", true };
        std::vector<float> silence(kSampleRate, 0.0f);
        const Clock start = NowMs();
        Transcribe(ctx, silence);
        if (g_decodeFailed.load()) return { "whisper не смог распознать звук", true };
        if (const Clock took = NowMs() - start; took > kSlowModelMs)
            return { "слишком медленная для этого компьютера (" + std::to_string(took / 1000) + " с на секунду звука)", false };
        return {};
    }

    // Первая модель, которая загрузится и пройдёт проверку: выбранная, потом остальные по очереди.
    // announce — сказать человеку, если работает не выбранная
    whisper_context* LoadWorkingModel(std::wstring& path, bool announce) {
        auto load = [](const std::wstring& file) {
            whisper_context_params params = whisper_context_default_params();
            params.use_gpu = UseGpu();
            return InitWhisper(Text::ToUtf8(file).c_str(), params);
        };
        std::wstring slow; // медленная, но рабочая — на случай, если быстрее ничего нет
        whisper_context* ctx = nullptr;
        for (int attempt = 0; attempt < 12 && !ctx; ++attempt) {
            const std::wstring candidate = FindModelFile();
            if (candidate.empty()) break;
            whisper_context* loaded = load(candidate);
            const Verdict verdict = loaded ? SelfTest(loaded) : Verdict{ "файл не загрузился: повреждён или не той версии", true };
            if (verdict.problem.empty()) { ctx = loaded; path = candidate; break; }
            if (loaded) whisper_free(loaded);
            if (verdict.hard) SpeechHealth::MarkBroken(candidate, verdict.problem);
            else {
                Log::Write("распознавание: " + FileName(candidate) + " — " + verdict.problem);
                if (slow.empty()) slow = candidate;
            }
            SkipForSession(candidate, true);
        }
        if (!ctx && !slow.empty()) { // лучше медленно, чем никак
            SkipForSession(slow, false);
            if ((ctx = load(slow))) {
                path = slow;
                std::vector<float> silence(kSampleRate, 0.0f);
                Transcribe(ctx, silence);
            }
        }
        if (!ctx) return nullptr;
        Log::Write("распознавание: модель " + FileName(path));
        if (announce) {
            const std::wstring chosen = ChosenModel();
            if (!chosen.empty() && chosen != path) SpeechHealth::Report(SpeechHealth::Issue::ModelReplaced, FileName(path));
        }
        return ctx;
    }

    // Микрофон: сначала выбранный в системе, потом любой другой, который откроется
    bool OpenMic(ma_context& context, ma_device& device) {
        ma_device_config config = ma_device_config_init(ma_device_type_capture);
        config.capture.format = ma_format_f32;
        config.capture.channels = 1;
        config.sampleRate = kSampleRate;
        config.periodSizeInFrames = kFrame;
        config.dataCallback = OnMicData;
        std::vector<std::pair<ma_device_id, std::string>> others;
        ma_device_info* captures = nullptr;
        ma_uint32 count = 0;
        if (ma_context_get_devices(&context, nullptr, nullptr, &captures, &count) == MA_SUCCESS && captures)
            for (ma_uint32 i = 0; i < count; ++i) others.emplace_back(captures[i].id, captures[i].name);
        for (size_t i = 0; i <= others.size(); ++i) {
            config.capture.pDeviceID = i == 0 ? nullptr : &others[i - 1].first;
            if (ma_device_init(&context, &config, &device) != MA_SUCCESS) continue;
            if (ma_device_start(&device) == MA_SUCCESS) {
                if (i > 0) Log::Write("микрофон: системный не открылся, слушаю «" + others[i - 1].second + "»");
                return true;
            }
            ma_device_uninit(&device);
        }
        return false;
    }

    // Ни одной рабочей модели: скачиваем рекомендуемую сама — с официальной страницы whisper.cpp, с проверкой SHA-256
    // (ModelStore). Нет связи — ждём с растущей паузой и докачиваем с того же места. Возвращается, когда модель
    // скачана или выбрана в настройках (ReloadModel), либо если чинить нечем
    void FetchSpeechModel() {
        static int s_downloads = 0; // скачали, а она всё равно не прошла проверку — второй раз не мучаем
        int index = -1;
        for (int i = ModelStore::SpeechFirst(); i < ModelStore::SpeechFirst() + ModelStore::SpeechCount(); ++i)
            if (ModelStore::Get(i).files[0].url && std::string(ModelStore::Get(i).files[0].name) == "ggml-small.bin") index = i;
        if (index < 0 || s_downloads >= 2) {
            SpeechHealth::Report(SpeechHealth::Issue::CantFixRecognition);
            while (g_app.running && !g_reload.exchange(false)) Sleep(200);
            return;
        }
        ++s_downloads;
        { // испорченный файл на месте — в сторону, иначе загрузчик решит, что он уже скачан
            std::error_code ignored;
            const std::filesystem::path existing = std::filesystem::u8path(ModelStore::Path(index));
            if (std::filesystem::exists(existing, ignored) && SpeechHealth::IsBroken(existing)) {
                std::filesystem::path aside = existing;
                aside += ".broken";
                std::filesystem::rename(existing, aside, ignored);
            }
        }
        SpeechHealth::Report(SpeechHealth::Issue::NoModel);
        Log::Write("распознавание: нет рабочей модели — скачиваю ggml-small.bin");
        bool started = false;
        int failures = 0, shownPercent = -1;
        Clock retryAt = 0;
        while (g_app.running && !g_reload.exchange(false)) {
            Sleep(200);
            const ModelStore::Progress now = ModelStore::Now();
            if (now.running) {
                if (now.index != index) continue; // в настройках качают другую — подождём
                started = true;
                const int percent = now.total ? static_cast<int>(now.done * 100 / now.total) : 0;
                if (percent != shownPercent) {
                    shownPercent = percent;
                    Caption::Set(std::string(Lang::Tr("скачиваю распознавание речи —")) + " " + std::to_string(percent) + "%");
                }
                continue;
            }
            if (started) { // попытка закончилась
                started = false;
                if (now.ok) continue; // ModelStore сам позовёт ReloadModel
                ++failures;
                retryAt = NowMs() + std::min<Clock>(Clock(10000) << std::min(failures, 5), 300000); // 20 с, 40 с … 5 мин
                SpeechHealth::Report(now.noSpace ? SpeechHealth::Issue::NoDiskSpace : SpeechHealth::Issue::WaitingForInternet);
                Log::Write("распознавание: скачать не вышло (" + now.status + "), попробую снова");
            }
            if (NowMs() >= retryAt) { ModelStore::Download(index, true); started = true; }
        }
        SpeechHealth::Resolved(SpeechHealth::Issue::WaitingForInternet);
        SpeechHealth::Resolved(SpeechHealth::Issue::NoDiskSpace);
    }

    void Run() {
        std::wstring modelPath;
        whisper_context* ctx = nullptr;
        // Ни одной рабочей модели — скачиваем сама (или ждём, пока выберут в настройках)
        while (g_app.running && !(ctx = LoadWorkingModel(modelPath, true))) {
            FetchSpeechModel();
            { std::lock_guard lock(g_skipMutex); g_sessionSkip.clear(); }
            if (const std::wstring chosen = ChosenModel(); !chosen.empty()) SpeechHealth::Forget(chosen);
        }
        if (!ctx) return;
        SpeechHealth::Resolved(SpeechHealth::Issue::NoModel);

        whisper_state* liveState = whisper_init_state(ctx);
        std::thread live(LiveLoop, &ctx, &liveState);

        // Микрофона может не быть сейчас и появиться потом: ищем его, пока работаем, и замечаем, если пропал
        ma_context audio;
        bool audioContext = ma_context_init(nullptr, 0, nullptr, &audio) == MA_SUCCESS;
        ma_device device;
        bool micOpen = audioContext && OpenMic(audio, device);
        Clock micRetryAt = 0, micCheckedAt = 0, micOpenedAt = 0;
        int micStalls = 0; // открытий подряд, после которых звук так и не пошёл
        auto micStarted = [&] {
            g_micDataAt = micOpenedAt = NowMs();
            g_micHeard = false;
            g_app.audioReady = true;
        };
        if (micOpen) micStarted(); // подсказку «нажми на сферу…» в островке больше не показываем: она наезжала на меню окна, а на главной она и так есть
        else {
            SpeechHealth::Report(SpeechHealth::Issue::NoMicrophone);
            micRetryAt = NowMs() + kMicRetryMs;
        }

        VoiceDetector vad;
        std::vector<float> pending;
        Clock liveShared = 0;
        int strikes = 0; // обращённые к ней фразы подряд, которые whisper не разобрал
        Clock lastVoice = NowMs(); // последняя речь — для выгрузки whisper по простою
        auto takeWarm = [&](bool wait) { // подхватить модель, поднятую в фоне
            if (wait) for (int i = 0; i < 600 && g_warming.load() && g_app.running; ++i) Sleep(20);
            if (whisper_context* w = g_warmCtx.exchange(nullptr)) {
                if (ctx) { whisper_free(w); return; }
                ctx = w;
                liveState = whisper_init_state(ctx);
                Log::Write("распознавание: модель снова в памяти");
            }
        };

        while (g_app.running) {
            Sleep(15);
            if (const Clock now = NowMs(); now - micCheckedAt >= 500) {
                micCheckedAt = now;
                const bool flowing = micOpen && g_micDataAt.load() > micOpenedAt; // после открытия звук уже приходил
                if (micOpen && now - g_micDataAt.load() > kMicStalledMs) { // звук перестал приходить: выдернули, отключили, компьютер спал
                    ma_device_uninit(&device);
                    micStalls = flowing ? 1 : micStalls + 1;
                    micOpen = micStalls < 3 && OpenMic(audio, device); // открывается, но молчит раз за разом — устройство неисправно
                    if (micOpen) { micStarted(); Log::Write("микрофон: переподключаюсь"); }
                    else {
                        g_app.audioReady = false;
                        g_app.capturing = false;
                        g_liveWanted = false;
                        vad.Reset();
                        SpeechHealth::Report(micStalls >= 3 ? SpeechHealth::Issue::NoMicrophone : SpeechHealth::Issue::MicrophoneLost);
                        micRetryAt = now + kMicRetryMs * std::max(std::min(micStalls, 10), 1);
                    }
                } else if (!micOpen && now >= micRetryAt) {
                    if (!audioContext) audioContext = ma_context_init(nullptr, 0, nullptr, &audio) == MA_SUCCESS;
                    micOpen = audioContext && OpenMic(audio, device);
                    if (micOpen) { micStarted(); Log::Write("микрофон: пробую открыть снова"); }
                    else micRetryAt = now + kMicRetryMs * std::max(std::min(micStalls, 10), 1);
                } else if (flowing && micStalls >= 0) {
                    if (micStalls > 0) Log::Write("микрофон: работает");
                    micStalls = -1; // -1 — уже сообщили, что всё хорошо
                    SpeechHealth::Resolved(SpeechHealth::Issue::NoMicrophone);
                    SpeechHealth::Resolved(SpeechHealth::Issue::MicrophoneLost);
                }
                if (micOpen && g_micHeard.load()) SpeechHealth::Resolved(SpeechHealth::Issue::MicrophoneSilent);
                else if (micOpen && g_app.micEnabled && now - micOpenedAt > kMicSilentMs) SpeechHealth::Report(SpeechHealth::Issue::MicrophoneSilent);
                if (!micOpen && g_app.pttArmed) { // нажали «говорить», а слушать нечем
                    g_app.pttArmed = false;
                    Caption::Set(Lang::Tr("нет микрофона — можно писать"));
                }
            }
            {
                std::lock_guard lock(g_inputMutex);
                pending.insert(pending.end(), g_input.begin(), g_input.end());
                g_input.clear();
            }

            if (ctx && SileroVoice::AsrReady()) { // распознаёт GigaAM — whisper больше не нужен, освобождаем ~500 МБ
                StopLive();
                g_liveBusy = true;
                if (liveState) { whisper_free_state(liveState); liveState = nullptr; }
                whisper_free(ctx);
                ctx = nullptr;
                g_liveBusy = false;
                Log::Write("распознавание: whisper выгружен, слушает GigaAM-v3");
            }
            if (g_reload.exchange(false)) { // выбрали другую модель распознавания или текущая не справляется
                const bool unreliable = g_unreliable.exchange(false);
                StopLive();
                vad.Reset();
                strikes = 0;
                g_liveBusy = true;
                if (!unreliable) { // выбор человека: всем моделям снова шанс, выбранной — даже если раньше не прошла проверку
                    { std::lock_guard lock(g_skipMutex); g_sessionSkip.clear(); }
                    if (const std::wstring chosen = ChosenModel(); !chosen.empty()) SpeechHealth::Forget(chosen);
                }
                const std::wstring previous = modelPath;
                std::wstring next;
                if (whisper_context* fresh = LoadWorkingModel(next, !unreliable)) {
                    if (liveState) whisper_free_state(liveState);
                    if (ctx) whisper_free(ctx);
                    ctx = fresh;
                    liveState = whisper_init_state(ctx);
                    modelPath = next;
                    if (unreliable) SpeechHealth::Report(SpeechHealth::Issue::ModelUnreliable, FileName(modelPath));
                } else if (unreliable) { // запасной нет — остаёмся на той, что есть
                    SkipForSession(previous, false);
                    SpeechHealth::Forget(previous); // единственная — не помечаем сломанной, иначе в следующий раз не будет никакой
                    SpeechHealth::Report(SpeechHealth::Issue::NoBetterModel);
                }
                g_liveBusy = false;
            }
            takeWarm(false);
            if (ctx && !vad.InSpeech() && !g_warming && IdleUnload::Expired(NowMs() - lastVoice)) {
                StopLive();
                g_liveBusy = true;
                if (liveState) { whisper_free_state(liveState); liveState = nullptr; }
                whisper_free(ctx);
                ctx = nullptr;
                g_liveBusy = false;
                Log::Write("распознавание: whisper выгружен после простоя — поднимется на первый звук речи");
            }
            const Settings cfg = Config::Get();
            // пока Аня говорит — слушаем только «стоп» (свою речь из колонок она отбрасывает); пока думает — не слушаем вовсе
            const bool bargeIn = g_app.micEnabled && g_app.speaking && !g_app.thinking;
            const bool deaf = g_app.setupOpen || !g_app.micEnabled || g_app.thinking || (g_app.speaking && !bargeIn) || (!bargeIn && !cfg.wakeWord && !g_app.pttArmed);
            if (g_app.pttArmed && !vad.InSpeech() && NowMs() - g_app.pttArmedAt > kArmTimeoutMs) {
                g_app.pttArmed = false;
                Caption::Set("ничего не услышала… нажми ещё раз");
            }

            size_t offset = 0;
            for (; offset + kFrame <= pending.size(); offset += kFrame) {
                const float* frame = pending.data() + offset;
                double sum = 0.0;
                for (int i = 0; i < kFrame; ++i) sum += static_cast<double>(frame[i]) * frame[i];
                const float rms = static_cast<float>(std::sqrt(sum / kFrame));

                if (deaf) {
                    g_app.micLevel = g_app.micLevel * 0.85f;
                    g_app.PushLevel(0.0f);
                    if (vad.InSpeech()) { g_app.capturing = false; g_liveWanted = false; }
                    vad.Reset();
                    continue;
                }

                // громкость относительно шума, в логарифме — для анимации
                const float level = std::clamp(std::log10(std::max(rms, 1e-6f) / std::max(vad.Noise(), 1e-5f)) / 1.4f, 0.0f, 1.0f);
                g_app.micLevel = g_app.micLevel * 0.6f + level * 0.4f;
                g_app.PushLevel(level);

                const auto event = vad.Feed(frame, rms, bargeIn ? 450 : cfg.silenceMs);
                if (vad.InSpeech()) {
                    lastVoice = NowMs();
                    if (!ctx && !SileroVoice::AsrReady()) WarmWhisper(modelPath);
                }
                if (event == VoiceDetector::Event::Finished && !ctx && !SileroVoice::AsrReady()) takeWarm(true); // фраза закончилась раньше, чем модель поднялась — дождаться
                if (bargeIn) { // во время её речи: короткая фраза со стоп-словом — замолчать
                    if (event == VoiceDetector::Event::Finished) {
                        if (vad.VoicedMs() >= kMinBurstMs && vad.VoicedMs() <= 3000 && IsStopWhileSpeaking(Recognize(ctx, modelPath, vad.Segment()))) {
                            Log::Write("услышала «стоп», пока говорила — замолкаю");
                            Brain::Interrupt();
                        }
                        vad.Reset();
                        offset = pending.size();
                        break;
                    }
                    continue;
                }
                if (vad.InSpeech() && !bargeIn && ctx && NowMs() - liveShared > 250) { // свежий звук — черновику
                    liveShared = NowMs();
                    std::lock_guard lock(g_liveMutex);
                    g_liveAudio = vad.Segment();
                    g_liveWanted = true;
                }
                if (event == VoiceDetector::Event::Started) { std::lock_guard lock(g_liveMutex); g_draftText.clear(); g_draftSamples = 0; }
                if (event == VoiceDetector::Event::Started) {
                    // «слушаю» загорается, только когда к ней обратились (кнопка, продолжение разговора или имя в черновике), а не на любой звук
                    g_app.capturing = g_app.pttArmed.load() || NowMs() < g_app.followUpUntil.load();
                    if (g_app.pttArmed) Caption::Set("слушаю…", true);
                } else if (event == VoiceDetector::Event::Finished) {
                    StopLive(); // черновик больше не нужен, ядра отдаём итоговому распознаванию
                    g_app.capturing = false;
                    if (vad.VoicedMs() >= kMinBurstMs) {
                        const bool addressed = g_app.pttArmed.load() || NowMs() < g_app.followUpUntil.load(); // точно говорили с ней
                        // параметры звука считаем до распознавания: Transcribe меняет громкость сигнала
                        const BodySounds::Burst burst = BodySounds::Analyze(vad.Segment(), vad.Noise());
                        const bool shortSound = vad.VoicedMs() < kMinSpeechMs;
                        if (!shortSound) { // насколько громко человек говорит по сравнению с обычным для него уровнем
                            static float s_usual = 0.0f;
                            double energy = 0.0;
                            int crossings = 0;
                            const auto& sound = vad.Segment();
                            for (size_t s = 0; s < sound.size(); ++s) {
                                energy += static_cast<double>(sound[s]) * sound[s];
                                if (s && (sound[s] > 0) != (sound[s - 1] > 0)) ++crossings;
                            }
                            const float level = static_cast<float>(std::sqrt(energy / std::max<size_t>(sound.size(), 1)));
                            const float zcr = static_cast<float>(crossings) / std::max<size_t>(sound.size(), 1);
                            if (s_usual <= 0.0f) s_usual = level;
                            const float ratio = level / std::max(s_usual, 1e-6f);
                            // издалека голос очень слабый, но звонкий; шёпот — шипящий и не такой слабый
                            const int mode = ratio < 0.14f && zcr < 0.2f ? 2 : ratio < 0.55f ? 1 : 0;
                            Voice::SetReplyLoudness(mode);
                            if (ratio > 0.4f) s_usual = s_usual * 0.85f + level * 0.15f;
                            Log::Write("громкость голоса: " + std::to_string(ratio) + ", режим ответа " + std::to_string(mode));
                        }

                        g_app.utteranceEndAt = NowMs();
                        g_app.transcribing = true;
                        std::string text;
                        bool viaWhisper = true; // черновик — тоже whisper
                        {
                            std::lock_guard lock(g_liveMutex);
                            if (!g_draftText.empty() && g_draftSamples + kSampleRate * 3 / 10 >= vad.Segment().size()) { // черновик уже знает всю фразу
                                text = g_draftText;
                                g_confidence = g_draftConfidence.load();
                            }
                        }
                        if (text.empty()) text = Recognize(ctx, modelPath, vad.Segment(), &viaWhisper);
                        g_app.transcribing = false;

                        const BodySounds::Kind body = BodySounds::Classify(text, burst);
                        const bool garbage = text.empty() || Text::IsWhisperGarbage(text);
                        if (shortSound || garbage || body != BodySounds::Kind::None)
                            Log::Write("услышала: «" + text + "» — " + BodySounds::Describe(burst) +
                                       (body == BodySounds::Kind::Cough ? "  → кашель" : body == BodySounds::Kind::Sneeze ? "  → чих" : "  → шум, пропускаю"));
                        else
                            Log::Write("услышала: «" + text + "»");

                        // Самопроверка на живой речи: к ней обращались, звука было достаточно, а whisper раз за разом выдаёт пустоту или мусор —
                        // модель не справляется, переходим на следующую. Тихо, шум, кашель — не в счёт
                        if (viaWhisper && addressed && !shortSound && body == BodySounds::Kind::None && vad.VoicedMs() >= kStrikeMinMs) {
                            strikes = garbage || g_confidence.load() < kStrikeConfidence ? strikes + 1 : 0;
                            if (strikes >= kStrikes) {
                                strikes = 0;
                                SpeechHealth::MarkBroken(modelPath, std::to_string(kStrikes) + " фразы подряд не разобраны");
                                SkipForSession(modelPath, true);
                                g_unreliable = true;
                                g_reload = true;
                            }
                        }

                        if (body != BodySounds::Kind::None) Brain::OnBodySound(body);
                        else if (!garbage) Brain::OnHeard(text); // короткое «Аня» — тоже речь
                        else if (g_app.pttArmed && !shortSound) Caption::Set("не разобрала… попробуй ещё раз", true);

                        std::lock_guard lock(g_inputMutex);
                        g_input.clear(); // всё, что пришло во время распознавания, — устарело
                    }
                    vad.Reset();
                    offset = pending.size();
                    break;
                }
            }
            pending.erase(pending.begin(), pending.begin() + std::min(offset, pending.size()));
        }

        g_app.audioReady = false;
        if (micOpen) ma_device_uninit(&device);
        if (audioContext) ma_context_uninit(&audio);
        StopLive();
        live.join();
        if (liveState) whisper_free_state(liveState);
        if (ctx) whisper_free(ctx);
    }
}

namespace { std::atomic<bool> g_runDone{ false }; } // поток «ушей» закончился — выход может его дождаться
void Ears::Start() { g_runDone = false; g_thread = std::thread([] { Run(); g_runDone = true; }); }

void Ears::ReloadModel() { g_reload = true; }
bool Ears::ModelPresent(const std::string& fileName) { return !FindModelFile(Text::ToWide(fileName).c_str()).empty(); }

float Ears::LastConfidence() { return g_confidence.load(); }
float Ears::NameConfidence() { return g_nameConfidence.load(); }

void Ears::Bench(const std::string& rawFile) {
    std::thread([rawFile] {
        std::ifstream in(rawFile, std::ios::binary | std::ios::ate);
        std::vector<float> sound(static_cast<size_t>(in.tellg()) / sizeof(float));
        in.seekg(0);
        in.read(reinterpret_cast<char*>(sound.data()), sound.size() * sizeof(float));
        for (const wchar_t* name : { L"ggml-small.bin", L"ggml-medium-q5_0.bin", L"ggml-large-v3-turbo-q5_0.bin" }) {
            const std::wstring path = FindModelFile(name);
            if (path.empty()) continue;
            whisper_context_params params = whisper_context_default_params();
            params.use_gpu = UseGpu();
            whisper_context* ctx = InitWhisper(Text::ToUtf8(path).c_str(), params);
            if (!ctx) continue;
            std::vector<float> pcm = sound;
            const Clock start = NowMs();
            const std::string text = Transcribe(ctx, pcm);
            const Clock finalMs = NowMs() - start;
            const int langId = whisper_full_lang_id(ctx);
            if (whisper_state* state = whisper_init_state(ctx)) { // черновик на лету
                g_liveWanted = true;
                std::vector<float> draftAudio = sound;
                const Clock draftStart = NowMs();
                const std::string draft = Transcribe(ctx, draftAudio, state);
                g_liveWanted = false;
                Log::Write("бенч черновик: " + std::to_string(NowMs() - draftStart) + " мс «" + draft + "»");
                whisper_free_state(state);
            }
            Log::Write("бенч " + Text::ToUtf8(name) + ": итог " + std::to_string(finalMs) + " мс, язык " + (langId >= 0 ? whisper_lang_str(langId) : "?") + ", всего с черновиком " + std::to_string(NowMs() - start) + " мс, уверенность " + std::to_string(g_confidence.load()) + " «" + text + "»");
            whisper_free(ctx);
        }
        Log::Write("бенч: готово");
    }).detach();
}

void Ears::Shutdown() { // ждём не дольше 1,5 с: поток может стоять в запросе к серверу распознавания — выход его не ждёт
    if (!g_thread.joinable()) return;
    for (int i = 0; i < 75 && !g_runDone.load(); ++i) Sleep(20);
    if (g_runDone.load()) g_thread.join();
    else { Log::Write("выход: распознавание не успело остановиться — не ждём"); g_thread.detach(); }
}
