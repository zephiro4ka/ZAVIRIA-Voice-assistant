#pragma once
// Лента разговора для QML: копия Chat::Snapshot(), обновляется по Chat::Version() (без пересоздания всей модели).

#include <QAbstractListModel>
#include <QString>
#include <vector>

class ChatModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Roles { RoleRole = Qt::UserRole + 1, TextRole };
    using QAbstractListModel::QAbstractListModel;
    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return static_cast<int>(m_items.size()); }
    void Sync(); // из потока интерфейса, раз в тик

signals:
    void countChanged();
    void lastTextChanged(); // дописывается последний ответ — QML прокручивает вниз

private:
    struct Item { int role; QString text; };
    std::vector<Item> m_items;
    unsigned m_version = ~0u;
};
