import QtQuick
import Zaviria

// Фон главного окна «Графит» (qml/shaders/graphite.frag): графит/молочный, ореол сверху, линия Ави внизу.
// 30 раз в секунду хватает. Окно не в фокусе — время стоит; выключен фон — ровный цвет темы.
Item {
    id: root
    property bool running: true
    property real time: 0

    Rectangle { anchors.fill: parent; color: Theme.bg; visible: !AppBridge.backdropOn }

    // «Свои обои» (bg_style 5): картинка, gif или видео — из Wallpaper Engine или свой файл
    readonly property bool wallMode: { Prefs.rev; return Prefs.get("look/bg_style", "0") === "5" }
    readonly property var wall: { Prefs.rev; return wallMode ? Prefs.wallpaper(Prefs.get("look/bg_file", "")) : ({}) }
    readonly property bool wallShown: AppBridge.backdropOn && wallMode && !!wall.kind && !(wall.kind === "video" && video.failed)

    Image {
        anchors.fill: parent
        visible: root.wallShown && root.wall.kind === "image"
        source: visible ? root.wall.url : ""
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        cache: false
        sourceSize: Qt.size(1920, 1080)
    }
    AnimatedImage {
        anchors.fill: parent
        visible: root.wallShown && root.wall.kind === "gif"
        source: visible ? root.wall.url : ""
        fillMode: Image.PreserveAspectCrop
        playing: visible && root.running && !Theme.reduceMotion
        cache: false
    }
    WallVideo {
        id: video
        anchors.fill: parent
        visible: AppBridge.backdropOn && root.wallMode && root.wall.kind === "video"
        source: visible ? root.wall.file : ""
        // идёт, пока окно на экране (и без фокуса тоже); свёрнуто или в трее — пауза
        playing: visible && root.Window.visibility !== Window.Minimized && root.Window.visibility !== Window.Hidden && !Theme.reduceMotion
    }
    Rectangle { // затемнение — чтобы текст поверх читался
        anchors.fill: parent
        visible: root.wallShown
        color: Theme.bg
        opacity: { Prefs.rev; return (Number(Prefs.get("look/bg_dim", "35")) || 0) / 100 }
    }

    ShaderEffect {
        anchors.fill: parent
        visible: AppBridge.backdropOn && !root.wallShown
        property real time: root.time
        property real aspect: width / Math.max(1, height)
        property real light: Theme.light ? 1 : 0
        property real level: 0
        property color topColor: Theme.bg
        property color bottomColor: Theme.bg2
        property real style: { Prefs.rev; const v = Number(Prefs.get("look/bg_style", "0")) || 0; return v === 10 ? v : 0 } // остальные стили убраны — графит
        fragmentShader: "qrc:/shaders/graphite.frag.qsb"
    }

    Timer { // время по кругу 48 с — петля без начала и конца
        interval: 33; repeat: true
        running: root.running && AppBridge.backdropOn && !Theme.reduceMotion
        property double last: 0
        onRunningChanged: last = Date.now()
        onTriggered: {
            const now = Date.now(), dt = Math.min(0.1, (now - last) / 1000)
            last = now
            root.time = (root.time + dt * AppBridge.backdropSpeed) % 48.0
        }
    }
}
