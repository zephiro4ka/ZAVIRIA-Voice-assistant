import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Shapes
import Zaviria

// Редактор кругового меню прямо на круге (вариант B): «+» в круге — добавить, папка раскрывает следующий круг справа,
// наведение — крестик «убрать», перетаскивание — порядок, щелчок по середине круга папки — переименовать. Сохраняется сразу.
// Свободный холст: тащи фон — двигать, Ctrl + колесо — масштаб, двойной щелчок по фону — вписать. Открыл папку —
// холст сам плавно отдаляется, чтобы была видна вся ветка.
Item {
    id: root
    property var path: []                 // номера папок от корня
    readonly property var tree: PieEd.root
    readonly property real ringD: 300
    readonly property real gap: 40
    readonly property var levels: {       // [{node, path}] — круги слева направо
        const out = [{ node: tree, path: [] }]
        let n = tree
        for (let i = 0; i < path.length; ++i) {
            if (!n.items || !n.items[path[i]] || n.items[path[i]].kind !== "folder") break
            n = n.items[path[i]]
            out.push({ node: n, path: path.slice(0, i + 1) })
        }
        return out
    }
    // где стоят круги: корень — в начале, круг папки — в ту сторону, где на родительском круге сама папка
    readonly property real hop: ringD + gap + 30
    readonly property var dirs: {         // направление от круга i к кругу i+1
        const out = []
        for (let i = 0; i + 1 < levels.length; ++i) {
            const n = (levels[i].node.items || []).length + 1
            const a = -Math.PI / 2 + 2 * Math.PI * path[i] / n
            out.push({ x: Math.cos(a), y: Math.sin(a) })
        }
        return out
    }
    readonly property var centers: {
        const c = [{ x: 0, y: 0 }]
        for (let i = 0; i < dirs.length; ++i) c.push({ x: c[i].x + dirs[i].x * hop, y: c[i].y + dirs[i].y * hop })
        let x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9
        for (const p of c) { x0 = Math.min(x0, p.x); y0 = Math.min(y0, p.y); x1 = Math.max(x1, p.x); y1 = Math.max(y1, p.y) }
        return { list: c.map(p => ({ x: p.x - x0 + ringD / 2, y: p.y - y0 + ringD / 2 })), w: x1 - x0 + ringD, h: y1 - y0 + ringD }
    }
    readonly property real k: Math.min(1, width / (levels.length * ringD + (levels.length - 1) * gap))
    implicitHeight: 420 * Theme.k
    clip: true

    // вид холста
    property real zoom: 1
    property real panX: 0
    property real panY: 0
    property bool manual: false            // двигали руками — не вписываем сами при каждом изменении размера
    readonly property real fitZoom: Math.max(0.3, Math.min(1, (width - 48) / rings.width, (height - 72) / rings.height))
    function fit() {
        zoom = fitZoom
        panX = (width - rings.width * zoom) / 2
        panY = (height - 28 - rings.height * zoom) / 2
    }
    onLevelsChanged: { manual = false; Qt.callLater(fit) }
    onWidthChanged: if (!manual) fit()
    onHeightChanged: if (!manual) fit()
    Component.onCompleted: fit()

    Rectangle { // фон холста: точечная сетка едва заметна — видно, что его можно двигать
        anchors.fill: parent; radius: Theme.r16
        color: Qt.alpha(Theme.ink, Theme.light ? 0.025 : 0.03)
        border.width: 1; border.color: Theme.glassEdge
    }
    DragHandler {
        id: pan
        target: null
        property real sx: 0
        property real sy: 0
        onActiveChanged: if (active) { sx = root.panX; sy = root.panY; root.manual = true }
        onTranslationChanged: if (active) { root.panX = sx + translation.x; root.panY = sy + translation.y }
        cursorShape: active ? Qt.ClosedHandCursor : Qt.OpenHandCursor
    }
    WheelHandler {
        acceptedModifiers: Qt.ControlModifier
        onWheel: (e) => {
            const nz = Math.max(0.3, Math.min(1.6, root.zoom * Math.pow(1.0018, e.angleDelta.y)))
            root.panX = e.x - (e.x - root.panX) * nz / root.zoom
            root.panY = e.y - (e.y - root.panY) * nz / root.zoom
            root.zoom = nz
            root.manual = true
        }
    }
    TapHandler { onDoubleTapped: { root.manual = false; root.fit() } }
    Text {
        anchors { left: parent.left; bottom: parent.bottom; margins: 12 * Theme.k }
        text: qsTr("тащи фон — двигать · Ctrl + колесо — масштаб · двойной щелчок — вписать")
        font.family: Theme.font; font.pixelSize: 11.5 * Theme.k; color: Theme.inkMuted
    }

    function edit(fn) { // правка копии дерева и сохранение
        const copy = JSON.parse(JSON.stringify(tree))
        fn(copy)
        PieEd.setRoot(copy)
    }
    function at(copy, p) { let n = copy; for (const i of p) n = n.items[i]; return n }
    function iconOf(n) {
        if (n.kind === "folder") return Prefs.glyphById(18, 5).src
        if (n.kind === "site") return Prefs.glyphById(14, 1).src
        return "image://pieicon/" + encodeURIComponent(n.kind) + "/" + encodeURIComponent(n.target || "") + "/" + encodeURIComponent(n.name || "")
    }
    readonly property var sysNames: ({ brightness: qsTr("Яркость"), mic: qsTr("Микрофон"), wifi: "Wi‑Fi", bluetooth: "Bluetooth",
                                        nightlight: qsTr("Ночной свет"), dnd: qsTr("Не беспокоить") })
    function label(n) { return n.name || (n.kind === "sys" ? (root.sysNames[n.target] || n.target) : n.target) || "" }

    Text {
        visible: (root.tree.items || []).length === 0
        anchors.horizontalCenter: parent.horizontalCenter; y: root.panY + rings.height * root.zoom + 8
        text: qsTr("Пока пусто — нажми «+» в круге")
        font.family: Theme.font; font.pixelSize: 13 * Theme.k; color: Theme.inkMuted
    }

    Item {
        id: rings
        width: root.centers.w; height: root.centers.h
        scale: root.zoom; transformOrigin: Item.TopLeft
        x: root.panX; y: root.panY
        // вписывание — плавно, руками — сразу
        Behavior on scale { enabled: !root.manual; NumberAnimation { duration: Theme.large + 180; easing.type: Easing.OutQuart } }
        Behavior on x { enabled: !pan.active; NumberAnimation { duration: Theme.large + 180; easing.type: Easing.OutQuart } }
        Behavior on y { enabled: !pan.active; NumberAnimation { duration: Theme.large + 180; easing.type: Easing.OutQuart } }

        Repeater { // ветка: от самой папки изогнутой светящейся линией к её кругу, по ней бегут огоньки
            model: root.levels.length - 1
            Item {
                id: br
                required property int index
                readonly property var d: root.dirs[index] || { x: 1, y: 0 }
                readonly property var c0: root.centers.list[index] || { x: 0, y: 0 }
                readonly property var c1: root.centers.list[index + 1] || { x: 0, y: 0 }
                readonly property real sx: c0.x + d.x * (112 + 30)          // у края значка папки
                readonly property real sy: c0.y + d.y * (112 + 30)
                readonly property real ex: c1.x - d.x * 112                 // на дорожке круга папки
                readonly property real ey: c1.y - d.y * 112
                readonly property real len: Math.hypot(ex - sx, ey - sy)
                readonly property real bend: len * 0.28                     // волна: в одну сторону, потом в другую
                readonly property real px: -d.y * bend
                readonly property real py: d.x * bend
                property real grow: 0
                NumberAnimation on grow { from: 0; to: 1; duration: Theme.large + 260; easing.type: Easing.OutQuart }
                Shape {
                    anchors.fill: parent
                    preferredRendererType: Shape.CurveRenderer
                    opacity: br.grow
                    ShapePath { // ореол
                        strokeColor: Qt.alpha(Theme.accent, 0.22); strokeWidth: 9; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        startX: br.sx; startY: br.sy
                        PathCubic { x: br.ex; y: br.ey
                                    control1X: br.sx + (br.ex - br.sx) * 0.33 + br.px; control1Y: br.sy + (br.ey - br.sy) * 0.33 + br.py
                                    control2X: br.sx + (br.ex - br.sx) * 0.66 - br.px; control2Y: br.sy + (br.ey - br.sy) * 0.66 - br.py }
                    }
                    ShapePath { // сама линия: от цвета папки к белому
                        strokeWidth: 2; fillColor: "transparent"; capStyle: ShapePath.RoundCap
                        strokeGradient: LinearGradient { x1: br.sx; y1: br.sy; x2: br.ex; y2: br.ey
                            GradientStop { position: 0; color: Theme.ava }
                            GradientStop { position: 1; color: Theme.light ? Theme.accent : "#F2EEFF" } }
                        startX: br.sx; startY: br.sy
                        PathCubic { x: br.ex; y: br.ey
                                    control1X: br.sx + (br.ex - br.sx) * 0.33 + br.px; control1Y: br.sy + (br.ey - br.sy) * 0.33 + br.py
                                    control2X: br.sx + (br.ex - br.sx) * 0.66 - br.px; control2Y: br.sy + (br.ey - br.sy) * 0.66 - br.py }
                    }
                }
                Repeater { // огоньки текут от папки к её кругу
                    model: 3
                    Rectangle {
                        id: spark
                        required property int index
                        property real t: 0
                        width: 6; height: 6; radius: 3; color: "white"
                        opacity: br.grow * Math.sin(t * Math.PI) * 0.9
                        Rectangle { anchors.centerIn: parent; width: 16; height: 16; radius: 8; color: Qt.alpha(Theme.ava, 0.35); z: -1 }
                        PathInterpolator {
                            id: walk
                            progress: spark.t
                            path: Path { startX: br.sx; startY: br.sy
                                PathCubic { x: br.ex; y: br.ey
                                    control1X: br.sx + (br.ex - br.sx) * 0.33 + br.px; control1Y: br.sy + (br.ey - br.sy) * 0.33 + br.py
                                    control2X: br.sx + (br.ex - br.sx) * 0.66 - br.px; control2Y: br.sy + (br.ey - br.sy) * 0.66 - br.py } }
                        }
                        x: walk.x - 3; y: walk.y - 3
                        SequentialAnimation on t {
                            loops: Animation.Infinite; running: !Theme.reduceMotion
                            PauseAnimation { duration: index * 700 }
                            NumberAnimation { from: 0; to: 1; duration: 2100; easing.type: Easing.InOutSine }
                            PauseAnimation { duration: (2 - index) * 700 }
                        }
                    }
                }
                Rectangle { // подпись у середины ветки
                    readonly property string folder: (root.levels[br.index + 1] && root.levels[br.index + 1].node.name) || qsTr("папка")
                    x: (br.sx + br.ex) / 2 - width / 2; y: (br.sy + br.ey) / 2 - height / 2
                    width: brTxt.implicitWidth + 18; height: 22; radius: 11
                    color: Theme.light ? "white" : "#1E1B26"; border.width: 1; border.color: Qt.alpha(Theme.ava, 0.45)
                    opacity: br.grow
                    Text { id: brTxt; anchors.centerIn: parent; text: qsTr("ветка") + " · " + parent.folder
                           font.family: Theme.font; font.pixelSize: 11; font.weight: Font.DemiBold; color: Theme.ink }
                }
            }
        }

        Repeater {
            model: root.levels
            Item {
                id: ring
                required property var modelData
                required property int index
                readonly property var node: modelData.node
                readonly property var items: node.items || []
                readonly property int n: items.length + 1      // + «добавить»
                readonly property var c: root.centers.list[index] || { x: root.ringD / 2, y: root.ringD / 2 }
                x: c.x - root.ringD / 2; y: c.y - root.ringD / 2; width: root.ringD; height: root.ringD
                opacity: 0; scale: 0.86
                Component.onCompleted: appear.start()
                ParallelAnimation {
                    id: appear
                    NumberAnimation { target: ring; property: "opacity"; to: 1; duration: Theme.large; easing.type: Easing.OutCubic }
                    NumberAnimation { target: ring; property: "scale"; to: 1; duration: Theme.large + 120; easing.type: Easing.OutBack; easing.overshoot: 1.2 }
                }

                Rectangle { // дорожка круга
                    anchors.centerIn: parent; width: 224; height: 224; radius: 112
                    color: "transparent"; border.width: 1; border.color: Theme.line
                }
                // середина: у корня — «показать», у папки — имя (щелчок — переименовать)
                Rectangle {
                    anchors.centerIn: parent; width: 96; height: 96; radius: 48
                    color: mid.hovered ? Theme.hover : Qt.alpha(Theme.ink, Theme.light ? 0.04 : 0.05)
                    border.width: 1; border.color: Theme.line
                    HoverHandler { id: mid; cursorShape: Qt.PointingHandCursor }
                    Text {
                        visible: !nameEdit.visible
                        anchors.centerIn: parent; width: 84; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap; maximumLineCount: 2; elide: Text.ElideRight
                        text: ring.index === 0 ? qsTr("показать\nу курсора") : (ring.node.name || qsTr("папка"))
                        font.family: Theme.font; font.pixelSize: 12.5 * Theme.k; font.weight: Font.DemiBold; color: Theme.inkSoft
                    }
                    TextField {
                        id: nameEdit
                        visible: false
                        anchors.centerIn: parent; width: 84
                        horizontalAlignment: Text.AlignHCenter
                        font.family: Theme.font; font.pixelSize: 12.5 * Theme.k; color: Theme.ink
                        background: Rectangle { radius: 6; color: Theme.popup; border.width: 1; border.color: Theme.accent }
                        onEditingFinished: {
                            visible = false
                            const t = text.trim(), p = ring.modelData.path
                            if (t) root.edit(c => { root.at(c, p).name = t })
                        }
                        Keys.onEscapePressed: visible = false
                    }
                    TapHandler {
                        onTapped: {
                            if (ring.index === 0) { PieEd.preview(); return }
                            nameEdit.text = ring.node.name || ""; nameEdit.visible = true; nameEdit.forceActiveFocus(); nameEdit.selectAll()
                        }
                    }
                }

                Repeater {
                    model: ring.n
                    Item {
                        id: slot
                        required property int index
                        readonly property bool add: index === ring.items.length
                        readonly property var it: add ? null : ring.items[index]
                        readonly property bool open: !add && ring.index + 1 < root.levels.length && root.path[ring.index] === index
                        readonly property real a: -Math.PI / 2 + 2 * Math.PI * index / ring.n
                        readonly property real hx: root.ringD / 2 + Math.cos(a) * 112
                        readonly property real hy: root.ringD / 2 + Math.sin(a) * 112
                        width: 52; height: 52
                        x: (drag.active ? dragPos.x : hx) - 26; y: (drag.active ? dragPos.y : hy) - 26
                        z: drag.active ? 10 : 0
                        property point dragPos
                        Behavior on x { enabled: !drag.active; NumberAnimation { duration: Theme.normal; easing.type: Easing.OutCubic } }
                        Behavior on y { enabled: !drag.active; NumberAnimation { duration: Theme.normal; easing.type: Easing.OutCubic } }

                        Rectangle {
                            anchors.fill: parent; radius: 26
                            color: slot.add ? (sh.hovered ? Theme.accentSoft : "transparent")
                                            : slot.open ? Theme.accentSoft : Theme.light ? "white" : Qt.lighter(Theme.surface, sh.hovered ? 1.35 : 1.2)
                            border.width: slot.add ? 1.5 : 1
                            border.color: slot.add ? Qt.alpha(Theme.accent, 0.6) : slot.open ? Theme.accent : Theme.line
                            scale: sh.hovered && !drag.active ? 1.06 : 1
                            Behavior on scale { NumberAnimation { duration: Theme.fast } }
                            Behavior on color { ColorAnimation { duration: Theme.fast } }
                        }
                        Icon { visible: slot.add; anchors.centerIn: parent; name: "plus"; size: 20; color: Theme.accent }
                        Text { // значка нет — первая буква
                            visible: !slot.add && img.implicitWidth <= 1
                            anchors.centerIn: parent
                            text: slot.add ? "" : root.label(slot.it).charAt(0).toUpperCase()
                            font.family: Theme.font; font.pixelSize: 20 * Theme.k; font.weight: Font.DemiBold; color: Theme.inkSoft
                        }
                        Image {
                            id: img
                            visible: !slot.add
                            anchors.centerIn: parent; width: 28; height: 28
                            sourceSize: Qt.size(56, 56); asynchronous: true
                            source: slot.add ? "" : root.iconOf(slot.it)
                        }
                        Text {
                            visible: !slot.add && (sh.hovered || ring.n <= 9)
                            anchors.horizontalCenter: parent.horizontalCenter; y: 55
                            width: 84; horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight
                            text: slot.add ? "" : root.label(slot.it)
                            font.family: Theme.font; font.pixelSize: 11.5 * Theme.k; color: sh.hovered ? Theme.ink : Theme.inkMuted
                        }
                        AbstractButton { // убрать
                            visible: !slot.add && sh.hovered && !drag.active
                            x: 34; y: -4; width: 22; height: 22
                            hoverEnabled: true
                            background: Rectangle { radius: 11; color: parent.hovered ? "#E5484D" : Theme.popup; border.width: 1; border.color: Theme.line }
                            contentItem: Icon { anchors.centerIn: parent; name: "close"; size: 12; color: parent.hovered ? "white" : Theme.inkSoft }
                            onClicked: {
                                const p = ring.modelData.path, i = slot.index
                                if (root.path.length > ring.index && root.path[ring.index] === i) root.path = root.path.slice(0, ring.index)
                                root.edit(c => { root.at(c, p).items.splice(i, 1) })
                            }
                        }
                        HoverHandler { id: sh; cursorShape: Qt.PointingHandCursor }
                        TapHandler {
                            onTapped: {
                                if (slot.add) { addMenu.target = ring.modelData.path; addMenu.openAt(slot); return }
                                if (slot.it.kind === "folder") root.path = slot.open ? root.path.slice(0, ring.index) : root.path.slice(0, ring.index).concat([slot.index])
                            }
                        }
                        DragHandler {
                            id: drag
                            enabled: !slot.add
                            target: null
                            onTranslationChanged: if (active) slot.dragPos = Qt.point(slot.hx + translation.x, slot.hy + translation.y)
                            onActiveChanged: {
                                if (active) { slot.dragPos = Qt.point(slot.hx, slot.hy); return }
                                // куда отпустили — ближайшее место по углу
                                let ang = Math.atan2(slot.dragPos.y - root.ringD / 2, slot.dragPos.x - root.ringD / 2) + Math.PI / 2
                                if (ang < 0) ang += 2 * Math.PI
                                const to = Math.min(ring.items.length - 1, Math.round(ang / (2 * Math.PI) * ring.n) % ring.n)
                                const from = slot.index, p = ring.modelData.path
                                if (to !== from && to >= 0) {
                                    if (root.path.length > ring.index) root.path = root.path.slice(0, ring.index)
                                    root.edit(c => { const list = root.at(c, p).items; list.splice(to, 0, list.splice(from, 1)[0]) })
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // ───────── меню «добавить»: программа / папка / сайт / файл
    Popup {
        id: addMenu
        property var target: []
        property int tab: 0
        width: 440; height: tab === 0 ? 420 : tab === 4 ? 330 : tab === 5 ? 250 : 210
        padding: 10
        function openAt(item) {
            const p = item.mapToItem(root, item.width / 2, item.height)
            x = Math.max(0, Math.min(root.width - width, p.x - width / 2)); y = p.y + 6
            tab = 0; findApp.text = ""; nameF.text = ""; addrF.text = ""
            apps = PieEd.apps()
            open()
        }
        property var apps: []
        function add(node) {
            const p = target
            root.edit(c => { const f = root.at(c, p); if (!f.items) f.items = []; f.items.push(node) })
            close()
        }
        background: PopupBg {}
        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.fast } }
        exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: Theme.fast } }
        contentItem: Column {
            spacing: 8
            Segmented {
                width: parent.width
                model: [{ text: qsTr("Программа"), value: 0 }, { text: qsTr("Папка"), value: 1 }, { text: qsTr("Сайт"), value: 2 }, { text: qsTr("Файл"), value: 3 },
                        { text: qsTr("Система"), value: 4 }, { text: qsTr("Своё"), value: 5 }]
                value: addMenu.tab; onPicked: (v) => addMenu.tab = v
            }
            ZField { id: findApp; visible: addMenu.tab === 0; width: parent.width; placeholderText: qsTr("Найти программу") }
            ListView {
                visible: addMenu.tab === 0
                width: parent.width; height: 420 - 20 - 34 - 34 - 16
                clip: true; boundsBehavior: Flickable.StopAtBounds
                model: addMenu.apps.filter(a => !findApp.text || a.toLowerCase().indexOf(findApp.text.toLowerCase()) >= 0)
                delegate: AbstractButton {
                    id: ar
                    required property string modelData
                    width: ListView.view.width; height: 36
                    hoverEnabled: true
                    background: Rectangle { radius: Theme.r8; color: ar.hovered ? Theme.hover : "transparent" }
                    contentItem: Row {
                        spacing: 10; leftPadding: 6
                        Image { anchors.verticalCenter: parent.verticalCenter; width: 20; height: 20; sourceSize: Qt.size(40, 40); asynchronous: true; source: "image://pieicon/app//" + encodeURIComponent(ar.modelData) }
                        Text { anchors.verticalCenter: parent.verticalCenter; width: ar.width - 44; elide: Text.ElideRight; text: ar.modelData; font.family: Theme.font; font.pixelSize: 14 * Theme.k; color: Theme.ink }
                    }
                    onClicked: addMenu.add({ kind: "app", name: ar.modelData, target: "", items: [] })
                }
            }
            // системные регуляторы: работают и в Windows, и в Linux; чего нет на компьютере — в меню будет серым
            Column {
                visible: addMenu.tab === 4
                width: parent.width; spacing: 2
                Text { width: parent.width; wrapMode: Text.Wrap; font.family: Theme.font; font.pixelSize: 12.5 * Theme.k; color: Theme.inkMuted
                       text: qsTr("Колесо над регулятором меняет уровень, щелчок включает и выключает. Чего нет на этом компьютере — будет серым.") }
                Repeater {
                    model: ["brightness", "mic", "wifi", "bluetooth", "nightlight", "dnd"]
                    delegate: AbstractButton {
                        id: sr
                        required property string modelData
                        width: parent.width; height: 36
                        hoverEnabled: true
                        background: Rectangle { radius: Theme.r8; color: sr.hovered ? Theme.hover : "transparent" }
                        contentItem: Row {
                            spacing: 10; leftPadding: 6
                            Image { anchors.verticalCenter: parent.verticalCenter; width: 20; height: 20; sourceSize: Qt.size(40, 40); source: "image://pieicon/sys/" + sr.modelData + "/" }
                            Text { anchors.verticalCenter: parent.verticalCenter; text: root.sysNames[sr.modelData]; font.family: Theme.font; font.pixelSize: 14 * Theme.k; color: Theme.ink }
                        }
                        onClicked: addMenu.add({ kind: "sys", name: "", target: sr.modelData, items: [] })
                    }
                }
            }
            ZField { id: nameF; visible: addMenu.tab >= 1 && addMenu.tab !== 4; width: parent.width; placeholderText: addMenu.tab === 1 ? qsTr("Название папки") : addMenu.tab === 5 ? qsTr("Подпись, например «Звук»") : qsTr("Подпись (можно пусто)") }
            Row {
                visible: addMenu.tab === 2 || addMenu.tab === 3 || addMenu.tab === 5
                width: parent.width; spacing: 6
                ZField { id: addrF; width: parent.width - (addMenu.tab === 3 ? pickBtn.width + 6 : 0)
                         placeholderText: addMenu.tab === 2 ? qsTr("Адрес, например youtube.com") : addMenu.tab === 5
                                          ? (Qt.platform.os === "windows" ? qsTr("Команда или ms-settings:sound") : qsTr("Команда, например systemsettings kcm_pulseaudio"))
                                          : qsTr("Путь к файлу или папке") }
                ZButton { id: pickBtn; visible: addMenu.tab === 3; text: qsTr("Обзор"); onClicked: { const f = PieEd.pickFile(); if (f) addrF.text = f } }
            }
            Text {
                visible: addMenu.tab === 5
                width: parent.width; wrapMode: Text.Wrap; font.family: Theme.font; font.pixelSize: 12.5 * Theme.k; color: Theme.inkMuted
                text: qsTr("Любая своя настройка: команда системы или страница настроек. Выполняется только по щелчку.")
            }
            ZButton {
                visible: addMenu.tab !== 0 && addMenu.tab !== 4
                width: parent.width; primary: true
                enabled: addMenu.tab === 1 ? nameF.text.trim().length > 0 : addrF.text.trim().length > 0
                text: qsTr("Добавить")
                onClicked: addMenu.add(addMenu.tab === 1 ? { kind: "folder", name: nameF.text.trim(), target: "", items: [] }
                                                         : { kind: addMenu.tab === 2 ? "site" : addMenu.tab === 5 ? "cmd" : "path", name: nameF.text.trim(), target: addrF.text.trim(), items: [] })
            }
        }
    }
}
