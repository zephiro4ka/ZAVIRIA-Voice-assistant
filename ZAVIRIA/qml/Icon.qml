import QtQuick
import QtQuick.Shapes

// Векторный значок 24×24 в один стиль: линия 1,8 с круглыми концами; filled — сплошная заливка (кнопки плеера, «стоп»).
Item {
    id: root
    property string name: "home"
    property color color: "white"
    property real size: 18
    readonly property bool filled: ["play", "pause", "prev", "next", "stop"].indexOf(name) >= 0
    implicitWidth: size
    implicitHeight: size

    readonly property var paths: ({
        home: "M3.5 10.5 12 3.5l8.5 7V19.5a1 1 0 0 1-1 1H15v-6H9v6H4.5a1 1 0 0 1-1-1z",
        flow: "M4 5a2 2 0 1 0 4 0a2 2 0 1 0-4 0M16 19a2 2 0 1 0 4 0a2 2 0 1 0-4 0M6 7v3a4 4 0 0 0 4 4h4a4 4 0 0 1 4 3",
        grid: "M4.5 4.5h5.5v5.5H4.5zM14 4.5h5.5v5.5H14zM4.5 14h5.5v5.5H4.5zM14 14h5.5v5.5H14z",
        settings: "M4 7h9M17 7h3M15 5v4M4 12h3M11 12h9M9 10v4M4 17h11M19 17h1M17 15v4",
        minimize: "M6 12h12",
        bell: "M6 16.5V11a6 6 0 0 1 12 0v5.5l1.5 2h-15zM10 20.5a2.2 2.2 0 0 0 4 0",
        maximize: "M6.5 6.5h11v11h-11z",
        restore: "M8.5 8.5h9v9h-9zM6.5 15.5v-9h9",
        close: "M6.5 6.5l11 11M17.5 6.5l-11 11",
        plus: "M12 5v14M5 12h14",
        clip: "M19 11.5l-6.8 6.8a4.5 4.5 0 0 1-6.4-6.4l7.1-7.1a3 3 0 0 1 4.2 4.2l-7 7a1.5 1.5 0 0 1-2.1-2.1l6.4-6.4",
        image: "M4.5 5.5h15v13h-15zM4.5 15.5l4-4 3.5 3.5 2.5-2.5 5 5M14.5 9a1 1 0 1 0 2 0a1 1 0 1 0-2 0",
        undo: "M9 14 4.5 9.5 9 5M5 9.5h9.5a5 5 0 0 1 0 10H11",
        copy: "M8.5 8.5h11v11h-11zM15.5 8.5v-4h-11v11h4",
        zoomIn: "M4.5 11a6.5 6.5 0 1 0 13 0a6.5 6.5 0 1 0-13 0M15.8 15.8 20 20M11 8v6M8 11h6",
        zoomOut: "M4.5 11a6.5 6.5 0 1 0 13 0a6.5 6.5 0 1 0-13 0M15.8 15.8 20 20M8 11h6",
        fit: "M4.5 9V4.5H9M15 4.5h4.5V9M19.5 15v4.5H15M9 19.5H4.5V15",
        tidy: "M6 4.5v15M12 4.5v15M18 4.5v15",
        mic: "M12 3.5a3 3 0 0 0-3 3v5.5a3 3 0 0 0 6 0V6.5a3 3 0 0 0-3-3zM5.5 11.5a6.5 6.5 0 0 0 13 0M12 18v2.5",
        send: "M12 19V5.5M6.5 11 12 5.5l5.5 5.5",
        stop: "M8 8h8v8H8z",
        play: "M8.5 5.5v13l10-6.5z",
        pause: "M7.5 5.5h3v13h-3zM13.5 5.5h3v13h-3z",
        prev: "M17.5 6.5v11L9.5 12zM6.5 6.5v11",
        next: "M6.5 6.5v11l8-5.5zM17.5 6.5v11",
        chat: "M4.5 5.5h15v10h-11l-4 3.5z",
        history: "M4.5 12a7.5 7.5 0 1 0 2.2-5.3M4.5 4.5v3.5H8M12 8v4l2.5 2",
        ear: "M7 9a5 5 0 0 1 10 0c0 3-3 4-3 7a2.5 2.5 0 0 1-5 0M10 9.5a2 2 0 0 1 4 0",
        spark: "M12 3.5l1.8 5.2 5.2 1.8-5.2 1.8L12 17.5l-1.8-5.2L5 10.5l5.2-1.8z",
        trash: "M5 7h14M10 7V5h4v2M7 7l1 12h8l1-12",
        check: "M5.5 12.5l4 4 9-9",
        chevron: "M6.5 9.5 12 15l5.5-5.5",
        chevronRight: "M9.5 6.5 15 12l-5.5 5.5",
        back: "M14.5 6.5 9 12l5.5 5.5",
        search: "M10.5 4.5a6 6 0 1 0 0 12a6 6 0 1 0 0-12M15 15l4.5 4.5",
        keyboard: "M3.5 7h17v10h-17zM7 10.5h.01M10.5 10.5h.01M14 10.5h.01M17 10.5h.01M8 14h8",
        sun: "M12 8a4 4 0 1 0 0 8a4 4 0 1 0 0-8M12 2.5v2M12 19.5v2M5.3 5.3l1.4 1.4M17.3 17.3l1.4 1.4M2.5 12h2M19.5 12h2M5.3 18.7l1.4-1.4M17.3 6.7l1.4-1.4",
        moon: "M19.5 14.5A7.5 7.5 0 0 1 9.5 4.5a7.5 7.5 0 1 0 10 10z",
        partly: "M8.5 3.5v1.5M3.5 8.5H2M4.9 4.9l1 1M12.1 4.9l-1 1M5.7 11.2A3.5 3.5 0 1 1 11.6 7.6M8.5 20a3.5 3.5 0 0 1-.4-7A5 5 0 0 1 17.6 12.6a3.7 3.7 0 0 1-.6 7.4z",
        cloud: "M7.5 18.5a4 4 0 0 1-.6-8A6 6 0 0 1 18.2 9.6a4.4 4.4 0 0 1-.7 8.9z",
        fog: "M4 8.5h16M4 12.5h16M6.5 16.5h11",
        rain: "M7.5 15a4 4 0 0 1-.6-8A6 6 0 0 1 18.2 6.1a4.4 4.4 0 0 1-.7 8.9zM8.5 18l-1 2.5M12.5 18l-1 2.5M16.5 18l-1 2.5",
        snow: "M7.5 15a4 4 0 0 1-.6-8A6 6 0 0 1 18.2 6.1a4.4 4.4 0 0 1-.7 8.9zM8.5 19.5h.01M12 19.5h.01M15.5 19.5h.01",
        thunder: "M7.5 15a4 4 0 0 1-.6-8A6 6 0 0 1 18.2 6.1a4.4 4.4 0 0 1-.7 8.9zM12.5 15l-2 3h3.5l-2 3"
    })

    Shape {
        anchors.centerIn: parent
        width: 24; height: 24
        scale: root.size / 24
        preferredRendererType: Shape.CurveRenderer
        antialiasing: true
        ShapePath {
            strokeColor: root.filled ? "transparent" : root.color
            strokeWidth: root.filled ? 0 : 1.8
            fillColor: root.filled ? root.color : "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.paths[root.name] || "" }
        }
    }
}
