import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Список: поле 34 со стрелкой, меню — общий фон (PopupBg), зазор 6 от поля, строки 34, выбранный отмечен.
// model — [{text, value}].
ComboBox {
    id: root
    property var value
    property bool fonts: false   // список шрифтов: каждое название — своим шрифтом, справа образец
    signal picked(var value)
    function faceOf(i) { const m = model || []; return fonts && i > 0 && i < m.length ? String(m[i].face || m[i].text) : Theme.font }
    textRole: "text"
    valueRole: "value"
    implicitHeight: 34 * Theme.k
    implicitWidth: 220 * Theme.k
    hoverEnabled: true
    currentIndex: { const m = model || []; for (let i = 0; i < m.length; ++i) if (String(m[i].value) === String(value)) return i; return -1 }
    onActivated: (i) => root.picked(model[i].value)
    font.family: Theme.font
    font.pixelSize: Theme.fSmall + 1.5

    background: Rectangle {
        radius: Theme.r8
        color: root.pressed || root.popup.visible ? Theme.press : root.hovered ? Theme.hover : Qt.alpha(Theme.ink, Theme.light ? 0.035 : 0.045)
        border.width: 1; border.color: root.popup.visible ? Qt.alpha(Theme.accent, 0.6) : Theme.line
        Behavior on color { ColorAnimation { duration: Theme.fast } }
        FocusRing { shown: root.visualFocus }
    }
    contentItem: Text {
        leftPadding: Theme.s3; rightPadding: 28 * Theme.k
        text: root.currentIndex >= 0 ? root.displayText : "—"
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
        font.family: root.faceOf(root.currentIndex); font.pixelSize: root.font.pixelSize; color: Theme.ink
    }
    indicator: Icon {
        x: root.width - width - Theme.s2 - 2; anchors.verticalCenter: parent.verticalCenter
        name: "chevron"; size: 16 * Theme.k; color: Theme.inkSoft
        rotation: root.popup.visible ? 180 : 0
        Behavior on rotation { NumberAnimation { duration: Theme.fast } }
    }
    delegate: ItemDelegate {
        id: d
        required property var modelData
        required property int index
        width: ListView.view ? ListView.view.width : 0
        height: (root.fonts ? 40 : 34) * Theme.k
        hoverEnabled: true
        highlighted: root.highlightedIndex === index
        background: Rectangle { radius: Theme.r8; color: d.highlighted || d.hovered ? Theme.hover : "transparent" }
        contentItem: Item {
            Text {
                x: Theme.s2; width: parent.width - (root.fonts ? 76 : 30) * Theme.k; anchors.verticalCenter: parent.verticalCenter
                text: d.modelData.text; elide: Text.ElideRight
                font.family: root.faceOf(d.index); font.pixelSize: root.fonts ? Theme.fBody : Theme.fSmall + 1
                color: d.index === root.currentIndex ? Theme.accent : Theme.ink
            }
            Text { visible: root.fonts; anchors.right: parent.right; anchors.rightMargin: 26 * Theme.k; anchors.verticalCenter: parent.verticalCenter
                   text: "Аа Zz"; font.family: root.faceOf(d.index); font.pixelSize: Theme.fSmall; color: Theme.inkMuted }
            Icon { anchors.right: parent.right; anchors.rightMargin: Theme.s1; anchors.verticalCenter: parent.verticalCenter
                   name: "check"; size: 15 * Theme.k; color: Theme.accent; visible: d.index === root.currentIndex }
        }
    }
    popup: Popup {
        y: root.height + 6
        width: Math.max(root.width, 200 * Theme.k)
        implicitHeight: Math.min(list.contentHeight + 2 * Theme.s1, 320 * Theme.k)
        padding: Theme.s1
        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.fast } }
        exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: Theme.fast } }
        background: PopupBg {}
        contentItem: ListView {
            id: list
            clip: true
            implicitHeight: contentHeight
            model: root.popup.visible ? root.delegateModel : null
            currentIndex: root.highlightedIndex
            boundsBehavior: Flickable.StopAtBounds
            ScrollIndicator.vertical: ScrollIndicator {}
        }
    }
}
