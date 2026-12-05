import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Сегменты: тёмная стеклянная подложка, выбранный — светлая плашка со свечением Ави, переезжает пружиной.
// model — [{text, value}], value — выбранное значение.
Item {
    id: root
    property var model: []
    property var value
    signal picked(var value)
    readonly property int current: { for (let i = 0; i < model.length; ++i) if (String(model[i].value) === String(value)) return i; return -1 }
    implicitHeight: 34 * Theme.k
    implicitWidth: row.implicitWidth + 6

    Rectangle { anchors.fill: parent; radius: height / 2; color: Theme.light ? Qt.rgba(0, 0, 0, 0.05) : Qt.rgba(0, 0, 0, 0.35); border.width: 1; border.color: Theme.glassEdge }
    Rectangle { // выбранный
        id: sel
        readonly property Item at: root.current >= 0 && rep.count > root.current ? rep.itemAt(root.current) : null
        visible: at !== null
        x: at ? at.x + 3 : 3; width: at ? at.width : 0
        y: 3; height: root.height - 6
        radius: height / 2
        border.width: 1; border.color: Qt.alpha(Theme.ava, Theme.light ? 0.5 : 0.7)
        // живая плашка: фиолетовое стекло с переливом слева направо и светлым бликом сверху
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: Theme.light ? "#EDE6FF" : Qt.alpha(Theme.accent, 0.55) }
            GradientStop { position: 1; color: Theme.light ? "#F8F5FF" : Qt.alpha(Theme.ava, 0.30) }
        }
        Rectangle { // блик
            x: parent.radius * 0.6; y: 1; width: parent.width - parent.radius * 1.2; height: 1
            gradient: Gradient { orientation: Gradient.Horizontal
                GradientStop { position: 0; color: "transparent" }
                GradientStop { position: 0.5; color: Qt.rgba(1, 1, 1, Theme.light ? 0.9 : 0.45) }
                GradientStop { position: 1; color: "transparent" } }
        }
        Rectangle { anchors.fill: parent; anchors.margins: -6; radius: height / 2; z: -1; color: "transparent"
                    border.width: 6; border.color: Qt.alpha(Theme.accent, Theme.light ? 0.10 : 0.24) }
        Rectangle { anchors.fill: parent; anchors.margins: -12; radius: height / 2; z: -2; color: "transparent"
                    border.width: 6; border.color: Qt.alpha(Theme.accent, Theme.light ? 0.04 : 0.09) }
        // переезд: плавный разгон и торможение; по пути плашка чуть растягивается, как капля
        property real lastX: x
        Behavior on x { NumberAnimation { duration: 420; easing.type: Easing.OutQuint } }
        Behavior on width { NumberAnimation { duration: 420; easing.type: Easing.OutQuint } }
        transform: Scale { origin.x: sel.width / 2; origin.y: sel.height / 2; xScale: 1 + sel.stretch * 0.08; yScale: 1 - sel.stretch * 0.06 }
        property real stretch: 0
        onXChanged: { stretch = Math.min(1, Math.abs(x - lastX) / (8 * Theme.k)); lastX = x; settle.restart() }
        NumberAnimation on stretch { id: settle; running: false; to: 0; duration: 260; easing.type: Easing.OutCubic }
    }
    Row {
        id: row
        x: 3; height: parent.height
        Repeater {
            id: rep
            model: root.model
            AbstractButton {
                id: seg
                required property var modelData
                required property int index
                height: row.height
                width: Math.max(56 * Theme.k, lbl.implicitWidth + 24 * Theme.k)
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                onClicked: root.picked(modelData.value)
                contentItem: Text {
                    id: lbl
                    text: seg.modelData.text
                    horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                    font.family: Theme.font; font.pixelSize: Theme.fSmall + 0.5
                    font.weight: Font.DemiBold // одна толщина — подпись не прыгает по ширине при выборе
                    color: seg.index === root.current ? (Theme.light ? "#2A1A5E" : "white") : seg.hovered ? Theme.ink : Theme.inkSoft
                    Behavior on color { ColorAnimation { duration: 260 } }
                }
                background: FocusRing { shown: seg.visualFocus }
            }
        }
    }
}
