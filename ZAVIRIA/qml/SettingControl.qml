import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Zaviria

// Управление строки по описанию d (SettingsData): k — вид, id — адрес в Prefs, def — по умолчанию,
// o — варианты [{text, value}] или src — список из ядра, min/max/fmt — ползунок, act — действие кнопки.
Loader {
    id: root
    property var d: ({})
    property real wideWidth: 400
    readonly property var v: { Prefs.rev; return d.id ? Prefs.get(d.id, d.def === undefined ? "" : d.def) : undefined }
    readonly property string sid: d.set || d.id || ""
    readonly property bool on: v === true || v === "1"
    readonly property var opts: { Prefs.rev; return d.src ? Prefs.options(d.src) : (d.o || []) }

    sourceComponent: ({
        toggle: toggleC, seg: segC, combo: comboC, slider: sliderC, text: textC, button: buttonC, info: infoC,
        toggleSlider: toggleSliderC, hotkey: hotkeyC, city: cityC, accent: accentC, store: storeC, account: accountC, pie: pieC, res: resC, status: infoC
    })[d.k] || null

    Component { id: toggleC; Toggle { checked: root.on; onToggled: Prefs.set(root.sid, checked) } }
    Component { id: segC; Segmented { model: root.opts; value: root.v; onPicked: (x) => Prefs.set(root.sid, x) } }
    Component { id: comboC; Dropdown { width: (root.d.w || 240) * Theme.k; fonts: root.d.id === "!font"; model: root.opts; value: root.v; onPicked: (x) => Prefs.set(root.sid, x) } }
    Component {
        id: sliderC
        ZSlider { width: 260 * Theme.k; from: root.d.min; to: root.d.max; fmt: root.d.fmt || "%1"; value: Number(root.v); onMoved: (x) => Prefs.set(root.sid, Math.round(x)) }
    }
    Component {
        id: textC
        ZField {
            width: (root.d.w || 260) * Theme.k
            value: String(root.v)
            placeholderText: root.d.ph || ""
            echoMode: root.d.pw ? TextInput.Password : TextInput.Normal
            onCommitted: (t) => Prefs.set(root.sid, t)
        }
    }
    Component {
        id: buttonC
        Row {
            spacing: Theme.s2
            Text { anchors.verticalCenter: parent.verticalCenter; visible: text.length > 0; text: { Prefs.rev; return root.d.status ? Prefs.status(root.d.status) : "" }
                   font.family: Theme.font; font.pixelSize: Theme.fSmall; color: Theme.inkMuted; width: Math.min(implicitWidth, 220 * Theme.k); elide: Text.ElideRight }
            ZButton {
                text: root.armed ? qsTr("точно?") : root.d.b
                danger: root.d.danger === true
                primary: root.d.primary === true
                onClicked: {
                    if (root.d.confirm) { confirmBox.open(); return } // своё предупреждение плашкой
                    if (root.d.danger && !root.armed) { root.armed = true; disarm.restart(); return }
                    root.armed = false
                    Prefs.act(root.d.act, root.d.arg)
                }
            }
            Popup { // предупреждение перед необратимым: текст целиком, «Отмена» — по умолчанию
                id: confirmBox
                parent: Overlay.overlay
                anchors.centerIn: parent
                modal: true
                width: Math.min(460 * Theme.k, parent ? parent.width - 40 : 460)
                padding: Theme.s4
                background: PopupBg {}
                contentItem: Column {
                    spacing: Theme.s3
                    Text { width: parent.width; text: root.d.confirmTitle || root.d.t; wrapMode: Text.Wrap
                           font.family: Theme.font; font.pixelSize: Theme.fBody + 2; font.weight: Font.DemiBold; color: Theme.ink }
                    Text { width: parent.width; text: root.d.confirm || ""; wrapMode: Text.Wrap; textFormat: Text.StyledText
                           font.family: Theme.font; font.pixelSize: Theme.fSmall + 1; color: Theme.inkMuted; lineHeight: 1.2 }
                    Row {
                        anchors.right: parent.right
                        spacing: Theme.s2
                        ZButton { text: qsTr("Отмена"); primary: true; focus: true; onClicked: confirmBox.close() }
                        ZButton { text: root.d.confirmYes || root.d.b; danger: true; onClicked: { confirmBox.close(); Prefs.act(root.d.act, root.d.arg) } }
                    }
                }
            }
            ZButton { visible: !!root.d.b2; text: root.d.b2 || ""; onClicked: Prefs.act(root.d.act2) }
        }
    }
    property bool armed: false
    Timer { id: disarm; interval: 3000; onTriggered: root.armed = false }
    Component {
        id: infoC
        Text { text: { Prefs.rev; return root.d.status ? Prefs.status(root.d.status) : (root.d.text || "") }
               font.family: Theme.font; font.pixelSize: Theme.fSmall + 0.5; color: Theme.inkSoft; width: Math.min(implicitWidth, 300 * Theme.k); elide: Text.ElideRight }
    }
    Component {
        id: toggleSliderC
        Row {
            spacing: Theme.s3
            ZSlider { anchors.verticalCenter: parent.verticalCenter; width: 200 * Theme.k; enabled: tg.checked; opacity: enabled ? 1 : 0.5
                      from: root.d.min; to: root.d.max; fmt: root.d.fmt || "%1"
                      value: { Prefs.rev; return Number(Prefs.get(root.d.id2, root.d.def2)) }
                      onMoved: (x) => Prefs.set(root.d.id2, Math.round(x)) }
            Toggle { id: tg; anchors.verticalCenter: parent.verticalCenter; checked: root.on; onToggled: Prefs.set(root.sid, checked) }
        }
    }
    Component {
        id: hotkeyC
        Row {
            spacing: Theme.s2
            readonly property bool capturing: { Prefs.rev; return Prefs.get("!capturing" + root.d.owner) === true }
            Rectangle { // клавиши — «клавишей»
                anchors.verticalCenter: parent.verticalCenter
                width: keyText.implicitWidth + 20 * Theme.k; height: 30 * Theme.k; radius: Theme.r8
                color: Theme.hover; border.width: 1; border.color: parent.capturing ? Theme.accent : Theme.line
                Text { id: keyText; anchors.centerIn: parent
                       text: { Prefs.rev; return parent.parent.capturing ? qsTr("нажми сочетание…") : (Prefs.status("key:" + root.d.id + "|" + root.d.def) || qsTr("не задано")) }
                       font.family: Theme.font; font.pixelSize: Theme.fSmall; font.weight: Font.DemiBold; color: Theme.ink }
            }
            ZButton { text: qsTr("изменить"); onClicked: Prefs.act("capture", root.d.owner) }
        }
    }
    Component {
        id: cityC
        Row {
            spacing: Theme.s2
            ZField { id: cityField; width: 200 * Theme.k; value: (Prefs.rev, String(Prefs.get("!city"))); placeholderText: qsTr("например, Ташкент"); onAccepted: Prefs.act("city", text) }
            ZButton { text: qsTr("найти"); onClicked: Prefs.act("city", cityField.text) }
            Text { anchors.verticalCenter: parent.verticalCenter; text: { Prefs.rev; return Prefs.status("city") }
                   font.family: Theme.font; font.pixelSize: Theme.fSmall; color: Theme.inkMuted }
        }
    }
    Component {
        id: accentC
        Row {
            spacing: Theme.s3
            Repeater {
                model: 6
                AbstractButton {
                    id: sw
                    required property int index
                    readonly property bool sel: Number(root.v) === index
                    width: 30 * Theme.k; height: width
                    hoverEnabled: true
                    onClicked: Prefs.set("@accent", index)
                    background: Rectangle {
                        radius: width / 2; color: Prefs.accentPreset(sw.index)
                        scale: sw.hovered ? 1.08 : 1
                        Behavior on scale { NumberAnimation { duration: Theme.fast } }
                        Rectangle { anchors.fill: parent; anchors.margins: -4; radius: width / 2; color: "transparent"
                                    border.width: 2; border.color: sw.sel ? Theme.ink : "transparent" }
                    }
                }
            }
        }
    }
    Component { id: storeC; ModelStoreList { width: root.wideWidth; speech: root.d.speech === true } }
    Component { id: accountC; AccountCard { width: root.wideWidth } }
    Component { id: pieC; PieEditor { width: root.wideWidth } }
    Component { id: resC; ResBlocks { width: root.wideWidth } }
}
