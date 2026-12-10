import QtQuick

Item {
    id: surface

    property color surfaceColor: "#e6101825"
    property color borderColor: "#80516b80"
    property real cornerRadius: 16
    property real horizontalMargin: 12
    property real verticalMargin: 8

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: surface.horizontalMargin
        anchors.rightMargin: surface.horizontalMargin
        anchors.topMargin: surface.verticalMargin
        anchors.bottomMargin: surface.verticalMargin
        radius: surface.cornerRadius
        color: surface.surfaceColor
        border.color: surface.borderColor
        border.width: 1
    }
}
