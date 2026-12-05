import QtQuick
import QtQuick.Shapes

// Мини-график: линия по values (0…1, от старых к новым) и мягкая заливка под ней.
// glow — линия Ави: к свежему краю белеет, под ней тихий ореол.
Shape {
    id: root
    property var values: []
    property color color: "white"
    property bool glow: false
    readonly property var pts: {
        const n = values.length, out = []
        for (let i = 0; i < n; ++i) out.push(Qt.point(n > 1 ? i * width / (n - 1) : 0, height - 1 - values[i] * (height - 2)))
        return out
    }
    preferredRendererType: Shape.CurveRenderer
    ShapePath {
        strokeWidth: 0; strokeColor: "transparent"
        fillGradient: LinearGradient { y1: 0; y2: root.height
            GradientStop { position: 0; color: Qt.alpha(root.color, 0.22) }
            GradientStop { position: 1; color: Qt.alpha(root.color, 0) } }
        startX: 0; startY: root.height
        PathPolyline { path: root.pts }
        PathLine { x: root.width; y: root.height }
    }
    ShapePath {
        strokeWidth: root.glow ? 5 : 0; strokeColor: root.glow ? Qt.alpha(root.color, 0.16) : "transparent"; fillColor: "transparent"
        capStyle: ShapePath.RoundCap; joinStyle: ShapePath.RoundJoin
        PathPolyline { path: root.pts }
    }
    ShapePath {
        strokeWidth: 1.6; strokeColor: root.color; fillColor: "transparent"
        strokeGradient: root.glow ? lineGrad : null
        capStyle: ShapePath.RoundCap; joinStyle: ShapePath.RoundJoin
        PathPolyline { path: root.pts }
    }
    LinearGradient { id: lineGrad; x1: 0; x2: root.width
        GradientStop { position: 0; color: Qt.alpha(root.color, 0.35) }
        GradientStop { position: 0.7; color: root.color }
        GradientStop { position: 1; color: "white" } }
}
