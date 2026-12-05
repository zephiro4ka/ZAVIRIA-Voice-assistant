#include "ChatHistory.h"

#include <ctime>

#include "Platform.h"
#include "State.h"
#include "TextUtils.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

namespace fs = std::filesystem;

namespace {
    std::mutex g_mutex;
    std::string g_current;          // id текущего чата (пусто — ещё не сохранялся)
    std::string g_currentTitle;     // своё название текущего (если переименовали)
    unsigned g_savedVersion = 0;
    unsigned g_seenVersion = 0;
    uint64_t g_changedAt = 0;

    fs::path Folder() { return Os::FsPath(Text::DataDirectory()) / "chats"; }
    fs::path FileOf(const std::string& id) { return Folder() / Os::FsPath(Text::ToWide(id) + L".chat"); }

    std::string Escape(const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (char c : s) {
            if (c == '\\') out += "\\\\";
            else if (c == '\n') out += "\\n";
            else if (c == '\r') continue;
            else if (c == '\t') out += "\\t";
            else out += c;
        }
        return out;
    }
    std::string Unescape(const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '\\' && i + 1 < s.size()) {
                const char n = s[++i];
                out += n == 'n' ? '\n' : n == 't' ? '\t' : n;
            } else out += s[i];
        }
        return out;
    }

    // начало первого вопроса — до 42 символов, по границе слова
    std::string AutoTitle(const std::vector<ChatMessage>& messages) {
        for (const auto& m : messages) {
            if (m.role != Role::User) continue;
            std::wstring w = Text::ToWide(Text::Trim(m.text));
            for (auto& c : w) if (c == L'\n') c = L' ';
            if (w.size() > 42) {
                size_t cut = w.rfind(L' ', 42);
                w = w.substr(0, cut == std::wstring::npos || cut < 20 ? 42 : cut) + L"…";
            }
            if (!w.empty()) return Text::Capitalize(Text::ToUtf8(w));
        }
        return "Разговор";
    }

    struct Loaded { std::string title; bool own = false; std::vector<ChatMessage> messages; };
    bool Load(const std::string& id, Loaded& out) {
        std::ifstream in(FileOf(id), std::ios::binary);
        if (!in) return false;
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.size() < 2 || line[1] != '\t') continue;
            const std::string body = Unescape(line.substr(2));
            switch (line[0]) {
            case 'T': out.title = body; out.own = true; break;
            case 'U': out.messages.push_back({ Role::User, body }); break;
            case 'A': out.messages.push_back({ Role::Assistant, body }); break;
            case 'S': out.messages.push_back({ Role::System, body }); break;
            default: break;
            }
        }
        return true;
    }

    void Write(const std::string& id, const std::string& ownTitle, const std::vector<ChatMessage>& messages) {
        std::error_code ec;
        fs::create_directories(Folder(), ec);
        const fs::path file = FileOf(id), temp = Os::FsPath(Os::FromFsPath(file) + L".tmp");
        {
            std::ofstream out(temp, std::ios::binary | std::ios::trunc);
            if (!out) return;
            if (!ownTitle.empty()) out << "T\t" << Escape(ownTitle) << '\n';
            for (const auto& m : messages) out << (m.role == Role::User ? 'U' : m.role == Role::Assistant ? 'A' : 'S') << '\t' << Escape(m.text) << '\n';
        }
        fs::rename(temp, file, ec);
        if (ec) { fs::remove(file, ec); fs::rename(temp, file, ec); }
    }

    std::string NewId() {
        const std::time_t now = std::time(nullptr);
        std::tm t{};
        localtime_s(&t, &now);
        char buf[32];
        snprintf(buf, sizeof(buf), "%04d%02d%02d-%02d%02d%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
        std::string id = buf;
        for (int n = 2; fs::exists(FileOf(id)); ++n) id = std::string(buf) + "-" + std::to_string(n);
        return id;
    }

    // сохранить текущий чат, если в нём есть хоть один вопрос
    void SaveLocked() {
        const auto messages = Chat::Snapshot();
        const bool any = std::any_of(messages.begin(), messages.end(), [](const ChatMessage& m) { return m.role == Role::User; });
        g_savedVersion = Chat::Version();
        if (!any) return;
        if (g_current.empty()) g_current = NewId();
        Write(g_current, g_currentTitle, messages);
    }
}

