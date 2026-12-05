import QtQuick
import Zaviria

// Заставка при запуске: знак проявляется из глубины, по кругу прочерчивается кольцо, ZAVIRIA — по буквам,
// внизу — полоска настоящей загрузки (слух → голос → нейросеть) и этап словами. Уходит, когда ядро готово.
Rectangle {
    id: root
    color: Theme.bg
    opacity: 1
    visible: opacity > 0
    property real t: 0        // секунды с начала
    readonly property bool done: AppBridge.loaded || shotMode

    // клики не проходят на главную под заставкой
    MouseArea { anchors.fill: parent; hoverEnabled: true; enabled: root.visible }

    FrameAnimation { running: root.visible; onTriggered: root.t += frameTime }

    function ease(x) { x = Math.max(0, Math.min(1, x)); return x * x * x * (x * (x * 6 - 15) + 10) } // smootherstep

    Item {
        id: stage
        anchors.centerIn: parent
        anchors.verticalCenterOffset: -30
        width: 260; height: 260
        readonly property real appear: Theme.reduceMotion ? 1 : root.ease(root.t / 0.9)

        Canvas { // кольцо-орбита вокруг знака
            id: ring
            anchors.fill: parent
            property real p: Theme.reduceMotion ? 1 : root.ease((root.t - 0.35) / 1.2)
            property color c: Theme.accent
            onPChanged: requestPaint()
            onCChanged: requestPaint()
            onPaint: {
                const g = getContext("2d")
                g.reset()
                const cx = width / 2, cy = height / 2
                g.save()
                g.translate(cx, cy)
                g.rotate(-22 * Math.PI / 180)
                g.scale(1, 0.34)
                g.lineWidth = 2.2
                g.strokeStyle = Qt.rgba(c.r, c.g, c.b, 0.85)
                g.beginPath()
                g.arc(0, 0, 118, -Math.PI / 2, -Math.PI / 2 + Math.PI * 2 * p, false)
                g.stroke()
                g.restore()
            }
        }

        Image {
            id: logo
            anchors.centerIn: parent
            source: "qrc:/img/logo.png"
            width: 150; height: 150
            sourceSize: Qt.size(300, 300)
            smooth: true
            mipmap: true
            opacity: stage.appear
            scale: 0.82 + 0.18 * stage.appear + (Theme.reduceMotion ? 0 : 0.015 * Math.sin(root.t * 2.2) * stage.appear)
        }
    }

    Row { // ZAVIRIA по буквам
        id: word
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: stage.bottom
        anchors.topMargin: -Theme.s4
        spacing: 6
        Repeater {
            model: ["Z", "A", "V", "I", "R", "I", "A"]
            delegate: Text {
                required property string modelData
                required property int index
                readonly property real a: Theme.reduceMotion ? 1 : root.ease((root.t - 1.1 - index * 0.07) / 0.45)
                text: modelData
                font.family: Theme.fontHero
                font.pixelSize: 26
                font.weight: Font.Black
                color: Theme.ink
                opacity: a
                transform: Translate { y: (1 - a) * 14 }
            }
        }
    }

    Column {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: word.bottom
        anchors.topMargin: Theme.s8
        spacing: Theme.s3
        opacity: root.ease((root.t - 0.2) / 0.5)

        Rectangle { // полоска загрузки
            width: 220; height: 4; radius: 2
            color: Theme.line
            Rectangle {
                width: parent.width * AppBridge.loadProgress
                height: parent.height; radius: 2
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Qt.lighter(Theme.accent, 1.25) }
                    GradientStop { position: 1; color: Theme.accent }
                }
                Behavior on width { NumberAnimation { duration: Theme.large; easing.type: Theme.ease } }
            }
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: AppBridge.loadStage
            font.family: Theme.font
            font.pixelSize: Theme.fSmall
            color: Theme.inkMuted
        }
    }

    states: State {
        name: "gone"; when: root.done && root.t > (shotMode ? 0 : 3.6)
        PropertyChanges { root.opacity: 0 }
    }
    transitions: Transition {
        to: "gone"
        NumberAnimation { property: "opacity"; duration: Theme.reduceMotion ? 0 : 500; easing.type: Easing.InOutCubic }
    }
}
