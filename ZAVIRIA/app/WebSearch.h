#pragma once

#include <string>
#include <vector>

// Поиск в интернете без ключей (DuckDuckGo, страница без скриптов) — для поиска по выделению на Windows и Linux
namespace WebSearch {
    struct Result { std::string title, url, site, snippet; };
    std::vector<Result> Find(const std::string& query, size_t limit);
    std::string QueryFromText(const std::string& text, size_t maxWords); // первые слова распознанного текста, без лишних знаков
}
