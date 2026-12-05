#include "PieEditor.h"

#include "Glyphs.h"
#include "Graphics.h"
#include "Lang.h"
#include "Launcher.h"
#include "PieMenu.h"
#include "TextUtils.h"
#include "Theme.h"
#include "Widgets.h"
#include "../ImGui/imgui.h"

#include <windows.h>
#include <shobjidl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
    using PieMenu::Node;
    using Theme::Px;
    constexpr float kPi = 3.14159265f;

    // ---------------------------------------------------------------- значки программ (текстуры, грузятся по чуть-чуть за кадр)
    struct Tex { void* tex = nullptr; bool failed = false; ULONGLONG failedAt = 0; };
    std::map<std::string, Tex> g_tex;
    int g_budgetFrame = -1;
    double g_budgetMs = 0.0;

    void* IconOf(const Node& n) {
        if (n.kind != "app" && n.kind != "path") return nullptr;
        Tex& t = g_tex[n.kind + "|" + n.name + "|" + n.target];
        if (t.tex) return t.tex;
        const ULONGLONG now = GetTickCount64();
        if (t.failed && now - t.failedAt < 4000) return nullptr; // «Пуск» при запуске ещё собирается — пробуем снова, но редко
        if (g_budgetFrame != ImGui::GetFrameCount()) { g_budgetFrame = ImGui::GetFrameCount(); g_budgetMs = 0.0; }
        if (g_budgetMs > 6.0) return nullptr; // остальные — в следующих кадрах, интерфейс не замирает
        const auto t0 = std::chrono::steady_clock::now();
        int w = 0, h = 0;
        const auto px = PieMenu::IconPicture(n, static_cast<int>(Px(40)), w, h);
        if (!px.empty() && w > 0 && h > 0) t.tex = Graphics::CreateTexture(px.data(), w, h);
        if (!t.tex) { t.failed = true; t.failedAt = now; }
        g_budgetMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return t.tex;
    }

    // ---------------------------------------------------------------- дерево и что открыто
    Node g_root;
    bool g_loaded = false;
    int g_syncFrame = -1000;
    std::vector<int> g_open; // путь открытых папок (номера в родителе); пусто — только главный круг

    Node* LevelAt(const std::vector<int>& path, size_t depth) {
        Node* n = &g_root;
        for (size_t d = 0; d < depth && d < path.size(); ++d) {
            const int i = path[d];
            if (i < 0 || i >= static_cast<int>(n->items.size()) || n->items[i].kind != "folder") return nullptr;
            n = &n->items[i];
        }
        return n;
    }
    Node* LevelAt(const std::vector<int>& path) { return LevelAt(path, path.size()); }
    void Save() { PieMenu::SetRoot(g_root); }

    // номера в уровне level сдвинулись (удалили, переставили): поправить путь открытых папок; map: старый → новый (-1 — удалён)
    void FixPath(std::vector<int>& path, const std::vector<int>& level, const std::function<int(int)>& map) {
        if (path.size() <= level.size() || !std::equal(level.begin(), level.end(), path.begin())) return;
        const int to = map(path[level.size()]);
        if (to < 0) path.resize(level.size());
        else path[level.size()] = to;
    }

    // ---------------------------------------------------------------- выбор: что добавить
    enum Tab { TabApp, TabFolder, TabSite, TabFile };
    int g_tab = TabApp;
    std::vector<int> g_pickFor;            // в какую папку добавляем (путь)
    ImVec2 g_pickAt;                      // середина круга, где нажали «+»
    float g_pickExt = 0;                  // его радиус с кружками
    std::vector<std::string> g_apps;      // программы из «Пуска» на момент открытия
    char g_find[96] = "", g_folder[96] = "", g_siteName[96] = "", g_siteUrl[256] = "";
    char g_rename[96] = "";
    std::vector<int> g_renamePath;
    bool g_focusFind = false;

    std::mutex g_fileMutex;
    std::string g_filePicked;              // файл/папка из окна Windows (оно в своём потоке)
    std::vector<int> g_fileFor;

    void Add(const std::vector<int>& where, Node n, bool openIt = false) {
        Node* level = LevelAt(where);
        if (!level) level = &g_root;
        level->items.push_back(std::move(n));
        if (openIt) { g_open = where; g_open.push_back(static_cast<int>(level->items.size()) - 1); }
        Save();
    }

    void PickFromDisk(bool folders) {
        std::thread([folders] {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            IFileOpenDialog* dialog = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
                if (folders) { FILEOPENDIALOGOPTIONS o = 0; dialog->GetOptions(&o); dialog->SetOptions(o | FOS_PICKFOLDERS); }
                IShellItem* item = nullptr;
                PWSTR path = nullptr;
                if (SUCCEEDED(dialog->Show(nullptr)) && SUCCEEDED(dialog->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    std::lock_guard lock(g_fileMutex);
                    g_filePicked = Text::ToUtf8(path);
                    CoTaskMemFree(path);
                }
                if (item) item->Release();
                dialog->Release();
            }
            CoUninitialize();
        }).detach();
    }

    // ---------------------------------------------------------------- рисование
    ImU32 InkA(int alpha) { return (Theme::kInk & ~IM_COL32_A_MASK) | (static_cast<ImU32>(std::clamp(alpha, 0, 255)) << IM_COL32_A_SHIFT); }
    ImU32 Accent(float a = 1.0f) { return Theme::Accent().WithAlpha(a); }
    ImU32 BubbleFill() { return Theme::Light() ? IM_COL32(255, 255, 255, 255) : IM_COL32(236, 234, 240, 255); }
    constexpr ImU32 kOnBubble = IM_COL32(40, 36, 50, 255); // значки и буквы на светлом кружке

    float AngleOf(int slot, int slots) { return -kPi / 2 + slot * 2.0f * kPi / static_cast<float>(slots ? slots : 1); }
    ImVec2 SlotPos(ImVec2 c, float ring, int slot, int slots) {
        const float a = AngleOf(slot, slots);
        return ImVec2(c.x + std::cos(a) * ring, c.y + std::sin(a) * ring);
    }
    float RingFor(int slots, float r, float minRing) { return std::max(minRing, slots * r * 2.5f / (2.0f * kPi)); }

    void DashedCircle(ImDrawList* dl, ImVec2 c, float r, ImU32 col, float thick, int dashes) {
        for (int i = 0; i < dashes; ++i) {
            const float a0 = i * 2.0f * kPi / dashes, a1 = a0 + kPi / dashes;
            dl->PathArcTo(c, r, a0, a1, 8);
            dl->PathStroke(col, 0, thick);
        }
    }

    bool KeyFocus() { return ImGui::IsItemFocused() && ImGui::GetIO().NavVisible; } // рамка фокуса — только при работе с клавиатуры
    void FocusRing(ImDrawList* dl, ImVec2 c, float r) { dl->AddCircle(c, r + Px(4), Accent(), 0, Px(2)); }

    void Bubble(ImDrawList* dl, ImVec2 p, float r, const Node& n) {
        dl->AddCircleFilled(ImVec2(p.x, p.y + Px(2)), r + Px(1), Theme::ShadowColor(0.5f));
        dl->AddCircleFilled(p, r, BubbleFill());
        if (Theme::Light()) dl->AddCircle(p, r, Theme::Line(), 0, Px(1));
        if (void* tex = IconOf(n)) {
            const float s = r * 1.1f;
            dl->AddImage(reinterpret_cast<ImTextureID>(tex), ImVec2(p.x - s * 0.5f, p.y - s * 0.5f), ImVec2(p.x + s * 0.5f, p.y + s * 0.5f));
        } else if (n.kind == "folder") Glyphs::Draw(dl, Glyphs::Id::Folder, p, r * 0.95f, Accent(), BubbleFill());
        else if (n.kind == "site") Glyphs::Draw(dl, Glyphs::Id::Globe, p, r * 0.95f, kOnBubble, BubbleFill());
        else if (n.kind == "path") Glyphs::Draw(dl, Glyphs::Id::Doc, p, r * 0.95f, kOnBubble, BubbleFill());
        else { // программа без значка — первая буква
            const std::wstring wide = Text::ToWide(n.name);
            const std::string letter = wide.empty() ? "?" : Text::ToUtf8(std::wstring(1, wide[0]));
            ImFont* f = Theme::semibold;
            const float fs = r * 0.9f;
            const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, letter.c_str());
            dl->AddText(f, fs, ImVec2(p.x - ts.x * 0.5f, p.y - ts.y * 0.5f), kOnBubble, letter.c_str());
        }
    }

    // маленький крестик «удалить» в левом верхнем углу кружка
    ImVec2 BadgePos(ImVec2 p, float r) { return ImVec2(p.x - r * 0.72f, p.y - r * 0.72f); }
    void Badge(ImDrawList* dl, ImVec2 p, bool hot) {
        const float br = Px(9);
        dl->AddCircleFilled(p, br + Px(1.5f), Theme::SurfaceSolid());
        dl->AddCircleFilled(p, br, hot ? Theme::kBad : IM_COL32(56, 52, 66, 255));
        const float k = Px(3.5f);
        dl->AddLine(ImVec2(p.x - k, p.y - k), ImVec2(p.x + k, p.y + k), IM_COL32(245, 244, 248, 255), Px(1.6f));
        dl->AddLine(ImVec2(p.x - k, p.y + k), ImVec2(p.x + k, p.y - k), IM_COL32(245, 244, 248, 255), Px(1.6f));
    }

    struct Drag { bool on = false; std::vector<int> level; int from = -1, to = -1; };
    Drag g_drag;
    bool g_pressMoved = false;

    struct Circle {
        ImVec2 c;
        float r = 0, ring = 0;     // радиус кружка и круга
        std::vector<int> path;     // какой уровень
        bool nested = false;       // круг папки (справа): в середине — её название
        bool back = false;         // в середине — «назад» (уровень не главный, но показан слева)
    };

    struct Actions { int remove = -1; int toggle = -1; bool add = false; ImVec2 addAt; float addExt = 0; bool up = false; bool rename = false; };

    Actions DrawCircle(ImDrawList* dl, const Circle& cc, int selected) {
        Actions act;
        Node* level = LevelAt(cc.path);
        if (!level) return act;
        const int n = static_cast<int>(level->items.size());
        const int slots = n + 1; // последний — «+»
        DashedCircle(dl, cc.c, cc.ring, Theme::Line(0.9f), Px(1), std::max(24, static_cast<int>(cc.ring / Px(5))));

        // порядок с учётом перетаскивания
        const bool dragHere = g_drag.on && g_drag.level == cc.path && g_drag.from >= 0 && g_drag.from < n;
        if (dragHere) { // куда встанет: ближайшее место по углу
            const ImVec2 m = ImGui::GetIO().MousePos;
            const float a = std::atan2(m.y - cc.c.y, m.x - cc.c.x);
            float best = 1e9f;
            for (int k = 0; k < n; ++k) {
                float d = std::fabs(std::remainder(a - AngleOf(k, slots), 2.0f * kPi));
                if (d < best) { best = d; g_drag.to = k; }
            }
        }
        std::vector<int> order(n);
        for (int i = 0; i < n; ++i) order[i] = i;
        if (dragHere && g_drag.to >= 0 && g_drag.to != g_drag.from) {
            order.erase(order.begin() + g_drag.from);
            order.insert(order.begin() + g_drag.to, g_drag.from);
        }
        std::vector<int> slotOf(n);
        for (int k = 0; k < n; ++k) slotOf[order[k]] = k;

        // середина
        {
            const float hr = cc.nested ? cc.r * 1.15f : Px(16);
            ImGui::SetCursorScreenPos(ImVec2(cc.c.x - hr, cc.c.y - hr));
            ImGui::InvisibleButton("##hub", ImVec2(hr * 2, hr * 2));
            const bool hot = ImGui::IsItemHovered() && (cc.nested || cc.back);
            if (cc.nested) {
                dl->AddCircleFilled(cc.c, hr, hot ? Theme::AccentSoft(1.4f) : Theme::AccentSoft());
                Glyphs::Draw(dl, Glyphs::Id::Folder, cc.c, hr * 0.9f, Accent(), Theme::SurfaceSolid());
                if (ImGui::IsItemClicked()) act.rename = true;
                if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("переименовать папку"));
            } else {
                dl->AddCircleFilled(cc.c, hr, InkA(hot ? 60 : 36));
                const float k = hr * 0.36f;
                const ImU32 ink = Theme::InkSoft2();
                if (cc.back) { // «назад»: стрелка влево
                    dl->AddLine(ImVec2(cc.c.x + k * 0.4f, cc.c.y - k), ImVec2(cc.c.x - k * 0.6f, cc.c.y), ink, Px(1.8f));
                    dl->AddLine(ImVec2(cc.c.x - k * 0.6f, cc.c.y), ImVec2(cc.c.x + k * 0.4f, cc.c.y + k), ink, Px(1.8f));
                    if (ImGui::IsItemClicked()) act.up = true;
                    if (ImGui::IsItemHovered()) Widgets::Tooltip("%s", Lang::Tr("на уровень выше"));
                } else {
                    dl->AddLine(ImVec2(cc.c.x - k, cc.c.y - k), ImVec2(cc.c.x + k, cc.c.y + k), ink, Px(1.8f));
                    dl->AddLine(ImVec2(cc.c.x - k, cc.c.y + k), ImVec2(cc.c.x + k, cc.c.y - k), ink, Px(1.8f));
                }
            }
            if (KeyFocus() && (cc.nested || cc.back)) FocusRing(dl, cc.c, hr);
            if (cc.nested) { // название папки под кругом
                const Node* folder = LevelAt(cc.path);
                const char* name = folder && !folder->name.empty() ? folder->name.c_str() : Lang::Tr("Папка");
                ImFont* f = Theme::semibold;
                const float fs = Px(13);
                const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, name);
                dl->AddText(f, fs, ImVec2(cc.c.x - ts.x * 0.5f, cc.c.y + cc.ring + cc.r + Px(12)), Theme::InkSoft2(), name);
            }
        }

        // пункты
        int dragged = -1;
        for (int i = 0; i < n; ++i) {
            const Node& node = level->items[i];
            ImVec2 p = SlotPos(cc.c, cc.ring, slotOf[i], slots);
            const bool isDragged = dragHere && i == g_drag.from;
            if (isDragged) { dragged = i; p = ImGui::GetIO().MousePos; }
            ImGui::PushID(i);
            const float half = cc.r + Px(8);
            ImGui::SetCursorScreenPos(ImVec2(p.x - half, p.y - half));
            ImGui::InvisibleButton("##item", ImVec2(half * 2, half * 2));
            const bool hovered = ImGui::IsItemHovered() && !g_drag.on;
            const ImVec2 bp = BadgePos(p, cc.r);
            const ImVec2 m = ImGui::GetIO().MousePos;
            const bool onBadge = (m.x - bp.x) * (m.x - bp.x) + (m.y - bp.y) * (m.y - bp.y) <= Px(11) * Px(11);
            if (ImGui::IsItemActivated()) g_pressMoved = false;
            if (ImGui::IsItemActive() && !g_drag.on && n > 1 && ImGui::IsMouseDragging(ImGuiMouseButton_Left, Px(6)) && !onBadge) {
                g_drag = Drag{ true, cc.path, i, i };
                g_pressMoved = true;
            }
            if (ImGui::IsItemDeactivated()) {
                if (g_drag.on && g_drag.level == cc.path && g_drag.from == i) {
                    const int from = g_drag.from, to = std::clamp(g_drag.to, 0, n - 1);
                    g_drag = Drag{};
                    if (from != to) {
                        Node moved = std::move(level->items[from]);
                        level->items.erase(level->items.begin() + from);
                        level->items.insert(level->items.begin() + to, std::move(moved));
                        FixPath(g_open, cc.path, [from, to](int k) {
                            if (k == from) return to;
                            if (from < to && k > from && k <= to) return k - 1;
                            if (to < from && k >= to && k < from) return k + 1;
                            return k;
                        });
                        Save();
                    }
                } else if (!g_pressMoved && ImGui::IsItemHovered()) {
                    if (onBadge) act.remove = i;
                    else if (node.kind == "folder") act.toggle = i;
                }
            }
            if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Delete)) act.remove = i;
            if (ImGui::IsItemFocused() && node.kind == "folder" && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_Space))) act.toggle = i;
            if (hovered && !onBadge) Widgets::Tooltip("%s", node.name.empty() ? Lang::Tr("без названия") : node.name.c_str());
            if (!isDragged) {
                if (hovered) dl->AddCircleFilled(p, cc.r + Px(4), InkA(22));
                Bubble(dl, p, cc.r, node);
                if (i == selected) dl->AddCircle(p, cc.r + Px(3), Accent(), 0, Px(2));
                if (KeyFocus()) FocusRing(dl, p, cc.r);
                if (hovered || KeyFocus()) Badge(dl, bp, hovered && onBadge);
            }
            ImGui::PopID();
        }

        // «+»
        {
            const ImVec2 p = SlotPos(cc.c, cc.ring, n, slots);
            const float half = cc.r + Px(4);
            ImGui::SetCursorScreenPos(ImVec2(p.x - half, p.y - half));
            ImGui::InvisibleButton("##plus", ImVec2(half * 2, half * 2));
            const bool hot = ImGui::IsItemHovered() && !g_drag.on;
            if (hot) dl->AddCircleFilled(p, cc.r, Theme::AccentSoft());
            DashedCircle(dl, p, cc.r, Accent(hot ? 1.0f : 0.8f), Px(1.5f), 16);
            Glyphs::Draw(dl, Glyphs::Id::Plus, p, cc.r * 1.1f, Accent(), Theme::SurfaceSolid());
            if (KeyFocus()) FocusRing(dl, p, cc.r);
            if (ImGui::IsItemClicked() || (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter))) { act.add = true; act.addAt = cc.c; act.addExt = cc.ring + cc.r; }
            if (hot) Widgets::Tooltip("%s", Lang::Tr(cc.path.empty() ? "добавить в меню" : "добавить в папку"));
        }

        if (dragged >= 0) { // перетаскиваемый — поверх всех
            const ImVec2 p = ImGui::GetIO().MousePos;
            dl->AddCircleFilled(ImVec2(p.x, p.y + Px(4)), cc.r + Px(3), Theme::ShadowColor(1.0f));
            Bubble(dl, p, cc.r * 1.08f, level->items[dragged]);
        }
        return act;
    }

    // ---------------------------------------------------------------- меню «что добавить»
    bool TabWord(const char* label, bool on) {
        ImFont* f = Theme::semibold;
        const float fs = Px(14);
        const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, label);
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const ImVec2 size(ts.x + Px(16), Px(32));
        const bool click = ImGui::InvisibleButton(label, size);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const bool hot = ImGui::IsItemHovered();
        if (hot && !on) dl->AddRectFilled(a, ImVec2(a.x + size.x, a.y + size.y), Theme::Overlay(14), Px(8));
        dl->AddText(f, fs, ImVec2(a.x + Px(8), a.y + (size.y - ts.y) * 0.5f - Px(2)), on ? Theme::kInk : (hot ? Theme::InkSoft2() : Theme::InkFaint()), label);
        if (on) dl->AddRectFilled(ImVec2(a.x + Px(8), a.y + size.y - Px(3)), ImVec2(a.x + size.x - Px(8), a.y + size.y - Px(1)), Accent(), Px(1));
        if (KeyFocus()) dl->AddRect(a, ImVec2(a.x + size.x, a.y + size.y), Accent(), Px(8), 0, Px(1.5f));
        return click;
    }

    void Field(const char* id, const char* hint, char* buf, size_t size, bool focus = false) {
        if (focus) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-1);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Px(12), Px(9)));
        ImGui::InputTextWithHint(id, hint, buf, size);
        ImGui::PopStyleVar();
    }

    bool SiteOk(const std::string& url) {
        const std::string u = Text::Trim(url);
        return !u.empty() && u.find_first_of(" \t\"<>") == std::string::npos && u.find('.') != std::string::npos;
    }

    void DrawPicker() {
        if (!Widgets::BeginPopupAnimated("##piePick")) return;
        const bool appearing = ImGui::IsWindowAppearing();
        Node* target = LevelAt(g_pickFor);
        if (!target) { ImGui::CloseCurrentPopup(); Widgets::EndPopupAnimated(); return; }

        static const char* kTabs[] = { "Приложение", "Папка", "Сайт", "Файл" };
        for (int t = 0; t < 4; ++t) {
            if (t) ImGui::SameLine(0, Px(4));
            if (TabWord(Lang::Tr(kTabs[t]), g_tab == t)) { g_tab = t; g_focusFind = true; }
        }
        ImGui::Dummy(ImVec2(0, Px(4)));
        const bool focus = appearing || g_focusFind;
        g_focusFind = false;

        if (g_tab == TabApp) {
            if (appearing || g_apps.empty()) g_apps = Launcher::AppNames();
            Field("##pieFind", Lang::Tr("поиск программ"), g_find, sizeof(g_find), focus);
            const bool enter = ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter);
            const std::wstring filter = Text::LowerRu(Text::ToWide(g_find));
            std::vector<const std::string*> shown;
            for (const auto& name : g_apps)
                if (filter.empty() || Text::LowerRu(Text::ToWide(name)).find(filter) != std::wstring::npos) shown.push_back(&name);
            ImGui::Dummy(ImVec2(0, Px(4)));
            const float row = Px(40);
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0)); // строки вплотную, шаг ровно row
            ImGui::BeginChild("##pieApps", ImVec2(Px(320), Px(320)), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollWithMouse);
            Widgets::SmoothScroll();
            if (g_apps.empty()) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Theme::InkFaint()), "%s", Lang::Tr("список программ ещё собирается…"));
            else if (shown.empty()) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Theme::InkFaint()), "%s", Lang::Tr("ничего не нашла"));
            ImGuiListClipper clip;
            clip.Begin(static_cast<int>(shown.size()), row);
            int picked = enter && !shown.empty() ? 0 : -1;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            while (clip.Step()) {
                for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                    const std::string& name = *shown[i];
                    const bool already = std::any_of(target->items.begin(), target->items.end(), [&](const Node& n) { return n.kind == "app" && n.name == name; });
                    ImGui::PushID(i);
                    const ImVec2 a = ImGui::GetCursorScreenPos();
                    const float wRow = ImGui::GetContentRegionAvail().x;
                    if (ImGui::InvisibleButton("##app", ImVec2(wRow, row))) picked = i;
                    if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter)) picked = i;
                    const ImVec2 b(a.x + wRow, a.y + row);
                    if (ImGui::IsItemHovered()) dl->AddRectFilled(a, b, Theme::Overlay(16), Px(8));
                    if (KeyFocus()) dl->AddRect(a, b, Accent(), Px(8), 0, Px(1.5f));
                    const Node probe{ "app", name };
                    const float is = Px(24);
                    const ImVec2 ic(a.x + Px(12), a.y + (row - is) * 0.5f);
                    if (void* tex = IconOf(probe)) dl->AddImage(reinterpret_cast<ImTextureID>(tex), ic, ImVec2(ic.x + is, ic.y + is));
                    else dl->AddRectFilled(ic, ImVec2(ic.x + is, ic.y + is), Theme::Overlay(20), Px(6));
                    ImFont* f = Theme::body;
                    const float fs = Px(14);
                    const float textW = wRow - Px(12) - is - Px(12) - Px(36);
                    dl->PushClipRect(ImVec2(ic.x + is + Px(12), a.y), ImVec2(ic.x + is + Px(12) + textW, b.y), true);
                    dl->AddText(f, fs, ImVec2(ic.x + is + Px(12), a.y + (row - fs) * 0.5f - Px(1)), Theme::kInk, name.c_str());
                    dl->PopClipRect();
                    if (already) Glyphs::Draw(dl, Glyphs::Id::Check, ImVec2(b.x - Px(20), a.y + row * 0.5f), Px(16), Theme::InkFaint(), Theme::SurfaceSolid());
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            if (picked >= 0 && picked < static_cast<int>(shown.size())) {
                const std::string name = *shown[picked];
                if (std::none_of(target->items.begin(), target->items.end(), [&](const Node& n) { return n.kind == "app" && n.name == name; }))
                    Add(g_pickFor, Node{ "app", name });
                ImGui::CloseCurrentPopup();
            }
        } else if (g_tab == TabFolder) {
            if (focus && !g_folder[0]) snprintf(g_folder, sizeof(g_folder), "%s", Lang::Tr("Новая папка"));
            Field("##pieFolder", Lang::Tr("название папки"), g_folder, sizeof(g_folder), focus);
            const bool enter = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Enter);
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Theme::InkFaint()), "%s", Lang::Tr("В круге папка откроет свой круг со своими пунктами."));
            ImGui::Dummy(ImVec2(Px(320), Px(4)));
            if (Widgets::Action("создать папку", Widgets::Icon::Plus, Widgets::ActionStyle::Primary) || enter) {
                const std::string name = Text::Trim(g_folder);
                Add(g_pickFor, Node{ "folder", name.empty() ? Lang::Tr("Новая папка") : name }, true);
                g_folder[0] = '\0';
                ImGui::CloseCurrentPopup();
            }
        } else if (g_tab == TabSite) {
            Field("##pieSiteUrl", "youtube.com", g_siteUrl, sizeof(g_siteUrl), focus);
            const bool enterUrl = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Enter);
            ImGui::Dummy(ImVec2(0, Px(4)));
            Field("##pieSiteName", Lang::Tr("название (необязательно)"), g_siteName, sizeof(g_siteName));
            const bool enterName = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Enter);
            const bool ok = SiteOk(g_siteUrl);
            if (g_siteUrl[0] && !ok) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Theme::kBad), "%s", Lang::Tr("Это не похоже на адрес сайта."));
            ImGui::Dummy(ImVec2(Px(320), Px(4)));
            if ((Widgets::Action("добавить сайт", Widgets::Icon::Plus, Widgets::ActionStyle::Primary) || enterUrl || enterName) && ok) {
                const std::string url = Text::Trim(g_siteUrl), name = Text::Trim(g_siteName);
                Add(g_pickFor, Node{ "site", name.empty() ? url : name, url });
                g_siteName[0] = g_siteUrl[0] = '\0';
                ImGui::CloseCurrentPopup();
            }
        } else {
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Theme::InkSoft2()), "%s", Lang::Tr("Любой файл или папка с диска — откроется как двойным щелчком."));
            ImGui::Dummy(ImVec2(Px(320), Px(4)));
            if (Widgets::Action("выбрать файл", Widgets::Icon::Book, Widgets::ActionStyle::Primary)) { g_fileFor = g_pickFor; PickFromDisk(false); ImGui::CloseCurrentPopup(); }
            if (Widgets::Action("выбрать папку", Widgets::Icon::Layers, Widgets::ActionStyle::Normal, true)) { g_fileFor = g_pickFor; PickFromDisk(true); ImGui::CloseCurrentPopup(); }
        }
        Widgets::EndPopupAnimated();
    }

    void DrawRename() {
        if (!Widgets::BeginPopupAnimated("##pieRename")) return;
        const bool appearing = ImGui::IsWindowAppearing();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(Theme::InkSoft2()), "%s", Lang::Tr("Название папки"));
        ImGui::PushItemWidth(Px(260));
        if (appearing) ImGui::SetKeyboardFocusHere();
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Px(12), Px(9)));
        const bool enter = ImGui::InputText("##pieRenameText", g_rename, sizeof(g_rename), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopStyleVar();
        ImGui::PopItemWidth();
        if (Widgets::Action("готово", Widgets::Icon::Chevron, Widgets::ActionStyle::Primary) || enter) {
            Node* folder = LevelAt(g_renamePath);
            const std::string name = Text::Trim(g_rename);
            if (folder && !g_renamePath.empty() && !name.empty() && folder->name != name) { folder->name = name; Save(); }
            ImGui::CloseCurrentPopup();
        }
        Widgets::EndPopupAnimated();
    }
}

