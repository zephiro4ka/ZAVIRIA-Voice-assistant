#pragma once
// Обои для фона: Wallpaper Engine (мастерская Steam и свои проекты) или любой файл — картинка, gif, видео.
// Сцена Wallpaper Engine — это их собственный движок; берём из scene.pkg главную картинку (она там обычным PNG/JPG).

#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace Wallpapers {
    QVariantList List();                    // [{text, value}] — найденные обои Wallpaper Engine, value — папка обоев
    QVariantMap Resolve(const QString& path); // {kind: "image"|"gif"|"video"|"", url} — что показать за интерфейсом
    QString PickFile();                     // свой файл через окно выбора; пусто — отменили
}
