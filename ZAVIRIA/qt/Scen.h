#pragma once

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include "../app/Scenarios.h"

class QQmlEngine;
class QJSEngine;

// Вкладка «Сценарии»: список сценариев и блоки выбранного (холст). Правки копятся до save(); undo — по снимкам.
class Scen : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantList scenarios READ scenarios NOTIFY changed)   // [{name, enabled, steps}]
    Q_PROPERTY(int current READ current WRITE select NOTIFY changed)
    Q_PROPERTY(QVariantList blocks READ blocks NOTIFY changed)         // [{id, step, x, y, text, extra, number, position, monitor, title, ports:[[id…]…]}]
    Q_PROPERTY(bool dirty READ dirty NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(int monitors READ monitors CONSTANT)
public:
    explicit Scen(QObject* parent); // без значения по умолчанию: иначе QML создаёт вторую копию в обход create()
    static Scen* create(QQmlEngine*, QJSEngine*);
    static Scen* instance();
    static void Add(const Scenarios::Scenario& scenario); // из любого потока (ScenarioMaker)

    QVariantList scenarios() const;
    int current() const { return m_current; }
    void select(int index);
    QVariantList blocks() const;
    bool dirty() const { return m_dirty; }
    bool canUndo() const { return !m_undo.empty(); }
    int monitors() const;

    Q_INVOKABLE void reload();
    Q_INVOKABLE void createScenario();
    Q_INVOKABLE void removeScenario(int index);
    Q_INVOKABLE void rename(const QString& name);
    Q_INVOKABLE void setEnabled(int index, bool on);
    Q_INVOKABLE int addBlock(int step, double x, double y, int fromId, int port); // fromId ≥ 0 — вставить после него в цепочку
    Q_INVOKABLE void moveBlock(int id, double x, double y, bool record);
    Q_INVOKABLE void setField(int id, const QString& key, const QVariant& value);
    Q_INVOKABLE void removeBlock(int id);
    Q_INVOKABLE int duplicate(int id);
    Q_INVOKABLE void link(int from, int port, int to);
    Q_INVOKABLE void unlink(int from, int port, int to);
    Q_INVOKABLE void tidy();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void save();
    Q_INVOKABLE void test();
    Q_INVOKABLE void testStep(int id);
    Q_INVOKABLE QString stepName(int step) const;

signals:
    void changed();
    void added(); // голосом собран новый сценарий — показать вкладку

private:
    Scenarios::Scenario* Cur();
    Scenarios::Block* Find(int id);
    void Snapshot();
    void Touch();
    void TakeAdded();
    std::vector<Scenarios::Scenario> m_list;
    std::vector<std::pair<std::vector<Scenarios::Scenario>, int>> m_undo;
    int m_current = 0;
    bool m_dirty = false;
};
