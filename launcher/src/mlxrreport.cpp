// Moonlight XR Native launcher (lane sentry-reports): crash reports from the flat launcher (mlxrreport.h). GPLv3.
#include "mlxrreport.h"
#include "mlxrhandoff.h"
#include "mlxrversion.h"

#include "crash.h"   // report/crash.h, copied in by launcher/build.sh

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
#include <QUuid>
#include <QDateTime>
#include <QLocale>
#include <QtDebug>

namespace {

QString logDir()
{
    const QString d = qEnvironmentVariable("MLXR_LOG_DIR");
    return d.isEmpty() ? QDir::homePath() + "/Games/MoonlightXRNative" : d;
}

QString headlineFor(const QString& key)
{
    if (key == "crashed" || key == "abort") return QObject::tr("Moonlight XR Crashed");
    if (key == "out-of-memory") return QObject::tr("Moonlight XR Ran Out of Memory");
    if (key == "device-lost") return QObject::tr("Graphics Driver Stopped Responding");
    if (key == "xr-lost") return QObject::tr("SteamVR Stopped or Restarted");
    if (key == "decoder") return QObject::tr("Video Decoder Stopped");
    if (key == "froze") return QObject::tr("Moonlight XR Stopped Responding");
    if (key == "killed") return QObject::tr("Moonlight XR Was Stopped");
    if (key == "launcher") return QObject::tr("Moonlight Crashed");
    return QObject::tr("Moonlight XR Closed Unexpectedly");
}

QString hintFor(const QString& key)
{
    if (key == "crashed" || key == "abort") return QObject::tr("Something went wrong in Moonlight XR.");
    if (key == "out-of-memory") return QObject::tr("The headset ran low on memory. Close other apps and try again.");
    if (key == "device-lost") return QObject::tr("Start the stream again. If it repeats, lower the resolution.");
    if (key == "xr-lost") return QObject::tr("Moonlight XR closed with it. Start the stream again.");
    if (key == "decoder") return QObject::tr("Start the stream again. If it repeats, try another video codec.");
    if (key == "froze") return QObject::tr("It was closed after it froze.");
    if (key == "killed") return QObject::tr("SteamOS or Steam closed it.");
    if (key == "launcher") return QObject::tr("The flat window closed. Your PCs and settings are kept.");
    return QObject::tr("No cause was recorded.");
}

// mlxr-cli's key=value lines
QString valueOf(const QString& text, const QString& key)
{
    for (const QString& l : text.split('\n')) {
        if (l.startsWith(key + "=")) return l.mid(key.size() + 1);
    }
    return QString();
}

// How a send went, in the approved words; the CLI's reason goes to the log only
QString sendWords(const QString& kind, const QString& out)
{
    const QString result = valueOf(out, "result"), ref = valueOf(out, "ref");
    if (result == "ok") {
        return (kind == "feature" ? QObject::tr("Suggestion sent. Thank you! Reference: %1") : QObject::tr("Report sent. Thank you! Reference: %1")).arg(ref);
    }
    if (result == "already") return QObject::tr("Already sent. Reference: %1").arg(ref);
    if (result == "timeout") return QObject::tr("Sentry did not answer. Report saved, try again later.");
    if (result == "rate-limited") {
        const int m = qMax(1, valueOf(out, "wait_minutes").toInt());
        return QObject::tr("Too many reports right now. Report saved, try again in %1 minutes.").arg(m);
    }
    if (result == "rejected") return QObject::tr("Report not accepted. Saved as a zip for a GitHub issue.");
    if (result == "no-dsn") return QObject::tr("This build cannot send. Save makes a zip for a GitHub issue.");
    return QObject::tr("No connection. Report saved, send it from About later.");
}

bool s_Watching = false;

}

MlxrReport* MlxrReport::get()
{
    static MlxrReport* s = new MlxrReport(QCoreApplication::instance());
    return s;
}

