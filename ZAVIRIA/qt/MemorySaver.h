#pragma once
// Экономия памяти. Окно спрятано (крестик → трей) дольше 15 с — графика окна, кэш QML и картинок отдаются системе;
// раз в минуту освобождённая память кучи возвращается системе (malloc_trim / рабочий набор Windows), пока окно спрятано.
// Открыл окно — всё создаётся заново за доли секунды.
#include <QPixmapCache>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QTimer>

#ifdef _WIN32
#include <windows.h>
#else
#include <malloc.h>
#endif

namespace MemorySaver {
    inline void GiveBack(bool hidden) {
#ifdef _WIN32
        if (hidden) SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1)); // при открытом окне — нет: всё равно подтянется
#else
        (void)hidden;
        malloc_trim(0);
#endif
    }

    inline void Attach(QQuickWindow* window, QQmlEngine* engine) {
        window->setPersistentGraphics(false);
        window->setPersistentSceneGraph(false);
        auto* later = new QTimer(window);
        later->setSingleShot(true);
        later->setInterval(15000);
        QObject::connect(later, &QTimer::timeout, window, [window, engine] {
            if (window->isVisible()) return;
            window->releaseResources();
            engine->trimComponentCache();
            engine->collectGarbage();
            QPixmapCache::clear();
            GiveBack(true);
        });
        QObject::connect(window, &QWindow::visibleChanged, window, [later](bool visible) { if (visible) later->stop(); else later->start(); });
        auto* minute = new QTimer(window);
        minute->setInterval(60000);
        QObject::connect(minute, &QTimer::timeout, window, [window] { GiveBack(!window->isVisible()); });
        minute->start();
        if (!window->isVisible()) later->start();
    }
}
