import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Установщик для Linux (ZAVIRIA-Setup.run → ZAVIRIA --install). Честно: ничего лишнего не включено,
// каждый модуль виден и настраивается здесь же; «Отмена» работает и во время копирования — после неё ничего не остаётся.
Window {
    id: win
    width: 760; height: 680
    minimumWidth: 640; minimumHeight: 560
    visible: true
    title: qsTr("Установка ZAVIRIA")
    color: "#111114"

    readonly property color card: "#1a1a20"
    readonly property color line: "#2a2a33"
    readonly property color ink: "#f3f3f7"
    readonly property color muted: "#9a9aa8"
    readonly property color accent: "#7c5cff"
    readonly property string font: "Inter"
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

    onClosing: (close) => {
        if (Setup.state === 1) { close.accepted = false; askCancel = true }
    }
    Connections {
        target: Setup
        function onChanged() { if (Setup.state === 4 && win.askCancel === false && closingAfterCancel) Qt.quit() }
    }
    property bool closingAfterCancel: false

    component Label_: Text { font.family: win.font; color: win.ink; wrapMode: Text.Wrap }
    component Btn: Rectangle {
        id: b
        property alias text: t.text
        property bool primary: false
        property bool danger: false
        signal clicked()
        implicitWidth: Math.max(120, t.implicitWidth + 40); implicitHeight: 40; radius: 12
        color: !enabled ? "#24242b" : primary ? (ma.containsMouse ? Qt.lighter(win.accent, 1.12) : win.accent)
                                      : danger ? (ma.containsMouse ? "#5a2230" : "#3a1a22") : (ma.containsMouse ? "#2a2a33" : "#202027")
        border.width: primary ? 0 : 1; border.color: win.line
        opacity: enabled ? 1 : 0.5
        Behavior on color { ColorAnimation { duration: 120 } }
        Text { id: t; anchors.centerIn: parent; font.family: win.font; font.pixelSize: 14; font.weight: Font.DemiBold; color: b.danger ? "#ff9fb0" : win.ink }
        MouseArea { id: ma; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: if (b.enabled) b.clicked() }
    }
    component Switch_: Rectangle {
        id: s
        property bool checked: false
        signal toggled()
        width: 44; height: 24; radius: 12
        color: checked ? win.accent : "#33333d"
        Behavior on color { ColorAnimation { duration: 140 } }
        Rectangle { width: 18; height: 18; radius: 9; y: 3; x: s.checked ? 23 : 3; color: "white"; Behavior on x { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } } }
        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: s.toggled() }
    }

    // шапка
    Row {
        id: head
        x: 32; y: 26; spacing: 16
        Image { source: "qrc:/img/logo.png"; width: 52; height: 52; fillMode: Image.PreserveAspectFit; smooth: true; mipmap: true }
        Column {
            anchors.verticalCenter: parent.verticalCenter
            spacing: 2
            Label_ { text: Setup.update ? qsTr("Обновление ZAVIRIA") : qsTr("Установка ZAVIRIA"); font.pixelSize: 24; font.weight: Font.Bold }
            Label_ { text: qsTr("Голосовая помощница · версия 1.6"); color: win.muted; font.pixelSize: 13 }
        }
    }

    // шаг 1: выбор
    Flickable {
        id: choose
        visible: Setup.state === 0 || Setup.state === 3
        anchors { left: parent.left; right: parent.right; top: head.bottom; bottom: footer.top; margins: 32; topMargin: 22; bottomMargin: 12 }
        contentHeight: col.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        Column {
            id: col
            width: choose.width - 12
            spacing: 8
            Label_ { width: parent.width; text: Setup.update ? qsTr("Новая версия встанет на место старой. Настройки, чаты и модели останутся.")
                                                          : qsTr("Что включить сразу. Лишнее выключено — всё меняется потом в настройках."); color: win.muted; font.pixelSize: 14 }
            Item { width: 1; height: 4 }
            Repeater {
                model: Setup.update ? [] : win.modules
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    width: col.width; radius: 14
                    height: modelData.on && modelData.opts ? 92 : 60
                    color: modelData.on ? "#1e1e26" : win.card
                    border.width: 1; border.color: modelData.on ? "#3a3450" : win.line
                    Behavior on height { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
                    clip: true
                    Label_ { x: 16; y: 11; text: modelData.title; font.pixelSize: 15; font.weight: Font.DemiBold }
                    Label_ { x: 16; y: 33; width: parent.width - 100; text: modelData.hint; color: win.muted; font.pixelSize: 12.5; elide: Text.ElideRight; wrapMode: Text.NoWrap }
                    Switch_ { anchors.right: parent.right; anchors.rightMargin: 16; y: 18; checked: modelData.on
                              onToggled: { const m = win.modules.slice(); m[index].on = !m[index].on; win.modules = m } }
                    Row {
                        visible: !!modelData.opts
                        x: 16; y: 58; spacing: 6
                        Repeater {
                            model: modelData.opts || []
                            delegate: Rectangle {
                                required property var modelData
                                required property int index
                                readonly property int mod: parent.parent.index
                                width: 104; height: 26; radius: 8
                                color: win.modules[mod].opt === index ? "#3a2f6b" : "#24242c"
                                border.width: 1; border.color: win.modules[mod].opt === index ? win.accent : win.line
                                Text { anchors.centerIn: parent; text: modelData[0]; font.family: win.font; font.pixelSize: 12.5; color: win.ink }
                                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                            onClicked: { const m = win.modules.slice(); m[parent.mod].opt = parent.index; win.modules = m } }
                            }
                        }
                    }
                }
            }
            Item { width: 1; height: 8 }
            Label_ { text: qsTr("Куда поставить"); font.pixelSize: 15; font.weight: Font.DemiBold }
            Rectangle {
                width: col.width; height: 42; radius: 12; color: win.card; border.width: 1; border.color: path.activeFocus ? win.accent : win.line
                TextInput { id: path; anchors.fill: parent; anchors.leftMargin: 14; anchors.rightMargin: 14; verticalAlignment: TextInput.AlignVCenter
                            text: Setup.target; font.family: win.font; font.pixelSize: 13.5; color: win.ink; selectByMouse: true; clip: true
                            onEditingFinished: Setup.target = text }
            }
            Label_ { width: col.width; font.pixelSize: 12.5; color: Setup.freeMb >= 0 && Setup.freeMb < Setup.needMb ? "#ff9fb0" : win.muted
                     text: qsTr("Нужно %1 МБ, свободно %2 МБ. Пароль не нужен: всё в твоей домашней папке.").arg(Math.round(Setup.needMb)).arg(Setup.freeMb < 0 ? "?" : Math.round(Setup.freeMb)) }
            Item { width: 1; height: 4 }
            Row { spacing: 12; visible: !Setup.update
                  Switch_ { checked: win.menu; onToggled: win.menu = !win.menu }
                  Label_ { text: qsTr("Значок в меню приложений"); font.pixelSize: 14; anchors.verticalCenter: parent.verticalCenter } }
            Row { spacing: 12; visible: !Setup.update
                  Switch_ { checked: win.autostart; onToggled: win.autostart = !win.autostart }
                  Label_ { text: qsTr("Запускать вместе с системой"); font.pixelSize: 14; anchors.verticalCenter: parent.verticalCenter } }
            Label_ { visible: Setup.state === 3; width: col.width; text: Setup.stage; color: "#ff9fb0"; font.pixelSize: 13.5 }
        }
    }

    // шаг 2 и 3: ход и итог
    Column {
        visible: Setup.state === 1 || Setup.state === 2 || Setup.state === 4
        anchors { left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter; margins: 48 }
        spacing: 14
        Label_ { width: parent.width; horizontalAlignment: Text.AlignHCenter; font.pixelSize: 22; font.weight: Font.Bold
                 text: Setup.state === 2 ? qsTr("Готово!") : Setup.state === 4 ? qsTr("Отменено") : qsTr("Ставлю ZAVIRIA") }
        Label_ { width: parent.width; horizontalAlignment: Text.AlignHCenter; color: win.muted; font.pixelSize: 14; text: Setup.stage }
        Rectangle {
            visible: Setup.state === 1
            width: parent.width; height: 8; radius: 4; color: "#24242c"
            Rectangle { height: parent.height; radius: 4; width: parent.width * Setup.progress; color: win.accent
                        Behavior on width { NumberAnimation { duration: 200 } } }
        }
        Label_ { visible: Setup.state === 1; width: parent.width; horizontalAlignment: Text.AlignHCenter; color: win.muted; font.pixelSize: 13
                 text: Math.round(Setup.progress * 100) + "%" }
    }

    // предупреждение об отмене
    Rectangle {
        visible: win.askCancel
        anchors.fill: parent; color: "#aa000000"; z: 10
        MouseArea { anchors.fill: parent }
        Rectangle {
            anchors.centerIn: parent; width: 420; height: 170; radius: 16; color: "#1d1d24"; border.width: 1; border.color: win.line
            Column {
                anchors.fill: parent; anchors.margins: 22; spacing: 12
                Label_ { width: parent.width; text: qsTr("Прервать установку?"); font.pixelSize: 17; font.weight: Font.DemiBold }
                Label_ { width: parent.width; text: qsTr("Всё, что успело скопироваться, будет удалено."); color: win.muted; font.pixelSize: 13.5 }
                Row {
                    anchors.right: parent.right; spacing: 10
                    Btn { text: qsTr("Продолжить"); primary: true; onClicked: win.askCancel = false }
                    Btn { text: qsTr("Прервать"); danger: true; onClicked: { win.askCancel = false; Setup.cancel() } }
                }
            }
        }
    }

    // кнопки внизу
    Row {
        id: footer
        anchors { right: parent.right; bottom: parent.bottom; margins: 28 }
        spacing: 10
        Btn { visible: Setup.state === 0 || Setup.state === 3 || Setup.state === 4; text: qsTr("Закрыть"); onClicked: Setup.quit() }
        Btn { visible: Setup.state === 1; text: qsTr("Отменить"); danger: true; onClicked: win.askCancel = true }
        Btn {
            visible: Setup.state === 0 || Setup.state === 3
            primary: true
            enabled: Setup.freeMb < 0 || Setup.freeMb >= Setup.needMb
            text: Setup.update ? qsTr("Обновить") : qsTr("Установить")
            onClicked: {
                Setup.target = path.text
                const map = {}
                for (const m of win.modules) {
                    map[m.key] = m.on
                    if (m.on && m.optKey) map[m.optKey] = m.opts[m.opt][1]
                }
                Setup.start(map, win.menu, win.autostart)
            }
        }
        Btn { visible: Setup.state === 2; text: qsTr("Закрыть"); onClicked: Setup.quit() }
        Btn { visible: Setup.state === 2; primary: true; text: qsTr("Запустить"); onClicked: { Setup.launch(); Setup.quit() } }
    }
}
