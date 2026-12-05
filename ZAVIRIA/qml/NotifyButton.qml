import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Колокольчик в шапке: точка — есть новое; щелчок — список (свои напоминания/загрузки и уведомления Windows), «очистить».
// Новое своё уведомление ещё и всплывает тостом (toast — Toast в главном окне).
IconButton {
    id: root
    property var toast: null
    property var items: []
    property double seen: 0      // время самого нового, которое уже видели (сек Unix)
    property double newest: 0
    glyph: "bell"
    diameter: 34; iconSize: 17
    tip: qsTr("Уведомления")

    function refresh() {
        items = AppBridge.notifications(30)
        let top = 0
        for (const n of items) top = Math.max(top, n.time)
        if (root.toast && newest > 0)
            for (const n of items) if (n.own && n.time > newest) { root.toast.show(n.title, n.body); break }
        newest = Math.max(newest, top)
        if (seen === 0) seen = newest // при запуске старое не считается новым
    }
    Timer { interval: 5000; running: true; repeat: true; triggeredOnStart: true; onTriggered: root.refresh() }
    onClicked: { refresh(); seen = newest; list.open() }

    Rectangle { // точка «есть новое»
        visible: root.newest > root.seen
        width: 8; height: 8; radius: 4
        color: Theme.accent
        x: parent.width - 11; y: 7
    }

    function ago(t) {
        const s = Date.now() / 1000 - t
        if (s < 60) return qsTr("сейчас")
        if (s < 3600) return qsTr("%1 мин").arg(Math.floor(s / 60))
        if (s < 86400) return qsTr("%1 ч").arg(Math.floor(s / 3600))
        return new Date(t * 1000).toLocaleDateString(Qt.locale(), "d MMM")
    }

    Popup {
        id: list
        y: root.height + 6
        x: Math.min(0, -width + root.width)
        width: 340 * Theme.k
        height: Math.min(460 * Theme.k, col.implicitHeight + 2 * padding)
        padding: Theme.s2
        background: PopupBg {}
        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.fast } }
        exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: Theme.fast } }
        Flickable {
            anchors.fill: parent
            contentHeight: col.implicitHeight
            clip: true
            Column {
                id: col
                width: parent.width
                spacing: 2
                Item {
                    width: parent.width; height: 34 * Theme.k
                    Text { x: Theme.s2; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Уведомления"); color: Theme.ink; font.family: Theme.font; font.pixelSize: Theme.fSmall + 1; font.weight: Font.DemiBold }
                    Text { anchors { right: parent.right; rightMargin: Theme.s2; verticalCenter: parent.verticalCenter }
                           visible: root.items.length > 0; text: qsTr("очистить"); color: clr.containsMouse ? Theme.ink : Theme.inkMuted
                           font.family: Theme.font; font.pixelSize: Theme.fSmall
                           MouseArea { id: clr; anchors.fill: parent; anchors.margins: -6; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                       onClicked: { AppBridge.clearNotifications(); root.refresh() } } }
                }
                Text { visible: root.items.length === 0; x: Theme.s2; height: 40 * Theme.k; verticalAlignment: Text.AlignVCenter
                       text: qsTr("Пока пусто"); color: Theme.inkMuted; font.family: Theme.font; font.pixelSize: Theme.fSmall }
                Repeater {
                    model: root.items
                    delegate: Rectangle {
                        required property var modelData
                        width: col.width; height: txt.implicitHeight + 2 * Theme.s2
                        radius: Theme.r8
                        color: hov.hovered ? Theme.hover : "transparent"
                        HoverHandler { id: hov }
                        Column {
                            id: txt
                            x: Theme.s2; y: Theme.s2; width: parent.width - 2 * Theme.s2
                            spacing: 2
                            Item {
                                width: parent.width; height: appT.implicitHeight
                                Text { id: appT; text: modelData.own ? "ZAVIRIA" : modelData.app; color: modelData.own ? Theme.accent : Theme.inkMuted
                                       font.family: Theme.font; font.pixelSize: Theme.fTiny; font.weight: Font.DemiBold; elide: Text.ElideRight; width: parent.width - 60 }
                                Text { anchors.right: parent.right; text: root.ago(modelData.time); color: Theme.inkMuted; font.family: Theme.font; font.pixelSize: Theme.fTiny }
                            }
                            Text { width: parent.width; text: modelData.title; visible: text.length > 0; color: Theme.ink; elide: Text.ElideRight
                                   font.family: Theme.font; font.pixelSize: Theme.fSmall + 0.5; font.weight: Font.DemiBold }
                            Text { width: parent.width; text: modelData.body; visible: text.length > 0; color: Theme.inkSoft; wrapMode: Text.WordWrap
                                   maximumLineCount: 3; elide: Text.ElideRight; font.family: Theme.font; font.pixelSize: Theme.fSmall }
                        }
                    }
                }
            }
        }
    }
}
