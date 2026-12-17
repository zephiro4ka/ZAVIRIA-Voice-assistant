import QtQuick
import QtQuick.Layouts
import Zaviria

// Первый запуск ([app] setup ≠ 1): имя помощницы и твоё, тема; город, «слушать всегда», автозапуск; телеграм и Discord; итог.
// Пишется в настройки по «начать» (имя помощницы — сразу, пока печатаешь). «Пропустить» — оставить по умолчанию.
Item {
    id: root
    property bool open: false
    property int step: 0
    property int dir: 1
    readonly property int steps: 4
    readonly property string me: assistant.text.trim().length ? assistant.text.trim() : "Ави"
    signal finished()

    function start(at) { step = Math.max(0, Math.min(steps - 1, at || 0)); open = true
                         assistant.text = Prefs.get("@assistant", ""); userName.text = Prefs.get("@name", "") === "друг" ? "" : Prefs.get("@name", "")
                         spoken.text = Prefs.get("@spokenName", ""); city.text = Prefs.get("!city", ""); wake.checked = AppBridge.wakeWord
                         auto.checked = Prefs.get("!autostart", false) === true; token.text = Prefs.get("telegram/token", "")
                         owner.text = Prefs.get("telegram/owner", ""); discord.checked = Prefs.get("discord/enabled", "1") === "1" }
    function go(n) { dir = n > step ? 1 : -1; step = n; slide.restart() }
    function skip() { Prefs.set("app/setup", "1"); open = false; finished() }
    function finish() {
        Prefs.set("@assistant", me)
        Prefs.set("@name", userName.text.trim().length ? userName.text.trim() : "друг")
        Prefs.set("@spokenName", spoken.text.trim())
        AppBridge.wakeWord = wake.checked
        Prefs.set("!autostart", auto.checked)
        const t = token.text.trim(), o = owner.text.trim()
        Prefs.set("telegram/token", t); Prefs.set("telegram/owner", o); Prefs.set("telegram/enabled", t.length && o.length ? "1" : "0")
        Prefs.set("discord/enabled", discord.checked ? "1" : "0")
        if (city.text.trim().length && city.text.trim() !== Prefs.get("!city", "")) Prefs.act("city", city.text.trim())
        skip()
    }

    visible: opacity > 0.01
    opacity: open ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }

    Rectangle { anchors.fill: parent; color: Qt.alpha(Theme.bg, 0.78) }
    MouseArea { anchors.fill: parent; hoverEnabled: true; onWheel: (w) => w.accepted = true } // главный экран под мастером не нажимается

    Rectangle {
        id: card
        width: Math.min(560 * Theme.k, root.width - 40)
        height: Math.min(content.implicitHeight + footer.height + 2 * Theme.s6, root.height - 40)
        anchors.centerIn: parent
        anchors.verticalCenterOffset: root.open ? 0 : 24
        Behavior on anchors.verticalCenterOffset { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }
        Behavior on height { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }
        radius: Theme.r20
        color: Theme.light ? "#FCFCFD" : Qt.darker(Theme.surface, 1.05)
        border.width: 1; border.color: Theme.line
        clip: true
        Keys.onReturnPressed: if (root.step !== 2) next.clicked()

        Row { // шаги — полоски, текущая длиннее
            anchors { right: parent.right; top: parent.top; rightMargin: 32 * Theme.k; topMargin: 32 * Theme.k }
            spacing: 6
            Repeater {
                model: root.steps
                Rectangle { required property int index
                            width: (index === root.step ? 24 : 8) * Theme.k; height: 6 * Theme.k; radius: 3
                            color: index <= root.step ? Theme.accent : Theme.press
                            Behavior on width { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } } }
            }
        }

        ColumnLayout {
            id: content
            x: 32 * Theme.k; y: 22 * Theme.k
            width: card.width - 64 * Theme.k
            spacing: Theme.s2
            property real offset: 0
            transform: Translate { x: content.offset }
            NumberAnimation { id: slide; target: content; property: "offset"; from: 40 * root.dir; to: 0; duration: Theme.normal; easing.type: Theme.ease }

            Text { text: [qsTr("Давай познакомимся"), qsTr("Погода и запуск"), qsTr("Телефон и Discord"), qsTr("Всё готово")][root.step]
                   color: Theme.ink; font.family: Theme.font; font.pixelSize: 26 * Theme.k; font.weight: Font.Bold; Layout.bottomMargin: Theme.s1 }
            Text { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.inkSoft; font.family: Theme.font; font.pixelSize: Theme.fSmall + 1
                   text: [qsTr("Как будут звать помощницу и как ей обращаться к тебе. Имя слышно в голосе, в окне, в Discord и телеграме."),
                          qsTr("Для прогноза погоды и строки погоды на главной."),
                          qsTr("Это необязательно! Не знаешь, что это, — смело жми «пропустить». Всё есть и в настройках."),
                          qsTr("Скажи «%1» и что нужно — или нажми пробел. Например:").arg(root.me)][root.step] }

            component Label_: Text { color: Theme.inkMuted; font.family: Theme.font; font.pixelSize: Theme.fSmall; font.weight: Font.DemiBold; Layout.topMargin: Theme.s2 }
            component Switch_: RowLayout {
                property alias text: sl.text
                property alias checked: sw.checked
                Layout.fillWidth: true; Layout.topMargin: Theme.s2
                Text { id: sl; Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Theme.ink; font.family: Theme.font; font.pixelSize: Theme.fSmall + 1 }
                Toggle { id: sw }
            }

            // шаг 0
            Label_ { visible: root.step === 0; text: qsTr("Имя помощницы — на него она отзывается") }
            ZField { id: assistant; visible: root.step === 0; Layout.fillWidth: true; placeholderText: "Ави" }
            Label_ { visible: root.step === 0; text: qsTr("Как тебя зовут") }
            ZField { id: userName; visible: root.step === 0; Layout.fillWidth: true; placeholderText: qsTr("например, Саша") }
            Label_ { visible: root.step === 0; text: qsTr("Как произносить твоё имя вслух (если это ник)") }
            ZField { id: spoken; visible: root.step === 0; Layout.fillWidth: true; placeholderText: qsTr("необязательно") }
            Label_ { visible: root.step === 0; text: qsTr("Оформление") }
            Segmented { visible: root.step === 0; value: { Prefs.rev; return Prefs.get("!mode", 0) } onPicked: (v) => Prefs.set("!mode", v)
                        model: [{ text: qsTr("тёмная"), value: 0 }, { text: qsTr("светлая"), value: 1 }, { text: (Qt.platform.os === "windows" ? qsTr("как в Windows") : qsTr("как в системе")), value: 2 }] }

            // шаг 1
            Label_ { visible: root.step === 1; text: qsTr("Твой город") }
            ZField { id: city; visible: root.step === 1; Layout.fillWidth: true; placeholderText: qsTr("например, Москва") }
            Switch_ { id: wake; visible: root.step === 1; text: qsTr("Слушать всегда — ждать слово «%1»").arg(root.me) }
            Switch_ { id: auto; visible: root.step === 1; text: qsTr("Запускать вместе с Windows (тихо, в трее)") }

            // шаг 2
            Row { visible: root.step === 2; spacing: Theme.s2; Layout.topMargin: Theme.s1
                  ZButton { text: qsTr("сделать бота"); onClicked: Qt.openUrlExternally("https://t.me/BotFather") }
                  ZButton { text: qsTr("узнать свой ID"); onClicked: Qt.openUrlExternally("https://t.me/userinfobot") } }
            Label_ { visible: root.step === 2; text: qsTr("Токен телеграм-бота") }
            ZField { id: token; visible: root.step === 2; Layout.fillWidth: true; echoMode: TextInput.Password; placeholderText: qsTr("123456:ABC… от @BotFather") }
            Label_ { visible: root.step === 2; text: qsTr("Твой ID в телеграме — бот слушается только тебя") }
            ZField { id: owner; visible: root.step === 2; Layout.fillWidth: true; placeholderText: qsTr("например: 1234567890") }
            Switch_ { id: discord; visible: root.step === 2; text: qsTr("Показывать активность в Discord") }

            // шаг 3
            Repeater {
                model: root.step === 3 ? [qsTr("«%1, открой Steam»"), qsTr("«%1, какая погода завтра?»"), qsTr("«%1, создай сценарий уютный вечер»"), qsTr("«%1, где настройка голоса?»")] : []
                Text { required property string modelData; text: "•  " + modelData.arg(root.me); color: Theme.ink; font.family: Theme.font; font.pixelSize: Theme.fSmall + 1 }
            }
            Text { visible: root.step === 3; Layout.fillWidth: true; wrapMode: Text.WordWrap; Layout.topMargin: Theme.s2
                   text: qsTr("Всё это можно поменять в настройках."); color: Theme.inkMuted; font.family: Theme.font; font.pixelSize: Theme.fSmall }
        }

        Rectangle {
            id: footer
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 1 }
            height: 76 * Theme.k
            radius: Theme.r20 - 1
            color: Theme.light ? Qt.rgba(0, 0, 0, 0.03) : Qt.rgba(0, 0, 0, 0.18)
            Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Theme.line }
            ZButton { anchors { left: parent.left; leftMargin: 32 * Theme.k; verticalCenter: parent.verticalCenter }
                      text: root.step > 0 ? qsTr("назад") : qsTr("пропустить")
                      onClicked: root.step > 0 ? root.go(root.step - 1) : root.skip() }
            ZButton { id: next; primary: true
                      anchors { right: parent.right; rightMargin: 32 * Theme.k; verticalCenter: parent.verticalCenter }
                      text: root.step === root.steps - 1 ? qsTr("начать") : root.step === 2 && !token.text.length ? qsTr("пропустить") : qsTr("далее")
                      onClicked: root.step === root.steps - 1 ? root.finish() : root.go(root.step + 1) }
        }
    }
}
