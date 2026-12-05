import QtQuick
import Zaviria

// Своя шапка: тянуть окно за любое пустое место, двойной щелчок — развернуть; по центру — вкладки-капсула, справа — кнопки окна.
Item {
    id: root
    property int current: 0
    property var toast: null
    readonly property alias tabs: tabCap
    readonly property alias bell: bellBtn
    signal selected(int index)

    DragHandler {
        target: null
        grabPermissions: PointerHandler.TakeOverForbidden
        onActiveChanged: if (active) AppBridge.startMove()
    }
    TapHandler {
        acceptedButtons: Qt.LeftButton
        onDoubleTapped: AppBridge.toggleMaximize()
    }

    TabCapsule {
        id: tabCap
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 3
        current: root.current
        onSelected: (i) => root.selected(i)
    }

    Row {
        anchors.right: parent.right
        anchors.rightMargin: Theme.s3
        anchors.verticalCenter: parent.verticalCenter
        spacing: Theme.s1
        NotifyButton { id: bellBtn; toast: root.toast }
        Item { width: Theme.s2; height: 1 }
        IconButton { glyph: "minimize"; diameter: 34; iconSize: 16; tip: qsTr("Свернуть"); onClicked: AppBridge.minimize() }
        IconButton {
            glyph: Window.window && Window.window.visibility === Window.Maximized ? "restore" : "maximize"
            diameter: 34; iconSize: 16
            tip: qsTr("Развернуть")
            onClicked: AppBridge.toggleMaximize()
        }
        IconButton { glyph: "close"; diameter: 34; iconSize: 16; tip: qsTr("Закрыть"); onClicked: Window.window.close() }
    }
}
