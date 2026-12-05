import QtQuick
import Zaviria

// Погода под капсулой — одна тихая строка: значок неба, сейчас, словами, три следующих часа, что надеть и ☂, если будет дождь.
Item {
    id: root
    height: 28 * Theme.k

    function skyIcon(sky, night) {
        switch (sky) {
        case 0: return night ? "moon" : "sun"
        case 1: return night ? "cloud" : "partly"
        case 2: return "cloud"
        case 3: return "fog"
        case 4: case 5: return "rain"
        case 6: return "snow"
        case 7: return "thunder"
        }
        return "cloud"
    }

    // наведение на строку — под ней блок с погодой на ближайшие часы; уходит через 0,25 с после ухода мыши
    readonly property bool hovered: lineHover.hovered || cardHover.hovered
    property bool open: false
    onHoveredChanged: if (hovered) { closeTimer.stop(); open = true } else closeTimer.restart()
    Timer { id: closeTimer; interval: 250; onTriggered: root.open = false }

    HoverHandler { id: lineHover }

    Rectangle {
        id: card
        z: 10
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.bottom
        anchors.topMargin: Theme.s2
        width: Math.min(root.width, hoursRow.implicitWidth + Theme.s4 * 2)
        height: cardCol.implicitHeight + Theme.s4 * 2
        radius: Theme.r20
        color: Theme.popup
        border.color: Theme.glassEdge
        border.width: 1
        opacity: root.open ? 1 : 0
        visible: opacity > 0.01
        transform: Translate { y: root.open ? 0 : -6 }
        Behavior on opacity { NumberAnimation { duration: Theme.normal; easing.type: Theme.ease } }

        HoverHandler { id: cardHover }

        Column {
            id: cardCol
            anchors.fill: parent
            anchors.margins: Theme.s4
            spacing: Theme.s3

            Text {
                width: parent.width
                elide: Text.ElideRight
                text: (AppBridge.weatherCity.length ? AppBridge.weatherCity + " · " : "")
                      + qsTr("ощущается как %1°").arg(AppBridge.weatherFeels)
                      + " · " + qsTr("ветер %1 м/с").arg(AppBridge.weatherWind)
                      + " · " + qsTr("влажность %1%").arg(AppBridge.weatherHumidity)
                font.family: Theme.font; font.pixelSize: Theme.fSmall
                color: Theme.inkSoft
            }

            Flickable {
                width: parent.width
                height: hoursRow.implicitHeight
                contentWidth: hoursRow.implicitWidth
                clip: true
                interactive: contentWidth > width
                flickableDirection: Flickable.HorizontalFlick

                Row {
                    id: hoursRow
                    spacing: Theme.s2
                    Repeater {
                        model: AppBridge.weatherForecast
                        delegate: Column {
                            required property var modelData
                            required property int index
                            width: 44 * Theme.k
                            spacing: Theme.s1
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: (modelData.hour < 10 ? "0" : "") + modelData.hour + ":00"
                                font.family: Theme.font; font.pixelSize: Theme.fTiny
                                color: Theme.inkMuted
                            }
                            Icon { anchors.horizontalCenter: parent.horizontalCenter; name: root.skyIcon(modelData.sky, modelData.night); size: 18 * Theme.k; color: Theme.inkSoft }
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: modelData.temp + "°"
                                font.family: Theme.font; font.pixelSize: Theme.fSmall + 1; font.weight: Font.DemiBold
                                color: Theme.ink
                            }
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: modelData.rain > 0 ? modelData.rain + "%" : " "
                                font.family: Theme.font; font.pixelSize: Theme.fTiny
                                color: modelData.rain >= 50 ? Theme.accent : Theme.inkMuted
                            }
                        }
                    }
                }
            }
        }
    }

    Row {
        anchors.centerIn: parent
        height: root.height
        spacing: Theme.s2

        Icon { anchors.verticalCenter: parent.verticalCenter; name: root.skyIcon(AppBridge.weatherSky, AppBridge.weatherNight); size: 16 * Theme.k; color: Theme.inkSoft }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: AppBridge.weatherTemp + "°"
            font.family: Theme.font; font.pixelSize: Theme.fSmall + 1; font.weight: Font.DemiBold
            color: Theme.ink
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: AppBridge.weatherText
            font.family: Theme.font; font.pixelSize: Theme.fSmall
            color: Theme.inkSoft
        }
        Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 3; height: 3; radius: 1.5; color: Theme.inkMuted }
        Repeater {
            model: AppBridge.weatherHours
            delegate: Row {
                required property var modelData
                height: root.height
                spacing: 4
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: (modelData.hour < 10 ? "0" : "") + modelData.hour
                    font.family: Theme.font; font.pixelSize: Theme.fTiny
                    color: Theme.inkMuted
                }
                Icon { anchors.verticalCenter: parent.verticalCenter; name: root.skyIcon(modelData.sky, modelData.night); size: 13 * Theme.k; color: Theme.inkMuted }
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.temp + "°"
                    font.family: Theme.font; font.pixelSize: Theme.fTiny
                    color: Theme.inkSoft
                }
            }
        }
        Text { // что надеть (эмодзи — как в нынешней строке погоды) и зонт
            anchors.verticalCenter: parent.verticalCenter
            text: AppBridge.weatherWear + (AppBridge.weatherUmbrella ? " ☂" : "")
            font.family: "Segoe UI Emoji"; font.pixelSize: Theme.fSmall
            color: Theme.inkSoft
        }
    }
}