void PieEditor::Draw(float w) {
    ImGui::PushID("pieEditor");
    // своё дерево — копия из pie.json; сверяемся иногда (первый набор угадывается, когда «Пуск» соберётся)
    const bool busy = g_drag.on || ImGui::IsPopupOpen("##piePick") || ImGui::IsPopupOpen("##pieRename");
    if (!g_loaded || (!busy && ImGui::GetFrameCount() - g_syncFrame > 60) || ImGui::GetFrameCount() - g_syncFrame > 600) {
        if (!busy || !g_loaded) {
            g_root = PieMenu::Root();
            g_loaded = true;
            if (!LevelAt(g_open)) g_open.clear();
        }
        g_syncFrame = ImGui::GetFrameCount();
    }
    {
        std::lock_guard lock(g_fileMutex);
        if (!g_filePicked.empty()) {
            const std::string path = g_filePicked;
            std::string name = path.substr(path.find_last_of("\\/") + 1);
            if (const size_t dot = name.rfind('.'); dot != std::string::npos && dot > 0) name = name.substr(0, dot);
            Add(LevelAt(g_fileFor) ? g_fileFor : std::vector<int>{}, Node{ "path", name.empty() ? path : name, path });
            g_filePicked.clear();
        }
    }
    if (!LevelAt(g_open)) g_open.clear();

    // какие круги: слева — уровень, где лежит открытая папка; справа — сама папка
    std::vector<int> leftPath = g_open;
    if (!leftPath.empty()) leftPath.pop_back();
    Node* left = LevelAt(leftPath);
    if (!left) { g_open.clear(); leftPath.clear(); left = &g_root; }
    const bool hasRight = !g_open.empty();

    const float rMain = Px(22), rSub = Px(18);
    const int slotsL = static_cast<int>(left->items.size()) + 1;
    const float ringL = RingFor(slotsL, rMain, Px(76));
    const float extL = ringL + rMain + Px(12);
    float ringR = 0, extR = 0;
    if (hasRight) {
        const Node* right = LevelAt(g_open);
        ringR = RingFor(static_cast<int>(right->items.size()) + 1, rSub, Px(58));
        extR = ringR + rSub + Px(12);
    }
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float top = Px(16);
    ImVec2 cL, cR;
    float height;
    const bool sideBySide = !hasRight || w >= extL * 2 + extR * 2 + Px(48);
    if (!hasRight) {
        cL = ImVec2(at.x + w * 0.5f, at.y + top + extL);
        height = top + extL * 2 + Px(8);
    } else if (sideBySide) {
        const float gap = std::max(Px(48), (w - extL * 2 - extR * 2) * 0.4f);
        const float total = extL * 2 + gap + extR * 2;
        const float x = at.x + (w - total) * 0.5f;
        const float half = std::max(extL, extR + Px(18)); // справа ещё подпись папки
        cL = ImVec2(x + extL, at.y + top + half);
        cR = ImVec2(x + extL * 2 + gap + extR, at.y + top + half);
        height = top + half * 2 + Px(8);
    } else { // узко — папка под главным кругом
        cL = ImVec2(at.x + w * 0.5f, at.y + top + extL);
        cR = ImVec2(at.x + w * 0.5f, at.y + top + extL * 2 + Px(24) + extR);
        height = top + extL * 2 + Px(24) + extR * 2 + Px(24);
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int selected = hasRight ? g_open.back() : -1;
    if (hasRight && selected >= 0 && selected < static_cast<int>(left->items.size())) {
        // ветка: от папки по пунктиру круга до стороны, где её круг, оттуда — к нему (не через середину)
        const float aF = AngleOf(selected, slotsL);
        const float aE = std::atan2(cR.y - cL.y, cR.x - cL.x);
        const float d = std::remainder(aE - aF, 2.0f * kPi);
        const ImU32 line = Accent(0.6f);
        dl->PathArcTo(cL, ringL, aF, aF + d, std::max(8, static_cast<int>(std::fabs(d) * 24)));
        dl->PathStroke(line, 0, Px(2));
        const ImVec2 dir(std::cos(aE), std::sin(aE));
        const ImVec2 p(cL.x + dir.x * ringL, cL.y + dir.y * ringL);
        const ImVec2 q(cR.x - dir.x * ringR, cR.y - dir.y * ringR);
        dl->AddLine(p, q, line, Px(2));
        dl->AddCircleFilled(q, Px(3.5f), Accent());
    }

    Circle L{ cL, rMain, ringL, leftPath, false, !leftPath.empty() };
    ImGui::PushID("L");
    const Actions aL = DrawCircle(dl, L, selected);
    ImGui::PopID();
    Actions aR;
    Circle R{ cR, rSub, ringR, g_open, true, false };
    if (hasRight) {
        ImGui::PushID("R");
        aR = DrawCircle(dl, R, -1);
        ImGui::PopID();
    }

    // «показать» — настоящее меню у курсора, тихой надписью в углу холста
    {
        const char* label = Lang::Tr("показать меню");
        ImFont* f = Theme::semibold;
        const float fs = Px(13);
        const ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, label);
        const ImVec2 a(at.x + w - ts.x - Px(16), at.y);
        const ImVec2 size(ts.x + Px(16), Px(28));
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##pieShow", size)) PieMenu::Preview();
        const bool hot = ImGui::IsItemHovered();
        if (hot) dl->AddRectFilled(a, ImVec2(a.x + size.x, a.y + size.y), Theme::Overlay(14), Px(8));
        if (KeyFocus()) dl->AddRect(a, ImVec2(a.x + size.x, a.y + size.y), Accent(), Px(8), 0, Px(1.5f));
        dl->AddText(f, fs, ImVec2(a.x + Px(8), a.y + (size.y - ts.y) * 0.5f), hot ? Theme::kInk : Theme::InkSoft2(), label);
    }

    // действия — после рисования (пока рисовали, дерево не менялось)
    auto apply = [&](const Actions& a, const std::vector<int>& path) {
        Node* level = LevelAt(path);
        if (!level) return;
        if (a.remove >= 0 && a.remove < static_cast<int>(level->items.size())) {
            const int d = a.remove;
            level->items.erase(level->items.begin() + d);
            FixPath(g_open, path, [d](int k) { return k == d ? -1 : (k > d ? k - 1 : k); });
            Save();
        } else if (a.toggle >= 0) {
            std::vector<int> next = path;
            next.push_back(a.toggle);
            if (g_open == next) g_open = path; // ещё раз по открытой — закрыть
            else g_open = next;
        }
        if (a.up && !g_open.empty()) g_open.pop_back();
        if (a.add) {
            g_pickFor = path;
            g_pickAt = a.addAt;
            g_pickExt = a.addExt;
            g_tab = TabApp;
            g_find[0] = '\0';
            ImGui::OpenPopup("##piePick");
        }
        if (a.rename) {
            g_renamePath = path;
            snprintf(g_rename, sizeof(g_rename), "%s", level->name.c_str());
            ImGui::OpenPopup("##pieRename");
        }
    };
    if (hasRight) apply(aR, g_open); // сначала правый: левый может закрыть или сдвинуть открытую папку
    apply(aL, leftPath);

    // меню выбора — рядом с «+», целиком на экране
    if (ImGui::IsPopupOpen("##piePick")) {
        const ImVec2 view = ImGui::GetMainViewport()->Size, vpos = ImGui::GetMainViewport()->Pos;
        const float pw = Px(344), ph = Px(440);
        ImVec2 pos(g_pickAt.x + g_pickExt + Px(16), g_pickAt.y - ph * 0.5f); // сбоку от круга — круг остаётся виден
        if (pos.x + pw > vpos.x + view.x - Px(8)) pos.x = g_pickAt.x - g_pickExt - Px(16) - pw;
        pos.x = std::clamp(pos.x, vpos.x + Px(8), std::max(vpos.x + Px(8), vpos.x + view.x - pw - Px(8)));
        pos.y = std::clamp(pos.y, vpos.y + Px(8), std::max(vpos.y + Px(8), vpos.y + view.y - ph - Px(8)));
        ImGui::SetNextWindowPos(pos, ImGuiCond_Appearing);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(12), Px(12)));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Px(16));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, Theme::SurfaceSolid());
        DrawPicker();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }
    if (ImGui::IsPopupOpen("##pieRename")) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Px(12), Px(12)));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Px(16));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, Theme::SurfaceSolid());
        DrawRename();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    }
    if (g_drag.on && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_drag = Drag{}; // отпустили где-то не там — без перестановки

    ImGui::SetCursorScreenPos(at);
    ImGui::Dummy(ImVec2(w, height));
    ImGui::PopID();
}

