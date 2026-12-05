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
}
