import QtQuick
import Zaviria

// Главная — «капсула» (его выбор 27–28.11): крупное время, приветствие, капсула с полем и музыкой, строка погоды.
// Пошёл разговор — капсула плавно уезжает вниз, над ней — лента.
Item {
    id: root
    property real topInset: 0
    readonly property bool typing: capsule.typing
    readonly property alias capsuleItem: capsule
    readonly property bool talking: AppBridge.chat.count > 0

    // 0 — маленькое окно (~660 px высотой), 1 — во весь экран (~860)
    readonly property real sizeK: Math.max(0, Math.min(1, (height + 64 - 660) / 200))
    readonly property real capsuleW: Math.min(width - 130, (600 + 160 * sizeK) * Theme.k)

    // капсула: в покое — чуть выше середины; в разговоре — у низа
    readonly property real idleTop: Math.round((height) * 0.42 - capsule.height / 2)
    readonly property real talkTop: height - capsule.height - 64

    Column { // время и приветствие
        id: hero
        anchors.horizontalCenter: parent.horizontalCenter
        y: capsule.y - height - Theme.s3
        spacing: 0
        opacity: !root.talking || AppBridge.captionLive ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.normal } }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: AppBridge.clock
            font.family: Theme.fontHero
            font.pixelSize: Theme.fHero
            font.weight: Font.Black
            color: Theme.ink
            visible: !root.talking
        }
        Text {
            id: caption
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(implicitWidth, root.width - 80)
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            text: AppBridge.caption
            font.family: Theme.font
            font.pixelSize: Theme.fBody
            color: AppBridge.captionLive ? Theme.ink : Theme.inkSoft
            Behavior on color { ColorAnimation { duration: Theme.normal } }
        }
    }

    ChatView {
        id: chat
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(root.capsuleW, 780 * Theme.k)
        y: Theme.s3
        height: Math.max(0, capsule.y - y - Theme.s3 - caption.height - Theme.s2)
        opacity: root.talking ? 1 : 0
        visible: opacity > 0.01
        Behavior on opacity { NumberAnimation { duration: Theme.large; easing.type: Theme.ease } }
    }

    Capsule {
        id: capsule
        width: root.capsuleW
        anchors.horizontalCenter: parent.horizontalCenter
        y: root.talking ? root.talkTop : root.idleTop
        Behavior on y { NumberAnimation { duration: Theme.large; easing.type: Easing.InOutCubic } }
    }

    WeatherLine {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: capsule.bottom
        anchors.topMargin: Theme.s3
        width: root.capsuleW
        opacity: root.talking ? 0 : 1
        visible: opacity > 0.01 && AppBridge.weatherReady
        Behavior on opacity { NumberAnimation { duration: Theme.normal } }
    }
}
