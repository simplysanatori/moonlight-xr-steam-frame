// Moonlight XR Native launcher (lane streamtest-160): the Test Stream page, from a PC's menu. It runs the VR client's
// stream test against that PC and offers up to three video settings to apply (launcher/src/mlxrstreamtest.h). New
// file, copied into app/gui by launcher/build.sh. GPLv3.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Controls.Material

import ComputerManager 1.0
import ComputerModel 1.0
import SdlGamepadKeyNavigation 1.0
import MlxrStreamTest 1.0

Flickable {
    id: testPage
    objectName: qsTr("Test Stream")

    // the PC's place in the PC list, set by its menu
    property int pcIndex: 0

    readonly property color accentColor: "#80CBC4"
    readonly property color summaryColor: "#B3FFFFFF"
    readonly property color reasonColor: "#FFB74D"
    readonly property bool busy: MlxrStreamTest.state === "testing" || MlxrStreamTest.state === "closing"

    boundsBehavior: Flickable.OvershootBounds
    contentWidth: width
    contentHeight: column.height + 40

    ScrollBar.vertical: ScrollBar {
        anchors {
            left: parent.right
            leftMargin: -10
        }
    }

    // keep the focused button on screen (a small window, Game Mode's scale)
    Window.onActiveFocusItemChanged: {
        var item = Window.activeFocusItem
        for (let p = item; p; p = p.parent) {
            if (p === contentItem) {
                const y = item.mapToItem(contentItem, 0, 0).y
                contentY = Math.max(0, Math.min(Math.max(contentY, y + item.height + 50 - height), y - 50))
                return
            }
        }
    }

    StackView.onActivated: {
        SdlGamepadKeyNavigation.setUiNavMode(true)
        mainButton.forceActiveFocus(Qt.TabFocusReason)
    }
    // Leaving the page ends the test; the client closes Desktop
    StackView.onDeactivating: {
        SdlGamepadKeyNavigation.setUiNavMode(false)
        MlxrStreamTest.cancel()
    }

    ComputerModel {
        id: pcModel
        Component.onCompleted: {
            initialize(ComputerManager)
            chooseForStreamTest(testPage.pcIndex)
        }
    }

    // for the tests (MLXR_LAUNCHER_INVOKE)
    function startTest() { MlxrStreamTest.start() }
    function applyResult(i) { MlxrStreamTest.apply(Number(i)) }

    Connections {
        target: MlxrStreamTest
        function onChanged() {
            console.info("MLXR_STREAM_TEST_UI: state=" + MlxrStreamTest.state + " text=" + progressLabel.text +
                         " results=" + MlxrStreamTest.results.length + " message=" + MlxrStreamTest.message)
        }
    }

    ColumnLayout {
        id: column
        anchors.top: parent.top
        anchors.topMargin: 24
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(testPage.width - 48, 760)
        spacing: 16

        // PROPOSED text, all of this page
        Label {
            Layout.fillWidth: true
            text: qsTr("Opens Desktop on %1 for about 90 seconds to find video settings for this connection.").arg(MlxrStreamTest.pcName)
            font.pointSize: 13
            wrapMode: Text.Wrap
        }

        Button {
            id: mainButton
            objectName: "mainButton"
            text: testPage.busy ? qsTr("Cancel") : qsTr("Start")
            enabled: MlxrStreamTest.state !== "closing"
            focusPolicy: Qt.StrongFocus
            activeFocusOnTab: true
            highlighted: visualFocus
            onClicked: testPage.busy ? MlxrStreamTest.cancel() : MlxrStreamTest.start()
            // disabled while Desktop is closed, which takes the focus away from it
            onEnabledChanged: if (enabled && testPage.StackView.status === StackView.Active) forceActiveFocus(Qt.TabFocusReason)
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: testPage.busy
            spacing: 6
            ProgressBar {
                Layout.fillWidth: true
                from: 0
                to: 100
                value: MlxrStreamTest.percent
            }
            Label {
                id: progressLabel
                text: (MlxrStreamTest.state === "closing" ? qsTr("Closing Desktop") : qsTr("Testing")) +
                      " · " + MlxrStreamTest.percent + "%"
                font.pointSize: 12
                color: testPage.summaryColor
            }
        }

        Label {
            Layout.fillWidth: true
            visible: text !== ""
            text: MlxrStreamTest.message
            font.pointSize: 12
            wrapMode: Text.Wrap
        }

        Repeater {
            model: testPage.busy ? 0 : MlxrStreamTest.results.length
            delegate: RowLayout {
                id: resultRow
                required property int index
                readonly property var result: MlxrStreamTest.results[index] || ({})
                Layout.fillWidth: true
                spacing: 16
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 3
                    Label {
                        Layout.fillWidth: true
                        text: resultRow.result.title || ""
                        font.pointSize: 13
                        wrapMode: Text.Wrap
                    }
                    Label {
                        Layout.fillWidth: true
                        text: resultRow.result.video || ""
                        font.pointSize: 11
                        font.bold: true
                        color: testPage.accentColor
                        wrapMode: Text.Wrap
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: resultRow.result.note || ""
                        font.pointSize: 10
                        color: testPage.reasonColor
                        wrapMode: Text.Wrap
                    }
                }
                Button {
                    objectName: "applyButton" + resultRow.index
                    text: resultRow.result.applied ? qsTr("Applied") : qsTr("Apply")
                    focusPolicy: Qt.StrongFocus
                    activeFocusOnTab: true
                    highlighted: visualFocus
                    onClicked: MlxrStreamTest.apply(resultRow.index)
                    Keys.onReturnPressed: clicked()
                    Keys.onEnterPressed: clicked()
                }
            }
        }
    }
}
