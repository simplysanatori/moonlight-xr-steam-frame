#!/bin/bash
# XrReportDialog.qml with a stand-in for MlxrReport: the timer that closes the window after a Save closes only that one.
# No launcher is built, nothing is sent. Needs Qt's qmltestrunner. GPLv3.
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; root="$here/../.."
run="$(ls /usr/lib/qt6/bin/qmltestrunner 2>/dev/null || command -v qmltestrunner6 || command -v qmltestrunner)"
nav="$root/third_party/moonlight-qt/app/gui/NavigableDialog.qml"
[ -n "$run" ] && [ -f "$nav" ] || { echo "SKIP: no qmltestrunner or no moonlight-qt"; exit 77; }
t="$(mktemp -d)"; trap 'rm -rf "$t"' EXIT
mkdir -p "$t/MlxrReport" "$t/home"
cp "$root/launcher/qml/XrReportDialog.qml" "$nav" "$t/"
printf 'module MlxrReport\nsingleton MlxrReport 1.0 MlxrReport.qml\n' > "$t/MlxrReport/qmldir"
cat > "$t/MlxrReport/MlxrReport.qml" <<'Q'
pragma Singleton
import QtQuick 2.0
QtObject {
    property bool shown: false
    property string sent: ""
    signal previewReady(string text)
    signal finished(bool ok, string message)
    function consentShown() { return shown }
    function consentDone() { shown = true }
    function send(kind, part, note, area) { sent += note; finished(true, "Sent") }
    function save(kind, part, note, area) { finished(true, "Saved") }
    function preview(kind, part, note, area) { previewReady("the report") }
    function dismiss(part) {}
    function forget() {}
}
Q
cat > "$t/tst_report_dialog.qml" <<'Q'
import QtQuick 2.0
import QtQuick.Controls 2.2
import QtTest 1.2
import MlxrReport 1.0

Item {
    ApplicationWindow {
        id: win
        width: 1000; height: 700; visible: true
        Item { id: stackView }
        XrReportDialog { id: dialog }
    }
    TestCase {
        name: "report_dialog"
        when: win.visible
        function press(text) {
            for (var i = 0; i < dialog.footer.count; i++) {
                var b = dialog.footer.itemAt(i)
                if (b.text === text && b.visible && b.enabled) { b.clicked(); return }
            }
            fail("no button " + text)
        }
        function init() {
            MlxrReport.shown = false
            MlxrReport.sent = ""
            dialog.offer("client", "It crashed", "", true)
            tryCompare(dialog, "opened", true)
            press("Save")
        }
        function cleanup() { dialog.close(); tryCompare(dialog, "visible", false) }
        function test_save_closes() { tryCompare(dialog, "visible", false, 6000) }
        function test_first_send_after_save() {
            press("Send")
            wait(4200)
            verify(dialog.opened && dialog.consenting, "the text before the first Send stays up")
            press("Send")
            verify(MlxrReport.shown)
            tryCompare(dialog, "visible", false, 6000)
        }
        function test_preview_after_save() {
            press("See What's Sent")
            wait(4200)
            verify(dialog.opened && dialog.previewing, "the preview stays up")
        }
        function test_next_window_after_save() {
            dialog.close()
            tryCompare(dialog, "visible", false)
            dialog.offerFeature(true)
            wait(4200)
            verify(dialog.opened, "the next window stays up")
        }
    }
}
Q
env -u DISPLAY -u WAYLAND_DISPLAY HOME="$t/home" QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QT_QUICK_CONTROLS_STYLE=Material \
    timeout 100 "$run" -import "$t" -input "$t/tst_report_dialog.qml" > "$t/out" 2>&1; rc=$?
cat "$t/out"
[ $rc = 0 ] || ! grep -q 'is not installed' "$t/out" || { echo "SKIP: a QML module is missing"; rc=77; }
exit $rc
