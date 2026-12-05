pragma Singleton
import QtQuick
import Zaviria

// Дизайн-токены ZAVIRIA: цвета (из ThemeCore через AppBridge), отступы 4/8, скругления, шрифты, движение.
QtObject {
    readonly property bool light: AppBridge.light
    readonly property real k: AppBridge.uiScale  // «Размер интерфейса» и размер текста Windows

    // цвета
    // утверждённый язык (12.2026): монохромный графит / молочный, цвет и жизнь — только линия Ави (фиолетовый)
    readonly property color bg: light ? "#F3F1ED" : "#0C0C0E"
    readonly property color bg2: light ? "#E9E6E0" : "#17161B"
    readonly property color surface: light ? "#FBFAF8" : "#16161A"
    readonly property color accent: light ? "#5B2BC9" : "#8C6CFF"
    readonly property color ava: light ? "#6E46E0" : "#A58BFF"      // свечение линии Ави
    readonly property color ink: light ? "#1C1C21" : "#F2F2F4"
    readonly property color glassFill: light ? Qt.rgba(1, 1, 1, 0.62) : Qt.rgba(22 / 255, 22 / 255, 26 / 255, 0.62)
    readonly property color glassShine: light ? Qt.rgba(1, 1, 1, 1) : Qt.rgba(1, 1, 1, 0.16)
    readonly property color glow: Qt.alpha(accent, light ? 0.22 : 0.38)
    readonly property color inkSoft: Qt.alpha(ink, light ? 0.74 : 0.62)
    readonly property color inkMuted: Qt.alpha(ink, light ? 0.54 : 0.38)
    readonly property color inkFaint: Qt.alpha(ink, light ? 0.54 : 0.40)
    readonly property color line: light ? Qt.rgba(20 / 255, 22 / 255, 30 / 255, 0.10) : Qt.rgba(1, 1, 1, 0.08)
    readonly property color hover: light ? Qt.rgba(24 / 255, 26 / 255, 34 / 255, 0.06) : Qt.rgba(1, 1, 1, 0.07)
    readonly property color press: light ? Qt.rgba(24 / 255, 26 / 255, 34 / 255, 0.10) : Qt.rgba(1, 1, 1, 0.11)
    readonly property color glass: light ? Qt.rgba(1, 1, 1, 0.70) : Qt.rgba(1, 1, 1, 0.055)
    readonly property color glassEdge: light ? Qt.rgba(20 / 255, 22 / 255, 30 / 255, 0.07) : Qt.rgba(1, 1, 1, 0.08)
    readonly property color glassEdgeLow: light ? Qt.rgba(20 / 255, 22 / 255, 30 / 255, 0.08) : Qt.rgba(1, 1, 1, 0.04)
    readonly property color popup: light ? "#FCFCFD" : Qt.darker(surface, 1.12)
    readonly property color shadow: light ? Qt.rgba(16 / 255, 18 / 255, 28 / 255, 0.14) : Qt.rgba(0, 0, 0, 0.45)
    readonly property color accentSoft: Qt.alpha(accent, light ? 0.10 : 0.16)
    readonly property color userBubble: light ? Qt.rgba(20 / 255, 22 / 255, 30 / 255, 0.06) : Qt.rgba(1, 1, 1, 0.07)

    // отступы — сетка 4/8
    readonly property int s1: 4
    readonly property int s2: 8
    readonly property int s3: 12
    readonly property int s4: 16
    readonly property int s5: 20
    readonly property int s6: 24
    readonly property int s8: 32

    // скругления
    readonly property int r8: 8
    readonly property int r12: 12
    readonly property int r16: 16
    readonly property int r20: 20

    // шрифты
    readonly property string font: AppBridge.fontFamily
    readonly property string fontHero: "Segoe UI Black"   // время — плакатный Segoe UI Black, как раньше
    readonly property real fBody: 15 * k
    readonly property real fSmall: 13 * k
    readonly property real fTiny: 12 * k
    readonly property real fNav: 14 * k
    readonly property real fHero: 64 * k

    // движение (prefers-reduced-motion — «Анимация» в Windows выключена)
    readonly property bool reduceMotion: AppBridge.reduceMotion
    readonly property int fast: reduceMotion ? 0 : 200
    readonly property int normal: reduceMotion ? 0 : 340
    readonly property int large: reduceMotion ? 0 : 520
    readonly property int ease: Easing.OutQuart
}
