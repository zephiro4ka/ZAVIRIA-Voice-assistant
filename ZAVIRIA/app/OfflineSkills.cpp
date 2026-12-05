#include "OfflineSkills.h"

#include "Platform.h"
#include "ProcessMonitor.h"
#include "UiHooks.h"
#include "Rates.h"
#include "TextUtils.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <regex>
#include <set>
#include <thread>
#include <vector>

namespace {
    using std::wstring;

    std::string Num(double v) { // «12.5» → «12,5»; целые — без дроби; большие — с пробелами между тысячами
        char buf[64];
        const double a = std::fabs(v);
        if (a >= 1e15 || (a > 0 && a < 1e-4)) snprintf(buf, sizeof(buf), "%.4g", v);
        else if (std::fabs(v - std::round(v)) < 1e-9) snprintf(buf, sizeof(buf), "%.0f", v);
        else snprintf(buf, sizeof(buf), a < 10 ? "%.3f" : a < 1000 ? "%.2f" : "%.1f", v);
        std::string s = buf;
        if (s.find('e') == std::string::npos) {
            if (s.find('.') != std::string::npos) { while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); }
            const size_t dot = s.find('.');
            for (int i = static_cast<int>(dot == std::string::npos ? s.size() : dot) - 3; i > (s[0] == '-' ? 1 : 0); i -= 3) s.insert(i, " ");
            std::replace(s.begin(), s.end(), '.', ',');
        }
        return s;
    }

    double ToNumber(const wstring& s) {
        wstring t = s;
        std::replace(t.begin(), t.end(), L',', L'.');
        return _wtof(t.c_str());
    }

    // ------------------------------------------------------------ проценты, корни, степени
    std::optional<std::string> MathExtra(const wstring& w) {
        std::wsmatch m;
        static const std::wregex percentOf(L"(\\d+(?:[.,]\\d+)?)\\s*(?:%|процент\\S*)\\s+от\\s+(\\d+(?:[.,]\\d+)?)");
        if (std::regex_search(w, m, percentOf)) return "Получается " + Num(ToNumber(m[1]) * ToNumber(m[2]) / 100.0);
        static const std::wregex whatPercent(L"сколько процентов\\s+(?:составляет\\s+)?(\\d+(?:[.,]\\d+)?)\\s+от\\s+(\\d+(?:[.,]\\d+)?)");
        if (std::regex_search(w, m, whatPercent) && ToNumber(m[2]) != 0) return Num(ToNumber(m[1]) / ToNumber(m[2]) * 100.0) + "%";
        static const std::wregex plusPercent(L"(\\d+(?:[.,]\\d+)?)\\s+(плюс|минус)\\s+(\\d+(?:[.,]\\d+)?)\\s*(?:%|процент)");
        if (std::regex_search(w, m, plusPercent)) {
            const double base = ToNumber(m[1]), p = ToNumber(m[3]);
            return "Получается " + Num(m[2] == L"плюс" ? base * (1 + p / 100) : base * (1 - p / 100));
        }
        static const std::wregex root(L"(?:квадратный\\s+)?корень\\s+(?:из\\s+)?(\\d+(?:[.,]\\d+)?)");
        if (std::regex_search(w, m, root)) return "Корень из " + Num(ToNumber(m[1])) + " — " + Num(std::sqrt(ToNumber(m[1])));
        static const std::wregex power(L"(\\d+(?:[.,]\\d+)?)\\s+в\\s+(\\d+)\\s*(?:-?й|-?ой|-?ей)?\\s*степени");
        if (std::regex_search(w, m, power)) return "Получается " + Num(std::pow(ToNumber(m[1]), ToNumber(m[2])));
        static const std::wregex square(L"(\\d+(?:[.,]\\d+)?)\\s+в\\s+(квадрате|кубе)");
        if (std::regex_search(w, m, square)) return "Получается " + Num(std::pow(ToNumber(m[1]), m[2] == L"квадрате" ? 2.0 : 3.0));
        return std::nullopt;
    }

    // ------------------------------------------------------------ единицы
    struct Unit { const wchar_t* stem; bool exact; int dim; double factor; const char* name; };
    // dim: 0 длина (м), 1 масса (кг), 2 объём (л), 3 данные (байт), 4 время (с), 5 скорость (м/с)
    const Unit kUnits[] = {
        { L"миллиметр", false, 0, 0.001, "мм" }, { L"мм", true, 0, 0.001, "мм" }, { L"сантиметр", false, 0, 0.01, "см" }, { L"см", true, 0, 0.01, "см" },
        { L"километр", false, 0, 1000, "км" }, { L"км", true, 0, 1000, "км" }, { L"метр", false, 0, 1, "м" }, { L"м", true, 0, 1, "м" },
        { L"дюйм", false, 0, 0.0254, "дюймов" }, { L"фут", false, 0, 0.3048, "футов" }, { L"ярд", false, 0, 0.9144, "ярдов" }, { L"мил", false, 0, 1609.344, "миль" },
        { L"миллиграмм", false, 1, 1e-6, "мг" }, { L"мг", true, 1, 1e-6, "мг" }, { L"килограмм", false, 1, 1, "кг" }, { L"кило", true, 1, 1, "кг" }, { L"кг", true, 1, 1, "кг" },
        { L"грамм", false, 1, 0.001, "г" }, { L"г", true, 1, 0.001, "г" }, { L"тонн", false, 1, 1000, "т" }, { L"фунт", false, 1, 0.45359237, "фунтов" }, { L"унци", false, 1, 0.0283495, "унций" },
        { L"миллилитр", false, 2, 0.001, "мл" }, { L"мл", true, 2, 0.001, "мл" }, { L"литр", false, 2, 1, "л" }, { L"л", true, 2, 1, "л" }, { L"галлон", false, 2, 3.78541, "галлонов" },
        { L"килобайт", false, 3, 1024.0, "КБ" }, { L"кб", true, 3, 1024.0, "КБ" }, { L"мегабайт", false, 3, 1048576.0, "МБ" }, { L"мб", true, 3, 1048576.0, "МБ" },
        { L"гигабайт", false, 3, 1073741824.0, "ГБ" }, { L"гб", true, 3, 1073741824.0, "ГБ" }, { L"гиг", false, 3, 1073741824.0, "ГБ" }, { L"терабайт", false, 3, 1099511627776.0, "ТБ" }, { L"тб", true, 3, 1099511627776.0, "ТБ" },
        { L"байт", false, 3, 1, "байт" },
        { L"миллисекунд", false, 4, 0.001, "мс" }, { L"секунд", false, 4, 1, "секунд" }, { L"сек", true, 4, 1, "секунд" }, { L"минут", false, 4, 60, "минут" }, { L"мин", true, 4, 60, "минут" },
        { L"час", false, 4, 3600, "часов" }, { L"сут", false, 4, 86400, "суток" }, { L"день", true, 4, 86400, "дней" }, { L"дня", true, 4, 86400, "дней" }, { L"дней", true, 4, 86400, "дней" },
        { L"недел", false, 4, 604800, "недель" }, { L"месяц", false, 4, 2629800, "месяцев" }, { L"год", true, 4, 31557600, "лет" }, { L"года", true, 4, 31557600, "лет" }, { L"лет", true, 4, 31557600, "лет" },
        { L"км/ч", true, 5, 1 / 3.6, "км/ч" }, { L"м/с", true, 5, 1, "м/с" }, { L"узл", false, 5, 0.514444, "узлов" },
    };

    const Unit* FindUnit(const wstring& word) {
        for (const Unit& u : kUnits) if (u.exact ? word == u.stem : word.rfind(u.stem, 0) == 0) return &u;
        return nullptr;
    }

    int TempScale(const wstring& word) { // 0 — не температура, 1 Цельсий, 2 Фаренгейт, 3 Кельвин
        if (word.rfind(L"цельси", 0) == 0) return 1;
        if (word.rfind(L"фаренгейт", 0) == 0) return 2;
        if (word.rfind(L"кельвин", 0) == 0) return 3;
        return 0;
    }

    std::optional<std::string> Units(const wstring& w) {
        // «10 км в милях», «сколько в футах 3 метра», «72 фаренгейта в цельсии»
        std::wsmatch m;
        static const std::wregex direct(L"(-?\\d+(?:[.,]\\d+)?)\\s*(?:градус\\S*\\s+)?([а-яёa-z/]+)\\s+(?:в|во|это сколько)\\s+([а-яёa-z/]+)");
        static const std::wregex reverse(L"сколько\\s+(?:будет\\s+)?(?:в|во)\\s+([а-яёa-z/]+)\\s+(-?\\d+(?:[.,]\\d+)?)\\s*(?:градус\\S*\\s+)?([а-яёa-z/]+)");
        double value = 0;
        wstring from, to;
        if (std::regex_search(w, m, direct)) { value = ToNumber(m[1]); from = m[2]; to = m[3]; }
        else if (std::regex_search(w, m, reverse)) { value = ToNumber(m[2]); from = m[3]; to = m[1]; }
        else return std::nullopt;
        if (const int a = TempScale(from), b = TempScale(to); a && b) {
            const double c = a == 1 ? value : a == 2 ? (value - 32) * 5 / 9 : value - 273.15;
            const double r = b == 1 ? c : b == 2 ? c * 9 / 5 + 32 : c + 273.15;
            static const char* kName[] = { "", "°C", "°F", "K" };
            return Num(value) + " " + kName[a] + " — это " + Num(r) + " " + kName[b];
        }
        const Unit* a = FindUnit(from);
        const Unit* b = FindUnit(to);
        if (!a || !b || a->dim != b->dim || a == b) return std::nullopt;
        return Num(value) + " " + a->name + " — это " + Num(value * a->factor / b->factor) + " " + b->name;
    }

    // ------------------------------------------------------------ валюты: «100 долларов в рублях», «50 евро в сумах»
    const char* CurrencyCode(const wstring& word) {
        static const std::pair<const wchar_t*, const char*> kMap[] = {
            { L"доллар", "USD" }, { L"бакс", "USD" }, { L"евро", "EUR" }, { L"рубл", "RUB" }, { L"рубл", "RUB" }, { L"сум", "UZS" }, { L"тенге", "KZT" },
            { L"юан", "CNY" }, { L"иен", "JPY" }, { L"йен", "JPY" }, { L"лир", "TRY" }, { L"гривн", "UAH" }, { L"вон", "KRW" }, { L"дирхам", "AED" },
            { L"франк", "CHF" }, { L"злот", "PLN" }, { L"сом", "KGS" }, { L"сомон", "TJS" }, { L"манат", "AZN" }, { L"лари", "GEL" }, { L"драм", "AMD" } };
        for (const auto& [stem, code] : kMap) if (word.rfind(stem, 0) == 0) return code;
        return nullptr;
    }

    std::optional<std::string> Currency(const wstring& w) {
        std::wsmatch m;
        static const std::wregex re(L"(\\d+(?:[.,]\\d+)?)\\s*([а-яё]+)\\s+(?:в|во)\\s+([а-яё]+)");
        if (!std::regex_search(w, m, re)) return std::nullopt;
        const char* a = CurrencyCode(m[2]);
        const char* b = CurrencyCode(m[3]);
        if (!a || !b || std::string(a) == b) return std::nullopt;
        auto data = Rates::Snapshot();
        for (int i = 0; i < 40 && !data.ready; ++i) { Sleep(100); data = Rates::Snapshot(); } // первый раз курсы ещё качаются
        if (!data.ready) return "Курсы ещё загружаются — нужен интернет хотя бы раз. Спроси через минуту";
        auto value = [&](const char* code) -> double { // сколько местной валюты за 1 единицу
            if (data.base == code) return 1.0;
            for (const auto& it : data.items) if (it.code == code) return it.value;
            return 0.0;
        };
        const double va = value(a), vb = value(b);
        if (va <= 0 || vb <= 0) return "Не знаю курса " + std::string(va <= 0 ? a : b) + " — в моих курсах только " + data.base + " и самые ходовые валюты";
        const double amount = ToNumber(m[1]);
        return Num(amount) + " " + a + " — это примерно " + Num(amount * va / vb) + " " + b + " (по курсу " + (data.date.empty() ? "на сегодня" : data.date) + ")";
    }

    // ------------------------------------------------------------ даты
    int Month(const wstring& word) {
        static const wchar_t* kMonths[] = { L"январ", L"феврал", L"март", L"апрел", L"ма", L"июн", L"июл", L"август", L"сентябр", L"октябр", L"ноябр", L"декабр" };
        if (word == L"мая" || word == L"май") return 5;
        for (int i = 0; i < 12; ++i) if (i != 4 && word.rfind(kMonths[i], 0) == 0) return i + 1;
        return 0;
    }
    const char* kWeekdays[] = { "воскресенье", "понедельник", "вторник", "среда", "четверг", "пятница", "суббота" };
    const char* kMonthsGen[] = { "января", "февраля", "марта", "апреля", "мая", "июня", "июля", "августа", "сентября", "октября", "ноября", "декабря" };

    std::tm Today() { std::time_t now = std::time(nullptr); std::tm t{}; localtime_s(&t, &now); t.tm_hour = 12; t.tm_min = t.tm_sec = 0; return t; }
    std::time_t At(int year, int month, int day) { std::tm t{}; t.tm_year = year - 1900; t.tm_mon = month - 1; t.tm_mday = day; t.tm_hour = 12; return std::mktime(&t); }
    std::string Days(long n) {
        const long a = std::labs(n) % 100, b = a % 10;
        return std::to_string(n) + (a >= 11 && a <= 14 ? " дней" : b == 1 ? " день" : b >= 2 && b <= 4 ? " дня" : " дней");
    }

    std::optional<std::string> Dates(const wstring& w) {
        std::tm today = Today();
        const std::time_t now = std::mktime(&today);
        std::wsmatch m;
        if (w.find(L"до нового года") != wstring::npos) {
            const long n = static_cast<long>(std::lround(std::difftime(At(today.tm_year + 1901, 1, 1), now) / 86400));
            return "До Нового года " + Days(n);
        }
        static const std::wregex until(L"сколько\\s+(?:осталось\\s+)?дней\\s+(?:осталось\\s+)?до\\s+(\\d{1,2})\\s+([а-яё]+)");
        if (std::regex_search(w, m, until)) {
            const int day = std::stoi(m[1].str()), month = Month(m[2]);
            if (month) {
                int year = today.tm_year + 1900;
                if (std::difftime(At(year, month, day), now) < 0) ++year;
                const long n = static_cast<long>(std::lround(std::difftime(At(year, month, day), now) / 86400));
                return n == 0 ? std::string("Это сегодня!") : "До " + std::to_string(day) + " " + kMonthsGen[month - 1] + " " + Days(n);
            }
        }
        static const std::wregex weekday(L"(?:какой|какой будет|каким будет)\\s+день\\s+недели\\s+(?:будет\\s+)?(\\d{1,2})\\s+([а-яё]+)(?:\\s+(\\d{4}))?");
        if (std::regex_search(w, m, weekday)) {
            const int day = std::stoi(m[1].str()), month = Month(m[2]);
            const int year = m[3].matched ? std::stoi(m[3].str()) : today.tm_year + 1900;
            if (month) {
                std::time_t t = At(year, month, day);
                std::tm d{}; localtime_s(&d, &t);
                return std::to_string(day) + " " + kMonthsGen[month - 1] + " " + std::to_string(year) + " — " + kWeekdays[d.tm_wday];
            }
        }
        static const std::wregex after(L"(?:какое|какой)\\s+(?:будет\\s+)?(?:число|день|дата)\\s+(?:будет\\s+)?через\\s+(\\d+)\\s+(день|дня|дней|недел\\S*)");
        if (std::regex_search(w, m, after)) {
            const int n = std::stoi(m[1].str()) * (m[2].str().rfind(L"недел", 0) == 0 ? 7 : 1);
            std::time_t t = now + static_cast<std::time_t>(n) * 86400;
            std::tm d{}; localtime_s(&d, &t);
            return "Через " + Days(n) + " будет " + std::to_string(d.tm_mday) + " " + kMonthsGen[d.tm_mon] + ", " + kWeekdays[d.tm_wday];
        }
        return std::nullopt;
    }

    // ------------------------------------------------------------ компьютер: что грузит, сколько памяти
    ProcessMonitor::Snapshot FreshProcesses() {
        const bool own = !ProcessesPage::IsOpen();
        if (own) ProcessMonitor::SetActive(true);
        ProcessMonitor::Snapshot s = ProcessMonitor::Get();
        for (int i = 0; i < 30 && (!s.ready || s.groups.empty()); ++i) { Sleep(100); s = ProcessMonitor::Get(); }
        if (own) { Sleep(2100); s = ProcessMonitor::Get(); ProcessMonitor::SetActive(false); } // ЦП считается по разнице за 2 с
        return s;
    }
    std::string Gb(uint64_t bytes) { return Num(std::round(bytes / 1073741824.0 * 10) / 10) + " ГБ"; }

    std::optional<std::string> Pc(const wstring& w) {
        const auto has = [&](const wchar_t* p) { return w.find(p) != wstring::npos; };
        const bool cpu = (has(L"грузит") || has(L"ест") || has(L"жрёт") || has(L"жрет") || has(L"нагружа") || has(L"тормоз")) && (has(L"процессор") || has(L"цп") || has(L"комп") || has(L"тормозит"));
        const bool mem = (has(L"ест") || has(L"жрёт") || has(L"жрет") || has(L"занимает") || has(L"больше всего")) && (has(L"памят") || has(L"оперативк") || has(L"озу"));
        const bool free = (has(L"сколько") || has(L"много ли")) && (has(L"памят") || has(L"оперативк") || has(L"озу")) && (has(L"свобод") || has(L"занят") || has(L"осталось"));
        if (!cpu && !mem && !free) return std::nullopt;
        const auto s = FreshProcesses();
        if (!s.ready || s.groups.empty()) return "Не получилось заглянуть в процессы, попробуй ещё раз";
        if (free) {
            const auto& b = s.memory;
            return "Занято " + Gb(b.total - b.available) + " из " + Gb(b.total) + ", свободно " + Gb(b.available);
        }
        std::vector<const ProcessMonitor::Group*> list;
        for (const auto& g : s.groups) list.push_back(&g);
        if (cpu) {
            std::sort(list.begin(), list.end(), [](auto* a, auto* b) { return a->cpu > b->cpu; });
            std::string out = "Больше всего процессор грузят: ";
            for (size_t i = 0; i < std::min<size_t>(3, list.size()); ++i) out += (i ? ", " : "") + list[i]->title + " — " + Num(std::round(list[i]->cpu)) + "%";
            return out;
        }
        std::string out = "Больше всего памяти занимают: ";
        for (size_t i = 0; i < std::min<size_t>(3, list.size()); ++i) out += (i ? ", " : "") + list[i]->title + " — " + Gb(list[i]->memory);
        return out;
    }

    // ------------------------------------------------------------ немного разговора, которого нет в «болтовне»
    std::optional<std::string> Talk(const wstring& w) {
        const auto has = [&](const wchar_t* p) { return w.find(p) != wstring::npos; };
        if (has(L"кто ты") || has(L"что ты такое") || has(L"ты кто")) return "Я голосовая помощница ZAVIRIA. Открываю программы, считаю, ставлю таймеры и болтаю — даже без интернета";
        if (has(L"сколько тебе лет")) return "Я совсем молодая — меня сделали в 2026 году";
        if (has(L"как настроение") || has(L"какое настроение")) return "Отличное! Готова помогать";
        if (has(L"доброе утро")) return "Доброе утро! Хорошего дня";
        if (has(L"спокойной ночи") || has(L"доброй ночи")) return "Спокойной ночи! Сладких снов";
        if (has(L"ты умная") || has(L"ты молодец") || has(L"ты лучшая")) return "Спасибо, приятно!";
        if (has(L"люблю тебя")) return "И я тебя! По-своему, по-программному";
        if (has(L"брось кубик") || has(L"кинь кубик")) return "Выпало " + std::to_string(1 + static_cast<int>(GetTickCount64() % 6));
        return std::nullopt;
    }
}

