#pragma once
// Нейросеть Ани — прямо из файла модели .gguf, без Ollama и без окна LM Studio.
// Аня сама скрыто запускает llama-server (официальный движок llama.cpp, на нём же работает LM Studio)
// на видеокарте, а при закрытии Ани Windows закрывает его вместе с ней.

#include <string>
#include <vector>

namespace Ai {
    bool Enabled();                       // [ai] enabled — выключена: модель не грузится, вопросы ей не уходят
    void SetEnabled(bool on);
    void Start();      // в фоне: найти модель, запустить движок, дождаться готовности
    void Prewarm();    // начать загрузку заранее, пока человек ещё договаривает
    void Restart();
    void Unload();     // выгрузить модель сейчас (режим экономии); при следующем вопросе загрузится снова    // перезапустить с другой моделью (после смены в настройках)

    // Ответ нейросети. Если просьба была «сделай что-то на компьютере», нейросеть не отвечает словами,
    // а переводит её в точные команды Ани («зайди в чат с прыщавый») — их выполняют навыки.
    struct Answer {
        bool ok = false;                      // нейросеть ответила
        std::vector<std::string> commands;    // переведённые команды (пусто — это был обычный ответ)
    };

    // Спросить нейросеть. Обычный ответ печатается в чат по мере генерации и озвучивается по предложениям.
    Answer Ask(const std::string& prompt);

    // Тихий ответ целиком — без озвучки и без чата (для телеграма). image — JPEG в base64: модель «смотрит» на снимок.
    // Пустая строка — нейросеть не ответила.
    // deep — задача: модель сначала думает «про себя» (до нескольких минут) и проверяет ответ, потом пишет решение
    std::string Quiet(const std::string& prompt, const std::string& imageBase64 = "", bool deep = false);
    // Ответ строго в JSON — со своей инструкцией, без характера и команд Ани (для сборки сценариев). Пусто — не ответила.
    std::string AskJson(const std::string& instruction, const std::string& request);
    bool LooksLikeTask(const std::string& prompt); // «реши», «найди x», уравнение, задача…
    bool CanSee(); // у модели есть «глаза» (файл mmproj рядом с моделью) — можно присылать картинки

    // Профили ответов: 0 «Стандарт» — как задумано в программе, 1–3 готовые, 4 «Свой» — значения из [ai] в zaviria.ini
    constexpr int kProfiles = 5;
    const char* ProfileName(int index);
    int Profile();
    void SetProfile(int index);     // готовый профиль записывает свои значения; движок перезапускать не нужно
    int TuningVersion();            // растёт, когда значения поменялись не из окна настроек
    void ResetTuning();             // всё в [ai] — как при установке (движок надо перезапустить)

    // Облачный ИИ: OpenAI-совместимый API ([ai] cloud, cloud_url, cloud_key — зашифрован, cloud_model)
    bool CloudOn();                       // включено, и заданы адрес и ключ — вопросы уходят в облако
    void CloudChanged();                  // включили/выключили: освободить видеокарту или вернуться к своей модели
    void TestCloud();                     // проверить адрес, ключ и модель (в фоне)
    std::string CloudStatus(bool& good);  // итог проверки (пусто — не проверяли)

    // Своя модель: выбрать .gguf и скопировать в папку models (вместе с mmproj рядом, если есть)
    void ImportModel();
    bool Importing(float& progress);
    std::string ImportStatus(bool& good);

    std::vector<std::string> Models();   // найденные модели .gguf (полные пути)
    std::string ActiveModel();           // имя файла текущей модели
}
