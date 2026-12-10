import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Controls.Material

import "controls" as GameHubControls

Item {
    id: dialog

    property bool gameHubStyle: false
    property alias header: headerLabel.text
    property alias title: titleLabel.text
    property alias buttonText: okButton.text
    property alias buttonEnabled: okButton.enabled
    property alias buttonVisible: okButton.visible
    property Item restoreFocusItem
    default property Item mainItem: null

    signal accepted()
    signal rejected()

    function close() {
        root.closeDialog();
    }

    Keys.onEscapePressed: function(event) {
        if (!root.managedStreamSettingsActive || !event.isAutoRepeat)
            close();
    }

    Keys.onMenuPressed: {
        if (okButton.enabled)
            okButton.clicked()
    }

    StackView.onDeactivating: {
        restoreFocusItem = Window.window.activeFocusItem;
    }

    StackView.onActivated: {
        if (!restoreFocusItem) {
            let item = mainItem.nextItemInFocusChain();
            if (item)
                item.forceActiveFocus(Qt.TabFocusReason);
        } else {
            restoreFocusItem.forceActiveFocus(Qt.TabFocusReason);
            restoreFocusItem = null;
        }
    }

    onMainItemChanged: {
        if (mainItem) {
            mainItem.parent = contentItem;
            mainItem.anchors.fill = contentItem;
        }
    }

    Loader {
        anchors.fill: parent
        active: dialog.gameHubStyle

        sourceComponent: Component {
            GameHubControls.GameHubOverlaySurface {
                horizontalMargin: 0
                verticalMargin: 0
            }
        }
    }

    ToolBar {
        id: toolBar
        anchors {
            top: parent.top
            left: parent.left
            right: parent.right
        }
        height: 80

        Rectangle {
            anchors.fill: parent
            visible: dialog.gameHubStyle
            color: "#101825"

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom

                height: 1
                color: "#344456"
            }
        }

        RowLayout {
            anchors {
                fill: parent
                leftMargin: 10
                rightMargin: 10
            }

            Button {
                Layout.fillHeight: true
                Layout.preferredWidth: 100
                flat: true
                text: dialog.gameHubStyle ? "←" : "❮"
                focusPolicy: Qt.NoFocus
                Material.roundedScale: Material.SmallScale
                onClicked: {
                    dialog.rejected();
                    dialog.close();
                }
            }

            Item { Layout.fillWidth: true }

            Button {
                id: okButton
                Layout.fillHeight: true
                flat: true
                padding: 30
                font.pixelSize: 25
                focusPolicy: Qt.NoFocus
                Material.roundedScale: Material.SmallScale
                onClicked: dialog.accepted()
                icon.source: "qrc:/icons/options.svg";
                icon.width: 50
                icon.height: 50
            }
        }

        Rectangle {
            visible: dialog.gameHubStyle

            anchors.right: titleLabel.left
            anchors.rightMargin: 10
            anchors.verticalCenter: titleLabel.verticalCenter

            width: 3
            height: 24
            radius: 1.5
            color: "#22d3ee"
        }

        Label {
            id: titleLabel

            anchors.verticalCenter: parent.verticalCenter

            anchors.horizontalCenter: dialog.gameHubStyle
                ? undefined : parent.horizontalCenter

            anchors.left: dialog.gameHubStyle
                ? parent.left : undefined

            anchors.leftMargin: dialog.gameHubStyle ? 130 : 0

            horizontalAlignment: Qt.AlignHCenter
            verticalAlignment: Qt.AlignVCenter

            font.bold: true
            font.pixelSize: 26

            states: State {
                name: "gameHub"
                when: dialog.gameHubStyle

                PropertyChanges {
                    target: titleLabel
                    color: "#f1f5f9"
                    font.pixelSize: 20
                    font.letterSpacing: 1
                }
            }
        }

        Label {
            id: headerLabel
            anchors {
                top: dialog.gameHubStyle ? undefined : parent.top
                left: titleLabel.right
                right: parent.right
                verticalCenter: parent.verticalCenter

                leftMargin: dialog.gameHubStyle ? 16 : 0
                rightMargin: dialog.gameHubStyle ? 20 : 0
            }

            horizontalAlignment: dialog.gameHubStyle
                ? Qt.AlignRight : Qt.AlignHCenter

            verticalAlignment: Qt.AlignVCenter

            elide: dialog.gameHubStyle
                ? Text.ElideRight : Text.ElideNone

            font.bold: true
            font.pixelSize: 14

            states: State {
                name: "gameHub"
                when: dialog.gameHubStyle

                PropertyChanges {
                    target: headerLabel
                    color: "#94a3b8"
                    font.pixelSize: 12
                    font.bold: false
                }
            }
        }
    }

    Item {
        id: contentItem
        anchors {
            top: toolBar.bottom
            left: parent.left
            right: parent.right
            bottom: parent.bottom
        }
    }
}
