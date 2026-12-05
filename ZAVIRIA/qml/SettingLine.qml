import QtQuick
import Zaviria

// Одна настройка из SettingsData: строка + управление; скрыта, если её условие show не выполнено.
SettingRow {
    id: root
    property var d: ({})
    property var rows: []
    signal openPage(string id)
    width: parent ? parent.width : 0
    visible: { Prefs.rev; if (!d.show) return true; const src = rows.find(r => r.id === d.show[0])
               return String(Prefs.get(d.show[0], src && src.def !== undefined ? src.def : "")) === String(d.show[1]) }
    height: visible ? implicitHeight : 0
    title: d.t || ""
    hint: d.h || ""
    wide: d.wide === true
    link: d.k === "page"
    onClicked: if (d.k === "page") openPage(d.page)
    SettingControl { d: root.d; wideWidth: root.width - 2 * root.pad; visible: root.d.k !== "page" }
}
