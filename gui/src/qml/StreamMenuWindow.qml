import QtQuick
import "controls" as GameHubControls
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Window

import org.streetpea.chiaking

Window {
    id: streamMenuWindow

    property real uiScale: 1
    property int requestedMenuHeight: Math.round(200 * uiScale)

    height: requestedMenuHeight

    property bool open: false
    property bool closing: false
    property bool interactionBlocked: false

    readonly property bool wideMenu: sharedMenu.page === "display"

    signal closeRequested()
    signal displaySettingsRequested()
    signal placeboSettingsRequested()
    signal mainViewRequested()
    signal closeAnimationFinished()

    visible: open || closing
    flags: Qt.Tool | Qt.FramelessWindowHint
    color: "transparent"
    modality: Qt.NonModal

    function focusInitialItem() {
        if (!open || !visible || interactionBlocked)
            return;

        raise();
        requestActivate();

        sharedMenu.initialFocusItem.forceActiveFocus(
            Qt.TabFocusReason);
    }

    onVisibleChanged: {
        if (visible && open)
            focusTimer.restart();
        else
            focusTimer.stop();
    }

    function restoreAdvancedFocus(page) {
        if (!open || !visible || interactionBlocked)
            return;
        focusTimer.stop();
        raise();
        requestActivate();
        sharedMenu.restoreAdvancedFocus(page);
    }

    onActiveChanged: {
        if (!active || !visible || !open)
            return;
        if (interactionBlocked)
            Qt.callLater(root.focusSeparateStreamSettingsWindow);
        else if (!Chiaki.managedStream)
            focusTimer.restart();
    }

    onInteractionBlockedChanged: {
        if (interactionBlocked)
            focusTimer.stop();
    }

    Shortcut {
        sequence: StandardKey.Cancel
        enabled: !streamMenuWindow.interactionBlocked
        autoRepeat: !Chiaki.managedStream
        onActivated: streamMenuWindow.closeRequested()
    }

    Shortcut {
        sequence: "Ctrl+O"
        enabled: !streamMenuWindow.interactionBlocked
        autoRepeat: !Chiaki.managedStream
        onActivated: {
            if (streamMenuWindow.open)
                streamMenuWindow.closeRequested();
        }
    }

    Behavior on y {
        NumberAnimation {
            id: menuAnimation
            duration: 250
            onRunningChanged: {
                if (!running && streamMenuWindow.closing && !streamMenuWindow.open)
                    streamMenuWindow.closeAnimationFinished();
            }
        }
    }

    onOpenChanged: {
        if (!open && closing) {
            Qt.callLater(function() {
                if (!streamMenuWindow.open &&
                    streamMenuWindow.closing &&
                    !menuAnimation.running)
                    streamMenuWindow.closeAnimationFinished();
            });
        }
    }

    Timer {
        id: focusTimer
        interval: 0
        repeat: false
        onTriggered: {
            if (streamMenuWindow.visible)
                streamMenuWindow.focusInitialItem();
        }
    }

    FocusScope {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom

        width: Math.min(
            parent.width / streamMenuWindow.uiScale,
            sharedMenu.page === "display" ? 1600 : 1320)

        height: Math.min(
            parent.height,
            streamMenuWindow.requestedMenuHeight) / streamMenuWindow.uiScale

        transformOrigin: Item.Bottom
        scale: streamMenuWindow.uiScale
        focus: true
        Keys.onMenuPressed: {
            if (!streamMenuWindow.interactionBlocked)
                streamMenuWindow.closeRequested();
        }
        Keys.onEscapePressed: function(event) {
            if (!streamMenuWindow.interactionBlocked &&
                    (!Chiaki.managedStream || !event.isAutoRepeat))
                streamMenuWindow.closeRequested();
        }

        GameHubControls.GameHubOverlaySurface {
            anchors.fill: parent
        }

        GameHubStreamMenu {
            id: sharedMenu
            menuOpen: streamMenuWindow.open || streamMenuWindow.closing
            interactionBlocked: streamMenuWindow.interactionBlocked
            onCloseRequested: streamMenuWindow.closeRequested()
            onMainViewRequested: streamMenuWindow.mainViewRequested()
            onDisplaySettingsRequested: streamMenuWindow.displaySettingsRequested()
            onPlaceboSettingsRequested: streamMenuWindow.placeboSettingsRequested()
        }

    }
}
