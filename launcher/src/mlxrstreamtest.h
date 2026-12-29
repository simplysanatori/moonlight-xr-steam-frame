// Moonlight XR Native launcher (lane streamtest-160): Test Stream, from a PC's menu. New file, added to app/streaming by
// launcher/build.sh (patch 0025). GPLv3.
//
// Runs the VR client's --stream-test (app/stream_test_run.h: it streams the PC's Desktop with one setting after
// another, with no headset session, and closes it again), reads its lines and offers what it found. The page is
// launcher/qml/XrStreamTestView.qml. Nothing is changed until apply(), which writes the ordinary video settings, or
// the stream profile the PC uses.
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>

#include <memory>

class QProcess;
class NvComputer;

class MlxrStreamTest : public QObject
{
    Q_OBJECT

    // "" (not run yet), "testing", "closing" (the PC's Desktop) or "done"
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(int percent READ percent NOTIFY changed)
    // [{title, video, note, applied}], up to three, the same try only once
    Q_PROPERTY(QVariantList results READ results NOTIFY changed)
    // Why there is no result, or what apply() did; "" for nothing to say
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString pcName READ pcName NOTIFY changed)

public:
    static MlxrStreamTest* get();

    QString state() const { return m_state; }
    int percent() const { return m_percent; }
    QVariantList results() const;
    QString message() const { return m_message; }
    QString pcName() const;

    // The PC the page is about (ComputerModel::chooseForStreamTest); what the last test found is forgotten. While a
    // test of another PC still closes its Desktop, this one's turn comes when that has ended
    void setComputer(const NvComputer* computer);
    Q_INVOKABLE void start();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void apply(int i);
    // A stream is about to start: a test that still runs ends first (MlxrHandoff::makePlan, and run). Waits once a test,
    // 30 s at the most
    void finishNow();

    // The headset's refresh rate for this frame rate choice: the picked one, which the launcher gives SteamVR too, else
    // the app's own in steamvr.vrsettings (MLXR_VRSETTINGS: another file, tests), 0 when it has none (the test then uses 90)
    static int headsetRate(int fps, bool match, bool customRate);
    // tests/launcher: "streamtest:<PC>[:cancel][:then=<PC>][:plan=<app>][:wait=MS][:apply=N]" (the PCs are loaded by
    // mlxrhandoff.cpp; then and plan come in the middle of the first test; wait: finishNow's limit); the exit code
    int selfTest(const NvComputer* computer, const NvComputer* second, const QStringList& steps);

signals:
    void changed();

private:
    explicit MlxrStreamTest(QObject* parent = nullptr) : QObject(parent) {}

    struct Pick {
        QStringList kinds;   // latency, balanced, picture
        int n = 0;           // the try's number
        int width = 0, height = 0, fps = 0, kbps = 0, got = 0;
        double received = 0;
        QString codec;       // h264, hevc, av1
        bool rateProven = false, bitrateProven = false;
    };

    void run(const QStringList& arguments);
    void line(const QString& text);
    void finished(bool crashed);
    void say(const QString& state, const QString& message);
    // The value in force for this PC: its stream profile's, else the setting's
    QVariant inForce(const char* key) const;

    QProcess* m_proc = nullptr;
    QString m_state, m_message;
    QString m_uuid, m_name;
    std::shared_ptr<NvComputer> m_next;   // a copy (the PC can be deleted): setComputer() during a test of another PC
    QString m_path;              // wifi, adapter, wired, usb, unknown
    int m_percent = 0;
    int m_hz = 0;
    bool m_hzKnown = false;
    int m_app = 0;               // what the client opened on the PC, until it said that it is closed
    bool m_ended = false;        // its "end" line came
    bool m_cancelled = false;
    int m_waitMs = 30000;        // finishNow()'s limit
    bool m_waited = false;       // it ran out for this test
    QString m_error, m_none;     // error why=, none limit=
    QVector<Pick> m_picks;
    int m_applied = -1;
};
