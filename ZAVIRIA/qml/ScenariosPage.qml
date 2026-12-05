import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// «Сценарии» (мокап A): слева палитра блоков группами с поиском, в центре холст в точку с карточками и связями,
// справа — параметры выбранного шага. Правки копятся, «Сохранить» (и уход со вкладки) пишет scenarios.json.
Item {
    id: page
    property bool shown: false
    signal wantOpen()
    property int sel: -1                  // id выбранного блока
    property var pos: ({})                // id → {x, y} пока тянут
    property int posRev: 0
    property real zoom: 1
    property real panX: 0
    property real panY: 0
    property var dragLink: null           // {from, port, x, y} — тянут связь
    property bool fitLater: true
    property var insert: null             // {from, port} — куда добавить шаг из меню
    readonly property real pad: Theme.s4
    readonly property var blocks: Scen.blocks
    readonly property var byId: { const m = {}; for (const b of blocks) m[b.id] = b; return m }
    readonly property var selBlock: byId[sel] || null
    readonly property real cardW: 320
    readonly property real cardH: 68
    readonly property real rowH: 112

    onShownChanged: if (!shown && Scen.dirty) Scen.save()
    Connections {
        target: Scen
        function onAdded() { page.wantOpen(); page.sel = -1; Qt.callLater(page.fit) }
    }
    property int lastCurrent: -1
    onBlocksChanged: {
        pos = ({}); posRev++
        if (Scen.current !== lastCurrent) { lastCurrent = Scen.current; sel = -1; Qt.callLater(fit) }
        links.requestPaint()
    }

    // %n с формами: перевод даёт свои, а без перевода (русский) — склоняем сами
    function pl(t, n, one, few, many) {
        if (t.indexOf("(") < 0) return t
        const m10 = n % 10, m100 = n % 100
        return n + " " + (m10 === 1 && m100 !== 11 ? one : m10 >= 2 && m10 <= 4 && (m100 < 12 || m100 > 14) ? few : many)
    }
    function px(b) { posRev; return pos[b.id] ? pos[b.id].x : b.x }
    function py(b) { posRev; return pos[b.id] ? pos[b.id].y : b.y }

    // ───────────────────────── что за блоки
    QtObject {
        id: scenMeta
        readonly property string who: { Prefs.rev; return Prefs.get("@assistant", "Ави") }
        // шаги: номер = Scenarios::Step; группа, значок Glyphs::Id, оттенок Theme::ToneId
        readonly property var steps: [
            { name: qsTr("Открыть"), group: 1, glyph: 43 }, { name: qsTr("Открыть ссылку"), group: 1, glyph: 56 },
            { name: qsTr("Поставить окно"), group: 1, glyph: 48 }, { name: qsTr("Громкость"), group: 1, glyph: 24 },
            { name: qsTr("Музыка"), group: 1, glyph: 13 }, { name: qsTr("Подождать"), group: 3, glyph: 20 },
            { name: qsTr("Сказать вслух"), group: 2, glyph: 29 }, { name: qsTr("Фраза для %1").arg(who), group: 0, glyph: 0 },
            { name: qsTr("Сочетание клавиш"), group: 0, glyph: 12 }, { name: qsTr("Условие"), group: 3, glyph: 38 },
            { name: qsTr("Повторить"), group: 3, glyph: 58 }, { name: qsTr("Выбор по значению"), group: 3, glyph: 60 },
            { name: qsTr("Запомнить значение"), group: 3, glyph: 46 }, { name: qsTr("Ничего не делать"), group: 3, glyph: 52 },
            { name: qsTr("Без звука"), group: 1, glyph: 61 }, { name: qsTr("Уведомление"), group: 2, glyph: 11 },
            { name: qsTr("Ответ в чат"), group: 2, glyph: 29 }, { name: qsTr("Снимок экрана"), group: 1, glyph: 50 },
            { name: qsTr("Воспроизвести"), group: 1, glyph: 59 }, { name: qsTr("Команда %1").arg(who), group: 2, glyph: 1 },
            { name: qsTr("Перейти на вкладку"), group: 1, glyph: 56 }, { name: qsTr("Нажать клавиши"), group: 1, glyph: 12 },
            { name: qsTr("Ввести текст"), group: 1, glyph: 29 } ]
        readonly property var groups: [
            { name: qsTr("С чего начать"), tone: 5, steps: [7, 8] },
            { name: qsTr("Компьютер"), tone: 1, steps: [0, 1, 20, 2, 21, 22, 3, 4, 14, 17, 18] },
            { name: qsTr("Ави"), tone: 4, steps: [6, 15, 16, 19] },
            { name: qsTr("Порядок"), tone: 0, steps: [5, 9, 10, 11, 12] } ]
        readonly property var ops: [qsTr("равно"), qsTr("не равно"), qsTr("содержит"), qsTr("не содержит"), qsTr("больше"), qsTr("меньше"), qsTr("пусто"), qsTr("не пусто")]
        readonly property var media: [qsTr("Пауза"), qsTr("Следующий"), qsTr("Предыдущий")]
        readonly property var mute: [qsTr("Выключить"), qsTr("Включить"), qsTr("Переключить")]
        readonly property var positions: [qsTr("Развернуть"), qsTr("Левая половина"), qsTr("Правая половина"), qsTr("По центру"), qsTr("Во весь экран (F11)")]

        function step(i) { const s = steps[i] || steps[13]; return { name: s.name, group: s.group, glyph: s.glyph, tone: groups[s.group].tone } }
        function groupName(g) { return groups[g] ? groups[g].name : "" }
        function quote(t) { return t ? "«" + t + "»" : "" }
        function describe(b) {
            const t = (b.text || "").trim(), e = (b.extra || "").trim()
            switch (b.step) {
            case 7: return t ? t.split(",").map(s => quote(s.trim())).filter(s => s).join(", ") : qsTr("какие слова?")
            case 8: return t || qsTr("сочетание не задано")
            case 20: return t ? quote(t) : qsTr("какая вкладка?")
            case 21: return (t || qsTr("сочетание не задано")) + (b.number > 1 ? " × " + b.number : "")
            case 22: return t ? quote(t) : qsTr("что напечатать?")
            case 0: return t || qsTr("что открыть?")
            case 2: return (t || qsTr("окно из прошлого шага")) + (Scen.monitors > 1 ? " · " + qsTr("монитор %1").arg(b.monitor) : "")
            case 3: return b.number + " %"
            case 4: return media[Math.max(0, Math.min(2, b.number))]
            case 5: return page.pl(qsTr("%n секунд(ы)", "", b.number), b.number, qsTr("секунда"), qsTr("секунды"), qsTr("секунд"))
            case 6: return quote(t)
            case 9: return t ? t + " " + ops[Math.max(0, Math.min(7, b.position))] + (b.position < 6 ? " " + e : "") : ""
            case 10: return page.pl(qsTr("%n раз(а)", "", Math.max(1, b.number)), Math.max(1, b.number), qsTr("раз"), qsTr("раза"), qsTr("раз"))
            case 11: return t ? t + (e ? " → " + e : "") : ""
            case 12: return t ? "{" + t + "} = " + e : ""
            case 13: return qsTr("передаёт ход дальше")
            case 14: return mute[Math.max(0, Math.min(2, b.position))]
            case 15: return e && e !== "ZAVIRIA" ? e + ": " + t : t
            case 17: return qsTr("в «Изображения\\ZAVIRIA»")
            default: return t
            }
        }
        function ports(b) {
            if (b.step === 9) return [qsTr("да"), qsTr("нет")]
            if (b.step === 10) return [qsTr("повторить"), qsTr("потом")]
            if (b.step === 11) { const c = (b.extra || "").split("|").map(s => s.trim()).filter(s => s); return c.concat([qsTr("иначе")]).slice(0, b.ports.length) }
            return b.ports.map(() => "")
        }
        function textLabel(st) {
            return ({ 0: qsTr("Программа"), 1: qsTr("Адрес"), 2: qsTr("Программа"), 6: qsTr("Что сказать"), 7: qsTr("Фразы"), 8: qsTr("Сочетание"),
                      9: qsTr("Что проверить"), 11: qsTr("Что сравнить"), 12: qsTr("Имя"), 15: qsTr("Текст"), 16: qsTr("Сообщение"),
                      18: qsTr("Файл или адрес"), 19: qsTr("Что сказать %1").arg(who),
                      20: qsTr("Вкладка"), 21: qsTr("Клавиши"), 22: qsTr("Текст") })[st] || ""
        }
        function textHint(st) {
            return ({ 0: qsTr("например, Steam"), 1: qsTr("например, kinopoisk.ru"), 2: qsTr("пусто — окно из прошлого шага"), 6: qsTr("Уютного вечера!"),
                      7: qsTr("уютный вечер, кино"), 8: "Ctrl+Alt+N", 9: "{ответ}", 11: "{ответ}", 12: qsTr("погода"), 15: qsTr("Пора отдохнуть"),
                      16: "{ответ}", 18: qsTr("C:\\Музыка\\трек.mp3"), 19: qsTr("какая погода"),
                      20: qsTr("например, YouTube"), 21: "Ctrl+Shift+T", 22: qsTr("привет, {ответ}") })[st] || ""
        }
        function extraLabel(st, b) {
            if (st === 9) return b && b.position < 6 ? qsTr("С чем сравнить") : ""
            return ({ 11: qsTr("Варианты через |"), 12: qsTr("Значение"), 15: qsTr("Заголовок") })[st] || ""
        }
        function extraHint(st) { return ({ 9: qsTr("дождь"), 11: qsTr("утро | день | вечер"), 12: "{ответ}", 15: "ZAVIRIA" })[st] || "" }
        function linksOf(b) {
            const out = [], names = ports(b)
            for (let p = 0; p < b.ports.length; ++p)
                for (const to of b.ports[p]) {
                    const t = page.byId[to]
                    if (t) out.push({ port: p, to: to, label: names[p], name: t.title || step(t.step).name })
                }
            return out
        }
    }

    // ───────────────────────── действия
    function fit() {
        if (view.width < 50 || view.height < 50) { fitLater = true; return }
        fitLater = false
        if (blocks.length === 0) { zoom = 1; panX = view.width / 2 - cardW / 2; panY = 56; return }
        let x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9
        for (const b of blocks) { x0 = Math.min(x0, b.x); y0 = Math.min(y0, b.y); x1 = Math.max(x1, b.x + cardW); y1 = Math.max(y1, b.y + cardH) }
        zoom = Math.max(0.4, Math.min(1, (view.width - 80) / (x1 - x0), (view.height - 150) / (y1 - y0 + 40)))
        panX = view.width / 2 - (x0 + x1) / 2 * zoom
        panY = 84 - y0 * zoom
        links.requestPaint()
    }
    function zoomBy(f, cx, cy) {
        const z = Math.max(0.4, Math.min(1.6, zoom * f))
        panX = cx - (cx - panX) * z / zoom
        panY = cy - (cy - panY) * z / zoom
        zoom = z
    }
    function chainEnd() { // последний шаг цепочки — куда добавлять из палитры
        if (selBlock && selBlock.ports.length === 1 && selBlock.ports[0].length === 0) return selBlock
        let best = null
        for (const b of blocks) if (b.ports.length === 1 && b.ports[0].length === 0 && (!best || b.y > best.y)) best = b
        return best
    }
    // перетаскивание из палитры: призрак у курсора; брошен на шаг — встаёт после него, на пустое место — свободно
    property var dragStep: ({ active: false, step: -1, x: 0, y: 0, over: false, target: -1 })
    function dropTarget(wp) {
        for (const b of blocks) if (wp.x >= px(b) - 8 && wp.x <= px(b) + cardW + 8 && wp.y >= py(b) - 8 && wp.y <= py(b) + cardH + 8) return b
        for (const b of blocks) // чуть ниже конца цепочки — продолжить её
            if (b.ports.length === 1 && b.ports[0].length === 0 && wp.x >= px(b) - 40 && wp.x <= px(b) + cardW + 40 && wp.y > py(b) + cardH && wp.y <= py(b) + cardH + rowH) return b
        return null
    }
    function paletteDrag(st, at, done) {
        const lp = page.mapFromItem(null, at.x, at.y)
        const bp = board.mapFromItem(null, at.x, at.y)
        const over = bp.x >= 0 && bp.y >= 0 && bp.x <= board.width && bp.y <= board.height && Scen.scenarios.length > 0
        const wp = world.mapFromItem(null, at.x, at.y)
        const t = over ? dropTarget(wp) : null
        if (!done) { dragStep = { active: true, step: st, x: lp.x, y: lp.y, over: over, target: t ? t.id : -1 }; return }
        dragStep = { active: false, step: -1, x: 0, y: 0, over: false, target: -1 }
        if (!over) return
        const isTrigger = st === 7 || st === 8
        if (t && !isTrigger) { addStep(st, t.id, 0); return }
        const id = Scen.addBlock(st, Math.round((wp.x - cardW / 2) / 4) * 4, Math.round((wp.y - cardH / 2) / 4) * 4, -1, 0)
        sel = id
    }
    function addStep(st, from, port) {
        const isTrigger = st === 7 || st === 8
        if (Scen.scenarios.length === 0) Scen.createScenario()
        let x = 0, y = 0, fromId = -1
        if (isTrigger) {
            let minX = 0
            for (const b of blocks) if (b.trigger) minX = Math.min(minX, b.x)
            x = blocks.some(b => b.trigger) ? minX - 360 : 0
        } else {
            const f = from !== undefined ? byId[from] : chainEnd()
            if (f) { fromId = f.id; x = f.x; y = f.y + rowH; port = port || 0 }
            else { for (const b of blocks) y = Math.max(y, b.y + rowH) }
        }
        const shift = fromId >= 0 && byId[fromId].ports[port].length > 0 // вставка в связь — нижние шаги сдвигаем
        const id = Scen.addBlock(st, x, y, fromId, port || 0)
        if (shift) for (const b of blocks) if (b.id !== id && b.y >= y - 1) Scen.moveBlock(b.id, b.x, b.y + rowH, false)
        sel = id
    }

    Shortcut { sequences: [StandardKey.Undo]; enabled: page.shown; onActivated: Scen.undo() }
    Shortcut { sequences: [StandardKey.Save]; enabled: page.shown; onActivated: Scen.save() }
    Shortcut { sequences: [StandardKey.Delete]; enabled: page.shown && page.sel >= 0 && !(page.Window.activeFocusItem instanceof TextInput); onActivated: { Scen.removeBlock(page.sel); page.sel = -1 } }
    Shortcut { sequence: "Esc"; enabled: page.shown && page.sel >= 0; onActivated: page.sel = -1 }

    // ───────────────────────── палитра
    component StepList: Column {
        id: list
        property string filter: ""
        property bool compact: false
        property var openGroups: ({ 3: false })
        property int rev: 0
        property var sm
        signal chosen(int step)
        signal dragging(int step, point at, bool done) // тянут блок из палитры (at — в координатах сцены)
        spacing: 0
        Repeater {
            model: list.sm.groups
            Column {
                id: grp
                required property var modelData
                required property int index
                readonly property var items: modelData.steps.filter(s => !list.filter || list.sm.step(s).name.toLowerCase().indexOf(list.filter.toLowerCase()) >= 0)
                readonly property bool folded: { list.rev; return !list.filter && !list.compact && list.openGroups[index] === false }
                width: list.width
                visible: items.length > 0
                Item {
                    width: parent.width; height: 34
                    Text {
                        x: Theme.s2; anchors.verticalCenter: parent.verticalCenter
                        text: grp.modelData.name.toUpperCase() + (grp.folded ? " · " + grp.items.length : "")
                        font.family: Theme.font; font.pixelSize: 11.5 * Theme.k; font.weight: Font.Bold; font.letterSpacing: 0.8; color: Theme.inkMuted
                    }
                    Icon {
                        visible: !list.compact && !list.filter
                        anchors.right: parent.right; anchors.rightMargin: Theme.s2; anchors.verticalCenter: parent.verticalCenter
                        name: "chevronRight"; size: 15; color: Theme.inkMuted; rotation: grp.folded ? 0 : 90
                        Behavior on rotation { NumberAnimation { duration: Theme.fast } }
                    }
                    TapHandler { enabled: !list.compact; onTapped: { list.openGroups[grp.index] = grp.folded; list.rev++ } }
                }
                Repeater {
                    model: grp.folded ? [] : grp.items
                    AbstractButton {
                        id: row
                        required property int modelData
                        readonly property var m: list.sm.step(modelData)
                        width: list.width; height: list.compact ? 34 : 36
                        hoverEnabled: true
                        onClicked: if (list.compact) list.chosen(modelData) // в палитре слева блок не добавляется щелчком — его тащат на холст
                        DragHandler {
                            id: rowDrag
                            enabled: !list.compact
                            target: null
                            onActiveChanged: list.dragging(row.modelData, centroid.scenePosition, !active)
                            onCentroidChanged: if (active) list.dragging(row.modelData, centroid.scenePosition, false)
                        }
                        HoverHandler { enabled: !list.compact; cursorShape: rowDrag.active ? Qt.ClosedHandCursor : Qt.OpenHandCursor }
                        background: Rectangle { radius: Theme.r8; color: row.pressed ? Theme.press : row.hovered ? Theme.hover : "transparent"; Behavior on color { ColorAnimation { duration: Theme.fast } } }
                        contentItem: Item {
                            Rectangle {
                                id: rb
                                x: Theme.s2; anchors.verticalCenter: parent.verticalCenter
                                width: 28; height: 28; radius: 14
                                readonly property var g: Prefs.glyphById(row.m.glyph, row.m.tone)
                                color: Qt.alpha(g.tone, 0.16)
                                Image { anchors.centerIn: parent; source: rb.g.src; sourceSize: Qt.size(16, 16); width: 16; height: 16 }
                            }
                            Text {
                                anchors.left: rb.right; anchors.leftMargin: Theme.s3; anchors.right: hint.left
                                anchors.verticalCenter: parent.verticalCenter; elide: Text.ElideRight
                                text: row.m.name; font.family: Theme.font; font.pixelSize: 14.5 * Theme.k; color: Theme.ink
                            }
                            Text {
                                id: hint
                                anchors.right: parent.right; anchors.rightMargin: Theme.s2; anchors.verticalCenter: parent.verticalCenter
                                text: row.hovered && !rowDrag.active ? (list.compact ? qsTr("добавить") : qsTr("тащи на холст")) : ""
                                font.family: Theme.font; font.pixelSize: 12.5 * Theme.k; color: Theme.inkMuted
                            }
                        }
                    }
                }
            }
        }
    }

    Item {
        id: palette
        x: page.pad; y: page.pad
        width: 284 * Theme.k; height: page.height - 2 * page.pad
        ZField {
            id: find
            width: parent.width; height: 40
            leftPadding: 38
            placeholderText: qsTr("Найти блок")
            Icon { x: 12; anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 17; color: Theme.inkMuted }
        }
        Flickable {
            anchors.top: find.bottom; anchors.topMargin: Theme.s3; anchors.bottom: parent.bottom
            width: parent.width
            contentHeight: stepList.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: !page.dragStep.active
            StepList { id: stepList; sm: scenMeta; width: parent.width; filter: find.text; onChosen: (s) => page.addStep(s)
                       onDragging: (st, at, done) => page.paletteDrag(st, at, done) }
        }
    }

    // ───────────────────────── холст
    Item {
        id: board
        anchors.left: palette.right; anchors.leftMargin: page.pad
        anchors.right: panel.visible ? panel.left : parent.right; anchors.rightMargin: page.pad
        y: page.pad; height: page.height - 2 * page.pad
        Behavior on anchors.rightMargin { NumberAnimation { duration: Theme.normal } }

        Rectangle {
            anchors.fill: parent; radius: Theme.r20
            color: Theme.light ? Qt.rgba(1, 1, 1, 0.55) : Qt.rgba(0, 0, 0, 0.18)
            border.width: 1; border.color: Theme.line
        }
        Item {
            id: view
            anchors.fill: parent
            clip: true
            onWidthChanged: if (page.fitLater) page.fit()
            onHeightChanged: if (page.fitLater) page.fit()

            Canvas { // сетка в точку — по сдвигу и масштабу холста
                id: dots
                anchors.fill: parent
                readonly property var deps: [page.panX, page.panY, page.zoom, Theme.light]
                onDepsChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d"), step = 24 * page.zoom
                    ctx.clearRect(0, 0, width, height)
                    ctx.fillStyle = Qt.alpha(Theme.ink, Theme.light ? 0.13 : 0.10)
                    const ox = ((page.panX % step) + step) % step, oy = ((page.panY % step) + step) % step
                    for (let x = ox; x < width; x += step) for (let y = oy; y < height; y += step) ctx.fillRect(x - 0.75, y - 0.75, 1.5, 1.5)
                }
            }
            DragHandler { // тянуть пустое место — двигать холст
                target: null
                property real sx; property real sy
                onActiveChanged: if (active) { sx = page.panX; sy = page.panY }
                onTranslationChanged: if (active) { page.panX = sx + translation.x; page.panY = sy + translation.y }
            }
            TapHandler { onTapped: page.sel = -1 }
            WheelHandler {
                acceptedModifiers: Qt.ControlModifier
                onWheel: (e) => page.zoomBy(e.angleDelta.y > 0 ? 1.1 : 1 / 1.1, e.x, e.y)
            }
            WheelHandler {
                acceptedModifiers: Qt.NoModifier
                onWheel: (e) => { page.panY += e.angleDelta.y * 0.6; page.panX += e.angleDelta.x * 0.6 }
            }

            Canvas { // связи: от выхода снизу к входу сверху, мягкие кривые со стрелкой
                id: links
                anchors.fill: parent
                readonly property var deps: [page.panX, page.panY, page.zoom, page.posRev, page.dragLink, page.sel, Theme.light]
                onDepsChanged: requestPaint()
                function wx(x) { return page.panX + x * page.zoom }
                function wy(y) { return page.panY + y * page.zoom }
                function curve(ctx, x0, y0, x1, y1) {
                    const d = Math.max(36 * page.zoom, Math.abs(y1 - y0) * 0.5)
                    ctx.beginPath(); ctx.moveTo(x0, y0)
                    if (y1 > y0 + 8) ctx.bezierCurveTo(x0, y0 + d, x1, y1 - d, x1, y1)
                    else { const side = 200 * page.zoom; ctx.bezierCurveTo(x0 + side, y0 + d * 2, x1 + side, y1 - d * 2, x1, y1) } // назад — петлёй сбоку
                    ctx.stroke()
                }
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    ctx.lineWidth = 1.6; ctx.lineCap = "round"
                    for (const b of page.blocks) {
                        const n = b.ports.length
                        for (let p = 0; p < n; ++p)
                            for (const to of b.ports[p]) {
                                const t = page.byId[to]
                                if (!t) continue
                                const hot = page.sel === b.id || page.sel === to
                                ctx.strokeStyle = hot ? Qt.alpha(Theme.accent, 0.9) : Qt.alpha(Theme.ink, Theme.light ? 0.28 : 0.24)
                                ctx.fillStyle = ctx.strokeStyle
                                const x0 = wx(page.px(b) + page.cardW * (p + 1) / (n + 1)), y0 = wy(page.py(b) + page.cardH)
                                const x1 = wx(page.px(t) + page.cardW / 2), y1 = wy(page.py(t)) - 2
                                curve(ctx, x0, y0, x1, y1)
                                ctx.beginPath(); ctx.moveTo(x1, y1 + 1); ctx.lineTo(x1 - 4, y1 - 6); ctx.lineTo(x1 + 4, y1 - 6); ctx.closePath(); ctx.fill()
                            }
                    }
                    const d = page.dragLink
                    if (d) {
                        const b = page.byId[d.from], n = b.ports.length
                        ctx.strokeStyle = Theme.accent; ctx.setLineDash([5, 4])
                        curve(ctx, wx(page.px(b) + page.cardW * (d.port + 1) / (n + 1)), wy(page.py(b) + page.cardH), wx(d.x), wy(d.y))
                        ctx.setLineDash([])
                    }
                }
            }

            Item { // мир холста: карточки и «+» в координатах блоков
                id: world
                x: page.panX; y: page.panY
                scale: page.zoom; transformOrigin: Item.TopLeft

                Repeater { // «+» посреди связи — вставить шаг
                    model: {
                        page.posRev
                        const out = []
                        for (const b of page.blocks)
                            for (let p = 0; p < b.ports.length; ++p)
                                for (const to of b.ports[p]) {
                                    const t = page.byId[to]
                                    if (t && t.y > b.y + 8) out.push({ from: b.id, port: p, x: (page.px(b) + page.cardW * (p + 1) / (b.ports.length + 1) + page.px(t) + page.cardW / 2) / 2, y: (page.py(b) + page.cardH + page.py(t)) / 2 })
                                }
                        return out
                    }
                    AbstractButton {
                        id: plus
                        required property var modelData
                        x: modelData.x - 11; y: modelData.y - 11; width: 22; height: 22
                        hoverEnabled: true
                        opacity: hovered ? 1 : 0.85
                        background: Rectangle { radius: 11; color: plus.hovered ? Theme.accent : (Theme.light ? "white" : Qt.lighter(Theme.surface, 1.3)); border.width: 1; border.color: plus.hovered ? Theme.accent : Theme.line }
                        contentItem: Icon { name: "plus"; size: 14; color: plus.hovered ? "white" : Theme.inkSoft; anchors.centerIn: parent }
                        onClicked: { page.insert = { from: modelData.from, port: modelData.port }; picker.openAt(plus) }
                    }
                }

                Repeater {
                    model: page.blocks
                    ScenCard {
                        id: card
                        required property var modelData
                        b: modelData
                        meta: scenMeta
                        zoom: page.zoom
                        x: page.px(modelData); y: page.py(modelData)
                        selected: page.sel === modelData.id
                        onPicked: page.sel = modelData.id
                        onMoving: (nx, ny) => { page.pos[modelData.id] = { x: nx, y: ny }; page.posRev++ }
                        onMoved: (nx, ny) => { const sx = Math.round(nx / 4) * 4, sy = Math.round(ny / 4) * 4; if (sx !== modelData.x || sy !== modelData.y) Scen.moveBlock(modelData.id, sx, sy, true) }
                        onLinkDrag: (port, at, done) => {
                            if (!done) { page.dragLink = { from: modelData.id, port: port, x: at.x, y: at.y }; return }
                            page.dragLink = null
                            for (const t of page.blocks)
                                if (t.id !== modelData.id && at.x >= t.x - 8 && at.x <= t.x + page.cardW + 8 && at.y >= t.y - 8 && at.y <= t.y + page.cardH + 8) { Scen.link(modelData.id, port, t.id); break }
                        }
                    }
                }

                Rectangle { // куда встанет брошенный блок: подсветка шага, после которого он пойдёт
                    readonly property var t: page.dragStep.active && page.dragStep.target >= 0 ? page.byId[page.dragStep.target] : null
                    visible: t !== null
                    x: t ? page.px(t) - 6 : 0; y: t ? page.py(t) - 6 : 0
                    width: page.cardW + 12; height: page.cardH + 12; radius: Theme.r12 + 6
                    color: Qt.alpha(Theme.accent, 0.08); border.width: 2; border.color: Theme.ava
                }
            }

            // пусто
            Column {
                anchors.centerIn: parent
                visible: Scen.scenarios.length === 0
                spacing: Theme.s3
                Text { anchors.horizontalCenter: parent.horizontalCenter; text: qsTr("Сценариев пока нет"); font.family: Theme.font; font.pixelSize: 20 * Theme.k; font.weight: Font.DemiBold; color: Theme.ink }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter; horizontalAlignment: Text.AlignHCenter
                    text: qsTr("Собери цепочку из блоков слева или попроси %1: «собери сценарий…»").arg(scenMeta.who)
                    font.family: Theme.font; font.pixelSize: 14 * Theme.k; color: Theme.inkSoft
                }
                ZButton { anchors.horizontalCenter: parent.horizontalCenter; primary: true; text: qsTr("Новый сценарий"); onClicked: Scen.createScenario() }
            }
        }

        // шапка холста
        Item {
            id: head
            x: Theme.s5; y: Theme.s4
            width: parent.width - 2 * Theme.s5; height: 40
            visible: Scen.scenarios.length > 0
            readonly property var cur: Scen.scenarios[Scen.current] || ({ name: "", enabled: false, steps: 0 })
            AbstractButton {
                id: nameBtn
                height: parent.height; width: Math.min(nameRow.implicitWidth + 16, parent.width - tools.width - 16)
                hoverEnabled: true
                background: Rectangle { radius: Theme.r8; color: nameBtn.hovered || scenMenu.visible ? Theme.hover : "transparent" }
                contentItem: Row {
                    id: nameRow
                    leftPadding: 8; spacing: Theme.s2
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(implicitWidth, nameBtn.width - 90); elide: Text.ElideRight
                        text: head.cur.name; font.family: Theme.font; font.pixelSize: 22 * Theme.k; font.weight: Font.DemiBold; color: Theme.ink
                    }
                    Icon { anchors.verticalCenter: parent.verticalCenter; name: "chevron"; size: 16; color: Theme.inkSoft }
                    Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 7; height: 7; radius: 3.5; color: head.cur.enabled ? "#3DD68C" : Theme.inkMuted }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: (head.cur.enabled ? qsTr("включён") : qsTr("выключен")) + " · " + page.pl(qsTr("%n шаг(ов)", "", head.cur.steps), head.cur.steps, qsTr("шаг"), qsTr("шага"), qsTr("шагов"))
                        font.family: Theme.font; font.pixelSize: 13 * Theme.k; color: Theme.inkMuted
                    }
                }
                onClicked: scenMenu.open()
            }
            Row {
                id: tools
                anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.s2
                IconButton { diameter: 34; glyph: "undo"; enabled: Scen.canUndo; opacity: enabled ? 1 : 0.4; tip: qsTr("отменить (Ctrl+Z)"); onClicked: Scen.undo() }
                IconButton { diameter: 34; glyph: "tidy"; tip: qsTr("разложить ровно"); onClicked: { Scen.tidy(); Qt.callLater(page.fit) } }
                ZButton { text: qsTr("Проверить"); visible: board.width > 640; onClicked: Scen.test() }
                ZButton { primary: true; text: Scen.dirty ? qsTr("Сохранить") : qsTr("Сохранено"); enabled: Scen.dirty; onClicked: Scen.save() }
            }
        }

        // масштаб
        Rectangle {
            anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: Theme.s4
            width: zr.implicitWidth + 8; height: 40; radius: Theme.r12
            color: Theme.light ? Qt.rgba(1, 1, 1, 0.9) : Qt.lighter(Theme.surface, 1.1)
            border.width: 1; border.color: Theme.line
            visible: Scen.scenarios.length > 0
            Row {
                id: zr
                anchors.centerIn: parent
                IconButton { diameter: 32; glyph: "zoomOut"; tip: qsTr("мельче"); onClicked: page.zoomBy(1 / 1.15, view.width / 2, view.height / 2) }
                Text { width: 48; height: 32; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; text: Math.round(page.zoom * 100) + " %"; font.family: Theme.font; font.pixelSize: 12.5 * Theme.k; color: Theme.inkSoft }
                IconButton { diameter: 32; glyph: "zoomIn"; tip: qsTr("крупнее"); onClicked: page.zoomBy(1.15, view.width / 2, view.height / 2) }
                IconButton { diameter: 32; glyph: "fit"; tip: qsTr("показать всё"); onClicked: page.fit() }
            }
        }
    }

    // ───────────────────────── параметры шага
    ScenPanel {
        id: panel
        anchors.right: parent.right; anchors.rightMargin: page.pad
        y: page.pad; height: page.height - 2 * page.pad
        width: 368 * Theme.k
        visible: page.selBlock !== null
        b: page.selBlock
        meta: scenMeta
        index: page.blocks.filter(x => !x.trigger).findIndex(x => x.id === page.sel) + 1
        total: page.blocks.filter(x => !x.trigger).length
        onClosed: page.sel = -1
        onRemoved: page.sel = -1
        onDuplicated: (id) => page.sel = id
    }

    // ───────────────────────── меню: выбрать шаг для вставки
    Popup {
        id: picker
        width: 300; height: Math.min(page.height - 40, pl.implicitHeight + 16)
        padding: 8
        function openAt(item) {
            const p = item.mapToItem(page, item.width / 2, item.height)
            x = Math.max(8, Math.min(page.width - width - 8, p.x - width / 2))
            y = p.y + 6 + height > page.height - 8 ? Math.max(8, p.y - item.height - 6 - height) : p.y + 6
            open()
        }
        background: PopupBg {}
        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.fast } }
        exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: Theme.fast } }
        contentItem: Flickable {
            contentHeight: pl.implicitHeight; clip: true; boundsBehavior: Flickable.StopAtBounds
            StepList {
                id: pl; sm: scenMeta; width: parent.width; compact: true
                onChosen: (s) => { if (s === 7 || s === 8) page.addStep(s); else page.addStep(s, page.insert ? page.insert.from : undefined, page.insert ? page.insert.port : 0); picker.close() }
            }
        }
    }

    // ───────────────────────── меню: сценарии
    Popup {
        id: scenMenu
        x: board.x + head.x; y: board.y + head.y + head.height + 6
        width: 340; height: Math.min(page.height - y - 16, sm.implicitHeight + 16)
        padding: 8
        background: PopupBg {}
        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.fast } }
        exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: Theme.fast } }
        property bool confirm: false
        onOpened: { confirm = false; nameEdit.text = (Scen.scenarios[Scen.current] || {}).name || "" }
        contentItem: Flickable {
            contentHeight: sm.implicitHeight; clip: true; boundsBehavior: Flickable.StopAtBounds
            Column {
                id: sm
                width: parent.width
                spacing: 2
                ZField { id: nameEdit; width: parent.width; placeholderText: qsTr("Название сценария"); onCommitted: (t) => Scen.rename(t) }
                Item { width: 1; height: 4 }
                Repeater {
                    model: Scen.scenarios
                    AbstractButton {
                        id: srow
                        required property var modelData
                        required property int index
                        width: sm.width; height: 38
                        hoverEnabled: true
                        background: Rectangle { radius: Theme.r8; color: srow.index === Scen.current ? Theme.accentSoft : srow.hovered ? Theme.hover : "transparent" }
                        contentItem: Item {
                            Text {
                                x: Theme.s2; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 70; elide: Text.ElideRight
                                text: srow.modelData.name; font.family: Theme.font; font.pixelSize: 14.5 * Theme.k; color: srow.modelData.enabled ? Theme.ink : Theme.inkMuted
                            }
                            Toggle {
                                anchors.right: parent.right; anchors.rightMargin: Theme.s2; anchors.verticalCenter: parent.verticalCenter
                                checked: srow.modelData.enabled; onToggled: Scen.setEnabled(srow.index, checked)
                            }
                        }
                        onClicked: { Scen.current = srow.index; scenMenu.close() }
                    }
                }
                Rectangle { width: parent.width; height: 1; color: Theme.line }
                ZButton { width: parent.width; text: qsTr("Новый сценарий"); onClicked: { Scen.createScenario(); scenMenu.close() } }
                ZButton {
                    width: parent.width; danger: true
                    text: scenMenu.confirm ? qsTr("Точно удалить «%1»?").arg((Scen.scenarios[Scen.current] || {}).name || "") : qsTr("Удалить сценарий")
                    onClicked: { if (!scenMenu.confirm) { scenMenu.confirm = true; return } Scen.removeScenario(Scen.current); scenMenu.close() }
                }
            }
        }
    }

    // призрак перетаскиваемого блока
    Rectangle {
        id: ghost
        readonly property var m: page.dragStep.step >= 0 ? scenMeta.step(page.dragStep.step) : null
        readonly property var g: m ? Prefs.glyphById(m.glyph, m.tone) : null
        visible: page.dragStep.active && m !== null
        z: 100
        x: page.dragStep.x - 20; y: page.dragStep.y - height / 2
        width: gr.implicitWidth + 28; height: 44; radius: 22
        color: Theme.light ? Qt.rgba(1, 1, 1, 0.92) : Qt.rgba(0.11, 0.11, 0.13, 0.92)
        border.width: 1; border.color: page.dragStep.over ? Theme.ava : Theme.glassEdge
        opacity: page.dragStep.over ? 1 : 0.75
        scale: visible ? 1 : 0.8
        Behavior on scale { NumberAnimation { duration: Theme.fast; easing.type: Easing.OutBack } }
        Rectangle { anchors.fill: parent; anchors.margins: -8; radius: height / 2; z: -1; color: "transparent"
                    border.width: 8; border.color: Qt.alpha(Theme.accent, page.dragStep.over ? 0.22 : 0.08) }
        Row {
            id: gr
            x: 8; anchors.verticalCenter: parent.verticalCenter; spacing: Theme.s2
            Rectangle { width: 28; height: 28; radius: 14; color: ghost.g ? Qt.alpha(ghost.g.tone, 0.18) : "transparent"
                        Image { anchors.centerIn: parent; source: ghost.g ? ghost.g.src : ""; sourceSize: Qt.size(16, 16); width: 16; height: 16 } }
            Text { anchors.verticalCenter: parent.verticalCenter; rightPadding: 6; text: ghost.m ? ghost.m.name : ""
                   font.family: Theme.font; font.pixelSize: 14 * Theme.k; font.weight: Font.DemiBold; color: Theme.ink }
        }
    }
}
