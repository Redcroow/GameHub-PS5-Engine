import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

import "." as C

C.ComboBox {
    id: control

    // Popup items are rendered outside the scaled settings content.
    readonly property real popupUiScale: {
        let factor = 1
        let item = control

        while (item) {
            factor *= item.scale
            item = item.parent
        }

        return Math.max(0.01, factor)
    }

    popup.width: Math.max(1, Math.round(control.width * popupUiScale))
    popup.height: {
        const desiredHeight =
            Math.min(control.count, 8) * 44 * control.popupUiScale
            + popup.topPadding + popup.bottomPadding

        const windowHeight = control.Window.height

        if (windowHeight <= 0)
            return Math.max(1, desiredHeight)

        const availableHeight = windowHeight
            - Math.max(0, popup.topMargin)
            - Math.max(0, popup.bottomMargin)

        return Math.max(1, Math.min(desiredHeight, availableHeight))
    }

    font.pixelSize: 18
    hoverEnabled: true

    Material.accent: "#22d3ee"
    Material.foreground: "#e5edf7"
    Material.background: "#101825"

    // Fond de la liste deroulante.

    popup.background: Rectangle {
        radius: 10 * control.popupUiScale
        color: "#101825"

        border.width: 1
        border.color: "#40596c"
    }

    // Apparence des options, selection native conservee.

    delegate: ItemDelegate {
        id: option

        required property int index

        width: ListView.view
            ? ListView.view.width
            : control.width

        height: 44 * control.popupUiScale
        leftPadding: 12 * control.popupUiScale
        rightPadding: 12 * control.popupUiScale

        hoverEnabled: true

        text: control.textAt(index)

        highlighted: control.highlightedIndex === index

        font.pixelSize: Math.max(1, Math.round(16 * control.popupUiScale))

        background: Rectangle {
            radius: 6 * control.popupUiScale

            color: option.highlighted
                ? "#163747"
                : option.hovered
                    ? "#243447"
                    : "#101825"

            border.width: option.highlighted ? 1 : 0
            border.color: "#22d3ee"
        }

        contentItem: Text {
            text: option.text
            font: option.font

            color: option.highlighted ||
                control.currentIndex === option.index
                    ? "#22d3ee"
                    : "#e5edf7"

            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
    }

    background: Rectangle {
        radius: 10

        color: control.activeFocus || control.popup.visible
            ? "#163747"
            : control.hovered
                ? "#243447"
                : "#1a2636"

        border.color: control.activeFocus || control.popup.visible
            ? "#22d3ee"
            : "#344456"

        border.width: control.activeFocus || control.popup.visible
            ? 2 : 1

        opacity: control.enabled ? 1 : 0.45
    }
}
