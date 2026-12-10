import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

Item {
    id: panel

    implicitWidth: 640
    implicitHeight: 390

    property alias initialFocusItem: resumeButton
    property bool submitted: false

    signal actionSelected(int action)

    function reset() {
        submitted = false
    }

    function choose(action) {
        if (submitted)
            return

        submitted = true
        actionSelected(action)
    }

    component StopChoice: Button {
        id: choice

        property string description: ""
        property string glyphName: ""
        property int actionCode: 0

        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 0
        Layout.preferredHeight: 72

        padding: 12
        hoverEnabled: true
        autoRepeat: false

        readonly property color ink: activeFocus
            ? "#22d3ee" : "#e5edf7"

        background: Rectangle {
            radius: 10

            color: choice.activeFocus || choice.down
                ? "#163747"
                : choice.hovered ? "#243447" : "#1a2636"

            border.width: choice.activeFocus ? 2 : 1
            border.color: choice.activeFocus
                ? "#22d3ee" : "#344456"
        }

        contentItem: RowLayout {
            spacing: 14

            Canvas {
                id: glyph

                Layout.preferredWidth: 28
                Layout.preferredHeight: 28

                property color ink: choice.ink

                onInkChanged: requestPaint()
                onAvailableChanged: if (available) requestPaint()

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

                    if (choice.glyphName === "play") {
                        c.moveTo(9, 5)
                        c.lineTo(26, 16)
                        c.lineTo(9, 27)
                        c.closePath()
                    } else if (choice.glyphName === "exit") {
                        c.moveTo(15, 5)
                        c.lineTo(5, 5)
                        c.lineTo(5, 27)
                        c.lineTo(15, 27)
                        c.moveTo(12, 16)
                        c.lineTo(28, 16)
                        c.moveTo(22, 10)
                        c.lineTo(28, 16)
                        c.lineTo(22, 22)
                    } else if (choice.glyphName === "moon") {
                        c.moveTo(17, 3)
                        c.bezierCurveTo(0, 2, 0, 29, 18, 29)
                        c.bezierCurveTo(24, 29, 28, 24, 29, 20)
                        c.bezierCurveTo(13, 25, 8, 11, 17, 3)
                    }

                    c.stroke()
                    c.restore()
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0

                spacing: 3

                Text {
                    Layout.fillWidth: true

                    text: choice.text
                    color: choice.ink

                    font.pixelSize: 17
                    font.bold: choice.activeFocus

                    elide: Text.ElideRight
                }

                Text {
                    Layout.fillWidth: true

                    text: choice.description
                    color: "#94a3b8"

                    font.pixelSize: 13
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
            }

            Text {
                text: "›"
                color: choice.ink
                font.pixelSize: 24
            }
        }

        onClicked: panel.choose(actionCode)

        Keys.onReturnPressed: function(event) {
            event.accepted = true

            if (!event.isAutoRepeat)
                panel.choose(actionCode)
        }

        Keys.onEscapePressed: panel.choose(0)
    }

    Rectangle {
        anchors.fill: parent

        radius: 16
        color: "#101825"

        border.width: 1
        border.color: "#516b80"
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Math.min(24, panel.width * 0.04)

        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Rectangle {
                Layout.preferredWidth: 3
                Layout.preferredHeight: 26

                radius: 1.5
                color: "#22d3ee"
            }

            Text {
                Layout.fillWidth: true

                text: qsTr("Quitter la session ?")
                color: "#f1f5f9"

                font.pixelSize: 24
                font.bold: true

                elide: Text.ElideRight
            }
        }

        Text {
            Layout.fillWidth: true

            text: qsTr("Choisissez ce que vous souhaitez faire de votre PS5.")
            color: "#94a3b8"

            font.pixelSize: 14
            wrapMode: Text.WordWrap
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: "#344456"
        }

        StopChoice {
            id: resumeButton

            text: qsTr("Reprendre la partie")
            description: qsTr("Continuer votre session de jeu.")
            glyphName: "play"
            actionCode: 0

            KeyNavigation.down: disconnectButton
        }

        StopChoice {
            id: disconnectButton

            text: qsTr("Se déconnecter")
            description: qsTr("Terminer le streaming et laisser la PS5 allumée.")
            glyphName: "exit"
            actionCode: 2

            KeyNavigation.up: resumeButton
            KeyNavigation.down: sleepButton
        }

        StopChoice {
            id: sleepButton

            text: qsTr("Mettre en mode repos")
            description: qsTr("Terminer le streaming et mettre la PS5 en veille.")
            glyphName: "moon"
            actionCode: 1

            KeyNavigation.up: disconnectButton
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: "#344456"
        }

        Text {
            Layout.fillWidth: true

            text: qsTr("✕ / A — Confirmer     ·     ○ / B — Annuler")
            color: "#94a3b8"

            font.pixelSize: 12
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }
    }
}
