import QtQuick
import Zaviria

// Всплывашка внизу окна: show(заголовок, текст) — сама уходит через 5 с;
// ask(вопрос, onYes, «да», «нет») — с кнопками, ждёт ответа.
Item {
    id: root
    property string title
    property string body
    property var onYes: null
    property string yesText
    property string noText
    property bool shown: false

    function show(t, b) { title = t; body = b || ""; onYes = null; shown = true; hide.restart() }
    function ask(text, yes, yesLabel, noLabel) { title = text; body = ""; onYes = yes; yesText = yesLabel || qsTr("Да"); noText = noLabel || qsTr("Нет"); shown = true; hide.stop() }
    Timer { id: hide; interval: 5000; onTriggered: root.shown = false }

    width: Math.min(460 * Theme.k, parent ? parent.width - 40 : 460)
    height: plate.height
    visible: opacity > 0.01
    opacity: shown ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.normal } }
    transform: Translate { y: root.shown ? 0 : 24; Behavior on y { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } } }

    Rectangle {
        id: plate
        width: parent.width
        height: Math.max(52 * Theme.k, row.implicitHeight + 2 * Theme.s3)
        radius: Theme.r16
        color: Theme.popup
        border.width: 1; border.color: Theme.line
        HoverHandler { onHoveredChanged: if (root.onYes === null) { if (hovered) hide.stop(); else hide.restart() } }
        Row {
            id: row
            x: Theme.s4; anchors.verticalCenter: parent.verticalCenter
            width: parent.width - 2 * Theme.s4
            spacing: Theme.s3
            Column {
                width: parent.width - (btns.visible ? btns.width + Theme.s3 : 0)
                anchors.verticalCenter: parent.verticalCenter
                Text { width: parent.width; text: root.title; color: Theme.ink; wrapMode: Text.WordWrap; font.family: Theme.font; font.pixelSize: Theme.fSmall + 1; font.weight: Font.DemiBold }
                Text { width: parent.width; text: root.body; visible: text.length > 0; color: Theme.inkSoft; wrapMode: Text.WordWrap; maximumLineCount: 2; elide: Text.ElideRight
                       font.family: Theme.font; font.pixelSize: Theme.fSmall }
            }
            Row {
                id: btns
                visible: root.onYes !== null
                spacing: Theme.s2
                anchors.verticalCenter: parent.verticalCenter
                ZButton { text: root.noText; onClicked: root.shown = false }
                ZButton { primary: true; text: root.yesText; onClicked: { const f = root.onYes; root.shown = false; if (f) f() } }
            }
        }
    }
}
