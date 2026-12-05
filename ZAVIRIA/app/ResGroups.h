#pragma once
// Блоки окна нагрузки: каждый блок — своё окошко со своими показателями, местом и цветом.
// [overlay] res_groups = «fps+cpu+ram+gpu|x|y|место|экран|цвет; disk|…» (цвет RRGGBB или пусто — цвет темы).
// Место: 0 — где оставила мышкой (x, y), 1…5 — углы и верх по центру на «экране» (0 — основной).
// Пусто — один блок из старых ключей res_items / x / y / res_pos (как было раньше).

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ResGroups {
    struct Group { std::string items; int x = -1, y = -1, pos = 0, monitor = 0; std::string color, values; }; // values — цвет цифр (пусто — обычный)

    inline std::vector<std::string> Split(const std::string& s, char sep) {
        std::vector<std::string> out;
        size_t start = 0;
        for (size_t i = 0; i <= s.size(); ++i)
            if (i == s.size() || s[i] == sep) { out.push_back(s.substr(start, i - start)); start = i + 1; }
        return out;
    }
    inline std::vector<Group> Parse(const std::string& text) {
        std::vector<Group> out;
        for (const std::string& part : Split(text, ';')) {
            if (part.empty()) continue;
            const auto f = Split(part, '|');
            Group g;
            g.items = f[0];
            if (f.size() > 1) g.x = std::atoi(f[1].c_str());
            if (f.size() > 2) g.y = std::atoi(f[2].c_str());
            if (f.size() > 3) g.pos = std::atoi(f[3].c_str());
            if (f.size() > 4) g.monitor = std::atoi(f[4].c_str());
            if (f.size() > 5) g.color = f[5];
            if (f.size() > 6) g.values = f[6];
            if (!g.items.empty()) out.push_back(g);
        }
        return out;
    }
    inline std::string Serialize(const std::vector<Group>& groups) {
        std::string out;
        for (const Group& g : groups) {
            if (g.items.empty()) continue;
            if (!out.empty()) out += ';';
            out += g.items + '|' + std::to_string(g.x) + '|' + std::to_string(g.y) + '|' + std::to_string(g.pos) + '|' + std::to_string(g.monitor) + '|' + g.color + '|' + g.values;
        }
        return out;
    }
    // «fps,cpu» из старого ключа → «fps+cpu»
    inline std::string FromList(std::string list) { for (char& c : list) if (c == ',') c = '+'; return list; }
    inline bool Has(const std::string& items, const char* key) {
        for (const std::string& k : Split(items, '+')) if (k == key) return true;
        return false;
    }
    inline std::string Remove(const std::string& items, const char* key) {
        std::string out;
        for (const std::string& k : Split(items, '+')) if (!k.empty() && k != key) out += (out.empty() ? "" : "+") + k;
        return out;
    }
    inline unsigned HexColor(const std::string& hex, bool& ok) { // RRGGBB → 0xRRGGBB
        ok = hex.size() == 6;
        return ok ? static_cast<unsigned>(std::strtoul(hex.c_str(), nullptr, 16)) : 0u;
    }
    inline std::string ToHex(int r, int g, int b) { char s[8]; std::snprintf(s, sizeof(s), "%02X%02X%02X", r & 255, g & 255, b & 255); return s; }
}
