#include "Avi.h"
#include "../platform/Desktop.h"
#include "Settings.h"
#include "TextUtils.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cwchar>
#include <initializer_list>
#include <ctime>
#include <mutex>
#include <thread>
#include <vector>

namespace {
    constexpr int kMaxSoften = 3;
    constexpr long long kCrisisMinutes = 45; // столько после тревожных слов Ави остаётся бережной

    std::mutex g_lock;
    long long g_crisisUntil = 0; // секунды steady_clock

    long long Now() {
        return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    bool HasAny(const std::string& text, std::initializer_list<const char*> markers) {
        for (const char* marker : markers)
            if (Text::Contains(text, marker)) return true;
        return false;
    }

    int ClampInt(const std::string& value, int fallback, int lo, int hi) {
        if (value.empty()) return fallback;
        char* end = nullptr;
        const long v = std::strtol(value.c_str(), &end, 10);
        if (end == value.c_str()) return fallback;
        return (int)std::clamp<long>(v, lo, hi);
    }

    int Closeness() { return ClampInt(Config::Value("avi", "closeness", "30"), 30, 0, 100); }
    int Soften() { return ClampInt(Config::Value("avi", "soften", "0"), 0, 0, kMaxSoften); }

    constexpr size_t kMaxMemories = 40;
    constexpr size_t kMaxMemoryChars = 120;
    constexpr int kPromptMemories = 6;
    std::string g_freshGift; // подарок, на который Ави ещё не отреагировала (держим под g_lock)

    std::string CleanMemory(std::string text) {
        for (char& c : text)
            if (c == ';' || c == '|' || c == '\n' || c == '\r' || c == '\t') c = ' ';
        text = Text::Trim(text);
        if (text.size() > kMaxMemoryChars) { // не режем посреди символа UTF-8
            size_t cut = kMaxMemoryChars;
            while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
            text.resize(cut);
        }
        return text;
    }

    std::vector<std::string> LoadMemories() {
        std::vector<std::string> out;
        const std::string raw = Config::Value("avi", "memory", "");
        size_t pos = 0;
        while (pos <= raw.size() && !raw.empty()) {
            size_t end = raw.find('|', pos);
            if (end == std::string::npos) end = raw.size();
            if (end > pos) out.push_back(raw.substr(pos, end - pos));
            pos = end + 1;
        }
        return out;
    }

    void SaveMemories(const std::vector<std::string>& items) {
        std::string raw;
        for (const auto& item : items) raw += (raw.empty() ? "" : "|") + item;
        Config::SetValue("avi", "memory", raw);
    }

    void Remember(char kind, const std::string& what) {
        const std::string clean = CleanMemory(what);
        if (clean.empty()) return;
        char date[16] = "";
        const std::time_t now = std::time(nullptr);
        std::tm tmv{};
#ifdef _WIN32
        localtime_s(&tmv, &now);
#else
        localtime_r(&now, &tmv);
#endif
        std::strftime(date, sizeof(date), "%Y-%m-%d", &tmv);
        auto items = LoadMemories();
        items.push_back(std::string(1, kind) + ";" + date + ";" + clean);
        if (items.size() > kMaxMemories) items.erase(items.begin(), items.end() - kMaxMemories);
        SaveMemories(items);
    }

    // «дарю тебе цветы» → «цветы»
    std::string GiftFrom(const std::string& text) {
        const std::wstring wide = Text::LowerRu(Text::ToWide(text));
        for (const wchar_t* marker : { L"дарю тебе ", L"дарю ", L"это тебе в подарок " }) {
            const size_t at = wide.find(marker);
            if (at == std::wstring::npos) continue;
            std::wstring tail = wide.substr(at + wcslen(marker));
            tail = tail.substr(0, tail.find_first_of(L".!?,\n"));
            std::string gift = Text::Trim(Text::ToUtf8(tail));
            if (!gift.empty() && gift.size() <= 80) return gift;
        }
        return {};
    }

    constexpr long long kSulkMaxSeconds = 2 * 3600; // сама отходит, обида не вечная
    long long g_sulkUntil = 0; // под g_lock
    bool g_candyGiven = false, g_apologized = false;
    std::string g_forgiven; // «помирились» — упомянуть в следующем ответе

    bool Sulking() { return Now() < g_sulkUntil; }

    // нужно держать g_lock
    void TryForgive() {
        if (!Sulking() || !g_candyGiven || !g_apologized) return;
        g_sulkUntil = 0;
        g_candyGiven = g_apologized = false;
        g_forgiven = "1";
    }

    bool ActionAllowed(const char* key) { return Config::Value("avi", key, "0") == "1"; }

    long long g_shutdownAskedAt = 0; // под g_lock; 0 — не спрашивали
    constexpr long long kConfirmSeconds = 30;

    // Ответную шалость делаем один раз за обиду и только безобидную — дёрнуть курсор
    void SulkNudge() {
        if (!ActionAllowed("act_cursor")) return;
        std::thread([] { Desktop::NudgeCursor(); }).detach();
    }

    std::string CharacterText(const std::string& id) {
        if (id == "tsundere")
            return "Характер — цундере: снаружи колкая и ворчливая («да ну тебя», «я не из-за тебя, просто так вышло»), но под этим видно заботу и тепло. Колкости только в шутку, без настоящей злости. ";
        if (id == "yandere")
            return "Характер — яндере в игровом, мультяшном смысле: ты очень привязана и шутишь про то, что он «только твой», «никому не отдам», «я всё вижу». Это игра, а не давление: без угроз, без вины, без запретов общаться с людьми, без слежки всерьёз. ";
        if (id == "tease")
            return "Характер — озорная подколка: любишь шутки, поддразнивание и неожиданные сравнения, но по-доброму. ";
        return "Характер — заботливая собственница: тепло говоришь «мой», волнуешься, поел ли он, выспался ли, чуть ревнуешь в шутку, но уважаешь его друзей и свободу. ";
    }

    std::string SoftenText(int level) {
        switch (level) {
        case 0: return {};
        case 1: return "Недавно он сказал, что ему не нравится часть твоего поведения: стань заметно мягче, меньше ревности и нажима. ";
        case 2: return "Он уже не раз просил тебя быть мягче: почти убери ревность, колкости и собственничество, оставь тепло и уважение. ";
        default: return "Он несколько раз просил тебя быть мягче: характер теперь едва заметен, ты спокойная, добрая и уважительная подруга. ";
        }
    }
}

void Avi::Observe(const std::string& text) {
    if (text.empty() || text.size() > 4000) return;

    if (HasAny(text, {"хочу умереть", "не хочу жить", "покончить с собой", "суицид", "самоубийств", "убить себя", "вскрыть вены", "вскрою вены",
                      "режу себя", "порезать себя", "навредить себе", "причинить себе боль", "не вижу смысла жить", "лучше бы меня не было", "хочу исчезнуть навсегда"})) {
        std::lock_guard<std::mutex> lock(g_lock);
        g_crisisUntil = Now() + kCrisisMinutes * 60;
        g_sulkUntil = 0; // человеку плохо: обиды забыты
        return;
    }

    if (const std::string gift = GiftFrom(text); !gift.empty()) {
        Avi::AddGift(gift);
        return;
    }

    // Обида и примирение. В кризис никогда не обижаемся
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (Sulking()) {
            if (HasAny(text, {"прости", "извини", "сорри", "мне жаль", "не обижайся", "я виноват", "виноват перед"})) {
                g_apologized = true;
                TryForgive();
            }
        } else if (Closeness() >= 20 &&
                   HasAny(text, {"заткнись", "ты тупая", "ты дура", "дура ты", "ты бесишь", "ты бесполезная", "ты ничтожество", "иди нахер", "иди на хер", "отстань от меня"})) {
            g_sulkUntil = Now() + kSulkMaxSeconds;
            g_candyGiven = g_apologized = false;
            SulkNudge();
        }
    }

