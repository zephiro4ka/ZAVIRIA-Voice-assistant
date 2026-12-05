#pragma once

#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <atomic>

class QQmlEngine;
class QJSEngine;

// Вкладка «Процессы»: группы программ (как в диспетчере задач) и показатели слева. Собирает данные, только пока active.
class Procs : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY updated)     // [{key,title,exe,kind,memory,cpu,gpu,disk,count,canClose,processes:[…]}]
    Q_PROPERTY(QVariantList metrics READ metrics NOTIFY updated)   // [{key,title,value,sub,temp,history:[0…1]}]
    Q_PROPERTY(int processCount READ processCount NOTIFY updated)
    Q_PROPERTY(bool cleaning READ cleaning NOTIFY cleanChanged)
    Q_PROPERTY(QString cleanText READ cleanText NOTIFY cleanChanged)
public:
    explicit Procs(QObject* parent); // без значения по умолчанию: иначе QML создаёт вторую копию в обход create()
    static Procs* create(QQmlEngine*, QJSEngine*);

    bool active() const { return m_active; }
    void setActive(bool on);
    QVariantList groups() const { return m_groups; }
    QVariantList metrics() const { return m_metrics; }
    int processCount() const { return m_count; }
    bool cleaning() const { return m_cleaning; }
    QString cleanText() const { return m_cleanText; }

    Q_INVOKABLE bool endProcess(uint pid);
    Q_INVOKABLE void clean(bool deep);

signals:
    void activeChanged();
    void updated();
    void cleanChanged();

private:
    void Refresh();
    bool m_active = false;
    bool m_cleaning = false;
    QString m_cleanText;
    QVariantList m_groups, m_metrics;
    int m_count = 0;
    QTimer m_timer;
};
