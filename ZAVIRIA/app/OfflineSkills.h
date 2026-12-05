#pragma once
// Ответы без нейросети (её просьба — офлайн-режим умнее): проценты, корни и степени, перевод единиц и валют,
// даты («сколько дней до…», «какой день недели 8 марта»), что грузит компьютер, и подсказка похожей команды,
// когда фраза не понята, а нейросети нет.

#include <optional>
#include <string>

namespace OfflineSkills {
    std::optional<std::string> Handle(const std::string& command);
    std::string Suggest(const std::string& command); // «Может, ты имела в виду …?»; пусто — ничего похожего
}
