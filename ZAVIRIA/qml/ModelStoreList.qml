import QtQuick
import QtQuick.Controls.Basic
import Zaviria

// Каталог моделей (нейросети или распознавание): строки 52 по две в ряд от 560 px — название, описание,
// справа «скачать · N МБ» / «включить» / «включена»; во время загрузки — полоска и «отмена».
Item {
    id: root
    property bool speech: false
    readonly property var items: { Prefs.rev; return Prefs.options("store").filter(m => m.speech === root.speech) }
    readonly property string active: { Prefs.rev; return String(speech ? Prefs.get("ears/model", "ggml-small.bin") : Prefs.get("!model")) }
    readonly property var dl: { Prefs.rev; const s = Prefs.status("download").split("|"); return s.length === 3 ? { index: Number(s[0]), frac: Number(s[1]) } : null }
    readonly property int cols: width >= 560 * Theme.k ? 2 : 1
    implicitHeight: grid.height

    function fileOf(path) { return path.replace(/\\/g, "/").split("/").pop() }

    Grid {
        id: grid
        width: parent.width
        columns: root.cols
        columnSpacing: Theme.s2
        rowSpacing: Theme.s2
        Repeater {
            model: root.items
            Rectangle {
                id: card
                required property var modelData
                readonly property bool on: modelData.installed && root.fileOf(modelData.path) === root.fileOf(root.active)
                readonly property bool loading: root.dl !== null && root.dl.index === modelData.value
                width: (grid.width - (root.cols - 1) * grid.columnSpacing) / root.cols
                height: 52 * Theme.k
                radius: Theme.r12
                color: on ? Theme.accentSoft : Theme.hover
                border.width: 1; border.color: on ? Qt.alpha(Theme.accent, 0.5) : Theme.line
                Column {
                    x: Theme.s3; anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - x - btn.width - Theme.s4
                    Text { width: parent.width; elide: Text.ElideRight; text: card.modelData.text
                           font.family: Theme.font; font.pixelSize: Theme.fSmall + 1; font.weight: Font.DemiBold; color: Theme.ink }
                    Text { width: parent.width; elide: Text.ElideRight; text: card.modelData.about
                           font.family: Theme.font; font.pixelSize: Theme.fTiny; color: Theme.inkMuted
                           HoverHandler { id: aboutHover }
                           ToolTip.visible: truncated && aboutHover.hovered; ToolTip.text: text; ToolTip.delay: 500 }
                }
                ZButton {
                    id: btn
                    anchors.right: parent.right; anchors.rightMargin: Theme.s2; anchors.verticalCenter: parent.verticalCenter
                    height: 30 * Theme.k
                    enabled: !card.on
                    primary: !card.modelData.installed && !card.loading
                    text: card.loading ? qsTr("отмена") : card.on ? qsTr("включена") : card.modelData.installed ? qsTr("включить")
                                                                  : qsTr("скачать · %1 МБ").arg(Math.round(card.modelData.sizeMb))
                    onClicked: {
                        if (card.loading) Prefs.act("downloadCancel")
                        else if (!card.modelData.installed) Prefs.act("download", card.modelData.value)
                        else if (root.speech) Prefs.act("useSpeech", card.modelData.path)
                        else Prefs.set("!model", card.modelData.path)
                    }
                }
                Rectangle { // ход загрузки
                    visible: card.loading
                    anchors.bottom: parent.bottom; anchors.bottomMargin: 4; x: Theme.s3
                    width: (parent.width - 2 * Theme.s3) * (root.dl ? root.dl.frac : 0); height: 3; radius: 1.5
                    color: Theme.accent
                    Behavior on width { NumberAnimation { duration: 400 } }
                }
            }
        }
    }
}
