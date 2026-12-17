import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Установщик для Linux (ZAVIRIA-Setup.run → ZAVIRIA --install), вид «Островок»: фон и линия Ави как у программы,
// сверху островок с ходом установки. Честно: ничего лишнего не включено, каждый модуль виден и настраивается здесь же;
// «Отмена» работает и во время копирования — после неё ничего не остаётся.
Window {
    id: win
    width: 760; height: 680
    minimumWidth: 640; minimumHeight: 580
    visible: true
    title: qsTr("Установка ZAVIRIA")
    color: "#0C0C0E"

    readonly property color ink: "#F2F2F4"
    readonly property color muted: Qt.rgba(1, 1, 1, 0.50)
    readonly property color faint: Qt.rgba(1, 1, 1, 0.38)
    readonly property color accent: "#8C6CFF"
    readonly property color danger: "#ff9fb0"
    readonly property string font: "Inter"
    readonly property string fontHero: "Inter Display"
    property bool askCancel: false

    // модули: ключ настройки → включён ли; у некоторых — главная настройка
    property var modules: [
        { key: "overlay/notch", title: qsTr("Островок"), hint: qsTr("Музыка, текст песен, таймеры и загрузки у края экрана"), on: true,
          optKey: "overlay/notch_along", opts: [[qsTr("слева"), "0"], [qsTr("по центру"), "500"], [qsTr("справа"), "1000"]], opt: 1 },
        { key: "pie/enabled", title: qsTr("Круговое меню"), hint: qsTr("Любимые программы вокруг курсора"), on: false },
        { key: "overlay/res", title: qsTr("Окно нагрузки"), hint: qsTr("Процессор и память поверх игр"), on: false,
          optKey: "overlay/res_detail", opts: [[qsTr("базовое"), "0"], [qsTr("обычное"), "1"], [qsTr("подробное"), "2"]], opt: 1 },
        { key: "translate/enabled", title: qsTr("Переводчик экрана"), hint: qsTr("Выдели текст — рядом появится перевод"), on: false,
          optKey: "translate/engine", opts: [[qsTr("быстро"), "fast"], [qsTr("нейросетью"), "ai"]], opt: 0 },
        { key: "keys/mouse", title: qsTr("Мышь поверх игры"), hint: qsTr("Зажал Ctrl + ` — курсор свободен, можно переключить трек"), on: false },
        { key: "discord/enabled", title: qsTr("Статус в Discord"), hint: qsTr("Друзья видят, что у тебя играет"), on: false }
    ]
    property bool menu: true
    property bool autostart: false

    // шаги до установки: 0 — модули, 1 — папка. При обновлении модули не спрашиваем
    property int page: Setup.update ? 1 : 0
    readonly property bool choosing: Setup.state === 0 || Setup.state === 3
    readonly property int stepCount: Setup.update ? 2 : 3
    readonly property int stepNow: choosing ? (Setup.update ? 0 : page) : stepCount - 1
    readonly property bool roomOk: Setup.freeMb < 0 || Setup.freeMb >= Setup.needMb

    function toggleModule(i) { const m = win.modules.slice(); m[i] = Object.assign({}, m[i], { on: !m[i].on }); win.modules = m }
    function pickOpt(i, o) { const m = win.modules.slice(); m[i] = Object.assign({}, m[i], { opt: o }); win.modules = m }
    function next() {
        if (!choosing) return
        if (page === 0) { page = 1; return }
        if (!roomOk) return
        Setup.target = path.text
        const map = {}
        for (const m of win.modules) {
            map[m.key] = m.on
            if (m.on && m.optKey) map[m.optKey] = m.opts[m.opt][1]
        }
        Setup.start(map, win.menu, win.autostart)
    }
    function size(mb) { // 850 МБ, 1,6 ГБ, 1,4 ТБ
        if (mb < 1000) return Math.max(1, Math.round(mb)) + qsTr(" МБ")
        if (mb < 1000 * 1024) return (mb / 1024).toLocaleString(Qt.locale(), "f", mb < 10240 ? 1 : 0) + qsTr(" ГБ")
        return (mb / 1048576).toLocaleString(Qt.locale(), "f", 1) + qsTr(" ТБ")
    }
    function back() { if (choosing && page === 1 && !Setup.update) page = 0 }

    onClosing: (close) => {
        if (Setup.state === 1) { close.accepted = false; askCancel = true }
    }
    Connections {
        target: Setup
        function onChanged() { if (Setup.state === 4 && win.askCancel === false && closingAfterCancel) Qt.quit() }
    }
    property bool closingAfterCancel: false

    component Label_: Text { font.family: win.font; color: win.ink; wrapMode: Text.Wrap }

    // белая кнопка-капсула — главное действие экрана
    component MainBtn: Rectangle {
        id: b
        property alias text: t.text
        signal clicked()
        width: Math.max(220, t.implicitWidth + 64); height: 50; radius: 25
        activeFocusOnTab: true
        color: !enabled ? Qt.rgba(1, 1, 1, 0.12) : ma.pressed ? "#D9D9DF" : ma.containsMouse ? "#FFFFFF" : win.ink
        scale: ma.pressed ? 0.97 : 1
        Behavior on color { ColorAnimation { duration: 120 } }
        Behavior on scale { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
        Rectangle { anchors.fill: parent; anchors.margins: -4; radius: parent.radius + 4; color: "transparent"
                    border.width: 2; border.color: win.accent; visible: b.activeFocus }
        Text { id: t; anchors.centerIn: parent; font.family: win.font; font.pixelSize: 15; font.weight: Font.DemiBold
               color: b.enabled ? "#0C0C0E" : win.faint }
        MouseArea { id: ma; anchors.fill: parent; hoverEnabled: true; cursorShape: b.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    onClicked: if (b.enabled) b.clicked() }
        Keys.onReturnPressed: if (enabled) clicked()
        Keys.onSpacePressed: if (enabled) clicked()
    }
    // тихая кнопка-ссылка под главной
    component LinkBtn: Text {
        id: l
        signal clicked()
        property bool warn: false
        activeFocusOnTab: true
        font.family: win.font; font.pixelSize: 13; font.underline: activeFocus
        color: warn ? (lm.containsMouse ? "#ffc2cd" : win.danger) : lm.containsMouse ? win.ink : win.muted
        Behavior on color { ColorAnimation { duration: 120 } }
        MouseArea { id: lm; anchors.fill: parent; anchors.margins: -8; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: l.clicked() }
        Keys.onReturnPressed: clicked()
        Keys.onSpacePressed: clicked()
    }
    // карточка-переключатель: нажал — загорелась
    component Tile: Rectangle {
        id: tile
        property string title
        property string hint
        property bool on: false
        property var opts: null
        property int opt: 0
        signal toggled()
        signal picked(int index)
        readonly property bool expanded: on && !!opts
        height: expanded ? 128 : 84; radius: 22
        activeFocusOnTab: true
        color: on ? (tm.containsMouse ? Qt.rgba(1, 1, 1, 0.13) : Qt.rgba(1, 1, 1, 0.10))
                  : (tm.containsMouse ? Qt.rgba(1, 1, 1, 0.06) : Qt.rgba(1, 1, 1, 0.035))
        border.width: 1; border.color: activeFocus ? win.accent : on ? Qt.rgba(1, 1, 1, 0.22) : Qt.rgba(1, 1, 1, 0.06)
        scale: tm.pressed ? 0.98 : 1
        clip: true
        Behavior on height { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
        Behavior on color { ColorAnimation { duration: 140 } }
        Behavior on scale { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
        MouseArea { id: tm; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: tile.toggled() }
        Keys.onSpacePressed: toggled()
        Keys.onReturnPressed: toggled()
        Rectangle { // круг: «+» или галка
            x: 16; y: 22; width: 40; height: 40; radius: 20
            color: tile.on ? win.accent : Qt.rgba(1, 1, 1, 0.06)
            scale: tile.on ? 1 : 0.92
            Behavior on color { ColorAnimation { duration: 160 } }
            Behavior on scale { NumberAnimation { duration: 260; easing.type: Easing.OutBack } }
            Text { anchors.centerIn: parent; text: tile.on ? "✓" : "+"; font.family: win.font; font.pixelSize: 17; font.weight: Font.Bold
                   color: tile.on ? "white" : win.muted }
        }
        Label_ { x: 70; y: 20; width: parent.width - 86; text: tile.title; font.pixelSize: 15; font.weight: Font.DemiBold; elide: Text.ElideRight; wrapMode: Text.NoWrap }
        Label_ { x: 70; y: 44; width: parent.width - 86; text: tile.hint; color: win.muted; font.pixelSize: 13; elide: Text.ElideRight; wrapMode: Text.NoWrap }
        Row { // главная настройка модуля — только у включённого
            x: 70; y: 84; spacing: 6
            opacity: tile.expanded ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: 160 } }
            Repeater {
                model: tile.opts || []
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    readonly property bool sel: tile.opt === index
                    width: Math.min(96, (tile.width - 86 - 12) / 3); height: 28; radius: 14
                    color: sel ? win.ink : om.containsMouse ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(1, 1, 1, 0.07)
                    Behavior on color { ColorAnimation { duration: 120 } }
                    Text { anchors.centerIn: parent; width: parent.width - 8; horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight
                           text: modelData[0]; font.family: win.font; font.pixelSize: 12; font.weight: Font.Medium
                           color: parent.sel ? "#0C0C0E" : win.ink }
                    MouseArea { id: om; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: tile.picked(parent.index) }
                }
            }
        }
    }

    // фон программы: графит и линия Ави. 30 кадров в секунду и только пока окно в фокусе
    ShaderEffect {
        id: bg
        anchors.fill: parent
        property real time: 6
        property real aspect: width / Math.max(1, height)
        property real light: 0
        property real level: Setup.state === 1 ? Setup.progress : Setup.state === 2 ? 1 : 0
        property color topColor: "#0C0C0E"
        property color bottomColor: "#17161B"
        property real style: 0
        fragmentShader: "qrc:/shaders/graphite.frag.qsb"
        Behavior on level { NumberAnimation { duration: 400 } }
    }
    Timer {
        interval: 33; repeat: true; running: win.active && win.visibility !== Window.Minimized
        property double last: Date.now()
        onRunningChanged: last = Date.now()
        onTriggered: { const now = Date.now(); bg.time = (bg.time + Math.min(0.1, (now - last) / 1000) * 0.6) % 48.0; last = now }
    }

    // островок: шаг, ход установки, итог
    Rectangle {
        id: island
        anchors.horizontalCenter: parent.horizontalCenter
        y: 16; height: 44; radius: 22; color: "#000000"
        border.width: 1; border.color: Qt.rgba(1, 1, 1, 0.06)
        width: islandRow.implicitWidth + 24
        Behavior on width { NumberAnimation { duration: 380; easing.type: Easing.OutCubic } }
        clip: true
        Row {
            id: islandRow
            x: 10; anchors.verticalCenter: parent.verticalCenter; spacing: 10
            Image { source: "qrc:/img/logo.png"; width: 26; height: 26; anchors.verticalCenter: parent.verticalCenter; mipmap: true; smooth: true }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                font.family: win.font; font.pixelSize: 13; font.weight: Font.Medium; color: win.ink; font.features: { "tnum": 1 }
                text: Setup.state === 1 ? qsTr("Ставлю · %1%").arg(Math.round(Setup.progress * 100))
                    : Setup.state === 2 ? qsTr("Готово")
                    : Setup.state === 4 ? qsTr("Отменено")
                    : Setup.state === 3 ? qsTr("Не получилось")
                    : qsTr("Шаг %1 из %2 · %3").arg(win.stepNow + 1).arg(win.stepCount)
                                           .arg(win.page === 0 ? qsTr("модули") : qsTr("папка"))
            }
            Item { width: 4; height: 1 }
            Row { // точки шагов; во время установки — полоска хода
                visible: Setup.state !== 1
                anchors.verticalCenter: parent.verticalCenter; spacing: 4
                Repeater {
                    model: win.stepCount
                    Rectangle {
                        required property int index
                        width: index === win.stepNow && Setup.state !== 2 ? 18 : 6; height: 6; radius: 3
                        color: Setup.state === 2 || index < win.stepNow ? win.accent : index === win.stepNow ? win.ink : Qt.rgba(1, 1, 1, 0.2)
                        Behavior on width { NumberAnimation { duration: 260; easing.type: Easing.OutCubic } }
                        Behavior on color { ColorAnimation { duration: 200 } }
                    }
                }
            }
            Rectangle {
                visible: Setup.state === 1
                anchors.verticalCenter: parent.verticalCenter
                width: 90; height: 6; radius: 3; color: Qt.rgba(1, 1, 1, 0.14)
                Rectangle { height: parent.height; radius: 3; color: win.accent; width: parent.width * Setup.progress
                            Behavior on width { NumberAnimation { duration: 200 } } }
            }
            Item { width: 2; height: 1 }
        }
    }

    // заголовок экрана
    Column {
        id: heading
        anchors.horizontalCenter: parent.horizontalCenter
        y: choosing ? 96 : Math.max(120, (win.height - 300) / 2)
        Behavior on y { NumberAnimation { duration: 380; easing.type: Easing.OutCubic } }
        width: Math.min(win.width - 80, 620)
        spacing: 10
        Label_ {
            width: parent.width; horizontalAlignment: Text.AlignHCenter
            font.family: win.fontHero; font.pixelSize: win.width < 700 ? 32 : 38; font.weight: Font.Black; font.letterSpacing: -0.8
            text: Setup.state === 1 ? qsTr("Ставлю ZAVIRIA")
                : Setup.state === 2 ? qsTr("Готово!")
                : Setup.state === 4 ? qsTr("Отменено")
                : win.page === 0 ? qsTr("Что включить сразу?")
                : Setup.update ? qsTr("Обновить ZAVIRIA?") : qsTr("Куда поставить?")
        }
        Label_ {
            width: parent.width; horizontalAlignment: Text.AlignHCenter; color: win.muted; font.pixelSize: 14
            text: Setup.state === 1 || Setup.state === 4 ? Setup.stage
                : Setup.state === 2 ? qsTr("Ави ждёт — скажи «Ави» или напиши в строке.")
                : win.page === 0 ? qsTr("Нажми, чтобы включить. Остальное — потом в настройках.")
                : Setup.update ? qsTr("Новая версия встанет на место старой. Настройки, чаты и модели останутся.")
                : qsTr("Пароль не нужен: всё живёт в твоей домашней папке.")
        }
    }

    // шаг «модули»
    Flickable {
        id: modsView
        visible: choosing && win.page === 0
        anchors { left: parent.left; right: parent.right; top: heading.bottom; bottom: actions.top; topMargin: 28; bottomMargin: 16 }
        contentHeight: grid.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        Column { // по две карточки в ряд, ряд по высоте старшей — раскрытая карточка не оставляет дыр
            id: grid
            x: (modsView.width - width) / 2
            width: Math.min(modsView.width - 80, 620)
            spacing: 12
            Repeater {
                model: Math.ceil(win.modules.length / 2)
                Row {
                    id: pair
                    required property int index
                    spacing: 12
                    Repeater {
                        model: 2
                        Tile {
                            required property int index
                            readonly property int mi: pair.index * 2 + index
                            readonly property var m: win.modules[mi] || ({})
                            visible: mi < win.modules.length
                            width: (grid.width - 12) / 2
                            title: m.title || ""; hint: m.hint || ""; on: !!m.on; opts: m.opts || null; opt: m.opt || 0
                            onToggled: win.toggleModule(mi)
                            onPicked: (o) => win.pickOpt(mi, o)
                        }
                    }
                }
            }
        }
    }

    // шаг «папка»
    Column {
        id: folderView
        visible: choosing && win.page === 1
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: heading.bottom; anchors.topMargin: 28
        width: Math.min(win.width - 80, 620)
        spacing: 12
        Rectangle {
            width: parent.width; height: 56; radius: 22
            color: Qt.rgba(1, 1, 1, path.activeFocus ? 0.08 : 0.05)
            border.width: 1; border.color: path.activeFocus ? win.accent : Qt.rgba(1, 1, 1, 0.08)
            Behavior on color { ColorAnimation { duration: 140 } }
            Text { x: 20; anchors.verticalCenter: parent.verticalCenter; text: "⌂"; font.pixelSize: 18; color: win.muted }
            TextInput {
                id: path
                anchors { fill: parent; leftMargin: 48; rightMargin: 20 }
                verticalAlignment: TextInput.AlignVCenter
                text: Setup.target; font.family: win.font; font.pixelSize: 14; color: win.ink
                selectByMouse: true; selectionColor: Qt.alpha(win.accent, 0.6); clip: true
                onEditingFinished: Setup.target = text
                Keys.onReturnPressed: win.next()
            }
        }
        Label_ {
            width: parent.width; font.pixelSize: 13; leftPadding: 20
            color: win.roomOk ? win.muted : win.danger
            font.features: { "tnum": 1 }
            text: qsTr("Нужно %1, свободно %2").arg(win.size(Setup.needMb)).arg(Setup.freeMb < 0 ? "?" : win.size(Setup.freeMb))
                  + (win.roomOk ? "" : qsTr(" — не хватает места"))
        }
        Item { width: 1; height: 4 }
        Row {
            visible: !Setup.update
            spacing: 12
            Tile { width: (folderView.width - 12) / 2; title: qsTr("Значок в меню"); hint: qsTr("ZAVIRIA среди приложений"); on: win.menu; onToggled: win.menu = !win.menu }
            Tile { width: (folderView.width - 12) / 2; title: qsTr("С системой"); hint: qsTr("Запускать при входе"); on: win.autostart; onToggled: win.autostart = !win.autostart }
        }
        Label_ { visible: Setup.state === 3; width: parent.width; horizontalAlignment: Text.AlignHCenter; text: Setup.stage; color: win.danger; font.pixelSize: 14 }
    }

    // ход установки: крупные цифры
    Text {
        visible: Setup.state === 1
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: heading.bottom; anchors.topMargin: 24
        text: Math.round(Setup.progress * 100) + "%"
        font.family: win.fontHero; font.pixelSize: 72; font.weight: Font.Black; font.features: { "tnum": 1 }
        color: win.ink; opacity: 0.9
    }

    // действия внизу: одна главная кнопка и тихая ссылка
    Column {
        id: actions
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom; anchors.bottomMargin: 28
        spacing: 14
        MainBtn {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: Setup.state !== 1 && Setup.state !== 4
            enabled: !(choosing && win.page === 1) || win.roomOk
            text: Setup.state === 2 ? qsTr("Запустить")
                : win.page === 0 ? qsTr("Дальше  →")
                : Setup.state === 3 ? qsTr("Попробовать ещё")
                : Setup.update ? qsTr("Обновить") : qsTr("Установить")
            onClicked: Setup.state === 2 ? (Setup.launch(), Setup.quit()) : win.next()
        }
        LinkBtn {
            anchors.horizontalCenter: parent.horizontalCenter
            warn: Setup.state === 1
            text: Setup.state === 1 ? qsTr("Отменить")
                : choosing && win.page === 1 && !Setup.update ? qsTr("Назад")
                : qsTr("Закрыть")
            onClicked: Setup.state === 1 ? (win.askCancel = true)
                     : choosing && win.page === 1 && !Setup.update ? win.back()
                     : Setup.quit()
        }
    }

    // предупреждение об отмене
    Rectangle {
        visible: opacity > 0
        opacity: win.askCancel ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 160 } }
        anchors.fill: parent; color: Qt.rgba(0, 0, 0, 0.6); z: 10
        MouseArea { anchors.fill: parent }
        Rectangle {
            anchors.centerIn: parent; width: Math.min(420, win.width - 48); height: dlg.implicitHeight + 48; radius: 24
            color: "#16161A"; border.width: 1; border.color: Qt.rgba(1, 1, 1, 0.08)
            scale: win.askCancel ? 1 : 0.96
            Behavior on scale { NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
            Column {
                id: dlg
                x: 24; y: 24; width: parent.width - 48; spacing: 10
                Label_ { width: parent.width; text: qsTr("Прервать установку?"); font.family: win.fontHero; font.pixelSize: 20; font.weight: Font.Bold }
                Label_ { width: parent.width; text: qsTr("Всё, что успело скопироваться, будет удалено."); color: win.muted; font.pixelSize: 14 }
                Item { width: 1; height: 8 }
                Row {
                    anchors.right: parent.right; spacing: 20
                    LinkBtn { anchors.verticalCenter: parent.verticalCenter; warn: true; text: qsTr("Прервать"); onClicked: { win.askCancel = false; Setup.cancel() } }
                    MainBtn { width: 160; text: qsTr("Продолжить"); onClicked: win.askCancel = false }
                }
            }
        }
    }
}
