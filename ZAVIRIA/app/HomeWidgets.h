#pragma once
// Карточки справа на главном экране: «Система» (мини-диспетчер задач) и «Сейчас играет».
// Только ImGui — переносится на Linux вместе с интерфейсом.

#include "../ImGui/imgui.h"
#include <vector>

namespace HomeWidgets {
    float Width();
    void Bounds(ImVec2& min, ImVec2& max); // где карточки нарисованы в последнем кадре
    // right — правый край карточек; top/bottom — свободная полоса; appear 0…1 — анимация появления
    // minX — левее заходить нельзя (там сфера); туда встаёт второй столбец карточек
    void Draw(ImDrawList* dl, float right, float top, float bottom, float dt, float appear, float minX);
    bool Visible();
    bool AnyMoved();
    void SetDockTop(float y); // верх поля ввода — полная погода открывается выше него, в правом верхнем углу
    bool ChipsMode();         // [widgets] layout: chips (по умолч.) — строка таблеток внизу главной, cards — прежние карточки по бокам
    void DrawChips(ImDrawList* dl, float cx, float y, float dt, float appear);
    void DrawAuroraRow(ImDrawList* dl, float cx, float bottom, float dt, float appear); // «Аврора»: до четырёх стеклянных виджетов в ряд внизу          // какую-то карточку двигали в «Редактировании»           // главный выключатель виджетов
    // минимализм: плашки «значок + значение» в двух боковых зонах; под мышью раскрываются в карточку, не выходя из зоны
    void DrawCompact(ImDrawList* dl, ImVec2 leftMin, ImVec2 leftMax, ImVec2 rightMin, ImVec2 rightMax, float dt, float appear);
    // минимализм: плитки по углам (погода слева, музыка справа) и время сверху по центру; false — виджеты выключены
    bool DrawTiles(ImDrawList* dl, ImVec2 leftTop, ImVec2 rightTop, float bottom, float sideRoom, ImVec2 timeMin, ImVec2 timeMax, float dt, float appear);
    float TilesHeight();
    // нижний ряд: кольца нагрузки по центру и курс с графиком справа; minTop — выше не подниматься (подсказки под полем ввода)
    void DrawBottomRow(ImDrawList* dl, float minTop, float dt, float appear);
    // колонки карточек по краям (его пример): слева курсы, погода, заметки; справа система, музыка, календарь.
    // leftLimit/rightLimit — до куда можно (поле ввода и имя посередине)
    void DrawColumns(ImDrawList* dl, float top, float bottom, float leftLimit, float rightLimit, float dt, float appear);
    // «капсула» главной: нижняя строка — обложка, трек, кто играет и ⏮ ▶ ⏭ (только если что-то играет); под капсулой — погода
    bool CapsuleHasMedia();
    void DrawCapsuleRow(ImDrawList* dl, ImVec2 min, ImVec2 max, float dt);
    // погода под капсулой: мини-строка (сейчас, 3 часа вперёд, что надеть); наведи — раскрывается в карточку шириной fullW до maxBottom
    void DrawWeatherWidget(ImDrawList* dl, float centerX, float top, float fullW, float maxBottom, float dt);
    void CompactRects(std::vector<ImVec4>& out); // где они нарисованы в последнем кадре (x0, y0, x1, y1) — для проверки пересечений
}
