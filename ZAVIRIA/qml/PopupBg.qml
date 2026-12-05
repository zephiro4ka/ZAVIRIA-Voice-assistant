import QtQuick
import Zaviria

// Общий фон всех всплывающих меню (аудит 28.11): плотный, без просвечивания, мягкая тень, скругление 12.
Item {
    Rectangle { anchors.fill: parent; anchors.topMargin: 4; anchors.margins: -2; radius: Theme.r12 + 2; color: Theme.shadow; opacity: 0.5 }
    Rectangle { anchors.fill: parent; radius: Theme.r12; color: Theme.popup; border.width: 1; border.color: Theme.line }
}
