#pragma once

#include <QObject>
#include <QQuickImageProvider>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

// Редактор кругового меню: дерево pie.json как {kind, name, target, items:[…]}; каждое изменение сразу сохраняется.
class PieEd : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantMap root READ root NOTIFY changed)
public:
    explicit PieEd(QObject* parent); // без значения по умолчанию: иначе QML создаёт вторую копию в обход create()
    static PieEd* create(QQmlEngine*, QJSEngine*);

    QVariantMap root() const { return m_root; }
    Q_INVOKABLE void setRoot(const QVariantMap& root);
    Q_INVOKABLE QStringList apps() const;       // программы из «Пуска»
    Q_INVOKABLE void preview();
    Q_INVOKABLE QString pickFile() const;      // окно «Открыть» Windows; пусто — отменили                 // показать меню у курсора

signals:
    void changed();

private:
    QVariantMap m_root;
};

// image://pieicon/<kind>/<target>/<name> (части в percent-encoding) — настоящий значок программы или файла
class PieIconProvider : public QQuickImageProvider {
public:
    PieIconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString& id, QSize* size, const QSize& requested) override;
};