void ChatHistory::Tick() {
    const unsigned v = Chat::Version();
    const uint64_t now = Os::TickMs();
    if (v != g_seenVersion) { g_seenVersion = v; g_changedAt = now; }
    if (v != g_savedVersion && now - g_changedAt > 1500) {
        std::lock_guard lock(g_mutex);
        SaveLocked();
    }
}

void ChatHistory::SaveNow() {
    std::lock_guard lock(g_mutex);
    if (Chat::Version() != g_savedVersion) SaveLocked();
}

void ChatHistory::NewChat() {
    std::lock_guard lock(g_mutex);
    if (Chat::Version() != g_savedVersion) SaveLocked();
    Chat::Clear();
    Conversation::Clear();
    g_current.clear();
    g_currentTitle.clear();
    g_savedVersion = g_seenVersion = Chat::Version();
}

std::vector<ChatHistory::Item> ChatHistory::List() {
    std::vector<Item> items;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(Folder(), ec)) {
        if (e.path().extension() != L".chat") continue;
        Item it;
        it.id = Text::ToUtf8(Os::FromFsPath(e.path().stem()));
        Loaded l;
        if (!Load(it.id, l) || l.messages.empty()) continue;
        it.title = l.own ? l.title : AutoTitle(l.messages);
        it.messages = static_cast<int>(l.messages.size());
        if (it.id.size() >= 13) it.when = it.id.substr(6, 2) + "." + it.id.substr(4, 2) + " " + it.id.substr(9, 2) + ":" + it.id.substr(11, 2);
        {
            std::lock_guard lock(g_mutex);
            it.current = it.id == g_current;
        }
        items.push_back(std::move(it));
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.id > b.id; });
    return items;
}

bool ChatHistory::Open(const std::string& id) {
    std::lock_guard lock(g_mutex);
    if (id == g_current) return true;
    Loaded l;
    if (!Load(id, l)) return false;
    if (Chat::Version() != g_savedVersion) SaveLocked();
    Chat::Clear();
    for (const auto& m : l.messages) Chat::Add(m.role, m.text);
    Conversation::Clear(); // нейросеть помнит конец этого разговора
    for (const auto& m : l.messages)
        if (m.role != Role::System) Conversation::Push(m.role == Role::User ? "user" : "assistant", m.text);
    g_current = id;
    g_currentTitle = l.own ? l.title : "";
    g_savedVersion = g_seenVersion = Chat::Version();
    return true;
}

void ChatHistory::Rename(const std::string& id, const std::string& title) {
    std::lock_guard lock(g_mutex);
    Loaded l;
    if (!Load(id, l)) return;
    std::string t = title;
    while (!t.empty() && (t.back() == ' ' || t.back() == '	')) t.pop_back();
    while (!t.empty() && (t.front() == ' ' || t.front() == '	')) t.erase(t.begin());
    if (id == g_current) {
        g_currentTitle = t;
        Write(id, t, Chat::Snapshot());
        g_savedVersion = Chat::Version();
    } else {
        Write(id, t, l.messages);
    }
}

void ChatHistory::Remove(const std::string& id) {
    bool wasCurrent = false;
    {
        std::lock_guard lock(g_mutex);
        std::error_code ec;
        fs::remove(FileOf(id), ec);
        wasCurrent = id == g_current;
        if (wasCurrent) { g_current.clear(); g_currentTitle.clear(); g_savedVersion = Chat::Version(); }
    }
    if (wasCurrent) NewChat();
}
