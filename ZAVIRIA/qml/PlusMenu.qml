import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Меню «+» (правила аудита 28.11): один фон меню, мягкая тень, скругление 12, зазор 6 от поля, поля 8.
// «прошлые чаты» раскрываются в этом же меню списком.
Popup {
    id: root
    property bool showChats: false
    padding: Theme.s2
    width: 280 * Theme.k
    modal: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
    onAboutToShow: { showChats = false; AppBridge.refreshPastChats() }

    enter: Transition {
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.fast }
        NumberAnimation { property: "scale"; from: 0.97; to: 1; duration: Theme.fast; easing.type: Theme.ease }
    }
    exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: Theme.fast } }

    background: Item {
        Rectangle { // тень
            anchors.fill: parent
            anchors.topMargin: 4
            anchors.margins: -2
            radius: Theme.r12 + 2
            color: Theme.shadow
            opacity: 0.5
        }
        Rectangle {
            anchors.fill: parent
            radius: Theme.r12
            color: Theme.popup
            border.width: 1
            border.color: Theme.line
        }
    }

    component Item_: AbstractButton {
        id: item
        property string glyph
        property bool checked_: false
        width: parent ? parent.width : 0
        height: 36 * Theme.k
        hoverEnabled: true
        background: Rectangle {
            radius: Theme.r8
            color: item.pressed ? Theme.press : item.hovered || item.visualFocus ? Theme.hover : "transparent"
            Behavior on color { ColorAnimation { duration: Theme.fast } }
        }
        contentItem: Item {
            Icon { id: ic; x: Theme.s2; anchors.verticalCenter: parent.verticalCenter; name: item.glyph; size: 16 * Theme.k; color: Theme.inkSoft }
            Text {
                anchors.left: ic.right; anchors.leftMargin: Theme.s3
                anchors.right: tick.left; anchors.rightMargin: Theme.s2
                anchors.verticalCenter: parent.verticalCenter
                elide: Text.ElideRight
                text: item.text
                font.family: Theme.font; font.pixelSize: Theme.fSmall + 0.5
                color: Theme.ink
            }
            Icon { id: tick; anchors.right: parent.right; anchors.rightMargin: Theme.s2; anchors.verticalCenter: parent.verticalCenter
                   name: "check"; size: 16 * Theme.k; color: Theme.accent; visible: item.checked_ }
        }
    }

    contentItem: Column {
        spacing: 2
        Item_ { text: qsTr("новый чат"); glyph: "chat"; onClicked: { AppBridge.newChat(); root.close() } }
        Item_ { text: qsTr("прошлые чаты"); glyph: "history"; checked_: root.showChats; onClicked: root.showChats = !root.showChats }
        Column {
            width: parent.width
            visible: root.showChats
            spacing: 0
            Text {
                visible: AppBridge.pastChats.length === 0
                width: parent.width; padding: Theme.s2
                text: qsTr("пока пусто")
                font.family: Theme.font; font.pixelSize: Theme.fSmall
                color: Theme.inkMuted
            }
            ListView {
                width: parent.width
                height: Math.min(contentHeight, 220 * Theme.k)
                clip: true
                model: AppBridge.pastChats
                boundsBehavior: Flickable.StopAtBounds
                delegate: AbstractButton {
                    id: row
                    required property var modelData
                    width: ListView.view.width
                    height: 40 * Theme.k
                    hoverEnabled: true
                    onClicked: { AppBridge.openChat(modelData.id); root.close() }
                    background: Rectangle { radius: Theme.r8; color: row.hovered ? Theme.hover : "transparent" }
                    contentItem: Item {
                        Column {
                            x: Theme.s2 + 28 * Theme.k
                            anchors.right: del.left
                            anchors.verticalCenter: parent.verticalCenter
                            Text { width: parent.width; elide: Text.ElideRight; text: row.modelData.title || qsTr("без названия")
                                   font.family: Theme.font; font.pixelSize: Theme.fSmall; color: row.modelData.current ? Theme.accent : Theme.ink }
                            Text { text: row.modelData.when + " · " + row.modelData.messages
                                   font.family: Theme.font; font.pixelSize: Theme.fTiny - 1; color: Theme.inkMuted }
                        }
                        IconButton {
                            id: del
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            glyph: "trash"; diameter: 26 * Theme.k
                            opacity: row.hovered || hovered ? 1 : 0
                            tip: qsTr("удалить")
                            onClicked: AppBridge.removeChat(row.modelData.id)
                        }
                    }
                }
            }
        }
        Item_ { text: qsTr("слушать всегда"); glyph: "ear"; checked_: AppBridge.wakeWord; onClicked: { AppBridge.wakeWord = !AppBridge.wakeWord; root.close() } }
        Item_ { text: qsTr("что ты умеешь?"); glyph: "spark"; onClicked: { AppBridge.submit("что ты умеешь?"); root.close() } }
    }
}
