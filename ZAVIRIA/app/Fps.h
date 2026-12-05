#pragma once
// Настоящий FPS программы впереди — как у PresentMon/Afterburner: считаем события Present
// (DXGI — DirectX 10/11/12, D3D9) через ETW в своём потоке. Windows пускает в ETW только
// администраторов и группу «Пользователи журналов производительности» — иначе state = NeedRights.
// Vulkan и OpenGL этим способом не видны.

#include <string>

namespace Fps {
    // Approx — без прав: кадры, которые Windows вывела на экран (DWM). Desktop — впереди не игра: точные кадры рабочего стола (DWM)
    enum class State { Off, NeedRights, NoGame, Ok, Approx, Desktop };
    struct Reading {
        State state = State::Off; float fps = 0; std::string app;
        float frameMs = 0;   // среднее время кадра за секунду
        float low1 = 0;      // «1 % низких»: FPS по самому долгому 1 % кадров за 5 с (как в оверлеях игр)
    };
    void Start();          // повторный вызов ничего не делает
    Reading Sample();      // звать раз в ~секунду: FPS окна впереди за прошедшее время
    Reading Peek();        // последнее посчитанное (для предпоказа в настройках), ничего не меняет
    void Stop();
    bool AllowExact();     // один раз: окно Windows «Разрешить?» → в группу «Пользователи журналов производительности» (дальше без прав)
}
