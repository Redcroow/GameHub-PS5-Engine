import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Controls.Material

import org.streetpea.chiaking
import "controls" as GameHubControls

Item {
    id: menu

    anchors.fill: parent

    property bool menuOpen: false
    property bool interactionBlocked: false
    property bool returnedFromSettings: false
    property string page: "main"
    property alias initialFocusItem: audioButton

    signal closeRequested()
    signal mainViewRequested()
    signal displaySettingsRequested(bool fromKeyboard)
    signal placeboSettingsRequested(bool fromKeyboard)

    onMenuOpenChanged: {
        if (!menuOpen) {
            page = "main";
            returnedFromSettings = false;
        }
    }

    function restoreAdvancedFocus(origin) {
        if (!menuOpen || interactionBlocked)
            return;
        page = "display";
        returnedFromSettings = true;
        const item = origin === "placebo" && placeboSettingsButton.visible
            ? placeboSettingsButton : displaySettingsButton;
        item.forceActiveFocus(Qt.TabFocusReason);
    }

    function cancelDisplayPage(event) {
        if (event.isAutoRepeat || interactionBlocked)
            return;
        if (returnedFromSettings)
            closeRequested();
        else
            backToMain();
    }

    onInteractionBlockedChanged: {
        if (interactionBlocked)
            settingsInputSink.forceActiveFocus(Qt.OtherFocusReason);
    }

    // Keep the visual menu enabled (no disabled-state dimming), but
    // intercept pointer input and exclude its display controls from tab focus.
    Item {
        id: settingsInputSink
        Keys.onPressed: function(event) {
            if (menu.interactionBlocked)
                event.accepted = true;
        }
    }

    MouseArea {
        anchors.fill: parent
        z: 100
        visible: menu.interactionBlocked
        enabled: menu.interactionBlocked
        acceptedButtons: Qt.AllButtons
        onPressed: function(mouse) {
            mouse.accepted = true;
            if (root.useSeparateStreamSettingsWindows)
                Qt.callLater(root.focusSeparateStreamSettingsWindow);
        }
        onWheel: function(wheel) { wheel.accepted = true; }
    }

    function openPage(name, item) {
        returnedFromSettings = false;
        page = name
        item.forceActiveFocus(Qt.TabFocusReason)
    }

    function backToMain() {
        returnedFromSettings = false;
        var item = page === "audio" ? audioButton
                 : page === "display" ? displayButton
                 : connectionButton

        page = "main"
        item.forceActiveFocus(Qt.TabFocusReason)
    }

    function toggleMicrophone() {
        if (Chiaki.session && Chiaki.session.connected)
            Chiaki.session.muted = !Chiaki.session.muted
    }

    // Statistiques natives du streaming.

    readonly property bool statsReady:
        !!Chiaki.session && Chiaki.session.connected

    function formatStat(value, decimals, unit) {
        if (!statsReady || typeof value !== "number"
                || !isFinite(value) || value < 0)
            return "—"

        return value.toFixed(decimals).replace(".", ",")
            + (unit ? " " + unit : "")
    }

    readonly property string bitrateText: formatStat(
        Chiaki.session ? Chiaki.session.measuredBitrate : undefined,
        1, "Mbit/s")

    readonly property string packetLossText: formatStat(
        Chiaki.session ? Chiaki.session.averagePacketLoss * 100 : undefined,
        1, "%")

    readonly property string framesLostText: formatStat(
        Chiaki.session ? Chiaki.session.framesLost : undefined,
        0, "")

    readonly property string droppedFramesText: formatStat(
        Chiaki.window.droppedFrames,
        0, "")

    readonly property string queueDepthText: formatStat(
        Chiaki.window.queueDepthAverage,
        1, "")

    readonly property string pendingFrameAgeText: formatStat(
        Chiaki.window.pendingFrameAge * 1000,
        0, "ms")

    readonly property string consoleText:
        !Chiaki.session
            ? qsTr("Aucune session")
            : Chiaki.settings.streamerMode
                ? qsTr("Console masquée")
                : Chiaki.session.host

    component StatCard: Rectangle {
        id: statCard

        property string label: ""
        property string value: "—"

        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumWidth: 0
        Layout.preferredWidth: 1
        Layout.preferredHeight: 56

        radius: 8
        color: "#1a2636"
        border.width: 1
        border.color: "#344456"

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 8
            spacing: 2

            Label {
                Layout.fillWidth: true

                text: statCard.label
                textFormat: Text.PlainText

                color: "#94a3b8"
                font.pixelSize: 12
                elide: Text.ElideRight
            }

            Label {
                Layout.fillWidth: true

                text: statCard.value
                textFormat: Text.PlainText

                color: statCard.value === "—"
                    ? "#94a3b8" : "#22d3ee"

                font.pixelSize: 20
                font.bold: true
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 10
                elide: Text.ElideRight
            }
        }
    }

    // En-tete GameHub

    RowLayout {
        id: overlayHeader

        visible: menu.page === "main"

        anchors.left: mainRow.left
        anchors.right: mainRow.right
        anchors.bottom: mainRow.top
        anchors.bottomMargin: 12

        height: 28
        spacing: 10

        Rectangle {
            Layout.preferredWidth: 3
            Layout.preferredHeight: 22

            radius: 1.5
            color: "#22d3ee"
        }

        Label {
            text: "GAMEHUB"

            color: "#f1f5f9"
            font.pixelSize: 20
            font.bold: true
            font.letterSpacing: 3
        }

        Item {
            Layout.fillWidth: true
        }

        Rectangle {
            Layout.preferredWidth: 7
            Layout.preferredHeight: 7

            radius: 3.5

            color: Chiaki.session && Chiaki.session.connected
                ? "#4ade80"
                : Chiaki.session ? "#fbbf24" : "#94a3b8"
        }

        Label {
            text: Chiaki.session && Chiaki.session.connected
                ? qsTr("PS5 CONNECTÉE")
                : Chiaki.session
                    ? qsTr("CONNEXION EN COURS")
                    : qsTr("DÉCONNECTÉE")

            color: Chiaki.session && Chiaki.session.connected
                ? "#86efac"
                : Chiaki.session ? "#fbbf24" : "#94a3b8"

            font.pixelSize: 12
            font.bold: true
            font.letterSpacing: 0.8
        }
    }

    // Menu principal

    RowLayout {
        id: mainRow

        visible: menu.page === "main"

        // Menu centre sans statistiques laterales.
        readonly property real statsReserve: 0
        readonly property real sideMargin: 30

        width: Math.min(880, Math.max(0,
            parent.width - 2 * sideMargin - statsReserve))

        x: Math.max(sideMargin, Math.min(
            (parent.width - width) / 2,
            parent.width - statsReserve - sideMargin - width))

        anchors.bottom: parent.bottom
        anchors.bottomMargin: 40

        spacing: Math.min(12, width / 20)

        GameHubControls.GameHubOverlayButton {
            id: audioButton

            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredWidth: 120
            Layout.preferredHeight: 100

            text: qsTr("Audio")
            glyphName: "audio"

            KeyNavigation.right: micButton

            onClicked: menu.openPage("audio", volumeSlider)

            Keys.onReturnPressed: function(event) {
                if (!event.isAutoRepeat)
                    clicked()
            }

            Keys.onEscapePressed: menu.closeRequested()
        }

        GameHubControls.GameHubOverlayButton {
            id: micButton

            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredWidth: 120
            Layout.preferredHeight: 100

            text: Chiaki.session && !Chiaki.session.muted
                ? qsTr("Micro actif")
                : qsTr("Micro coupé")

            glyphName: "mic"

            enabled: !!Chiaki.session && Chiaki.session.connected

            KeyNavigation.left: audioButton
            KeyNavigation.right: displayButton

            onClicked: menu.toggleMicrophone()

            Keys.onReturnPressed: function(event) {
                if (!event.isAutoRepeat)
                    clicked()
            }

            Keys.onEscapePressed: menu.closeRequested()
        }

        GameHubControls.GameHubOverlayButton {
            id: displayButton

            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredWidth: 120
            Layout.preferredHeight: 100

            text: qsTr("Affichage")
            glyphName: "monitor"

            KeyNavigation.left: micButton
            KeyNavigation.right: connectionButton

            onClicked: menu.openPage("display", displayBack)

            Keys.onReturnPressed: function(event) {
                if (!event.isAutoRepeat)
                    clicked()
            }

            Keys.onEscapePressed: menu.closeRequested()
        }

        GameHubControls.GameHubOverlayButton {
            id: connectionButton

            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredWidth: 120
            Layout.preferredHeight: 100

            text: qsTr("Connexion")
            glyphName: "activity"

            KeyNavigation.left: displayButton
            KeyNavigation.right: closeButton

            onClicked: menu.openPage("connection", connectionBack)

            Keys.onReturnPressed: function(event) {
                if (!event.isAutoRepeat)
                    clicked()
            }

            Keys.onEscapePressed: menu.closeRequested()
        }

        GameHubControls.GameHubOverlayButton {
            id: closeButton

            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredWidth: 120
            Layout.preferredHeight: 100

            text: qsTr("Quitter")
            glyphName: "exit"

            KeyNavigation.left: connectionButton

            onClicked: {
                if (Chiaki.session)
                    Chiaki.window.close()
                else
                    menu.mainViewRequested()
            }

            Keys.onReturnPressed: function(event) {
                if (!event.isAutoRepeat)
                    clicked()
            }

            Keys.onEscapePressed: menu.closeRequested()
        }
    }

    // Sous-menu Audio

    RowLayout {
        visible: menu.page === "audio"

        anchors.left: audioRow.left
        anchors.right: audioRow.right
        anchors.bottom: audioRow.top
        anchors.bottomMargin: 12

        height: 28
        spacing: 10

        Rectangle {
            Layout.preferredWidth: 3
            Layout.preferredHeight: 22

            radius: 1.5
            color: "#22d3ee"
        }

        Label {
            text: qsTr("AUDIO")

            color: "#f1f5f9"
            font.pixelSize: 20
            font.bold: true
            font.letterSpacing: 3
        }

        Item {
            Layout.fillWidth: true
        }

        Label {
            text: qsTr("Paramètres du streaming")
            color: "#94a3b8"
            font.pixelSize: 12
        }
    }

    RowLayout {
        id: audioRow

        visible: menu.page === "audio"

        x: mainRow.x
        width: mainRow.width
        height: 100

        anchors.bottom: parent.bottom
        anchors.bottomMargin: 40

        spacing: 12

        GameHubControls.GameHubOverlayButton {
            id: audioBack

            Layout.preferredWidth: 120
            Layout.fillHeight: true

            text: qsTr("Retour")
            glyphName: "back"

            KeyNavigation.right: volumeSlider
            KeyNavigation.up: volumeSlider

            onClicked: menu.backToMain()
            Keys.onReturnPressed: clicked()
            Keys.onEscapePressed: menu.backToMain()
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: 0

            Rectangle {
                anchors.fill: parent

                radius: 10
                color: volumeSlider.activeFocus
                    ? "#163747"
                    : "#1a2636"

                border.color: volumeSlider.activeFocus
                    ? "#22d3ee"
                    : "#344456"

                border.width: volumeSlider.activeFocus ? 2 : 1
            }

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 12

                spacing: 4

                RowLayout {
                    Layout.fillWidth: true

                    Label {
                        Layout.fillWidth: true

                        text: qsTr("Volume du streaming")
                        color: "#e5edf7"
                        font.pixelSize: 16
                        elide: Text.ElideRight
                    }

                    Label {
                        text: Math.round(volumeSlider.value / 128 * 100) + " %"
                        color: "#22d3ee"
                        font.pixelSize: 20
                        font.bold: true
                    }
                }

                Slider {
                    id: volumeSlider

                    Layout.fillWidth: true
                    Layout.preferredHeight: 26

                    orientation: Qt.Horizontal
                    from: 0
                    to: 128
                    stepSize: 1

                    value: Chiaki.settings.audioVolume
                    onMoved: Chiaki.settings.audioVolume = value

                    KeyNavigation.down: audioBack
                    Keys.onEscapePressed: menu.backToMain()

                    background: Rectangle {
                        x: volumeSlider.leftPadding + 8
                        y: volumeSlider.topPadding +
                            (volumeSlider.availableHeight - height) / 2

                        width: Math.max(0,
                            volumeSlider.availableWidth - 16)

                        height: 5
                        radius: 2.5
                        color: "#344456"

                        Rectangle {
                            width: parent.width *
                                volumeSlider.visualPosition

                            height: parent.height
                            radius: parent.radius
                            color: "#22d3ee"
                        }
                    }

                    handle: Rectangle {
                        x: volumeSlider.leftPadding +
                            volumeSlider.visualPosition *
                            Math.max(0,
                                volumeSlider.availableWidth - width)

                        y: volumeSlider.topPadding +
                            (volumeSlider.availableHeight - height) / 2

                        width: 16
                        height: 16

                        radius: 8
                        color: "#22d3ee"

                        border.width: 1
                        border.color: "#67e8f9"
                    }
                }

                RowLayout {
                    Layout.fillWidth: true

                    Label {
                        text: "0 %"
                        color: "#94a3b8"
                        font.pixelSize: 11
                    }

                    Item {
                        Layout.fillWidth: true
                    }

                    Label {
                        text: "100 %"
                        color: "#94a3b8"
                        font.pixelSize: 11
                    }
                }
            }
        }
    }

    // Sous-menu Affichage

    component DisplayOption: ToolButton {
        id: optionControl

        Binding {
            target: optionControl
            property: "focusPolicy"
            value: Qt.NoFocus
            when: menu.interactionBlocked
            restoreMode: Binding.RestoreBindingOrValue
        }

        Layout.preferredHeight: 48
        font.pixelSize: 16

        Material.accent: "#22d3ee"
        Material.foreground: activeFocus || checked
            ? "#67e8f9"
            : "#e5edf7"

        background: Rectangle {
            radius: 10

            color: optionControl.activeFocus
                ? "#163747"
                : optionControl.hovered
                    ? "#243447"
                    : "#1a2636"

            border.color: optionControl.activeFocus
                ? "#22d3ee"
                : "#344456"

            border.width: optionControl.activeFocus ? 2 : 1

            opacity: optionControl.enabled ? 1 : 0.45

            Rectangle {
                visible: optionControl.checkable &&
                    optionControl.checked

                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 5

                width: 18
                height: 3
                radius: 1.5

                color: "#22d3ee"
            }
        }
    }

    RowLayout {
        id: displayHeader

        visible: menu.page === "display"

        anchors.left: displayRow.left
        anchors.top: parent.top
        anchors.topMargin: 14

        height: 28
        spacing: 10

        Rectangle {
            Layout.preferredWidth: 3
            Layout.preferredHeight: 22

            radius: 1.5
            color: "#22d3ee"
        }

        Label {
            text: qsTr("AFFICHAGE")

            color: "#f1f5f9"
            font.pixelSize: 20
            font.bold: true
            font.letterSpacing: 3
        }

        Label {
            Layout.leftMargin: 12

            text: qsTr("Paramètres vidéo")

            color: "#94a3b8"
            font.pixelSize: 12
        }
    }

    component DisplayGroupLabel: Label {
        Layout.preferredHeight: 14

        color: "#94a3b8"
        font.pixelSize: 12
        font.bold: true
        font.letterSpacing: 0.8
    }

    ColumnLayout {
        id: displayRow

        visible: menu.page === "display"

        readonly property real statsReserve: 0
        readonly property real sideMargin: 30

        width: Math.min(1200, Math.max(0,
            parent.width - 2 * sideMargin - statsReserve))

        x: Math.max(sideMargin, Math.min(
            (parent.width - width) / 2,
            parent.width - statsReserve - sideMargin - width))

        anchors.top: displayHeader.bottom
        anchors.topMargin: 10
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24

        spacing: 12

        // Format d'image et parametres avances.

        RowLayout {
            Layout.fillWidth: true
            spacing: 18

            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 720

                spacing: 3

                DisplayGroupLabel {
                    text: qsTr("FORMAT D'IMAGE")
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 48

                    spacing: 6

                    DisplayOption {
                        id: displayBack

                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        KeyNavigation.right: zoomButton
                        KeyNavigation.down: defaultButton

                        text: qsTr("Retour")
                        down: activeFocus


                        onClicked: menu.backToMain()
                        Keys.onReturnPressed: clicked()
                        Keys.onEscapePressed: function(event) { menu.cancelDisplayPage(event); }
                    }

                    DisplayOption {
                        id: zoomButton

                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        KeyNavigation.left: displayBack
                        KeyNavigation.right: stretchButton
                        KeyNavigation.down: highQualityButton
                        text: qsTr("Zoom")
                        padding: 10
                        checkable: true
                        checked: Chiaki.window.videoMode == ChiakiWindow.VideoMode.Zoom
                        onToggled: Chiaki.window.videoMode = Chiaki.window.videoMode == ChiakiWindow.VideoMode.Zoom ? ChiakiWindow.VideoMode.Normal : ChiakiWindow.VideoMode.Zoom
                        Keys.onReturnPressed: toggled()
                        Keys.onEscapePressed: function(event) { menu.cancelDisplayPage(event); }
                    }

                    DisplayOption {
                        id: stretchButton

                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        KeyNavigation.left: zoomButton
                        KeyNavigation.right: zoomFactor.visible ? zoomFactor : displaySettingsButton
                        KeyNavigation.down: highQualitySpatialButton
                        text: qsTr("Étirement")
                        padding: 10
                        checkable: true
                        checked: Chiaki.window.videoMode == ChiakiWindow.VideoMode.Stretch
                        onToggled: Chiaki.window.videoMode = Chiaki.window.videoMode == ChiakiWindow.VideoMode.Stretch ? ChiakiWindow.VideoMode.Normal : ChiakiWindow.VideoMode.Stretch
                        Keys.onReturnPressed: toggled()
                        Keys.onEscapePressed: function(event) { menu.cancelDisplayPage(event); }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 160
                        Layout.minimumWidth: 80

                        visible: Chiaki.window.videoMode ==
                            ChiakiWindow.VideoMode.Zoom

                        spacing: 0

                        Slider {
                            id: zoomFactor

                            Binding {
                                target: zoomFactor
                                property: "focusPolicy"
                                value: Qt.NoFocus
                                when: menu.interactionBlocked
                                restoreMode: Binding.RestoreBindingOrValue
                            }

                            Layout.fillWidth: true
                            Layout.preferredHeight: 26

                            Material.accent: "#22d3ee"

                            orientation: Qt.Horizontal
                            from: -1
                            to: 4
                            stepSize: 0.01

                            value: Chiaki.window.ZoomFactor

                            onMoved: {
                                Chiaki.window.ZoomFactor = value
                                Chiaki.settings.sZoomFactor = value
                            }

                            KeyNavigation.priority: KeyNavigation.BeforeItem
                            KeyNavigation.left: null
                            KeyNavigation.right: null
                            KeyNavigation.up: stretchButton
                            KeyNavigation.down: highQualitySpatialButton

                            Keys.onEscapePressed: function(event) { menu.cancelDisplayPage(event); }
                        }

                        Label {
                            Layout.alignment: Qt.AlignHCenter

                            text: {
                                if (zoomFactor.value === -1)
                                    return qsTr("Sans bandes noires")

                                if (zoomFactor.value >= 0)
                                    return (zoomFactor.value + 1).toFixed(2) + " x"

                                return zoomFactor.value.toFixed(2) + " x"
                            }

                            color: zoomFactor.activeFocus
                                ? "#22d3ee"
                                : "#94a3b8"

                            font.pixelSize: 12
                        }
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 360

                spacing: 3

                DisplayGroupLabel {
                    text: qsTr("PARAMÈTRES AVANCÉS")
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 48

                    spacing: 6

                    DisplayOption {
                        id: displaySettingsButton

                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        KeyNavigation.left: stretchButton
                        KeyNavigation.right: placeboSettingsButton.visible ? placeboSettingsButton : displaySettingsButton
                        KeyNavigation.down: highQualityAdvancedSpatialButton
                        text: qsTr("Paramètres")
                        padding: 10
                        checkable: false
                        icon.source: "qrc:/icons/settings-20px.svg"
                        onClicked: menu.displaySettingsRequested(false)
                        Keys.onReturnPressed: function(event) {
                            if (!event.isAutoRepeat && !menu.interactionBlocked)
                                menu.displaySettingsRequested(true);
                        }
                        Keys.onEscapePressed: function(event) { menu.cancelDisplayPage(event); }
                    }

                    DisplayOption {
                        id: placeboSettingsButton

                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        KeyNavigation.left: displaySettingsButton
                        KeyNavigation.down: customButton
                        text: qsTr("Libplacebo")
                        icon.source: "qrc:/icons/settings-20px.svg"
                        padding: 10
                        checkable: false
                        visible: Chiaki.window.videoPreset == ChiakiWindow.VideoPreset.Custom
                        onClicked: menu.placeboSettingsRequested(false)
                        Keys.onReturnPressed: function(event) {
                            if (!event.isAutoRepeat && !menu.interactionBlocked)
                                menu.placeboSettingsRequested(true);
                        }
                        Keys.onEscapePressed: function(event) { menu.cancelDisplayPage(event); }
                    }
                }
            }
        }

        // Qualite graphique.

        ColumnLayout {
            Layout.fillWidth: true

            spacing: 3

            DisplayGroupLabel {
                text: qsTr("QUALITÉ GRAPHIQUE")
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 48

                spacing: 6

                DisplayOption {
                    id: defaultButton

                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    KeyNavigation.right: highQualityButton
                    KeyNavigation.up: displayBack
                    text: qsTr("Standard")
                    padding: 10
                    checkable: true
                    checked: Chiaki.window.videoPreset == ChiakiWindow.VideoPreset.Default
                    onToggled: {
                        Chiaki.window.videoPreset = ChiakiWindow.VideoPreset.Default
                        Chiaki.settings.videoPreset = ChiakiWindow.VideoPreset.Default
                    }
                    Keys.onReturnPressed: toggled()
                    Keys.onEscapePressed: function(event) { menu.cancelDisplayPage(event); }
                }

                DisplayOption {
                    id: highQualityButton

                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    KeyNavigation.left: defaultButton
                    KeyNavigation.right: highQualitySpatialButton
                    KeyNavigation.up: zoomButton
                    text: qsTr("Haute qualité")
                    padding: 10
                    checkable: true
                    checked: Chiaki.window.videoPreset == ChiakiWindow.VideoPreset.HighQuality
                    onToggled: {
                        Chiaki.window.videoPreset = ChiakiWindow.VideoPreset.HighQuality
                        Chiaki.settings.videoPreset = ChiakiWindow.VideoPreset.HighQuality
                    }
                    Keys.onReturnPressed: toggled()
                    Keys.onEscapePressed: function(event) { menu.cancelDisplayPage(event); }
                }

                DisplayOption {
                    id: highQualitySpatialButton

                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    KeyNavigation.left: highQualityButton
                    KeyNavigation.right: highQualityAdvancedSpatialButton
                    KeyNavigation.up: zoomFactor.visible ? zoomFactor : stretchButton
                    text: qsTr("HQ Spatial")
                    padding: 10
                    checkable: true
                    checked: Chiaki.window.videoPreset == ChiakiWindow.VideoPreset.HighQualitySpatial
                    onToggled: {
                        Chiaki.window.videoPreset = ChiakiWindow.VideoPreset.HighQualitySpatial
                        Chiaki.settings.videoPreset = ChiakiWindow.VideoPreset.HighQualitySpatial
                    }
                    Keys.onReturnPressed: toggled()
                    Keys.onEscapePressed: function(event) { menu.cancelDisplayPage(event); }
                }

                DisplayOption {
                    id: highQualityAdvancedSpatialButton

                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    KeyNavigation.left: highQualitySpatialButton
                    KeyNavigation.right: customButton
                    KeyNavigation.up: displaySettingsButton
                    text: qsTr("HQ Spatial avancé")
                    padding: 10
                    checkable: true
                    checked: Chiaki.window.videoPreset == ChiakiWindow.VideoPreset.HighQualityAdvancedSpatial
                    onToggled: {
                        Chiaki.window.videoPreset = ChiakiWindow.VideoPreset.HighQualityAdvancedSpatial
                        Chiaki.settings.videoPreset = ChiakiWindow.VideoPreset.HighQualityAdvancedSpatial
                    }
                    Keys.onReturnPressed: toggled()
                    Keys.onEscapePressed: function(event) { menu.cancelDisplayPage(event); }
                }

                DisplayOption {
                    id: customButton

                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    KeyNavigation.left: highQualityAdvancedSpatialButton
                    KeyNavigation.up: placeboSettingsButton.visible ? placeboSettingsButton : displaySettingsButton
                    text: qsTr("Personnalisé")
                    padding: 10
                    checkable: true
                    checked: Chiaki.window.videoPreset == ChiakiWindow.VideoPreset.Custom
                    onToggled: {
                        Chiaki.window.videoPreset = ChiakiWindow.VideoPreset.Custom
                        Chiaki.settings.videoPreset = ChiakiWindow.VideoPreset.Custom
                    }
                    Keys.onReturnPressed: toggled()
                    Keys.onEscapePressed: function(event) { menu.cancelDisplayPage(event); }
                }
            }
        }
    }

    // Sous-menu Connexion.

    RowLayout {
        visible: menu.page === "connection"

        anchors.left: connectionRow.left
        anchors.right: connectionRow.right
        anchors.bottom: connectionRow.top
        anchors.bottomMargin: 8

        height: 28
        spacing: 10

        Rectangle {
            Layout.preferredWidth: 3
            Layout.preferredHeight: 22

            radius: 1.5
            color: "#22d3ee"
        }

        Label {
            text: qsTr("CONNEXION")

            color: "#f1f5f9"
            font.pixelSize: 20
            font.bold: true
            font.letterSpacing: 1
        }

        Label {
            Layout.fillWidth: true

            text: qsTr("Performances du streaming") + " · " + menu.consoleText
            textFormat: Text.PlainText
            color: "#94a3b8"
            font.pixelSize: 12
            elide: Text.ElideRight
        }

        Rectangle {
            Layout.preferredWidth: 7
            Layout.preferredHeight: 7

            radius: 3.5
            color: menu.statsReady ? "#4ade80" : "#94a3b8"
        }

        Label {
            text: menu.statsReady
                ? qsTr("CONNECTÉE")
                : qsTr("NON CONNECTÉE")

            color: menu.statsReady ? "#86efac" : "#94a3b8"
            font.pixelSize: 12
            font.bold: true
        }
    }

    RowLayout {
        id: connectionRow

        visible: menu.page === "connection"

        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24

        width: Math.min(1200, Math.max(0, parent.width - 60))
        height: 120
        spacing: 12

        GameHubControls.GameHubOverlayButton {
            id: connectionBack

            Layout.preferredWidth: Math.min(120, connectionRow.width * 0.18)
            Layout.minimumWidth: 0
            Layout.fillHeight: true

            text: qsTr("Retour")
            glyphName: "back"

            onClicked: menu.backToMain()

            Keys.onReturnPressed: function(event) {
                if (!event.isAutoRepeat)
                    clicked()
            }

            Keys.onEscapePressed: menu.backToMain()
        }

        GridLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: 0

            columns: 3
            columnSpacing: 8
            rowSpacing: 8

            StatCard {
                label: qsTr("Débit vidéo")
                value: menu.bitrateText
            }

            StatCard {
                label: qsTr("Perte de paquets")
                value: menu.packetLossText
            }

            StatCard {
                label: qsTr("Images perdues")
                value: menu.framesLostText
            }

            StatCard {
                label: qsTr("Images ignorées")
                value: menu.droppedFramesText
            }

            StatCard {
                label: qsTr("File vidéo moy.")
                value: menu.queueDepthText
            }

            StatCard {
                label: qsTr("Âge image en attente")
                value: menu.pendingFrameAgeText
            }
        }
    }
}