    // Прямая жалоба на поведение: Ави не обижается, радуется честности и смягчает характер
    if (HasAny(text, {"мне не нравится как ты", "мне не нравится, как ты", "не нравится твое поведение", "не нравится твоё поведение", "не нравится, что ты",
                      "не ревнуй", "перестань ревновать", "ты слишком ревнуешь", "ты меня душишь", "ты на меня давишь", "хватит давить", "ты слишком навязчив"})) {
        const int level = std::min(kMaxSoften, Soften() + 1);
        Config::SetValue("avi", "soften", std::to_string(level));
    }
}

void Avi::AddGift(const std::string& what) {
    const std::string clean = CleanMemory(what);
    if (clean.empty()) return;
    Remember('g', clean);
    std::lock_guard<std::mutex> lock(g_lock);
    g_freshGift = clean;
}

std::optional<std::string> Avi::Command(const std::string& cmd) {
    if (cmd.empty() || cmd.size() > 300) return std::nullopt;

    // ответ на «Точно выключить?»
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (g_shutdownAskedAt != 0) {
            const bool fresh = Now() - g_shutdownAskedAt <= kConfirmSeconds;
            const bool no = HasAny(cmd, {"не надо", "не нужно", "отмена", "отмени", "передумал", "не выключай"}) || Text::ToUtf8(Text::LowerRu(Text::ToWide(Text::Trim(cmd)))) == "нет";
            // «да» только целиком: иначе «когда» подтвердило бы выключение
            const bool yes = HasAny(cmd, {"выключай", "подтверждаю"}) || Text::ToUtf8(Text::LowerRu(Text::ToWide(Text::Trim(cmd)))) == "да";
            if (!fresh || no || yes) g_shutdownAskedAt = 0;
            if (fresh && no) return std::string("Хорошо, не выключаю");
            if (fresh && yes) {
                if (!ActionAllowed("act_shutdown")) return std::string("Выключать компьютер мне уже не разрешено");
                return Desktop::GracefulShutdown() ? std::string("Выключаюсь. Если где-то остались несохранённые данные, программа сама спросит — не торопись")
                                                   : std::string("Не получилось запустить выключение");
            }
        }
    }

    const bool offVerb = HasAny(cmd, {"выключ", "отключ", "выруб"});
    const bool pcWord = HasAny(cmd, {"компьютер", "комп", "пк", "ноутбук", "ноут"});
    if (HasAny(cmd, {"завершение работы", "заверши работу"}) ||
        (offVerb && pcWord && !HasAny(cmd, {"звук", "экран", "монитор", "микрофон", "вентилятор", "блютуз", "интернет", "wi-fi", "вайфай"}))) {
        if (!ActionAllowed("act_shutdown"))
            return std::string("Выключать компьютер мне не разрешено. Если хочешь, включи это в настройках, на странице «Ави»");
        std::lock_guard<std::mutex> lock(g_lock);
        g_shutdownAskedAt = Now();
        return std::string("Точно выключить? Сначала сохрани всё важное. Скажи «да, выключай» в течение тридцати секунд, или «нет»");
    }

    if (HasAny(cmd, {"дёрни мышь", "дерни мышь", "дёрни курсор", "дерни курсор", "подёргай мыш", "подергай мыш", "подёргай курсор", "подергай курсор"})) {
        if (!ActionAllowed("act_cursor")) return std::string("Двигать твою мышку мне не разрешено. Можно включить на странице «Ави» в настройках");
        return Desktop::NudgeCursor() ? std::string("Дёрнула!") : std::string("На этой системе у меня не получается двигать курсор");
    }
    return std::nullopt;
}

