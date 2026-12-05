import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Вкладки-капсула: полупрозрачная таблетка с тонкой светлой кромкой; выбранная — мягкая подложка, которая переезжает пружиной.
Rectangle {
    id: root
    property int current: 0
    signal selected(int index)

    readonly property var tabs: [
        { icon: "home", label: qsTr("Главная") },
        { icon: "flow", label: qsTr("Сценарии") },
        { icon: "grid", label: qsTr("Процессы") },
        { icon: "settings", label: qsTr("Настройки") }
    ]

    implicitWidth: row.implicitWidth + Theme.s1 * 2
    implicitHeight: 32 * Theme.k + Theme.s1 * 2
    radius: height / 2
    color: Theme.light ? Qt.rgba(1, 1, 1, 0.55) : Qt.rgba(1, 1, 1, 0.045)
    border.width: 1
    border.color: Theme.light ? Qt.rgba(20 / 255, 22 / 255, 30 / 255, 0.08) : Qt.rgba(1, 1, 1, 0.07)

    Rectangle { // подложка выбранной
        id: pick
        readonly property Item target: rep.count > root.current ? rep.itemAt(root.current) : null
        x: target ? row.x + target.x : 0
        y: Theme.s1
        width: target ? target.width : 0
        height: parent.height - Theme.s1 * 2
        radius: height / 2
        color: Theme.light ? Qt.rgba(1, 1, 1, 0.95) : Qt.rgba(1, 1, 1, 0.10)
        border.width: 1
        border.color: Theme.light ? Qt.rgba(20 / 255, 22 / 255, 30 / 255, 0.06) : Qt.rgba(1, 1, 1, 0.08)
        Behavior on x { SpringAnimation { spring: 4; damping: 0.5; epsilon: 0.2; duration: Theme.reduceMotion ? 0 : -1 } }
        Behavior on width { SpringAnimation { spring: 4; damping: 0.5; epsilon: 0.2; duration: Theme.reduceMotion ? 0 : -1 } }
    }

    Row {
        id: row
        x: Theme.s1
        anchors.verticalCenter: parent.verticalCenter
        Repeater {
            id: rep
            model: root.tabs
            delegate: AbstractButton {
                id: tabButton
                required property var modelData
                required property int index
                readonly property bool active: index === root.current
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                height: 32 * Theme.k
                width: content.implicitWidth + 26 * Theme.k
                onClicked: root.selected(index)
                background: Rectangle {
                    radius: height / 2
                    color: !tabButton.active && tabButton.hovered ? Theme.hover : "transparent"
                    border.width: tabButton.visualFocus ? 2 : 0
                    border.color: Theme.accent
                    Behavior on color { ColorAnimation { duration: Theme.fast } }
                }
                contentItem: Item {
                    Row {
                        id: content
                        anchors.centerIn: parent
                        spacing: Theme.s2
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: tabButton.modelData.icon
                            size: 15 * Theme.k
                            color: tabButton.active || tabButton.hovered ? Theme.ink : Theme.inkSoft
                        }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: tabButton.modelData.label
                            font.family: Theme.font
                            font.pixelSize: Theme.fNav
                            font.weight: Font.DemiBold
                            color: tabButton.active || tabButton.hovered ? Theme.ink : Theme.inkSoft
                            Behavior on color { ColorAnimation { duration: Theme.fast } }
                        }
                    }
                }
            }
        }
    }
}
