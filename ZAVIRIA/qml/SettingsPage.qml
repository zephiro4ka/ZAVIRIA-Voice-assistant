import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Настройки (минимализм): колонка до 760 по центру, поиск, вкладки «Приложение / Поверх экрана»,
// карточка Ави, группы-строки → страницы (SettingsData). Назад — стрелка, Esc или боковая кнопка мыши.
Item {
    id: page
    readonly property alias searchField: search
    property int tab: 0
    property int shownTab: 0      // что выделено в переключателе — сразу; tab (список) меняется посреди перехода
    property real listX: 0
    property real listA: 1
    onTabChanged: shownTab = tab
    // смена вкладки: старый список уходит в сторону и гаснет, новый въезжает с другой стороны
    function switchTab(v) {
        if (v === tab && !tabSwap.running) return
        shownTab = v
        tabSwap.dir = v > tab ? 1 : -1
        tabSwap.target = v
        tabSwap.restart()
    }
    SequentialAnimation {
        id: tabSwap
        property int dir: 1
        property int target: 0
        ParallelAnimation {
            NumberAnimation { target: page; property: "listX"; to: -36 * tabSwap.dir * Theme.k; duration: 150; easing.type: Easing.InCubic }
            NumberAnimation { target: page; property: "listA"; to: 0; duration: 150; easing.type: Easing.InCubic }
        }
        ScriptAction { script: { page.tab = tabSwap.target; page.shownTab = tabSwap.target; page.listX = 48 * tabSwap.dir * Theme.k } }
        ParallelAnimation {
            NumberAnimation { target: page; property: "listX"; to: 0; duration: 380; easing.type: Easing.OutQuint }
            NumberAnimation { target: page; property: "listA"; to: 1; duration: 300; easing.type: Easing.OutCubic }
        }
    }
    property string pageId: ""
    property var trail: []
    property string query: ""
    readonly property var info: pageId ? SettingsData.pages[pageId] : null
    readonly property real colW: Math.min(760 * Theme.k, width - 2 * Theme.s6)

    function open(id) { trail = trail.concat([pageId]); pageId = id; flick.contentY = 0; slide.restart() }
    function back() {
        if (query.length) { search.text = ""; return true }
        if (!pageId) return false
        const t = trail.slice(); pageId = t.length ? t.pop() : ""; trail = t; flick.contentY = 0; slide.restart(); return true
    }
    function openFromIsland() { tab = 1; trail = []; pageId = "island"; slide.restart() }
    Component.onCompleted: if (typeof startPage === "string" && startPage.length) { if (SettingsData.pages[startPage]) { tab = ["island", "pie", "keys", "translate", "search", "shot", "load"].indexOf(startPage) >= 0 ? 1 : 0; pageId = startPage } else if (startPage === "overlay") tab = 1 }

    Keys.onEscapePressed: (e) => { e.accepted = back() }
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.BackButton; onClicked: page.back() }

    Rectangle { anchors.fill: parent; color: Theme.bg; opacity: Theme.light ? 0.35 : 0.4 } // фон «Графит» спокойный — хватает лёгкой пелены

    Flickable {
        id: flick
        SmoothWheel { flick: flick }
        anchors.fill: parent
        contentWidth: width
        contentHeight: body.y + body.height + 48 * Theme.k
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        // шапка
        Item {
            id: header
            x: (page.width - page.colW) / 2; y: Theme.s6
            width: page.colW
            height: page.pageId ? 56 * Theme.k : listHead.implicitHeight
            Column {
                id: listHead
                visible: !page.pageId
                width: parent.width
                spacing: Theme.s4
                Row {
                    spacing: Theme.s3
                    Text { text: qsTr("Настройки"); font.family: Theme.font; font.pixelSize: 34 * Theme.k; font.weight: Font.Bold; font.letterSpacing: -1; color: Theme.ink }
                    Text { anchors.baseline: parent.children[0].baseline; text: qsTr("всё под рукой"); font.family: Theme.font; font.pixelSize: Theme.fSmall; color: Theme.inkMuted }
                }
                ZField {
                    id: search
                    width: parent.width; height: 46 * Theme.k
                    leftPadding: 44 * Theme.k
                    font.pixelSize: 15 * Theme.k
                    placeholderText: qsTr("Найти настройку")
                    onTextChanged: page.query = text.trim().toLowerCase()
                    Icon { x: 16 * Theme.k; anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 18 * Theme.k; color: Theme.inkMuted }
                }
            }
            Row {
                visible: !!page.pageId
                anchors.verticalCenter: parent.verticalCenter
                spacing: Theme.s2
                IconButton { anchors.verticalCenter: parent.verticalCenter; glyph: "back"; diameter: 36 * Theme.k; tip: qsTr("назад"); onClicked: page.back() }
                Text { anchors.verticalCenter: parent.verticalCenter; text: page.info ? page.info.name : ""
                       font.family: Theme.font; font.pixelSize: 28 * Theme.k; font.weight: Font.Bold; color: Theme.ink }
            }
            Toggle {
                visible: !!(page.info && page.info.headToggle)
                anchors.right: parent.right; anchors.rightMargin: Theme.s4; anchors.verticalCenter: parent.verticalCenter
                checked: { Prefs.rev; const v = page.info && page.info.headToggle ? Prefs.get(page.info.headToggle, "1") : false; return v === true || v === "1" }
                onToggled: Prefs.set(page.info.headToggle, checked)
            }
        }

        Column {
            id: body
            x: (page.width - page.colW) / 2 + offset
            y: header.y + header.height + Theme.s4
            width: page.colW
            spacing: Theme.s5
            property real offset: 0
            NumberAnimation { id: slide; target: body; property: "offset"; from: 24; to: 0; duration: Theme.normal; easing.type: Theme.ease }
            OpacityAnimator on opacity { id: fade; running: false; from: 0; to: 1; duration: Theme.normal }
            Connections { target: slide; function onStarted() { fade.restart() } }

            // вкладки
            Segmented {
                visible: !page.pageId && !page.query
                anchors.horizontalCenter: parent.horizontalCenter
                height: 38 * Theme.k
                model: [{ text: qsTr("Приложение"), value: 0 }, { text: qsTr("Поверх экрана"), value: 1 }]
                value: page.shownTab
                onPicked: (v) => page.switchTab(v)
            }

            // список вкладки
            AccountCard { visible: !page.pageId && !page.query && page.tab === 0; width: parent.width
                          opacity: page.listA; transform: Translate { x: page.listX } }
            Flow {
                visible: !page.pageId && !page.query
                opacity: page.listA; transform: Translate { x: page.listX }
                width: parent.width
                spacing: Theme.s5
                Repeater {
                    model: page.tab === 0 ? SettingsData.appGroups : SettingsData.overlayGroups
                    SettingsGroup {
                        id: grp
                        required property var modelData
                        width: modelData.half && page.colW >= 700 * Theme.k ? (page.colW - Theme.s5) / 2 : page.colW
                        caption: modelData.caption
                        SettingRow {
                            visible: grp.modelData.allToggle === true
                            width: parent.width
                            title: qsTr("Все инструменты поверх окон"); hint: qsTr("Выключено — островок, окно нагрузки и круговое меню прячутся")
                            glyphTitle: "Оверлей"
                            Toggle { checked: (Prefs.rev, Prefs.get("overlay/all", "1") === "1"); onToggled: Prefs.set("overlay/all", checked) }
                        }
                        Repeater {
                            model: grp.modelData.pages
                            SettingRow {
                                required property var modelData
                                readonly property var p: SettingsData.pages[modelData]
                                width: parent.width
                                title: p.name; hint: p.about
                                link: true
                                onClicked: page.open(modelData)
                                Toggle {
                                    visible: page.tab === 1 && !!parent.parent.p.headToggle
                                    width: visible ? implicitWidth : 0
                                    checked: { Prefs.rev; const h = parent.parent.p.headToggle; const v = h ? Prefs.get(h, "1") : false; return v === true || v === "1" }
                                    onToggled: Prefs.set(parent.parent.p.headToggle, checked)
                                }
                            }
                        }
                    }
                }
            }

            // поиск по всем страницам
            Repeater {
                model: page.query ? Object.keys(SettingsData.pages) : []
                SettingsGroup {
                    id: found
                    required property var modelData
                    readonly property var p: SettingsData.pages[modelData]
                    readonly property var hits: p.rows.filter(d => d.t.toLowerCase().indexOf(page.query) >= 0 || (d.h || "").toLowerCase().indexOf(page.query) >= 0)
                    visible: hits.length > 0
                    width: page.colW
                    caption: p.name
                    Repeater { model: found.hits; SettingLine { required property var modelData; d: modelData; rows: found.p.rows; onOpenPage: (id) => page.open(id) } }
                }
            }
            Text {
                visible: page.query.length > 0 && !Object.keys(SettingsData.pages).some(k => SettingsData.pages[k].rows.some(d => d.t.toLowerCase().indexOf(page.query) >= 0))
                text: qsTr("Ничего не нашлось"); font.family: Theme.font; font.pixelSize: Theme.fBody; color: Theme.inkMuted
            }

            // открытая страница
            SettingsGroup {
                id: mainGroup
                visible: !!page.info && !page.query
                width: page.colW
                Repeater {
                    model: page.info && !page.query ? page.info.rows.filter(d => !d.more && !d.compact) : []
                    SettingLine { required property var modelData; d: modelData; rows: page.info.rows; onOpenPage: (id) => page.open(id) }
                }
            }
            SettingsGroup {
                id: compactGroup
                readonly property var items: page.info && !page.query ? page.info.rows.filter(d => d.compact) : []
                visible: items.length > 0
                width: page.colW
                Grid {
                    width: parent.width
                    columns: page.colW >= 600 * Theme.k ? 2 : 1
                    Repeater {
                        model: compactGroup.items
                        SettingRow {
                            id: cell
                            required property var modelData
                            width: parent.width / parent.columns
                            title: modelData.t; compact: true
                            SettingControl { d: cell.modelData }
                        }
                    }
                }
            }
            SettingsGroup {
                id: more
                property bool open: false
                readonly property var items: page.info && !page.query ? page.info.rows.filter(d => d.more) : []
                visible: items.length > 0
                width: page.colW
                Connections { target: page; function onPageIdChanged() { more.open = false } }
                SettingRow {
                    width: parent.width
                    title: qsTr("Дополнительно · %1").arg(more.items.length)
                    glyphTitle: "Дополнительно"
                    link: true
                    onClicked: more.open = !more.open
                }
                Repeater {
                    model: more.open ? more.items : []
                    SettingLine { required property var modelData; d: modelData; rows: page.info.rows; onOpenPage: (id) => page.open(id) }
                }
            }
        }
    }
}
