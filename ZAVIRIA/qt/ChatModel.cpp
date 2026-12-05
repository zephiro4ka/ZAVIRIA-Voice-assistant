#include "ChatModel.h"

#include "State.h"

int ChatModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QVariant ChatModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= count()) return {};
    const Item& it = m_items[static_cast<size_t>(index.row())];
    if (role == RoleRole) return it.role;
    if (role == TextRole) return it.text;
    return {};
}

QHash<int, QByteArray> ChatModel::roleNames() const { return { { RoleRole, "role" }, { TextRole, "text" } }; }

void ChatModel::Sync() {
    const unsigned version = Chat::Version();
    if (version == m_version) return;
    m_version = version;
    const auto snap = Chat::Snapshot();
    std::vector<Item> fresh;
    fresh.reserve(snap.size());
    for (const ChatMessage& m : snap) fresh.push_back({ static_cast<int>(m.role), QString::fromStdString(m.text) });

    // общий префикс не трогаем: так QML не пересоздаёт пузыри и не теряет прокрутку
    size_t same = 0;
    while (same < fresh.size() && same < m_items.size() && fresh[same].role == m_items[same].role && fresh[same].text == m_items[same].text) ++same;
    if (same == fresh.size() && same == m_items.size()) return;
    if (same < m_items.size()) {
        // меняется только последний пузырь (ответ дописывается) — dataChanged вместо удаления
        if (fresh.size() == m_items.size() && same + 1 == m_items.size() && fresh[same].role == m_items[same].role) {
            m_items[same] = fresh[same];
            const QModelIndex i = index(static_cast<int>(same));
            emit dataChanged(i, i, { TextRole });
            emit lastTextChanged();
            return;
        }
        beginRemoveRows({}, static_cast<int>(same), static_cast<int>(m_items.size()) - 1);
        m_items.resize(same);
        endRemoveRows();
    }
    if (fresh.size() > same) {
        beginInsertRows({}, static_cast<int>(same), static_cast<int>(fresh.size()) - 1);
        for (size_t i = same; i < fresh.size(); ++i) m_items.push_back(fresh[i]);
        endInsertRows();
    }
    emit countChanged();
    emit lastTextChanged();
}
