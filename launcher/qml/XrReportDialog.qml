// Moonlight XR Native (lane sentry-reports): the crash report offer in the flat window (launcher/src/mlxrreport.h).
// Don't Send is the default (Escape, B, closing the dialog); Save keeps a masked zip on the headset; with a Sentry
// DSN in the build, See What's Sent shows the exact text and Send sends it. Nothing is sent without a press. GPLv3.
import QtQuick 2.0
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.2

import MlxrReport 1.0

NavigableDialog {
    id: dialog

    property string part: ""
    property string headline: ""
    property bool canSend: false
    property bool busy: false
    property bool previewing: false
    property string status: ""
    property bool answered: false

    closePolicy: busy ? Popup.NoAutoClose : (Popup.CloseOnEscape | Popup.CloseOnPressOutside)
    modal: true

    function offer(p, h, c) {
        part = p
        headline = h
        canSend = c
        previewing = false
        status = ""
        answered = false
        noteField.text = ""
        open()
    }

    onOpened: noteField.forceActiveFocus()
    // Don't Send: the button, Escape, a press outside; Save and Send answered it already
    onClosed: {
        if (!answered) {
            MlxrReport.dismiss(part)
        }
    }

    Connections {
        target: MlxrReport
        function onPreviewReady(text) {
            dialog.busy = false
            previewText.text = text
            dialog.previewing = true
        }
        function onFinished(ok, message) {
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
        interval: 2500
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
            visible: !dialog.previewing
            text: dialog.canSend
                  ? qsTr("Send shares the crash, the main settings and the last lines of the logs with the developer, masked. Save keeps a masked zip on the headset.")
                  : qsTr("Save keeps a masked zip of the crash in ~/Games/MoonlightXRNative/reports to attach to a GitHub issue.")
            Layout.fillWidth: true
            wrapMode: Text.Wrap
        }

        Label {
            visible: !dialog.previewing
            text: qsTr("What were you doing? (optional)")
        }

        TextField {
            id: noteField
            visible: !dialog.previewing
            enabled: !dialog.busy
            Layout.fillWidth: true
            maximumLength: 2000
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
            text: dialog.busy ? qsTr("Masking the report…") : dialog.status
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            opacity: 0.8
        }
    }

    footer: DialogButtonBox {
        enabled: !dialog.busy

        Button {
            text: qsTr("Don't Send")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            visible: dialog.canSend
            text: dialog.previewing ? qsTr("Back") : qsTr("See What's Sent")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: {
                if (dialog.previewing) {
                    dialog.previewing = false
                }
                else {
                    dialog.busy = true
                    MlxrReport.preview(dialog.part, noteField.text)
                }
            }
        }
        Button {
            text: qsTr("Save")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: {
                dialog.busy = true
                MlxrReport.save(dialog.part, noteField.text)
            }
        }
        Button {
            visible: dialog.canSend
            text: qsTr("Send")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: {
                dialog.busy = true
                MlxrReport.send(dialog.part, noteField.text)
            }
        }
    }
}