std::optional<std::string> OfflineSkills::Handle(const std::string& command) {
    const wstring w = Text::LowerRu(Text::ToWide(command));
    if (auto r = MathExtra(w)) return r;
    if (auto r = Currency(w)) return r; // до единиц: «100 долларов в рублях»
    if (auto r = Units(w)) return r;
    if (auto r = Dates(w)) return r;
    if (auto r = Pc(w)) return r;
    if (auto r = Talk(w)) return r;
    return std::nullopt;
}

std::string OfflineSkills::Suggest(const std::string& command) {
    // похожая команда — по общим «корням» слов (первые 4 буквы)
    static const char* kExamples[] = {
        "открой браузер", "закрой дискорд", "громкость 50", "сделай тише", "поставь таймер на 10 минут", "разбуди в 7 утра",
        "какая погода", "который час", "какое сегодня число", "сколько будет 15 процентов от 200", "10 километров в милях",
        "100 долларов в рублях", "сколько дней до нового года", "что грузит процессор", "сколько памяти свободно",
        "почисти память", "очисти корзину", "сверни все окна", "включи музыку", "следующий трек", "пауза", "найди в интернете котиков",
        "напомни через час позвонить", "расскажи шутку", "подбрось монетку", "мой ip", "свободно на диске", "что ты умеешь" };
    auto roots = [](const std::string& s) {
        std::set<wstring> out;
        wstring cur;
        for (wchar_t c : Text::LowerRu(Text::ToWide(s)) + L" ") {
            if (iswalnum(c) || (c >= L'а' && c <= L'я') || c == L'ё') cur += c;
            else { if (cur.size() >= 3) out.insert(cur.substr(0, 4)); cur.clear(); }
        }
        return out;
    };
    const auto q = roots(command);
    if (q.empty()) return {};
    double best = 0;
    const char* pick = nullptr;
    for (const char* e : kExamples) {
        const auto r = roots(e);
        int common = 0;
        for (const auto& x : q) common += r.count(x) ? 1 : 0;
        const double score = common / static_cast<double>(std::max(q.size(), r.size()));
        if (score > best) { best = score; pick = e; }
    }
    return best >= 0.34 && pick ? std::string(pick) : std::string();
}
