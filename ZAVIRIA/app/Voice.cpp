#include "Voice.h"
#include "Log.h"

#include "Platform.h"
#include "AudioOut.h"
#include "Lang.h"
#ifdef _WIN32
#include "NeuralVoice.h"
#endif
#include "EspeechVoice.h"
#include "SileroVoice.h"
#include "ChatterboxVoice.h"
#include "Settings.h"
#include "State.h"
#include "TextUtils.h"

#ifdef _WIN32
#include <sapi.h>
#include <sphelper.h>
#endif

#include <algorithm>
#include <cctype>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#pragma comment(lib, "ole32.lib")
#endif

namespace {
    std::thread g_thread;
    std::mutex g_mutex;
    std::condition_variable g_cv;
    std::deque<std::string> g_queue;
    std::atomic<bool> g_stop{ false };
    std::atomic<bool> g_voiceDirty{ true };
    std::atomic<bool> g_failed{ false };

    std::mutex g_voicesMutex;
    std::vector<Voice::Info> g_voices;

    template <class T>
    struct ComPtr {
        T* p = nullptr;
        ~ComPtr() { if (p) p->Release(); }
        T** operator&() { return &p; }
        T* operator->() const { return p; }
        explicit operator bool() const { return p != nullptr; }
    };

    bool QueueEmpty() {
        std::lock_guard lock(g_mutex);
        return g_queue.empty();
    }

    // Засечь время от конца фразы пользователя до первого звука ответа
    void MarkFirstSound() {
        if (const Clock endedAt = g_app.utteranceEndAt.exchange(0))
            g_app.lastLatencyMs = static_cast<int>(NowMs() - endedAt);
    }

    std::atomic<int> g_replyMode{ 0 };

    // Живая речь: громкость подстраивается под собеседника и немного гуляет от фразы к фразе
    void ShapeLoudness(std::vector<float>& wav, const std::string& text) {
        static unsigned s_phrase = 0;
        ++s_phrase;
        const int mode = g_replyMode.load();
        float gain = mode == 1 ? 0.38f : mode == 2 ? 1.6f : 1.0f;
        gain *= 0.92f + 0.14f * std::fabs(std::sin(s_phrase * 1.7f));   // то чуть тише, то чуть громче
        if (text.find('!') != std::string::npos) gain *= 1.12f;         // восклицание — ярче
        for (float& v : wav) v = gain > 1.0f ? std::tanh(v * gain) : v * gain; // громче — без хрипа на пиках
    }

    // ================================================================ нейроголос
    // Числа для английского куска: «GTA 6» → «GTA six» (русские «шесть» в английской речи звучат чужеродно)
    std::string EnglishNumbers(const std::string& text) {
        static const char* const kSmall[] = { "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve",
                                              "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen" };
        static const char* const kTens[] = { "", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety" };
        const auto words = [&](auto&& self, long n) -> std::string {
            if (n < 20) return kSmall[n];
            if (n < 100) return std::string(kTens[n / 10]) + (n % 10 ? std::string(" ") + kSmall[n % 10] : "");
            if (n < 1000) return std::string(kSmall[n / 100]) + " hundred" + (n % 100 ? " " + self(self, n % 100) : "");
            return self(self, n / 1000) + " thousand" + (n % 1000 ? " " + self(self, n % 1000) : "");
        };
        std::string out;
        for (size_t i = 0; i < text.size();) {
            if (!std::isdigit(static_cast<unsigned char>(text[i]))) { out += text[i++]; continue; }
            size_t end = i;
            while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end]))) ++end;
            const std::string digits = text.substr(i, end - i);
            out += digits.size() <= 6 ? words(words, std::stol(digits)) : digits;
            i = end;
        }
        return out;
    }

    // Русская фраза с английскими вставками («GTA 6 выйдет в ноябре») — кусками: английское голос читает по-английски, а не по буквам.
    // Слова без букв (числа, знаки) идут вместе со следующим словом.
    std::vector<std::string> SplitByLanguage(const std::string& text) {
        std::vector<std::string> parts;
        std::string current, pending;
        int language = -1; // 0 — русский, 1 — английский
        for (size_t i = 0; i < text.size();) {
            size_t end = text.find(' ', i);
            end = end == std::string::npos ? text.size() : end + 1;
            const std::string word = text.substr(i, end - i);
            i = end;
            const bool cyrillic = std::any_of(word.begin(), word.end(), [](char c) { return c == static_cast<char>(0xD0) || c == static_cast<char>(0xD1); });
            const bool latin = std::any_of(word.begin(), word.end(), [](char c) { return (c | 0x20) >= 'a' && (c | 0x20) <= 'z'; });
            if (!cyrillic && !latin) { pending += word; continue; }
            const int kind = cyrillic ? 0 : 1;
            if (language != -1 && kind != language) { parts.push_back(current); current.clear(); }
            current += pending + word;
            pending.clear();
            language = kind;
        }
        current += pending;
        if (!current.empty()) parts.push_back(current);
        return parts;
    }

