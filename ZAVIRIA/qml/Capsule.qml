import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// «Капсула»: матовое стекло (радиус 20) — строка поля 48 px («+», текст, микрофон / отправить / стоп),
// под чертой — строка музыки 40 px, только когда что-то играет (обложка, название, кто играет, столбики, ⏮ ▶ ⏭).
Rectangle {
    id: root
    readonly property bool typing: input.activeFocus
    readonly property real inputH: 48 * Theme.k
    readonly property real mediaH: 40 * Theme.k
    property real media: AppBridge.mediaPresent ? 1 : 0
    Behavior on media { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }

    height: inputH + mediaH * media
    radius: Theme.r20
    color: Theme.glass
    border.width: 1
    border.color: typing ? Qt.alpha(Theme.accent, 0.45) : Theme.glassEdge
    Behavior on border.color { ColorAnimation { duration: Theme.fast } }
    clip: true

    Rectangle { // нижняя кромка темнее — стекло читается объёмом, а не рамкой
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: root.radius; rightMargin: root.radius }
        height: 1
        color: Theme.glassEdgeLow
    }

    // ---------------------------------------------------------------- строка поля
    Item {
        id: inputRow
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: root.inputH

        IconButton {
            id: plus
            anchors.left: parent.left
            anchors.leftMargin: 11
            anchors.verticalCenter: parent.verticalCenter
            glyph: "plus"
            diameter: 30 * Theme.k
            tip: qsTr("ещё: новый чат, прошлые чаты, слушать всегда")
            onClicked: menu.opened ? menu.close() : menu.open()
        }

        Rectangle { // прикреплённый файл или картинка — уйдёт вместе с вопросом
            id: chip
            anchors.left: plus.right
            anchors.leftMargin: Theme.s2
            anchors.verticalCenter: parent.verticalCenter
            visible: AppBridge.attachmentName.length > 0
            width: visible ? Math.min(chipRow.implicitWidth + Theme.s2 * 2, 200 * Theme.k) : 0
            height: 28 * Theme.k
            radius: height / 2
            color: Theme.accentSoft
            Row {
                id: chipRow
                anchors.verticalCenter: parent.verticalCenter
                x: Theme.s2
                spacing: Theme.s1
                Icon { anchors.verticalCenter: parent.verticalCenter; name: "clip"; size: 14 * Theme.k; color: Theme.ink }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(implicitWidth, 130 * Theme.k)
                    elide: Text.ElideMiddle
                    text: AppBridge.attachmentName
                    font.family: Theme.font; font.pixelSize: Theme.fSmall
                    color: Theme.ink
                }
                IconButton {
                    anchors.verticalCenter: parent.verticalCenter
                    glyph: "close"; diameter: 20 * Theme.k
                    tip: qsTr("убрать")
                    onClicked: AppBridge.clearAttachment()
                }
            }
        }

        TextField {
            id: input
            anchors.left: chip.visible ? chip.right : plus.right
            anchors.leftMargin: Theme.s2
            anchors.right: ear.left
            anchors.rightMargin: Theme.s2
            anchors.verticalCenter: parent.verticalCenter
            background: null
            color: Theme.ink
            selectionColor: Qt.alpha(Theme.accent, 0.35)
            selectedTextColor: Theme.ink
            placeholderTextColor: Theme.inkFaint
            placeholderText: chip.visible ? qsTr("Спроси про вложение…") : qsTr("Напиши или скажи «%1…»").arg(AppBridge.assistantName)
            font.family: Theme.font
            font.pixelSize: (15 + root.parent.sizeK) * Theme.k
            leftPadding: 0; rightPadding: 0
            Keys.onReturnPressed: send()
            Keys.onEnterPressed: send()
            Keys.onEscapePressed: focus = false
            Keys.onPressed: (e) => { if (e.matches(StandardKey.Paste) && AppBridge.pasteImage()) e.accepted = true }
            function send() {
                if (text.trim().length === 0 && !chip.visible) return
                AppBridge.submit(text)
                text = ""
            }
        }

        IconButton { // слушать всегда: включено — значок цвета акцента и мягкий круг
            id: ear
            anchors.right: attach.left
            anchors.verticalCenter: parent.verticalCenter
            glyph: "ear"
            diameter: 30 * Theme.k
            iconColor: AppBridge.wakeWord ? Theme.accent : (hovered ? Theme.ink : Theme.inkSoft)
            tip: AppBridge.wakeWord ? qsTr("слушаю всегда — выключить") : qsTr("слушать всегда")
            onClicked: AppBridge.wakeWord = !AppBridge.wakeWord
            Rectangle {
                anchors.fill: parent
                radius: width / 2
                color: Theme.accentSoft
                opacity: AppBridge.wakeWord ? 1 : 0
                z: -1
                Behavior on opacity { NumberAnimation { duration: Theme.fast } }
            }
        }

        IconButton { // файл, картинка или снимок экрана
            id: attach
            anchors.right: mic.left
            anchors.rightMargin: Theme.s1
            anchors.verticalCenter: parent.verticalCenter
            glyph: "clip"
            diameter: 30 * Theme.k
            tip: qsTr("прикрепить файл или картинку (Ctrl+V — из буфера)")
            onClicked: attachMenu.opened ? attachMenu.close() : attachMenu.open()
            Menu {
                id: attachMenu
                y: -height - Theme.s2
                padding: Theme.s2
                background: Rectangle { implicitWidth: 220 * Theme.k; radius: Theme.r12; color: Theme.popup; border.width: 1; border.color: Theme.line }
                delegate: MenuItem {
                    id: mi
                    implicitHeight: 36 * Theme.k
                    background: Rectangle { radius: Theme.r8; color: mi.highlighted ? Theme.hover : "transparent" }
                    contentItem: Text {
                        leftPadding: Theme.s2
                        text: mi.text
                        verticalAlignment: Text.AlignVCenter
                        font.family: Theme.font; font.pixelSize: Theme.fSmall + 0.5
                        color: Theme.ink
                    }
                }
                Action { text: qsTr("файл или картинка…"); onTriggered: AppBridge.pickAttachment(false) }
                Action { text: qsTr("папка…"); onTriggered: AppBridge.pickAttachment(true) }
                Action { text: qsTr("снимок экрана"); onTriggered: AppBridge.attachScreenshot() }
            }
        }

        Item { // микрофон: есть текст — отправить, идёт ответ — «стоп»
            id: mic
            anchors.right: parent.right
            anchors.rightMargin: 11
            anchors.verticalCenter: parent.verticalCenter
            width: 32 * Theme.k; height: width
            readonly property bool hasText: input.text.trim().length > 0 || chip.visible
            readonly property string mode: AppBridge.busy ? "stop" : hasText ? "send" : "mic"

            Rectangle { // волна, пока Ави слушает
                anchors.centerIn: parent
                width: parent.width; height: width; radius: width / 2
                color: "transparent"
                border.width: 1.5
                border.color: Theme.accent
                visible: AppBridge.listening && !Theme.reduceMotion
                SequentialAnimation on scale {
                    running: AppBridge.listening && !Theme.reduceMotion
                    loops: Animation.Infinite
                    NumberAnimation { from: 1.0; to: 1.45; duration: 830; easing.type: Easing.OutCubic }
                }
                SequentialAnimation on opacity {
                    running: AppBridge.listening && !Theme.reduceMotion
                    loops: Animation.Infinite
                    NumberAnimation { from: 0.6; to: 0; duration: 830; easing.type: Easing.OutCubic }
                }
            }
            IconButton {
                anchors.fill: parent
                glyph: mic.mode
                filled: true
                iconSize: parent.width * 0.45
                tip: mic.mode === "stop" ? qsTr("остановить") : mic.mode === "send" ? qsTr("отправить") : qsTr("говорить голосом (пробел)")
                onClicked: {
                    if (mic.mode === "send") input.send()
                    else if (mic.mode === "stop") AppBridge.interrupt()
                    else AppBridge.toggleListening()
                }
            }
        }
    }

    // ---------------------------------------------------------------- строка музыки
    Item {
        anchors { left: parent.left; right: parent.right; top: inputRow.bottom }
        height: root.mediaH
        opacity: Math.max(0, (root.media - 0.4) / 0.6)
        visible: opacity > 0

        Rectangle {
            anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: Theme.s4; rightMargin: Theme.s4 }
            height: 1
            color: Theme.line
        }

        Rectangle { // обложка
            id: cover
            anchors.left: parent.left
            anchors.leftMargin: 14
            anchors.verticalCenter: parent.verticalCenter
            width: 26 * Theme.k; height: width
            radius: 6
            color: AppBridge.coverTint.valid ? AppBridge.coverTint : Theme.hover
            clip: true
            Image {
                anchors.fill: parent
                source: AppBridge.coverSource
                sourceSize: Qt.size(64, 64)
                fillMode: Image.PreserveAspectCrop
                visible: source != ""
                smooth: true
                layer.enabled: true
            }
            Icon { anchors.centerIn: parent; name: "play"; size: 12; color: Theme.inkMuted; visible: AppBridge.coverSource === "" }
        }

        Column {
            anchors.left: cover.right
            anchors.leftMargin: Theme.s3 - 2
            anchors.right: bars.left
            anchors.rightMargin: Theme.s3
            anchors.verticalCenter: parent.verticalCenter
            spacing: 0
            Text {
                width: parent.width
                elide: Text.ElideRight
                text: AppBridge.mediaTitle
                font.family: Theme.font
                font.pixelSize: Theme.fSmall
                font.weight: Font.DemiBold
                color: Theme.ink
            }
            Text {
                width: parent.width
                elide: Text.ElideRight
                text: AppBridge.mediaArtist
                visible: text.length > 0
                font.family: Theme.font
                font.pixelSize: Theme.fTiny
                color: Theme.inkMuted
            }
        }

        Row { // столбики по звуку
            id: bars
            anchors.right: controls.left
            anchors.rightMargin: Theme.s3
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            height: 18
            Repeater {
                model: 20
                delegate: Rectangle {
                    required property int index
                    readonly property real v: AppBridge.spectrum.length > index ? AppBridge.spectrum[index] : 0.1
                    anchors.bottom: parent.bottom
                    width: 2.5; radius: 1.25
                    height: Math.max(2.5, 18 * v)
                    color: AppBridge.mediaPlaying ? Theme.inkSoft : Theme.inkMuted
                    Behavior on height { NumberAnimation { duration: 90 } }
                }
            }
        }

        Row {
            id: controls
            anchors.right: parent.right
            anchors.rightMargin: Theme.s2 + 4
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            IconButton { glyph: "prev"; diameter: 28 * Theme.k; iconSize: 15 * Theme.k; tip: qsTr("назад"); onClicked: AppBridge.mediaControl(2) }
            IconButton {
                glyph: AppBridge.mediaPlaying ? "pause" : "play"
                diameter: 28 * Theme.k; iconSize: 15 * Theme.k
                filled: true
                tip: AppBridge.mediaPlaying ? qsTr("пауза") : qsTr("играть")
                onClicked: AppBridge.mediaControl(0)
            }
            IconButton { glyph: "next"; diameter: 28 * Theme.k; iconSize: 15 * Theme.k; tip: qsTr("дальше"); onClicked: AppBridge.mediaControl(1) }
        }
    }

    PlusMenu {
        id: menu
        x: plus.x
        y: root.height + 6
    }
}
