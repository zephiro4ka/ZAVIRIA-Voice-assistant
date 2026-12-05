import QtQuick
import Zaviria

// Группа настроек: подпись заглавными над матовым стеклом, строки — столбиком.
Column {
    id: root
    property string caption
    default property alias rows: list.data
    spacing: Theme.s2
    Text {
        visible: root.caption.length > 0
        leftPadding: Theme.s2
        text: root.caption.toUpperCase()
        font.family: Theme.font; font.pixelSize: 11 * Theme.k; font.weight: Font.DemiBold; font.letterSpacing: 1.4
        color: Theme.inkMuted
    }
    GlassPanel {
        width: root.width
        height: list.height + 2 * Theme.s1
        Column { id: list; x: Theme.s1; y: Theme.s1; width: parent.width - 2 * Theme.s1 }
    }
}
