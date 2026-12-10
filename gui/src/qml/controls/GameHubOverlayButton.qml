import QtQuick
import QtQuick.Controls

ToolButton {
    id: control

    property string glyphName: "exit"
    readonly property color ink: activeFocus ? "#22d3ee" : "#e5edf7"

    implicitWidth: 120
    implicitHeight: 84
    padding: 8
    hoverEnabled: true

    background: Rectangle {
        radius: 10
        color: control.activeFocus
            ? "#163747"
            : control.hovered ? "#243447" : "#1a2636"

        border.color: control.activeFocus ? "#22d3ee" : "#344456"
        border.width: control.activeFocus ? 2 : 1
        opacity: control.enabled ? 1 : 0.45
    }

    contentItem: Column {
        spacing: 5
        opacity: control.enabled ? 1 : 0.45

        Canvas {
            id: glyph

            width: 30
            height: 30
            anchors.horizontalCenter: parent.horizontalCenter

            property string kind: control.glyphName
            property color ink: control.ink

            onKindChanged: requestPaint()
            onInkChanged: requestPaint()
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onAvailableChanged: {
                if (available)
                    requestPaint()
            }

            onPaint: {
                if (width <= 0 || height <= 0)
                    return

                var c = getContext("2d")

                c.clearRect(0, 0, width, height)
                c.save()
                c.scale(width / 32, height / 32)
                c.strokeStyle = ink
                c.lineWidth = 1.8
                c.lineCap = "round"
                c.lineJoin = "round"
                c.beginPath()

                if (kind === "audio") {
                    c.moveTo(4, 12)
                    c.lineTo(9, 12)
                    c.lineTo(15, 6)
                    c.lineTo(15, 26)
                    c.lineTo(9, 20)
                    c.lineTo(4, 20)
                    c.closePath()
                    c.moveTo(20, 10)
                    c.quadraticCurveTo(27, 16, 20, 22)
                    c.moveTo(24, 6)
                    c.quadraticCurveTo(34, 16, 24, 26)
                } else if (kind === "mic") {
                    c.moveTo(12, 8)
                    c.quadraticCurveTo(12, 4, 16, 4)
                    c.quadraticCurveTo(20, 4, 20, 8)
                    c.lineTo(20, 16)
                    c.quadraticCurveTo(20, 20, 16, 20)
                    c.quadraticCurveTo(12, 20, 12, 16)
                    c.closePath()
                    c.moveTo(8, 14)
                    c.lineTo(8, 16)
                    c.quadraticCurveTo(8, 24, 16, 24)
                    c.quadraticCurveTo(24, 24, 24, 16)
                    c.lineTo(24, 14)
                    c.moveTo(16, 24)
                    c.lineTo(16, 28)
                    c.moveTo(11, 28)
                    c.lineTo(21, 28)
                } else if (kind === "monitor") {
                    c.rect(3, 5, 26, 18)
                    c.moveTo(16, 23)
                    c.lineTo(16, 28)
                    c.moveTo(10, 28)
                    c.lineTo(22, 28)
                } else if (kind === "activity") {
                    c.moveTo(3, 16)
                    c.lineTo(9, 16)
                    c.lineTo(13, 6)
                    c.lineTo(19, 26)
                    c.lineTo(23, 16)
                    c.lineTo(29, 16)
                } else if (kind === "back") {
                    c.moveTo(27, 16)
                    c.lineTo(5, 16)
                    c.moveTo(13, 8)
                    c.lineTo(5, 16)
                    c.lineTo(13, 24)
                } else if (kind === "exit") {
                    c.moveTo(15, 5)
                    c.lineTo(5, 5)
                    c.lineTo(5, 27)
                    c.lineTo(15, 27)
                    c.moveTo(13, 16)
                    c.lineTo(28, 16)
                    c.moveTo(23, 11)
                    c.lineTo(28, 16)
                    c.lineTo(23, 21)
                }

                c.stroke()
                c.restore()
            }
        }

        Text {
            width: parent.width
            text: control.text
            color: control.ink
            font.pixelSize: 15
            font.bold: control.activeFocus
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
        }
    }
}
