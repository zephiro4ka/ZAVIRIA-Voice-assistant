import QtQuick
import Zaviria

// Обучение: затемняет окно и по шагам подсвечивает части программы. targets — {имя: Item}, tab — какую вкладку открыть.
Item {
    id: root
    property bool active: false
    property int step: 0
    property var targets: ({})
    signal wantTab(int tab)

    readonly property var steps: [
        { target: "", tab: 0, title: qsTr("Привет! Это ZAVIRIA"), text: qsTr("Сейчас за минуту покажу, что здесь где. Просто нажимай «далее».") },
        { target: "capsule", tab: 0, title: qsTr("Можно и писать"), text: qsTr("Пиши сюда или нажми пробел и говори. «+» — новый разговор, прошлые чаты и подсказки.") },
        { target: "tabs", tab: 0, title: qsTr("Вкладки"), text: qsTr("Главная — этот экран. Сценарии — несколько действий одной фразой. Процессы — что грузит компьютер. Настройки — всё остальное.") },
        { target: "bell", tab: 0, title: qsTr("Уведомления"), text: qsTr("Напоминания, готовые загрузки и уведомления Windows — здесь.") },
        { target: "search", tab: 3, title: qsTr("Не можешь что-то найти?"), text: qsTr("Напиши слово, например «голос», — найдутся все подходящие настройки.") },
        { target: "", tab: 0, title: qsTr("Готово!"), text: qsTr("Обучение можно запустить снова: Настройки → Общее.") } ]

    function start(at) { step = Math.max(0, Math.min(steps.length - 1, at || 0)); active = true; wantTab(steps[step].tab) }
    function go(n) {
        if (n >= steps.length) { active = false; Prefs.set("app/tour", "1"); wantTab(0); return }
        step = Math.max(0, n); wantTab(steps[step].tab)
    }

    // прямоугольник цели в координатах обучения (пересчитывается, пока идёт анимация вкладок)
    property rect hole: Qt.rect(width / 2, height / 2, 0, 0)
    Timer {
        interval: 50; repeat: true; running: root.active
        onTriggered: {
            const t = root.targets[root.steps[root.step].target]
            if (!t || !t.visible) { root.hole = Qt.rect(root.width / 2, root.height / 2, 0, 0); return }
            const p = t.mapToItem(root, 0, 0), m = 8
            root.hole = Qt.rect(p.x - m, p.y - m, t.width + 2 * m, t.height + 2 * m)
        }
    }

    visible: opacity > 0.01
    opacity: active ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.normal } }
    MouseArea { anchors.fill: parent; hoverEnabled: true; onWheel: (w) => w.accepted = true }

    // затемнение вокруг «окна» на цели
    readonly property color dim: Qt.rgba(0, 0, 0, Theme.light ? 0.45 : 0.6)
    Rectangle { x: 0; y: 0; width: root.width; height: Math.max(0, root.hole.y); color: root.dim }
    Rectangle { x: 0; y: root.hole.y + root.hole.height; width: root.width; height: Math.max(0, root.height - y); color: root.dim }
    Rectangle { x: 0; y: root.hole.y; width: Math.max(0, root.hole.x); height: root.hole.height; color: root.dim }
    Rectangle { x: root.hole.x + root.hole.width; y: root.hole.y; width: Math.max(0, root.width - x); height: root.hole.height; color: root.dim }
    Rectangle {
        x: root.hole.x; y: root.hole.y; width: root.hole.width; height: root.hole.height
        visible: width > 0
        radius: Theme.r16; color: "transparent"; border.width: 2; border.color: Theme.accent
        Behavior on x { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }
        Behavior on y { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }
    }

    Rectangle {
        id: card
        readonly property bool below: root.hole.width > 0 && root.hole.y + root.hole.height + height + 24 < root.height
        width: Math.min(400 * Theme.k, root.width - 40)
        height: col.implicitHeight + 2 * Theme.s5
        x: root.hole.width > 0 ? Math.max(20, Math.min(root.width - width - 20, root.hole.x + root.hole.width / 2 - width / 2)) : (root.width - width) / 2
        y: root.hole.width <= 0 ? (root.height - height) / 2 : below ? root.hole.y + root.hole.height + 14 : Math.max(20, root.hole.y - height - 14)
        Behavior on x { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }
        Behavior on y { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }
        radius: Theme.r16
        color: Theme.popup
        border.width: 1; border.color: Theme.line
        Column {
            id: col
            x: Theme.s5; y: Theme.s5; width: card.width - 2 * Theme.s5
            spacing: Theme.s2
            Text { text: root.steps[root.step].title; color: Theme.ink; font.family: Theme.font; font.pixelSize: 19 * Theme.k; font.weight: Font.Bold }
            Text { width: parent.width; wrapMode: Text.WordWrap; text: root.steps[root.step].text; color: Theme.inkSoft; font.family: Theme.font; font.pixelSize: Theme.fSmall + 1 }
            Item { width: 1; height: Theme.s1 }
            Item {
                width: parent.width; height: 34 * Theme.k
                Text { anchors.verticalCenter: parent.verticalCenter; text: (root.step + 1) + " / " + root.steps.length; color: Theme.inkMuted; font.family: Theme.font; font.pixelSize: Theme.fTiny }
                Row {
                    anchors.right: parent.right; spacing: Theme.s2
                    ZButton { text: qsTr("закрыть"); visible: root.step < root.steps.length - 1; onClicked: root.go(root.steps.length) }
                    ZButton { primary: true; text: root.step === root.steps.length - 1 ? qsTr("готово") : qsTr("далее"); onClicked: root.go(root.step + 1) }
                }
            }
        }
    }
    Keys.onEscapePressed: go(steps.length)
}
