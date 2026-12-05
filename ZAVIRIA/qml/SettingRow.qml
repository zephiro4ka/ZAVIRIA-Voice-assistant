import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Строка настройки: монохромный значок в стеклянном кружке, название 15, пояснение 13, управление справа
// с одним правым отступом у всех строк. wide — управление под текстом на всю ширину (модели, цвета, аккаунт).
// Щелчок по строке: переключатель — переключить, ссылка на страницу — открыть (clicked).
Item {
    id: root
    property string title
    property string hint
    property string glyphTitle: title
    property bool wide: false
    property bool link: false          // справа стрелка, вся строка — кнопка
    property bool compact: false       // короткая строка 44 (виджеты): без пояснения
    property bool glow: false          // подсветка после «где эта настройка?»
    default property alias control: slot.data
    readonly property real ctrlW: slot.childrenRect.width
    signal clicked()

    readonly property var glyph: Prefs.glyph(glyphTitle)
    readonly property real pad: Theme.s4
    readonly property real linkW: link ? 24 * Theme.k + Theme.s2 : 0
    readonly property real textRight: width - pad - linkW - (wide || ctrlW <= 0 ? 0 : ctrlW + Theme.s4)
    implicitHeight: wide ? head.height + slot.childrenRect.height + Theme.s3 + pad : Math.max(compact ? 44 * Theme.k : 60 * Theme.k, slot.childrenRect.height + 2 * Theme.s3)

    Rectangle {
        anchors.fill: parent
        radius: Theme.r12
        color: root.glow ? Qt.alpha("#FF9830", 0.14) : hover.hovered ? Theme.hover : "transparent"
        Behavior on color { ColorAnimation { duration: Theme.normal } }
    }
    HoverHandler { id: hover }
    TapHandler { enabled: root.link; onTapped: root.clicked() }

    Item {
        id: head
        width: parent.width
        height: root.wide ? 60 * Theme.k : root.height
        Rectangle {
            id: badge
            x: root.pad; anchors.verticalCenter: parent.verticalCenter
            width: (root.compact ? 28 : 36) * Theme.k; height: width; radius: width / 2
            // цветной значок: кружок в тон значка, под мышкой — ярче и с мягким ореолом
            readonly property color tone: root.glyph.tone || Theme.ava
            color: Qt.alpha(tone, hover.hovered ? 0.26 : (Theme.light ? 0.14 : 0.17))
            border.width: 1; border.color: Qt.alpha(tone, hover.hovered ? 0.5 : 0.22)
            Behavior on color { ColorAnimation { duration: Theme.normal } }
            Rectangle { anchors.fill: parent; anchors.margins: -5; radius: width / 2; z: -1; color: "transparent"
                        border.width: 5; border.color: Qt.alpha(badge.tone, 0.12); opacity: hover.hovered ? 1 : 0
                        Behavior on opacity { NumberAnimation { duration: Theme.normal } } }
            Image { anchors.centerIn: parent; source: root.glyph.src; width: parent.width * 0.56; height: width; sourceSize: Qt.size(width * 2, height * 2); smooth: true
                    scale: hover.hovered ? 1.08 : 1; Behavior on scale { NumberAnimation { duration: Theme.normal; easing.type: Easing.OutBack } } }
        }
        Column {
            anchors.left: badge.right; anchors.leftMargin: Theme.s3
            width: Math.max(40, root.textRight - x)
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Text {
                width: parent.width; elide: Text.ElideRight
                text: root.title
                font.family: Theme.font; font.pixelSize: (root.compact ? 14 : 15) * Theme.k; font.weight: Font.DemiBold
                color: Theme.ink
            }
            Text {
                id: hintText
                width: parent.width; elide: Text.ElideRight
                visible: root.hint.length > 0 && !root.compact
                text: root.hint
                font.family: Theme.font; font.pixelSize: Theme.fSmall + 0.5
                color: Theme.inkMuted
                HoverHandler { id: hintHover }
                ToolTip.visible: hintText.truncated && hintHover.hovered
                ToolTip.delay: 500
                ToolTip.text: root.hint
            }
        }
        Icon {
            visible: root.link
            anchors.right: parent.right; anchors.rightMargin: root.pad; anchors.verticalCenter: parent.verticalCenter
            name: "chevronRight"; size: 18 * Theme.k; color: Theme.inkMuted
        }
    }
    Item {
        id: slot
        x: root.wide ? root.pad : root.width - root.pad - root.linkW - root.ctrlW
        y: root.wide ? head.height : (root.height - childrenRect.height) / 2
        width: root.wide ? root.width - 2 * root.pad : childrenRect.width
        height: childrenRect.height
    }
}
