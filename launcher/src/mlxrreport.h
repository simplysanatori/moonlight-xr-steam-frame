// Moonlight XR Native launcher (lane sentry-reports): crash reports from the flat launcher. New file, added to
// app/ by launcher/build.sh. GPLv3.
//
// The launcher watches its own run (report/crash.c: a run marker, and a record when a fatal signal ends it)
// and the VR client's end. A report is only ever offered, never sent by itself:
//   - the launcher crashed last time: offered when the launcher starts again;
//   - the VR client it started crashed, was killed or ran out of memory before it reached the headset:
//     offered at once, in the flat window. A crash in VR is offered in VR, the next time the client starts.
// The dialog (XrReportDialog.qml) has Don't Send (the default), Save and, when the build has a Sentry DSN,
// See What's Sent and Send. Everything goes through `mlxr-cli report ...` (report/report_cli.c): the masking,
// the zip and the request are the VR client's own code, so the launcher shows exactly what is sent.
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

class MlxrReport : public QObject
{
    Q_OBJECT
    // 1.4.0: the Settings page's Don't Ask Again (crash offers become a quiet badge in the headset)
    Q_PROPERTY(bool dontAsk READ dontAsk WRITE setDontAsk NOTIFY dontAskChanged)

public:
    static MlxrReport* get();

    // main.cpp, once the UI is up in hand-off mode: the last launcher run's record becomes a waiting report
    // (its log is moonlight-launcher.log.1, as the wrapper rotated it), then this run is watched (with a
    // heartbeat every 2 s, so a freeze that was force-closed reads as one)
    static void startOfRun();
    // main.cpp, when app.exec() returns: a clean end
    static void endOfRun();

    // MlxrHandoff::run(): the cgroup's out-of-memory kills before the client starts (-1: unknown)
    static long oomKills();
    // MlxrHandoff::run(), once the client ended: a crash or a kill is noted, the client's record is taken
    // (moonlight.log up to now), and an offer follows when it never reached the headset
    static void vrClientEnded(bool crashed, int signal, long oomBefore);

    // A waiting report for the flat window: offer() for the launcher's own, else for the VR client's when it
    // never reached the headset; nothing when there is none, or when offers are muted (Don't Ask Again, two
    // Don't Send answers), or when it was offered twice already
    Q_INVOKABLE void checkPending();
    // The Settings page's Suggest a Feature: featureOffer(canSend)
    Q_INVOKABLE void openFeature();
    // kind: "crash" (part's waiting report) or "feature" (note and area). One event ID per dialog opening,
    // kept until it is sent or the dialog closes. What Send would send: previewReady(text)
    Q_INVOKABLE void preview(const QString& kind, const QString& part, const QString& note, const QString& area);
    // finished(ok, message) for each, message in the approved words (never curl's)
    Q_INVOKABLE void send(const QString& kind, const QString& part, const QString& note, const QString& area);
    Q_INVOKABLE void save(const QString& kind, const QString& part, const QString& note, const QString& area);
    // Don't Send: the waiting report goes, and it is counted (two in a row mute the offers)
    Q_INVOKABLE void dismiss(const QString& part);
    // The dialog closed: the next report is a new one
    Q_INVOKABLE void forget();
    // The first Send shows one screen first, never again
    Q_INVOKABLE bool consentShown() const;
    Q_INVOKABLE void consentDone();

    bool dontAsk() const;
    void setDontAsk(bool on);

signals:
    void offer(QString part, QString headline, QString hint, bool canSend);
    void featureOffer(bool canSend);
    void previewReady(QString text);
    void finished(bool ok, QString message);
    void dontAskChanged();

private:
    explicit MlxrReport(QObject* parent = nullptr) : QObject(parent) {}
    static QString cliPath();
    void runCli(const QStringList& args, const QString& stdinText,
                const std::function<void(int code, const QString& out, const QString& err)>& done);
    QStringList reportArgs(const QString& kind, const QString& part, const QString& area);
    QString m_PreviewedKey;
    bool m_Previewed = false;
    QString m_EventId;
};
