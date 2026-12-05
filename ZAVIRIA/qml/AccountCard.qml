import QtQuick
import Zaviria

// Карточка Ави вверху настроек: знак, имя помощницы, аккаунт Telegram; вход — кнопка #2AABEE, вышел — «Выйти».
GlassPanel {
    id: root
    readonly property string account: { Prefs.rev; return String(Prefs.get("!account")) }
    readonly property int phase: { Prefs.rev; return Number(Prefs.get("!loginPhase")) } // 0 нет, 1 ждём, 2 проверяем, 3 ошибка
    implicitHeight: 84 * Theme.k

    Rectangle {
        id: badge
        x: Theme.s4; anchors.verticalCenter: parent.verticalCenter
        width: 52 * Theme.k; height: width; radius: width / 2
        color: Qt.alpha(Theme.ink, 0.06)
        border.width: 1; border.color: Theme.glassEdge
        Rectangle { anchors.fill: parent; anchors.margins: -6; radius: width / 2; color: "transparent"; border.width: 6; border.color: Qt.alpha(Theme.accent, 0.10) }
        Image { anchors.centerIn: parent; source: "qrc:/img/logo.png"; width: 36 * Theme.k; height: width; fillMode: Image.PreserveAspectFit; smooth: true; mipmap: true }
    }
    Column {
        anchors.left: badge.right; anchors.leftMargin: Theme.s4; anchors.right: action.left; anchors.rightMargin: Theme.s3
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        Text { width: parent.width; elide: Text.ElideRight; text: AppBridge.assistantName
               font.family: Theme.font; font.pixelSize: 18 * Theme.k; font.weight: Font.DemiBold; color: Theme.ink }
        Text {
            width: parent.width; elide: Text.ElideRight
            text: root.phase === 1 ? qsTr("Подтверди вход в Telegram…") : root.phase === 2 ? qsTr("Проверяю вход…")
                : root.phase === 3 ? (Prefs.status("login") || qsTr("Вход не удался"))
                : root.account.length ? root.account : qsTr("Войди через Telegram — бот будет слушаться только тебя")
            font.family: Theme.font; font.pixelSize: Theme.fSmall + 0.5; color: root.phase === 3 ? "#E5484D" : Theme.inkMuted
        }
    }
    ZButton {
        id: action
        anchors.right: parent.right; anchors.rightMargin: Theme.s4; anchors.verticalCenter: parent.verticalCenter
        text: root.phase === 1 || root.phase === 2 ? qsTr("Отмена") : root.account.length ? qsTr("Выйти") : qsTr("Войти через Telegram")
        primary: !root.account.length && root.phase !== 1 && root.phase !== 2
        background: Rectangle {
            radius: height / 2
            color: action.primary ? (action.hovered ? "#3DB5F0" : "#2AABEE") : action.hovered ? Theme.hover : Qt.alpha(Theme.ink, 0.05)
            border.width: action.primary ? 0 : 1; border.color: Theme.line
            FocusRing { shown: action.visualFocus }
        }
        onClicked: Prefs.act(root.phase === 1 || root.phase === 2 ? "loginCancel" : root.account.length ? "logout" : "login")
    }
}