#ifdef _WIN32
    void SpeakNeural(const std::string& text, const std::string& style) {
        const Settings cfg = Config::Get();
        const float speed = (1.0f + cfg.rate * 0.06f) * (g_replyMode.load() == 1 ? 0.94f : 1.0f); // тихий ответ — неторопливый
        const float semitones = cfg.neuralPitch / 3.0f; // 0 — естественный голос; каждые 3 деления — полутон
        std::vector<float> wav;
        for (const std::string& part : SplitByLanguage(text)) {
            const bool english = std::string(Lang::SpeechCode(part)) == "en";
            // язык выбирается по куску; если автоязык выключен — латиницу в русской речи пишем по-русски («Steam» → «стим»)
            const std::string spoken = english ? EnglishNumbers(part) : Text::LatinToCyrillic(Text::NumbersToWords(part));
            if (Text::Trim(spoken).empty()) continue;
            const auto piece = NeuralVoice::Synthesize(spoken, style, speed, semitones);
            wav.insert(wav.end(), piece.begin(), piece.end());
            if (g_stop) return;
        }
        if (wav.empty() || g_stop) return;
        MarkFirstSound();
        ShapeLoudness(wav, text);
        AudioOut::Push(wav, NeuralVoice::SampleRate()); // играет в фоне — тем временем готовим следующую фразу
    }

#endif

    // ================================================================ Silero
    // false — Silero ещё не готов или не ответил (тогда скажем другим голосом)
    bool SpeakSilero(const std::string& text, const std::string& speaker) {
        if (!SileroVoice::IsReady()) return false;
        // Silero не читает цифры и латиницу: «в 15:10 открою Steam» → «в пятнадцать десять открою стим»
        std::vector<float> wav = SileroVoice::Synthesize(Text::LatinToCyrillic(Text::NumbersToWords(text)), speaker);
        if (wav.empty()) return false;
        if (g_stop) return true;
        MarkFirstSound();
        ShapeLoudness(wav, text);
        AudioOut::Push(wav, SileroVoice::kSampleRate);
        return true;
    }

    // ================================================================ Chatterbox (второй голос)
    bool SpeakChatterbox(const std::string& text) {
        ChatterboxVoice::Start();
        // не ждём: пока Chatterbox грузится (видеокарта занята — он может уйти на процессор и грузиться минутами),
        // фразу говорит Ави (ESpeech), а Chatterbox догружается в фоне
        if (!ChatterboxVoice::IsReady()) return false;
        std::vector<float> wav = ChatterboxVoice::Synthesize(Text::LatinToCyrillic(Text::NumbersToWords(text)));
        if (wav.empty()) return false;
        if (g_stop) return true;
        MarkFirstSound();
        AudioOut::Push(wav, ChatterboxVoice::kSampleRate);
        return true;
    }

    // ================================================================ ESpeech (голос Ави)
    bool SpeakEspeech(const std::string& text) {
        EspeechVoice::Start();
        // голос ещё грузится — ждать его, а не говорить голосом Windows (её жалоба: «всегда первым — оригинальная озвучка»).
        // Остановили фразу, пока ждали, — просто не говорим её. Голос Windows — только если сервер Ави не запустился совсем.
        for (int i = 0; i < 1800 && !EspeechVoice::IsReady() && !EspeechVoice::Failed() && g_app.running && !g_stop; ++i) Sleep(100);
        if (!EspeechVoice::IsReady()) return !EspeechVoice::Failed() && g_stop;
        std::vector<float> wav = EspeechVoice::Synthesize(Text::LatinToCyrillic(Text::NumbersToWords(text)));
        if (wav.empty()) return false;
        if (g_stop) return true;
        MarkFirstSound();
        AudioOut::Push(wav, EspeechVoice::kSampleRate); // громкость и мягкость уже выровнены на сервере
        return true;
    }

