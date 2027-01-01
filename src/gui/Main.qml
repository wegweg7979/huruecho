import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtQuick.Window

Window {
    id: win
    objectName: "mainWindow"
    width: 1220
    height: 800
    minimumWidth: 1060
    minimumHeight: 680
    visible: true
    color: theme.background
    title: "huruecho — tape echo"
    property var echoModelRef: echo

    function fmtDb(v) { return (v <= -119.5 ? "−∞" : v.toFixed(1)) + " dB" }

    Rectangle {
        anchors.fill: parent
        color: theme.background
        radius: theme.radius

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 8
            spacing: 6

            // ---------------- header ----------------
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 44
                color: theme.darkBackground
                radius: 4
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 10

                    Text {
                        text: "HURUECHO"
                        font.family: theme.pixelFontFamily
                        font.pixelSize: 22
                        font.bold: true
                        color: theme.brightForeground
                    }
                    Text {
                        text: "tape echo · " + echo.modeName
                        font.family: theme.fontFamily
                        font.pixelSize: 11
                        color: theme.muted
                    }

                    Item { Layout.fillWidth: true }

                    // preset selector
                    Rectangle {
                        width: 26; height: 26; radius: 3
                        color: theme.lighterBackground
                        Text { anchors.centerIn: parent; text: "◀"; font.pixelSize: 11; color: theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: win.stepPreset(-1) }
                    }
                    Rectangle {
                        objectName: "presetName"
                        width: 116; height: 26; radius: 3
                        color: theme.lighterBackground
                        Text {
                            anchors.centerIn: parent
                            text: echo.presetName !== "" ? echo.presetName : "custom"
                            font.family: theme.fontFamily; font.pixelSize: 12; color: theme.brightForeground
                        }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: presetPopup.visible = !presetPopup.visible }
                    }
                    Rectangle {
                        width: 26; height: 26; radius: 3
                        color: theme.lighterBackground
                        Text { anchors.centerIn: parent; text: "▶"; font.pixelSize: 11; color: theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: win.stepPreset(1) }
                    }

                    // undo / redo / reset
                    Rectangle {
                        width: 30; height: 26; radius: 3
                        color: theme.lighterBackground
                        opacity: echo.canUndo ? 1 : 0.35
                        Text { anchors.centerIn: parent; text: "↶"; font.pixelSize: 14; color: theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: echo.undo() }
                    }
                    Rectangle {
                        width: 30; height: 26; radius: 3
                        color: theme.lighterBackground
                        opacity: echo.canRedo ? 1 : 0.35
                        Text { anchors.centerIn: parent; text: "↷"; font.pixelSize: 14; color: theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: echo.redo() }
                    }
                    Rectangle {
                        width: 62; height: 26; radius: 3
                        color: theme.lighterBackground
                        Text { anchors.centerIn: parent; text: "reset"; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.foreground }
                        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: echo.reset() }
                    }

                    // RE-201 mode selector strip (1..12)
                    Row {
                        spacing: 2
                        Repeater {
                            model: 12
                            delegate: Rectangle {
                                objectName: "modeButton" + index
                                width: 28; height: 26; radius: 3
                                color: echo.mode === index + 1 ? theme.accent : theme.lighterBackground
                                Text {
                                    anchors.centerIn: parent; text: index + 1
                                    font.family: theme.fontFamily; font.pixelSize: 11
                                    color: echo.mode === index + 1 ? theme.darkBackground : theme.foreground
                                }
                                MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: echo.setMode(index + 1) }
                            }
                        }
                    }
                }
            }

            // ---------------- canvas ----------------
            EchoCanvas {
                id: canvas
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 260
                echoModel: echo
            }

            // ---------------- main knobs ----------------
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 106
                spacing: 0
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Repeat Rate"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: echo.repeatRate * 100
                    onEdited: function(v) { echo.setParam("repeatRate", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Intensity"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: echo.intensity * 100
                    onEdited: function(v) { echo.setParam("intensity", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Bass"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: echo.bass * 100
                    onEdited: function(v) { echo.setParam("bass", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Treble"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: echo.treble * 100
                    onEdited: function(v) { echo.setParam("treble", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Echo Vol"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: echo.echoVol * 100
                    onEdited: function(v) { echo.setParam("echoVol", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Reverb Vol"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: echo.reverbVol * 100
                    onEdited: function(v) { echo.setParam("reverbVol", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Wow"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: echo.wow * 100
                    onEdited: function(v) { echo.setParam("wow", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Drive"; unit: "%"; from: 0; to: 100; decimals: 0
                    value: echo.drive * 100
                    onEdited: function(v) { echo.setParam("drive", v / 100) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "In"; unit: "dB"; from: -24; to: 24; decimals: 1
                    value: echo.inputDb
                    onEdited: function(v) { echo.setParam("input", v) }
                }
                Knob {
                    Layout.fillWidth: true; Layout.maximumWidth: 116
                    label: "Out"; unit: "dB"; from: -24; to: 24; decimals: 1
                    value: echo.outputDb
                    onEdited: function(v) { echo.setParam("output", v) }
                }
            }

            // ---------------- footer ----------------
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 60
                color: theme.darkerBackground
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 0
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 32
                        Layout.leftMargin: 12
                        Layout.rightMargin: 12
                        spacing: 8
                        Text { text: "in"; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.muted }
                        ComboBox {
                            id: inputPicker
                            objectName: "inputPicker"
                            enabled: !echo.racked
                            opacity: echo.racked ? 0.45 : 1.0
                            Layout.preferredWidth: 250
                            model: echo.inputLabels
                            // The widget writes currentIndex itself on
                            // activation, which kills a plain `currentIndex:`
                            // binding — then a failed switch (or a change made
                            // from the CLI) could never be reflected back. A
                            // Binding object survives that write, so the picker
                            // keeps tracking the model.
                            Binding {
                                target: inputPicker
                                property: "currentIndex"
                                value: echo.inputIndex
                                restoreMode: Binding.RestoreNone
                            }
                            onActivated: echo.setInputIndex(currentIndex)
                            font.family: theme.fontFamily; font.pixelSize: 12
                            background: Rectangle { color: theme.lighterBackground; radius: 3; border.color: theme.muted }
                            contentItem: Text { leftPadding: 8; verticalAlignment: Text.AlignVCenter; text: inputPicker.displayText; font.family: theme.fontFamily; font.pixelSize: 12; color: theme.brightForeground; elide: Text.ElideRight }
                            popup: Popup { y: inputPicker.height; width: inputPicker.width; padding: 1
                                background: Rectangle { color: theme.darkBackground; border.color: theme.muted }
                                contentItem: ListView { implicitHeight: Math.min(360, contentHeight); clip: true; model: inputPicker.delegateModel; currentIndex: inputPicker.highlightedIndex; ScrollIndicator.vertical: ScrollIndicator {} } }
                        }
                        Text { text: "out"; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.muted }
                        ComboBox {
                            id: outputPicker
                            objectName: "outputPicker"
                            enabled: !echo.racked
                            opacity: echo.racked ? 0.45 : 1.0
                            Layout.preferredWidth: 250
                            model: echo.outputLabels
                            Binding {
                                target: outputPicker
                                property: "currentIndex"
                                value: echo.outputIndex
                                restoreMode: Binding.RestoreNone
                            }
                            onActivated: echo.setOutputIndex(currentIndex)
                            font.family: theme.fontFamily; font.pixelSize: 12
                            background: Rectangle { color: theme.lighterBackground; radius: 3; border.color: theme.muted }
                            contentItem: Text { leftPadding: 8; verticalAlignment: Text.AlignVCenter; text: outputPicker.displayText; font.family: theme.fontFamily; font.pixelSize: 12; color: theme.brightForeground; elide: Text.ElideRight }
                            popup: Popup { y: outputPicker.height; width: outputPicker.width; padding: 1
                                background: Rectangle { color: theme.darkBackground; border.color: theme.muted }
                                contentItem: ListView { implicitHeight: Math.min(360, contentHeight); clip: true; model: outputPicker.delegateModel; currentIndex: outputPicker.highlightedIndex; ScrollIndicator.vertical: ScrollIndicator {} } }
                        }
                        Rectangle {
                            objectName: "devicesRefresh"
                            enabled: !echo.racked
                            opacity: echo.racked ? 0.45 : 1.0
                            width: 74; height: 24; radius: 3
                            color: theme.lighterBackground
                            Text { anchors.centerIn: parent; text: "refresh"; font.family: theme.fontFamily; font.pixelSize: 11; color: theme.foreground }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: echo.refreshDevices() }
                        }
                        Item { Layout.fillWidth: true }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 28
                        Layout.leftMargin: 12; Layout.rightMargin: 12
                        spacing: 14
                        Rectangle {
                            id: chainButton
                            objectName: "chainButton"
                            Layout.preferredWidth: 98; Layout.preferredHeight: 22; radius: 3
                            color: echo.chainOn ? theme.accent : theme.lighterBackground
                            opacity: echo.chainBusy ? 0.6 : 1
                            Text { anchors.centerIn: parent
                                   text: "chain: " + (echo.chainBusy ? "…" : (echo.chainOn ? "on" : "off"))
                                   font.family: theme.fontFamily; font.pixelSize: 10
                                   color: echo.chainOn ? theme.darkBackground : theme.foreground }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: echo.toggleChain() }
                        }
                        Text {
                            visible: echo.racked
                            objectName: "rackHint"
                            Layout.preferredWidth: visible ? implicitWidth : 0
                            text: "slot " + (echo.rackSlot + 1) + " — in/out follow the chain (routing is set in hururack)"
                            font.family: theme.fontFamily; font.pixelSize: 10
                            color: theme.yellow
                        }
                        Rectangle {
                            id: bypassButton
                            objectName: "bypassButton"
                            visible: echo.chainOn
                            Layout.preferredWidth: visible ? 104 : 0; Layout.preferredHeight: 22; radius: 3
                            color: echo.chainBypassed ? theme.yellow : theme.lighterBackground
                            opacity: echo.chainBusy ? 0.6 : 1
                            Text { anchors.centerIn: parent
                                   text: "bypass: " + (echo.chainBypassed ? "on" : "off")
                                   font.family: theme.fontFamily; font.pixelSize: 11
                                   color: echo.chainBypassed ? theme.darkBackground : theme.foreground }
                            MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                                onClicked: echo.toggleChainBypass() }
                        }
                        Text {
                            text: echo.pluginRunning ? "● chain live" : "○ chain idle"
                            font.family: theme.fontFamily; font.pixelSize: 10
                            color: echo.pluginRunning ? theme.green : theme.muted
                        }
                        Text {
                            text: "in " + win.fmtDb(echo.levelIn) + "   out " + win.fmtDb(echo.levelOut)
                            font.family: "monospace"; font.pixelSize: 10; color: theme.foreground
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            id: statusText
                            objectName: "statusText"
                            text: echo.status !== "" ? echo.status : "mode selector: pick a head combination · intensity drives repeats to self-oscillation"
                            elide: Text.ElideRight
                            font.family: theme.fontFamily; font.pixelSize: 10; color: theme.muted
                            Layout.maximumWidth: 520
                        }
                    }
                }
            }
        }

        // ---------------- preset popup ----------------
        Rectangle {
            id: presetPopup
            objectName: "presetPopup"
            visible: false
            x: 8; y: 50
            width: 190
            height: Math.min(360, 12 + echo.presets.length * 24)
            color: theme.darkBackground
            border.color: theme.lighterBackground
            border.width: 1
            radius: 4
            z: 20
            ListView {
                anchors.fill: parent; anchors.margins: 6
                model: echo.presets
                spacing: 2
                delegate: Rectangle {
                    width: ListView.view.width; height: 24; radius: 2
                    color: echo.presetName === modelData ? theme.accent : "transparent"
                    Text {
                        anchors.verticalCenter: parent.verticalCenter; x: 8
                        text: modelData
                        font.family: theme.fontFamily; font.pixelSize: 11
                        color: echo.presetName === modelData ? theme.darkBackground : theme.foreground
                    }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor
                        onClicked: { echo.loadPreset(modelData); presetPopup.visible = false } }
                }
            }
        }
    }

    function stepPreset(dir) {
        const ps = echo.presets
        if (ps.length === 0) return
        let i = ps.indexOf(echo.presetName)
        i = (i < 0 ? 0 : i + dir + ps.length) % ps.length
        echo.loadPreset(ps[i])
    }
}
