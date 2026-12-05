#pragma once
// Экран Ани: шапка, сфера, приветствие, поле ввода, история и настройки.

#include "Platform.h"
struct ImDrawData;

namespace Ui {
    void Init(HWND window);
    // active — окно в фокусе (иначе фон может замереть, см. «Анимировать в неактивном окне»)
    void Frame(float dt, bool active);

    // Для оконной процедуры: можно ли тянуть окно за эту точку шапки (не по меню и не по кнопкам)
    void SetHistory(bool open);
    void ApplyIdle(ImDrawData* data); // после ImGui::Render: при бездействии гасит всё, кроме фона
    void WindowAppear();                    // окно снова видно (развернули из панели задач или трея) — короткое проявление 0,98 → 1
    void ApplyWindowAnim(ImDrawData* data); // после ImGui::Render: масштаб и прозрачность появления/сворачивания
    void DebugChats(); // DevProbe: открыть «прошлые чаты»
    void DebugSplash(float t); // DevProbe: остановить заставку на моменте t (секунды); <0 — отпустить
    float TitleHeight();
    bool IsCaption(float x, float y);
}