#ifdef _WIN32
    // ================================================================ голоса Windows (SAPI)
    constexpr float kVisemeOpenness[22] = { 0.0f, 0.85f, 1.0f, 0.9f, 0.7f, 0.6f, 0.5f, 0.45f, 0.8f, 0.95f, 0.8f,
                                            0.9f, 0.35f, 0.4f, 0.3f, 0.3f, 0.3f, 0.35f, 0.2f, 0.4f, 0.3f, 0.1f };

    std::wstring XmlEscape(const std::wstring& s) {
        std::wstring out;
        for (wchar_t c : s) {
            if (c == L'&') out += L"&amp;";
            else if (c == L'<') out += L"&lt;";
            else if (c == L'>') out += L"&gt;";
            else out.push_back(c);
        }
        return out;
    }

    std::wstring ReadAttribute(ISpObjectToken* token, const wchar_t* name) {
        ComPtr<ISpDataKey> attributes;
        if (FAILED(token->OpenKey(L"Attributes", &attributes)) || !attributes) return {};
        WCHAR* value = nullptr;
        if (FAILED(attributes->GetStringValue(name, &value)) || !value) return {};
        std::wstring result = value;
        CoTaskMemFree(value);
        return result;
    }

    void EnumerateSapi(const wchar_t* category, std::vector<Voice::Info>& out) {
        ComPtr<IEnumSpObjectTokens> tokens;
        if (FAILED(SpEnumTokens(category, nullptr, nullptr, &tokens)) || !tokens) return;
        ULONG count = 0;
        tokens->GetCount(&count);
        for (ULONG i = 0; i < count; ++i) {
            ComPtr<ISpObjectToken> token;
            if (FAILED(tokens->Item(i, &token)) || !token) continue;
            Voice::Info info;
            if (WCHAR* text = nullptr; SUCCEEDED(SpGetDescription(token.p, &text)) && text) { info.name = text; CoTaskMemFree(text); }
            if (WCHAR* id = nullptr; SUCCEEDED(token->GetId(&id)) && id) { info.id = id; CoTaskMemFree(id); }
            info.female = _wcsicmp(ReadAttribute(token.p, L"Gender").c_str(), L"Female") == 0;
            info.russian = ReadAttribute(token.p, L"Language").find(L"419") != std::wstring::npos;
            const std::wstring lower = Text::LowerRu(info.name);
            if (lower.find(L"russian") != std::wstring::npos) info.russian = true;
            for (const wchar_t* girl : { L"irina", L"svetlana", L"dariya", L"ирина" })
                if (lower.find(girl) != std::wstring::npos) info.female = true;
            const bool duplicate = std::any_of(out.begin(), out.end(), [&](const Voice::Info& v) { return v.name == info.name; });
            if (!info.name.empty() && !duplicate) out.push_back(info);
        }
    }

    void SpeakSapi(ISpVoice* voice, const std::string& text, const Voice::Info* chosen) {
        if (!voice) return;
        if (g_voiceDirty.exchange(false) && chosen && !chosen->neural) {
            ComPtr<ISpObjectToken> token;
            if (SUCCEEDED(SpGetTokenFromId(chosen->id.c_str(), &token)) && token) voice->SetVoice(token.p);
        }
        const Settings cfg = Config::Get();
        voice->SetRate(cfg.rate);
        MarkFirstSound();

        const std::wstring xml = L"<pitch absmiddle=\"" + std::to_wstring(cfg.pitch) + L"\">" + XmlEscape(Text::ToWide(text)) + L"</pitch>";
        voice->Speak(xml.c_str(), SPF_ASYNC | SPF_IS_XML, nullptr);
        const HANDLE done = voice->SpeakCompleteEvent();
        for (;;) {
            const DWORD wait = WaitForSingleObject(done, 10);
            CSpEvent ev;
            while (ev.GetFrom(voice) == S_OK) {
                if (ev.eEventId == SPEI_VISEME) {
                    const int viseme = LOWORD(ev.lParam);
                    g_app.mouth = (viseme >= 0 && viseme < 22) ? kVisemeOpenness[viseme] : 0.5f;
                } else if (ev.eEventId == SPEI_WORD_BOUNDARY) {
                    g_app.mouth = std::max(g_app.mouth.load(), 0.7f);
                }
            }
            if (g_stop || !g_app.running) {
                voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
                break;
            }
            if (wait == WAIT_OBJECT_0) break;
        }
        g_app.mouth = 0.0f;
    }

