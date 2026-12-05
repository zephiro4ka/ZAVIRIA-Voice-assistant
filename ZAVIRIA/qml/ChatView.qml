import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Лента разговора: свои сообщения — справа мягким пузырём, ответы Ави — слева текстом; новое проявляется и подъезжает снизу.
// Пока Ави думает — три прыгающие точки. Новое сообщение или дописывается ответ — прокрутка вниз.
Item {
    id: root

    AbstractButton { // «+ новый разговор»
        id: fresh
        anchors.right: parent.right
        anchors.top: parent.top
        height: 30 * Theme.k
        width: label.implicitWidth + Theme.s4
        hoverEnabled: true
        onClicked: AppBridge.newChat()
        background: Rectangle { radius: Theme.r8; color: fresh.hovered ? Theme.hover : "transparent" }
        contentItem: Text {
            id: label
            text: qsTr("+ новый разговор")
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.family: Theme.font; font.pixelSize: Theme.fSmall; font.weight: Font.DemiBold
            color: fresh.hovered ? Theme.ink : Theme.inkSoft
        }
    }

    ListView {
        id: list
        SmoothWheel { flick: list }
        anchors { left: parent.left; right: parent.right; top: fresh.bottom; bottom: parent.bottom; topMargin: Theme.s1 }
        clip: true
        spacing: Theme.s3
        model: AppBridge.chat
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        footer: Item {
            width: list.width
            height: thinking ? 30 : 4
            readonly property bool thinking: AppBridge.thinking
            Row {
                visible: parent.thinking
                x: Theme.s4; y: 12
                spacing: 8
                Repeater {
                    model: 3
                    delegate: Rectangle {
                        required property int index
                        width: 7; height: 7; radius: 3.5
                        color: Theme.inkMuted
                        SequentialAnimation on y {
                            running: !Theme.reduceMotion && AppBridge.thinking
                            loops: Animation.Infinite
                            PauseAnimation { duration: index * 130 }
                            NumberAnimation { from: 0; to: -4; duration: 220; easing.type: Easing.OutQuad }
                            NumberAnimation { from: -4; to: 0; duration: 220; easing.type: Easing.InQuad }
                            PauseAnimation { duration: (2 - index) * 130 + 200 }
                        }
                    }
                }
            }
        }

        delegate: Item {
            id: msg
            required property int role   // 0 — ты, 1 — Ави, 2 — система
            required property string text
            required property int index
            width: list.width
            height: bubble.height
            readonly property bool mine: role === 0

            opacity: 0
            Component.onCompleted: appear.start()
            ParallelAnimation {
                id: appear
                NumberAnimation { target: msg; property: "opacity"; to: 1; duration: Theme.large; easing.type: Theme.ease }
                NumberAnimation { target: shift; property: "y"; from: Theme.reduceMotion ? 0 : 14; to: 0; duration: Theme.large; easing.type: Theme.ease }
            }
            transform: Translate { id: shift }

            Rectangle {
                id: bubble
                anchors.right: msg.mine ? parent.right : undefined
                anchors.left: msg.mine ? undefined : parent.left
                width: Math.min(body.implicitWidth + (msg.mine ? Theme.s4 * 2 : Theme.s4), list.width * (msg.mine ? 0.78 : 0.92))
                height: body.implicitHeight + (msg.mine ? Theme.s3 * 2 - 4 : Theme.s2)
                radius: Theme.r16
                color: msg.mine ? Theme.userBubble : "transparent"
                TextEdit { // можно выделить и скопировать
                    id: body
                    anchors.fill: parent
                    anchors.leftMargin: msg.mine ? Theme.s4 : Theme.s2
                    anchors.rightMargin: msg.mine ? Theme.s4 : Theme.s2
                    anchors.topMargin: msg.mine ? Theme.s3 - 2 : Theme.s1
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText
                    text: msg.text
                    font.family: Theme.font
                    font.pixelSize: Theme.fBody
                    color: msg.role === 2 ? Theme.inkSoft : Theme.ink
                    selectionColor: Qt.alpha(Theme.accent, 0.35)
                    selectedTextColor: Theme.ink
                }
            }
        }

        function toEnd() { Qt.callLater(() => list.positionViewAtEnd()) }
        onCountChanged: toEnd()
        Connections { target: AppBridge.chat; function onLastTextChanged() { list.toEnd() } }
    }
}
