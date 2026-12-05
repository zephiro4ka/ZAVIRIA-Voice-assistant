import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Shapes
import Zaviria

// «Процессы» (минимализм): заголовок 26 + строка 14, справа поиск и очистка; слева показатели с графиками,
// справа программы группами (стрелка раскрывает процессы), колонки на выбор и перестановкой, сортировка по заголовку.
Item {
    id: page
    property bool shown: false
    property int filter: 0                 // 0 все, 1 программы, 2 службы, 3 система
    property string sortKey: "memory"
    property bool sortDesc: true
    property var open: ({})               // раскрытые группы по key
    property var picked: ({})             // отмеченные pid
    readonly property int pickedCount: Object.keys(picked).length
    readonly property real side: width >= 1000 * Theme.k ? 300 * Theme.k : 0
    readonly property real pad: Theme.s6

    // колонки: id, подпись, ширина, поле; видимость и порядок — в zaviria.ini [processes] cols / col_order
    readonly property var allCols: [
        { id: 0, name: qsTr("ЦП"), w: 70, field: "cpu" }, { id: 1, name: qsTr("Память"), w: 92, field: "memory" },
        { id: 2, name: qsTr("Процессов"), w: 86, field: "count" }, { id: 3, name: qsTr("Видеокарта"), w: 96, field: "gpu" },
        { id: 4, name: qsTr("Диск"), w: 86, field: "disk" } ]
    readonly property int colMask: { Prefs.rev; return Number(Prefs.get("processes/cols", "27")) }
    readonly property var order: { Prefs.rev; return String(Prefs.get("processes/col_order", "2,4,3,0,1")).split(",").map(Number).filter(i => i >= 0 && i < 5) }
    readonly property var cols: {
        const narrow = listBox.width < 640 * Theme.k
        return order.filter(i => colMask & (1 << i)).map(i => Object.assign({}, allCols[i], { w: allCols[i].w * Theme.k * (narrow ? 0.7 : 1) }))
    }

    function fmt(field, v) {
        if (field === "memory") return v >= 1073741824 ? (v / 1073741824).toFixed(1) + qsTr(" ГБ") : Math.round(v / 1048576) + qsTr(" МБ")
        if (field === "disk") return v >= 0.1 ? v.toFixed(1) + qsTr(" МБ/с") : "0"
        if (field === "count") return String(v)
        return v >= 0.1 ? v.toFixed(1) + "%" : "0%"
    }
    function heat(field, v) { // заметная нагрузка — теплее
        const k = field === "cpu" || field === "gpu" ? v / 40 : field === "memory" ? v / 2147483648 : field === "disk" ? v / 20 : 0
        return Math.min(1, k)
    }
    function setSort(field) { if (sortKey === field) sortDesc = !sortDesc; else { sortKey = field; sortDesc = field !== "title" } }
    function toggleCol(i) { Prefs.set("processes/cols", colMask ^ (1 << i)) }
    function moveCol(from, to) {
        const o = order.slice(); const [x] = o.splice(from, 1); o.splice(to, 0, x); Prefs.set("processes/col_order", o.join(","))
    }

    readonly property var rows: {
        const q = search.text.trim().toLowerCase()
        let list = Procs.groups.filter(g => (filter === 0 || g.kind === filter - 1)
            && (!q || g.title.toLowerCase().indexOf(q) >= 0 || g.exe.toLowerCase().indexOf(q) >= 0))
        const k = sortKey, d = sortDesc ? -1 : 1
        list.sort((a, b) => k === "title" ? d * a.title.localeCompare(b.title) : d * (a[k] - b[k]))
        const out = []
        for (const g of list) {
            out.push({ group: true, g: g })
            if (open[g.key]) for (const p of g.processes) out.push({ group: false, g: g, p: p })
        }
        return out
    }

    onShownChanged: Procs.active = shown
    Component.onDestruction: Procs.active = false
    MouseArea { // «назад» на мыши: сначала свернуть раскрытое
        anchors.fill: parent; acceptedButtons: Qt.BackButton
        onClicked: page.open = ({})
    }
    Rectangle { anchors.fill: parent; color: Theme.bg; opacity: Theme.light ? 0.35 : 0.4 }

    // шапка
    Column {
        id: head
        x: page.pad; y: Theme.s5
        spacing: Theme.s1
        Text { text: qsTr("Процессы"); font.family: Theme.font; font.pixelSize: 34 * Theme.k; font.weight: Font.Bold; font.letterSpacing: -1; color: Theme.ink }
        Row {
            spacing: Theme.s2
            Rectangle { // «живая» точка: данные обновляются
                anchors.verticalCenter: parent.verticalCenter
                width: 7 * Theme.k; height: width; radius: width / 2; color: Theme.ava
                Rectangle { anchors.centerIn: parent; width: parent.width * 2.6; height: width; radius: width / 2; color: Qt.alpha(Theme.ava, 0.18)
                            SequentialAnimation on scale { running: !Theme.reduceMotion; loops: Animation.Infinite
                                NumberAnimation { from: 0.4; to: 1; duration: 1000; easing.type: Easing.OutCubic }
                                PauseAnimation { duration: 400 } } }
            }
            Text { text: qsTr("%n процесс(ов) · обновляется каждую секунду", "", Procs.processCount)
                   font.family: Theme.font; font.pixelSize: Theme.fSmall; color: Theme.inkMuted }
        }
    }
    Row {
        anchors.right: parent.right; anchors.rightMargin: page.pad
        y: head.y + 6 * Theme.k
        spacing: Theme.s2
        ZField {
            id: search
            width: Math.min(240 * Theme.k, page.width * 0.25); height: 36 * Theme.k
            leftPadding: 36 * Theme.k
            placeholderText: qsTr("Найти процесс")
            Icon { x: 12 * Theme.k; anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 16 * Theme.k; color: Theme.inkMuted }
        }
        ZButton { text: qsTr("Сильная очистка"); enabled: !Procs.cleaning; onClicked: Procs.clean(true)
                  ToolTip.visible: hovered; ToolTip.delay: 600; ToolTip.text: qsTr("Ещё кэш файлов и вся система; Windows спросит права администратора") }
        ZButton { text: Procs.cleaning ? qsTr("чищу…") : qsTr("Очистка"); primary: true; enabled: !Procs.cleaning; onClicked: Procs.clean(false) }
    }
    Text {
        id: cleanLine
        anchors.right: parent.right; anchors.rightMargin: page.pad
        y: head.y + head.height - height
        text: Procs.cleanText
        font.family: Theme.font; font.pixelSize: Theme.fSmall; color: Theme.inkSoft
        opacity: text.length ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: Theme.normal } }
    }

    // слева: показатели
    Rectangle {
        id: sideBox
        visible: page.side > 0
        x: page.pad; y: head.y + head.height + Theme.s5
        width: page.side; height: Math.min(sideCol.height + 2 * Theme.s3, page.height - y - page.pad)
        color: "transparent"
        clip: true
        GlassPanel { anchors.fill: parent; z: -1 }
        Column {
            id: sideCol
            x: Theme.s3; y: Theme.s3; width: parent.width - 2 * Theme.s3
            Text { text: qsTr("Показатели").toUpperCase(); bottomPadding: Theme.s2; leftPadding: Theme.s2
                   font.family: Theme.font; font.pixelSize: 11 * Theme.k; font.weight: Font.DemiBold; font.letterSpacing: 1.4; color: Theme.inkMuted }
            Repeater {
                model: Procs.metrics
                Item {
                    required property var modelData
                    required property int index
                    width: sideCol.width; height: 80 * Theme.k
                    Rectangle {
                        anchors.fill: parent; anchors.topMargin: Theme.s1; anchors.bottomMargin: Theme.s1
                        radius: 16 * Theme.k
                        color: mh.hovered ? Qt.alpha(Theme.ink, Theme.light ? 0.06 : 0.07) : Qt.alpha(Theme.ink, Theme.light ? 0.03 : 0.035)
                        border.width: 1; border.color: mh.hovered ? Qt.alpha(Theme.ava, 0.35) : Qt.alpha(Theme.ink, 0.06)
                        Behavior on color { ColorAnimation { duration: Theme.normal } }
                        Behavior on border.color { ColorAnimation { duration: Theme.normal } }
                    }
                    HoverHandler { id: mh }
                    Column {
                        x: Theme.s3
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - graph.width - Theme.s3 * 3
                        Text { width: parent.width; elide: Text.ElideRight; text: modelData.title
                               font.family: Theme.font; font.pixelSize: 12.5 * Theme.k; color: Theme.inkSoft }
                        Row {
                            spacing: Theme.s2
                            Text { text: modelData.value; font.family: Theme.font; font.pixelSize: 24 * Theme.k; font.weight: Font.Light; font.letterSpacing: -0.5; color: Theme.ink }
                            Text { visible: modelData.temp > 0; anchors.baseline: parent.children[0].baseline
                                   text: Math.round(modelData.temp) + "°"; font.family: Theme.font; font.pixelSize: Theme.fSmall; font.weight: Font.DemiBold
                                   color: modelData.temp >= 85 ? "#FF8A80" : modelData.temp >= 70 ? "#FFC48A" : Theme.inkSoft } // цвет — только при перегреве
                        }
                        Text { width: parent.width; elide: Text.ElideRight; text: modelData.sub
                               font.family: Theme.font; font.pixelSize: 12 * Theme.k; color: Theme.inkMuted }
                    }
                    Spark { id: graph; anchors.right: parent.right; anchors.rightMargin: Theme.s3; anchors.verticalCenter: parent.verticalCenter
                            width: 96 * Theme.k; height: 38 * Theme.k; values: modelData.history; color: Theme.ava; glow: true }
                }
            }
        }
    }

    // справа: список
    Rectangle {
        id: listBox
        x: page.side > 0 ? sideBox.x + sideBox.width + Theme.s5 : page.pad
        y: head.y + head.height + Theme.s5
        width: page.width - x - page.pad
        height: page.height - y - page.pad
        color: "transparent"
        clip: true
        GlassPanel { anchors.fill: parent; z: -1 }

        // фильтры и колонки — слова с полоской снизу
        Flow {
            id: bar
            x: Theme.s4; y: Theme.s4; width: parent.width - 2 * Theme.s4
            spacing: Theme.s4
            Segmented {
                height: 34 * Theme.k
                model: [{ text: qsTr("Все"), value: 0 }, { text: qsTr("Программы"), value: 1 }, { text: qsTr("Службы"), value: 2 }, { text: qsTr("Система"), value: 3 }]
                value: page.filter
                onPicked: (v) => page.filter = v
            }
            Row {
                spacing: Theme.s2
                height: 34 * Theme.k
                Text { anchors.verticalCenter: parent.verticalCenter; rightPadding: Theme.s1
                       text: qsTr("колонки"); font.family: Theme.font; font.pixelSize: Theme.fSmall; color: Theme.inkMuted }
                Repeater {
                    model: page.order
                    ColChip {
                        anchors.verticalCenter: parent.verticalCenter
                        id: ct
                        required property int modelData
                        required property int index
                        text: page.allCols[modelData].name
                        selected: page.colMask & (1 << modelData)
                        onClicked: page.toggleCol(modelData)
                        DragHandler { // перетащить слово — переставить колонку
                            target: null; xAxis.enabled: true; yAxis.enabled: false
                            onActiveChanged: if (!active) {
                                const shift = Math.round(centroid.position.x - centroid.pressPosition.x) / (ct.width + Theme.s2)
                                const to = Math.max(0, Math.min(page.order.length - 1, ct.index + Math.round(shift)))
                                if (to !== ct.index) page.moveCol(ct.index, to)
                            }
                        }
                    }
                }
            }
        }

        // шапка таблицы
        Item {
            id: thead
            x: Theme.s4; y: bar.y + bar.height + Theme.s3
            width: parent.width - 2 * Theme.s4; height: 30 * Theme.k
            HeaderCell { x: 32 * Theme.k; width: 160 * Theme.k; text: qsTr("Название"); field: "title"; align: Text.AlignLeft }
            Row {
                anchors.right: parent.right; anchors.rightMargin: 36 * Theme.k
                height: parent.height
                Repeater { model: page.cols; HeaderCell { required property var modelData; width: modelData.w; text: modelData.name; field: modelData.field } }
            }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Theme.line }
        }

        ListView {
            id: list
            SmoothWheel { flick: list }
            x: Theme.s2; y: thead.y + thead.height + Theme.s1
            width: parent.width - 2 * Theme.s2
            height: parent.height - y - (pickBar.visible ? pickBar.height : 0) - Theme.s2
            clip: true
            model: page.rows
            reuseItems: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            delegate: ProcRow {
                width: list.width
                cols: page.cols
                fmt: page.fmt
                heat: page.heat
                expanded: !!page.open[modelData.g.key]
                checked: !modelData.group && !!page.picked[modelData.p.pid]
                onToggleOpen: { const o = Object.assign({}, page.open); if (o[modelData.g.key]) delete o[modelData.g.key]; else o[modelData.g.key] = true; page.open = o }
                onTogglePick: { const o = Object.assign({}, page.picked); if (o[modelData.p.pid]) delete o[modelData.p.pid]; else o[modelData.p.pid] = true; page.picked = o }
                onEnd: (pids) => { for (const pid of pids) Procs.endProcess(pid) }
            }
            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                text: Procs.groups.length ? qsTr("Ничего не нашлось") : qsTr("Собираю данные…")
                font.family: Theme.font; font.pixelSize: Theme.fBody; color: Theme.inkMuted
            }
        }

        Rectangle {
            id: pickBar
            visible: page.pickedCount > 0
            anchors.bottom: parent.bottom; width: parent.width; height: 48 * Theme.k
            color: "transparent"
            Rectangle { width: parent.width; height: 1; color: Theme.line }
            Row {
                anchors.right: parent.right; anchors.rightMargin: Theme.s4; anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.s3
                Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("выбрано: %1").arg(page.pickedCount)
                       font.family: Theme.font; font.pixelSize: Theme.fSmall; color: Theme.inkSoft }
                ZButton { text: qsTr("снять"); onClicked: page.picked = ({}) }
                ZButton { text: qsTr("завершить выбранные"); danger: true
                          onClicked: { for (const pid in page.picked) Procs.endProcess(Number(pid)); page.picked = ({}) } }
            }
        }
    }

    // чип колонки: стеклянная таблетка, включённая — с точкой и кромкой Ави; тянуть — переставить
    component ColChip: AbstractButton {
        id: cc
        property bool selected: false
        hoverEnabled: true
        implicitHeight: 28 * Theme.k
        implicitWidth: cl.implicitWidth + (cc.selected ? 30 : 22) * Theme.k
        Behavior on implicitWidth { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }
        contentItem: Item {
            Rectangle {
                id: dot
                x: 11 * Theme.k; anchors.verticalCenter: parent.verticalCenter
                width: 6 * Theme.k; height: width; radius: width / 2; color: Theme.ava
                scale: cc.selected ? 1 : 0; opacity: scale
                Behavior on scale { NumberAnimation { duration: Theme.normal; easing.type: Easing.OutBack } }
            }
            Text { id: cl; text: cc.text
                   x: cc.selected ? 22 * Theme.k : 11 * Theme.k; anchors.verticalCenter: parent.verticalCenter
                   Behavior on x { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }
                   font.family: Theme.font; font.pixelSize: Theme.fSmall; font.weight: cc.selected ? Font.DemiBold : Font.Normal
                   color: cc.selected || cc.hovered ? Theme.ink : Theme.inkMuted
                   Behavior on color { ColorAnimation { duration: Theme.fast } } }
        }
        background: Rectangle {
            radius: height / 2
            color: cc.selected ? Qt.alpha(Theme.accent, Theme.light ? 0.10 : 0.16) : cc.hovered ? Qt.alpha(Theme.ink, 0.06) : "transparent"
            border.width: 1
            border.color: cc.selected ? Qt.alpha(Theme.ava, cc.hovered ? 0.7 : 0.45) : Qt.alpha(Theme.ink, cc.hovered ? 0.18 : 0.10)
            Behavior on color { ColorAnimation { duration: Theme.normal } }
            Behavior on border.color { ColorAnimation { duration: Theme.normal } }
            scale: cc.pressed ? 0.96 : 1
            Behavior on scale { NumberAnimation { duration: Theme.fast } }
            FocusRing { shown: cc.visualFocus }
        }
    }
    component HeaderCell: AbstractButton {
        id: hc
        property string field
        property int align: Text.AlignRight
        height: thead.height
        hoverEnabled: true
        onClicked: page.setSort(field)
        contentItem: Text {
            text: hc.text.toUpperCase() + (page.sortKey === hc.field ? (page.sortDesc ? " ↓" : " ↑") : "")
            horizontalAlignment: hc.align; verticalAlignment: Text.AlignVCenter
            rightPadding: hc.align === Text.AlignRight ? Theme.s2 : 0
            font.family: Theme.font; font.pixelSize: 11 * Theme.k; font.weight: Font.DemiBold; font.letterSpacing: 0.5
            color: page.sortKey === hc.field || hc.hovered ? Theme.ink : Theme.inkMuted
        }
    }
}