#endif

    // ================================================================ поток голоса
    // Дождаться, пока доиграет нейроголос (или пока не появится новая фраза / не попросят замолчать)
    void WaitPlaybackOrNext() {
        while (AudioOut::IsPlaying() && !g_stop && g_app.running && QueueEmpty()) Sleep(15);
        if (g_stop) AudioOut::Clear();
    }

    void RunLoop() {
#ifdef _WIN32
        ComPtr<ISpVoice> sapi;
        CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, reinterpret_cast<void**>(&sapi));
        if (sapi) {
            const ULONGLONG interest = SPFEI(SPEI_VISEME) | SPFEI(SPEI_WORD_BOUNDARY) | SPFEI(SPEI_END_INPUT_STREAM);
            sapi->SetInterest(interest, interest);
        }
#else
        const bool sapi = false; // в Linux запасного системного голоса нет — только Ави
#endif
        const bool speakers = AudioOut::Start(EspeechVoice::kSampleRate);
        // Голос один — Ави (его решение: остальные модели удалены, Ави стоит всегда и не сбивается).
        // Голос Windows — только запасной, если сервер Ави не поднялся; в списке его нет.
        constexpr const wchar_t* kAvi = L"Ави — живой голос (ESpeech)";
        constexpr const wchar_t* kChatterbox = L"Chatterbox — новый голос Ави";
        if (Config::Get().voice != kAvi && !(Config::Get().voice == kChatterbox && ChatterboxVoice::Installed()))
            Config::Update([&](Settings& s) { s.voice = kAvi; });
        // голос поднимается по делу: на «Ави» (прогрев) или к первой фразе — и выгружается после простоя.
        // В Linux голоса может ещё не быть — тогда Start сам поставит его в фоне (один раз)
        if (!EspeechVoice::Installed()) {
#ifndef _WIN32
            EspeechVoice::Start();
#endif
        }
        if (Config::Get().voice == kChatterbox && ChatterboxVoice::Installed()) ChatterboxVoice::Start(); // прогрев заранее // грузим сразу при запуске, чтобы первая фраза не ждала
        std::vector<Voice::Info> fallback;
