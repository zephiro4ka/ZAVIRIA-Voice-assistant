// Что ядро раньше просило у страниц ImGui. Пока эти страницы не перенесены на Qt (этапы 5+),
// здесь безопасные заглушки: ничего не ломают, ядро просто не получает ответа от интерфейса.

#include "UiHooks.h"
#include "Scen.h"
#ifdef _WIN32
#include "Graphics.h"
#else
namespace Graphics { void* CreateTexture(const unsigned char* bgra, int width, int height); } // Graphics.h тянет DirectX
#endif

#ifdef _WIN32
#include <windows.h>
#else
void OpenIslandPage(); // qt/linux/main.cpp
#endif

namespace HomeLayout {
    const std::vector<std::string>& Ids() { static const std::vector<std::string> kIds; return kIds; }
    void Reload() {}
}
namespace ScenariosPage { void Add(const Scenarios::Scenario& s) { Scen::Add(s); } }
namespace SettingsPage {
    std::optional<Found> Reveal(const std::string&, bool) { return std::nullopt; } // TODO(этап «Настройки»): поиск по настройкам
}
namespace IslandSettings {
    void Open() { // шестерёнка в островке: показать главное окно (страницы «Островок» на Qt ещё нет)
#ifdef _WIN32
        if (const HWND w = FindWindowW(L"ZaviriaWindow", nullptr)) PostMessageW(w, WM_APP + 12, 0, 0); // kOpenIslandPage: окно + страница «Островок»
#else
        OpenIslandPage();
#endif
    }
}

// аватар Telegram и обои: раньше — текстуры ImGui; в Qt картинки грузятся из файлов
namespace Graphics {
    void* CreateTexture(const unsigned char*, int, int) { return nullptr; }
}
