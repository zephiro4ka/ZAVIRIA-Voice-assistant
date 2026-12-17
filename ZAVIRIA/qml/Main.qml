import QtQuick
import QtQuick.Layouts
import Zaviria

Window {
    id: win
    width: 1180
    height: 800
    minimumWidth: 640
    minimumHeight: 560
    visible: false
    flags: Qt.Window | Qt.FramelessWindowHint
    title: "ZAVIRIA - Voice assistant"
    color: Theme.bg

    property int tab: typeof startTab === "number" ? startTab : 0
    readonly property real titleH: 64

    function openIslandSettings() { tab = 3; settings.openFromIsland() }
    function openSettings() { tab = 3 }

    onClosing: (close) => {
        if (AppBridge.trayOnClose()) { close.accepted = false; AppBridge.hideToTray() }
        else AppBridge.quit()
    }

    Backdrop {
        anchors.fill: parent
        running: win.active || AppBridge.busy || AppBridge.listening
    }

    StackLayout {
        id: pages
        anchors.fill: parent
        anchors.topMargin: win.titleH
        currentIndex: win.tab
        HomePage { id: home; topInset: 0 }
        ScenariosPage { shown: win.tab === 1 && win.visible; onWantOpen: win.tab = 1 }
        ProcessesPage { shown: win.tab === 2 && win.visible }
        SettingsPage { id: settings }
    }

    TitleBar {
        id: titleBar
        toast: toast
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: win.titleH
        current: win.tab
        onSelected: (i) => win.tab = i
    }

    Toast {
        id: toast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.s6
        z: 60
    }

    Tour {
        id: tour
        anchors.fill: parent
        z: 80
        targets: ({ capsule: home.capsuleItem, tabs: titleBar.tabs, bell: titleBar.bell, search: settings.searchField })
        onWantTab: (t) => win.tab = t
    }
    Connections { target: Prefs; function onTourRequested() { tour.start(0) } }

    SetupWizard {
        id: wizard
        anchors.fill: parent
        z: 90
        onFinished: if (Prefs.get("app/tour", "0") !== "1") tour.start(0)
    }
    Component.onCompleted: {
        if (typeof startWizard === "number" && startWizard >= 0) wizard.start(startWizard)
        else if (typeof startTour === "number" && startTour >= 0) tour.start(startTour)
        else if (!shotMode && Prefs.get("app/setup", "0") !== "1") wizard.start(0)
    }

    Splash {
        anchors.fill: parent
        z: 100
    }

    // клавиши: пробел — говорить (если не печатаешь), F8 — микрофон, Ctrl+Q / Ctrl+E — соседняя вкладка
    Shortcut { sequence: "F8"; onActivated: AppBridge.micEnabled = !AppBridge.micEnabled }
    Shortcut { sequence: "Ctrl+Q"; onActivated: win.tab = (win.tab + 3) % 4 }
    Shortcut { sequence: "Ctrl+E"; onActivated: win.tab = (win.tab + 1) % 4 }
    Shortcut {
        sequence: "Space"
        enabled: !home.typing
        onActivated: AppBridge.toggleListening()
    }

    // подарок: картинку из браузера или папки бросили на окно
    DropArea {
        id: giftDrop
        anchors.fill: parent
        onDropped: (drop) => {
            const list = []
            for (let i = 0; i < drop.urls.length; ++i) list.push(drop.urls[i].toString())
            AppBridge.giveGift(list, drop.hasText ? drop.text : "")
            drop.accept()
        }
        Rectangle {
            anchors.fill: parent
            visible: giftDrop.containsDrag
            color: "#66000000"
            Text { anchors.centerIn: parent; text: qsTr("Отдать Ави в подарок"); color: "white"; font.pixelSize: 22 }
        }
    }

    // конфета для примирения: отдельное окошко без рамки; нажми на неё, чтобы отдать Ави (потом извинись)
    Window {
        id: candyWin
        visible: AppBridge.candyVisible
        width: 120; height: 80
        x: win.x + win.width - 160; y: win.y + win.height - 120
        flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
        color: "transparent"
        title: qsTr("Конфета")
        Item {
            anchors.fill: parent
            Rectangle { x: 8; y: 22; width: 26; height: 36; radius: 8; color: "#ff7eb6"; rotation: -20 }
            Rectangle { x: 86; y: 22; width: 26; height: 36; radius: 8; color: "#ff7eb6"; rotation: 20 }
            Rectangle { x: 26; y: 14; width: 68; height: 52; radius: 26; color: "#ff4f9a"; border.color: "white"; border.width: 3 }
            Text { anchors.centerIn: parent; text: "♥"; color: "white"; font.pixelSize: 24 }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: AppBridge.giveCandy()
            }
        }
    }
}
