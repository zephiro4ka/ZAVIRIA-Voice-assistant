#pragma once
// Устройства вывода звука: подключили наушники по Bluetooth, сменилось устройство по умолчанию — событие для островка.
// Слушает IMMNotificationClient (Windows), события копятся в очереди; Poll — без ожидания, из любого потока.

#include <string>

namespace AudioDevices {
    enum class Kind { Speakers, Headphones, Headset, Display, Usb, Other };

    struct Event {
        std::wstring name;      // «AirPods Pro», «Динамики (Realtek)»
        Kind kind = Kind::Other;
        bool bluetooth = false;
        bool connected = false; // устройство только что появилось (а не просто стало основным)
        bool isDefault = false; // звук теперь идёт сюда
    };

    // Куда сейчас идёт звук: имя, вид и заряд (Bluetooth-наушники; -1 — Windows не знает). Обновляется раз в 30 с и при смене
    struct Output { std::wstring name; Kind kind = Kind::Other; bool bluetooth = false; int battery = -1; };
    Output Current();

    void Start();
    void Stop();
    bool Poll(Event& out);
}
