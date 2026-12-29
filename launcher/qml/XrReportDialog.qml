// Moonlight XR Native (lane sentry-reports): the crash report offer in the flat window, and Suggest a Feature from
// the Settings page (launcher/src/mlxrreport.h). Don't Send / Cancel is the default (Escape, B, closing the dialog);
// Save keeps a masked zip on the headset; with a Sentry DSN in the build, See What's Sent shows the exact text and
// Send sends it (the first Send shows one screen first, never again). Nothing is sent without a press. GPLv3.
import QtQuick 2.0
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.2

import MlxrReport 1.0

NavigableDialog {
    id: dialog

    property string kind: "crash"   // "crash" or "feature"
    property string part: ""
    property string headline: ""
    property string hint: ""
    property bool canSend: false
    property bool busy: false
    property bool previewing: false
    property bool consenting: false
    property string status: ""
    property bool answered: false
    property string area: ""
    readonly property bool feature: kind === "feature"
    readonly property int featureMax: 500
    readonly property var areas: [
        { val: "streaming", text: qsTr("Streaming") },
        { val: "display", text: qsTr("Display") },
        { val: "controls", text: qsTr("Controls") },
        { val: "audio", text: qsTr("Audio") },
        { val: "launcher", text: qsTr("Launcher") },
        { val: "other", text: qsTr("Other") }
    ]

    closePolicy: busy ? Popup.NoAutoClose : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)
    modal: true

    function resetState() {   // not reset(): that is Dialog's own signal (Qt 6), which a function cannot replace
        closeTimer.stop()
        previewing = false
        consenting = false
        status = ""
        answered = false
        area = ""
        noteField.text = ""
    }

    // A crash report waiting from the last run
    function offer(p, h, t, c) {
        kind = "crash"
        part = p
        headline = h
        hint = t
        canSend = c
        resetState()
        open()
    }

    // The Settings page's Suggest a Feature
    function offerFeature(c) {
        kind = "feature"
        part = "launcher"
        headline = qsTr("Suggest a Feature")
        hint = ""
        canSend = c
        resetState()
        open()
    }

    function sendNow() {
        dialog.consenting = false
        dialog.busy = true
        MlxrReport.send(dialog.kind, dialog.part, noteField.text, dialog.area)
    }

    onOpened: noteField.forceActiveFocus()
    // Don't Send: the button, Escape, a press outside; Save and Send answered it already
    onClosed: {
        closeTimer.stop()
        if (!answered && kind === "crash") {
            MlxrReport.dismiss(part)
        }
        MlxrReport.forget()
    }

    Connections {
        target: MlxrReport
        function onPreviewReady(text) {
            if (!dialog.visible) return
            dialog.busy = false
            previewText.text = text
            dialog.previewing = true
        }
        function onFinished(ok, message) {
            if (!dialog.visible) return
            dialog.busy = false
            dialog.status = message
            if (ok) {
                dialog.answered = true
                closeTimer.start()
            }
        }
    }

    Timer {
        id: closeTimer
        interval: 3500
        onTriggered: dialog.close()
    }

    ColumnLayout {
        spacing: 10
        width: Math.min(560, dialog.parent.width - 80)

        Label {
            text: dialog.headline
            font.bold: true
            font.pointSize: 14
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }

        Label {
            visible: dialog.hint !== "" && !dialog.previewing && !dialog.consenting
            text: dialog.hint
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }

        // the first Send's one screen
        Label {
            visible: dialog.consenting
            text: qsTr("Reports are sent only when you press Send. PC names, addresses, your user name and Wi-Fi names are masked. No account, no tracking.")
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }

        Label {
            visible: !dialog.previewing && !dialog.consenting
            text: dialog.canSend
                  ? (dialog.feature
                     ? qsTr("Send shares your words, the app version and the SteamOS and SteamVR versions with the developer, nothing else. Save keeps them on the headset.")
                     : qsTr("Send shares the crash, the main settings and the last lines of the logs with the developer, masked. Save keeps a masked zip on the headset."))
                  : qsTr("This build cannot send. Save makes a zip for a GitHub issue.")
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            opacity: 0.8
        }

        Label {
            visible: !dialog.previewing && !dialog.consenting
            text: dialog.feature ? qsTr("What should Moonlight XR do?") : qsTr("What you did, what you expected, what happened")
        }

        TextArea {
            id: noteField
            visible: !dialog.previewing && !dialog.consenting
            enabled: !dialog.busy
            Layout.fillWidth: true
            Layout.preferredHeight: dialog.feature ? 110 : 70
            wrapMode: TextEdit.Wrap
            placeholderText: dialog.feature ? qsTr("One idea, in a sentence or two") : ""
            // a suggestion stops at 500 characters
            onTextChanged: {
                if (dialog.feature && text.length > dialog.featureMax) {
                    text = text.substring(0, dialog.featureMax)
                    cursorPosition = text.length
                }
            }
        }

        RowLayout {
            visible: !dialog.previewing && !dialog.consenting
            Layout.fillWidth: true
            Label {
                text: qsTr("Don't type names or addresses.")
                Layout.fillWidth: true
                font.pointSize: 9
                opacity: 0.7
            }
            Label {
                visible: dialog.feature
                text: noteField.text.length + " / " + dialog.featureMax
                font.pointSize: 9
                opacity: 0.7
            }
        }

        // Suggest a Feature's Area, optional: a press on the chosen one clears it
        Flow {
            visible: dialog.feature && !dialog.previewing && !dialog.consenting
            Layout.fillWidth: true
            spacing: 6
            Label {
                text: qsTr("Area")
                height: areaRepeater.count > 0 ? 36 : implicitHeight
                verticalAlignment: Text.AlignVCenter
                rightPadding: 6
            }
            Repeater {
                id: areaRepeater
                model: dialog.areas
                delegate: Button {
                    text: modelData.text
                    flat: dialog.area !== modelData.val
                    highlighted: dialog.area === modelData.val
                    enabled: !dialog.busy
                    onClicked: dialog.area = dialog.area === modelData.val ? "" : modelData.val
                }
            }
        }

        ScrollView {
            visible: dialog.previewing
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(320, dialog.parent.height - 260)
            clip: true

            TextArea {
                id: previewText
                readOnly: true
                wrapMode: TextEdit.Wrap
                font.family: "monospace"
                font.pointSize: 9
            }
        }

        Label {
            visible: dialog.status !== "" || dialog.busy
            text: dialog.busy ? qsTr("Preparing report…") : dialog.status
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            opacity: 0.8
        }
    }

    footer: DialogButtonBox {
        enabled: !dialog.busy

        Button {
            text: dialog.feature || dialog.consenting ? qsTr("Cancel") : qsTr("Don't Send")
            DialogButtonBox.buttonRole: dialog.consenting ? DialogButtonBox.ActionRole : DialogButtonBox.RejectRole
            onClicked: {
                if (dialog.consenting) dialog.consenting = false
            }
        }
        Button {
            visible: dialog.canSend && !dialog.consenting
            text: dialog.previewing ? qsTr("Back") : qsTr("See What's Sent")
            enabled: !dialog.feature || dialog.previewing || noteField.text.trim() !== ""
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: {
                closeTimer.stop()   // a Save just before it
                if (dialog.previewing) {
                    dialog.previewing = false
                }
                else {
                    dialog.busy = true
                    MlxrReport.preview(dialog.kind, dialog.part, noteField.text, dialog.area)
                }
            }
        }
        Button {
            visible: !dialog.consenting
            text: qsTr("Save")
            enabled: !dialog.feature || noteField.text.trim() !== ""
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: {
                dialog.busy = true
                MlxrReport.save(dialog.kind, dialog.part, noteField.text, dialog.area)
            }
        }
        Button {
            visible: dialog.canSend
            text: qsTr("Send")
            enabled: !dialog.feature || noteField.text.trim() !== ""
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: {
                closeTimer.stop()   // a Save just before it
                if (!dialog.consenting && !MlxrReport.consentShown()) {
                    dialog.consenting = true
                    return
                }
                if (dialog.consenting) MlxrReport.consentDone()
                dialog.sendNow()
            }
        }
    }
}
