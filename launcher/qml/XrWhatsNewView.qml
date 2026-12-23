// Moonlight XR Native launcher (lane library-160): the What's New page, CHANGELOG's section of this version
// (launcher/src/mlxrwhatsnew.h). Opened from the toolbar or the Settings page, never by itself. New file, copied into
// app/gui by launcher/build.sh. GPLv3.
import QtQuick
import QtQuick.Controls

import MlxrWhatsNew 1.0
import SystemProperties 1.0

Flickable {
    id: whatsNewPage
    objectName: qsTr("What's New")

    focus: true
    activeFocusOnTab: true
    boundsBehavior: Flickable.OvershootBounds
    contentWidth: width
    contentHeight: notes.height + 48

    ScrollBar.vertical: ScrollBar {}

    function scrollBy(dy) {
        contentY = Math.max(0, Math.min(contentY + dy, contentHeight - height))
    }
    // no rows to step through: up and down (the d-pad, the left stick) scroll
    Keys.onUpPressed: scrollBy(-height / 4)
    Keys.onDownPressed: scrollBy(height / 4)

    StackView.onActivated: MlxrWhatsNew.opened()

    Text {
        id: notes
        objectName: "whatsNewText"
        y: 24
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(whatsNewPage.width - 48, 760)
        text: MlxrWhatsNew.text
        textFormat: Text.MarkdownText
        wrapMode: Text.Wrap
        font.pointSize: 12
        color: "white"
        linkColor: "#80CBC4"
        onLinkActivated: function(link) { SystemProperties.openExternalUrl(link) }
    }
}
