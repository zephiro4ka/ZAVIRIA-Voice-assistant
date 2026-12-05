#pragma once

#include <QObject>
#include <QQuickImageProvider>
#include <QTimer>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

// Настройки для QML. Адрес настройки:
//   "раздел/ключ"  — строка zaviria.ini (Config::Value/SetValue), значение — строка;
//   "@поле"        — поле Settings (Config::Get/Update): assistant, rate, tray…;
//   "!имя"         — особое: autostart, ai, mode, atmosphere, font, fontScale, lang, theme.
// rev растёт после любого изменения — QML перечитывает привязки (get(…) зависит от rev).
class Prefs : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(int rev READ rev NOTIFY changed)
public:
    explicit Prefs(QObject* parent); // без значения по умолчанию: иначе QML создаёт вторую копию в обход create()
    static Prefs* create(QQmlEngine*, QJSEngine*);
    static Prefs* instance();
    int rev() const { return m_rev; }

    Q_INVOKABLE QVariant get(const QString& id, const QVariant& fallback = {}) const;
    Q_INVOKABLE void set(const QString& id, const QVariant& value);
    Q_INVOKABLE QVariantList options(const QString& id) const;   // [{text, value}] — списки, которые знает только ядро
    Q_INVOKABLE void act(const QString& id, const QVariant& arg = {});
    Q_INVOKABLE QString status(const QString& id) const;          // строка состояния (бот, облако, обновления…)
    Q_INVOKABLE QVariantMap glyph(const QString& title) const;    // {src: image://glyph/N, tone: цвет} — значок строки по названию
    Q_INVOKABLE QColor accentPreset(int index) const;
    Q_INVOKABLE QVariantMap wallpaper(const QString& path) const; // {kind, url} — обои для фона (Wallpapers::Resolve)
    Q_INVOKABLE QVariantMap glyphById(int id, int tone) const;
    Q_INVOKABLE QVariantList resPreview(const QString& items, int detail) const; // строки окна нагрузки (ResLines) — для предпоказа   // значок Glyphs::Id и оттенок Theme::ToneId

signals:
    void changed();
    void languageChanged();
    void tourRequested(); // «показать обучение» в настройках

private:
    void Bump() { ++m_rev; emit changed(); }
    int m_rev = 0;
    QTimer m_poll; // статусы из фоновых потоков (загрузка моделей, вход в Telegram) — раз в 0,5 с
};

// image://glyph/N[?цвет] — значок Glyphs::Id N в два тона, цвет — #RRGGBB
// image://res/<показатели>|<цвет>|<вид>|<счётчик> — предпоказ блока окна нагрузки (рисует Overlay::Preview)
class ResProvider : public QQuickImageProvider {
public:
    ResProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override;
};

class GlyphProvider : public QQuickImageProvider {
public:
    GlyphProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override;
};
