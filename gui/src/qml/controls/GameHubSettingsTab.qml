import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

TabButton {
    id: control

    implicitHeight: 48

    font.pixelSize: 15
    font.bold: checked

    hoverEnabled: true

    Material.accent: "#22d3ee"
    Material.foreground: checked ? "#22d3ee" : "#e5edf7"

    leftPadding: 6
    rightPadding: 6
    topPadding: 4
    bottomPadding: 8

    contentItem: Text {
        text: control.text
        font: control.font

        color: control.checked
            ? "#22d3ee"
            : "#e5edf7"

        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter

        fontSizeMode: Text.HorizontalFit
        minimumPixelSize: 10

        wrapMode: Text.NoWrap
        elide: Text.ElideRight

        opacity: control.enabled ? 1 : 0.45
    }

    background: Rectangle {
        radius: 8

        color: control.checked
            ? "#163747"
            : control.hovered
                ? "#243447"
                : "#1a2636"

        border.color: control.checked || control.activeFocus
            ? "#22d3ee"
            : "#344456"

        border.width: control.activeFocus ? 2 : 1

        opacity: control.enabled ? 1 : 0.45

        Rectangle {
            visible: control.checked

            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 4

            width: 20
            height: 3
            radius: 1.5

            color: "#22d3ee"
        }
    }
}