#ifdef _WIN32
        EnumerateSapi(SPCAT_VOICES, fallback);
        EnumerateSapi(L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices", fallback);
#endif
        {
            std::lock_guard lock(g_voicesMutex);
            g_voices = { { kAvi, L"espeech:avi", true, true, true } };
            if (ChatterboxVoice::Installed()) g_voices.push_back({ kChatterbox, L"chatterbox:avi", true, true, true });
        }
        if (!speakers && !sapi) {
            Chat::Add(Role::System, "Не удалось запустить ни один голос.");
            g_failed = true;
            g_app.speaking = false;
            return;
        }
        g_app.ttsReady = true;

        while (g_app.running) {
            std::string text;
            {
                std::unique_lock lock(g_mutex);
                g_cv.wait(lock, [] { return !g_queue.empty() || g_stop || !g_app.running; });
                if (!g_app.running) break;
                if (g_stop) {
                    g_stop = false;
                    if (g_queue.empty()) {
                        g_app.speaking = false;
                        continue;
                    }
                }
                text = std::move(g_queue.front());
                g_queue.pop_front();
            }

            const bool chatterbox = Config::Get().voice == kChatterbox;
            if (chatterbox && SpeakChatterbox(text)) {
                // сказали голосом Chatterbox
            } else if (!SpeakEspeech(text)) { // Ави не ответила (сервер не поднялся) — запасной русский женский голос Windows
#ifdef _WIN32
                const Voice::Info* chosen = nullptr;
                for (const auto& v : fallback) if (v.female && v.russian) { chosen = &v; break; }
                g_voiceDirty = true;
                SpeakSapi(sapi.p, text, chosen);
#else
                Log::Write("голос: Ави ещё не готова (ставится или нет образца голоса) — фраза только текстом");
#endif
            }

            if (QueueEmpty()) WaitPlaybackOrNext();
            std::lock_guard lock(g_mutex);
            if (g_queue.empty() && !AudioOut::IsPlaying()) {
                g_app.speaking = false;
            }
        }
        AudioOut::Shutdown();
    }

    void Run() {
#ifdef _WIN32
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        RunLoop(); // все COM-объекты освобождаются внутри, до CoUninitialize
        CoUninitialize();
#else
        RunLoop();
#endif
    }
}

namespace { std::atomic<bool> g_runDone{ false }; } // поток озвучки закончился — выход может его дождаться
void Voice::Start() { g_runDone = false; g_thread = std::thread([] { Run(); g_runDone = true; }); }

void Voice::Shutdown() {
    g_cv.notify_all();
    if (!g_thread.joinable()) return;
    for (int i = 0; i < 50 && !g_runDone.load(); ++i) Sleep(20); // не дольше 1 с: фраза или сервер голоса не держат выход
    if (g_runDone.load()) g_thread.join();
    else { Log::Write("выход: озвучка не успела остановиться — не ждём"); g_thread.detach(); }
}

void Voice::SetReplyLoudness(int mode) { g_replyMode = mode; }

void Voice::Speak(const std::string& text) {
    const Settings cfg = Config::Get();
    const std::string spoken = cfg.spokenName.empty() ? cfg.name : cfg.spokenName;
    std::string clean = Text::CleanForSpeech(Text::ReplaceWord(text, cfg.name, spoken));
    // слова, которые нейросетевой голос читает неправильно: «таймер» звучал как «татмер» — «й» перед согласной съедается
    for (size_t at; (at = clean.find("аймер")) != std::string::npos;) clean.replace(at, std::string("аймер").size(), "ай-мер");
    if (clean.empty() || g_failed) return;
    {
        std::lock_guard lock(g_mutex);
        g_queue.push_back(clean);
    }
    g_app.speaking = true; // сразу, чтобы микрофон не услышал саму Аню
    g_cv.notify_one();
}

void Voice::Stop() {
    {
        std::lock_guard lock(g_mutex);
        g_queue.clear();
    }
    AudioOut::Clear();
    g_stop = true;
    g_cv.notify_one();
}

void Voice::ReloadVoice() { g_voiceDirty = true; }

std::vector<Voice::Info> Voice::List() {
    std::lock_guard lock(g_voicesMutex);
    return g_voices;
}

const Voice::Info* Voice::Choose(const std::vector<Info>& voices, const std::wstring& wanted) {
    if (!wanted.empty())
        for (const auto& v : voices) if (v.name == wanted) return &v;
    for (const auto& v : voices) if (v.neural) return &v;
    for (const auto& v : voices) if (v.female && v.russian) return &v;
    for (const auto& v : voices) if (v.russian) return &v;
    return voices.empty() ? nullptr : &voices.front();
}