void MlxrReport::startOfRun()
{
    if (!MlxrHandoff::enabled() || qEnvironmentVariable("MLXR_LAUNCHER_REPORTS") == "0") return;
    const QByteArray lastLog = QFile::encodeName(logDir() + "/moonlight-launcher.log.1");
    mlxr_crash_take(nullptr, "launcher", lastLog.constData());
    mlxr_crash_start(nullptr, "launcher", MLXR_VERSION);
    // 1.4.0: Steam closes the flat window with SIGTERM, which during a stream ended it with the run marker left: a
    // crash offer at the next start. Now SIGTERM always ends it at once, the marker gone.
    mlxr_crash_quit_signals();
    s_Watching = true;
    // 1.4.0: the GUI thread is alive (the hand-off's event loop runs timers too); a stale heartbeat is a freeze
    mlxr_crash_heartbeat();
    auto* beat = new QTimer(get());
    QObject::connect(beat, &QTimer::timeout, [] { mlxr_crash_heartbeat(); });
    beat->start(2000);
    qInfo() << "MLXR_LAUNCHER_REPORT: watching this run";
}

void MlxrReport::endOfRun()
{
    if (s_Watching) mlxr_crash_clean_exit();
    s_Watching = false;
}

long MlxrReport::oomKills()
{
    return mlxr_crash_oom_kills();
}

void MlxrReport::vrClientEnded(bool crashed, int signal, long oomBefore)
{
    if (!s_Watching) return;
    if (crashed) {
        const long after = mlxr_crash_oom_kills();
        mlxr_crash_note_child_end(nullptr, "vr", signal, oomBefore >= 0 && after > oomBefore);
    }
    const QByteArray log = QFile::encodeName(logDir() + "/moonlight.log");
    if (mlxr_crash_take(nullptr, "vr", log.constData()) == 1) {
        qInfo() << "MLXR_LAUNCHER_REPORT: the VR client's run did not end cleanly";
        QTimer::singleShot(0, get(), &MlxrReport::checkPending);
    }
}

QString MlxrReport::cliPath()
{
    const QString env = qEnvironmentVariable("MLXR_CLI");
    if (!env.isEmpty()) return env;
    const QString client = MlxrHandoff::clientPath();
    return client.isEmpty() ? QString() : QFileInfo(client).absolutePath() + "/mlxr-cli";
}

void MlxrReport::runCli(const QStringList& args, const QString& stdinText,
                        const std::function<void(int, const QString&, const QString&)>& done)
{
    const QString cli = cliPath();
    if (cli.isEmpty() || !QFileInfo(cli).isExecutable()) {
        done(-1, QString(), tr("mlxr-cli was not found beside the VR client"));
        return;
    }
    auto* p = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove("LD_LIBRARY_PATH");   // mlxr-cli finds its libraries in app/lib (RUNPATH), as the VR client does
    if (!env.contains("MLXR_LOG_DIR")) env.insert("MLXR_LOG_DIR", logDir());
    p->setProcessEnvironment(env);
    connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [p, done](int code, QProcess::ExitStatus st) {
                const QString out = QString::fromUtf8(p->readAllStandardOutput());
                const QString err = QString::fromUtf8(p->readAllStandardError()).trimmed();
                p->deleteLater();
                done(st == QProcess::NormalExit ? code : -1, out, err);
            });
    connect(p, &QProcess::errorOccurred, this, [p, done](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        done(-1, QString(), p->errorString());
    });
    p->start(cli, QStringList{ "report" } + args);
    p->write(stdinText.toUtf8());
    p->closeWriteChannel();
}

void MlxrReport::checkPending()
{
    // the launcher's own first, then the VR client's when it never reached the headset (a crash in VR is
    // offered in VR). --offer counts the showing: a report offered twice already is dropped. Folded crashes
    // of one kind are one offer.
    auto hintOf = [](const QString& out, bool launcher) {
        QString hint = hintFor(launcher ? QString("launcher") : valueOf(out, "reason_key"));
        const int count = valueOf(out, "count").toInt();
        const qint64 first = valueOf(out, "first").toLongLong();
        if (count > 1 && first > 0) {
            const QString when = QLocale().toString(QDateTime::fromSecsSinceEpoch(first), QLocale::ShortFormat);
            hint += " " + tr("Crashed %1 times since %2").arg(count).arg(when) + ".";
        }
        return hint;
    };
    runCli({ "pending", "launcher", "--offer" }, QString(), [this, hintOf](int code, const QString& out, const QString&) {
        if (code == 0) {
            if (valueOf(out, "muted") == "1") return;   // Don't Ask Again, or two Don't Send answers
            m_EventId.clear();
            emit offer("launcher", headlineFor("launcher"), hintOf(out, true), valueOf(out, "can_send") == "1");
            return;
        }
        runCli({ "pending", "vr" }, QString(), [this, hintOf](int code, const QString& out, const QString&) {
            if (code != 0 || valueOf(out, "in_vr") == "1") return;
            runCli({ "pending", "vr", "--offer" }, QString(), [this, hintOf](int code, const QString& out, const QString&) {
                if (code != 0 || valueOf(out, "muted") == "1") return;
                m_EventId.clear();
                emit offer("vr", headlineFor(valueOf(out, "reason_key")), hintOf(out, false), valueOf(out, "can_send") == "1");
            });
        });
    });
}

