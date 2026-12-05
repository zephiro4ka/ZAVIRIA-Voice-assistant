import QtQuick
import Zaviria

// Плавная прокрутка колесом мыши: шаг не прыгает, а доезжает с мягким торможением; шаги подряд копятся.
// Тачпад (pixelDelta) — как есть, он и так плавный. Объявлять внутри Flickable/ListView: SmoothWheel { flick: id }
WheelHandler {
    id: h
    required property Flickable flick
    property real dest: 0
    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    orientation: Qt.Vertical
    function bound(y) {
        const lo = h.flick.originY - h.flick.topMargin
        const hi = Math.max(lo, h.flick.originY + h.flick.contentHeight + h.flick.bottomMargin - h.flick.height)
        return Math.max(lo, Math.min(hi, y))
    }
    onWheel: (e) => {
        if (e.pixelDelta.y !== 0 && e.angleDelta.y % 120 !== 0) { // тачпад
            anim.stop()
            h.flick.contentY = bound(h.flick.contentY - e.pixelDelta.y)
            e.accepted = true
            return
        }
        if (!anim.running) dest = h.flick.contentY
        dest = bound(dest - e.angleDelta.y / 120 * 120 * Theme.k)
        anim.to = dest
        anim.restart()
        e.accepted = true
    }
    property NumberAnimation anim: NumberAnimation {
        target: h.flick; property: "contentY"
        duration: Theme.reduceMotion ? 0 : 520; easing.type: Easing.OutQuart
    }
}