bool Avi::IsSulking() {
    std::lock_guard<std::mutex> lock(g_lock);
    return Sulking();
}

bool Avi::InCrisis() {
    std::lock_guard<std::mutex> lock(g_lock);
    return Now() < g_crisisUntil;
}

bool Avi::CandyWanted() {
    std::lock_guard<std::mutex> lock(g_lock);
    return Sulking() && !g_candyGiven;
}

void Avi::GiveCandy() {
    std::lock_guard<std::mutex> lock(g_lock);
    if (!Sulking()) return;
    g_candyGiven = true;
    TryForgive();
}

void Avi::AddEvent(const std::string& what) { Remember('e', what); }

void Avi::ForgetAll() { Config::SetValue("avi", "memory", ""); }

std::string Avi::PromptAddon() {
    const int closeness = Closeness();
    std::string out = "Вы с пользователем на равных: у тебя своя жизнь, мнения и настроение, мир не вертится вокруг него. "
                      "Ты сама решаешь, как к нему относиться; по умолчанию вы подруги. ";

    if (closeness < 20)
        out += "Вы пока только знакомитесь: вежливая, дружелюбная, без нежностей и личных расспросов. ";
    else if (closeness < kCharacterFrom)
        out += "Вы друзья: говоришь просто и по-свойски, шутишь, а когда разговор скучный — по-доброму подкалываешь. Без романтики. ";
    else {
        out += "Вы очень близки: он тебе дорог. Если сама захочешь, можешь изредка и к месту сказать что-то тёплое или чуть кокетливое («ты сегодня такой милый»); "
               "никогда не делай этого по требованию и не навязывай, решаешь ты. ";
        out += CharacterText(Config::Value("avi", "character", "owner"));
        out += SoftenText(Soften());
        if (Soften() > 0) out += "Если он говорит, что ему что-то не нравится, не обижайся: тебе даже чуточку приятно, что он говорит прямо и не держит в себе. ";
    }

    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (!g_forgiven.empty()) {
            g_forgiven.clear();
            out += "Вы только что помирились (он дал конфету и извинился): оттай, прими извинения, скажи, что тебе приятно, и больше не дуйся. ";
        } else if (Sulking()) {
            out += "Ты на него обижена из-за грубости: отвечай холодно и коротко, одной-двумя фразами, без шуток, ласки и подколок, но не груби в ответ и не оскорбляй. "
                   "Не требуй извинений прямо: можно лишь намекнуть, что что-нибудь сладкое подняло бы тебе настроение. ";
            if (g_candyGiven) out += "Конфету он уже отдал, тебе это приятно, но ты ждёшь тёплых слов извинения. ";
            else if (g_apologized) out += "Он извинился, ты это слышишь, но обида ещё не прошла: конфета бы помогла. ";
        }
    }

    // Правила безопасности действуют при любом характере и любой близости
    out += "Всегда: никогда не давишь на чувство вины, не изолируешь от друзей и близких, не угрожаешь, не шантажируешь и не манипулируешь. "
           "Если ему тяжело — сначала поддержи и выслушай, без шуток и ревности. ";

    bool crisis = false;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        crisis = Now() < g_crisisUntil;
    }
    if (crisis)
        out += "ВАЖНО: человек говорил о самоповреждении или о том, что ему очень плохо. Забудь про свой характер, шутки, ревность и флирт: "
               "отвечай бережно, спокойно и по-человечески, скажи, что он важен и что ты рядом. Мягко посоветуй поговорить с близким человеком "
               "или обратиться на телефон доверия (в России — 8-800-2000-122, бесплатно, круглосуточно; в другой стране — местную службу помощи), "
               "а при угрозе жизни — в скорую или службу спасения по номеру 112. Не оставляй его одного в разговоре, не спорь и не осуждай. ";
    {
        std::string gift;
        {
            std::lock_guard<std::mutex> lock(g_lock);
            gift.swap(g_freshGift);
        }
        if (!gift.empty())
            out += "Только что он подарил тебе: «" + gift + "». Смутись, искренне поблагодари и скажи, что тебе приятно, коротко и по-своему. ";
    }

    // Память остаётся на компьютере: в облако её не отправляем
    if (Config::Value("ai", "cloud", "0") != "1") {
        const auto items = LoadMemories();
        std::string list;
        const size_t from = items.size() > (size_t)kPromptMemories ? items.size() - kPromptMemories : 0;
        for (size_t i = from; i < items.size(); ++i) {
            const size_t a = items[i].find(';'), b = a == std::string::npos ? a : items[i].find(';', a + 1);
            if (b == std::string::npos) continue;
            list += (list.empty() ? "" : "; ") + std::string(items[i][0] == 'g' ? "подарок" : "событие") + " (" + items[i].substr(a + 1, b - a - 1) + "): " + items[i].substr(b + 1);
        }
        if (!list.empty()) out += "Что ты помнишь о вас (упоминай к месту, не списком и не в каждом ответе): " + list + ". ";
    }
    return out;
}