void MlxrReport::openFeature()
{
    runCli({ "status" }, QString(), [this](int code, const QString& out, const QString&) {
        m_EventId.clear();
        emit featureOffer(code == 0 && valueOf(out, "can_send") == "1");
    });
}

QStringList MlxrReport::reportArgs(const QString& kind, const QString& part, const QString& area)
{
    QStringList a{ kind, "--part", part.isEmpty() ? "launcher" : part, "--note-file", "/dev/stdin" };
    if (kind == "feature") {
        // one event ID for this suggestion until it is sent or the dialog closes (a crash keeps its own)
        if (m_EventId.isEmpty()) m_EventId = QUuid::createUuid().toString(QUuid::Id128);
        a << "--event-id" << m_EventId;
        if (!area.isEmpty()) a << "--area" << area;
    }
    return a;
}

void MlxrReport::preview(const QString& kind, const QString& part, const QString& note, const QString& area)
{
    const QString key = kind + "\n" + part + "\n" + area + "\n" + note;
    runCli(QStringList{ "preview" } + reportArgs(kind, part, area), note, [this, key](int code, const QString& out, const QString& err) {
        m_Previewed = code == 0;
        m_PreviewedKey = key;
        emit previewReady(code == 0 ? out : err);
    });
}

void MlxrReport::send(const QString& kind, const QString& part, const QString& note, const QString& area)
{
    QStringList args = QStringList{ "send" } + reportArgs(kind, part, area);
    // what See What's Sent showed, when the note is still the one it showed
    if (m_Previewed && m_PreviewedKey == kind + "\n" + part + "\n" + area + "\n" + note) args << "--previewed";
    runCli(args, note, [this, kind](int code, const QString& out, const QString& err) {
        m_Previewed = false;
        const QString result = valueOf(out, "result");
        qInfo().noquote() << "MLXR_LAUNCHER_REPORT: send:" << (result.isEmpty() ? QString::number(code) : result) << err;
        if (result == "ok" || result == "already") m_EventId.clear();
        // sent, kept for later or zipped: the dialog's work is done either way, except with no answer at all
        emit finished(!result.isEmpty() && result != "no-dsn", result.isEmpty() ? tr("Report not saved") : sendWords(kind, out));
    });
}

void MlxrReport::save(const QString& kind, const QString& part, const QString& note, const QString& area)
{
    runCli(QStringList{ "save" } + reportArgs(kind, part, area), note, [this, kind](int code, const QString& out, const QString& err) {
        QString path = out.trimmed();
        if (path.startsWith("wrote ")) path = path.mid(6);
        if (code != 0) qInfo().noquote() << "MLXR_LAUNCHER_REPORT: save failed:" << err;
        emit finished(code == 0, code == 0 ? (kind == "feature" ? tr("Suggestion saved") : tr("Report saved")) + "\n" + path
                                           : tr("Report not saved"));
    });
}

void MlxrReport::dismiss(const QString& part)
{
    m_Previewed = false;
    m_EventId.clear();
    runCli({ "dont-send", part }, QString(), [](int, const QString&, const QString&) {});
}

void MlxrReport::forget()
{
    m_Previewed = false;
    m_EventId.clear();
}

bool MlxrReport::consentShown() const
{
    return mlxr_state_get(nullptr, "consent") != 0;
}

void MlxrReport::consentDone()
{
    mlxr_state_set(nullptr, "consent", 1);
}

bool MlxrReport::dontAsk() const
{
    return mlxr_state_get(nullptr, "dont-ask") != 0;
}

void MlxrReport::setDontAsk(bool on)
{
    if (on == dontAsk()) return;
    mlxr_state_set(nullptr, "dont-ask", on ? 1 : 0);
    emit dontAskChanged();
}
