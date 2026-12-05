#pragma once
// Вход через Telegram одной кнопкой (Telegram Login Widget, https://core.telegram.org/widgets/login) через свой сервер входа.
// Программа: порт на 127.0.0.1 + одноразовый state → браузер открывает <сервер>/login → виджет возвращает вкладку на 127.0.0.1 →
// state сверяется в постоянное время → поля уходят на <сервер>/verify по HTTPS, сервер проверяет подпись (HMAC, токен бота)
// и свежесть. Токена бота в программе нет (он только в секретах Worker'а, worker/auth). Вошедший аккаунт попадает в «Кому можно».

#include <string>

namespace TelegramLogin {
    // Сервер входа автора (Cloudflare Worker). [telegram] login_server — свой, для форков.
    constexpr const char* kLoginServer = "https://auth.zaviria.org";

    enum class Phase { Idle, Waiting, Checking, Failed };
    struct State {
        Phase phase = Phase::Idle;
        std::string message; // причина ошибки (по-русски, для Lang::Tr)
    };

    bool Available();      // сервер входа известен
    bool Begin();          // откроет вход в браузере (в фоне); false — сервер входа не задан
    void Cancel();
    State Current();
    std::string Account(); // «Имя (@ник)», пусто — не вошли
    void* Avatar();        // картинка аккаунта для ImGui (ID3D11ShaderResourceView*) или nullptr; только из потока интерфейса
    void SignOut();        // убрать вошедший аккаунт из «Кому можно», забыть имя и аватар
}
